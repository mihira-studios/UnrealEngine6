// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// FTheatreEditorPhysicsStepper - steps the EDITOR world's Chaos solver while something in it simulates.
//
// WHY THIS EXISTS. UE 5.8 hands an EWorldType::Editor world's solver dt 0 every frame: FPhysScene_Chaos::OnStartFrame
// (PhysScene_Chaos.cpp:2279-2290) zeroes UseDeltaTime whenever the scene's world context is Editor and the solver is not
// standalone. Theatre bakes, simulates and records in the editor world, so a body set to simulate there FREEZES - flag or
// no flag (UWorld::bShouldSimulatePhysics only (un)registers the physics tick functions, PhysLevel.cpp:145-150). Measured
// by SP2 (TheatreRagdollSpike, trials asis/flag: 72/72 scene dts at 0, nothing moved).
//
// THE MECHANISM (proven by SP2's `manual` trial: right dt, deterministic run to run). From the scene's own
// OnPhysSceneStep broadcast - inside OnStartFrame, after the editor override zeroed the dt and BEFORE FChaosScene::StartFrame's
// own dispatch loop - the stepper calls the solver's AdvanceAndDispatch_External(dt) once and WAITS for it, so the step is
// complete before the engine's own (dt 0) dispatch and before EndFrame (TG_EndPhysics) syncs the results into components.
// No engine edit. Cost, stated plainly: the engine's dt-0 advance still runs after ours, so the solver advances twice per
// frame (once by dt, once by 0). The alternative - a THEATRE engine edit in OnStartFrame gated by a run-scoped cvar - is
// checkpoint 2026-10-10 item A.2(b), awaiting a lead ruling; this class is A.2(a).
//
// SCOPE: WHILE ENGAGED IT STEPS EVERY DYNAMIC BODY IN THE EDITOR WORLD, not only the acquirer's. Anything else left
// simulating in that world (a stray test cube, a physics prop) moves for as long as one user holds the stepper.
//
// CONTRACT.
//  * Refcounted by USER (an object - a ragdolling proxy): Acquire/Release are idempotent per user, so a double Start or a
//    double Stop cannot unbalance the count. Engaged (hooked to OnPhysSceneStep) only while at least one user holds it.
//  * ONE PER WORLD BY CONSTRUCTION (doc 78 §2.3's kill shot: two ragdolls each advancing = two 1/72 steps per frame, the
//    wrong dt for every body, nothing errors). All state is this class's static state: one OnPhysSceneStep binding however
//    many users, plus a GFrameCounter guard, so one world tick = exactly one advance. A second user's join is logged; the
//    disengage line reports peak users and any suppressed repeat. Theatre has one editor world, so "one per world" is one
//    instance bound to one world at a time (Acquire for another world is refused while engaged).
//  * RUN-SCOPED: the dt is FApp's fixed step (Theatre's bake / spike clock, FFixedStepClock: 1/72 s). Acquire is REFUSED
//    when no fixed step is engaged (doc 78 §2.3: interactive viewport ragdoll is out of scope - a fixed advance per
//    variable world tick would run physics at the wrong speed); if the clock goes away while users still hold it, the
//    stepper stops stepping and warns once.
//  * Refused when UPhysicsSettings::bTickPhysicsAsync is set (the solver then steps its own fixed async dt; a manual
//    advance would mean something else) and for a standalone solver (it never dispatches; PhysicsSolverBase.cpp:649-653).
//  * NOT NEEDED (Acquire succeeds, nothing is hooked) for a world whose context is not Editor (PIE, game, preview): the
//    engine steps those itself, and stepping them again would double the physics rate.
//  * Logs ONE line on engage and ONE on disengage (per-user acquire/release is Verbose).
//  * Disengages on its own on world cleanup (the bound world) and engine pre-exit, and drops users that were destroyed
//    without releasing (checked every step) - the users' own Release is still the contract.
//  * Game thread only.
//
// The fixed-step clock (FFixedStepClock) is NOT owned here: the run that engages the clock (baker / spike) owns it.
// =====================================================================================

#include "CoreMinimal.h"

class UObject;
class UWorld;

class THEATRE_API FTheatreEditorPhysicsStepper
{
public:
	enum class EAcquire : uint8
	{
		/** The user holds the stepper; the bound editor world's solver is stepped every world tick. */
		Stepping,
		/** The world is not an editor-context world: the engine steps it. Nothing hooked; Release is still safe to call. */
		NotNeeded,
		/** Refused (reason in OutWhy and the log). The user does NOT hold the stepper. */
		Refused,
	};

	/**
	 * Takes a hold on the stepper for World on behalf of User. Idempotent per User. Engages (hooks the scene) on the first
	 * Stepping hold. Refuses: no world / no physics scene / async physics / standalone solver / no FApp fixed step /
	 * already bound to ANOTHER world.
	 */
	static EAcquire Acquire(UWorld* World, const UObject* User, FString* OutWhy = nullptr);

	/** Drops User's hold (no-op if it holds none). Disengages when the last hold goes. Why is logged on disengage. */
	static void Release(const UObject* User, const TCHAR* Why);

	/** True while hooked to a scene (at least one Stepping hold). */
	static bool IsEngaged();

	/** Users currently holding the stepper. */
	static int32 NumUsers();

	/** Monotonic count of solver advances the stepper has made in this process (probes diff it per world tick). */
	static int64 GetStepCount();

	/** The dt of the last advance (s), 0 before the first. */
	static double GetLastStepDt();
};
