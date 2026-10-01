// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Child/TheatreRenderShotRunner.h"
#include "Containers/Ticker.h"
#include "TheatreRenderManifest.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/WeakObjectPtr.h"
#include "USDProjectSettings.h"
#include "UsdWrappers/SdfLayer.h"

class AUsdStageActor;
class UPackage;

namespace TheatreRender::Child
{
	/**
	 * Child exit codes (doc 57 §10, moved to >= 10 by the main agent's 2026-10-01 decision so none collides with the engine's
	 * own codes: a SUCCESSFUL spike child exited 3 from a teardown crash). render_result.json in each v### is the PRIMARY
	 * signal; the parent reads it first. These are delivered by a forced exit after everything is flushed, which is the only
	 * way a non-zero code reaches the parent on Windows (a clean editor exit returns the init error level, 0).
	 */
	enum class EExitCode : uint8
	{
		Ok = 0,
		ManifestInvalid = 10,      // ADR 58 strict reader / semantic rules
		ValidationMismatch = 11,   // manifest vs disk: clip windows, rates, claimed dirs, game mode, map, cameras
		Cancelled = 12,            // cancel.request
		ShotFailed = 13,           // at least one shot failed, none cancelled
		SetupFailed = 14,          // level, stage, provenance, never-save violation, timeout
	};

	/**
	 * The product render child (plan 61 P3.2 / P3.4 / P3.6), ported from the spike's FTheatreRenderSpikeDriver, which S5/S7
	 * proved. Created by FTheatreRenderModule only when -TheatreRenderManifest=<abs path> is on the command line (and neither
	 * -TheatreRenderNoChild nor the spike's -TheatreRenderSpikeStage= is).
	 *
	 * A core-ticker state machine:
	 *   wait for editor -> strict manifest parse -> validate against disk (claimed v### dirs, clip windows, 24/24, game
	 *   mode, map) -> unsaved level from world.map (NewMapFromTemplate, never saved) -> in-memory scene assembly (clips
	 *   layer at subLayer 0, layer object HELD) -> spawn AUsdStageActor, apply stageActor fields, SetRootLayer -> verify
	 *   (held root composed, clips used, render cameras are UsdGeomCameras) -> provenance -> for each shot: PIE + pipeline
	 *   (FShotRunner) -> render_result.json + render_status.json -> drop the in-memory edit -> forced exit with EExitCode.
	 *
	 * NEVER SAVES: package-save delegates fail the run if anything saves; the USD Save-Layers dialogs are forced to
	 * NeverSave in memory. A failed shot is reported per shot and does not abort the others (RULED).
	 */
	class FChildDriver
	{
	public:
		/** Null unless this process is a render child. */
		static TUniquePtr<FChildDriver> CreateFromCommandLine();

		~FChildDriver();

	private:
		explicit FChildDriver(const FString& InManifestPath);

		enum class EState : uint8
		{
			WaitEditor,
			Validate,
			CreateLevel,
			AssembleScene,
			SpawnStage,
			VerifyStage,
			StartShot,
			WaitShot,
			Finalize,
			Done,
		};

		enum class EShotStatus : uint8
		{
			Queued,
			Rendering,
			Complete,
			Failed,
			Cancelled,
		};

		struct FShotState
		{
			FShotJob Job;
			/** Where this shot's marker/status go: its v### when that exists, else the manifest's directory. */
			FString MarkerDir;
			EShotStatus Status = EShotStatus::Queued;
			FString Reason;
			FShotResult Result;
			bool bResultWritten = false;
			double LastStatusWriteSeconds = 0.0;
		};

		bool Tick(float InDeltaTime);
		void SettleThen(int32 InTicks, EState InNext);
		void HideWindows();

		void StepValidate();
		void StepCreateLevel();
		void StepAssembleScene();
		void StepSpawnStage();
		void StepVerifyStage();
		void StepStartShot();
		void StepWaitShot();
		void StepFinalize();

		/** Fails the whole run before or between shots: every shot not yet finished gets a failed marker. */
		void FailRun(EExitCode InCode, const FString& InReason);
		void FinishShot(int32 InIndex, const FShotResult& InResult);
		void CancelRemaining(const FString& InReason);

		void WriteResult(int32 InIndex);
		void WriteStatus(int32 InIndex, bool bForce);
		bool IsCancelRequested() const;
		FString ResolvePath(const FString& InRelative) const;

		void OnShotFinished(const FShotResult& InResult);
		void OnPreSavePackage(UPackage* InPackage, FObjectPreSaveContext InContext);
		void OnPackageSaved(const FString& InFilename, UPackage* InPackage, FObjectPostSaveContext InContext);
		void RecordViolation(const FString& InReason);
		void AuditDirtyLayers();
		void ExitProcess();

		FString ManifestPath;
		FTheatreRenderManifest Manifest;
		bool bManifestLoaded = false;
		FString StageRootPath;
		FString ClipsLayerPath;

		TArray<FShotState> Shots;
		int32 CurrentShot = INDEX_NONE;
		FShotRunner Runner;
		bool bShotFinishedPending = false;
		FShotResult PendingResult;
		double ShotStartSeconds = 0.0;
		bool bShotTimedOut = false;
		double ShotTimeoutDeadline = 0.0;

		EExitCode ExitCode = EExitCode::Ok;
		FString RunFailureReason;
		bool bCancelRequested = false;

		FTSTicker::FDelegateHandle TickerHandle;
		FDelegateHandle PreSaveHandle;
		FDelegateHandle SavedHandle;

		EState State = EState::WaitEditor;
		EState NextAfterSettle = EState::WaitEditor;
		int32 SettleTicksRemaining = 0;
		int32 WaitEditorTicks = 0;
		bool bInTick = false;
		double DriverStartSeconds = 0.0;
		FDateTime RunStartUtc;

		bool bHideWindows = true;
		bool bOverrodeThrottle = false;
		bool bPrevThrottleCPU = true;

		bool bOverrodeUsdSaveDialogs = false;
		EUsdSaveDialogBehavior PrevSaveWhenClosing = EUsdSaveDialogBehavior::ShowPrompt;
		EUsdSaveDialogBehavior PrevSaveWhenSaving = EUsdSaveDialogBehavior::ShowPrompt;

		bool bChangedMotionBlurCVar = false;
		int32 PrevMotionBlurQuality = 0;

		/** The root layer WITH the in-memory clips insert, held from assembly to the final reload. Never saved. */
		UE::FSdfLayer HeldRootLayer;
		bool bInsertedClips = false;
		TWeakObjectPtr<AUsdStageActor> StageActor;

		/** First never-save violation. Empty = none. */
		FString ViolationReason;
	};
}
