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
	 */
	bool PlanGapJump(const FVector& TakeOff, const FVector& Landing, double EntrySpeedCmS, EFlightTimeRule Rule, double LaunchSpeedCmS,
		double Dt, double GravityCmS2, FJumpPlan& Out, FString& OutError);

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
	// + jump apex. don't worry if the jump apex carries it a little over the target area"; "Boost now, run-up next"):
	//   T = ApexFlightSteps(dz, GApexTargetCm) x dt          the flight a natural ~40 cm apex gives
	//   Vneeded = D / T                                       D = take-off -> planned landing, horizontal
	//   BOOST  approach <= Vneeded: Vh = Vneeded, lands exactly on the planned landing. The approach walk is NOT changed; the extra speed
	//          is added AT the take-off (a speed jump at the hand-off, accepted for this build - the run-up slice comes later).
	//   CARRY  approach > Vneeded: Vh = approach (never slow the character), same T, lands (approach - Vneeded) x T PAST the planned
	//          landing, on the ground there (re-solved onto it: exact).
	//   FLAT   (main-agent fallback) CARRY's landing has no ground at the mark's surface: the momentum arc instead - T = D / approach,
	//          exactly on the planned landing, a flatter arc (apex under the target). Only if that also fails: the existing refusals.
	// The branch is in the result (Flight), the fingerprint and the logs.

	/** Which flight a planned jump got (see the block comment). */
	enum class EJumpFlight : uint8
	{
		/** A drop: today's step-off (vertical launch 0, the landing derived from the approach speed). */
		StepOff,
		/** Vh = the speed the gap needs at the target apex (>= the approach): lands on the planned landing. */
		Boost,
		/** Vh = the approach (faster than needed): the target apex's flight, landing past the planned landing. */
		Carry,
		/** CARRY's landing had no room: the momentum arc (T = D / approach) onto the planned landing. */
		Flat,
	};

	/** "stepoff" | "boost" | "carry" | "flat". */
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
		/** v_in: the APPROACH speed at the take-off (the cruise of the gait on the leg into the landing mark, later the solved one). The
		 *  gap flight launches at max(this, the speed the gap needs) - see the flight rule block. */
		double EntrySpeedCmS = 0.0;
		/** 0 walk / 1 run / 2 sprint (the gait that speed belongs to). Not read by the planner since route-baker/7 (its only reader was
		 *  the retired "this gap needs a run" line); kept for callers and the run-up slice. */
		int32 GaitIndex = 0;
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
		/** The planned landing (edge + radius + inset, on the mark's surface) - what BOOST / FLAT land on and CARRY lands past. */
		FVector PlannedLanding = FVector::ZeroVector;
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
	 *  route-baker/7). A gap jump: "jump|gap=<cm>|drop=<cm>|n=<steps>|v=<approach cm/s>|vh=<launch cm/s>|flight=<boost|carry|flat>" - the
	 *  /7 keys, so a gap jump baked under /6 (no vh / flight) reads out of date. */
	FString JumpFingerprint(const FJumpLegResult& R);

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
