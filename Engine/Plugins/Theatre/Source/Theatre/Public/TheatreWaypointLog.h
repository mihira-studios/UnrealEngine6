// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

/**
 * Waypoint authoring and playback, from both sides of the module split: the take lives in Theatre
 * and the editing UI in TheatreWaypointEditor, and one category means one filter covers a whole
 * session - `Log LogTheatreWaypoint Verbose` for the per-edit detail, Display for the decisions.
 *
 * Every line leads with the prim path the take drives, because a shot runs several waypoint takes
 * at once and the interesting question is almost always which one.
 */
THEATRE_API DECLARE_LOG_CATEGORY_EXTERN(LogTheatreWaypoint, Log, All);
