// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTheatreRender, Log, All);

namespace TheatreRender::Child
{
	class FChildDriver;
}

/**
 * Theatre Shot Render (plan 61). Hosts the render settings and the manifest writer in the lead's editor, and drives the
 * unattended render when this process is a render child (-TheatreRenderManifest=<abs path>; see FChildDriver).
 */
class FTheatreRenderModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	TUniquePtr<TheatreRender::Child::FChildDriver> ChildDriver;
};
