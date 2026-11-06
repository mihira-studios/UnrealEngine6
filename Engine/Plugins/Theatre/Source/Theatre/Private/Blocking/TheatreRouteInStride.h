// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteInStride - doc 103 (lead UAT 2026-11-03: "B walks around A and settles facing A inside a 1.375 s shot").
//
// PURE: no world, no UObject, no CVar. The one place the three rules of doc 103 live, so the preview, the bake and the
// tests read the same numbers:
//   1. PRE-SHOT START   a Route take's START may be LEFT before the shot's first frame (theatre:route:startSeconds < 0), so the
//                       character is already in stride at frame 1001. The solve is the same; its schedule is shifted
//                       (TheatreGenAnimSolver::ShiftSolveTimes) and the bake issues the move inside the stored pre-roll.
//   2. TURN ON ARRIVAL  a mark's first beat, a `turn` with onArrival, starts turning WHILE the character arrives: lead =
//                       min(turn time, the leg's travel); the body faces travel heading + an offset that grows at the standing
//                       turn rate's share (ArrivalTurnOffsetDeg); the rest is the ordinary standing turn after the arrival.
//   3. INFEASIBLE LEG   an explicit gait whose solved cruise is far above its own band is refused in the preview with a plain
//                       sentence (DescribeInfeasibleLeg) instead of being solved at 14x walk and failing in the bake.
// =====================================================================================

#include "CoreMinimal.h"
#include "Misc/Optional.h"

namespace TheatreGenAnimSolver
{
	struct FGaitTable;
	struct FLegResult;
	struct FSolveResult;
}

namespace TheatreRouteInStride
{
	/** The earliest START departure the schema allows (seconds before the shot's first frame). The stored pre-roll is 5 s, so
	 *  this keeps the walk-in well inside the recorded frames. MAIN-AGENT default (doc 103). */
	constexpr double GMaxPreShotSeconds = 2.0;

	/** An explicit gait is refused in the preview when its solved cruise exceeds this many times its own band top (doc 103 s3). */
	constexpr double GInfeasibleOverBandFactor = 1.5;

	/** The sprint band has no top; its "top" for the refusal is this many times sprint's nominal cruise (the traversal solve's
	 *  "1.4x the fastest gait" rule, TheatreGenAnimSolver FSolveParams::TraversalPieces). */
	constexpr double GSprintTopOverNominal = 1.4;

	/** Validity / refusal codes (theatre_py _route_take mirrors the first four as validity; PRESHOT_PAST_MARK is a solve fact). */
	inline constexpr const TCHAR* GCodeStartBeats = TEXT("PRESHOT_START_BEATS");
	inline constexpr const TCHAR* GCodeWithSync = TEXT("PRESHOT_WITH_SYNC");
	inline constexpr const TCHAR* GCodeWithPair = TEXT("PRESHOT_WITH_PAIR");
	inline constexpr const TCHAR* GCodePastMark = TEXT("PRESHOT_PAST_MARK");
	inline constexpr const TCHAR* GCodeArrivalTurnPlace = TEXT("TURN_ON_ARRIVAL_PLACE");

	/**
	 * The START departure (shot seconds, <= 0) a take's authored startSeconds is played at: snapped to the bake's sim step so the
	 * preview and the bake leave on the same step. Unset / >= 0 / not finite -> 0 (today's start). Clamped at -GMaxPreShotSeconds.
	 * InStepSeconds <= 0 -> no snap.
	 */
	double SnapStartSeconds(TOptional<double> InAuthoredSeconds, double InStepSeconds);

	/** The record step the move is issued on: round(StartSeconds / StepSeconds), <= 0. 0 for InStepSeconds <= 0. */
	int32 DepartStep(double InStartSeconds, double InStepSeconds);

	/**
	 * PRESHOT_PAST_MARK: with a pre-shot start, nothing the bake measures or plays may happen before the shot's first frame - mark 1
	 * (the first mark after START) must arrive at or after 0, and so must every traversal take-off. Returns the refusal sentence, or
	 * an empty string when the solve is fine (always empty when the START departs at 0). InMarkNames parallel to the solve's marks.
	 */
	FString CheckPreShotSolve(const TheatreGenAnimSolver::FSolveResult& InSolve, const TArray<FString>& InMarkNames);

	/** The share of a turn taken while arriving: min(TurnSeconds, LegSeconds), >= 0 (0 when either is not positive). */
	double ArrivalTurnLeadSeconds(double InTurnSeconds, double InLegSeconds);

	/**
	 * The facing offset (degrees, relative to the travel heading, + = right) the body carries InSecondsIntoWindow after the window
	 * opened (window = [arrival - lead, arrival]): TotalTurnDeg x clamp(t, 0, lead) / TurnSeconds. At the arrival it is the lead
	 * share of the turn (TotalTurnDeg x lead / T); the standing turn plays the rest. 0 when TurnSeconds <= 0.
	 */
	double ArrivalTurnOffsetDeg(double InTotalTurnDeg, double InTurnSeconds, double InLeadSeconds, double InSecondsIntoWindow);

	/**
	 * Doc 103 s3: the preview refusal for an EXPLICIT gait solved far outside its band (GInfeasibleOverBandFactor x its band top;
	 * sprint's top = GSprintTopOverNominal x its nominal). Unset for an auto leg, a leg inside the limit, or a bad gait index.
	 * "leg 2 (m001 -> m002) needs ~2.8 m/s; a walk tops out at ~1.9 m/s - add a pre-shot start, turn on arrival, or change the gait".
	 */
	TOptional<FString> DescribeInfeasibleLeg(int32 InLegIndex, const FString& InFromName, const FString& InToName,
		const TheatreGenAnimSolver::FLegResult& InLeg, const TheatreGenAnimSolver::FGaitTable& InGaits);

	/** The band top DescribeInfeasibleLeg compares against (cm/s). Exposed for the test. */
	double GaitBandTopCmS(const TheatreGenAnimSolver::FGaitTable& InGaits, int32 InGaitIndex);
}
