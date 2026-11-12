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
}
