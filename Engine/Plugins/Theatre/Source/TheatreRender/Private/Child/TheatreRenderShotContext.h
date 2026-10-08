// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"
#include "TheatreRenderManifest.h"

/**
 * The shot the render child is rendering right now, shared between the shot runner and UTheatreRenderDataSource.
 *
 * Module-level because MRQ creates the data source itself from FMovieGraphInitConfig::DataSourceClass
 * (MovieGraphPipeline.cpp:119, NewObject<UMovieGraphDataSourceBase>(this, InitConfig.DataSourceClass)): there is no hook
 * to hand it constructor arguments. One shot renders at a time (one child runs its shots sequentially), so a single
 * active slot is enough; the runner sets it before PIE starts and clears it after PIE ends.
 */
namespace TheatreRender::Child
{
	/**
	 * Child constants fixed by preset theatre.shot.v1 (ADR 58 §3 "Child constants that are NOT manifest fields"). They are
	 * recorded in render_result.json, not in the manifest; changing one is a new preset id.
	 */
	/** Output frames rendered before localRange.first, stage time clamped to stageRange.first, files deleted after. */
	inline constexpr int32 PrimingFrames = 2;
	/** Engine warm-up frames held at the shot's first frame (first-frame motion-blur emulation ON). */
	inline constexpr int32 NumWarmUpFrames = 32;
	/** Residuals at or below this (frames) are float noise and are not counted as snaps. */
	inline constexpr double SnapLogThreshold = 1e-6;

	/** v1 requires TCPS == FPS == 24 (V8). */
	inline FFrameRate GetDisplayRate() { return FFrameRate(24, 1); }
	/** 24000/1: the stock sequence data source's fallback, so 1 output frame == 1000 ticks as in a stock render. */
	inline FFrameRate GetTickResolution() { return FFrameRate(24000, 1); }

	struct FActiveShot
	{
		FString Name;
		/** INCLUSIVE scene-stage frames: what AUsdStageActor::SetTime receives. */
		FTheatreRenderFrameRange StageRange;
		/** INCLUSIVE shot-local frames: MRQ root time, and so the {frame_number} in file names (ADR 59). */
		FTheatreRenderFrameRange LocalRange;
		FString CameraPrimPath;
	};

	/** What the data source saw during the shot, for render_result.json. Reset per shot. */
	struct FShotRunStats
	{
		int32 TimeSets = 0;
		/** Incoming times that were not whole frames and were snapped. */
		int32 Snaps = 0;
		double MaxSnapResidual = 0.0;
		double MaxSnapResidualAt = 0.0;
		/** Time sets clamped into the stage window (priming frames, warm-up / emulation samples, cool-down). */
		int32 Clamps = 0;
		/** Priming output frames on which the shader-compile flush ran. */
		int32 PrimingFlushes = 0;
		/** Highest shot-local OUTPUT frame that reached the stage (progress). */
		int32 LastOutputLocalFrame = INDEX_NONE;
		/** GetTime() != the value just set (doc 57 §5). Fails the shot. */
		int32 TimeMismatches = 0;
	};

	/** Null while no shot is rendering. */
	const FActiveShot* GetActiveShot();
	void SetActiveShot(const FActiveShot& InShot);
	void ClearActiveShot();

	FShotRunStats& GetMutableShotStats();
}
