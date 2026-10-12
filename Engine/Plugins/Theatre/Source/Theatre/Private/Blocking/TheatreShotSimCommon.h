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

	/** Log one line to LogTheatreGenAnimBake at Error / Warning / Log. Usable as a TheatreGenAnimBakeCommon::FLogSink. */
	void Say(ELogVerbosity::Type Verbosity, const FString& Line);
}
