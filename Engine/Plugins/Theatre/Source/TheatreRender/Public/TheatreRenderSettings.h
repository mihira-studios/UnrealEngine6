// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPath.h"
#include "TheatreRenderSettings.generated.h"

/** How a shot's output size is derived (doc 57 resolution row; Q8', lead: "pretty sure this is not a one way gate"). */
UENUM()
enum class ETheatreRenderResolutionMode : uint8
{
	/** Width = anchor; height from the render camera's filmback aspect. */
	FitWidth,
	/** Height = anchor; width from the render camera's filmback aspect. */
	FitHeight,
	/** Fixed size; the filmback is ignored. A mismatched aspect letterboxes (constrain-aspect stays on). */
	Explicit,
};

/** The resolution policy as plain data, so the resolver below is a pure function the manifest writer can record. */
struct FTheatreRenderResolutionPolicy
{
	ETheatreRenderResolutionMode Mode = ETheatreRenderResolutionMode::FitWidth;
	int32 Anchor = 1920;
	FIntPoint Explicit = FIntPoint(1920, 1080);
	bool bRoundToEven = true;
};

namespace TheatreRender
{
	/**
	 * Resolve one shot's output size from the policy and the render camera's filmback (mm), read at the shot's first
	 * frame. "Rounded to even" is round(x/2)*2, so cor sc_01 (24.89 x 10.41 mm, FitWidth 1920) gives 1920 x 804.
	 * Returns false with OutError on an invalid policy or, for Fit modes, a non-positive or non-finite filmback.
	 * Never substitutes a size: the 16:9 fallback for an unauthored filmback is preflight's decision (V14), not this.
	 */
	THEATRERENDER_API bool ResolveOutputResolution(const FTheatreRenderResolutionPolicy& Policy,
		double SensorWidth, double SensorHeight, FIntPoint& OutResolution, FString& OutError);
}

/**
 * Shot Render settings (plan 61 P1.6), Project Settings -> Plugins -> Theatre Render, stored in DefaultTheatre.ini under
 * [/Script/TheatreRender.TheatreRenderSettings].
 *
 * Read by the lead's editor only. It resolves every value into the render manifest (ADR 58: world.map,
 * shots[].output.resolution + resolutionPolicy, preset.motionBlur), and the render child reads the manifest, never
 * this class, so a render is reproducible from its manifest alone.
 */
UCLASS(Config = Theatre, DefaultConfig, meta = (DisplayName = "Theatre Render"))
class THEATRERENDER_API UTheatreRenderSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static const UTheatreRenderSettings& Get() { return *GetDefault<UTheatreRenderSettings>(); }

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/**
	 * The level the render child opens, as a new UNSAVED level built from this template (NewMapFromTemplate, never
	 * saved). Lead, 2026-10-01: "make that configurable in the DefaultTheatre.ini, with the default being set to the
	 * Template_Default map". Unset also means Template_Default.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "World", meta = (AllowedClasses = "/Script/Engine.World"))
	FSoftObjectPath RenderLevel = FSoftObjectPath(TEXT("/Engine/Maps/Templates/Template_Default.Template_Default"));

	UPROPERTY(Config, EditAnywhere, Category = "Output")
	ETheatreRenderResolutionMode ResolutionMode = ETheatreRenderResolutionMode::FitWidth;

	/** FitWidth: the width. FitHeight: the height (its natural value is 1080). Unused by Explicit. */
	UPROPERTY(Config, EditAnywhere, Category = "Output", meta = (ClampMin = "2", UIMax = "8192",
		EditCondition = "ResolutionMode != ETheatreRenderResolutionMode::Explicit"))
	int32 ResolutionAnchor = 1920;

	UPROPERTY(Config, EditAnywhere, Category = "Output", meta = (
		EditCondition = "ResolutionMode == ETheatreRenderResolutionMode::Explicit"))
	FIntPoint ExplicitResolution = FIntPoint(1920, 1080);

	/** Round the derived dimension to the nearest even number. With Explicit, an odd size is refused, not rounded. */
	UPROPERTY(Config, EditAnywhere, Category = "Output")
	bool bRoundToEven = true;

	/** Off sets r.MotionBlurQuality 0 for the render and restores it afterwards. Lead, 2026-10-01: "configurable please". */
	UPROPERTY(Config, EditAnywhere, Category = "Output")
	bool bMotionBlur = false;

	FTheatreRenderResolutionPolicy GetResolutionPolicy() const;

	/** RenderLevel as a long package name for NewMapFromTemplate; Template_Default when unset. */
	FString GetRenderLevelPackageName() const;
};
