// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

#include "Blocking/TheatreNavAction.h"
#include "Blocking/TheatreNavMeshHandle.h"
#include "Blocking/TheatreNavTypes.h"

/**
 *  Sub-step 5 — snap the marks, solve the path, straighten it into waypoints.
 *
 *  The result is TWO-STATE, never three (ADR 33 D9, brief amendment A6, lead-ratified 2026-08-25): a
 *  path, or an infeasibility report naming which mark failed and why. There is no third "relocated the
 *  mark to somewhere reachable" outcome — ADR 26 is dead for v1 and GetReachableCandidatesNear,
 *  score_mark_candidates.py and bUsedAlternative must not be built.
 *
 *  UE's Detour query API diverges from upstream in ways the upstream docs will not tell you:
 *   - findPath takes a UE-only `costLimit` and returns into a `dtQueryResult&`, not upstream's
 *     (dtPolyRef* path, int* pathCount, int maxPath).
 *   - findStraightPath likewise fills a `dtQueryResult&`.
 *   - dtQueryResult's mutators are protected with dtNavMeshQuery as a friend, so it is read-only to
 *     callers: size(), getRef(i), getPos(i), getFlag(i), getCost(i).
 */
namespace TheatreNavQuery
{
	/** Result of one solve. Populated on success AND on infeasibility — the reason is the deliverable
	 *  in the second case, so it is never left empty. */
	struct FTheatreNavPath
	{
		/** UE world space, cm. First point is the snapped start, last is the snapped goal. Empty on
		 *  failure. These are the SNAPPED positions, not the requested marks — see SnapDistances. */
		TArray<FVector> WaypointsUE;

		/** What the character does on arrival at each waypoint, EXACTLY PARALLEL to WaypointsUE.
		 *
		 *  Almost every entry is a default no-op; the interesting ones came off an authored mark. Kept
		 *  as a separate array rather than a struct-of-both because WaypointsUE is read as a bare
		 *  position list by the formation pass, the OBJ dump, the drawer and the follower, and none of
		 *  those should have to know this exists.
		 *
		 *  THE PAIRING IS THE WHOLE POINT. Mutate through AddWaypoint/InsertWaypoint/RemoveWaypointAt,
		 *  or call SyncActionsToWaypoints after filling WaypointsUE in bulk. A bare WaypointsUE.Insert
		 *  leaves this array one short and every action after the insert point then belongs to the
		 *  wrong waypoint — silently, because the path still solves and still validates. That is the
		 *  2026-09-21 F6 defect exactly, and it cost a run to find the first time. */
		TArray<FTheatreNavAction> WaypointActions;

		/** How far each mark had to move to land on the navmesh, in cm: [0] start, [1] goal.
		 *
		 *  Reported because a mark that snapped 300cm sideways produced a path the director did not
		 *  ask for, and a solve that silently relocates a mark is exactly what A6 forbids. The caller
		 *  enforces the tolerance; this only measures it. */
		double SnapDistanceCm[2] = { 0.0, 0.0 };

		/** Sum of Detour's polygon traversal costs. Diagnostic; not a distance. */
		double TotalCost = 0.0;

		/** Polygon corridor length before string-pulling. A corridor of 1 with two distinct marks means
		 *  both snapped into the same polygon — the path is a straight line and the navmesh told us
		 *  nothing. */
		int32 CorridorPolyCount = 0;

		bool IsValid() const { return WaypointsUE.Num() >= 2; }

		// ---- paired mutators. Use these, not WaypointsUE directly. ------------------------------

		void AddWaypoint(const FVector& InPointUE, const FTheatreNavAction& InAction = FTheatreNavAction())
		{
			WaypointsUE.Add(InPointUE);
			WaypointActions.Add(InAction);
		}

		void InsertWaypoint(int32 InIndex, const FVector& InPointUE,
			const FTheatreNavAction& InAction = FTheatreNavAction())
		{
			WaypointsUE.Insert(InPointUE, InIndex);
			WaypointActions.Insert(InAction, InIndex);
		}

		void RemoveWaypointAt(int32 InIndex)
		{
			WaypointsUE.RemoveAt(InIndex);
			if (WaypointActions.IsValidIndex(InIndex))
			{
				WaypointActions.RemoveAt(InIndex);
			}
		}

		/** Resize the action array to match the waypoints, filling no-ops.
		 *
		 *  For the paths built in bulk — FindPath's string-pull output, the formation pass's rebuilt
		 *  polylines — where the positions arrive first and the actions are reattached afterwards.
		 *  Idempotent and cheap; call it rather than assuming. */
		void SyncActionsToWaypoints()
		{
			WaypointActions.SetNum(WaypointsUE.Num());
		}

		bool AreActionsAligned() const { return WaypointActions.Num() == WaypointsUE.Num(); }

		/** Action at an index, or a no-op if the arrays ever drift.
		 *
		 *  Returns a no-op rather than asserting because the consumer is a driver ticking in an editor
		 *  world: the honest failure there is a character that does not pause, reported by the caller's
		 *  own alignment check, not an editor that dies mid-drive. */
		const FTheatreNavAction& ActionAt(int32 InIndex) const
		{
			static const FTheatreNavAction NoOp;
			return WaypointActions.IsValidIndex(InIndex) ? WaypointActions[InIndex] : NoOp;
		}

		/** True if any waypoint carries an authored instruction. Lets the drive skip the whole
		 *  hold/turn state machine on a path that has none. */
		bool HasAuthoredActions() const
		{
			for (const FTheatreNavAction& Action : WaypointActions)
			{
				if (Action.bAuthored)
				{
					return true;
				}
			}
			return false;
		}

		/** Straight-line total through the waypoints, cm. Compare against the mark separation to see
		 *  how far the character is being made to detour. */
		double GetPathLengthCm() const
		{
			double Length = 0.0;
			for (int32 Index = 1; Index < WaypointsUE.Num(); ++Index)
			{
				Length += FVector::Dist(WaypointsUE[Index - 1], WaypointsUE[Index]);
			}
			return Length;
		}
	};

	/**
	 *  Snap tolerances, DERIVED rather than chosen.
	 *
	 *  The horizontal one is not a preference: rcErodeWalkableArea insets the navmesh from every
	 *  obstacle boundary by ceil(agentRadius / cs) CELLS, so a mark placed legitimately against a wall
	 *  is that far from the navmesh edge BY CONSTRUCTION. Anything tighter refuses correctly-placed
	 *  marks; anything looser starts pulling marks off the surface they were authored on. At radius 34
	 *  and cs 10 that is 40cm, not 34 — the cell quantisation is part of the inset and has to be part
	 *  of the tolerance.
	 *
	 *  The vertical one is one agent step. If a mark is within a step of the surface it is standing on
	 *  it, and if it is further it is somewhere else — the same reasoning that bounds the D11 fuse
	 *  tolerance. The previous 300cm was invented, and it let a mark 274cm above the ground latch onto
	 *  a scrap of cliff and report success, which is mark relocation by the back door (brief A6).
	 *
	 *  The snapped position is the closest point on the nearest polygon, which is what
	 *  findNearestPoly's nearestPt already returns — no extra search is performed, and none should be.
	 *  A horizontal SEARCH for somewhere better is the door A6 closed; taking the nearest point on a
	 *  surface the mark is already touching is not.
	 */
	THEATRE_API double DeriveSnapExtentXYCm(double InAgentRadiusCm, double InCellSizeCm);
	THEATRE_API double DeriveSnapExtentZCm(double InAgentMaxClimbCm);

	/**
	 *  Solves a path between two UE-space marks over a live navmesh.
	 *
	 *  @param InHandle          A valid handle from sub-step 4.
	 *  @param InStartUE         Mark A, UE world space cm.
	 *  @param InGoalUE          Mark B.
	 *  @param InSnapExtentXYCm  Horizontal search radius for snapping. See the constants above before
	 *                           raising it.
	 *  @param InSnapExtentZCm   Vertical search radius.
	 *  @param OutPath           Waypoints on success; empty on infeasibility.
	 *  @param OutReport         QuerySeconds always; FailureReason is StartOffNavMesh / GoalOffNavMesh /
	 *                           NoRouteFound and Message names the mark and the distance searched.
	 *  @return                  true only for a COMPLETE path. A Detour partial result is a failure
	 *                           here, not a success — see the .cpp.
	 */
	/**
	 *  Is this point on the navmesh, and where exactly?
	 *
	 *  The same findNearestPoly + zero-ref check FindPath's mark snapping uses, exposed so a
	 *  post-process can test a point it INVENTED — a pushed waypoint, a formation offset — without
	 *  re-implementing the trap. findNearestPoly returns DT_SUCCESS with a ZERO polyRef when it finds
	 *  nothing, and a bare dtStatusSucceed() check passes that straight through.
	 */
	THEATRE_API bool SnapPointToNavMesh(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InPointUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm,
		FVector& OutSnappedUE);

	/**
	 *  Does a straight move from A to B stay on the navmesh? dtNavMeshQuery::raycast.
	 *
	 *  ADR 35 D5's primitive. EVERY geometric edit a post-process makes must pass this before it is
	 *  emitted: moving a waypoint moves the LINE either side of it, and a waypoint that is itself on
	 *  the mesh can still have pulled its segment through a wall. Two valid endpoints do not imply a
	 *  valid segment, and that is the entire failure class this exists to exclude.
	 */
	THEATRE_API bool IsSegmentWalkable(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InFromUE,
		const FVector& InToUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm);

	/**
	 *  Distance from a point to the nearest navmesh boundary, in UE cm. dtNavMeshQuery::findDistanceToWall.
	 *
	 *  ADR 35 D2/D3's primitive, and read the units carefully: the navmesh boundary is ALREADY inset
	 *  from the true obstacle by the erosion, ceil(AgentRadius/CellSize)*CellSize — 40cm at radius 34
	 *  and cell 10. So a clearance of C here means the capsule passes C + 40cm from the obstacle
	 *  SURFACE. D3's comfort margin is expressed in that same post-erosion quantity, which is why it
	 *  is directly interpretable as "how far from the rock does the character walk".
	 *
	 *  @return false when the point is not on the navmesh at all — which is NOT clearance zero, and
	 *          must not be collapsed into it by the caller.
	 */
	THEATRE_API bool GetBoundaryClearanceCm(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InPointUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm,
		double InMaxRadiusCm,
		double& OutClearanceCm);

	THEATRE_API bool FindPath(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InStartUE,
		const FVector& InGoalUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm,
		FTheatreNavPath& OutPath,
		FTheatreBakeReport& OutReport);
}
