// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

#include "Blocking/TheatreNavTypes.h"

// Forward declarations only — both are `class`, verified at DetourNavMesh.h:549 and
// DetourNavMeshQuery.h:348. Declaring either as `struct` is an ODR violation, not a warning.
// Callers that dereference these must live in Private/Blocking/; this header stays free of Detour
// includes so ADR 30 D2's containment rule holds.
class dtNavMesh;
class dtNavMeshQuery;

/**
 *  Move-only RAII owner of one single-tile Detour navmesh and its query object.
 *  Design record: ADR 30 D2; scoping per .crew/design/33-ADR-bounded-aabb-nav-solve.md D1.
 *
 *  DO NOT MAKE THIS A UOBJECT. Verbatim from ADR 30 D2, restated here because it is exactly the
 *  "improvement" a reviewer reaches for: these are plain C++ allocations with no GC entanglement
 *  whatsoever, the lifetime is a single solve's scope, and making it a UObject would reintroduce the
 *  ownership question the whole Recast pivot removes. It is materially simpler than the
 *  raw-UObject-pointer situation this plugin already accepts as an outlier in TheatreCameraTake.
 *
 *  Under ADR 33 D1 a handle lives for one solve and is discarded — no cache, no dirty lifecycle, no
 *  registration, no persistent nav data. Nothing here is designed to be stored.
 */
class THEATRE_API FTheatreNavMeshHandle
{
public:
	FTheatreNavMeshHandle() = default;

	/** Frees the query first, then the mesh. The order is load-bearing — see the .cpp. */
	~FTheatreNavMeshHandle();

	// Move-only. Copying would double-free.
	FTheatreNavMeshHandle(const FTheatreNavMeshHandle&) = delete;
	FTheatreNavMeshHandle& operator=(const FTheatreNavMeshHandle&) = delete;

	// Out-of-line: both need the destructor, which needs Detour's free functions, which live in the
	// .cpp. Defaulting these in the header would fail to compile against the incomplete types.
	FTheatreNavMeshHandle(FTheatreNavMeshHandle&& InOther) noexcept;
	FTheatreNavMeshHandle& operator=(FTheatreNavMeshHandle&& InOther) noexcept;

	/**
	 *  Builds a single-tile navmesh from a dtCreateNavMeshData buffer and inits a query against it.
	 *
	 *  TAKES OWNERSHIP OF InNavData UNCONDITIONALLY. On success the navmesh frees it via
	 *  DT_TILE_FREE_DATA (DetourNavMesh.h:171 — "the navigation mesh owns the tile memory and is
	 *  responsible for freeing it"). On ANY failure this function frees it before returning an empty
	 *  handle. That unconditional contract exists because the alternative — caller frees on failure,
	 *  navmesh frees on success — is the classic Detour leak/double-free site: dtNavMesh::init does
	 *  not take ownership when it fails.
	 *
	 *  @param InNavData         Buffer from dtCreateNavMeshData. Consumed either way; do not free or
	 *                           reuse it after this call, and do not retry with the same pointer.
	 *  @param InNavDataBytes    Size of that buffer, as reported by dtCreateNavMeshData.
	 *  @param InAgent           Mesh-level agent dimensions. UE MOVED walkableHeight/Radius/Climb OUT
	 *                           of dtMeshHeader and UP into dtNavMeshParams, so the tile data no longer
	 *                           carries them and they cannot be recovered from the buffer.
	 *  @param InCellSizeCm      The cs the tile was built with. Needed because
	 *                           dtNavMeshParams::resolutionParams[i].bvQuantFactor is 1/cs, and UE
	 *                           ALSO removed bvQuantFactor from dtMeshHeader. Getting this wrong does
	 *                           not fail — it silently mis-quantises the BV tree, so findNearestPoly
	 *                           starts missing polygons it should find.
	 *  @param InMaxSearchNodes  dtNavMeshQuery::init's maxNodes. Limits: 0 < value <= 65536
	 *                           (DetourNavMeshQuery.h:356). Asserted, not clamped.
	 *  @param OutDetourStatus   Raw dtStatus from whichever init failed, 0 on success. uint32 rather
	 *                           than dtStatus to keep this header Detour-free; dtStatus is an
	 *                           unsigned int typedef in Detour/DetourStatus.h.
	 *  @return                  A valid handle, or an empty one — always check IsValid().
	 */
	static FTheatreNavMeshHandle CreateSingleTile(
		unsigned char* InNavData,
		int32 InNavDataBytes,
		const FTheatreNavAgentParams& InAgent,
		double InCellSizeCm,
		int32 InMaxSearchNodes,
		uint32& OutDetourStatus);

	/** True iff both mesh and query are live. CreateSingleTile cannot produce a half-built handle. */
	bool IsValid() const { return NavMesh != nullptr && NavQuery != nullptr; }

	/** Frees both and returns to empty. Safe on an already-empty handle. */
	void Reset();

	/** Non-owning, valid only while this handle is. Dereferencing needs a Detour include, so in
	 *  practice only Private/Blocking/ can use these. */
	dtNavMesh* GetNavMesh() const { return NavMesh; }
	dtNavMeshQuery* GetQuery() const { return NavQuery; }

	/** Byte size of the tile buffer the mesh owns. Diagnostic only — feeds
	 *  FTheatreBakeReport::NavMeshDataBytes. */
	int32 GetNavDataBytes() const { return NavDataBytes; }

private:
	dtNavMesh* NavMesh = nullptr;
	dtNavMeshQuery* NavQuery = nullptr;
	int32 NavDataBytes = 0;
};
