// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

/**
 * Is this process a Theatre shot-render child?
 *
 * The render child is a second stock UnrealEditor.exe, launched by the lead's editor with
 * -TheatreRenderManifest=<path> and running alongside it on the same .uproject (doc 57, editor-route ruling
 * 2026-09-30). Every Theatre module loads in it, so each StartupModule must skip anything OUTWARD-FACING: network
 * listeners (the agent bridge would bind the ToolBridgePort the lead's editor already holds), writes to shared
 * files (Python stub/tool-spec regeneration, autosave), scene auto-open and UI. Anything that changes how the
 * stage TRANSLATES (CVars, camera derived-data fix-ups) must stay on, or the render stops matching the editor.
 *
 * Header-only so every module that already depends on Theatre can ask without a new link dependency.
 */
namespace TheatreRenderChild
{
	/** Manifest path from -TheatreRenderManifest=<path>, or empty when this is not a render child. Parsed once. */
	inline const FString& GetManifestPath()
	{
		static const FString ManifestPath = []()
		{
			FString Path;
			FParse::Value(FCommandLine::Get(), TEXT("TheatreRenderManifest="), Path);
			return Path;
		}();
		return ManifestPath;
	}

	inline bool IsRenderChild()
	{
		return !GetManifestPath().IsEmpty();
	}
}
