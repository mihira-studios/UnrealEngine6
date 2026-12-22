// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteJump - the ballistic jump: a planner (PURE) and a root owner (doc 90 §3), beside TheatreRouteMontage's montage consumer.
// Built for the jump spike (TheatreJumpSpike.cpp, Theatre.GenAnim.JumpSpike); the Route bake does NOT call it yet (the planner piece,
// the bake owner wiring and the record rows are the integration slice). The spike is its harness.
//
// THE ARC (doc 90 §3.2). Plan the flight time, round it to a WHOLE number of fixed steps N, then solve the launch velocity so the arc
// lands EXACTLY on the planned point at step N:
//     T = N * dt,   Vh = (L - A)_xy / T,   Vz = (dz + 0.5 * g * T^2) / T
// and place the body at P_k = A + Vh*(k*dt) + Z*(Vz*(k*dt) - 0.5*g*(k*dt)^2) every step, ABSOLUTELY (SetActorLocation, no running sum).
// Every number is a closed-form function of the plan and the step index: no physics, no Chaos, no ABP feedback into the root, so two
// runs put the root at bit-identical points and the landing error is floating-point residue.
//
// FLIGHT TIME RULE (two-way, the planner's argument):
//   Momentum (doc 90 §3.2 step 2, the default) - T0 = d / v_in: no horizontal speed pop at take-off; the apex is whatever that
//             flight time needs. On paper, for the spike's default 200 cm take-off -> landing: the Neutral walk (200 cm/s) is a
//             1.0 s flight with a 122.5 cm apex (close to GASP's ~128 cm); the Relaxed walk (165 cm/s) a 1.21 s flight with a ~180 cm
//             apex; the Neutral run (500 cm/s) a 0.40 s hop with a ~20 cm apex. The apex is NOT bounded by this rule.
//   LaunchSpeed - T0 from a fixed vertical launch speed (Mover's default JumpUpwardsSpeed 500 cm/s, CommonLegacyMovementSettings.h:133,
//             the speed GASP's clips were authored around): a ~128 cm apex on the flat; the horizontal speed then changes at take-off.
//   Which one a Route bake uses is the integration slice's (and the lead's) call; the spike runs both (flight=).
//   Apex (route-baker/7, the Route bake's gap jumps) - T from a natural ~40 cm apex, Vh = max(approach, what the gap needs): see
//             "THE GAP FLIGHT RULE" below. A Route DROP still uses Momentum (a step-off).
//
// THE OWNER. Release the driver (TheatreRouteMontage::ReleaseDriver) -> N closed-form steps with the pawn seam InAir (or Traversing for
// the montage-chain fallback) -> touchdown on step N: seam cleared, the landing pulse (JustLanded + LandVelocity) when asked, the
// forecast cleared, the driver handed the root back (no velocity reset: the walk continues). Never hands back before touchdown (the
// driver would glide the body down at 900 cm/s and report OnGround - doc 90 §3.1).
//
// THE GROUND TRACE TRAP (doc 90 §3.1). TheatreRouteMontage::TraceGroundUnder looks down only max(AgentHeight, 50) = 180 cm and its
// descent treats a miss as "unknown, not airborne". The jump does NOT use it: TraceJumpGround reaches GTraceBelowLowestCm below the
// lower of the take-off and the landing, so a gap floor or a drop of several metres is found, and nothing here infers "airborne" from
// a trace at all (the owner KNOWS it is airborne: it is between take-off and step N). The vault's trace is untouched.
//
// CONTACT GUARD (doc 90 §3.2 step 7). Each step traces the ground under the new feet from the higher of the two step ends; feet more
// than GContactToleranceCm under it is a CONTACT (plan and stage disagree: a lip, a moved prop). It is COUNTED and REPORTED, never
// corrected - lifting the body would break the closed form the determinism gate measures. The spike's landing gate requires 0.
//
// Game thread only, except the PURE functions. UE world space, cm, Z up.
// =====================================================================================

#include "CoreMinimal.h"
#include "Actors/TheatreCharacterProxy.h"
#include "Animation/TheatreJumpArc.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "Blocking/TheatreRouteDetect.h"
#include "Blocking/TheatreRouteMontage.h"
#include "Engine/HitResult.h"

class FJsonObject;
class UPrimitiveComponent;
class UTheatreNavDriverComponent;

namespace TheatreRouteJump
{
	// ---- constants (each: where it came from) ----------------------------------------------------------------------------------

	/** Gravity, cm/s^2: the same constant the montage descent's ballistic phase uses (TheatreRouteMontage::GDescentGravityCmS2). */
	inline constexpr double GGravityCmS2 = TheatreRouteMontage::GDescentGravityCmS2;
	/** Mover's default JumpUpwardsSpeed (CommonLegacyMovementSettings.h:133). GASP's own asset value is UNVERIFIED (doc 90 §3.2 step 6). */
	inline constexpr double GMoverJumpUpwardsSpeedCmS = 500.0;
	/** TWO-WAY DEFAULT: the jump's ground trace reaches this far below the lower of take-off and landing (doc 90 §3.1 trap). 5 m covers
	 *  any gap floor or drop a director would block a jump over; deeper ground reads as a miss (the seam falls back to the landing). */
	inline constexpr double GTraceBelowLowestCm = 500.0;
	/** TWO-WAY DEFAULT: feet this far under the traced ground count as a contact. Above physics' float residue on a box top (~1e-4 cm),
	 *  three orders below the 1 cm landing gate. */
	inline constexpr double GContactToleranceCm = 0.1;
	/** Refuse a flight longer than this many seconds (a ~78 m drop): a typo, not a jump. */
	inline constexpr double GMaxFlightSeconds = 4.0;

	enum class EFlightTimeRule : uint8
	{
		/** T0 = d / v_in (doc 90 §3.2 step 2). */
		Momentum,
		/** T0 from a fixed vertical launch speed (LaunchSpeedCmS). */
		LaunchSpeed,
		/** T0 from a target apex over the take-off (route-baker/7 flight rule, PlanApexGapJump). PlanGapJump refuses it. */
		Apex,
	};

	const TCHAR* FlightTimeRuleName(EFlightTimeRule Rule);

	/** A planned jump: the arc plus the numbers the log and the gates need. */
	struct FJumpPlan
	{
		FTheatreJumpArc Arc;
		double Dt = 1.0 / 72.0;
		/** N: the landing step (the arc's flight time is N * Dt). >= 1. */
		int32 Steps = 0;
		EFlightTimeRule Rule = EFlightTimeRule::Momentum;
		/** T0 before quantisation. */
		double FlightSecondsRaw = 0.0;
		double DistanceCm = 0.0;       // |L - A| horizontal
		double DropCm = 0.0;           // L.z - A.z (negative = down)
		double EntrySpeedCmS = 0.0;    // v_in
		double HorizontalSpeedCmS = 0.0; // |Vh| after the solve
		double ApexOverTakeOffCm = 0.0;  // highest feet Z over A.z on [0, T]
		double ApexSeconds = 0.0;
		/** Vertical velocity at touchdown, analytic (dP/dt at T). */
		double TouchdownVzCmS = 0.0;
	};

	/**
	 * PURE. A gap jump from TakeOff to Landing (both feet, the landing ground already traced). EntrySpeedCmS = v_in (Momentum rule) and
	 * LaunchSpeedCmS (LaunchSpeed rule) - the other is ignored. False + OutError when it cannot be planned (zero distance, no entry
	 * speed, a landing the launch speed cannot reach, a flight over GMaxFlightSeconds). Never clamps silently.
	 * bRoundStepsUp: the flight is quantised to whole steps by rounding T0 / dt to the NEAREST step (default - every caller before
	 * route-baker/10's SHORT), or UP, so the arc's horizontal speed never exceeds the Momentum entry speed (RUNUPSHORT: the arc may not
	 * fly faster than the run-up reaches).
	 */
	bool PlanGapJump(const FVector& TakeOff, const FVector& Landing, double EntrySpeedCmS, EFlightTimeRule Rule, double LaunchSpeedCmS,
		double Dt, double GravityCmS2, FJumpPlan& Out, FString& OutError, bool bRoundStepsUp = false);

	/**
	 * PURE. A step-off drop (doc 90 §3.2 step 2: vertical launch 0, T0 = sqrt(-2 dz / g), the landing DERIVED as A + dir * v_in * T0 at
	 * LandingGroundZ), then quantised and solved like a gap jump (so Vz comes out a hair off 0). Not used by the spike (it runs a gap
	 * jump); here for the jump-down integration and pinned by the unit tests. False when LandingGroundZ is not below TakeOff.Z.
	 */
	bool PlanDropJump(const FVector& TakeOff, const FVector& Direction, double EntrySpeedCmS, double LandingGroundZ, double Dt,
		double GravityCmS2, FJumpPlan& Out, FString& OutError);

	/** PURE. The feet at step K (0 = take-off, Steps = landing), closed form, t = K * Dt. */
	FVector FeetAtStep(const FJumpPlan& Plan, int32 K);

	/**
	 * PURE (route-baker/7). The flight time of the arc whose highest point is ApexOverTakeOffCm over the take-off and which lands DzCm
	 * above it (negative = lower), rounded to whole steps:
	 *     Vz0 = sqrt(2 g h),   T0 = (Vz0 + sqrt(Vz0^2 - 2 g dz)) / g   (the descending root; level: T0 = 2 sqrt(2h / g))
	 * with h = max(ApexOverTakeOffCm, dz) (a landing higher than the target apex is reached at the top of its arc). Returns N >= 1;
	 * OutRawSeconds = T0. 0 + OutError when the inputs are not finite / positive.
	 */
	int32 ApexFlightSteps(double DzCm, double ApexOverTakeOffCm, double Dt, double GravityCmS2, double& OutRawSeconds, FString& OutError);

	/** PURE: the closed-form arc from TakeOff that lands EXACTLY on Landing at step N (T = N x Dt): Vh = (L - A)_xy / T,
	 *  Vz = (dz + g T^2 / 2) / T; the derived numbers filled. EntrySpeedCmS / Rule / FlightSecondsRaw are recorded as given. */
	FJumpPlan SolveArcInSteps(const FVector& TakeOff, const FVector& Landing, int32 Steps, double Dt, double GravityCmS2, EFlightTimeRule Rule,
		double EntrySpeedCmS, double FlightSecondsRaw);

	// ---- A JUMP ON A ROUTE LEG (doc 91 steps 2-3): placement + validity, PURE -------------------------------------------------
	//
	// The decision is TheatreRouteDetect::DetectJump's (edges along the leg). Here: the take-off GTakeOffInsetCm before the take-off
	// edge (never behind the leg's start - it is then the start), the planned landing one agent radius + GLandingExtraInsetCm past the
	// landing edge, drop vs gap, the arc, and what the bake cannot do. Gap length and obliqueness are NEVER INVALID (lead's rulings:
	// sizes are guidelines; INVALID only for what the bake cannot do).
	//
	// DROP vs GAP: today's (route-baker/6) classifier, unchanged - a leg a step or more down whose MOMENTUM gap plan needs a downward
	// launch (or has none) is a DROP: a step-off at the approach speed, the landing derived, exactly as before.
	//
	// THE GAP FLIGHT RULE (route-baker/7; lead 2026-10-14 after a 375 cm walk hop: "you need to boost the guy in the direction of travel
	// + jump apex. don't worry if the jump apex carries it a little over the target area"; the extra speed: "Build it on the run-up"):
	//   T = ApexFlightSteps(dz, GApexTargetCm) x dt          the flight a natural ~40 cm apex gives
	//   Vneeded = D / T                                       D = take-off -> planned landing, horizontal
	//   RUN-UP (route-baker/10, replaces /7's take-off BOOST) approach <= Vneeded: the leg into the take-off ACCELERATES to the launch
	//          speed at the run-up gait's start accel (sprint, the measured table: Neutral 456.6 cm/s^2), capped at that gait's cruise
	//          (Neutral sprint 700 cm/s). Top = min(Vneeded, sprint cruise[, the solve's reach - see RunUpReachCapCmS]); the speed-up starts
	//              RunUpLengthCm = (Top^2 - approach^2) / (2 a_sprint)
	//          before the take-off, never before the walk has the approach speed (from a standstill: approach^2 / (2 a_leg) after the leg's
	//          start; from a PASS: the leg's start) - L = the straight distance start -> take-off. Without that room the run-up reaches
	//              Reach = min(Top, sqrt(approach^2 + 2 a_sprint L))                         a moving start
	//              Reach = min(Top, sqrt(2 a_leg x + 2 a_sprint (L - x)))                    a standstill, x = the walk-up if a_leg > a_sprint, else 0
	//          else Reach = Top. The card's gait label and the authored gait are NOT changed (the bake forces the run-up gait on the run-up
	//          section only, then the leg's own gait after the landing).
	//          Reach >= Vneeded - GRunUpSpeedToleranceCmS -> RUNUP: Vh = Vneeded, lands exactly on the planned landing (no speed jump at the
	//          hand-off: the walk arrives at the launch speed).
	//          Reach short of it -> SHORT (lead: "amber warning only if even sprint can't reach it within the run-up (then use the best
	//          reachable speed and recompute the arc honestly)"): the momentum arc AT Reach onto the planned landing (T = D / Reach - the
	//          character lands where the director put the mark, the arc is taller than the target apex: that is what Reach can do), amber.
	//          Not a boost: nothing adds speed at the take-off any more.
	//   CARRY  approach > Vneeded: Vh = approach (never slow the character), same T, lands (approach - Vneeded) x T PAST the planned
	//          landing, on the ground there (re-solved onto it: exact). Unchanged.
	//   FLAT   (main-agent fallback) CARRY's landing has no ground at the mark's surface: the momentum arc instead - T = D / approach,
	//          exactly on the planned landing, a flatter arc (apex under the target). Only if that also fails: the existing refusals. Unchanged.
	// The branch is in the result (Flight), the fingerprint and the logs.

	/** Which flight a planned jump got (see the block comment). */
	enum class EJumpFlight : uint8
	{
		/** A drop: today's step-off (vertical launch 0, the landing derived from the approach speed). */
		StepOff,
		/** Route-baker/10: the run-up reaches the speed the gap needs at the target apex (>= the approach): Vh = that speed, lands on the
		 *  planned landing. (Replaces /7's Boost, which added the speed AT the take-off.) */
		RunUp,
		/** Vh = the approach (faster than needed): the target apex's flight, landing past the planned landing. */
		Carry,
		/** CARRY's landing had no room: the momentum arc (T = D / approach) onto the planned landing. */
		Flat,
		/** Route-baker/10: even the run-up gait cannot reach the needed speed within the run-up: the momentum arc at the speed it DOES
		 *  reach (T = D / reach) onto the planned landing - taller than the target apex; amber. */
		RunUpShort,
	};

	/** "stepoff" | "runup" | "carry" | "flat" | "runupshort". */
	const TCHAR* JumpFlightName(EJumpFlight Flight);

	/** Codes this placement adds (stable strings). JUMP_UP_NOT_OFFERED / JUMP_NO_LANDING are TheatreRouteDetect::JumpCodes. */
	namespace Codes
	{
		/** A stored jump on a leg whose ground never drops away (nothing to jump). */
		inline constexpr const TCHAR* NotAJump = TEXT("NOT_A_JUMP");
		inline constexpr const TCHAR* JumpNoRunUp = TEXT("JUMP_NO_RUN_UP");
		inline constexpr const TCHAR* JumpArcBlocked = TEXT("JUMP_ARC_BLOCKED");
		inline constexpr const TCHAR* JumpFlightTooLong = TEXT("JUMP_FLIGHT_TOO_LONG");
		/** Shared with the crossing: no ground at the mark's surface under the landing (box too narrow, a drop carried past it). */
		inline constexpr const TCHAR* NoRoomToLand = TEXT("NO_ROOM_TO_LAND");
	}

	/** TWO-WAY DEFAULTS (doc 91 section 1.3, the spike's own numbers TheatreJumpSpike.cpp:120-121). */
	inline constexpr double GTakeOffInsetCm = 10.0;
	inline constexpr double GLandingExtraInsetCm = 6.0;
	/** THE gap flight rule's natural apex over the take-off (lead 2026-10-14: "~40 cm"). ONE place: the planner, its tests, the logs.
	 *  (Retired with route-baker/7: the "this gap needs a run" amber - no gap flies higher than this now - and the ~128 cm "higher
	 *  than any jump the animation set was made for" line, unreachable at this apex.) */
	inline constexpr double GApexTargetCm = 40.0;
	/** The climb guideline top reused for a drop (doc 90 section 4). */
	inline constexpr double GHeavyDropCm = 275.0;
	/** Route-baker/10 TWO-WAY DEFAULT: a run-up that reaches the needed speed to within this is a RUNUP (lands exactly, Vh = needed);
	 *  further short is SHORT. The same 1 cm/s the planner's one re-plan uses to call a solved take-off speed "different". */
	inline constexpr double GRunUpSpeedToleranceCmS = 1.0;
	/** Route-baker/10: the gait the run-up section is driven at (sprint - the lead's "capped at sprint"). */
	inline constexpr int32 GRunUpGaitIndex = 2;
	/** The capsule sweep along the arc: the agent radius minus this, lifted this far above the feet (so the surfaces the feet start
	 *  and end on are never "hits"). TWO-WAY DEFAULTS. */
	inline constexpr double GSweepRadiusShrinkCm = 2.0;
	inline constexpr double GSweepLiftCm = 10.0;

	/** The bake's fixed step: 1 / (24 x TheatreShotSim::GSubsteps) = 1/72 s. ONE reader (planner, preview, bake). */
	double RouteStepSeconds();

	/** A capsule sweep along one arc step (feet From -> To): empty = clear, else the plain name of what it hits. Injected (world). */
	using FArcSweep = TFunction<FString(const FVector& FeetFrom, const FVector& FeetTo)>;

	/** One hit of an arc step's multi-sweep, reduced to what the blocker rule reads (the world side fills it). */
	struct FArcHitFacts
	{
		bool bBlocking = false;
		bool bStartPenetrating = false;
		/** TheatreGround::IsStageGround: stage geometry, not a pawn / character proxy / nav mark / editor-only helper. */
		bool bStageGround = false;
		/** The obstacle prim the hit resolves to (TheatreRouteTraversal::ResolveObstaclePrimPath of the hit's prim; the raw prim when
		 *  that is empty); empty = no prim. */
		FString PrimPath;
		/** What to call it when it blocks (the prim, else the component's name). */
		FString Name;
	};

	/** PURE - THE ARC BLOCKER RULE (review fix 2): the FIRST hit (in sweep order) that is blocking, not already overlapping at the
	 *  step's start, stage ground, and NOT on one of the surfaces the jump leaves or lands on (IgnoredPrims: a slow step-off's
	 *  capsule clips the corner of its own top, and the landing surface is where it is meant to arrive). Empty = clear. */
	FString FirstArcBlocker(TConstArrayView<FArcHitFacts> Hits, const TSet<FString>& IgnoredPrims);

	struct FJumpLegInput
	{
		TheatreRouteDetect::FJumpDetection Detection;
		/** v_in: the APPROACH speed - the cruise of the gait on the leg into the landing mark (later the solved one), the speed the walk
		 *  has where a run-up would start. A faster approach than the gap needs CARRIES; a slower one gets a RUN-UP - see the flight rule. */
		double EntrySpeedCmS = 0.0;
		/** 0 walk / 1 run / 2 sprint (the gait that speed belongs to). Not read by the planner since route-baker/7 (its only reader was
		 *  the retired "this gap needs a run" line); kept for callers. */
		int32 GaitIndex = 0;
		/** Route-baker/10 - THE RUN-UP GAIT (GRunUpGaitIndex = sprint) from the measured table, the caller's (UObject-free here): its cruise
		 *  caps the run-up, its start accel is the run-up's. Either <= 0 = no run-up can be planned (a gap that needs more than the approach
		 *  is then refused NOT_EVALUATED - a caller error, never a silent boost). */
		double RunUpTopCmS = 0.0;
		double RunUpAccelCmS2 = 0.0;
		/** Route-baker/10: the start accel of the LEG's own gait (the measured row of GaitIndex). Read only when bStartsAtRest: the walk
		 *  from a standstill reaches EntrySpeedCmS after EntrySpeedCmS^2 / (2 x this), and a run-up cannot start before it has (the
		 *  solver times that first stretch at this accel). <= 0 = no walk-up is reserved (a short leg then sprints from the standstill). */
		double ApproachAccelCmS2 = 0.0;
		/** Route-baker/10, the planner's ONE re-plan (TheatreRouteTraversal step 4c): the speed the SOLVED run-up actually reached at the
		 *  take-off, when that is short of what this plan expected. Caps the run-up (the arc is then planned at what the drive reaches). */
		TOptional<double> RunUpReachCapCmS;
		/** Review fix 16: the mark the leg starts on is a STOP (START, or a mark with beats): the character stands there. A take-off AT
		 *  that mark (within GTakeOffInsetCm of the edge) then has no run-up at all - JUMP_NO_RUN_UP before any solve. */
		bool bStartsAtRest = false;
		double AgentRadiusCm = 34.0;
		/** The stage ground (required). */
		TheatreRouteCrossing::FGroundQuery GroundAt;
		/** Optional: unset = the arc is not swept (pure tests, or a caller with no world). */
		FArcSweep Sweep;
		/** Card names: the mark the leg leaves and the landing mark. */
		FString FromMarkName;
		FString LandingMarkName;
		double Dt = 1.0 / 72.0;
		double GravityCmS2 = GGravityCmS2;
	};

	struct FJumpLegResult
	{
		bool bValid = false;
		FString Code;
		FString Reason;
		/** Amber (never refusals). */
		TArray<FString> Warnings;
		/** "drop" (a step off, vertical launch 0, the landing derived) or "jump" (a gap jump to the planned landing). */
		bool bDrop = false;
		FVector TakeOff = FVector::ZeroVector;
		FVector Landing = FVector::ZeroVector;
		/** Valid when bValid (and when only the sweep refused it). */
		FJumpPlan Plan;
		double GapCm = 0.0;
		double DropCm = 0.0;
		double ApexCm = 0.0;
		/** The landing is at or past the landing mark along the jump (GLandingIsArrivalToleranceCm): it IS the mark's arrival. */
		bool bLandingIsArrival = false;
		/** Signed: landing along the jump minus the mark's (> 0 = past it). */
		double LandingPastMarkCm = 0.0;
		/** Route-baker/7: which flight the arc got (StepOff for a drop). */
		EJumpFlight Flight = EJumpFlight::StepOff;
		/** The speed the gap needs at the target apex's flight (D / T); 0 for a drop. */
		double NeededSpeedCmS = 0.0;
		/** The horizontal launch speed |Vh| the arc flies (= Plan.HorizontalSpeedCmS). */
		double LaunchSpeedCmS = 0.0;
		/** CARRY: how far past the planned landing it lands, (approach - needed) x T, along the jump; 0 otherwise. */
		double CarriedPastCm = 0.0;
		/** The planned landing (edge + radius + inset, on the mark's surface) - what RUNUP / SHORT / FLAT land on and CARRY lands past. */
		FVector PlannedLanding = FVector::ZeroVector;

		// ---- Route-baker/10: THE RUN-UP (RUNUP / SHORT only; all 0 / false otherwise) -----------------------------------------------
		/** The approach speed the plan assumed where the speed-up starts (= the input EntrySpeedCmS). */
		double ApproachSpeedCmS = 0.0;
		/** The run-up's top speed = the take-off speed it is planned to reach (RUNUP: ~Vneeded; SHORT: the best reachable). The bake drives
		 *  the run-up section at exactly this top speed, so the walk arrives at the take-off at the arc's own horizontal speed. 0 = none. */
		double RunUpSpeedCmS = 0.0;
		/** How far before the take-off the speed-up starts (along the leg; the stitch measures it back along the approach path). */
		double RunUpLengthCm = 0.0;
		/** The speed-up start on the straight start -> take-off line (the preview's point; the stitch places its own on the path). */
		FVector RunUpStart = FVector::ZeroVector;
		/** The run-up needed more room than the leg has: it starts where the leg starts (and Reach is what that room gives). */
		bool bRunUpFromLegStart = false;
		/** The gait the run-up section is driven at (GRunUpGaitIndex) and its start accel, as planned. */
		int32 RunUpGaitIndex = INDEX_NONE;
		double RunUpAccelCmS2 = 0.0;
	};

	/** "jump" | "drop". */
	const TCHAR* JumpClassName(const FJumpLegResult& R);

	/** PURE: placement + the arc + validity (see the block comment). Detection.Decision must be Jump (else returned invalid with the
	 *  detection's code / reason). */
	FJumpLegResult ResolveJumpLeg(const FJumpLegInput& In);

	/** PURE (doc 91 section 3, for the bake): the arc re-solved from where the feet ACTUALLY are at the hand-off, with the PLANNED N
	 *  (the landing stays exact, the flight time stays N x dt - preview and bake time the jump identically). */
	bool ReplanFromTakeOff(const FJumpPlan& Planned, const FVector& ActualTakeOffFeet, FJumpPlan& Out, FString& OutError);

	/** PURE: the feet every EverySeconds from the take-off, then the landing (the preview's arc). */
	TArray<FVector> ArcSamples(const FJumpPlan& Plan, double EverySeconds = 1.0 / 24.0);

	/** Stable text the bake records / fingerprints (whole numbers). A drop: "drop|gap=<cm>|drop=<cm>|n=<steps>|v=<cm/s>" (unchanged by
	 *  route-baker/7). A gap jump: "jump|gap=<cm>|drop=<cm>|n=<steps>|v=<approach cm/s>|vh=<launch cm/s>|flight=<carry|flat>" - the /7
	 *  keys, so a gap jump baked under /6 (no vh / flight) reads out of date. Route-baker/10: a run-up jump adds "|runup=<cm>" with
	 *  flight=<runup|runupshort> (a /7-/9 "flight=boost" jump reads out of date; carry / flat / drop strings are unchanged). */
	FString JumpFingerprint(const FJumpLegResult& R);

	// ---- VAULT-THEN-DROP (2026-11-11, lead: "do the vault then drop now; this is unacceptable") - PURE -------------------------
	//
	// A vault / hurdle whose far floor (the stage ground under the clip's FLAT landing, TheatreRouteCrossing::PlaceTakeOffAndLanding's
	// Landing.Z) is more than GVaultDropMinCm BELOW the take-off's surface. The clip plays to its hand-back C - the frame, past the far
	// face, where its root is back at the take-off's height: exactly the landing the crossing already measures (LandingAlongCm), so C =
	// that landing's XY at the TAKE-OFF's Z - and the character then FALLS on the jump's closed-form arc, seeded with the clip root's
	// MEASURED velocity at C (TheatreBeatClips::FTraversalFacts::HandBackVelocityCs: horizontal along the crossing AND vertical):
	//     T0 = (Vz0 + sqrt(Vz0^2 + 2 g (Zc - Zfloor))) / g        the descending root onto the far floor
	//     landing XY = C + dir x Vh x T0                            the stage ground re-queried THERE (none, or not within GVaultDropMinCm
	//                                                               of the far floor = NO_ROOM_TO_LAND, the crossing's code)
	//     N = max(1, round(T0 / dt)); SolveArcInSteps(C, landing on that ground, N)   lands exactly; Vh / Vz within one step's
	//                                                               quantisation of the seed (logged, never hidden)
	// The piece the solver times = ClipSteps + N whole steps, ClipSteps = max(1, round(clip seconds to C / dt)). The bake stops the clip
	// on step hand-off + ClipSteps and flies the arc with the jump owner (ReplanFromTakeOff from the real feet, the planned N), then the
	// jump's touchdown / landing pulse / walk-on apply. A crossing that is NOT a vault-then-drop gets PlanVaultDrop's default result
	// (bVaultDrop false, every other field default) and is planned and baked exactly as before.

	/** The trigger: the far floor more than this below the take-off's surface (strictly) - the detector's step height (decision 1). */
	inline constexpr double GVaultDropMinCm = TheatreRouteDetect::GStepUpCm;
	/** A clip that hands back slower than this along the crossing has no momentum to carry it off the far side (refused, never a fall
	 *  straight down beside the far face). TWO-WAY DEFAULT: the same 1 cm/s floor PlanGapJump / PlanDropJump put on an entry speed. */
	inline constexpr double GVaultDropMinHandBackSpeedCmS = 1.0;

	namespace Codes
	{
		/** The clip hands back with (almost) no speed along the crossing: nothing carries the character off the far side. */
		inline constexpr const TCHAR* VaultDropNoSpeed = TEXT("VAULT_DROP_NO_SPEED");
	}

	/** PURE, THE TRIGGER (decision 1): a vault / hurdle (never a mantle / climb) whose far floor is more than GVaultDropMinCm below the
	 *  take-off's surface. At exactly GVaultDropMinCm: false (a step, as today). */
	bool IsVaultThenDrop(TheatreRouteCrossing::ETraversalClass Class, double TakeOffSurfaceZ, double FarFloorZ);

	struct FVaultDropInput
	{
		/** What plays (the trigger: vault / hurdle only). */
		TheatreRouteCrossing::ETraversalClass Class = TheatreRouteCrossing::ETraversalClass::Vault;
		/** The crossing's take-off (feet, on its surface) and its FLAT landing (the clip's landing XY, Z = the far floor there). */
		FVector TakeOff = FVector::ZeroVector;
		FVector FlatLanding = FVector::ZeroVector;
		/** Horizontal, into the obstacle (the crossing's CrossDirection). */
		FVector Direction = FVector::ZeroVector;
		/** The clip root's velocity at C, play-time cm/s: along Direction (horizontal) and up (+Z). */
		double HandBackHorizontalSpeedCmS = 0.0;
		double HandBackVerticalSpeedCmS = 0.0;
		/** Play seconds from the take-off to C (the clip's SecondsToHandBack). */
		double ClipSecondsToHandBack = 0.0;
		/** The stage ground (required). */
		TheatreRouteCrossing::FGroundQuery GroundAt;
		/** Card words. */
		FString ObstacleName;
		FString ClipName;
		/** Optional: the next mark - a landing past it is a warning (the character turns back to it). */
		TOptional<FVector> Next;
		double Dt = 1.0 / 72.0;
		double GravityCmS2 = GGravityCmS2;
	};

	struct FVaultDropResult
	{
		/** IsVaultThenDrop held - every field below is about the drop. False = not a vault-then-drop: nothing else is set. */
		bool bVaultDrop = false;
		bool bValid = false;
		FString Code;
		FString Reason;
		/** Amber / card sentences (the description first, then the heavy-landing line, then any other). */
		TArray<FString> Warnings;
		/** "vaults over <obstacle>, drops N cm to land M cm past the far face" (decision 5a). */
		FString Description;
		/** C: where the clip hands the root to the flight (the flat landing's XY at the take-off's Z). */
		FVector HandOff = FVector::ZeroVector;
		/** The far floor the trigger measured (= FlatLanding.Z). */
		double FarFloorZ = 0.0;
		/** The arc's landing (on the re-queried ground) - THE landing of the traversal from here on. */
		FVector Landing = FVector::ZeroVector;
		/** The arc C -> Landing, N = Plan.Steps. */
		FJumpPlan Plan;
		/** The clip's part of the piece, in whole steps: max(1, round(ClipSecondsToHandBack / Dt)). */
		int32 ClipSteps = 0;
		/** The seed (the clip's measured velocity at C) - the solved arc's Vh / Vz differ by the quantisation only. */
		double SeedHorizontalSpeedCmS = 0.0;
		double SeedVerticalSpeedCmS = 0.0;
		/** C.Z - Landing.Z (> 0 = down): the drop the record and the heavy-landing warning read. */
		double DropCm = 0.0;
		/** Horizontal C -> Landing (how far the fall carries). */
		double CarryCm = 0.0;
	};

	/** PURE: the trigger (IsVaultThenDrop on In.Class / In.TakeOff.Z / In.FlatLanding.Z - false = the default result), then the arc and
	 *  its validity (see the block above). The arc is not swept here (SweepVaultDrop, with the caller's world sweep). */
	FVaultDropResult PlanVaultDrop(const FVaultDropInput& In);

	/** PURE (the sweep is injected): FirstArcBlocker's rule along every step of a valid vault-drop's arc - the first step that hits
	 *  makes it INVALID JUMP_ARC_BLOCKED (the jump's code and sentence shape). False = blocked (R updated). An unset Sweep passes. */
	bool SweepVaultDrop(FVaultDropResult& R, const FArcSweep& Sweep);

	/** Stable text for the decision string / fingerprint (whole numbers): "drop:<cm>,clip:<steps>,n:<steps>,vh:<cm/s>,vz:<cm/s>"
	 *  (the seed's speeds). Empty when not a valid vault-drop. */
	FString VaultDropFingerprint(const FVaultDropResult& R);

	/** The segment a USED vault-then-drop appends to its mark's planner decision (FRouteSolveResult::MarkDecisions), followed by
	 *  VaultDropFingerprint. theatre_py animlib/_route_bake_records.py VAULT_DROP_DECISION_MARK is this string: a vault / hurdle record row
	 *  whose decision carries it may carry the fall's numbers (drop_cm, flight_steps, ...). Change both together. */
	inline constexpr const TCHAR* GVaultDropDecisionMark = TEXT("|vaultdrop=");

	/** The piece the solver times (play seconds): (ClipSteps + Plan.Steps) x dt. */
	double VaultDropPieceSeconds(const FVaultDropResult& R);

	/**
	 * Route-baker/10 - ONE BAKE STEP OF THE RUN-OFF (UTheatreGenAnimBaker::SimStep's RUN-OFF block): the solver's branches
	 * (TheatreGenAnimSolver PieceLegWalkTimeSec, its Walk) in step form, PURE. The solver runs a walk off only while it is above the
	 * leg's cruise; a walk starting at or under it is the ordinary walk at the leg's gait. Above it, a STOP / GOAL stop ramp or a take-off
	 * cap below the run-off curve binds for the WHOLE walk (same decel, so the two curves never cross) and the walk brakes down that ramp
	 * in the run-up gait onto the mark / the take-off; otherwise the run-off ends where its curve meets the cruise.
	 *   bOnRamp latches when the ramp binds while the curve is still above the cruise (the solver's ramp branches), and holds until the
	 *           arrival / hand-off ends the run-off (the caller's).
	 *   bEnd    = not on a ramp AND the curve is at or under the cruise - whatever the ground speed is (a landing slower than the next leg's
	 *           cruise ends at once and the leg's gait accelerates it, as the solver's ordinary walk does).
	 */
	struct FRunOffStepInput
	{
		/** The run-off curve one tick ahead: sqrt(v_land^2 - 2 a x). */
		double CapCmS = 0.0;
		/** The cruise of the leg being walked. */
		double LegCmS = 0.0;
		/** The approach shaping's cap at the run-off's decel toward what it shapes next: a STOP / GOAL, sqrt(2 a d), or a take-off,
		 *  sqrt(v_e^2 + 2 a d). Nothing ahead = TNumericLimits<double>::Max(). */
		double RampCmS = TNumericLimits<double>::Max();
		/** The latch from the previous step (FRunOffStepResult::bOnRamp). */
		bool bOnRamp = false;
	};
	struct FRunOffStepResult
	{
		bool bEnd = false;
		bool bOnRamp = false;
	};
	/** A ramp below the curve by at least this binds (the two are parallel - this only keeps an exact tie from flickering). */
	inline constexpr double GRunOffRampBindsCmS = 1e-3;
	FRunOffStepResult RunOffStep(const FRunOffStepInput& In);

	/**
	 * Route-baker/11 - A RUN-OFF RESUMES ACROSS A PASS MARK INTO A SLOWER LEG (lead: yes; PURE, the bake's RUN-OFF block). The solver
	 * models every walk inside the run-off's reach on its own (PieceLegWalkTimeSec's Walk: a walk flagged bRunOff starts at its carry-in
	 * and, while above ITS OWN leg's cruise, slows at the run-off decel down to that cruise). So when a run-off section has ended at its
	 * leg's cruise ("at the leg's cruise", RunOffStep's bEnd) and the drive then crosses a PASS mark, still inside the reach, into a leg
	 * whose cruise is LOWER than the speed it carries, the walk out of that PASS runs off again - a new curve from the speed it has there,
	 * at the same decel, in the run-up gait - instead of the old one-step brake to the slower leg's speed. True when: the drive is in a
	 * different leg than the section that ended (SectionLeg -> NowLeg), the reach still covers it, and the ground speed is above that
	 * leg's cruise by more than the solver's own tolerance (KINDA_SMALL_NUMBER: a walk at or under its cruise is the ordinary walk).
	 */
	bool RunOffResumesOnLeg(int32 SectionLeg, int32 NowLeg, bool bWithinReach, double GroundCmS, double LegCmS);

	/** Doc 91 step 5b: what one played jump puts in the Route bake record. */
	struct FJumpRecordFacts
	{
		FString Mark;
		/** "auto" | "stored". */
		FString Source;
		/** "jump" | "drop". */
		FString Class;
		FString Decision;
		/** As planned (the landing is exact in the bake too: the arc is re-solved from the hand-off feet with the planned N). */
		FVector TakeOff = FVector::ZeroVector;
		FVector Landing = FVector::ZeroVector;
		double HandOffSeconds = 0.0;
		TOptional<double> HandBackSeconds;
		double GapCm = 0.0;
		double DropCm = 0.0;
		int32 FlightSteps = 0;
		double FlightSeconds = 0.0;
		double ApexCm = 0.0;
		/** Planned (the run-up speed the arc was solved with). */
		double TakeOffSpeedCmS = 0.0;
		/** Measured (unset = the jump never took off / never landed in this run). */
		TOptional<double> HandOffSpeedCmS;
		TOptional<double> TouchdownVzCmS;
		TOptional<double> LandingErrorCm;
		TOptional<int32> ContactSteps;
	};

	/** PURE: THE jump record row, exactly in record_route_bake's shape (theatre_py animlib/_route_bake_records.py, doc 91 s3 step 6):
	 *  {mark, source, kind "jump", class, decision, hand_off_seconds, [hand_back_seconds], cross_point = the landing, cross_direction =
	 *  the horizontal unit take-off -> landing, take_off, landing} + only the jump numbers that are known and in the validator's
	 *  range (gap_cm >= 0, drop_cm >= 0, flight_steps >= 1 int, flight_seconds > 0, apex_cm, take_off_speed_cm_s > 0,
	 *  hand_off_speed_cm_s >= 0, touchdown_vz_cm_s, landing_error_cm >= 0, contact_steps >= 0 int). NO obstacle_path, NO clip, NO
	 *  height_cm, NO rise_cm, never a null (an unknown value is omitted - the validator refuses nulls and unknown keys). */
	TSharedRef<FJsonObject> MakeJumpRecordRow(const FJumpRecordFacts& F);

	/** PURE. The velocity the seam reports after step K: K = 0 -> the launch velocity (dP/dt at 0); K >= 1 -> (P_K - P_{K-1}) / Dt,
	 *  the displacement actually applied (the montage consumer's convention: post-move velocity). */
	FVector SeamVelocityAtStep(const FJumpPlan& Plan, int32 K);

	/**
	 * The stage ground under Feet through TheatreGround::TraceStageGround: from FromZ (>= Feet.Z) + the driver's step height down to the
	 * lower of (Feet.Z - max(AgentHeight, 50)) and (LowestPlannedZ - GTraceBelowLowestCm). Complex, ignoring the proxy and Ignored.
	 */
	bool TraceJumpGround(AActor& Proxy, UTheatreNavDriverComponent& Driver, const FVector& Feet, double FromZ, double LowestPlannedZ,
		const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Ignored, FHitResult& OutHit);

	/** How the owner reports the flight to the pawn seam. */
	struct FOwnerConfig
	{
		/** InAir (the ABP path, needs the doc 90a Blueprint edit) or Traversing (the montage-chain fallback, the P1 wiring only). */
		ETheatrePawnModeOverride SeamMode = ETheatrePawnModeOverride::InAir;
		/** Touchdown sets JustLanded + LandVelocity (cleared again by EndLandingPulse). */
		bool bLandingPulse = true;
		/** Publish the arc to the trajectory predictor (false = the predictor keeps forecasting the nav path - spike traj=path). */
		bool bPublishForecast = true;
		double ExitSpeedCmS = 0.0;
		double PostLandTravelCm = 0.0;
	};

	/** One owned step's facts (for the caller's log / CSV). */
	struct FStepOut
	{
		int32 K = 0;
		FVector Feet = FVector::ZeroVector;
		FVector SeamVelocity = FVector::ZeroVector;
		bool bGroundHit = false;
		FVector Ground = FVector::ZeroVector;
		/** Feet under the traced ground (cm, > GContactToleranceCm counts as a contact). 0 when above or no hit. */
		double ContactCm = 0.0;
		bool bTouchdown = false;
	};

	/**
	 * The jump root owner. One per character per jump. Game thread; the caller drives it from its post-actor tick:
	 *     Begin()             - at the take-off post-tick (the body is at A): driver released, seam + forecast for step 0
	 *     Step()              - every following post-tick until it returns bTouchdown (step N)
	 *     EndLandingPulse()   - when the caller's pulse length has elapsed after touchdown
	 *     Abort()             - every exit path (idempotent)
	 */
	class FJumpOwner
	{
	public:
		bool Begin(ATheatreCharacterProxy& InProxy, const FJumpPlan& InPlan, const TArray<TWeakObjectPtr<UPrimitiveComponent>>& InIgnored,
			const FOwnerConfig& InConfig, FString& OutError);

		/** Places step K = (last + 1), writes the seam; on K == Steps: touchdown. False if there is nothing to step (not begun / done /
		 *  the proxy went away). */
		bool Step(FStepOut& Out);

		void EndLandingPulse();
		void Abort();

		bool IsAirborne() const { return bAirborne; }
		bool HasLanded() const { return bLanded; }
		int32 LastStep() const { return K; }
		const FJumpPlan& GetPlan() const { return Plan; }
		/** Feet - actor offset captured at Begin (the collider centre over the feet). */
		const FVector& GetFeetToActor() const { return FeetToActor; }
		int32 GetContactSteps() const { return ContactSteps; }
		double GetMaxContactCm() const { return MaxContactCm; }
		int32 GetGroundMisses() const { return GroundMisses; }
		const FHitResult* GetLastGroundHit() const;

	private:
		void WriteSeam(ATheatreCharacterProxy& Proxy, UTheatreNavDriverComponent& Driver, const FVector& Feet, const FVector& Velocity, FStepOut& Out);

		TWeakObjectPtr<ATheatreCharacterProxy> Proxy;
		TArray<TWeakObjectPtr<UPrimitiveComponent>> Ignored;
		FJumpPlan Plan;
		FOwnerConfig Config;
		FVector FeetToActor = FVector::ZeroVector;
		double LowestPlannedZ = 0.0;
		int32 K = 0;
		bool bAirborne = false;
		bool bLanded = false;
		bool bPulseOn = false;
		int32 ContactSteps = 0;
		double MaxContactCm = 0.0;
		int32 GroundMisses = 0;
		TOptional<FHitResult> LastHit;
	};
}
