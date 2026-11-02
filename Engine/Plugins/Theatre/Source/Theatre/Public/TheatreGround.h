// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Engine/HitResult.h"
#include "CollisionQueryParams.h"

class UWorld;

/**
 * The single definition of "stage ground" for every Theatre ground trace (nav driver probe, baker, diagnostics).
 *
 * Object-type traces ignore channel responses, so a QueryOnly + ECR_Ignore editor helper is still hit. The
 * trace therefore cannot be trusted to filter; the hit has to be classified.
 */
namespace TheatreGround
{
	/**
	 * True iff Hit's actor is stage geometry:
	 *  (a) the actor, or an actor up its attachment chain, is an AUsdStageActor (USD prims stream in as their own
	 *      transient actors attached under the stage actor, so the hit actor is NOT the stage actor itself), AND
	 *  (b) it is not a character or character stand-in (ATheatreActor, ATheatreCharacterProxy, any APawn), AND
	 *  (c) it is not an editor helper (editor-only actor, ATheatreNavMark; the GenAnim/Waypoint handles and ghosts
	 *      are editor-only/NoCollision and so are caught by IsEditorOnly or never hit).
	 * (b) and (c) are checked even when (a) holds: a character prim may itself be attached under the stage.
	 */
	THEATRE_API bool IsStageGround(const FHitResult& Hit);

	/**
	 * Multi-hit object trace from Start to End; returns the first hit (nearest to Start) passing IsStageGround.
	 * Hits are already sorted by distance by the engine. Returns false if none qualify.
	 */
	THEATRE_API bool TraceStageGround(UWorld* World, FHitResult& OutHit, const FVector& Start, const FVector& End,
		const FCollisionObjectQueryParams& ObjectParams, const FCollisionQueryParams& QueryParams);
}
