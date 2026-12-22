// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// TheatreRecomposeHarness — MEASUREMENT ONLY reproducibility harness for the stage
// re-composition cost investigation. Drives the A/B sequence unattended so a capture is
// repeatable and does not depend on hand-clicking a UI toggle.
//
// Registered by FTheatreModule::StartupModule, following the existing
// Theatre.TheatreExecutePythonCmd pattern (module-owned FAutoConsoleCommand handles).
//
// Nothing here changes plugin behaviour: every command calls the SAME public
// UTheatreStatics entry points (or the same dispatch + FScopedTransaction scaffold) that
// the UI calls. It only sequences them and marks the log.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRecomposeHarness
{
	/**
	 * Theatre.MeasureRecompose [StagePath] [Iterations] [SettleSeconds]
	 *
	 * Enter/Exit Shot Design, Iterations times, ONE operation per ticker fire so real Slate
	 * ticks (and therefore the VM drain and viewport redraw) happen between steps — running
	 * them back-to-back inside one frame would measure a shape no artist ever produces.
	 * StagePath defaults to the loaded AUsdStageActor's root layer real path.
	 */
	void RunMeasureRecompose(const TArray<FString>& Args);

	/**
	 * Theatre.MeasureRecompose.Dispatch [-notransaction] <cmd> <arg|key=value>...
	 *
	 * One theatre_dispatch call inside the SAME timer + FScopedTransaction scaffold the
	 * Enter/ExitShotDesign path uses, so any command can be put on the same instrument for a
	 * controlled comparison. All args are sent as STRINGS (console limitation) — use
	 * Theatre.MeasureRecompose.SetTransform for the typed fast case.
	 *
	 * -notransaction omits the FScopedTransaction, which flips AUsdStageActor onto its
	 * immediate-drain branch (GUndo == nullptr). That makes the transaction itself a
	 * measurable variable rather than an assumption.
	 */
	void RunInstrumentedDispatch(const TArray<FString>& Args);

	/**
	 * Theatre.MeasureRecompose.SetTransform [-notransaction] <PrimPath> <X> <Y> <Z> [StagePath]
	 *
	 * The known-FAST case (attribute edit into an already-present sublayer) on the same
	 * instrument, with a correctly TYPED translate arg. set_prim_transform declares
	 * `translate: list | None` (theatre_py/python/primlib/set_prim_transform.py), so the
	 * value is sent as a plain JSON list of three doubles — deliberately NOT the vec3
	 * __type__ form, which would decode to a Gf.Vec3f instead of a list.
	 */
	void RunSetTransform(const TArray<FString>& Args);

	/**
	 * Unregisters an in-flight Theatre.MeasureRecompose ticker. Called from
	 * FTheatreModule::ShutdownModule — the ticker lambda calls into this module, so leaving it
	 * registered across an unload would dangle if the editor exits mid-run.
	 */
	void CancelActiveRun();
}
