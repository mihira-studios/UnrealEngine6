// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

/**
 * APP CLOSE GUARD (plugin -> launcher contract, same brokering as ITheatreChipFactory).
 *
 * The Theatre.exe launcher owns the main window; the state that must not be lost on close (e.g. unapplied scene edits)
 * lives in the plugin. The plugin registers implementations of this feature; before the main window closes, the
 * launcher asks every one of them and keeps the window open if any refuses. No static link either way.
 */
class ITheatreAppCloseGuard : public IModularFeature
{
public:
	static FName GetFeatureName()
	{
		static const FName Name(TEXT("TheatreAppCloseGuard"));
		return Name;
	}

	virtual ~ITheatreAppCloseGuard() = default;

	/** Asked on the game thread when the user closes the app. May show a modal prompt. False keeps the app open. */
	virtual bool CanCloseApp() = 0;
};

/** True when every registered close guard lets the app close. Inline + stateless (reads IModularFeatures in Core). */
inline bool CanCloseTheatreApp()
{
	const TArray<ITheatreAppCloseGuard*> Guards = IModularFeatures::Get().GetModularFeatureImplementations<ITheatreAppCloseGuard>(
		ITheatreAppCloseGuard::GetFeatureName());
	for (ITheatreAppCloseGuard* Guard : Guards)
	{
		if (Guard && !Guard->CanCloseApp())
		{
			return false;
		}
	}
	return true;
}
