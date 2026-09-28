// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// UTheatreGenAnimBaker - the production GenAnimTake bake (doc 53 section 12, Phase E). See the header for the
// pipeline; this file's non-obvious rules, each of which exists because the silent alternative was measured or
// argued to ship wrong output:
//
//   CLOCK. dt = 1 / (fps x 3): 72 Hz at 24 fps (D16(11)), so every 3rd step lands exactly on a stage frame (D7).
//   The FApp switch is process-global; one FFixedStepClock owns it and is restored on every exit path.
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
#include "TheatreGenAnimSettings.h"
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

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimBake, Log, All);

static TAutoConsoleVariable<int32> CVarGenAnimBakeVerifyRootDeterminism(
	TEXT("Theatre.GenAnim.Bake.VerifyRootDeterminism"), 0,
	TEXT("1 = after every bake, solve and simulate the take a SECOND time with a fresh proxy and compare the ROOT ")
	TEXT("trajectory only (pass <= 0.001cm, doc 51 D12/D14; bones are not compared - Chooser randomness is accepted). ")
	TEXT("Doubles the bake time. A fail is a bake WARNING, not an abort: divergence is a defect to investigate."),
	ECVF_Default);

namespace TheatreGenAnimBakerPrivate
{
	using namespace TheatreGenAnimBakeCommon;

	/** HAND-BUMP whenever solve or bake SEMANTICS change: it is the code half of the solver fingerprint (doc 53 section 8.3). */
	static const TCHAR* GCodeVersion = TEXT("genanim-baker/1 2026-09-25");

	constexpr int32 GSubsteps = 3;                  // k (D16(11)): 72 Hz at 24 fps
	constexpr double GPreRollSeconds = 0.5;         // doc 53 section 12.4 (UNVERIFIED that 0.5 s suffices - the ABP state at t=0 is logged)
	constexpr double GSettleSpeedCmS = 0.5;         // doc 53 section 12.6 / the spike's settle threshold
	constexpr double GSettleSeconds = 0.5;          // doc 53 section 12.6, re-expressed in seconds
	constexpr double GMarkToleranceCm = 5.0;        // D13: a STOP / GOAL comes to rest within 5.0cm
	constexpr double GViaArrivalCm = 5.0;           // TheatreNavGroup PumpAuthoredActions, verbatim
	constexpr double GViaStallSpeedCmS = 5.0;       //   "
	constexpr double GViaStallDistCm = 30.0;        //   "
	constexpr double GGoalCrawlCmS = 10.0;          //   "
	constexpr double GDeterminismGateCm = 0.001;    // doc 51 acceptance (D12/D14)
	constexpr double GResyncWaitSeconds = 2.0;      // post-bake verify: wall time to wait for the stage actor to resync
	constexpr double GStallWallSeconds = 15.0;      // no world tick for this long = the editor world is not ticking
	constexpr int32 GSpawnGateMaxFrames = 30;       // frames to wait for the engine loop to pick the fixed step up

	static void Say(ELogVerbosity::Type Verbosity, const FString& Line)
	{
		switch (Verbosity)
		{
		case ELogVerbosity::Error:   UE_LOG(LogTheatreGenAnimBake, Error, TEXT("%s"), *Line); break;
		case ELogVerbosity::Warning: UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("%s"), *Line); break;
		default:                     UE_LOG(LogTheatreGenAnimBake, Log, TEXT("%s"), *Line); break;
		}
	}

	static FString NormalizePath(const FString& In)
	{
		FString P = FPaths::ConvertRelativePathToFull(In);
		FPaths::NormalizeFilename(P);
		FPaths::CollapseRelativeDirectories(P);
		FPaths::RemoveDuplicateSlashes(P);
		return P;
	}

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

		TWeakObjectPtr<ATheatreCharacterProxy> Actor;
		FOffDtCounter OffDt;
		int32 SpawnWaitFrames = 0;
		/** World ticks since spawn (pre-roll included). The baker's own step counter - never GFrameCounter. */
		int32 WorldTicks = 0;
		double LastTickWall = 0.0;
		double WallStart = 0.0;

		// Per RECORD step r (r = 0 is t = 0).
		TArray<FVector> Root;
		TArray<float> SpeedCmS;
		TArray<uint8> Gait;
		TArray<int32> Leg;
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
		bool bDone = false;

		FDelegateHandle PathFinishedHandle;
		TWeakObjectPtr<const USkeletalMesh> RecordedMesh;
		FString AnimClass;
	};

	enum class EBakePhase : uint8
	{
		AwaitSpawn,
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
	float StartActorYawDeg = 0.0f;
	FVector StartFeet = FVector::ZeroVector;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> GroundIgnored;
	TArray<TheatreGenAnimSolver::FMarkInput> SolverMarks;
	double TurnRateDegS = 120.0;

	// ---- clock / timing
	FFixedStepClock Clock;
	double Dt = 0.0;
	int32 PreRollSteps = 0;
	int32 SettleSteps = 0;
	double PredictedSeconds = 0.0;
	double HardCapSeconds = 0.0;
	FString Fingerprint;

	// ---- state machine
	EBakePhase Phase = EBakePhase::AwaitSpawn;
	int32 RunIndex = 0;
	int32 NumRuns = 1;
	TheatreGenAnimBakerPrivate::FSimRun Sims[2];
	FString PendingAbort;      // set from the world tick, acted on from the core ticker
	bool bCommitted = false;   // the write sequence has started: no more cancelling
	FDelegateHandle PostTickHandle;
	FTSTicker::FDelegateHandle TickerHandle;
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

	// ---- cancel-event bindings
	FDelegateHandle MapChangeHandle;
	FDelegateHandle PreBeginPieHandle;
	FDelegateHandle WorldCleanupHandle;
	FDelegateHandle PreExitHandle;
	FDelegateHandle ShotLoadedHandle;
	FDelegateHandle ShotUnloadedHandle;
	/** This bake pushed an undo barrier (popped exactly once, in Finish). */
	bool bUndoBarrierSet = false;
	FDelegateHandle StageChangedHandle;
	FDelegateHandle StageActorDestroyedHandle;
};

// =====================================================================================================================
// Solver fingerprint (doc 53 section 8.1 / 8.3)
// =====================================================================================================================

namespace TheatreGenAnim
{
	FString ComputeSolverFingerprint()
	{
		TArray<FString> Parts;
		Parts.Add(TEXT("genanim-fp/1"));
		Parts.Add(FString::Printf(TEXT("code=%s"), GCodeVersion));
		Parts.Add(FString::Printf(TEXT("engine=%s"), *FEngineVersion::Current().ToString()));

		// THE GAIT PROFILE THE DRIVER ACTUALLY USES (unreal-engineer decision). The brief names "SHA-256 of
		// Saved/TheatreGaitProfile.json", but no loader reads that file: the driver compiles the measured table in
		// (TheatreGaitProfile::GRows, TheatreNavDriverComponent.cpp:39-48) and the JSON is only where the numbers
		// were measured. Hashing the JSON would flag drift when nothing the bake reads changed, and miss a re-cut
		// table that was compiled in. So the fingerprint carries the table values themselves, through the same
		// statics the solver reads. (Also: FPlatformMisc::GetSHA256Signature is unimplemented on Windows - it
		// checkf()s - so there is no engine SHA-256 to reach for without a new module dependency.)
		for (int32 Style = 0; Style < 2; ++Style)
		{
			for (int32 Gait = 0; Gait < 3; ++Gait)
			{
				const UTheatreNavDriverComponent::FGaitProfileRow Row = UTheatreNavDriverComponent::GetMeasuredGaitRow(Gait, Style);
				Parts.Add(FString::Printf(TEXT("gait.%d.%d=%.9g/%.9g/%.9g"), Style, Gait, Row.NominalCruiseCmS, Row.StartAccelCmS2, Row.StopDecelCmS2));
			}
			double RunFrom = 0.0, SprintFrom = 0.0;
			UTheatreNavDriverComponent::GetGaitBandEdgesCmS(Style, RunFrom, SprintFrom);
			Parts.Add(FString::Printf(TEXT("bands.%d=%.9g/%.9g"), Style, RunFrom, SprintFrom));
		}

		// Every Theatre.Nav.* / Theatre.GenAnim.* VARIABLE, sorted by name. Enumerated rather than hand-listed so a CVar
		// added later cannot silently leave old bakes looking fresh; the cost is a spurious soft badge if someone
		// changes one the bake does not read. Excluded: trace/draw/debug/dump/log switches, the group drive's own
		// formation settings (the baker never runs arrive-together pacing, D11(b)) - except the approach decel it
		// does read - and this file's own diagnostic switch.
		TArray<FString> CVarLines;
		auto Visit = [&CVarLines](const TCHAR* Name, IConsoleObject* Object)
		{
			IConsoleVariable* Var = Object ? Object->AsVariable() : nullptr;
			if (!Var)
			{
				return;
			}
			const FString N(Name);
			FString Leaf = N;
			int32 Dot;
			if (N.FindLastChar(TEXT('.'), Dot))
			{
				Leaf = N.Mid(Dot + 1);
			}
			for (const TCHAR* Inert : { TEXT("Trace"), TEXT("Draw"), TEXT("Debug"), TEXT("Dump"), TEXT("Log") })
			{
				if (Leaf.Contains(Inert))
				{
					return;
				}
			}
			if (N.StartsWith(TEXT("Theatre.Nav.Group."), ESearchCase::IgnoreCase)
				&& !N.Equals(TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2"), ESearchCase::IgnoreCase))
			{
				return;
			}
			if (N.Equals(TEXT("Theatre.GenAnim.Bake.VerifyRootDeterminism"), ESearchCase::IgnoreCase))
			{
				return;
			}
			CVarLines.Add(FString::Printf(TEXT("%s=%s"), *N, *Var->GetString()));
		};
		IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda(Visit), TEXT("Theatre.Nav."));
		IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda(Visit), TEXT("Theatre.GenAnim."));
		CVarLines.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
		Parts.Append(CVarLines);

		Parts.Add(FString::Printf(TEXT("substeps=%d"), GSubsteps));
		Parts.Add(FString::Printf(TEXT("preroll=%.9g"), GPreRollSeconds));
		Parts.Add(FString::Printf(TEXT("settle=%.9g/%.9g"), GSettleSpeedCmS, GSettleSeconds));
		Parts.Add(FString::Printf(TEXT("approach=%.9g/%.9g/%.9g/%.9g"), GViaArrivalCm, GViaStallSpeedCmS, GViaStallDistCm, GGoalCrawlCmS));
		Parts.Add(TEXT("turn=inside-hold")); // D16(5) hold mapping

		// The proxy that performs the take: class, mesh, ABP, and the driver tunables that shape its motion.
		const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();
		UClass* ProxyClass = Settings.SimulationProxyClass.Get() ? Settings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
		const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
		const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSkeletalMesh() : nullptr;
		const UTheatreNavDriverComponent* CdoDriver = Cdo ? Cdo->GetNavDriver() : nullptr;
		Parts.Add(FString::Printf(TEXT("proxy=%s"), *ProxyClass->GetPathName()));
		const FString MeshPath = !Settings.SimulationSkeletalMesh.IsNull() ? Settings.SimulationSkeletalMesh.ToSoftObjectPath().ToString()
			: (CdoMesh ? GetPathNameSafe(CdoMesh->GetSkeletalMeshAsset()) : FString(TEXT("None")));
		Parts.Add(FString::Printf(TEXT("mesh=%s"), *MeshPath));
		const UClass* Abp = Settings.SimulationAnimBlueprintClass.Get() ? Settings.SimulationAnimBlueprintClass.Get()
			: (CdoMesh ? CdoMesh->AnimClass.Get() : nullptr);
		Parts.Add(FString::Printf(TEXT("abp=%s"), *GetPathNameSafe(Abp)));
		if (CdoDriver)
		{
			Parts.Add(FString::Printf(TEXT("driver=%.9g/%.9g/%.9g/%.9g/%d/%d/%.9g/%.9g/%d"),
				CdoDriver->AccelerationCmS2, CdoDriver->DecelerationCmS2, CdoDriver->GroundFriction, CdoDriver->TurningBoost,
				CdoDriver->bUseMeasuredGaitProfile ? 1 : 0, CdoDriver->bOrientRotationToMovement ? 1 : 0,
				CdoDriver->TurningRateDegS, CdoDriver->StandingTurnRateDegS, CdoDriver->bResolveGround ? 1 : 0));
		}
		else
		{
			Parts.Add(TEXT("driver=None"));
		}
		return FString::Join(Parts, TEXT(";"));
	}
}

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
	// The doc's "Step * Dt" parenthetical: FSimRun has no field literally named Step. WorldTicks is the
	// baker's own world-tick counter since spawn (pre-roll included) and is the direct analogue - see
	// FSimRun's own comment a few hundred lines below ("World ticks since spawn").
	return Run.IsValid() ? (static_cast<double>(Run->Sims[0].WorldTicks) * Run->Dt) : 0.0;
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
}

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
	const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSkeletalMesh() : nullptr;
	const UTheatreNavDriverComponent* CdoDriver = Cdo ? Cdo->GetNavDriver() : nullptr;
	USkeletalMesh* SourceMesh = Settings.SimulationSkeletalMesh.LoadSynchronous();
	if (!SourceMesh && CdoMesh)
	{
		SourceMesh = CdoMesh->GetSkeletalMeshAsset(); // MakeCharacter(null) keeps the Blueprint's asset
	}
	if (!SourceMesh || !CdoMesh || !CdoDriver)
	{
		OutError = FString::Printf(TEXT("cannot determine the proxy's skeletal mesh / driver (settings SimulationSkeletalMesh / %s CDO)."), *ProxyClass->GetName());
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

	// ---- 3. OWN THE CLOCK. Everything after this point restores it on every exit path.
	if (!R->Clock.Engage(R->Dt))
	{
		OutError = TEXT("could not take FApp's fixed step (another owner engaged it).");
		return false;
	}
	for (FSimRun& S : R->Sims)
	{
		S.OffDt = FOffDtCounter(static_cast<float>(R->Dt));
	}
	R->Phase = EBakePhase::AwaitSpawn;
	R->RunIndex = 0;
	Run = R;
	Run->PostTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &UTheatreGenAnimBaker::OnWorldPostActorTick);
	Run->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreGenAnimBaker::OnCoreTick));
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
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  FApp fixed step now %d @ %.6fs (was %d, %.6fs); spawning on the first frame already on the fixed step."),
		FApp::UseFixedTimeStep() ? 1 : 0, FApp::GetFixedDeltaTime(), Run->Clock.GetPrevUseFixedTimeStep() ? 1 : 0, Run->Clock.GetPrevFixedDeltaTime());
	BroadcastProgress(Run->TakePath, 0.02f, NSLOCTEXT("TheatreGenAnimBaker", "Spawning", "Spawning"));
	return true;
#endif
}

// =====================================================================================================================
// Cancel events
// =====================================================================================================================

void UTheatreGenAnimBaker::BindCancelEvents()
{
	if (!Run.IsValid())
	{
		return;
	}
	TWeakObjectPtr<UTheatreGenAnimBaker> WeakThis(this);
	Run->MapChangeHandle = FEditorDelegates::MapChange.AddLambda([WeakThis](uint32)
	{
		if (UTheatreGenAnimBaker* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("map changed")); }
	});
	Run->PreBeginPieHandle = FEditorDelegates::PreBeginPIE.AddLambda([WeakThis](const bool)
	{
		if (UTheatreGenAnimBaker* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("PIE starting")); }
	});
	Run->WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddLambda([WeakThis](UWorld* World, bool, bool)
	{
		UTheatreGenAnimBaker* Self = WeakThis.Get();
		if (Self && Self->Run.IsValid() && World == Self->Run->World.Get()) { Self->OnCancelEvent(TEXT("editor world cleaned up")); }
	});
	Run->PreExitHandle = FCoreDelegates::OnEnginePreExit.AddLambda([WeakThis]()
	{
		if (UTheatreGenAnimBaker* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("engine exiting")); }
	});
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Run->ShotLoadedHandle = Timeline->OnShotLoaded.AddLambda([WeakThis](UTheatreShots*)
		{
			if (UTheatreGenAnimBaker* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("a shot was loaded")); }
		});
		// Backstop only: the timeline refuses to leave a shot while a bake runs (CanLeaveCurrentShot), so this
		// fires only for a path that bypasses that guard. Scene mode keeps no root reload, so OnStageChanged
		// would never catch the exit on its own.
		Run->ShotUnloadedHandle = Timeline->OnShotUnloaded.AddLambda([WeakThis](UTheatreShots*)
		{
			if (UTheatreGenAnimBaker* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("the shot was exited")); }
		});
	}
	if (AUsdStageActor* StageActor = Run->StageActor.Get())
	{
		Run->StageChangedHandle = StageActor->OnStageChanged.AddLambda([WeakThis]()
		{
			if (UTheatreGenAnimBaker* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("the USD stage changed")); }
		});
		Run->StageActorDestroyedHandle = StageActor->OnActorDestroyed.AddLambda([WeakThis]()
		{
			if (UTheatreGenAnimBaker* Self = WeakThis.Get()) { Self->OnCancelEvent(TEXT("the stage actor was destroyed")); }
		});
	}
}

void UTheatreGenAnimBaker::UnbindCancelEvents()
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
	if (Run->bCommitted)
	{
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s during the write sequence - ignored; cache / record / activation run to completion (doc 53 section 4.4(iii))."), Why);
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
	static void DestroySimProxy(FTheatreGenAnimBakeRun& R, FSimRun& S)
	{
		ATheatreCharacterProxy* Actor = S.Actor.Get();
		if (Actor)
		{
			if (UTheatrePathFollowingComponent* PathFollow = Actor->GetComponentByClass<UTheatrePathFollowingComponent>())
			{
				// Unbound BEFORE the destroy: aborting the move on destruction fires OnRequestFinished.
				PathFollow->OnRequestFinished.Remove(S.PathFinishedHandle);
			}
			if (UTheatreNavDriverComponent* Driver = Actor->GetNavDriver())
			{
				Driver->SetForcedGaitIndex(-1); // OD2: restore classify-from-cruise before the proxy goes away
			}
			if (UWorld* World = R.World.Get())
			{
				World->DestroyActor(Actor);
			}
		}
		S.Actor.Reset();
		S.PathFinishedHandle.Reset();
	}

	/** Restores the clock, unhooks the world tick and destroys every proxy. Idempotent. */
	static void StopSimulation(FTheatreGenAnimBakeRun& R)
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(R.PostTickHandle);
		R.PostTickHandle.Reset();
		for (FSimRun& S : R.Sims)
		{
			DestroySimProxy(R, S);
		}
		if (R.Clock.IsEngaged())
		{
			R.Clock.Restore();
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  fixed time step restored to %d, %.6fs."), R.Clock.GetPrevUseFixedTimeStep() ? 1 : 0, R.Clock.GetPrevFixedDeltaTime());
		}
	}
}

void UTheatreGenAnimBaker::Abort(const FString& Error)
{
	if (!Run.IsValid())
	{
		return;
	}
	check(!Run->bCommitted);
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
	UnbindCancelEvents();
	if (R->bUndoBarrierSet && GEditor && GEditor->Trans)
	{
		GEditor->Trans->RemoveUndoBarrier();
		R->bUndoBarrierSet = false;
	}
	FTSTicker::GetCoreTicker().RemoveTicker(R->TickerHandle); // safe from inside the ticker's own callback: FTSTicker defers removal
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
	/** D16(5)-mapped BeginStandingAction; returns true if an action is now running. */
	static bool BeginMarkAction(FTheatreGenAnimBakeRun& R, FSimRun& S, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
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
				S.Root.Num() > 0 ? (S.Root.Num() - 1) * R.Dt : 0.0, *R.Marks[MarkIndex].Name, Mapped.HoldSeconds, Action.HoldSeconds, TurnSeconds,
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

void UTheatreGenAnimBaker::OnPathFinished(FAIRequestID /*RequestID*/, const FPathFollowingResult& Result)
{
	if (!Run.IsValid() || Run->Phase != EBakePhase::Simulating)
	{
		return;
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[R.RunIndex];
	if (S.bPathFinished)
	{
		return;
	}
	S.bPathFinished = true;
	// Runs inside this world tick (PathFollowing ticks before the driver): the record step it belongs to is the one
	// the coming post-tick will record.
	S.PathFinishedStep = S.WorldTicks - (R.PreRollSteps - 1);
	if (!Result.IsSuccess())
	{
		R.PendingAbort = FString::Printf(TEXT("path following finished without success (%s) at t=%.3fs - the character did not reach the GOAL."),
			*Result.ToString(), S.PathFinishedStep * R.Dt);
		return;
	}
	const int32 GoalMark = R.Marks.Num() - 1;
	S.MarkFireStep[GoalMark] = S.PathFinishedStep;

	// THE GOAL ACTION RUNS AFTER THE FOLLOWER IS DONE, NOT ON PROXIMITY - the group drive's own rule, in the same
	// callback, so the driver begins it within this same tick.
	ATheatreCharacterProxy* Actor = S.Actor.Get();
	UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
	const TArray<FVector>& Planned = S.Solve.Solved.DrivenPoints;
	const FTheatreNavAction& GoalAction = S.Solve.Solved.DrivenActions.Last();
	bool bGoalActionRunning = false;
	if (Driver && !GoalAction.IsNoOp())
	{
		const FVector Approach = Planned.Num() >= 2 ? (Planned.Last() - Planned[Planned.Num() - 2]).GetSafeNormal2D() : FVector::ZeroVector;
		bGoalActionRunning = BeginMarkAction(R, S, Actor, Driver, GoalMark, GoalAction, Approach);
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

void UTheatreGenAnimBaker::OnWorldPostActorTick(UWorld* World, ELevelTick /*TickType*/, float DeltaSeconds)
{
	if (!Run.IsValid() || Run->Phase != EBakePhase::Simulating || World != Run->World.Get() || !Run->PendingAbort.IsEmpty())
	{
		return;
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[R.RunIndex];
	if (S.bDone)
	{
		return;
	}
	ATheatreCharacterProxy* Actor = S.Actor.Get();
	USkeletalMeshComponent* Skel = Actor ? Actor->GetSkeletalMesh() : nullptr;
	UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
	UTheatrePathFollowingComponent* PathFollow = Actor ? Actor->GetComponentByClass<UTheatrePathFollowingComponent>() : nullptr;
	if (!Skel || !Driver || !PathFollow)
	{
		R.PendingAbort = TEXT("the proxy (or its mesh / driver / path following) went away mid-bake.");
		return;
	}
	S.LastTickWall = FPlatformTime::Seconds();

	// STRICT OFF-DT: pre-roll included. The simulation already advanced with this delta - count it and abort.
	if (!S.OffDt.Account(DeltaSeconds))
	{
		R.PendingAbort = FString::Printf(TEXT("off-dt world tick %d (run %d): delta %.6fs != fixed %.6fs - not a fixed-step bake."),
			S.WorldTicks, R.RunIndex, DeltaSeconds, R.Dt);
		return;
	}

	const int32 Tick = S.WorldTicks++;
	const int32 Step = Tick - (R.PreRollSteps - 1); // record step; < 0 = pre-roll, held in place, not recorded
	if (Step < 0)
	{
		return;
	}
	const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
	const TArray<FVector>& Planned = Plan.DrivenPoints;

	// ---- RECORD (every step: driver state; every k-th: the full pose for the cache).
	S.Root.Add(Driver->GetFeetLocation());
	S.SpeedCmS.Add(Driver->GetGroundSpeedCmS());
	S.Gait.Add(Driver->GetGaitIndex());
	S.Leg.Add(S.LastLeg);
	if (S.bCaptureFrames && Step % GSubsteps == 0)
	{
		// Sample n <-> record step k*n, EXACTLY. Asserted, not assumed: a skipped or doubled capture would shift every
		// later frame of the cache in time with nothing else noticing.
		if (S.Frames.Num() != Step / GSubsteps)
		{
			R.PendingAbort = FString::Printf(TEXT("step alignment broken: record step %d would be sample %d but %d samples exist."), Step, Step / GSubsteps, S.Frames.Num());
			return;
		}
		S.Frames.Add(CaptureSourceFrame(*Skel));
		if (Step == 0)
		{
			S.RecordedMesh = Skel->GetSkeletalMeshAsset();
		}
	}

	// ---- t = 0: the take starts. Log the ABP at t = 0 (the pre-roll length is UNVERIFIED), then move.
	if (Step == 0)
	{
		S.AnimClass = GetNameSafe(Skel->GetAnimClass());
		if (S.bCaptureFrames)
		{
			const FTransform Got = Skel->GetComponentTransform();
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

		S.PathFinishedHandle = PathFollow->OnRequestFinished.AddUObject(this, &UTheatreGenAnimBaker::OnPathFinished);
		FString MoveError;
		if (!RequestPolylineMove(Actor, Planned, MoveError))
		{
			R.PendingAbort = MoveError;
			return;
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
			BeginMarkAction(R, S, Actor, Driver, 0, StartAction, FRotator(0.0, R.StartActorYawDeg, 0.0).Vector());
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
				if (!BeginMarkAction(R, S, Actor, Driver, MarkIndex, Plan.DrivenActions[ActionIndex], TravelDirectionInto(Planned, ActionIndex)))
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
		S.bDone = true;
		return;
	}

	// ---- HARD CAP (simulated time) + progress.
	const double SimSeconds = Step * R.Dt;
	if (SimSeconds > R.HardCapSeconds)
	{
		R.PendingAbort = FString::Printf(TEXT("hard cap: %.2fs simulated > 2 x predicted %.2fs + 10s without settling (goal done %d, speed %.2f cm/s)."),
			SimSeconds, R.PredictedSeconds, S.bGoalDone ? 1 : 0, Driver->GetGroundSpeedCmS());
		return;
	}
	const int32 StepsPerSecond = FMath::RoundToInt(1.0 / R.Dt);
	if (Step > 0 && Step % StepsPerSecond == 0)
	{
		const float RunShare = 0.8f / R.NumRuns;
		const float Fraction = 0.05f + RunShare * R.RunIndex + RunShare * FMath::Clamp(static_cast<float>(SimSeconds / (R.PredictedSeconds + GSettleSeconds + 0.5)), 0.0f, 0.99f);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] t=%.0fs leg %d %s speed %.1f cm/s | off-dt %d | %.1fs wall"),
			R.RunIndex, SimSeconds, S.LastLeg, GaitName(Driver->GetGaitIndex()), Driver->GetGroundSpeedCmS(), S.OffDt.Count,
			FPlatformTime::Seconds() - S.WallStart);
		BroadcastProgress(R.TakePath, Fraction, R.RunIndex == 0 ? NSLOCTEXT("TheatreGenAnimBaker", "Simulating", "Simulating")
			: NSLOCTEXT("TheatreGenAnimBaker", "Determinism", "Determinism re-run"));
	}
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
	static bool MeasureMarks(FTheatreGenAnimBakeRun& R, const FSimRun& S, TArray<FMarkMeasure>& Out, FString& OutError)
	{
		const int32 NumMarks = R.Marks.Num();
		const int32 LastStep = S.Root.Num() - 1;
		const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
		Out.SetNum(NumMarks);

		auto RestStepFrom = [&S, LastStep](int32 From, int32 To, const FVector& Mark, int32& OutStep) -> bool
		{
			for (int32 Step = FMath::Max(0, From); Step <= FMath::Min(To, LastStep); ++Step)
			{
				if (S.SpeedCmS[Step] < GSettleSpeedCmS && FVector::Dist2D(S.Root[Step], Mark) <= GMarkToleranceCm)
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
				M.RestDistCm = FVector::Dist2D(S.Root[0], R.Marks[0].Location);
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
					Closest = FMath::Min(Closest, FVector::Dist2D(S.Root[Step], R.Marks[I].Location));
				}
				R.Warnings.Add(FString::Printf(TEXT("mark %s: never came to rest within %.1fcm (closest %.1fcm%s) - D13 not met; arrival taken at t=%.3fs"),
					*R.Marks[I].Name, GMarkToleranceCm, Closest, S.MarkStalled[I] ? TEXT(", reached by stall") : TEXT(""), Arrive * R.Dt));
			}
			M.ArriveStep = Arrive;
			M.LeaveStep = FMath::Max(Arrive, ActionEnd != INDEX_NONE ? ActionEnd : Arrive);
			M.RestDistCm = FVector::Dist2D(S.Root[Arrive], R.Marks[I].Location);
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
				const double D = FVector::Dist2D(S.Root[Step], R.Marks[I].Location);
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

	/** Root-only comparison of the bake and its re-run (D12/D14). */
	static FString CompareRoots(const FSimRun& A, const FSimRun& B, bool& bOutPass)
	{
		const int32 Common = FMath::Min(A.Root.Num(), B.Root.Num());
		double MaxCm = 0.0;
		int32 Worst = 0;
		for (int32 Step = 0; Step < Common; ++Step)
		{
			const double D = FVector::Dist(A.Root[Step], B.Root[Step]);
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
		bOutPass = MaxCm <= GDeterminismGateCm && A.Root.Num() == B.Root.Num() && PA.Num() == PB.Num();
		return FString::Printf(TEXT("root determinism %s: max %.4fcm (gate %.3f) at step %d over %d/%d steps; re-solve %d/%d driven points, max %.4fcm apart"),
			bOutPass ? TEXT("PASS") : TEXT("FAIL"), MaxCm, GDeterminismGateCm, Worst, A.Root.Num(), B.Root.Num(), PA.Num(), PB.Num(), PathDiffCm);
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
	if (R.Phase == EBakePhase::AwaitSpawn || R.Phase == EBakePhase::Simulating)
	{
		FSimRun& S = R.Sims[R.RunIndex];
		const double Now = FPlatformTime::Seconds();

		// The determinism re-run is a DIAGNOSTIC (D12): anything going wrong in it becomes a warning on a bake whose
		// own run already passed every strict check - never an abort of that bake.
		auto AbandonRerun = [&R, &S](const FString& Why)
		{
			R.DeterminismResult = FString::Printf(TEXT("re-run ABANDONED: %s"), *Why);
			R.Warnings.Add(R.DeterminismResult);
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *R.DeterminismResult);
			DestroySimProxy(R, S);
			R.PendingAbort.Reset();
			R.Phase = EBakePhase::Finalize;
		};

		if (!R.PendingAbort.IsEmpty())
		{
			if (R.RunIndex > 0)
			{
				AbandonRerun(R.PendingAbort);
				return true;
			}
			Abort(R.PendingAbort);
			return false;
		}

		if (R.Phase == EBakePhase::AwaitSpawn)
		{
			UWorld* World = R.World.Get();
			if (!World)
			{
				Abort(TEXT("the editor world went away."));
				return false;
			}
			if (!IsCurrentFrameOnFixedStep(R.Dt))
			{
				if (++S.SpawnWaitFrames > GSpawnGateMaxFrames && R.RunIndex > 0)
				{
					AbandonRerun(TEXT("the engine loop left the fixed step between runs"));
					return true;
				}
				if (S.SpawnWaitFrames > GSpawnGateMaxFrames)
				{
					Abort(FString::Printf(TEXT("the engine loop never picked the fixed step up in %d frames (delta %.6fs, want %.6fs) - WITH_FIXED_TIME_STEP_SUPPORT off?"),
						GSpawnGateMaxFrames, FApp::GetDeltaTime(), R.Dt));
					return false;
				}
				return true;
			}
			if (R.RunIndex > 0)
			{
				// "A second solve+sim": the determinism re-run solves again from the same snapshot.
				TheatreGenAnimSolveWorld::SolveOnWorldNavmesh(World, R.SolverMarks, R.StartActorYawDeg, R.TurnRateDegS,
					TheatreGenAnimSolveWorld::ComputeSearchBox(R.SolverMarks), S.Solve);
				FString IndexError;
				if (!S.Solve.bOk || !IndexDrivenMarks(S, IndexError))
				{
					AbandonRerun(FString::Printf(TEXT("the re-solve failed (%s %s%s)"), *S.Solve.FailedStage, *S.Solve.Message, *IndexError));
					return true;
				}
			}
			const int32 NumMarks = R.Marks.Num();
			S.MarkFireStep.Init(INDEX_NONE, NumMarks);
			S.MarkLeaveStep.Init(INDEX_NONE, NumMarks);
			S.MarkStalled.Init(false, NumMarks);

			// Seeded per spawn as every spike does (parity; the ABP's Chooser draws on worker-thread RNG this cannot reach - D14).
			FMath::RandInit(0x7EA7);
			FMath::SRandInit(0x7EA7);
			FProxySpawnParams Spawn;
			Spawn.StartFeet = R.StartFeet;
			Spawn.Rotation = FRotator(0.0, R.StartActorYawDeg, 0.0);
			Spawn.SpeedCmS = S.Solve.Solved.DrivenLegSpeedCmS[1];
			Spawn.GroundIgnored = R.GroundIgnored;
			// Same window the group drive / spikes open around the spawn only: the live ticks run with the flag as it was.
			const bool bPrevAllowScript = GAllowActorScriptExecutionInEditor;
			GAllowActorScriptExecutionInEditor = true;
			FString SpawnError;
			ATheatreCharacterProxy* Actor = SpawnConfiguredProxy(World, Spawn, SpawnError);
			GAllowActorScriptExecutionInEditor = bPrevAllowScript;
			if (!Actor)
			{
				if (R.RunIndex > 0)
				{
					AbandonRerun(FString::Printf(TEXT("proxy %s"), *SpawnError));
					return true;
				}
				Abort(FString::Printf(TEXT("proxy %s"), *SpawnError));
				return false;
			}
			{
				int32 LiveProxies = 0;
				for (TActorIterator<ATheatreCharacterProxy> It(World); It; ++It)
				{
					LiveProxies += IsValid(*It) ? 1 : 0;
				}
				if (LiveProxies != 1)
				{
					S.Actor = Actor; // so the teardown destroys it
					const FString Why = FString::Printf(TEXT("%d character proxies in the world after spawning run %d's (expected exactly 1) - something else spawned one mid-bake"),
						LiveProxies, R.RunIndex);
					if (R.RunIndex > 0)
					{
						AbandonRerun(Why);
						return true;
					}
					Abort(Why);
					return false;
				}
			}
			if (USkeletalMeshComponent* Skel = Actor->GetSkeletalMesh())
			{
				Skel->SetForcedLOD(1); // LOD 0 for the whole run: at LOD > 0 bones outside the LOD's required set are not evaluated
			}
			// The gait of leg 1 from the first tick, so the ABP does not switch gait at t = 0.
			Actor->GetNavDriver()->SetForcedGaitIndex(S.Solve.Solved.DrivenLegGaitIndex[1]);
			S.Actor = Actor;
			S.WallStart = Now;
			S.LastTickWall = Now;
			R.Phase = EBakePhase::Simulating;
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] proxy %s spawned after %d frame(s) waiting for the fixed step; pre-roll %d steps (%.3fs) held in place."),
				R.RunIndex, *Actor->GetName(), S.SpawnWaitFrames, R.PreRollSteps, R.PreRollSteps * R.Dt);
			BroadcastProgress(R.TakePath, 0.05f, NSLOCTEXT("TheatreGenAnimBaker", "PreRoll", "Pre-roll"));
			return true;
		}

		// Simulating.
		if (Now - S.LastTickWall > GStallWallSeconds && R.RunIndex > 0)
		{
			AbandonRerun(FString::Printf(TEXT("the editor world stopped ticking for %.0fs"), GStallWallSeconds));
			return true;
		}
		if (Now - S.LastTickWall > GStallWallSeconds)
		{
			Abort(FString::Printf(TEXT("the editor world has not ticked for %.0fs (minimised / throttled editor?) - run %d had %d record steps."),
				GStallWallSeconds, R.RunIndex, S.Root.Num()));
			return false;
		}
		if (!S.bDone)
		{
			return true;
		}

		// A run completed.
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] done: %d record steps (%.3fs), settle from t=%.3fs, off-dt %d (delta min %.6f max %.6f), %.1fs wall."),
			R.RunIndex, S.Root.Num(), (S.Root.Num() - 1) * R.Dt, S.SettleStartStep * R.Dt, S.OffDt.Count, S.OffDt.MinDelta, S.OffDt.MaxDelta, Now - S.WallStart);
		DestroySimProxy(R, S);
		if (R.RunIndex + 1 < R.NumRuns)
		{
			R.RunIndex = 1;
			R.Phase = EBakePhase::AwaitSpawn; // the clock is still engaged: the next frame is on the fixed step
			return true;
		}
		R.Phase = EBakePhase::Finalize;
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------------
	if (R.Phase == EBakePhase::Finalize)
	{
		// The simulation is over: give the editor its clock back before any file work.
		StopSimulation(R);
		const FSimRun& A = R.Sims[0];

		if (R.NumRuns > 1 && R.Sims[1].bDone)
		{
			bool bPass = false;
			R.DeterminismResult = CompareRoots(A, R.Sims[1], bPass);
			R.Warnings.Add(R.DeterminismResult);
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *R.DeterminismResult);
		}

		// Pre-write checks. Anything failing here writes nothing.
		const int32 NumFrames = A.Frames.Num();
		const int32 LastStep = A.Root.Num() - 1;
		if (NumFrames < 2 || LastStep != (NumFrames - 1) * GSubsteps)
		{
			Abort(FString::Printf(TEXT("frame bookkeeping: %d frames for %d record steps (want steps == 3 x (frames - 1))."), NumFrames, A.Root.Num()));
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
		if (!MeasureMarks(R, A, Measured, MeasureError))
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
		// Section 10: one grep-able line per bake. Both bakes so far arrived ~1 frame early (-1.06f); no
		// hypothesis is adopted here - log, compare across bakes, instrument before theorising.
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("GOALTIMING take=%s measured=%.3fs predicted=%.3fs delta=%.2f frames rest=%.2fcm"),
			*R.TakePath, GoalArrive, GoalPredictedArrive, GoalDeltaFrames, GoalRestCm);

		// Per-step trajectory CSV (Saved/, never the project tree): where a measured-vs-predicted gap came from.
		{
			const FSimRun& B = R.Sims[1];
			FString Csv = TEXT("step,t,feet_x,feet_y,feet_z,speed_cms,gait,leg,b_feet_x,b_feet_y,b_feet_z\n");
			for (int32 Step = 0; Step < A.Root.Num(); ++Step)
			{
				Csv += FString::Printf(TEXT("%d,%.5f,%.4f,%.4f,%.4f,%.4f,%d,%d"), Step, Step * R.Dt, A.Root[Step].X, A.Root[Step].Y, A.Root[Step].Z,
					A.SpeedCmS[Step], static_cast<int32>(A.Gait[Step]), A.Leg[Step]);
				Csv += B.Root.IsValidIndex(Step) ? FString::Printf(TEXT(",%.4f,%.4f,%.4f\n"), B.Root[Step].X, B.Root[Step].Y, B.Root[Step].Z) : FString(TEXT(",,,\n"));
			}
			const FString CsvPath = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("bake"),
				FString::Printf(TEXT("bake-%s.csv"), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));
			FFileHelper::SaveStringToFile(Csv, *CsvPath);
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  per-step trajectory csv -> %s"), *CsvPath);
		}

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
		R.bCommitted = true;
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
		const FLogSink Log = &TheatreGenAnimBakerPrivate::Say;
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
