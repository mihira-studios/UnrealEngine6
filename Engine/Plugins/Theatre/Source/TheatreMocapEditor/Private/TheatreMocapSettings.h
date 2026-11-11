// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "TheatreMocapSettings.generated.h"

/**
 * Solve Mocap settings, per user and machine (Editor Preferences > Plugins > Theatre Mocap).
 *
 * The tool's location is a setting, not a shipped path (user decision 2026-11-05): mocap-to-metahuman.exe and its
 * _internal folder live outside the engine and may be swapped for another build.
 */
UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "Theatre Mocap"))
class UTheatreMocapSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UTheatreMocapSettings();

	virtual FName GetContainerName() const override { return TEXT("Editor"); }
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** mocap-to-metahuman.exe (its _internal folder must sit beside it). */
	UPROPERTY(config, EditAnywhere, Category = "Solver", meta = (FilePathFilter = "exe"))
	FFilePath ToolExe;

	/**
	 * The MocapSolver Unreal project (MocapSolver.uproject + Config/ + Binaries/Win64/UnrealEditor.target). Kept outside
	 * the engine like the tool (user decision 2026-11-11). It is never run in place: on first use it is copied to
	 * %LOCALAPPDATA%\Theatre\MocapSolver, and an existing copy is reused.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Solver", meta = (FilePathFilter = "uproject"))
	FFilePath SolverProject;

	/**
	 * The people tracker (SAM 3 on ComfyUI) for two-person solves. Empty = the tool's own default (https://ask:8190).
	 * One-person solves never use it.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Solver")
	FString TrackingServerUrl;

	/** Keep each job's work folder (%LOCALAPPDATA%\Theatre\MocapJobs\...) after a successful take write. */
	UPROPERTY(config, EditAnywhere, Category = "Jobs")
	bool bKeepJobFolders = true;

	/** Seconds without any progress line from the tool or the solver before the job reads "stalled". */
	UPROPERTY(config, EditAnywhere, Category = "Jobs", meta = (ClampMin = "30"))
	float StallSeconds = 120.f;
};
