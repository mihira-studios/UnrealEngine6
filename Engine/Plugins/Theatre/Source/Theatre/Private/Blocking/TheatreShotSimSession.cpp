// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// UTheatreShotSimSession - B2 slices S3 + S4 + S5 (doc 76 section 7): the lifecycle plumbing (S3), the world
// post-tick skeleton (S4) and the simulation phases of the core tick - spawn gate, seed, script window, live-proxy
// check, forced LOD / gait, stall guard, teardown, determinism re-run orchestration (S5) - lifted out of
// TheatreGenAnimBaker.cpp. See the header for what moved and what deliberately did not. S6: the hooks are one
// IShotSimClient (Run->Client) instead of TFunctions; call order and every log text unchanged.
// Every log line below that existed in the baker keeps its exact text and LogTheatreGenAnimBake (declared in
// TheatreShotSimCommon.h) - the lead greps them.
//
// B3: Range is FShotSimConfig::Range (the pre-roll is derived from it in Begin; the end / settle / hard cap are the
// client's to apply with the same range), the dead progress placeholders are deleted, and CompleteSimulation restores
// the clock itself (doc 76b).
// =====================================================================================

#include "Blocking/TheatreShotSimSession.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "USDStageActor.h"

/** S5: the simulation phases the session's core ticker runs (the baker's AwaitSpawn / Simulating), then the client's. */
enum class EShotSimPhase : uint8
{
	/** Waiting for a core tick already on the fixed step to spawn run RunIndex's proxy. */
	AwaitSpawn,
	/** Run RunIndex's track is stepped by the post-tick; the core tick watches for a stall and for Done. */
	Simulating,
	/** Every run done or the re-run abandoned: the core tick calls the client's TickAfterSimulation from now on. */
	Complete,
};

struct FShotSimRun
{
	// =========================== S3: live =================================================================
	FString TakeKey;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<AUsdStageActor> StageActor;
	/** S6: every hook (was 11 TFunctions + the CoreTick delegate). Set in Begin, held until the run is dropped. */
	TSharedPtr<IShotSimClient> Client;

	// ---- S5: the simulation phases.
	EShotSimPhase Phase = EShotSimPhase::AwaitSpawn;
	/** The run being spawned / stepped: 0 = the bake, 1 = the root-determinism re-run. ISLAND TODO (doc 76 section
	 *  6.3): a re-run index, not a member index. */
	int32 RunIndex = 0;
	int32 NumRuns = 1;

	// ---- S4: the post-tick skeleton's inputs and output. The hooks are the client's (IShotSimClient); the recording
	//      is shared with the client (GetRecording) so it outlives this run.
	int32 PreRollSteps = 0;
	TSharedPtr<FShotSimRecording> Recording;
	/** The track the post-tick steps (set at its spawn); INDEX_NONE = none yet (run 0 is still waiting to spawn). */
	int32 ActiveTrack = INDEX_NONE;

	// ---- clock. Engaged in Begin; restored by RestoreClock - B3: by CompleteSimulation itself on the normal path (after the
	//      last proxy is destroyed, BEFORE any client file work), else by StopSimulation (the client's abort / cancel / finish
	//      paths) or, as a backstop, by End. The FFixedStepClock destructor is the last resort.
	TheatreGenAnimBakeCommon::FFixedStepClock Clock;
	double Dt = 0.0;

	// ---- registrations: the session's own post-tick (S4) removed in UnhookWorldTick, the session's own core ticker
	//      (S5; the client's TickAfterSimulation runs inside it) removed in End.
	FDelegateHandle PostTickHandle;
	FTSTicker::FDelegateHandle TickerHandle;

	// ---- cancel bindings (BindCancelEvents / UnbindCancelEvents).
	FDelegateHandle MapChangeHandle;
	FDelegateHandle PreBeginPieHandle;
	FDelegateHandle WorldCleanupHandle;
	FDelegateHandle PreExitHandle;
	FDelegateHandle ShotLoadedHandle;
	FDelegateHandle ShotUnloadedHandle;
	FDelegateHandle StageChangedHandle;
	FDelegateHandle StageActorDestroyedHandle;

	// ---- undo barrier: pushed in Begin, popped exactly once in End.
	bool bUndoBarrierSet = false;

	// ---- deferred abort: set from the world post-tick, acted on from the core ticker (by the client).
	FString PendingAbort;

	// ---- commit flag: set by the client when its write sequence starts; never cleared for the run's life.
	bool bCommitted = false;

	// (B3: the S2 placeholder fields are gone - Range is FShotSimConfig::Range, consumed in Begin (pre-roll steps); the
	//  dead ProgressFraction / ProgressPhase / StartWall are deleted: progress stays the client's (the baker's
	//  BroadcastProgress, its own StartWall). S5: the spawn-gate / stall-guard state - SpawnWaitFrames, WallStart - is per
	//  run, in FShotSimTrack; RunIndex / NumRuns are live above. bDeterminism, CompareRoots and DeterminismResult stay the
	//  client's: the CVar, the comparison and the result fields are what the client records.)
};

// =====================================================================================================================
// Subsystem lifecycle
// =====================================================================================================================

void UTheatreShotSimSession::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("shot-sim session: initialized"));
}

void UTheatreShotSimSession::Deinitialize()
{
	if (Run.IsValid())
	{
		// The baker's Deinitialize does the same with the same reason when it goes first; when THIS subsystem goes
		// first, the client still gets its phase-aware cancel (abort / verify-only stop / committed = ignored).
		const TSharedPtr<FShotSimRun> Keep = Run; // the client's cancel usually ends the run (End drops Run)
		Keep->Client->OnCancel(TEXT("editor subsystem shutting down"));
		if (Run.IsValid())
		{
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("shot-sim session: %s still running at shutdown - releasing its clock, hooks and undo barrier."), *Run->TakeKey);
			End();
		}
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("shot-sim session: deinitialized"));
	Super::Deinitialize();
}

// =====================================================================================================================
// Begin / stop / end
// =====================================================================================================================

bool UTheatreShotSimSession::Begin(const FShotSimConfig& Config, TSharedRef<IShotSimClient> Client, UWorld* World, AUsdStageActor* StageActor, FString& OutError)
{
	if (Run.IsValid())
	{
		OutError = FString::Printf(TEXT("a shot-sim session for %s is already running."), *Run->TakeKey);
		return false;
	}
	// CR2 N3: a generic API refuses bad config up front (each of these failed loudly only further on before).
	if (!(Config.Dt > 0.0) || !World)
	{
		OutError = FString::Printf(TEXT("the shot-sim client passed an invalid config (dt %.6f, world %s)."),
			Config.Dt, World ? TEXT("set") : TEXT("null"));
		return false;
	}
	FString RangeError;
	if (!Config.Range.Validate(RangeError))
	{
		OutError = FString::Printf(TEXT("the shot-sim client passed an invalid range: %s"), *RangeError);
		return false;
	}
	// (S6: no "missing hook" refusals - IShotSimClient's required hooks are pure virtual, so a client cannot lack one.)
	if (Config.NumRuns < 1 || Config.NumRuns > FShotSimRecording::MaxTracks)
	{
		OutError = FString::Printf(TEXT("the shot-sim client asked for %d runs (1 or 2: the bake, plus the determinism re-run)."), Config.NumRuns);
		return false;
	}
	const TSharedPtr<FShotSimRun> NewRun = MakeShared<FShotSimRun>();
	if (!NewRun->Clock.Engage(Config.Dt))
	{
		OutError = TEXT("could not take FApp's fixed step (another owner engaged it).");
		return false;
	}
	NewRun->Dt = Config.Dt;
	NewRun->TakeKey = Config.TakeKey;
	NewRun->World = World;
	NewRun->StageActor = StageActor;
	NewRun->Client = Client;
	NewRun->PreRollSteps = Config.Range.ResolveSteps(Config.Dt).PreRollSteps; // B3: legacy = the exact pre-B3 expression
	NewRun->Phase = EShotSimPhase::AwaitSpawn;
	NewRun->RunIndex = 0;
	NewRun->NumRuns = Config.NumRuns;
	NewRun->Recording = MakeShared<FShotSimRecording>();
	NewRun->Recording->Dt = Config.Dt;
	for (FShotSimTrack& NewTrack : NewRun->Recording->Tracks)
	{
		// The baker armed both runs' counters at StartBake exactly so: the double Dt narrowed to float (doc 76 section 4.2 item 9).
		NewTrack.OffDt = TheatreGenAnimBakeCommon::FOffDtCounter(static_cast<float>(Config.Dt));
	}
	Run = NewRun;

	// Registration order is the baker's pre-lift order (doc 76 piece 2): post-tick, core ticker, cancel events,
	// undo barrier. Within a frame the world tick (post-actor hook) runs before the core ticker - that relative
	// order is the clock model (TheatreGenAnimBakeCommon.h, IsCurrentFrameOnFixedStep).
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  shot-sim session: begin %s (clock engaged at %.6fs)."), *Run->TakeKey, Run->Dt);
	// S4: the SESSION's skeleton now, registered at the same moment (and so at the same place among the other
	// listeners) as the baker's own post-tick was.
	Run->PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &UTheatreShotSimSession::OnWorldPostActorTick);
	// S5: the SESSION's core ticker, registered at the same moment (so at the same place in the ticker list) as the
	// client's was: the spawn gate is "the first core-ticker callback already on the fixed step" (doc 76 section 4.2
	// item 2) - which callback that is must not move. The client's TickAfterSimulation runs inside it once the simulation is over.
	Run->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreShotSimSession::OnCoreTick));
	BindCancelEvents();
	// No Ctrl+Z past this point while the whole editor is on fake time: an undo would move the transaction
	// buffer mid-bake (a GenAnim restore cannot run then, which used to desync that take's undo history, and
	// any other undo would change the world under the recording). Redo of GenAnim steps is skipped via
	// FTheatreGenAnimSnapshotChange::HasExpired while locked.
	if (GEditor && GEditor->Trans)
	{
		GEditor->Trans->SetUndoBarrier();
		Run->bUndoBarrierSet = true;
	}
	return true;
}

bool UTheatreShotSimSession::IsRunning() const
{
	return Run.IsValid();
}

bool UTheatreShotSimSession::IsSimulating() const
{
	return Run.IsValid() && Run->Phase == EShotSimPhase::Simulating;
}

int32 UTheatreShotSimSession::GetActiveRunIndex() const
{
	return Run.IsValid() ? Run->RunIndex : INDEX_NONE;
}

TSharedPtr<FShotSimRecording> UTheatreShotSimSession::GetRecording() const
{
	return Run.IsValid() ? Run->Recording : TSharedPtr<FShotSimRecording>();
}

bool UTheatreShotSimSession::GetPrevUseFixedTimeStep() const
{
	return Run.IsValid() && Run->Clock.GetPrevUseFixedTimeStep();
}

double UTheatreShotSimSession::GetPrevFixedDeltaTime() const
{
	return Run.IsValid() ? Run->Clock.GetPrevFixedDeltaTime() : 0.0;
}

void UTheatreShotSimSession::StopSimulation()
{
	if (!Run.IsValid())
	{
		return;
	}
	// The baker's StopSimulation order (doc 76 piece 13 / 21): unhook the world tick, destroy every proxy, restore the
	// clock - so the clock is given back BEFORE the client's file work, and no proxy ever ticks on real time.
	const TSharedPtr<FShotSimRun> Keep = Run;
	UnhookWorldTick();
	for (int32 TrackIndex = 0; TrackIndex < FShotSimRecording::MaxTracks; ++TrackIndex)
	{
		DestroyProxy(*Keep, TrackIndex);
	}
	RestoreClock();
}

void UTheatreShotSimSession::DestroyProxy(FShotSimRun& InRun, int32 TrackIndex)
{
	// Moved verbatim from the baker's DestroySimProxy (B2 S5). The client's own bindings go first: it unbinds its
	// OnRequestFinished BEFORE the destroy, because aborting the move on destruction fires it.
	FShotSimTrack& T = InRun.Recording->Tracks[TrackIndex];
	ATheatreCharacterProxy* Actor = T.Proxy.Get();
	InRun.Client->ReleaseProxy(TrackIndex, Actor);
	if (Actor)
	{
		if (UTheatreNavDriverComponent* Driver = Actor->GetNavDriver())
		{
			Driver->SetForcedGaitIndex(-1); // OD2: restore classify-from-cruise before the proxy goes away
		}
		if (UWorld* World = InRun.World.Get())
		{
			World->DestroyActor(Actor);
		}
	}
	T.Proxy.Reset();
}

void UTheatreShotSimSession::UnhookWorldTick()
{
	if (!Run.IsValid())
	{
		return;
	}
	FWorldDelegates::OnWorldPostActorTick.Remove(Run->PostTickHandle);
	Run->PostTickHandle.Reset();
}

void UTheatreShotSimSession::RestoreClock()
{
	if (Run.IsValid() && Run->Clock.IsEngaged())
	{
		Run->Clock.Restore();
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  fixed time step restored to %d, %.6fs."), Run->Clock.GetPrevUseFixedTimeStep() ? 1 : 0, Run->Clock.GetPrevFixedDeltaTime());
	}
}

void UTheatreShotSimSession::End()
{
	if (!Run.IsValid())
	{
		return;
	}
	const TSharedPtr<FShotSimRun> R = Run;
	StopSimulation(); // no-ops when the client's StopSimulation already ran (the normal path); else proxies go too
	UnbindCancelEvents();
	if (R->bUndoBarrierSet && GEditor && GEditor->Trans)
	{
		GEditor->Trans->RemoveUndoBarrier();
		R->bUndoBarrierSet = false;
	}
	FTSTicker::GetCoreTicker().RemoveTicker(R->TickerHandle); // safe from inside the ticker's own callback: FTSTicker defers removal
	Run.Reset();
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  shot-sim session: end %s."), *R->TakeKey);
}

// =====================================================================================================================
// S4: the world post-tick skeleton
// =====================================================================================================================

// Moved out of UTheatreGenAnimBaker::OnWorldPostActorTick with its order intact (the 0.001 cm root gate depends on it,
// doc 76 section 4.2). Pre-S4 sequence, statement for statement:
//   early-outs (no run / other world / abort pending / not stepping) -> bDone -> [client] phase + proxy parts ->
//   LastTickWall -> strict off-dt (pre-roll included; an off-dt tick is counted, aborts, and does NOT advance the
//   counter) -> Tick = WorldTicks++, Step = Tick - (PreRollSteps - 1), Step < 0 returns -> [client] step-0 capture
//   gate + root state -> Root / SpeedCmS / Gait / Leg -> every k-th step of a capturing track: alignment assert, then
//   [client] pose capture -> [client] step body (t = 0 move request, actions, legs, approach, settle, cap, progress).
// The only thing added is the hand-off between the pieces. Aborts are deferred (the slot), exactly as before.
void UTheatreShotSimSession::OnWorldPostActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
{
	// S5: "not Simulating" stands in for the pre-S5 TickGate phase check (the baker's Phase != Simulating). It only ever
	// returns where the old path also did nothing: before run 0's spawn ActiveTrack is INDEX_NONE; between run 0's Done
	// and run 1's spawn Tracks[0] is Done; after an abandoned re-run the old TickGate refused on Phase == Finalize.
	if (!Run.IsValid() || World != Run->World.Get() || !Run->PendingAbort.IsEmpty() || Run->ActiveTrack == INDEX_NONE
		|| Run->Phase != EShotSimPhase::Simulating)
	{
		return;
	}
	// Held for the call: a client hook can broadcast progress, and a handler that cancels would End this run (End
	// drops Run). CR2: after every client hook the skeleton stops if that happened (Run != Keep) - nothing more is
	// recorded into, or asked of the client for, a run that has already ended.
	const TSharedPtr<FShotSimRun> Keep = Run;
	const TSharedPtr<FShotSimRecording> Recording = Keep->Recording;
	FShotSimTrack& T = Recording->Tracks[Keep->ActiveTrack];
	if (T.bDone)
	{
		return;
	}
	FString AbortReason;
	if (!Keep->Client->TickGate(Keep->ActiveTrack, AbortReason))
	{
		if (!AbortReason.IsEmpty())
		{
			Keep->PendingAbort = AbortReason;
		}
		return;
	}
	if (Run != Keep)
	{
		return;
	}
	T.LastTickWall = FPlatformTime::Seconds();

	// STRICT OFF-DT: pre-roll included. The simulation already advanced with this delta - count it and abort.
	if (!T.OffDt.Account(DeltaSeconds))
	{
		Keep->PendingAbort = FString::Printf(TEXT("off-dt world tick %d (run %d): delta %.6fs != fixed %.6fs - not a fixed-step bake."),
			T.WorldTicks, Keep->ActiveTrack, DeltaSeconds, Recording->Dt);
		return;
	}

	const int32 Tick = T.WorldTicks++;
	const int32 Step = Tick - (Keep->PreRollSteps - 1); // record step; < 0 = pre-roll, held in place, not recorded
	if (Step < 0)
	{
		// Route bakes: the client may keep pre-roll samples of its own (IShotSimClient::PreRollStep). The default is `return true`
		// with no side effect, so for a client that does not override it (GenAnim) this tick is the pre-hook `return`.
		if (!Keep->Client->PreRollStep(Keep->ActiveTrack, Step, AbortReason))
		{
			Keep->PendingAbort = AbortReason.IsEmpty() ? FString(TEXT("the shot-sim client refused a pre-roll step.")) : AbortReason;
		}
		return;
	}

	// ---- RECORD (every step: the client's root state; every k-th on a capturing track: the client's pose sample).
	FShotSimRootSample Sample;
	if (!Keep->Client->Sample(Keep->ActiveTrack, Step, Sample, AbortReason))
	{
		Keep->PendingAbort = AbortReason;
		return;
	}
	if (Run != Keep)
	{
		return;
	}
	T.Root.Add(Sample.Root);
	T.SpeedCmS.Add(Sample.SpeedCmS);
	T.Gait.Add(Sample.Gait);
	T.Leg.Add(Sample.Leg);
	if (T.bCaptureSamples && Step % TheatreShotSim::GSubsteps == 0)
	{
		// Sample n <-> record step k*n, EXACTLY. Asserted, not assumed: a skipped or doubled capture would shift every
		// later frame of the cache in time with nothing else noticing.
		if (T.NumCapturedSamples != Step / TheatreShotSim::GSubsteps)
		{
			Keep->PendingAbort = FString::Printf(TEXT("step alignment broken: record step %d would be sample %d but %d samples exist."),
				Step, Step / TheatreShotSim::GSubsteps, T.NumCapturedSamples);
			return;
		}
		if (!Keep->Client->CaptureSample(Keep->ActiveTrack, Step, AbortReason))
		{
			Keep->PendingAbort = AbortReason.IsEmpty() ? FString(TEXT("the shot-sim client could not capture a pose sample.")) : AbortReason;
			return;
		}
		if (Run != Keep)
		{
			return;
		}
		++T.NumCapturedSamples;
	}

	// ---- the client's step body.
	switch (Keep->Client->Step(Keep->ActiveTrack, Step, DeltaSeconds, AbortReason))
	{
	case EShotSimStepResult::Done:
		T.bDone = true;
		return;
	case EShotSimStepResult::Abort:
		Keep->PendingAbort = AbortReason;
		return;
	case EShotSimStepResult::Continue:
	default:
		return;
	}
}

// =====================================================================================================================
// S5: the core tick's simulation phases (spawn gate, spawn, stall guard, run switch, AbandonRerun)
// =====================================================================================================================

bool UTheatreShotSimSession::OnCoreTick(float DeltaTime)
{
	if (!Run.IsValid())
	{
		return false;
	}
	// Held for the call: a client hook (Abort, a progress handler that cancels) can End this run, which drops Run.
	const TSharedPtr<FShotSimRun> Keep = Run;
	if (Keep->Phase != EShotSimPhase::Complete)
	{
		return TickSimulation(Keep);
	}
	// The client's post-simulation phases (GenAnim: Finalize -> AwaitResync -> Verifying). A client whose owner is gone
	// returns false and stops the ticker, as the unbound CoreTick delegate did in S5.
	return Keep->Client->TickAfterSimulation(DeltaTime);
}

// Moved out of UTheatreGenAnimBaker::OnCoreTick (its AwaitSpawn / Simulating block) with its order intact, statement for
// statement: pending abort (run > 0 = abandon, else abort) -> AwaitSpawn: world gone = abort; not on the fixed step =
// wait (GSpawnGateMaxFrames, then abandon / abort); else spawn -> Simulating: stall guard (abandon / abort); not Done =
// keep waiting; Done = the run-done line, proxy destroyed, run 1 next (AwaitSpawn: the clock is still engaged, so the
// next frame is on the fixed step) or the simulation is complete. Every text is the baker's.
bool UTheatreShotSimSession::TickSimulation(const TSharedPtr<FShotSimRun>& Keep)
{
	FShotSimRun& R = *Keep;
	const int32 RunIndex = R.RunIndex;
	FShotSimTrack& T = R.Recording->Tracks[RunIndex];
	const double Now = FPlatformTime::Seconds();

	if (!R.PendingAbort.IsEmpty())
	{
		// A COPY: Abort -> Finish -> End() frees the slot while the client's Finish still logs / broadcasts the error.
		const FString Pending = R.PendingAbort;
		if (RunIndex > 0)
		{
			return AbandonRerun(Keep, Pending);
		}
		return AbortRun(Keep, Pending);
	}

	if (R.Phase == EShotSimPhase::AwaitSpawn)
	{
		UWorld* World = R.World.Get();
		if (!World)
		{
			return AbortRun(Keep, TEXT("the editor world went away."));
		}
		if (!TheatreGenAnimBakeCommon::IsCurrentFrameOnFixedStep(R.Dt))
		{
			if (++T.SpawnWaitFrames > TheatreShotSim::GSpawnGateMaxFrames && RunIndex > 0)
			{
				return AbandonRerun(Keep, TEXT("the engine loop left the fixed step between runs"));
			}
			if (T.SpawnWaitFrames > TheatreShotSim::GSpawnGateMaxFrames)
			{
				return AbortRun(Keep, FString::Printf(TEXT("the engine loop never picked the fixed step up in %d frames (delta %.6fs, want %.6fs) - WITH_FIXED_TIME_STEP_SUPPORT off?"),
					TheatreShotSim::GSpawnGateMaxFrames, FApp::GetDeltaTime(), R.Dt));
			}
			return true;
		}
		return SpawnTrack(Keep, *World, Now);
	}

	// Simulating. CR2: Done is checked BEFORE the stall guard - a run the world tick already finished must not be aborted
	// (or a finished re-run abandoned) because a long pause (breakpoint, modal dialog) fell between that world tick and
	// this core tick. Only reorders a branch the normal path never takes (it never stalls).
	if (!T.bDone)
	{
		if (Now - T.LastTickWall > TheatreShotSim::GStallWallSeconds && RunIndex > 0)
		{
			return AbandonRerun(Keep, FString::Printf(TEXT("the editor world stopped ticking for %.0fs"), TheatreShotSim::GStallWallSeconds));
		}
		if (Now - T.LastTickWall > TheatreShotSim::GStallWallSeconds)
		{
			return AbortRun(Keep, FString::Printf(TEXT("the editor world has not ticked for %.0fs (minimised / throttled editor?) - run %d had %d record steps."),
				TheatreShotSim::GStallWallSeconds, RunIndex, T.Root.Num()));
		}
		return true;
	}

	// A run completed. CR2: each client hook below may end the run (a handler that cancels); stop if it did, so a stale
	// run never drives the client further (its hooks would land on whatever run the client has by then).
	R.Client->OnTrackDone(RunIndex, Now); // the client's "[run N] done: ..." line (it prints the client's settle step)
	if (Run != Keep)
	{
		return false;
	}
	DestroyProxy(R, RunIndex);
	if (Run != Keep)
	{
		return false;
	}
	if (RunIndex + 1 < R.NumRuns)
	{
		R.RunIndex = RunIndex + 1;
		R.Phase = EShotSimPhase::AwaitSpawn; // the clock is still engaged: the next frame is on the fixed step
		return true;
	}
	CompleteSimulation(Keep, FString());
	return true;
}

bool UTheatreShotSimSession::SpawnTrack(const TSharedPtr<FShotSimRun>& Keep, UWorld& World, double NowWall)
{
	FShotSimRun& R = *Keep;
	const int32 RunIndex = R.RunIndex;
	FShotSimTrack& T = R.Recording->Tracks[RunIndex];

	// The client's re-solve (run 1: "a second solve+sim" from the same snapshot) - BEFORE the seed, as it always was.
	FString PrepareError;
	if (!R.Client->PrepareRun(RunIndex, World, PrepareError))
	{
		if (RunIndex > 0)
		{
			return AbandonRerun(Keep, PrepareError);
		}
		return AbortRun(Keep, PrepareError);
	}

	// Seeded per spawn as every spike does (parity; the ABP's Chooser draws on worker-thread RNG this cannot reach - D14).
	// IMMEDIATELY before the spawn (doc 76 section 4.2 item 3): between here and the client's SpawnConfiguredProxy only
	// the script flag and the spawn parameters are set - nothing draws on the RNG.
	FMath::RandInit(0x7EA7);
	FMath::SRandInit(0x7EA7);
	// Same window the group drive / spikes open around the spawn only: the live ticks run with the flag as it was.
	// No early return between the raise and the restore.
	const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
	GAllowActorScriptExecutionInEditor = true;
	FShotSimSpawned Spawned;
	FString SpawnError;
	ATheatreCharacterProxy* Actor = R.Client->Spawn(RunIndex, World, Spawned, SpawnError);
	GAllowActorScriptExecutionInEditor = bPrevAllowScript;
	if (Run != Keep)
	{
		// Unreachable in practice: something inside the spawn ended the run (its teardown has already run), so this
		// proxy would be left behind as a stray that blocks the next bake.
		if (Actor)
		{
			World.DestroyActor(Actor);
		}
		return false;
	}
	if (!Actor)
	{
		if (RunIndex > 0)
		{
			return AbandonRerun(Keep, FString::Printf(TEXT("proxy %s"), *SpawnError));
		}
		return AbortRun(Keep, FString::Printf(TEXT("proxy %s"), *SpawnError));
	}
	{
		// ISLAND TODO (doc 76 section 6.3): "exactly 1" is the N = 1 assumption.
		int32 LiveProxies = 0;
		for (TActorIterator<ATheatreCharacterProxy> It(&World); It; ++It)
		{
			LiveProxies += IsValid(*It) ? 1 : 0;
		}
		if (LiveProxies != 1)
		{
			T.Proxy = Actor; // so the teardown destroys it
			const FString Why = FString::Printf(TEXT("%d character proxies in the world after spawning run %d's (expected exactly 1) - something else spawned one mid-bake"),
				LiveProxies, RunIndex);
			if (RunIndex > 0)
			{
				return AbandonRerun(Keep, Why);
			}
			return AbortRun(Keep, Why);
		}
	}
	// Both BEFORE the first world tick (doc 76 section 4.2 item 5): the spawn is from the core ticker, after this frame's
	// world tick, so the proxy's first tick is the next frame's - already with these set.
	if (USkeletalMeshComponent* Skel = Actor->GetSimMesh())
	{
		Skel->SetForcedLOD(1); // LOD 0 for the whole run: at LOD > 0 bones outside the LOD's required set are not evaluated
	}
	if (Actor->HasDualRig())
	{
		// P3: the CAPTURED mesh too, per run (SetupDualRig sets it once at PostInitializeComponents; this makes the
		// capture independent of anything resetting it since). Dual only, so a single-mesh run makes no extra call.
		Actor->GetVisibleMesh()->SetForcedLOD(1);
	}
	// The client's gait (baker: leg 1's) from the first tick, so the ABP does not switch gait at t = 0.
	Actor->GetNavDriver()->SetForcedGaitIndex(Spawned.ForcedGaitIndex);
	T.Proxy = Actor;
	T.WallStart = NowWall;
	// The post-tick steps this track from the next world tick on (the pre-S5 BeginTrack, LastTickWall = now as before).
	T.bCaptureSamples = Spawned.bCaptureSamples;
	T.LastTickWall = NowWall;
	R.ActiveTrack = RunIndex;
	R.Phase = EShotSimPhase::Simulating;
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] proxy %s spawned after %d frame(s) waiting for the fixed step; pre-roll %d steps (%.3fs) held in place."),
		RunIndex, *Actor->GetName(), T.SpawnWaitFrames, R.PreRollSteps, R.PreRollSteps * R.Dt);
	R.Client->OnTrackStarted(RunIndex);
	return true;
}

bool UTheatreShotSimSession::AbortRun(const TSharedPtr<FShotSimRun>& Keep, const FString& Why)
{
	Keep->Client->Abort(Why); // the client's Abort: StopSimulation -> its Finish -> End (drops Run)
	if (Run == Keep)
	{
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("shot-sim session: the client did not end %s after an abort (%s) - releasing its clock, hooks and proxies."), *Keep->TakeKey, *Why);
		End();
	}
	return false;
}

bool UTheatreShotSimSession::AbandonRerun(const TSharedPtr<FShotSimRun>& Keep, const FString& Why)
{
	// The determinism re-run is a DIAGNOSTIC (D12): anything going wrong in it becomes a warning on a bake whose own run
	// already passed every strict check - never an abort of that bake. The client records the result (OnSimulationComplete).
	const FString Result = FString::Printf(TEXT("re-run ABANDONED: %s"), *Why);
	UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *Result);
	// CR2: the abandoned run's PARTIAL track stays in the recording, so the CSV's b_ columns carry it (truncated, no marker
	// in the file). Say so here, with the row count, rather than change the CSV format (its md5 is the B2 gate).
	UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  re-run %d abandoned after %d record steps - the CSV's b_ columns hold that PARTIAL trajectory (rows past it are empty)."),
		Keep->RunIndex, Keep->Recording->Tracks[Keep->RunIndex].Root.Num());
	DestroyProxy(*Keep, Keep->RunIndex);
	if (Run != Keep)
	{
		return false;
	}
	Keep->PendingAbort.Reset();
	CompleteSimulation(Keep, Result);
	return true;
}

void UTheatreShotSimSession::CompleteSimulation(const TSharedPtr<FShotSimRun>& Keep, const FString& RerunAbandoned)
{
	// B3 (CR2 finding 5): the session gives the editor its clock back itself, so no client can forget. Every caller has
	// destroyed the last proxy by now (TickSimulation: DestroyProxy of the final run; AbandonRerun: DestroyProxy of the
	// re-run), so this is StopSimulation's remaining two steps in its own order (unhook, then restore). Before B3 the
	// client's finalize did it, one core tick later ("fixed time step restored" was logged from there, first thing in
	// Finalize); nothing is logged or recorded in between, so the line keeps its place relative to every other line.
	// RestoreClock acts only while the clock is engaged: the line still appears exactly once per run.
	UnhookWorldTick();
	RestoreClock();
	Keep->Phase = EShotSimPhase::Complete;
	Keep->Client->OnSimulationComplete(RerunAbandoned);
}

FString FShotSimRecording::WriteRootCsv() const
{
	// Per-step trajectory CSV (Saved/, never the project tree): where a measured-vs-predicted gap came from. Moved
	// verbatim from the baker's Finalize (B2 S4): same header, same format strings, same row order - the B2 gate is
	// this file's md5.
	const FShotSimTrack& A = Tracks[0];
	const FShotSimTrack& B = Tracks[1];
	FString Csv = TEXT("step,t,feet_x,feet_y,feet_z,speed_cms,gait,leg,b_feet_x,b_feet_y,b_feet_z\n");
	for (int32 Step = 0; Step < A.Root.Num(); ++Step)
	{
		Csv += FString::Printf(TEXT("%d,%.5f,%.4f,%.4f,%.4f,%.4f,%d,%d"), Step, Step * Dt, A.Root[Step].X, A.Root[Step].Y, A.Root[Step].Z,
			A.SpeedCmS[Step], static_cast<int32>(A.Gait[Step]), A.Leg[Step]);
		Csv += B.Root.IsValidIndex(Step) ? FString::Printf(TEXT(",%.4f,%.4f,%.4f\n"), B.Root[Step].X, B.Root[Step].Y, B.Root[Step].Z) : FString(TEXT(",,,\n"));
	}
	const FString CsvPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("bake"),
		FString::Printf(TEXT("bake-%s.csv"), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
	FFileHelper::SaveStringToFile(Csv, *CsvPath);
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  per-step trajectory csv -> %s"), *CsvPath);
	return CsvPath;
}

// =====================================================================================================================
// Commit flag / deferred abort
// =====================================================================================================================

void UTheatreShotSimSession::MarkCommitted()
{
	if (Run.IsValid())
	{
		Run->bCommitted = true;
	}
}

bool UTheatreShotSimSession::IsCommitted() const
{
	return Run.IsValid() && Run->bCommitted;
}

bool UTheatreShotSimSession::RefuseCancelIfCommitted(const TCHAR* Why) const
{
	if (!IsCommitted())
	{
		return false;
	}
	UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s during the write sequence - ignored; cache / record / activation run to completion (doc 53 section 4.4(iii))."), Why);
	return true;
}

void UTheatreShotSimSession::SetPendingAbort(const FString& Why)
{
	if (Run.IsValid())
	{
		Run->PendingAbort = Why;
	}
}

bool UTheatreShotSimSession::HasPendingAbort() const
{
	return Run.IsValid() && !Run->PendingAbort.IsEmpty();
}

FString UTheatreShotSimSession::GetPendingAbort() const
{
	return Run.IsValid() ? Run->PendingAbort : FString();
}

void UTheatreShotSimSession::ClearPendingAbort()
{
	if (Run.IsValid())
	{
		Run->PendingAbort.Reset();
	}
}

// =====================================================================================================================
// Cancel events - bound in Begin, unbound in End. Every source forwards to the client's OnCancel with its reason.
// =====================================================================================================================

void UTheatreShotSimSession::BindCancelEvents()
{
	if (!Run.IsValid())
	{
		return;
	}
	TWeakObjectPtr<UTheatreShotSimSession> WeakThis(this);
	Run->MapChangeHandle = FEditorDelegates::MapChange.AddLambda([WeakThis](uint32)
	{
		if (UTheatreShotSimSession* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("map changed")); }
	});
	Run->PreBeginPieHandle = FEditorDelegates::PreBeginPIE.AddLambda([WeakThis](const bool)
	{
		if (UTheatreShotSimSession* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("PIE starting")); }
	});
	Run->WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddLambda([WeakThis](UWorld* World, bool, bool)
	{
		UTheatreShotSimSession* Self = WeakThis.Get();
		if (Self && Self->Run.IsValid() && World == Self->Run->World.Get()) { Self->OnCancelEvent(TEXT("editor world cleaned up")); }
	});
	Run->PreExitHandle = FCoreDelegates::OnEnginePreExit.AddLambda([WeakThis]()
	{
		if (UTheatreShotSimSession* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("engine exiting")); }
	});
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Run->ShotLoadedHandle = Timeline->OnShotLoaded.AddLambda([WeakThis](UTheatreShots*)
		{
			if (UTheatreShotSimSession* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("a shot was loaded")); }
		});
		// Backstop only: the timeline refuses to leave a shot while a bake runs (CanLeaveCurrentShot), so this
		// fires only for a path that bypasses that guard. Scene mode keeps no root reload, so OnStageChanged
		// would never catch the exit on its own.
		Run->ShotUnloadedHandle = Timeline->OnShotUnloaded.AddLambda([WeakThis](UTheatreShots*)
		{
			if (UTheatreShotSimSession* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("the shot was exited")); }
		});
	}
	if (AUsdStageActor* StageActor = Run->StageActor.Get())
	{
		Run->StageChangedHandle = StageActor->OnStageChanged.AddLambda([WeakThis]()
		{
			if (UTheatreShotSimSession* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("the USD stage changed")); }
		});
		Run->StageActorDestroyedHandle = StageActor->OnActorDestroyed.AddLambda([WeakThis]()
		{
			if (UTheatreShotSimSession* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("the stage actor was destroyed")); }
		});
	}
}

void UTheatreShotSimSession::UnbindCancelEvents()
{
	if (!Run.IsValid())
	{
		return;
	}
	FEditorDelegates::MapChange.Remove(Run->MapChangeHandle);
	FEditorDelegates::PreBeginPIE.Remove(Run->PreBeginPieHandle);
	FWorldDelegates::OnWorldCleanup.Remove(Run->WorldCleanupHandle);
	FCoreDelegates::OnEnginePreExit.Remove(Run->PreExitHandle);
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->OnShotLoaded.Remove(Run->ShotLoadedHandle);
		Timeline->OnShotUnloaded.Remove(Run->ShotUnloadedHandle);
	}
	if (AUsdStageActor* StageActor = Run->StageActor.Get())
	{
		StageActor->OnStageChanged.Remove(Run->StageChangedHandle);
		StageActor->OnActorDestroyed.Remove(Run->StageActorDestroyedHandle);
	}
}

void UTheatreShotSimSession::OnCancelEvent(const TCHAR* Why)
{
	if (!Run.IsValid())
	{
		return;
	}
	// Held for the call: the client's cancel normally ends the run (End drops Run), which would otherwise destroy
	// the very client object that is executing.
	const TSharedPtr<FShotSimRun> Keep = Run;
	Keep->Client->OnCancel(Why);
}
