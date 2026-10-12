// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// UTheatreGenAnimBaker - the production GenAnimTake bake (doc 53 section 12, Phase E). See the header for the
// pipeline; this file's non-obvious rules, each of which exists because the silent alternative was measured or
// argued to ship wrong output:
//
//   CLOCK. dt = 1 / (fps x 3): 72 Hz at 24 fps (D16(11)), so every 3rd step lands exactly on a stage frame (D7).
//   The FApp switch is process-global; one FFixedStepClock owns it and is restored on every exit path. Since B2 S3
//   that clock - with the hook / ticker registrations, cancel bindings, undo barrier, commit flag and deferred-abort
//   slot - lives in UTheatreShotSimSession; everything that simulates, writes or activates is still in this file.
//   Since B2 S4 the session also owns the world post-tick SKELETON (off-dt, tick / step counter, pre-roll skip, the
//   root / speed / gait / leg arrays, the sample-alignment assert, the root CSV); the character work of each step is
//   the four Sim* hooks below, which the session calls back in the pre-S4 order. Since B2 S5 the session also owns the
//   simulation phases of the core tick - the spawn gate, the RNG seed, the script window, the live-proxy check, the
//   forced LOD / gait, the stall guard, proxy teardown and the run 0 -> run 1 / AbandonRerun orchestration; the
//   re-solve, the spawn parameters and every result field are the run hooks wired in StartBake. Still here, by
//   design until Route C2 (doc 76 section 6.2): finalize / cache write / record / activate / verify.
//
//   SPAWN ON THE FIXED STEP. The proxy is spawned from the core ticker only once IsCurrentFrameOnFixedStep holds
//   (the 72 Hz gate's first attempt diverged 7.5 / 2.5cm because a proxy's first tick ran on 1/60). Every world
//   tick after that - pre-roll included - is checked, and ANY off-dt tick aborts the bake: the simulation already
//   advanced with that delta, so it can be counted but never discarded.
//
//   TIME ORIGIN. The proxy stands in place for 0.5 s of pre-roll (no move request) so the ABP settles to idle; the
//   state after the last pre-roll tick is t = 0 = shot start. Record step r is the r-th world tick after that;
//   stage sample n is record step 3n EXACTLY (asserted on every capture), authored at shotStart + n.
//
//   DRIVING. One polyline (the solver's DrivenPoints, PASS corners rounded, STOP marks sharp), one move request at
//   t = 0. Per leg the driver gets the solver's cruise AND its gait (forced, OD2 - GetGaitIndex classifies from the
//   cruise, so a D20 out-of-band leg would otherwise be driven with another gait's ramps). Holds/turns and the
//   approach ramps mirror TheatreNavGroup's PumpAuthoredActions line for line, with two deliberate differences:
//     (a) START's relative turn is measured from the slot's placed yaw (D16(3)), not the first leg;
//     (b) D16(5): the standing turn happens INSIDE the hold. The driver runs hold THEN turn sequentially, so the
//         hold handed to it is max(0, hold - turnDuration), turnDuration computed exactly as the driver computes it
//         (and cross-checked against GetStandingTurnDurationSeconds after the call).
//   No arrive-together pacing, ever (D11(b)): nothing here reads another character.
//
//   ORDER OF WRITES (doc 53 section 4.4(iii) / D19). Cache path reserved + cache written -> record_gen_anim_bake
//   (writes + saves the genanim file) -> D8 activation (writes + saves lay). Never reordered; a failed activation
//   after a good record is "baked but not activated", never rolled back. Nothing is written before the simulation
//   has succeeded, so a cancelled / aborted / off-dt / timed-out bake leaves no file behind.
// =====================================================================================

#include "Blocking/TheatreGenAnimBaker.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimInstance.h"
#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreGenAnimCacheWriter.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Blocking/TheatreShotSimSession.h"
#include "Blocking/TheatreNavAction.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Components/TheatrePathFollowingComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Navigation/PathFollowingComponent.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreAgentActivity.h"
#include "TheatreGenAnimSettings.h"
#include "TheatreGround.h"
#include "TheatreStageSettings.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK && WITH_EDITOR
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/types.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/attributeSpec.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/primSpec.h"
#include "USDIncludesEnd.h"
#endif // USE_USD_SDK && WITH_EDITOR

// LogTheatreGenAnimBake: declared in TheatreShotSimCommon.h, defined once in TheatreShotSimCommon.cpp (B2 S1).

static TAutoConsoleVariable<int32> CVarGenAnimBakeVerifyRootDeterminism(
	TEXT("Theatre.GenAnim.Bake.VerifyRootDeterminism"), 0,
	TEXT("1 = after every bake, solve and simulate the take a SECOND time with a fresh proxy and compare the ROOT ")
	TEXT("trajectory only (pass <= 0.001cm, doc 51 D12/D14; bones are not compared - Chooser randomness is accepted). ")
	TEXT("Doubles the bake time. A fail is a bake WARNING, not an abort: divergence is a defect to investigate."),
	ECVF_Default);

// P0b test hook. The name carries "Diag", so ComputeSolverFingerprint skips it (leaf-token filter). It is added ONLY to
// the feet Z measured inside CheckStopMarkHeights; it never reaches the sim, the cache, the CSV or R.Warnings.
static TAutoConsoleVariable<float> CVarGenAnimBakeStopHeightDiagOffsetCm(
	TEXT("Theatre.GenAnim.Bake.StopHeightDiagOffsetCm"), 0.0f,
	TEXT("Test hook for the stop-mark height check (P0b): cm added to the measured feet Z in the check ONLY, to fake a ")
	TEXT("mis-grounded mark. Default 0. Inert: never feeds the simulation, the cache, the CSV or the solver fingerprint."),
	ECVF_Default);

namespace TheatreGenAnimBakerPrivate
{
	using namespace TheatreGenAnimBakeCommon;
	using namespace TheatreShotSim; // constants + Say live in TheatreShotSimCommon.h (B2 S1)

	/**
	 * TEMPORARY GUARD (unreal-engineer decision, remove when the lead clears it): sq01 is sacrosanct for the whole
	 * GenAnimTake build (RUN-STATE Phase 3/4 rules). A production feature refusing one sequence is odd, and this is
	 * a two-way door - but an accidental bake there writes into the one place nothing may touch.
	 */
	static bool TouchesSq01(const FString& PathOrPrim)
	{
		TArray<FString> Parts;
		PathOrPrim.Replace(TEXT("\\"), TEXT("/")).ParseIntoArray(Parts, TEXT("/"), /*InCullEmpty=*/true);
		for (const FString& Part : Parts)
		{
			if (Part.Equals(TEXT("sq01"), ESearchCase::IgnoreCase) || Part.StartsWith(TEXT("sq01_"), ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	static UWorld* EditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	/** Exactly one stage actor with an open stage, or null (OutError says why). */
	static AUsdStageActor* FindStageActor(UWorld* World, FString& OutError)
	{
		AUsdStageActor* Found = nullptr;
		int32 Count = 0;
		for (TActorIterator<AUsdStageActor> It(World); It; ++It)
		{
			if (static_cast<const AUsdStageActor*>(*It)->GetUsdStage())
			{
				Found = *It;
				++Count;
			}
		}
		if (Count != 1)
		{
			OutError = FString::Printf(TEXT("expected exactly one AUsdStageActor with an open stage, found %d."), Count);
			return nullptr;
		}
		return Found;
	}

	/** Solver leg (1-based, the leg INTO mark i) owning pathed index K - TheatreGenAnimSolver's own rule (K <= mark index -> that leg). */
	static int32 LegForPathedIndex(const TArray<int32>& MarkWaypointIndex, int32 K)
	{
		for (int32 I = 1; I < MarkWaypointIndex.Num(); ++I)
		{
			if (K <= MarkWaypointIndex[I])
			{
				return I;
			}
		}
		return FMath::Max(1, MarkWaypointIndex.Num() - 1);
	}

	/**
	 * The solver's Warnings array also carries TheatreNavCornerRounding's per-corner LOG ("corner 3: 90deg rounded r=...",
	 * "corner 2: STOP mark - kept sharp (D13)"). Those are information, not warnings: logged, not stored in
	 * bake:warnings, where the card would show every rounded corner as a problem (unreal-engineer decision).
	 * Everything else - infeasible legs, D20 out-of-band, unroundable corners, fixed-point non-convergence - is stored.
	 */
	static bool IsCornerInfoLine(const FString& Line)
	{
		return Line.StartsWith(TEXT("corner "))
			&& (Line.Contains(TEXT(" rounded r=")) || Line.Contains(TEXT("kept sharp (D13)")));
	}

	static const TCHAR* GaitName(int32 Gait)
	{
		static const TCHAR* Names[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
		return Names[FMath::Clamp(Gait, 0, 2)];
	}

	/**
	 * The standing-turn duration the DRIVER will compute for this action (UTheatreNavDriverComponent::
	 * BeginStandingAction, RelativeDelta branch): relative to the given travel direction, wrapped, below 1 degree
	 * discarded. Mirrored so the hold can be shortened BEFORE the call (D16(5)); cross-checked after it.
	 */
	static float PredictDriverTurnSeconds(const UTheatreNavDriverComponent& Driver, float CurrentYawDeg,
		const FTheatreNavAction& Action, const FVector& TravelDirection)
	{
		if (Action.Facing != ETheatreNavFacing::RelativeDelta)
		{
			return 0.0f; // KeepTravelDirection = no turn; UseMarkArrow is unused in v1 (doc 53 section 10.3)
		}
		const FVector Direction = TravelDirection.GetSafeNormal2D();
		const float BaseYawDeg = Direction.IsNearlyZero() ? CurrentYawDeg : static_cast<float>(Direction.ToOrientationRotator().Yaw);
		const float TotalDeg = FMath::FindDeltaAngleDegrees(CurrentYawDeg, BaseYawDeg + Action.TurnDeltaDeg);
		if (FMath::Abs(TotalDeg) < 1.0f)
		{
			return 0.0f;
		}
		return FMath::Abs(TotalDeg) / FMath::Max(1.0f, Driver.StandingTurnRateDegS);
	}

	struct FBakeMark
	{
		FString Name;
		FString Kind;               // START / PASS / STOP / GOAL, as get_gen_anim_take reports it
		FVector Location = FVector::ZeroVector;
		double HoldSeconds = 0.0;
		double TravelSeconds = -1.0; // < 0 = blank
		FString Gait;
		double TurnDeg = 0.0;
	};

	/** One simulated run of the take: run 0 is the bake, run 1 the optional root-determinism re-run. */
	struct FSimRun
	{
		bool bCaptureFrames = false;
		TheatreGenAnimSolveWorld::FWorldSolveOutput Solve;
		/** Per mark: its (unique) driven-point index for START / STOP / GOAL; INDEX_NONE for PASS (rounded into an arc). */
		TArray<int32> MarkDrivenIndex;
		/** Per driven point: the mark it is (START / STOP / GOAL), else INDEX_NONE. */
		TArray<int32> DrivenMark;

		// (B2 S4: OffDt, WorldTicks, LastTickWall, the per-step Root / SpeedCmS / Gait / Leg arrays and bDone moved to the
		//  session's FShotSimTrack - FTheatreGenAnimBakeRun::Recording->Tracks[run index], see SimTrack() below.
		//  B2 S5: so did the proxy (Actor -> FShotSimTrack::Proxy), SpawnWaitFrames and WallStart.)

		/** Per CAPTURED sample n (record step k*n; run 0 only): the pose for the cache. */
		TArray<TheatreGenAnim::FSourceFrame> Frames;

		bool bMoveRequested = false;
		int32 LastLeg = INDEX_NONE;
		int32 NextActionIndex = 1;              // START (index 0) is handled at t = 0
		int32 ActiveActionMark = INDEX_NONE;
		bool bPathFinished = false;
		int32 PathFinishedStep = INDEX_NONE;
		bool bGoalDone = false;
		int32 StillSteps = 0;
		int32 SettleStartStep = INDEX_NONE;
		int32 EndStep = INDEX_NONE;
		TArray<int32> MarkFireStep;             // STOP: the pump fired its action; GOAL: the follower finished; START: 0
		TArray<int32> MarkLeaveStep;            // the standing action completed (INDEX_NONE = no action)
		TArray<bool> MarkStalled;

		FDelegateHandle PathFinishedHandle;
		TWeakObjectPtr<const USkeletalMesh> RecordedMesh;
		FString AnimClass;
	};

	enum class EBakePhase : uint8
	{
		/** B2 S6: the session's simulation phases are running (its AwaitSpawn / Simulating - no longer mirrored here; ask
		 *  UTheatreShotSimSession::IsSimulating). Set at StartBake; left in OnSimulationComplete. */
		Simulating,
		Finalize,
		AwaitResync,
		Verifying,
	};
}

using namespace TheatreGenAnimBakerPrivate;

struct FTheatreGenAnimBakeRun
{
	// ---- request / context
	FString TakePath;
	FTheatreGenAnimBakeOptions Options;
	bool bDeterminism = false;
	TWeakObjectPtr<UTheatreShots> Shot;
	FString StagePath;
	FString ShotId;

	// ---- snapshot (querylib.get_gen_anim_take) - NEVER re-read during the bake (no TOCTOU, doc 53 section 8.1)
	FString InputHash;
	FString SnapshotState;
	int32 ShotStartFrame = 0;
	double Fps = 0.0;
	TArray<FBakeMark> Marks;
	FString CharacterPath;
	FVector CharacterLocation = FVector::ZeroVector;
	double CharacterYawDeg = 0.0;

	// ---- stage
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<AUsdStageActor> StageActor;
	TheatreGenAnim::FBindingInfo Binding;
	TheatreGenAnim::FCalibration Cal;
	/** P3: the class has a VisibleManny template - the calibration source is the VISIBLE asset; step 0 cross-checks the instance. */
	bool bCaptureDual = false;
	float StartActorYawDeg = 0.0f;
	FVector StartFeet = FVector::ZeroVector;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> GroundIgnored;
	TArray<TheatreGenAnimSolver::FMarkInput> SolverMarks;
	double TurnRateDegS = 120.0;

	// ---- lifecycle (B2 S3): the clock, the post-tick / core-ticker registrations, the cancel bindings, the undo
	//      barrier, the commit flag and the deferred-abort slot live in this session's run. Weak: shutdown order
	//      between the two subsystems is not guaranteed, and the session releases itself if it goes first.
	TWeakObjectPtr<UTheatreShotSimSession> Session;
	/** B2 S4: the session's recording (the post-tick skeleton's tracks), held for the life of THIS run - Finalize reads it
	 *  after StopSimulation, and it must survive the session's own release at shutdown. Set right after Session->Begin. */
	TSharedPtr<FShotSimRecording> Recording;

	// ---- timing
	double Dt = 0.0;
	int32 PreRollSteps = 0;
	int32 SettleSteps = 0;
	double PredictedSeconds = 0.0;
	double HardCapSeconds = 0.0;
	FString Fingerprint;

	// ---- state machine
	EBakePhase Phase = EBakePhase::Simulating;
	// (B2 S6: RunIndex removed - the session passes the run it steps to every hook; OnPathFinished carries it as payload.)
	int32 NumRuns = 1;
	TheatreGenAnimBakerPrivate::FSimRun Sims[2];
	// (PendingAbort, bCommitted and the post-tick / ticker handles moved to the session in B2 S3.)
	double StartWall = 0.0;

	// ---- results
	TArray<FString> Warnings;
	FString CachePath;
	bool bActivated = false;
	FString RecordState;
	FString DeterminismResult = TEXT("not run");
	FString VerifyResult = TEXT("not requested");
	double ResyncWaitStart = 0.0;
	int32 NumFrames = 0;
	// (The cancel-event bindings and the undo-barrier flag moved to the session in B2 S3.)
};

namespace TheatreGenAnimBakerPrivate
{
	// B2 S3: the commit flag and the deferred-abort slot are the session's. The session outlives every post-tick /
	// ticker / cancel callback of a run (End unhooks them all), so a null session below only happens after it
	// released itself at shutdown - then there is nothing left to abort into, and nothing is committed.
	static bool IsCommitted(const FTheatreGenAnimBakeRun& R)
	{
		const UTheatreShotSimSession* Session = R.Session.Get();
		return Session && Session->IsCommitted();
	}

	static void SetPendingAbort(const FTheatreGenAnimBakeRun& R, const FString& Why)
	{
		if (UTheatreShotSimSession* Session = R.Session.Get())
		{
			Session->SetPendingAbort(Why);
		}
	}

	// (HasPendingAbort: gone in B2 S5 - the deferred abort is consumed by the session's core tick now.)

	/** B2 S4: run RunIndex's skeleton state (Sims[i] <-> Tracks[i]). Valid from the moment StartBake returns true. */
	static FShotSimTrack& SimTrack(FTheatreGenAnimBakeRun& R, int32 RunIndex)
	{
		check(R.Recording.IsValid());
		return R.Recording->Tracks[RunIndex];
	}

	static const FShotSimTrack& SimTrack(const FTheatreGenAnimBakeRun& R, int32 RunIndex)
	{
		check(R.Recording.IsValid());
		return R.Recording->Tracks[RunIndex];
	}
}

// Solver fingerprint: TheatreGenAnim::ComputeSolverFingerprint is defined in TheatreShotSimCommon.cpp (B2 S1, moved verbatim).

// =====================================================================================================================
// Console surface
// =====================================================================================================================

static UTheatreGenAnimBaker* GetBaker()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
}

static void BakeCommand(const TArray<FString>& Args)
{
	if (Args.Num() < 1)
	{
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("Usage: Theatre.GenAnim.Bake <take_prim_path> [verify]   (take path: /world/{scope}/takes/{slot}/genAnim_<8hex>)"));
		return;
	}
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (!Baker)
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("Theatre.GenAnim.Bake: no UTheatreGenAnimBaker editor subsystem."));
		return;
	}
	FTheatreGenAnimBakeOptions Options;
	Options.bVerifyAfterActivate = Args.IsValidIndex(1) && Args[1].Equals(TEXT("verify"), ESearchCase::IgnoreCase);
	if (Args.IsValidIndex(1) && !Options.bVerifyAfterActivate)
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("Theatre.GenAnim.Bake: second argument must be 'verify' or absent, got '%s'."), *Args[1]);
		return;
	}
	FString Error;
	if (!Baker->StartBake(Args[0], Options, Error))
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("=== GenAnim.Bake REFUSED: %s ==="), *Error);
	}
}

static void BakeCancelCommand(const TArray<FString>& /*Args*/)
{
	if (UTheatreGenAnimBaker* Baker = GetBaker())
	{
		Baker->CancelBake();
	}
}

static FAutoConsoleCommand GGenAnimBakeCmd(
	TEXT("Theatre.GenAnim.Bake"),
	TEXT("Bake a TheatreGenAnimTake (doc 53 section 12): solve, fixed-step 72 Hz record, write the cache, record the bake, ")
	TEXT("activate it. WRITES the take's cache + genanim file + the shot lay. Usage: Theatre.GenAnim.Bake <take_prim_path> [verify]"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&BakeCommand));

static FAutoConsoleCommand GGenAnimBakeCancelCmd(
	TEXT("Theatre.GenAnim.Bake.Cancel"),
	TEXT("Cancel the running Theatre.GenAnim.Bake. Before the cache write nothing is written; during the post-bake verify only the verify stops."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&BakeCancelCommand));

// =====================================================================================================================
// Subsystem lifecycle
// =====================================================================================================================

void UTheatreGenAnimBaker::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// B2 S2/S3 (doc 76 section 7): the shot-sim session must exist before the baker - since S3 it owns every bake's
	// clock, hooks, cancel bindings and undo barrier. (Deinitialize order is NOT guaranteed by this; see the session.)
	Collection.InitializeDependency<UTheatreShotSimSession>();
}

void UTheatreGenAnimBaker::Deinitialize()
{
	if (Run.IsValid())
	{
		OnCancelEvent(TEXT("editor subsystem shutting down"));
	}
	Super::Deinitialize();
}

bool UTheatreGenAnimBaker::IsBaking() const
{
	return Run.IsValid();
}

FString UTheatreGenAnimBaker::GetActiveTakePath() const
{
	return Run.IsValid() ? Run->TakePath : FString();
}

// =====================================================================================================================
// Phase F card / timeline-bar progress accessors (doc 55 section 3.4). Cheap snapshot reads, safe every paint/tick.
// =====================================================================================================================

float UTheatreGenAnimBaker::GetActiveFraction() const
{
	return Run.IsValid() ? LastProgressFraction : -1.0f;
}

FText UTheatreGenAnimBaker::GetActivePhase() const
{
	return Run.IsValid() ? LastProgressPhase : FText::GetEmpty();
}

double UTheatreGenAnimBaker::GetActiveElapsedWallSeconds() const
{
	return Run.IsValid() ? (FPlatformTime::Seconds() - Run->StartWall) : 0.0;
}

double UTheatreGenAnimBaker::GetActiveSimSeconds() const
{
	// The doc's "Step * Dt" parenthetical: there is no field literally named Step. WorldTicks is run 0's world-tick
	// counter since spawn (pre-roll included) and is the direct analogue - since B2 S4 it is the session's
	// (FShotSimTrack::WorldTicks, "World ticks since this track's spawn"). Null recording = Begin has not returned yet.
	return (Run.IsValid() && Run->Recording.IsValid()) ? (static_cast<double>(Run->Recording->Tracks[0].WorldTicks) * Run->Dt) : 0.0;
}

double UTheatreGenAnimBaker::GetActivePredictedSeconds() const
{
	// R->PredictedSeconds defaults to 0.0 and is only set once the solve completes (below), which already
	// satisfies "0 before that point" with no extra guard needed.
	return Run.IsValid() ? Run->PredictedSeconds : 0.0;
}

bool UTheatreGenAnimBaker::GetActiveDrivenPolyline(TArray<FVector>& OutPoints) const
{
	if (!Run.IsValid())
	{
		return false;
	}
	const TArray<FVector>& Driven = Run->Sims[0].Solve.Solved.DrivenPoints;
	if (Driven.Num() == 0)
	{
		return false;
	}
	OutPoints = Driven;
	return true;
}

void UTheatreGenAnimBaker::BroadcastProgress(const FString& TakePath, float Fraction, const FText& Phase)
{
	LastProgressFraction = Fraction;
	LastProgressPhase = Phase;
	OnBakeProgress.Broadcast(TakePath, Fraction, Phase);
}

// =====================================================================================================================
// StartBake: snapshot, validate, solve, engage the clock. Nothing is written here.
// =====================================================================================================================

namespace TheatreGenAnimBakerPrivate
{
	static bool ReadMarks(const TSharedPtr<FJsonObject>& Take, TArray<FBakeMark>& Out, FString& OutError)
	{
		const TArray<TSharedPtr<FJsonValue>>* MarkValues = nullptr;
		if (!Take->TryGetArrayField(TEXT("marks"), MarkValues) || !MarkValues)
		{
			OutError = TEXT("get_gen_anim_take returned no 'marks' array.");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *MarkValues)
		{
			const TSharedPtr<FJsonObject>* MarkObject = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(MarkObject) || !MarkObject)
			{
				OutError = TEXT("a mark is not an object.");
				return false;
			}
			const TSharedPtr<FJsonObject>& M = *MarkObject;
			FBakeMark Mark;
			const TArray<TSharedPtr<FJsonValue>>* Location = nullptr;
			if (!M->TryGetStringField(TEXT("name"), Mark.Name) || !M->TryGetStringField(TEXT("kind"), Mark.Kind)
				|| !M->TryGetArrayField(TEXT("location"), Location) || !Location || Location->Num() != 3
				|| !M->TryGetNumberField(TEXT("hold_seconds"), Mark.HoldSeconds)
				|| !M->TryGetStringField(TEXT("gait"), Mark.Gait)
				|| !M->TryGetNumberField(TEXT("turn_degrees"), Mark.TurnDeg))
			{
				OutError = FString::Printf(TEXT("mark %d is missing name/kind/location[3]/hold_seconds/gait/turn_degrees."), Out.Num());
				return false;
			}
			Mark.Location = FVector((*Location)[0]->AsNumber(), (*Location)[1]->AsNumber(), (*Location)[2]->AsNumber());
			const TSharedPtr<FJsonValue> Travel = M->TryGetField(TEXT("travel_seconds"));
			Mark.TravelSeconds = (!Travel.IsValid() || Travel->IsNull()) ? -1.0 : Travel->AsNumber();
			Out.Add(MoveTemp(Mark));
		}
		return true;
	}

	static const TCHAR* SolverKindName(TheatreGenAnimSolver::EMarkKind Kind)
	{
		switch (Kind)
		{
		case TheatreGenAnimSolver::EMarkKind::Start: return TEXT("START");
		case TheatreGenAnimSolver::EMarkKind::Pass:  return TEXT("PASS");
		case TheatreGenAnimSolver::EMarkKind::Stop:  return TEXT("STOP");
		case TheatreGenAnimSolver::EMarkKind::Goal:  return TEXT("GOAL");
		}
		return TEXT("?");
	}

	/** Maps every START / STOP / GOAL mark to its one driven point and checks every non-no-op action sits on one. */
	static bool IndexDrivenMarks(FSimRun& S, FString& OutError)
	{
		const TheatreGenAnimSolver::FSolveResult& Solved = S.Solve.Solved;
		const int32 NumDriven = Solved.DrivenPoints.Num();
		const int32 NumMarks = S.Solve.MarkWaypointIndex.Num();
		if (NumDriven < 2 || Solved.DrivenActions.Num() != NumDriven || Solved.DrivenSourceIndex.Num() != NumDriven
			|| Solved.DrivenLegSpeedCmS.Num() != NumDriven || Solved.DrivenLegGaitIndex.Num() != NumDriven
			|| Solved.Marks.Num() != NumMarks)
		{
			OutError = FString::Printf(TEXT("solver output is misaligned: %d driven points, %d actions, %d sources, %d leg speeds, %d leg gaits, %d marks vs %d mark waypoints."),
				NumDriven, Solved.DrivenActions.Num(), Solved.DrivenSourceIndex.Num(), Solved.DrivenLegSpeedCmS.Num(),
				Solved.DrivenLegGaitIndex.Num(), Solved.Marks.Num(), NumMarks);
			return false;
		}
		S.MarkDrivenIndex.Init(INDEX_NONE, NumMarks);
		S.DrivenMark.Init(INDEX_NONE, NumDriven);
		for (int32 I = 0; I < NumMarks; ++I)
		{
			if (Solved.Marks[I].Kind == TheatreGenAnimSolver::EMarkKind::Pass)
			{
				continue;
			}
			int32 Hits = 0;
			for (int32 D = 0; D < NumDriven; ++D)
			{
				if (Solved.DrivenSourceIndex[D] == S.Solve.MarkWaypointIndex[I])
				{
					S.MarkDrivenIndex[I] = D;
					S.DrivenMark[D] = I;
					++Hits;
				}
			}
			if (Hits != 1)
			{
				OutError = FString::Printf(TEXT("mark %d (%s) maps to %d driven points - a START/STOP/GOAL must stay one sharp vertex."),
					I, SolverKindName(Solved.Marks[I].Kind), Hits);
				return false;
			}
		}
		if (S.MarkDrivenIndex[0] != 0 || S.MarkDrivenIndex.Last() != NumDriven - 1)
		{
			OutError = TEXT("START must be driven point 0 and GOAL the last driven point.");
			return false;
		}
		for (int32 D = 0; D < NumDriven; ++D)
		{
			if (!Solved.DrivenActions[D].IsNoOp() && S.DrivenMark[D] == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("driven point %d carries an authored action but is no START/STOP/GOAL mark - actions are misaligned."), D);
				return false;
			}
		}
		return true;
	}

	// ---- B2 S5: the session's run hooks (IShotSimClient since S6), called from its core tick. The bodies are the pre-S5
	// OnCoreTick's take-specific statements, verbatim; the gate / seed / script window / checks around them are the
	// session's now (TheatreShotSimSession.cpp, SpawnTrack / TickSimulation).

	/** PrepareRun: run RunIndex begins (spawn frame, before the seed). Run 1 re-SOLVES - "a second solve+sim" from the same snapshot. */
	static bool PrepareSimRun(FTheatreGenAnimBakeRun& R, UWorld& World, int32 RunIndex, FString& OutError)
	{
		FSimRun& S = R.Sims[RunIndex];
		if (RunIndex > 0)
		{
			TheatreGenAnimSolveWorld::SolveOnWorldNavmesh(&World, R.SolverMarks, R.StartActorYawDeg, R.TurnRateDegS,
				TheatreGenAnimSolveWorld::ComputeSearchBox(R.SolverMarks), S.Solve);
			FString IndexError;
			if (!S.Solve.bOk || !IndexDrivenMarks(S, IndexError))
			{
				OutError = FString::Printf(TEXT("the re-solve failed (%s %s%s)"), *S.Solve.FailedStage, *S.Solve.Message, *IndexError);
				return false;
			}
		}
		const int32 NumMarks = R.Marks.Num();
		S.MarkFireStep.Init(INDEX_NONE, NumMarks);
		S.MarkLeaveStep.Init(INDEX_NONE, NumMarks);
		S.MarkStalled.Init(false, NumMarks);
		return true;
	}

	/** Spawn: the spawn parameters (doc 76 section 4.2 item 4) and the proxy. Runs right after the session's seed, inside its script window. */
	static ATheatreCharacterProxy* SpawnSimProxy(FTheatreGenAnimBakeRun& R, UWorld& World, int32 RunIndex, FShotSimSpawned& OutSpawned, FString& OutError)
	{
		const FSimRun& S = R.Sims[RunIndex];
		FProxySpawnParams Spawn;
		Spawn.StartFeet = R.StartFeet;
		Spawn.Rotation = FRotator(0.0, R.StartActorYawDeg, 0.0);
		Spawn.SpeedCmS = S.Solve.Solved.DrivenLegSpeedCmS[1];
		Spawn.GroundIgnored = R.GroundIgnored;
		// The gait of leg 1 from the first tick (the session forces it before that tick), so the ABP does not switch gait at t = 0.
		OutSpawned.ForcedGaitIndex = S.Solve.Solved.DrivenLegGaitIndex[1];
		OutSpawned.bCaptureSamples = S.bCaptureFrames;
		return SpawnConfiguredProxy(&World, Spawn, OutError);
	}

	/** ReleaseProxy: first step of the session's teardown of track RunIndex (Proxy may be null). */
	static void ReleaseSimProxy(FTheatreGenAnimBakeRun& R, int32 RunIndex, ATheatreCharacterProxy* Proxy)
	{
		FSimRun& S = R.Sims[RunIndex];
		if (Proxy)
		{
			if (UTheatrePathFollowingComponent* PathFollow = Proxy->GetComponentByClass<UTheatrePathFollowingComponent>())
			{
				// Unbound BEFORE the destroy: aborting the move on destruction fires OnRequestFinished.
				PathFollow->OnRequestFinished.Remove(S.PathFinishedHandle);
			}
		}
		S.PathFinishedHandle.Reset();
	}

	/** OnTrackDone: the run-done line (the settle step is this driver's), logged before the session destroys the proxy. */
	static void LogSimRunDone(const FTheatreGenAnimBakeRun& R, int32 RunIndex, double NowWall)
	{
		const FSimRun& S = R.Sims[RunIndex];
		const FShotSimTrack& T = SimTrack(R, RunIndex);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] done: %d record steps (%.3fs), settle from t=%.3fs, off-dt %d (delta min %.6f max %.6f), %.1fs wall."),
			RunIndex, T.Root.Num(), (T.Root.Num() - 1) * R.Dt, S.SettleStartStep * R.Dt, T.OffDt.Count, T.OffDt.MinDelta, T.OffDt.MaxDelta, NowWall - T.WallStart);
	}
}

// =====================================================================================================================
// B2 S6: the baker's IShotSimClient. Each method is the body of the S5 StartBake lambda it replaces, verbatim (same
// "baker gone / no run" guards, same returns). Holds the baker WEAKLY: the session keeps this object for its run's life
// and the two subsystems' shutdown order is not guaranteed. Global scope (not the private namespace) so it matches the
// header's `friend class FGenAnimBakeSimClient;`; file-local by use.
// =====================================================================================================================

class FGenAnimBakeSimClient final : public IShotSimClient
{
public:
	explicit FGenAnimBakeSimClient(UTheatreGenAnimBaker* InBaker) : WeakBaker(InBaker) {}

	virtual void OnCancel(const TCHAR* Why) override
	{
		if (UTheatreGenAnimBaker* Self = WeakBaker.Get()) { Self->OnCancelEvent(Why); }
	}

	// B2 S4: the per-step hooks the session's post-tick skeleton calls (a dead baker = skip, like an unbound delegate).
	virtual bool TickGate(int32 RunIndex, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		return Self && Self->SimTickGate(RunIndex, OutAbortReason);
	}

	virtual bool Sample(int32 RunIndex, int32 RecordStep, FShotSimRootSample& OutSample, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		return Self && Self->SimSample(RunIndex, RecordStep, OutSample, OutAbortReason);
	}

	virtual bool CaptureSample(int32 RunIndex, int32 RecordStep, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		return Self && Self->SimCaptureSample(RunIndex, RecordStep, OutAbortReason);
	}

	virtual EShotSimStepResult Step(int32 RunIndex, int32 RecordStep, float DeltaSeconds, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		if (!Self)
		{
			return EShotSimStepResult::Continue;
		}
		bool bDone = false;
		if (!Self->SimStep(RunIndex, RecordStep, DeltaSeconds, bDone, OutAbortReason))
		{
			return EShotSimStepResult::Abort;
		}
		return bDone ? EShotSimStepResult::Done : EShotSimStepResult::Continue;
	}

	// B2 S5: the run hooks the session's core tick calls (spawn gate, seed, script window, live-proxy check, LOD / gait,
	// stall guard, teardown and the run 0 -> run 1 switch are the session's; what is spawned, the re-solve and every
	// result field stay here).
	virtual bool PrepareRun(int32 RunIndex, UWorld& World, FString& OutError) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		return Self && Self->Run.IsValid() && PrepareSimRun(*Self->Run, World, RunIndex, OutError);
	}

	virtual ATheatreCharacterProxy* Spawn(int32 RunIndex, UWorld& World, FShotSimSpawned& OutSpawned, FString& OutError) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		if (!Self || !Self->Run.IsValid())
		{
			OutError = TEXT("spawn failed (the baker went away).");
			return nullptr;
		}
		return SpawnSimProxy(*Self->Run, World, RunIndex, OutSpawned, OutError);
	}

	virtual void OnTrackStarted(int32 /*RunIndex*/) override
	{
		// (S6: the Phase = Simulating mirror write is gone - the session's phase is the only one.)
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		if (Self && Self->Run.IsValid())
		{
			Self->BroadcastProgress(Self->Run->TakePath, 0.05f, NSLOCTEXT("TheatreGenAnimBaker", "PreRoll", "Pre-roll"));
		}
	}

	virtual void OnTrackDone(int32 RunIndex, double NowWall) override
	{
		// (S6: the Phase = AwaitSpawn mirror write is gone.)
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		if (Self && Self->Run.IsValid())
		{
			LogSimRunDone(*Self->Run, RunIndex, NowWall);
		}
	}

	virtual void ReleaseProxy(int32 RunIndex, ATheatreCharacterProxy* Proxy) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		if (Self && Self->Run.IsValid())
		{
			ReleaseSimProxy(*Self->Run, RunIndex, Proxy);
		}
	}

	virtual void Abort(const FString& Error) override
	{
		if (UTheatreGenAnimBaker* Self = WeakBaker.Get()) { Self->Abort(Error); }
	}

	virtual void OnSimulationComplete(const FString& RerunAbandoned) override
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		if (Self && Self->Run.IsValid())
		{
			if (!RerunAbandoned.IsEmpty())
			{
				// The diagnostic's verdict (already logged by the session): a bake warning and the END line's determinism field.
				Self->Run->DeterminismResult = RerunAbandoned;
				Self->Run->Warnings.Add(RerunAbandoned);
			}
			Self->Run->Phase = EBakePhase::Finalize;
		}
	}

	virtual bool TickAfterSimulation(float DeltaTime) override
	{
		// S5: FTickerDelegate::CreateUObject(Baker, &OnCoreTick) - unbound (false, ticker stops) once the baker is gone.
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		return Self ? Self->OnCoreTick(DeltaTime) : false;
	}

private:
	TWeakObjectPtr<UTheatreGenAnimBaker> WeakBaker;
};

bool UTheatreGenAnimBaker::StartBake(const FString& TakePrimPath, const FTheatreGenAnimBakeOptions& Options, FString& OutError)
{
#if !(USE_USD_SDK && WITH_EDITOR)
	OutError = TEXT("the GenAnim baker needs USE_USD_SDK && WITH_EDITOR.");
	return false;
#else
	if (Run.IsValid())
	{
		OutError = FString::Printf(TEXT("a bake of %s is already running (Theatre.GenAnim.Bake.Cancel stops it)."), *Run->TakePath);
		return false;
	}
	if (FFixedStepClock::IsAnyEngaged())
	{
		OutError = TEXT("FApp's fixed step is owned by another run (a RecordSpike / RecordPathSpike / ReadbackSpike.Record? Theatre.GenAnim.RecordSpike.Abort stops it).");
		return false;
	}
	// Agent <-> bake lock, half 1 (TheatreAgentActivity.h): an open agent turn may still be editing the stage the
	// bake is about to snapshot and simulate. Refuse, never queue - a bake that fires on its own when the turn ends
	// is worse than one the user re-presses. Half 2 (TheatreAgentBridge /exec refusing during the bake) closes the
	// other direction. Both checks run on the game thread. From here to the end of this function the bridge already
	// treats the bake as running (StartingScope), because Run - and so IsBaking() - is only set at the very end,
	// after the snapshot / solve / Python calls; a queued /exec drained by anything in there must not reach the stage.
	// A turn that OPENS in that window (only possible if something below pumps Slate) is not refused here; its tool
	// calls are refused by the bridge instead.
	{
		FString Who;
		if (TheatreAgentActivity::IsAgentTurnActive(&Who))
		{
			OutError = FString::Printf(TEXT("An agent turn is running (%s). Wait for it to finish or stop it, then bake."), *Who);
			return false;
		}
	}
	const TheatreAgentActivity::FScopedBakeStarting StartingScope(TakePrimPath);
	if (!GEditor || GEditor->PlayWorld)
	{
		OutError = TEXT("no editor, or a PIE session is running.");
		return false;
	}
	UWorld* World = EditorWorld();
	if (!World)
	{
		OutError = TEXT("no editor world.");
		return false;
	}
	if (TouchesSq01(TakePrimPath))
	{
		OutError = FString::Printf(TEXT("take %s is under sq01 - sq01 is sacrosanct."), *TakePrimPath);
		return false;
	}

	UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	if (!Shot)
	{
		OutError = TEXT("no current shot - enter the take's shot first.");
		return false;
	}
	if (Timeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
	{
		OutError = TEXT("the timeline is playing - stop it first (the bake owns the clock).");
		return false;
	}
	// A leftover proxy (group drive, spike, crash) is not in the ground-trace ignore list and has a collider: it
	// would silently contaminate the bake's traces and collisions.
	{
		TArray<FString> Stray;
		for (TActorIterator<ATheatreCharacterProxy> It(World); It; ++It)
		{
			if (IsValid(*It))
			{
				Stray.Add(It->GetName());
			}
		}
		if (Stray.Num() > 0)
		{
			OutError = FString::Printf(TEXT("%d leftover character prox%s in the editor world (%s) - delete them or restart the editor before baking."),
				Stray.Num(), Stray.Num() == 1 ? TEXT("y") : TEXT("ies"), *FString::Join(Stray, TEXT(", ")));
			return false;
		}
	}

	// Debug overrides that defeat the solver's model. Each would still bake, and the measured mark times would
	// honestly show the damage - but the authored timing would be silently not what the director asked for.
	for (const TCHAR* Override : { TEXT("Theatre.Nav.DriverSpeedCmS"), TEXT("Theatre.Nav.DriverAccelCmS2"), TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2") })
	{
		const float Value = ReadCVarFloat(Override, -1.0f);
		if (Value > 0.0f)
		{
			OutError = FString::Printf(TEXT("%s = %.1f overrides the solver's per-leg speed / measured ramps - set it to -1 for a bake."), Override, Value);
			return false;
		}
	}

	TSharedPtr<FTheatreGenAnimBakeRun> R = MakeShared<FTheatreGenAnimBakeRun>();
	R->TakePath = TakePrimPath;
	R->Options = Options;
	R->bDeterminism = CVarGenAnimBakeVerifyRootDeterminism.GetValueOnGameThread() != 0;
	R->NumRuns = R->bDeterminism ? 2 : 1;
	R->Shot = Shot;
	R->World = World;
	R->StartWall = FPlatformTime::Seconds();

	if (!TheatreGenAnim::GetDispatchContext(Shot, R->StagePath, R->ShotId, OutError))
	{
		OutError = FString::Printf(TEXT("GetDispatchContext: %s"), *OutError);
		return false;
	}
	if (TouchesSq01(R->StagePath))
	{
		OutError = FString::Printf(TEXT("stage %s is under sq01 - sq01 is sacrosanct."), *R->StagePath);
		return false;
	}

	// Doc 55 section 7.2: the same settings dump Theatre.GenAnim.Settings.Dump prints, so a bake's log
	// always shows whether every migrated CVar was at the settings' value or a session override when it
	// ran - the F-3/PF9 fingerprint-preservation argument is only as good as this being visibly true.
	UTheatreGenAnimSettings::Get().DumpToLog(FString::Printf(TEXT("bake start: %s"), *TakePrimPath));

	// ---- 1. SNAPSHOT. input_hash from THIS response is what record_gen_anim_bake gets (doc 53 section 8.1).
	{
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), R->StagePath);
		Kwargs->SetStringField(TEXT("shot"), R->ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePrimPath);
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		if (!TheatreGenAnim::CallPython(TEXT("querylib.get_gen_anim_take"), Kwargs, Result, PyError))
		{
			OutError = FString::Printf(TEXT("querylib.get_gen_anim_take refused (SHADOWED / ORPHANED takes raise): %s"), *PyError);
			return false;
		}
		const TSharedPtr<FJsonObject>* TakeObject = nullptr;
		if (!Result.IsValid() || !Result->TryGetObject(TakeObject) || !TakeObject)
		{
			OutError = TEXT("querylib.get_gen_anim_take did not return an object.");
			return false;
		}
		const TSharedPtr<FJsonObject>& Take = *TakeObject;
		double ShotStart = 0.0;
		bool bBakeable = false;
		const TSharedPtr<FJsonObject>* Character = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* CharLocation = nullptr;
		if (!Take->TryGetStringField(TEXT("input_hash"), R->InputHash) || !Take->TryGetStringField(TEXT("state"), R->SnapshotState)
			|| !Take->TryGetBoolField(TEXT("bakeable"), bBakeable) || !Take->TryGetNumberField(TEXT("shot_start_frame"), ShotStart)
			|| !Take->TryGetNumberField(TEXT("fps"), R->Fps) || !Take->TryGetObjectField(TEXT("character"), Character) || !Character
			|| !(*Character)->TryGetStringField(TEXT("prim_path"), R->CharacterPath)
			|| !(*Character)->TryGetArrayField(TEXT("location"), CharLocation) || !CharLocation || CharLocation->Num() != 3
			|| !(*Character)->TryGetNumberField(TEXT("yaw_degrees"), R->CharacterYawDeg))
		{
			OutError = TEXT("get_gen_anim_take's result is missing input_hash/state/bakeable/shot_start_frame/fps/character{prim_path,location,yaw_degrees}.");
			return false;
		}
		R->CharacterLocation = FVector((*CharLocation)[0]->AsNumber(), (*CharLocation)[1]->AsNumber(), (*CharLocation)[2]->AsNumber());
		static const TCHAR* Bakeable[] = { TEXT("NEVER_BAKED"), TEXT("MISSING_CACHE"), TEXT("STALE"), TEXT("FRESH") };
		bool bKnownState = false;
		for (const TCHAR* State : Bakeable)
		{
			bKnownState |= R->SnapshotState.Equals(State);
		}
		if (!bKnownState)
		{
			OutError = FString::Printf(TEXT("take state %s is not bakeable (SHADOWED / ORPHANED / UNREFERENCED are hard errors, doc 53 section 8.4)."), *R->SnapshotState);
			return false;
		}
		if (!ReadMarks(Take, R->Marks, OutError))
		{
			return false;
		}
		if (!bBakeable || R->Marks.Num() < 2)
		{
			OutError = FString::Printf(TEXT("the take has %d mark(s); a bake needs a START and at least one more."), R->Marks.Num());
			return false;
		}
		if (TouchesSq01(R->CharacterPath))
		{
			OutError = FString::Printf(TEXT("character %s is under sq01."), *R->CharacterPath);
			return false;
		}
		// Time origin: the shot root's startTimeCode (the snapshot reads it there) must agree with the shot's own
		// start frame - disagreement is an error, never a silent pick (doc 53 section 11.4).
		const int32 SnapshotStart = FMath::RoundToInt(ShotStart);
		if (!FMath::IsNearlyEqual(ShotStart, double(SnapshotStart), 1e-6) || SnapshotStart != Shot->ShotStartFrame.Value)
		{
			OutError = FString::Printf(TEXT("time origin disagreement: the shot root says startTimeCode %.4f, UTheatreShots::ShotStartFrame says %d (doc 53 section 11.4)."),
				ShotStart, Shot->ShotStartFrame.Value);
			return false;
		}
		R->ShotStartFrame = SnapshotStart;
		if (R->Fps <= 0.0 || !FMath::IsNearlyEqual(R->Fps, FMath::RoundToDouble(R->Fps), 1e-9))
		{
			OutError = FString::Printf(TEXT("stage timeCodesPerSecond %.6f is not a positive integer - samples cannot land on stage frames."), R->Fps);
			return false;
		}
	}

	// ---- STAGE: the stage actor must be showing the stage the snapshot came from.
	FString StageError;
	AUsdStageActor* StageActor = FindStageActor(World, StageError);
	if (!StageActor)
	{
		OutError = StageError;
		return false;
	}
	const UE::FUsdStage& Stage = static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage();
	const FString StageRoot = NormalizePath(Stage.GetRootLayer().GetRealPath());
	if (!FPaths::IsSamePath(StageRoot, NormalizePath(R->StagePath)))
	{
		OutError = FString::Printf(TEXT("the stage actor shows %s but the take's dispatch stage is %s."), *StageRoot, *R->StagePath);
		return false;
	}
	if (!FMath::IsNearlyEqual(Stage.GetTimeCodesPerSecond(), R->Fps, 1e-9))
	{
		OutError = FString::Printf(TEXT("the stage actor's stage runs %.4f tcps, the snapshot %.4f."), Stage.GetTimeCodesPerSecond(), R->Fps);
		return false;
	}
	R->StageActor = StageActor;

	TArray<FString> WriterLog;
	if (!TheatreGenAnim::ValidateBinding(Stage, R->CharacterPath, R->Binding, WriterLog))
	{
		OutError = FString::Printf(TEXT("ValidateBinding refused %s (see LogTheatreGenAnimCache)."), *R->CharacterPath);
		return false;
	}
	USkeletalMeshComponent* Target = Cast<USkeletalMeshComponent>(StageActor->GetGeneratedComponent(R->Binding.SkeletonPath));
	if (!Target || !Target->GetSkeletalMeshAsset())
	{
		OutError = FString::Printf(TEXT("the stage actor generated no USkeletalMeshComponent (with a mesh) for %s."), *R->Binding.SkeletonPath);
		return false;
	}

	// The proxy that will perform the take - the same class / mesh resolution the read-back spike proved.
	const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();
	UClass* ProxyClass = Settings.SimulationProxyClass.Get() ? Settings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
	const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
	// SIM on purpose (77b row 10): its relative rotation is the -90 rig yaw the start facing removes below. The visible
	// mesh's relative rotation is identity - reading it would put the start yaw 90 deg off with no error.
	const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSimMesh() : nullptr;
	const UTheatreNavDriverComponent* CdoDriver = Cdo ? Cdo->GetNavDriver() : nullptr;
	// P3 (77b rows 9/11): calibrate against the asset the CAPTURE mesh carries - the visible mesh on a dual class, resolved
	// from its SCS template (a Blueprint CDO does not own SCS components). Single class: the pre-P3 resolution, unchanged.
	const TheatreGenAnimBakeCommon::FCaptureSource CaptureSource = TheatreGenAnimBakeCommon::ResolveCaptureSource(ProxyClass);
	const USkeletalMesh* SourceMesh = CaptureSource.Mesh;
	R->bCaptureDual = CaptureSource.bDualRig;
	if (!SourceMesh || !CdoMesh || !CdoDriver)
	{
		OutError = FString::Printf(TEXT("cannot determine the proxy's capture mesh / sim mesh / driver (%s: %s; %s CDO)."),
			*CaptureSource.Origin, *GetPathNameSafe(SourceMesh), *ProxyClass->GetName());
		return false;
	}
	if (!CdoDriver->bUseMeasuredGaitProfile)
	{
		OutError = FString::Printf(TEXT("%s's nav driver has bUseMeasuredGaitProfile off - the solver's ramps are the measured profile's."), *ProxyClass->GetName());
		return false;
	}
	R->TurnRateDegS = CdoDriver->StandingTurnRateDegS;

	if (!TheatreGenAnim::Calibrate(*Target, *SourceMesh, Stage, R->Binding.SkeletonPath, R->Cal, WriterLog))
	{
		OutError = TEXT("Calibrate refused (see LogTheatreGenAnimCache).");
		return false;
	}

	// ---- START placement + facing (D16(3)). The facing is the one Calibrate MEASURED (proxy rest on the USD rest):
	// the proven OW4 path, and the only facing with no rotation pop at frame 0. The snapshot's rig-convention yaw is
	// cross-checked, not used. Actor = Rel^-1 * Mesh (UE order), as the read-back spike derives it.
	const FRotator ActorRotator = (FTransform(CdoMesh->GetRelativeRotation()).Inverse() * FTransform(R->Cal.StartMeshToWorld.GetRotation())).Rotator();
	R->StartActorYawDeg = static_cast<float>(ActorRotator.Yaw);
	R->StartFeet = R->Marks[0].Location;
	const double YawDisagreeDeg = FMath::Abs(FMath::FindDeltaAngleDegrees(R->StartActorYawDeg, static_cast<float>(R->CharacterYawDeg)));
	const double StartVsSlotCm = FVector::Dist2D(R->StartFeet, R->Cal.StartMeshToWorld.GetLocation());

	// ---- 2. SOLVE (doc 53 section 11).
	for (int32 I = 0; I < R->Marks.Num(); ++I)
	{
		const FBakeMark& M = R->Marks[I];
		TheatreGenAnimSolver::FMarkInput In;
		In.LocationUE = M.Location;
		In.HoldSeconds = M.HoldSeconds;
		In.TravelSeconds = I == 0 ? -1.0 : M.TravelSeconds;  // START has nothing travelling into it
		In.GaitName = I == 0 ? FString() : M.Gait;
		In.TurnDeltaDeg = M.TurnDeg;                          // + = the character's right, no conversion (doc 53 section 10.3)
		R->SolverMarks.Add(In);
	}
	FSimRun& A = R->Sims[0];
	A.bCaptureFrames = true;
	TheatreGenAnimSolveWorld::SolveOnWorldNavmesh(World, R->SolverMarks, R->StartActorYawDeg, R->TurnRateDegS,
		TheatreGenAnimSolveWorld::ComputeSearchBox(R->SolverMarks), A.Solve);
	if (!A.Solve.bOk)
	{
		OutError = FString::Printf(TEXT("solve failed (%s): %s"), *A.Solve.FailedStage, *A.Solve.Message);
		for (const FString& W : A.Solve.Solved.Warnings)
		{
			UE_LOG(LogTheatreGenAnimBake, Error, TEXT("  solver: %s"), *W);
		}
		return false;
	}
	if (!IndexDrivenMarks(A, OutError))
	{
		return false;
	}
	const TheatreGenAnimSolver::FSolveResult& Solved = A.Solve.Solved;
	for (int32 I = 0; I < R->Marks.Num(); ++I)
	{
		// Two definitions of the mark kind (Python's mark_kind, the solver's ClassifyMarkKind) must agree, or the
		// card would show one trajectory and the bake drive another.
		if (!R->Marks[I].Kind.Equals(SolverKindName(Solved.Marks[I].Kind)))
		{
			OutError = FString::Printf(TEXT("mark %s: get_gen_anim_take says %s, the solver %s."), *R->Marks[I].Name, *R->Marks[I].Kind, SolverKindName(Solved.Marks[I].Kind));
			return false;
		}
	}

	// ---- Timing constants for this bake.
	R->Dt = 1.0 / (R->Fps * GSubsteps);
	R->PreRollSteps = FMath::Max(1, FMath::RoundToInt(GPreRollSeconds / R->Dt));
	R->SettleSteps = FMath::Max(1, FMath::CeilToInt(GSettleSeconds / R->Dt - 1e-9));
	R->PredictedSeconds = Solved.Marks.Last().DepartureTimeSec;
	R->HardCapSeconds = 2.0 * R->PredictedSeconds + 10.0;
	R->Fingerprint = TheatreGenAnim::ComputeSolverFingerprint();
	{
		// The VALIDATED stage actor, not the first one in the world: with a second, stage-less actor the first-found
		// one excludes nothing and the ground trace hits the characters (doc 53 section 12.9(4)).
		FString IgnoreWarning;
		R->GroundIgnored = GatherCharacterComponents(World, &IgnoreWarning, StageActor);
		if (!IgnoreWarning.IsEmpty())
		{
			R->Warnings.Add(IgnoreWarning);
		}
	}
	TArray<FString> CornerInfo;
	for (const FString& W : Solved.Warnings)
	{
		if (IsCornerInfoLine(W))
		{
			CornerInfo.Add(W);
		}
		else
		{
			R->Warnings.AddUnique(W);
		}
	}
	for (int32 I = 1; I < Solved.Legs.Num(); ++I)
	{
		const TheatreGenAnimSolver::FLegResult& Leg = Solved.Legs[I];
		if (Leg.bOutsideGaitBand)
		{
			bool bMentioned = false;
			for (const FString& W : Leg.Warnings)
			{
				bMentioned |= W.Contains(TEXT("band"));
			}
			if (!bMentioned)
			{
				R->Warnings.Add(FString::Printf(TEXT("leg %d: %s driven outside its band at %.0f cm/s to hit the authored time (D20)"),
					I, GaitName(Leg.GaitIndex), Leg.CruiseCmS));
			}
		}
	}
	if (YawDisagreeDeg > 2.0)
	{
		R->Warnings.Add(FString::Printf(TEXT("start facing: the slot's measured facing is %.2fdeg, get_gen_anim_take reports yaw %.2fdeg (%.2fdeg apart) - the bake uses the measured one"),
			R->StartActorYawDeg, R->CharacterYawDeg, YawDisagreeDeg));
	}

	// ---- BEGIN log.
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== GenAnim.Bake BEGIN %s | character %s | %d marks | shot %s start %d @ %.0f fps | fixed dt %.6fs (%d Hz, k=%d) | state %s | %s ==="),
		*R->TakePath, *R->CharacterPath, R->Marks.Num(), *R->ShotId, R->ShotStartFrame, R->Fps, R->Dt, FMath::RoundToInt(1.0 / R->Dt), GSubsteps,
		*R->SnapshotState, *R->InputHash);
	// B2 S1 gate aid: the EXACT string this bake will persist as bake:solverFingerprint (R->Fingerprint, passed verbatim
	// to record_gen_anim_bake). Diff it against Take.List's fingerprint='...' for the same take. Logged here, not inside
	// ComputeSolverFingerprint, because the drift check in TheatreGenAnimTake.cpp calls that on every projection refresh.
	// A log line hashes nothing: the fingerprint reads constants, the gait table, CVar values and the proxy CDO only.
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  solver fingerprint: %s"), *R->Fingerprint);
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  calibration source: %s %s (%s)"), *GetPathNameSafe(R->Cal.SourceMesh.Get()),
		R->bCaptureDual ? TEXT("from the visible-mesh SCS template") : TEXT("from the sim mesh resolution"), R->bCaptureDual ? TEXT("dual") : TEXT("single"));
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  start: feet %s, actor yaw %.3fdeg (measured slot facing; snapshot yaw %.3fdeg), %.2fcm from the slot placement%s"),
		*R->StartFeet.ToString(), R->StartActorYawDeg, R->CharacterYawDeg, StartVsSlotCm,
		StartVsSlotCm > 1.0 ? TEXT(" - frame 0 places the character on the START mark") : TEXT(""));
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  solve: %d tris, %d pathed -> %d driven points, gait style %d, standing turn %.0f deg/s, predicted take %.3fs (hard cap %.1fs sim)"),
		A.Solve.TrianglesGathered, A.Solve.PathedPoints.Num(), Solved.DrivenPoints.Num(), A.Solve.GaitStyleIndex, R->TurnRateDegS,
		R->PredictedSeconds, R->HardCapSeconds);
	for (int32 I = 1; I < Solved.Legs.Num(); ++I)
	{
		const TheatreGenAnimSolver::FLegResult& Leg = Solved.Legs[I];
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  leg %d->%d: %s%s cruise %.0f cm/s%s, %.0fcm, travel %.3fs%s"),
			Leg.FromMarkIndex, Leg.ToMarkIndex, GaitName(Leg.GaitIndex), Leg.bGaitWasAuto ? TEXT(" (auto)") : TEXT(" (explicit)"),
			Leg.CruiseCmS, Leg.bOutsideGaitBand ? TEXT(" OUTSIDE ITS BAND (D20)") : TEXT(""), Leg.RoundedLengthCm, Leg.TravelSecondsSolved,
			Leg.bAuthoredTravel ? TEXT(" (authored)") : TEXT(" (natural)"));
	}
	for (int32 I = 0; I < Solved.Marks.Num(); ++I)
	{
		const TheatreGenAnimSolver::FMarkResult& M = Solved.Marks[I];
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  mark %s [%d] %s at %s: predicted arrive %.3fs leave %.3fs (hold %.2fs, turn %+.1fdeg)"),
			*R->Marks[I].Name, I, SolverKindName(M.Kind), *M.LocationUE.ToString(), M.ArrivalTimeSec, M.DepartureTimeSec, M.HoldSeconds, M.TurnDeltaDeg);
	}
	for (const FString& Line : CornerInfo)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *Line);
	}
	for (const FString& W : R->Warnings)
	{
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  warning: %s"), *W);
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  ground trace ignores %d stage character component(s); root determinism re-run %s."),
		R->GroundIgnored.Num(), R->bDeterminism ? TEXT("ON (Theatre.GenAnim.Bake.VerifyRootDeterminism)") : TEXT("off"));
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  known issue (cosmetic, OW4 open item): ball_l/ball_r export as exactly 90deg while planted - the ~0.08deg idle toe roll is lost."));

	// ---- 3. OWN THE CLOCK - through the shot-sim session (B2 S3). Everything after Begin restores it on every exit path.
	UTheatreShotSimSession* Session = GEditor->GetEditorSubsystem<UTheatreShotSimSession>();
	if (!Session)
	{
		OutError = TEXT("no UTheatreShotSimSession editor subsystem.");
		return false;
	}
	// (B2 S4: both runs' off-dt counters are armed by Session->Begin, at the same (float)R->Dt.)
	// (B2 S6: R->Phase only tracks the baker's own phases - Simulating while the session's run, Finalize / AwaitResync /
	//  Verifying after it. The session's AwaitSpawn / Simulating and its run index are no longer mirrored here.)
	R->Phase = EBakePhase::Simulating;
	R->Session = Session;
	// `Run = R` BEFORE Begin binds anything (doc 76 piece 2): a cancel that fires immediately must find a live Run.
	// (Pre-S3 the clock was engaged one statement earlier than this; if Begin refuses, Run is dropped again and
	// nothing else was touched - StartBake still returns false with nothing changed and no OnBakeFinished.)
	Run = R;
	FShotSimConfig Config;
	Config.Dt = R->Dt;
	Config.PreRollSteps = R->PreRollSteps;
	Config.NumRuns = R->NumRuns;
	Config.TakeKey = R->TakePath;
	// Begin: engage the clock, then post-tick -> core ticker -> cancel bindings -> undo barrier (the pre-S3 order).
	// B2 S6: the hooks are FGenAnimBakeSimClient (above StartBake), the S5 lambdas' bodies verbatim.
	if (!Session->Begin(Config, MakeShared<FGenAnimBakeSimClient>(this), World, StageActor, OutError))
	{
		Run.Reset();
		return false;
	}
	R->Recording = Session->GetRecording();
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  FApp fixed step now %d @ %.6fs (was %d, %.6fs); spawning on the first frame already on the fixed step."),
		FApp::UseFixedTimeStep() ? 1 : 0, FApp::GetFixedDeltaTime(), Session->GetPrevUseFixedTimeStep() ? 1 : 0, Session->GetPrevFixedDeltaTime());
	BroadcastProgress(Run->TakePath, 0.02f, NSLOCTEXT("TheatreGenAnimBaker", "Spawning", "Spawning"));
	return true;
#endif
}

// =====================================================================================================================
// Cancel events
// =====================================================================================================================

// BindCancelEvents / UnbindCancelEvents moved to UTheatreShotSimSession (B2 S3): every source (map change, PIE,
// editor-world cleanup, engine exit, shot loaded / exited, USD stage changed, stage actor destroyed) is bound in
// Session->Begin and lands here through IShotSimClient::OnCancel (FGenAnimBakeSimClient) with the same reason string as before.

void UTheatreGenAnimBaker::OnCancelEvent(const TCHAR* Why)
{
	if (!Run.IsValid())
	{
		return;
	}
	if (Run->Phase == EBakePhase::AwaitResync || Run->Phase == EBakePhase::Verifying)
	{
		// The bake is recorded and activated; only the verify stops. Its OnDone finishes the bake.
		Run->VerifyResult = FString::Printf(TEXT("cancelled (%s)"), Why);
		// Only THIS bake's verify: during AwaitResync ours has not started, and a ReadbackSpike.Verify that is
		// running then is not ours to stop (stopping it would also leave this bake never finished).
		if (Run->Phase == EBakePhase::Verifying && IsReadbackVerifyActive())
		{
			CancelReadbackVerify(Why);
		}
		else
		{
			Finish(true, FString());
		}
		return;
	}
	// Committed (B2 S3: the session's flag + refusal, same warning line): the write sequence runs to completion.
	if (const UTheatreShotSimSession* Session = Run->Session.Get(); Session && Session->RefuseCancelIfCommitted(Why))
	{
		return;
	}
	Abort(FString::Printf(TEXT("cancelled: %s"), Why));
}

void UTheatreGenAnimBaker::CancelBake()
{
	if (!Run.IsValid())
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Theatre.GenAnim.Bake.Cancel: no bake is running."));
		return;
	}
	OnCancelEvent(TEXT("by user"));
}

// =====================================================================================================================
// Teardown
// =====================================================================================================================

namespace TheatreGenAnimBakerPrivate
{
	/**
	 * Unhooks the world tick, destroys every proxy, restores the clock - in that order. Idempotent. B2 S5: all three are
	 * the session's (UTheatreShotSimSession::StopSimulation; the per-proxy teardown calls back ReleaseSimProxy first). A
	 * null session has already released all of it itself (shutdown: End -> StopSimulation).
	 */
	static void StopSimulation(FTheatreGenAnimBakeRun& R)
	{
		if (UTheatreShotSimSession* Session = R.Session.Get())
		{
			Session->StopSimulation();
		}
	}
}

void UTheatreGenAnimBaker::Abort(const FString& Error)
{
	if (!Run.IsValid())
	{
		return;
	}
	check(!IsCommitted(*Run));
	StopSimulation(*Run);
	Finish(false, Error);
}

void UTheatreGenAnimBaker::Finish(bool bSuccess, const FString& Error)
{
	if (!Run.IsValid())
	{
		return;
	}
	const TSharedPtr<FTheatreGenAnimBakeRun> R = Run;
	StopSimulation(*R);
	// B2 S3: unbind the cancel events -> pop the undo barrier -> remove the core ticker (deferred by FTSTicker, safe
	// from inside its own callback) -> drop the session's run. Then our Run, so IsBaking() is already false and the
	// GetActive* accessors idle inside every OnBakeFinished handler (doc 76 piece 21).
	if (UTheatreShotSimSession* Session = R->Session.Get())
	{
		Session->End();
	}
	Run.Reset();

	const double WallSeconds = FPlatformTime::Seconds() - R->StartWall;
	if (bSuccess)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== GenAnim.Bake END OK %s | %d frames %d..%d | cache %s | record %s | %s | determinism %s | verify %s | %d warning(s) | %.1fs wall%s ==="),
			*R->TakePath, R->NumFrames, R->ShotStartFrame, R->ShotStartFrame + R->NumFrames - 1, *R->CachePath, *R->RecordState,
			R->bActivated ? TEXT("ACTIVE") : TEXT("NOT ACTIVATED"), *R->DeterminismResult, *R->VerifyResult, R->Warnings.Num(), WallSeconds,
			Error.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" | %s"), *Error));
	}
	else
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("=== GenAnim.Bake END FAILED %s | %s | %s | %.1fs wall ==="),
			*R->TakePath, *Error, R->CachePath.IsEmpty() ? TEXT("nothing written") : *FString::Printf(TEXT("cache %s"), *R->CachePath), WallSeconds);
	}
	BroadcastProgress(R->TakePath, 1.0f, bSuccess ? NSLOCTEXT("TheatreGenAnimBaker", "Done", "Done") : NSLOCTEXT("TheatreGenAnimBaker", "Failed", "Failed"));
	OnBakeFinished.Broadcast(R->TakePath, bSuccess, Error, R->Warnings, R->CachePath, R->bActivated);
}

// =====================================================================================================================
// Simulation: spawn (core ticker), per-step record + drive (world post-tick), path finish (PathFollowing)
// =====================================================================================================================

namespace TheatreGenAnimBakerPrivate
{
	/** D16(5)-mapped BeginStandingAction; returns true if an action is now running. S is always the CURRENT run's
	 *  (R.Sims[RunIndex]; B2 S6: RunIndex passed in by the caller, which got it from the session). */
	static bool BeginMarkAction(FTheatreGenAnimBakeRun& R, int32 RunIndex, FSimRun& S, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
		int32 MarkIndex, const FTheatreNavAction& Action, const FVector& TravelDirection)
	{
		const float CurrentYawDeg = static_cast<float>(Actor->GetActorRotation().Yaw);
		const float TurnSeconds = PredictDriverTurnSeconds(*Driver, CurrentYawDeg, Action, TravelDirection);
		FTheatreNavAction Mapped = Action;
		Mapped.HoldSeconds = FMath::Max(0.0f, Action.HoldSeconds - TurnSeconds); // D16(5): the turn happens INSIDE the hold
		Driver->BeginStandingAction(Mapped, TravelDirection);
		const float DriverTurnSeconds = Driver->GetStandingTurnDurationSeconds();
		if (FMath::Abs(DriverTurnSeconds - TurnSeconds) > 1e-4f)
		{
			const FString W = FString::Printf(TEXT("mark %s: the D16(5) hold mapping predicted a %.4fs turn, the driver reports %.4fs - the time at this mark is off by the difference"),
				*R.Marks[MarkIndex].Name, TurnSeconds, DriverTurnSeconds);
			R.Warnings.AddUnique(W);
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
		}
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: standing action - hold %.3fs (authored %.3fs) + turn %.3fs%s"),
				SimTrack(R, RunIndex).Root.Num() > 0 ? (SimTrack(R, RunIndex).Root.Num() - 1) * R.Dt : 0.0, *R.Marks[MarkIndex].Name, Mapped.HoldSeconds, Action.HoldSeconds, TurnSeconds,
				Driver->IsPerformingStandingAction() ? TEXT("") : TEXT(" (nothing to do)"));
		}
		if (Driver->IsPerformingStandingAction())
		{
			S.ActiveActionMark = MarkIndex;
			return true;
		}
		return false;
	}

	/** Direction of travel INTO driven point Index, walking back to the first segment with real length (PumpAuthoredActions, verbatim). */
	static FVector TravelDirectionInto(const TArray<FVector>& Planned, int32 Index)
	{
		const double UsableSegmentCm = 1.0;
		const FVector& Target = Planned[Index];
		for (int32 Back = Index - 1; Back >= 0; --Back)
		{
			if (FVector::Dist2D(Target, Planned[Back]) >= UsableSegmentCm)
			{
				return (Target - Planned[Back]).GetSafeNormal2D();
			}
		}
		for (int32 Fwd = Index + 1; Fwd < Planned.Num(); ++Fwd)
		{
			if (FVector::Dist2D(Planned[Fwd], Target) >= UsableSegmentCm)
			{
				return (Planned[Fwd] - Target).GetSafeNormal2D();
			}
		}
		return FVector::ZeroVector;
	}
}

void UTheatreGenAnimBaker::OnPathFinished(FAIRequestID /*RequestID*/, const FPathFollowingResult& Result, int32 RunIndex)
{
	// B2 S6: the session's phase, not a mirror. In S5 the baker's Phase == Simulating held exactly while the session's did
	// (set at the spawn, cleared on the core tick that saw the track Done), and this fires only from inside a world tick.
	const UTheatreShotSimSession* Session = Run.IsValid() ? Run->Session.Get() : nullptr;
	if (!Session || !Session->IsSimulating())
	{
		return;
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	if (S.bPathFinished)
	{
		return;
	}
	S.bPathFinished = true;
	// Runs inside this world tick (PathFollowing ticks before the driver): the record step it belongs to is the one
	// the coming post-tick will record.
	S.PathFinishedStep = SimTrack(R, RunIndex).WorldTicks - (R.PreRollSteps - 1);
	if (!Result.IsSuccess())
	{
		SetPendingAbort(R, FString::Printf(TEXT("path following finished without success (%s) at t=%.3fs - the character did not reach the GOAL."),
			*Result.ToString(), S.PathFinishedStep * R.Dt));
		return;
	}
	const int32 GoalMark = R.Marks.Num() - 1;
	S.MarkFireStep[GoalMark] = S.PathFinishedStep;

	// THE GOAL ACTION RUNS AFTER THE FOLLOWER IS DONE, NOT ON PROXIMITY - the group drive's own rule, in the same
	// callback, so the driver begins it within this same tick.
	ATheatreCharacterProxy* Actor = SimTrack(R, RunIndex).Proxy.Get(); // B2 S5: the proxy is the session's track's
	UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
	const TArray<FVector>& Planned = S.Solve.Solved.DrivenPoints;
	const FTheatreNavAction& GoalAction = S.Solve.Solved.DrivenActions.Last();
	bool bGoalActionRunning = false;
	if (Driver && !GoalAction.IsNoOp())
	{
		const FVector Approach = Planned.Num() >= 2 ? (Planned.Last() - Planned[Planned.Num() - 2]).GetSafeNormal2D() : FVector::ZeroVector;
		bGoalActionRunning = BeginMarkAction(R, RunIndex, S, Actor, Driver, GoalMark, GoalAction, Approach);
	}
	if (!bGoalActionRunning)
	{
		S.bGoalDone = true;
	}
	if (S.bCaptureFrames)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs path following finished (%s)%s"), S.PathFinishedStep * R.Dt, *Result.ToString(),
			bGoalActionRunning ? TEXT(" - goal action running") : TEXT(""));
	}
}

// B2 S4: the world post-tick SKELETON (off-dt, tick / step counter, pre-roll skip, root / speed / gait / leg arrays,
// sample-alignment assert, CSV) is UTheatreShotSimSession's. It calls the four hooks below, in the pre-S4 order:
// SimTickGate (before the off-dt accounting) -> SimSample (record steps only, before anything is recorded) ->
// SimCaptureSample (every k-th step of run 0, after the alignment assert) -> SimStep (the per-step body). Each one
// re-resolves the proxy's parts (no pointer survives between hooks); the gate already proved they exist this tick.

namespace TheatreGenAnimBakerPrivate
{
	struct FProxyTickParts
	{
		ATheatreCharacterProxy* Actor = nullptr;
		USkeletalMeshComponent* Skel = nullptr;
		USkeletalMeshComponent* Capture = nullptr;
		UTheatreNavDriverComponent* Driver = nullptr;
		UTheatrePathFollowingComponent* PathFollow = nullptr;
	};

	/** B2 S5: the proxy is the session's (FShotSimTrack::Proxy, set at the spawn from what SpawnSimProxy returned). */
	static bool ResolveProxyTickParts(const FShotSimTrack& T, FProxyTickParts& Out)
	{
		ATheatreCharacterProxy* Actor = T.Proxy.Get();
		// SIM: the ABP / anim-class reads. CAPTURE (P3, 77b row 11): the VISIBLE mesh - pose, RecordedMesh, t=0 transform. On a
		// single-mesh proxy GetVisibleMesh() IS SkelComp, so both pointers are the same component and nothing changes.
		Out.Actor = Actor;
		Out.Skel = Actor ? Actor->GetSimMesh() : nullptr;
		Out.Capture = Actor ? Actor->GetVisibleMesh() : nullptr;
		Out.Driver = Actor ? Actor->GetNavDriver() : nullptr;
		Out.PathFollow = Actor ? Actor->GetComponentByClass<UTheatrePathFollowingComponent>() : nullptr;
		return Out.Skel && Out.Capture && Out.Driver && Out.PathFollow;
	}

	static const TCHAR* const GProxyWentAway = TEXT("the proxy (or its mesh / driver / path following) went away mid-bake.");
}

bool UTheatreGenAnimBaker::SimTickGate(int32 RunIndex, FString& OutAbortReason)
{
	// (The session already returned for: another world, an abort pending, no track stepping, this track done.)
	// B2 S6: the old "Phase != Simulating" check is gone with the mirror - the session only calls this while ITS phase is
	// Simulating, and in S5 the baker's mirror equalled the session's phase at every world tick (both flipped on core ticks).
	if (!Run.IsValid())
	{
		return false;
	}
	FProxyTickParts Parts;
	if (!ResolveProxyTickParts(SimTrack(*Run, RunIndex), Parts))
	{
		OutAbortReason = GProxyWentAway;
		return false;
	}
	return true;
}

bool UTheatreGenAnimBaker::SimSample(int32 RunIndex, int32 Step, FShotSimRootSample& OutSample, FString& OutAbortReason)
{
	FProxyTickParts Parts;
	if (!Run.IsValid() || !ResolveProxyTickParts(SimTrack(*Run, RunIndex), Parts))
	{
		OutAbortReason = GProxyWentAway;
		return false;
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	ATheatreCharacterProxy* Actor = Parts.Actor;
	USkeletalMeshComponent* Capture = Parts.Capture;
	UTheatreNavDriverComponent* Driver = Parts.Driver;

	// ---- P3 CAPTURE GATE, before the step-0 frame is taken (it used to probe AFTER it, log-only). Read-only on a
	// single-mesh proxy: ProbeVisibleRetarget returns true and logs nothing, the capture line names SkelComp.
	if (Step == 0)
	{
		const bool bRetargeting = Actor->ProbeVisibleRetarget(*FString::Printf(TEXT("bake run %d step 0"), RunIndex));
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *DescribeCaptureMesh(*Actor));
			if (Actor->HasDualRig() != R.bCaptureDual)
			{
				// The class template and the instance disagree (a renamed / runtime-removed VisibleManny): calibration
				// and capture would be different meshes. Finalize's RecordedMesh check would catch it too, but only
				// after the whole take had been simulated.
				OutAbortReason = FString::Printf(TEXT("capture mesh mismatch: the proxy class %s a '%s' template but the spawned proxy %s - calibration and capture would read different meshes."),
					R.bCaptureDual ? TEXT("has") : TEXT("has no"), *ATheatreCharacterProxy::VisibleMeshComponentName.ToString(),
					Actor->HasDualRig() ? TEXT("is dual") : TEXT("is single"));
				return false;
			}
			if (Actor->HasDualRig() && !bRetargeting)
			{
				// A non-retargeting visible mesh is in its reference pose: the take would be a T-pose sliding along the
				// root, written as a valid cache with nothing else failing. Refuse; nothing is written.
				OutAbortReason = FString::Printf(TEXT("the visible mesh %s is NOT RETARGETING at record step 0 (see the RIG STEP0 warning above) - capturing it would bake a reference pose. Check VisibleManny's first component tag / ABP_GenericRetarget, or the retargeter's async load vs the %.3fs pre-roll."),
					*Capture->GetName(), R.PreRollSteps * R.Dt);
				return false;
			}
		}
	}

	// ---- RECORD, the root half (every step: driver state). The session appends it, then asks for the pose sample.
	OutSample.Root = Driver->GetFeetLocation();
	OutSample.SpeedCmS = Driver->GetGroundSpeedCmS();
	OutSample.Gait = Driver->GetGaitIndex();
	OutSample.Leg = S.LastLeg;
	return true;
}

bool UTheatreGenAnimBaker::SimCaptureSample(int32 RunIndex, int32 Step, FString& OutAbortReason)
{
	FProxyTickParts Parts;
	if (!Run.IsValid() || !ResolveProxyTickParts(SimTrack(*Run, RunIndex), Parts))
	{
		OutAbortReason = GProxyWentAway;
		return false;
	}
	FSimRun& S = Run->Sims[RunIndex];
	// ---- RECORD, the pose half (every k-th step of run 0: the full pose for the cache). The alignment assert ran in the
	// session just before this call, against its count of the captures made here.
	S.Frames.Add(CaptureSourceFrame(*Parts.Capture));
	if (Step == 0)
	{
		S.RecordedMesh = Parts.Capture->GetSkeletalMeshAsset();
	}
	return true;
}

bool UTheatreGenAnimBaker::SimStep(int32 RunIndex, int32 Step, float /*DeltaSeconds*/, bool& bOutDone, FString& OutAbortReason)
{
	FProxyTickParts Parts;
	if (!Run.IsValid() || !ResolveProxyTickParts(SimTrack(*Run, RunIndex), Parts))
	{
		OutAbortReason = GProxyWentAway;
		return false;
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	ATheatreCharacterProxy* Actor = Parts.Actor;
	USkeletalMeshComponent* Skel = Parts.Skel;
	USkeletalMeshComponent* Capture = Parts.Capture;
	UTheatreNavDriverComponent* Driver = Parts.Driver;
	UTheatrePathFollowingComponent* PathFollow = Parts.PathFollow;
	const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
	const TArray<FVector>& Planned = Plan.DrivenPoints;

	// ---- t = 0: the take starts. Log the ABP at t = 0 (the pre-roll length is UNVERIFIED), then move.
	if (Step == 0)
	{
		// (The P2 step-0 retarget probe moved up to the P3 capture gate, ahead of the step-0 capture.)
		S.AnimClass = GetNameSafe(Skel->GetAnimClass());
		if (S.bCaptureFrames)
		{
			// The capture mesh's transform: identical to the sim mesh's on a dual rig (identity attach, SetupDualRig warns
			// otherwise), and the frame StartMeshToWorld was calibrated for.
			const FTransform Got = Capture->GetComponentTransform();
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  t=0 (after %d pre-roll steps = %.3fs): proxy mesh at %s, %.2fcm / %.2fdeg from the slot placement; feet %s"),
				R.PreRollSteps, R.PreRollSteps * R.Dt, *Got.GetLocation().ToString(),
				FVector::Dist(Got.GetLocation(), R.Cal.StartMeshToWorld.GetLocation()),
				FMath::RadiansToDegrees(Got.GetRotation().AngularDistance(R.Cal.StartMeshToWorld.GetRotation())), *Driver->GetFeetLocation().ToString());
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  t=0 ABP:%s | driver speed %.2f cm/s gait %d | anim %s"),
				*DescribeAbpVars(Skel), Driver->GetGroundSpeedCmS(), static_cast<int32>(Driver->GetGaitIndex()), *S.AnimClass);
		}
		if (FMath::Abs(Driver->StandingTurnRateDegS - static_cast<float>(R.TurnRateDegS)) > 1e-3f)
		{
			R.Warnings.AddUnique(FString::Printf(TEXT("the live proxy's standing turn rate is %.1f deg/s, the solve used %.1f - predicted turn times are off"),
				Driver->StandingTurnRateDegS, R.TurnRateDegS));
		}

		// B2 S6: RunIndex rides along as the binding's payload (this proxy belongs to exactly this run).
		S.PathFinishedHandle = PathFollow->OnRequestFinished.AddUObject(this, &UTheatreGenAnimBaker::OnPathFinished, RunIndex);
		FString MoveError;
		if (!RequestPolylineMove(Actor, Planned, MoveError))
		{
			OutAbortReason = MoveError;
			return false;
		}
		S.bMoveRequested = true;
		S.LastLeg = LegForPathedIndex(S.Solve.MarkWaypointIndex, Plan.DrivenSourceIndex[1]);
		Driver->MaxSpeedCmS = Plan.DrivenLegSpeedCmS[1];
		Driver->SetForcedGaitIndex(Plan.DrivenLegGaitIndex[1]);
		S.MarkFireStep[0] = 0;
		const FTheatreNavAction& StartAction = Plan.DrivenActions[0];
		if (!StartAction.IsNoOp())
		{
			// D16(3): START's relative turn is measured from the slot's placed facing, which is what the proxy spawned on.
			BeginMarkAction(R, RunIndex, S, Actor, Driver, 0, StartAction, FRotator(0.0, R.StartActorYawDeg, 0.0).Vector());
		}
		if (S.ActiveActionMark != 0)
		{
			S.MarkLeaveStep[0] = 0;
		}
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=0.000s leg %d: %s at %.0f cm/s"), S.LastLeg, GaitName(Plan.DrivenLegGaitIndex[1]), Plan.DrivenLegSpeedCmS[1]);
		}
	}

	// ---- STANDING ACTIONS: note completion.
	if (S.ActiveActionMark != INDEX_NONE && !Driver->IsPerformingStandingAction())
	{
		S.MarkLeaveStep[S.ActiveActionMark] = Step;
		if (S.ActiveActionMark == R.Marks.Num() - 1)
		{
			S.bGoalDone = true;
		}
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: standing action complete"), Step * R.Dt, *R.Marks[S.ActiveActionMark].Name);
		}
		S.ActiveActionMark = INDEX_NONE;
	}

	// ---- PER-LEG CRUISE + FORCED GAIT (RecordPathSpike's rule, generalised): the speed/gait of the leg INTO the driven
	// point being walked toward; arc samples map to their corner, so the switch lands after the arc.
	if (Step > 0 && PathFollow->GetStatus() == EPathFollowingStatus::Moving)
	{
		const int32 Next = static_cast<int32>(PathFollow->GetNextPathIndex());
		if (Plan.DrivenLegSpeedCmS.IsValidIndex(Next))
		{
			Driver->MaxSpeedCmS = Plan.DrivenLegSpeedCmS[Next];
			Driver->SetForcedGaitIndex(Plan.DrivenLegGaitIndex[Next]);
			const int32 Leg = LegForPathedIndex(S.Solve.MarkWaypointIndex, Plan.DrivenSourceIndex[Next]);
			if (Leg != S.LastLeg)
			{
				S.LastLeg = Leg;
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs leg %d: %s at %.0f cm/s (speed now %.1f)"),
						Step * R.Dt, Leg, GaitName(Plan.DrivenLegGaitIndex[Next]), Plan.DrivenLegSpeedCmS[Next], Driver->GetGroundSpeedCmS());
				}
			}
		}
	}

	// ---- APPROACH SHAPING + VIA-MARK ACTIONS (TheatreNavGroup PumpAuthoredActions, mirrored).
	if (!S.bPathFinished && !Driver->IsPerformingStandingAction())
	{
		const int32 LastIndex = Plan.DrivenActions.Num() - 1;
		while (S.NextActionIndex < LastIndex && Plan.DrivenActions[S.NextActionIndex].IsNoOp())
		{
			++S.NextActionIndex;
		}
		// Theatre.Nav.Group.MarkApproachDecelCmS2 > 0 was refused at StartBake, so this is always the gait's measured stop decel.
		const double DecelCmS2 = FMath::Max(1.0, static_cast<double>(Driver->GetGaitStopDecelCmS2()));
		if (S.NextActionIndex >= LastIndex)
		{
			const FVector& Goal = Planned.Last();
			Driver->SetApproachStop(Goal, static_cast<float>(DecelCmS2), 0.0f, static_cast<float>(GGoalCrawlCmS));
			Driver->SetApproachSpeedLimitCmS(Driver->GetApproachStopSpeedCap(FVector::Dist2D(Actor->GetActorLocation(), Goal)));
		}
		else
		{
			const FVector& Target = Planned[S.NextActionIndex];
			const double DistCm = FVector::Dist2D(Actor->GetActorLocation(), Target);
			const double SpeedCmS = Driver->GetGroundSpeedCmS();
			Driver->SetApproachStop(Target, static_cast<float>(DecelCmS2), static_cast<float>(GViaArrivalCm), 0.0f);
			Driver->SetApproachSpeedLimitCmS(Driver->GetApproachStopSpeedCap(DistCm));
			const bool bArrived = DistCm <= GViaArrivalCm;
			const bool bStalledShort = SpeedCmS < GViaStallSpeedCmS && DistCm < GViaStallDistCm;
			if (bArrived || bStalledShort)
			{
				const int32 ActionIndex = S.NextActionIndex++;
				const int32 MarkIndex = S.DrivenMark[ActionIndex];
				S.MarkFireStep[MarkIndex] = Step;
				S.MarkStalled[MarkIndex] = !bArrived;
				if (!bArrived && S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("    mark %s reached by STALL, not arrival: stopped %.1fcm short at %.1fcm/s."),
						*R.Marks[MarkIndex].Name, DistCm, SpeedCmS);
				}
				if (!BeginMarkAction(R, RunIndex, S, Actor, Driver, MarkIndex, Plan.DrivenActions[ActionIndex], TravelDirectionInto(Planned, ActionIndex)))
				{
					S.MarkLeaveStep[MarkIndex] = Step;
				}
			}
		}
	}

	// ---- SETTLE: after the GOAL action completes, ground speed < 0.5 cm/s for 0.5 s; end on the next stage frame.
	if (S.bGoalDone)
	{
		S.StillSteps = Driver->GetGroundSpeedCmS() < GSettleSpeedCmS ? S.StillSteps + 1 : 0;
		if (S.SettleStartStep == INDEX_NONE && S.StillSteps >= R.SettleSteps)
		{
			S.SettleStartStep = Step - R.SettleSteps + 1;
			S.EndStep = ((Step + GSubsteps - 1) / GSubsteps) * GSubsteps;
		}
	}
	if (S.EndStep != INDEX_NONE && Step >= S.EndStep)
	{
		bOutDone = true;
		return true;
	}

	// ---- HARD CAP (simulated time) + progress.
	const double SimSeconds = Step * R.Dt;
	if (SimSeconds > R.HardCapSeconds)
	{
		OutAbortReason = FString::Printf(TEXT("hard cap: %.2fs simulated > 2 x predicted %.2fs + 10s without settling (goal done %d, speed %.2f cm/s)."),
			SimSeconds, R.PredictedSeconds, S.bGoalDone ? 1 : 0, Driver->GetGroundSpeedCmS());
		return false;
	}
	const int32 StepsPerSecond = FMath::RoundToInt(1.0 / R.Dt);
	if (Step > 0 && Step % StepsPerSecond == 0)
	{
		const float RunShare = 0.8f / R.NumRuns;
		const float Fraction = 0.05f + RunShare * RunIndex + RunShare * FMath::Clamp(static_cast<float>(SimSeconds / (R.PredictedSeconds + GSettleSeconds + 0.5)), 0.0f, 0.99f);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] t=%.0fs leg %d %s speed %.1f cm/s | off-dt %d | %.1fs wall"),
			RunIndex, SimSeconds, S.LastLeg, GaitName(Driver->GetGaitIndex()), Driver->GetGroundSpeedCmS(), SimTrack(R, RunIndex).OffDt.Count,
			FPlatformTime::Seconds() - SimTrack(R, RunIndex).WallStart);
		BroadcastProgress(R.TakePath, Fraction, RunIndex == 0 ? NSLOCTEXT("TheatreGenAnimBaker", "Simulating", "Simulating")
			: NSLOCTEXT("TheatreGenAnimBaker", "Determinism", "Determinism re-run"));
	}
	return true;
}

// =====================================================================================================================
// Finalize: measure, compare, write, record, activate (core ticker, synchronous)
// =====================================================================================================================

namespace TheatreGenAnimBakerPrivate
{
	struct FMarkMeasure
	{
		int32 ArriveStep = 0;
		int32 LeaveStep = 0;
		double RestDistCm = 0.0;
	};

	/** OD5: mark results measured from the recorded bake (D12: the samples are the truth). False = a defect, abort. */
	static bool MeasureMarks(FTheatreGenAnimBakeRun& R, const FSimRun& S, const FShotSimTrack& T, TArray<FMarkMeasure>& Out, FString& OutError)
	{
		const int32 NumMarks = R.Marks.Num();
		const int32 LastStep = T.Root.Num() - 1;
		const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
		Out.SetNum(NumMarks);

		auto RestStepFrom = [&T, LastStep](int32 From, int32 To, const FVector& Mark, int32& OutStep) -> bool
		{
			for (int32 Step = FMath::Max(0, From); Step <= FMath::Min(To, LastStep); ++Step)
			{
				if (T.SpeedCmS[Step] < GSettleSpeedCmS && FVector::Dist2D(T.Root[Step], Mark) <= GMarkToleranceCm)
				{
					OutStep = Step;
					return true;
				}
			}
			return false;
		};

		// START / STOP / GOAL first: PASS windows are bounded by them.
		for (int32 I = 0; I < NumMarks; ++I)
		{
			const TheatreGenAnimSolver::EMarkKind Kind = Plan.Marks[I].Kind;
			if (Kind == TheatreGenAnimSolver::EMarkKind::Pass)
			{
				continue;
			}
			FMarkMeasure& M = Out[I];
			if (Kind == TheatreGenAnimSolver::EMarkKind::Start)
			{
				M.ArriveStep = 0;
				M.LeaveStep = S.MarkLeaveStep[0] != INDEX_NONE ? S.MarkLeaveStep[0] : 0;
				M.RestDistCm = FVector::Dist2D(T.Root[0], R.Marks[0].Location);
				continue;
			}
			const int32 Fire = S.MarkFireStep[I];
			if (Fire == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("mark %s (%s): the authored stop was never reached - the bake skipped a director's instruction."),
					*R.Marks[I].Name, *R.Marks[I].Kind);
				return false;
			}
			const int32 ActionEnd = S.MarkLeaveStep[I];
			const int32 SearchTo = ActionEnd != INDEX_NONE ? ActionEnd : LastStep;
			int32 Arrive = INDEX_NONE;
			if (!RestStepFrom(Fire, SearchTo, R.Marks[I].Location, Arrive))
			{
				Arrive = FMath::Min(Fire, LastStep);
				double Closest = TNumericLimits<double>::Max();
				for (int32 Step = FMath::Max(0, Fire); Step <= FMath::Min(SearchTo, LastStep); ++Step)
				{
					Closest = FMath::Min(Closest, FVector::Dist2D(T.Root[Step], R.Marks[I].Location));
				}
				R.Warnings.Add(FString::Printf(TEXT("mark %s: never came to rest within %.1fcm (closest %.1fcm%s) - D13 not met; arrival taken at t=%.3fs"),
					*R.Marks[I].Name, GMarkToleranceCm, Closest, S.MarkStalled[I] ? TEXT(", reached by stall") : TEXT(""), Arrive * R.Dt));
			}
			M.ArriveStep = Arrive;
			M.LeaveStep = FMath::Max(Arrive, ActionEnd != INDEX_NONE ? ActionEnd : Arrive);
			M.RestDistCm = FVector::Dist2D(T.Root[Arrive], R.Marks[I].Location);
		}
		// PASS: closest approach inside the window between the neighbouring measured events.
		for (int32 I = 1; I + 1 < NumMarks; ++I)
		{
			if (Plan.Marks[I].Kind != TheatreGenAnimSolver::EMarkKind::Pass)
			{
				continue;
			}
			const int32 From = Out[I - 1].LeaveStep;
			int32 To = LastStep;
			for (int32 J = I + 1; J < NumMarks; ++J)
			{
				if (Plan.Marks[J].Kind != TheatreGenAnimSolver::EMarkKind::Pass)
				{
					To = Out[J].ArriveStep;
					break;
				}
			}
			int32 Best = From;
			double BestDist = TNumericLimits<double>::Max();
			for (int32 Step = FMath::Max(0, From); Step <= FMath::Min(To, LastStep); ++Step)
			{
				const double D = FVector::Dist2D(T.Root[Step], R.Marks[I].Location);
				if (D < BestDist)
				{
					BestDist = D;
					Best = Step;
				}
			}
			Out[I].ArriveStep = Best;
			Out[I].LeaveStep = Best;
			Out[I].RestDistCm = BestDist;
		}
		return true;
	}

	/**
	 * P0b (doc 75): at every STOP / GOAL rest instant (the one MeasureMarks picked), the feet Z must sit within 1 cm of
	 * the stage ground traced at that XY. READ-ONLY and warning-only: runs in Finalize after StopSimulation and after the
	 * sim proxy is destroyed, writes nothing but log lines (not R.Warnings, so nothing persisted changes), never aborts.
	 * Trace setup mirrors the nav driver's ground probe (complex, WorldStatic + WorldDynamic, characters ignored).
	 */
	static void CheckStopMarkHeights(const FTheatreGenAnimBakeRun& R, const FShotSimTrack& T, const TArray<FMarkMeasure>& Measured)
	{
		UWorld* World = R.World.Get();
		if (!World)
		{
			return;
		}
		const double DiagOffsetCm = CVarGenAnimBakeStopHeightDiagOffsetCm.GetValueOnGameThread();

		FCollisionObjectQueryParams ObjectParams;
		ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
		ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
		FCollisionQueryParams QueryParams;
		QueryParams.bTraceComplex = true;
		for (const TWeakObjectPtr<UPrimitiveComponent>& Ignored : R.GroundIgnored)
		{
			if (UPrimitiveComponent* Component = Ignored.Get())
			{
				QueryParams.AddIgnoredComponent(Component);
			}
		}

		for (int32 I = 1; I < R.Marks.Num(); ++I)
		{
			if (R.Marks[I].Kind != TEXT("STOP") && R.Marks[I].Kind != TEXT("GOAL"))
			{
				continue;
			}
			if (!T.Root.IsValidIndex(Measured[I].ArriveStep))
			{
				continue;
			}
			const FVector Feet = T.Root[Measured[I].ArriveStep];
			const double FeetZ = Feet.Z + DiagOffsetCm;
			FHitResult Hit;
			if (!TheatreGround::TraceStageGround(World, Hit, Feet + FVector(0.0, 0.0, GStopHeightProbeCm), Feet - FVector(0.0, 0.0, GStopHeightProbeCm), ObjectParams, QueryParams))
			{
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("no stage ground under mark %s (%s) of take %s: no stage-ground hit within +/-%.0fcm of feet (%.2f, %.2f, %.2f)"),
					*R.Marks[I].Name, *R.Marks[I].Kind, *R.TakePath, GStopHeightProbeCm, Feet.X, Feet.Y, FeetZ);
				continue;
			}
			const double GroundZ = Hit.ImpactPoint.Z;
			const double Delta = FeetZ - GroundZ;
			if (FMath::Abs(Delta) > GStopHeightToleranceCm)
			{
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("mark %s (%s) of take %s: feet Z %.2f vs stage ground Z %.2f, delta %+.2fcm exceeds %.1fcm; ground component %s"),
					*R.Marks[I].Name, *R.Marks[I].Kind, *R.TakePath, FeetZ, GroundZ, Delta, GStopHeightToleranceCm, *GetNameSafe(Hit.GetComponent()));
			}
		}
	}

	/** Root-only comparison of the bake and its re-run (D12/D14). */
	static FString CompareRoots(const FSimRun& A, const FShotSimTrack& TA, const FSimRun& B, const FShotSimTrack& TB, bool& bOutPass)
	{
		const int32 Common = FMath::Min(TA.Root.Num(), TB.Root.Num());
		double MaxCm = 0.0;
		int32 Worst = 0;
		for (int32 Step = 0; Step < Common; ++Step)
		{
			const double D = FVector::Dist(TA.Root[Step], TB.Root[Step]);
			if (D > MaxCm)
			{
				MaxCm = D;
				Worst = Step;
			}
		}
		double PathDiffCm = 0.0;
		const TArray<FVector>& PA = A.Solve.Solved.DrivenPoints;
		const TArray<FVector>& PB = B.Solve.Solved.DrivenPoints;
		for (int32 I = 0; I < FMath::Min(PA.Num(), PB.Num()); ++I)
		{
			PathDiffCm = FMath::Max(PathDiffCm, FVector::Dist(PA[I], PB[I]));
		}
		bOutPass = MaxCm <= GDeterminismGateCm && TA.Root.Num() == TB.Root.Num() && PA.Num() == PB.Num();
		return FString::Printf(TEXT("root determinism %s: max %.4fcm (gate %.3f) at step %d over %d/%d steps; re-solve %d/%d driven points, max %.4fcm apart"),
			bOutPass ? TEXT("PASS") : TEXT("FAIL"), MaxCm, GDeterminismGateCm, Worst, TA.Root.Num(), TB.Root.Num(), PA.Num(), PB.Num(), PathDiffCm);
	}

#if USE_USD_SDK && WITH_EDITOR
	/** Requirement 6, mechanically: the written cache's /Animation.joints == the bound Skeleton's joints, in order. */
	static bool AssertCacheJoints(const FString& CachePath, const TArray<FString>& Joints, FString& OutError)
	{
		// Read under the USD allocator, copy out under UE's: nothing allocated in one heap may be freed in the other.
		bool bHasJoints = false;
		TArray<FString> Written;
		{
			FScopedUsdAllocs UsdAllocs;
			const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::FindOrOpen(std::string(TCHAR_TO_UTF8(*CachePath)));
			const pxr::SdfAttributeSpecHandle JointsSpec = Layer ? Layer->GetAttributeAtPath(pxr::SdfPath("/Animation.joints")) : pxr::SdfAttributeSpecHandle();
			if (JointsSpec && JointsSpec->HasDefaultValue() && JointsSpec->GetDefaultValue().IsHolding<pxr::VtTokenArray>())
			{
				const pxr::VtTokenArray Tokens = JointsSpec->GetDefaultValue().UncheckedGet<pxr::VtTokenArray>();
				FScopedUnrealAllocs UnrealAllocs;
				bHasJoints = true;
				Written.Reserve(static_cast<int32>(Tokens.size()));
				for (const pxr::TfToken& Token : Tokens)
				{
					Written.Add(UTF8_TO_TCHAR(Token.GetText()));
				}
			}
		}
		if (!bHasJoints)
		{
			OutError = FString::Printf(TEXT("the written cache %s has no /Animation.joints token array."), *CachePath);
			return false;
		}
		if (Written.Num() != Joints.Num())
		{
			OutError = FString::Printf(TEXT("cache joints %d != bound Skeleton joints %d."), Written.Num(), Joints.Num());
			return false;
		}
		for (int32 J = 0; J < Joints.Num(); ++J)
		{
			if (Written[J] != Joints[J])
			{
				OutError = FString::Printf(TEXT("cache joint %d is '%s', the bound Skeleton's is '%s' - order scrambled."), J, *Written[J], *Joints[J]);
				return false;
			}
		}
		return true;
	}
#endif
}

bool UTheatreGenAnimBaker::OnCoreTick(float /*DeltaTime*/)
{
	const TSharedPtr<FTheatreGenAnimBakeRun> Current = Run;
	if (!Current.IsValid())
	{
		return false;
	}
	FTheatreGenAnimBakeRun& R = *Current;

	auto KeepTicking = [this, &Current]() { return Run.IsValid() && Run == Current; };

	// ---------------------------------------------------------------------------------------------------------------
	// B2 S5: AwaitSpawn / Simulating are UTheatreShotSimSession's (TickSimulation / SpawnTrack): the deferred-abort consumer,
	// the spawn gate, the seed, the script window, the live-proxy check, the forced LOD / gait, the stall guard, the run 0 ->
	// run 1 switch and AbandonRerun. Their take-specific statements are the run hooks wired in StartBake (PrepareSimRun,
	// SpawnSimProxy, ReleaseSimProxy, LogSimRunDone). The session calls this (S6: FGenAnimBakeSimClient::TickAfterSimulation)
	// only from the core tick AFTER OnSimulationComplete set Phase = Finalize - the same tick the pre-S5 Finalize ran on -
	// so this is unreachable.
	if (R.Phase == EBakePhase::Simulating)
	{
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------------
	if (R.Phase == EBakePhase::Finalize)
	{
		// The simulation is over: give the editor its clock back before any file work.
		StopSimulation(R);
		const FSimRun& A = R.Sims[0];
		const FShotSimTrack& TA = SimTrack(R, 0);

		if (R.NumRuns > 1 && SimTrack(R, 1).bDone)
		{
			bool bPass = false;
			R.DeterminismResult = CompareRoots(A, TA, R.Sims[1], SimTrack(R, 1), bPass);
			R.Warnings.Add(R.DeterminismResult);
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *R.DeterminismResult);
		}

		// Pre-write checks. Anything failing here writes nothing.
		const int32 NumFrames = A.Frames.Num();
		const int32 LastStep = TA.Root.Num() - 1;
		if (NumFrames < 2 || LastStep != (NumFrames - 1) * GSubsteps)
		{
			Abort(FString::Printf(TEXT("frame bookkeeping: %d frames for %d record steps (want steps == 3 x (frames - 1))."), NumFrames, TA.Root.Num()));
			return false;
		}
		if (A.RecordedMesh.Get() != R.Cal.SourceMesh.Get())
		{
			Abort(FString::Printf(TEXT("the proxy rendered %s but calibration used %s."), *GetNameSafe(A.RecordedMesh.Get()), *GetNameSafe(R.Cal.SourceMesh.Get())));
			return false;
		}
		AUsdStageActor* StageActor = R.StageActor.Get();
		USkeletalMeshComponent* Target = StageActor ? Cast<USkeletalMeshComponent>(StageActor->GetGeneratedComponent(R.Binding.SkeletonPath)) : nullptr;
		if (!Target)
		{
			Abort(TEXT("the stage actor / the character's generated skeletal mesh component went away during the bake."));
			return false;
		}
		if (!Target->GetComponentTransform().Equals(R.Cal.TargetToWorld, 1e-3))
		{
			Abort(FString::Printf(TEXT("W_c moved during the bake (%s -> %s)."), *TheatreGenAnim::Describe(R.Cal.TargetToWorld), *TheatreGenAnim::Describe(Target->GetComponentTransform())));
			return false;
		}
		TArray<FMarkMeasure> Measured;
		FString MeasureError;
		if (!MeasureMarks(R, A, TA, Measured, MeasureError))
		{
			Abort(MeasureError);
			return false;
		}

		// OD5: measured results, predictions next to them, > 1 stage frame apart = a bake warning.
		// PF13: the prediction is now ALSO persisted (predicted_arrive_seconds/predicted_leave_seconds) so
		// the card can show GOAL predicted-vs-measured for every bake, not only the >1-frame-off ones a
		// warning already covers (doc 55 F-9).
		TArray<TSharedPtr<FJsonValue>> MarkResults;
		const double FrameSeconds = 1.0 / R.Fps;
		double GoalArrive = 0.0, GoalPredictedArrive = 0.0, GoalDeltaFrames = 0.0, GoalRestCm = 0.0;
		for (int32 I = 0; I < R.Marks.Num(); ++I)
		{
			const TheatreGenAnimSolver::FMarkResult& Predicted = A.Solve.Solved.Marks[I];
			const double Arrive = Measured[I].ArriveStep * R.Dt;
			const double Leave = FMath::Max(Arrive, Measured[I].LeaveStep * R.Dt);
			const double DArrive = Arrive - Predicted.ArrivalTimeSec;
			const double DLeave = Leave - Predicted.DepartureTimeSec;
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  mark %s %s: arrive %.3fs (predicted %.3fs, %+.2f frames) leave %.3fs (predicted %.3fs, %+.2f frames), %s %.2fcm"),
				*R.Marks[I].Name, *R.Marks[I].Kind, Arrive, Predicted.ArrivalTimeSec, DArrive / FrameSeconds, Leave, Predicted.DepartureTimeSec, DLeave / FrameSeconds,
				R.Marks[I].Kind == TEXT("PASS") ? TEXT("closest approach") : TEXT("rest"), Measured[I].RestDistCm);
			if (FMath::Abs(DArrive) > FrameSeconds || FMath::Abs(DLeave) > FrameSeconds)
			{
				R.Warnings.Add(FString::Printf(TEXT("mark %s: measured arrive %.3fs / leave %.3fs vs predicted %.3fs / %.3fs (%+.1f / %+.1f frames)"),
					*R.Marks[I].Name, Arrive, Leave, Predicted.ArrivalTimeSec, Predicted.DepartureTimeSec, DArrive / FrameSeconds, DLeave / FrameSeconds));
			}
			if (R.Marks[I].Kind != TEXT("PASS") && I > 0 && Measured[I].RestDistCm > GMarkToleranceCm)
			{
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: came to rest %.2fcm from the mark (D13 allows %.1fcm)"), *R.Marks[I].Name, Measured[I].RestDistCm, GMarkToleranceCm));
			}
			const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetStringField(TEXT("name"), R.Marks[I].Name);
			Result->SetNumberField(TEXT("arrive_seconds"), Arrive);
			Result->SetNumberField(TEXT("leave_seconds"), Leave);
			Result->SetNumberField(TEXT("predicted_arrive_seconds"), Predicted.ArrivalTimeSec);
			Result->SetNumberField(TEXT("predicted_leave_seconds"), Predicted.DepartureTimeSec);
			MarkResults.Add(MakeShared<FJsonValueObject>(Result));

			if (I == R.Marks.Num() - 1)
			{
				GoalArrive = Arrive;
				GoalPredictedArrive = Predicted.ArrivalTimeSec;
				GoalDeltaFrames = DArrive / FrameSeconds;
				GoalRestCm = Measured[I].RestDistCm;
			}
		}
		CheckStopMarkHeights(R, TA, Measured); // P0b: log-only, read-only (after StopSimulation)

		// Section 10: one grep-able line per bake. Both bakes so far arrived ~1 frame early (-1.06f); no
		// hypothesis is adopted here - log, compare across bakes, instrument before theorising.
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("GOALTIMING take=%s measured=%.3fs predicted=%.3fs delta=%.2f frames rest=%.2fcm"),
			*R.TakePath, GoalArrive, GoalPredictedArrive, GoalDeltaFrames, GoalRestCm);

		// Per-step trajectory CSV (Saved/, never the project tree): where a measured-vs-predicted gap came from. B2 S4: the
		// session's recording writes it (same file, same bytes, same "per-step trajectory csv ->" line), at this same point.
		R.Recording->WriteRootCsv();

		// ---- 7. WRITE THE CACHE. From here on the sequence is never interrupted (doc 53 section 4.4(iii)).
		// Last chance to refuse: the write/record/activate sequence writes the lay of R.Shot, which is only
		// meaningful while that shot is still the loaded one.
		{
			UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			if (!Timeline || !R.Shot.IsValid() || Timeline->GetCurrentShot() != R.Shot.Get())
			{
				Abort(TEXT("the take's shot is no longer the loaded shot - nothing written."));
				return false;
			}
		}
		if (UTheatreShotSimSession* Session = R.Session.Get())
		{
			Session->MarkCommitted(); // B2 S3: the session's flag - from here failures go through Finish, never Abort
		}
		R.NumFrames = NumFrames;
		BroadcastProgress(R.TakePath, 0.88f, NSLOCTEXT("TheatreGenAnimBaker", "Writing", "Writing cache"));
		{
			// ONLY now: the path reservation creates the version directory, so nothing exists for a failed simulation.
			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), R.StagePath);
			Kwargs->SetStringField(TEXT("shot"), R.ShotId);
			Kwargs->SetStringField(TEXT("take_path"), R.TakePath);
			TSharedPtr<FJsonValue> PathResult;
			FString PyError;
			if (!TheatreGenAnim::CallPython(TEXT("animlib.new_gen_anim_cache_path"), Kwargs, PathResult, PyError)
				|| !PathResult.IsValid() || !PathResult->TryGetString(R.CachePath) || R.CachePath.IsEmpty())
			{
				Finish(false, FString::Printf(TEXT("animlib.new_gen_anim_cache_path failed: %s"), *PyError));
				return false;
			}
		}
		if (TouchesSq01(R.CachePath))
		{
			const FString Refused = R.CachePath;
			R.CachePath.Reset();
			Finish(false, FString::Printf(TEXT("cache path %s is under sq01 - refused (an empty version folder may remain)."), *Refused));
			return false;
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  cache path reserved: %s"), *R.CachePath);
		{
			TheatreGenAnim::FWriteParams Params;
			Params.CacheFilePath = R.CachePath;
			Params.StartTimeCode = R.ShotStartFrame;
			Params.TimeCodesPerSecond = R.Fps;
			Params.FramesPerSecond = static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage().GetFramesPerSecond();
			Params.Frames = A.Frames;
			TArray<FString> WriterLog;
			if (!TheatreGenAnim::WriteCache(*Target, static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage(), R.Binding, R.Cal, Params, WriterLog))
			{
				Finish(false, FString::Printf(TEXT("the cache writer refused (LogTheatreGenAnimCache above); take unchanged. The reserved version folder %s may remain, empty."),
					*FPaths::GetPath(R.CachePath)));
				return false;
			}
#if USE_USD_SDK && WITH_EDITOR
			FString JointError;
			if (!AssertCacheJoints(R.CachePath, R.Binding.Joints, JointError))
			{
				Finish(false, FString::Printf(TEXT("JOINT ORDER ASSERTION on the written cache failed: %s Not recorded, not activated (orphan cache left on disk)."), *JointError));
				return false;
			}
#endif
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  cache written: %d frames %d..%d, joints == bound Skeleton order (%d)."),
				NumFrames, R.ShotStartFrame, R.ShotStartFrame + NumFrames - 1, R.Binding.Joints.Num());
		}

		// ---- 9a. RECORD (writes + saves the genanim file). input_hash is the SNAPSHOT's, never recomputed.
		BroadcastProgress(R.TakePath, 0.93f, NSLOCTEXT("TheatreGenAnimBaker", "Recording", "Recording bake"));
		{
			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), R.StagePath);
			Kwargs->SetStringField(TEXT("shot"), R.ShotId);
			Kwargs->SetStringField(TEXT("take_path"), R.TakePath);
			Kwargs->SetStringField(TEXT("cache_path"), R.CachePath);
			Kwargs->SetStringField(TEXT("input_hash"), R.InputHash);
			Kwargs->SetStringField(TEXT("solver_fingerprint"), R.Fingerprint);
			Kwargs->SetNumberField(TEXT("start_frame"), R.ShotStartFrame);
			Kwargs->SetNumberField(TEXT("end_frame"), R.ShotStartFrame + NumFrames - 1);
			Kwargs->SetNumberField(TEXT("substeps"), GSubsteps);
			Kwargs->SetArrayField(TEXT("mark_results"), MarkResults);
			TArray<TSharedPtr<FJsonValue>> WarningValues;
			for (const FString& W : R.Warnings)
			{
				WarningValues.Add(MakeShared<FJsonValueString>(W));
			}
			Kwargs->SetArrayField(TEXT("warnings"), WarningValues);
			Kwargs->SetBoolField(TEXT("activate"), true);
			TSharedPtr<FJsonValue> RecordResult;
			FString PyError;
			if (!TheatreGenAnim::CallPython(TEXT("animlib.record_gen_anim_bake"), Kwargs, RecordResult, PyError))
			{
				Finish(false, FString::Printf(TEXT("animlib.record_gen_anim_bake refused: %s - take unchanged; the written cache %s is an orphan (harmless, immutable)."),
					*PyError, *R.CachePath));
				return false;
			}
			const TSharedPtr<FJsonObject>* View = nullptr;
			if (RecordResult.IsValid() && RecordResult->TryGetObject(View) && View)
			{
				(*View)->TryGetStringField(TEXT("state"), R.RecordState);
			}
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  recorded: take state now %s%s"), *R.RecordState,
				R.RecordState == TEXT("STALE") ? TEXT(" - the take was edited during the bake; the recorded hash is the snapshot's, so it is correctly STALE") : TEXT(""));
		}

		// ---- 9b. ACTIVATE (D8, OD1). Never before the record succeeded; a failure here is NOT rolled back.
		BroadcastProgress(R.TakePath, 0.96f, NSLOCTEXT("TheatreGenAnimBaker", "Activating", "Activating"));
		FString ActivateError;
		UTheatreShots* Shot = R.Shot.Get();
		if (Shot)
		{
			// ActivateTake gates on the PROJECTED state and reads the PROJECTED bake:cache. The record just changed
			// both in USD, in this same tick, and the notice-driven refresh is coalesced to a later tick - without an
			// explicit refresh here the projection still says NEVER_BAKED/STALE (activation refused) or, on a
			// re-bake, still names the PREVIOUS cache version.
			TheatreGenAnim::RefreshProjection(Shot);
		}
		R.bActivated = Shot && TheatreGenAnim::ActivateTake(Shot, R.TakePath, ActivateError);
		if (!R.bActivated)
		{
			const FString Why = Shot ? ActivateError : FString(TEXT("the shot went away"));
			UE_LOG(LogTheatreGenAnimBake, Error, TEXT("  BAKED BUT NOT ACTIVATED: %s - the bake is recorded; re-activate the take to play it."), *Why);
			Finish(true, FString::Printf(TEXT("baked but not activated: %s"), *Why));
			return false;
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  activated (D8): the shot lay now payloads %s."), *R.CachePath);

		if (!R.Options.bVerifyAfterActivate)
		{
			Finish(true, FString());
			return false;
		}
		R.VerifyResult = TEXT("waiting for the stage actor");
		R.Phase = EBakePhase::AwaitResync;
		R.ResyncWaitStart = FPlatformTime::Seconds();
		BroadcastProgress(R.TakePath, 0.97f, NSLOCTEXT("TheatreGenAnimBaker", "Verifying", "Verifying"));
		return KeepTicking();
	}

	// ---------------------------------------------------------------------------------------------------------------
	if (R.Phase == EBakePhase::AwaitResync)
	{
		AUsdStageActor* StageActor = R.StageActor.Get();
		USkeletalMeshComponent* Target = StageActor ? Cast<USkeletalMeshComponent>(StageActor->GetGeneratedComponent(R.Binding.SkeletonPath)) : nullptr;
		FReadbackVerifySetup Setup;
		Setup.Label = TEXT("GenAnim.Bake verify");
		Setup.CsvDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("bake"));
		Setup.StageActor = StageActor;
		Setup.Target = Target;
		Setup.AnimationPath = R.Binding.AnimationPath;
		Setup.CachePath = R.CachePath;
		Setup.StartTimeCode = R.ShotStartFrame;
		Setup.TimeCodesPerSecond = R.Fps;
		Setup.NumFrames = R.NumFrames;
		Setup.TargetToWorld = R.Cal.TargetToWorld;
		Setup.TargetRootBone = R.Cal.TargetBoneNames.Num() > 0 ? R.Cal.TargetBoneNames[0].ToString() : FString();

		const bool bTimedOut = FPlatformTime::Seconds() - R.ResyncWaitStart > GResyncWaitSeconds;
		const FLogSink Log = &TheatreShotSim::Say;
		if (!CheckReadbackPreconditions(Setup, nullptr))
		{
			if (!bTimedOut)
			{
				return true; // the stage actor has not resynced the character yet
			}
			CheckReadbackPreconditions(Setup, &Log); // once more, loudly, so the FAIL line says what is missing
			R.VerifyResult = FString::Printf(TEXT("FAIL: the stage actor did not compose the cache within %.1fs"), GResyncWaitSeconds);
			R.Warnings.Add(FString::Printf(TEXT("post-bake verify: %s"), *R.VerifyResult));
			Finish(true, FString());
			return false;
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  stage actor resynced %.2fs after activation."), FPlatformTime::Seconds() - R.ResyncWaitStart);
		CheckReadbackPreconditions(Setup, &Log); // the same precondition lines the OW4 run printed

		// Expected per-frame per-bone WORLD poses from the recording: T^-1 * (B_p * W_p), every mapped bone, root included.
		const FSimRun& A = R.Sims[0];
		for (int32 I = 0; I < R.Cal.TargetBoneNames.Num(); ++I)
		{
			if (R.Cal.bMapped.IsValidIndex(I) && R.Cal.bMapped[I])
			{
				Setup.Bones.Add(R.Cal.TargetBoneNames[I]);
			}
		}
		Setup.ExpPos.SetNum(A.Frames.Num());
		Setup.ExpRot.SetNum(A.Frames.Num());
		for (int32 N = 0; N < A.Frames.Num(); ++N)
		{
			for (int32 I = 0; I < R.Cal.TargetBoneNames.Num(); ++I)
			{
				if (R.Cal.bMapped.IsValidIndex(I) && R.Cal.bMapped[I])
				{
					const FTransform W = TheatreGenAnim::ExpectedTargetWorld(R.Cal, A.Frames[N], I);
					Setup.ExpPos[N].Add(W.GetLocation());
					Setup.ExpRot[N].Add(W.GetRotation().GetNormalized());
				}
			}
		}
		TWeakObjectPtr<UTheatreGenAnimBaker> WeakThis(this);
		const TSharedPtr<FTheatreGenAnimBakeRun> ThisRun = Current;
		R.Phase = EBakePhase::Verifying;
		const bool bStarted = StartReadbackVerify(MoveTemp(Setup), Log, [WeakThis, ThisRun](const FReadbackVerifyResult& Result)
		{
			UTheatreGenAnimBaker* Self = WeakThis.Get();
			if (!Self || Self->Run != ThisRun)
			{
				return;
			}
			if (Result.bCompleted)
			{
				Self->Run->VerifyResult = FString::Printf(TEXT("%s (max %.4fcm root %.4fcm rot %.3fdeg, time-offset frames %d, bounds-out %d)"),
					Result.bPass ? TEXT("PASS") : TEXT("FAIL"), Result.MaxErrCm, Result.RootErrCm, Result.MaxRotErrDeg, Result.OffsetFrames, Result.OutOfBounds);
			}
			else if (!Self->Run->VerifyResult.StartsWith(TEXT("cancelled")))
			{
				Self->Run->VerifyResult = FString::Printf(TEXT("ABORTED: %s"), *Result.AbortReason);
			}
			if (!Result.bPass)
			{
				Self->Run->Warnings.Add(FString::Printf(TEXT("post-bake verify: %s"), *Self->Run->VerifyResult));
			}
			Self->Finish(true, FString());
		});
		if (!bStarted)
		{
			R.VerifyResult = TEXT("FAIL: could not start");
			R.Warnings.Add(TEXT("post-bake verify: could not start"));
			Finish(true, FString());
			return false;
		}
		// The verify drives itself from its own ticker; this one is no longer needed.
		return false;
	}

	// Verifying: nothing to do here (the shared verify ticks itself and finishes the bake from its OnDone).
	return false;
}
