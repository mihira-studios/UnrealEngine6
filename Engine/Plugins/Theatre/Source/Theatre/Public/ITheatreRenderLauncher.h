// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

class UTheatreScene;

/** What a render writes (manifest preset.imageFormat). */
enum class ETheatreRenderImageFormat : uint8
{
	/** One multi-layer EXR per frame: beauty, depth, normal and one matte layer per tag colour. */
	Exr,
	/** The same layers, each as its own PNG sequence under png/{layer}/. */
	Png,
};

/** The passes a render delivers (manifest preset.passes; the render menu's checkboxes). */
enum class ETheatreRenderPass : uint8
{
	None = 0,
	Beauty = 1 << 0,
	/** Depth in cm, plus its viewable depth_preview. */
	Depth = 1 << 1,
	Normal = 1 << 2,
	/** One matte layer per tag colour. */
	Mattes = 1 << 3,
	All = Beauty | Depth | Normal | Mattes,
};
ENUM_CLASS_FLAGS(ETheatreRenderPass);

/** Everything the render menu chooses (2026-12-04). */
struct FTheatreRenderRequest
{
	ETheatreRenderImageFormat Format = ETheatreRenderImageFormat::Exr;
	ETheatreRenderPass Passes = ETheatreRenderPass::All;
	/**
	 * Where the shots are written: {OutputFolder}/{seq}/{shot}/v###. Empty = the pipeline's own render folder
	 * ({proj}/renders/{seq}/{shot}/v###, ADR 59).
	 */
	FString OutputFolder;
};

/**
 * Starts a shot render from the lead's editor (plan 61 P1.3 / P5.1). The timeline's Render button reaches it via
 * IModularFeatures, so TheatreTimeline needs no link dependency on the render modules, and the button stays
 * disabled (it does not vanish) when nothing has registered one.
 *
 * Shot-wise only (lead, 2026-09-30): a request names shots, never a frame range. Each named shot is rendered over its
 * own clip window from {seq}_scene_clips.usda; there is no scene-range or multi-shot-range render.
 *
 * Declared here in Theatre, next to TheatreRenderChild.h, because both the timeline and the render modules already
 * depend on Theatre.
 */
class ITheatreRenderLauncher : public IModularFeature
{
public:
	virtual ~ITheatreRenderLauncher() = default;

	static FName GetModularFeatureName()
	{
		static const FName FeatureName(TEXT("TheatreRenderLauncher"));
		return FeatureName;
	}

	/** The registered launcher, or nullptr. Re-query on every use; never cache it (it can unregister on shutdown). */
	static ITheatreRenderLauncher* Get()
	{
		IModularFeatures& Features = IModularFeatures::Get();
		return Features.IsModularFeatureAvailable(GetModularFeatureName())
			? &Features.GetModularFeature<ITheatreRenderLauncher>(GetModularFeatureName())
			: nullptr;
	}

	/** False with a user-facing reason when a render cannot start now (e.g. one is already running). */
	virtual bool CanRender(FText& OutReason) const = 0;

	/**
	 * Render the named shots of Scene, one clip window each, run sequentially in one render child. From inside a shot,
	 * ShotNames must be just that shot, and its clip must already be refreshed (UTheatreTimeline::RefreshCurrentShotClip).
	 */
	virtual void RequestRender(const UTheatreScene& Scene, const TArray<FName>& ShotNames, const FTheatreRenderRequest& Request) = 0;

	/** The pipeline's render folder for the open scene ({root}/{proj}/renders), shown as the default; empty if unknown. */
	virtual FString GetDefaultOutputFolder() const = 0;
};
