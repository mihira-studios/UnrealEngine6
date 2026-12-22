// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Child/TheatreRenderExrConvention.h"

namespace TheatreRender::Child
{
	/** {v###}/png: one sub-folder per layer, each holding that layer's image sequence. */
	inline const TCHAR* PngDirName = TEXT("png");

	/**
	 * Writes every layer of one Theatre-convention EXR frame (after RewriteExrToTheatreConvention) as its own PNG
	 * (preset.imageFormat "png", 2026-10-14):
	 *   {InPngDir}/{layer}/{stem}_{layer}.{frame}.png, from the EXR's "{stem}.{frame}.exr".
	 *
	 *  - beauty: scene-linear -> sRGB, 8-bit, opaque (out-of-range values clamp).
	 *  - depth:  16-bit grey, linear in INVERSE depth over the SHOT's range (InDepth, so it does not flicker frame to frame):
	 *            65535 = InDepth.Near, 1 = InDepth.Far, 0 = sky. Near/far are recorded in {InPngDir}/depth/depth_range.json.
	 *  - normal: 8-bit, the values as stored (already 0..1 encoded).
	 *  - tag matte layers (chr_02, ...): 8-bit RGBA, straight alpha; RGB = the tag colour as authored (InLayerColours),
	 *            A = coverage. A layer with no entry in InLayerColours is un-premultiplied from its own pixels.
	 *
	 * OutFiles gets every PNG written. False with OutError on any failure; the EXR is never touched.
	 */
	bool ExportExrLayersToPng(const FString& InExrPath, const FString& InPngDir, const FDepthRange& InDepth,
		const TMap<FString, FColor>& InLayerColours, TArray<FString>& OutFiles, FString& OutError);

	/** Writes {InPngDir}/depth/depth_range.json describing the depth encoding above. */
	bool WritePngDepthRange(const FString& InPngDir, const FDepthRange& InDepth, FString& OutError);
}
