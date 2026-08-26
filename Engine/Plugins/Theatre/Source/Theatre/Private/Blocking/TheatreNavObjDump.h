// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

struct FTheatreNavTriSoup;

/**
 *  Wavefront OBJ writer for nav-pipeline intermediates.
 *
 *  This is MANDATORY tooling, not a convenience — ADR 33 D7. Two facts force it:
 *    - `"show Navigation"` is a no-op outside PIE *everywhere in the engine* (ADR 30 failure mode 5);
 *      it routes only through UGameViewportClient::Exec_Runtime, which does not exist for a plain
 *      editor world.
 *    - The fallback, PersistentLineBatcher, is unconfirmed in Theatre.exe (ADR 30 open item 4).
 *
 *  So the normal way to look at a navmesh is unavailable and the fallback is unproven. A file on disk
 *  costs ~40 lines, depends on no UE rendering path, opens in Maya beside the exported scene, and can
 *  be diffed between runs. For a pipeline whose entire justification for existing is observability
 *  (ADR 30 D10), that is the stronger instrument.
 *
 *  Output is UE world space, matching FTheatreNavTriSoup's contract — so it lines up with the set as
 *  authored, with no mental coordinate conversion at the point where you are trying to answer
 *  "is the walkable surface where the floor is".
 */
namespace TheatreNavObjDump
{
	/**
	 *  Writes a soup as OBJ. One `o` group per source span, named by prim path where known, so a
	 *  single suspect prim can be isolated in the viewer instead of eyeballed inside a merged mesh.
	 *
	 *  @param InFilePath  Absolute path. Parent directories are created if missing.
	 *  @return true on success; logs and returns false otherwise. Never asserts — a failed dump must
	 *          not take down a solve that is otherwise fine.
	 */
	bool WriteSoup(const FTheatreNavTriSoup& InSoup, const FString& InFilePath);

	/**
	 *  Writes an arbitrary triangle list, for stages that have no soup — notably the Recast poly mesh
	 *  in sub-step 3, converted back to UE space by the caller.
	 *
	 *  @param InVerts    World-space vertices.
	 *  @param InIndices  3 per triangle, indices into InVerts.
	 */
	bool WriteTriangles(
		const TArray<FVector>& InVerts,
		const TArray<int32>& InIndices,
		const FString& InFilePath,
		const FString& InObjectName = TEXT("mesh"));

	/**
	 *  Writes a waypoint polyline as VIEWABLE GEOMETRY: a flat ribbon along each segment plus a square
	 *  marker at each waypoint.
	 *
	 *  Not an OBJ `l` polyline, deliberately. OBJ does define line elements, but importer support is
	 *  inconsistent — Maya in particular may drop them or turn them into curves on a separate node —
	 *  and a debug artefact that silently imports as nothing is worse than no artefact. Triangles
	 *  import everywhere.
	 *
	 *  Raised by InZOffsetCm so it does not z-fight with the navmesh it is meant to be inspected
	 *  against. The markers are wider than the ribbon so the waypoint COUNT is readable at a glance,
	 *  which is the thing worth seeing: two waypoints over a corridor of eleven polygons means the path
	 *  is a straight line and the navmesh routed around nothing.
	 *
	 *  @param InPointsUE   Waypoints in UE world space, in order. Fewer than 2 is refused.
	 *  @param InWidthCm    Ribbon width. Markers are drawn at 3x this.
	 *  @param InZOffsetCm  Vertical lift above the waypoints.
	 */
	bool WritePathRibbon(
		const TArray<FVector>& InPointsUE,
		double InWidthCm,
		double InZOffsetCm,
		const FString& InFilePath);
}
