// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UMovieGraphConfig;

namespace TheatreRender::Child
{
	/**
	 * Builds the theatre.shot.v1 render graph in code (doc 57 §8, plan 61 P3.3; recipe proven by S5,
	 * .crew/RESEARCH-S5-mrg-graph-api.md):
	 *
	 *   Globals : GlobalOutputSetting -> SamplingMethod(temporal 1) -> CameraSetting(FrameCenter) -> WarmUp(32, emulate MB)
	 *             -> MultiLayerEXR(ZIP, multi-part) -> Outputs["Globals"]
	 *   beauty  : DeferredRenderPass(spatial 1, tone curve OFF, +depth 32-bit, +normal 32-bit) -> RenderLayer("beauty")
	 *             -> Outputs["beauty"]
	 *
	 * Writes {ExrDir}/{FileStem}.{####}.exr (4-digit, shot-local frame numbers), never overwriting (ADR 59). Transient (no
	 * package); the pipeline duplicates it at Initialize, so keep it referenced until then. Returns nullptr + OutError if any
	 * node, pin, edge or pre-seeded entry the recipe depends on is missing.
	 */
	UMovieGraphConfig* BuildShotGraph(const FIntPoint& Resolution, const FString& ExrDir, const FString& FileStem, FString& OutError);
}
