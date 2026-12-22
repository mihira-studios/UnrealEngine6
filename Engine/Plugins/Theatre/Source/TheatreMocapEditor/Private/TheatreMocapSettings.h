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

	/**
	 * Leave empty on an install: Theatre runs the active <root>\mocap-solver\<ver>\mocap.cmd from the install's
	 * current.json (release 2026-12-03). Set it only where Theatre does not run from an install (a development build),
	 * to an INSTALLED mocap.cmd: the wrapper still uses that install's active engine, models and tool.
	 * (Replaces ToolExe + SolverProject: the wrapper now finds the tool and seeds the solver project itself.)
	 */
	UPROPERTY(config, EditAnywhere, Category = "Solver", meta = (FilePathFilter = "cmd"))
	FFilePath MocapCommand;

	/**
	 * The people tracker (SAM 3 on ComfyUI) for two-person solves. Empty = the tool's own default (https://ask:8190).
	 * One-person solves never use it.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Solver")
	FString TrackingServerUrl;

	/**
	 * Keep the solve data (for debugging a solve). Off = deleted once a solve is done: the wrapper's working project
	 * (<install>\projects\MocapSolver\<ver>, re-seeded by the next solve) when the solve ends, and the job's out\ folder
	 * (trimmed video, tracking crops, the solver's package) when a failed solve ends or Review closes. The job's small
	 * text files stay (run.log, solver.log, job.json, take_result.json). The take in the shot never depends on any of it.
	 * (Replaces bKeepJobFolders, which nothing read.)
	 */
	UPROPERTY(config, EditAnywhere, Category = "Jobs")
	bool bKeepSolveData = false;

	/** Seconds without any progress line from the tool or the solver before the job reads "stalled". */
	UPROPERTY(config, EditAnywhere, Category = "Jobs", meta = (ClampMin = "30"))
	float StallSeconds = 120.f;
};
