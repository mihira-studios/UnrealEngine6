// Copyright 2026 Mihira Visual Labs

#include "Physics/TheatreEditorPhysicsStepper.h"

#include "Async/TaskGraphInterfaces.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "UObject/ObjectKey.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreEditorPhysics, Log, All);

namespace TheatreEditorPhysicsStepperPrivate
{
	struct FState
	{
		TWeakObjectPtr<UWorld> World;
		/** The bound world's scene, captured at engage; validated against World on every use (LiveScene). */
		FPhysScene_Chaos* Scene = nullptr;
		FDelegateHandle SceneStepHandle;
		FDelegateHandle CleanupHandle;
		FDelegateHandle ExitHandle;
		/** Holders, by key (safe to keep for an object that was destroyed without releasing) -> name for the log. */
		TMap<FObjectKey, FString> Users;
		/** GFrameCounter of the last advance: one step per world tick, whatever the broadcast count. */
		uint64 LastStepFrame = MAX_uint64;
		int32 SessionSteps = 0;
		int32 NonGameThreadCalls = 0;
		/** Broadcasts in a frame that already had its advance (the one-step-per-tick guard firing). Expected 0. */
		int32 SuppressedRepeats = 0;
		/** World ticks skipped because no fixed step was engaged (the run's clock went away while users still held it). */
		int32 SkippedNoFixedStep = 0;
		bool bWarnedNoFixedStep = false;
		int32 PeakUsers = 0;
	};
	static FState G;
	// Outside G: monotonic across engage sessions (probes diff it), never reset.
	static int64 GStepCount = 0;
	static double GLastStepDt = 0.0;

	static void Disengage(const TCHAR* Why);

	/** FPhysScene_Chaos::IsOwningWorldEditor is private; this is its rule (PhysScene_Chaos.cpp:632-651): the WORLD CONTEXT's type. */
	static bool IsEditorContextWorld(const UWorld* World)
	{
		if (GEngine && World)
		{
			for (const FWorldContext& C : GEngine->GetWorldContexts())
			{
				if (C.World() == World)
				{
					return C.WorldType == EWorldType::Editor;
				}
			}
		}
		return false;
	}

	static FPhysScene_Chaos* LiveScene()
	{
		UWorld* World = G.World.Get();
		return (World && G.Scene && World->GetPhysicsScene() == G.Scene) ? G.Scene : nullptr;
	}

	/** FApp's fixed step (the run's clock), or 0 = no fixed step engaged = do not step (doc 78 §2.3: run-scoped only). */
	static double StepDt()
	{
		return FApp::UseFixedTimeStep() ? FApp::GetFixedDeltaTime() : 0.0;
	}

	/** Drops holders whose object is gone without a Release. True if any holder remains. */
	static bool PruneStaleUsers()
	{
		for (auto It = G.Users.CreateIterator(); It; ++It)
		{
			if (!It.Key().ResolveObjectPtr())
			{
				UE_LOG(LogTheatreEditorPhysics, Warning, TEXT("PHYSICS STEPPER: user %s was destroyed without releasing - dropped."), *It.Value());
				It.RemoveCurrent();
			}
		}
		return G.Users.Num() > 0;
	}

	static void OnPhysSceneStep(FPhysScene_Chaos* Scene, float /*SceneDeltaSeconds - 0 in the editor world, the reason this exists*/)
	{
		if (Scene != G.Scene || !G.SceneStepHandle.IsValid())
		{
			return;
		}
		if (!IsInGameThread())
		{
			++G.NonGameThreadCalls; // never acted on off the game thread
			return;
		}
		if (G.LastStepFrame == GFrameCounter)
		{
			++G.SuppressedRepeats; // this world tick already advanced: never two steps in one tick, whatever the user count
			return;
		}
		if (!PruneStaleUsers())
		{
			// Safe inside the broadcast: a multicast delegate tolerates removal of a binding while it is being invoked.
			Disengage(TEXT("every user was destroyed without releasing"));
			return;
		}
		UWorld* World = G.World.Get();
		Chaos::FPhysicsSolver* Solver = (World && World->GetPhysicsScene() == Scene) ? Scene->GetSolver() : nullptr;
		if (!Solver)
		{
			return;
		}
		const double Dt = StepDt();
		if (Dt <= 0.0)
		{
			++G.SkippedNoFixedStep;
			if (!G.bWarnedNoFixedStep)
			{
				G.bWarnedNoFixedStep = true;
				UE_LOG(LogTheatreEditorPhysics, Warning, TEXT("PHYSICS STEPPER: no FApp fixed step engaged while %d user(s) hold the stepper - NOT stepping (bodies freeze at the editor's dt 0). The run that owns the fixed clock ended before its ragdolls stopped?"),
					G.Users.Num());
			}
			return;
		}
		G.LastStepFrame = GFrameCounter;
		// We are inside FPhysScene_Chaos::OnStartFrame, after the editor override zeroed the dt and before
		// FChaosScene::StartFrame's own dispatch loop. Advance by one step and WAIT, so the step is complete before that
		// loop's dt-0 dispatch and before EndFrame (TG_EndPhysics) pulls the results into the components (SP2 `manual`).
		FGraphEventRef Ev = Solver->AdvanceAndDispatch_External(static_cast<Chaos::FReal>(Dt));
		if (Ev.IsValid())
		{
			FTaskGraphInterface::Get().WaitUntilTaskCompletes(Ev, ENamedThreads::GameThread_Local);
		}
		++GStepCount;
		++G.SessionSteps;
		GLastStepDt = Dt;
	}

	static void OnWorldCleanup(UWorld* World, bool /*bSessionEnded*/, bool /*bCleanupResources*/)
	{
		if (World && World == G.World.Get())
		{
			Disengage(TEXT("the bound world is being cleaned up"));
		}
	}

	static void OnEnginePreExit()
	{
		Disengage(TEXT("the editor is exiting"));
	}

	static void Engage(UWorld* World, FPhysScene_Chaos* Scene, const FString& FirstUser)
	{
		G.World = World;
		G.Scene = Scene;
		G.LastStepFrame = MAX_uint64;
		G.SessionSteps = 0;
		G.NonGameThreadCalls = 0;
		G.SceneStepHandle = Scene->OnPhysSceneStep.AddStatic(&OnPhysSceneStep);
		G.CleanupHandle = FWorldDelegates::OnWorldCleanup.AddStatic(&OnWorldCleanup);
		G.ExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(&OnEnginePreExit);
		G.SuppressedRepeats = 0;
		G.SkippedNoFixedStep = 0;
		G.bWarnedNoFixedStep = false;
		G.PeakUsers = 0;
		UE_LOG(LogTheatreEditorPhysics, Log,
			TEXT("PHYSICS STEPPER ENGAGED: world %s, first user %s | ONE solver advance per world tick from OnPhysSceneStep, however many users (the editor world hands the solver dt 0) | dt = FApp fixed step %.7f s | steps EVERY dynamic body in this world while engaged"),
			*GetNameSafe(World), *FirstUser, StepDt());
	}

	/** Idempotent. Every exit path ends here: last release, world cleanup, engine pre-exit, stale users. */
	static void Disengage(const TCHAR* Why)
	{
		if (!G.SceneStepHandle.IsValid())
		{
			G.Users.Reset();
			return;
		}
		if (FPhysScene_Chaos* Scene = LiveScene())
		{
			Scene->OnPhysSceneStep.Remove(G.SceneStepHandle);
		}
		FWorldDelegates::OnWorldCleanup.Remove(G.CleanupHandle);
		FCoreDelegates::OnEnginePreExit.Remove(G.ExitHandle);
		UE_LOG(LogTheatreEditorPhysics, Log, TEXT("PHYSICS STEPPER DISENGAGED (%s): world %s | %d advance(s) this session, last dt %.7f s | peak users %d, repeat broadcasts suppressed %d (one advance per tick) | ticks skipped for no fixed step %d | users still listed %d | off-game-thread scene callbacks %d"),
			Why, *GetNameSafe(G.World.Get()), G.SessionSteps, GLastStepDt, G.PeakUsers, G.SuppressedRepeats, G.SkippedNoFixedStep, G.Users.Num(), G.NonGameThreadCalls);
		G = FState();
	}
}

FTheatreEditorPhysicsStepper::EAcquire FTheatreEditorPhysicsStepper::Acquire(UWorld* World, const UObject* User, FString* OutWhy)
{
	using namespace TheatreEditorPhysicsStepperPrivate;

	auto Refuse = [OutWhy, User](const FString& Why)
	{
		UE_LOG(LogTheatreEditorPhysics, Warning, TEXT("PHYSICS STEPPER: REFUSED for %s - %s"), *GetNameSafe(User), *Why);
		if (OutWhy)
		{
			*OutWhy = Why;
		}
		return EAcquire::Refused;
	};

	if (!ensureMsgf(IsInGameThread(), TEXT("FTheatreEditorPhysicsStepper::Acquire off the game thread")))
	{
		return Refuse(TEXT("called off the game thread"));
	}
	if (!World || !User)
	{
		return Refuse(TEXT("no world / no user"));
	}
	if (!IsEditorContextWorld(World))
	{
		// The engine steps PIE / game / preview worlds itself; a second advance would double the physics rate.
		UE_LOG(LogTheatreEditorPhysics, Verbose, TEXT("PHYSICS STEPPER: not needed for %s in %s (not an editor-context world: the engine steps it)."), *GetNameSafe(User), *GetNameSafe(World));
		return EAcquire::NotNeeded;
	}
	const UPhysicsSettings* S = UPhysicsSettings::Get();
	if (S && S->bTickPhysicsAsync)
	{
		return Refuse(FString::Printf(TEXT("UPhysicsSettings::bTickPhysicsAsync is on - the solver steps its own fixed %.6f s there; a manual advance would mean something else"), S->AsyncFixedTimeStepSize));
	}
	FPhysScene_Chaos* Scene = World->GetPhysicsScene();
	Chaos::FPhysicsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
	if (!Solver)
	{
		return Refuse(FString::Printf(TEXT("world %s has no physics scene / solver"), *GetNameSafe(World)));
	}
	if (Solver->IsStandaloneSolver())
	{
		return Refuse(TEXT("the scene's solver is standalone (it never dispatches its own advance; PhysicsSolverBase.cpp:649-653)"));
	}
	if (!FApp::UseFixedTimeStep() || FApp::GetFixedDeltaTime() <= 0.0)
	{
		// doc 78 §2.3: run-scoped only. Outside a fixed-step run the world tick is not fixed, and a fixed advance per tick
		// would run physics at the wrong speed with nothing raising. Interactive viewport ragdoll is out of scope.
		return Refuse(TEXT("no FApp fixed step is engaged - the stepper only runs inside a fixed-step run (bake / spike clock)"));
	}
	if (G.SceneStepHandle.IsValid())
	{
		if (LiveScene() != Scene)
		{
			return Refuse(FString::Printf(TEXT("already engaged on world %s (one editor world at a time)"), *GetNameSafe(G.World.Get())));
		}
	}

	const FObjectKey Key(User);
	const bool bWasEngaged = G.SceneStepHandle.IsValid();
	if (!bWasEngaged)
	{
		Engage(World, Scene, User->GetName()); // resets the session state, so users are added after it
	}
	if (!G.Users.Contains(Key))
	{
		G.Users.Add(Key, User->GetName());
		G.PeakUsers = FMath::Max(G.PeakUsers, G.Users.Num());
		if (bWasEngaged)
		{
			// The case doc 78 §2.3 names as the kill shot: a second ragdoll must NOT add a second advance per frame. It
			// cannot: there is one binding (this class's static state) and the GFrameCounter guard. Said out loud, once per join.
			UE_LOG(LogTheatreEditorPhysics, Log, TEXT("PHYSICS STEPPER: %s joined - %d users share ONE advance per world tick (no second binding, no second step)."),
				*User->GetName(), G.Users.Num());
		}
	}
	return EAcquire::Stepping;
}

void FTheatreEditorPhysicsStepper::Release(const UObject* User, const TCHAR* Why)
{
	using namespace TheatreEditorPhysicsStepperPrivate;

	if (!ensureMsgf(IsInGameThread(), TEXT("FTheatreEditorPhysicsStepper::Release off the game thread")))
	{
		return;
	}
	const FObjectKey Key(User);
	if (!User || G.Users.Remove(Key) == 0)
	{
		return; // never held it (NotNeeded / Refused), or already released: a no-op by contract
	}
	UE_LOG(LogTheatreEditorPhysics, Verbose, TEXT("PHYSICS STEPPER: %s released (%s; %d user(s) left)."), *GetNameSafe(User), Why, G.Users.Num());
	if (G.Users.Num() == 0)
	{
		Disengage(*FString::Printf(TEXT("last user %s released: %s"), *GetNameSafe(User), Why));
	}
}

bool FTheatreEditorPhysicsStepper::IsEngaged()
{
	return TheatreEditorPhysicsStepperPrivate::G.SceneStepHandle.IsValid();
}

int32 FTheatreEditorPhysicsStepper::NumUsers()
{
	return TheatreEditorPhysicsStepperPrivate::G.Users.Num();
}

int64 FTheatreEditorPhysicsStepper::GetStepCount()
{
	return TheatreEditorPhysicsStepperPrivate::GStepCount;
}

double FTheatreEditorPhysicsStepper::GetLastStepDt()
{
	return TheatreEditorPhysicsStepperPrivate::GLastStepDt;
}
