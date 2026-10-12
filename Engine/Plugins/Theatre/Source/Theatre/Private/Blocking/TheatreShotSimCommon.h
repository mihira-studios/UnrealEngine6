// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// Shot-simulation constants, the bake log category and its line sink - lifted VERBATIM out of
// TheatreGenAnimBaker.cpp (doc 76 section 7, B2 slice S1) so the coming UTheatreShotSimSession (S2+) and the
// GenAnim baker adapter share ONE definition of each. Pure move: every value below is the literal the baker
// had; nothing here may change without hand-bumping GCodeVersion, because ComputeSolverFingerprint
// (TheatreShotSimCommon.cpp) prints GCodeVersion, GSubsteps, GPreRollSeconds, GSettle*, GVia* and
// GGoalCrawlCmS into every take's bake:solverFingerprint - a changed literal flips every take to SOLVER_DRIFT.
//
// `inline constexpr`: one entity across every TU (and unity blob) that includes this - no per-TU statics.
//
// Logging: LogTheatreGenAnimBake is DEFINED once in TheatreShotSimCommon.cpp (it was file-static in the
// baker). Lifted code must log through it (or through Say as a TheatreGenAnimBakeCommon::FLogSink) so the
// lead's grep lines (=== GenAnim.Bake BEGIN / END, GOALTIMING, root determinism, READBACK ...) stay in one
// category. Module-private: not exported, not for the spikes (they include TheatreGenAnimBakeCommon.h only).
// =====================================================================================

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTheatreGenAnimBake, Log, All);

namespace TheatreShotSim
{
	/** HAND-BUMP whenever solve or bake SEMANTICS change: it is the code half of the solver fingerprint (doc 53 section 8.3). */
	inline constexpr const TCHAR* GCodeVersion = TEXT("genanim-baker/1 2026-09-25");

	inline constexpr int32 GSubsteps = 3;                  // k (D16(11)): 72 Hz at 24 fps
	inline constexpr double GPreRollSeconds = 0.5;         // doc 53 section 12.4 (UNVERIFIED that 0.5 s suffices - the ABP state at t=0 is logged)
	inline constexpr double GSettleSpeedCmS = 0.5;         // doc 53 section 12.6 / the spike's settle threshold
	inline constexpr double GSettleSeconds = 0.5;          // doc 53 section 12.6, re-expressed in seconds
	inline constexpr double GMarkToleranceCm = 5.0;        // D13: a STOP / GOAL comes to rest within 5.0cm
	inline constexpr double GViaArrivalCm = 5.0;           // TheatreNavGroup PumpAuthoredActions, verbatim
	inline constexpr double GViaStallSpeedCmS = 5.0;       //   "
	inline constexpr double GViaStallDistCm = 30.0;        //   "
	inline constexpr double GGoalCrawlCmS = 10.0;          //   "
	inline constexpr double GDeterminismGateCm = 0.001;    // doc 51 acceptance (D12/D14)
	inline constexpr double GStopHeightToleranceCm = 1.0;  // P0b (doc 75): a rest instant's feet Z vs the stage ground Z
	inline constexpr double GStopHeightProbeCm = 100.0;    // P0b: trace window above/below the rest feet (a miss beyond it warns)
	inline constexpr double GResyncWaitSeconds = 2.0;      // post-bake verify: wall time to wait for the stage actor to resync
	inline constexpr double GStallWallSeconds = 15.0;      // no world tick for this long = the editor world is not ticking
	inline constexpr int32 GSpawnGateMaxFrames = 30;       // frames to wait for the engine loop to pick the fixed step up

	// ---- B3 (doc 75 B3, 73-A1, Q11): the EXTENDED sim range. NOT printed into the legacy fingerprint (the legacy range
	// leaves the fingerprint byte-identical); a bake under the extended range appends a "range=" part that prints them.
	inline constexpr double GRangePreRollSeconds = 5.0;           // sim starts first - 5 s (an unrecorded hold; see doc 76b)
	inline constexpr double GRangePostRollSeconds = 5.0;          // sim ends at max(last + 5 s, settle)
	inline constexpr double GRangeHardCapAfterLastSeconds = 15.0; // hard cap = last + 15 s, with a take warning

	/**
	 * B3: Theatre.GenAnim.Bake.LegacyRange (default 1). 1 = the pre-B3 range (0.5 s pre-roll, end on the GOAL settle,
	 * ABORT at 2 x predicted + 10 s) - the B gate's regression mode. 0 = the extended range (FShotSimRange::Extended).
	 * Defined in TheatreShotSimCommon.cpp; read once per bake by the baker, and by ComputeSolverFingerprint.
	 */
	bool UseLegacyRange();

	/** Log one line to LogTheatreGenAnimBake at Error / Warning / Log. Usable as a TheatreGenAnimBakeCommon::FLogSink. */
	void Say(ELogVerbosity::Type Verbosity, const FString& Line);
}

// =====================================================================================
// B3: the sim range (doc 76 section 6.1 "Range as parameters from day one"; design: doc 76b). Moved here from
// TheatreShotSimSession.h (the B2 S2 placeholders) so the pure arithmetic is testable without UHT or a world.
//
// t = 0 is RECORD STEP 0 = the shot's first frame (ShotStartFrame). LastSeconds is the shot's last frame in that time
// base. Every resolved step count is rounded UP to a stage frame (a multiple of GSubsteps), so the cache keeps
// LastStep == GSubsteps x (frames - 1).
// =====================================================================================

/** Adding an enumerator is a two-way door. */
enum class EShotSimSettleRule : uint8
{
	/** Baker: after the GOAL action, ground speed < GSettleSpeedCmS for GSettleSeconds; end on the next stage frame. */
	LegacyCharacterGoalSettle,
	/** 73-A1 + Q11: end = max(last + PostRollSeconds, settle). A walkOn member is EXCLUDED from the settle test: it ends at
	 *  last + PostRollSeconds. The settle predicate itself is the client's (N = 1: the legacy character predicate). */
	PostRollOrSettle,
};

enum class EShotSimHardCapRule : uint8
{
	/** ABORT (samples discarded) at 2 x predicted + 10 s; the client derives the seconds. */
	LegacyAbortAtTwicePredictedPlus10,
	/** 73-A1: at last + HardCapAfterLastSeconds the sim ENDS keeping its samples, and the take gets a warning. The baker
	 *  still ABORTS if the goal was never reached by then (a truncated take would skip a director's mark). */
	EndWithWarningAtLastPlus15,
};

/** FShotSimRange resolved against a fixed step. INDEX_NONE = that rule is not active. */
struct FShotSimRangeSteps
{
	/** World ticks held in place before record step 0 (>= 1). */
	int32 PreRollSteps = 1;
	/** Earliest record step the sim may end at (PostRollOrSettle): frame-aligned. */
	int32 MinEndStep = INDEX_NONE;
	/** Record step at which the extended hard cap fires (EndWithWarningAtLastPlus15): frame-aligned. */
	int32 HardCapStep = INDEX_NONE;
};

struct FShotSimRange
{
	/** Unrecorded world ticks held in place before step 0. Defaults to the existing constant, not a new literal. */
	double PreRollSeconds = TheatreShotSim::GPreRollSeconds;
	/** PostRollOrSettle only. */
	double PostRollSeconds = TheatreShotSim::GRangePostRollSeconds;
	/** EndWithWarningAtLastPlus15 only. */
	double HardCapAfterLastSeconds = TheatreShotSim::GRangeHardCapAfterLastSeconds;
	/** The shot's last frame, seconds after record step 0. Read by the two extended rules only. */
	double LastSeconds = 0.0;
	EShotSimSettleRule SettleRule = EShotSimSettleRule::LegacyCharacterGoalSettle;
	EShotSimHardCapRule HardCapRule = EShotSimHardCapRule::LegacyAbortAtTwicePredictedPlus10;

	/** Default-constructed == this: today's behaviour, PreRollSeconds = GPreRollSeconds. */
	static FShotSimRange Legacy() { return FShotSimRange(); }

	/** [first - 5 s, max(last + 5 s, settle)], hard cap last + 15 s. */
	static FShotSimRange Extended(double InLastSeconds)
	{
		FShotSimRange Range;
		Range.PreRollSeconds = TheatreShotSim::GRangePreRollSeconds;
		Range.LastSeconds = InLastSeconds;
		Range.SettleRule = EShotSimSettleRule::PostRollOrSettle;
		Range.HardCapRule = EShotSimHardCapRule::EndWithWarningAtLastPlus15;
		return Range;
	}

	/** False + OutError for a range no client could mean. */
	bool Validate(FString& OutError) const
	{
		if (!FMath::IsFinite(PreRollSeconds) || !(PreRollSeconds > 0.0))
		{
			OutError = FString::Printf(TEXT("pre-roll %.3fs must be finite and > 0."), PreRollSeconds);
			return false;
		}
		const bool bExtended = SettleRule != EShotSimSettleRule::LegacyCharacterGoalSettle || HardCapRule != EShotSimHardCapRule::LegacyAbortAtTwicePredictedPlus10;
		if (bExtended && (!FMath::IsFinite(LastSeconds) || LastSeconds < 0.0 || !FMath::IsFinite(PostRollSeconds) || PostRollSeconds < 0.0
			|| !FMath::IsFinite(HardCapAfterLastSeconds) || HardCapAfterLastSeconds < PostRollSeconds))
		{
			OutError = FString::Printf(TEXT("extended range needs last %.3fs >= 0 and 0 <= post-roll %.3fs <= hard cap after last %.3fs."),
				LastSeconds, PostRollSeconds, HardCapAfterLastSeconds);
			return false;
		}
		return true;
	}

	/** Dt > 0. The legacy rules leave MinEndStep / HardCapStep INDEX_NONE; PreRollSteps is the exact pre-B3 expression. */
	FShotSimRangeSteps ResolveSteps(double Dt) const
	{
		auto RoundUpToFrame = [](int32 Step) { return ((Step + TheatreShotSim::GSubsteps - 1) / TheatreShotSim::GSubsteps) * TheatreShotSim::GSubsteps; };
		FShotSimRangeSteps Steps;
		Steps.PreRollSteps = FMath::Max(1, FMath::RoundToInt32(PreRollSeconds / Dt)); // int32 math (CR2 top-up nit); same value as pre-B3
		if (SettleRule == EShotSimSettleRule::PostRollOrSettle)
		{
			Steps.MinEndStep = RoundUpToFrame(FMath::CeilToInt32((LastSeconds + PostRollSeconds) / Dt - 1e-9));
		}
		if (HardCapRule == EShotSimHardCapRule::EndWithWarningAtLastPlus15)
		{
			Steps.HardCapStep = RoundUpToFrame(FMath::CeilToInt32((LastSeconds + HardCapAfterLastSeconds) / Dt - 1e-9));
		}
		return Steps;
	}

	/**
	 * The record step the sim ends at, or INDEX_NONE while undecided. SettleEndStep = the member's own settle-derived end
	 * (the legacy predicate's frame-rounded step; INDEX_NONE until it has settled). Legacy: exactly SettleEndStep.
	 * PostRollOrSettle: max(SettleEndStep, MinEndStep); a walkOn member never settles (Q11): MinEndStep from the start.
	 */
	int32 ResolveEndStep(const FShotSimRangeSteps& Steps, int32 SettleEndStep, bool bWalkOn) const
	{
		if (SettleRule != EShotSimSettleRule::PostRollOrSettle)
		{
			return SettleEndStep;
		}
		if (bWalkOn)
		{
			return Steps.MinEndStep;
		}
		return SettleEndStep == INDEX_NONE ? INDEX_NONE : FMath::Max(SettleEndStep, Steps.MinEndStep);
	}

	/** EndWithWarningAtLastPlus15 only: Step has reached the cap. The caller asks only while the end is undecided. */
	bool HardCapReached(const FShotSimRangeSteps& Steps, int32 Step) const
	{
		return HardCapRule == EShotSimHardCapRule::EndWithWarningAtLastPlus15 && Steps.HardCapStep != INDEX_NONE && Step >= Steps.HardCapStep;
	}
};
