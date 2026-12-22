// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

#include "Util/Viewport/Interfaces/IViewportGetter.h"
#include "Util/Viewport/Interfaces/IViewportLocker.h"
#include "Util/Viewport/Interfaces/IViewportResolutionChanger.h"

namespace UE::VCamCore
{
	/**
	 * The complete set of viewport services VCam needs from its host, aggregated so a host can supply all
	 * three at once.
	 *
	 * VCam ships two implementations internally: FEditorViewportSystem (the Level Editor's viewports) and
	 * FGameViewportSystem (the single player viewport, for PIE and shipped games). Neither fits a
	 * standalone editor-shell Program that builds its own SEditorViewport / FEditorViewportClient rather
	 * than the Level Editor's SLevelViewport / FLevelEditorViewportClient: FEditorViewportSystem resolves
	 * viewports through GEditor->GetLevelViewportClients() plus a Level Editor config key, so it finds
	 * nothing, and such a host's viewport can never appear in that array.
	 *
	 * A host implements this interface and registers it as a MODULAR FEATURE:
	 *
	 *     IModularFeatures::Get().RegisterModularFeature(IVCamViewportSystem::GetModularFeatureName(), this);
	 *
	 * It then substitutes for the EDITOR system only; PIE and game worlds keep using FGameViewportSystem,
	 * because a host viewport is not a player viewport.
	 *
	 * Modular features rather than a direct API call on purpose: a Program target generally cannot LINK a
	 * plugin module (the plugin's DLL lives in the plugin's own Binaries directory and an import would fail
	 * the OS loader at exe start). Registration therefore goes through Core, and a host needs only this
	 * header on its include path - add VCamCore to PrivateIncludePathModuleNames, NOT to
	 * PrivateDependencyModuleNames.
	 */
	class IVCamViewportSystem
		: public IModularFeature
		, public IViewportLocker
		, public IViewportResolutionChanger
		, public IViewportGetter
	{
	public:

		static FName GetModularFeatureName()
		{
			static const FName FeatureName = FName(TEXT("VCamViewportSystem"));
			return FeatureName;
		}

		virtual ~IVCamViewportSystem() = default;
	};

	/**
	 * @return The host-registered viewport system, or nullptr when none is registered (the normal case -
	 *         the Level Editor does not register one).
	 *
	 * Header-only by design; see the linking note on IVCamViewportSystem. If several are registered the
	 * first wins - there is only ever one host viewport stack in a process.
	 */
	inline IVCamViewportSystem* GetExternalViewportSystem()
	{
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		const FName FeatureName = IVCamViewportSystem::GetModularFeatureName();
		return ModularFeatures.GetModularFeatureImplementationCount(FeatureName) > 0
			? &ModularFeatures.GetModularFeature<IVCamViewportSystem>(FeatureName)
			: nullptr;
	}
}
