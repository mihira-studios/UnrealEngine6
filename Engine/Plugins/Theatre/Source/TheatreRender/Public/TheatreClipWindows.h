// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TheatreRenderManifest.h"

/**
 * One shot's window in {seq}_scene_clips.usda clips[clipSet] (doc 57 §4, plan 61 P2.2). The saved clip metadata is the
 * ONLY source of a render's frame range; it is never derived from UTheatreShots arithmetic (doc 57 §0).
 */
struct FTheatreClipWindow
{
	/** Index into assetPaths. Found by path, never by list position. */
	int32 Index = INDEX_NONE;
	/** As authored, e.g. "./sh001/clip/sc_01_sh001_clip.usda" (relative to the clips layer). */
	FString AssetPath;
	/** AssetPath made absolute against the clips layer's directory and normalized. */
	FString ResolvedAssetPath;
	/** The {shot} directory of {shot}/clip/{seq}_{shot}_clip.usda; for messages only. */
	FString ShotName;
	/** INCLUSIVE scene-stage frames; the clip's authored end (Q4 n+1 RULED: no render-side range rule). */
	FTheatreRenderFrameRange StageRange;
	/** INCLUSIVE shot-local frames. Always StageRange shifted by one constant (slope exactly 1). */
	FTheatreRenderFrameRange LocalRange;
};

namespace TheatreRender
{
	/**
	 * Read and validate every window of ClipSet on ClipPrimPath in the clips layer, in cut (stage-time) order.
	 *
	 * Reads the file as SAVED on disk (an anonymous copy), and refuses if this process holds the layer with unsaved
	 * edits: the editor must save first (preflight V4), and the child must render what the editor validated.
	 *
	 * Refuses, naming the clip, on: missing prim / clip set / key; a non-integer or non-increasing active or times
	 * entry; an active index out of range or repeated; an assetPath never active; a window without exactly two times
	 * pairs starting at its active time; slope != 1; and a hole or overlap (next active != end + 1). v1 refuses
	 * everything that is not the layout add_shot_clip / update_master_clips author, because anything else means the clip
	 * data is not what this contract describes.
	 */
	THEATRERENDER_API bool ReadClipWindows(const FString& ClipsLayerPath, const FString& ClipPrimPath, const FString& ClipSet,
		TArray<FTheatreClipWindow>& OutWindows, TArray<FString>& OutErrors);

	/** The window whose ResolvedAssetPath is AbsoluteClipPath (normalized, case-insensitive), or nullptr. */
	THEATRERENDER_API const FTheatreClipWindow* FindClipWindowByResolvedPath(const TArray<FTheatreClipWindow>& Windows,
		const FString& AbsoluteClipPath);

	/**
	 * V13 (shot-wise only, RULED 2026-09-30): Requested must be EXACTLY one window's stage range. A range spanning a cut,
	 * a sub-range, a superset or the whole scene is refused, naming every shot it touches.
	 */
	THEATRERENDER_API bool ValidateShotWindowRange(const TArray<FTheatreClipWindow>& Windows, const FTheatreRenderFrameRange& Requested,
		FString& OutError);

	/**
	 * The child's re-derivation check (ADR 58 §3): the manifest shot's clip index, stage range and local range must equal
	 * the window found by its authored assetPath. Any mismatch refuses the render.
	 */
	THEATRERENDER_API bool CheckShotAgainstWindows(const FTheatreRenderManifestShot& Shot, const TArray<FTheatreClipWindow>& Windows,
		FString& OutError);

	/** timeCodesPerSecond / framesPerSecond of the layer as saved on disk (USD fallback 24 when unauthored). For V8. */
	THEATRERENDER_API bool ReadLayerTimeRates(const FString& LayerPath, double& OutTimeCodesPerSecond, double& OutFramesPerSecond,
		FString& OutError);
}
