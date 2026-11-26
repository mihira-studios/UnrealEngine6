// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreAssetLibrary.h"
#include "TheatreAssetLibraryLog.h"

DEFINE_LOG_CATEGORY(LogTheatreAssetLibrary);

#define LOCTEXT_NAMESPACE "FTheatreAssetLibraryModule"

void FTheatreAssetLibraryModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
}

void FTheatreAssetLibraryModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FTheatreAssetLibraryModule, TheatreAssetLibrary)