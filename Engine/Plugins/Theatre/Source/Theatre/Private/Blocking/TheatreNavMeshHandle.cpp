// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavMeshHandle.h"

#include "Detour/DetourAlloc.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Detour/DetourStatus.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNav, Log, All);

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
	int32 InMaxSearchNodes,
	uint32& OutDetourStatus)
{
	OutDetourStatus = 0;

	FTheatreNavMeshHandle Handle;

	if (InNavData == nullptr || InNavDataBytes <= 0)
	{
		UE_LOG(LogTheatreNav, Error,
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
		UE_LOG(LogTheatreNav, Error, TEXT("CreateSingleTile: dtAllocNavMesh failed."));
		FreeNavTileData(InNavData);
		return Handle;
	}

	// DT_TILE_FREE_DATA transfers ownership of InNavData to Mesh (DetourNavMesh.h:171), so from here
	// on a successful init means dtFreeNavMesh releases the buffer too. On failure it does NOT, which
	// is why the failure path below frees it explicitly.
	const dtStatus MeshStatus = Mesh->init(InNavData, InNavDataBytes, DT_TILE_FREE_DATA);
	if (dtStatusFailed(MeshStatus))
	{
		OutDetourStatus = static_cast<uint32>(MeshStatus);

		UE_LOG(LogTheatreNav, Error,
			TEXT("CreateSingleTile: dtNavMesh::init failed, status 0x%08x, %d bytes."),
			OutDetourStatus, InNavDataBytes);

		// init() did not take ownership. Free the mesh shell and the buffer separately — this is the
		// exact split-ownership case the unconditional contract in the header exists to close.
		dtFreeNavMesh(Mesh);
		FreeNavTileData(InNavData);
		return Handle;
	}

	dtNavMeshQuery* Query = dtAllocNavMeshQuery();
	if (Query == nullptr)
	{
		UE_LOG(LogTheatreNav, Error, TEXT("CreateSingleTile: dtAllocNavMeshQuery failed."));

		// Mesh owns the buffer now, so this single free releases both.
		dtFreeNavMesh(Mesh);
		return Handle;
	}

	const dtStatus QueryStatus = Query->init(Mesh, InMaxSearchNodes);
	if (dtStatusFailed(QueryStatus))
	{
		OutDetourStatus = static_cast<uint32>(QueryStatus);

		UE_LOG(LogTheatreNav, Error,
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
