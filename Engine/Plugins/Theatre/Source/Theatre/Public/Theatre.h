// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "Delegates/IDelegateInstance.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AUsdStageActor;

class FTheatreModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** Enable console c++ calls for python commands to be executed from the console for testing */
	void HandleTheatreExecutePythonCmd(const TArray<FString>& Args);

	/** Import all python modules found at Theatre/Content/Python into the unreal python environment */
	void ImportTheatrePythonModules();

	/**
	 * Fires once per AUsdStageActor when it (re)generates its full actor set (e.g. initial
	 * stage load). Binds this actor's own OnPrimChanged so incremental resyncs (sublayer
	 * inserts, DCC camera-take/animation imports, etc.) are covered too, and does an initial
	 * gizmo refresh for the actors it just generated. See UTheatreStatics::RefreshCameraGizmos.
	 */
	void HandleUsdStageActorLoaded(AUsdStageActor* StageActor);

	/** Bound per-stage-actor from HandleUsdStageActorLoaded; keeps camera gizmos in sync with
	 *  every incremental resync, not just the initial load. StageActor is a payload arg bound
	 *  by AddRaw, appended after the delegate's own (PrimPath, bResync) parameters. */
	void HandleUsdPrimChanged(const FString& PrimPath, bool bResync, AUsdStageActor* StageActor);

	TSharedPtr<class FAutoConsoleCommand> TheatreExecutePythonConsoleCmd;

	FDelegateHandle OnUsdStageActorLoadedHandle;

	/** One OnPrimChanged binding per live stage actor we've seen via OnActorLoaded, keyed so we
	 *  can unbind cleanly on ShutdownModule without needing the actor to still be valid. */
	TMap<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle> UsdPrimChangedHandles;

	// MEASUREMENT ONLY (stage re-composition cost spike). Handlers live in
	// Private/TheatreRecomposeHarness.cpp; all logging is gated behind
	// Theatre.Recompose.LogTimings / Theatre.Recompose.LogNotices, both default 0.
	TSharedPtr<class FAutoConsoleCommand> MeasureRecomposeConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> MeasureRecomposeDispatchConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> MeasureRecomposeSetTransformConsoleCmd;

	// Spike driver for the procedural-blocking nav solve; implemented in
	// Private/Blocking/TheatreNavHarness.cpp. Gather-and-dump only at this stage.
	TSharedPtr<class FAutoConsoleCommand> NavProbeConsoleCmd;

	// Part 0a of the blocking worklist: the ADR 32 D4 polyline-drive spike.
	TSharedPtr<class FAutoConsoleCommand> NavDriveConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavDriveAbortConsoleCmd;

	// Formation measurement (baseline for ADR 35 D2). See Blocking/TheatreNavGroup.h.
	TSharedPtr<class FAutoConsoleCommand> NavGroupAddConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupClearConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupListConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupSolveConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupStashConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupFromWorldConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavMarkAddConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavMarkFromPrimConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavMarkNudgeConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavMarkActionConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavMarkListConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavMarkClearConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupDriveConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupDriveAbortConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavGroupClearDrawConsoleCmd;
	TSharedPtr<class FAutoConsoleCommand> NavDeferredConsoleCmd;
};
