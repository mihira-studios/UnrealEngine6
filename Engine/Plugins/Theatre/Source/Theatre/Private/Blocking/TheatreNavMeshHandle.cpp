// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavMeshHandle.h"

#include "Detour/DetourAlloc.h"
#include "Detour/DetourCommon.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Detour/DetourStatus.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavMesh, Log, All);

namespace
{
	/**
	 *  Frees the tile buffer dtCreateNavMeshData handed us.
	 *
	 *  TRAP, and an instance of ADR 33 T5's "Epic changed the signature" pattern: upstream Detour's
	 *  dtFree takes one argument, but Epic added a memory-tracking hint — dtFree(void*, dtAllocHint),
	 *  DetourAlloc.h:81 ("@UE BEGIN Adding support for memory tracking"). A one-arg call does not
	 *  compile, which is the good case; passing the WRONG hint does compile and silently corrupts
	 *  allocator accounting under any custom allocator.
	 *
	 *  DT_ALLOC_PERM_TILE_DATA is the matching hint, not a guess: dtCreateNavMeshData allocates its
	 *  output with exactly that hint (DetourNavMeshBuilder.cpp:530) and frees it with the same on its
	 *  own error paths (:615, :794).
	 */
	void FreeNavTileData(unsigned char* InNavData)
	{
		if (InNavData != nullptr)
		{
			dtFree(InNavData, DT_ALLOC_PERM_TILE_DATA);
		}
	}
}

FTheatreNavMeshHandle::~FTheatreNavMeshHandle()
{
	Reset();
}

FTheatreNavMeshHandle::FTheatreNavMeshHandle(FTheatreNavMeshHandle&& InOther) noexcept
	: NavMesh(InOther.NavMesh)
	, NavQuery(InOther.NavQuery)
	, NavDataBytes(InOther.NavDataBytes)
{
	InOther.NavMesh = nullptr;
	InOther.NavQuery = nullptr;
	InOther.NavDataBytes = 0;
}

FTheatreNavMeshHandle& FTheatreNavMeshHandle::operator=(FTheatreNavMeshHandle&& InOther) noexcept
{
	if (this != &InOther)
	{
		// Release what we already hold before adopting — otherwise move-assigning over a live handle
		// leaks a navmesh and its query.
		Reset();

		NavMesh = InOther.NavMesh;
		NavQuery = InOther.NavQuery;
		NavDataBytes = InOther.NavDataBytes;

		InOther.NavMesh = nullptr;
		InOther.NavQuery = nullptr;
		InOther.NavDataBytes = 0;
	}

	return *this;
}

void FTheatreNavMeshHandle::Reset()
{
	// ORDER IS LOAD-BEARING: query first, then mesh.
	//
	// dtNavMeshQuery holds a raw, non-owning `const dtNavMesh* m_nav` (DetourNavMeshQuery.h:832),
	// assigned by init() (:359). Freeing the mesh first would leave the query holding a dangling
	// pointer through its own teardown. That is silent in almost every run, which is precisely why it
	// is pinned here rather than left to whichever order reads more naturally.
	//
	// Do not "tidy" these two statements into one line or reorder them.
	if (NavQuery != nullptr)
	{
		dtFreeNavMeshQuery(NavQuery);
		NavQuery = nullptr;
	}

	if (NavMesh != nullptr)
	{
		// The mesh owns the tile buffer via DT_TILE_FREE_DATA, so dtFreeNavMesh releases both. There
		// is deliberately no FreeNavTileData call here — doing so would double-free.
		dtFreeNavMesh(NavMesh);
		NavMesh = nullptr;
	}

	NavDataBytes = 0;
}

FTheatreNavMeshHandle FTheatreNavMeshHandle::CreateSingleTile(
	unsigned char* InNavData,
	int32 InNavDataBytes,
	const FTheatreNavAgentParams& InAgent,
	double InCellSizeCm,
	int32 InMaxSearchNodes,
	uint32& OutDetourStatus)
{
	OutDetourStatus = 0;

	FTheatreNavMeshHandle Handle;

	if (InNavData == nullptr || InNavDataBytes <= 0)
	{
		UE_LOG(LogTheatreNavMesh, Error,
			TEXT("CreateSingleTile: refusing null/empty nav data (ptr %s, %d bytes)."),
			InNavData == nullptr ? TEXT("null") : TEXT("valid"), InNavDataBytes);

		FreeNavTileData(InNavData);
		return Handle;
	}

	// Asserted rather than clamped: a caller passing an out-of-range node budget has a bug in its
	// sizing logic, and silently clamping hides it. Limit is documented at DetourNavMeshQuery.h:356.
	checkf(InMaxSearchNodes > 0 && InMaxSearchNodes <= 65536,
		TEXT("CreateSingleTile: InMaxSearchNodes must be in (0, 65536], got %d."), InMaxSearchNodes);

	dtNavMesh* Mesh = dtAllocNavMesh();
	if (Mesh == nullptr)
	{
		UE_LOG(LogTheatreNavMesh, Error, TEXT("CreateSingleTile: dtAllocNavMesh failed."));
		FreeNavTileData(InNavData);
		return Handle;
	}

	// DO NOT USE dtNavMesh::init(data, dataSize, flags). It is BROKEN in UE's fork.
	//
	// That single-tile convenience overload declares a stack-local `dtNavMeshParams params;` and fills
	// only orig/tileWidth/tileHeight/maxTiles/maxPolys before calling init(&params)
	// (DetourNavMesh.cpp:1064-1082). UE added `resolutionParams[DT_RESOLUTION_COUNT]` to that struct
	// and never initialises it there — then init(&params) asserts
	// `m_params.resolutionParams[i].bvQuantFactor != 0` over all three entries (:1019). So the overload
	// fires an assertion on uninitialised stack memory, or worse passes on garbage in a build with
	// DO_CHECK off. Verified by crash in this checkout, 2026-08-26. Same class as the rcBuildRegions
	// declaration bug: an upstream convenience API that UE's own additions invalidated.
	//
	// Doing it by hand: build the params properly, init, then addTile.
	const dtMeshHeader* Header = reinterpret_cast<const dtMeshHeader*>(InNavData);
	if (Header->version != DT_NAVMESH_VERSION)
	{
		// Replicated from the overload we are bypassing — skipping it would reinterpret a
		// wrong-version buffer as a header and read garbage bounds.
		OutDetourStatus = static_cast<uint32>(DT_FAILURE | DT_WRONG_VERSION);

		UE_LOG(LogTheatreNavMesh, Error,
			TEXT("CreateSingleTile: tile data is version %d, expected %d."),
			Header->version, DT_NAVMESH_VERSION);

		dtFreeNavMesh(Mesh);
		FreeNavTileData(InNavData);
		return Handle;
	}

	// Zero-initialised because dtNavMeshParams is a bare POD and resolutionParams is exactly the field
	// the broken overload left as garbage.
	dtNavMeshParams MeshParams{};

	// UE moved these three out of dtMeshHeader and up to the mesh level, which is why they have to be
	// passed in rather than read back off the tile.
	MeshParams.walkableHeight = InAgent.HeightCm;
	MeshParams.walkableRadius = InAgent.RadiusCm;
	MeshParams.walkableClimb = InAgent.MaxClimbCm;

	// 1/cs, matching Epic's own fill (RecastNavMeshGenerator.cpp:5636-5637). All three resolutions get
	// the same value: this navmesh has exactly one, and Epic does the same in its own single-resolution
	// fallback (PImplRecastNavMesh.cpp:588-589). A zero here is what the assertion catches.
	checkf(InCellSizeCm > 0.0, TEXT("CreateSingleTile: cell size must be positive, got %f."), InCellSizeCm);
	const dtReal BvQuantFactor = static_cast<dtReal>(1.0 / InCellSizeCm);
	for (int32 ResolutionIndex = 0; ResolutionIndex < DT_RESOLUTION_COUNT; ++ResolutionIndex)
	{
		MeshParams.resolutionParams[ResolutionIndex].bvQuantFactor = BvQuantFactor;
	}

	// The rest as the bypassed overload computed them. tileHeight is the Z extent of the RECAST box,
	// which is index 2 — Recast is Y-up, so index 1 is vertical and would give a nonsense tile grid.
	dtVcopy(MeshParams.orig, Header->bmin);
	MeshParams.tileWidth = Header->bmax[0] - Header->bmin[0];
	MeshParams.tileHeight = Header->bmax[2] - Header->bmin[2];
	MeshParams.maxTiles = 1;
	MeshParams.maxPolys = Header->polyCount;

	const dtStatus MeshStatus = Mesh->init(&MeshParams);
	if (dtStatusFailed(MeshStatus))
	{
		OutDetourStatus = static_cast<uint32>(MeshStatus);

		UE_LOG(LogTheatreNavMesh, Error,
			TEXT("CreateSingleTile: dtNavMesh::init(params) failed, status 0x%08x."), OutDetourStatus);

		// Nothing has taken ownership yet. Free the mesh shell and the buffer separately — this is the
		// exact split-ownership case the unconditional contract in the header exists to close.
		dtFreeNavMesh(Mesh);
		FreeNavTileData(InNavData);
		return Handle;
	}

	// DT_TILE_FREE_DATA transfers ownership of InNavData to Mesh (DetourNavMesh.h:171), so a successful
	// addTile means dtFreeNavMesh releases the buffer too. On failure it does NOT.
	const dtStatus TileStatus = Mesh->addTile(
		InNavData, InNavDataBytes, DT_TILE_FREE_DATA, /*lastRef=*/0, /*result=*/nullptr);

	if (dtStatusFailed(TileStatus))
	{
		OutDetourStatus = static_cast<uint32>(TileStatus);

		UE_LOG(LogTheatreNavMesh, Error,
			TEXT("CreateSingleTile: dtNavMesh::addTile failed, status 0x%08x, %d bytes."),
			OutDetourStatus, InNavDataBytes);

		dtFreeNavMesh(Mesh);
		FreeNavTileData(InNavData);
		return Handle;
	}

	dtNavMeshQuery* Query = dtAllocNavMeshQuery();
	if (Query == nullptr)
	{
		UE_LOG(LogTheatreNavMesh, Error, TEXT("CreateSingleTile: dtAllocNavMeshQuery failed."));

		// Mesh owns the buffer now, so this single free releases both.
		dtFreeNavMesh(Mesh);
		return Handle;
	}

	const dtStatus QueryStatus = Query->init(Mesh, InMaxSearchNodes);
	if (dtStatusFailed(QueryStatus))
	{
		OutDetourStatus = static_cast<uint32>(QueryStatus);

		UE_LOG(LogTheatreNavMesh, Error,
			TEXT("CreateSingleTile: dtNavMeshQuery::init failed, status 0x%08x, %d nodes."),
			OutDetourStatus, InMaxSearchNodes);

		// Query before mesh, same reason as Reset().
		dtFreeNavMeshQuery(Query);
		dtFreeNavMesh(Mesh);
		return Handle;
	}

	Handle.NavMesh = Mesh;
	Handle.NavQuery = Query;
	Handle.NavDataBytes = InNavDataBytes;

	return Handle;
}
