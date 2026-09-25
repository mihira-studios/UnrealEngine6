// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

/**
 * Waypoint authoring UI: the floating panel, the draggable handles, the curve preview and the
 * click-to-place input.
 *
 * Separate from Theatre for the same reason TheatreCameraConsole is - the take itself
 * (UTheatreWaypointTake) is timeline data and lives in Theatre/TimelineObjects/ with every other
 * take, while the editing surface it needs is Slate, viewport input and scene geometry. Nothing in
 * Theatre depends on this module; playback and baking work with it unloaded.
 */
class FTheatreWaypointEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override {}
	virtual void ShutdownModule() override {}
};
