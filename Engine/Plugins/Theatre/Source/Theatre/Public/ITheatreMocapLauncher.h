// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

class UTheatreShots;

/**
 * Solve Mocap (TTR-670): a video of one or two performers becomes a shot-level Mocap take
 * (takes/mocap/mocap_vNNN/), which Review then applies to Manny-skeleton characters as a normal Animation take.
 *
 * The timeline's Solve Mocap button (just before Render) reaches the launcher through IModularFeatures, as the Render
 * button reaches ITheatreRenderLauncher, so TheatreTimeline needs no link dependency on TheatreMocapEditor and the
 * button stays disabled (it does not vanish) when nothing has registered one.
 */
class ITheatreMocapLauncher : public IModularFeature
{
public:
	virtual ~ITheatreMocapLauncher() = default;

	static FName GetModularFeatureName()
	{
		static const FName FeatureName(TEXT("TheatreMocapLauncher"));
		return FeatureName;
	}

	/** The registered launcher, or nullptr. Re-query on every use; never cache it (it can unregister on shutdown). */
	static ITheatreMocapLauncher* Get()
	{
		IModularFeatures& Features = IModularFeatures::Get();
		return Features.IsModularFeatureAvailable(GetModularFeatureName())
			? &Features.GetModularFeature<ITheatreMocapLauncher>(GetModularFeatureName())
			: nullptr;
	}

	/** False with a user-facing reason when a solve cannot start now (e.g. one is already running). */
	virtual bool CanSolve(FText& OutReason) const = 0;

	/** Starts the Solve Mocap flow for Shot (the Video step first). */
	virtual void OpenSolveMocap(UTheatreShots& Shot) = 0;
};
