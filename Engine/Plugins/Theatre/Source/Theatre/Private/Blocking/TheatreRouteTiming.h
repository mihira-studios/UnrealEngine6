// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteTiming - the ONE beat-schedule function for a CHARACTER Route take (doc 81 slice C2c, as amended by the lead
// 2026-10-12: "no stopgaps" - stacked beats are played IN AUTHORED ORDER and the beat schedule is part of C2).
//
// PURE: no world, no UObject, no CVar, no clock, no I/O. Everything it needs comes in through FMarkInput / FOptions, so it is
// unit-testable (Theatre.Route.Timing.*) and the same call serves both callers:
//   * the BA1 solve preview (TheatreRouteSolvePreview.cpp) - replaces its former private beat mapping;
//   * the Route bake (built later) - it calls PlanTake() with the same marks and the same turn rate.
// Doc 82 adds, still pure: PlanAndSolve (the second pass: arrival headings from a solved path re-time faceDirection turns),
// ArrivalYawAt (the one arrival-heading rule) and BuildPlaySteps (the ordered Hold / Turn steps the character simulation plays at a
// mark - the beat queue's content - or a precise refusal for a beat it cannot play yet). Doc 84 adds the Montage step (lookAround's
// in-place overlay) and the clip a montage beat plays, resolved by FOptions::ResolveAnimClip (TheatreBeatClips, outside this file).
//
// What it computes, per mark (all seconds are relative to the mark's ARRIVAL, never to the shot):
//   * a SCHEDULE: every beat, in authored order, gets OffsetSeconds (start inside the stay) and DurationSeconds;
//   * the mark's total HOLD (what the solver is fed as FMarkInput::HoldSeconds);
//   * the FACING after every beat. Turns are applied IN SEQUENCE (facing_n = facing_{n-1} + turn_n), never summed into one
//     turn first, so [turn +90, idle, turn -90] is two turns that net to 0 - and an absolute turn (faceDirection) is
//     measured from the facing the previous beats left behind;
//   * the net turn / net facing at DEPARTURE (what the solver is fed as TurnDeltaDeg).
//
// Honesty rule: a beat whose length is not knowable here is NEVER given a made-up 0. Its DurationSeconds is UNSET (JSON
// null), its Timing says why ("duration_unknown_until_baked" / "open_ended" / "not_timed"), and every later beat's
// OffsetSeconds in that mark is UNSET too (they start after something of unknown length). The solver still needs a number,
// so FMarkPlan::SolverHoldSeconds counts such a beat as its authored lower bound (or 0) and the mark is flagged
// bLosesTime - the hold is then a LOWER BOUND, loudly, on the beat and on the mark.
//
// Rules implemented (ADR 69 / C69-1 / D16(5), doc 81 section 3, doc 80a section 5):
//   idle            authored duration. untilShotEnd: open-ended (runs through the end of the SIM range, C69-1). Elastic with no
//                   duration: slack comes only from moments / synced arrivals, so in a take with NO moment chip it is exactly
//                   0 s (modeled); in a take with a chip it is unknown. Elastic WITH a duration: the authored duration
//                   (slack not modelled when the take has a chip).
//   turn (relative) max(authored duration, |deg| / TurnRateDegS), PER beat (D16(5)).
//   turn (absolute) needs the arrival facing: resolved when FMarkInput::ArrivalYawDeg and FBeatInput::FaceYawDeg are known
//                   (shortest signed delta from the CURRENT facing), otherwise unknown-until-baked.
//   lookAround      (doc 84) max(authored duration, the clip's play time) when FOptions::ResolveAnimClip resolves the clip (the
//                   clip plays first, any authored slack is stood AFTER it); the clip is carried on the beat (ClipPath) so the
//                   bake plays exactly the clip the plan timed. No clip: authored duration if any (partial), else unknown.
//   sitOn           (2026-11-11, S3) RESOLVED by the caller (FBeatInput::SitClipPath, from TheatreRouteSit::ResolveSitTake - only the
//                   GOAL's last beat): the standing turn onto the bench clip's start facing + the clip from its turn to the idle
//                   crossfade; the mark is then held to the end of the take (seated). The turn needs the arrival yaw: unknown on pass 1
//                   (the clip's time is the lower bound), timed on pass 2. Unresolved sitOn: as standUp below.
//   standUp         authored duration if any (partial: whether the clip fits it is a bake matter); else the length of the
//                   animation asset FOptions::ResolveAnimClip identifies from the beat's variant; else unknown-until-baked.
//   after a get-up  (doc 95 "As built (beats after a get-up)") on the LAST mark, the beats after a victim's paired beat set to get up
//                   (pairAfter getsUp, FindAfterGetUpFrom): turn / idle / lookAround only. They play once the get-up ENDS - a bake fact - so
//                   their offsets are unset, the facing after the takedown is unknown, and they feed the solver nothing (no hold, no turn:
//                   adding one never moves the takedown). The bake plans them again from the stood-up yaw (BuildAfterGetUpSteps).
//   paired          (doc 95) FOptions::ResolvePairClip resolves the catalogue entry from the VICTIM's intent. Victim: its clip's play
//                   time. Attacker: the turn onto FBeatInput::PairTargetYawDeg (skipped under TheatreFight::GTurnSkipDeg) + its clip;
//                   the WAIT for the victim's clip start is outside the beat (it depends on the other take). No clip / no target yaw:
//                   unknown until baked (the clip's time, if any, is the lower bound).
//   lookAt          not timed: disabled until spike S4.
//   moment          not timed: a moment chip belongs to an island (a multi-character sim, later).
// =====================================================================================

#include "CoreMinimal.h"
#include "Misc/Optional.h"

class FJsonObject;
class FJsonValue;

namespace TheatreRouteTiming
{
	/** A Route STOP (>= 1 beat) whose beats contribute no time would solve as a PASS - a different velocity profile, not just a
	 *  different time. The plan keeps it a STOP by feeding the solver this hold (and reports bHoldEpsilon). 80a section 5. */
	constexpr double GStopEpsilonSeconds = 0.001;

	enum class EBeatTiming : uint8
	{
		/** DurationSeconds is set and the plan stands behind it (an authored value counts: Status says how firm). */
		Timed,
		/** DurationSeconds is UNSET: "duration unknown until baked" (an animation length / an angle / slack the plan cannot see). */
		UnknownUntilBaked,
		/** DurationSeconds is UNSET: the beat runs through the end of the sim range (untilShotEnd, C69-1; a fall, which stays down).
		 *  Offset is known. */
		OpenEnded,
		/** DurationSeconds is UNSET: the plan does not time this kind of beat at all (lookAt, moment, unknown kind). */
		NotTimed,
	};
	/** "timed" | "duration_unknown_until_baked" | "open_ended" | "not_timed" (the JSON `timing` field). */
	const TCHAR* LexToString(EBeatTiming Timing);

	// ---- input -------------------------------------------------------------------------------------------------------------

	struct FBeatInput
	{
		FString Name;
		FString Kind;                          // idle | turn | lookAround | sitOn | standUp | moment | lookAt (anything else: not timed)
		TOptional<double> DurationSeconds;     // authored; a value <= 0 counts as NOT authored (the validator requires > 0)
		bool bElastic = false;
		bool bUntilShotEnd = false;
		TOptional<double> TurnDegrees;         // `turn`, relative; + = right
		bool bAbsoluteTurn = false;            // `turn` by faceDirection / target (TurnDegrees unset)
		TOptional<double> FaceYawDeg;          // the absolute UE yaw (+X = 0, + = right) when known: from faceDirection, or a target a caller with a world resolved
		FString Provider;                      // optional pin, non-moment beats only
		FString Variant;
		// Doc 95 (directed contact): a `paired` beat. Empty / unset on every other beat.
		FString PairRole;                      // victim | attacker
		FString PairKind;                      // the VICTIM's intent on BOTH roles (an attacker plays its victim's catalogue entry):
		FString PairDirection;                 //   takedown / front|back|left|right / stand|walk|run
		FString PairEntry;
		FString PairVariant;                   //   the victim's `variant` (a catalogue id; empty = the first entry for kind/direction/entry)
		/** Doc 95 "As built (get-up)": the victim's pairAfter - "getsUp", or empty / "staysDown" = stays down (the default). Only the bake
		 *  reads it (TheatreFightPairs::IsGetsUp); timing never does - the get-up comes after the takedown, at rest, not on a schedule. */
		FString PairAfter;
		/** Attacker only: the yaw it turns onto before its clip (the attacker pose derived from the victim's pose at the clip start -
		 *  the victim's PLAN in the preview, its RECORDING in the bake). Unset = unknown: the beat is then not fully timed. */
		TOptional<double> PairTargetYawDeg;
		/** The beat's `target` as authored (a prim path or "place:<id>"; empty = none). Doc 95 "As built (beats after a get-up)": the bake
		 *  checks a turn after a get-up faces the tied attacker (PairFollowerPrims of the takedown before it). */
		FString Target;
		/** Victim only: the prim paths of the attackers tied to it (get_route_take's pair.followed_by[].prim_path; empty elsewhere). */
		TArray<FString> PairFollowerPrims;
		/** Doc 103: the beat's onArrival (a `turn` that is the first beat of a mark after START turns while the character arrives). */
		bool bOnArrival = false;
		/** Doc 108 s3.1 (stream C): a `perform` beat's `loop` (get_route_take's beat `loop`, authored only as true): the clip repeats to fill
		 *  the authored duration. False on every other beat. */
		bool bLoop = false;
		/** 2026-11-11 (fall "already down"): a `fall` beat's alreadyDown (get_route_take's beat `already_down`, authored only as true): the
		 *  character is lying down at the shot's first frame - the bake starts the ragdoll GAlreadyDownLeadSeconds before the shot. Read on
		 *  a fall only; false on every other beat. Valid only as the one beat of a lone START (FALL_ALREADY_DOWN_NOT_START otherwise). */
		bool bAlreadyDown = false;
		/** 2026-11-11 (choreoGRAPH sitOn, S3): set by the CALLER (the preview and the bake, from TheatreRouteSit::ResolveSitTake) on the ONE
		 *  sitOn it plans - the GOAL's last beat - never parsed from JSON: the bench `into` clip, its play seconds from its turn to the
		 *  idle loop's crossfade, the montage position it starts at, the actor yaw it starts facing (the turn before it is planned onto it)
		 *  and the seat's facing (the facing after the beat). Empty SitClipPath = not resolved (SitWhyNot): the beat keeps its old plan. */
		FString SitClipPath;
		double SitClipSeconds = 0.0;
		double SitClipStartPos = 0.0;
		TOptional<double> SitStartYawDeg;
		TOptional<double> SitSeatYawDeg;
	};

	struct FMarkInput
	{
		FString Name;
		bool bWalkOn = false;                  // endBehavior walkOn (only meaningful on the last mark)
		/** The facing at arrival (UE yaw degrees). START: the slot's placed yaw. Later marks: the arrival heading from a solve.
		 *  Unset = unknown: facing is then reported only as a delta, and an absolute turn cannot be resolved. */
		TOptional<double> ArrivalYawDeg;
		TArray<FBeatInput> Beats;              // AUTHORED ORDER
		/** Doc 94 S4 ("Arrive with"): seconds an EARLY follower waits at this mark, absorbed by its slack-absorbing beats (BeatAbsorbsSlack)
		 *  - ADR 69: split in proportion to their authored durations; when none has one, split evenly (MY rule: ADR 69 leaves that case
		 *  open). 0 = none: every caller but the arrive-with re-time, and the plan is then exactly what it always was. Never parsed from
		 *  JSON - the re-time (TheatreRouteSyncPreview) computes it and the preview / bake hand it in. */
		double ElasticSlackSeconds = 0.0;
		/** Doc 95 "As built (no wait at contact)": seconds an EARLY attacker stands here AFTER this mark's beats, before it leaves for its
		 *  takedown (TheatreFight::PlanApproach's departure delay on a START / STOP with no elastic idle). Added to the mark's hold; played
		 *  as one Hold step at the end of the queue (BuildPlaySteps). 0 = none: every caller but the paired-attacker re-plan, and the plan
		 *  is then exactly what it always was. Never parsed from JSON. */
		double DepartureHoldSeconds = 0.0;
		/** Doc 129 ("Loosen a group"): the part of DepartureHoldSeconds that is this mark's Loose departure delay (already INSIDE
		 *  DepartureHoldSeconds - ApplyLooseDelays adds both). Read only by the arrive-with re-time (TheatreRouteSyncPlanner::FollowerFromRoute,
		 *  the reference solve without the Loose values); PlanTake never reads it. 0 = none: every take without a Loose delay. */
		double LooseDepartureSeconds = 0.0;
		/** Doc 103 (turn on arrival): the solved travel time of the leg INTO this mark, seconds. Set by PlanAndSolve from the solve
		 *  (FSolvedPath::LegSeconds); unset = unknown, and an onArrival turn is then planned as a standing turn (pass 1). Read only by an
		 *  onArrival beat: every other plan is exactly what it was. */
		TOptional<double> ArrivalLegSeconds;
	};

	/** An elastic idle that is not untilShotEnd: the only beat a synced arrival's slack lands in (doc 94 section 5.2 step 4a). */
	bool BeatAbsorbsSlack(const FBeatInput& Beat);
	/** The mark holds at least one BeatAbsorbsSlack beat (TheatreRouteSync::FFollowerSolve::MarkHasElasticBeat). */
	bool MarkAbsorbsSlack(const FMarkInput& Mark);

	/** The clip a montage beat plays, as a resolver identified it (doc 84 clip facts). */
	struct FBeatClip
	{
		/** The Unreal object path of the clip asset (sequence or montage) - what the bake loads and plays, and what its record stores. */
		FString ObjectPath;
		/** The clip's play time in seconds (the montage's play length / its rate scale): what the plan times the beat with. */
		double Seconds = 0.0;
		/** HOW it was chosen and measured (printed on the beat). */
		FString Source;
	};

	/** True when it identifies the clip a beat plays. False + OutWhyNot (one sentence) when it cannot, or when the clip it found cannot
	 *  be played for this beat kind (e.g. a look-around clip that moves the root). Both the preview and the bake pass the SAME resolver
	 *  (TheatreBeatClips::ResolveBeatClip), so they time the same clip. */
	using FAnimClipResolver = TFunction<bool(const FBeatInput& Beat, FBeatClip& OutClip, FString& OutWhyNot)>;

	/** Doc 95: what a `paired` beat plays, as the pair resolver (TheatreFightPairs::ResolvePairBeatClip) read it off the catalogue + PSIA. */
	struct FPairBeatClip
	{
		FString ClipId;        // the catalogue entry's id (what the record stores)
		FString Label;
		FString Strike;
		/** THIS ROLE's montage (object path) and its play time (montage length / |rate|). */
		FString ObjectPath;
		double Seconds = 0.0;
		/** REAL seconds after the clip start: the first hit, every hit (strike, seconds), the victim's ragdoll trigger (< 0 = none). */
		double ContactSeconds = 0.0;
		TArray<TPair<FString, double>> Hits;
		double RagdollSeconds = -1.0;
		FString Source;
		TArray<FString> Warnings;
	};
	using FPairClipResolver = TFunction<bool(const FBeatInput& Beat, FPairBeatClip& OutClip, FString& OutWhyNot)>;

	struct FOptions
	{
		/** deg/s. The baker's source: the SimulationProxyClass CDO driver's StandingTurnRateDegS. <= 0 = unavailable: a relative
		 *  turn's own time is then unknown (flagged), never silently 0. */
		double TurnRateDegS = 0.0;
		/** Optional. Unset = no beat can be resolved from an animation asset. */
		FAnimClipResolver ResolveAnimClip;
		/** Doc 95, optional. Unset = no paired beat can be timed (it reads "duration unknown until baked"). */
		FPairClipResolver ResolvePairClip;
	};

	// ---- output ------------------------------------------------------------------------------------------------------------

	struct FBeatPlan
	{
		FString Name;
		FString Kind;
		/** "modeled" (firm) | "partial" (counted, but a part is unknown / unverified) | "ignored" (contributes nothing).
		 *  Vocabulary kept from BA1; Timing is the precise field. */
		FString Status;
		EBeatTiming Timing = EBeatTiming::NotTimed;
		FString Reason;

		/** Seconds after the mark's ARRIVAL at which this beat starts. UNSET once an earlier beat in the mark has no known length. */
		TOptional<double> OffsetSeconds;
		/** Seconds this beat lasts. UNSET unless Timing == Timed. */
		TOptional<double> DurationSeconds;
		/** What this beat adds to the solver's hold: the duration, else the authored lower bound, else 0. NOT a duration. */
		double SolverSeconds = 0.0;

		/** The relative turn this beat applies (a resolved absolute turn included); 0 for non-turn beats and unknown turns. */
		double TurnDeg = 0.0;
		/** Cumulative relative facing change since arrival, AFTER this beat. UNSET after a turn whose angle is unknown. */
		TOptional<double> FacingDeltaAfterDeg;
		/** Absolute UE yaw after this beat; set only when the mark's arrival yaw and the cumulative delta are both known. */
		TOptional<double> FacingYawAfterDeg;

		/** Montage beats (lookAround / sitOn / standUp): the clip the resolver chose (empty = none), its play time, and - when none - why. */
		FString ClipPath;
		TOptional<double> ClipSeconds;
		FString ClipWhyNot;

		/** Doc 95, `paired` beats only (ClipPath / ClipSeconds = this role's montage). The beat = [turn onto the victim (attacker)] +
		 *  the clip; an attacker's WAIT for the victim's clip start is NOT in DurationSeconds (it depends on the victim's take: the
		 *  preview reports it in pair.wait_seconds, the bake holds it as the PinnedHold step). */
		FString PairRole;
		FString PairClipId;
		FString PairLabel;
		FString PairStrike;
		/** Real seconds after the CLIP start (not the beat start). Unset without a resolved clip. */
		TOptional<double> PairContactSeconds;
		TArray<TPair<FString, double>> PairHits;
		double PairRagdollSeconds = -1.0;
		TArray<FString> PairWarnings;
		/** The facing the beat STARTS with (the victim's pose yaw at its clip start); unset when unknown. */
		TOptional<double> PairFacingAtStartDeg;
		/** Attacker: the turn onto PairTargetYawDeg (0 when under TheatreFight::GTurnSkipDeg) and its seconds at the turn rate. */
		TOptional<double> PairTargetYawDeg;
		double PairTurnDeg = 0.0;
		double PairTurnSeconds = 0.0;

		/** Doc 95 "As built (beats after a get-up)": this beat plays after the victim's get-up (FMarkPlan::AfterGetUpFrom). Its offset is
		 *  unset (the get-up's end is a bake fact) and it adds nothing to the solver (SolverSeconds 0). */
		bool bAfterGetUp = false;

		/** Doc 103 (turn on arrival): the beat asked to turn while arriving. When it applies, ArrivalLeadSeconds of the turn (and
		 *  ArrivalLeadTurnDeg of its TurnDeg) happen BEFORE the arrival; DurationSeconds / SolverSeconds keep only the rest, and
		 *  BuildPlaySteps plays TurnDeg - ArrivalLeadTurnDeg standing onto the same FacingYawAfterDeg. Both 0 = a standing turn. */
		bool bOnArrival = false;
		double ArrivalLeadSeconds = 0.0;
		double ArrivalLeadTurnDeg = 0.0;

		/** Doc 108 s3.1 (stream C): a looped `perform` - ClipSeconds stays the ONE clip's play time; the beat (DurationSeconds) is the
		 *  authored duration the clip is repeated over (fractionally: the last repeat is cut). False on every other beat. */
		bool bLoop = false;

		/** A `fall` set to already down (FBeatInput::bAlreadyDown). False on every other beat. */
		bool bAlreadyDown = false;

		/** 2026-11-11 (choreoGRAPH sitOn, S3), a resolved sitOn only (ClipPath / ClipSeconds = the bench `into` clip and its play seconds from
		 *  its turn to the idle crossfade): the beat = [a standing turn of SitTurnDeg onto SitStartYawDeg, SitTurnSeconds] + the clip, then
		 *  seated to the end of the take (the mark is bHeldUntilShotEnd). SitClipStartPos = the montage position the clip starts at. */
		bool bSit = false;
		double SitClipStartPos = 0.0;
		TOptional<double> SitStartYawDeg;
		double SitTurnDeg = 0.0;
		double SitTurnSeconds = 0.0;
	};

	struct FMarkPlan
	{
		FString Name;
		/** START / PASS / STOP / GOAL / GOAL_PASS (derived, ADR 69). */
		FString RouteKind;
		TArray<FBeatPlan> Beats;

		/** Sum of the beats' SolverSeconds (the mark's total hold). A LOWER BOUND when bLosesTime, open-ended when bHeldUntilShotEnd. */
		double HoldSeconds = 0.0;
		/** HoldSeconds, or GStopEpsilonSeconds when bHoldEpsilon: the value to hand the solver. */
		double SolverHoldSeconds = 0.0;
		/** Net relative turn at departure (sum of the sequential turns): the value to hand the solver as TurnDeltaDeg. */
		double NetTurnDeg = 0.0;
		/** False when a turn with an unknown angle came first: NetTurnDeg is then only the known part. */
		bool bNetTurnKnown = true;
		/** Absolute yaw at departure; set when the arrival yaw and the net turn are known. */
		TOptional<double> DepartureYawDeg;
		/** FMarkInput::DepartureHoldSeconds as planned (already inside HoldSeconds); 0 = none. */
		double DepartureHoldSeconds = 0.0;
		/** Doc 95 "As built (beats after a get-up)": the index of the first beat that plays after the victim's get-up (the beat after its
		 *  getsUp paired beat), on the LAST mark only; INDEX_NONE = none. BuildPlaySteps stops there; the bake builds the rest from the
		 *  stood-up yaw (BuildAfterGetUpSteps) once the get-up has ended. */
		int32 AfterGetUpFrom = INDEX_NONE;

		bool bHoldEpsilon = false;
		bool bHeldUntilShotEnd = false;
		/** 2026-11-11 (one-mark standing takes): the take has this ONE mark (a lone START is also its last mark). BuildPlaySteps lets a fall
		 *  end it as it would a GOAL; nothing else reads it (untilShotEnd stays GOAL-only, as theatre_py's validity says). */
		bool bOnlyMark = false;
		bool bLosesTime = false;   // a beat that takes time contributed none (or only an authored lower bound)
		bool bHasChip = false;     // a moment chip: arrival fine, departure and everything after unsynchronised

		/** True when no beat is UnknownUntilBaked or NotTimed. OpenEnded is fine (a bake stands the GOAL through the sim range). */
		bool AllBeatsTimed() const;
	};

	struct FTakePlan
	{
		TArray<FMarkPlan> Marks;
		bool bTakeHasMomentChip = false;

		/** One human-readable line per beat that is not Timed/OpenEnded ("mark m002 beat b003 (lookAround): ..."). A bake that
		 *  cannot resolve these refuses with this list; the preview shows it. */
		TArray<FString> DescribeUntimedBeats() const;
	};

	/** THE function. Marks in take order (index 0 = START, last = GOAL). Never fails: whatever it cannot time it flags. */
	FTakePlan PlanTake(const TArray<FMarkInput>& Marks, const FOptions& Options);

	// ---- the second pass: arrival headings from a solved path (doc 82 section 4) -------------------------------------------------

	/** A segment shorter than this (2D cm) has no usable direction (the baker's TravelDirectionInto uses the same 1 cm). */
	constexpr double GUsableSegmentCm = 1.0;

	/** UE yaw (degrees, +X = 0, + = right) of the direction of travel INTO Points[Index]: the last segment before it with at least
	 *  GUsableSegmentCm of 2D length. Unset for index 0, an invalid index, or no usable segment. THE arrival-heading rule: the
	 *  preview's second pass and the bake's beat playback both read a mark's arrival facing through this. */
	TOptional<double> ArrivalYawAt(const TArray<FVector>& Points, int32 Index);

	/** What one solve hands back: the driven polyline and, per mark, its driven point (INDEX_NONE for a PASS rounded into an arc -
	 *  a PASS has no beats, so it never needs a heading). */
	struct FSolvedPath
	{
		TArray<FVector> Points;
		TArray<int32> MarkPointIndex;
		/** Doc 103: per mark, the solved travel seconds of the leg INTO it ([0] unused). Optional: empty = unknown (a turn on arrival
		 *  then stays a standing turn). Filled by TheatreRouteTraversal::SolveRouteTake's solve. */
		TArray<double> LegSeconds;
	};

	/** Runs ONE solve fed with Plan.Marks[i].SolverHoldSeconds / NetTurnDeg and returns its path. False = the solve failed (the
	 *  caller keeps the failure details; PlanAndSolve just stops). */
	using FSolveFunction = TFunctionRef<bool(const FTakePlan& Plan, FSolvedPath& OutPath)>;

	struct FTwoPassResult
	{
		/** The final plan (the one the LAST solve was fed with). */
		FTakePlan Plan;
		/** Per mark: the arrival yaw the final plan was given (START: whatever the caller passed; PASS: unset). */
		TArray<TOptional<double>> ArrivalYawDeg;
		/** 1 = the headings changed no solver input (e.g. relative turns only), 2 = re-solved with the resolved turn times. */
		int32 NumSolves = 0;
		/** False when the second solve's headings differ from the first's by more than 1e-6 deg (doc 82 R11 says they cannot). */
		bool bHeadingsStable = true;
		/** Human-readable, one line each (a moved heading). */
		TArray<FString> Notes;
	};

	/** solve -> read every mark's arrival heading (marks 1..N-1; START keeps Marks[0].ArrivalYawDeg) -> re-plan -> re-solve only when a
	 *  solver input changed. False only when a solve failed (Out.NumSolves says which). */
	bool PlanAndSolve(TArray<FMarkInput> Marks, const FOptions& Options, FSolveFunction Solve, FTwoPassResult& Out);

	// ---- beat playback: what the character simulation plays at a mark (doc 82 section 2) -------------------------------------------

	/** A D16(5) hold remainder below this is float noise between the plan's double and the driver's float turn time, never a hold:
	 *  any positive hold costs one whole simulation step (the driver ticks a hold down by dt). */
	constexpr double GHoldSnapSeconds = 1e-4;

	/** The driver turns the SHORT way (FindDeltaAngleDegrees); a step turning this much or more could flip direction (or vanish at 360),
	 *  so a larger authored turn is split into equal chunks below it (doc 82 section 2.2). */
	constexpr double GMaxTurnStepDeg = 179.0;

	enum class EPlayStep : uint8
	{
		/** Stand still for BudgetSeconds. */
		Hold,
		/** Stand for (BudgetSeconds - the live turn time), then turn to TargetYawDeg (D16(5): hold THEN turn). */
		Turn,
		/** Doc 84, the in-place overlay (lookAround): stand still for BudgetSeconds - the driver holds the character on its mark exactly as
		 *  for a Hold - while ClipPath plays as a montage from the step's first tick. BudgetSeconds >= ClipSeconds: the clip plays first,
		 *  the authored slack after it; the clip's own auto blend-out hands the pose back to the standing idle. */
		Montage,
		/** Doc 95, an ATTACKER's paired beat after its Turn: stand still until the victim's clip-start step (the bake pins it from the
		 *  victim's RECORDED clip start - TheatreFight::PinFollowerStart). BudgetSeconds is 0: the plan cannot know the hold. */
		PinnedHold,
		/** Doc 95, both roles: the paired clip (ClipPath) plays with its ROOT MOTION applied (the driver is released, the clip owns the
		 *  root - unlike the in-place Montage overlay). BudgetSeconds = ClipSeconds. The victim's starts on the beat's start, the
		 *  attacker's on the pinned step. */
		PairedMontage,
		/** Fall v1 (stays down, 2026-11-11): the last beat of the GOAL. The character goes ragdoll on the beat's start - no clip - keeping
		 *  the motion it has, and the ragdoll is recorded to the end of the take; nothing plays after it and it never gets up.
		 *  BudgetSeconds is 0: the beat has no length of its own (its plan is OpenEnded). */
		Fall,
		/** 2026-11-11 (choreoGRAPH sitOn, S3): the LAST beat of the GOAL, after its Turn steps onto the clip's start facing. The bench `into`
		 *  clip (ClipPath) plays from ClipStartPos with its ROOT MOTION, warped onto the seat (the driver is released - the clip owns the
		 *  root, like PairedMontage), then the seated idle loop holds to the end of the take. BudgetSeconds = ClipSeconds (to the crossfade). */
		SeatMontage,
		// (A departure delay - FMarkPlan::DepartureHoldSeconds - is played as a plain Hold step with BeatIndex INDEX_NONE and BeatKind
		//  GDepartureHoldKind, the last step of its mark's queue.)
	};

	/** The BeatKind / BeatName of the departure-delay Hold step (no beat of the take: BeatIndex INDEX_NONE). */
	inline constexpr const TCHAR* GDepartureHoldKind = TEXT("departureHold");

	struct FPlayStep
	{
		EPlayStep Kind = EPlayStep::Hold;
		/** The beat this step plays (a split turn gives several steps the same beat). */
		int32 BeatIndex = INDEX_NONE;
		FString BeatName;
		FString BeatKind;
		/** The planned seconds of this step (a Turn's includes the beat's slack on its FIRST chunk). */
		double BudgetSeconds = 0.0;
		/** Turn: the absolute UE yaw to land on (the plan's facing after this chunk). */
		double TargetYawDeg = 0.0;
		/** Turn: this chunk's signed degrees (+ = right), relative to the facing before it. */
		double TurnDeg = 0.0;
		/** Turn: |TurnDeg| / rate - what the plan assumed the turn itself takes. */
		double PlannedTurnSeconds = 0.0;
		/** Montage: the clip (object path) and the play time the plan timed it with. */
		FString ClipPath;
		double ClipSeconds = 0.0;
		/** Montage (doc 108 s3.1, a looped `perform`): how many times the clip plays (fractional: the last repeat is cut), so the montage
		 *  that plays lasts ClipSeconds = the beat's duration. 1 = once (every other montage step - lookAround, an unlooped perform). */
		double LoopCount = 1.0;
		/** Doc 95, PinnedHold / PairedMontage: the role and the catalogue entry id. */
		FString PairRole;
		FString PairClipId;
		/** Fall: the beat is set to already down - the bake starts the ragdoll before the shot (AlreadyDownStartStep), no hold first. */
		bool bAlreadyDown = false;
		/** SeatMontage: the montage position the clip starts at (the into clip's turn, standing entry). */
		double ClipStartPos = 0.0;
	};

	/** A mark's beats -> the steps the simulation plays on arrival, IN AUTHORED ORDER. False + OutRefusal (one sentence naming the mark
	 *  and the beat) when the mark holds a beat the simulation cannot play yet - a bake must refuse on it, never stand still for the
	 *  beat's length in its place and never skip it. Turn steps need the mark's arrival yaw in the plan (FMarkInput::ArrivalYawDeg). */
	bool BuildPlaySteps(const FMarkPlan& Mark, double TurnRateDegS, TArray<FPlayStep>& OutSteps, FString& OutRefusal);

	/** D16(5) per step: the hold before a turn = max(0, budget - turn time), snapped to 0 below GHoldSnapSeconds. */
	double HoldBeforeTurnSeconds(double BudgetSeconds, double TurnSeconds);

	// ---- doc 95 "As built (beats after a get-up)" (pure) ------------------------------------------------------------------------------

	/** turn / idle / lookAround: the beats that may follow a victim's get-up, in place (theatre_py _route_pairs.AFTER_GET_UP_KINDS). */
	bool IsAfterGetUpKind(const FString& Kind);

	/** The index of the first beat after a VICTIM paired beat whose PairAfter is getsUp (TheatreFightPairs::IsGetsUp), when one follows
	 *  it; INDEX_NONE otherwise. Kinds are not judged here (BuildPlaySteps refuses a non-IsAfterGetUpKind beat there). */
	int32 FindAfterGetUpFrom(const FMarkInput& Mark);

	/** The standing-victim take shape (doc 95), one rule for the bake, the preview and the tray (theatre_py is_standing_pair_take): the
	 *  ONLY mark's beat kinds hold a `paired` beat and every beat after the last one is an IsAfterGetUpKind (none = the old rule). */
	bool IsStandingPairBeatKinds(const TArray<FString>& Kinds);

	// ---- 2026-11-11: one-mark STANDING takes and the fall's "already down" (pure) ----------------------------------------------------

	/** The in-place beat kinds a lone START may hold and still bake (lead 2026-11-11): idle, turn (but not toward a `target`), lookAround,
	 *  perform, fall. theatre_py _route_bakeable.STANDING_BEAT_KINDS. */
	bool IsStandingBeatKind(const FString& Kind);

	/** One beat of a lone START as the standing-take rule reads it: its kind, and whether a turn names a `target`. */
	struct FStandingBeat
	{
		FString Kind;
		bool bHasTarget = false;
	};

	/**
	 * THE standing-take rule, one for the bake (StartRouteBake), the solve preview, the tray (UTheatreRouteEditService::SchedulePreview) and
	 * the cast view (theatre_py querylib._route_solve_preview.is_standing_take): a take whose ONLY mark is START bakes without a route when
	 * START's beats are (a) none - the character stands there for the shot, (b) every one an IsStandingBeatKind (a turn with no target),
	 * or (c) the standing takedown victim (IsStandingPairBeatKinds, unchanged). Every other one-mark take keeps the "need two marks"
	 * refusal. Beats are START's, in authored order.
	 */
	bool IsStandingTakeBeats(const TArray<FStandingBeat>& Beats);

	/** IsStandingTakeBeats on a get_route_take / preview marks array: exactly one object mark; its `beats` (absent = none), each beat's
	 *  `kind` and `target` (a non-empty string = has a target). False for any other shape. */
	bool IsStandingTakeJson(const TArray<TSharedPtr<FJsonValue>>& Marks);

	/** "Already down": how long before the shot's first frame the ragdoll starts, so the body has settled by frame 1 (lead 2026-11-11:
	 *  "start it at -3.0 s"). theatre_py _route_take.ALREADY_DOWN_SECONDS. */
	inline constexpr double GAlreadyDownLeadSeconds = 3.0;
	/** The validity code of an already-down fall anywhere but as the one beat of a lone START (theatre_py's sentence carries the same code). */
	inline constexpr const TCHAR* GCodeFallAlreadyDownNotStart = TEXT("FALL_ALREADY_DOWN_NOT_START");

	/** The record step (0 = the shot's first frame, StepSeconds each) an already-down fall starts its ragdoll on: -round(GAlreadyDownLeadSeconds
	 *  / StepSeconds), never earlier than -StoredPreRollSteps (the first STORED pre-roll step - the unrecorded ABP warm-up is in front of
	 *  it), with bOutClamped saying so. 0 (and not clamped) for StepSeconds <= 0 or StoredPreRollSteps <= 0: nothing to start in. */
	int32 AlreadyDownStartStep(double StepSeconds, int32 StoredPreRollSteps, bool& bOutClamped);

	/**
	 * The play steps of the beats Mark.Beats[From..] - what plays after the get-up - planned as their own GOAL mark ARRIVED at StoodYawDeg
	 * (the actor's yaw when the get-up ended): a relative turn turns from there, an absolute one (faceDirection, or a target whose yaw the
	 * caller resolved into FBeatInput::FaceYawDeg) the shortest way onto its yaw. Step BeatIndex values index Mark.Beats (From added). False
	 * + OutRefusal (one sentence) for a non-IsAfterGetUpKind beat or anything BuildPlaySteps refuses (a target turn with no yaw, a
	 * look-around with no clip).
	 */
	bool BuildAfterGetUpSteps(const FMarkInput& Mark, int32 From, double StoodYawDeg, const FOptions& Options, TArray<FPlayStep>& OutSteps,
		FString& OutRefusal);

	// ---- JSON edge (pure data; no world) ----------------------------------------------------------------------------------------

	/** The get_route_take mark view (UE cm; what the preview payload carries) -> FMarkInput. Fails only for a non-object mark. */
	bool ParseMarksJson(const TArray<TSharedPtr<FJsonValue>>& Marks, TArray<FMarkInput>& OutMarks, FString& OutError);

	// ---- doc 129 "Loosen a group": the Loose values of a CHARACTER Route take (pure; the ONE parse the preview and the bake share) ------

	/** theatre:route:loose:departDelaySeconds: (0, this] seconds, on a START / STOP mark spec (theatre_py _route_loose). */
	inline constexpr double GLooseDelayMaxSeconds = 3.0;
	/** theatre:route:loose:pacePercent: [-this, this], never 0, on the take spec. */
	inline constexpr double GLoosePaceMaxPercent = 15.0;
	/** Validity codes (theatre_py carries the same codes; the bake refuses the INVALID ones, the preview shows them). */
	inline constexpr const TCHAR* GCodeLooseValueRange = TEXT("LOOSE_VALUE_RANGE");
	inline constexpr const TCHAR* GCodeLooseDelayWithPreshot = TEXT("LOOSE_DELAY_WITH_PRESHOT");
	inline constexpr const TCHAR* GCodeLooseDelayIgnored = TEXT("LOOSE_DELAY_IGNORED");

	/** What a take's Loose values do to its solve. Nothing set = the take has none: every field below is then empty / unset / false. */
	struct FLooseValues
	{
		/** The take CARRIES at least one Loose value (the view's top-level "loose" object, or a mark's depart_delay_seconds) - applied or
		 *  not (an ignored / invalid one still carries). The fingerprint's ";loose=" rule (TheatreGenAnim::WithRouteLoosePart). */
		bool bCarried = false;
		/** The valid pace (percent, != 0) to apply; unset = none (absent, or invalid - see Invalid). */
		TOptional<double> PacePercent;
		/** Per mark (parallel to the view's marks; empty when no delay is applied): the valid departure delay to apply, 0 = none. */
		TArray<double> DelaySeconds;
		/** INVALID values, one "<CODE>: <plain sentence>" each: the bake refuses the take; the preview shows them and applies nothing of them. */
		TArray<FString> Invalid;
		/** Take warnings, one "<CODE>: <plain sentence>" each (a delay on a mark that is now a PASS / GOAL: ignored, never reclassified). */
		TArray<FString> Warnings;

		bool HasDelay() const;
		/** A delay or a pace is applied (the arrive-with re-time then runs the reference solve). */
		bool AppliesAny() const { return PacePercent.IsSet() || HasDelay(); }
	};

	/**
	 * THE Loose parse (doc 129 s2.2), from a get_route_take view (the bake's snapshot) or the solve-preview payload: the top-level `loose`
	 * object (`pace_percent` number | null; ABSENT on a take with no value) and each mark's `depart_delay_seconds` (present only when stored).
	 * A delay acts on START and on a STOP only, by the mark's `kind` (the view's derived ADR 69 kind; absent = derived here the same way:
	 * index 0 START, the last GOAL, else STOP when it has beats) - read BEFORE the delay is added, so a stale delay on a PASS / GOAL is
	 * ignored with GCodeLooseDelayIgnored and never turns the mark into a STOP; so is a START delay on a ONE-mark (standing) take: a lone
 * START has no departure, and the fall / paired / takedown beat there must stay last in the queue (nothing applied, so not in the cap).
 * Out of range / NaN -> GCodeLooseValueRange; a START delay on
	 * a take with a pre-shot start (START's start_seconds < 0) -> GCodeLooseDelayWithPreshot. Characters only: the callers are the
	 * character preview / bake (a prop / camera body never reaches them; theatre_py warns LOOSE_NOT_CHARACTER there).
	 */
	void ParseLooseJson(const TSharedPtr<FJsonObject>& Take, const TArray<TSharedPtr<FJsonValue>>& Marks, FLooseValues& Out);

	/** FLooseValues::bCarried on a whole take view (its top-level "loose" object, or any marks[i].depart_delay_seconds): the ONE rule the
	 *  bake's fingerprint and the take projection's out-of-date compare (TheatreRouteTake.cpp) both use. */
	bool TakeCarriesLoose(const TSharedPtr<FJsonObject>& Take);

	/** The delays into the timing marks: DepartureHoldSeconds += d (ADDS to a takedown attacker's own departure delay, never replaces it)
	 *  and LooseDepartureSeconds = d. Nothing at all when Loose.DelaySeconds is empty (every take without a delay: the marks are untouched). */
	void ApplyLooseDelays(const FLooseValues& Loose, TArray<FMarkInput>& InOutMarks);

	/** The preview's marks[].beats[] entry: name, kind, status, timing, reason, seconds (solver contribution, NOT a duration),
	 *  offset_seconds, duration_seconds (JSON null when unknown), facing_delta_after_deg, facing_yaw_after_deg (null when unknown),
	 *  and (doc 84, additive) clip / clip_seconds (null when the beat plays no clip or none was resolved). */
	TSharedRef<FJsonObject> BeatPlanToJson(const FBeatPlan& Beat);
}
