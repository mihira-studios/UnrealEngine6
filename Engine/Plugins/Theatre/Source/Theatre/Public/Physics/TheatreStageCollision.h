// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

class AUsdStageActor;

/**
 * Stage-asset collision policy (doc 78 §3, option B, lead 2026-10-11: "none of the USD assets have simple collision; all of
 * them will be use complex as simple").
 *
 * Every static mesh the USD stage actor generates gets CTF_UseComplexAsSimple, so physics bodies (the ragdoll) collide with
 * the render triangles instead of the UE-generated 18-DOP hull. Applied as a STAGE-LEVEL pass over the stage actor's
 * component tree, not inside the mesh translator, because:
 *  - collapsed props are built by the Xformable translator, whose UpdateComponents Theatre does not override;
 *  - the engine's SetupSimpleCollision runs inside the async mesh build chain, after a translator's CreateAssets returns,
 *    and resets CollisionTraceFlag to CTF_UseDefault.
 *
 * Keep the stage's FallbackCollisionType at anything but None: None skips trimesh cooking and disables collision outright
 * (USDGeomMeshTranslator.cpp:1412-1421), and this pass cannot recover a body that was never cooked (it counts them).
 *
 * Kill switch: Theatre.Stage.ComplexAsSimple 0.
 */
namespace TheatreStageCollision
{
	struct FResult
	{
		int32 Components = 0;		// static mesh components under the stage actor (point-instancer ISM/HISM excluded: BG foliage)
		int32 BodySetups = 0;		// distinct body setups among them
		int32 Flipped = 0;			// body setups switched to complex-as-simple by this pass
		int32 AlreadyComplex = 0;	// already complex-as-simple (an earlier pass, or UsdPhysics approximation=none)
		int32 NoCollision = 0;		// collision disabled / never cooked (prim collisionEnabled=false or fallback None): left alone
		int32 Recooked = 0;			// flipped setups that had no trimesh yet and were cooked here
		int32 PhysicsRecreated = 0;	// registered components whose physics state was rebuilt to pick up the flag
		bool bDisabled = false;		// the kill switch is off
	};

	/** Synchronous, idempotent. Game thread. Logs one summary line when anything changed or bLogAlways. */
	THEATRE_API FResult ApplyComplexAsSimple(AUsdStageActor* StageActor, const TCHAR* Reason, bool bLogAlways = false);

	/** Debounced: runs ApplyComplexAsSimple for this stage actor once, on the next core tick (after the load/resync finishes). */
	THEATRE_API void RequestPass(AUsdStageActor* StageActor, const TCHAR* Reason);
}
