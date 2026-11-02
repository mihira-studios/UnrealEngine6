// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// SPIKE SP2 (doc 71 section S2 + R71-3b; RULED 65-R8 gate) - ragdoll fall + get-up in the fixed-step editor-world bake.
// LEAD-RUN. Console: Theatre.GenAnim.RagdollSpike / Theatre.GenAnim.RagdollSpike.Cancel (registered in the .cpp).
//
// STATUS: PHASE 1 ONLY (the precondition probes). Phase 2 (R-a..R-d, get-up pose search, S2-P1..P6) is deliberately NOT
// built: the UE 5.8 source says the editor world's Chaos solver is stepped with dt = 0 (PhysScene_Chaos.cpp:2279-2290), so
// no body can move there whatever bShouldSimulatePhysics says. The probe measures that before anything is built on it.
// See the .cpp header for the probe design and what each line answers.
//
// Throwaway with the spike.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRagdollSpike
{
	/** True while a probe run owns the fixed step (spawned actors, world flag possibly changed). */
	bool IsRunning();
}
