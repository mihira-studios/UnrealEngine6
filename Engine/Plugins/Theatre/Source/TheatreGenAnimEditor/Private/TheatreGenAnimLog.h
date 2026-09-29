// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

/**
 * GenAnimTake authoring UI: the card, the mark handles, placement input, path/ghost drawing and
 * proximity. One category for the whole module - `Log LogTheatreGenAnimEditor Verbose` for the
 * per-edit detail, Display for the lifecycle decisions (card open/close, bake lock).
 *
 * Declared here (module-private) rather than in Theatre/Public the way LogTheatreWaypoint is,
 * because nothing outside this module logs to it - defined in TheatreGenAnimEditorModule.cpp.
 */
DECLARE_LOG_CATEGORY_EXTERN(LogTheatreGenAnimEditor, Log, All);
