// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// UTheatreShotSimSession - B2 slices S3 + S4 (doc 76 section 7): the lifecycle plumbing (S3) and the world post-tick
// skeleton (S4) lifted out of TheatreGenAnimBaker.cpp. See the header for what moved and what deliberately did not.
// Every log line below that existed in the baker keeps its exact text and LogTheatreGenAnimBake (declared in
// TheatreShotSimCommon.h) - the lead greps them.
//
// FShotSimRun's S3/S4 fields are live; the "S5 placeholder" group is still the S2 fields-only skeleton (nothing
// reads or writes it). Its "Baker.cpp:N" citations are TheatreGenAnimBaker.cpp as of 2026-10-08 (post-S2).
// =====================================================================================

#include "Blocking/TheatreShotSimSession.h"

#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "USDStageActor.h"

struct FShotSimRun
{
	// =========================== S3: live =================================================================
	FString TakeKey;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<AUsdStageActor> StageActor;
	TFunction<void (const TCHAR*)> OnCancel;

	// ---- S4: the post-tick skeleton's inputs and output. The hooks are the client's (FShotSimClient); the recording
	//      is shared with the client (GetRecording) so it outlives this run.
	int32 PreRollSteps = 0;
	TFunction<bool (FString&)> TickGate;
	TFunction<bool (int32, FShotSimRootSample&, FString&)> Sample;
	TFunction<bool (int32, FString&)> CaptureSample;
	TFunction<EShotSimStepResult (int32, float, FString&)> Step;
	TSharedPtr<FShotSimRecording> Recording;
	/** The track the post-tick steps (BeginTrack); INDEX_NONE = none yet (the client is still waiting to spawn). */
	int32 ActiveTrack = INDEX_NONE;

	// ---- clock. Engaged in Begin; restored by RestoreClock (the client's StopSimulation, on every exit path and
	//      BEFORE any file work) or, as a backstop, by End. The FFixedStepClock destructor is the last resort.
	TheatreGenAnimBakeCommon::FFixedStepClock Clock;
	double Dt = 0.0;

	// ---- registrations: the session's own post-tick (S4) removed in UnhookWorldTick, the client's ticker removed in End.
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

	// =========================== S5 placeholders (S2 skeleton, unused) =======================================
	// ---- range parameters (doc 76 section 6.1). Baker today: PreRollSteps / SettleSteps / HardCapSeconds derived
	//      at Baker.cpp:904-907 from GPreRollSeconds / GSettle* / R->PredictedSeconds.
	FShotSimRange Range;

	// ---- spawn gate / stall guard. Baker: per-run FSimRun - SpawnWaitFrames (spawn gate), WallStart (logs). The
	//      S4 counters (WorldTicks, OffDt, LastTickWall, the capture count) live in FShotSimRecording's tracks.
	int32 SpawnWaitFrames = 0;
	double WallStart = 0.0;

	// ---- progress. Baker: BroadcastProgress :492 (snapshot in the header's LastProgressFraction / Phase), sim
	//      fraction :1557-1567; StartWall (:330, set :693).
	float ProgressFraction = -1.0f;
	FText ProgressPhase;
	double StartWall = 0.0;

	// ---- determinism re-run orchestration. Baker: bDeterminism (:286, read :689), RunIndex / NumRuns
	//      (:323-324, :690), run switch :1971-1976, CompareRoots :1738 (called :1988-1994), DeterminismResult :337.
	bool bDeterminism = false;
	int32 RunIndex = 0;
	int32 NumRuns = 1;
	FString DeterminismResult = TEXT("not run");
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
		if (Keep->OnCancel)
		{
			Keep->OnCancel(TEXT("editor subsystem shutting down"));
		}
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

bool UTheatreShotSimSession::Begin(FShotSimClient InClient, UWorld* World, AUsdStageActor* StageActor, FString& OutError)
{
	if (Run.IsValid())
	{
		OutError = FString::Printf(TEXT("a shot-sim session for %s is already running."), *Run->TakeKey);
		return false;
	}
	if (!InClient.TickGate || !InClient.Sample || !InClient.Step)
	{
		OutError = TEXT("the shot-sim client supplied no per-step hooks (TickGate / Sample / Step).");
		return false;
	}
	const TSharedPtr<FShotSimRun> NewRun = MakeShared<FShotSimRun>();
	if (!NewRun->Clock.Engage(InClient.Dt))
	{
		OutError = TEXT("could not take FApp's fixed step (another owner engaged it).");
		return false;
	}
	NewRun->Dt = InClient.Dt;
	NewRun->TakeKey = InClient.TakeKey;
	NewRun->World = World;
	NewRun->StageActor = StageActor;
	NewRun->OnCancel = MoveTemp(InClient.OnCancel);
	NewRun->PreRollSteps = InClient.PreRollSteps;
	NewRun->TickGate = MoveTemp(InClient.TickGate);
	NewRun->Sample = MoveTemp(InClient.Sample);
	NewRun->CaptureSample = MoveTemp(InClient.CaptureSample);
	NewRun->Step = MoveTemp(InClient.Step);
	NewRun->Recording = MakeShared<FShotSimRecording>();
	NewRun->Recording->Dt = InClient.Dt;
	for (FShotSimTrack& NewTrack : NewRun->Recording->Tracks)
	{
		// The baker armed both runs' counters at StartBake exactly so: the double Dt narrowed to float (doc 76 section 4.2 item 9).
		NewTrack.OffDt = TheatreGenAnimBakeCommon::FOffDtCounter(static_cast<float>(InClient.Dt));
	}
	Run = NewRun;

	// Registration order is the baker's pre-lift order (doc 76 piece 2): post-tick, core ticker, cancel events,
	// undo barrier. Within a frame the world tick (post-actor hook) runs before the core ticker - that relative
	// order is the clock model (TheatreGenAnimBakeCommon.h, IsCurrentFrameOnFixedStep).
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  shot-sim session: begin %s (clock engaged at %.6fs)."), *Run->TakeKey, Run->Dt);
	// S4: the SESSION's skeleton now, registered at the same moment (and so at the same place among the other
	// listeners) as the baker's own post-tick was.
	Run->PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &UTheatreShotSimSession::OnWorldPostActorTick);
	Run->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(InClient.CoreTick);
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

TSharedPtr<FShotSimRecording> UTheatreShotSimSession::GetRecording() const
{
	return Run.IsValid() ? Run->Recording : TSharedPtr<FShotSimRecording>();
}

void UTheatreShotSimSession::BeginTrack(int32 TrackIndex, bool bCaptureSamples, double NowWall)
{
	if (!Run.IsValid() || !Run->Recording.IsValid() || TrackIndex < 0 || TrackIndex >= static_cast<int32>(UE_ARRAY_COUNT(Run->Recording->Tracks)))
	{
		return;
	}
	FShotSimTrack& Begun = Run->Recording->Tracks[TrackIndex];
	Begun.bCaptureSamples = bCaptureSamples;
	Begun.LastTickWall = NowWall;
	Run->ActiveTrack = TrackIndex;
}

bool UTheatreShotSimSession::GetPrevUseFixedTimeStep() const
{
	return Run.IsValid() && Run->Clock.GetPrevUseFixedTimeStep();
}

double UTheatreShotSimSession::GetPrevFixedDeltaTime() const
{
	return Run.IsValid() ? Run->Clock.GetPrevFixedDeltaTime() : 0.0;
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
	UnhookWorldTick(); // no-ops when the client's StopSimulation already ran (the normal path)
	RestoreClock();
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
	if (!Run.IsValid() || World != Run->World.Get() || !Run->PendingAbort.IsEmpty() || Run->ActiveTrack == INDEX_NONE)
	{
		return;
	}
	// Held for the call: a client hook can broadcast progress, and a handler that cancels would End this run (End
	// drops Run) while the skeleton still writes the track. The writes then land in the kept, already-ended run.
	const TSharedPtr<FShotSimRun> Keep = Run;
	const TSharedPtr<FShotSimRecording> Recording = Keep->Recording;
	FShotSimTrack& T = Recording->Tracks[Keep->ActiveTrack];
	if (T.bDone)
	{
		return;
	}
	FString AbortReason;
	if (!Keep->TickGate(AbortReason))
	{
		if (!AbortReason.IsEmpty())
		{
			Keep->PendingAbort = AbortReason;
		}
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
		return;
	}

	// ---- RECORD (every step: the client's root state; every k-th on a capturing track: the client's pose sample).
	FShotSimRootSample Sample;
	if (!Keep->Sample(Step, Sample, AbortReason))
	{
		Keep->PendingAbort = AbortReason;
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
		if (!Keep->CaptureSample || !Keep->CaptureSample(Step, AbortReason))
		{
			Keep->PendingAbort = AbortReason.IsEmpty() ? FString(TEXT("the shot-sim client could not capture a pose sample.")) : AbortReason;
			return;
		}
		++T.NumCapturedSamples;
	}

	// ---- the client's step body.
	switch (Keep->Step(Step, DeltaSeconds, AbortReason))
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
	// the very TFunction that is executing.
	const TSharedPtr<FShotSimRun> Keep = Run;
	if (Keep->OnCancel)
	{
		Keep->OnCancel(Why);
	}
}
