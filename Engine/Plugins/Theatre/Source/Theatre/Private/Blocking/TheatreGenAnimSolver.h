// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreGenAnimSolver — Phase D of TheatreGenAnimTake (doc 53 S11 / doc 51 rulings).
//
// THE PURE CORE. Everything in this file is CVar-free and UObject-free: Solve() takes an already-
// PATHED polyline (one caller-supplied navmesh solve per leg, stitched exactly as
// TheatreNavGroup::SolveAgentRoute stitches its own per-leg TheatreNavQuery::FindPath calls) plus a
// gait table the caller resolved once from UTheatreNavDriverComponent's measured statics. That is what
// makes this testable with IMPLEMENT_SIMPLE_AUTOMATION_TEST and no world: a test constructs marks and a
// straight-line "pathed" polyline by hand, and never touches Recast, Detour or an actor.
//
// The world-facing half — baking a navmesh over the union of the marks, calling
// TheatreNavQuery::FindPath leg by leg, and reading the CVars this core deliberately does not know
// about — lives in TheatreGenAnimSolveSpike.cpp (Theatre.GenAnim.SolveSpike), the thin wrapper.
//
// CONTRACT SUMMARY (doc 53 S11, doc 51 rulings — restated here because a pure-math file has to be
// readable without the design docs open):
//   - Leg i runs from mark i-1's DEPARTURE to mark i's ARRIVAL. Standing turns happen INSIDE the hold:
//     departure = arrival + max(hold, turnDuration); a turn longer than the hold extends it (warns).
//   - Travel blank -> the leg's gait at its natural cruise. Travel authored -> solve the cruise speed
//     so the trapezoidal accel/cruise/decel profile's TOTAL TIME equals the authored seconds — never
//     length/travel, which ignores the ramp.
//   - Gait "auto": blank travel -> Walk. Authored travel -> the gait the implied speed needs, staged
//     up (Walk -> Run -> Sprint) through the measured bands. Explicit gaits are honoured as given.
//   - STOP marks (hold>0 or turn!=0, interior) split velocity to exactly zero and stay SHARP — no
//     corner rounding. GOAL (last mark) is always a stop. PASS marks (everything else interior) are a
//     route hint: rounded, timed at closest approach, velocity carries through unchanged (see the
//     boundary-speed note on FLegInput below).
//   - PASS corner radius uses the SOLVED speed at the corner, not a flat cruise; rounding a corner
//     changes the leg's length, which can change the solved speed for an AUTHORED-travel leg — solved
//     by a bounded fixed-point iteration (see SolveInternal's pass loop).
//   - No arrive-together pacing. This solver has no notion of a formation; per-character only.
//   - Traversal clip pieces (FSolveParams::TraversalPieces, doc 89a): walk -> fixed clip -> walk inside one leg, or
//     straddling a PASS mark on the obstacle (the mark is crossed mid-clip); take-off and landing kept sharp. Off (empty)
//     by default; a leg no piece touches is solved exactly as before.
// =====================================================================================

#include "CoreMinimal.h"

#include "Blocking/TheatreNavAction.h"
#include "Blocking/TheatreNavCornerRounding.h"

namespace TheatreGenAnimSolver
{
	/** One row of the measured gait table — mirrors UTheatreNavDriverComponent::FGaitProfileRow so this
	 *  header stays free of any UObject include. The wrapper copies the three rows across once. */
	struct FGaitRow
	{
		FString Name;
		double NominalCruiseCmS = 0.0;
		double StartAccelCmS2 = 0.0;
		double StopDecelCmS2 = 0.0;
	};

	/** The measured table plus the classification band edges, exactly as the live driver resolves them
	 *  (Theatre.Nav.Gait.RunFromCmS / SprintFromCmS). Index 0 Walk, 1 Run, 2 Sprint throughout. */
	struct FGaitTable
	{
		FGaitRow Rows[3];
		double RunFromCmS = 0.0;
		double SprintFromCmS = 0.0;

		/** Which band a cruise speed falls in, using the SAME thresholds
		 *  UTheatreNavDriverComponent::GetGaitIndex uses live. */
		int32 ClassifySpeed(double InCruiseCmS) const
		{
			if (InCruiseCmS >= SprintFromCmS)
			{
				return 2;
			}
			if (InCruiseCmS >= RunFromCmS)
			{
				return 1;
			}
			return 0;
		}

		/** -1 = "auto" or unrecognised (caller stages). Case-insensitive. */
		int32 ParseGaitName(const FString& InName) const
		{
			if (InName.Equals(TEXT("walk"), ESearchCase::IgnoreCase)) return 0;
			if (InName.Equals(TEXT("run"), ESearchCase::IgnoreCase)) return 1;
			if (InName.Equals(TEXT("sprint"), ESearchCase::IgnoreCase)) return 2;
			return -1;
		}
	};

	enum class EMarkKind : uint8
	{
		Start,
		Pass,
		Stop,
		Goal
	};

	const TCHAR* LexToString(EMarkKind InKind);

	/** STOP is derived, never authored directly: hold>0 or turn!=0 on an interior mark makes it a STOP.
	 *  START (index 0) and GOAL (last index) are positional, regardless of hold/turn. */
	EMarkKind ClassifyMarkKind(int32 InIndex, int32 InLastIndex, double InHoldSeconds, double InTurnDeltaDeg);

	/** One authored mark, agent-surface UE convention throughout (cm, degrees, + turn = character's
	 *  right — TheatreNavAction.h's RelativeDelta convention, no sign flip). */
	struct FMarkInput
	{
		FVector LocationUE = FVector::ZeroVector;

		/** Seconds to stand on arrival. 0 on a PASS-shaped mark keeps it a PASS. */
		double HoldSeconds = 0.0;

		/** < 0 = blank (natural cruise). >= 0 = the leg INTO this mark must take exactly this long. */
		double TravelSeconds = -1.0;

		/** "", "auto" = staged; "walk" / "run" / "sprint" = explicit (case-insensitive). */
		FString GaitName;

		/** Signed degrees, + = right. 0 = no turn. */
		double TurnDeltaDeg = 0.0;
	};

	struct FLegResult
	{
		int32 FromMarkIndex = -1;
		int32 ToMarkIndex = -1;

		/** Straight-line sum over the ORIGINAL (unrounded) pathed polyline for this leg — diagnostic,
		 *  and the length the very first fixed-point pass solves cruise against. */
		double StraightLengthCm = 0.0;

		/** This leg's length AFTER corner rounding — see the fixed-point note on SolveInternal. What
		 *  the final cruise was actually solved against once the loop settled. */
		double RoundedLengthCm = 0.0;

		int32 GaitIndex = 0;
		bool bGaitWasAuto = false;
		bool bGaitExplicit = false;

		double CruiseCmS = 0.0;

		/** Boundary speeds the trapezoid was solved with, AFTER the carry-in clamp (see the header note
		 *  on SolveInternal's boundary-speed model). */
		double StartSpeedCmS = 0.0;
		double EndSpeedCmS = 0.0;

		/** True when StartSpeedCmS had to be clamped down from the previous leg's true cruise because
		 *  this leg's own cruise is slower — see the boundary-speed simplification note. */
		bool bCarryInClamped = false;

		bool bAuthoredTravel = false;
		double TravelSecondsSolved = 0.0;

		/** True if a solve (authored-travel bisection, or a too-short-to-stop leg) could not be met
		 *  exactly. The leg still gets a best-effort answer — see Warnings. */
		bool bInfeasible = false;

		int32 GaitStagePasses = 0;
		int32 RadiusFixedPointPasses = 0;
		bool bRadiusFixedPointConverged = true;

		/** True when this leg is driven at a gait whose classification band the solved cruise does NOT
		 *  fall inside (doc 51 D20(1), "hit the time, warn"): either an AUTO leg found no self-consistent
		 *  gait anywhere within the staging budget (nearest-band fallback picked the least-off-band
		 *  candidate, see SelectNearestBandGait), or an EXPLICIT gait's own solved cruise lands outside
		 *  its own band (doc 51 D16(2), pre-existing case, not previously flagged). The authored travel
		 *  time is still met exactly by construction; only the gait/ramp choice is off-band, and the
		 *  baker must force the driver to that gait (UTheatreNavDriverComponent::SetForcedGaitIndex) so
		 *  the runtime ramps match what this solver assumed. */
		bool bOutsideGaitBand = false;

		/** True only when a traversal piece (FSolveParams::TraversalPieces) touches this leg; every field below stays 0 / false
		 *  otherwise. The leg is then, in order: [HeadClipSec: the rest of a clip that straddles the previous mark] [approach
		 *  walk -> a take-off on this leg] [that clip: all of it, or up to the crossing of THIS mark when it straddles it]
		 *  [exit walk -> this mark, absent when the leg ends inside a clip]. TravelSecondsSolved = ApproachSec + PieceSec +
		 *  ExitSec. Every walk runs at CruiseCmS / GaitIndex (one gait per leg, as everywhere). */
		bool bHasTraversalPiece = false;
		/** The leg starts inside a straddling clip (StartSpeedCmS is then 0 - there is no carry-in, the exit walk starts at
		 *  LandingSpeedCmS) / ends inside one (this mark is crossed mid-clip; EndSpeedCmS is then the approach's end speed). */
		bool bStartsInsideClip = false;
		bool bEndsInsideClip = false;
		/** Rounded walked lengths: the approach (-> take-off) and the exit (-> this mark). RoundedLengthCm is these two plus
		 *  PieceLengthCm (the pathed distance the clips cover in this leg - the clip moves the root there, not the driver). */
		double ApproachLengthCm = 0.0;
		double PieceLengthCm = 0.0;
		double ExitLengthCm = 0.0;
		double ApproachSec = 0.0;
		/** All clip time inside this leg (head + the take-off clip, or its part up to the crossing); HeadClipSec is the head. */
		double PieceSec = 0.0;
		double HeadClipSec = 0.0;
		double ExitSec = 0.0;
		/** Speeds actually modelled at take-off and leaving a landing: the clip's entry / exit speed, capped at CruiseCmS (a cap
		 *  on the entry speed warns and flags bInfeasible - the clip would start slower than it was cut for). */
		double TakeOffSpeedCmS = 0.0;
		double LandingSpeedCmS = 0.0;
		/** The take-off piece (index into FSolveParams::TraversalPieces) whose take-off speed the approach walk cannot ACCELERATE to
		 *  from its start speed (rest after a stop / START, or a pass's carry-in) within ApproachLengthCm, at the gait's start accel;
		 *  INDEX_NONE otherwise (also when the walk only has to slow down onto the entry). Read by TheatreRouteTraversal's
		 *  APPROACH <-> CLIP rule (WantsStandingClip); changes no timing here. */
		int32 TakeOffShortOfEntryPiece = INDEX_NONE;
		/** The speed the approach walk CAN reach at the take-off, accelerating from its start speed over ApproachLengthCm at the gait's
		 *  start accel, capped at CruiseCmS (0 without an approach). Read by WantsStandingClip's tolerance (route-baker/9). */
		double ReachableTakeOffSpeedCmS = 0.0;

		TArray<FString> Warnings;
	};

	struct FMarkResult
	{
		EMarkKind Kind = EMarkKind::Pass;
		FVector LocationUE = FVector::ZeroVector;

		/** Seconds from take start (t=0 = the shot's start time code — the caller adds that back for a
		 *  frame number; this struct stays in shot-relative seconds throughout). */
		double ArrivalTimeSec = 0.0;
		double DepartureTimeSec = 0.0;

		double HoldSeconds = 0.0;
		double TurnDeltaDeg = 0.0;
		double TurnDurationSec = 0.0;

		/** Only meaningful for index 0 (START) and for a mark whose turn is RelativeDelta — everywhere
		 *  else this solver does not track a travel-direction-derived facing (see the design note in
		 *  TheatreGenAnimSolver.cpp Solve()). */
		double FacingYawAtArrivalDeg = 0.0;
		double FacingYawAtDepartureDeg = 0.0;
	};

	/**
	 * A traversal clip piece (vault / hurdle / mantle / climb, doc 89a section 3.3): walk to the take-off point, a clip of fixed
	 * duration with fixed entry and exit speeds, then walk on from the landing point. The crossing function
	 * (TheatreRouteCrossing::PlaceTakeOffAndLanding, doc 89a 3.2) derives the two points; the clip times are its
	 * FTraversalClipGeometry's (SecondsToLedge / SecondsToHandBack, same names here); the planner stitches the path through
	 * the points and passes their indices into the stitched InPathedPoints. Everything here is UE world, cm, cm/s, seconds. Nothing here depends on how the
	 * route file stores the event: the solver needs only the leg, the form, the two path indices and the clip facts.
	 *
	 * Two forms:
	 *   - ONE LEG (bStraddlesMark false; mantle / climb, the obstacle mark O ON the top): take-off and landing both on the leg
	 *     into O; the landing may BE O. The leg is approach + the whole clip + the walk on the top from the landing to O, and O
	 *     arrives by the normal arrival rule at the end of it (TheatreRouteCrossing.h "THE OBSTACLE MARK'S TIME"). When the landing
	 *     IS O (L == W[M]: the clip lands at or past O, lead ruling 2026-10-13 "LANDING AS ARRIVAL") the walk is empty and O arrives
	 *     at the hand-back - no "too short to stop" warning: there is no walk to stop.
	 *   - STRADDLING (bStraddlesMark true; vault / hurdle with a pass-through mark ON the obstacle, lead ruling 2026-10-13): the
	 *     take-off is on the leg INTO the obstacle mark O = ToMarkIndex, the landing on the leg OUT of it, and O's arrive =
	 *     leave = take-off time + SecondsToLedge (the hand on the ledge, TheatreRouteCrossing.h). The mark must be a PASS mark (no hold, no turn, not the GOAL). The leg in is
	 *     approach + SecondsToLedge (its authored travel constrains exactly that); the leg out is the rest of the clip +
	 *     the walk from the landing, starting at the clip's exit speed (its authored travel constrains that).
	 *
	 * The solver keeps the take-off, the landing and every pathed point between them (a straddled mark included) SHARP, so each
	 * survives into DrivenPoints exactly (FTraversalPieceResult reports where). It does not check that the span between them is
	 * walkable and does not care how long it is: the clip's duration is the piece's time, whatever its displacement.
	 */
	struct FTraversalPieceInput
	{
		/** The take-off lies on the leg INTO this mark (1 .. last mark; 1 .. last - 1 when straddling, which needs a leg out).
		 *  At most one take-off per leg. */
		int32 ToMarkIndex = INDEX_NONE;

		/** False = one-leg form, true = straddles mark ToMarkIndex (see the struct note). Explicit, never inferred from the
		 *  indices, so a stitching mistake that puts the landing past the mark is refused rather than reinterpreted. */
		bool bStraddlesMark = false;

		/** InPathedPoints indices of the take-off point T and the landing point L (W = InMarkWaypointIndex, M = ToMarkIndex):
		 *  one-leg form   W[M-1] <= T < L <= W[M]          (T may BE the previous mark, L may BE the mark);
		 *  straddling     W[M-1] <= T < W[M] < L <= W[M+1]  (L may BE the next mark). */
		int32 TakeOffWaypointIndex = INDEX_NONE;
		int32 LandingWaypointIndex = INDEX_NONE;

		/** FTraversalClipGeometry::SecondsToHandBack: play time from the take-off (hand-off at T) to the hand-back (RECLAIM at
		 *  L). The piece's whole time. > 0. */
		double SecondsToHandBack = 0.0;

		/** FTraversalClipGeometry::SecondsToLedge: play time from the take-off to the hand on the ledge (the FrontLedge window
		 *  end) - when a straddled obstacle mark is passed. 0 .. SecondsToHandBack. Read only when straddling (validated
		 *  always; a mantle / climb may pass its value or leave 0). */
		double SecondsToLedge = 0.0;

		/** The clip's walk-in speed: the approach walk arrives at T at this speed (decelerating to it from the leg's cruise if
		 *  the cruise is faster). >= 0. */
		double EntrySpeedCmS = 0.0;

		/** The clip's out speed: the walk after it leaves L at this speed. 0 = the clip ends at rest. >= 0. */
		double ExitSpeedCmS = 0.0;

		/** The gait (0 Walk / 1 Run / 2 Sprint) the clip was chosen for, or INDEX_NONE = any. When set and a leg it touches
		 *  solves to a different gait, the solve warns (a walk vault entered at a run, ...); it never changes the gait. */
		int32 ClipGaitIndex = INDEX_NONE;

		/** Card / log text only, e.g. "vault over /world/sc_02/prp/box" - never parsed. */
		FString Label;
	};

	/** Where and when a piece happened; FSolveResult::TraversalPieces is parallel to FSolveParams::TraversalPieces. */
	struct FTraversalPieceResult
	{
		int32 ToMarkIndex = INDEX_NONE;
		bool bStraddlesMark = false;

		/** Take-relative seconds, like FMarkResult: hand-off at T; the hand on the ledge (TakeOffTimeSec + SecondsToLedge -
		 *  equal to the obstacle mark's ArrivalTimeSec when straddling); hand-back at L (TakeOffTimeSec + SecondsToHandBack). */
		double TakeOffTimeSec = 0.0;
		double CrossingTimeSec = 0.0;
		double LandingTimeSec = 0.0;

		/** DrivenPoints indices of T and L (both are kept sharp, so each appears exactly once, unmoved). */
		int32 TakeOffDrivenIndex = INDEX_NONE;
		int32 LandingDrivenIndex = INDEX_NONE;

		FVector TakeOffUE = FVector::ZeroVector;
		FVector LandingUE = FVector::ZeroVector;
	};

	struct FSolveParams
	{
		/** D16(3): the slot's placed yaw. START's own turn (if authored) is relative to this. */
		double StartYawDeg = 0.0;

		/** deg/s for an authored standing turn. Pass GetDefault<UTheatreNavDriverComponent>()'s
		 *  StandingTurnRateDegS — the wrapper reads it so this stays UObject-free. */
		double TurnRateDegS = 120.0;

		FGaitTable Gaits;

		/** Corner rounding radius/speed policy — Theatre.Nav.Corner.* read by the wrapper. */
		TheatreNavCornerRounding::FSettings CornerSettings;

		/** Radius <-> length <-> cruise fixed point (see SolveInternal). 2-3 is the brief's own bound;
		 *  default 3. */
		int32 MaxRadiusFixedPointPasses = 3;

		/** Converged when every authored-travel leg's cruise moves less than this between passes. 1
		 *  cm/s is a numerical-search tolerance, not a physical quantity — about 0.1-0.5% of a walk-to-
		 *  sprint cruise, far under anything a director or the ±1-frame acceptance test could notice. */
		double RadiusConvergeToleranceCmS = 1.0;

		/** Walk -> Run -> Sprint is at most 3 attempts; this just names the bound so the loop cannot
		 *  silently become unbounded if the table ever grows a 4th gait. */
		int32 MaxGaitStagePasses = 3;

		/** Bisection tolerance/iterations for the authored-travel inverse solve. */
		double TravelSolveToleranceSec = 0.001;
		int32 MaxTravelSolveIterations = 60;

		/**
		 * "Leg 1 starts already moving" (doc 85, the run-up): the speed (cm/s) the character crosses START with at t = 0. 0 (the
		 * default) = the standing start every caller has always had, byte for byte. When > 0 it is leg 1's carry-in at all three
		 * places a leg's start speed is set (pass 0 and both branches of the radius fixed point) and goes through the same carry-in
		 * clamp as a PASS carry-in: above leg 1's cruise it is capped (Legs[1].bCarryInClamped, a "leg 1: the moving start ..."
		 * warning) and Legs[1].StartSpeedCmS reports the speed actually used. CAUTION for the run-up planner: that cap only exists
		 * for a natural-pace leg 1. For an AUTHORED-TIME leg 1 the cruise bisection's lower bound IS the carry-in (BisectCruiseFor-
		 * FixedV1 / BisectCruiseEndingAtOwnCruise: Lo = max(V0, ...)), so a speed above the cruise the time needs RAISES the cruise
		 * and the leg misses its authored time (bInfeasible) - "seed above any cruise and let the clamp cap it" (doc 85 section 2.5)
		 * does not hold there. Refused (bOk false) when negative / not finite, or when START has a hold or a turn (ADR 69: with any
		 * beat on START the run-up is empty, so a moving start there is a caller error).
		 */
		double Leg1StartSpeedCmS = 0.0;

		/**
		 * Traversal clip pieces (doc 89a slice X3), at most one take-off per leg. Empty (the default) = no leg carries a piece:
		 * every solve is the one every caller has always had, byte for byte - the new code is entered only for a leg a piece
		 * touches (and the corner-radius limit array is only rebuilt when the list is non-empty). Refused (bOk false) when a
		 * piece is malformed: leg out of range, two take-offs on one leg, indices outside the form's range (see
		 * FTraversalPieceInput), a straddled mark that is not a PASS mark, a take-off before the previous piece's landing on the
		 * same leg, duration not > 0, a speed negative or not finite, SecondsToLedge outside 0 .. SecondsToHandBack.
		 *
		 * Timing: blank travel -> the walks at the gait's natural cruise. Authored travel -> one cruise for the leg's walks so
		 * that walks + the leg's clip time equal the authored seconds; the cruise never drops below a clip's entry speed (or a
		 * moving carry-in, as for any leg). When the clip makes the authored time impossible the leg warns, is flagged
		 * bInfeasible and solves anyway: meeting the authored time would need a walk cruise above 1.4x the fastest gait's
		 * (sprint's) natural cruise - measured with sprint's ramps, and always so when the leg's clip time alone fills the
		 * authored time - -> the walks go at the gait's NATURAL pace and the warning says how late; the time is so long the walk would have to be slower than the
		 * clip's entry speed -> walked at that speed, arrives early.
		 */
		TArray<FTraversalPieceInput> TraversalPieces;
	};

	struct FSolveResult
	{
		bool bOk = false;

		TArray<FMarkResult> Marks;
		TArray<FLegResult> Legs;

		/** The corner-rounded polyline — what a baker hands the driver/PathFollowing, exactly as
		 *  RecordPathSpike's Driven array does. */
		TArray<FVector> DrivenPoints;

		/** DrivenPoints[i] came from InPathedPoints[DrivenSourceIndex[i]] — identity where nothing was
		 *  rounded, an arc's shared corner index where it was (TheatreNavCornerRounding::RoundCorners'
		 *  own convention: every arc sample maps to its corner, not to a leg). */
		TArray<int32> DrivenSourceIndex;

		/** Parallel to DrivenPoints: the cruise (cm/s) of the leg that point's LEG membership resolves
		 *  to — RecordPathSpike's LegSpeeds generalised to a navmesh-pathed (not purely authored)
		 *  polyline. What a baker would set the driver's per-leg MaxSpeedCmS to on this point. */
		TArray<float> DrivenLegSpeedCmS;

		/** Parallel to DrivenLegSpeedCmS: the gait (0 Walk / 1 Run / 2 Sprint) of the leg that point
		 *  belongs to. The baker must FORCE the driver to this gait via
		 *  UTheatreNavDriverComponent::SetForcedGaitIndex whenever the owning leg's bOutsideGaitBand is
		 *  true -- without the override, UTheatreNavDriverComponent::GetGaitIndex reclassifies the
		 *  commanded cruise from speed alone and would drive a DIFFERENT gait's ramps than this solver
		 *  used, producing a different, unpredicted timing (see the driver header's GetGaitIndex note).
		 *  Safe to force unconditionally even when on-band -- a no-op, since the natural classification
		 *  already agrees. */
		TArray<uint8> DrivenLegGaitIndex;

		TArray<FTheatreNavAction> DrivenActions;

		/** Parallel to FSolveParams::TraversalPieces; empty when it is. */
		TArray<FTraversalPieceResult> TraversalPieces;

		TArray<FString> Warnings;
	};

	/**
	 * PURE. No CVars, no UObject, no navmesh calls — everything Recast/Detour-shaped is already baked
	 * into InPathedPoints/InMaxWalkableRadiusCm by the caller (TheatreGenAnimSolveSpike.cpp).
	 *
	 * @param InMarks              Ordered marks, index 0 = START, last = GOAL. >= 2.
	 * @param InPathedPoints       One navmesh solve PER LEG, stitched mark-to-mark exactly as
	 *                             TheatreNavGroup::SolveAgentRoute stitches TheatreNavQuery::FindPath —
	 *                             so this may contain navmesh-invented corners between marks, not just
	 *                             the marks themselves. A test with no navmesh may pass the marks
	 *                             straight through (InMarkWaypointIndex = identity 0..N-1).
	 * @param InMarkWaypointIndex  Parallel to InMarks: InPathedPoints[InMarkWaypointIndex[i]] is mark i.
	 *                             Strictly increasing, InMarkWaypointIndex[0] == 0,
	 *                             InMarkWaypointIndex.Last() == InPathedPoints.Num() - 1.
	 * @param InMaxWalkableRadiusCm  TheatreNavCornerRounding::FindMaxWalkableRadii's answer for
	 *                             InPathedPoints, or empty = no navmesh limit (a test vouching for the
	 *                             space, as RecordPathSpike's own callers do).
	 */
	FSolveResult Solve(
		const TArray<FMarkInput>& InMarks,
		const TArray<FVector>& InPathedPoints,
		const TArray<int32>& InMarkWaypointIndex,
		TConstArrayView<float> InMaxWalkableRadiusCm,
		const FSolveParams& InParams);

	// ---- Free kinematic helpers. Exposed for unit testing independent of the whole Solve() pipeline.

	/** Standard trapezoidal (or, when the leg is too short, triangular) speed profile: accelerate
	 *  V0 -> C at InAccelUpCmS2, cruise at C, decelerate C -> V1 at InAccelDownCmS2. REQUIRES V0 <= C
	 *  and V1 <= C (Solve() enforces this via the carry-in clamp — see its header note); asserts
	 *  neither by contract but clamps defensively so a caller error degrades rather than produces NaN.
	 *  Returns the total time in seconds and, via OutPeakSpeedCmS, the speed actually reached (== C
	 *  unless the leg was too short, i.e. IsNearlyEqual(OutPeakSpeedCmS, C) is false). */
	double SolveTrapezoidTimeSec(
		double InLengthCm, double InV0CmS, double InV1CmS, double InCruiseCmS,
		double InAccelUpCmS2, double InAccelDownCmS2, double& OutPeakSpeedCmS);

	/** Route-baker/9 (main agent 2026-10-14, "preview and bake agree within a frame"): a walk of InLengthCm under the BAKE's take-off
	 *  speed cap - the Route bake caps the drive into a traversal take-off at sqrt(v_entry^2 + 2 a_d d), d = what is left to the take-off
	 *  (UTheatreGenAnimBaker, APPROACH SHAPING), and its integrator tracks that cap at once. The walk starts at min(V0, C, cap(0)) (a
	 *  faster start drops onto the cap), accelerates at Au toward C, and never exceeds the cap; InDistAfterCm = the distance still to walk
	 *  to the take-off AFTER this walk ends (0 for the approach itself). Exact, piecewise (accelerate / cruise / cap). Returns the time;
	 *  OutEndSpeedCmS = the speed at the walk's end. Used ONLY where the planned slowdown into a take-off cannot reach the clip's entry
	 *  speed (TheatreGenAnimSolver.cpp PieceLegWalkTimeSec) - there it is the bake's motion; everywhere else it is never called. */
	double SolveCappedWalkTimeSec(
		double InLengthCm, double InV0CmS, double InCruiseCmS, double InAccelUpCmS2, double InAccelDownCmS2,
		double InEntryCmS, double InDistAfterCm, double& OutEndSpeedCmS);

	/** Route-baker/9 review fix (2026-10-14, "carried speed into a STOP"): THE speed a walk may still carry InDistCm before a rest point
	 *  and stop ON it at InStopDecelCmS2 - sqrt(2 a d), a floored at 1 cm/s^2 and d at 0. The same curve as the bake's stop ramp
	 *  (UTheatreNavDriverComponent::ComputeApproachSpeedCap with arrival 0, no floor). Read by BOTH halves of the one rule: the solver's
	 *  exit walk from a hand-back into a STOP / GOAL (PieceLegWalkTimeSec: a faster start drops onto this curve, SolveCappedWalkTimeSec
	 *  with entry 0) and the bake's carried-speed seed (TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS). */
	double StopRampSpeedCapCmS(double InDistCm, double InStopDecelCmS2);

	/** Inverse of the above: the cruise C such that SolveTrapezoidTimeSec(...) == InTargetSec, by
	 *  bounded bisection (time is monotonic non-increasing in C for fixed V0/V1/accel — a faster
	 *  ceiling never takes longer). OutConverged false means the target could not be bracketed within
	 *  InUpperBoundCmS (too fast to reach) or fell below the reachable floor (too slow) — the return
	 *  value is the best achievable bound in that case, never a guess. */
	double SolveCruiseForTravelTimeSec(
		double InLengthCm, double InV0CmS, double InV1CmS, double InTargetSec,
		double InAccelUpCmS2, double InAccelDownCmS2, double InUpperBoundCmS,
		double InToleranceSec, int32 InMaxIterations, bool& OutConverged);

	/** doc 51 D20(1). How far InCruiseCmS lies outside gait InGaitIndex's OWN classification band in
	 *  InGaits (0 if inside). Band edges mirror FGaitTable::ClassifySpeed exactly: Walk [0, RunFromCmS),
	 *  Run [RunFromCmS, SprintFromCmS), Sprint [SprintFromCmS, +inf). InGaitIndex is clamped to [0, 2]. */
	double GaitBandDistanceCmS(const FGaitTable& InGaits, int32 InGaitIndex, double InCruiseCmS);

	/**
	 * doc 51 D20(1) ("hit the time, warn") / orchestrator decision OD3: given each gait's OWN cruise —
	 * solved independently against THAT gait's accel/decel for the same leg and the same authored
	 * travel time — pick the gait whose cruise lies closest to (or inside, distance 0) its own
	 * classification band. A tie (within KINDA_SMALL_NUMBER) keeps the LOWER gait index.
	 *
	 * Exposed standalone (the same "free helper" precedent as SolveTrapezoidTimeSec /
	 * SolveCruiseForTravelTimeSec above) so the tie-break rule is unit-testable without re-deriving a
	 * genuine three-gait bisection gap by hand. Solve() itself calls this exact function for its
	 * gait-gap fallback — there is one copy of the selection rule.
	 *
	 * @param InCandidateCruiseCmS  Exactly 3 entries, index 0..2 = Walk/Run/Sprint's own solved cruise.
	 * @param OutBestDistanceCmS    The winning gait's own GaitBandDistanceCmS (0 = that gait was in fact
	 *                              self-consistent; Solve() never reaches this helper in that case, but
	 *                              a direct caller/test may).
	 */
	int32 SelectNearestBandGait(const FGaitTable& InGaits, const double InCandidateCruiseCmS[3], double& OutBestDistanceCmS);
}
