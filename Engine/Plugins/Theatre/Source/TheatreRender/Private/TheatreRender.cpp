// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreRender.h"

#include "Child/TheatreRenderChildDriver.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogTheatreRender);

void FTheatreRenderModule::StartupModule()
{
	// The flag is parsed here rather than via Theatre's TheatreRenderChild.h: doc 57 §2 forbids a TheatreRender -> Theatre
	// dependency. Same flag, same meaning.
	FString ManifestPath;
	if (FParse::Value(FCommandLine::Get(), TEXT("TheatreRenderManifest="), ManifestPath) && !ManifestPath.IsEmpty())
	{
		UE_LOG(LogTheatreRender, Display, TEXT("TheatreRender loaded as RENDER CHILD (manifest '%s')."), *ManifestPath);
		// Null when -TheatreRenderNoChild / the spike driver opts out (both log why).
		ChildDriver = TheatreRender::Child::FChildDriver::CreateFromCommandLine();
	}
	else
	{
		UE_LOG(LogTheatreRender, Display, TEXT("TheatreRender loaded (editor host)."));
	}
}

void FTheatreRenderModule::ShutdownModule()
{
	ChildDriver.Reset();
}

IMPLEMENT_MODULE(FTheatreRenderModule, TheatreRender)
