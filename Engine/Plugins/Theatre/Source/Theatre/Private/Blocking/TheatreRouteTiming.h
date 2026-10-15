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
//   sitOn / standUp authored duration if any (partial: whether the clip fits it is a bake matter); else the length of the
//                   animation asset FOptions::ResolveAnimClip identifies from the beat's variant; else unknown-until-baked.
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
		/** DurationSeconds is UNSET: the beat runs through the end of the sim range (untilShotEnd, C69-1). Offset is known. */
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
	};

	struct FMarkInput
	{
		FString Name;
		bool bWalkOn = false;                  // endBehavior walkOn (only meaningful on the last mark)
		/** The facing at arrival (UE yaw degrees). START: the slot's placed yaw. Later marks: the arrival heading from a solve.
		 *  Unset = unknown: facing is then reported only as a delta, and an absolute turn cannot be resolved. */
		TOptional<double> ArrivalYawDeg;
		TArray<FBeatInput> Beats;              // AUTHORED ORDER
	};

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

	struct FOptions
	{
		/** deg/s. The baker's source: the SimulationProxyClass CDO driver's StandingTurnRateDegS. <= 0 = unavailable: a relative
		 *  turn's own time is then unknown (flagged), never silently 0. */
		double TurnRateDegS = 0.0;
		/** Optional. Unset = no beat can be resolved from an animation asset. */
		FAnimClipResolver ResolveAnimClip;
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

		bool bHoldEpsilon = false;
		bool bHeldUntilShotEnd = false;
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
	};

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
	};

	/** A mark's beats -> the steps the simulation plays on arrival, IN AUTHORED ORDER. False + OutRefusal (one sentence naming the mark
	 *  and the beat) when the mark holds a beat the simulation cannot play yet - a bake must refuse on it, never stand still for the
	 *  beat's length in its place and never skip it. Turn steps need the mark's arrival yaw in the plan (FMarkInput::ArrivalYawDeg). */
	bool BuildPlaySteps(const FMarkPlan& Mark, double TurnRateDegS, TArray<FPlayStep>& OutSteps, FString& OutRefusal);

	/** D16(5) per step: the hold before a turn = max(0, budget - turn time), snapped to 0 below GHoldSnapSeconds. */
	double HoldBeforeTurnSeconds(double BudgetSeconds, double TurnSeconds);

	// ---- JSON edge (pure data; no world) ----------------------------------------------------------------------------------------

	/** The get_route_take mark view (UE cm; what the preview payload carries) -> FMarkInput. Fails only for a non-object mark. */
	bool ParseMarksJson(const TArray<TSharedPtr<FJsonValue>>& Marks, TArray<FMarkInput>& OutMarks, FString& OutError);

	/** The preview's marks[].beats[] entry: name, kind, status, timing, reason, seconds (solver contribution, NOT a duration),
	 *  offset_seconds, duration_seconds (JSON null when unknown), facing_delta_after_deg, facing_yaw_after_deg (null when unknown),
	 *  and (doc 84, additive) clip / clip_seconds (null when the beat plays no clip or none was resolved). */
	TSharedRef<FJsonObject> BeatPlanToJson(const FBeatPlan& Beat);
}
