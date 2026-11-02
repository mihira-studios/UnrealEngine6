// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreFightMath - directed fights v1 (two-character standing takedowns), slice C2: the PURE maths. No world, no USD, no
// UObject, no CVars. Design: .crew/design/95-directed-contact-v1-plan.md (sections 2.1, 3.1, 3.3) + its "Lead answers 2026-10-24".
// Tests: Theatre.Fight.* (Blocking/Tests/TheatreFightMathTest.cpp). The probe (Theatre.Fight.Probe, TheatreFightProbe.cpp) is
// the first caller and checks these functions against the real takedown assets in the editor world.
//
// LEAD RULINGS this file implements (quoted from doc 95):
//   - "a takedown is anchored on the victim; the attacker is placed from the victim's position" (lead: "agree on all three, go").
//     -> AttackerPoseFromVictim. The offset comes from the interaction asset (PSIA), never measured by hand.
//   - Q2 "Slow down, then wait": contact only, slower first (never below a walk) -> PlanApproach's slow-down half.
//     ITS VISIBLE-WAIT HALF IS SUPERSEDED (lead, 2026-10-25, on the recorded sh003 takedown: "is this the pause trailer_1 takes before
//     throwing the punch? because that's definitely not acceptable. since we have the pose info and everything, we should
//     theoretically be able to blend to the correct pose faster than stand about a bit and then punch."). The main agent's design
//     (doc 95 "As built (no wait at contact)"): the attacker never stands at its contact mark - the slack goes BEFORE departure
//     (PlanApproach, FindDepartureStop) and the bake closes the plan-vs-simulation gap on the last leg (PlanArrivalTrim,
//     DepartureHoldSteps); a hold at contact is the logged last resort.
// Everything else here is MINE and says so at the definition.
//
// FRAMES. UE world, cm, degrees, Z up, left-handed. FTransform composition is UE's: A * B = "A, then B" (A expressed in B's frame).
// A "pose" is a character's FEET point + actor yaw (the Route take's mark convention). The offset between two characters is
// expressed in the VICTIM's actor frame: X = the victim's forward, Y = its right, Z = up.
// =====================================================================================

#include "CoreMinimal.h"
#include "Misc/Optional.h"

#include "Blocking/TheatreGenAnimSolver.h"

namespace TheatreFight
{
	// ---- constants -----------------------------------------------------------------------------------------------------------

	/** MINE (doc 95 section 3.1): a turn onto the derived yaw smaller than this is skipped (no Turn step). Two-way. */
	inline constexpr double GTurnSkipDeg = 1.0;

	/** MINE: an offset whose rotation tilts the attacker's up axis more than this off vertical is reported (a standing takedown
	 *  pair should be planar; the planar result drops the tilt). Two-way. */
	inline constexpr double GMaxPairTiltDeg = 2.0;

	/** MINE: the two offset models (EPairOffsetModel) "agree" within these. Matches doc 79:187's 2 cm / 2 deg stale tolerance
	 *  halved to 1 cm / 1 deg, the doc 95 C2 test tolerance for OffsetMatchesProbe. Two-way. */
	inline constexpr double GModelAgreeCm = 1.0;
	inline constexpr double GModelAgreeDeg = 1.0;

	// ---- poses and the pair offset -------------------------------------------------------------------------------------------

	/** A character's feet point and actor yaw (deg). Yaw is kept as given; outputs are normalised to (-180, 180]. */
	struct FContactPose
	{
		FVector FeetCm = FVector::ZeroVector;
		double YawDeg = 0.0;
	};

	/**
	 * One role of an interaction asset, as read off the asset (the probe reads it; tests make it up):
	 *   Origin      - FPoseSearchInteractionAssetItem::Origin (PoseSearchInteractionAsset.h).
	 *   RootAtStart - the clip's ROOT BONE track at montage position 0 (UAnimSequence::ExtractRootTrackTransform at the first
	 *                 segment's start), skeleton/component space. Absolute, NOT root motion.
	 *   RootLock    - where the root bone is LOCKED while the clip plays with root motion (FRootMotionReset): AnimFirstFrame =
	 *                 the root track at sequence time 0, Zero = identity, RefPose = the skeleton's reference root.
	 */
	struct FPairRoleClip
	{
		FTransform Origin = FTransform::Identity;
		FTransform RootAtStart = FTransform::Identity;
		FTransform RootLock = FTransform::Identity;
	};

	/**
	 * Where the two roles' VISIBLE root bones stand relative to each other at clip start. Two readings of the asset, because the
	 * source does not settle it (UE 5.8, read, not run):
	 *   Gasp  - what GASP's interaction alignment uses: FAnimationAssetSampler(Item.Animation, Item.Origin).ExtractRootTransform(0)
	 *           (PoseSearchInteractionAsset.cpp CalculateWarpTransforms). For a montage that is root MOTION over [0, 0] composed with
	 *           Origin (PoseSearchAssetSampler.cpp ExtractRootTransform: `return RootTransform * RootTransformOrigin`), i.e. exactly
	 *           Origin - the root track's absolute frame-0 value plays no part. root(role) = Origin.
	 *   Track - the authored absolute placement: root(role) = RootAtStart * Origin.
	 * They agree whenever both clips' RootAtStart are equal (e.g. both identity). Doc 95 section 1.2 assumed the Gasp reading AND
	 * that the placement lives in the root track - those two cannot both hold, which is why the probe prints both and the lead's
	 * run decides (MINE; see the probe's PAIR line).
	 */
	enum class EPairOffsetModel : uint8
	{
		Gasp,
		Track
	};
	const TCHAR* LexToString(EPairOffsetModel Model);
	bool ParsePairOffsetModel(const FString& In, EPairOffsetModel& Out);

	/** The attacker's actor/feet frame expressed in the victim's actor/feet frame (X fwd, Y right, Z up), planar. */
	struct FPairOffset
	{
		/** The attacker's feet in the victim's frame, cm. Z is kept (expected ~0 for a standing pair on flat ground). */
		FVector AttackerInVictimCm = FVector::ZeroVector;
		/** The attacker's yaw minus the victim's yaw, (-180, 180]. 180 = they face each other. */
		double YawDeg = 0.0;
		/** How far the full relative rotation tilts up off vertical (dropped by the planar result; > GMaxPairTiltDeg is reported). */
		double TiltDeg = 0.0;
	};

	/**
	 * PURE. The pair offset from the two roles' clips.
	 *   The visible root bone of a playing character is RootLock * MeshToActor * Actor (the root is locked at RootLock in component
	 *   space, the mesh hangs off the actor at MeshToActor). Requiring both visible roots to stand where the model puts them
	 *   (root(role) * G for one common G) gives Actor(role) = MeshToActor^-1 * RootLock^-1 * root(role) * G, so
	 *       AttackerInVictim = Actor(A) * Actor(V)^-1 = MeshToActor^-1 * LockA^-1 * rootA * rootV^-1 * LockV * MeshToActor.
	 *   MeshToActor is the SIM mesh's relative transform on the proxy (TheatreCharacterProxy: (0,0,-half height), yaw -90). Its
	 *   vertical part cancels for any yaw-only relative rotation, so the feet frame and the actor frame give the same offset.
	 * False + OutError for a non-unit scale anywhere (a scaled clip root would change the meaning of every cm). The tilt is NOT an
	 * error here: it is reported in TiltDeg and the caller decides.
	 */
	bool ComputePairOffset(const FPairRoleClip& Attacker, const FPairRoleClip& Victim, const FTransform& MeshToActor, EPairOffsetModel Model,
		FPairOffset& Out, FString& OutError);

	/** PURE. Planar distance (cm) and yaw difference (deg, absolute, wrapped) between two offsets. */
	void OffsetDifference(const FPairOffset& A, const FPairOffset& B, double& OutCm, double& OutDeg);

	/** PURE. LEAD RULING (victim anchors): the attacker's feet + yaw from the victim's pose and the pair offset. */
	FContactPose AttackerPoseFromVictim(const FContactPose& Victim, const FPairOffset& Offset);

	/** PURE. The inverse of AttackerPoseFromVictim (tests; the stale check's "where would the victim be"). */
	FContactPose VictimPoseFromAttacker(const FContactPose& Attacker, const FPairOffset& Offset);

	/** PURE. Planar distance (cm) and wrapped absolute yaw difference (deg) between two poses - the PAIR_MARK_STALE measure. */
	void PoseDifference(const FContactPose& A, const FContactPose& B, double& OutCm, double& OutDeg);

	/**
	 * PURE. Doc 95 "As built (beats after a get-up)": a character's pose after part of a root-motion clip, from its pose at the clip start
	 * and the clip's root motion over that part (component space - TheatreRouteMontage::ExtractRootMotion), mapped to the world the way the
	 * engine applies root motion (ConvertLocalRootMotionToWorld: the component's rotation = the actor's yaw x the mesh's relative rotation,
	 * MeshToActor - the proxy's sim mesh is yawed -90). Planar yaw: only the delta rotation's yaw is kept.
	 */
	FContactPose ComposeRootMotion(const FContactPose& Start, const FTransform& RootMotionCs, const FTransform& MeshToActor);

	/** PURE. The UE yaw (deg, (-180, 180]) that looks from From toward To in the plane; unset when they are within 1 cm (no direction). */
	TOptional<double> YawToward(const FVector& From, const FVector& To);

	/** Where the attacker stands relative to the victim's facing (the catalogue's `direction`, the clip names' F/B/L/R). */
	enum class EPairDirection : uint8
	{
		Front,
		Right,
		Back,
		Left
	};
	const TCHAR* LexToString(EPairDirection Direction);
	/** "front" / "back" / "left" / "right" (case-insensitive) and the clip-name letters F / B / L / R. */
	bool ParsePairDirection(const FString& In, EPairDirection& Out);

	/** PURE. MINE: 90-degree sectors centred on the victim's axes; the angle is atan2(Y, X) of AttackerInVictimCm. A boundary angle
	 *  (exactly +-45 / +-135) goes to Front / Back. OutAngleDeg (optional) = that angle. A zero offset classifies Front. */
	EPairDirection ClassifyDirection(const FPairOffset& Offset, double* OutAngleDeg = nullptr);

	// ---- the pinned start ----------------------------------------------------------------------------------------------------

	/** PURE. Record seconds -> step, the inverse of the bake's own `Step * Dt` (TheatreGenAnimBaker RouteTimingRow). Round to
	 *  nearest; negative seconds (pre-shot steps) are allowed. Dt must be > 0 (else INDEX_NONE). */
	int32 SecondsToStep(double Seconds, double Dt);
	/** PURE. `Step * Dt`, written exactly as the bake writes a record time, so SecondsToStep round-trips it. */
	double StepToSeconds(int32 Step, double Dt);

	/**
	 * The follower's (attacker's) clip start pinned to the leader's (victim's) - doc 95 section 3.3.
	 *
	 * CONVENTION (MINE, and a contract C4a must keep): both sides are compared on the step Montage_Play is CALLED (the post-actor
	 * tick that plays it). A montage played on tick k first advances on tick k + 1 on both sides alike, so equal play steps mean
	 * equal clip positions on every later step. Doc 95 3.2 says "record clipStartSeconds from the step the montage ACTUALLY
	 * started"; if the record ever stores that (k + 1) while the follower pins its PLAY call to it, the attacker runs one step
	 * (1/72 s, 4-7 cm of hand travel) late with no error anywhere. So: record the play-call step, pin the play-call step.
	 */
	struct FPinnedStart
	{
		/** The step the follower calls Montage_Play = the leader's play step. */
		int32 PlayStep = INDEX_NONE;
		/** Steps the follower stands still between being ready (turn done) and PlayStep. 0 when not late and exactly on time. */
		int32 HoldSteps = 0;
		double HoldSeconds = 0.0;
		/** The follower is ready only after the leader's play step: the bake refuses (doc 95 2.4 "late"). */
		bool bLate = false;
		int32 LateSteps = 0;
		double LateSeconds = 0.0;
	};

	/** PURE. FollowerReadyStep = the first step the follower could call Play (arrived, turn finished). */
	FPinnedStart PinFollowerStart(int32 LeaderPlayStep, int32 FollowerReadyStep, double Dt);

	// ---- the approach: slow down, leave later, arrive on the clip start (doc 95 "As built (no wait at contact)") ------------------

	/**
	 * MINE: the slowest the attacker's last leg may be PLANNED. LEAD RULING says "never below a walk"; for an AUTO gait (index < 0) or
	 * an explicit walk that is the walk row (its nominal cruise and its ramps). For an EXPLICIT run / sprint I keep the director's gait
	 * and floor at that gait's band edge (RunFromCmS / SprintFromCmS) with that gait's ramps - slowing an explicit "run" into a walk
	 * would change the gait the director picked. Two-way; flagged in the report.
	 */
	TheatreGenAnimSolver::FGaitRow SlowdownFloorRow(const TheatreGenAnimSolver::FGaitTable& Gaits, int32 ExplicitGaitIndex);

	/** MY call: a stand on the contact mark up to this long before the clip starts is "on time" - the bake's step grid and the arrival
	 *  control's resolution, far under the clip's blend-in. Anything longer is the LAST-RESORT stand the lead ruled out (2026-10-25):
	 *  amber in the preview, a warning with its seconds in the bake. Two-way. */
	inline constexpr double GArrivalOnTimeSeconds = 0.06;

	/** MY call (the main agent's "about 80% of the walk cruise"): the bake's arrival control may trim a WALKED last leg down to this
	 *  fraction of the walk row's cruise. Only a walk is trimmed: a run / sprint keeps its gait's forced cycle, and running at walk
	 *  speed would read as a slow-motion run. Two-way; logged on every trimmed bake. */
	inline constexpr double GArrivalTrimFloorFrac = 0.8;

	/** MY call: when the slack goes to a departure delay, the PLAN keeps up to this much of it as an early arrival that the bake's
	 *  arrival control walks off (capped by the leg's trim capacity) - so a simulation that runs a few steps slower than the plan still
	 *  makes the pinned step instead of being refused late. Two-way. */
	inline constexpr double GArrivalPlanMarginSeconds = 0.05;

	/** MY call: the bake aims the attacker's ready step this many record steps before the victim's play step: the controller's one- to
	 *  two-step model error then lands inside the pinned hold (well under GArrivalOnTimeSeconds), never past the step. Two-way. */
	inline constexpr int32 GArrivalTargetMarginSteps = 2;

	/** One mark before the contact mark, as the departure-stop rule reads it (TheatreFightPairs::DepartureMarksFromPlan fills these). */
	struct FDepartureMarkInfo
	{
		FString Name;
		/** START, or a STOP (it has beats): the character stands there, so it can stand longer. A PASS cannot. */
		bool bCanHold = false;
		/** An "Arrive with" mark (doc 94): its arrival time is tied to another take. */
		bool bSynced = false;
		/** It holds an elastic idle (TheatreRouteTiming::MarkAbsorbsSlack): doc 94's early-follower order - that beat absorbs first. */
		bool bElastic = false;
	};

	/** Where the attacker's slack can be stood BEFORE it walks to the contact mark. MarkIndex INDEX_NONE = nowhere (WhyNone says why). */
	struct FDepartureStop
	{
		int32 MarkIndex = INDEX_NONE;
		FString Name;
		bool bElastic = false;
		FString WhyNone;
	};

	/**
	 * PURE. MY reading of the main agent's "the attacker's previous stop (START or a STOP mark)": walking back from the mark before
	 * ContactMark, the first mark that can hold (START unless the take starts moving; a STOP). A pass-through mark cannot wait and is
	 * walked over - unless it is an "Arrive with" mark, whose arrival a later departure would break: then nowhere. ContactMark <= 0 =
	 * nowhere (no route before the takedown). Marks[0] is START.
	 */
	FDepartureStop FindDepartureStop(const TArray<FDepartureMarkInfo>& Marks, int32 ContactMark, bool bMovingStart);

	/** What the solver already predicted for the attacker's approach to its contact mark (doc 95 3.1 step 3). */
	struct FApproachInput
	{
		/** The last leg (into the contact mark): rounded length, the speed it starts with (0 after START / a STOP), the solved
		 *  natural time and cruise, and whether the director authored its time (then it is never slowed). The leg ends at rest:
		 *  the paired beat makes the contact mark a STOP. */
		double LegLengthCm = 0.0;
		double LegStartSpeedCmS = 0.0;
		double NaturalTravelSec = 0.0;
		double NaturalCruiseCmS = 0.0;
		bool bLegTimeAuthored = false;
		/** The leg's solved gait (0 walk, 1 run, 2 sprint) and its authored one (-1 auto): only a walked leg is trimmed. */
		int32 LegGaitIndex = 0;
		int32 ExplicitGaitIndex = -1;
		/** Seconds from the shot's first frame: the predicted arrival at the contact mark with the natural leg, the turn onto the
		 *  derived yaw after it (0 when under GTurnSkipDeg), and the victim's clip start. */
		double ArriveSec = 0.0;
		double TurnSec = 0.0;
		double LeaderClipStartSec = 0.0;
		/** SlowdownFloorRow's answer. When the leg walks it is the walk row (the trim floor is GArrivalTrimFloorFrac of its cruise). */
		TheatreGenAnimSolver::FGaitRow FloorRow;
		/** FindDepartureStop's answer: where the slack may be stood before the walk. */
		FDepartureStop Departure;
		/** Non-empty = neither the slow-down nor a departure delay may be applied (both need one more solve the caller will not run -
		 *  e.g. the take is also re-timed by an "Arrive with"); the reason is reported. The slack then goes to the trim, then the wait. */
		FString NoReplanReason;
	};

	struct FApproachPlan
	{
		/** The attacker is ready after the victim's clip starts: doc 95 2.4 "late", the bake refuses. Nothing is slowed. */
		bool bLate = false;
		double LateSec = 0.0;
		/** The last leg's time to request (FMarkInput::TravelSeconds on the contact mark). == NaturalTravelSec when not slowed. */
		double TravelSec = 0.0;
		bool bSlowed = false;
		/** The leg's time at the floor cruise (the slowest allowed); == NaturalTravelSec when it cannot be slowed. */
		double SlowestTravelSec = 0.0;
		/** How much LATER the bake's arrival control can make the leg (TravelSec -> the walk at GArrivalTrimFloorFrac); 0 unless walked. */
		double TrimCapacitySec = 0.0;
		/** The plan's early arrival the bake's arrival control walks off (never stood). */
		double TrimSec = 0.0;
		/** The slack stood BEFORE the walk, at Departure (FApproachInput): in its elastic idle when bDepartureElastic, else as a hold
		 *  after its beats (TheatreRouteTiming::FMarkInput::DepartureHoldSeconds). 0 = none. */
		double DepartureDelaySec = 0.0;
		int32 DepartureMarkIndex = INDEX_NONE;
		FString DepartureMarkName;
		bool bDepartureElastic = false;
		/** The LAST RESORT: standing on the contact mark (after the turn) until the victim's clip start - only when no stop before it can
		 *  wait (or the re-plan is not allowed) and the trim cannot take it all. */
		double WaitSec = 0.0;
		/** WaitSec > GArrivalOnTimeSeconds: amber on the card, a warning in the bake. Still bakes. */
		bool bContactWait = false;
		/** Why no slow-down / no departure delay was applied when there was slack (empty otherwise): for the card / log. */
		FString NoSlowReason;
		FString NoDepartureReason;
	};

	/** PURE. How much later than TravelSec a walked leg of LegLengthCm can arrive when walked at GArrivalTrimFloorFrac of WalkRow's cruise
	 *  with WalkRow's ramps (from min(LegStartSpeed, that cruise) to rest). 0 for an empty leg / no cruise / a leg already that slow. */
	double ArrivalTrimCapacitySec(double LegLengthCm, double LegStartSpeedCmS, double TravelSec, const TheatreGenAnimSolver::FGaitRow& WalkRow);

	/**
	 * PURE. THE approach rule, shared by the preview and the bake. slack = LeaderClipStartSec - (ArriveSec + TurnSec).
	 *   slack < 0 (beyond 1e-6 s)  -> late, LateSec = -slack (the bake refuses). Nothing else.
	 *   1. SLOW (lead Q2, unchanged): unless the leg's time is authored, the leg is empty, or it already cruises at or below the floor,
	 *      TravelSec = min(Natural + slack, SlowestTravelSec) - SlowestTravelSec = TheatreGenAnimSolver::SolveTrapezoidTimeSec of the leg
	 *      at the floor cruise with the floor's ramps, from min(LegStartSpeed, floor cruise) to rest. rest = slack - (TravelSec - Natural).
	 *   2. With a departure stop: TrimSec = min(rest, GArrivalPlanMarginSeconds, TrimCapacitySec), DepartureDelaySec = rest - TrimSec.
	 *      Without one (or NoReplanReason): TrimSec = min(rest, TrimCapacitySec), WaitSec = rest - TrimSec (the last resort).
	 * MINE: only the LAST leg is slowed and trimmed (earlier legs may carry their own beats and timing). The real solve of the requested
	 * TravelSec / departure delay may differ from this single trapezoid by a few steps: the bake's arrival control (PlanArrivalTrim)
	 * absorbs that, and any residue lands in the pinned hold, never in the clip start. Two-way.
	 */
	FApproachPlan PlanApproach(const FApproachInput& In);

	// ---- the bake's arrival control (doc 95 "As built (no wait at contact)") --------------------------------------------------------

	struct FArrivalTrimInput
	{
		/** Path distance still to walk to the contact mark (2D cm) and the seconds until the step the attacker should stand on it. */
		double RemainingCm = 0.0;
		double SecondsLeft = 0.0;
		/** The ground speed now, the leg's planned cruise (never exceeded: late stays late, the rule since C4b), the trim floor and the
		 *  gait's stop decel (the approach ramp the driver ends the leg on, ComputeApproachSpeedCap), and the step. */
		double CurrentSpeedCmS = 0.0;
		double LegCruiseCmS = 0.0;
		double FloorCmS = 0.0;
		double StopDecelCmS2 = 0.0;
		double Dt = 0.0;
	};

	struct FArrivalTrim
	{
		/** The cruise to drive (UTheatreNavDriverComponent::MaxSpeedCmS) this step. */
		double CruiseCmS = 0.0;
		/** The cruise that would land exactly on time (before the clamp); <= 0 when not computable. */
		double RequiredCmS = 0.0;
		/** RequiredCmS was under the floor: the residue is early (the pinned hold takes it). */
		bool bAtFloor = false;
		/** Even the best cruise cannot arrive by then (late, or no time left): CruiseCmS = the leg's cruise. */
		bool bCannotMakeIt = false;
	};

	/**
	 * PURE. Closed-loop arrival, re-solved every step from what is LEFT: with a cruise v and the stop ramp at decel a ending on the mark,
	 * the walk takes T(v) = d / v + v / (2 a) (for d >= v^2 / 2a); RequiredCmS solves T(v) = SecondsLeft, v = a (T - sqrt(T^2 - 2 d / a))
	 * (the smaller root: the cruise regime). CruiseCmS = clamp(RequiredCmS, FloorCmS, LegCruiseCmS), and never dropping faster than the
	 * stop decel per step below the current speed (no braking jerk; the controller catches up next step). T^2 < 2 d / a, no time or no
	 * decel = bCannotMakeIt (leg cruise). A floor above the leg cruise = the leg cruise (never faster than planned).
	 */
	FArrivalTrim PlanArrivalTrim(const FArrivalTrimInput& In);

	/**
	 * PURE. The bake's "residue to a hold at departure if detected early enough": when the attacker is about to LEAVE its departure stop
	 * on LeaveStep, the plan says it is ready PlannedReadyAfterLeaveSec later. Steps it would be early against TargetReadyStep beyond what
	 * the trim can absorb (TrimCapacitySec, whole steps) are stood here, before the walk. 0 = none (on plan, late, or inside the trim).
	 */
	int32 DepartureHoldSteps(int32 LeaveStep, double PlannedReadyAfterLeaveSec, int32 TargetReadyStep, double TrimCapacitySec, double Dt);

	/** PURE. The longest stand on the contact mark (whole record steps, besides the turn) that still reads ON TIME in the bake: the
	 *  GArrivalTargetMarginSteps the arrival control aims early ON PURPOSE, plus GArrivalOnTimeSeconds of controller / step-grid noise.
	 *  MY call (2026-10-25, after sh003 read "5 steps (0.069 s) - LAST RESORT: OVER the on-time limit" for a stand that was 2 margin
	 *  steps + 3 steps of noise): the old test compared the whole stand, margin included, against 0.06 s. 0 for Dt <= 0. Two-way. */
	int32 ArrivalOnTimeSteps(double Dt);
	bool IsArrivalStandOnTime(int32 StoodSteps, double Dt);

	// ---- arrive FACING the derived yaw: the implicit approach point (doc 95 "As built (arrive facing + proposal victim)") -------------

	/**
	 * The lead (2026-10-25, on the attacker's 0.85 s turn in place before its punch, verbatim): "since we have the pose info and
	 * everything, we should theoretically be able to blend to the correct pose faster than stand about a bit and then punch." The main
	 * agent's design: plan the last leg THROUGH an implicit approach point set back from the contact mark along the derived facing, so the
	 * final straight is walked already heading the right way and the nav driver (which faces its velocity) arrives facing the derived yaw.
	 * The point is never a mark: nothing in the route file changes, the director never sees it (TheatreGenAnimSolveWorld::FLegApproach).
	 *
	 * MY calls (two-way): the distance is half the leg's straight length clamped to [GApproachMinCm, GApproachMaxCm] (a short leg is not
	 * made to detour far); the corner fillet at the point is clamped by TheatreNavCornerRounding to half of each adjacent segment, so at
	 * least half the distance is walked dead straight on the derived heading before the stop ramp. Orientation blending during the walk
	 * was REJECTED: the driver faces its velocity on purpose (TheatreNavDriverComponent "Orientation"), and facing away from the velocity
	 * reads to motion matching as a strafe - a side-step cycle into the takedown.
	 */
	inline constexpr double GApproachMinCm = 60.0;
	inline constexpr double GApproachMaxCm = 100.0;
	/** MY call: the navmesh may move the approach point at most this far (2D) when it snaps it; farther = the spot is off the walkable area. */
	inline constexpr double GApproachMaxSnapCm = 10.0;
	/** MY call: the walk may turn at most this much AT the approach point (rounded at walking pace); more doubles back past the contact spot. */
	inline constexpr double GApproachMaxCornerDeg = 135.0;
	/** MY call (the main agent's "~20 deg"): a standing turn still left on the contact mark at or above this is amber on the card and a
	 *  warning in the bake (the approach point could not be used, or its straight was bent by the navmesh). */
	inline constexpr double GArrivalTurnWarnDeg = 20.0;

	/** PURE. The approach point's distance behind the contact mark for a leg whose straight (2D) length is LegStraightCm. */
	double ApproachDistanceCm(double LegStraightCm);

	/** PURE. The point DistanceCm behind ContactCm, opposite the yaw (UE: yaw 0 looks +X, + turns toward +Y); Z = the contact's. */
	FVector ApproachPointFor(const FVector& ContactCm, double YawDeg, double DistanceCm);

	/** PURE. The planar turn (deg, 0..180) a walk makes at Via going From -> Via -> To; 0 when either segment is shorter than 1e-3 cm. */
	double PlanarCornerDeg(const FVector& From, const FVector& Via, const FVector& To);

	// ---- the stale check and the start correction (doc 95 sections 2.2 and 3.3) ------------------------------------------------

	/** Doc 95 2.2 (doc 79:187's tolerance): the attacker's stored contact mark reads PAIR_MARK_STALE beyond this from the derived
	 *  spot. MINE: only the DISTANCE is compared - the attacker's mark stores no facing (the attacker turns onto the derived yaw at
	 *  plan time, C1 as built point 7), so there is no stored yaw to be stale. GPairMarkStaleDeg is kept for the bake's record line. */
	inline constexpr double GPairMarkStaleCm = 2.0;
	inline constexpr double GPairMarkStaleDeg = 2.0;

	/** MINE (doc 95 3.3, two-way): the residual between where the attacker stands at its clip start and the target is blended into
	 *  its root over this long, and refused beyond these limits or when it would not finish before the first hit. */
	inline constexpr double GStartCorrectionSeconds = 0.2;
	inline constexpr double GStartCorrectionMaxCm = 10.0;
	inline constexpr double GStartCorrectionMaxDeg = 10.0;
	/** The bake's record warns on a correction above these (doc 95 3.3 step 5). */
	inline constexpr double GStartCorrectionWarnCm = 2.0;
	inline constexpr double GStartCorrectionWarnDeg = 2.0;

	struct FStartCorrection
	{
		/** Target - actual: planar + vertical cm (Z kept: a tiny ground difference is corrected too), wrapped yaw deg. */
		FVector DeltaCm = FVector::ZeroVector;
		double DeltaYawDeg = 0.0;
		/** Planar distance of DeltaCm (the limit is planar, like every pair measure). */
		double DistanceCm = 0.0;
		double Seconds = GStartCorrectionSeconds;
		bool bRefused = false;
		/** One plain sentence with the numbers when refused. */
		FString Why;
	};

	/** PURE. Actual = the attacker's feet + yaw on its clip-start step, Target = the pose the victim's RECORDED clip-start pose derives.
	 *  ContactRealSeconds = real seconds from the clip start to the first hit. Refused: > GStartCorrectionMaxCm planar, >
	 *  GStartCorrectionMaxDeg, or a first hit at or before the blend's end. */
	FStartCorrection PlanStartCorrection(const FContactPose& Actual, const FContactPose& Target, double ContactRealSeconds);

	/** PURE. The fraction of the correction applied by TSinceStart seconds after the clip start: linear, 0 at 0, exactly 1 from
	 *  Seconds on. The ramp ENDS exact when the bake tracks the ABSOLUTE applied amount (Delta * Fraction(t)) and moves the root by the
	 *  difference from what it already applied - never by summing per-step increments, which leaves float residue. */
	double StartCorrectionFraction(const FStartCorrection& C, double TSinceStart);
}
