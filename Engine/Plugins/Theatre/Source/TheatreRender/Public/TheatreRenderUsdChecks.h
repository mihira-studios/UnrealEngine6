// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TheatreRenderManifest.h"
#include "UsdWrappers/ForwardDeclarations.h"   // UE::FUsdStage is a template alias; only pxr.h's namespace macros come with it

/**
 * Read-only USD checks the editor's preflight runs (doc 57 §7). pxr code stays in Private/; this header exposes no pxr
 * types beyond the wrapper's forward declarations, so no consumer inherits the RTTI requirement.
 */
namespace TheatreRender
{
	/** The render camera's filmback over one shot window (V14). */
	struct FCameraFilmback
	{
		/** horizontalAperture / verticalAperture at the window's first frame (USD units; only the ratio is used). */
		double HorizontalAperture = 0.0;
		double VerticalAperture = 0.0;
		/** Either aperture has an opinion. False = unauthored (V14b: 16:9 fallback + warning). */
		bool bAuthored = false;
		/** More than one distinct value inside the window (V14a: refuse; one image sequence has one size). */
		bool bTimeVarying = false;

		double Aspect() const { return VerticalAperture > 0.0 ? HorizontalAperture / VerticalAperture : 0.0; }
	};

	/** Reads cam_<scope>'s apertures on the COMPOSED live stage (value clips included) across StageRange. */
	THEATRERENDER_API bool ReadCameraFilmback(const UE::FUsdStage& InStage, const FString& InCameraPrimPath,
		const FTheatreRenderFrameRange& InStageRange, FCameraFilmback& OutFilmback, FString& OutError);

	/**
	 * V6 (first half): InPrimPath is a UsdGeomCamera on the stage composed from InRootLayerPath (the shot root
	 * {seq}_{shot}.usda, where ActiveCamera lives). Opened with payloads unloaded, so it is cheap and loads no assets.
	 */
	THEATRERENDER_API bool IsCameraOnStage(const FString& InRootLayerPath, const FString& InPrimPath, FString& OutError);

	/**
	 * V6 (second half): the clip layer authors time samples on at least one attribute of InPrimPath (cam_<scope>). Proves
	 * the active-camera bake happened, because the bake can no-op (_bake_active_camera_to_clip.py:103-108).
	 */
	THEATRERENDER_API bool LayerHasTimeSamplesOnPrim(const FString& InLayerPath, const FString& InPrimPath, FString& OutError);

	/**
	 * P4.2 guard for the scene ROOT layer. In scene view the root is always dirty: exit_shot rewrites its subLayerPaths in
	 * memory and never saves (exit_shot.py:85-98). That insert must never be written into the published scene file, so the
	 * root is never saved; instead this reports whether the live layer differs from the file on disk in ANYTHING BUT
	 * subLayerPaths. Such edits would not render (the child builds the root from disk), so the preflight refuses.
	 */
	THEATRERENDER_API bool LiveLayerDiffersFromDiskBeyondSubLayers(const FString& InLayerIdentifier, bool& bOutDiffers, FString& OutError);

	/**
	 * ADR 59 claim, step 3 for ONE shot: N = 1 + max(existing v\d{3,}) in InRenderDir; create InRenderDir/.claim-{InRenderId};
	 * MoveFile it to v{N:03}; on collision N+1 (bounded, 100). Creates InRenderDir if needed. Returns the claimed absolute
	 * directory. Writes nothing into it: the caller claims EVERY shot first, then writes the one manifest into each (the
	 * 2026-10-01 ordering fix: the manifest names every shot's v###, so it can only be written once all are claimed).
	 */
	/** Colour-tag census for the preflight (V15, ADR 65): which chr/prp/env slots have no theatre:tagColor. */
	struct FColourTagCensus
	{
		int32 NumSlots = 0;
		/** Slot prim paths (/world/{scope}/{chr|prp|env}/{slot}) with no tag, in stage order. */
		TArray<FString> Untagged;
		/** Slot prim path -> its authored key, for every slot with a non-empty tag (the caller validates the keys). */
		TArray<TPair<FString, FString>> Tagged;
	};

	/**
	 * Counts the chr/prp/env slots on the live stage, lists the untagged ones and returns every authored key. Keys are
	 * validated by the caller against the palette (this module does not depend on Theatre), exactly as the render child
	 * does. Never fails the render: a census problem returns false and the preflight simply skips the warning.
	 */
	THEATRERENDER_API bool CountColourTags(const UE::FUsdStage& InStage, FColourTagCensus& OutCensus, FString& OutError);

	THEATRERENDER_API bool ClaimVersionDir(const FString& InRenderDir, const FString& InRenderId, FString& OutVersionDir, FString& OutError);
}
