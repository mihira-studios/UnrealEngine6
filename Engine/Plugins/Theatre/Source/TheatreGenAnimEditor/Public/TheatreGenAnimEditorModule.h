// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

/**
 * GenAnimTake authoring UI: the floating card, the draggable mark handles, the path/ghost preview
 * and the click-to-place input (doc 55 Phase F, PF1).
 *
 * Separate from Theatre for the same reason TheatreWaypointEditor is - the take projection itself
 * (UTheatreGenAnimTake) is timeline data and lives in Theatre/TimelineObjects/, while the editing
 * surface it needs is Slate, viewport input and scene geometry. Nothing in Theatre depends on this
 * module; playback and baking work with it unloaded.
 */
class FTheatreGenAnimEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override {}
	virtual void ShutdownModule() override {}
};
