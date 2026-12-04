// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"
#include "ITheatreRenderLauncher.h"
#include "TheatreRenderManifest.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTheatreRenderEditor, Log, All);

class SNotificationItem;
class UTheatreScene;

/**
 * The lead-editor side of a shot render (plan 61 Phase 4). One render at a time.
 *
 *   RequestRender:
 *     1. pre-save preflight (V1 scene view, V2 no bake, context, V3 one loaded stage actor on {seq}_scene.usda, V12 child
 *        exe + project, the dirty-layer plan incl. the scene-root guard, V10/V11 warnings)
 *     2. V4 save the dirty layers (never the scene root: its in-memory clips insert must never reach the published file)
 *     3. post-save preflight + manifest (V8 24/24, V5 clip windows, V7 clip freshness, V6 cameras, V14 resolution)
 *     4. claim every shot's v### (ADR 59), THEN write the one manifest into each (2026-10-01 ordering fix)
 *     5. launch the child: stock UnrealEditor.exe on the lead's own project (-showprojectpath=), -EnablePlugins=<this
 *        editor's enabled plugins>, detached; poll render_status.json at 2 Hz; cancel via cancel.request, kill after 60 s;
 *        a notification with progress, a Cancel button, and on finish a link to the renders (lead: no auto-open).
 *
 * All errors are aggregated and named per shot (AC4); nothing launches unless every check passes.
 */
class FTheatreRenderLauncher : public ITheatreRenderLauncher
{
public:
	virtual ~FTheatreRenderLauncher() override;

	//~ Begin ITheatreRenderLauncher
	virtual bool CanRender(FText& OutReason) const override;
	virtual void RequestRender(const UTheatreScene& Scene, const TArray<FName>& ShotNames, const FTheatreRenderRequest& Request) override;
	virtual FString GetDefaultOutputFolder() const override;
	//~ End ITheatreRenderLauncher

private:
	struct FShotRun
	{
		FString Name;
		FString OutputDir;   // absolute v###
		int32 FramesTotal = 0;
	};

	/** Builds, validates and writes everything; launches. False with every reason in OutErrors if anything refused. */
	bool PrepareAndLaunch(const UTheatreScene& Scene, const TArray<FName>& ShotNames, TArray<FString>& OutErrors,
		TArray<FString>& OutWarnings, TArray<FString>& OutSavedLayers);

	/** The format, passes and folder of the render being prepared or running (RequestRender's choice). */
	FTheatreRenderRequest Request;
	ETheatreRenderImageFormat ImageFormat = ETheatreRenderImageFormat::Exr;

	bool Tick(float InDeltaTime);
	void RequestCancel();
	void Finish();

	void ShowFailure(const FString& InTitle, const TArray<FString>& InErrors, const TArray<FString>& InWarnings) const;

	TArray<FShotRun> Shots;
	FString ManifestDir;
	FString RenderRoot;   // {RootPath}/{proj}/renders/{seq}, or {Request.OutputFolder}/{seq}
	FProcHandle ChildProcess;
	bool bRunning = false;
	bool bCancelRequested = false;
	double CancelDeadline = 0.0;
	double LastPollSeconds = 0.0;
	double StartSeconds = 0.0;
	FString ProgressText;

	TSharedPtr<SNotificationItem> Notification;
	FTSTicker::FDelegateHandle TickerHandle;
};
