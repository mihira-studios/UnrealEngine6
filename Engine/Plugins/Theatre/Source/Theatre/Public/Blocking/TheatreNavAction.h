// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// FTheatreNavAction — what a character does WHEN IT ARRIVES at a waypoint.
//
// WHY THIS IS AUTHORED AND NOT DERIVED. The obvious implementation of a standing turn is a
// threshold on path curvature: turn in place when the corner is sharper than N degrees. That
// was rejected. On bb3 sq02 the sharpest corner surviving the D4 hairpin guard is 64 degrees,
// so any threshold high enough not to fire on a walked arc never fires at all, and any
// threshold low enough to fire makes three characters stop at three different corners at three
// different times — which shears the formation the D2/D4 work exists to hold. A hold and a turn
// are DIRECTION, not geometry. The director says where they happen.
//
// THE bAuthored FLAG IS LOAD-BEARING, NOT BOOKKEEPING. Two passes will silently destroy an
// authored action if it is not set:
//
//   1. MergeJunkWaypoints (ADR 35 D4) drops waypoints on a distance AND angle test. A waypoint
//      carrying "wait 3s, then turn 90 left" that gets merged away loses the instruction with no
//      error anywhere — the path still solves, still validates, and simply does not do what was
//      asked. Endpoints were already immune because they are marks; authored via-marks need the
//      same immunity for the same reason.
//   2. The formation pass offsets every character laterally off a centroid reference route. A
//      director who places a mark and says "stand HERE and turn" means that point, not that point
//      plus 160cm of band allocation. An authored waypoint pins the offset to zero.
//
// ALIGNMENT IS BY VALUE, NEVER BY INDEX. FTheatreNavPath carries WaypointActions exactly parallel
// to WaypointsUE and mutates them only through the paired helpers. This is not defensive style —
// it is the 2026-09-21 F6 defect written down: the D5 repair derived a waypoint's arc from
// Stations[Index] where Index was a WAYPOINT index, via-point insertion silently broke the
// alignment, and the result was a 180 degree path reversal caused entirely by an index that no
// longer meant what it used to. An index into one array is not an index into another.
// =====================================================================================

#include "CoreMinimal.h"

#include "TheatreNavAction.generated.h"

/** How a character should be facing when it LEAVES a waypoint. */
UENUM(BlueprintType)
enum class ETheatreNavFacing : uint8
{
	/** No standing turn. Yaw keeps tracking the direction of travel, which is the shipped
	 *  behaviour and what every waypoint the solver invented should use. */
	KeepTravelDirection UMETA(DisplayName = "Keep Travel Direction"),

	/** Face the way the mark's own arrow points. The arrow is already authored and already drawn —
	 *  it is what a director reads to mean "face this way". */
	UseMarkArrow UMETA(DisplayName = "Use Mark Arrow"),

	/** Turn TurnDeltaDeg from the direction the character arrived travelling. Signed: positive is
	 *  a right turn, matching FRotator yaw. */
	RelativeDelta UMETA(DisplayName = "Relative Delta")
};

/**
 *  One authored instruction, attached to one waypoint.
 *
 *  A default-constructed action is a no-op and costs the driver one branch — every waypoint the
 *  solver invents carries one, so this must stay cheap and must stay trivially copyable.
 */
USTRUCT(BlueprintType)
struct THEATRE_API FTheatreNavAction
{
	GENERATED_BODY()

	/** Seconds to stand still on arrival. Independent of the turn: a hold with no turn is a pause,
	 *  a turn with no hold is a pivot, and both are things a director asks for separately. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav",
		meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "30.0"))
	float HoldSeconds = 0.0f;

	/** What the character faces when it leaves. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav")
	ETheatreNavFacing Facing = ETheatreNavFacing::KeepTravelDirection;

	/** Signed degrees for RelativeDelta. Ignored otherwise. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav",
		meta = (EditCondition = "Facing == ETheatreNavFacing::RelativeDelta", ClampMin = "-180.0", ClampMax = "180.0"))
	float TurnDeltaDeg = 0.0f;

	/** Turn first, then hold — rather than the default arrive, hold, turn, leave.
	 *
	 *  Both orderings read completely differently on camera (a character who turns and then waits is
	 *  anticipating; one who waits and then turns is reacting) and neither is more correct, so it is
	 *  a property rather than a house rule. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Theatre|Nav")
	bool bTurnBeforeHold = false;

	/** RESOLVED absolute world yaw for UseMarkArrow, filled in at roster build from the mark actor.
	 *
	 *  Resolved there and not later on purpose: the path layer must never reach back into an actor to
	 *  ask what it meant. By the time a path exists, the mark it came from may have been moved,
	 *  disabled or destroyed, and a solve that quietly re-reads the world is a solve that cannot be
	 *  replayed from its own log. */
	UPROPERTY()
	float FacingYawDeg = 0.0f;

	/** True when a director placed this, false for every waypoint the solver invented.
	 *
	 *  Grants immunity from the D4 hygiene merge and pins the formation offset to zero. See the
	 *  header comment — without this the instruction is destroyed silently by two separate passes. */
	UPROPERTY()
	bool bAuthored = false;

	/** Nothing to do on arrival — the common case, and worth testing before entering any state. */
	bool IsNoOp() const
	{
		return HoldSeconds <= 0.0f && Facing == ETheatreNavFacing::KeepTravelDirection;
	}
};
