// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreCharacterActivation - the take-agnostic core of D8 activation (doc 81 slice C2a).
//
// "Put a baked take's cache onto the character": gate the artifact, deactivate a conflicting ActorTakes take
// (OD8), payload-swap the cache onto the character's Animation leaf in the shot's lay layer, confirm, roll back.
// MOVED verbatim out of TheatreGenAnim::ActivateTake (TimelineObjects/TheatreGenAnimTake.cpp) so the Route take can
// call the same code and so the GenAnim take file can be deleted later without taking this with it.
//
// The CALLER owns every take-specific gate (bake-lock carve-out, projection refresh, take lookup, state, cache path
// field, shot-start-frame agreement) and the confirmation of the result; this core knows nothing of GenAnim or Route.
// Private to the Theatre module (nothing outside it needs it).
// =====================================================================================

#include "CoreMinimal.h"

class UTheatreShots;

namespace TheatreCharacterActivation
{
	/**
	 * Activate an artifact (baked cache) on a character prim. Game thread.
	 *
	 * Checks, in order, all BEFORE anything is unloaded: artifact path absolute, artifact exists, shot has a lay layer.
	 * Then OD8 (deactivate an active ActorTakes take on the prim), AddAnimationToLayer(lay, prim, artifact,
	 * ShotStartFrame), then Confirm. A failure anywhere after OD8 rolls back (UnloadAnimationFromLayer + re-activating
	 * the OD8 take).
	 *
	 * @param TakePath       Used only in error text ("ActivateTake: <TakePath> ...").
	 * @param ConfirmActive  Called after a successful payload write. Returns true when the take now reports active;
	 *                       on false it must set OutFailure to the reason (inserted into "activating X failed: <reason>").
	 *                       This is where the caller refreshes its own projection.
	 * @param AfterRollback  Called after a rollback, before OutError is set: the caller refreshes its projection again.
	 * @param OutError       Full, already-formatted error on failure (identical to the pre-move GenAnim strings).
	 */
	bool ActivateArtifact(UTheatreShots* Shot, const FString& TakePath, const FString& CharacterPrimPath,
		const FString& ArtifactPath, TFunctionRef<bool(FString& OutFailure)> ConfirmActive, TFunctionRef<void()> AfterRollback,
		FString& OutError);
}
