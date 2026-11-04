// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Actors/TheatreGhostActor.h"
#include "TheatreWaypointGhost.generated.h"

/**
 * Translucent stand-in showing how the driven prim will sit at the waypoint being adjusted.
 *
 * The mesh-copy technique (BuildFrom, SetGhostPose, the material look-up) now lives in ATheatreGhostActor in the Theatre
 * module so Route's proposal ghosts can share it (Blocking BA3b). This subclass keeps the Waypoint editor's class and
 * call sites unchanged; it adds nothing of its own.
 *
 * FOLLOWS ITS HANDLE BY ATTACHMENT, NOT BY TICKING. The root is attached to the handle with
 * SetAbsolute(location=relative, rotation=absolute, scale=absolute), so dragging the handle moves
 * the ghost for free while its own orientation and size stay whatever the pose says. That split is
 * also the seam for the planned full-transform waypoints: today the rotation and scale come from
 * the live prim, and when waypoints carry their own they are simply passed to SetGhostPose instead.
 */
UCLASS()
class ATheatreWaypointGhost : public ATheatreGhostActor
{
	GENERATED_BODY()
};
