// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreGenAnimSolveWorld - the WORLD-FACING half of the GenAnimTake timing solve (doc 53 S11), extracted
// verbatim from TheatreGenAnimSolveSpike.cpp so the production baker and Theatre.GenAnim.SolveSpike run the
// SAME navmesh bake, the same per-leg FindPath stitching and the same CVar reads (OD6). The pure core stays in
// TheatreGenAnimSolver::Solve; this file owns everything CVar-shaped or navmesh-shaped:
//   1. ONE navmesh bake over the union of every mark (Theatre.Nav.Agent* / XYMarginCm / CellSizeCm / ...),
//      the same bake shape as TheatreNavGroup::RunNavGroupSolve and TheatreNavHarness::RunNavProbe.
//   2. Mark-to-mark FindPath, stitched exactly as TheatreNavGroup::SolveAgentRoute stitches its own legs.
//   3. The measured gait table (read once from UTheatreNavDriverComponent's statics), Theatre.Nav.Corner.*,
//      and the standing-turn rate handed to the pure solver.
// Nothing here logs: every result and failure comes back in FWorldSolveOutput for the caller's own category.
//
// Doc 89a slice X4 - TRAVERSALS (vault / hurdle / mantle / climb on a Route leg). A leg that carries a VALID traversal is stitched
// as: navmesh path to the take-off -> the clip segment take-off -> landing (straight, NO navmesh query: it goes through / over the
// box) -> navmesh path from the landing to the next mark (vault / hurdle: the obstacle mark O is crossed MID-CLIP and is never a
// path query's endpoint, so it is never snapped) or a straight walk on the top from the landing to O (mantle / climb; none when the
// clip lands at or past O - lead ruling 2026-10-13, the landing IS O's arrival: FTraversalLeg::bLandingIsArrival). The build
// keeps the walkable patch of every mark, take-off and landing (FRecastBuildParams::ExtraAnchorsUE). Everything is entered ONLY
// when a caller passes traversals / extra anchors: with none, the original stitch and the original two-anchor build run, byte for
// byte (GenAnim and every no-event Route take).
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreNavMeshHandle.h"

class UWorld;

namespace TheatreGenAnimSolveWorld
{
	/**
	 * Doc 95 "As built (arrive facing + proposal victim)": an IMPLICIT approach point on the leg into ToMarkIndex - never a mark (no
	 * action, no hold, nothing stored). The leg is pathed (previous mark) -> ViaUE on the navmesh, then ViaUE -> the mark must be ONE
	 * straight walkable segment, so the character walks the last stretch already heading the way the mark wants it to face (the
	 * driver faces its velocity). ViaUE is an ordinary interior path vertex: the corner rounding fillets it like any other. NOT used -
	 * the leg pathed exactly as without it, the reason in FLegApproachOutcome::WhyNot - when the navmesh moves ViaUE more than
	 * MaxSnapCm (2D), the straight is not one walkable segment, the walk would turn more than MaxCornerDeg at ViaUE, or the leg is not a
	 * plain navmesh walk (it carries a traversal, starts from a landing, or is a straight walk on a top). The defaults below are only
	 * defaults: the caller (TheatreFightPairs::MakeContactApproach) sets them from TheatreFight's constants.
	 */
	struct FLegApproach
	{
		int32 ToMarkIndex = INDEX_NONE;
		FVector ViaUE = FVector::ZeroVector;
		double MaxSnapCm = 10.0;
		double MaxCornerDeg = 135.0;
	};

	/** What happened to one FLegApproach (parallel to the approaches passed in). */
	struct FLegApproachOutcome
	{
		int32 ToMarkIndex = INDEX_NONE;
		bool bUsed = false;
		/** Empty when used; else one plain sentence. */
		FString WhyNot;
		/** The navmesh's snap of ViaUE (the vertex the path really turns at) and how far it moved (2D cm); 0 when never queried. */
		FVector ViaSnappedUE = FVector::ZeroVector;
		double SnapCm = 0.0;
		/** The planar turn the walk makes at the approach point (deg); 0 when never measured. */
		double CornerDeg = 0.0;
	};

	struct FWorldSolveOutput
	{
		bool bOk = false;

		/** On failure: "agent" / "gather" / "recast" / "detour" / "route" / "solve" - the stage that refused. */
		FString FailedStage;
		/** On failure: the stage's own message (for "solve", see Solved.Warnings). */
		FString Message;

		/** The union box the navmesh was baked over. */
		FBox SearchBox = FBox(ForceInit);

		int32 TrianglesGathered = 0;

		/** The stitched navmesh polyline and, parallel to the marks, each mark's index into it. */
		TArray<FVector> PathedPoints;
		TArray<int32> MarkWaypointIndex;
		/** Doc 94 S4: the walkable radius per pathed point Solve() was called with (TheatreNavCornerRounding::FindMaxWalkableRadii), kept
		 *  so the arrive-with re-time (TheatreRouteSync) solves on the same corners. A copy: nothing reads it on the GenAnim path. */
		TArray<float> MaxWalkableRadiusCm;

		/** Exactly what Solve() was called with (the gait table, corner settings, start yaw, turn rate). */
		TheatreGenAnimSolver::FSolveParams Params;
		int32 GaitStyleIndex = 0;
		/** Doc 129 ("Loosen a group", Route characters only): the take's pace, and the STOCK gait table Params.Gaits was paced from
		 *  (TheatreRouteSync::PacedGaitTable). Both unset on every solve without a pace - Params.Gaits is then the stock table, untouched. */
		TOptional<double> PacePercent;
		TOptional<TheatreGenAnimSolver::FGaitTable> StockGaits;

		TheatreGenAnimSolver::FSolveResult Solved;

		/** Doc 89a X4: when the stitch failed because of one traversal (its approach to the take-off or its walk on from the landing),
		 *  its index into the traversals passed in; INDEX_NONE otherwise. */
		int32 FailedTraversalIndex = INDEX_NONE;
		/** Per traversal passed in (empty without): how far the navmesh query moved the take-off / landing when it snapped them (3D
		 *  cm). The stitched path keeps the EXACT crossing points; these are information. */
		TArray<double> TakeOffSnapCm;
		TArray<double> LandingSnapCm;
		/** Doc 95 (arrive facing): per approach passed in (empty without), what the stitch did with it. */
		TArray<FLegApproachOutcome> Approaches;
	};

	/**
	 * One traversal on a Route leg, as the planner stitches it (doc 89a section 3.3). UE world, cm, cm/s, seconds. The take-off and
	 * landing come from TheatreRouteCrossing::PlaceTakeOffAndLanding; the clip numbers from TheatreBeatClips (see TheatreRouteTraversal).
	 * Becomes one TheatreGenAnimSolver::FTraversalPieceInput (same field meanings), with the stitched indices filled in.
	 */
	struct FTraversalLeg
	{
		/** The obstacle mark O: the take-off is on the leg INTO it. */
		int32 ToMarkIndex = INDEX_NONE;
		/** Vault / hurdle: O is a pass-through mark crossed mid-clip, the landing is on the leg OUT of it. Mantle / climb: false - the
		 *  clip ends on the top, then a straight walk on the top to O (unless bLandingIsArrival). */
		bool bStraddlesMark = false;
		/** Mantle / climb only (lead ruling 2026-10-13, "yes, treat landing as arrival"): the clip lands at or past O along the crossing
		 *  (TheatreRouteCrossing::FCrossingResult::Arrival, decided ONCE there): the landing IS O's arrival - no walk on the top, O's
		 *  waypoint is the landing and a leg out of O starts there. False = today's forward walk landing -> O. Ignored on a straddle. */
		bool bLandingIsArrival = false;
		FVector TakeOffUE = FVector::ZeroVector;
		FVector LandingUE = FVector::ZeroVector;
		double SecondsToLedge = 0.0;
		double SecondsToHandBack = 0.0;
		double EntrySpeedCmS = 0.0;
		double ExitSpeedCmS = 0.0;
		/** 0 walk / 1 run / 2 sprint, or INDEX_NONE (a "stand" / "any" clip). */
		int32 ClipGaitIndex = INDEX_NONE;
		FString Label;
		/** Doc 91 step 3: a JUMP / DROP (TheatreRouteJump::ResolveJumpLeg) on the leg into ToMarkIndex - never straddling. Differs from a
		 *  mantle in three places: the walk to the take-off may be a straight segment on a top with no navmesh left; a landing SHORT of
		 *  the mark walks on to it by a navmesh query (a drop lands on open ground, not on a top's footprint); and the no-climb-down
		 *  refusal is skipped for the leg out of a top that carries a jump (the jump IS the way down). */
		bool bJump = false;
		/** Route-baker/10 - a jump's RUN-UP (TheatreRouteJump RUNUP / SHORT; 0 = none, every clip and every other jump): the stitch puts an
		 *  EXACT point RunUpLengthCm back along the approach path from the take-off (or at the approach's first point when the path is
		 *  shorter) and the piece carries it (TheatreGenAnimSolver::FTraversalPieceInput::RunUpStartWaypointIndex) with the run-up's top
		 *  speed, accel and gait. */
		double RunUpSpeedCmS = 0.0;
		double RunUpAccelCmS2 = 0.0;
		int32 RunUpGaitIndex = INDEX_NONE;
		double RunUpLengthCm = 0.0;
		/** Route-baker/10 - the RUN-OFF after the touchdown (lead "Run it off"; 0 = none): copied onto the piece as is
		 *  (TheatreGenAnimSolver::FTraversalPieceInput::RunOffDecelCmS2 / RunOffGaitIndex; ExitSpeedCmS is the landing speed). */
		double RunOffDecelCmS2 = 0.0;
		int32 RunOffGaitIndex = INDEX_NONE;
	};

	/** Doc 91 step 1/3: the step height the stitch uses to tell "the navmesh snapped this point to another surface" (= TheatreRouteDetect::
	 *  GStepUpCm; repeated here so this file stays free of the detector). */
	inline constexpr double GStitchStepCm = 45.0;

	/** One navmesh path query From -> To. OutPoints are the SNAPPED waypoints (first = From's snap, last = To's). False + OutError. */
	using FLegPathFinder = TFunctionRef<bool(const FVector& From, const FVector& To, TArray<FVector>& OutPoints, FString& OutError)>;

	struct FTraversalStitch
	{
		bool bOk = false;
		FString Message;
		/** The traversal the failure belongs to (see FWorldSolveOutput::FailedTraversalIndex), else INDEX_NONE ... */
		int32 FailedTraversal = INDEX_NONE;
		/** ... and whether it was the walk on FROM its landing (true) or the walk TO its take-off (false). */
		bool bFailedFromLanding = false;
		/** Review fix 5: the stitch failed on a leg whose IGNORED traversal it needed (RefusedLegInto): that leg's mark; else INDEX_NONE. */
		int32 FailedRefusedMark = INDEX_NONE;
		TArray<FVector> Points;
		TArray<int32> MarkWaypointIndex;
		/** Parallel to the traversals: the solver's pieces with TakeOffWaypointIndex / LandingWaypointIndex set into Points. */
		TArray<TheatreGenAnimSolver::FTraversalPieceInput> Pieces;
		TArray<double> TakeOffSnapCm;
		TArray<double> LandingSnapCm;
		/** Doc 95 (arrive facing): per approach passed in (empty without), what the stitch did with it. */
		TArray<FLegApproachOutcome> Approaches;
	};

	/**
	 * PURE (the path queries are injected): the stitch with traversals (see the file header). Every leg no traversal touches is
	 * stitched exactly as the plain stitch does (one query mark -> mark; the first leg keeps its snapped start, later legs drop their
	 * leading point; points within 1 cm in 2D replace the previous point). A traversal's take-off, landing and (vault / hurdle) its
	 * obstacle mark go into the path as EXACT points - the take-off replaces the approach query's snapped end. Refused (bOk false):
	 * a traversal on a missing leg, two on one leg, a straddle with no leg out, and - "no way down" - a leg that leaves a mantle /
	 * climb mark on the top but whose query starts more than half the climb's height below the mark (the navmesh snapped it to the
	 * ground: leaving a top is not offered).
	 */
	FTraversalStitch StitchRouteWithTraversals(const TArray<FVector>& MarkLocations, TConstArrayView<FTraversalLeg> Traversals,
		FLegPathFinder FindLegPath, TConstArrayView<bool> StraightLegInto = TConstArrayView<bool>(),
		TConstArrayView<FString> RefusedLegInto = TConstArrayView<FString>(), TConstArrayView<FLegApproach> Approaches = TConstArrayView<FLegApproach>());
	// Approaches (doc 95, arrive facing): see FLegApproach; empty = the stitch every caller has always had. At most one per leg (the first).
	// RefusedLegInto (review fix 5, parallel to the marks or empty): a non-empty entry for mark I = the leg into I carries a traversal the
	// planner IGNORED that this leg cannot do without (a jump off a top: "<CODE>: <reason>"). The stitch then fails THAT leg with that
	// text (FailedRefusedMark = I) instead of the generic no-climb-down / navmesh message it would otherwise hit. FailedTraversal stays
	// INDEX_NONE: it indexes the USED pieces, and an ignored traversal is not one (the pre-flight would drop an unrelated piece).
	// StraightLegInto (doc 91 step 3, parallel to the marks or empty): a leg into mark I with true is walked as ONE straight segment
	// (no query) - a mark on the same small top as the leg's start, where erosion left no navmesh (TheatreRouteDetect::
	// FClimbDetection::bWalkStraightOnTop). Never set on a leg that carries a traversal.

	/**
	 * A navmesh built ONCE and solved on several times (doc 85: once per Route bake / preview, not once per timing pass). Move-only
	 * (it owns the Detour handle). Lives for one caller's scope only - never stored across ticks (ADR 33 D1: no cache, no dirty
	 * lifecycle). The build is anchored on START / GOAL (mark-anchored pruning), so every solve on it must keep those two locations.
	 */
	struct FWorldNavmesh
	{
		bool bOk = false;
		/** On failure: "input" / "agent" / "gather" / "recast" / "detour", and that stage's message - copied into a solve's output. */
		FString FailedStage;
		FString Message;
		FBox SearchBox = FBox(ForceInit);
		int32 TrianglesGathered = 0;
		FVector StartMarkUE = FVector::ZeroVector;
		FVector GoalMarkUE = FVector::ZeroVector;
		double SnapXY = 0.0;
		double SnapZ = 0.0;
		/** The build's report; each solve's route stitch starts from a copy of it, as the single-call path always did. */
		FTheatreBakeReport Report;
		FTheatreNavMeshHandle Handle;
		/** Doc 89a X4: the extra prune anchors this build kept (empty for every build without a traversal). */
		TArray<FVector> ExtraAnchorsUE;
	};

	/** Theatre.Nav.XYMarginCm (default 500): the margin every search box adds around the marks. */
	double ReadXYMarginCm();

	/**
	 * The union-of-marks box, XY margin and Z band from Theatre.Nav.XYMarginCm / ZBelowCm / ZAboveCm. ExtraXYMarginCm is added to the
	 * XY margin on every side (0 = the box GenAnim has always used, byte for byte).
	 */
	FBox ComputeSearchBox(const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double ExtraXYMarginCm = 0.0);

	/** Lead ruling (2026-10-12, CHECKPOINT route-editor-timing): run-up length = the gait's acceleration distance + 1.0 s at cruise. */
	inline constexpr double GRunUpCruiseSeconds = 1.0;

	/**
	 * How far a Route navmesh build is grown for run-ups (doc 85): the longest run-up the measured gait table allows, over BOTH styles
	 * and all three gaits, v^2 / (2 a) + v x GRunUpCruiseSeconds (Neutral sprint: 1236.6 cm), rounded UP to a whole number of navmesh
	 * cells (Theatre.Nav.CellSizeCm) so the voxel grid keeps its phase inside the old area. A leg-1 speed above the table can still run
	 * past it - the run-up planner must report that as "limited by the navmesh build area", never as a wall.
	 */
	double ComputeRunUpAreaGrowthCm();

	/** Gather + Recast + Detour over SearchBox, anchored on StartMarkUE / GoalMarkUE. Out.bOk false = Out.FailedStage / Out.Message.
	 *  ExtraAnchorsUE (doc 89a X4, Route takes with a traversal only): more points whose walkable patch the prune keeps; empty = the
	 *  build every caller has always had. */
	void BuildWorldNavmesh(UWorld* World, const FVector& StartMarkUE, const FVector& GoalMarkUE, const FBox& SearchBox, FWorldNavmesh& Out,
		TConstArrayView<FVector> ExtraAnchorsUE = TConstArrayView<FVector>());

	/** Doc 89a X4: the stitch alone on a built navmesh (no solve) - the planner's pre-flight that finds a traversal whose take-off or
	 *  landing cannot be walked to / from, so it can be dropped (INVALID) before the timing passes run. */
	void StitchOnBuiltNavmesh(const FWorldNavmesh& Nav, const TArray<FVector>& MarkLocations, TConstArrayView<FTraversalLeg> Traversals,
		FTraversalStitch& Out, TConstArrayView<bool> StraightLegInto = TConstArrayView<bool>(),
		TConstArrayView<FString> RefusedLegInto = TConstArrayView<FString>(), TConstArrayView<FLegApproach> Approaches = TConstArrayView<FLegApproach>());

	/**
	 * Path + solve on an already built navmesh. Refuses (FailedStage "input") when Marks' START / GOAL are not where Nav was anchored.
	 * Leg1StartSpeedCmS: TheatreGenAnimSolver::FSolveParams::Leg1StartSpeedCmS (0 = standing start, the only value used today).
	 * Traversals (doc 89a X4): empty = the plain stitch and a piece-free solve (every caller before X4, byte for byte); else
	 * StitchRouteWithTraversals and Out.Params.TraversalPieces parallel to Traversals (Out.Solved.TraversalPieces likewise). A stitch
	 * failure is FailedStage "route" with Out.FailedTraversalIndex naming the traversal it belongs to, if any.
	 */
	void SolveOnBuiltNavmesh(const FWorldNavmesh& Nav, const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double StartYawDeg,
		double TurnRateDegS, double Leg1StartSpeedCmS, FWorldSolveOutput& Out,
		TConstArrayView<FTraversalLeg> Traversals = TConstArrayView<FTraversalLeg>(), TConstArrayView<bool> StraightLegInto = TConstArrayView<bool>(),
		TConstArrayView<FString> RefusedLegInto = TConstArrayView<FString>(), bool bRouteAutoGaitCarry = false,
		TConstArrayView<FLegApproach> Approaches = TConstArrayView<FLegApproach>(), TOptional<double> PacePercent = TOptional<double>());
	// PacePercent (doc 129, Route characters only): set = Out.Params.Gaits is the take's paced table (TheatreRouteSync::PacedGaitTable of
	// the measured one) and Out.StockGaits / Out.PacePercent say so; unset = the measured table untouched (every other solve, byte for byte).
	// Approaches (doc 95, arrive facing; Route attackers only): see FLegApproach. Non-empty = the traversal stitch (identical to the plain
	// stitch on every leg without a traversal / approach) and Out.Approaches; empty = the solve every caller has always had, byte for byte.
	// bRouteAutoGaitCarry (route-baker/11): TheatreGenAnimSolver::FSolveParams::bAutoGaitCarriesThroughPass - true on Route solves only
	// (TheatreRouteTraversal::SolveRouteTake, the Route bake's re-run); false = the solve every GenAnim caller has always had.

	/**
	 * Bake + path + solve = BuildWorldNavmesh + SolveOnBuiltNavmesh (standing start). InTurnRateDegS is the standing-turn rate the
	 * character that will DRIVE this schedule actually has (the baker passes its proxy class's driver value; the spike passes the C++
	 * CDO's, as it always did). GenAnim bakes, the solve spike and every determinism re-run use this, exactly as before the split.
	 */
	void SolveOnWorldNavmesh(UWorld* World, const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double StartYawDeg,
		double TurnRateDegS, const FBox& SearchBox, FWorldSolveOutput& Out, bool bRouteAutoGaitCarry = false,
		TOptional<double> PacePercent = TOptional<double>());
}
