// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

#include "Blocking/TheatreNavMeshHandle.h"
#include "Blocking/TheatreNavRecast.h"
#include "Blocking/TheatreNavTypes.h"

/**
 *  Sub-step 4 — Recast poly mesh to a live Detour navmesh.
 *
 *  Deliberately its own module rather than an extra function on TheatreNavRecast: FRecastBuild owns the
 *  RECAST side and FTheatreNavMeshHandle owns the DETOUR side, and dtCreateNavMeshData is the one call
 *  that needs both alive at once. Keeping them separate is what lets the Recast intermediates be freed
 *  the moment the tile buffer exists, instead of living as long as the navmesh.
 *
 *  Ownership of the tile buffer is the hazard here and it is already solved: FTheatreNavMeshHandle::
 *  CreateSingleTile takes the dtCreateNavMeshData output UNCONDITIONALLY — freeing it itself on any
 *  failure, handing it to DT_TILE_FREE_DATA on success. This module must therefore never free that
 *  buffer after passing it on, and never pass it on twice.
 */
namespace TheatreNavDetour
{
	/**
	 *  The flag bit set on every walkable polygon.
	 *
	 *  THIS IS NOT OPTIONAL AND IT IS THE SINGLE EASIEST WAY TO GET A NAVMESH THAT SILENTLY FINDS NO
	 *  PATHS. dtQueryFilter::passFilter requires `(poly->flags & m_includeFlags) != 0`
	 *  (DetourNavMeshQuery.h:113) and dtQueryFilterData defaults m_includeFlags to 0xffff with
	 *  m_excludeFlags 0 (DetourNavMeshQuery.cpp:70). rcBuildPolyMesh leaves rcPolyMesh::flags ZEROED,
	 *  and 0 & 0xffff == 0, so an unflagged polygon fails every default filter. The navmesh builds,
	 *  reports a healthy polygon count, loads, renders — and findPath returns nothing, with no error
	 *  anywhere.
	 *
	 *  Epic does the same thing via a per-area flag table (RecastNavMeshGenerator.cpp:4400). One bit is
	 *  enough here because ADR 33's v1 has exactly two areas, walkable and null.
	 */
	constexpr uint16 WalkablePolyFlag = 0x01;

	/** Search-node budget for dtNavMeshQuery::init. Detour's own limit is (0, 65536]; 2048 is ample for
	 *  a single tile over a 3-5 second hop and is asserted rather than clamped by CreateSingleTile. */
	constexpr int32 DefaultMaxSearchNodes = 2048;

	/**
	 *  Builds the Detour tile and initialises a navmesh + query over it.
	 *
	 *  @param InBuild            A successful Recast build. Its poly mesh is the input; it is not
	 *                            modified except for the polygon FLAGS, which this fills in (see
	 *                            WalkablePolyFlag) because rcBuildPolyMesh does not.
	 *  @param InAgent            Agent dimensions. Detour wants these in WORLD units, not cells —
	 *                            unlike rcConfig, which wants cells for the same quantities.
	 *  @param InCellSizeCm       Must be the same cs the poly mesh was built with.
	 *  @param InCellHeightCm     Must be the same ch.
	 *  @param InMaxSearchNodes   dtNavMeshQuery::init's node budget.
	 *  @param OutHandle          Reset first, then populated on success.
	 *  @param OutReport          NavMeshDataBytes, DetourStatus and DetourSeconds are filled either
	 *                            way; Message is non-empty on failure, always.
	 */
	THEATRE_API bool BuildDetourNavMesh(
		const TheatreNavRecast::FRecastBuild& InBuild,
		const FTheatreNavAgentParams& InAgent,
		double InCellSizeCm,
		double InCellHeightCm,
		int32 InMaxSearchNodes,
		FTheatreNavMeshHandle& OutHandle,
		FTheatreBakeReport& OutReport);
}
