// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/IInputProcessor.h"

class AActor;

/**
 * Breaks the dependency cycle between the camera-selection path (owned by the `Theatre` module,
 * `UTheatreInputSubsystem::OnActorSelectionChanged`) and the camera input-handling logic (owned by
 * the higher-level `TheatreCameraConsole` module, which itself depends on `Theatre`). `Theatre`
 * cannot link against `TheatreCameraConsole` directly, so it looks up this factory through
 * IModularFeatures instead - the same broker pattern `ITheatreViewportService` uses to bridge the
 * plugin/launcher boundary (see ITheatreViewportService.h for the mechanism this mirrors).
 *
 * Lifetime: the implementation is registered by `TheatreCameraConsole` at module startup and is
 * valid for the whole session while that module is loaded. Callers should re-query
 * GetTheatreCameraHandlerFactory() at each use (never cache the pointer) so camera selection
 * degrades gracefully if the module is absent.
 */
class ITheatreCameraHandlerFactory : public IModularFeature
{
public:
	/** Stable feature name used for register/lookup. Process-global FName value. */
	static FName GetFeatureName()
	{
		static const FName Name(TEXT("TheatreCameraHandlerFactory"));
		return Name;
	}

	virtual ~ITheatreCameraHandlerFactory() = default;

	/** Construct the root (always-resident) input context/handler for a newly-selected camera actor. */
	virtual TSharedPtr<IInputProcessor> CreateRootCameraContext(AActor* CameraActor) = 0;

	/**
	 * Whether the camera console currently holds the viewport's pilot lock (mirrors
	 * FTheatreCameraConsoleModule::bConsoleDrivingPilot -- see BeginConsolePilot/WatchForConsoleClose
	 * in TheatreCameraConsoleModule.cpp for how that flag is maintained). This is the "camera mode is
	 * active" signal for anything gating behaviour on it, INCLUDING the launcher (Program, not a
	 * plugin module) via GetTheatreCameraHandlerFactory() below -- the same include-path-only,
	 * no-link-dependency reach ITheatreViewportService.h documents, just walked in the opposite
	 * direction (consumer queries a plugin-implemented feature instead of a launcher-implemented one).
	 * Plain queryable state, no change-notification delegate -- callers that need immediate
	 * reactivity should query it from a live-bound TAttribute re-evaluated every layout/tick pass,
	 * not cache the result.
	 */
	virtual bool IsCameraModeActive() const = 0;
};

/**
 * Fetch the TheatreCameraConsole-provided handler factory, or nullptr if none is registered.
 * Inline + stateless (only reads IModularFeatures in Core), so it is safe to call from any module
 * without a link dependency and without a cross-DLL static hazard.
 */
inline ITheatreCameraHandlerFactory* GetTheatreCameraHandlerFactory()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	const FName FeatureName = ITheatreCameraHandlerFactory::GetFeatureName();
	if (ModularFeatures.IsModularFeatureAvailable(FeatureName))
	{
		return &ModularFeatures.GetModularFeature<ITheatreCameraHandlerFactory>(FeatureName);
	}
	return nullptr;
}
