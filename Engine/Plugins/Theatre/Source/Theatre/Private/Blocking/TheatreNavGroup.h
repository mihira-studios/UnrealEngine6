// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreNavGroup — the FORMATION measurement, and only the measurement.
//
// ONE QUESTION: when N characters walk the same corner, do their independently-solved
// paths converge onto the same waypoint, and how far does the group's lateral spread
// collapse when they do?
//
// This is the baseline instrument for ADR 35's unbuilt D2, and for the formation work
// that sits on top of it. It CHANGES NOTHING about how paths are solved — every path
// here comes out of the same TheatreNavQuery::FindPath the shipped code already calls.
// It exists so the defect is MEASURED before it is fixed, because a formation fix whose
// baseline was never recorded cannot be shown to have improved anything.
//
// WHY A GROUP COMMAND AT ALL, rather than three Theatre.NavProbe runs.
// Theatre.NavProbe bakes a navmesh per call, over MakeSearchBox(start, goal, margin).
// Three agents with three different mark pairs therefore get three DIFFERENT navmeshes,
// and any difference between their paths is then ambiguous between "the marks differ"
// and "the navmesh differs". That ambiguity is fatal to this specific measurement.
// So: ONE bake over the union of every mark, ONE Detour navmesh, N queries against it.
// Path differences are attributable to the marks alone, by construction.
//
// WHAT IT DELIBERATELY DOES NOT DO.
//   - It does not drive anything. Convergence is a property of the SOLVE; you do not
//     need an actor, an AnimBP, or motion matching to measure it. Theatre.NavDrive
//     remains the single-agent drive spike and is unchanged.
//   - It does not push, merge, or smooth waypoints. ADR 35 D2/D4/D5 are unbuilt and this
//     file must not quietly become them — a baseline that already applies the fix is not
//     a baseline.
//
// WORKFLOW:
//     Theatre.NavGroupClear
//     Theatre.NavGroupAdd <sx> <sy> <sz> <gx> <gy> <gz>      (once per character)
//     Theatre.NavGroupList
//     Theatre.NavGroupSolve
//
// INSTRUMENTATION IS LOG + OBJ, per ADR 33 D7 — "show Navigation" is a no-op outside PIE
// and PersistentLineBatcher is unconfirmed in Theatre.exe, so the file on disk IS the
// instrument. Every agent's path ribbon shares the run stem, so all N plus the soup and
// the navmesh load into one Maya scene and line up with no coordinate conversion.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreNavGroup
{
	/** Theatre.NavGroupAdd <sx> <sy> <sz> <gx> <gy> <gz> — append one character to the roster. */
	void RunNavGroupAdd(const TArray<FString>& Args);

	/** Theatre.NavGroupClear — empty the roster. */
	void RunNavGroupClear(const TArray<FString>& Args);

	/** Theatre.NavGroupList — log the roster without solving. */
	void RunNavGroupList(const TArray<FString>& Args);

	/** Theatre.NavDeferred <DelaySeconds> <command...> — run a console command after a delay, so an
	 *  unattended -ExecCmds run can wait for the USD stage to finish spawning actors. */
	void RunNavDeferred(const TArray<FString>& Args);

	/** Theatre.NavGroupClearDraw — remove the persistent debug lines the solve drew. */
	void RunNavGroupClearDraw(const TArray<FString>& Args);

	/** Theatre.NavGroupDrive [AcceptanceRadiusCm] — spawn one proxy per solved character and drive
	 *  them ALL AT ONCE, logging the group's cross-track width over time. Run NavGroupSolve first. */
	void RunNavGroupDrive(const TArray<FString>& Args);

	/** Cancels an in-flight group drive and tears down its tick instrument. Safe when idle. */
	void AbortGroupDrive();

	/** Theatre.NavMarkAdd <characterIndex> <start|goal> <x> <y> <z> — create or MOVE a mark actor.
	 *  Create-or-update rather than always-create: a duplicate mark is invisible in a shell with no
	 *  outliner, and NavGroupFromWorld would then refuse the roster over a mark nobody can see. */
	void RunNavMarkAdd(const TArray<FString>& Args);

	/** Theatre.NavMarkFromPrim <characterIndex> <start|goal> <primPath> [dx] [dy] [dz] — place a mark
	 *  at a USD prim's generated component, plus an optional offset. */
	void RunNavMarkFromPrim(const TArray<FString>& Args);

	/** Theatre.NavMarkNudge <characterIndex> <start|goal> <dx> <dy> <dz> — relative move. */
	void RunNavMarkNudge(const TArray<FString>& Args);

	/** Theatre.NavMarkAction <characterIndex> <start|goal|viaN> <holdSeconds>
	 *  [travel | arrow <yawDeg> | rel <deltaDeg>] [turnfirst] - author what the character
	 *  does on arrival. The only way to set a hold or a turn in a shell with no details
	 *  panel, and therefore the only way an unattended -ExecCmds run can author one. */
	void RunNavMarkAction(const TArray<FString>& Args);

	/** Theatre.NavMarkList — log every mark as a replayable NavMarkAdd line. */
	void RunNavMarkList(const TArray<FString>& Args);

	/** Theatre.NavMarkClear — destroy every mark actor. Does not touch the roster. */
	void RunNavMarkClear(const TArray<FString>& Args);

	/** Theatre.NavGroupFromWorld — build the roster from ATheatreNavMark actors placed in the world.
	 *  Marks pair by CharacterIndex; exactly one Start and one Goal each. Refuses without changing
	 *  the roster if any pair is malformed. */
	void RunNavGroupFromWorld(const TArray<FString>& Args);

	/** Theatre.NavGroupStash <index> � hand one solved character's path to Theatre.NavDrive. */
	void RunNavGroupStash(const TArray<FString>& Args);

	/**
	 * Theatre.NavGroupSolve [ObjPath]
	 *
	 * One bake over the union of every rostered mark, one Detour navmesh, one FindPath per
	 * character. Logs the per-path report, the pairwise shared-waypoint census, and the
	 * spread-versus-arc-length profile. Dumps soup, navmesh and one path ribbon per character.
	 *
	 * Stashes character 0's path for Theatre.NavDrive, so the existing single-agent drive
	 * still has something to consume after a group solve.
	 */
	void RunNavGroupSolve(const TArray<FString>& Args);
}
