// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreNavDrive — Part 0a of the blocking build worklist (.crew/design/36).
//
// ONE QUESTION, AND ONLY ONE: does UPathFollowingComponent::RequestMove actually drive a
// Mover-based actor along a bare polyline FNavigationPath?
//
// ADR 32 D4 chose that mechanism and says plainly that it has ZERO PRODUCTION MILEAGE
// anywhere in the engine — the single whole-engine grep hit for the polyline constructor
// is Recast's own raycast path (RecastNavMesh.cpp:2497). Every guard in D4 was derived
// from a static read of engine source. It is mechanically legal and unproven.
//
// This spike exists so that fact is settled BEFORE the 2.7 GB proxy-animation payload
// lands (ADR 32 A1.1(ii)) and before any of Part 2 is built on top of it. It uses no GAS
// content, no UEFN_Mannequin, no AnimBP and no motion matching: a bare ATheatreCharacterProxy with
// the components it already ships with, driven along a path the nav solve already
// produces. If this does not work, Part 2's approach is wrong and we want to know now.
//
// WORKFLOW — two commands, deliberately:
//     Theatre.NavProbe <X0> <Y0> <Z0> <X1> <Y1> <Z1>     solve and inspect
//     Theatre.NavDrive [AcceptanceRadiusCm]              drive the path just solved
//
// Split rather than fused so the drive provably consumes THE SAME path the probe reported
// and dumped to OBJ. A NavDrive that re-solved could diverge from the probe on any CVar
// and then a movement failure would be uninterpretable — is the path different, or is the
// driving broken? This way there is exactly one path in play.
//
// INSTRUMENTATION IS LOG + FILE, NOT THE VIEWPORT. ADR 33 D7 already established that no
// navmesh debug-render path is confirmed working in Theatre.exe; the OBJ file IS the
// instrument. The traversed positions are dumped alongside the existing
// gather/navmesh/path triple in Saved/TheatreNav/ with the same stem convention, so all
// four load into one Maya scene.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreNavQuery
{
	struct FTheatreNavPath;
}

namespace TheatreNavDrive
{
	/**
	 * Stashes the path a NavProbe run just solved, so Theatre.NavDrive can consume exactly it.
	 * Called from RunNavProbe on success. Overwrites any previous stash.
	 */
	void StashSolvedPath(const TheatreNavQuery::FTheatreNavPath& InPath, const FVector& InStartMark, const FVector& InGoalMark);

	/**
	 * Theatre.NavDrive [AcceptanceRadiusCm]
	 *
	 * Drives a bare ATheatreCharacterProxy along the stashed path via UTheatrePathFollowingComponent,
	 * honouring all six of ADR 32 D4's hard requirements. Logs the status transitions and the
	 * OnRequestFinished result, and dumps the traversed positions to OBJ.
	 *
	 * AcceptanceRadiusCm defaults to 5 (matching TheatreWaypointTake.cpp:180's shipped value).
	 * Refuses, loudly, if no path has been stashed.
	 */
	void RunNavDrive(const TArray<FString>& Args);

	/** Cancels an in-flight drive and removes the tick instrument. Safe to call when idle. */
	void AbortActiveDrive();
}
