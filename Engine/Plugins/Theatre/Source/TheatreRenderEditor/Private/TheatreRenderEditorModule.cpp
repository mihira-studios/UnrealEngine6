// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreRenderLauncher.h"

#include "Features/IModularFeatures.h"
#include "ITheatreRenderLauncher.h"
#include "Modules/ModuleManager.h"
#include "TheatreRenderChild.h"

DEFINE_LOG_CATEGORY(LogTheatreRenderEditor);

class FTheatreRenderEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// A render child never launches renders (and must not offer to).
		if (TheatreRenderChild::IsRenderChild())
		{
			return;
		}
		Launcher = MakeUnique<FTheatreRenderLauncher>();
		IModularFeatures::Get().RegisterModularFeature(ITheatreRenderLauncher::GetModularFeatureName(), Launcher.Get());
	}

	virtual void ShutdownModule() override
	{
		if (Launcher)
		{
			IModularFeatures::Get().UnregisterModularFeature(ITheatreRenderLauncher::GetModularFeatureName(), Launcher.Get());
			Launcher.Reset();
		}
	}

private:
	TUniquePtr<FTheatreRenderLauncher> Launcher;
};

IMPLEMENT_MODULE(FTheatreRenderEditorModule, TheatreRenderEditor)
