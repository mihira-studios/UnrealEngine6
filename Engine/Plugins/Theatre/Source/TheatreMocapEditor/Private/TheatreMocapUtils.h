// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

/** Machine checks, paths and the Python call shared by the Solve Mocap screens. */
namespace TheatreMocap
{
	/** The solve's limits, measured 2026-11-04 (canvas C4). */
	constexpr double MinGpuGB = 12.0;          // hard stop below this
	constexpr double GpuUsedBySolveGB = 10.0;  // Theatre + the solver, peak 9.4-9.9 GB
	constexpr double FreeMemoryNeededGB = 25.0;// the solver adds 22-25 GB of commit
	
	/** Theatre stages run at 24 fps */
	constexpr  double ShotFps = 24.0;
	
	struct FGpuInfo
	{
		bool bFound = false;
		FString Name;
		/** Dedicated video memory, GiB. */
		double DedicatedGB = 0.0;
	};

	/** The GPU with the most dedicated memory; built-in Intel graphics and software adapters are ignored. */
	FGpuInfo QueryGpu();

	/** True when Gpu counts as "12 GB or more" (a 12 GB card reports a little under 12 GiB). */
	bool IsGpuBigEnough(const FGpuInfo& Gpu);

	/** Commit still available (RAM + page file), GiB; OutLimitGB = the commit limit. */
	double QueryFreeMemoryGB(double* OutLimitGB = nullptr);

	/** "C:/.../sequences/sq01/0010" from ".../0010/lay/layout/v001/sq01_0010_lay_v001.usda". */
	FString ShotRootFromLayout(const FString& LayoutLayerPath);
	/** "sq01_0010" from "sq01_0010_lay_v001.usda". */
	FString FilePrefixFromLayout(const FString& LayoutLayerPath);
	/** The take folder the next solve will claim: "mocap_v001" if none exist (the Python writer claims it for real). */
	FString PredictNextTakeName(const FString& LayoutLayerPath);
	/** "Mocap v001" from "mocap_v001". */
	FString DisplayTakeName(const FString& TakeName);

	/** "7 min 28 s" / "45 s". */
	FString FormatDurationLong(double Seconds);
	/** "7:28". */
	FString FormatClock(double Seconds);

	/**
	 * Calls a theatre_py handler that takes `result_json` and writes its return value there (the C++ side reads the
	 * file instead of decoding a Python repr). OutResult = the parsed JSON.
	 */
	bool CallPython(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, TSharedPtr<FJsonValue>& OutResult, FString& OutError);

	/** Opens a file with its default application (logs), or a folder in Explorer. */
	void OpenPath(const FString& Path);

	/**
	 * Where the solve runs on a Theatre install (release 2026-12-03, deployments `packaging/mocap/mocap.ps1`). The
	 * launcher ships three components - mocap-to-metahuman (the tool), mocap-models (the plugin's weights) and
	 * mocap-solver (the MocapSolver seed + the plugin precompiled for exactly one engine build + mocap.cmd) - and
	 * <root>\current.json records the active version of each. Theatre runs mocap.cmd; the wrapper picks the engine,
	 * seeds its own writable project and links the weights. Theatre no longer copies a project or names an engine.
	 */
	struct FMocapInstall
	{
		FString Root;            // the install root that holds current.json (C:/Theatre)
		FString MocapCmd;        // <root>/mocap-solver/<ver>/mocap.cmd (or the Editor Preferences override)
		FString SolverVersion;   // the ACTIVE mocap-solver version in current.json (names the wrapper's project folder)
		FString WorkProjectDir;  // <root>/projects/MocapSolver/<ver>: where the wrapper solves (its log is read from here)
	};

	/**
	 * Finds the install: the Editor Preferences "Mocap command" when set (its install = two folders up, as the wrapper
	 * itself resolves it), else the nearest current.json above the running engine. Fails with a plain reason when
	 * there is no install or one of the three components is not active / not on disk.
	 */
	bool ResolveMocapInstall(FMocapInstall& Out, FString& OutError);

	/**
	 * Deletes solve data in the background: Dir is first renamed to "<Dir>.deleting-<id>" on the game thread (so the
	 * next solve never sees a half-deleted folder: the wrapper simply seeds a fresh one), then removed on a worker.
	 * NEVER follows a junction or symlink: the wrapper's project links Plugins/MetaHumanBodyTracker/Content to the
	 * INSTALLED model weights, and a following delete would wipe them; links are removed as links. A folder that
	 * cannot be renamed (a file still open, e.g. a solve still running) is left alone and logged. Returns true when
	 * the rename happened (or Dir was already gone).
	 */
	bool RetireAndDeleteAsync(const FString& Dir, const TCHAR* What);

	/** Deletes, in the background, every "*.deleting-*" folder directly inside Parent (left by an interrupted delete). */
	void DeleteRetiredLeftovers(const FString& Parent);
}
