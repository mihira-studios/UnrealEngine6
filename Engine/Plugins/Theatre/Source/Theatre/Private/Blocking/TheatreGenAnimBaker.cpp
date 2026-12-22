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
//   re-solve, the spawn parameters and every result field are FGenAnimBakeSimClient's hooks (S6). Still here, by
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
//   BEAT PLAYBACK (doc 82). What a character does on arriving at a mark is that mark's QUEUE (FTheatreGenAnimBakeRun::MarkQueues),
//   played in order: an entry ends -> the next one is begun in the same post-tick (no frame of motion between beats) -> the mark is
//   left only when the queue is exhausted. A GenAnim mark's queue is ONE entry, "the solver's action", which is exactly the
//   BeginMarkAction call above - so a GenAnim bake makes the same driver calls in the same order on the same steps as before the
//   queue existed. A Route mark's queue (filled by the Route adapter) is TheatreRouteTiming::BuildPlaySteps' Hold / Turn steps.
//
//   MONTAGE OVERLAY (doc 84, Route only: lookAround). A Montage play step is a standing HOLD (the driver keeps the character on its mark,
//   exactly as for an idle) plus the beat's clip played on the SIM mesh's anim instance, so it starts on the step the hold's timer
//   starts: in the post-tick that begins the step (the driver and the mesh both act from the next tick), or - when the step is begun
//   while the driver is still gliding onto the mark, whose ticks do not run the hold's timer - in the post-tick of the tick the glide
//   ended, at clip position dt (that tick already ran one dt of the hold). Nothing applies the clip's root motion (the proxy has no
//   consumer); the clip was refused at StartRouteBake if its root moves (TheatreBeatClips). The montage's own auto blend-out hands the
//   pose back; the record stores the clip per beat (lead decision 2026-10-13). A GenAnim queue never holds a Montage step.
//
//   ROUTE TAKES (the second take adapter, StartRouteBake / FinalizeRoute). Snapshot = querylib.get_route_take; the beat schedule and
//   the two-pass solve are TheatreRouteTiming's (the preview's functions); every refusal precedes Session->Begin. The range is always
//   the extended one with 0.5 s of ABP warm-up in front of the 5 s pre-roll, and run 0 captures the pre-roll's frames too
//   (SimPreRollStep), so the cache starts 5 s before the shot. At the hard cap an unfinished Route take is CUT OFF and still written
//   (outcome cutOff). Every Route-only branch is keyed on FTheatreGenAnimBakeRun::Kind; a GenAnim run never enters one.
//
//   UPPER BODY (doc 108 stream C, Route only). A take with upper-body items gets a UTheatreUpperBodyDriver on its proxy at spawn; every
//   step (pre-roll included) the post-tick of step k writes TheatreUpperBody::Evaluate(track, (k + 1) x dt, the pose) into it - a pure
//   function of the PLAN's item times, so a re-run and a preview read the same numbers - and plays the track's montage cues (stance
//   poses, actions) in slot UpperBody on the step their start falls in. A take with no items and no perform beat builds nothing, spawns
//   nothing and adds nothing to its fingerprint: every such bake (and every GenAnim bake) is untouched.
//
//   ORDER OF WRITES (doc 53 section 4.4(iii) / D19). Cache path reserved + cache written -> record_gen_anim_bake
//   (writes + saves the genanim file) -> D8 activation (writes + saves lay). Never reordered; a failed activation
//   after a good record is "baked but not activated", never rolled back. Nothing is written before the simulation
//   has succeeded, so a cancelled / aborted / off-dt / timed-out bake leaves no file behind.
// =====================================================================================

#include "Blocking/TheatreGenAnimBaker.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreGenAnimCacheWriter.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteButtons.h"
#include "Blocking/TheatreRouteInStride.h"
#include "Blocking/TheatreRouteMontage.h"
#include "Blocking/TheatreRouteRigRetarget.h"
#include "Blocking/TheatreRoutePreviewLayer.h"
#include "Blocking/TheatreRouteSit.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreRouteTraversal.h"
#include "Blocking/TheatreRouteSyncPlanner.h"
#include "Blocking/TheatreShotSimCommon.h"
#include "Blocking/TheatreShotSimSession.h"
#include "Blocking/TheatreNavAction.h"
#include "Blocking/TheatreUpperBody.h"
#include "AnimationRuntime.h"
#include "Animation/Skeleton.h"
#include "Components/TheatreUpperBodyDriver.h"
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
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "MotionWarpingComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "Systems/TheatreTimeline.h"
#include "Blocking/TheatreRouteKinematic.h"
#include "TheatreAgentActivity.h"
#include "TheatreGenAnimSettings.h"
#include "TheatreGround.h"
#include "TheatreStageSettings.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"
#include "UObject/StrongObjectPtr.h"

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

	/**
	 * One entry of a mark's beat queue (doc 82). Either the solver's own action for the mark (GenAnim: the D16(5)-mapped
	 * BeginMarkAction, fed the action and travel direction its call site has always passed) or one TheatreRouteTiming play step
	 * (Route). A solver-action entry is only ever a queue's SOLE entry: it needs its call site's arguments.
	 */
	struct FMarkQueueEntry
	{
		bool bSolverAction = false;
		TheatreRouteTiming::FPlayStep Step;
		/** Montage steps (Route): the index of the step's playable montage in FTheatreGenAnimBakeRun::OverlayMontages. */
		int32 OverlayIndex = INDEX_NONE;
		/** Doc 95 C4a, PairedMontage steps (Route): the index of the step's takedown clip in FTheatreGenAnimBakeRun::PairPlays. */
		int32 PairIndex = INDEX_NONE;

		static FMarkQueueEntry SolverAction()
		{
			FMarkQueueEntry E;
			E.bSolverAction = true;
			return E;
		}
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
		/** Doc 82: the running entry of R.MarkQueues[ActiveActionMark] (INDEX_NONE = none). The queue is the take's; the cursor is this run's. */
		int32 ActiveQueueEntry = INDEX_NONE;
		bool bPathFinished = false;
		int32 PathFinishedStep = INDEX_NONE;
		bool bGoalDone = false;
		int32 StillSteps = 0;
		int32 SettleStartStep = INDEX_NONE;
		/** B3: the end step the SETTLE predicate alone gives (frame-rounded; the pre-B3 EndStep). */
		int32 SettleEndStep = INDEX_NONE;
		/** The step the run ends at: FShotSimRange::ResolveEndStep of SettleEndStep (legacy: identical to it). */
		int32 EndStep = INDEX_NONE;
		TArray<int32> MarkFireStep;             // STOP: the pump fired its action; GOAL: the follower finished; START: 0
		TArray<int32> MarkLeaveStep;            // the standing action completed (INDEX_NONE = no action)
		TArray<bool> MarkStalled;

		FDelegateHandle PathFinishedHandle;
		TWeakObjectPtr<const USkeletalMesh> RecordedMesh;
		FString AnimClass;

		// ---- Route bakes only (left empty / false on a GenAnim run; PrepareSimRun sizes them for a Route run).
		/** Run 0: the pose samples of the STORED pre-roll - record steps -StoredPreRollSteps, ..., -GSubsteps (one per stage frame
		 *  before the shot). The cache is PreRollFrames + Frames. */
		TArray<TheatreGenAnim::FSourceFrame> PreRollFrames;
		/** Per mark, per beat (plan order): the record step at which the queue reached the beat. INDEX_NONE = not reached. */
		TArray<TArray<int32>> BeatBeginStep;
		/** Per mark: the live actor yaw when its beat queue began (the "arrival yaw" the leave line compares against). */
		TArray<float> MarkQueueYawDeg;
		/**
		 * THE ARRIVAL RULE (2026-10-13), per mark: the record step at whose end the character stands on the mark with its beat queue in
		 * effect - the driver performs the first beat from the next tick, exactly as it does every later beat (a beat dispatched in
		 * post-tick D acts from tick D + 1). The mark's arrive_seconds AND its first beat's begin are this step. When the queue is
		 * dispatched while the driver is still gliding the last cm onto the mark (TickSettleToStop owns those ticks; the beat's timer
		 * has not started), the arrival is the step the glide ends on, resolved later in SimStep (PendingArrivalMark). INDEX_NONE = not
		 * recorded (FinalizeRoute then keeps the rest-rule measurement).
		 */
		TArray<int32> MarkArriveStep;
		/** The mark whose queue was dispatched mid-glide and whose arrival is not resolved yet (INDEX_NONE = none). */
		int32 PendingArrivalMark = INDEX_NONE;
		/** The record step its queue was dispatched on (beats noted at it are re-stamped to the arrival). */
		int32 PendingArrivalFireStep = INDEX_NONE;
		/** Run 0, while a mid-glide queue is dispatched: beat log lines are held (time-less) and printed at the arrival. */
		bool bHoldBeatLog = false;
		TArray<FString> HeldBeatLog;
		/** The sim hit the extended hard cap before the GOAL's queue was done: the take is CUT OFF there and still written. */
		bool bCutOff = false;
		int32 CutOffStep = INDEX_NONE;
		/** PathFollowing's next driven point at the cut (a PASS is reached once the follower is past its last driven point). */
		int32 CutOffNextPathIndex = INDEX_NONE;

		/** Doc 84: one montage overlay as it played on this run (the beat, the montage, and the record steps it started / began blending out /
		 *  ended on; INDEX_NONE = did not happen). */
		struct FOverlayPlay
		{
			int32 Mark = INDEX_NONE;
			int32 Beat = INDEX_NONE;
			int32 Overlay = INDEX_NONE;
			int32 StartStep = INDEX_NONE;
			float StartPosition = 0.0f;
			int32 BlendOutStep = INDEX_NONE;
			int32 EndStep = INDEX_NONE;
			/** The largest weight the ABP's slot gave the clip while it played: 0 = the graph never showed it (a slot the ABP does not
			 *  evaluate would play the montage with no effect and no error - said, never assumed). */
			float MaxSlotWeight = 0.0f;
		};
		TArray<FOverlayPlay> Overlays;
		/** The overlay still playing (index into Overlays), INDEX_NONE = none. */
		int32 ActiveOverlay = INDEX_NONE;
		/** A Montage step begun while the driver was still gliding onto its mark: started when the glide ends (see the file header). */
		int32 DeferredOverlayMark = INDEX_NONE;
		int32 DeferredOverlayBeat = INDEX_NONE;
		int32 DeferredOverlayIndex = INDEX_NONE;

		// ---- Slice X5 (doc 89a): traversals (vault / hurdle / mantle / climb). Sized only for a Route take that PLAYS one
		//      (FTheatreGenAnimBakeRun::Traversals non-empty); every other run leaves them empty and never enters a traversal branch.
		/** The montage player's root-motion consumer and warp adapter for this run's proxy (TheatreRouteMontage, lifted from the spike). */
		TheatreRouteMontage::FRootMotionConsumer Consumer;
		TWeakObjectPtr<UTheatreRouteMontageWarpAdapter> Adapter;
		/** What ApplyStep did on THIS record step (SimSample, before the root is recorded) - SimTraversalStep's hand-back reads it. */
		TheatreRouteMontage::FRootMotionConsumer::FStepOut Applied;
		bool bAppliedThisStep = false;
		/** The traversal whose clip owns the root now (index into R.Traversals), INDEX_NONE = the driver owns it. */
		int32 ActiveTraversal = INDEX_NONE;
		/** The next traversal not yet handed off to (in path order). */
		int32 NextTraversal = 0;
		/** The previous step's remaining distance to NextTraversal's take-off along the walk into it (the hand-off's "no longer
		 *  closing" test); reset at each hand-off. */
		double TakeOffAheadPrevCm = TNumericLimits<double>::Max();
		/** The feet's closest 2D approach to NextTraversal's take-off so far (the plain-words abort when the route ends without it). */
		double ClosestToTakeOffCm = TNumericLimits<double>::Max();
		/** The approach velocity was cleared once the clip had blended in (the spike's entry=approach rule). */
		bool bDriverZeroed = false;
		/** While a clip owns the root the follower's move is aborted on purpose: its OnRequestFinished is not the GOAL. */
		bool bIgnorePathFinished = false;
		/** After a hand-back the drive is re-requested from the landing: PathFollowing index i is driven point i + PathIndexOffset. */
		int32 PathIndexOffset = 0;
		/** The pawn seam (Traversing) is set. */
		bool bSeamSet = false;
		struct FTraversalRun
		{
			int32 HandOffStep = INDEX_NONE;
			int32 HandBackStep = INDEX_NONE;
			double HandOffSpeedCmS = 0.0;
			FVector HandOffFeet = FVector::ZeroVector;
			FVector HandBackFeet = FVector::ZeroVector;
			FString HandBackHow;
			/** BuildWarpTargets' targets with this proxy's engine offsets (ComputeRootTargets at step 0). */
			TArray<TheatreRouteMontage::FWarpTarget> Targets;
			// ---- doc 91 step 5b: a JUMP / DROP (Item.Resolved.bJump) - the arc actually flown (re-solved at the hand-off from the feet
			//      with the planned N: the landing stays exact) and what the owner measured. Untouched for a clip.
			TheatreRouteJump::FJumpPlan JumpFlight;
			bool bJumpLanded = false;
			FVector JumpTouchdownFeet = FVector::ZeroVector;
			double JumpTouchdownVzCmS = 0.0;
			double JumpLandingErrorCm = 0.0;
			int32 JumpContactSteps = 0;
			double JumpMaxContactCm = 0.0;
			int32 JumpGroundMisses = 0;
			// ---- route-baker/10: a jump's RUN-UP - the first step the drive was set to the run-up's top / gait (the speed-up start), and
			//      the ground speed and feet then. Unset for a clip and for a jump without a run-up.
			int32 RunUpStartStep = INDEX_NONE;
			double RunUpStartSpeedCmS = 0.0;
			FVector RunUpStartFeet = FVector::ZeroVector;
			// ---- route-baker/10: its RUN-OFF after the touchdown - the step it ended (back to the leg's gait), the distance it ran off and
			//      the ground speed then, and why it ended. Unset without one.
			int32 RunOffStartStep = INDEX_NONE;
			int32 RunOffEndStep = INDEX_NONE;
			double RunOffEndWalkedCm = 0.0;
			double RunOffEndSpeedCmS = 0.0;
			FString RunOffEndHow;
			/** Route-baker/11: run-off sections played - 1 from the touchdown, + 1 each time it resumed over a PASS mark into a slower leg
			 *  (TheatreRouteJump::RunOffResumesOnLeg). The End fields above are the LAST section's. */
			int32 RunOffSections = 0;
			// ---- 2026-11-11 VAULT-THEN-DROP (Item.Resolved.VaultDrop): the clip handed the root to the fall (the jump owner flies
			//      JumpFlight; bJumpLanded / JumpTouchdown* / JumpLandingErrorCm are the fall's). Unset on every other traversal.
			bool bVaultDropFlying = false;
			int32 VaultDropHandOffStep = INDEX_NONE;
			FVector VaultDropHandOffFeet = FVector::ZeroVector;
			/** The root's last applied clip step / dt at the hand-off (the measured velocity the plan was seeded with, as played). */
			FVector VaultDropClipVelocity = FVector::ZeroVector;
		};
		TArray<FTraversalRun> TraversalRuns;
		/** Doc 91 step 5b: the ballistic root owner of a jump in flight (TheatreRouteJump::FJumpOwner - the spike's PASSED path: seam InAir,
		 *  the arc published to the trajectory predictor, the JustLanded / LandVelocity pulse, the contact guard). One per run; idle
		 *  unless a jump owns the root (S.ActiveTraversal is a jump). */
		TheatreRouteJump::FJumpOwner JumpOwner;
		/** The landing pulse is on (set at touchdown, ended on the NEXT record step - one ABP fetch, the spike's passing value). */
		bool bJumpPulseOn = false;
		int32 JumpPulseStep = INDEX_NONE;
		/** Route-baker/10 (lead 2026-10-23, "Run it off"): the RUN-OFF after a run-up jump's touchdown - the traversal it belongs to
		 *  (INDEX_NONE = none; never set on a GenAnim run), the planned landing speed and decel, the distance walked since the touchdown,
		 *  the last driven point it may head for, and the feet last step. See SimStep's RUN-OFF block. */
		int32 RunOffTraversal = INDEX_NONE;
		double RunOffSpeedCmS = 0.0;
		double RunOffDecelCmS2 = 0.0;
		int32 RunOffGaitIndex = INDEX_NONE;
		double RunOffWalkedCm = 0.0;
		int32 RunOffEndDriven = INDEX_NONE;
		FVector RunOffLastFeet = FVector::ZeroVector;
		/** TheatreRouteJump::RunOffStep's latch: a STOP / GOAL ramp or a take-off cap binds below the run-off curve (the solver's ramp
		 *  branches) - the run-off holds the run-up gait down that ramp until the arrival / hand-off ends it. */
		bool bRunOffOnRamp = false;
		/** The leg's own speed / gait the per-leg block set under the run-off's override, last step (at the touchdown: the walk-on's):
		 *  what an arrival ending the run-off restores (a STOP's beats never run in the forced run-up gait). Gait -1 = unforced. */
		int32 RunOffLegGaitIndex = INDEX_NONE;
		double RunOffLegSpeedCmS = 0.0;
		/** Route-baker/11: a run-off section ended at its leg's cruise with reach left - the run-off is DORMANT (RunOffTraversal kept, the
		 *  leg's own speed / gait drive) until the drive enters a slower leg inside the reach (it resumes there, RunOffResumesOnLeg), leaves
		 *  the reach, arrives at a STOP / GOAL or hands off at a take-off (both just clear it). RunOffSectionLeg: the leg it last saw. */
		bool bRunOffDormant = false;
		int32 RunOffSectionLeg = INDEX_NONE;
		/** Lead ruling 2026-10-13 ("yes, treat landing as arrival"), per mark (Route runs only; EMPTY on a GenAnim run): where a mantle /
		 *  climb mark whose landing is its arrival (FTraversalLeg::bLandingIsArrival) was actually arrived at - the feet at the clip's
		 *  hand-back. The rest rule and the record's rest distance measure from it (MarkArrivalLocation); unset = the authored mark. */
		TArray<TOptional<FVector>> MarkArrivedAtLanding;

		// ---- Doc 95 C4a: paired (takedown) clips. Sized only for a Route take that plays one (FTheatreGenAnimBakeRun::PairPlays
		//      non-empty); every other run leaves them empty / INDEX_NONE and never enters a pair branch.
		struct FPairRun
		{
			/** The record step the queue reached the PairedMontage step (the beat's begin, before any glide deferral). */
			int32 DispatchStep = INDEX_NONE;
			/** THE PINNED-START CONVENTION (TheatreFight::PinFollowerStart): the record step whose post-tick CALLED Montage_Play. The clip
			 *  first advances on the next tick. Recorded as clip_start_seconds = PlayStep x dt. */
			int32 PlayStep = INDEX_NONE;
			FVector StartFeet = FVector::ZeroVector;
			double StartYawDeg = 0.0;
			/** The step the driver took the root back (the montage stopped being active: its blend-out began or it ended). */
			int32 HandBackStep = INDEX_NONE;
			FVector HandBackFeet = FVector::ZeroVector;
			double HandBackYawDeg = 0.0;
			float HandBackPos = -1.0f;
			/** The largest slot weight the ABP gave the clip (0 = the graph never showed it, said - never assumed). */
			float MaxSlotWeight = 0.0f;
			/** Montage-track notifies crossed (begin + end) - the R3 log. */
			int32 NotifyEvents = 0;
			// ---- Doc 95 C4b, attacker: the step its pinned hold began (ready to play), and the start correction planned at the clip start
			//      and how much of it is applied so far (the ABSOLUTE amount - TheatreFight::StartCorrectionFraction's contract).
			int32 ReadyStep = INDEX_NONE;
			bool bHasCorrection = false;
			TheatreFight::FStartCorrection Correction;
			FVector CorrectionAppliedCm = FVector::ZeroVector;
			double CorrectionAppliedYawDeg = 0.0;
			// ---- Doc 95 C5, victim: the step the ragdoll started (INDEX_NONE = it did not), the montage position then, and the sim mesh's
			//      pelvis on the LAST recorded step (the determinism gate's measure, compared against the previous Record of the take).
			int32 RagdollStep = INDEX_NONE;
			float RagdollPos = -1.0f;
			bool bHasPelvis = false;
			FVector PelvisCm = FVector::ZeroVector;
			FQuat PelvisRot = FQuat::Identity;
			// ---- Doc 95 "As built (get-up)", a victim whose pairAfter is getsUp only (FRoutePairPlay::bGetsUp): ONE exit attempt from the
			//      ragdoll at rest (ATheatreCharacterProxy::ExitRagdollToGetUp, the SP2 spike's path), the get-up montage the chooser picked,
			//      the root motion applied while it plays, and its end. Untouched (all defaults) on every other run.
			bool bGetUpExited = false;
			bool bGetUpRefused = false;
			bool bGetUpDone = false;
			/** The exit came from the proxy's settle cap (6 s), not from rest. */
			bool bGetUpAtCap = false;
			/** Record step of the exit (the rest step, or the cap's) and of the montage's end (EndGetUp); the first blend-out step. */
			int32 GetUpExitStep = INDEX_NONE;
			int32 GetUpEndStep = INDEX_NONE;
			int32 GetUpBlendOutStep = INDEX_NONE;
			/** The proxy's RestStep (ragdoll pose ticks since StartRagdoll; INDEX_NONE at the cap). */
			int32 GetUpRestRagdollStep = INDEX_NONE;
			FTheatreGetUpResult GetUp;
			TStrongObjectPtr<UAnimMontage> GetUpMontage;
			/** This step's applied get-up root motion (SimSample applies it, SimPairedStep's seam reads it as a velocity). */
			FVector GetUpStepWorldT = FVector::ZeroVector;
			double GetUpAppliedCm = 0.0;
			double GetUpAppliedYawDeg = 0.0;
			FVector GetUpEndFeet = FVector::ZeroVector;
			double GetUpEndYawDeg = 0.0;
			// ---- Doc 95 "As built (no wait at contact)", attacker: the run-time departure check (once, on leaving the departure stop) and
			//      its hold, and the arrival control on the last leg (steps trimmed, the slowest cruise driven, steps at the floor, the first
			//      step it could not make it while still cruising), and a clip started on step P while still gliding onto the mark.
			bool bDepartureChecked = false;
			int32 LeaveStep = INDEX_NONE;
			int32 DepartureHoldSteps = 0;
			int32 TrimSteps = 0;
			int32 TrimFirstStep = INDEX_NONE;
			double TrimMinCmS = TNumericLimits<double>::Max();
			double TrimLegCruiseCmS = 0.0;
			int32 TrimFloorSteps = 0;
			int32 TrimCannotStep = INDEX_NONE;
			bool bStartedMidGlide = false;
			double MidGlideCm = 0.0;
			// ---- Doc 95 "As built (beats after a get-up)", a victim set to get up with beats after its takedown only
			//      (FRoutePairPlay::AfterGetUpFrom): the queue built from the stood-up pose when the get-up ended (SimPairAfterGetUpStep),
			//      the steps it began / ran out, and the attacker end spot a "face the attacker" turn aimed at. Untouched elsewhere.
			TArray<FMarkQueueEntry> AfterQueue;
			bool bAfterStarted = false;
			bool bAfterDone = false;
			int32 AfterStartStep = INDEX_NONE;
			int32 AfterEndStep = INDEX_NONE;
			FVector AfterStartFeet = FVector::ZeroVector;
			double AfterStartYawDeg = 0.0;
			bool bAfterFacesAttacker = false;
			TheatreFight::FContactPose AfterAttackerEnd;
		};
		TArray<FPairRun> PairRuns;
		/** A PairedMontage step began (the driver holds the character on its mark) and its clip waits to start: the post-tick start block
		 *  plays it once the driver is not gliding onto the mark (index into R.PairPlays; INDEX_NONE = none). */
		int32 PendingPair = INDEX_NONE;
		/** The paired clip that owns the root now (index into R.PairPlays), INDEX_NONE = the driver owns it. */
		int32 ActivePair = INDEX_NONE;
		/** Doc 95 C4b: an attacker standing in its PINNED HOLD (index into R.PairPlays): SimStep's pinned block ends the hold on the
		 *  victim's recorded play step, so the queue's next entry (the clip) starts on exactly that step. INDEX_NONE = none. */
		int32 PinnedPair = INDEX_NONE;
		/** Doc 95 C5: the victim whose ragdoll runs (index into R.PairPlays) - held to the end of the take. INDEX_NONE = none. Doc 95
		 *  "As built (get-up)": kept after a get-up too (the determinism gate's last-step pelvis reads it). */
		int32 RagdollPair = INDEX_NONE;
		/** Doc 95 "As built (get-up)": the victim whose get-up montage owns the root now (index into R.PairPlays). INDEX_NONE = none. */
		int32 GetUpPair = INDEX_NONE;
		/** Doc 95 "As built (beats after a get-up)": the victim whose beats after the get-up are playing now (index into R.PairPlays): its
		 *  mark's queue is FPairRun::AfterQueue instead of R.MarkQueues (QueueOf). INDEX_NONE = none. */
		int32 AfterGetUpPair = INDEX_NONE;

		// ---- Fall v1 (FTheatreGenAnimBakeRun::Fall set only; untouched on every other run). The Fall step's hold keeps the queue entry
		//      (and finishes a glide onto the mark) until SimFallStep starts the ragdoll; it then stays down to the end of the take.
		/** The Fall step began (its hold runs) and the ragdoll waits for the character to stand on the mark. */
		bool bFallPending = false;
		/** The record step the queue reached the Fall step, and the step StartRagdoll was called on (INDEX_NONE = not yet / never). */
		int32 FallDispatchStep = INDEX_NONE;
		int32 FallStep = INDEX_NONE;
		/** At the trigger: feet, yaw, the driver's ground speed and the sim pelvis's speed over the step before (< 0 = no reading). */
		FVector FallStartFeet = FVector::ZeroVector;
		double FallStartYawDeg = 0.0;
		double FallDriverSpeedCmS = 0.0;
		double FallPelvisSpeedCmS = -1.0;
		/** The sim pelvis on the previous step (before the trigger), for FallPelvisSpeedCmS. */
		bool bFallHasPrevPelvis = false;
		FVector FallPrevPelvisCm = FVector::ZeroVector;
		/** The sim pelvis on the LAST recorded step after the trigger - the cross-Record determinism gate's measure (the victim's rule). */
		bool bFallHasPelvis = false;
		FVector FallPelvisCm = FVector::ZeroVector;

		// ---- 2026-11-11 sitOn S3 (FTheatreGenAnimBakeRun::Sit set only; untouched on every other run). The SeatMontage step's hold keeps the
		//      queue entry (and finishes a glide onto the mark) until SimSitStep starts the into clip; the hold ends when the idle loop takes
		//      over (seated = at rest: the GOAL is done and the settle can run - doc 84 section 6 step 8).
		/** The SeatMontage step began; the clip waits for the character to stand on the mark. */
		bool bSitPending = false;
		/** The into clip owns the root (the consumer applies + warps its root motion every step). */
		bool bSitOwnsRoot = false;
		/** The idle loop is playing (seated to the end of the take). */
		bool bSeated = false;
		bool bSitWarpLogged = false;
		int32 SitDispatchStep = INDEX_NONE;
		int32 SitPlayStep = INDEX_NONE;
		int32 SitSeatedStep = INDEX_NONE;
		FVector SitStartFeet = FVector::ZeroVector;
		double SitStartYawDeg = 0.0;
		FTransform SitSentTarget = FTransform::Identity;
		/** Measured at the seated step (for the record warnings and the FinalizeRoute summary). */
		FVector SitSeatedFeet = FVector::ZeroVector;
		double SitSeatedYawDeg = 0.0;
		double SitPelvisOffCm = -1.0;
		double SitContactZ = 0.0;
		bool bSitHasContact = false;
		/** The largest seated root drift from the seated step to the end (the idle loop must hold still). */
		double SitMaxSeatedDriftCm = 0.0;
		FQuat FallPelvisRot = FQuat::Identity;

		// ---- Doc 108 stream C: the upper-body driver (FTheatreGenAnimBakeRun::Upper with a track only; empty / null otherwise).
		TWeakObjectPtr<UTheatreUpperBodyDriver> UpperDriver;
		/** Per cue (FRouteUpperPlay::Cues): its montage was started on this run. */
		TArray<bool> UpperCueIssued;
		/** Per item index: the largest distance the reach envelope moved its hand goal (UPPER_CLAMPED). */
		TMap<int32, double> UpperMaxClampCm;
		/** The largest UpperBody slot weight the ABP gave the cues (0 = the slot is not in the anim graph - said, never assumed). */
		float UpperMaxSlotWeight = 0.0f;
	};

	/** Which take adapter a run belongs to (doc 81: one character baker, two take adapters). */
	enum class ETakeKind : uint8
	{
		GenAnim,
		Route,
	};

	// GRouteCodeVersion and GRouteAbpSettleSeconds live in TheatreShotSimCommon.h now (TheatreShotSim, reached through the using-directive
	// above), so the Route take projection can compute the same Route fingerprint this baker records (2026-10-13).

	enum class EBakePhase : uint8
	{
		/** B2 S6: the session's simulation phases are running (its AwaitSpawn / Simulating - no longer mirrored here; ask
		 *  UTheatreShotSimSession::IsSimulating). Set at StartBake; left in OnSimulationComplete. */
		Simulating,
		Finalize,
		AwaitResync,
		Verifying,
	};

	/** Doc 94 6.3 rule 3: querylib.get_route_take's sync_basis kwarg, {leaderTakeId: {leaderMark: seconds}}. FJsonValueNumber is written
	 *  with %.17g (TJsonPrintPolicy::WriteDouble, CRT snprintf) and parsed by Python's float(): the double round-trips bit for bit. */
	static TSharedRef<FJsonObject> SyncBasisToJson(const TMap<FString, TMap<FString, double>>& Basis)
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		for (const TPair<FString, TMap<FString, double>>& Take : Basis)
		{
			const TSharedRef<FJsonObject> Marks = MakeShared<FJsonObject>();
			for (const TPair<FString, double>& Mark : Take.Value)
			{
				Marks->SetNumberField(Mark.Key, Mark.Value);
			}
			Out->SetObjectField(Take.Key, Marks);
		}
		return Out;
	}

	/** One log-friendly line of a sync basis: "<takeId8> m004=3.208333 m005=..." per leader, "; "-joined. */
	static FString DescribeSyncBasis(const TMap<FString, TMap<FString, double>>& Basis)
	{
		TArray<FString> Parts;
		for (const TPair<FString, TMap<FString, double>>& Take : Basis)
		{
			TArray<FString> Marks;
			for (const TPair<FString, double>& Mark : Take.Value)
			{
				Marks.Add(FString::Printf(TEXT("%s=%.6f"), *Mark.Key, Mark.Value));
			}
			Parts.Add(FString::Printf(TEXT("%s %s"), *Take.Key.Left(8), *FString::Join(Marks, TEXT(" "))));
		}
		return FString::Join(Parts, TEXT("; "));
	}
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
	/** Doc 94 6.3 rule 3 (a Play simulation fed Options.SyncBasis only; empty otherwise): the take projection's input hash when the
	 *  snapshot was taken - the hash WITHOUT the basis (InputHash is the would-be one). The kept result's edit check accepts either. */
	FString ProjectedInputHash;
	FString SnapshotState;
	/** The take's recorded bake:solverFingerprint at the snapshot (empty = no bake record). Only read for the BEGIN line's out-of-date
	 *  check (TheatreGenAnim::CompareSolverFingerprints, the same rule the timeline badge uses); never written anywhere. */
	FString SnapshotBakeFingerprint;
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
	/** Doc 82 beat playback: per mark, what the character plays on arrival, in authored order. The TAKE's (run 0 and the determinism
	 *  re-run play the same beats); filled by the take adapter at StartBake. GenAnim: one FMarkQueueEntry::SolverAction() per mark.
	 *  Route (next slice): TheatreRouteTiming::BuildPlaySteps of each mark's plan, the arrival yaws from TheatreRouteTiming::
	 *  PlanAndSolve (START: StartActorYawDeg) - and a refusal before the session begins when BuildPlaySteps refuses. */
	TArray<TArray<TheatreGenAnimBakerPrivate::FMarkQueueEntry>> MarkQueues;

	// ---- take adapter. GenAnim leaves every field below at its default (StartBake never touches them).
	TheatreGenAnimBakerPrivate::ETakeKind Kind = TheatreGenAnimBakerPrivate::ETakeKind::GenAnim;
	/** Route: the snapshot's route file (refused while dirty), island id / hash (recorded verbatim, never recomputed). */
	FString RouteFile;
	FString IslandId;
	FString IslandHash;
	/** Route: the shot's last frame the extended range is cut for (UTheatreShots::EndFrame == the shot root's endTimeCode). */
	int32 ShotEndFrame = 0;
	/** Route: the final beat plan (TheatreRouteTiming::PlanAndSolve) and the arrival yaw each mark was planned with. */
	TheatreRouteTiming::FTakePlan RoutePlan;
	TArray<TOptional<double>> RouteArrivalYawDeg;
	/** Route: record steps of pre-roll STORED in the cache (5 s) and the cache's first frame (= ShotStartFrame - 5 s). */
	int32 StoredPreRollSteps = 0;
	int32 CacheStartFrame = 0;
	/** Route: the frames written (PreRollFrames + Frames) - the verify's expected poses read these. */
	TArray<TheatreGenAnim::FSourceFrame> RouteCacheFrames;
	/** Route: "complete" | "cutOff" (record_route_bake's outcome). */
	FString Outcome;
	/** Route, doc 84: the playable montage of every Montage play step (FMarkQueueEntry::OverlayIndex), made ONCE at StartRouteBake by
	 *  TheatreBeatClips::LoadPlayable - the same function whose facts timed the beat - and kept alive here (a dynamic montage made from a
	 *  sequence is a transient object). Run 0 and the determinism re-run play the same montages. */
	TArray<TStrongObjectPtr<UAnimMontage>> OverlayMontages;
	TArray<TheatreBeatClips::FClipFacts> OverlayFacts;
	/** Route: the beat clip list's path + md5 at StartRouteBake (the BEGIN line; empty when no beat plays a clip). */
	FString ClipListIdentity;
	/** Route: the box the navmesh is built over - the marks' box grown by the longest run-up (doc 85). Run 0's timing passes share ONE
	 *  navmesh built over it; the determinism re-run rebuilds over the SAME box (so it still checks that the build is deterministic). */
	FBox RouteSearchBox = FBox(ForceInit);

	/** Slice X5: one traversal the bake PLAYS - a USED item of TheatreRouteTraversal::SolveRouteTake (the preview's planner), with the
	 *  montage that plays and the player's reads of it, made ONCE at StartRouteBake (run 0 and the determinism re-run play the same). */
	struct FRouteTraversalPlay
	{
		TheatreRouteTraversal::FTakeTraversal Item;
		/** The planner's decision string for the mark (FRouteSolveResult::MarkDecisions) - recorded and fingerprinted. */
		FString Decision;
		/** The solver's piece (take-off / crossing / landing times, the driven indices of T and L) - the preview's numbers. */
		TheatreGenAnimSolver::FTraversalPieceResult Piece;
		/** An automatic climb / mantle's rise (the detector's: surface - nearest walkable point); unset for a stored event. */
		TOptional<double> RiseCm;
		TStrongObjectPtr<UAnimMontage> Montage;
		TheatreBeatClips::FClipFacts ClipFacts;
		TheatreRouteMontage::FMontageFacts Facts;
		TheatreRouteMontage::FRootTrackFacts Track;
		TheatreRouteMontage::FTraversalLedges Ledges;
		/** BuildWarpTargets from the ledges (engine offsets are per proxy: FSimRun::FTraversalRun::Targets). */
		TArray<TheatreRouteMontage::FWarpTarget> Targets;
		TheatreRouteMontage::FBackFloorInfo BackFloor;
	};
	TArray<FRouteTraversalPlay> Traversals;
	/** Slice X5: what the final solve was built / solved with (the determinism re-run rebuilds and re-solves with exactly these; both
	 *  empty for a take with no traversal, which keeps the pre-X5 re-run call). */
	TArray<FVector> RouteExtraAnchors;
	TArray<TheatreGenAnimSolveWorld::FTraversalLeg> RouteTraversalLegs;
	/** Doc 91 step 3: per mark, the leg into it is a straight walk on a small top (FRouteSolveResult::StraightLegInto) - all false (or
	 *  empty) on every take without one, which keeps the pre-91 re-run call. */
	TArray<bool> RouteStraightLegInto;
	/** Doc 95 (arrive facing): the takedown attacker's implicit approach point the final solve paths through (FRouteSolveRequest::
	 *  Approaches) - the determinism re-run repeats it. EMPTY on every other take, which keeps the re-run call it always had. */
	TArray<TheatreGenAnimSolveWorld::FLegApproach> RouteApproaches;
	/** Slice X5: per mark, the planner's decision ("none" or the decision string) - the record's and the fingerprint's. */
	TArray<FString> RouteMarkDecisions;
	/** Doc 94 S6: one row per "Arrive with" mark this bake re-timed, from the SNAPSHOT (the leader's recorded arrival is the very number
	 *  the follower's input hash carries). EMPTY for an unsynced take - then no path below changes (fingerprint, record call, log). */
	struct FRouteSyncBake
	{
		int32 MarkIndex = INDEX_NONE;
		FString MarkName;
		FString LeaderCharacter;
		FString LeaderMark;
		double LeaderArriveSeconds = 0.0;
		double TargetSeconds = 0.0;
	};
	TArray<FRouteSyncBake> RouteSyncs;
	/** Doc 95 C4a: one paired (takedown) clip the bake PLAYS - the catalogue entry + its facts, resolved ONCE at StartRouteBake by the very
	 *  resolver that timed the beat (TheatreFightPairs), and the montage player's reads of this role's montage (run 0 and the determinism
	 *  re-run play the same). The consumer keeps pointers into Montage: never resized after StartRouteBake. EMPTY on every take without a
	 *  paired beat - then no path below changes (spawn, consumer, fingerprint, record call, log). */
	struct FRoutePairPlay
	{
		int32 MarkIndex = INDEX_NONE;
		int32 BeatIndex = INDEX_NONE;
		FString BeatName;
		FString Role;            // victim (C4a) | attacker (C4b)
		TheatreFightPairs::FPairFacts Facts;
		/** THIS ROLE's montage, as the player reads it (TheatreRouteMontage::ReadMontageFacts; holds the montage alive). */
		TheatreRouteMontage::FMontageFacts Montage;
		/** THIS ROLE's clip facts (TheatreBeatClips::LoadPlayable, the facts that timed the beat). */
		TheatreBeatClips::FClipFacts Clip;
		// ---- Doc 95 C4b, ATTACKER only: what it aims at, from the victim's RECORDING (never its plan).
		/** The victim's recorded clip_start_seconds and its record step (TheatreFight::SecondsToStep): the attacker calls Montage_Play on
		 *  exactly that step (TheatreFight::PinFollowerStart's convention). */
		double LeaderClipStartSeconds = 0.0;
		int32 LeaderPlayStep = INDEX_NONE;
		/** The victim's recorded clip-start pose, and the attacker pose it derives (TheatreFight::AttackerPoseFromVictim, this facts' offset). */
		TheatreFight::FContactPose LeaderPose;
		TheatreFight::FContactPose Target;
		FString LeaderName;
		/** "record" | "sync_basis" (a Play batch's kept victim simulation). */
		FString LeaderSource;
		/** The plan's LAST-RESORT stand at the contact spot after the turn (0 normally - doc 95 "As built (no wait at contact)"), for the log. */
		double PlannedWaitSeconds = 0.0;
		// ---- Doc 95 "As built (no wait at contact)", ATTACKER only: the arrival control (SimStep) and the run-time departure hold.
		/** The step the attacker should be READY on (turn done): the victim's play step - TheatreFight::GArrivalTargetMarginSteps. */
		int32 TargetReadyStep = INDEX_NONE;
		/** The step it should ARRIVE on (stand on its contact mark): TargetReadyStep - the beat's offset - the planned turn, in steps. */
		int32 TargetArriveStep = INDEX_NONE;
		/** The planned seconds from leaving the departure stop to READY (the final plan), and that stop (INDEX_NONE = no stop can wait). */
		double PlannedReadyAfterLeaveSeconds = 0.0;
		int32 DepartureStopIndex = INDEX_NONE;
		/** The planned departure delay (already in the plan's hold / elastic idle at DepartureStopIndex) and how it is stood. */
		double PlannedDepartureDelaySeconds = 0.0;
		bool bDepartureElastic = false;
		/** The trim: floor (GArrivalTrimFloorFrac x the walk cruise), how much later the final leg can arrive at it, the planned early margin. */
		double TrimFloorCmS = 0.0;
		double TrimCapacitySeconds = 0.0;
		double PlannedTrimSeconds = 0.0;
		/** The final plan's leave time of the departure stop and arrival at the contact mark (shot seconds), for the PAIR ARRIVAL line. */
		double PlannedLeaveSeconds = 0.0;
		double PlannedArriveSeconds = 0.0;
		double PlannedTurnSeconds = 0.0;
		// ---- Doc 95 C5, VICTIM only (lead Q1 "Build ragdoll"): the ragdoll at the victim's trigger, held to the end of the take.
		bool bRagdoll = false;
		/** The trigger (montage time in NotifyTimeSec): the clip's own BP_AnimNotify_TriggerRagdoll, else the first hit. */
		FTheatreRagdollTrigger Ragdoll;
		/** "notify" | "first hit". */
		FString RagdollFrom;
		/** Doc 95 "As built (get-up)" (lead 2026-10-26: "go ahead, stays down as default."): the victim's pairAfter is getsUp - after the
		 *  ragdoll comes to rest it gets up (the SP2 spike's exit) and holds standing where it got up. Only with bRagdoll. False = C5. */
		bool bGetsUp = false;
		// ---- Doc 95 "As built (beats after a get-up)", VICTIM set to get up only: the beats after the takedown on its mark
		//      (FMarkPlan::AfterGetUpFrom ..), played once the get-up ends from the stood-up pose, then it holds. INDEX_NONE = none.
		int32 AfterGetUpFrom = INDEX_NONE;
		/** The mark's timing input (its beats as parsed): what TheatreRouteTiming::BuildAfterGetUpSteps re-plans from the stood-up yaw. */
		TheatreRouteTiming::FMarkInput AfterGetUpMark;
		/** The tail turns whose target is the tied attacker (indices into AfterGetUpMark.Beats): they face its END spot
		 *  (TheatreFightPairs::AttackerEndPose), never its take. */
		TArray<int32> AfterFaceAttackerBeats;
		FString AfterFaceAttackerName;
		/** The tail's look-around clips, in step order -> R.OverlayMontages (loaded at the start, as every look-around). */
		TArray<int32> AfterOverlayIndices;
		/** The timing options the main queue was planned with (turn rate, clip resolver): the tail is re-planned with the same ones. */
		TheatreRouteTiming::FOptions AfterGetUpOptions;
	};
	TArray<FRoutePairPlay> PairPlays;
	/** Fall v1 (stays down, 2026-11-11): the GOAL's last beat is a fall - its Fall play step starts the ragdoll (no clip). MarkIndex
	 *  INDEX_NONE on every take without one: then no path below changes (spawn, sim step, settle, fingerprint, record call, log).
	 *  A PARALLEL record, NOT an FRoutePairPlay with an empty clip and a "solo" flag (MY call): PairPlays.Num() > 0 switches on the montage
	 *  consumer at spawn, its drain in every step, the arrival trim, the PAIR STEP0 line and the ";pair=" fingerprint part - a solo entry
	 *  would have to be excluded from every one of those, and a miss there would move a takedown's bake. The fall reuses the victim's
	 *  ragdoll CALLS (CaptureRagdollPrevPose, StartRagdoll, the hold end), never its state. */
	struct FRouteFallPlay
	{
		int32 MarkIndex = INDEX_NONE;
		int32 BeatIndex = INDEX_NONE;
		FString BeatName;
		bool IsSet() const { return MarkIndex != INDEX_NONE; }
	};
	FRouteFallPlay Fall;
	/** 2026-11-11 (choreoGRAPH sitOn, S3): the GOAL's last beat is a sit - walk to the derived approach point, turn, the bench `into` clip
	 *  warped onto the seat, then the seated idle loop to the end of the take. Plan.MarkIndex INDEX_NONE on every take without one: then no
	 *  path below changes (spawn, sim step, settle, fingerprint, record call, log). A PARALLEL record like the fall (MY call, the fall's
	 *  reasoning): PairPlays.Num() > 0 / Traversals.Num() > 0 switch on paths a sit must not take. */
	struct FRouteSitPlay
	{
		TheatreRouteSit::FSitPlan Plan;
		/** The montages that play (stable addresses: the root-motion consumer keeps a pointer to the facts it plays). */
		TheatreRouteMontage::FMontageFacts IntoFacts;
		TheatreRouteMontage::FMontageFacts IdleFacts;
		bool IsSet() const { return Plan.IsSet(); }
	};
	FRouteSitPlay Sit;
	/** Doc 108 stream C: the take's upper-body track and perform beats - made ONCE at StartRouteBake (PrepareRouteUpperBody). NULL for a
	 *  take with neither: then nothing below runs and the fingerprint has no ";upper=" part. Track is null for a take with perform beats
	 *  only (they play through the mark queue, as look-arounds). */
	struct FRouteUpperPlay
	{
		TheatreUpperBody::FClipRefs Refs;
		FString UpperClipsMd5;
		TSharedPtr<const TheatreUpperBody::FTrack> Track;
		TArray<TheatreUpperBody::FCue> Cues;
		/** Per cue: the montage that plays it (a dynamic montage in UpperBody, made by TheatreBeatClips::MakeSlotMontage). */
		TArray<TStrongObjectPtr<UAnimMontage>> CueMontages;
	};
	TSharedPtr<FRouteUpperPlay> Upper;
	/** A ONE-mark STANDING take (TheatreRouteTiming::IsStandingTakeJson, 2026-11-11): START with no beats, only in-place beats, or the
	 *  standing takedown victim (doc 95, the first case). Nothing moves, so there is no navmesh, no solve and no path request: the run
	 *  stands at START and plays START's queue. False for every other take. */
	bool bStandingTake = false;
	/** 2026-11-11 "already down": the take's fall (Fall) is START's only beat, set to already down - the run's queue begins at DepartStep
	 *  (TheatreRouteTiming::AlreadyDownStartStep, inside the stored pre-roll) and the ragdoll starts there. False on every other take. */
	bool bFallAlreadyDown = false;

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
	/** B3: Theatre.GenAnim.Bake.LegacyRange, read ONCE at StartBake (a CVar flipped mid-bake must not change a run). */
	bool bLegacyRange = true;
	/** B3: the shot's last frame in record time (extended range only; 0 under the legacy range). */
	double LastSeconds = 0.0;
	FShotSimRange Range;
	FShotSimRangeSteps RangeSteps;
	/** B3 / Q11: the last mark is a walk-on (a pass-through the post-roll keeps walking past): excluded from the settle test.
	 *  GenAnim marks carry no endBehavior (START / PASS / STOP / GOAL only), so this is always false until Route C2 feeds it. */
	bool bWalkOn = false;
	FString Fingerprint;

	// ---- Doc 103 (Route only; a GenAnim run and every Route take without either feature keep the defaults, and nothing reads them).
	/** PRE-SHOT START: the shot second START is left at (<= 0, snapped to Dt) and the record step the move is issued on (<= 0). A
	 *  negative step is inside the stored pre-roll: SimPreRollStep runs SimStep from it on. */
	double PreShotStartSec = 0.0;
	int32 DepartStep = 0;
	/** TURN ON ARRIVAL: one per mark whose first beat turns while arriving (its plan's lead > 0). */
	struct FArrivalTurn
	{
		int32 MarkIndex = INDEX_NONE;
		/** Shot seconds: the planned arrival minus the lead (the offset starts growing here). */
		double WindowStartSec = 0.0;
		double LeadSec = 0.0;
		/** The beat's whole turn (signed degrees) and its standing time at the rate (|turn| / rate). */
		double TotalTurnDeg = 0.0;
		double TurnSec = 0.0;
	};
	TArray<FArrivalTurn> ArrivalTurns;
	/** Doc 103 review: run 0's solves were re-timed by TheatreGenAnimSolver::ApplyStopRampAcrossPass (FRouteSolveResult); the re-run too. */
	bool bStopRampAcrossPass = false;
	/** Doc 129 ("Loosen a group", Route only): the take's pace - run 0's solves ran on the paced gait table, so the determinism re-run does
	 *  too. Unset on every take without a pace (and on GenAnim): the measured table, untouched. */
	TOptional<double> RoutePacePercent;
	/** Doc 129: the take CARRIES a Loose value (TheatreRouteTiming::FLooseValues::bCarried) - the fingerprint's ";loose=" rule. */
	bool bRouteLoose = false;
	/** B5 (2026-12-14): the snapshot's `rig` is "converted" - the cache is written through the character's own retarget
	 *  (TheatreRouteRig) and the fingerprint carries ";rig=" (TheatreGenAnim::WithRouteRigPart). */
	bool bRouteRig = false;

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

/**
 * Doc 92: one Route take's CAPTURE (what FinalizeRoute measured, everything CommitRouteResult reads), plus - for a kept simulate-only
 * result (the bar's Play) - where the preview plays from. A bake builds it and commits it at once; a Play keeps it; Record commits a
 * kept one that still matches (CommitKept) instead of simulating again.
 */
struct FTheatreRoutePreviewKept
{
	FString TakePath;
	FString StagePath;
	FString ShotId;
	TWeakObjectPtr<UTheatreShots> Shot;
	TWeakObjectPtr<AUsdStageActor> StageActor;
	FString CharacterPath;
	TheatreGenAnim::FBindingInfo Binding;
	TheatreGenAnim::FCalibration Cal;

	// ---- where it plays from
	FString ScratchPath;
	FString ScratchMd5;
	FString SessionLayerId;
	/** The PLAYBACK line's verdict: USD composes the leaf from the scratch file AND the stage actor saw the change. */
	bool bPlaybackGo = false;

	// ---- the snapshot / capture (the commit half's inputs, verbatim)
	FString InputHash;
	/** Doc 94 6.3 rule 3: simulated against kept leaders (SyncBasis non-empty) - InputHash is the WOULD-BE hash (what the take hashes once
	 *  those leaders are recorded as watched) and this is the projection's hash at the snapshot (the leaders' old recordings). Empty
	 *  otherwise. HandlePreviewProjectionChanged drops the kept result only when the projection matches neither. */
	FString ProjectedInputHash;
	TMap<FString, TMap<FString, double>> SyncBasis;
	FString IslandId;
	FString IslandHash;
	FString Fingerprint;
	/** What the fingerprint was computed with (ComputeRouteSolverFingerprintWithTraversals), so reuse recomputes the same string. */
	bool bFingerprintWithBeatClipList = false;
	bool bFingerprintWithTraversalClips = false;
	TArray<FString> FingerprintTraversalDecisions;
	/** Doc 94 S6: the fingerprint carries ";sync=" (TheatreGenAnim::WithRouteSyncPart) - reuse recomputes the same string. */
	bool bFingerprintWithSync = false;
	/** Doc 95 C4a: the fingerprint carries ";pair=...;pairs=<md5>" (TheatreGenAnim::WithRoutePairsPart) - reuse recomputes the same
	 *  string, so a catalogue edit between Play and Record refuses the reuse. */
	bool bFingerprintWithPairs = false;
	/** Doc 95 "As built (get-up)": the fingerprint carries ";getup=<GRouteGetUpCodeVersion>" (TheatreGenAnim::WithRouteGetUpPart). */
	bool bFingerprintWithGetUp = false;
	/** Doc 103: the fingerprint carries ";stride=<GRouteStrideCodeVersion>" (TheatreGenAnim::WithRouteStridePart). */
	bool bFingerprintWithStride = false;
	/** Doc 108: the fingerprint carries ";upper=...;upperclips=<md5>" - reuse recomputes the md5 from these refs (a catalogue edit between
	 *  Play and Record refuses the reuse). */
	bool bFingerprintWithUpper = false;
	TheatreUpperBody::FClipRefs UpperRefs;
	/** Fall v1: the fingerprint carries ";fall=<GRouteFallCodeVersion>" (TheatreGenAnim::WithRouteFallPart). */
	bool bFingerprintWithFall = false;
	/** 2026-11-11: the fingerprint carries ";vaultdrop=<GRouteVaultDropCodeVersion>" (TheatreGenAnim::WithRouteVaultDropPart). */
	bool bFingerprintWithVaultDrop = false;
	/** 2026-11-11 (sitOn S3): the fingerprint carries ";sit=<SitFingerprintValue>" (TheatreGenAnim::WithRouteSitPart); the value the bake
	 *  printed (the reuse check recomputes it from the CURRENT bench catalogue, so a catalogue edit between Play and Record refuses the reuse). */
	bool bFingerprintWithSit = false;
	FString SitFingerprintValue;
	/** Doc 129: the fingerprint carries ";loose=<GRouteLooseCodeVersion>" (TheatreGenAnim::WithRouteLoosePart), outermost. */
	bool bFingerprintWithLoose = false;
	/** B5: a converted character - the fingerprint carries ";rig=" (outermost) AND the cache is written through its own retarget. */
	bool bFingerprintWithRig = false;
	int32 ShotStartFrame = 0;
	int32 ShotEndFrame = 0;
	int32 CacheStartFrame = 0;
	int32 NumFrames = 0;
	/** Frames of RouteCacheFrames stored before the shot's first frame (the 5 s pre-roll). */
	int32 NumPreRollFrames = 0;
	double Fps = 0.0;
	/** The take's route file: a commit is refused while it has unsaved edits (an open agent proposal), as StartRouteBake refuses. */
	FString RouteFile;
	FString Outcome;
	/** < 0 = a complete take. */
	double CutOffSeconds = -1.0;
	TArray<TheatreGenAnim::FSourceFrame> RouteCacheFrames;
	TArray<TSharedPtr<FJsonValue>> Timings;
	TArray<TSharedPtr<FJsonValue>> TraversalRows;
	/** Doc 94 S6: record_route_bake's sync_basis - [{mark, leader_arrive_seconds}] per re-timed mark; empty = not sent (pre-S6 call). */
	TArray<TSharedPtr<FJsonValue>> SyncBasisRows;
	TArray<FString> Warnings;

	bool bDiscarded = false;
};

/** Doc 92 P4: what CommitRouteResult did (it never calls Finish - its caller does, from these). */
struct FTheatreRouteCommitOutcome
{
	/** The reserved artifact (empty when the reservation failed or was refused). */
	FString CachePath;
	/** record_route_bake succeeded: the take now has this bake on record (written and saved). */
	bool bRecorded = false;
	bool bActivated = false;
	/** "<projected state> (island bake <id>)", as the END line prints it. */
	FString RecordState;
	/** Before a record: why nothing was recorded. After one: why it was not activated ("baked but not activated: ..."). */
	FString Error;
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

	/** 2026-11-11 (vault-then-drop): a traversal this bake plays as a clip handing the root to a fall (Item.Resolved.VaultDrop, valid). */
	static bool IsVaultDropPlay(const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P)
	{
		return !P.Item.Resolved.bJump && P.Item.Resolved.VaultDrop.bVaultDrop && P.Item.Resolved.VaultDrop.bValid;
	}

	/** Doc 91 step 5b + 2026-11-11: the jump owner flies the root this step - a jump / drop, or a vault-then-drop's fall after its clip
	 *  let go. False for every clip that owns the root (and for a vault-then-drop while its clip still plays). */
	static bool FlightOwnsRoot(const FTheatreGenAnimBakeRun& R, const FSimRun& S)
	{
		if (S.ActiveTraversal == INDEX_NONE || !R.Traversals.IsValidIndex(S.ActiveTraversal))
		{
			return false;
		}
		return R.Traversals[S.ActiveTraversal].Item.Resolved.bJump
			|| (S.TraversalRuns.IsValidIndex(S.ActiveTraversal) && S.TraversalRuns[S.ActiveTraversal].bVaultDropFlying);
	}

	/** The flight's planned landing: the jump's, or (2026-11-11) a vault-then-drop's fall. */
	static FVector PlannedFlightLanding(const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P)
	{
		return P.Item.Resolved.bJump ? P.Item.Resolved.Jump.Landing : P.Item.Resolved.VaultDrop.Landing;
	}

	/** Log / warning words for what flew: "jump" | "drop" | "vault-then-drop". */
	static FString FlightClassName(const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P)
	{
		return P.Item.Resolved.bJump ? FString(TheatreRouteJump::JumpClassName(P.Item.Resolved.Jump))
			: FString::Printf(TEXT("%s-then-drop"), TheatreRouteCrossing::TraversalClassName(P.Item.Resolved.Geometry.Class));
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

// ---- Route bakes (the second take adapter). Console + StartRouteBake (the tray's Record) only: no agent path (doc 80 R3).

static void RouteBakeCommand(const TArray<FString>& Args)
{
	if (Args.Num() < 1)
	{
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("Usage: Theatre.Route.Bake <take_path> [verify]   (take path: /world/{scope}/takes/{slotKey}/rt_<8hex>)"));
		return;
	}
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (!Baker)
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("Theatre.Route.Bake: no UTheatreGenAnimBaker editor subsystem."));
		return;
	}
	FTheatreGenAnimBakeOptions Options;
	Options.bVerifyAfterActivate = Args.IsValidIndex(1) && Args[1].Equals(TEXT("verify"), ESearchCase::IgnoreCase);
	if (Args.IsValidIndex(1) && !Options.bVerifyAfterActivate)
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("Theatre.Route.Bake: second argument must be 'verify' or absent, got '%s'."), *Args[1]);
		return;
	}
	FString Error;
	if (!Baker->StartRouteBake(Args[0], Options, Error))
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("=== Route.Bake REFUSED: %s ==="), *Error);
	}
}

static void RouteBakeCancelCommand(const TArray<FString>& /*Args*/)
{
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (!Baker || !Baker->IsBaking())
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Theatre.Route.Bake.Cancel: no bake is running."));
		return;
	}
	if (Baker->IsRouteBatchOpen())
	{
		Baker->CancelRouteBatch(); // doc 92: the bar's batch - stops its running take and the rest of the queue
		return;
	}
	if (!Baker->IsBakingRoute())
	{
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("Theatre.Route.Bake.Cancel: the running bake is a GenAnim take's (%s) - Theatre.GenAnim.Bake.Cancel stops it."), *Baker->GetActiveTakePath());
		return;
	}
	Baker->CancelBake();
}

static FAutoConsoleCommand GRouteBakeCmd(
	TEXT("Theatre.Route.Bake"),
	TEXT("Bake a CHARACTER Route take: solve, play its beats in authored order on the fixed 72 Hz step, store the 5 s before the shot ")
	TEXT("too, write the cache, record the bake, activate it. WRITES the take's artifact + route/bakes files + the shot lay. ")
	TEXT("Usage: Theatre.Route.Bake <take_path> [verify]"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RouteBakeCommand));

static FAutoConsoleCommand GRouteBakeCancelCmd(
	TEXT("Theatre.Route.Bake.Cancel"),
	TEXT("Cancel the running Theatre.Route.Bake. Before the cache write nothing is written; during the post-bake verify only the verify stops."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RouteBakeCancelCommand));

// =====================================================================================================================
// Subsystem lifecycle
// =====================================================================================================================

void UTheatreGenAnimBaker::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// B2 S2/S3 (doc 76 section 7): the shot-sim session must exist before the baker - since S3 it owns every bake's
	// clock, hooks, cancel bindings and undo barrier. (Deinitialize order is NOT guaranteed by this; see the session.)
	Collection.InitializeDependency<UTheatreShotSimSession>();
	// Doc 92 P5: Play previews never outlive the editor session - nothing can hold a scratch crate open yet, so the folder is emptied.
	{
		FString SweepResult;
		TheatreRoutePreview::SweepScratchRoot(SweepResult);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Preview start-up sweep: %s"), *SweepResult);
	}
}

void UTheatreGenAnimBaker::Deinitialize()
{
	if (Batch.bOpen)
	{
		CancelRouteBatch(); // doc 92 P3; stops the running take below too
		// Review fix 11: a take whose write is COMMITTED runs to its end (the cancel was refused) - it is not "cancelled". Its item says
		// what is known: recorded, activation not confirmed (the editor is going away before the verify).
		const UTheatreShotSimSession* Session = Run.IsValid() ? Run->Session.Get() : nullptr;
		if (Session && Session->IsCommitted() && Batch.Items.IsValidIndex(Batch.Current)
			&& Batch.Items[Batch.Current].State == ETheatreRouteBatchItemState::Running)
		{
			Batch.Items[Batch.Current].State = ETheatreRouteBatchItemState::NotActivated;
			Batch.Items[Batch.Current].Detail = TEXT("the editor shut down after the take's write began - it was written; its playback was not confirmed");
		}
		TheatreRoute::DiscardDeferredRefreshes(); // no Python queries while the editor goes away; the next load re-reads USD
		EndRouteBatch();
	}
	if (Run.IsValid())
	{
		OnCancelEvent(TEXT("editor subsystem shutting down"));
	}
	DiscardAllRoutePreviews(TEXT("the editor is shutting down")); // doc 92 P2; nothing kept = no-op
	if (BatchTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(BatchTickHandle);
		BatchTickHandle.Reset();
	}
	Super::Deinitialize();
}

bool UTheatreGenAnimBaker::IsBaking() const
{
	// Doc 92 P3: a Play / Record batch is "baking" for its whole length, also between two takes (Run empty), so every lock that asks
	// this (route / GenAnim edits, agent /exec, leaving the shot, ActivateTake) holds for the whole batch. No batch = exactly Run.
	return Run.IsValid() || Batch.bOpen;
}

bool UTheatreGenAnimBaker::IsBakingRoute() const
{
	return Run.IsValid() && Run->Kind == ETakeKind::Route;
}

FString UTheatreGenAnimBaker::GetActiveTakePath() const
{
	if (Run.IsValid())
	{
		return Run->TakePath;
	}
	// Doc 92 P4: the batch's current take - also while Record commits a kept result with no Run, so ActivateTake's carve-out lets
	// exactly that take activate.
	return (Batch.bOpen && Batch.Items.IsValidIndex(Batch.Current)) ? Batch.Items[Batch.Current].TakePath : FString();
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
	// Doc 81 F9: the GenAnim editor draws this on every progress tick; a Route bake's path is not a GenAnim take's.
	if (!Run.IsValid() || Run->Kind != ETakeKind::GenAnim)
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
	// CR2: COPIES. Callers pass Run->TakePath; a handler that cancels frees the run (Finish drops the last strong ref), and
	// every later handler of this same Broadcast would otherwise read a dangling reference.
	const FString TakePathCopy = TakePath;
	const FText PhaseCopy = Phase;
	OnBakeProgress.Broadcast(TakePathCopy, Fraction, PhaseCopy);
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
			// A fresh build + solve, as always (the re-run also checks that the navmesh build is deterministic). A Route run uses the
			// box its run 0 was built over (grown for run-ups); GenAnim's expression is unchanged.
			if (R.bStandingTake)
			{
				// Doc 95: the standing victim has no navmesh and no solve - run 0's synthesized plan is the take's; the re-run re-simulates it.
				S.Solve = R.Sims[0].Solve;
				S.MarkDrivenIndex = R.Sims[0].MarkDrivenIndex;
				S.DrivenMark = R.Sims[0].DrivenMark;
			}
			else if (R.Kind == ETakeKind::Route && (R.RouteExtraAnchors.Num() > 0 || R.RouteTraversalLegs.Num() > 0 || R.RouteStraightLegInto.Contains(true)
				|| R.RouteApproaches.Num() > 0))
			{
				// Slice X5: a take that plays a traversal - the same extra-anchor build and the same traversal pieces as run 0's final
				// solve (the planner's choices are the take's, made once; this re-run checks the build + solve + playback reproduce).
				// Doc 95 (arrive facing): a takedown attacker's approach point, likewise (no extra anchors: the two-anchor build).
				TheatreGenAnimSolveWorld::FWorldNavmesh Nav;
				TheatreGenAnimSolveWorld::BuildWorldNavmesh(&World, R.SolverMarks[0].LocationUE, R.SolverMarks.Last().LocationUE, R.RouteSearchBox, Nav, R.RouteExtraAnchors);
				TheatreGenAnimSolveWorld::SolveOnBuiltNavmesh(Nav, R.SolverMarks, R.StartActorYawDeg, R.TurnRateDegS, /*Leg1StartSpeedCmS=*/0.0, S.Solve, R.RouteTraversalLegs,
					R.RouteStraightLegInto, TConstArrayView<FString>(), /*bRouteAutoGaitCarry=*/true, R.RouteApproaches, R.RoutePacePercent);
			}
			else
			{
				// Route-baker/11: the Route re-run solves as run 0 did (SolveRouteTake: the auto-gait carry on); GenAnim's call is unchanged.
				TheatreGenAnimSolveWorld::SolveOnWorldNavmesh(&World, R.SolverMarks, R.StartActorYawDeg, R.TurnRateDegS,
					R.Kind == ETakeKind::Route ? R.RouteSearchBox : TheatreGenAnimSolveWorld::ComputeSearchBox(R.SolverMarks), S.Solve,
					/*bRouteAutoGaitCarry=*/R.Kind == ETakeKind::Route, /*PacePercent=*/R.RoutePacePercent); // doc 129: unset on GenAnim
			}
			// Doc 103 (pre-shot start): run 0's solve was shifted by SolveRouteTake; the re-solve is shifted the same (a no-op at 0).
			if (R.Kind == ETakeKind::Route && !R.bStandingTake && S.Solve.bOk)
			{
				if (R.bStopRampAcrossPass)
				{
					TheatreGenAnimSolver::ApplyStopRampAcrossPass(S.Solve.Solved, S.Solve.Params.Gaits); // as run 0's SolveRouteTake did
				}
				TheatreGenAnimSolver::ShiftSolveTimes(S.Solve.Solved, R.PreShotStartSec);
			}
			FString IndexError;
			if (!S.Solve.bOk || (!R.bStandingTake && !IndexDrivenMarks(S, IndexError)))
			{
				OutError = FString::Printf(TEXT("the re-solve failed (%s %s%s)"), *S.Solve.FailedStage, *S.Solve.Message, *IndexError);
				return false;
			}
		}
		const int32 NumMarks = R.Marks.Num();
		S.MarkFireStep.Init(INDEX_NONE, NumMarks);
		S.MarkLeaveStep.Init(INDEX_NONE, NumMarks);
		S.MarkStalled.Init(false, NumMarks);
		if (R.Kind == ETakeKind::Route)
		{
			// Route bookkeeping (a GenAnim run leaves these empty, so the queue code's "IsValidIndex" guards skip it).
			S.PreRollFrames.Reset();
			S.BeatBeginStep.SetNum(NumMarks);
			for (int32 I = 0; I < NumMarks; ++I)
			{
				S.BeatBeginStep[I].Init(INDEX_NONE, R.RoutePlan.Marks.IsValidIndex(I) ? R.RoutePlan.Marks[I].Beats.Num() : 0);
			}
			S.MarkQueueYawDeg.Init(0.0f, NumMarks);
			S.MarkArriveStep.Init(INDEX_NONE, NumMarks);
			S.PendingArrivalMark = INDEX_NONE;
			S.PendingArrivalFireStep = INDEX_NONE;
			S.bHoldBeatLog = false;
			S.HeldBeatLog.Reset();
			S.bCutOff = false;
			S.CutOffStep = INDEX_NONE;
			S.CutOffNextPathIndex = INDEX_NONE;
			S.Overlays.Reset();
			S.ActiveOverlay = INDEX_NONE;
			S.DeferredOverlayMark = INDEX_NONE;
			S.DeferredOverlayBeat = INDEX_NONE;
			S.DeferredOverlayIndex = INDEX_NONE;
			// Slice X5: traversal state (sized only when the take plays one; the consumer is bound to the proxy at its spawn).
			S.TraversalRuns.Reset();
			S.TraversalRuns.SetNum(R.Traversals.Num());
			S.ActiveTraversal = INDEX_NONE;
			S.NextTraversal = 0;
			S.TakeOffAheadPrevCm = TNumericLimits<double>::Max();
			S.ClosestToTakeOffCm = TNumericLimits<double>::Max();
			S.bDriverZeroed = false;
			S.bIgnorePathFinished = false;
			S.PathIndexOffset = 0;
			S.bSeamSet = false;
			S.bAppliedThisStep = false;
			S.JumpOwner.Abort(); // doc 91 step 5b: nothing of a previous run's jump survives (idempotent)
			S.bJumpPulseOn = false;
			S.JumpPulseStep = INDEX_NONE;
			S.RunOffTraversal = INDEX_NONE; // route-baker/10: no run-off survives a run
			S.bRunOffOnRamp = false;
			S.bRunOffDormant = false;
			S.RunOffSectionLeg = INDEX_NONE;
			S.RunOffLegGaitIndex = INDEX_NONE;
			S.RunOffLegSpeedCmS = 0.0;
			S.MarkArrivedAtLanding.Init(TOptional<FVector>(), NumMarks);
			// Doc 95 C4a: paired clips (sized only when the take plays one).
			S.PairRuns.Reset();
			S.PairRuns.SetNum(R.PairPlays.Num());
			S.PendingPair = INDEX_NONE;
			S.ActivePair = INDEX_NONE;
			S.PinnedPair = INDEX_NONE;
			S.RagdollPair = INDEX_NONE;
			S.GetUpPair = INDEX_NONE;
			S.AfterGetUpPair = INDEX_NONE; // doc 95: beats after a get-up
			// Fall v1: nothing of a previous run's fall survives (inert on a take without one).
			S.bFallPending = false;
			S.FallDispatchStep = INDEX_NONE;
			S.FallStep = INDEX_NONE;
			S.FallStartFeet = FVector::ZeroVector;
			S.FallStartYawDeg = 0.0;
			S.FallDriverSpeedCmS = 0.0;
			S.FallPelvisSpeedCmS = -1.0;
			S.bFallHasPrevPelvis = false;
			S.FallPrevPelvisCm = FVector::ZeroVector;
			S.bFallHasPelvis = false;
			S.FallPelvisCm = FVector::ZeroVector;
			S.FallPelvisRot = FQuat::Identity;
			// sitOn S3: nothing of a previous run's sit survives (inert on a take without one).
			S.bSitPending = false;
			S.bSitOwnsRoot = false;
			S.bSeated = false;
			S.bSitWarpLogged = false;
			S.SitDispatchStep = INDEX_NONE;
			S.SitPlayStep = INDEX_NONE;
			S.SitSeatedStep = INDEX_NONE;
			S.SitStartFeet = FVector::ZeroVector;
			S.SitStartYawDeg = 0.0;
			S.SitSentTarget = FTransform::Identity;
			S.SitSeatedFeet = FVector::ZeroVector;
			S.SitSeatedYawDeg = 0.0;
			S.SitPelvisOffCm = -1.0;
			S.SitContactZ = 0.0;
			S.bSitHasContact = false;
			S.SitMaxSeatedDriftCm = 0.0;
			if (R.Traversals.Num() > 0)
			{
				// Run 1 re-solved above: its driven indices of every take-off / landing must be run 0's (the drive hands off by them).
				const TArray<TheatreGenAnimSolver::FTraversalPieceResult>& Pieces = S.Solve.Solved.TraversalPieces;
				for (int32 T = 0; T < R.Traversals.Num(); ++T)
				{
					const int32 Piece = R.Traversals[T].Item.PieceIndex;
					if (!Pieces.IsValidIndex(Piece) || Pieces[Piece].TakeOffDrivenIndex != R.Traversals[T].Piece.TakeOffDrivenIndex
						|| Pieces[Piece].LandingDrivenIndex != R.Traversals[T].Piece.LandingDrivenIndex)
					{
						OutError = FString::Printf(TEXT("run %d: traversal %d's solved take-off / landing driven points differ from run 0's (%d / %d)."),
							RunIndex, T, R.Traversals[T].Piece.TakeOffDrivenIndex, R.Traversals[T].Piece.LandingDrivenIndex);
						return false;
					}
				}
			}
		}
		return true;
	}

	/** Doc 108 stream C: the upper-body driver on a freshly spawned proxy (a take with an upper-body track only). Before its first tick, so
	 *  the first pre-roll post-tick already writes it. False + why when it cannot be added. */
	static bool AddUpperDriver(FTheatreGenAnimBakeRun& R, int32 RunIndex, ATheatreCharacterProxy& Proxy, FString& OutError)
	{
		FSimRun& S = R.Sims[RunIndex];
		S.UpperDriver.Reset();
		S.UpperCueIssued.Reset();
		S.UpperMaxClampCm.Reset();
		S.UpperMaxSlotWeight = 0.0f;
		if (!R.Upper.IsValid() || !R.Upper->Track.IsValid())
		{
			return true;
		}
		UTheatreUpperBodyDriver* Driver = NewObject<UTheatreUpperBodyDriver>(&Proxy, TEXT("TheatreUpperBodyDriver"), RF_Transient);
		if (!Driver)
		{
			OutError = TEXT("the upper-body driver component could not be created on the proxy.");
			return false;
		}
		Proxy.AddInstanceComponent(Driver);
		Driver->RegisterComponent();
		Driver->SetTrack(R.Upper->Track);
		S.UpperDriver = Driver;
		S.UpperCueIssued.Init(false, R.Upper->Cues.Num());
		return true;
	}

	/** Doc 108 stream C, run 0's end: one UPPER_CLAMPED warning per item the reach envelope moved (its largest distance), and a loud one
	 *  when cues played but the anim graph never showed the UpperBody slot. Nothing without a track. */
	static void FinishUpperRun(FTheatreGenAnimBakeRun& R, int32 RunIndex)
	{
		const FSimRun& S = R.Sims[RunIndex];
		if (!R.Upper.IsValid() || !R.Upper->Track.IsValid() || !S.bCaptureFrames)
		{
			return;
		}
		for (const TPair<int32, double>& Clamp : S.UpperMaxClampCm)
		{
			const FString Item = R.Upper->Track->Items.IsValidIndex(Clamp.Key) ? R.Upper->Track->Items[Clamp.Key].Item.Name : FString(TEXT("?"));
			R.Warnings.AddUnique(FString::Printf(TEXT("%s: upper-body item %s's hand target is out of reach; the hand stops at the reach envelope (by up to %.1f cm)"),
				TheatreUpperBody::GCodeClamped, *Item, Clamp.Value));
		}
		const int32 Issued = S.UpperCueIssued.FilterByPredicate([](bool b) { return b; }).Num();
		if (Issued > 0 && S.UpperMaxSlotWeight <= 0.0f)
		{
			const FString W = FString::Printf(TEXT("%d upper-body clip(s) played but the character's anim graph never showed them (the %s slot weight stayed 0) - the stance / action clips are NOT in the take (doc 108 section 5: the ABP's UpperBody slot)"),
				Issued, *TheatreUpperBody::UpperBodySlotName().ToString());
			R.Warnings.AddUnique(W);
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  UPPER run %d: %d of %d cue(s) played, max %s slot weight %.3f, %d item(s) clamped"),
			RunIndex, Issued, R.Upper->Cues.Num(), *TheatreUpperBody::UpperBodySlotName().ToString(), S.UpperMaxSlotWeight, S.UpperMaxClampCm.Num());
	}

	/** Spawn: the spawn parameters (doc 76 section 4.2 item 4) and the proxy. Runs right after the session's seed, inside its script window. */
	static ATheatreCharacterProxy* SpawnSimProxy(FTheatreGenAnimBakeRun& R, UWorld& World, int32 RunIndex, FShotSimSpawned& OutSpawned, FString& OutError)
	{
		const FSimRun& S = R.Sims[RunIndex];
		FProxySpawnParams Spawn;
		Spawn.StartFeet = R.StartFeet;
		Spawn.Rotation = FRotator(0.0, R.StartActorYawDeg, 0.0);
		// Doc 95: the standing victim (one mark) has no leg 1 - its synthesized plan carries one driven point; it spawns standing in the
		// walk gait (what a STOP's beats stand in). Every other take: leg 1's speed / gait, exactly as before.
		const bool bHasLeg1 = S.Solve.Solved.DrivenLegSpeedCmS.IsValidIndex(1) && S.Solve.Solved.DrivenLegGaitIndex.IsValidIndex(1);
		Spawn.SpeedCmS = bHasLeg1 ? S.Solve.Solved.DrivenLegSpeedCmS[1] : 0.0f;
		Spawn.GroundIgnored = R.GroundIgnored;
		// The gait of leg 1 from the first tick (the session forces it before that tick), so the ABP does not switch gait at t = 0.
		OutSpawned.ForcedGaitIndex = bHasLeg1 ? S.Solve.Solved.DrivenLegGaitIndex[1] : 0;
		OutSpawned.bCaptureSamples = S.bCaptureFrames;
		ATheatreCharacterProxy* Proxy = SpawnConfiguredProxy(&World, Spawn, OutError);
		// Doc 108 stream C: the upper-body driver (a take with an upper-body track only; every other spawn is exactly what it was).
		if (Proxy && !AddUpperDriver(R, RunIndex, *Proxy, OutError))
		{
			Proxy->Destroy(); // the session never saw it: nothing else would destroy it
			return nullptr;
		}
		if (!Proxy || (R.Traversals.Num() == 0 && R.PairPlays.Num() == 0 && !R.Sit.IsSet()))
		{
			return Proxy; // every take without a traversal, a paired clip or a sit: exactly the pre-X5 spawn
		}
		FSimRun& SimRun = R.Sims[RunIndex];
		USkeletalMeshComponent* Skel = Proxy->GetSimMesh();
		UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		if (R.Traversals.Num() == 0 && !R.Sit.IsSet())
		{
			// Doc 95 C4a: a take that plays a paired clip and no traversal - the montage player WITHOUT a warp adapter (the characters are
			// placed exactly; the clips' interaction-warp windows get no target). Kinematic: the root comes from the clip's own track on
			// the bake step (deterministic, the traversal consumer's mode). Bound before the first tick so it drains from the first one.
			if (!Anim)
			{
				OutError = TEXT("the take plays a takedown clip but the proxy's sim mesh has no anim instance.");
				Proxy->Destroy(); // the session never saw it: nothing else would destroy it
				return nullptr;
			}
			int32 PreviousMode = -1;
			if (TheatreRouteMontage::EnsureMontageRootMotionExtracted(*Anim, PreviousMode) && SimRun.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  paired clip: the ABP's RootMotionMode was %d (no montage root motion extracted) - set RootMotionFromMontagesOnly for the whole run."), PreviousMode);
			}
			SimRun.Consumer.Configure(TheatreRouteMontage::EConsumeMode::Kinematic, /*bInWarp=*/false, R.Dt);
			SimRun.Consumer.BeginRun(Proxy, nullptr, R.GroundIgnored);
			return Proxy;
		}
		// Slice X5: the montage player on this proxy, BEFORE its first tick (so the consumer drains from the first pre-roll tick and the
		// root-motion mode is the same for the whole run - the spike's setup, TheatreMontageSpike.cpp "THE WARP ADAPTER"). (A paired clip
		// in the same take plays through this consumer unwarped - PlayMontage's bWarpThisClip.)
		UMotionWarpingComponent* MW = Proxy->FindComponentByClass<UMotionWarpingComponent>();
		if (!Anim || !MW)
		{
			OutError = FString::Printf(TEXT("the take plays a %s but the proxy has no %s - the clip could not be warped onto the %s."),
				R.Traversals.Num() > 0 ? TEXT("traversal") : TEXT("sit"), !Anim ? TEXT("anim instance on its sim mesh") : TEXT("UMotionWarpingComponent"),
				R.Traversals.Num() > 0 ? TEXT("obstacle") : TEXT("seat"));
			Proxy->Destroy(); // the session never saw it: nothing else would destroy it
			return nullptr;
		}
		int32 PreviousMode = -1;
		if (TheatreRouteMontage::EnsureMontageRootMotionExtracted(*Anim, PreviousMode) && SimRun.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  traversal: the ABP's RootMotionMode was %d (no montage root motion extracted) - set RootMotionFromMontagesOnly for the whole run."), PreviousMode);
		}
		UTheatreRouteMontageWarpAdapter* Adapter = MW->CreateOwnerAdapter<UTheatreRouteMontageWarpAdapter>();
		Adapter->SetProxy(Proxy);
		SimRun.Adapter = Adapter;
		for (const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P : R.Traversals)
		{
			if (P.Facts.bWindowOnlyInSegments)
			{
				MW->bSearchForWindowsInAnimsWithinMontages = true; // UpdateWithContext only scans segment sequences when set (the spike's rule)
			}
		}
		if (R.Sit.IsSet() && R.Sit.IntoFacts.bWindowOnlyInSegments)
		{
			MW->bSearchForWindowsInAnimsWithinMontages = true; // sitOn S3: the bench clip's warp window, the same rule
		}
		// Kinematic: the root comes from the clip's own track on the bake step (the spike's deterministic consumer), warped through the adapter.
		SimRun.Consumer.Configure(TheatreRouteMontage::EConsumeMode::Kinematic, /*bInWarp=*/true, R.Dt);
		SimRun.Consumer.BeginRun(Proxy, Adapter, R.GroundIgnored);
		return Proxy;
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
		// Doc 95 C5: a victim still ragdolling at the run's end releases the editor physics stepper through the proxy's own StopRagdoll (the
		// probe's Finish rule) before the session destroys it. Never true on a run without a ragdoll (every GenAnim run).
		if (Proxy && Proxy->IsRagdolling())
		{
			Proxy->StopRagdoll(TEXT("Route bake: the run ended"));
		}
		// Doc 95 "As built (get-up)": a get-up still playing at the run's end (cut by the range cap, a cancel) hands the seam and the driver
		// tick back (EndGetUp, idempotent; the proxy's own exit paths call it too). Never true without a getsUp takedown.
		if (Proxy && Proxy->IsGettingUp())
		{
			Proxy->EndGetUp(TEXT("Route bake: the run ended"));
		}
		S.RagdollPair = INDEX_NONE;
		S.GetUpPair = INDEX_NONE;
		// Slice X5: the stopper guard is class-wide - it is never left installed past this run's proxy (idempotent; a no-op without one).
		S.Consumer.EndRun();
		// Doc 91 step 5b: a jump cut off / cancelled in flight clears its seam, forecast and pulse (idempotent; a no-op without one).
		S.JumpOwner.Abort();
		S.bJumpPulseOn = false;
		S.RunOffTraversal = INDEX_NONE;
		S.bRunOffDormant = false;
	}

	/** OnTrackDone: the run-done line (the settle step is this driver's), logged before the session destroys the proxy. */
	static void LogSimRunDone(const FTheatreGenAnimBakeRun& R, int32 RunIndex, double NowWall)
	{
		const FSimRun& S = R.Sims[RunIndex];
		const FShotSimTrack& T = SimTrack(R, RunIndex);
		// CR2 top-up #4: a run the extended range ended before it settled (cap / walk-on) has no settle step - say so instead of
		// printing t = -1 x Dt, and (extended only, so the legacy line is byte-identical) say what ended it.
		const FString Settle = S.SettleStartStep == INDEX_NONE ? FString(TEXT("never settled")) : FString::Printf(TEXT("settle from t=%.3fs"), S.SettleStartStep * R.Dt);
		FString EndReason;
		if (!R.bLegacyRange)
		{
			const int32 LastStep = T.Root.Num() - 1;
			EndReason = (R.RangeSteps.HardCapStep != INDEX_NONE && LastStep >= R.RangeSteps.HardCapStep) ? TEXT(" Ended by: hard cap.")
				: (S.SettleEndStep != INDEX_NONE && S.SettleEndStep >= LastStep) ? TEXT(" Ended by: settle.") : TEXT(" Ended by: post-roll (last frame + 5 s).");
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] done: %d record steps (%.3fs), %s, off-dt %d (delta min %.6f max %.6f), %.1fs wall.%s"),
			RunIndex, T.Root.Num(), (T.Root.Num() - 1) * R.Dt, *Settle, T.OffDt.Count, T.OffDt.MinDelta, T.OffDt.MaxDelta, NowWall - T.WallStart, *EndReason);
	}
}

// =====================================================================================================================
// B2 S6: the baker's IShotSimClient. Each method is the body of the S5 StartBake lambda it replaces (same returns).
// CR2: the "baker gone / no run" guard is Owner(), which is also null when the baker's current run is not the one this
// client was built for - so a stale session call can never act on a newer bake. Holds the baker WEAKLY: the session keeps this object for its run's life
// and the two subsystems' shutdown order is not guaranteed. Global scope (not the private namespace) so it matches the
// header's `friend class FGenAnimBakeSimClient;`; file-local by use.
// =====================================================================================================================

class FGenAnimBakeSimClient final : public IShotSimClient
{
public:
	FGenAnimBakeSimClient(UTheatreGenAnimBaker* InBaker, const TSharedPtr<FTheatreGenAnimBakeRun>& InRun) : WeakBaker(InBaker), OwnRun(InRun) {}

	virtual void OnCancel(const TCHAR* Why) override
	{
		if (UTheatreGenAnimBaker* Self = Owner()) { Self->OnCancelEvent(Why); }
	}

	// B2 S4: the per-step hooks the session's post-tick skeleton calls (a dead baker = skip, like an unbound delegate).
	virtual bool TickGate(int32 RunIndex, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = Owner();
		return Self && Self->SimTickGate(RunIndex, OutAbortReason);
	}

	virtual bool Sample(int32 RunIndex, int32 RecordStep, FShotSimRootSample& OutSample, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = Owner();
		return Self && Self->SimSample(RunIndex, RecordStep, OutSample, OutAbortReason);
	}

	virtual bool CaptureSample(int32 RunIndex, int32 RecordStep, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = Owner();
		return Self && Self->SimCaptureSample(RunIndex, RecordStep, OutAbortReason);
	}

	virtual EShotSimStepResult Step(int32 RunIndex, int32 RecordStep, float DeltaSeconds, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = Owner();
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

	// Route bakes: the stored pre-roll. SimPreRollStep returns true at once (no state touched) on a GenAnim run, so a GenAnim bake's
	// pre-roll ticks do exactly what the session's default (`return true`) did.
	virtual bool PreRollStep(int32 RunIndex, int32 PreRollRecordStep, FString& OutAbortReason) override
	{
		UTheatreGenAnimBaker* Self = Owner();
		return !Self || Self->SimPreRollStep(RunIndex, PreRollRecordStep, OutAbortReason);
	}

	// B2 S5: the run hooks the session's core tick calls (spawn gate, seed, script window, live-proxy check, LOD / gait,
	// stall guard, teardown and the run 0 -> run 1 switch are the session's; what is spawned, the re-solve and every
	// result field stay here).
	virtual bool PrepareRun(int32 RunIndex, UWorld& World, FString& OutError) override
	{
		UTheatreGenAnimBaker* Self = Owner();
		if (!Self)
		{
			OutError = TEXT("the bake this run belongs to has ended (or the baker went away)."); // CR2 N4: never an empty abort reason
			return false;
		}
		return PrepareSimRun(*Self->Run, World, RunIndex, OutError);
	}

	virtual ATheatreCharacterProxy* Spawn(int32 RunIndex, UWorld& World, FShotSimSpawned& OutSpawned, FString& OutError) override
	{
		UTheatreGenAnimBaker* Self = Owner();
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
		UTheatreGenAnimBaker* Self = Owner();
		if (Self && Self->Run.IsValid())
		{
			Self->BroadcastProgress(Self->Run->TakePath, 0.05f, NSLOCTEXT("TheatreGenAnimBaker", "PreRoll", "Pre-roll"));
		}
	}

	virtual void OnTrackDone(int32 RunIndex, double NowWall) override
	{
		// (S6: the Phase = AwaitSpawn mirror write is gone.)
		UTheatreGenAnimBaker* Self = Owner();
		if (Self && Self->Run.IsValid())
		{
			LogSimRunDone(*Self->Run, RunIndex, NowWall);
			FinishUpperRun(*Self->Run, RunIndex); // doc 108: UPPER_CLAMPED / slot warnings (run 0; nothing without a track)
		}
	}

	virtual void ReleaseProxy(int32 RunIndex, ATheatreCharacterProxy* Proxy) override
	{
		UTheatreGenAnimBaker* Self = Owner();
		if (Self && Self->Run.IsValid())
		{
			ReleaseSimProxy(*Self->Run, RunIndex, Proxy);
		}
	}

	virtual void Abort(const FString& Error) override
	{
		if (UTheatreGenAnimBaker* Self = Owner()) { Self->Abort(Error); }
	}

	virtual void OnSimulationComplete(const FString& RerunAbandoned) override
	{
		UTheatreGenAnimBaker* Self = Owner();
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
		UTheatreGenAnimBaker* Self = Owner();
		return Self ? Self->OnCoreTick(DeltaTime) : false;
	}

private:
	/** CR2: the baker, but only while ITS current run is the one this client was built for. Every hook acts on the run it
	 *  belongs to or on nothing: a stale session call (its run already ended, a new bake started from an OnBakeFinished
	 *  handler) must never mark, abort or finalize the NEW run. Null = baker gone, no run, or a different run - each hook
	 *  then does what it did for "baker gone" in S5. */
	UTheatreGenAnimBaker* Owner() const
	{
		UTheatreGenAnimBaker* Self = WeakBaker.Get();
		return (Self && Self->Run.IsValid() && Self->Run == OwnRun.Pin()) ? Self : nullptr;
	}

	TWeakObjectPtr<UTheatreGenAnimBaker> WeakBaker;
	TWeakPtr<FTheatreGenAnimBakeRun> OwnRun;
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
	// Review fix 6: between two takes of a Play / Record batch Run is empty, but the batch owns the baker (StartRouteBake's rule).
	if (Batch.bOpen)
	{
		OutError = TEXT("a Play / Record batch is running on the timeline bar (Esc, or Theatre.Route.Bake.Cancel, stops it).");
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
		// The BEGIN line's out-of-date check only (the same field the take projection reads, TheatreGenAnimTake.cpp ApplyFullView).
		const TSharedPtr<FJsonObject>* BakeRecord = nullptr;
		if (Take->TryGetObjectField(TEXT("bake"), BakeRecord) && BakeRecord && BakeRecord->IsValid())
		{
			(*BakeRecord)->TryGetStringField(TEXT("solver_fingerprint"), R->SnapshotBakeFingerprint);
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
	// Doc 82: the GenAnim adapter's beat queues - a mark's single {hold, turn} is a queue of length one, played by BeginMarkAction
	// exactly as before (the byte-identical gate depends on this being the ONLY entry).
	{
		TArray<FMarkQueueEntry> SolverActionOnly;
		SolverActionOnly.Add(FMarkQueueEntry::SolverAction());
		R->MarkQueues.Init(SolverActionOnly, R->Marks.Num());
	}

	// ---- Timing constants for this bake.
	R->Dt = 1.0 / (R->Fps * GSubsteps);
	// B3: the sim range. Theatre.GenAnim.Bake.LegacyRange 1 (default) = FShotSimRange::Legacy() - 0.5 s pre-roll, settle end,
	// ABORT at 2 x predicted + 10 s: every number below is then the pre-B3 expression (the B gate's regression mode).
	// 0 = the extended range with last = the shot's last frame in record time (t = 0 is ShotStartFrame; doc 76b).
	R->bLegacyRange = UseLegacyRange();
	if (R->bLegacyRange)
	{
		R->Range = FShotSimRange::Legacy();
	}
	else
	{
		const int32 ShotEndFrame = Shot->GetEndFrame().Value;
		if (ShotEndFrame <= R->ShotStartFrame)
		{
			OutError = FString::Printf(TEXT("the extended sim range needs the shot's last frame, but UTheatreShots::EndFrame is %d and the start frame %d. Fix the shot's length, or set Theatre.GenAnim.Bake.LegacyRange 1."),
				ShotEndFrame, R->ShotStartFrame);
			return false;
		}
		// CR2 top-up #2: UTheatreShots::SetEndFrame computes EndFrame at a HARD-CODED 24 fps (TheatreShots.cpp, pre-existing), so on
		// any other stage rate the last frame - and the post-roll / cap built on it - would be silently wrong. Refuse instead.
		if (!FMath::IsNearlyEqual(R->Fps, 24.0))
		{
			OutError = FString::Printf(TEXT("the extended sim range needs a 24 fps stage (UTheatreShots::EndFrame is computed at 24 fps), this one is %.3f fps. Set Theatre.GenAnim.Bake.LegacyRange 1."), R->Fps);
			return false;
		}
		R->LastSeconds = (ShotEndFrame - R->ShotStartFrame) / R->Fps;
		R->Range = FShotSimRange::Extended(R->LastSeconds);
	}
	R->RangeSteps = R->Range.ResolveSteps(R->Dt);
	R->PreRollSteps = R->RangeSteps.PreRollSteps;
	R->SettleSteps = FMath::Max(1, FMath::CeilToInt(GSettleSeconds / R->Dt - 1e-9));
	R->PredictedSeconds = Solved.Marks.Last().DepartureTimeSec;
	// The hard cap in simulated seconds: legacy 2 x predicted + 10 (an ABORT); extended last + 15 (the sim ends, a warning).
	R->HardCapSeconds = R->bLegacyRange ? 2.0 * R->PredictedSeconds + 10.0 : R->Range.LastSeconds + R->Range.HardCapAfterLastSeconds;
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

	// ---- BEGIN log. "state" is Python's (input hash only - it never knows the bake code changed) unless the recorded fingerprint
	// differs from this bake's: then SOLVER_DRIFT, by the same rule as the timeline badge (TheatreGenAnim::CompareSolverFingerprints).
	const TheatreGenAnim::FSolverDrift BeginDrift = R->SnapshotState == TEXT("FRESH")
		? TheatreGenAnim::CompareSolverFingerprints(R->SnapshotBakeFingerprint, R->Fingerprint) : TheatreGenAnim::FSolverDrift();
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== GenAnim.Bake BEGIN %s | character %s | %d marks | shot %s start %d @ %.0f fps | fixed dt %.6fs (%d Hz, k=%d) | state %s | %s ==="),
		*R->TakePath, *R->CharacterPath, R->Marks.Num(), *R->ShotId, R->ShotStartFrame, R->Fps, R->Dt, FMath::RoundToInt32(1.0 / R->Dt), GSubsteps,
		BeginDrift.bDrift ? TEXT("SOLVER_DRIFT") : *R->SnapshotState, *R->InputHash);
	if (BeginDrift.bDrift)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *BeginDrift.Reason);
	}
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
	// B3: a NEW line (the existing ones keep their text), the sim range this bake runs under.
	if (R->bLegacyRange)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  sim range: LEGACY (Theatre.GenAnim.Bake.LegacyRange 1) - pre-roll %.3fs (%d steps), end on the GOAL settle, ABORT at 2 x predicted + 10 s = %.1fs."),
			R->Range.PreRollSeconds, R->RangeSteps.PreRollSteps, R->HardCapSeconds);
	}
	else
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  sim range: EXTENDED (Theatre.GenAnim.Bake.LegacyRange 0) - pre-roll %.3fs (%d steps, unrecorded hold), record from shot frame %d (t=0) to max(last frame %d = t %.3fs + %.0fs = step %d, settle), hard cap last + %.0fs = step %d (%.2fs sim): the sim ends there with a take warning%s."),
			R->Range.PreRollSeconds, R->RangeSteps.PreRollSteps, R->ShotStartFrame, FMath::RoundToInt32(R->ShotStartFrame + R->LastSeconds * R->Fps), R->LastSeconds,
			R->Range.PostRollSeconds, R->RangeSteps.MinEndStep, R->Range.HardCapAfterLastSeconds, R->RangeSteps.HardCapStep, R->HardCapSeconds,
			R->bWalkOn ? TEXT("; walk-on: excluded from settle") : TEXT(""));
		if (R->PredictedSeconds > R->HardCapSeconds)
		{
			R->Warnings.Add(FString::Printf(TEXT("the predicted take (%.2fs) is longer than the extended hard cap (last frame + %.0fs = %.2fs): the bake MAY refuse it at the cap (prediction only) - lengthen the shot or shorten the route"),
				R->PredictedSeconds, R->Range.HardCapAfterLastSeconds, R->HardCapSeconds));
		}
	}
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
	Config.Range = R->Range; // B3: the session derives the pre-roll from it (== R->RangeSteps.PreRollSteps, same Dt)
	Config.NumRuns = R->NumRuns;
	Config.TakeKey = R->TakePath;
	// Begin: engage the clock, then post-tick -> core ticker -> cancel bindings -> undo barrier (the pre-S3 order).
	// B2 S6: the hooks are FGenAnimBakeSimClient (above StartBake), the S5 lambdas' bodies verbatim.
	if (!Session->Begin(Config, MakeShared<FGenAnimBakeSimClient>(this, R), World, StageActor, OutError))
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
// StartRouteBake: the Route take adapter (doc 81 C2 + doc 82). Snapshot, refuse, solve twice, build the beat queues, engage the
// clock. Nothing is written here. StartBake above is NOT touched by any of this (the GenAnim gate): the shared refusals are
// MIRRORED below in the same order rather than factored out of it.
// =====================================================================================================================

namespace TheatreGenAnimBakerPrivate
{
	static FString JsonString(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
	{
		FString S;
		const TSharedPtr<FJsonValue> V = O.IsValid() ? O->TryGetField(Field) : nullptr;
		if (V.IsValid() && !V->IsNull())
		{
			V->TryGetString(S);
		}
		return S;
	}

	static bool JsonHasValue(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
	{
		const TSharedPtr<FJsonValue> V = O.IsValid() ? O->TryGetField(Field) : nullptr;
		return V.IsValid() && !V->IsNull();
	}

	static const TArray<TSharedPtr<FJsonValue>>& JsonArray(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
	{
		static const TArray<TSharedPtr<FJsonValue>> Empty;
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		return (O.IsValid() && O->TryGetArrayField(Field, A) && A) ? *A : Empty;
	}

	/** Doc 95 C4b: what an ATTACKER's bake aims at, read off its snapshot (get_route_take beat `pair.leader.recorded_*`) - the victim's
	 *  RECORDED clip start + pose (or a Play batch's kept victim, `recorded_from` "sync_basis") and the attacker pose they derive. */
	struct FPairAim
	{
		bool bSet = false;
		int32 MarkIndex = INDEX_NONE;
		FString MarkName;
		FString BeatName;
		double LeaderClipStartSeconds = 0.0;
		TheatreFight::FContactPose LeaderPose;
		TheatreFight::FContactPose Target;
		FString LeaderName;
		FString Source;
		/** Planar cm between the attacker's stored contact mark and Target (the bake's PAIR_MARK_STALE measure). */
		double MarkOffCm = 0.0;
		/** Doc 95 "As built (no wait at contact)": TheatreFight::PlanApproach's answer - the last-resort stand at contact, the slack stood
		 *  before the walk (and where), the early arrival the arrival control walks off. */
		double PlannedWaitSeconds = 0.0;
		double DepartureDelaySeconds = 0.0;
		int32 DepartureMarkIndex = INDEX_NONE;
		bool bDepartureElastic = false;
		double PlannedTrimSeconds = 0.0;
		/** FindDepartureStop's stop (where a run-time departure hold may be stood), even when no delay was planned; INDEX_NONE = none. */
		int32 DepartureStopIndex = INDEX_NONE;
	};

	/**
	 * Doc 95 C4b: finds the attacker paired beat of a take's snapshot (none = true, Out.bSet false) and aims it from the victim's RECORDING:
	 * refuses ("record Guard first") while the victim has no up-to-date recording playing (doc 95 2.4 "leader not recorded"; a Play
	 * batch's kept victim counts), resolves the catalogue entry from the victim's intent, derives the target pose, checks the stored contact
	 * mark against it, and writes `leader_derived_attacker` into the beat's `pair` - so TheatreRouteTiming plans the turn onto the yaw the
	 * RECORDING derives (never the plan's). Victim beats are left alone.
	 */
	static bool AimAttackerFromRecording(const TArray<TSharedPtr<FJsonValue>>& MarkValues, const FString& CharacterName, FPairAim& Out, FString& OutError)
	{
		Out = FPairAim();
		for (int32 I = 0; I < MarkValues.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = MarkValues[I].IsValid() ? MarkValues[I]->AsObject() : nullptr;
			for (const TSharedPtr<FJsonValue>& BV : JsonArray(M, TEXT("beats")))
			{
				const TSharedPtr<FJsonObject> B = BV.IsValid() && BV->Type == EJson::Object ? BV->AsObject() : nullptr;
				const TSharedPtr<FJsonValue> PV = B.IsValid() ? B->TryGetField(TEXT("pair")) : nullptr;
				const TSharedPtr<FJsonObject> P = PV.IsValid() && PV->Type == EJson::Object ? PV->AsObject() : nullptr;
				if (!P.IsValid() || JsonString(B, TEXT("kind")) != TEXT("paired") || JsonString(P, TEXT("role")) != TEXT("attacker"))
				{
					continue;
				}
				const FString MarkName = JsonString(M, TEXT("name"));
				const FString BeatName = JsonString(B, TEXT("name"));
				if (Out.bSet)
				{
					OutError = FString::Printf(TEXT("%s has two attacker takedowns (%s/%s and %s/%s) - v1 plays one, the last beat of the last mark."),
						*CharacterName, *Out.MarkName, *Out.BeatName, *MarkName, *BeatName);
					return false;
				}
				const TSharedPtr<FJsonValue> LV = P->TryGetField(TEXT("leader"));
				const TSharedPtr<FJsonObject> L = LV.IsValid() && LV->Type == EJson::Object ? LV->AsObject() : nullptr;
				const TSharedPtr<FJsonValue> TV = P->TryGetField(TEXT("takedown"));
				const TSharedPtr<FJsonObject> T = TV.IsValid() && TV->Type == EJson::Object ? TV->AsObject() : nullptr;
				if (!L.IsValid() || !T.IsValid())
				{
					OutError = FString::Printf(TEXT("takedown %s/%s: %s's attack is not tied to a victim's takedown (Place attacker / tie it) - nothing simulated."),
						*MarkName, *BeatName, *CharacterName);
					return false;
				}
				Out.LeaderName = JsonString(L, TEXT("character"));
				if (Out.LeaderName.IsEmpty())
				{
					Out.LeaderName = JsonString(L, TEXT("take_path"));
				}
				Out.Source = JsonString(L, TEXT("recorded_from"));
				const FString State = JsonString(L, TEXT("state"));
				const TArray<TSharedPtr<FJsonValue>>& Pose = JsonArray(L, TEXT("recorded_clip_start_pose"));
				double Start = 0.0;
				const bool bNumbers = L->TryGetNumberField(TEXT("recorded_clip_start_seconds"), Start) && Pose.Num() == 4;
				if (!bNumbers || Out.Source.IsEmpty())
				{
					OutError = FString::Printf(TEXT("takedown %s/%s: record %s first (Record does both, %s first) - %s's takedown has no recording playing (state %s) to aim %s at. Nothing simulated."),
						*MarkName, *BeatName, *Out.LeaderName, *Out.LeaderName, *Out.LeaderName, State.IsEmpty() ? TEXT("?") : *State, *CharacterName);
					return false;
				}
				if (Out.Source == TEXT("record") && State != TEXT("FRESH"))
				{
					OutError = FString::Printf(TEXT("takedown %s/%s: %s's recording is out of date (%s) - record %s first (Record does both, %s first). Nothing simulated."),
						*MarkName, *BeatName, *Out.LeaderName, *State, *Out.LeaderName, *Out.LeaderName);
					return false;
				}
				// The victim's intent (the catalogue entry it plays) - the attacker plays the same entry's attacker role.
				TheatreRouteTiming::FBeatInput Intent;
				Intent.Name = BeatName;
				Intent.Kind = TEXT("paired");
				Intent.PairRole = TEXT("attacker");
				Intent.PairKind = JsonString(T, TEXT("kind"));
				Intent.PairDirection = JsonString(T, TEXT("direction"));
				Intent.PairEntry = JsonString(T, TEXT("entry"));
				Intent.PairVariant = JsonString(T, TEXT("variant"));
				TheatreFightPairs::FPairFacts Facts;
				FString Why;
				if (!TheatreFightPairs::ResolvePairForBeat(Intent, Facts, Why))
				{
					OutError = FString::Printf(TEXT("takedown %s/%s: the takedown cannot be read now: %s"), *MarkName, *BeatName, *Why);
					return false;
				}
				Out.bSet = true;
				Out.MarkIndex = I;
				Out.MarkName = MarkName;
				Out.BeatName = BeatName;
				Out.LeaderClipStartSeconds = Start;
				Out.LeaderPose.FeetCm = FVector(Pose[0]->AsNumber(), Pose[1]->AsNumber(), Pose[2]->AsNumber());
				Out.LeaderPose.YawDeg = Pose[3]->AsNumber();
				Out.Target = TheatreFight::AttackerPoseFromVictim(Out.LeaderPose, Facts.Offset);
				const TArray<TSharedPtr<FJsonValue>>& Loc = JsonArray(M, TEXT("location"));
				if (Loc.Num() == 3)
				{
					Out.MarkOffCm = FVector::Dist2D(FVector(Loc[0]->AsNumber(), Loc[1]->AsNumber(), Loc[2]->AsNumber()), Out.Target.FeetCm);
				}
				// The turn onto the victim: the RECORDING's derived yaw, through the same field the preview fills from the plan.
				const TSharedRef<FJsonObject> Derived = MakeShared<FJsonObject>();
				TArray<TSharedPtr<FJsonValue>> Xyz;
				Xyz.Add(MakeShared<FJsonValueNumber>(Out.Target.FeetCm.X));
				Xyz.Add(MakeShared<FJsonValueNumber>(Out.Target.FeetCm.Y));
				Xyz.Add(MakeShared<FJsonValueNumber>(Out.Target.FeetCm.Z));
				Derived->SetArrayField(TEXT("location"), Xyz);
				Derived->SetNumberField(TEXT("yaw_deg"), Out.Target.YawDeg);
				P->SetObjectField(TEXT("leader_derived_attacker"), Derived);
			}
		}
		return true;
	}

	/** A Python problem entry ({code, detail} or a string) as one readable line. */
	static FString DescribeProblem(const TSharedPtr<FJsonValue>& V)
	{
		FString S;
		if (V.IsValid() && V->TryGetString(S))
		{
			return S;
		}
		const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
		if (!O.IsValid())
		{
			return TEXT("?");
		}
		const FString Code = JsonString(O, TEXT("code"));
		const FString Detail = JsonString(O, TEXT("detail"));
		return Detail.IsEmpty() ? Code : FString::Printf(TEXT("%s: %s"), *Code, *Detail);
	}

	// The Route bake's bake:solverFingerprint is TheatreGenAnim::ComputeRouteSolverFingerprint (TheatreShotSimCommon.cpp, moved there
	// verbatim 2026-10-13) so the Route take projection compares a take's record against the very string this baker records.

#if USE_USD_SDK && WITH_EDITOR
	/** True when the route file is open in this process with unsaved edits (an open agent proposal, a no-save atomic). */
	static bool IsLayerDirty(const FString& Path)
	{
		FScopedUsdAllocs UsdAllocs;
		const pxr::SdfLayerHandle Layer = pxr::SdfLayer::Find(std::string(TCHAR_TO_UTF8(*Path)));
		return Layer && Layer->IsDirty();
	}
#endif

	static const TCHAR* PlayStepKindName(TheatreRouteTiming::EPlayStep Kind)
	{
		return Kind == TheatreRouteTiming::EPlayStep::Turn ? TEXT("turn") : Kind == TheatreRouteTiming::EPlayStep::Montage ? TEXT("montage")
			: Kind == TheatreRouteTiming::EPlayStep::PinnedHold ? TEXT("pinned hold") : Kind == TheatreRouteTiming::EPlayStep::PairedMontage ? TEXT("paired clip")
			: Kind == TheatreRouteTiming::EPlayStep::Fall ? TEXT("fall (ragdoll, stays down)")
			: Kind == TheatreRouteTiming::EPlayStep::SeatMontage ? TEXT("sit (bench clip, seated to the end)") : TEXT("hold");
	}

	static FVector TravelDirectionInto(const TArray<FVector>& Planned, int32 Index); // defined with the beat playback below

	/**
	 * Slice X5: every traversal the planner USED becomes one FRouteTraversalPlay - its solver piece, the montage that PLAYS (made by
	 * TheatreBeatClips::LoadPlayable, the function whose facts timed it), the montage player's reads of that montage and its warp targets
	 * from the crossing's ledges (TheatreRouteMontage::BuildWarpTargets: FrontLedge = the crossing point on the entered face's top edge,
	 * BackLedge = FrontLedge + CrossDirection x the obstacle's depth, BackFloor's Z = the landing's ground for a vault / hurdle). Any
	 * refusal names the mark. Game thread (asset loads).
	 */
	static bool PrepareRouteTraversals(FTheatreGenAnimBakeRun& R, const TheatreRouteTraversal::FRouteSolveResult& Route,
		const TArray<TSharedPtr<FJsonValue>>& MarkValues, FString& OutError)
	{
		namespace RC = TheatreRouteCrossing;
		namespace TRM = TheatreRouteMontage;
		const double Dt = 1.0 / (R.Fps * GSubsteps);
		R.Traversals.Reset();
		R.Traversals.Reserve(Route.Traversals.Items.Num()); // never reallocated after this: the consumer keeps pointers into Facts
		for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
		{
			const int32 M = Item.Event.MarkIndex;
			const FString MarkName = MarkValues.IsValidIndex(M) ? JsonString(MarkValues[M]->AsObject(), TEXT("name")) : FString::FromInt(M);
			if (!Item.bUsed || !Route.Solve.Solved.TraversalPieces.IsValidIndex(Item.PieceIndex))
			{
				OutError = FString::Printf(TEXT("internal: mark %s: traversal %s is not a solved piece (used %d, piece %d of %d)."),
					*MarkName, *Item.Event.Name, Item.bUsed ? 1 : 0, Item.PieceIndex, Route.Solve.Solved.TraversalPieces.Num());
				return false;
			}
			FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals.AddDefaulted_GetRef();
			P.Item = Item;
			P.Decision = Route.MarkDecisions.IsValidIndex(M) ? Route.MarkDecisions[M] : FString(TEXT("none"));
			P.Piece = Route.Solve.Solved.TraversalPieces[Item.PieceIndex];
			if (Item.Event.Source == TheatreRouteTraversal::ETraversalSource::Auto && Route.ClimbPerMark.IsValidIndex(M))
			{
				P.RiseCm = Route.ClimbPerMark[M].RiseCm;
				// Review fix 14: the crossing replaced the detector's class (its take-off-surface height) - record the height that played.
				if (!Item.Resolved.bJump && Item.Event.ForcedClass.IsSet() && Item.Resolved.bGeometryValid && *Item.Event.ForcedClass != Item.Resolved.Geometry.Class)
				{
					P.RiseCm = Item.Resolved.Geometry.HeightCm;
				}
			}
			const TheatreGenAnimSolver::FSolveResult& S = Route.Solve.Solved;
			if (!S.DrivenPoints.IsValidIndex(P.Piece.TakeOffDrivenIndex) || !S.DrivenPoints.IsValidIndex(P.Piece.LandingDrivenIndex)
				|| P.Piece.LandingDrivenIndex <= P.Piece.TakeOffDrivenIndex)
			{
				OutError = FString::Printf(TEXT("internal: mark %s: the solved take-off / landing driven indices %d / %d are not on the %d-point path."),
					*MarkName, P.Piece.TakeOffDrivenIndex, P.Piece.LandingDrivenIndex, S.DrivenPoints.Num());
				return false;
			}
			if (Item.Resolved.bJump)
			{
				// Doc 91 step 5b: a JUMP / DROP plays no clip and warps nothing - the arc is the plan's (re-solved at the hand-off from the
				// feet with the planned N) and the jump owner flies it. Refused before any simulation: no arc, or a take-off the walk into
				// it reaches heading AWAY from the jump (the same turn-round trap as a clip's, above it for the crossing).
				const TheatreRouteJump::FJumpLegResult& J = Item.Resolved.Jump;
				if (J.Plan.Steps < 1 || !(J.Plan.Dt > 0.0) || !FMath::IsNearlyEqual(J.Plan.Dt, Dt, 1e-12))
				{
					OutError = FString::Printf(TEXT("internal: mark %s: the %s was planned with %d steps of %.6f s, not this bake's %.6f s steps."),
						*MarkName, TheatreRouteJump::JumpClassName(J), J.Plan.Steps, J.Plan.Dt, Dt);
					return false;
				}
				const FVector Into = TravelDirectionInto(S.DrivenPoints, P.Piece.TakeOffDrivenIndex);
				const FVector Across = FVector(J.Landing.X - J.TakeOff.X, J.Landing.Y - J.TakeOff.Y, 0.0).GetSafeNormal();
				if (!Into.IsNearlyZero() && !Across.IsNearlyZero() && FVector::DotProduct(Into, Across) <= 0.0)
				{
					OutError = FString::Printf(TEXT("mark %s: the %s takes off at %s, but the walk into that take-off heads away from the jump (%.0f deg off it) - the character would turn round on the edge. Move the mark before it further back from the edge - nothing simulated."),
						*MarkName, TheatreRouteJump::JumpClassName(J), *S.DrivenPoints[P.Piece.TakeOffDrivenIndex].ToCompactString(),
						FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Into, Across), -1.0, 1.0))));
					return false;
				}
				continue;
			}
			// 2026-10-13 (sc_02 sh002 mantle, 54 s then "internal: never handed off"): a take-off the drive walks into heading AWAY from
			// the obstacle (it lies behind the mark before it - the crossing's "step back to take off" warning) is reached only by
			// turning round on it. The follower turns ~2 cm short (UPathFollowingComponent's 5%-of-radius waypoint test) and the
			// hand-off, measured along the walk-in, never fires. Refused here, before any simulation, in plain words.
			{
				const FVector Into = TravelDirectionInto(S.DrivenPoints, P.Piece.TakeOffDrivenIndex);
				const FVector Cross = Item.Resolved.Geometry.CrossDirection.GetSafeNormal2D();
				if (!Into.IsNearlyZero() && !Cross.IsNearlyZero() && FVector::DotProduct(Into, Cross) <= 0.0)
				{
					const int32 PrevMark = FMath::Max(0, M - 1);
					const FString PrevName = MarkValues.IsValidIndex(PrevMark) ? JsonString(MarkValues[PrevMark]->AsObject(), TEXT("name")) : FString::FromInt(PrevMark);
					OutError = FString::Printf(TEXT("mark %s: the %s over %s takes off at %s, but the walk into that take-off heads away from the obstacle (%.0f deg off the crossing) - the character would have to turn round on the spot into the clip. Its clip %s takes off %.0f cm before the face: move mark %s further back than that, or give the leg a standing clip (beat_clips.json gait \"stand\") - nothing simulated."),
						*MarkName, RC::TraversalClassName(Item.Resolved.Geometry.Class), *Item.Event.ObstaclePath, *S.DrivenPoints[P.Piece.TakeOffDrivenIndex].ToCompactString(),
						FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Into, Cross), -1.0, 1.0))),
						*Item.Resolved.Entry.ObjectPath, Item.Resolved.Clip.TakeOffToLedgeCm, *PrevName);
					return false;
				}
			}
			const FString& ClipPath = Item.Resolved.Entry.ObjectPath;
			FString ClipError;
			if (!TheatreBeatClips::LoadPlayable(ClipPath, P.Montage, P.ClipFacts, ClipError) || !P.Montage.IsValid())
			{
				OutError = FString::Printf(TEXT("mark %s: the %s clip %s cannot be played: %s"), *MarkName, *Item.Event.Kind, *ClipPath, *ClipError);
				return false;
			}
			TRM::ReadMontageFacts(P.Montage.Get(), P.Facts);
			if (!P.Facts.bHasRootMotion)
			{
				OutError = FString::Printf(TEXT("mark %s: the %s clip %s has no root motion - a traversal clip carries the character over / onto the obstacle."),
					*MarkName, *Item.Event.Kind, *ClipPath);
				return false;
			}
			TRM::ComputeRootTrackFacts(P.Facts, Dt, TOptional<double>(), P.Track);
			const RC::FCrossingGeometry& G = Item.Resolved.Geometry;
			P.Ledges.FrontLedge = G.CrossPoint;
			P.Ledges.CrossDirection = G.CrossDirection;
			P.Ledges.BackLedge = G.CrossPoint + G.CrossDirection * G.DepthCm;
			P.Ledges.FloorZ = RC::EndsOnTop(G.Class) ? G.NearGroundZ : Item.Resolved.Crossing.Landing.Z;
			if (IsVaultDropPlay(P))
			{
				// 2026-11-11 VAULT-THEN-DROP (decision 3): a hurdle's BackFloor window is warped onto the TAKE-OFF's surface, never metres down
				// onto the far floor - the clip lands its root back at the take-off's height at C (the planner's hand-off) and the fall does the
				// rest. (Crossing.Landing is the fall's landing now; the walk vault has no BackFloor window, so this only moves a hurdle's.)
				P.Ledges.FloorZ = Item.Resolved.Crossing.TakeOff.Z;
				const TheatreRouteJump::FVaultDropResult& V = Item.Resolved.VaultDrop;
				if (V.Plan.Steps < 1 || !(V.Plan.Dt > 0.0) || !FMath::IsNearlyEqual(V.Plan.Dt, Dt, 1e-12) || V.ClipSteps < 1)
				{
					OutError = FString::Printf(TEXT("internal: mark %s: the vault-then-drop was planned with %d clip + %d fall steps of %.6f s, not this bake's %.6f s steps."),
						*MarkName, V.ClipSteps, V.Plan.Steps, V.Plan.Dt, Dt);
					return false;
				}
			}
			TArray<int32> Skipped;
			FString TargetError;
			if (!TRM::BuildWarpTargets(P.Facts, P.Ledges, P.Track.ApproachDirLocal, P.Targets, P.BackFloor, Skipped, TargetError))
			{
				OutError = FString::Printf(TEXT("mark %s: the %s clip %s: %s"), *MarkName, *Item.Event.Kind, *ClipPath, *TargetError);
				return false;
			}
			for (const int32 W : Skipped)
			{
				if (P.Facts.Windows.IsValidIndex(W))
				{
					R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the clip %s's warp window '%s' names no target this bake sets - that window is not warped"),
						*MarkName, *ClipPath, *P.Facts.Windows[W].Target.ToString()));
				}
			}
		}
		return true;
	}

	/**
	 * Doc 95 "As built (beats after a get-up)": checks and loads, BEFORE the session begins, what plays after a victim's get-up - the beats
	 * Plan.AfterGetUpFrom.. of its takedown's mark (TimingMark: their parsed input). Their play steps are built when the get-up ENDS
	 * (SimPairAfterGetUpStep: TheatreRouteTiming::BuildAfterGetUpSteps from the stood-up yaw); here they are built once from a placeholder
	 * yaw only to refuse now whatever could not play then (a kind that may not follow a get-up, a look-around with no clip), and to load each
	 * look-around's clip into R.OverlayMontages in step order - the order the run rebuilds them in. A turn with a target must face the
	 * attacker tied to this takedown (theatre_py PAIR_AFTER_TARGET, mirrored): its yaw is resolved at the run from that attacker's END spot.
	 */
	static bool PrepareAfterGetUp(FTheatreGenAnimBakeRun& R, const TheatreRouteTiming::FMarkPlan& Plan, const TheatreRouteTiming::FMarkInput& TimingMark,
		const TheatreRouteTiming::FOptions& TimingOptions, FTheatreGenAnimBakeRun::FRoutePairPlay& Pair, FString& OutError)
	{
		if (!TimingMark.Beats.IsValidIndex(Pair.BeatIndex) || Plan.AfterGetUpFrom != Pair.BeatIndex + 1)
		{
			OutError = FString::Printf(TEXT("internal: mark %s: the beats after the get-up start at %d, the takedown is beat %d."), *Plan.Name, Plan.AfterGetUpFrom, Pair.BeatIndex);
			return false;
		}
		Pair.AfterGetUpFrom = Plan.AfterGetUpFrom;
		Pair.AfterGetUpMark = TimingMark;
		Pair.AfterGetUpOptions = TimingOptions;
		const TheatreRouteTiming::FBeatInput& Takedown = TimingMark.Beats[Pair.BeatIndex];
		for (int32 K = Pair.AfterGetUpFrom; K < Pair.AfterGetUpMark.Beats.Num(); ++K)
		{
			const TheatreRouteTiming::FBeatInput& B = Pair.AfterGetUpMark.Beats[K];
			if (B.Kind != TEXT("turn") || B.TurnDegrees.IsSet() || B.Target.IsEmpty())
			{
				continue; // turn_degrees / faceDirection / idle / lookAround: planned as they are
			}
			if (!Takedown.PairFollowerPrims.Contains(B.Target))
			{
				OutError = FString::Printf(TEXT("mark %s beat %s (turn): after the get-up a turn can face only the attacker tied to the takedown (%s), not %s (PAIR_AFTER_TARGET)."),
					*Plan.Name, *B.Name, Takedown.PairFollowerPrims.Num() > 0 ? *FString::Join(Takedown.PairFollowerPrims, TEXT(", ")) : TEXT("none is tied"), *B.Target);
				return false;
			}
			Pair.AfterFaceAttackerBeats.Add(K);
			Pair.AfterFaceAttackerName = FPaths::GetCleanFilename(B.Target);
		}
		TheatreRouteTiming::FMarkInput Check = Pair.AfterGetUpMark;
		for (const int32 K : Pair.AfterFaceAttackerBeats)
		{
			Check.Beats[K].FaceYawDeg = 0.0; // placeholder: the run resolves it from the attacker's end spot
		}
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		if (!TheatreRouteTiming::BuildAfterGetUpSteps(Check, Pair.AfterGetUpFrom, 0.0, TimingOptions, Steps, Refusal))
		{
			OutError = FString::Printf(TEXT("after the get-up: %s"), *Refusal);
			return false;
		}
		for (const TheatreRouteTiming::FPlayStep& Step : Steps)
		{
			if (Step.Kind != TheatreRouteTiming::EPlayStep::Montage)
			{
				continue;
			}
			// The montage that PLAYS, made by the very function whose facts timed the beat (the main queue's rule, StartRouteBake).
			TStrongObjectPtr<UAnimMontage> Montage;
			TheatreBeatClips::FClipFacts Facts;
			FString ClipError;
			if (!TheatreBeatClips::LoadPlayable(Step.ClipPath, Montage, Facts, ClipError))
			{
				OutError = FString::Printf(TEXT("mark %s beat %s (%s), after the get-up: %s"), *Plan.Name, *Step.BeatName, *Step.BeatKind, *ClipError);
				return false;
			}
			if (Facts.ObjectPath != Step.ClipPath || !FMath::IsNearlyEqual(Facts.PlaySeconds, Step.ClipSeconds, 1e-9))
			{
				OutError = FString::Printf(TEXT("internal: mark %s beat %s: the plan timed %s at %.6f s but the playable clip is %s at %.6f s."),
					*Plan.Name, *Step.BeatName, *Step.ClipPath, Step.ClipSeconds, *Facts.ObjectPath, Facts.PlaySeconds);
				return false;
			}
			Pair.AfterOverlayIndices.Add(R.OverlayMontages.Num());
			R.OverlayMontages.Add(MoveTemp(Montage));
			R.OverlayFacts.Add(Facts);
		}
		return true;
	}

	/** Doc 108: a prim target's centre in UE world cm, from the stage actor's generated components AS THE STAGE SHOWS THEM WHEN THE BAKE
	 *  STARTS (a moving target is not followed - doc 108b). The bounds' centre of every primitive under the prim; its location without one. */
	static bool ResolvePrimCentre(AUsdStageActor& StageActor, const FString& PrimPath, FVector& Out)
	{
		USceneComponent* Root = StageActor.GetGeneratedComponent(PrimPath);
		if (!Root)
		{
			return false;
		}
		FBox Box(ForceInit);
		TArray<USceneComponent*> Children;
		Root->GetChildrenComponents(/*bIncludeAllDescendants=*/true, Children);
		Children.Add(Root);
		for (USceneComponent* C : Children)
		{
			if (const UPrimitiveComponent* P = Cast<UPrimitiveComponent>(C))
			{
				Box += P->Bounds.GetBox();
			}
		}
		Out = Box.IsValid ? Box.GetCenter() : Root->GetComponentLocation();
		return true;
	}

	/**
	 * Doc 108 stream C: the take's upper-body track, ONCE, before the session begins (every refusal precedes it): the clip references
	 * (the fingerprint's ";upperclips="), the weapon, the clips (UpperBody slot, sequences only, root still), the item times from the PLAN
	 * (TheatreUpperBody::ResolveSpans - _route_upper.resolve_times), the timed validity (TimedProblems: invalid refuses, amber warns),
	 * the targets, the support hand's foregrip, the montage cues, the slot / group check. A take with no items and no perform beat leaves
	 * R.Upper null and returns true at once.
	 */
	static bool PrepareRouteUpperBody(FTheatreGenAnimBakeRun& R, const TArray<TSharedPtr<FJsonValue>>& MarkValues,
		const TArray<TSharedPtr<FJsonValue>>* UpperValues, const TArray<TSharedPtr<FJsonValue>>* WeaponValues,
		const TheatreGenAnimSolver::FSolveResult& Solved, AUsdStageActor& StageActor, const USkeletalMeshComponent& SimMeshCdo, FString& OutError)
	{
		namespace TUB = TheatreUpperBody;
		TUB::FClipRefs Refs;
		if (!TUB::CollectClipRefs(UpperValues, MarkValues, WeaponValues, Refs, OutError))
		{
			OutError = FString::Printf(TEXT("upper body: %s"), *OutError);
			return false;
		}
		if (!Refs.HasAny())
		{
			return true;
		}
		TSharedPtr<FTheatreGenAnimBakeRun::FRouteUpperPlay> Upper = MakeShared<FTheatreGenAnimBakeRun::FRouteUpperPlay>();
		Upper->Refs = Refs;
		Upper->UpperClipsMd5 = TUB::UpperClipsHash(Refs);
		R.Upper = Upper;
		if (Refs.Items.Num() == 0)
		{
			return true; // perform beats only: they play through the mark queue (the overlay montage), nothing more here
		}
		const TArray<TUB::FItem>& Items = Refs.Items;

		// ---- the weapon (get_route_take's upper_weapon; Python's UPPER_NO_WEAPON already blocks `bakeable` - checked again, never guessed).
		TUB::FWeapon Weapon;
		if (WeaponValues && !TUB::ParseWeaponJson(*WeaponValues, Weapon, OutError))
		{
			return false;
		}
		const bool bNeedsWeapon = Items.ContainsByPredicate([](const TUB::FItem& It) { return It.Kind != TUB::EKind::Gesture; });
		if (bNeedsWeapon && !Weapon.bHeld)
		{
			OutError = TEXT("UPPER_NO_WEAPON: the take has a weapon stance / action but the character holds no weapon in a hand (a prop take's hold on hand_r / hand_l, on a prop whose theatre:hold:weapon is rifle / pistol / shotgun). Nothing simulated.");
			return false;
		}

		// ---- the clips: stance poses + actions, resolved per weapon, made in the UpperBody slot (sequences only), root still.
		TUB::FCatalogue Catalogue;
		FString CatalogueError;
		const bool bCatalogue = bNeedsWeapon && TUB::LoadUpperCatalogue(Catalogue, CatalogueError);
		if (bNeedsWeapon && !bCatalogue)
		{
			OutError = FString::Printf(TEXT("upper body: %s. Nothing simulated."), *CatalogueError);
			return false;
		}
		TMap<int32, TUB::FClipInfo> Clips;
		TMap<FString, double> ActionSeconds;
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			const TUB::FItem& It = Items[I];
			FString Path;
			if (It.Kind == TUB::EKind::Stance)
			{
				Path = TUB::StancePoseClip(Catalogue, Weapon.Weapon, It.Stance);
				if (Path.IsEmpty())
				{
					if (It.Stance != TEXT("carry"))
					{
						R.Warnings.AddUnique(FString::Printf(TEXT("stance %s: beat_clips.json lists no upper.%s.stance.%s pose - the arms stay motion matching's (only the aim offset and the support hand change)"),
							*It.Name, *Weapon.Weapon, *It.Stance));
					}
					continue;
				}
			}
			else if (It.Kind == TUB::EKind::Action)
			{
				FString How, WhyNot;
				bool bNotForWeapon = false;
				if (!TUB::SelectUpperClip(Catalogue, Weapon.Weapon, It.Clip, Path, How, WhyNot, bNotForWeapon))
				{
					OutError = FString::Printf(TEXT("upper-body item %s: %s. Nothing simulated."), *It.Name, *WhyNot);
					return false;
				}
			}
			else
			{
				continue; // gestures play no clip
			}
			TheatreBeatClips::FPlayableOptions Options;
			Options.Slot = TUB::UpperBodySlotName();
			TStrongObjectPtr<UAnimMontage> Montage;
			TheatreBeatClips::FClipFacts Facts;
			FString ClipError, WhyNot;
			if (!TheatreBeatClips::LoadPlayable(Path, Options, Montage, Facts, ClipError))
			{
				OutError = FString::Printf(TEXT("upper-body item %s (%s): %s. Nothing simulated."), *It.Name, *Path, *ClipError);
				return false;
			}
			if (!TheatreBeatClips::CheckSkeleton(*Montage, WhyNot))
			{
				OutError = FString::Printf(TEXT("upper-body item %s (%s): %s. Nothing simulated."), *It.Name, *Path, *WhyNot);
				return false;
			}
			// An upper-body clip never moves the character; one whose root track moves would feed the root-motion consumer (traversal /
			// pair takes extract montage root motion) - refused, with the fix.
			if (Facts.bSourceRootMotionFlag && Facts.RootMaxTranslationCm > TheatreBeatClips::GOverlayMaxRootTranslationCm)
			{
				OutError = FString::Printf(TEXT("upper-body item %s: clip %s has root motion on and its root moves up to %.1f cm - an upper-body clip never moves the character; turn root motion off on the sequence. Nothing simulated."),
					*It.Name, *Facts.ObjectPath, Facts.RootMaxTranslationCm);
				return false;
			}
			if (It.Kind == TUB::EKind::Action && !It.Clip.StartsWith(TEXT("/")))
			{
				const TOptional<bool> Said = TUB::CatalogueAdditive(Catalogue, Weapon.Weapon, It.Clip);
				if (Said.IsSet() && *Said != Facts.bAdditive)
				{
					R.Warnings.AddUnique(FString::Printf(TEXT("action %s: beat_clips.json says upper.%s.%s is %sadditive but the asset %s is %s - it plays as the asset says"),
						*It.Name, *Weapon.Weapon, *It.Clip, *Said ? TEXT("") : TEXT("not "), *Facts.ObjectPath, Facts.bAdditive ? TEXT("additive") : TEXT("not additive")));
				}
			}
			TUB::FClipInfo Info;
			Info.Path = Facts.ObjectPath;
			Info.Seconds = Facts.PlaySeconds;
			Info.bAdditive = Facts.bAdditive;
			Clips.Add(I, Info);
			if (It.Kind == TUB::EKind::Action)
			{
				ActionSeconds.Add(It.Name, Facts.PlaySeconds);
			}
		}

		// ---- the times: the PLAN's arrive / leave per mark (the preview's numbers), the take end = the shot's last frame.
		TMap<FString, TUB::FMarkTime> MarkTimes;
		for (int32 M = 0; M < R.RoutePlan.Marks.Num() && M < Solved.Marks.Num(); ++M)
		{
			TUB::FMarkTime T;
			T.Arrive = Solved.Marks[M].ArrivalTimeSec;
			T.Leave = Solved.Marks[M].DepartureTimeSec;
			MarkTimes.Add(R.RoutePlan.Marks[M].Name, T);
		}
		const TArray<TUB::FSpan> Spans = TUB::ResolveSpans(Items, MarkTimes, TOptional<double>(R.LastSeconds), ActionSeconds);
		TArray<TUB::FWindow> Windows;
		for (const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P : R.Traversals)
		{
			TUB::FWindow W;
			W.Start = P.Piece.TakeOffTimeSec;
			W.End = P.Piece.LandingTimeSec;
			Windows.Add(W);
		}
		TArray<FString> Invalid;
		for (const TUB::FProblem& P : TUB::TimedProblems(Items, Spans, Windows))
		{
			const FString Line = FString::Printf(TEXT("%s: %s"), *P.Code, *P.Detail);
			if (P.bAmber)
			{
				R.Warnings.AddUnique(Line);
			}
			else
			{
				Invalid.Add(Line);
			}
		}
		if (Invalid.Num() > 0)
		{
			OutError = FString::Printf(TEXT("the upper-body track is INVALID: %s. Nothing simulated."), *FString::Join(Invalid, TEXT("; ")));
			return false;
		}

		// ---- the track.
		TSharedPtr<TUB::FTrack> Track = MakeShared<TUB::FTrack>();
		Track->Traversals = Windows;
		Track->Weapon = Weapon;
		for (const TUB::FSpan& Span : Spans)
		{
			const TUB::FItem& It = Items[Span.Item];
			if (!Span.Start.IsSet() || !Span.End.IsSet())
			{
				OutError = FString::Printf(TEXT("upper-body item %s: its time cannot be resolved (end rule %s; is its anchor mark %s in the take?). Nothing simulated."),
					*It.Name, *Span.EndRule, It.AnchorMark.IsEmpty() ? TEXT("(shot start)") : *It.AnchorMark);
				return false;
			}
			TUB::FTrackItem TI;
			TI.Item = It;
			TI.Start = *Span.Start;
			TI.End = *Span.End;
			// 2026-11-20: a stance from the shot start / to the take end is held through the stored pre-roll / to the hard cap, never
			// blended on the shot's first / last frames (the recording's own edges: the warm-up's first second, last + hard cap).
			TUB::HoldOpenStanceEdges(TI, Span, -R.Range.PreRollSeconds, R.Range.LastSeconds + R.Range.HardCapAfterLastSeconds);
			auto Resolve = [&StageActor, &It, &OutError](const FString& Value, const TCHAR* What, bool& bWorld, FVector& World, bool* bSelf, FVector* Self)
			{
				if (Value.IsEmpty())
				{
					return true;
				}
				if (TheatreUpperBody::ParseXyz(Value, TEXT("point:"), World))
				{
					bWorld = true;
					return true;
				}
				if (bSelf && TheatreUpperBody::ParseXyz(Value, TEXT("self:"), *Self))
				{
					*bSelf = true;
					return true;
				}
				if (Value.StartsWith(TEXT("/")) && ResolvePrimCentre(StageActor, Value, World))
				{
					bWorld = true;
					return true;
				}
				OutError = FString::Printf(TEXT("UPPER_TARGET_MISSING: upper-body item %s's %s %s is not on the stage (or not a point). Nothing simulated."), *It.Name, What, *Value);
				return false;
			};
			if (!Resolve(It.AimTarget, TEXT("aimTarget"), TI.bAimWorld, TI.AimWorld, nullptr, nullptr)
				|| !Resolve(It.Target, TEXT("target"), TI.bTargetWorld, TI.TargetWorld, &TI.bTargetSelf, &TI.TargetSelf))
			{
				return false;
			}
			Track->Items.Add(MoveTemp(TI));
		}
		// The straight-wrist rule's reference (the hand's REF-POSE rotation relative to its forearm) and the bones the driver reads.
		const USkeletalMesh* SimMesh = SimMeshCdo.GetSkeletalMeshAsset();
		if (!SimMesh)
		{
			OutError = TEXT("upper body: the simulation proxy's sim mesh has no skeletal mesh asset. Nothing simulated.");
			return false;
		}
		const FReferenceSkeleton& Ref = SimMesh->GetRefSkeleton();
		static const TCHAR* const Hands[2] = { TEXT("hand_l"), TEXT("hand_r") };
		static const TCHAR* const Forearms[2] = { TEXT("lowerarm_l"), TEXT("lowerarm_r") };
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const int32 HandIndex = Ref.FindBoneIndex(Hands[Side]);
			const int32 ForearmIndex = Ref.FindBoneIndex(Forearms[Side]);
			if (HandIndex == INDEX_NONE || ForearmIndex == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("upper body: the sim skeleton (%s) has no %s / %s bone - the driver's hand goals are for the UEFN / UE5 mannequin. Nothing simulated."),
					*GetPathNameSafe(SimMesh), Hands[Side], Forearms[Side]);
				return false;
			}
			const FTransform HandCs = FAnimationRuntime::GetComponentSpaceTransformRefPose(Ref, HandIndex);
			const FTransform ForearmCs = FAnimationRuntime::GetComponentSpaceTransformRefPose(Ref, ForearmIndex);
			Track->HandRefLocal[Side] = HandCs.GetRelativeTransform(ForearmCs).GetRotation();
		}
		if (bNeedsWeapon && !Weapon.SupportPointInHandCm.IsSet())
		{
			R.Warnings.AddUnique(FString::Printf(TEXT("%s has no theatre:hold:foregrip: the support hand is not placed on it - it follows the stance clip (set the foregrip point on the prop)"),
				*FPaths::GetCleanFilename(Weapon.Prop)));
		}

		// ---- the cues and their montages; the slot must exist and sit in its own group (a shared group would be stopped by every
		// look-around / perform / traversal montage - Montage_Play stops the whole group of the montage it starts).
		Upper->Cues = TUB::BuildCues(*Track, Clips);
		for (const TUB::FCue& Cue : Upper->Cues)
		{
			TheatreBeatClips::FPlayableOptions Options;
			Options.Slot = Cue.bAdditive ? TUB::UpperBodyAdditiveSlotName() : TUB::UpperBodySlotName();
			Options.BlendInSeconds = Cue.BlendInSeconds;
			Options.BlendOutSeconds = Cue.BlendOutSeconds;
			Options.LoopCount = Cue.ClipSeconds > 0.0 ? Cue.LengthSeconds / Cue.ClipSeconds : 1.0;
			TStrongObjectPtr<UAnimMontage> Montage;
			FString ClipError;
			if (!TheatreBeatClips::MakeSlotMontage(Cue.ClipPath, Options, Montage, ClipError))
			{
				OutError = FString::Printf(TEXT("upper body, %s: %s. Nothing simulated."), *Cue.What, *ClipError);
				return false;
			}
			Upper->CueMontages.Add(MoveTemp(Montage));
		}
		if (Upper->Cues.Num() > 0)
		{
			const USkeleton* Skeleton = SimMesh->GetSkeleton();
			const FName Slot = TUB::UpperBodySlotName();
			if (!Skeleton || !Skeleton->ContainsSlotName(Slot))
			{
				OutError = FString::Printf(TEXT("upper body: the sim skeleton %s has no '%s' slot - add it (Anim Slot Manager, in its OWN group, doc 108 section 5) and the slot node to the ABP. Nothing simulated."),
					*GetPathNameSafe(Skeleton), *Slot.ToString());
				return false;
			}
			if (Skeleton->GetSlotGroupName(Slot) == Skeleton->GetSlotGroupName(TheatreBeatClips::SlotName()))
			{
				OutError = FString::Printf(TEXT("upper body: the '%s' slot is in group '%s', the same group as '%s' - every look-around / perform / traversal montage would stop the stance. Move '%s' to its own slot group (Anim Slot Manager). Nothing simulated."),
					*Slot.ToString(), *Skeleton->GetSlotGroupName(Slot).ToString(), *TheatreBeatClips::SlotName().ToString(), *Slot.ToString());
				return false;
			}
			// Additive actions have their own slot (TUB::UpperBodyAdditiveSlotName: one slot weighs all its montages together).
			const bool bAnyAdditive = Upper->Cues.ContainsByPredicate([](const TUB::FCue& Cue) { return Cue.bAdditive; });
			const FName AddSlot = TUB::UpperBodyAdditiveSlotName();
			if (bAnyAdditive && !Skeleton->ContainsSlotName(AddSlot))
			{
				OutError = FString::Printf(TEXT("upper body: an additive action (fire) needs the '%s' slot on the sim skeleton %s - add it (Anim Slot Manager, group '%s') and a Slot '%s' node in the ABP right after Slot '%s'. Nothing simulated."),
					*AddSlot.ToString(), *GetPathNameSafe(Skeleton), *Skeleton->GetSlotGroupName(Slot).ToString(), *AddSlot.ToString(), *Slot.ToString());
				return false;
			}
			if (bAnyAdditive && Skeleton->GetSlotGroupName(AddSlot) == Skeleton->GetSlotGroupName(TheatreBeatClips::SlotName()))
			{
				OutError = FString::Printf(TEXT("upper body: the '%s' slot is in group '%s', the same group as '%s' - every look-around / perform / traversal montage would stop the fire. Move it to group '%s' (Anim Slot Manager). Nothing simulated."),
					*AddSlot.ToString(), *Skeleton->GetSlotGroupName(AddSlot).ToString(), *TheatreBeatClips::SlotName().ToString(), *Skeleton->GetSlotGroupName(Slot).ToString());
				return false;
			}
		}
		Upper->Track = Track;

		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  UPPER BODY: %d item(s), weapon %s (%s, %s hand, support point %s), %d montage cue(s), %d traversal window(s), clips md5 %s"),
			Items.Num(), Weapon.bHeld ? *Weapon.Weapon : TEXT("none"), Weapon.bHeld ? *FPaths::GetCleanFilename(Weapon.Prop) : TEXT("-"),
			Weapon.WeaponHand == TUB::EHand::Left ? TEXT("left") : TEXT("right"),
			Weapon.SupportPointInHandCm.IsSet() ? *Weapon.SupportPointInHandCm->ToCompactString() : TEXT("none"), Upper->Cues.Num(), Windows.Num(), *Upper->UpperClipsMd5);
		for (const TUB::FTrackItem& TI : Track->Items)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    item %s: %.3fs .. %.3fs (blend %.2f / %.2f)"), *TI.Item.Name, TI.Start, TI.End, TI.Item.BlendInSeconds, TI.Item.BlendOutSeconds);
		}
		for (const TUB::FCue& Cue : Upper->Cues)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    cue %s: %s at %.3fs for %.3fs (x%.3f), blend %.2f / %.2f%s%s"), *Cue.What, *Cue.ClipPath, Cue.StartSeconds,
				Cue.LengthSeconds, Cue.ClipSeconds > 0.0 ? Cue.LengthSeconds / Cue.ClipSeconds : 0.0, Cue.BlendInSeconds, Cue.BlendOutSeconds,
				Cue.bAdditive ? TEXT(", additive") : TEXT(""), Cue.bStopGroup ? TEXT(", replaces the stance pose") : TEXT(""));
		}
		return true;
	}
}

bool UTheatreGenAnimBaker::StartRouteBake(const FString& TakePath, const FTheatreGenAnimBakeOptions& Options, FString& OutError)
{
#if !(USE_USD_SDK && WITH_EDITOR)
	OutError = TEXT("the Route baker needs USE_USD_SDK && WITH_EDITOR.");
	return false;
#else
	// ---- The shared refusals, mirrored from StartBake in the same order (one baker: one bake at a time, one clock).
	if (Run.IsValid())
	{
		OutError = FString::Printf(TEXT("a bake of %s is already running (Theatre.Route.Bake.Cancel / Theatre.GenAnim.Bake.Cancel stops it)."), *Run->TakePath);
		return false;
	}
	// Doc 92 P3: between two takes of a Play / Record batch Run is empty, but the batch owns the baker - only it starts takes then.
	if (Batch.bOpen && !bBatchStartingTake)
	{
		OutError = TEXT("a Play / Record batch is running on the timeline bar (Esc, or Theatre.Route.Bake.Cancel, stops it).");
		return false;
	}
	// Doc 94 5.4: a bake that WRITES reads the leader's recorded arrival only - never a kept simulation's.
	if (Options.SyncBasis.Num() > 0 && !Options.bSimulateOnly)
	{
		OutError = TEXT("internal: a sync basis (kept leader simulations) was given to a bake that writes - Record bakes against the leaders' recordings only.");
		return false;
	}
	if (FFixedStepClock::IsAnyEngaged())
	{
		OutError = TEXT("FApp's fixed step is owned by another run (a RecordSpike / RecordPathSpike / ReadbackSpike.Record? Theatre.GenAnim.RecordSpike.Abort stops it).");
		return false;
	}
	{
		FString Who;
		if (TheatreAgentActivity::IsAgentTurnActive(&Who))
		{
			OutError = FString::Printf(TEXT("An agent turn is running (%s). Wait for it to finish or stop it, then bake."), *Who);
			return false;
		}
	}
	// The agent bridge treats the bake as running from here (the snapshot / solve / Python calls below), exactly as for GenAnim.
	const TheatreAgentActivity::FScopedBakeStarting StartingScope(TakePath);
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
	for (const TCHAR* Override : { TEXT("Theatre.Nav.DriverSpeedCmS"), TEXT("Theatre.Nav.DriverAccelCmS2"), TEXT("Theatre.Nav.Group.MarkApproachDecelCmS2") })
	{
		const float Value = ReadCVarFloat(Override, -1.0f);
		if (Value > 0.0f)
		{
			OutError = FString::Printf(TEXT("%s = %.1f overrides the solver's per-leg speed / measured ramps - set it to -1 for a bake."), Override, Value);
			return false;
		}
	}
	// Doc 92: simulating a take again (Play) or baking it (Record, console) drops its kept preview NOW, before the stage is read below -
	// removing the session payload resyncs the character, and the ground-trace ignore list (GatherCharacterComponents) must see the
	// components the sim runs against. (Nothing is kept outside choreoGRAPH, so a console bake there finds nothing to drop.)
	DiscardRoutePreview(TakePath, Options.bSimulateOnly ? TEXT("it is being simulated again") : TEXT("it is being baked"));

	TSharedPtr<FTheatreGenAnimBakeRun> R = MakeShared<FTheatreGenAnimBakeRun>();
	R->Kind = ETakeKind::Route;
	R->TakePath = TakePath;
	R->Options = Options;
	R->bDeterminism = Options.bAllowDeterminismRerun && CVarGenAnimBakeVerifyRootDeterminism.GetValueOnGameThread() != 0;
	R->NumRuns = R->bDeterminism ? 2 : 1;
	R->Shot = Shot;
	R->World = World;
	R->StartWall = FPlatformTime::Seconds();
	R->bLegacyRange = false; // Route bakes ALWAYS run the extended range (record_route_bake refuses anything else)
	R->bWalkOn = false;      // a walk-on GOAL is refused below

	if (!TheatreGenAnim::GetDispatchContext(Shot, R->StagePath, R->ShotId, OutError))
	{
		OutError = FString::Printf(TEXT("GetDispatchContext: %s"), *OutError);
		return false;
	}
	UTheatreGenAnimSettings::Get().DumpToLog(FString::Printf(TEXT("route bake start: %s"), *TakePath));

	// ---- 1. SNAPSHOT (querylib.get_route_take, settings omitted exactly as the projection does - doc 81 F8). The input / island
	// hashes recorded later are THIS response's, never recomputed (no TOCTOU).
	TArray<TSharedPtr<FJsonValue>> MarkValues;
	/** Doc 94 S6: the synced marks, the leader's number from the snapshot (empty for an unsynced take). */
	TArray<TheatreRouteSyncPreview::FMarkSync> MarkSyncs;
	/** Slice X5: the last bake's traversal rows (the record's), for the detector's hysteresis (PreviousClimb). */
	TArray<TSharedPtr<FJsonValue>> PreviousTraversalRows;
	/** Doc 108 stream C: the snapshot's `upper` items and `upper_weapon` rows (absent keys = null below: a take without them). */
	TArray<TSharedPtr<FJsonValue>> UpperValues;
	TArray<TSharedPtr<FJsonValue>> WeaponValues;
	bool bHasUpperValues = false;
	bool bHasWeaponValues = false;
	/** sitOn S1: the `probed` the snapshot was taken with (null = none). */
	TSharedPtr<FJsonObject> SnapshotProbed;
	/** Doc 129 ("Loosen a group"): the take's Loose values, read from the snapshot by THE parse the preview runs too (nothing on a take
	 *  without one). */
	TheatreRouteTiming::FLooseValues Loose;
	{
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), R->StagePath);
		Kwargs->SetStringField(TEXT("shot"), R->ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		// sitOn S1: the seat heights the projection last probed for this shot (nothing on a shot without sits: the kwargs are unchanged). A
		// take that sits is re-snapshotted below with its OWN fresh probe when that differs (ResolveSitTake, after the stage is found).
		TheatreRouteSit::AddProbedKwarg(*Kwargs, R->StagePath, R->ShotId);
		SnapshotProbed = Kwargs->HasField(TEXT("probed")) ? Kwargs->GetObjectField(TEXT("probed")) : TSharedPtr<FJsonObject>();
		if (Options.SyncBasis.Num() > 0)
		{
			// Doc 94 6.3 rule 3 (Play batch): the would-be hashes against the kept leaders; the projection's hash is the one without them.
			Kwargs->SetObjectField(TEXT("sync_basis"), SyncBasisToJson(Options.SyncBasis));
			const UTheatreRouteTake* Projected = TheatreRoute::FindTakeByPath(Shot, TakePath);
			R->ProjectedInputHash = Projected ? Projected->GetInputHash() : FString();
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Bake %s: snapshot with sync_basis (kept leader simulations): %s"), *TakePath, *DescribeSyncBasis(Options.SyncBasis));
		}
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		if (!TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError))
		{
			OutError = FString::Printf(TEXT("querylib.get_route_take refused (hard states and invalid takes raise): %s"), *PyError);
			return false;
		}
		const TSharedPtr<FJsonObject> Take = Result.IsValid() ? Result->AsObject() : nullptr;
		double ShotStart = 0.0;
		bool bBakeable = false;
		FString Body;
		const TSharedPtr<FJsonObject>* Island = nullptr;
		if (!Take.IsValid() || !Take->TryGetStringField(TEXT("input_hash"), R->InputHash) || !Take->TryGetStringField(TEXT("state"), R->SnapshotState)
			|| !Take->TryGetBoolField(TEXT("bakeable"), bBakeable) || !Take->TryGetNumberField(TEXT("shot_start_frame"), ShotStart)
			|| !Take->TryGetNumberField(TEXT("fps"), R->Fps) || !Take->TryGetStringField(TEXT("prim_path"), R->CharacterPath)
			|| !Take->TryGetStringField(TEXT("body"), Body) || !Take->TryGetStringField(TEXT("route_file"), R->RouteFile)
			|| !Take->TryGetObjectField(TEXT("island"), Island) || !Island)
		{
			OutError = TEXT("get_route_take's result is missing input_hash/state/bakeable/shot_start_frame/fps/prim_path/body/route_file/island.");
			return false;
		}
		// The BEGIN line's out-of-date check only (the same field the Route take projection compares, TheatreRouteTake.cpp).
		const TSharedPtr<FJsonObject>* BakeRecord = nullptr;
		if (Take->TryGetObjectField(TEXT("bake"), BakeRecord) && BakeRecord && BakeRecord->IsValid())
		{
			(*BakeRecord)->TryGetStringField(TEXT("solver_fingerprint"), R->SnapshotBakeFingerprint);
			PreviousTraversalRows = JsonArray(*BakeRecord, TEXT("traversals"));
		}
		MarkValues = JsonArray(Take, TEXT("marks"));
		bHasUpperValues = Take->HasField(TEXT("upper"));
		UpperValues = JsonArray(Take, TEXT("upper"));
		bHasWeaponValues = Take->HasField(TEXT("upper_weapon"));
		WeaponValues = JsonArray(Take, TEXT("upper_weapon"));
		if (Body != TEXT("character"))
		{
			OutError = FString::Printf(TEXT("%s has body '%s': only CHARACTER Route takes are baked here (props and cameras are later work)."), *TakePath, *Body);
			return false;
		}
		// B5 (2026-12-14): theatre_py's one rig rule (_route_take.rig_verdict). Absent (an older theatre_py) = the kit Manny path: such a
		// theatre_py still refuses converted characters as not bakeable, so nothing converted reaches here without the key.
		R->bRouteRig = JsonString(Take, TEXT("rig")) == TEXT("converted");
		if (R->bRouteRig)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Bake %s: %s is a CONVERTED DCC character - written through its own retarget (%s)."),
				*TakePath, *R->CharacterPath, TheatreShotSim::GRouteRigCodeVersion);
		}
		static const TCHAR* Bakeable[] = { TEXT("NEVER_BAKED"), TEXT("MISSING_ARTIFACT"), TEXT("STALE"), TEXT("FRESH") };
		bool bKnownState = false;
		for (const TCHAR* State : Bakeable)
		{
			bKnownState |= R->SnapshotState.Equals(State);
		}
		if (!bKnownState || !bBakeable)
		{
			TArray<FString> Problems;
			for (const TSharedPtr<FJsonValue>& P : JsonArray(Take, TEXT("problems")))
			{
				Problems.Add(DescribeProblem(P));
			}
			OutError = FString::Printf(TEXT("take state %s is not bakeable%s%s"), *R->SnapshotState, Problems.Num() > 0 ? TEXT(": ") : TEXT(""),
				*FString::Join(Problems, TEXT("; ")));
			return false;
		}
		// One character, on its own: islands (moments, groups, several members) need the island simulation (later work).
		const TSharedPtr<FJsonObject>& Isl = *Island;
		R->IslandId = JsonString(Isl, TEXT("island_id"));
		R->IslandHash = JsonString(Isl, TEXT("island_hash"));
		const TArray<TSharedPtr<FJsonValue>>& Members = JsonArray(Isl, TEXT("members"));
		const TSharedPtr<FJsonObject> Member0 = Members.Num() == 1 && Members[0].IsValid() ? Members[0]->AsObject() : nullptr;
		if (R->IslandId.IsEmpty() || R->IslandHash.IsEmpty() || R->InputHash.IsEmpty())
		{
			OutError = TEXT("the snapshot carries no island id / island hash / input hash - the bake record could not name what it baked.");
			return false;
		}
		if (!Member0.IsValid() || JsonString(Member0, TEXT("take_path")) != TakePath || JsonArray(Isl, TEXT("moment_ids")).Num() > 0 || JsonArray(Isl, TEXT("group_ids")).Num() > 0)
		{
			OutError = FString::Printf(TEXT("%s is not on its own: its island has %d member(s), %d moment(s), %d group(s). Islands are simulated together, which is later work - only a solo character take bakes today."),
				*TakePath, Members.Num(), JsonArray(Isl, TEXT("moment_ids")).Num(), JsonArray(Isl, TEXT("group_ids")).Num());
			return false;
		}
		bool bIslandBakeable = false;
		Isl->TryGetBoolField(TEXT("bakeable"), bIslandBakeable);
		if (!bIslandBakeable)
		{
			TArray<FString> Problems;
			for (const TSharedPtr<FJsonValue>& P : JsonArray(Isl, TEXT("problems")))
			{
				Problems.Add(DescribeProblem(P));
			}
			OutError = FString::Printf(TEXT("the take's island is not bakeable: %s"), *FString::Join(Problems, TEXT("; ")));
			return false;
		}
		// A one-mark take bakes when it is a STANDING take (lead 2026-11-11, TheatreRouteTiming::IsStandingTakeJson): START with no beats,
		// only in-place beats (idle, turn with no target, lookAround, perform, fall), or the standing takedown victim (doc 95). The preview
		// (TheatreRouteSolvePreview), the tray and theatre_py's TAKE_RULES read the same rule. Every other one-mark take keeps the refusal.
		R->bStandingTake = TheatreRouteTiming::IsStandingTakeJson(MarkValues);
		if (MarkValues.Num() < 2 && !R->bStandingTake)
		{
			OutError = FString::Printf(TEXT("the take has %d mark(s); a bake needs a START and at least one more - except a single START whose beats all happen in place (idle, turn by degrees or direction, look around, perform, fall) or that ends in a takedown. A turn toward a target, sit / stand / look at keep the refusal."),
				MarkValues.Num());
			return false;
		}
		// Time origin and the shot's last frame: the snapshot (USD) and UTheatreShots must agree - never a silent pick (doc 53 11.4).
		const int32 SnapshotStart = FMath::RoundToInt(ShotStart);
		if (!FMath::IsNearlyEqual(ShotStart, double(SnapshotStart), 1e-6) || SnapshotStart != Shot->ShotStartFrame.Value)
		{
			OutError = FString::Printf(TEXT("time origin disagreement: the shot root says startTimeCode %.4f, UTheatreShots::ShotStartFrame says %d (doc 53 section 11.4)."),
				ShotStart, Shot->ShotStartFrame.Value);
			return false;
		}
		R->ShotStartFrame = SnapshotStart;
		double ShotEnd = 0.0;
		if (!JsonHasValue(Take, TEXT("shot_end_frame")) || !Take->TryGetNumberField(TEXT("shot_end_frame"), ShotEnd))
		{
			OutError = TEXT("the shot root authors no endTimeCode: a Route bake is cut for the shot's last frame and it is not guessed.");
			return false;
		}
		R->ShotEndFrame = FMath::RoundToInt(ShotEnd);
		if (!FMath::IsNearlyEqual(ShotEnd, double(R->ShotEndFrame), 1e-6) || R->ShotEndFrame != Shot->GetEndFrame().Value || R->ShotEndFrame <= R->ShotStartFrame)
		{
			OutError = FString::Printf(TEXT("the shot's last frame disagrees: the shot root says endTimeCode %.4f, UTheatreShots::EndFrame says %d (start %d). The bake record stores the end it was cut for, so a mismatch would read STALE at once - fix the shot length first."),
				ShotEnd, Shot->GetEndFrame().Value, R->ShotStartFrame);
			return false;
		}
		if (R->Fps <= 0.0 || !FMath::IsNearlyEqual(R->Fps, FMath::RoundToDouble(R->Fps), 1e-9))
		{
			OutError = FString::Printf(TEXT("stage timeCodesPerSecond %.6f is not a positive integer - samples cannot land on stage frames."), R->Fps);
			return false;
		}
		// UTheatreShots::SetEndFrame computes EndFrame at a hard-coded 24 fps (pre-existing): the post-roll and cap built on it would be
		// silently wrong at any other rate. The same refusal as the GenAnim extended range.
		if (!FMath::IsNearlyEqual(R->Fps, 24.0))
		{
			OutError = FString::Printf(TEXT("a Route bake needs a 24 fps stage (UTheatreShots::EndFrame is computed at 24 fps); this one is %.3f fps."), R->Fps);
			return false;
		}
		// Unsaved edits in the route file would be hashed into this bake AND saved by record_route_bake's write of the take record.
		if (IsLayerDirty(R->RouteFile))
		{
			OutError = FString::Printf(TEXT("the route file %s has unsaved edits (an open agent proposal?) - accept / reject them or save first; the bake record would otherwise save them."), *R->RouteFile);
			return false;
		}
		// Beats the take itself marks as not plannable yet (lookAt until its spike) - named, before anything else.
		for (const TSharedPtr<FJsonValue>& D : JsonArray(Take, TEXT("disabled_beats")))
		{
			const TSharedPtr<FJsonObject> DO = D.IsValid() ? D->AsObject() : nullptr;
			OutError = FString::Printf(TEXT("mark %s beat %s (%s): %s"), *JsonString(DO, TEXT("mark")), *JsonString(DO, TEXT("beat")), *JsonString(DO, TEXT("kind")),
				*JsonString(DO, TEXT("reason")));
			return false;
		}
		// Mark features the character simulation does not play yet - each refused with the mark's name, never silently ignored.
		for (int32 I = 0; I < MarkValues.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = MarkValues[I].IsValid() ? MarkValues[I]->AsObject() : nullptr;
			const FString Name = JsonString(M, TEXT("name"));
			// sitOn S3: the GOAL of a sit take (its last beat a sitOn) gets its location from the seat - the derived approach point
			// (TheatreRouteSit::ResolveSitTake, once the stage is found below). Every other mark with no location is refused as before.
			const bool bSitGoal = I == MarkValues.Num() - 1 && TheatreRouteSit::IsSitAtGoalEnd(MarkValues);
			if (!bSitGoal && (!M.IsValid() || !JsonHasValue(M, TEXT("location")) || JsonArray(M, TEXT("location")).Num() != 3))
			{
				OutError = FString::Printf(TEXT("mark %s has no location: %s - a mark placed at a place bakes only as the seat of a sit (the GOAL whose last beat is a sitOn)."),
					*Name, JsonHasValue(M, TEXT("place_ref")) ? *FString::Printf(TEXT("it stands at place %s"), *JsonString(M, TEXT("place_ref"))) : TEXT("none is authored"));
				return false;
			}
			if (I > 0 && JsonString(M, TEXT("leg_path")).Equals(TEXT("direct"), ESearchCase::IgnoreCase))
			{
				OutError = FString::Printf(TEXT("mark %s: legPath 'direct' - the solver navmesh-routes every leg, so a direct leg would be baked along the wrong path."), *Name);
				return false;
			}
			// (Slice X5: the leg-event refusal is lifted - a stored vault / hurdle / mantle is a traversal request for the planner,
			// TheatreRouteTraversal::SolveRouteTake below; the bake refuses only a traversal the planner IGNORES, with its code.)
			if (I == MarkValues.Num() - 1 && JsonString(M, TEXT("end_behavior")).Equals(TEXT("walkOn"), ESearchCase::IgnoreCase))
			{
				OutError = FString::Printf(TEXT("mark %s: endBehavior walkOn - the solver's last mark is always a full stop, so walking on past it is not baked yet."), *Name);
				return false;
			}
		}
		// Doc 94 S6 (5.4 bake row): "Arrive with" bakes against the leader's PLAYING, FRESH recording - nothing else (never its plan).
		// Refused here, before any navmesh work, in plain words naming the leader ("record Manny1 first"). An unsynced take finds nothing.
		FString SyncRefusal;
		if (!TheatreRouteSyncPreview::BakeSyncsFromSnapshot(MarkValues, FPaths::GetCleanFilename(R->CharacterPath), MarkSyncs, SyncRefusal,
			Options.SyncBasis.Num() > 0 ? &Options.SyncBasis : nullptr))
		{
			OutError = FString::Printf(TEXT("arrive with: %s - nothing simulated."), *SyncRefusal);
			return false;
		}
		// Doc 129: an INVALID Loose value (out of range, a START delay with a pre-shot start) refuses the bake, as theatre_py reads the take
		// INVALID; an ignored one (a delay on a mark that is now a PASS / GOAL) is a take warning. A take with no Loose value finds nothing.
		TheatreRouteTiming::ParseLooseJson(Take, MarkValues, Loose);
		if (Loose.Invalid.Num() > 0)
		{
			OutError = FString::Printf(TEXT("loose: %s. Nothing simulated."), *FString::Join(Loose.Invalid, TEXT("; ")));
			return false;
		}
		for (const FString& W : Loose.Warnings)
		{
			R->Warnings.AddUnique(W);
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
		}
		R->bRouteLoose = Loose.bCarried;
		R->RoutePacePercent = Loose.PacePercent;
	}

	// ---- Doc 95 C4b: an ATTACKER aims from its victim's RECORDING (refused here, before any navmesh work, while the victim has no
	// up-to-date recording playing). A take with no attacker beat finds nothing: Aim.bSet stays false and nothing below changes.
	FPairAim Aim;
	if (!AimAttackerFromRecording(MarkValues, FPaths::GetCleanFilename(R->CharacterPath), Aim, OutError))
	{
		return false;
	}
	if (Aim.bSet)
	{
		// MY call (doc 95 3.3): the stored contact mark is checked against the RECORDING's target only as far as the clip-start correction
		// can absorb it (10 cm); 2..10 cm reads PAIR_MARK_STALE as a take warning and the correction closes it (the preview refuses it
		// against the PLAN at 2 cm, which is where Re-place puts the mark - the recording differs from the plan by the victim's settle).
		if (Aim.MarkOffCm > TheatreFight::GStartCorrectionMaxCm)
		{
			OutError = FString::Printf(TEXT("PAIR_MARK_STALE: %s's takedown mark %s is %.1f cm from where %s's recorded takedown needs %s (%s) - more than the %.0f cm the clip start can correct. Press Re-place, then record again. Nothing simulated."),
				*FPaths::GetCleanFilename(R->CharacterPath), *Aim.MarkName, Aim.MarkOffCm, *Aim.LeaderName, *FPaths::GetCleanFilename(R->CharacterPath),
				*Aim.Target.FeetCm.ToString(), TheatreFight::GStartCorrectionMaxCm);
			return false;
		}
		if (Aim.MarkOffCm > TheatreFight::GPairMarkStaleCm)
		{
			R->Warnings.AddUnique(FString::Printf(TEXT("PAIR_MARK_STALE: the takedown mark %s is %.1f cm from where %s's recorded takedown needs it - the clip start corrects it; Re-place to remove the correction"),
				*Aim.MarkName, Aim.MarkOffCm, *Aim.LeaderName));
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR AIM %s/%s: attacker of %s's takedown | victim clip_start_seconds %.6f (%s), pose %s yaw %.3fdeg -> target feet %s yaw %.3fdeg | stored mark %.2f cm from it"),
			*Aim.MarkName, *Aim.BeatName, *Aim.LeaderName, Aim.LeaderClipStartSeconds, *Aim.Source, *Aim.LeaderPose.FeetCm.ToString(), Aim.LeaderPose.YawDeg,
			*Aim.Target.FeetCm.ToString(), Aim.Target.YawDeg, Aim.MarkOffCm);
	}

	// ---- STAGE, binding, calibration, start placement: the same calls and checks as StartBake.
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
	const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();
	UClass* ProxyClass = Settings.SimulationProxyClass.Get() ? Settings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
	const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
	const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSimMesh() : nullptr; // SIM on purpose (see StartBake, 77b row 10)
	const UTheatreNavDriverComponent* CdoDriver = Cdo ? Cdo->GetNavDriver() : nullptr;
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
	// START placement + facing: D16(3), the facing Calibrate MEASURED (no rotation pop at the first frame). A standing start: the run-up
	// (a moving start) is later work, so START without beats also starts from rest here.
	const FRotator ActorRotator = (FTransform(CdoMesh->GetRelativeRotation()).Inverse() * FTransform(R->Cal.StartMeshToWorld.GetRotation())).Rotator();
	R->StartActorYawDeg = static_cast<float>(ActorRotator.Yaw);

	// ---- sitOn S1-S3 (2026-11-11): THE sit resolver the preview runs too (TheatreRouteSit::ResolveSitTake) - the seat probed fresh, the bench
	// clip chosen by approach side, the GOAL's location set to the approach point the clip starts from. Returns at once on a take without a
	// sit (R->Sit stays unset; MarkValues untouched), so every other take plans exactly as before.
	if (!TheatreRouteSit::ResolveSitTake(StageActor, MarkValues, CdoMesh->GetRelativeRotation().Yaw, R->Sit.Plan, OutError))
	{
		OutError += TEXT(" Nothing simulated.");
		return false;
	}
	if (R->Sit.IsSet())
	{
		FString SitError;
		if (!TheatreRouteSit::ReadIntoFacts(R->Sit.Plan.Clip.IntoPath, R->Sit.IntoFacts, SitError)
			|| !TheatreRouteSit::ReadIdleFacts(R->Sit.Plan.Catalogue.IdlePath, R->Sit.IdleFacts, SitError))
		{
			OutError = FString::Printf(TEXT("mark %s beat %s (sitOn): %s Nothing simulated."), *R->Sit.Plan.MarkName, *R->Sit.Plan.BeatName, *SitError);
			return false;
		}
		for (const FString& Line : R->Sit.Plan.Log)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *Line);
		}
		for (const FString& W : R->Sit.Plan.Warnings)
		{
			R->Warnings.AddUnique(W);
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
		}
		// The input hash must carry THIS bake's seat height (doc 66 s6.3 / R67-1). The snapshot was taken with the projection's remembered
		// probe; when that is absent or different, re-read the hashes with the fresh one (the marks do not depend on it), and remember it.
		const TSharedRef<FJsonObject> Fresh = TheatreRouteSit::MergeProbed(SnapshotProbed, TheatreRouteSit::PlanProbedJson(R->Sit.Plan));
		if (!TheatreRouteSit::SameProbed(SnapshotProbed, Fresh))
		{
			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), R->StagePath);
			Kwargs->SetStringField(TEXT("shot"), R->ShotId);
			Kwargs->SetStringField(TEXT("take_path"), TakePath);
			Kwargs->SetObjectField(TEXT("probed"), Fresh);
			if (Options.SyncBasis.Num() > 0)
			{
				Kwargs->SetObjectField(TEXT("sync_basis"), SyncBasisToJson(Options.SyncBasis));
			}
			TSharedPtr<FJsonValue> Result;
			FString PyError;
			const TSharedPtr<FJsonObject> Take = TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError) && Result.IsValid() ? Result->AsObject() : nullptr;
			const TSharedPtr<FJsonObject>* Island = nullptr;
			bool bBakeable = false;
			FString State, InputHash;
			if (!Take.IsValid() || !Take->TryGetStringField(TEXT("input_hash"), InputHash) || !Take->TryGetStringField(TEXT("state"), State)
				|| !Take->TryGetBoolField(TEXT("bakeable"), bBakeable) || !Take->TryGetObjectField(TEXT("island"), Island) || !Island)
			{
				OutError = FString::Printf(TEXT("sit: re-reading the take with the probed seat height failed (%s). Nothing simulated."), PyError.IsEmpty() ? TEXT("an incomplete result") : *PyError);
				return false;
			}
			if (!bBakeable)
			{
				TArray<FString> Problems;
				for (const TSharedPtr<FJsonValue>& P : JsonArray(Take, TEXT("problems")))
				{
					Problems.Add(DescribeProblem(P));
				}
				OutError = FString::Printf(TEXT("with the seat probed, the take reads %s and is not bakeable: %s. Nothing simulated."), *State, *FString::Join(Problems, TEXT("; ")));
				return false;
			}
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  SIT PROBE: the snapshot's seat height was %s - hashes re-read with the fresh probe (input %s -> %s)"),
				SnapshotProbed.IsValid() ? TEXT("different") : TEXT("not probed yet"), *R->InputHash, *InputHash);
			R->InputHash = InputHash;
			R->SnapshotState = State;
			R->IslandHash = JsonString(*Island, TEXT("island_hash"));
			TheatreRouteSit::RememberProbed(R->StagePath, R->ShotId, Fresh);
		}
	}

	// ---- 2. THE BEAT SCHEDULE + SOLVE, in two passes (TheatreRouteTiming::PlanAndSolve - the preview's function, so the preview and the
	// bake share one timing semantic). START's arrival yaw = the measured placed yaw; every later mark's = the solved path's heading.
	TArray<TheatreRouteTiming::FMarkInput> TimingMarks;
	if (!TheatreRouteTiming::ParseMarksJson(MarkValues, TimingMarks, OutError))
	{
		return false;
	}
	TimingMarks[0].ArrivalYawDeg = static_cast<double>(R->StartActorYawDeg);
	TheatreRouteSit::ApplyToTimingMarks(R->Sit.Plan, TimingMarks); // sitOn S3: nothing on a take without a sit
	// Doc 129: each START / STOP Loose departure delay is stood after the mark's beats (and after any elastic slack), as one plain Hold step
	// at the end of its queue (BuildPlaySteps' departure hold). Nothing on a take without one.
	TheatreRouteTiming::ApplyLooseDelays(Loose, TimingMarks);
	if (Loose.AppliesAny())
	{
		TArray<FString> Delays;
		for (int32 I = 0; I < Loose.DelaySeconds.Num() && I < TimingMarks.Num(); ++I)
		{
			if (Loose.DelaySeconds[I] > 0.0)
			{
				Delays.Add(FString::Printf(TEXT("%s +%.2fs"), *TimingMarks[I].Name, Loose.DelaySeconds[I]));
			}
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  LOOSE: pace %s | departure delays: %s"),
			Loose.PacePercent.IsSet() ? *FString::Printf(TEXT("%+.1f %%"), Loose.PacePercent.GetValue()) : TEXT("none"),
			Delays.Num() > 0 ? *FString::Join(Delays, TEXT(", ")) : TEXT("none"));
	}
	TheatreRouteTiming::FOptions TimingOptions;
	TimingOptions.TurnRateDegS = R->TurnRateDegS;
	// Doc 84: the ONE clip resolver the preview uses too (TheatreBeatClips) - a look-around is timed from, and plays, the clip it chooses
	// (the beat's variant, else the first of its kind in Content/Direction/beat_clips.json). A sitOn is resolved above (TheatreRouteSit);
	// standUp is still refused below.
	TimingOptions.ResolveAnimClip = &TheatreBeatClips::ResolveBeatClip;
	// Doc 95 C4a: the ONE pair resolver the preview uses too (TheatreFightPairs: the beat_clips.json "pairs" catalogue + the PSIA). Only a
	// `paired` beat ever calls it, so every take without one plans exactly as before.
	TimingOptions.ResolvePairClip = &TheatreFightPairs::ResolvePairBeatClip;

	TArray<TheatreGenAnimSolver::FMarkInput> BaseSolverMarks;
	for (int32 I = 0; I < MarkValues.Num(); ++I)
	{
		const TSharedPtr<FJsonObject> M = MarkValues[I]->AsObject();
		const TArray<TSharedPtr<FJsonValue>>& Loc = JsonArray(M, TEXT("location"));
		TheatreGenAnimSolver::FMarkInput In;
		In.LocationUE = FVector(Loc[0]->AsNumber(), Loc[1]->AsNumber(), Loc[2]->AsNumber());
		// The preview's mapping, verbatim (one semantic): START has nothing travelling into it; travel > 0 is authored, else natural.
		double Travel = -1.0;
		const TSharedPtr<FJsonValue> TravelValue = M->TryGetField(TEXT("travel_seconds"));
		In.TravelSeconds = (I > 0 && TravelValue.IsValid() && !TravelValue->IsNull() && TravelValue->TryGetNumber(Travel) && Travel > 0.0) ? Travel : -1.0;
		In.GaitName = I == 0 ? FString() : JsonString(M, TEXT("gait"));
		BaseSolverMarks.Add(In);
	}
	FSimRun& A = R->Sims[0];
	A.bCaptureFrames = true;
	FString SolveShapeError;
	// ONE navmesh for every timing pass (doc 85): the passes change holds and turns only, never a mark's location, so the build -
	// anchored on START / GOAL, over the marks' box - is the same for each. The box is grown by the longest run-up the gait table
	// allows, so a run-up can later be probed on the mesh without stopping at the edge of the build. The determinism re-run
	// rebuilds over the same box (PrepareSimRun). Route only: GenAnim's box and build are unchanged.
	const double RunUpGrowthCm = TheatreGenAnimSolveWorld::ComputeRunUpAreaGrowthCm();
	R->RouteSearchBox = TheatreGenAnimSolveWorld::ComputeSearchBox(BaseSolverMarks, RunUpGrowthCm);
	// Slice X5: THE PLANNER the solve preview runs (TheatreRouteTraversal::SolveRouteTake) - one timing AND traversal semantic for both.
	// For a take with NO traversal request (no stored event, no mark up on an obstacle) it makes exactly the pre-X5 calls: the one
	// two-anchor BuildWorldNavmesh over this box, SolveOnBuiltNavmesh with no pieces (standing start), PlanAndSolve through the same
	// mark -> driven-point mapping (IndexDrivenMarks, below) - so that bake is byte-identical; the climb detector only READS that navmesh.
	TheatreRouteTraversal::FRouteSolveRequest SolveRequest;
	SolveRequest.World = World;
	SolveRequest.StageActor = StageActor;
	SolveRequest.SolverMarks = BaseSolverMarks;
	for (const TheatreRouteTiming::FMarkInput& TM : TimingMarks)
	{
		SolveRequest.NumBeats.Add(TM.Beats.Num());
	}
	// The stored events (overrides) - an automatic climb / mantle is added by the planner itself (nothing stored).
	if (!TheatreRouteTraversal::ParseEvents(MarkValues, SolveRequest.Events, OutError))
	{
		return false;
	}
	SolveRequest.TimingMarks = TimingMarks;
	SolveRequest.TimingOptions = TimingOptions;
	SolveRequest.StartYawDeg = R->StartActorYawDeg;
	SolveRequest.TurnRateDegS = R->TurnRateDegS;
	SolveRequest.Leg1StartSpeedCmS = 0.0; // standing start (leg 1 from rest) until the run-up lands
	SolveRequest.SearchBox = R->RouteSearchBox;
	SolveRequest.PacePercent = R->RoutePacePercent; // doc 129: unset on every take without a pace (the measured table, untouched)
	SolveRequest.bSuggestVaults = false; // a suggestion changes nothing a bake plays (the preview shows them)
	// Doc 91 step 5b: a jump's flight is a whole number of THIS bake's fixed steps (1 / (fps x GSubsteps)), so the arc the bake flies
	// is the one the plan timed.
	SolveRequest.StepSeconds = 1.0 / (R->Fps * GSubsteps);
	// Doc 103 (PRE-SHOT START): START's startSeconds, snapped to this bake's step. Absent on every other take: 0, nothing below changes.
	{
		const TSharedPtr<FJsonObject> StartMark = MarkValues.Num() > 0 && MarkValues[0].IsValid() ? MarkValues[0]->AsObject() : nullptr;
		double Authored = 0.0;
		const TSharedPtr<FJsonValue> StartValue = StartMark.IsValid() ? StartMark->TryGetField(TEXT("start_seconds")) : nullptr;
		const bool bAuthored = StartValue.IsValid() && !StartValue->IsNull() && StartValue->TryGetNumber(Authored) && Authored < 0.0;
		R->PreShotStartSec = bAuthored ? TheatreRouteInStride::SnapStartSeconds(Authored, SolveRequest.StepSeconds) : 0.0;
		R->DepartStep = TheatreRouteInStride::DepartStep(R->PreShotStartSec, SolveRequest.StepSeconds);
		if (R->DepartStep < 0)
		{
			const FString StartName = JsonString(StartMark, TEXT("name"));
			const bool bPaired = Aim.bSet || TimingMarks.ContainsByPredicate([](const TheatreRouteTiming::FMarkInput& M)
			{
				return M.Beats.ContainsByPredicate([](const TheatreRouteTiming::FBeatInput& B) { return B.Kind == TEXT("paired"); });
			});
			const TCHAR* Code = TimingMarks[0].Beats.Num() > 0 ? TheatreRouteInStride::GCodeStartBeats
				: MarkSyncs.Num() > 0 ? TheatreRouteInStride::GCodeWithSync : bPaired ? TheatreRouteInStride::GCodeWithPair : nullptr;
			if (Code)
			{
				OutError = FString::Printf(TEXT("%s: START %s leaves %.2f s before the shot, which a take %s cannot do yet - clear the pre-shot start or %s. Nothing simulated."),
					Code, *StartName, -R->PreShotStartSec,
					Code == TheatreRouteInStride::GCodeStartBeats ? TEXT("whose START has beats") : Code == TheatreRouteInStride::GCodeWithSync ? TEXT("with an \"Arrive with\" mark") : TEXT("with a takedown"),
					Code == TheatreRouteInStride::GCodeStartBeats ? TEXT("move START's beats") : Code == TheatreRouteInStride::GCodeWithSync ? TEXT("the Arrive with") : TEXT("the takedown"));
				return false;
			}
			SolveRequest.StartTimeSec = R->PreShotStartSec;
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PRE-SHOT START (doc 103): START %s leaves at t=%.4fs (authored %.4fs) = record step %d, inside the stored pre-roll"),
				*StartName, R->PreShotStartSec, Authored, R->DepartStep);
		}
	}
	// Doc 95 "As built (arrive facing + proposal victim)" (lead 2026-10-25 on the attacker's 0.85 s turn in place before its punch: "we should
	// theoretically be able to blend to the correct pose faster than stand about a bit and then punch"): the attacker walks into its contact
	// mark through an implicit approach point behind it on the yaw the victim's RECORDING derives (written into the beat by
	// AimAttackerFromRecording above), so it arrives facing the victim. The preview's rule (TheatreFightPairs::MakeContactApproach). Every
	// take without an attacker beat adds nothing: its solves are the ones it always had (GenAnim never reaches this function).
	TheatreGenAnimSolveWorld::FLegApproach ContactApproach;
	FString ContactApproachWhyNot;
	const bool bContactApproach = Aim.bSet && !R->bStandingTake && TheatreFightPairs::MakeContactApproach(TimingMarks, BaseSolverMarks, ContactApproach, ContactApproachWhyNot);
	if (bContactApproach)
	{
		SolveRequest.Approaches.Add(ContactApproach);
	}
	SolveRequest.MapSolvedPath = [&A, &SolveShapeError](const TheatreGenAnimSolveWorld::FWorldSolveOutput& Solve, TheatreRouteTiming::FSolvedPath& OutPath, FString& OutMapError) -> bool
	{
		// The bake's mapping (every START / STOP / GOAL one sharp driven vertex; actions only on marks), run on run 0's FSimRun so the
		// drive indices are the very ones the final pass produced.
		A.Solve = Solve;
		if (!IndexDrivenMarks(A, OutMapError))
		{
			SolveShapeError = OutMapError;
			return false;
		}
		OutPath.Points = A.Solve.Solved.DrivenPoints;
		OutPath.MarkPointIndex = A.MarkDrivenIndex;
		return true;
	};
	// The detector's hysteresis (doc 89 "CLIMB IS AUTOMATIC"): the climb class the LAST bake played at each mark, from its record.
	for (const TSharedPtr<FJsonValue>& V : PreviousTraversalRows)
	{
		const TSharedPtr<FJsonObject> Row = V.IsValid() ? V->AsObject() : nullptr;
		TheatreRouteDetect::EClimbClass PreviousClass = TheatreRouteDetect::EClimbClass::None;
		if (!Row.IsValid() || JsonString(Row, TEXT("source")) != TEXT("auto") || !TheatreRouteDetect::ParseClimbClass(JsonString(Row, TEXT("class")), PreviousClass))
		{
			continue;
		}
		for (int32 I = 1; I < MarkValues.Num(); ++I)
		{
			if (JsonString(MarkValues[I]->AsObject(), TEXT("name")) == JsonString(Row, TEXT("mark")))
			{
				SolveRequest.PreviousClimb.Add(I, TPair<TheatreRouteDetect::EClimbClass, FString>(PreviousClass, JsonString(Row, TEXT("obstacle_path"))));
			}
		}
	}
	TheatreRouteTraversal::FRouteSolveResult Route;
	if (R->bStandingTake)
	{
		// Doc 95: the standing victim (one mark, START ending in its takedown). Nothing moves, so there is no navmesh and no solve: the plan
		// alone, START arriving at 0 and leaving after its beats - the preview's synthesis (TheatreRouteSolvePreview, bStandingPair), plus the
		// driven-point arrays the sim reads (one driven point, START's, no action: START's queue is played by its play steps).
		Route.bOk = true;
		Route.Solve.bOk = true;
		Route.TwoPass.Plan = TheatreRouteTiming::PlanTake(TimingMarks, TimingOptions);
		Route.TwoPass.ArrivalYawDeg = { TimingMarks[0].ArrivalYawDeg };
		Route.TwoPass.NumSolves = 0;
		Route.MarkDecisions.Init(TEXT("none"), 1);
		Route.StraightLegInto.Init(false, 1);
		Route.Solve.MarkWaypointIndex = { 0 };
		TheatreGenAnimSolver::FSolveResult& Standing = Route.Solve.Solved;
		Standing.bOk = true;
		TheatreGenAnimSolver::FMarkResult Start;
		Start.Kind = TheatreGenAnimSolver::EMarkKind::Start;
		Start.LocationUE = BaseSolverMarks[0].LocationUE;
		Start.HoldSeconds = Route.TwoPass.Plan.Marks[0].SolverHoldSeconds;
		Start.TurnDeltaDeg = Route.TwoPass.Plan.Marks[0].NetTurnDeg;
		Start.TurnDurationSec = R->TurnRateDegS > 0.0 ? FMath::Abs(Start.TurnDeltaDeg) / R->TurnRateDegS : 0.0;
		Start.ArrivalTimeSec = 0.0;
		Start.DepartureTimeSec = Start.HoldSeconds;
		Standing.Marks.Add(Start);
		Standing.Legs.SetNum(1); // index 0 is the placeholder (Legs[i] is the leg INTO mark i)
		Standing.DrivenPoints.Add(Start.LocationUE);
		Standing.DrivenActions.Add(FTheatreNavAction());
		Standing.DrivenSourceIndex.Add(0);
		Standing.DrivenLegSpeedCmS.Add(0.0f);
		Standing.DrivenLegGaitIndex.Add(static_cast<uint8>(0));
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  standing take: one mark (START, %d beat(s)) - no navmesh, no solve; START's beats are the take."), TimingMarks[0].Beats.Num());
	}
	else
	{
		TheatreRouteTraversal::SolveRouteTake(SolveRequest, Route);
		R->bStopRampAcrossPass = Route.bStopRampAcrossPass;
	}
	for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  traversal: %s"), *TheatreRouteTraversal::DescribeItem(Item));
	}
	for (const FString& Note : Route.Notes)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  traversal note: %s"), *Note);
	}
	if (!Route.bOk)
	{
		OutError = !SolveShapeError.IsEmpty() ? SolveShapeError
			: FString::Printf(TEXT("%ssolve failed (%s): %s"), Route.TwoPass.NumSolves > 1 ? TEXT("second ") : TEXT(""), *Route.FailedStage, *Route.Message);
		for (const FString& W : Route.Solve.Solved.Warnings)
		{
			UE_LOG(LogTheatreGenAnimBake, Error, TEXT("  solver: %s"), *W);
		}
		return false;
	}
	// ---- Doc 95 "As built (no wait at contact)" (lead 2026-10-25 on the sh003 takedown: the attacker standing before its punch is
	// "definitely not acceptable"): the attacker against the victim's RECORDED clip start - late refuses; early slows the last leg (never
	// below a walk, lead Q2), stands the rest BEFORE it leaves its previous stop (its elastic idle first), and keeps a small early margin the
	// arrival control (SimStep, TheatreFight::PlanArrivalTrim) walks off - ONE extra solve. The preview's rule (TheatreRouteSolvePreview
	// PreviewPairApproach), the same pure functions (TheatreFightPairs::MakeApproachInput, TheatreFight::PlanApproach). A take also re-timed
	// by an "Arrive with" gets neither re-plan (the re-time owns its legs; the preview's rule): its slack is the trim's, then a stand at
	// contact. A take with no attacker beat never enters it.
	if (Aim.bSet && !R->bStandingTake)
	{
		const int32 I = Aim.MarkIndex;
		const TheatreRouteTiming::FTakePlan& PairPlan = Route.TwoPass.Plan;
		const int32 B = PairPlan.Marks.IsValidIndex(I) ? PairPlan.Marks[I].Beats.IndexOfByPredicate([&Aim](const TheatreRouteTiming::FBeatPlan& X) { return X.Name == Aim.BeatName; }) : INDEX_NONE;
		const TheatreGenAnimSolver::FSolveResult& PairSolved = Route.Solve.Solved;
		if (B == INDEX_NONE || !PairPlan.Marks[I].Beats[B].OffsetSeconds.IsSet() || !PairSolved.Marks.IsValidIndex(I) || !PairSolved.Legs.IsValidIndex(I))
		{
			OutError = FString::Printf(TEXT("takedown %s/%s: the attacker's beat is not timed (%s) - nothing simulated."), *Aim.MarkName, *Aim.BeatName,
				B != INDEX_NONE ? *PairPlan.Marks[I].Beats[B].Reason : TEXT("no such beat in the plan"));
			return false;
		}
		const TheatreRouteTiming::FBeatPlan BP = PairPlan.Marks[I].Beats[B]; // a copy: Route is replaced below
		TArray<int32> SyncedMarks;
		for (const TheatreRouteSyncPreview::FMarkSync& S : MarkSyncs)
		{
			SyncedMarks.Add(S.MarkIndex);
		}
		const TheatreFight::FDepartureStop Departure = TheatreFight::FindDepartureStop(
			TheatreFightPairs::DepartureMarksFromPlan(PairPlan, SolveRequest.TimingMarks, SyncedMarks), I, SolveRequest.Leg1StartSpeedCmS > 0.0);
		TheatreFight::FApproachInput In = TheatreFightPairs::MakeApproachInput(PairSolved, Route.Solve.Params.Gaits, BaseSolverMarks, I, BP,
			Aim.LeaderClipStartSeconds, Departure);
		if (MarkSyncs.Num() > 0)
		{
			In.NoReplanReason = TEXT("the attacker's take is also re-timed by an \"Arrive with\", which owns its legs");
		}
		TheatreFight::FApproachPlan Approach = TheatreFight::PlanApproach(In);
		const FString Me = FPaths::GetCleanFilename(R->CharacterPath);
		if (Approach.bLate)
		{
			OutError = FString::Printf(TEXT("takedown %s/%s: %s gets there %.2f s after %s's takedown starts (ready %.3f s, %s's recorded clip start %.3f s). Give %s %.2f s more before it, or shorten %s's route. Nothing simulated."),
				*Aim.MarkName, *Aim.BeatName, *Me, Approach.LateSec, *Aim.LeaderName, In.ArriveSec + In.TurnSec, *Aim.LeaderName, Aim.LeaderClipStartSeconds,
				*Aim.LeaderName, Approach.LateSec, *Me);
			return false;
		}
		FString ReplanNote;
		if (Approach.bSlowed || Approach.DepartureDelaySec > 0.0)
		{
			TheatreRouteTraversal::FRouteSolveRequest Replanned = SolveRequest;
			if (Approach.bSlowed)
			{
				Replanned.SolverMarks[I].TravelSeconds = Approach.TravelSec;
			}
			TheatreFightPairs::ApplyDepartureDelay(Approach, Replanned.TimingMarks);
			TheatreRouteTraversal::FRouteSolveResult ReplannedRoute;
			TheatreRouteTraversal::SolveRouteTake(Replanned, ReplannedRoute);
			if (ReplannedRoute.bOk)
			{
				Route = MoveTemp(ReplannedRoute);
				SolveRequest = MoveTemp(Replanned);
				if (Approach.bSlowed)
				{
					BaseSolverMarks[I].TravelSeconds = Approach.TravelSec; // the fed marks below start from these
				}
				TimingMarks = SolveRequest.TimingMarks; // the departure delay rides in the timing marks from here on
				ReplanNote = Approach.bSlowed ? FString::Printf(TEXT("last leg slowed %.3fs -> %.3fs"), In.NaturalTravelSec, Approach.TravelSec) : FString();
			}
			else
			{
				// At its own pace: the same rule with the re-plan refused, so the slack is the trim's, then a stand at contact.
				In.NoReplanReason = FString::Printf(TEXT("the slower / later plan could not be solved (%s: %s)"), *ReplannedRoute.FailedStage, *ReplannedRoute.Message);
				Approach = TheatreFight::PlanApproach(In);
				ReplanNote = In.NoReplanReason;
			}
		}
		Aim.PlannedWaitSeconds = Approach.WaitSec;
		Aim.DepartureDelaySeconds = Approach.DepartureDelaySec;
		Aim.DepartureMarkIndex = Approach.DepartureMarkIndex;
		Aim.bDepartureElastic = Approach.bDepartureElastic;
		Aim.PlannedTrimSeconds = Approach.TrimSec;
		Aim.DepartureStopIndex = In.NoReplanReason.IsEmpty() ? Departure.MarkIndex : INDEX_NONE;
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR APPROACH %s/%s: arrive %.3fs + turn %.3fs = ready %.3fs | victim clip start %.3fs | leg: %s | departure: %s | trim %.3fs of %.3fs (walked off by the arrival control) | stand at contact %.3fs%s"),
			*Aim.MarkName, *Aim.BeatName, In.ArriveSec, In.TurnSec, In.ArriveSec + In.TurnSec, Aim.LeaderClipStartSeconds,
			!ReplanNote.IsEmpty() && Approach.bSlowed ? *ReplanNote : (Approach.NoSlowReason.IsEmpty() ? TEXT("own pace") : *Approach.NoSlowReason),
			Approach.DepartureDelaySec > 0.0 ? *TheatreFightPairs::DescribeDeparture(Approach) : (Approach.NoDepartureReason.IsEmpty() ? TEXT("none needed") : *Approach.NoDepartureReason),
			Approach.TrimSec, Approach.TrimCapacitySec, Approach.WaitSec,
			Approach.bContactWait ? TEXT(" - LAST RESORT: the attacker stands at its contact mark (amber)") : TEXT(""));
		if (Approach.bContactWait)
		{
			R->Warnings.AddUnique(FString::Printf(TEXT("%s stands %.2f s on %s before the takedown (%s): give %s less before the takedown, or start %s farther away"),
				*Me, Approach.WaitSec, *Aim.MarkName, *Approach.NoDepartureReason, *Aim.LeaderName, *Me));
		}
		// Doc 95 (arrive facing): what the walk-in did, on the FINAL route (the re-plan keeps the same approach point), and the turn it left.
		const TheatreRouteTiming::FTakePlan& FacingPlan = Route.TwoPass.Plan;
		const int32 FacingBeat = FacingPlan.Marks.IsValidIndex(I) ? FacingPlan.Marks[I].Beats.IndexOfByPredicate([&Aim](const TheatreRouteTiming::FBeatPlan& X) { return X.Name == Aim.BeatName; }) : INDEX_NONE;
		const double LeftTurnDeg = FacingBeat != INDEX_NONE ? FacingPlan.Marks[I].Beats[FacingBeat].PairTurnDeg : 0.0;
		const FString ApproachWords = bContactApproach
			? TheatreFightPairs::DescribeContactApproach(ContactApproach, Route.Solve.Approaches, BaseSolverMarks.IsValidIndex(I) ? BaseSolverMarks[I].LocationUE : FVector::ZeroVector)
			: FString::Printf(TEXT("none (%s)"), ContactApproachWhyNot.IsEmpty() ? TEXT("no derived facing") : *ContactApproachWhyNot);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR APPROACH POINT %s/%s: %s | turn left on the mark %+.1f deg (%.3fs)%s"),
			*Aim.MarkName, *Aim.BeatName, *ApproachWords, LeftTurnDeg, FacingBeat != INDEX_NONE ? FacingPlan.Marks[I].Beats[FacingBeat].PairTurnSeconds : 0.0,
			FMath::Abs(LeftTurnDeg) >= TheatreFight::GArrivalTurnWarnDeg ? TEXT(" - OVER the turn limit (amber)") : TEXT(""));
		if (FMath::Abs(LeftTurnDeg) >= TheatreFight::GArrivalTurnWarnDeg)
		{
			R->Warnings.AddUnique(FString::Printf(TEXT("%s turns %.0f deg on %s before the takedown (approach point: %s)"),
				*Me, FMath::Abs(LeftTurnDeg), *Aim.MarkName, *ApproachWords));
		}
	}

	// ---- Doc 94 S6: "Arrive with" - the SAME re-time the solve preview runs (TheatreRouteSyncPlanner::Retime: the pure search on the plain
	// solve, ONE verify on this planner with the in-memory travel / gait / elastic slack, ONE correction if a clip switched), aimed at the
	// leader's recorded arrival + the offset. Nothing is written: the overrides live in FedSolverMarks / the final plan only. An unsynced
	// take never enters this block, so FedSolverMarks == BaseSolverMarks and everything below is the pre-S6 bake byte for byte.
	TArray<TheatreGenAnimSolver::FMarkInput> FedSolverMarks = BaseSolverMarks;
	TArray<FString> SyncLines;
	if (MarkSyncs.Num() > 0)
	{
		TheatreRouteSync::FSyncOptions SyncOptions;
		SyncOptions.Fps = R->Fps;
		TheatreRouteSyncPlanner::FRetimed Retimed;
		TheatreRouteSyncPlanner::Retime(SolveRequest, Route, MarkSyncs, SyncOptions, Retimed);
		SyncLines.Add(TheatreRouteSyncPreview::DescribeCost(Retimed.Sync, TheatreRouteSyncPreview::FLeaderStats(), Retimed.RetimeMs));
		TArray<FString> SyncWarnings;
		FString SyncRefusal;
		if (!TheatreRouteSyncPreview::BakeVerdict(Retimed.Sync, SyncWarnings, SyncRefusal))
		{
			// The preview shows these as refused (no re-time); a bake does not ship a take that ignores its arrive-with.
			OutError = FString::Printf(TEXT("arrive with: %s - nothing simulated."), *SyncRefusal);
			return false;
		}
		if (!Route.bOk)
		{
			OutError = FString::Printf(TEXT("arrive with: the re-timed solve failed (%s): %s"), *Route.FailedStage, *Route.Message);
			return false;
		}
		for (const FString& W : SyncWarnings)
		{
			R->Warnings.AddUnique(W); // amber (the gaits cannot make it): baked, said on the record
		}
		FedSolverMarks = Retimed.FedSolverMarks;
		for (const TheatreRouteSyncPreview::FMarkOutcome& O : Retimed.Sync.Marks)
		{
			if (!O.TargetSeconds.IsSet() || !O.Sync.LeaderArriveSeconds.IsSet())
			{
				continue; // BakeVerdict refused every such mark above; belt and braces
			}
			FTheatreGenAnimBakeRun::FRouteSyncBake Row;
			Row.MarkIndex = O.Sync.MarkIndex;
			Row.MarkName = O.Sync.MarkName;
			Row.LeaderCharacter = O.Sync.LeaderCharacter;
			Row.LeaderMark = O.Sync.LeaderMark;
			Row.LeaderArriveSeconds = O.Sync.LeaderArriveSeconds.GetValue();
			Row.TargetSeconds = O.TargetSeconds.GetValue();
			R->RouteSyncs.Add(Row);
			// The check script's grep key ("  SYNC <mark>: ..."): the plan's arrival against the target, before the sim.
			// ("recorded" / "simulated": the 6.3 Play batch's kept leader - the word is the basis, so a recorded leader's line is unchanged.)
			SyncLines.Add(FString::Printf(TEXT("SYNC %s: arrive with %s's %s (%s %.3fs, offset %+.3fs) -> target %.3fs | own pace %.3fs -> planned %.3fs | %s%s | %s"),
				*Row.MarkName, *Row.LeaderCharacter, *Row.LeaderMark, O.Sync.Basis.IsEmpty() ? TEXT("recorded") : *O.Sync.Basis, Row.LeaderArriveSeconds,
				O.Sync.OffsetSeconds, Row.TargetSeconds,
				O.OwnPaceArriveSeconds.Get(-1.0), O.ArriveSeconds.Get(-1.0), TheatreRouteSyncPreview::LexToString(O.Status),
				O.ElasticWaitSeconds > 0.0 ? *FString::Printf(TEXT(", waits %.2fs in an elastic beat"), O.ElasticWaitSeconds) : TEXT(""), *O.Message));
			// Doc 129 (grep key "LOOSE SYNC"): a loosened follower's allowance at this mark - the target above already includes it.
			if (O.bLoose)
			{
				SyncLines.Add(FString::Printf(TEXT("LOOSE SYNC %s: leader + offset %.3fs | natural lateness %+.3fs | allowance %+.3fs%s (cap %.3fs) -> target %.3fs%s"),
					*Row.MarkName, Row.LeaderArriveSeconds + O.Sync.OffsetSeconds, O.LooseNaturalSeconds, O.LooseAllowanceSeconds,
					O.bLooseCapped ? TEXT(" CAPPED") : TEXT(""), O.LooseCapSeconds, Row.TargetSeconds,
					O.LooseDepartAdjustSeconds < 0.0 ? *FString::Printf(TEXT(" | leaves after the leader: delay cut %.3fs"), -O.LooseDepartAdjustSeconds) : TEXT("")));
			}
		}
		if (Retimed.Sync.ReportedCall > 0)
		{
			for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  traversal (re-timed take): %s"), *TheatreRouteTraversal::DescribeItem(Item));
			}
		}
	}
	const TheatreRouteTiming::FTwoPassResult& TwoPass = Route.TwoPass;
	if (!TwoPass.bHeadingsStable)
	{
		OutError = FString::Printf(TEXT("the arrival headings moved between the two solves, so the turn times were planned for a different path: %s"),
			*FString::Join(TwoPass.Notes, TEXT("; ")));
		return false;
	}
	// VALIDITY (lead 2026-10-13: "the bake refuses invalid takes"): a traversal the planner IGNORED - a stored one (the director asked for
	// it) or an automatic one (the mark is up on the obstacle) - would bake a different take from the one authored, with no error. Refused
	// with the planner's code and plain reason, as the tray / preview show it. (Unreal-engineer decision, X5: the preview solves such a leg
	// plain so it can be shown; a bake does not ship it.)
	for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
	{
		if (!Item.bUsed)
		{
			const int32 M = Item.Event.MarkIndex;
			OutError = FString::Printf(TEXT("mark %s: the %s %s over %s is INVALID (%s): %s - fix it (or remove it) before baking."),
				MarkValues.IsValidIndex(M) ? *JsonString(MarkValues[M]->AsObject(), TEXT("name")) : *FString::FromInt(M),
				TheatreRouteTraversal::LexToString(Item.Event.Source), *Item.Event.Kind, *Item.Event.ObstaclePath, *Item.IgnoredCode, *Item.IgnoredReason);
			return false;
		}
	}
	// The run-0 FSimRun holds the FINAL solve (the mapping above ran on every pass; the last one is the plan's).
	A.Solve = Route.Solve;
	if (R->bStandingTake)
	{
		// Doc 95: one driven point, START's (IndexDrivenMarks needs two: a route to walk).
		A.MarkDrivenIndex = { 0 };
		A.DrivenMark = { 0 };
	}
	else if (!IndexDrivenMarks(A, OutError))
	{
		return false;
	}
	R->RoutePlan = TwoPass.Plan;
	R->RouteArrivalYawDeg = TwoPass.ArrivalYawDeg;
	// What the final solve was fed (TwoPass.Plan is "the one the LAST solve was fed with"): the determinism re-run re-solves exactly this.
	TArray<TheatreGenAnimSolver::FMarkInput> LastFed = FedSolverMarks; // doc 94 S6: the re-timed travel / gait (== BaseSolverMarks unsynced)
	for (int32 I = 0; I < LastFed.Num(); ++I)
	{
		LastFed[I].HoldSeconds = TwoPass.Plan.Marks[I].SolverHoldSeconds;
		LastFed[I].TurnDeltaDeg = TwoPass.Plan.Marks[I].NetTurnDeg; // + = the character's right, no conversion (doc 53 section 10.3)
	}
	R->SolverMarks = LastFed;
	R->RouteMarkDecisions = Route.MarkDecisions;
	// Slice X5: the traversals this bake PLAYS (every item is used here - an ignored one was refused above), with the build / solve inputs
	// the determinism re-run must repeat. Empty for a take with no traversal: the re-run keeps its pre-X5 call.
	R->RouteExtraAnchors = Route.Nav.ExtraAnchorsUE;
	R->RouteStraightLegInto = Route.StraightLegInto;
	R->RouteApproaches = SolveRequest.Approaches; // doc 95 (arrive facing): empty unless a takedown attacker
	for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
	{
		R->RouteTraversalLegs.Add(Item.Leg);
	}
	if (!PrepareRouteTraversals(*R, Route, MarkValues, OutError))
	{
		return false;
	}
	const TheatreGenAnimSolver::FSolveResult& Solved = A.Solve.Solved;

	// ---- Doc 103: PRE-SHOT START - nothing measured or played may come before the shot's first frame (PRESHOT_PAST_MARK); TURN ON
	// ARRIVAL - the per-mark offset schedule the sim grows on the plan's clock. Both empty / skipped on every other take.
	if (R->DepartStep < 0)
	{
		TArray<FString> Names;
		for (const TheatreRouteTiming::FMarkPlan& P : R->RoutePlan.Marks)
		{
			Names.Add(P.Name);
		}
		const FString PastMark = TheatreRouteInStride::CheckPreShotSolve(Solved, Names);
		if (!PastMark.IsEmpty())
		{
			OutError = PastMark + TEXT(" Nothing simulated.");
			return false;
		}
	}
	for (int32 I = 1; I < R->RoutePlan.Marks.Num() && I < Solved.Marks.Num(); ++I)
	{
		const TheatreRouteTiming::FMarkPlan& P = R->RoutePlan.Marks[I];
		if (P.Beats.Num() > 0 && P.Beats[0].bOnArrival && P.Beats[0].ArrivalLeadSeconds > 0.0 && R->TurnRateDegS > 0.0)
		{
			FTheatreGenAnimBakeRun::FArrivalTurn T;
			T.MarkIndex = I;
			T.LeadSec = P.Beats[0].ArrivalLeadSeconds;
			T.TotalTurnDeg = P.Beats[0].TurnDeg;
			T.TurnSec = FMath::Abs(T.TotalTurnDeg) / R->TurnRateDegS;
			T.WindowStartSec = Solved.Marks[I].ArrivalTimeSec - T.LeadSec;
			R->ArrivalTurns.Add(T);
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TURN ON ARRIVAL (doc 103) mark %s beat %s: %+.1f deg (%.3f s at %.0f deg/s), %+.1f deg of it over the last %.3f s of the walk in (from t=%.3fs, arrival t=%.3fs)"),
				*P.Name, *P.Beats[0].Name, T.TotalTurnDeg, T.TurnSec, R->TurnRateDegS, P.Beats[0].ArrivalLeadTurnDeg, T.LeadSec, T.WindowStartSec, Solved.Marks[I].ArrivalTimeSec);
		}
	}

	// ---- 3. REFUSALS from the plan, then the per-mark beat queues: every mark's beats -> the play steps, in authored order.
	R->MarkQueues.SetNum(MarkValues.Num());
	for (int32 I = 0; I < MarkValues.Num(); ++I)
	{
		const TheatreRouteTiming::FMarkPlan& Plan = R->RoutePlan.Marks[I];
		// The Route kind (START / PASS / STOP / GOAL, derived from beats) and the solver's must agree, or the bake would drive a
		// different trajectory class from the one the take describes.
		if (!Plan.RouteKind.Equals(SolverKindName(Solved.Marks[I].Kind)))
		{
			OutError = FString::Printf(TEXT("mark %s: the take says %s, the solver %s."), *Plan.Name, *Plan.RouteKind, SolverKindName(Solved.Marks[I].Kind));
			return false;
		}
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		if (!TheatreRouteTiming::BuildPlaySteps(Plan, R->TurnRateDegS, Steps, Refusal))
		{
			OutError = Refusal; // "mark <m> beat <b> (<kind>): <why>"
			return false;
		}
		for (const TheatreRouteTiming::FPlayStep& Step : Steps)
		{
			FMarkQueueEntry Entry;
			Entry.Step = Step;
			// Doc 95 C4a / C4b: a paired beat's steps share ONE FRoutePairPlay - the victim's [PairedMontage]; the attacker's [Turn?, PinnedHold,
			// PairedMontage] (the Turn steps are plain turns onto the yaw the RECORDING derives; the pinned hold and the clip carry the pair).
			const bool bPairStep = Step.Kind == TheatreRouteTiming::EPlayStep::PairedMontage || Step.Kind == TheatreRouteTiming::EPlayStep::PinnedHold;
			const int32 ExistingPair = bPairStep ? R->PairPlays.IndexOfByPredicate([I, &Step](const FTheatreGenAnimBakeRun::FRoutePairPlay& P)
				{ return P.MarkIndex == I && P.BeatIndex == Step.BeatIndex; }) : INDEX_NONE;
			if (ExistingPair != INDEX_NONE)
			{
				Entry.PairIndex = ExistingPair;
			}
			else if (bPairStep)
			{
				const bool bAttacker = Step.PairRole == TEXT("attacker");
				if ((Step.PairRole != TEXT("victim") && !bAttacker) || (bAttacker && (!Aim.bSet || Aim.MarkIndex != I || Aim.BeatName != Step.BeatName)))
				{
					OutError = FString::Printf(TEXT("internal: mark %s beat %s (%s): a %s takedown step with no aim from the victim's recording (role '%s')."),
						*Plan.Name, *Step.BeatName, *Step.BeatKind, *Step.PairRole, *Step.PairRole);
					return false;
				}
				// v1 (lead Q3 "Standing takedowns, last beat"; theatre_py PAIR_NOT_LAST): nothing plays after the takedown - the hand-back has
				// no walk-on. Refused here too: a later beat would start from wherever the clip left the root with no plan for it.
				// Doc 95 "As built (beats after a get-up)": a victim set to get up may be followed by turn / idle / look around on its mark
				// (Plan.AfterGetUpFrom - set only for a victim's getsUp takedown; they play once the get-up ends, PrepareAfterGetUp).
				const int32 BeatIndex = Step.BeatIndex;
				const int32 LastPlayedBeat = Plan.AfterGetUpFrom != INDEX_NONE ? Plan.AfterGetUpFrom - 1 : Plan.Beats.Num() - 1;
				if (I != MarkValues.Num() - 1 || BeatIndex != LastPlayedBeat || R->PairPlays.Num() > 0)
				{
					OutError = FString::Printf(TEXT("mark %s beat %s (%s): a takedown must be the last beat of the last mark, one per take - nothing plays after it yet (lead: \"Standing takedowns, last beat\")."),
						*Plan.Name, *Step.BeatName, *Step.BeatKind);
					return false;
				}
				// The catalogue entry + its facts, by the very resolver that timed the beat; checked against the plan so the clip the record
				// names, the clip that plays and the clip the preview timed cannot drift apart.
				FTheatreGenAnimBakeRun::FRoutePairPlay Pair;
				Pair.MarkIndex = I;
				Pair.BeatIndex = BeatIndex;
				Pair.BeatName = Step.BeatName;
				Pair.Role = Step.PairRole;
				FString PairError;
				if (!TimingMarks[I].Beats.IsValidIndex(BeatIndex) || !TheatreFightPairs::ResolvePairForBeat(TimingMarks[I].Beats[BeatIndex], Pair.Facts, PairError))
				{
					OutError = FString::Printf(TEXT("mark %s beat %s (%s): the takedown cannot be read now: %s"), *Plan.Name, *Step.BeatName, *Step.BeatKind, *PairError);
					return false;
				}
				if (bAttacker)
				{
					// Doc 95 C4b: what the attacker aims at - the victim's RECORDED clip start (its step: the pin) and pose, and the target pose
					// derived from it (the StartRouteBake AIM block, same facts' offset).
					Pair.LeaderClipStartSeconds = Aim.LeaderClipStartSeconds;
					Pair.LeaderPlayStep = TheatreFight::SecondsToStep(Aim.LeaderClipStartSeconds, 1.0 / (R->Fps * GSubsteps));
					Pair.LeaderPose = Aim.LeaderPose;
					Pair.Target = Aim.Target;
					Pair.LeaderName = Aim.LeaderName;
					Pair.LeaderSource = Aim.Source;
					Pair.PlannedWaitSeconds = Aim.PlannedWaitSeconds;
					// Doc 95 "As built (no wait at contact)": the arrival control's targets and the run-time departure check, from the FINAL
					// plan (after the re-plan): ready GArrivalTargetMarginSteps before the victim's play step, arrived the beat's offset + turn
					// before that; the trim only on a walked last leg (TheatreFight::PlanApproach's rule).
					const double PairDt = 1.0 / (R->Fps * GSubsteps);
					const TheatreRouteTiming::FBeatPlan& AttackBeat = Plan.Beats[BeatIndex];
					Pair.PlannedTurnSeconds = AttackBeat.PairTurnSeconds;
					Pair.TargetReadyStep = Pair.LeaderPlayStep - TheatreFight::GArrivalTargetMarginSteps;
					Pair.TargetArriveStep = Pair.TargetReadyStep - FMath::RoundToInt((AttackBeat.OffsetSeconds.Get(0.0) + AttackBeat.PairTurnSeconds) / PairDt);
					Pair.PlannedArriveSeconds = Solved.Marks.IsValidIndex(I) ? Solved.Marks[I].ArrivalTimeSec : 0.0;
					Pair.DepartureStopIndex = Aim.DepartureStopIndex;
					Pair.PlannedDepartureDelaySeconds = Aim.DepartureDelaySeconds;
					Pair.bDepartureElastic = Aim.bDepartureElastic;
					Pair.PlannedTrimSeconds = Aim.PlannedTrimSeconds;
					if (Solved.Marks.IsValidIndex(Pair.DepartureStopIndex))
					{
						Pair.PlannedLeaveSeconds = Solved.Marks[Pair.DepartureStopIndex].DepartureTimeSec;
						Pair.PlannedReadyAfterLeaveSeconds = Pair.PlannedArriveSeconds + AttackBeat.OffsetSeconds.Get(0.0) + AttackBeat.PairTurnSeconds - Pair.PlannedLeaveSeconds;
					}
					const TheatreGenAnimSolver::FGaitTable& PairGaits = Route.Solve.Params.Gaits;
					Pair.TrimFloorCmS = TheatreFight::GArrivalTrimFloorFrac * PairGaits.Rows[0].NominalCruiseCmS;
					if (Solved.Legs.IsValidIndex(I) && Solved.Legs[I].GaitIndex == 0 && R->SolverMarks.IsValidIndex(I) && PairGaits.ParseGaitName(R->SolverMarks[I].GaitName) <= 0)
					{
						const TheatreGenAnimSolver::FLegResult& FinalLeg = Solved.Legs[I];
						Pair.TrimCapacitySeconds = TheatreFight::ArrivalTrimCapacitySec(FinalLeg.RoundedLengthCm, FinalLeg.StartSpeedCmS, FinalLeg.TravelSecondsSolved, PairGaits.Rows[0]);
					}
				}
				Pair.Clip = bAttacker ? Pair.Facts.AttackerClip : Pair.Facts.VictimClip;
				UAnimMontage* RoleMontage = bAttacker ? Pair.Facts.AttackerMontage.Get() : Pair.Facts.VictimMontage.Get();
				// (Against the BEAT's plan, not the step: the attacker's first pair step is its pinned hold, which carries no clip.)
				const TheatreRouteTiming::FBeatPlan& PairBeatPlan = Plan.Beats[BeatIndex];
				if (!RoleMontage || Pair.Clip.ObjectPath != PairBeatPlan.ClipPath || !FMath::IsNearlyEqual(Pair.Clip.PlaySeconds, PairBeatPlan.ClipSeconds.Get(-1.0), 1e-9)
					|| Pair.Facts.Entry.Id != PairBeatPlan.PairClipId)
				{
					OutError = FString::Printf(TEXT("internal: mark %s beat %s: the plan timed %s (%s) at %.6f s but the playable clip is %s (%s) at %.6f s."),
						*Plan.Name, *Step.BeatName, *PairBeatPlan.ClipPath, *PairBeatPlan.PairClipId, PairBeatPlan.ClipSeconds.Get(-1.0), *Pair.Clip.ObjectPath,
						*Pair.Facts.Entry.Id, Pair.Clip.PlaySeconds);
					return false;
				}
				TheatreRouteMontage::ReadMontageFacts(RoleMontage, Pair.Montage);
				if (!Pair.Montage.bHasRootMotion || !Pair.Montage.Montage.IsValid())
				{
					OutError = FString::Printf(TEXT("mark %s beat %s: the takedown clip %s has no root motion - the paired bake plays root motion (doc 95 3.2); check the montage."),
						*Plan.Name, *Step.BeatName, *Pair.Clip.ObjectPath);
					return false;
				}
				if (!bAttacker && Pair.Facts.Entry.VictimEnds == TEXT("ragdoll"))
				{
					// Doc 95 C5 (lead Q1 "Build ragdoll"): the victim goes limp at its trigger and stays down to the end of the take. The
					// trigger = the clip's own ragdoll notify (TheatreRouteMontage::ReadRagdollTrigger); MY fallback when it has none (the brief):
					// the first hit, attacker-clip seconds / the attacker rate = real seconds, x the victim rate = victim montage time.
					// (victimEnds anything else: the clip plays to its end and blends back to idle, the C4a ending.)
					TheatreRouteMontage::FRagdollTriggerRead TriggerRead;
					FString TriggerError;
					if (TheatreRouteMontage::ReadRagdollTrigger(*RoleMontage, Pair.Ragdoll, TriggerRead, TriggerError))
					{
						Pair.RagdollFrom = TEXT("notify");
					}
					else if (Pair.Facts.HitsReal.Num() > 0)
					{
						Pair.Ragdoll = FTheatreRagdollTrigger();
						Pair.Ragdoll.MontageName = RoleMontage->GetName();
						Pair.Ragdoll.NotifyTimeSec = static_cast<float>(Pair.Facts.HitsReal[0].Seconds * FMath::Abs(Pair.Clip.RateScale));
						Pair.RagdollFrom = FString::Printf(TEXT("first hit (no usable notify: %s)"), *TriggerError);
					}
					else
					{
						OutError = FString::Printf(TEXT("mark %s beat %s: the takedown %s ends the victim in a ragdoll, but its clip has no ragdoll trigger and the catalogue no hit (%s)."),
							*Plan.Name, *Step.BeatName, *Pair.Facts.Entry.Id, *TriggerError);
						return false;
					}
					Pair.bRagdoll = true;
				}
				if (!bAttacker)
				{
					// Doc 95 "As built (get-up)": the victim's pairAfter. getsUp on an entry that does not end in the ragdoll mirrors theatre_py's
					// PAIR_AFTER_NOT_RAGDOLL (the take is not bakeable there); refused here too, never silently played as stays down.
					const TheatreFightPairs::EVictimAfter After = TheatreFightPairs::DecideVictimAfter(Pair.Facts.Entry.VictimEnds, TimingMarks[I].Beats[BeatIndex].PairAfter);
					if (After == TheatreFightPairs::EVictimAfter::NotRagdoll)
					{
						OutError = FString::Printf(TEXT("mark %s beat %s: the victim is set to get up, but the takedown %s ends with the victim '%s', not in a ragdoll - nothing to get up from (PAIR_AFTER_NOT_RAGDOLL). Set it back to stays down, or pick a takedown that ends in a ragdoll."),
							*Plan.Name, *Step.BeatName, *Pair.Facts.Entry.Id, *Pair.Facts.Entry.VictimEnds);
						return false;
					}
					Pair.bGetsUp = After == TheatreFightPairs::EVictimAfter::GetsUp && Pair.bRagdoll;
					if (Plan.AfterGetUpFrom != INDEX_NONE)
					{
						// (the plan sets AfterGetUpFrom only after a getsUp victim beat, and getsUp without a ragdoll ending is refused above)
						if (!Pair.bGetsUp)
						{
							OutError = FString::Printf(TEXT("mark %s beat %s: beats follow the takedown, but the victim does not get up - nothing plays after a takedown it stays down from (PAIR_NOT_LAST)."),
								*Plan.Name, *Step.BeatName);
							return false;
						}
						if (!PrepareAfterGetUp(*R, Plan, TimingMarks[I], TimingOptions, Pair, OutError))
						{
							return false;
						}
					}
				}
				Entry.PairIndex = R->PairPlays.Add(MoveTemp(Pair));
			}
			if (Step.Kind == TheatreRouteTiming::EPlayStep::SeatMontage)
			{
				// sitOn S3: BuildPlaySteps holds it to the GOAL's last beat; it must be the beat the sit resolver planned, playing ITS clip (the
				// preview timed that clip - never another), and never in a take with a fall or a takedown (both would be the last beat too).
				if (!R->Sit.IsSet() || I != R->Sit.Plan.MarkIndex || Step.BeatIndex != R->Sit.Plan.BeatIndex || Step.ClipPath != R->Sit.Plan.Clip.IntoPath
					|| R->Fall.IsSet() || R->PairPlays.Num() > 0)
				{
					OutError = FString::Printf(TEXT("internal: mark %s beat %s (%s): the sit step does not match the resolved sit (mark %d beat %d, clip %s) or shares the take with a fall / takedown."),
						*Plan.Name, *Step.BeatName, *Step.BeatKind, R->Sit.Plan.MarkIndex, R->Sit.Plan.BeatIndex, *R->Sit.Plan.Clip.IntoPath);
					return false;
				}
			}
			if (Step.Kind == TheatreRouteTiming::EPlayStep::Fall)
			{
				// Fall v1 (stays down): BuildPlaySteps already holds it to the GOAL's last beat; one per take, and never with a takedown in the
				// same take (both would be the take's last beat - theatre_py refuses that shape; refused here too, never half-played).
				if (I != MarkValues.Num() - 1 || R->Fall.IsSet() || R->PairPlays.Num() > 0)
				{
					OutError = FString::Printf(TEXT("mark %s beat %s (%s): a fall must be the last beat of the last mark, one per take, and not in a take with a takedown - the character stays down, nothing plays after it (FALL_LAST)."),
						*Plan.Name, *Step.BeatName, *Step.BeatKind);
					return false;
				}
				R->Fall.MarkIndex = I;
				R->Fall.BeatIndex = Step.BeatIndex;
				R->Fall.BeatName = Step.BeatName;
				// 2026-11-11: BuildPlaySteps lets an already-down fall through only as the one beat of a lone START (FALL_ALREADY_DOWN_NOT_START).
				R->bFallAlreadyDown = Step.bAlreadyDown;
			}
			if (Step.Kind == TheatreRouteTiming::EPlayStep::Montage)
			{
				// The montage that PLAYS, made by the very function whose facts timed the beat; checked against the plan so the clip the
				// record names, the clip that plays and the clip the preview timed cannot drift apart. Doc 108 s3.1: a looped perform's montage
				// repeats the clip to the beat (Step.LoopCount; the float montage length is compared to 1 ms) - every other step is unchanged.
				TStrongObjectPtr<UAnimMontage> Montage;
				TheatreBeatClips::FClipFacts Facts;
				FString ClipError;
				TheatreBeatClips::FPlayableOptions StepOptions;
				StepOptions.LoopCount = Step.LoopCount;
				const bool bLooped = Step.LoopCount != 1.0;
				if (!(bLooped ? TheatreBeatClips::LoadPlayable(Step.ClipPath, StepOptions, Montage, Facts, ClipError)
					: TheatreBeatClips::LoadPlayable(Step.ClipPath, Montage, Facts, ClipError)))
				{
					OutError = FString::Printf(TEXT("mark %s beat %s (%s): %s"), *Plan.Name, *Step.BeatName, *Step.BeatKind, *ClipError);
					return false;
				}
				if (Facts.ObjectPath != Step.ClipPath || !FMath::IsNearlyEqual(Facts.PlaySeconds, Step.ClipSeconds, bLooped ? 1e-3 : 1e-9))
				{
					OutError = FString::Printf(TEXT("internal: mark %s beat %s: the plan timed %s at %.6f s but the playable clip is %s at %.6f s."),
						*Plan.Name, *Step.BeatName, *Step.ClipPath, Step.ClipSeconds, *Facts.ObjectPath, Facts.PlaySeconds);
					return false;
				}
				Entry.OverlayIndex = R->OverlayMontages.Num();
				R->OverlayMontages.Add(MoveTemp(Montage));
				R->OverlayFacts.Add(Facts);
			}
			R->MarkQueues[I].Add(MoveTemp(Entry));
		}
		FBakeMark Mark;
		Mark.Name = Plan.Name;
		Mark.Kind = SolverKindName(Solved.Marks[I].Kind);
		Mark.Location = LastFed[I].LocationUE;
		Mark.HoldSeconds = LastFed[I].HoldSeconds;
		Mark.TravelSeconds = LastFed[I].TravelSeconds;
		Mark.Gait = LastFed[I].GaitName;
		Mark.TurnDeg = LastFed[I].TurnDeltaDeg;
		R->Marks.Add(MoveTemp(Mark));
	}
	if (R->OverlayMontages.Num() > 0)
	{
		// For the BEGIN line only (which list file the default clips came from); the chosen clips themselves are recorded per beat.
		TheatreBeatClips::FClipList ClipList;
		FString ListError;
		R->ClipListIdentity = TheatreBeatClips::LoadClipList(ClipList, ListError)
			? FString::Printf(TEXT("%s (md5 %s)"), *ClipList.Path, *ClipList.ContentMd5) : FString::Printf(TEXT("unreadable now: %s"), *ListError);
	}
	R->StartFeet = R->Marks[0].Location;
	const double StartVsSlotCm = FVector::Dist2D(R->StartFeet, R->Cal.StartMeshToWorld.GetLocation());

	// ---- Timing: the extended range, with the 5 s before the shot STORED and an unrecorded ABP warm-up in front of it.
	R->Dt = 1.0 / (R->Fps * GSubsteps);
	R->LastSeconds = (R->ShotEndFrame - R->ShotStartFrame) / R->Fps;
	R->Range = FShotSimRange::Extended(R->LastSeconds);
	R->Range.PreRollSeconds = GRangePreRollSeconds + GRouteAbpSettleSeconds;
	{
		FString RangeError;
		if (!R->Range.Validate(RangeError))
		{
			OutError = FString::Printf(TEXT("sim range: %s"), *RangeError);
			return false;
		}
	}
	R->RangeSteps = R->Range.ResolveSteps(R->Dt);
	R->PreRollSteps = R->RangeSteps.PreRollSteps;
	R->StoredPreRollSteps = FMath::RoundToInt32(GRangePreRollSeconds / R->Dt);
	R->CacheStartFrame = R->ShotStartFrame - R->StoredPreRollSteps / GSubsteps;
	// record_route_bake refuses a cache that does not start exactly 5 s before the shot: check it here, before any clock is taken.
	if (R->StoredPreRollSteps % GSubsteps != 0 || R->StoredPreRollSteps >= R->PreRollSteps
		|| R->CacheStartFrame != R->ShotStartFrame - FMath::RoundToInt32(GRangePreRollSeconds * R->Fps))
	{
		OutError = FString::Printf(TEXT("internal: the stored pre-roll (%d steps of %d, first frame %d) does not start %.0f s before shot frame %d on a stage frame."),
			R->StoredPreRollSteps, R->PreRollSteps, R->CacheStartFrame, GRangePreRollSeconds, R->ShotStartFrame);
		return false;
	}
	// ---- 2026-11-11 "ALREADY DOWN": the take's only beat is a fall on its lone START, set to already down. The run begins at the
	// (negative) step the ragdoll starts on, inside the stored pre-roll - doc 103's pre-shot start machinery (SimPreRollStep runs the
	// take's step body from DepartStep on), with the standing take's queue in place of a walk - so the body has settled by the shot's
	// first frame (SimFallStep logs the pelvis speed at t = 0 and warns when it is not at rest). Every other take: nothing here.
	if (R->bFallAlreadyDown)
	{
		if (!R->bStandingTake || R->DepartStep != 0 || !R->Fall.IsSet() || R->Fall.MarkIndex != 0)
		{
			OutError = FString::Printf(TEXT("internal: an already-down fall needs a one-mark standing take with no pre-shot start (standing %d, depart step %d, fall mark %d)."),
				R->bStandingTake ? 1 : 0, R->DepartStep, R->Fall.MarkIndex);
			return false;
		}
		bool bClamped = false;
		R->DepartStep = TheatreRouteTiming::AlreadyDownStartStep(R->Dt, R->StoredPreRollSteps, bClamped);
		if (R->DepartStep >= 0)
		{
			OutError = FString::Printf(TEXT("internal: the already-down start step is %d (dt %.9f s, %d stored pre-roll steps) - it must be before the shot."),
				R->DepartStep, R->Dt, R->StoredPreRollSteps);
			return false;
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  ALREADY DOWN %s/%s: the ragdoll starts at t=%.4fs = record step %d (wanted -%.1f s%s), inside the stored pre-roll (first stored step %d); no stand on the mark first"),
			*R->RoutePlan.Marks[0].Name, *R->Fall.BeatName, R->DepartStep * R->Dt, R->DepartStep, TheatreRouteTiming::GAlreadyDownLeadSeconds,
			bClamped ? TEXT(", CLAMPED to the first stored pre-roll step") : TEXT(""), -R->StoredPreRollSteps);
		if (bClamped)
		{
			R->Warnings.AddUnique(FString::Printf(TEXT("mark %s: the already-down fall starts %.2f s before the shot, not %.1f s - the stored pre-roll is shorter; the body may still be settling at the shot's first frame"),
				*R->RoutePlan.Marks[0].Name, -R->DepartStep * R->Dt, TheatreRouteTiming::GAlreadyDownLeadSeconds));
		}
	}
	// Doc 108 stream C: the upper-body track (needs the plan, the traversals and the shot's last second, all known now). A take with no
	// items and no perform beat: nothing, R->Upper stays null.
	if (!PrepareRouteUpperBody(*R, MarkValues, bHasUpperValues ? &UpperValues : nullptr, bHasWeaponValues ? &WeaponValues : nullptr, Solved,
		*StageActor, *CdoMesh, OutError))
	{
		return false;
	}
	R->SettleSteps = FMath::Max(1, FMath::CeilToInt(GSettleSeconds / R->Dt - 1e-9));
	R->PredictedSeconds = Solved.Marks.Last().DepartureTimeSec;
	R->HardCapSeconds = R->Range.LastSeconds + R->Range.HardCapAfterLastSeconds;
	// 2026-10-13: a bake that plays a clip (any montage step above) also fingerprints the beat clip list, so a later edit of
	// Content/Direction/beat_clips.json reads this take out of date ("beat_clips.json"); a bake that plays none keeps the old string.
	// Slice X5: a bake that PLAYS a traversal also fingerprints the traversal clip list ("events") and, per obstacle mark, the planner's
	// decision (lead 2026-10-13: "so a flip reads out of date"). A take with no traversal gets exactly the pre-X5 string.
	{
		TArray<FString> Decisions;
		for (const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P : R->Traversals)
		{
			const int32 M = P.Item.Event.MarkIndex;
			Decisions.Add(FString::Printf(TEXT("%s=%s"), R->RoutePlan.Marks.IsValidIndex(M) ? *R->RoutePlan.Marks[M].Name : *FString::FromInt(M), *P.Decision));
		}
		// Doc 94 6.2: a take that baked an "Arrive with" mark also carries ";sync=<GRouteSyncCodeVersion>" (a CODE key); an unsynced take
		// keeps its exact string.
		// Doc 95 C4a: a take that plays a paired clip also carries ";pair=<GRoutePairCodeVersion>;pairs=<catalogue md5>" (pair a CODE key);
		// every other take keeps its exact string. Order = the take projection's (TheatreRouteTake.cpp): sync part, then pairs part.
		// Doc 95 "As built (get-up)": a victim set to get up also carries ";getup=<GRouteGetUpCodeVersion>" (a CODE key), LAST; a stays-down
		// victim, its attacker and every other take keep their exact string (no route-pair bump: the stays-down bake is unchanged).
		// Doc 103: a take with a pre-shot start or a turn on arrival also carries ";stride=" (a CODE key), LAST; every other take keeps its
		// exact string.
		// Doc 108 stream C: a take with upper-body items or a perform beat also carries ";upper=...;upperclips=<md5>" (upper a CODE key),
		// LAST; every other take keeps its exact string.
		// Fall v1 (2026-11-11): a take that bakes a fall also carries ";fall=<GRouteFallCodeVersion>" (a CODE key), LAST - after the upper
		// part; every other take keeps its exact string.
		// 2026-11-11: a take that bakes a vault / hurdle over a lower far side also carries ";vaultdrop=<GRouteVaultDropCodeVersion>" (a CODE
		// key), LAST - after the fall part; every other take keeps its exact string.
		// 2026-11-11 (sitOn S3): a take that bakes a sit also carries ";sit=<code version>|pw=<engine edit marker>|clips=<bench catalogue md5>"
		// (a CODE key), LAST - after the vault-then-drop part; every other take keeps its exact string.
		// Doc 129: a take that carries a Loose value (departure delay / pace) also carries ";loose=<GRouteLooseCodeVersion>" (a CODE key),
		// OUTERMOST - after the sit part; every other take keeps its exact string.
		R->Fingerprint = TheatreGenAnim::WithRouteLoosePart(TheatreGenAnim::WithRouteSitPart(TheatreGenAnim::WithRouteVaultDropPart(TheatreGenAnim::WithRouteFallPart(TheatreGenAnim::WithRouteUpperPart(TheatreGenAnim::WithRouteStridePart(TheatreGenAnim::WithRouteGetUpPart(TheatreGenAnim::WithRoutePairsPart(TheatreGenAnim::WithRouteSyncPart(TheatreGenAnim::ComputeRouteSolverFingerprintWithTraversals(/*bWithBeatClipList=*/R->OverlayMontages.Num() > 0,
			/*bWithTraversalClips=*/R->Traversals.Num() > 0, Decisions), /*bSynced=*/R->RouteSyncs.Num() > 0), /*bPaired=*/R->PairPlays.Num() > 0),
			/*bGetsUp=*/R->PairPlays.ContainsByPredicate([](const FTheatreGenAnimBakeRun::FRoutePairPlay& P) { return P.bGetsUp; })),
			/*bStride=*/(R->DepartStep < 0 && !R->bFallAlreadyDown) || R->ArrivalTurns.Num() > 0),
			/*bUpper=*/R->Upper.IsValid(), R->Upper.IsValid() ? R->Upper->UpperClipsMd5 : FString()),
			/*bFall=*/R->Fall.IsSet()),
			/*bVaultDrop=*/R->Traversals.ContainsByPredicate([](const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P) { return IsVaultDropPlay(P); })),
			/*bSit=*/R->Sit.IsSet(), R->Sit.IsSet() ? TheatreRouteSit::SitFingerprintValue(R->Sit.Plan.Catalogue.Md5) : FString()),
			/*bLoose=*/R->bRouteLoose);
		// B5 (2026-12-14): a converted character's take also carries ";rig=<GRouteRigCodeVersion>" (a CODE key), OUTERMOST - after the loose
		// part; every kit-Manny take keeps its exact string.
		R->Fingerprint = TheatreGenAnim::WithRouteRigPart(R->Fingerprint, R->bRouteRig);
	}
	{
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
	if (R->PredictedSeconds > R->HardCapSeconds)
	{
		R->Warnings.Add(FString::Printf(TEXT("the predicted take (%.2fs) is longer than the hard cap (last frame + %.0fs = %.2fs): it will be CUT OFF there (prediction only) - lengthen the shot or shorten the route"),
			R->PredictedSeconds, R->Range.HardCapAfterLastSeconds, R->HardCapSeconds));
	}

	// ---- BEGIN log (the Route adapter's own grep keys; no GenAnim line is reused for a Route bake). "state": as the GenAnim BEGIN line -
	// Python's, or SOLVER_DRIFT when the recorded fingerprint differs from this bake's (the timeline badge's rule).
	const TheatreGenAnim::FSolverDrift BeginDrift = R->SnapshotState == TEXT("FRESH")
		? TheatreGenAnim::CompareSolverFingerprints(R->SnapshotBakeFingerprint, R->Fingerprint) : TheatreGenAnim::FSolverDrift();
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== Route.Bake BEGIN %s | character %s | %d marks | shot %s %d..%d @ %.0f fps | fixed dt %.6fs (%d Hz, k=%d) | state %s | %s | island %s ==="),
		*R->TakePath, *R->CharacterPath, R->Marks.Num(), *R->ShotId, R->ShotStartFrame, R->ShotEndFrame, R->Fps, R->Dt, FMath::RoundToInt32(1.0 / R->Dt), GSubsteps,
		BeginDrift.bDrift ? TEXT("SOLVER_DRIFT") : *R->SnapshotState, *R->InputHash, *R->IslandHash);
	if (BeginDrift.bDrift)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *BeginDrift.Reason);
	}
	if (R->Options.bSimulateOnly)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  SIMULATE ONLY (doc 92 P2, the bar's Play): the cache goes to a scratch file under %s and plays from the stage's session layer - nothing is reserved, recorded, activated or saved."),
			*TheatreRoutePreview::GetScratchRoot());
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  solver fingerprint: %s"), *R->Fingerprint);
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  navmesh: built once for the %d timing pass(es) over %s - the marks' box + %.0f cm margin + %.0f cm for the longest run-up"),
		TwoPass.NumSolves, *R->RouteSearchBox.ToString(), TheatreGenAnimSolveWorld::ReadXYMarginCm(), RunUpGrowthCm);
	if (Route.NumNavBuilds > 1)
	{
		// Slice X5: a take with a traversal request rebuilds keeping every mark's / take-off's / landing's patch (TheatreRouteTraversal).
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  navmesh: %d builds by the planner (traversals: the last kept %d extra anchor(s))"), Route.NumNavBuilds, R->RouteExtraAnchors.Num());
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  calibration source: %s %s (%s)"), *GetPathNameSafe(R->Cal.SourceMesh.Get()),
		R->bCaptureDual ? TEXT("from the visible-mesh SCS template") : TEXT("from the sim mesh resolution"), R->bCaptureDual ? TEXT("dual") : TEXT("single"));
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  start: feet %s, actor yaw %.3fdeg (measured slot facing = START's arrival facing), %.2fcm from the slot placement%s; standing start (the run-up is later work)"),
		*R->StartFeet.ToString(), R->StartActorYawDeg, StartVsSlotCm, StartVsSlotCm > 1.0 ? TEXT(" - the stored pre-roll places the character on the START mark") : TEXT(""));
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  solve: %d pass(es), %d tris, %d pathed -> %d driven points, gait style %d, standing turn %.0f deg/s, predicted take %.3fs (hard cap %.1fs sim)"),
		TwoPass.NumSolves, A.Solve.TrianglesGathered, A.Solve.PathedPoints.Num(), Solved.DrivenPoints.Num(), A.Solve.GaitStyleIndex, R->TurnRateDegS,
		R->PredictedSeconds, R->HardCapSeconds);
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  sim range: pre-roll %.3fs (%d steps: %.3fs ABP warm-up unrecorded, then %.3fs STORED = frames %d..%d), record from shot frame %d (t=0) to max(last frame %d = t %.3fs + %.0fs = step %d, settle), hard cap last + %.0fs = step %d (%.2fs sim): the take is CUT OFF there if the route is unfinished."),
		R->Range.PreRollSeconds, R->PreRollSteps, GRouteAbpSettleSeconds, GRangePreRollSeconds, R->CacheStartFrame, R->ShotStartFrame - 1, R->ShotStartFrame,
		R->ShotEndFrame, R->LastSeconds, R->Range.PostRollSeconds, R->RangeSteps.MinEndStep, R->Range.HardCapAfterLastSeconds, R->RangeSteps.HardCapStep, R->HardCapSeconds);
	for (int32 I = 1; I < Solved.Legs.Num(); ++I)
	{
		const TheatreGenAnimSolver::FLegResult& Leg = Solved.Legs[I];
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  leg %d->%d: %s%s cruise %.0f cm/s%s, %.0fcm, travel %.3fs%s"),
			Leg.FromMarkIndex, Leg.ToMarkIndex, GaitName(Leg.GaitIndex), Leg.bGaitCarried ? TEXT(" (auto, carried)") : Leg.bGaitWasAuto ? TEXT(" (auto)") : TEXT(" (explicit)"),
			Leg.CruiseCmS, Leg.bOutsideGaitBand ? TEXT(" OUTSIDE ITS BAND (D20)") : TEXT(""), Leg.RoundedLengthCm, Leg.TravelSecondsSolved,
			Leg.bAuthoredTravel ? TEXT(" (authored)") : TEXT(" (natural)"));
	}
	auto YawText = [](const TOptional<double>& Yaw) { return Yaw.IsSet() ? FString::Printf(TEXT("%.3fdeg"), *Yaw) : FString(TEXT("unknown")); };
	for (int32 I = 0; I < Solved.Marks.Num(); ++I)
	{
		const TheatreGenAnimSolver::FMarkResult& M = Solved.Marks[I];
		const TheatreRouteTiming::FMarkPlan& Plan = R->RoutePlan.Marks[I];
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  mark %s [%d] %s at %s: predicted arrive %.3fs leave %.3fs (hold %.3fs, net turn %+.1fdeg) | arrival yaw %s -> departure yaw %s | %d beat(s), %d play step(s)"),
			*Plan.Name, I, SolverKindName(M.Kind), *M.LocationUE.ToString(), M.ArrivalTimeSec, M.DepartureTimeSec, M.HoldSeconds, M.TurnDeltaDeg,
			*YawText(R->RouteArrivalYawDeg.IsValidIndex(I) ? R->RouteArrivalYawDeg[I] : TOptional<double>()), *YawText(Plan.DepartureYawDeg),
			Plan.Beats.Num(), R->MarkQueues[I].Num());
		for (const FMarkQueueEntry& E : R->MarkQueues[I])
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    plan: beat %s (%s) %s %.3fs%s"), *E.Step.BeatName, *E.Step.BeatKind, PlayStepKindName(E.Step.Kind), E.Step.BudgetSeconds,
				E.Step.Kind == TheatreRouteTiming::EPlayStep::Turn ? *FString::Printf(TEXT(" - turn %+.1fdeg to %.3fdeg (%.3fs of it turning)"), E.Step.TurnDeg, E.Step.TargetYawDeg, E.Step.PlannedTurnSeconds)
				: E.Step.Kind == TheatreRouteTiming::EPlayStep::Montage ? *FString::Printf(TEXT(" - clip %s plays %.3fs, then %.3fs standing"), *E.Step.ClipPath, E.Step.ClipSeconds, FMath::Max(0.0, E.Step.BudgetSeconds - E.Step.ClipSeconds))
				: TEXT(""));
			if (R->OverlayFacts.IsValidIndex(E.OverlayIndex))
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("      clip facts: %s"), *TheatreBeatClips::DescribeFacts(R->OverlayFacts[E.OverlayIndex]));
			}
		}
	}
	if (!R->ClipListIdentity.IsEmpty())
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  beat clips: %d montage overlay(s); default clips from %s; a beat's variant overrides"), R->OverlayMontages.Num(), *R->ClipListIdentity);
	}
	// Slice X5: one TRAVERSAL line per played traversal - the check script's grep key ("  TRAVERSAL <mark> ..."): the preview's planned
	// take-off / crossing / landing times, the clip and its hand-off rule.
	for (const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P : R->Traversals)
	{
		const int32 M = P.Item.Event.MarkIndex;
		if (P.Item.Resolved.bJump)
		{
			// Doc 91 step 5b: the jump's plan (no clip, no obstacle).
			const TheatreRouteJump::FJumpLegResult& J = P.Item.Resolved.Jump;
			// Route-baker/10: a run-up jump also says where its speed-up starts, at what gait, and the take-off speed it is planned to reach.
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TRAVERSAL %s: source %s, %s (gap %.0fcm, drop %.0fcm) | planned take-off %.3fs at %s (driven point %d), touchdown %.3fs at %s (driven point %d) | %d steps (%.3fs), apex %.1fcm, approach %.0f cm/s%s, launch %.0f cm/s (%s, needed %.0f, %.0fcm past the planned landing) | decision %s"),
				R->RoutePlan.Marks.IsValidIndex(M) ? *R->RoutePlan.Marks[M].Name : TEXT("?"), TheatreRouteTraversal::LexToString(P.Item.Event.Source),
				TheatreRouteJump::JumpClassName(J), J.GapCm, J.DropCm, P.Piece.TakeOffTimeSec, *J.TakeOff.ToCompactString(), P.Piece.TakeOffDrivenIndex,
				P.Piece.LandingTimeSec, *J.Landing.ToCompactString(), P.Piece.LandingDrivenIndex, J.Plan.Steps, J.Plan.Arc.FlightSeconds, J.ApexCm,
				J.RunUpSpeedCmS > 0.0 ? J.ApproachSpeedCmS : P.Item.Resolved.EntrySpeedCmS,
				J.RunUpSpeedCmS > 0.0 ? *FString::Printf(TEXT(", RUN-UP %.0fcm at %s from t=%.3fs (driven point %d) to %.0f cm/s%s"), J.RunUpLengthCm,
					TheatreRouteTraversal::GaitNameOf(J.RunUpGaitIndex), P.Piece.RunUpStartTimeSec, P.Piece.RunUpStartDrivenIndex, J.RunUpSpeedCmS,
					J.bRunUpFromLegStart ? TEXT(" (from the leg's start)") : TEXT("")) : TEXT(""),
				J.LaunchSpeedCmS, TheatreRouteJump::JumpFlightName(J.Flight), J.NeededSpeedCmS, J.CarriedPastCm, *P.Decision);
			continue;
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TRAVERSAL %s: source %s, %s over %s, clip %s (%s) | planned take-off %.3fs (driven point %d), crossing %.3fs, landing %.3fs (driven point %d) | entry %.0f / exit %.0f cm/s | height %.1fcm | decision %s"),
			R->RoutePlan.Marks.IsValidIndex(M) ? *R->RoutePlan.Marks[M].Name : TEXT("?"), TheatreRouteTraversal::LexToString(P.Item.Event.Source),
			TheatreRouteCrossing::TraversalClassName(P.Item.Resolved.Geometry.Class), *P.Item.Event.ObstaclePath, *P.Item.Resolved.Entry.ObjectPath,
			*P.Item.Resolved.ClipHow, P.Piece.TakeOffTimeSec, P.Piece.TakeOffDrivenIndex, P.Piece.CrossingTimeSec, P.Piece.LandingTimeSec,
			P.Piece.LandingDrivenIndex, P.Item.Resolved.EntrySpeedCmS, P.Item.Resolved.ExitSpeedCmS, P.Item.Resolved.Geometry.HeightCm, *P.Decision);
	}
	// Fall v1: the grep key ("  FALL <mark>/<beat>") - what the fall plays and when it is planned to start.
	if (R->Fall.IsSet())
	{
		const TheatreRouteTiming::FBeatPlan* FallPlan = R->RoutePlan.Marks.IsValidIndex(R->Fall.MarkIndex) && R->RoutePlan.Marks[R->Fall.MarkIndex].Beats.IsValidIndex(R->Fall.BeatIndex)
			? &R->RoutePlan.Marks[R->Fall.MarkIndex].Beats[R->Fall.BeatIndex] : nullptr;
		const double PlannedFall = Solved.Marks.IsValidIndex(R->Fall.MarkIndex) && FallPlan && FallPlan->OffsetSeconds.IsSet()
			? Solved.Marks[R->Fall.MarkIndex].ArrivalTimeSec + *FallPlan->OffsetSeconds : -1.0;
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  FALL %s/%s: v1 stays down - the ragdoll starts on the beat's start (no clip; the motion it has goes to the bodies) and is recorded to the end of the take, no get-up | planned start %s"),
			*R->Marks[R->Fall.MarkIndex].Name, *R->Fall.BeatName, PlannedFall >= 0.0 ? *FString::Printf(TEXT("%.3fs"), PlannedFall) : TEXT("unknown"));
	}
	// sitOn S3: the grep key ("  SIT <mark>/<beat>") - the clip, the approach, the planned start; and SIT_APPROACH_OFF_NAV against the SOLVE
	// (the walk must end where the clip was planned from - the warp absorbs a few cm, not a point inside the bench).
	if (R->Sit.IsSet())
	{
		const TheatreRouteSit::FSitPlan& SP = R->Sit.Plan;
		const FString OffNav = TheatreRouteSit::CheckApproachOnNav(SP.MarkName, SP.Geometry.ApproachFeet,
			Solved.DrivenPoints.Num() > 0 ? Solved.DrivenPoints.Last() : SP.Geometry.ApproachFeet);
		if (!OffNav.IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s. Nothing simulated."), *OffNav);
			return false;
		}
		const TheatreRouteTiming::FBeatPlan* SitBeat = R->RoutePlan.Marks.IsValidIndex(SP.MarkIndex) && R->RoutePlan.Marks[SP.MarkIndex].Beats.IsValidIndex(SP.BeatIndex)
			? &R->RoutePlan.Marks[SP.MarkIndex].Beats[SP.BeatIndex] : nullptr;
		const double PlannedArrive = Solved.Marks.IsValidIndex(SP.MarkIndex) ? Solved.Marks[SP.MarkIndex].ArrivalTimeSec : -1.0;
		const double PlannedBeat = PlannedArrive >= 0.0 && SitBeat && SitBeat->OffsetSeconds.IsSet() ? PlannedArrive + *SitBeat->OffsetSeconds : -1.0;
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  SIT %s/%s: %s clip %s (%s foot) | planned beat start %s, turn %+.1fdeg (%.3fs) onto yaw %.2f, then the clip from pos %.4f (%.3fs) -> seated at %s; idle loop %s to the end | %s"),
			*SP.MarkName, *SP.BeatName, *SP.Chosen().Direction, *SP.Clip.IntoPath, *SP.Chosen().Foot,
			PlannedBeat >= 0.0 ? *FString::Printf(TEXT("%.3fs"), PlannedBeat) : TEXT("unknown"), SitBeat ? SitBeat->SitTurnDeg : 0.0, SitBeat ? SitBeat->SitTurnSeconds : 0.0,
			SP.Geometry.ApproachYawDeg, SP.Clip.TurnPos, SP.Clip.PlaySeconds,
			PlannedBeat >= 0.0 && SitBeat && SitBeat->DurationSeconds.IsSet() ? *FString::Printf(TEXT("%.3fs"), PlannedBeat + *SitBeat->DurationSeconds) : TEXT("unknown"),
			*SP.Catalogue.IdlePath, *TheatreRouteSit::SitFingerprintValue(SP.Catalogue.Md5));
	}
	// Doc 95 C4a: one PAIR line per paired clip the bake plays - the grep key ("  PAIR <mark>/<beat>"): the catalogue entry, the clip, the
	// planned clip start (the preview's), the facts' warnings.
	for (const FTheatreGenAnimBakeRun::FRoutePairPlay& P : R->PairPlays)
	{
		const TheatreRouteTiming::FBeatPlan* BeatPlan = R->RoutePlan.Marks.IsValidIndex(P.MarkIndex) && R->RoutePlan.Marks[P.MarkIndex].Beats.IsValidIndex(P.BeatIndex)
			? &R->RoutePlan.Marks[P.MarkIndex].Beats[P.BeatIndex] : nullptr;
		const double PlannedStart = Solved.Marks.IsValidIndex(P.MarkIndex) && BeatPlan && BeatPlan->OffsetSeconds.IsSet()
			? Solved.Marks[P.MarkIndex].ArrivalTimeSec + *BeatPlan->OffsetSeconds : -1.0;
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR %s/%s: %s of takedown %s '%s' (%s, from %s, %s) | clip %s plays %.3fs (length %.3f / rate %.3f), root motion, unwarped | first hit %.3fs after the clip start | victim ragdoll trigger %s%s | offset %s yaw %.1f (%s) | planned clip start %s"),
			*R->Marks[P.MarkIndex].Name, *P.BeatName, *P.Role, *P.Facts.Entry.Id, *P.Facts.Entry.Label, *P.Facts.Entry.Strike, *P.Facts.Entry.Direction, *P.Facts.Entry.Entry,
			*P.Clip.ObjectPath, P.Clip.PlaySeconds, P.Clip.LengthSeconds, P.Clip.RateScale, P.Facts.ContactRealSeconds,
			P.Facts.RagdollTriggerRealSeconds >= 0.0 ? *FString::Printf(TEXT("%.3fs after the clip start"), P.Facts.RagdollTriggerRealSeconds) : TEXT("none"),
			P.bRagdoll ? *FString::Printf(TEXT(" - RAGDOLL at clip pos %.4f (%s), %s"), P.Ragdoll.NotifyTimeSec, *P.RagdollFrom,
					P.bGetsUp ? TEXT("then GETS UP at rest (pairAfter getsUp) and holds standing") : TEXT("held to the end"))
				: P.Role == TEXT("victim") ? TEXT(" - no ragdoll (victimEnds is not 'ragdoll': the clip blends back to idle)") : TEXT(""),
			*P.Facts.Offset.AttackerInVictimCm.ToString(), P.Facts.Offset.YawDeg, *P.Facts.OffsetSource,
			PlannedStart >= 0.0 ? *FString::Printf(TEXT("%.3fs"), PlannedStart) : TEXT("unknown"));
		for (const FString& W : P.Facts.Warnings)
		{
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  PAIR %s/%s facts: %s"), *R->Marks[P.MarkIndex].Name, *P.BeatName, *W);
		}
		// Doc 95 "As built (walking victim settles; recorded re-place)": a walking victim stops where its route ENDS (the approach stop
		// TickSettleToStop lands on), which is the navmesh-snapped mark when the mark is off the walkable floor (sh004's m002: 20 cm). The
		// preview derives the attacker's plan spot from that same point (TheatreFightPairs::VictimPlannedStandPoint); say it here too.
		if (P.Role == TEXT("victim"))
		{
			const FVector Stand = TheatreFightPairs::VictimPlannedStandPoint(R->Marks[P.MarkIndex].Location, Solved.DrivenPoints, P.MarkIndex == R->Marks.Num() - 1);
			const double OffCm = FVector::Dist2D(Stand, R->Marks[P.MarkIndex].Location);
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR %s/%s stand point: the route ends at X=%.3f Y=%.3f, %.2fcm from the mark%s"),
				*R->Marks[P.MarkIndex].Name, *P.BeatName, Stand.X, Stand.Y, OffCm,
				OffCm > TheatreFight::GPairMarkStaleCm ? TEXT(" - the mark is off the walkable floor (the path query snapped it); the victim settles there and the takedown starts there") : TEXT(""));
			if (OffCm > TheatreFight::GPairMarkStaleCm)
			{
				R->Warnings.AddUnique(FString::Printf(TEXT("takedown mark %s is %.0f cm off the walkable floor: %s stops %.0f cm short of it and takes the takedown there (the attacker's spot follows). Move the mark onto the floor to take it on the mark."),
					*R->Marks[P.MarkIndex].Name, OffCm, *FPaths::GetCleanFilename(R->CharacterPath), OffCm));
			}
		}
	}
	for (const FString& Line : SyncLines)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *Line);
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

	// ---- 4. OWN THE CLOCK through the shot-sim session - the same client, the same Begin as a GenAnim bake.
	UTheatreShotSimSession* Session = GEditor->GetEditorSubsystem<UTheatreShotSimSession>();
	if (!Session)
	{
		OutError = TEXT("no UTheatreShotSimSession editor subsystem.");
		return false;
	}
	R->Phase = EBakePhase::Simulating;
	R->Session = Session;
	Run = R; // before Begin binds anything: a cancel that fires immediately must find a live Run
	FShotSimConfig Config;
	Config.Dt = R->Dt;
	Config.Range = R->Range;
	Config.NumRuns = R->NumRuns;
	Config.TakeKey = R->TakePath;
	if (!Session->Begin(Config, MakeShared<FGenAnimBakeSimClient>(this, R), World, StageActor, OutError))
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
	if (R->Kind == ETakeKind::Route)
	{
		// The Route adapter's own grep keys (=== Route.Bake END OK / FAILED); the GenAnim lines below are untouched.
		if (R->Options.bSimulateOnly)
		{
			// Doc 92 P2: a simulate-only run has its own keys - it never reserves, records or activates, so the bake line would lie.
			if (bSuccess)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== Route.Preview END OK %s | outcome %s | %d frames %d..%d (shot %d..%d) | scratch %s | NOT recorded, NOT activated, nothing saved | %d warning(s) | %.1fs wall%s ==="),
					*R->TakePath, *R->Outcome, R->NumFrames, R->CacheStartFrame, R->CacheStartFrame + R->NumFrames - 1, R->ShotStartFrame, R->ShotEndFrame, *R->CachePath,
					R->Warnings.Num(), WallSeconds, Error.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" | %s"), *Error));
			}
			else
			{
				UE_LOG(LogTheatreGenAnimBake, Error, TEXT("=== Route.Preview END FAILED %s | %s | nothing kept | %.1fs wall ==="), *R->TakePath, *Error, WallSeconds);
			}
		}
		else if (bSuccess)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== Route.Bake END OK %s | outcome %s | %d frames %d..%d (shot %d..%d; pre-shot frames stored) | artifact %s | record %s | %s | determinism %s | verify %s | %d warning(s) | %.1fs wall%s ==="),
				*R->TakePath, *R->Outcome, R->NumFrames, R->CacheStartFrame, R->CacheStartFrame + R->NumFrames - 1, R->ShotStartFrame, R->ShotEndFrame, *R->CachePath,
				*R->RecordState, R->bActivated ? TEXT("ACTIVE") : TEXT("NOT ACTIVATED"), *R->DeterminismResult, *R->VerifyResult, R->Warnings.Num(), WallSeconds,
				Error.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" | %s"), *Error));
		}
		else
		{
			UE_LOG(LogTheatreGenAnimBake, Error, TEXT("=== Route.Bake END FAILED %s | %s | %s | %.1fs wall ==="),
				*R->TakePath, *Error, R->CachePath.IsEmpty() ? TEXT("nothing written") : *FString::Printf(TEXT("artifact %s"), *R->CachePath), WallSeconds);
		}
	}
	else if (bSuccess)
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

	// ---- Doc 82: beat playback. A mark's queue (R.MarkQueues) is played entry by entry; see the file header.

	/**
	 * Doc 84: start a Montage play step's clip on the SIM mesh's anim instance (the mesh the ABP runs on; the visible mesh retargets from
	 * it). StartPosition is in montage time: 0 when the hold's timer starts on the next tick, dt when that tick already ran (the glide case,
	 * file header). False = the anim instance refused it: the bake aborts (a look-around that silently did not play would be a fake).
	 */
	static bool StartOverlay(FTheatreGenAnimBakeRun& R, FSimRun& S, ATheatreCharacterProxy* Actor, int32 MarkIndex, int32 BeatIndex, int32 OverlayIndex,
		float StartPosition, int32 RecordStep)
	{
		USkeletalMeshComponent* Sim = Actor ? Actor->GetSimMesh() : nullptr;
		UAnimInstance* Anim = Sim ? Sim->GetAnimInstance() : nullptr;
		UAnimMontage* Montage = R.OverlayMontages.IsValidIndex(OverlayIndex) ? R.OverlayMontages[OverlayIndex].Get() : nullptr;
		const FString& MarkName = R.Marks[MarkIndex].Name;
		const FString BeatName = R.RoutePlan.Marks.IsValidIndex(MarkIndex) && R.RoutePlan.Marks[MarkIndex].Beats.IsValidIndex(BeatIndex)
			? R.RoutePlan.Marks[MarkIndex].Beats[BeatIndex].Name : FString::Printf(TEXT("#%d"), BeatIndex);
		const float Played = (Anim && Montage) ? Anim->Montage_Play(Montage, 1.0f, EMontagePlayReturnType::MontageLength, StartPosition, /*bStopAllMontages=*/true) : 0.0f;
		if (Played <= 0.0f)
		{
			SetPendingAbort(R, FString::Printf(TEXT("mark %s beat %s: the character's anim instance (%s) refused to play clip %s (Montage_Play returned %.3f - wrong skeleton or no %s slot?)."),
				*MarkName, *BeatName, *GetNameSafe(Anim), R.OverlayFacts.IsValidIndex(OverlayIndex) ? *R.OverlayFacts[OverlayIndex].ObjectPath : TEXT("?"), Played,
				*TheatreBeatClips::SlotName().ToString()));
			return false;
		}
		FSimRun::FOverlayPlay Play;
		Play.Mark = MarkIndex;
		Play.Beat = BeatIndex;
		Play.Overlay = OverlayIndex;
		Play.StartStep = RecordStep;
		Play.StartPosition = StartPosition;
		S.ActiveOverlay = S.Overlays.Add(Play);
		if (S.bCaptureFrames)
		{
			const TheatreBeatClips::FClipFacts& F = R.OverlayFacts[OverlayIndex];
			const FString Line = FString::Printf(TEXT("mark %s beat %s: MONTAGE %s started at clip position %.4fs (plays %.3fs; auto blend-out from %.3fs)"),
				*MarkName, *BeatName, *F.ObjectPath, StartPosition, F.PlaySeconds, F.AutoBlendOutStartSeconds);
			// Inside an arrival (ArriveAndBeginMarkQueue) the line waits for the arrival step, like the beat lines (NoteMarkArrived).
			if (S.bHoldBeatLog)
			{
				S.HeldBeatLog.Add(Line);
			}
			else
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs %s"), RecordStep * R.Dt, *Line);
			}
		}
		return true;
	}

	/**
	 * One Route play step -> one standing action. Hold = stand BudgetSeconds. Turn = UseMarkArrow to the plan's absolute yaw (the
	 * driver ignores the travel direction then), with the D16(5) hold before it measured against the LIVE yaw - the same rule
	 * BeginMarkAction applies to a GenAnim mark (ADR 69: "D16(5) preserved exactly"). Montage (doc 84) = a Hold of BudgetSeconds plus
	 * the clip (StartOverlay; deferred while the driver glides onto the mark). True if an action is now running.
	 */
	static bool BeginPlayStep(FTheatreGenAnimBakeRun& R, int32 RunIndex, FSimRun& S, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
		int32 MarkIndex, const TheatreRouteTiming::FPlayStep& Step, int32 OverlayIndex, int32 RecordStep, int32 PairIndex = INDEX_NONE)
	{
		// Doc 95 C4a: a PairedMontage step begins as a standing HOLD of the clip's length - the driver holds the character on its mark (and
		// finishes a glide onto it) exactly as for an idle, so the arrival rule and the queue run unchanged. The clip itself starts in the
		// post-tick start block (SimPairedStep) once the character stands on the mark; the driver is released then (the clip owns the root)
		// and the hold is ended at the clip's hand-back.
		const bool bPaired = Step.Kind == TheatreRouteTiming::EPlayStep::PairedMontage;
		if (Step.Kind == TheatreRouteTiming::EPlayStep::PinnedHold)
		{
			// Doc 95 C4b, the ATTACKER's PINNED HOLD: stand until the victim's RECORDED play step P (TheatreFight::PinFollowerStart - ready now =
			// this step, since the next entry, the clip, could start in this very post-tick). Late = the bake refuses with the numbers (doc 95
			// 2.4 "late"); on time = nothing to hold, the queue moves straight on to the clip; early = a hold the pinned block (SimStep) ends
			// on step P, so the clip's Montage_Play call lands on P exactly - never by counting a float timer down.
			const FString& PinMark = R.Marks[MarkIndex].Name;
			if (!R.PairPlays.IsValidIndex(PairIndex) || !S.PairRuns.IsValidIndex(PairIndex) || R.PairPlays[PairIndex].LeaderPlayStep == INDEX_NONE)
			{
				SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s beat %s: the pinned hold has no victim play step (pair %d of %d)."), *PinMark, *Step.BeatName, PairIndex, R.PairPlays.Num()));
				return false;
			}
			const FTheatreGenAnimBakeRun::FRoutePairPlay& Pin = R.PairPlays[PairIndex];
			S.PairRuns[PairIndex].ReadyStep = RecordStep;
			const TheatreFight::FPinnedStart Plan = TheatreFight::PinFollowerStart(Pin.LeaderPlayStep, RecordStep, R.Dt);
			if (S.bCaptureFrames)
			{
				const FString Line = FString::Printf(TEXT("mark %s beat %s (paired): PINNED HOLD - ready at step %d, %s's recorded clip start = step %d (%.6fs): %s"),
					*PinMark, *Step.BeatName, RecordStep, *Pin.LeaderName, Pin.LeaderPlayStep, Pin.LeaderClipStartSeconds,
					Plan.bLate ? *FString::Printf(TEXT("LATE by %d step(s) (%.3fs)"), Plan.LateSteps, Plan.LateSeconds)
					: Plan.HoldSteps == 0 ? TEXT("on time, the clip starts now") : *FString::Printf(TEXT("holds %d step(s) (%.3fs; planned wait %.3fs)"), Plan.HoldSteps, Plan.HoldSeconds, Pin.PlannedWaitSeconds));
				if (S.bHoldBeatLog)
				{
					S.HeldBeatLog.Add(Line);
				}
				else
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs %s"), RecordStep * R.Dt, *Line);
				}
			}
			if (Plan.bLate)
			{
				const FString Me = FPaths::GetCleanFilename(R.CharacterPath);
				SetPendingAbort(R, FString::Printf(TEXT("takedown %s/%s: %s got there %.2f s after %s's takedown started (ready t=%.3fs, %s's recorded clip start t=%.3fs). Give %s %.2f s more before it, or shorten %s's route. Nothing written."),
					*PinMark, *Step.BeatName, *Me, Plan.LateSeconds, *Pin.LeaderName, RecordStep * R.Dt, *Pin.LeaderName, Pin.LeaderClipStartSeconds,
					*Pin.LeaderName, Plan.LateSeconds, *Me));
				return false;
			}
			if (Plan.HoldSteps == 0)
			{
				return false; // nothing to hold: RunMarkQueueFrom begins the clip in this same post-tick (= step P)
			}
			FTheatreNavAction Hold;
			Hold.HoldSeconds = static_cast<float>(Plan.HoldSeconds + 1.0); // MY: never reached - the pinned block ends it on step P
			Driver->BeginStandingAction(Hold, FVector::ZeroVector);
			S.PinnedPair = PairIndex;
			S.ActiveActionMark = MarkIndex;
			return true;
		}
		if (Step.Kind == TheatreRouteTiming::EPlayStep::SeatMontage)
		{
			// sitOn S3: a standing HOLD that is never reached - the driver holds the character on its mark (and finishes a glide onto it)
			// exactly as for the fall; SimSitStep starts the bench clip once it stands there and ends this hold when the idle loop takes over.
			const FString& SitMark = R.Marks[MarkIndex].Name;
			if (MarkIndex != R.Sit.Plan.MarkIndex || Step.BeatIndex != R.Sit.Plan.BeatIndex || S.bSitPending || S.SitPlayStep != INDEX_NONE)
			{
				SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s beat %s: the sit step does not match the take's sit (mark %d beat %d, pending %d, started at step %d)."),
					*SitMark, *Step.BeatName, R.Sit.Plan.MarkIndex, R.Sit.Plan.BeatIndex, S.bSitPending ? 1 : 0, S.SitPlayStep));
				return false;
			}
			FTheatreNavAction Hold;
			Hold.HoldSeconds = static_cast<float>(R.HardCapSeconds + 60.0); // MY: never reached - SimSitStep ends it when the idle loop starts
			Driver->BeginStandingAction(Hold, FVector::ZeroVector);
			if (!Driver->IsPerformingStandingAction())
			{
				SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s beat %s: the sit's hold did not start a standing action - the sit would not play."), *SitMark, *Step.BeatName));
				return false;
			}
			S.bSitPending = true;
			S.SitDispatchStep = RecordStep;
			if (S.bCaptureFrames)
			{
				const FString Line = FString::Printf(TEXT("mark %s beat %s (sitOn): the bench clip %s starts once the character stands on the mark (from its turn, pos %.4f), then it stays seated to the end of the take"),
					*SitMark, *Step.BeatName, *Step.ClipPath, Step.ClipStartPos);
				if (S.bHoldBeatLog)
				{
					S.HeldBeatLog.Add(Line);
				}
				else
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs %s"), RecordStep * R.Dt, *Line);
				}
			}
			S.ActiveActionMark = MarkIndex;
			return true;
		}
		if (Step.Kind == TheatreRouteTiming::EPlayStep::Fall)
		{
			// Fall v1 (stays down): a standing HOLD that is never reached - the driver holds the character on its mark (and finishes a glide
			// onto it) exactly as for the victim's clip; SimFallStep starts the ragdoll once it stands there and ends this hold on that step.
			const FString& FallMark = R.Marks[MarkIndex].Name;
			if (MarkIndex != R.Fall.MarkIndex || Step.BeatIndex != R.Fall.BeatIndex || S.bFallPending || S.FallStep != INDEX_NONE)
			{
				SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s beat %s: the fall step does not match the take's fall (mark %d beat %d, pending %d, started at step %d)."),
					*FallMark, *Step.BeatName, R.Fall.MarkIndex, R.Fall.BeatIndex, S.bFallPending ? 1 : 0, S.FallStep));
				return false;
			}
			FTheatreNavAction Hold;
			Hold.HoldSeconds = static_cast<float>(R.HardCapSeconds + 60.0); // MY: never reached - SimFallStep ends it on the ragdoll step
			Driver->BeginStandingAction(Hold, FVector::ZeroVector);
			if (!Driver->IsPerformingStandingAction())
			{
				SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s beat %s: the fall's hold did not start a standing action - the fall would not play."), *FallMark, *Step.BeatName));
				return false;
			}
			S.bFallPending = true;
			S.FallDispatchStep = RecordStep;
			if (S.bCaptureFrames)
			{
				const FString Line = FString::Printf(TEXT("mark %s beat %s (fall): the ragdoll starts once the character stands on the mark (no clip), then it stays down to the end of the take"),
					*FallMark, *Step.BeatName);
				if (S.bHoldBeatLog)
				{
					S.HeldBeatLog.Add(Line);
				}
				else
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs %s"), RecordStep * R.Dt, *Line);
				}
			}
			S.ActiveActionMark = MarkIndex;
			return true;
		}
		const bool bTurn = Step.Kind == TheatreRouteTiming::EPlayStep::Turn;
		const float CurrentYawDeg = static_cast<float>(Actor->GetActorRotation().Yaw);
		FTheatreNavAction Action;
		float TurnSeconds = 0.0f;
		float LiveDeltaDeg = 0.0f;
		if (bTurn)
		{
			Action.Facing = ETheatreNavFacing::UseMarkArrow;
			Action.FacingYawDeg = static_cast<float>(Step.TargetYawDeg);
			Action.bTurnBeforeHold = false; // D16(5): the beat's slack first, then the turn
			// Mirrors the driver (BeginStandingAction, UseMarkArrow branch): from the live yaw, the short way, below 1 deg discarded.
			LiveDeltaDeg = FMath::FindDeltaAngleDegrees(CurrentYawDeg, Action.FacingYawDeg);
			TurnSeconds = FMath::Abs(LiveDeltaDeg) < 1.0f ? 0.0f : FMath::Abs(LiveDeltaDeg) / FMath::Max(1.0f, Driver->StandingTurnRateDegS);
			Action.HoldSeconds = static_cast<float>(TheatreRouteTiming::HoldBeforeTurnSeconds(Step.BudgetSeconds, TurnSeconds));
		}
		else
		{
			Action.HoldSeconds = static_cast<float>(Step.BudgetSeconds);
		}
		Driver->BeginStandingAction(Action, FVector::ZeroVector);

		const FString& MarkName = R.Marks[MarkIndex].Name;
		if (bTurn)
		{
			const float DriverTurnSeconds = Driver->GetStandingTurnDurationSeconds();
			if (FMath::Abs(DriverTurnSeconds - TurnSeconds) > 1e-4f)
			{
				const FString W = FString::Printf(TEXT("mark %s beat %s: the playback predicted a %.4fs turn, the driver reports %.4fs - the beat is off by the difference"),
					*MarkName, *Step.BeatName, TurnSeconds, DriverTurnSeconds);
				R.Warnings.AddUnique(W);
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
			}
			// The chunk rule (TheatreRouteTiming::GMaxTurnStepDeg) keeps the planned turn the short way round; only a live yaw that lags the
			// planned facing by a lot could still flip it.
			if (FMath::Abs(Step.TurnDeg) >= 1.0 && FMath::Abs(LiveDeltaDeg) >= 1.0f && (Step.TurnDeg > 0.0) != (LiveDeltaDeg > 0.0f))
			{
				const FString W = FString::Printf(TEXT("mark %s beat %s: planned a %+.1fdeg turn to %.1fdeg, but from the live facing %.1fdeg the driver turns %+.1fdeg - the character turns the other way"),
					*MarkName, *Step.BeatName, Step.TurnDeg, Step.TargetYawDeg, CurrentYawDeg, LiveDeltaDeg);
				R.Warnings.AddUnique(W);
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
			}
			if (TurnSeconds > Step.BudgetSeconds + 1e-3)
			{
				const FString W = FString::Printf(TEXT("mark %s beat %s: the turn from the live facing takes %.3fs, the plan allowed %.3fs - this mark's later beats and its leave are late by %.3fs"),
					*MarkName, *Step.BeatName, TurnSeconds, Step.BudgetSeconds, TurnSeconds - Step.BudgetSeconds);
				R.Warnings.AddUnique(W);
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
			}
		}
		if (S.bCaptureFrames)
		{
			// The record step this step begins on (the GOAL's first step begins inside the PathFollowing callback, one record step
			// before the post-tick that records it - the step passed in is that coming step, not Root.Num() - 1).
			// (A queue dispatched mid-glide holds these lines, time-less, and ArriveAndBeginMarkQueue / the pending-arrival block print them
			// at the arrival step - the step the beat actually begins on. Same text either way.)
			const FString Line = bTurn
				? FString::Printf(TEXT("mark %s beat %s (%s): hold %.3fs then turn %+.1fdeg from yaw %.3fdeg to %.3fdeg in %.3fs (planned %.3fs of %.3fs)%s"),
					*MarkName, *Step.BeatName, *Step.BeatKind, Action.HoldSeconds, LiveDeltaDeg, CurrentYawDeg, Step.TargetYawDeg, TurnSeconds,
					Step.PlannedTurnSeconds, Step.BudgetSeconds, Driver->IsPerformingStandingAction() ? TEXT("") : TEXT(" (nothing to do)"))
				: FString::Printf(TEXT("mark %s beat %s (%s): hold %.3fs at yaw %.3fdeg%s%s"),
					*MarkName, *Step.BeatName, *Step.BeatKind, Action.HoldSeconds, CurrentYawDeg,
					Step.Kind == TheatreRouteTiming::EPlayStep::Montage ? *FString::Printf(TEXT(" while clip %s plays (%.3fs)"), *Step.ClipPath, Step.ClipSeconds)
					: bPaired ? *FString::Printf(TEXT(" - the %s takedown clip %s (%s, %.3fs, root motion) starts once the character stands on the mark"),
						*Step.PairRole, *Step.ClipPath, *Step.PairClipId, Step.ClipSeconds)
					: TEXT(""),
					Driver->IsPerformingStandingAction() ? TEXT("") : TEXT(" (nothing to do)"));
			if (S.bHoldBeatLog)
			{
				S.HeldBeatLog.Add(Line);
			}
			else
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs %s"), RecordStep * R.Dt, *Line);
			}
		}
		if (Step.Kind == TheatreRouteTiming::EPlayStep::Montage && Driver->IsPerformingStandingAction())
		{
			if (Driver->IsSettlingOntoMark())
			{
				// The hold's timer starts only when the glide ends; so does the clip (SimStep's deferred-overlay block).
				S.DeferredOverlayMark = MarkIndex;
				S.DeferredOverlayBeat = Step.BeatIndex;
				S.DeferredOverlayIndex = OverlayIndex;
			}
			else if (!StartOverlay(R, S, Actor, MarkIndex, Step.BeatIndex, OverlayIndex, 0.0f, RecordStep))
			{
				return false;
			}
		}
		else if (Step.Kind == TheatreRouteTiming::EPlayStep::Montage)
		{
			// Cannot happen (BudgetSeconds >= the clip's play time > 0); a look-around that did not play must not pass silently.
			SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s beat %s: the montage step's hold of %.3fs did not start a standing action - the clip would not play."),
				*MarkName, *Step.BeatName, Step.BudgetSeconds));
			return false;
		}
		if (bPaired)
		{
			if (!Driver->IsPerformingStandingAction() || !R.PairPlays.IsValidIndex(PairIndex) || !S.PairRuns.IsValidIndex(PairIndex) || S.PendingPair != INDEX_NONE
				|| S.ActivePair != INDEX_NONE)
			{
				// Cannot happen (BudgetSeconds = the clip's play time > 0; one paired clip per take, the last beat): never pass silently.
				SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s beat %s: the takedown step could not be queued (hold running %d, pair %d of %d, pending %d, active %d) - the clip would not play."),
					*MarkName, *Step.BeatName, Driver->IsPerformingStandingAction() ? 1 : 0, PairIndex, R.PairPlays.Num(), S.PendingPair, S.ActivePair));
				return false;
			}
			S.PendingPair = PairIndex;
			S.PairRuns[PairIndex].DispatchStep = RecordStep;
		}
		if (Driver->IsPerformingStandingAction())
		{
			S.ActiveActionMark = MarkIndex;
			return true;
		}
		return false;
	}

	/**
	 * Plays mark MarkIndex's queue from entry First; an entry with nothing to do is passed over in the same call. True if an entry is
	 * now running (S.ActiveActionMark / S.ActiveQueueEntry name it); false = the queue is exhausted and the mark can be left now.
	 * SolverAction / TravelDirection are exactly what the call site passed to BeginMarkAction before the queue existed; a solver-action
	 * entry is played by that call, unchanged.
	 */
	/** Route bookkeeping: every beat of mark MarkIndex up to UpToBeat that has no begin step yet begins at RecordStep (a beat with no play
	 *  step - a 0 s elastic idle, an untilShotEnd idle - begins when the queue passes it). No-op on a GenAnim run (empty array). */
	static void NoteBeatsReached(FSimRun& S, int32 MarkIndex, int32 UpToBeat, int32 RecordStep)
	{
		if (!S.BeatBeginStep.IsValidIndex(MarkIndex))
		{
			return;
		}
		TArray<int32>& Begin = S.BeatBeginStep[MarkIndex];
		for (int32 B = 0; B < Begin.Num() && B <= UpToBeat; ++B)
		{
			if (Begin[B] == INDEX_NONE)
			{
				Begin[B] = RecordStep;
			}
		}
	}

	/** Doc 95 "As built (beats after a get-up)": the pair whose beats after the get-up are playing on mark MarkIndex now (S.AfterGetUpPair),
	 *  else INDEX_NONE - every run and mark without one. */
	static int32 AfterGetUpPairOn(const FTheatreGenAnimBakeRun& R, const FSimRun& S, int32 MarkIndex)
	{
		return S.AfterGetUpPair != INDEX_NONE && R.PairPlays.IsValidIndex(S.AfterGetUpPair) && S.PairRuns.IsValidIndex(S.AfterGetUpPair)
			&& R.PairPlays[S.AfterGetUpPair].MarkIndex == MarkIndex ? S.AfterGetUpPair : INDEX_NONE;
	}

	/** The queue mark MarkIndex plays: R.MarkQueues[MarkIndex], or - while the beats after a get-up play there - that pair's AfterQueue. */
	static const TArray<FMarkQueueEntry>& QueueOf(const FTheatreGenAnimBakeRun& R, const FSimRun& S, int32 MarkIndex)
	{
		const int32 After = AfterGetUpPairOn(R, S, MarkIndex);
		return After != INDEX_NONE ? S.PairRuns[After].AfterQueue : R.MarkQueues[MarkIndex];
	}

	/** The last beat of mark MarkIndex its OWN queue plays: every beat (MAX_int32), except before the beats after a get-up - they are
	 *  noted only when they play (from the stood-up pose), never when the takedown's ragdoll ends the mark's own queue. */
	static int32 MainQueueLastBeat(const FTheatreGenAnimBakeRun& R, int32 MarkIndex)
	{
		for (const FTheatreGenAnimBakeRun::FRoutePairPlay& P : R.PairPlays)
		{
			if (P.MarkIndex == MarkIndex && P.AfterGetUpFrom != INDEX_NONE)
			{
				return P.AfterGetUpFrom - 1;
			}
		}
		return MAX_int32;
	}

	static bool RunMarkQueueFrom(FTheatreGenAnimBakeRun& R, int32 RunIndex, FSimRun& S, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
		int32 MarkIndex, int32 First, const FTheatreNavAction* SolverAction, const FVector& TravelDirection, int32 RecordStep)
	{
		S.ActiveQueueEntry = INDEX_NONE;
		if (!R.MarkQueues.IsValidIndex(MarkIndex))
		{
			SetPendingAbort(R, FString::Printf(TEXT("internal: mark %d has no beat queue (%d queues for %d marks) - the take adapter did not fill it."),
				MarkIndex, R.MarkQueues.Num(), R.Marks.Num()));
			return false;
		}
		const bool bAfterGetUp = AfterGetUpPairOn(R, S, MarkIndex) != INDEX_NONE;
		if (First == 0 && !bAfterGetUp && S.MarkQueueYawDeg.IsValidIndex(MarkIndex)) // Route only (empty on a GenAnim run)
		{
			S.MarkQueueYawDeg[MarkIndex] = static_cast<float>(Actor->GetActorRotation().Yaw);
		}
		const TArray<FMarkQueueEntry>& Queue = QueueOf(R, S, MarkIndex);
		for (int32 E = First; E < Queue.Num(); ++E)
		{
			bool bRunning = false;
			if (Queue[E].bSolverAction)
			{
				if (!SolverAction || E != 0)
				{
					SetPendingAbort(R, FString::Printf(TEXT("internal: mark %s's beat queue has a solver-action entry at %d that its call site cannot play - a solver action must be a queue's only entry."),
						*R.Marks[MarkIndex].Name, E));
					return false;
				}
				bRunning = BeginMarkAction(R, RunIndex, S, Actor, Driver, MarkIndex, *SolverAction, TravelDirection);
			}
			else
			{
				NoteBeatsReached(S, MarkIndex, Queue[E].Step.BeatIndex, RecordStep);
				bRunning = BeginPlayStep(R, RunIndex, S, Actor, Driver, MarkIndex, Queue[E].Step, Queue[E].OverlayIndex, RecordStep, Queue[E].PairIndex);
			}
			if (bRunning)
			{
				S.ActiveQueueEntry = E;
				return true;
			}
		}
		// exhausted: the beats after the last step begin (and end) as the mark is left (doc 95: never the beats after a get-up, unless it is
		// their own queue that ran out)
		NoteBeatsReached(S, MarkIndex, bAfterGetUp ? MAX_int32 : MainQueueLastBeat(R, MarkIndex), RecordStep);
		return false;
	}

	/** On arrival at a mark (the three call sites that used to call BeginMarkAction): its queue from the first entry. Same contract.
	 *  RecordStep (the step the arrival is recorded on) feeds only the Route bookkeeping / log; a solver-action entry never reads it. */
	static bool BeginMarkQueue(FTheatreGenAnimBakeRun& R, int32 RunIndex, FSimRun& S, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
		int32 MarkIndex, const FTheatreNavAction& SolverAction, const FVector& TravelDirection, int32 RecordStep)
	{
		return RunMarkQueueFrom(R, RunIndex, S, Actor, Driver, MarkIndex, 0, &SolverAction, TravelDirection, RecordStep);
	}

	/** When the running entry has completed: the next one, begun in this same post-tick. False = nothing left (leave the mark). A
	 *  one-entry queue (every GenAnim mark) returns false on the integer compare, with no driver call and no state change. */
	static bool ContinueMarkQueue(FTheatreGenAnimBakeRun& R, int32 RunIndex, FSimRun& S, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver, int32 RecordStep)
	{
		const int32 MarkIndex = S.ActiveActionMark;
		if (S.ActiveQueueEntry == INDEX_NONE || !R.MarkQueues.IsValidIndex(MarkIndex) || S.ActiveQueueEntry + 1 >= QueueOf(R, S, MarkIndex).Num())
		{
			return false;
		}
		return RunMarkQueueFrom(R, RunIndex, S, Actor, Driver, MarkIndex, S.ActiveQueueEntry + 1, nullptr, FVector::ZeroVector, RecordStep);
	}

	/** Where mark I is measured from (rest rule, rest distance): the feet at the hand-back for a mantle / climb mark that arrived at its
	 *  landing (FSimRun::MarkArrivedAtLanding, lead ruling 2026-10-13), else the AUTHORED mark - the very same location as before the
	 *  ruling (a GenAnim run and every Route run without such a landing never set the array). */
	static const FVector& MarkArrivalLocation(const FTheatreGenAnimBakeRun& R, const FSimRun& S, int32 I)
	{
		return S.MarkArrivedAtLanding.IsValidIndex(I) && S.MarkArrivedAtLanding[I].IsSet() ? *S.MarkArrivedAtLanding[I] : R.Marks[I].Location;
	}

	/** The arrival rule (FSimRun::MarkArriveStep): mark MarkIndex arrived at ArriveStep. The beats its queue noted at FromStep (the dispatch)
	 *  are re-stamped to it - they begin when the character stands on the mark - and the held beat lines print at it. Route only. */
	static void NoteMarkArrived(const FTheatreGenAnimBakeRun& R, FSimRun& S, int32 MarkIndex, int32 FromStep, int32 ArriveStep)
	{
		if (!S.MarkArriveStep.IsValidIndex(MarkIndex))
		{
			return;
		}
		S.MarkArriveStep[MarkIndex] = ArriveStep;
		for (FSimRun::FOverlayPlay& Play : S.Overlays) // doc 84: a clip started with the mark's first beat is stamped like the beat
		{
			if (Play.Mark == MarkIndex && Play.StartStep == FromStep)
			{
				Play.StartStep = ArriveStep;
			}
		}
		if (S.BeatBeginStep.IsValidIndex(MarkIndex))
		{
			for (int32& Begin : S.BeatBeginStep[MarkIndex])
			{
				if (Begin == FromStep)
				{
					Begin = ArriveStep;
				}
			}
		}
		for (const FString& Line : S.HeldBeatLog)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs %s"), ArriveStep * R.Dt, *Line);
		}
		S.HeldBeatLog.Reset();
	}

	/** Route-baker/10: the cap SimStep's APPROACH SHAPING sets toward what it shapes next (the same choice: a take-off before the next
	 *  STOP, else the GOAL, else that STOP), taken at the RUN-OFF's decel - the input of the run-off's end rule (TheatreRouteJump::
	 *  RunOffStep). TNumericLimits<double>::Max() = nothing ahead to shape. Read-only: the shaping block still owns the cursor. */
	static double RunOffApproachRampCmS(const FTheatreGenAnimBakeRun& R, const FSimRun& S, const FVector& Location, double GroundCmS)
	{
		const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
		const TArray<FVector>& Planned = Plan.DrivenPoints;
		const int32 LastIndex = Plan.DrivenActions.Num() - 1;
		const double A = S.RunOffDecelCmS2;
		if (S.bPathFinished || LastIndex < 0 || Planned.Num() == 0 || !(A > 0.0))
		{
			return TNumericLimits<double>::Max();
		}
		int32 NextAction = S.NextActionIndex;
		while (NextAction < LastIndex && Plan.DrivenActions[NextAction].IsNoOp())
		{
			++NextAction;
		}
		const double AheadCm = GroundCmS * R.Dt; // sampled one tick ahead, as the shaping's take-off cap and stop ramp are
		const int32 TakeOffAhead = R.Traversals.IsValidIndex(S.NextTraversal) ? R.Traversals[S.NextTraversal].Piece.TakeOffDrivenIndex : INDEX_NONE;
		if (TakeOffAhead != INDEX_NONE && NextAction > TakeOffAhead && Planned.IsValidIndex(TakeOffAhead))
		{
			const double EntryCmS = R.Traversals[S.NextTraversal].Item.Resolved.EntrySpeedCmS;
			const double ToTakeOffCm = FVector::Dist2D(Location, Planned[TakeOffAhead]);
			return FMath::Sqrt(EntryCmS * EntryCmS + 2.0 * A * FMath::Max(0.0, ToTakeOffCm - AheadCm));
		}
		if (NextAction >= LastIndex)
		{
			return FMath::Sqrt(2.0 * A * FVector::Dist2D(Location, Planned.Last())); // the goal ramp: not sampled ahead (the shaping's)
		}
		if (!Planned.IsValidIndex(NextAction))
		{
			return TNumericLimits<double>::Max();
		}
		return FMath::Sqrt(2.0 * A * FMath::Max(0.0, FVector::Dist2D(Location, Planned[NextAction]) - AheadCm));
	}

	/** Route-baker/10: an arrival at a STOP / GOAL ends a run-off still going (it was braking down that stop's ramp in the run-up gait):
	 *  the beats run in the leg's own gait and speed, as they would after any walk. Nothing on a run without a run-off (every GenAnim run). */
	static void EndRunOffAtArrival(const FTheatreGenAnimBakeRun& R, FSimRun& S, UTheatreNavDriverComponent* Driver, int32 MarkIndex, int32 RecordStep)
	{
		if (S.RunOffTraversal == INDEX_NONE || !S.TraversalRuns.IsValidIndex(S.RunOffTraversal))
		{
			return;
		}
		if (S.bRunOffDormant)
		{
			// Route-baker/11: a dormant run-off already ended at a cruise (its record says so) and the leg's own speed / gait drive - cleared.
			S.RunOffTraversal = INDEX_NONE;
			S.bRunOffDormant = false;
			return;
		}
		FSimRun::FTraversalRun& RO = S.TraversalRuns[S.RunOffTraversal];
		RO.RunOffEndStep = RecordStep;
		RO.RunOffEndWalkedCm = S.RunOffWalkedCm;
		RO.RunOffEndSpeedCmS = Driver ? Driver->GetGroundSpeedCmS() : 0.0;
		RO.RunOffEndHow = FString::Printf(TEXT("at the arrival on %s"), R.Marks.IsValidIndex(MarkIndex) ? *R.Marks[MarkIndex].Name : TEXT("?"));
		S.RunOffTraversal = INDEX_NONE;
		S.bRunOffOnRamp = false;
		if (Driver)
		{
			if (S.RunOffLegSpeedCmS > 0.0)
			{
				Driver->MaxSpeedCmS = static_cast<float>(S.RunOffLegSpeedCmS);
			}
			Driver->SetForcedGaitIndex(S.RunOffLegGaitIndex); // (-1 = unforced: what the leg had before the run-off forced its gait)
		}
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs RUN-OFF END: %s, %.1fcm after the touchdown at %.1f cm/s - its beats in the leg's own gait"),
				RecordStep * R.Dt, *RO.RunOffEndHow, S.RunOffWalkedCm, RO.RunOffEndSpeedCmS);
		}
	}

	/**
	 * Doc 95 "As built (no wait at contact)": the run-time half of "slack goes BEFORE departure". The ATTACKER is about to leave its
	 * departure stop (FRoutePairPlay::DepartureStopIndex) on RecordStep: when the final plan from here (PlannedReadyAfterLeaveSeconds) would
	 * make it ready earlier than its target by more than the last leg's trim can absorb, it stands the difference HERE, before the walk
	 * (TheatreFight::DepartureHoldSteps) - never at the contact mark. Checked once per run. True = a hold is now running (S.ActiveActionMark =
	 * MarkIndex; the completion block leaves the mark when it ends). Returns false at once on every run without an attacker pair (GenAnim,
	 * every unpaired Route take, a victim).
	 */
	static bool BeginPairDepartureHold(FTheatreGenAnimBakeRun& R, FSimRun& S, UTheatreNavDriverComponent* Driver, int32 MarkIndex, int32 RecordStep)
	{
		for (int32 Index = 0; Index < R.PairPlays.Num(); ++Index)
		{
			const FTheatreGenAnimBakeRun::FRoutePairPlay& P = R.PairPlays[Index];
			if (P.Role != TEXT("attacker") || P.DepartureStopIndex != MarkIndex || !S.PairRuns.IsValidIndex(Index) || S.PairRuns[Index].bDepartureChecked)
			{
				continue;
			}
			FSimRun::FPairRun& PR = S.PairRuns[Index];
			PR.bDepartureChecked = true;
			PR.LeaveStep = RecordStep;
			const int32 Hold = TheatreFight::DepartureHoldSteps(RecordStep, P.PlannedReadyAfterLeaveSeconds, P.TargetReadyStep, P.TrimCapacitySeconds, R.Dt);
			const int32 PredictedReady = RecordStep + FMath::RoundToInt(FMath::Max(0.0, P.PlannedReadyAfterLeaveSeconds) / R.Dt);
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR DEPARTURE %s: leaving on step %d (planned t=%.3fs, %+.2f frames) - from here the plan is ready on step %d vs the target step %d (%d before %s's play step %d); the last leg's trim takes up to %d step(s) -> %s"),
					RecordStep * R.Dt, *R.Marks[MarkIndex].Name, RecordStep, P.PlannedLeaveSeconds, (RecordStep * R.Dt - P.PlannedLeaveSeconds) * R.Fps,
					PredictedReady, P.TargetReadyStep, TheatreFight::GArrivalTargetMarginSteps, *P.LeaderName, P.LeaderPlayStep,
					FMath::FloorToInt32(P.TrimCapacitySeconds / R.Dt + 1e-9),
					Hold > 0 ? *FString::Printf(TEXT("stands %d more step(s) (%.3fs) here, before the walk"), Hold, Hold * R.Dt) : TEXT("no hold"));
			}
			if (Hold <= 0 || !Driver)
			{
				return false;
			}
			FTheatreNavAction Action;
			Action.HoldSeconds = static_cast<float>(Hold * R.Dt);
			Driver->BeginStandingAction(Action, FVector::ZeroVector);
			if (!Driver->IsPerformingStandingAction())
			{
				return false;
			}
			PR.DepartureHoldSteps = Hold;
			S.ActiveActionMark = MarkIndex;
			return true;
		}
		return false;
	}

	/**
	 * Doc 95 "As built (no wait at contact)": THE ARRIVAL CONTROL on an ATTACKER's walked last leg (Leg = the leg being walked, Next = the
	 * driven point it walks toward). Re-solved every step from the path distance and the steps LEFT to the target arrival step
	 * (TheatreFight::PlanArrivalTrim), it trims the leg's cruise - down to the floor (GArrivalTrimFloorFrac of the walk cruise) - so the
	 * attacker stands on its contact mark when the victim's clip starts, not early. Never faster than the plan (late stays late), never on a
	 * run / sprint leg, never while a run-off or a standing action owns the speed. Returns at once on every run without an attacker pair.
	 */
	static void ApplyPairArrivalTrim(FTheatreGenAnimBakeRun& R, FSimRun& S, UTheatreNavDriverComponent* Driver, const ATheatreCharacterProxy* Actor,
		const TheatreGenAnimSolver::FSolveResult& Plan, int32 Next, int32 Leg, int32 Step)
	{
		for (int32 Index = 0; Index < R.PairPlays.Num(); ++Index)
		{
			const FTheatreGenAnimBakeRun::FRoutePairPlay& P = R.PairPlays[Index];
			if (P.Role != TEXT("attacker") || P.MarkIndex != Leg || P.TargetArriveStep == INDEX_NONE || !S.PairRuns.IsValidIndex(Index))
			{
				continue;
			}
			if (!Driver || !Actor || !Plan.DrivenLegGaitIndex.IsValidIndex(Next) || !Plan.DrivenLegSpeedCmS.IsValidIndex(Next) || Plan.DrivenLegGaitIndex[Next] != 0
				|| Driver->IsPerformingStandingAction() || (S.RunOffTraversal != INDEX_NONE && !S.bRunOffDormant) || !(P.TrimFloorCmS > 0.0))
			{
				return;
			}
			const TArray<FVector>& Planned = Plan.DrivenPoints;
			// The path distance left: to the next driven point, then along the rest of the polyline to the contact mark (the last point).
			double RemainingCm = Planned.IsValidIndex(Next) ? FVector::Dist2D(Actor->GetActorLocation(), Planned[Next]) : 0.0;
			for (int32 K = FMath::Max(0, Next); K + 1 < Planned.Num(); ++K)
			{
				RemainingCm += FVector::Dist2D(Planned[K], Planned[K + 1]);
			}
			TheatreFight::FArrivalTrimInput In;
			In.RemainingCm = RemainingCm;
			In.SecondsLeft = (P.TargetArriveStep - Step) * R.Dt;
			In.CurrentSpeedCmS = Driver->GetGroundSpeedCmS();
			In.LegCruiseCmS = Plan.DrivenLegSpeedCmS[Next];
			In.FloorCmS = P.TrimFloorCmS;
			In.StopDecelCmS2 = FMath::Max(1.0, static_cast<double>(Driver->GetGaitStopDecelCmS2()));
			In.Dt = R.Dt;
			const TheatreFight::FArrivalTrim Trim = TheatreFight::PlanArrivalTrim(In);
			FSimRun::FPairRun& PR = S.PairRuns[Index];
			// Still cruising (the stop ramp does not bind yet): only there can the cruise still change the arrival.
			const bool bCruising = RemainingCm > In.LegCruiseCmS * In.LegCruiseCmS / (2.0 * In.StopDecelCmS2);
			if (Trim.bCannotMakeIt && bCruising && PR.TrimCannotStep == INDEX_NONE)
			{
				PR.TrimCannotStep = Step;
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR TRIM %s/%s: %.1f cm left with %.3fs to the target arrival step %d - cannot make it even at the leg's %.0f cm/s (the pinned hold refuses it if it is still late at the victim's play step)"),
						Step * R.Dt, *R.Marks[P.MarkIndex].Name, *P.BeatName, RemainingCm, In.SecondsLeft, P.TargetArriveStep, In.LegCruiseCmS);
				}
			}
			if (Trim.CruiseCmS < In.LegCruiseCmS - 1e-3)
			{
				Driver->MaxSpeedCmS = static_cast<float>(Trim.CruiseCmS);
				if (PR.TrimFirstStep == INDEX_NONE)
				{
					PR.TrimFirstStep = Step;
					PR.TrimLegCruiseCmS = In.LegCruiseCmS;
					if (S.bCaptureFrames)
					{
						UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR TRIM %s/%s: arrival control on the last leg - %.1f cm left, target arrival step %d (t=%.3fs) -> cruise %.1f cm/s (leg %.0f, floor %.0f = %.0f%% of the walk)"),
							Step * R.Dt, *R.Marks[P.MarkIndex].Name, *P.BeatName, RemainingCm, P.TargetArriveStep, P.TargetArriveStep * R.Dt, Trim.CruiseCmS,
							In.LegCruiseCmS, P.TrimFloorCmS, TheatreFight::GArrivalTrimFloorFrac * 100.0);
					}
				}
				++PR.TrimSteps;
				PR.TrimMinCmS = FMath::Min(PR.TrimMinCmS, Trim.CruiseCmS);
				if (Trim.bAtFloor)
				{
					++PR.TrimFloorSteps;
				}
			}
			return;
		}
	}

	/**
	 * On arrival at a STOP (the arrival radius / stall test) or the GOAL (the follower finished): its beat queue, plus the arrival rule's
	 * bookkeeping on a Route run. GenAnim: exactly BeginMarkQueue (its record keeps MeasureMarks' rest rule, unchanged).
	 *
	 * Route: if the driver is still gliding onto the mark (TickSettleToStop owns its ticks; the standing action's timer only starts when
	 * the glide ends), the arrival - and the first beat's begin - is deferred to the step the glide ends on (SimStep's pending-arrival
	 * block). Otherwise the character is standing where the queue found it: it arrives on RecordStep, or on RecordStep - 1 when
	 * bDriverActsThisStep (the GOAL's queue begins inside PathFollowing's callback, BEFORE the driver ticks this step, so the driver
	 * performs it from this very tick - the same relation as a post-tick dispatch one step earlier).
	 */
	static bool ArriveAndBeginMarkQueue(FTheatreGenAnimBakeRun& R, int32 RunIndex, FSimRun& S, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
		int32 MarkIndex, const FTheatreNavAction& SolverAction, const FVector& TravelDirection, int32 RecordStep, bool bDriverActsThisStep)
	{
		if (R.Kind != ETakeKind::Route)
		{
			return BeginMarkQueue(R, RunIndex, S, Actor, Driver, MarkIndex, SolverAction, TravelDirection, RecordStep);
		}
		EndRunOffAtArrival(R, S, Driver, MarkIndex, RecordStep); // route-baker/10 (returns at once without a run-off)
		if (S.PendingArrivalMark != INDEX_NONE)
		{
			// Cannot happen while a standing action blocks the approach; resolve the old one here rather than lose it.
			NoteMarkArrived(R, S, S.PendingArrivalMark, S.PendingArrivalFireStep, RecordStep);
			S.PendingArrivalMark = INDEX_NONE;
		}
		const bool bGliding = Driver->IsSettlingOntoMark();
		const double GlideFromCm = FVector::Dist2D(Actor->GetActorLocation(), Driver->GetApproachStopPoint());
		const double GlideFromCmS = Driver->GetGroundSpeedCmS();
		S.bHoldBeatLog = S.bCaptureFrames; // printed by NoteMarkArrived at the arrival step, whichever it turns out to be
		S.HeldBeatLog.Reset();
		const bool bRunning = BeginMarkQueue(R, RunIndex, S, Actor, Driver, MarkIndex, SolverAction, TravelDirection, RecordStep);
		S.bHoldBeatLog = false;
		if (bRunning && bGliding && Driver->IsSettlingOntoMark())
		{
			S.PendingArrivalMark = MarkIndex;
			S.PendingArrivalFireStep = RecordStep;
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: beats dispatched %.2fcm out at %.2fcm/s - gliding onto the mark; they begin when it stands on it"),
					RecordStep * R.Dt, *R.Marks[MarkIndex].Name, GlideFromCm, GlideFromCmS);
			}
			return true;
		}
		NoteMarkArrived(R, S, MarkIndex, RecordStep, bDriverActsThisStep ? FMath::Max(0, RecordStep - 1) : RecordStep);
		return bRunning;
	}

	/** Route bakes, run 0: the leave line the beat-playback test reads (yaw on leaving vs the yaw the beats began at and the plan). */
	static void LogRouteMarkLeft(const FTheatreGenAnimBakeRun& R, const FSimRun& S, int32 MarkIndex, int32 RecordStep, const ATheatreCharacterProxy* Actor)
	{
		if (R.Kind != ETakeKind::Route || !S.bCaptureFrames || !Actor || !R.RoutePlan.Marks.IsValidIndex(MarkIndex))
		{
			return;
		}
		const TheatreRouteTiming::FMarkPlan& Plan = R.RoutePlan.Marks[MarkIndex];
		const float Yaw = static_cast<float>(Actor->GetActorRotation().Yaw);
		const TOptional<double> PlannedArrival = R.RouteArrivalYawDeg.IsValidIndex(MarkIndex) ? R.RouteArrivalYawDeg[MarkIndex] : TOptional<double>();
		const FString Arrival = PlannedArrival.IsSet() ? FString::Printf(TEXT("%.3fdeg"), *PlannedArrival) : FString(TEXT("unknown"));
		const FString Departure = Plan.DepartureYawDeg.IsSet()
			? FString::Printf(TEXT("%.3fdeg (left %+.3fdeg from it)"), *Plan.DepartureYawDeg, FMath::FindDeltaAngleDegrees(static_cast<float>(*Plan.DepartureYawDeg), Yaw))
			: FString(TEXT("unknown"));
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: LEFT at yaw %.3fdeg | yaw when its beats began %.3fdeg | planned arrival heading %s | planned departure %s"),
			RecordStep * R.Dt, *Plan.Name, Yaw, S.MarkQueueYawDeg.IsValidIndex(MarkIndex) ? S.MarkQueueYawDeg[MarkIndex] : 0.0f, *Arrival, *Departure);
	}
}

void UTheatreGenAnimBaker::OnPathFinished(FAIRequestID /*RequestID*/, const FPathFollowingResult& Result, int32 RunIndex)
{
	// B2 S6: the session's phase, not a mirror. The old mirror flipped to AwaitSpawn in OnTrackDone, BEFORE the proxy
	// teardown, while the session's phase flips after DestroyProxy - they are equivalent here only because ReleaseSimProxy
	// unbinds this delegate before every DestroyActor, so nothing can call this between the two flips (CR2).
	// CR2 N1: the RunIndex payload is checked against the session's run, not assumed.
	const UTheatreShotSimSession* Session = Run.IsValid() ? Run->Session.Get() : nullptr;
	if (!Session || !Session->IsSimulating() || RunIndex != Session->GetActiveRunIndex())
	{
		return;
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	if (S.bPathFinished)
	{
		return;
	}
	// Slice X5: while a traversal clip owns the root the follower's move is aborted ON PURPOSE (the hand-off / the blended-in velocity
	// clear / the hand-back's stop): that is not the end of the route. Never set on a run without a traversal.
	if (S.bIgnorePathFinished || S.ActiveTraversal != INDEX_NONE)
	{
		return;
	}
	// Runs inside this world tick (PathFollowing ticks before the driver): the record step it belongs to is the one
	// the coming post-tick will record.
	const int32 FinishedStep = SimTrack(R, RunIndex).WorldTicks - (R.PreRollSteps - 1);
	if (!Result.IsSuccess())
	{
		S.bPathFinished = true;
		S.PathFinishedStep = FinishedStep;
		SetPendingAbort(R, FString::Printf(TEXT("path following finished without success (%s) at t=%.3fs - the character did not reach the GOAL."),
			*Result.ToString(), S.PathFinishedStep * R.Dt));
		return;
	}
	// 2026-10-13: the follower walked the whole route (including the traversal's piece, straight through the obstacle) without the
	// clip ever taking the root - end the bake now, in plain words, instead of simulating to the hard cap and failing "internal".
	if (R.Kind == ETakeKind::Route && R.Traversals.IsValidIndex(S.NextTraversal))
	{
		const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[S.NextTraversal];
		const FVector TakeOff = S.Solve.Solved.DrivenPoints.IsValidIndex(P.Piece.TakeOffDrivenIndex) ? S.Solve.Solved.DrivenPoints[P.Piece.TakeOffDrivenIndex] : FVector::ZeroVector;
		S.bPathFinished = true;
		S.PathFinishedStep = FinishedStep;
		SetPendingAbort(R, FString::Printf(TEXT("mark %s: the walk reached the end of the route at t=%.3fs without the %s clip taking over at its take-off %s (planned t=%.3fs)%s - the character never left the ground for it. Nothing written."),
			*R.Marks[P.Item.Event.MarkIndex].Name, FinishedStep * R.Dt, P.Item.Resolved.bJump ? TheatreRouteJump::JumpClassName(P.Item.Resolved.Jump) : TheatreRouteCrossing::TraversalClassName(P.Item.Resolved.Geometry.Class),
			*TakeOff.ToCompactString(), P.Piece.TakeOffTimeSec,
			S.ClosestToTakeOffCm < TNumericLimits<double>::Max() ? *FString::Printf(TEXT("; the feet came within %.1fcm of it"), S.ClosestToTakeOffCm) : TEXT("")));
		return;
	}
	// THE GOAL ACTION RUNS AFTER THE FOLLOWER IS DONE, NOT ON PROXIMITY - the group drive's own rule, in the same
	// callback, so the driver begins it within this same tick.
	CompleteGoal(RunIndex, FinishedStep, /*bDriverActsThisStep=*/true, FString::Printf(TEXT("path following finished (%s)"), *Result.ToString()));
}

void UTheatreGenAnimBaker::CompleteGoal(int32 RunIndex, int32 Step, bool bDriverActsThisStep, const FString& How)
{
	// The body OnPathFinished always had (moved here verbatim for slice X5, which also reaches the GOAL when a mantle / climb hands back
	// ON it - nothing is left to walk).
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	S.bPathFinished = true;
	S.PathFinishedStep = Step;
	const int32 GoalMark = R.Marks.Num() - 1;
	S.MarkFireStep[GoalMark] = S.PathFinishedStep;

	ATheatreCharacterProxy* Actor = SimTrack(R, RunIndex).Proxy.Get(); // B2 S5: the proxy is the session's track's
	UTheatreNavDriverComponent* Driver = Actor ? Actor->GetNavDriver() : nullptr;
	if (R.Kind == ETakeKind::Route)
	{
		EndRunOffAtArrival(R, S, Driver, GoalMark, S.PathFinishedStep); // route-baker/10: a GOAL with no beats settles in the leg's gait too
	}
	const TArray<FVector>& Planned = S.Solve.Solved.DrivenPoints;
	const FTheatreNavAction& GoalAction = S.Solve.Solved.DrivenActions.Last();
	bool bGoalActionRunning = false;
	// Fall v1: a GOAL whose only beat is a fall adds no hold and no turn, so the solver's GOAL action is a no-op - its queue (the Fall step)
	// is begun anyway. Only a take with a fall (always on the GOAL): every other GOAL keeps exactly this test.
	// sitOn S3: the same for a GOAL that sits (its queue is [Turn?, SeatMontage] whatever the solver's GOAL action says).
	if (Driver && (!GoalAction.IsNoOp() || (R.Kind == ETakeKind::Route && (R.Fall.MarkIndex == GoalMark || R.Sit.Plan.MarkIndex == GoalMark))))
	{
		const FVector Approach = Planned.Num() >= 2 ? (Planned.Last() - Planned[Planned.Num() - 2]).GetSafeNormal2D() : FVector::ZeroVector;
		// doc 82: the GOAL's queue. From PathFollowing's callback the driver ticks after it in the same world tick (bDriverActsThisStep).
		bGoalActionRunning = ArriveAndBeginMarkQueue(R, RunIndex, S, Actor, Driver, GoalMark, GoalAction, Approach, S.PathFinishedStep, bDriverActsThisStep);
	}
	if (!bGoalActionRunning)
	{
		S.bGoalDone = true;
	}
	if (S.bCaptureFrames)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs %s%s"), S.PathFinishedStep * R.Dt, *How,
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

	// ---- Doc 95 C4a: paired (takedown) clips -----------------------------------------------------------------------------------------

	/** "BP_NotifyState_MMI_MotionWarping_C 'MotionWarping' [0.100 - 0.900]" - one notify of the census (R3). */
	static FString DescribePairNotify(const FAnimNotifyEvent& Ev)
	{
		const UObject* Obj = Ev.Notify ? static_cast<const UObject*>(Ev.Notify.Get()) : static_cast<const UObject*>(Ev.NotifyStateClass.Get());
		const FString Class = Obj ? Obj->GetClass()->GetName() : FString(TEXT("(named only)"));
		return Ev.NotifyStateClass
			? FString::Printf(TEXT("%s '%s' [%.4f - %.4f]"), *Class, *Ev.NotifyName.ToString(), Ev.GetTriggerTime(), Ev.GetEndTriggerTime())
			: FString::Printf(TEXT("%s '%s' @ %.4f"), *Class, *Ev.NotifyName.ToString(), Ev.GetTriggerTime());
	}

	/** Doc 95 R3: every notify the paired clip carries (montage track, then each segment's sequence in ITS own time), logged at the clip
	 *  start - the Blueprint notifies (interaction warping, ragdoll trigger) expect a pose-search interaction the solo sim never runs. */
	static void LogPairNotifyCensus(const UAnimMontage& M)
	{
		TArray<FString> Lines;
		for (const FAnimNotifyEvent& Ev : M.Notifies)
		{
			Lines.Add(FString::Printf(TEXT("montage: %s"), *DescribePairNotify(Ev)));
		}
		for (const FSlotAnimationTrack& Slot : M.SlotAnimTracks)
		{
			for (const FAnimSegment& Seg : Slot.AnimTrack.AnimSegments)
			{
				if (const UAnimSequenceBase* Seq = Seg.GetAnimReference())
				{
					for (const FAnimNotifyEvent& Ev : Seq->Notifies)
					{
						Lines.Add(FString::Printf(TEXT("segment %s (sequence time; segment starts at montage %.4f): %s"), *Seq->GetName(), Seg.StartPos, *DescribePairNotify(Ev)));
					}
				}
			}
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("      PAIR NOTIFY census of %s: %d notify(ies)%s%s"), *M.GetName(), Lines.Num(), Lines.Num() > 0 ? TEXT(": ") : TEXT(""),
			*FString::Join(Lines, TEXT(" | ")));
	}

	/** Doc 95 R3: the MONTAGE-track notifies whose begin / end lies in (Prev, Cur] (first step: [0, Cur]) - one log line each. */
	static int32 LogPairNotifiesCrossed(const FTheatreGenAnimBakeRun& R, const UAnimMontage& M, float Prev, float Cur, int32 Step)
	{
		int32 N = 0;
		auto Crossed = [Prev, Cur](float T) { return (Prev <= 0.0f ? T >= Prev : T > Prev) && T <= Cur; };
		for (const FAnimNotifyEvent& Ev : M.Notifies)
		{
			if (Crossed(Ev.GetTriggerTime()))
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR NOTIFY %s %s (clip pos %.4f -> %.4f)"), Step * R.Dt, Ev.NotifyStateClass ? TEXT("BEGIN") : TEXT("FIRE"),
					*DescribePairNotify(Ev), Prev, Cur);
				++N;
			}
			if (Ev.NotifyStateClass && Crossed(Ev.GetEndTriggerTime()))
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR NOTIFY END %s (clip pos %.4f -> %.4f)"), Step * R.Dt, *DescribePairNotify(Ev), Prev, Cur);
				++N;
			}
		}
		return N;
	}

	/** Doc 95 "As built (get-up)": a get-up is OWED (TheatreFightPairs::GetUpHoldsSettle) - the run must not settle yet. False on every run
	 *  without a getsUp takedown, so their settle is untouched. */
	static bool PairGetUpOwed(const FTheatreGenAnimBakeRun& R, const FSimRun& S)
	{
		if (S.RagdollPair == INDEX_NONE || !R.PairPlays.IsValidIndex(S.RagdollPair) || !S.PairRuns.IsValidIndex(S.RagdollPair))
		{
			return false;
		}
		const FSimRun::FPairRun& PR = S.PairRuns[S.RagdollPair];
		const FTheatreGenAnimBakeRun::FRoutePairPlay& P = R.PairPlays[S.RagdollPair];
		// Doc 95 "As built (beats after a get-up)": the beats after it are owed too (a turn stands still: the settle alone would end the run).
		return TheatreFightPairs::GetUpHoldsSettle(P.bGetsUp, PR.RagdollStep != INDEX_NONE, PR.bGetUpDone, PR.bGetUpRefused)
			|| TheatreFightPairs::AfterGetUpHoldsSettle(P.AfterGetUpFrom != INDEX_NONE, PR.bGetUpDone, PR.bGetUpRefused, PR.bAfterDone);
	}

	/**
	 * Doc 95 "As built (get-up)" (lead 2026-10-26: "go ahead, stays down as default."), every post-tick of a run whose victim gets up - the
	 * SP2 spike's get-up (TheatreRagdollSpike.cpp DoGetUpExit / TickGetUpConsumer, PASSED 2026-10-12) wired into the Route bake:
	 *   EXIT   on the step the proxy reports AT REST, or reaches its 6 s settle cap (TheatreRouteMontage::ShouldExitRagdollToGetUp, the
	 *          spike's production rule), in THIS post-actor tick - after the step's TG_PostPhysics blend + flip, which ExitRagdollToGetUp
	 *          requires: pose snapshot + pose history -> GASP's CHT_GetUpMontages -> Montage_Play at its start time -> StopRagdoll -> seam
	 *          GetUp. ONE attempt: a refusal is a take warning and the ragdoll runs on to the end of the take (the stays-down ending).
	 *   PLAYS  SimSample applies the montage's extracted root motion before the root is recorded (the spike's `live` consumer); here the
	 *          GetUp seam gets that step's velocity + a live ground trace.
	 *   END    the montage instance is gone (completed or fully blended out) -> EndGetUp (seam cleared, the driver tick back as it was - off,
	 *          released at the takedown's clip start): the victim holds standing where it got up (doc 78 Q6) to the end of the range.
	 * False only when the proxy's parts went away. Returns at once on every other run.
	 */
	static bool SimPairGetUpStep(FTheatreGenAnimBakeRun& R, FSimRun& S, const FProxyTickParts& Parts, int32 Step)
	{
		namespace TRM = TheatreRouteMontage;
		const int32 Index = S.RagdollPair;
		if (Index == INDEX_NONE || !R.PairPlays.IsValidIndex(Index) || !R.PairPlays[Index].bGetsUp || !S.PairRuns.IsValidIndex(Index))
		{
			return true;
		}
		const FTheatreGenAnimBakeRun::FRoutePairPlay& P = R.PairPlays[Index];
		FSimRun::FPairRun& PR = S.PairRuns[Index];
		ATheatreCharacterProxy* Actor = Parts.Actor;
		UTheatreNavDriverComponent* Driver = Parts.Driver;
		UAnimInstance* Anim = Parts.Skel ? Parts.Skel->GetAnimInstance() : nullptr;
		if (!Actor || !Driver || !Anim)
		{
			return false;
		}
		const FString& MarkName = R.Marks[P.MarkIndex].Name;

		// ---- EXIT (once).
		if (!PR.bGetUpExited)
		{
			if (PR.RagdollStep == INDEX_NONE || Step <= PR.RagdollStep || !Actor->IsRagdolling() || !TRM::ShouldExitRagdollToGetUp(Actor->GetRagdollStats()))
			{
				return true;
			}
			const FTheatreRagdollStats Stats = Actor->GetRagdollStats();
			PR.bGetUpExited = true;
			PR.GetUpExitStep = Step;
			PR.GetUpRestRagdollStep = Stats.RestStep;
			PR.bGetUpAtCap = Stats.RestStep == INDEX_NONE;
			if (!Actor->ExitRagdollToGetUp(PR.GetUp))
			{
				PR.bGetUpRefused = true;
				const FString W = FString::Printf(TEXT("mark %s: the victim's get-up was refused (%s) - it stays down: the ragdoll runs on to the end of the take"),
					*MarkName, *PR.GetUp.Refusal);
				R.Warnings.AddUnique(W);
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("    t=%.3fs PAIR GETUP REFUSED %s/%s at ragdoll step %d (%s): %s - the ragdoll runs on to the end of the take"),
						Step * R.Dt, *MarkName, *P.BeatName, Stats.Steps, PR.bGetUpAtCap ? TEXT("the 6 s settle cap") : TEXT("at rest"), *PR.GetUp.Refusal);
				}
				return true;
			}
			PR.GetUpMontage = TStrongObjectPtr<UAnimMontage>(PR.GetUp.Montage);
			S.GetUpPair = Index;
			// The spike's ROOT-MOTION MODE rule: a mode that extracts no montage root motion would stand the victim up on the spot.
			int32 PrevMode = -1;
			const bool bModeForced = TRM::EnsureMontageRootMotionExtracted(*Anim, PrevMode);
			if (PR.bGetUpAtCap)
			{
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the victim's ragdoll did not come to rest within the 6 s settle cap - it gets up from where it lay"), *MarkName));
			}
			if (S.bCaptureFrames)
			{
				const UAnimMontage* GM = PR.GetUpMontage.Get();
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR GETUP EXIT %s/%s: %s at ragdoll step %d (%d steps = %.3fs after the ragdoll started) -> %s @ %.4f s (length %.4f, root motion %d, rolling %d, COM planar %.2f cm/s)%s | rest rule doc71, follow yaw gasp (doc 78 Q1: the bytecode read awaits the lead) | %s"),
					Step * R.Dt, *MarkName, *P.BeatName, PR.bGetUpAtCap ? TEXT("the 6 s settle CAP (did not settle)") : TEXT("AT REST"), Stats.Steps,
					Step - PR.RagdollStep, (Step - PR.RagdollStep) * R.Dt, *GetNameSafe(GM), PR.GetUp.StartTime, GM ? GM->GetPlayLength() : -1.0f,
					GM && GM->HasRootMotion() ? 1 : 0, PR.GetUp.bRollingGetup ? 1 : 0, PR.GetUp.ComPlanarSpeedCmS,
					bModeForced ? *FString::Printf(TEXT(" | ABP RootMotionMode was %d -> RootMotionFromMontagesOnly"), PrevMode) : TEXT(""), *PR.GetUp.ContextText);
			}
			return true;
		}

		// ---- PLAYS / END (the steps after the exit).
		if (S.GetUpPair != Index || PR.bGetUpDone)
		{
			return true;
		}
		UAnimMontage* GM = PR.GetUpMontage.Get();
		const FAnimMontageInstance* Inst = GM ? Anim->GetInstanceForMontage(GM) : nullptr; // incl. blending out
		if (Inst && Inst->IsStopped() && PR.GetUpBlendOutStep == INDEX_NONE)
		{
			PR.GetUpBlendOutStep = Step;
		}
		if (Actor->IsGettingUp())
		{
			FTheatrePawnAnimOverride Written;
			FHitResult Hit;
			TRM::WriteRootOwnerSeam(*Actor, ETheatrePawnModeOverride::GetUp, GM && GM->HasRootMotion(), PR.GetUpStepWorldT / R.Dt, Actor->GetAnimGroundLocation(),
				R.GroundIgnored, Written, Hit);
		}
		if (!Inst)
		{
			Actor->EndGetUp(TEXT("Route bake: the get-up montage finished"));
			PR.bGetUpDone = true;
			PR.GetUpEndStep = Step;
			S.GetUpPair = INDEX_NONE;
			PR.GetUpEndFeet = Driver->GetFeetLocation();
			PR.GetUpEndYawDeg = Actor->GetActorRotation().Yaw;
			if (S.bCaptureFrames)
			{
				FHitResult Hit;
				const bool bGround = TRM::TraceGroundUnder(*Actor, *Driver, PR.GetUpEndFeet, R.GroundIgnored, Hit);
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR GETUP END %s/%s: %s finished %d steps (%.3fs) after the exit (blend-out from step %d) | root motion applied %.2f cm / %.2f deg | feet %s yaw %.3fdeg, %s | %s"),
					Step * R.Dt, *MarkName, *P.BeatName, *GetNameSafe(GM), Step - PR.GetUpExitStep, (Step - PR.GetUpExitStep) * R.Dt, PR.GetUpBlendOutStep,
					PR.GetUpAppliedCm, PR.GetUpAppliedYawDeg, *PR.GetUpEndFeet.ToString(), PR.GetUpEndYawDeg,
					bGround ? *FString::Printf(TEXT("stage ground %+.2fcm under the feet"), PR.GetUpEndFeet.Z - Hit.ImpactPoint.Z) : TEXT("NO stage ground under the feet"),
					P.AfterGetUpFrom != INDEX_NONE ? TEXT("the beats after it begin here (doc 95)") : TEXT("holds standing here to the end of the take"));
			}
		}
		return true;
	}

	/**
	 * Doc 95 "As built (get-up)": the record-time PAIR GETUP line (what the take's bake log keeps: the chosen montage, its start time, the
	 * rest step, the exit / end times) and a get-up DETERMINISM line against the previous get-up simulation of this take in this editor
	 * session (the spike's GETUP DETERMINISM: same montage, same start time, same exit step after the ragdoll started) - a mismatch is a take
	 * warning. The pelvis gate above already compares where the body ends.
	 */
	static void LogPairGetUpSummary(FTheatreGenAnimBakeRun& R, const FSimRun::FPairRun& PR, const FString& MarkName, const FString& BeatName, int32 LastStep)
	{
		const FString Montage = GetNameSafe(PR.GetUpMontage.Get());
		FString What;
		if (PR.RagdollStep == INDEX_NONE)
		{
			What = TEXT("NEVER RAGDOLLED (the clip ended before its trigger) - no get-up");
		}
		else if (!PR.bGetUpExited)
		{
			What = FString::Printf(TEXT("NOT REACHED - the ragdoll had not come to rest when the take ended at t=%.3fs (%.3fs after it started)"),
				LastStep * R.Dt, (LastStep - PR.RagdollStep) * R.Dt);
		}
		else if (PR.bGetUpRefused)
		{
			What = FString::Printf(TEXT("REFUSED at t=%.3fs (%s) - stays down: %s"), PR.GetUpExitStep * R.Dt, PR.bGetUpAtCap ? TEXT("6 s cap") : TEXT("at rest"), *PR.GetUp.Refusal);
		}
		else
		{
			What = FString::Printf(TEXT("%s @ %.4f s (rolling %d) | %s at ragdoll step %d, exit t=%.3fs (%.3fs after the ragdoll started) | %s | applied %.2f cm / %.2f deg"),
				*Montage, PR.GetUp.StartTime, PR.GetUp.bRollingGetup ? 1 : 0,
				PR.bGetUpAtCap ? TEXT("6 s CAP (did not settle)") : TEXT("rest"), PR.bGetUpAtCap ? PR.GetUp.ExitRagdollStep : PR.GetUpRestRagdollStep,
				PR.GetUpExitStep * R.Dt, (PR.GetUpExitStep - PR.RagdollStep) * R.Dt,
				PR.bGetUpDone ? *FString::Printf(TEXT("stood up t=%.3fs (%.3fs), then holds to t=%.3fs at %s yaw %.1f"), PR.GetUpEndStep * R.Dt,
					(PR.GetUpEndStep - PR.GetUpExitStep) * R.Dt, LastStep * R.Dt, *PR.GetUpEndFeet.ToString(), PR.GetUpEndYawDeg)
					: *FString::Printf(TEXT("STILL GETTING UP when the take ended at t=%.3fs (cut off)"), LastStep * R.Dt),
				PR.GetUpAppliedCm, PR.GetUpAppliedYawDeg);
		}
		FString Gate = TEXT("no get-up to compare");
		if (PR.bGetUpExited && !PR.bGetUpRefused)
		{
			struct FGetUpKey
			{
				FString Montage;
				float StartTime = 0.0f;
				int32 ExitAfterRagdollSteps = 0;
			};
			static TMap<FString, FGetUpKey> GPairLastGetUp;
			const FGetUpKey Now{ Montage, PR.GetUp.StartTime, PR.GetUpExitStep - PR.RagdollStep };
			if (const FGetUpKey* Prev = GPairLastGetUp.Find(R.TakePath))
			{
				const bool bSame = Prev->Montage == Now.Montage && FMath::Abs(Prev->StartTime - Now.StartTime) <= 1e-4f && Prev->ExitAfterRagdollSteps == Now.ExitAfterRagdollSteps;
				Gate = FString::Printf(TEXT("vs the previous get-up simulation: %s @ %.4f s exit +%d steps -> %s"), *Prev->Montage, Prev->StartTime, Prev->ExitAfterRagdollSteps,
					bSame ? TEXT("SAME") : TEXT("DIFFERENT"));
				if (!bSame)
				{
					R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the victim's get-up differed from the previous simulation of this take (%s @ %.3f s, exit +%d steps vs %s @ %.3f s, +%d steps)"),
						*MarkName, *Now.Montage, Now.StartTime, Now.ExitAfterRagdollSteps, *Prev->Montage, Prev->StartTime, Prev->ExitAfterRagdollSteps));
				}
			}
			else
			{
				Gate = TEXT("first get-up simulation of this take in this editor session - Record again to compare");
			}
			GPairLastGetUp.Add(R.TakePath, Now);
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR GETUP %s/%s: %s | GETUP DETERMINISM %s"), *MarkName, *BeatName, *What, *Gate);
	}

	/**
	 * Doc 95 "As built (beats after a get-up)", every post-tick after SimPairedStep: on the step the victim's get-up ENDED (SimPairGetUpStep,
	 * same post-tick), the beats after its takedown begin - from where it stood up, in this same post-tick, like the next beat of a queue:
	 *   - the driver takes the root back where the get-up montage left it (HandRootToDriver; it was released at the takedown's clip start);
	 *   - a turn that faces the tied attacker is aimed at that attacker's END spot (TheatreFightPairs::AttackerEndPose from THIS run's
	 *     recorded clip start + the clip pair - never the attacker's take), the shortest way from the stood-up facing;
	 *   - TheatreRouteTiming::BuildAfterGetUpSteps plans them from the stood-up yaw (a relative turn turns from there) and they run as the
	 *     mark's queue (QueueOf: FPairRun::AfterQueue), each begin noted on the beat; the completion block ends it and the victim holds.
	 * Returns at once on every other run (no pair, no get-up, nothing after it). False only to abort (an internal mismatch), with the reason.
	 */
	static bool SimPairAfterGetUpStep(FTheatreGenAnimBakeRun& R, int32 RunIndex, FSimRun& S, const FProxyTickParts& Parts, int32 Step, FString& OutAbortReason)
	{
		const int32 Index = S.RagdollPair;
		if (Index == INDEX_NONE || !R.PairPlays.IsValidIndex(Index) || R.PairPlays[Index].AfterGetUpFrom == INDEX_NONE || !S.PairRuns.IsValidIndex(Index))
		{
			return true;
		}
		const FTheatreGenAnimBakeRun::FRoutePairPlay& P = R.PairPlays[Index];
		FSimRun::FPairRun& PR = S.PairRuns[Index];
		if (!PR.bGetUpDone || PR.bAfterStarted)
		{
			return true;
		}
		ATheatreCharacterProxy* Actor = Parts.Actor;
		UTheatreNavDriverComponent* Driver = Parts.Driver;
		if (!Actor || !Driver)
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		const FString& MarkName = R.Marks[P.MarkIndex].Name;
		PR.bAfterStarted = true;
		PR.AfterStartStep = Step;
		TheatreRouteMontage::HandRootToDriver(*Driver, /*bStopMovement=*/true);
		PR.AfterStartFeet = Driver->GetFeetLocation();
		PR.AfterStartYawDeg = Actor->GetActorRotation().Yaw;

		// The plan of the beats after the get-up, each "face the attacker" turn aimed first.
		TheatreRouteTiming::FMarkInput Mark = P.AfterGetUpMark;
		TOptional<double> FaceYawDeg;
		if (P.AfterFaceAttackerBeats.Num() > 0)
		{
			TheatreFight::FContactPose VictimClipStart;
			VictimClipStart.FeetCm = PR.StartFeet;
			VictimClipStart.YawDeg = PR.StartYawDeg;
			float EndPos = 0.0f;
			FString Why;
			if (PR.PlayStep == INDEX_NONE || !TheatreFightPairs::AttackerEndPose(P.Facts, VictimClipStart, PR.AfterAttackerEnd, EndPos, Why))
			{
				OutAbortReason = FString::Printf(TEXT("mark %s: the turn after the get-up cannot be aimed at %s's end spot: %s. Nothing written."), *MarkName,
					*P.AfterFaceAttackerName, PR.PlayStep == INDEX_NONE ? TEXT("the takedown clip never started") : *Why);
				return false;
			}
			PR.bAfterFacesAttacker = true;
			FaceYawDeg = TheatreFight::YawToward(PR.AfterStartFeet, PR.AfterAttackerEnd.FeetCm);
			if (!FaceYawDeg.IsSet())
			{
				// Standing on the spot itself (within 1 cm): there is no direction to face - it keeps its facing, said.
				FaceYawDeg = PR.AfterStartYawDeg;
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the victim stood up on %s's end spot, so its turn to face it has no direction - it keeps its facing"),
					*MarkName, *P.AfterFaceAttackerName));
			}
			for (const int32 K : P.AfterFaceAttackerBeats)
			{
				Mark.Beats[K].FaceYawDeg = *FaceYawDeg;
			}
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR AFTER AIM %s: %s's end spot (%.3f, %.3f) yaw %.3fdeg - %s's clip start derived from this takedown's (%s yaw %.3fdeg) + the clip's root motion to pos %.4f (its hand-back); the attacker's take is never read"),
					Step * R.Dt, *MarkName, *P.AfterFaceAttackerName, PR.AfterAttackerEnd.FeetCm.X, PR.AfterAttackerEnd.FeetCm.Y, PR.AfterAttackerEnd.YawDeg,
					*P.AfterFaceAttackerName, *PR.StartFeet.ToString(), PR.StartYawDeg, EndPos);
			}
		}
		TArray<TheatreRouteTiming::FPlayStep> Steps;
		FString Refusal;
		if (!TheatreRouteTiming::BuildAfterGetUpSteps(Mark, P.AfterGetUpFrom, PR.AfterStartYawDeg, P.AfterGetUpOptions, Steps, Refusal))
		{
			OutAbortReason = FString::Printf(TEXT("internal: the beats after the get-up passed the start check but not the stood-up plan: %s. Nothing written."), *Refusal);
			return false;
		}
		PR.AfterQueue.Reset();
		int32 Overlay = 0;
		for (const TheatreRouteTiming::FPlayStep& PlayStep : Steps)
		{
			FMarkQueueEntry Entry;
			Entry.Step = PlayStep;
			if (PlayStep.Kind == TheatreRouteTiming::EPlayStep::Montage)
			{
				const int32 OverlayIndex = P.AfterOverlayIndices.IsValidIndex(Overlay) ? P.AfterOverlayIndices[Overlay] : INDEX_NONE;
				++Overlay;
				if (!R.OverlayFacts.IsValidIndex(OverlayIndex) || R.OverlayFacts[OverlayIndex].ObjectPath != PlayStep.ClipPath)
				{
					OutAbortReason = FString::Printf(TEXT("internal: mark %s beat %s: the clip after the get-up (%s) is not the one loaded at the start. Nothing written."),
						*MarkName, *PlayStep.BeatName, *PlayStep.ClipPath);
					return false;
				}
				Entry.OverlayIndex = OverlayIndex;
			}
			PR.AfterQueue.Add(MoveTemp(Entry));
		}
		if (S.bCaptureFrames)
		{
			TArray<FString> Beats;
			for (int32 K = P.AfterGetUpFrom; K < P.AfterGetUpMark.Beats.Num(); ++K)
			{
				Beats.Add(FString::Printf(TEXT("%s (%s)"), *P.AfterGetUpMark.Beats[K].Name, *P.AfterGetUpMark.Beats[K].Kind));
			}
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR AFTER GETUP %s: %s from where it stood up - feet %s yaw %.3fdeg (the driver takes the root back here)"),
				Step * R.Dt, *MarkName, *FString::Join(Beats, TEXT(", ")), *PR.AfterStartFeet.ToString(), PR.AfterStartYawDeg);
			for (const int32 K : P.AfterFaceAttackerBeats)
			{
				// The yaw it lands on = the beat's last turn step's target; it turns the planned degrees from the facing the beats before left.
				double TurnDeg = 0.0;
				const TheatreRouteTiming::FPlayStep* Last = nullptr;
				for (const TheatreRouteTiming::FPlayStep& PlayStep : Steps)
				{
					if (PlayStep.BeatIndex == K && PlayStep.Kind == TheatreRouteTiming::EPlayStep::Turn)
					{
						TurnDeg += PlayStep.TurnDeg;
						Last = &PlayStep;
					}
				}
				const double ToYaw = Last ? Last->TargetYawDeg : (FaceYawDeg.IsSet() ? *FaceYawDeg : PR.AfterStartYawDeg);
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR AFTER TURN %s/%s: faces %s's end spot (%.1f, %.1f) from yaw %.1f -> %.1f (%+.1f deg)"),
					Step * R.Dt, *MarkName, *P.AfterGetUpMark.Beats[K].Name, *P.AfterFaceAttackerName, PR.AfterAttackerEnd.FeetCm.X, PR.AfterAttackerEnd.FeetCm.Y,
					FMath::UnwindDegrees(ToYaw - TurnDeg), ToYaw, TurnDeg);
			}
		}
		// The mark is played again, from its after-get-up queue (QueueOf). Its first beat begins on this step.
		S.AfterGetUpPair = Index;
		S.ActiveActionMark = P.MarkIndex;
		if (!RunMarkQueueFrom(R, RunIndex, S, Actor, Driver, P.MarkIndex, 0, nullptr, FVector::ZeroVector, Step))
		{
			// Nothing to stand (0 s beats only) - or an abort RunMarkQueueFrom set: the mark is left again on this step.
			PR.bAfterDone = true;
			PR.AfterEndStep = Step;
			S.AfterGetUpPair = INDEX_NONE;
			S.ActiveActionMark = INDEX_NONE;
			S.ActiveQueueEntry = INDEX_NONE;
			S.MarkLeaveStep[P.MarkIndex] = Step;
		}
		return true;
	}

	/**
	 * Doc 95 C4a, every post-tick of a Route run that plays a paired clip (after the approach shaping and the traversal step, so every
	 * queue dispatched in this post-tick - START at t = 0, the next beat after a completed one, an arrival - and one dispatched by the
	 * GOAL's PathFollowing callback inside this tick starts HERE, on this step):
	 *   START     a dispatched clip (S.PendingPair) starts once the driver is not gliding onto the mark: the driver is released (the clip
	 *             owns the root), Montage_Play is CALLED on this step (= the recorded clip_start_seconds, TheatreFight::PinFollowerStart's
	 *             convention) from position 0, through the root-motion consumer (Kinematic, unwarped). Root motion applies from the next step.
	 *   RUNNING   slot weight, the notifies crossed (R3), and the HAND-BACK once the montage stops being active (its own blend-out began or
	 *             it ended): the kinematic source is dropped, the driver takes the root back where the clip left it, the hold that kept the
	 *             queue entry ends - the completion block then leaves the mark on the next step.
	 *   SEAM      the Traversing pawn seam while the clip owns the root (the probe's / traversal's write), cleared at the hand-back.
	 * INTERIM (C4a, before C5): the victim plays its clip to its own end with no ragdoll - the pose blends back to the standing idle where
	 * the clip left the root (doc 95 R1). C5 replaces that end with the ragdoll at the trigger.
	 */
	static bool SimPairedStep(FTheatreGenAnimBakeRun& R, FSimRun& S, const FProxyTickParts& Parts, int32 Step, FString& OutAbortReason)
	{
		namespace TRM = TheatreRouteMontage;
		if (R.PairPlays.Num() == 0)
		{
			return true; // every run without a paired clip: nothing here, ever
		}
		ATheatreCharacterProxy* Actor = Parts.Actor;
		UTheatreNavDriverComponent* Driver = Parts.Driver;
		UAnimInstance* Anim = Parts.Skel ? Parts.Skel->GetAnimInstance() : nullptr;
		if (!Actor || !Driver || !Anim)
		{
			OutAbortReason = TEXT("paired clip: the proxy's anim instance went away mid-bake.");
			return false;
		}
		// Doc 95 "As built (no wait at contact)": the ATTACKER's clip starts ON the victim's play step even while the driver still glides the
		// last cm onto the mark - its clip time 0 must be that step; the start correction (<= 10 cm / 10 deg) takes the rest. The victim keeps
		// the glide deferral.
		const bool bAttackerOnItsStep = S.PendingPair != INDEX_NONE && R.PairPlays.IsValidIndex(S.PendingPair)
			&& R.PairPlays[S.PendingPair].Role == TEXT("attacker") && Step == R.PairPlays[S.PendingPair].LeaderPlayStep;
		if (S.PendingPair != INDEX_NONE && (!Driver->IsSettlingOntoMark() || bAttackerOnItsStep))
		{
			const int32 Index = S.PendingPair;
			const FTheatreGenAnimBakeRun::FRoutePairPlay& P = R.PairPlays[Index];
			FSimRun::FPairRun& PR = S.PairRuns[Index];
			if (Driver->IsSettlingOntoMark())
			{
				PR.bStartedMidGlide = true;
				PR.MidGlideCm = FVector::Dist2D(Actor->GetActorLocation(), Driver->GetApproachStopPoint());
			}
			PR.StartFeet = Driver->GetFeetLocation();
			PR.StartYawDeg = Actor->GetActorRotation().Yaw;
			if (P.Role == TEXT("attacker"))
			{
				// Doc 95 C4b: the attacker's clip starts on the victim's recorded play step - never another (a glide that ran past it is late).
				if (Step != P.LeaderPlayStep)
				{
					OutAbortReason = FString::Printf(TEXT("takedown %s/%s: the attacker's clip could start only at step %d (t=%.3fs), %s's recorded clip start is step %d (t=%.3fs) - %d step(s) late (still gliding onto the mark?). Give %s more time before the takedown, or shorten the route. Nothing written."),
						*R.Marks[P.MarkIndex].Name, *P.BeatName, Step, Step * R.Dt, *P.LeaderName, P.LeaderPlayStep, P.LeaderPlayStep * R.Dt, Step - P.LeaderPlayStep, *P.LeaderName);
					return false;
				}
				// The start correction (doc 95 3.3; MY numbers, TheatreFight): what is left between where the attacker stands and the target
				// the victim's RECORDING derives, blended into the root over the first 0.2 s - refused beyond 10 cm / 10 deg or past the first hit.
				TheatreFight::FContactPose Actual;
				Actual.FeetCm = PR.StartFeet;
				Actual.YawDeg = PR.StartYawDeg;
				PR.Correction = TheatreFight::PlanStartCorrection(Actual, P.Target, P.Facts.ContactRealSeconds);
				if (PR.Correction.bRefused)
				{
					OutAbortReason = FString::Printf(TEXT("takedown %s/%s: %s Nothing written."), *R.Marks[P.MarkIndex].Name, *P.BeatName, *PR.Correction.Why);
					return false;
				}
				PR.bHasCorrection = true;
				PR.CorrectionAppliedCm = FVector::ZeroVector;
				PR.CorrectionAppliedYawDeg = 0.0;
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR START CORRECTION %s/%s: %.2f cm (%s) / %+.2f deg to the recording's target %s yaw %.3fdeg, over %.3fs (first hit %.3fs after the start)"),
						Step * R.Dt, *R.Marks[P.MarkIndex].Name, *P.BeatName, PR.Correction.DistanceCm, *PR.Correction.DeltaCm.ToString(), PR.Correction.DeltaYawDeg,
						*P.Target.FeetCm.ToString(), P.Target.YawDeg, PR.Correction.Seconds, P.Facts.ContactRealSeconds);
				}
			}
			TRM::ReleaseDriver(*Driver); // approach stop + speed limit cleared, tick off: the clip owns the root from here
			FMontageBlendSettings Blend;
			TRM::FStopperHookReport Hook;
			if (!S.Consumer.PlayMontage(*Anim, P.Montage, Step, /*StartPos=*/0.0f, TOptional<double>(), Blend, Hook, /*bWarpThisClip=*/false))
			{
				OutAbortReason = FString::Printf(TEXT("mark %s beat %s: the character's anim instance refused the takedown clip %s (Montage_PlayWithBlendSettings - wrong skeleton / no %s slot?)."),
					*R.Marks[P.MarkIndex].Name, *P.BeatName, *P.Clip.ObjectPath, *TheatreBeatClips::SlotName().ToString());
				return false;
			}
			S.Consumer.SetOwnsRoot(true);
			PR.PlayStep = Step;
			S.ActivePair = Index;
			S.PendingPair = INDEX_NONE;
			if (P.bRagdoll)
			{
				// Doc 95 C5: no auto blend-out on a clip that ends in the ragdoll (the ragdoll spike's 2026-10-12 rule, PlayReactionMontage: a
				// clip blending out before its notify jerks at the hand-off). Per instance; the asset is untouched.
				if (FAnimMontageInstance* Inst = Anim->GetActiveInstanceForMontage(P.Montage.Montage.Get()))
				{
					Inst->bEnableAutoBlendOut = false;
				}
			}
			if (Hook.Result == TRM::FStopperHookReport::EResult::Refused)
			{
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the takedown clip's stopper guard could not be installed (%s)"), *R.Marks[P.MarkIndex].Name, *Hook.Why));
			}
			if (S.bCaptureFrames)
			{
				// Doc 95 (walking victim settles): a victim settles onto its route's END (TheatreFightPairs::VictimPlannedStandPoint) - the mark,
				// unless the mark is off the walkable floor; both distances, so a snapped mark is never mistaken for a settle that failed.
				const FVector StandPoint = TheatreFightPairs::VictimPlannedStandPoint(R.Marks[P.MarkIndex].Location, S.Solve.Solved.DrivenPoints, P.MarkIndex == R.Marks.Num() - 1);
				const double FromMarkCm = FVector::Dist2D(PR.StartFeet, R.Marks[P.MarkIndex].Location);
				const double FromStandCm = FVector::Dist2D(PR.StartFeet, StandPoint);
				const FString StandText = P.Role == TEXT("victim") && FVector::Dist2D(StandPoint, R.Marks[P.MarkIndex].Location) > 0.01
					? FString::Printf(TEXT(" (%.2fcm from its stand point, the route's end %.2fcm from the mark: the mark is off the walkable floor)"), FromStandCm,
						FVector::Dist2D(StandPoint, R.Marks[P.MarkIndex].Location))
					: FString();
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIRED CLIP START %s/%s (%s, %s): Montage_Play called on record step %d = clip_start_seconds %.6f | %s from pos 0, blend-in %.3fs, rate %.3f, plays %.3fs | feet %s yaw %.3fdeg, %.2fcm from the mark%s | dispatched t=%.3fs (%d step(s) of glide before the start)%s"),
					Step * R.Dt, *R.Marks[P.MarkIndex].Name, *P.BeatName, *P.Role, *P.Facts.Entry.Id, Step, TheatreFight::StepToSeconds(Step, R.Dt), *P.Clip.ObjectPath,
					Blend.Blend.BlendTime, P.Montage.Rate, P.Clip.PlaySeconds, *PR.StartFeet.ToString(), PR.StartYawDeg,
					FromMarkCm, *StandText, PR.DispatchStep * R.Dt, Step - PR.DispatchStep,
					PR.bStartedMidGlide ? *FString::Printf(TEXT(" | started on its step while still gliding %.2f cm out (the start correction takes it)"), PR.MidGlideCm) : TEXT(""));
				LogPairNotifyCensus(*P.Montage.Montage.Get());
			}
		}
		else if (S.ActivePair != INDEX_NONE)
		{
			const int32 Index = S.ActivePair;
			const FTheatreGenAnimBakeRun::FRoutePairPlay& P = R.PairPlays[Index];
			FSimRun::FPairRun& PR = S.PairRuns[Index];
			const UAnimMontage* M = P.Montage.Montage.Get();
			PR.MaxSlotWeight = FMath::Max(PR.MaxSlotWeight, Anim->GetSlotMontageGlobalWeight(TheatreBeatClips::SlotName()));
			if (S.bCaptureFrames && S.bAppliedThisStep && S.Applied.AppliedSrc == M)
			{
				PR.NotifyEvents += LogPairNotifiesCrossed(R, *M, S.Applied.AppliedPrev, S.Applied.AppliedCur, Step);
			}
			// ---- Doc 95 C5 (lead Q1 "Build ragdoll"): the victim goes limp on the first step its montage position is at / after the trigger
			// (TheatreRouteMontage::ReachedRagdollTrigger, the spike's rule) and stays down to the end of the take - no hand-back, no get-up.
			// The clip's root motion stops there (the physics owns the body; the actor stays where the clip left it), the driver stays OFF, and
			// the hold that kept the queue entry ends so the mark is left (the take's goal) while the ragdoll keeps being recorded.
			const FAnimMontageInstance* RagInst = P.bRagdoll ? Anim->GetInstanceForMontage(M) : nullptr;
			if (RagInst && TheatreRouteMontage::ReachedRagdollTrigger(RagInst->GetPosition(), P.Ragdoll.NotifyTimeSec))
			{
				const float Pos = RagInst->GetPosition();
				// Doc 95 "As built (get-up)": a victim that gets up ragdolls under the SP2 spike's get-up defaults - the follow's yaw = GASP's
				// Get_RagdollTargetOrientation (the get-up chooser's pose channels are component-relative, so the yaw decides the get-up) and
				// the doc 71 rest rule. MY call: the spike's getup=1 defaults are the configuration that PASSED (2026-10-12); doc 78 Q1 (the
				// lead accepting the bytecode read of that yaw rule) is still recorded open. Latched by StartRagdoll, restored right after, so
				// the next ragdoll on this proxy is untouched. A stays-down victim never calls it (Off / Doc71, the C5 behaviour, byte for byte).
				const ETheatreRagdollYawRule PrevYawRule = Actor->GetRagdollYawRule();
				const ETheatreRagdollRestRule PrevRestRule = Actor->GetRagdollRestRule();
				if (P.bGetsUp)
				{
					Actor->SetRagdollRules(ETheatreRagdollYawRule::Gasp, ETheatreRagdollRestRule::Doc71);
				}
				const bool bRagdollStarted = TheatreRouteMontage::StartRagdollAtTrigger(*Actor, P.Ragdoll, M) && Actor->IsRagdolling();
				if (P.bGetsUp)
				{
					Actor->SetRagdollRules(PrevYawRule, PrevRestRule);
				}
				if (!bRagdollStarted)
				{
					OutAbortReason = FString::Printf(TEXT("mark %s beat %s: the victim's ragdoll refused to start at clip position %.4f (trigger %.4f, %s) - see the proxy's log. Nothing written."),
						*R.Marks[P.MarkIndex].Name, *P.BeatName, Pos, P.Ragdoll.NotifyTimeSec, *P.RagdollFrom);
					return false;
				}
				PR.RagdollStep = Step;
				PR.RagdollPos = Pos;
				S.Consumer.DropKinematicSource();
				S.Consumer.SetOwnsRoot(false);
				S.ActivePair = INDEX_NONE;
				S.RagdollPair = Index;
				Driver->BeginStandingAction(FTheatreNavAction(), FVector::ZeroVector); // ends the hold (the driver stays released)
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR RAGDOLL %s/%s: clip pos %.4f >= trigger %.4f (%s) -> StartRagdoll accepted, %d steps (%.3fs) after the clip start; %s"),
						Step * R.Dt, *R.Marks[P.MarkIndex].Name, *P.BeatName, Pos, P.Ragdoll.NotifyTimeSec, *P.RagdollFrom, Step - PR.PlayStep, (Step - PR.PlayStep) * R.Dt,
						P.bGetsUp ? TEXT("gets up at rest (pairAfter getsUp; follow yaw gasp, rest doc71)") : TEXT("held to the end of the take"));
				}
			}
			else if (RagInst)
			{
				Actor->CaptureRagdollPrevPose(); // the anim's velocity, handed to the bodies at StartRagdoll (the probe's / spike's momentum hand-off)
			}
			if (S.ActivePair == INDEX_NONE)
			{
				// (the ragdoll just started: nothing to hand back)
			}
			else if (!Anim->Montage_IsActive(M))
			{
				const FAnimMontageInstance* Inst = Anim->GetInstanceForMontage(M);
				PR.HandBackPos = (S.bAppliedThisStep && S.Applied.AppliedSrc == M) ? S.Applied.AppliedCur : (Inst ? Inst->GetPosition() : -1.0f);
				S.Consumer.DropKinematicSource();
				S.Consumer.SetOwnsRoot(false);
				S.ActivePair = INDEX_NONE;
				TRM::HandRootToDriver(*Driver, /*bStopMovement=*/true);
				Driver->BeginStandingAction(FTheatreNavAction(), FVector::ZeroVector); // a no-op action: ends the hold that kept the queue entry
				Actor->ClearAnimStateOverride();
				S.bSeamSet = false;
				PR.HandBackStep = Step;
				PR.HandBackFeet = Driver->GetFeetLocation();
				PR.HandBackYawDeg = Actor->GetActorRotation().Yaw;
				if (S.bCaptureFrames)
				{
					FHitResult Hit;
					const bool bGround = TRM::TraceGroundUnder(*Actor, *Driver, PR.HandBackFeet, R.GroundIgnored, Hit);
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIRED CLIP HAND-BACK %s/%s: the clip stopped being active at pos %.4f (%.3fs after the start) | feet %s yaw %.3fdeg - moved %.2fcm / %+.2fdeg from the clip start | %s | max %s slot weight %.3f, %d notify event(s)"),
						Step * R.Dt, *R.Marks[P.MarkIndex].Name, *P.BeatName, PR.HandBackPos, (Step - PR.PlayStep) * R.Dt, *PR.HandBackFeet.ToString(), PR.HandBackYawDeg,
						FVector::Dist2D(PR.HandBackFeet, PR.StartFeet), FMath::FindDeltaAngleDegrees(PR.StartYawDeg, PR.HandBackYawDeg),
						bGround ? *FString::Printf(TEXT("stage ground %+.2fcm under the feet (the driver snaps onto it)"), PR.HandBackFeet.Z - Hit.ImpactPoint.Z) : TEXT("NO stage ground under the feet"),
						*TheatreBeatClips::SlotName().ToString(), PR.MaxSlotWeight, PR.NotifyEvents);
				}
				if (P.bRagdoll)
				{
					const FString W = FString::Printf(TEXT("mark %s: the takedown clip %s ended (pos %.4f) before its ragdoll trigger %.4f (%s) - the victim did NOT fall; it blends back to standing"),
						*R.Marks[P.MarkIndex].Name, *P.Clip.ObjectPath, PR.HandBackPos, P.Ragdoll.NotifyTimeSec, *P.RagdollFrom);
					R.Warnings.AddUnique(W);
					UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
				}
				if (PR.MaxSlotWeight <= 0.0f)
				{
					const FString W = FString::Printf(TEXT("mark %s: the takedown clip %s played but the character's anim graph never showed it (its %s slot weight stayed 0) - the takedown is NOT in the take"),
						*R.Marks[P.MarkIndex].Name, *P.Clip.ObjectPath, *TheatreBeatClips::SlotName().ToString());
					R.Warnings.AddUnique(W);
					UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
				}
			}
		}
		if (!SimPairGetUpStep(R, S, Parts, Step))
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		if (S.RagdollPair != INDEX_NONE && S.PairRuns.IsValidIndex(S.RagdollPair))
		{
			// Doc 95 C5: the determinism gate's measure (pelvis within 0.5 cm / 1 deg across two Records), kept for the LAST step.
			static const FName PairPelvisBone(TEXT("pelvis"));
			FSimRun::FPairRun& RagRun = S.PairRuns[S.RagdollPair];
			if (Parts.Skel->GetBoneIndex(PairPelvisBone) != INDEX_NONE)
			{
				RagRun.bHasPelvis = true;
				RagRun.PelvisCm = Parts.Skel->GetBoneLocation(PairPelvisBone, EBoneSpaces::WorldSpace);
				RagRun.PelvisRot = Parts.Skel->GetBoneQuaternion(PairPelvisBone, EBoneSpaces::WorldSpace);
			}
		}
		if (S.ActivePair != INDEX_NONE)
		{
			FTheatrePawnAnimOverride Written;
			FHitResult Hit;
			TRM::WriteRootOwnerSeam(*Actor, ETheatrePawnModeOverride::Traversing, /*bIsPlayingRootMotion=*/true,
				S.bAppliedThisStep ? S.Applied.WorldDeltaT / R.Dt : FVector::ZeroVector, Driver->GetGroundLocation(), R.GroundIgnored, Written, Hit);
			S.bSeamSet = true;
		}
		S.Consumer.NoteRootMotionInstance(*Anim); // who extracts next tick, after any Montage_Play above (Kinematic reads its own clock)
		return true;
	}

	/**
	 * Fall v1 (stays down, 2026-11-11), every post-tick of a run whose take has a fall (R.Fall) - the victim's C5 ragdoll calls with no clip
	 * in front of them (the ragdoll spike's `trigger=now`, StartRagdoll(nullptr)):
	 *   BEFORE   every step until the trigger: the sim pelvis is kept (its speed at the trigger) and the anim pose is snapshotted
	 *            (CaptureRagdollPrevPose) - StartRagdoll on the next step hands the bodies the velocity the anim had over that step, so a
	 *            fall keeps whatever motion the character has (the victim's momentum hand-off; a snapshot older than one frame = at rest).
	 *   TRIGGER  the Fall step's hold runs and the driver is not gliding onto the mark (the victim's clip-start rule): the driver lets go
	 *            (ReleaseDriver, as at the victim's clip start), StartRagdoll(nullptr), then the hold that kept the queue entry ends - the
	 *            GOAL is left on the next post-tick, the ragdoll goes on being recorded to the end of the range (no get-up: the settle never
	 *            waits for one). A refused StartRagdoll aborts the bake (nothing written), never a silent stand.
	 *   AFTER    the sim pelvis on every step (the LAST one feeds the cross-Record determinism gate, the victim's 0.5 cm / 1 deg rule).
	 * The ragdoll is stopped by ReleaseSimProxy's StopRagdoll at the run's end, as the victim's. Returns at once on every other run.
	 */
	/** 2026-11-11 "already down": the sim pelvis speed at the shot's first frame (record step 0) under which the body counts as at rest. MY
	 *  number (a two-way door: it only decides a log word and a take warning, never what is recorded): 2 cm/s moves the pelvis under
	 *  0.1 cm over one 24 fps frame - invisible - while a body still rolling or sliding reads well above it. */
	static constexpr double GAlreadyDownAtRestPelvisCmS = 2.0;

	static bool SimFallStep(FTheatreGenAnimBakeRun& R, FSimRun& S, const FProxyTickParts& Parts, int32 Step, FString& OutAbortReason)
	{
		if (!R.Fall.IsSet())
		{
			return true; // every run without a fall: nothing here, ever
		}
		ATheatreCharacterProxy* Actor = Parts.Actor;
		UTheatreNavDriverComponent* Driver = Parts.Driver;
		USkeletalMeshComponent* Skel = Parts.Skel;
		if (!Actor || !Driver || !Skel)
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		static const FName FallPelvisBone(TEXT("pelvis"));
		const bool bHasPelvis = Skel->GetBoneIndex(FallPelvisBone) != INDEX_NONE;
		const FVector PelvisNow = bHasPelvis ? Skel->GetBoneLocation(FallPelvisBone, EBoneSpaces::WorldSpace) : FVector::ZeroVector;
		if (S.bFallPending && !Driver->IsSettlingOntoMark())
		{
			const FString& MarkName = R.Marks[R.Fall.MarkIndex].Name;
			S.FallStartFeet = Driver->GetFeetLocation();
			S.FallStartYawDeg = Actor->GetActorRotation().Yaw;
			S.FallDriverSpeedCmS = Driver->GetGroundSpeedCmS();
			S.FallPelvisSpeedCmS = bHasPelvis && S.bFallHasPrevPelvis ? FVector::Dist(PelvisNow, S.FallPrevPelvisCm) / R.Dt : -1.0;
			TheatreRouteMontage::ReleaseDriver(*Driver); // approach stop + speed limit cleared, tick off: the ragdoll owns the root from here
			if (!Actor->StartRagdoll(nullptr) || !Actor->IsRagdolling())
			{
				OutAbortReason = FString::Printf(TEXT("mark %s beat %s: the fall's ragdoll refused to start (no physics asset / bodies on the sim mesh, or the editor physics stepper refused) - see the proxy's log. Nothing written."),
					*MarkName, *R.Fall.BeatName);
				return false;
			}
			S.FallStep = Step;
			S.bFallPending = false;
			Driver->BeginStandingAction(FTheatreNavAction(), FVector::ZeroVector); // a no-op action: ends the hold (the driver stays released)
			if (S.bCaptureFrames)
			{
				// The pelvis speed is the number to read in the first fall bakes: the victim's ragdoll was only ever started out of its clip,
				// never from walking speed (a GOAL fall starts from the stop, so it should read near 0 here).
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs FALL %s/%s: StartRagdoll accepted (no clip), %d step(s) after the beat was reached | feet %s yaw %.3fdeg, %.2fcm from the mark | at the trigger: driver ground speed %.2f cm/s, sim pelvis speed %s | held to the end of the take (stays down)"),
					Step * R.Dt, *MarkName, *R.Fall.BeatName, Step - S.FallDispatchStep, *S.FallStartFeet.ToString(), S.FallStartYawDeg,
					FVector::Dist2D(S.FallStartFeet, R.Marks[R.Fall.MarkIndex].Location), S.FallDriverSpeedCmS,
					S.FallPelvisSpeedCmS >= 0.0 ? *FString::Printf(TEXT("%.2f cm/s"), S.FallPelvisSpeedCmS) : TEXT("unknown (no pelvis bone / no previous step)"));
			}
		}
		// 2026-11-11 "already down": the ragdoll started inside the stored pre-roll (R.DepartStep), so by the shot's first frame the body
		// should lie still - the pelvis speed over the step into it says whether it does (run 0: the recorded take). A body still moving is
		// recorded as it is (a warning, plainly worded, never an abort): the director sees the end of the fall in the shot.
		if (R.bFallAlreadyDown && Step == 0 && S.bCaptureFrames)
		{
			const FString& MarkName = R.Marks[R.Fall.MarkIndex].Name;
			const bool bKnown = bHasPelvis && S.FallStep != INDEX_NONE && S.bFallHasPelvis;
			const double SpeedCmS = bKnown ? FVector::Dist(PelvisNow, S.FallPelvisCm) / R.Dt : -1.0;
			const bool bAtRest = bKnown && SpeedCmS <= GAlreadyDownAtRestPelvisCmS;
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=0.000s ALREADY DOWN %s/%s at the shot's first frame: ragdoll since t=%.3fs, sim pelvis speed %s -> %s"),
				*MarkName, *R.Fall.BeatName, S.FallStep != INDEX_NONE ? S.FallStep * R.Dt : 0.0,
				bKnown ? *FString::Printf(TEXT("%.2f cm/s"), SpeedCmS) : TEXT("unknown (no pelvis bone, or the ragdoll had not started)"),
				bAtRest ? *FString::Printf(TEXT("AT REST (<= %.1f cm/s)"), GAlreadyDownAtRestPelvisCmS) : TEXT("NOT AT REST"));
			if (!bAtRest)
			{
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the character set to be already down is still moving at the shot's first frame (pelvis %s) - the end of its fall will show at the start of the shot"),
					*MarkName, bKnown ? *FString::Printf(TEXT("%.1f cm/s"), SpeedCmS) : TEXT("speed unknown")));
			}
		}
		if (S.FallStep == INDEX_NONE)
		{
			if (bHasPelvis)
			{
				S.bFallHasPrevPelvis = true;
				S.FallPrevPelvisCm = PelvisNow;
			}
			Actor->CaptureRagdollPrevPose(); // the anim's velocity, handed to the bodies by a StartRagdoll on the NEXT step (the victim's hand-off)
		}
		else if (bHasPelvis)
		{
			S.bFallHasPelvis = true;
			S.FallPelvisCm = PelvisNow;
			S.FallPelvisRot = Skel->GetBoneQuaternion(FallPelvisBone, EBoneSpaces::WorldSpace);
		}
		return true;
	}

	/**
	 * Doc 108 stream C: the post-tick of record step Step (pre-roll steps included) - the cues whose start falls before the next tick ends
	 * are started (at their own clock: a cue that began between two steps starts that far in), then the driver gets
	 * TheatreUpperBody::Evaluate at the NEXT tick's second ((Step + 1) x dt) from the pose this tick produced. Idempotent per step (a cue
	 * starts once; Evaluate is pure). True at once without a track. False = abort (a montage the anim instance refused, the driver gone).
	 */
	static bool StepUpperBody(FTheatreGenAnimBakeRun& R, int32 RunIndex, int32 Step, const FProxyTickParts& Parts, FString& OutAbortReason)
	{
		if (!R.Upper.IsValid() || !R.Upper->Track.IsValid())
		{
			return true;
		}
		FSimRun& S = R.Sims[RunIndex];
		UTheatreUpperBodyDriver* Driver = S.UpperDriver.Get();
		UAnimInstance* Anim = Parts.Skel ? Parts.Skel->GetAnimInstance() : nullptr;
		if (!Driver || !Anim)
		{
			OutAbortReason = TEXT("the upper-body driver (or the sim mesh's anim instance) went away mid-bake.");
			return false;
		}
		const double Now = Step * R.Dt;
		const double Next = (Step + 1) * R.Dt;
		for (int32 C = 0; C < R.Upper->Cues.Num(); ++C)
		{
			const TheatreUpperBody::FCue& Cue = R.Upper->Cues[C];
			if (!S.UpperCueIssued.IsValidIndex(C) || S.UpperCueIssued[C] || Cue.StartSeconds > Next + 1e-9)
			{
				continue;
			}
			S.UpperCueIssued[C] = true;
			UAnimMontage* Montage = R.Upper->CueMontages.IsValidIndex(C) ? R.Upper->CueMontages[C].Get() : nullptr;
			// The montage advances from the next tick: at its end it should stand at (Next - start), so it starts at (Now - start) >= 0.
			const float StartPosition = static_cast<float>(FMath::Max(0.0, Now - Cue.StartSeconds));
			const float Played = Montage ? Anim->Montage_Play(Montage, 1.0f, EMontagePlayReturnType::MontageLength, StartPosition, /*bStopAllMontages=*/Cue.bStopGroup) : 0.0f;
			if (Played <= 0.0f)
			{
				OutAbortReason = FString::Printf(TEXT("upper body, %s: the character's anim instance (%s) refused to play %s (Montage_Play returned %.3f - wrong skeleton or no %s slot?)."),
					*Cue.What, *GetNameSafe(Anim), *Cue.ClipPath, Played, *TheatreUpperBody::UpperBodySlotName().ToString());
				return false;
			}
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs UPPER CUE %s: %s from clip position %.4fs (planned start %.3fs)"), Now, *Cue.What, *Cue.ClipPath, StartPosition, Cue.StartSeconds);
			}
		}
		S.UpperMaxSlotWeight = FMath::Max(S.UpperMaxSlotWeight, Anim->GetSlotMontageGlobalWeight(TheatreUpperBody::UpperBodySlotName()));

		// The frame: the SIM mesh's pose (what the rig ran on), the character's feet / yaw, the weapon hand on the CAPTURE mesh (the prop
		// follows the captured hand at its own Record).
		TheatreUpperBody::FFrameInput In;
		In.MeshToWorld = Parts.Skel->GetComponentTransform();
		In.FeetWorld = Parts.Driver->GetFeetLocation();
		In.ActorYawDeg = Parts.Actor->GetActorRotation().Yaw;
		static const FName Bones[] = { TEXT("upperarm_l"), TEXT("upperarm_r"), TEXT("lowerarm_l"), TEXT("lowerarm_r"), TEXT("hand_l"), TEXT("hand_r"),
			TEXT("pelvis"), TEXT("neck_01"), TEXT("spine_05") };
		bool bBones = true;
		for (const FName& B : Bones)
		{
			bBones &= Parts.Skel->GetBoneIndex(B) != INDEX_NONE;
		}
		if (bBones)
		{
			In.bHasBones = true;
			for (int32 Side = 0; Side < 2; ++Side)
			{
				In.Bones.UpperArm[Side] = Parts.Skel->GetSocketTransform(Bones[0 + Side], RTS_Component);
				In.Bones.LowerArm[Side] = Parts.Skel->GetSocketTransform(Bones[2 + Side], RTS_Component);
				In.Bones.Hand[Side] = Parts.Skel->GetSocketTransform(Bones[4 + Side], RTS_Component);
			}
			In.Bones.Pelvis = Parts.Skel->GetSocketTransform(Bones[6], RTS_Component);
			In.Bones.Neck = Parts.Skel->GetSocketTransform(Bones[7], RTS_Component);
			In.Bones.Chest = Parts.Skel->GetSocketTransform(Bones[8], RTS_Component);
		}
		const TheatreUpperBody::FWeapon& Weapon = R.Upper->Track->Weapon;
		const FName WeaponHand = Weapon.WeaponHand == TheatreUpperBody::EHand::Left ? Bones[4] : Bones[5];
		if (Weapon.bHeld && Parts.Capture->GetBoneIndex(WeaponHand) != INDEX_NONE)
		{
			In.bHasWeaponHand = true;
			In.WeaponHandWorld = Parts.Capture->GetSocketTransform(WeaponHand, RTS_World);
			// 2026-11-11: the support hand's visible-minus-sim offset on this pose (the rig moves the SIM hand; the visible mesh is
			// retargeted from it with other arm proportions). The driver aims the sim hand off by it so the VISIBLE hand lands on the
			// foregrip. Measured on the pose the next goal is solved from - one step of lag, settled within a few steps of a stance.
			const FName SupportHand = Weapon.WeaponHand == TheatreUpperBody::EHand::Left ? Bones[5] : Bones[4];
			if (Parts.Capture->GetBoneIndex(SupportHand) != INDEX_NONE && Parts.Skel->GetBoneIndex(SupportHand) != INDEX_NONE)
			{
				In.bHasSupportRetargetDelta = true;
				In.SupportVisibleMinusSimWorld = Parts.Capture->GetSocketLocation(SupportHand) - Parts.Skel->GetSocketLocation(SupportHand);
				if (S.bCaptureFrames && Step % 72 == 0)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs UPPER support hand visible-minus-sim %s (%.1f cm)"), Step * R.Dt,
						*In.SupportVisibleMinusSimWorld.ToCompactString(), In.SupportVisibleMinusSimWorld.Size());
				}
			}
		}
		TheatreUpperBody::FPose Pose;
		Driver->Evaluate(Next, In, Pose);
		for (const TheatreUpperBody::FClampNote& Note : Pose.Clamps)
		{
			double& Max = S.UpperMaxClampCm.FindOrAdd(Note.Item);
			Max = FMath::Max(Max, Note.MovedCm);
		}
		return true;
	}

	/**
	 * sitOn S3 (2026-11-11), every post-tick of a run whose take sits (R.Sit) - the paired clip's root-owning mode (SimPairedStep: driver
	 * released, the clip's root motion applied by the consumer) with the traversal's warp (the bench clip's own window - GASP: target
	 * 'SmartObject', warp-point bone 'attach'), then the seated idle loop. Returns at once on every other run.
	 *   START   the SeatMontage step's hold runs and the driver is not gliding onto the mark (the fall's rule): the warp target is sent -
	 *           the ROOT target the sit resolver derived (TheatreRouteSit::FSitGeometry::RootAtWindowEnd: actor facing the seat, pelvis over
	 *           the seat point) through the engine's own warp-point offset (target = offset^-1 * root target, so the engine's root lands on
	 *           it: RootTarget = Offset * Target, TheatreRouteMontage::ComputeRootTargets' convention) - the driver lets go and the into clip
	 *           plays from its turn (standing entry). The consumer applies and warps its root motion from the next step.
	 *   INTO    the warp landing is measured once the clip passes its window end (the grep key "SIT WARP LANDING"); at the settle pos the
	 *           seated idle loop crossfades in with its own blend-in (Montage_PlayWithBlendSettings - the spike's crossfade), looped (last
	 *           section -> first, auto blend-out off on that instance only: a seated loop must never blend back to standing); the clip stops
	 *           owning the root; the hold ends - the GOAL is done and the settle runs: seated counts as at rest (doc 84 section 6 step 8);
	 *           the seated checks are measured ("SIT SEATED").
	 *   SEATED  nothing moves the root again (the driver stays released, no root motion is applied); its drift is tracked for the summary.
	 * The pawn seam is Traversing from the start to the end of the take (the spike's MONTAGE phase).
	 */
	static bool SimSitStep(FTheatreGenAnimBakeRun& R, FSimRun& S, const FProxyTickParts& Parts, int32 Step, FString& OutAbortReason)
	{
		namespace TRM = TheatreRouteMontage;
		if (!R.Sit.IsSet())
		{
			return true; // every run without a sit: nothing here, ever
		}
		ATheatreCharacterProxy* Actor = Parts.Actor;
		UTheatreNavDriverComponent* Driver = Parts.Driver;
		USkeletalMeshComponent* Skel = Parts.Skel;
		UAnimInstance* Anim = Skel ? Skel->GetAnimInstance() : nullptr;
		if (!Actor || !Driver || !Skel || !Anim)
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		const TheatreRouteSit::FSitPlan& SP = R.Sit.Plan;
		const TRM::FMontageFacts& Into = R.Sit.IntoFacts;
		const FString Where = FString::Printf(TEXT("%s/%s"), *SP.MarkName, *SP.BeatName);
		if (S.bSitPending && !Driver->IsSettlingOntoMark())
		{
			UTheatreRouteMontageWarpAdapter* Adapter = S.Adapter.Get();
			UMotionWarpingComponent* MW = Actor->FindComponentByClass<UMotionWarpingComponent>();
			const TRM::FWarpWindow* W = Into.Windows.FindByPredicate([&Into](const TRM::FWarpWindow& X) { return X.Target == Into.WarpTargetName; });
			if (!Adapter || !MW || !W)
			{
				OutAbortReason = FString::Printf(TEXT("sit %s: no %s - the bench clip could not be landed on the seat. Nothing written."), *Where,
					!Adapter ? TEXT("warp adapter") : !MW ? TEXT("motion-warping component on the proxy") : TEXT("warp window on the clip"));
				return false;
			}
			if (W->Provider == 2 && !TRM::IsInRequiredBones(Anim, W->Bone))
			{
				OutAbortReason = FString::Printf(TEXT("sit %s: the bench clip warps bone '%s', which the sim mesh's anim instance does not have - the engine would warp the ROOT onto the seat. Nothing written."),
					*Where, *W->Bone.ToString());
				return false;
			}
			const FTransform Offset = TRM::ComputeEngineWarpPointOffset(*Adapter, Into, *W);
			S.SitSentTarget = Offset.Inverse() * SP.Geometry.RootAtWindowEnd;
			TRM::AddWarpTarget(*MW, Into.WarpTargetName, S.SitSentTarget);
			S.SitStartFeet = Skel->GetComponentLocation();
			S.SitStartYawDeg = Actor->GetActorRotation().Yaw;
			TRM::ReleaseDriver(*Driver); // approach stop + speed limit cleared, tick off: the clip owns the root from here, then the seat
			FMontageBlendSettings Blend;
			TRM::FStopperHookReport Hook;
			if (!S.Consumer.PlayMontage(*Anim, Into, Step, static_cast<float>(SP.Clip.TurnPos), TOptional<double>(), Blend, Hook, /*bWarpThisClip=*/true))
			{
				OutAbortReason = FString::Printf(TEXT("sit %s: the character's anim instance refused the bench clip %s (Montage_PlayWithBlendSettings - wrong skeleton / no %s slot?). Nothing written."),
					*Where, *SP.Clip.IntoPath, *TheatreBeatClips::SlotName().ToString());
				return false;
			}
			S.Consumer.SetOwnsRoot(true);
			S.bSitOwnsRoot = true;
			S.bSitPending = false;
			S.SitPlayStep = Step;
			if (Hook.Result == TRM::FStopperHookReport::EResult::Refused)
			{
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the bench clip's stopper guard could not be installed (%s)"), *SP.MarkName, *Hook.Why));
			}
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs SIT START %s: %s from pos %.4f (blend-in %.3fs), %d step(s) after the beat was reached | feet %s yaw %.3fdeg vs the approach %s yaw %.3fdeg (%.2fcm, %+.2fdeg) | window '%s' bone '%s' [%.4f, %.4f] | engine offset T=%s yaw %.3f -> sent target T=%s yaw %.3f -> root target %s yaw %.3f"),
					Step * R.Dt, *Where, *SP.Clip.IntoPath, SP.Clip.TurnPos, Blend.Blend.BlendTime, Step - S.SitDispatchStep,
					*S.SitStartFeet.ToString(), S.SitStartYawDeg, *SP.Geometry.ApproachFeet.ToString(), SP.Geometry.ApproachYawDeg,
					FVector::Dist2D(S.SitStartFeet, SP.Geometry.ApproachFeet), FMath::FindDeltaAngleDegrees(SP.Geometry.ApproachYawDeg, S.SitStartYawDeg),
					*W->Target.ToString(), *W->Bone.ToString(), W->Start, W->End,
					*Offset.GetTranslation().ToString(), Offset.GetRotation().Rotator().Yaw, *S.SitSentTarget.GetTranslation().ToString(), S.SitSentTarget.GetRotation().Rotator().Yaw,
					*SP.Geometry.RootAtWindowEnd.GetLocation().ToString(), SP.Geometry.RootAtWindowEnd.GetRotation().Rotator().Yaw);
			}
		}
		else if (S.bSitOwnsRoot)
		{
			const UAnimMontage* M = Into.Montage.Get();
			const FAnimMontageInstance* Inst = Anim->GetInstanceForMontage(M);
			const float Pos = (S.bAppliedThisStep && S.Applied.AppliedSrc == M) ? S.Applied.AppliedCur : (Inst ? Inst->GetPosition() : -1.0f);
			if (!S.bSitWarpLogged && Pos + 1e-5f >= static_cast<float>(SP.Clip.WindowEnd))
			{
				S.bSitWarpLogged = true;
				const FVector Feet = Skel->GetComponentLocation();
				const double YawErr = FMath::FindDeltaAngleDegrees(SP.Seat.YawDeg, Actor->GetActorRotation().Yaw);
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs SIT WARP LANDING %s: clip pos %.4f (window end %.4f) | root %s vs target %s: %.2fcm 2D, dz %+.2fcm | actor yaw %.3f vs seat facing %.3f (%+.2fdeg)"),
						Step * R.Dt, *Where, Pos, SP.Clip.WindowEnd, *Feet.ToString(), *SP.Geometry.RootAtWindowEnd.GetLocation().ToString(),
						FVector::Dist2D(Feet, SP.Geometry.RootAtWindowEnd.GetLocation()), Feet.Z - SP.Geometry.RootAtWindowEnd.GetLocation().Z,
						Actor->GetActorRotation().Yaw, SP.Seat.YawDeg, YawErr);
				}
			}
			if (Pos + 1e-5f >= static_cast<float>(SP.Clip.SettlePos) || !Inst)
			{
				// ---- the crossfade into the seated idle loop (the spike's: the incoming asset's own blend settings stop the outgoing one).
				UAnimMontage* Idle = R.Sit.IdleFacts.Montage.Get();
				const float Played = Idle ? Anim->Montage_PlayWithBlendSettings(Idle, TRM::OwnBlendIn(*Idle), 1.0f, EMontagePlayReturnType::MontageLength, 0.0f, /*bStopAllMontages=*/true) : 0.0f;
				if (Played <= 0.0f)
				{
					OutAbortReason = FString::Printf(TEXT("sit %s: the character's anim instance refused the seated idle loop %s (Montage_PlayWithBlendSettings returned %.3f). Nothing written."),
						*Where, *SP.Catalogue.IdlePath, Played);
					return false;
				}
				const int32 NumSections = Idle->GetNumSections();
				if (NumSections > 0)
				{
					Anim->Montage_SetNextSection(Idle->GetSectionName(NumSections - 1), Idle->GetSectionName(0), Idle); // loops to the end of the take
				}
				if (FAnimMontageInstance* IdleInst = Anim->GetActiveInstanceForMontage(Idle))
				{
					IdleInst->bEnableAutoBlendOut = false; // this instance only (the asset is untouched): seated never blends back to standing
				}
				S.Consumer.DropKinematicSource();
				S.Consumer.SetOwnsRoot(false);
				S.bSitOwnsRoot = false;
				S.bSeated = true;
				S.SitSeatedStep = Step;
				Driver->BeginStandingAction(FTheatreNavAction(), FVector::ZeroVector); // a no-op action: ends the hold (the driver stays released)

				// ---- the seated checks (doc 66 section 7.5; warnings, never a refusal - the take is recorded as it sits)
				static const FName SitPelvis(TEXT("pelvis"));
				static const FName SitThighL(TEXT("thigh_l"));
				static const FName SitThighR(TEXT("thigh_r"));
				S.SitSeatedFeet = Skel->GetComponentLocation();
				S.SitSeatedYawDeg = Actor->GetActorRotation().Yaw;
				const bool bPelvis = Skel->GetBoneIndex(SitPelvis) != INDEX_NONE;
				S.SitPelvisOffCm = bPelvis ? FVector::Dist2D(Skel->GetBoneLocation(SitPelvis, EBoneSpaces::WorldSpace), SP.Seat.Location) : -1.0;
				S.bSitHasContact = Skel->GetBoneIndex(SitThighL) != INDEX_NONE && Skel->GetBoneIndex(SitThighR) != INDEX_NONE;
				S.SitContactZ = S.bSitHasContact ? FMath::Min(Skel->GetBoneLocation(SitThighL, EBoneSpaces::WorldSpace).Z, Skel->GetBoneLocation(SitThighR, EBoneSpaces::WorldSpace).Z) : 0.0;
				const double YawErr = FMath::FindDeltaAngleDegrees(SP.Seat.YawDeg, S.SitSeatedYawDeg);
				const double ContactErr = S.SitContactZ - SP.Seat.Location.Z;
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs SIT SEATED %s: the idle loop %s crossfaded in at clip pos %.4f (settle %.4f), %.3fs after the clip start | feet %s yaw %.3f (seat facing %.3f, %+.2fdeg) | pelvis %s from the seat point | seat contact (lower thigh) Z %s vs the probed seat top %.2f: %s | the GOAL is done: seated = at rest to the end of the take"),
						Step * R.Dt, *Where, *SP.Catalogue.IdlePath, Pos, SP.Clip.SettlePos, (Step - S.SitPlayStep) * R.Dt, *S.SitSeatedFeet.ToString(), S.SitSeatedYawDeg,
						SP.Seat.YawDeg, YawErr, S.SitPelvisOffCm >= 0.0 ? *FString::Printf(TEXT("%.2fcm"), S.SitPelvisOffCm) : TEXT("unknown (no pelvis bone)"),
						S.bSitHasContact ? *FString::Printf(TEXT("%.2f"), S.SitContactZ) : TEXT("unknown (no thigh bones)"), SP.Seat.Location.Z,
						S.bSitHasContact ? *FString::Printf(TEXT("%+.2fcm (%s, gate %.0f cm)"), ContactErr, FMath::Abs(ContactErr) <= TheatreRouteSit::GSeatContactTolCm ? TEXT("PASS") : TEXT("OFF"), TheatreRouteSit::GSeatContactTolCm) : TEXT("not measured"));
					auto Warn = [&R](const FString& W)
					{
						R.Warnings.AddUnique(W);
						UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
					};
					if (FMath::Abs(YawErr) > TheatreRouteSit::GSeatedYawTolDeg)
					{
						Warn(FString::Printf(TEXT("mark %s: seated facing %.1f deg off the seat's facing"), *SP.MarkName, YawErr));
					}
					if (S.SitPelvisOffCm > TheatreRouteSit::GSeatedPelvisTolCm)
					{
						Warn(FString::Printf(TEXT("mark %s: seated %.1f cm off the seat point"), *SP.MarkName, S.SitPelvisOffCm));
					}
					if (S.bSitHasContact && FMath::Abs(ContactErr) > TheatreRouteSit::GSeatContactTolCm)
					{
						Warn(FString::Printf(TEXT("mark %s: the seated pose sits %.1f cm %s the probed seat top (the clip's seated height is fixed; the bench is %.1f cm high)"),
							*SP.MarkName, FMath::Abs(ContactErr), ContactErr > 0.0 ? TEXT("above") : TEXT("into"), SP.Seat.Location.Z - SP.Seat.FloorZ));
					}
				}
			}
		}
		else if (S.bSeated)
		{
			S.SitMaxSeatedDriftCm = FMath::Max(S.SitMaxSeatedDriftCm, FVector::Dist(Skel->GetComponentLocation(), S.SitSeatedFeet));
		}
		if (S.SitPlayStep != INDEX_NONE)
		{
			FTheatrePawnAnimOverride Written;
			FHitResult Hit;
			TRM::WriteRootOwnerSeam(*Actor, ETheatrePawnModeOverride::Traversing, /*bIsPlayingRootMotion=*/true,
				S.bAppliedThisStep && S.bSitOwnsRoot ? S.Applied.WorldDeltaT / R.Dt : FVector::ZeroVector, Driver->GetGroundLocation(), R.GroundIgnored, Written, Hit);
			S.bSeamSet = true;
		}
		S.Consumer.NoteRootMotionInstance(*Anim); // who extracts next tick, after any Montage_Play above
		return true;
	}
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

	// ---- Slice X5 (a take that plays a traversal only): CONSUME every step, then APPLY while a clip owns the root - BEFORE the root is
	// recorded, so the pose of step n sits on the root of step n (the spike's order: consume -> apply -> record -> phase logic).
	// Doc 95 C4a: a take that plays a paired (takedown) clip runs the same consumer; the clip is applied while it owns the root.
	if (R.Traversals.Num() > 0 || R.PairPlays.Num() > 0 || R.Sit.IsSet()) // (sitOn S3: the bench clip runs the same consumer)
	{
		UAnimInstance* Anim = Parts.Skel->GetAnimInstance();
		if (!Anim)
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		S.Consumer.SetUpcomingStep(Step + 1);
		const TheatreRouteMontage::FRootMotionConsumer::FDrained Drained = S.Consumer.Drain(*Parts.Skel, Anim);
		S.Applied = TheatreRouteMontage::FRootMotionConsumer::FStepOut();
		// Doc 91 step 5b: a JUMP owns the root - one closed-form arc step (absolute placement, contact guard, seam InAir), touchdown on
		// step N; the clip consumer applies nothing. The landing pulse lasts one fetch: it ends on the step after the touchdown.
		const bool bJumpOwnsRoot = FlightOwnsRoot(R, S); // (2026-11-11: also a vault-then-drop's fall once its clip let go)
		if (S.bJumpPulseOn && Step > S.JumpPulseStep)
		{
			S.JumpOwner.EndLandingPulse();
			S.bJumpPulseOn = false;
		}
		if (bJumpOwnsRoot && S.JumpOwner.IsAirborne())
		{
			TheatreRouteJump::FStepOut JumpStep;
			if (!S.JumpOwner.Step(JumpStep))
			{
				OutAbortReason = FString::Printf(TEXT("jump at mark %s: the jump owner lost the proxy mid-flight."), *R.Marks[R.Traversals[S.ActiveTraversal].Item.Event.MarkIndex].Name);
				return false;
			}
			if (JumpStep.bTouchdown)
			{
				FSimRun::FTraversalRun& TR = S.TraversalRuns[S.ActiveTraversal];
				TR.bJumpLanded = true;
				// MEASURED, not planned: where the DRIVER says the feet are after the owner placed the last step (the actor's real
				// transform - what the record step stores and what TR.HandBackFeet reads), so the 1 cm gate can fail.
				TR.JumpTouchdownFeet = Driver->GetFeetLocation();
				TR.JumpTouchdownVzCmS = TheatreRouteJump::SeamVelocityAtStep(TR.JumpFlight, TR.JumpFlight.Steps).Z;
				TR.JumpLandingErrorCm = FVector::Dist(TR.JumpTouchdownFeet, PlannedFlightLanding(R.Traversals[S.ActiveTraversal]));
				TR.JumpContactSteps = S.JumpOwner.GetContactSteps();
				TR.JumpMaxContactCm = S.JumpOwner.GetMaxContactCm();
				TR.JumpGroundMisses = S.JumpOwner.GetGroundMisses();
				S.bJumpPulseOn = true;
				S.JumpPulseStep = Step;
			}
		}
		S.bAppliedThisStep = (S.ActiveTraversal != INDEX_NONE && !bJumpOwnsRoot) || S.ActivePair != INDEX_NONE || S.bSitOwnsRoot;
		if (S.bAppliedThisStep)
		{
			S.Consumer.ApplyStep(*Actor, *Parts.Skel, *Driver, *Anim, Drained, Step, S.Applied);
			// Doc 95 C4b: the attacker's START CORRECTION, after the clip's root motion and before the root is recorded. The ABSOLUTE amount
			// applied is tracked (TheatreFight::StartCorrectionFraction's contract), so the ramp ends exact.
			if (S.ActivePair != INDEX_NONE && S.PairRuns.IsValidIndex(S.ActivePair) && S.PairRuns[S.ActivePair].bHasCorrection
				&& S.PairRuns[S.ActivePair].PlayStep != INDEX_NONE)
			{
				FSimRun::FPairRun& PR = S.PairRuns[S.ActivePair];
				const double Fraction = TheatreFight::StartCorrectionFraction(PR.Correction, (Step - PR.PlayStep) * R.Dt);
				const FVector WantCm = PR.Correction.DeltaCm * Fraction;
				const double WantYawDeg = PR.Correction.DeltaYawDeg * Fraction;
				const FVector MoveCm = WantCm - PR.CorrectionAppliedCm;
				const double TurnDeg = WantYawDeg - PR.CorrectionAppliedYawDeg;
				if (!MoveCm.IsNearlyZero(1e-9) || FMath::Abs(TurnDeg) > 1e-9)
				{
					const FQuat NewRot = (FRotator(0.0, TurnDeg, 0.0).Quaternion() * Actor->GetActorQuat()).GetNormalized();
					Actor->SetActorLocationAndRotation(Actor->GetActorLocation() + MoveCm, NewRot, false, nullptr, ETeleportType::None);
					PR.CorrectionAppliedCm = WantCm;
					PR.CorrectionAppliedYawDeg = WantYawDeg;
				}
			}
			if (S.Applied.bBallisticStarted && S.bCaptureFrames && S.ActivePair == INDEX_NONE)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs traversal descent: BALLISTIC - the clip's track ended at pos %.4f with the root %+.3f cm over the ground"),
					Step * R.Dt, S.Applied.BallisticClipLength, S.Applied.BallisticStartOverCm);
			}
		}
		// Doc 95 "As built (get-up)": the victim's get-up montage owns the root (SimPairGetUpStep's exit to its end) - its extracted root
		// motion is applied here, before the root is recorded, exactly as the SP2 spike's consumer applies it (ApplyLiveRootMotion, CMC's
		// rule). The consumer is not used: the montage was played by the proxy (ExitRagdollToGetUp), not by PlayMontage. Never on other runs.
		if (S.GetUpPair != INDEX_NONE && S.PairRuns.IsValidIndex(S.GetUpPair))
		{
			FSimRun::FPairRun& GetUpRun = S.PairRuns[S.GetUpPair];
			GetUpRun.GetUpStepWorldT = FVector::ZeroVector;
			if (Drained.bHasRootMotion)
			{
				const FTransform W = TheatreRouteMontage::ApplyLiveRootMotion(*Actor, *Parts.Skel, Drained.Extracted);
				GetUpRun.GetUpStepWorldT = W.GetTranslation();
				GetUpRun.GetUpAppliedCm += W.GetTranslation().Size();
				GetUpRun.GetUpAppliedYawDeg += FMath::Abs(W.GetRotation().Rotator().Yaw);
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

bool UTheatreGenAnimBaker::SimPreRollStep(int32 RunIndex, int32 PreRollStep, FString& OutAbortReason)
{
	// GenAnim: nothing (its cache starts at the shot's first frame - the legacy format and the md5 gate are untouched).
	if (!Run.IsValid() || Run->Kind != ETakeKind::Route)
	{
		return true;
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	// Doc 108 stream C: the upper-body driver through the pre-roll too (an item may start before the shot). Nothing without a track.
	if (R.Upper.IsValid() && R.Upper->Track.IsValid())
	{
		FProxyTickParts UpperParts;
		if (!ResolveProxyTickParts(SimTrack(R, RunIndex), UpperParts))
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		if (!StepUpperBody(R, RunIndex, PreRollStep, UpperParts, OutAbortReason))
		{
			return false;
		}
	}
	// Slice X5 (a take that plays a traversal, both runs): the montage player's consumer drains the extracted root motion on EVERY tick,
	// pre-roll included (nothing else does; left alone it would accumulate) - the spike's CONSUME, before its pre-roll return.
	// (Doc 95 C4a: a take with a paired clip too; sitOn S3: a take with a sit too.)
	if (R.Traversals.Num() > 0 || R.PairPlays.Num() > 0 || R.Sit.IsSet())
	{
		FProxyTickParts Parts;
		UAnimInstance* Anim = ResolveProxyTickParts(SimTrack(R, RunIndex), Parts) ? Parts.Skel->GetAnimInstance() : nullptr;
		if (!Anim)
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		S.Consumer.SetUpcomingStep(PreRollStep + 1);
		S.Consumer.Drain(*Parts.Skel, Anim);
	}
	// Route, run 0: one pose sample per stage frame of the STORED pre-roll (lead: "store keys pre 1001 ... symmetric"). The ticks
	// before -StoredPreRollSteps are the unrecorded ABP warm-up (GRouteAbpSettleSeconds).
	if (S.bCaptureFrames && PreRollStep >= -R.StoredPreRollSteps && PreRollStep % GSubsteps == 0)
	{
		FProxyTickParts Parts;
		if (!ResolveProxyTickParts(SimTrack(R, RunIndex), Parts))
		{
			OutAbortReason = GProxyWentAway;
			return false;
		}
		// Pre-roll sample n <-> record step -StoredPreRollSteps + GSubsteps * n, EXACTLY (the session's alignment rule, mirrored for the
		// steps it does not record): a skipped or doubled sample would shift every pre-shot frame with nothing else noticing.
		const int32 Want = (PreRollStep + R.StoredPreRollSteps) / GSubsteps;
		if (S.PreRollFrames.Num() != Want)
		{
			OutAbortReason = FString::Printf(TEXT("pre-roll step alignment broken: pre-roll step %d would be stored sample %d but %d exist."), PreRollStep, Want, S.PreRollFrames.Num());
			return false;
		}
		S.PreRollFrames.Add(CaptureSourceFrame(*Parts.Capture));
		if (Want == 0)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  stored pre-roll: first sample at record step %d = t %.3fs = frame %d (%.3fs of ABP warm-up before it, unrecorded); feet %s, yaw %.3fdeg"),
				PreRollStep, PreRollStep * R.Dt, R.CacheStartFrame, (R.PreRollSteps + PreRollStep) * R.Dt, *Parts.Driver->GetFeetLocation().ToString(), Parts.Actor->GetActorRotation().Yaw);
		}
	}
	// Doc 103 (PRE-SHOT START): from the departure step on, the pre-roll runs the take's own step body (the move request at the departure
	// step, the leg's cruise, the approach shaping) - the session's order is the same as for a recorded step: pose sample, then the body.
	// Never on a take without a pre-shot start (DepartStep 0): the pre-roll there is exactly what it was.
	if (R.DepartStep < 0 && PreRollStep >= R.DepartStep)
	{
		bool bDone = false;
		if (!SimStep(RunIndex, PreRollStep, static_cast<float>(R.Dt), bDone, OutAbortReason))
		{
			return false;
		}
		if (bDone)
		{
			OutAbortReason = FString::Printf(TEXT("pre-shot start: the take ended at pre-roll step %d, before the shot's first frame."), PreRollStep);
			return false;
		}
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

	// ---- Doc 108 stream C: the upper-body driver for the next tick (a take with an upper-body track only; idempotent per step).
	if (R.Kind == ETakeKind::Route && !StepUpperBody(R, RunIndex, Step, Parts, OutAbortReason))
	{
		return false;
	}

	// ---- t = 0: the take starts. Log the ABP at t = 0 (the pre-roll length is UNVERIFIED), then move.
	// Doc 103: a Route take with a PRE-SHOT START starts at its (negative) departure step, inside the stored pre-roll (SimPreRollStep);
	// R.DepartStep is 0 on every other run, so this is the t = 0 block it always was.
	if (Step == R.DepartStep)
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

		// Doc 95 R4: the step grid both takes of a pair share. The attacker's bake pins its clip to the victim's recorded clip start, which
		// is only meaningful if record step k is the same shot time in both bakes - one line per paired bake, so the two can be compared.
		if (R.PairPlays.Num() > 0 && S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR STEP0 take=%s: record step 0 = shot frame %d (t=0.000s), dt %.9fs (%d Hz), %d pre-roll steps (%d stored = cache frame %d), shot %d..%d @ %.0f fps"),
				*R.TakePath, R.ShotStartFrame, R.Dt, FMath::RoundToInt32(1.0 / R.Dt), R.PreRollSteps, R.StoredPreRollSteps, R.CacheStartFrame,
				R.ShotStartFrame, R.ShotEndFrame, R.Fps);
		}
		if (R.bStandingTake)
		{
			// Doc 95: the standing victim - one mark, nothing to walk. No path request, no PathFollowing binding (its "finished" would be read
			// as the GOAL): the route is "finished" from t = 0 and START's queue is the whole take; START IS the last mark, so its queue
			// running out is the goal (the completion block below).
			// (Step: R.DepartStep - 0, except an already-down fall's, which begins inside the stored pre-roll.)
			S.bPathFinished = true;
			S.PathFinishedStep = Step;
			S.LastLeg = 0;
			S.MarkFireStep[0] = Step;
			Driver->SetForcedGaitIndex(0);
			BeginMarkQueue(R, RunIndex, S, Actor, Driver, 0, Plan.DrivenActions[0], FRotator(0.0, R.StartActorYawDeg, 0.0).Vector(), Step);
			if (S.ActiveActionMark != 0)
			{
				S.MarkLeaveStep[0] = Step;
				S.bGoalDone = true;
			}
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs standing take: no route to walk - START's beats are the take"), Step * R.Dt);
			}
		}
		else
		{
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
		S.MarkFireStep[0] = Step; // doc 103: the departure step (0 unless a pre-shot start)
		const FTheatreNavAction& StartAction = Plan.DrivenActions[0];
		if (!StartAction.IsNoOp())
		{
			// D16(3): START's relative turn is measured from the slot's placed facing, which is what the proxy spawned on.
			// Doc 82: START's beat queue (GenAnim: this one action, through BeginMarkAction, unchanged).
			BeginMarkQueue(R, RunIndex, S, Actor, Driver, 0, StartAction, FRotator(0.0, R.StartActorYawDeg, 0.0).Vector(), Step);
		}
		// (Doc 95 "As built (no wait at contact)": an attacker leaving START with nothing to stand there first gets its run-time departure
		// check now - BeginPairDepartureHold, false at once on every run without an attacker pair.)
		if (S.ActiveActionMark != 0 && !BeginPairDepartureHold(R, S, Driver, 0, Step))
		{
			S.MarkLeaveStep[0] = Step; // doc 103: the departure step (0 unless a pre-shot start)
		}
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs leg %d: %s at %.0f cm/s"), Step * R.Dt, S.LastLeg, GaitName(Plan.DrivenLegGaitIndex[1]), Plan.DrivenLegSpeedCmS[1]);
		}
		} // (not a standing take)
	}

	// ---- THE ARRIVAL RULE (Route; FSimRun::MarkArriveStep): a queue dispatched mid-glide arrives when the glide ends. TickSettleToStop
	// found the mark at the top of THIS tick, cleared the stop and let the standing action tick its first beat in this same tick - so the
	// character stood on the mark at the end of Step - 1 and the beat acts from tick Step, the same relation as a post-tick dispatch on
	// Step - 1. Before the completion block below: a first beat shorter than one tick may already be done this step.
	if (S.PendingArrivalMark != INDEX_NONE && !Driver->IsSettlingOntoMark())
	{
		const int32 M = S.PendingArrivalMark;
		const int32 ArriveStep = FMath::Max(S.PendingArrivalFireStep, Step - 1);
		if (S.bCaptureFrames)
		{
			const FShotSimTrack& Track = SimTrack(R, RunIndex);
			const double OnMarkCm = Track.Root.IsValidIndex(ArriveStep) ? FVector::Dist2D(Track.Root[ArriveStep], MarkArrivalLocation(R, S, M)) : -1.0;
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: ARRIVED, standing %.2fcm from the mark (glided %.3fs from the beats' dispatch) - its beats begin"),
				ArriveStep * R.Dt, *R.Marks[M].Name, OnMarkCm, (ArriveStep - S.PendingArrivalFireStep) * R.Dt);
		}
		NoteMarkArrived(R, S, M, S.PendingArrivalFireStep, ArriveStep);
		S.PendingArrivalMark = INDEX_NONE;
		S.PendingArrivalFireStep = INDEX_NONE;
	}

	// ---- DOC 84 MONTAGE OVERLAYS (Route only; a GenAnim run never sets either field). A clip begun mid-glide starts now that the glide is
	// over: the glide ended at the top of THIS tick and the hold ran its first dt in it, so the clip starts at position dt. Then: note when
	// the playing clip begins its own blend-out (it leaves the active map) and when it is gone (its instance terminated) - log + record.
	if (R.Kind == ETakeKind::Route)
	{
		if (S.DeferredOverlayMark != INDEX_NONE && !Driver->IsSettlingOntoMark())
		{
			const int32 M = S.DeferredOverlayMark;
			const int32 B = S.DeferredOverlayBeat;
			const int32 O = S.DeferredOverlayIndex;
			S.DeferredOverlayMark = S.DeferredOverlayBeat = S.DeferredOverlayIndex = INDEX_NONE;
			if (!StartOverlay(R, S, Actor, M, B, O, static_cast<float>(R.Dt), Step))
			{
				return true; // the pending abort ends the run at the next core tick
			}
		}
		if (S.Overlays.IsValidIndex(S.ActiveOverlay))
		{
			FSimRun::FOverlayPlay& Play = S.Overlays[S.ActiveOverlay];
			UAnimInstance* Anim = Skel->GetAnimInstance();
			const UAnimMontage* Montage = R.OverlayMontages.IsValidIndex(Play.Overlay) ? R.OverlayMontages[Play.Overlay].Get() : nullptr;
			if (Anim)
			{
				Play.MaxSlotWeight = FMath::Max(Play.MaxSlotWeight, Anim->GetSlotMontageGlobalWeight(TheatreBeatClips::SlotName()));
			}
			if (Play.BlendOutStep == INDEX_NONE && (!Anim || !Anim->Montage_IsActive(Montage)))
			{
				Play.BlendOutStep = Step;
			}
			if (!Anim || !Anim->GetInstanceForMontage(Montage))
			{
				Play.EndStep = Step;
				S.ActiveOverlay = INDEX_NONE;
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: MONTAGE %s finished (started t=%.3fs, blend-out began t=%.3fs, gone t=%.3fs, max %s slot weight %.3f: %.3fs played)"),
						Step * R.Dt, *R.Marks[Play.Mark].Name, R.OverlayFacts.IsValidIndex(Play.Overlay) ? *R.OverlayFacts[Play.Overlay].ObjectPath : TEXT("?"),
						Play.StartStep * R.Dt, Play.BlendOutStep * R.Dt, Step * R.Dt, *TheatreBeatClips::SlotName().ToString(), Play.MaxSlotWeight,
						(Step - Play.StartStep) * R.Dt + Play.StartPosition);
				}
				if (Play.MaxSlotWeight <= 0.0f)
				{
					const FString W = FString::Printf(TEXT("mark %s: clip %s played but the character's anim graph never showed it (its %s slot weight stayed 0) - the look-around is NOT in the take"),
						*R.Marks[Play.Mark].Name, R.OverlayFacts.IsValidIndex(Play.Overlay) ? *R.OverlayFacts[Play.Overlay].ObjectPath : TEXT("?"),
						*TheatreBeatClips::SlotName().ToString());
					R.Warnings.AddUnique(W);
					UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
				}
			}
		}
	}

	// ---- STANDING ACTIONS: note completion. Doc 82: the mark's NEXT queued beat begins in this same post-tick (the driver ticks it
	// next frame - no frame of motion between beats); only an exhausted queue leaves the mark. A GenAnim mark's one-entry queue makes
	// ContinueMarkQueue return false with no driver call, so the block below is the pre-queue code, verbatim.
	// ---- Doc 95 C4b: THE PINNED START. An attacker in its pinned hold is released on the victim's recorded play step P (never by a float
	// timer): the completion block just below then begins the clip's step in this same post-tick, and SimPairedStep plays it - on P.
	if (S.PinnedPair != INDEX_NONE && R.PairPlays.IsValidIndex(S.PinnedPair) && Step >= R.PairPlays[S.PinnedPair].LeaderPlayStep)
	{
		Driver->BeginStandingAction(FTheatreNavAction(), FVector::ZeroVector); // a no-op action: ends the hold
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PINNED HOLD END %s/%s: step %d = the victim's recorded play step %d"), Step * R.Dt,
				*R.Marks[R.PairPlays[S.PinnedPair].MarkIndex].Name, *R.PairPlays[S.PinnedPair].BeatName, Step, R.PairPlays[S.PinnedPair].LeaderPlayStep);
		}
		S.PinnedPair = INDEX_NONE;
	}
	// (Doc 95 C4a: a paired clip waiting to start or owning the root holds its queue entry - its hand-back ends it; both are INDEX_NONE on
	// every run without one.)
	// (Doc 95 "As built (no wait at contact)": an attacker about to leave its departure stop may stand a run-time departure hold first -
	// BeginPairDepartureHold, false at once on every run without an attacker pair.)
	if (S.ActiveActionMark != INDEX_NONE && S.PendingPair == INDEX_NONE && S.ActivePair == INDEX_NONE && S.PinnedPair == INDEX_NONE && !Driver->IsPerformingStandingAction()
		&& !ContinueMarkQueue(R, RunIndex, S, Actor, Driver, Step) && !BeginPairDepartureHold(R, S, Driver, S.ActiveActionMark, Step))
	{
		S.MarkLeaveStep[S.ActiveActionMark] = Step;
		if (S.ActiveActionMark == R.Marks.Num() - 1)
		{
			S.bGoalDone = true;
		}
		// Doc 95 "As built (beats after a get-up)": the beats after the get-up have all played - the victim holds here to the end of the take.
		if (const int32 After = AfterGetUpPairOn(R, S, S.ActiveActionMark); After != INDEX_NONE)
		{
			S.PairRuns[After].bAfterDone = true;
			S.PairRuns[After].AfterEndStep = Step;
			S.AfterGetUpPair = INDEX_NONE;
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs PAIR AFTER GETUP END %s: the beats after the get-up played (%.3fs) | feet %s yaw %.3fdeg | holds here to the end of the take"),
					Step * R.Dt, *R.Marks[S.ActiveActionMark].Name, (Step - S.PairRuns[After].AfterStartStep) * R.Dt, *Driver->GetFeetLocation().ToString(),
					Actor->GetActorRotation().Yaw);
			}
		}
		if (S.bCaptureFrames)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: standing action complete"), Step * R.Dt, *R.Marks[S.ActiveActionMark].Name);
		}
		LogRouteMarkLeft(R, S, S.ActiveActionMark, Step, Actor); // Route only (returns at once on a GenAnim run)
		S.ActiveActionMark = INDEX_NONE;
		S.ActiveQueueEntry = INDEX_NONE;
	}

	// ---- PER-LEG CRUISE + FORCED GAIT (RecordPathSpike's rule, generalised): the speed/gait of the leg INTO the driven
	// point being walked toward; arc samples map to their corner, so the switch lands after the arc.
	// (Slice X5: skipped while a traversal clip owns the root; after its hand-back the follower walks the re-requested rest of the path,
	// whose index i is driven point i + PathIndexOffset. Both are 0 / unset on every run without a traversal.)
	// (Doc 103: from the step after the departure - R.DepartStep is 0 on every run without a pre-shot start, so this is "Step > 0" there.)
	if (Step > R.DepartStep && PathFollow->GetStatus() == EPathFollowingStatus::Moving && S.ActiveTraversal == INDEX_NONE)
	{
		const int32 Next = static_cast<int32>(PathFollow->GetNextPathIndex()) + S.PathIndexOffset;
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
			// ROUTE-BAKER/10 - A JUMP'S RUN-UP (Route runs with a run-up jump ahead only; a GenAnim run has no traversals): the two lines
			// above already drive it - the solver gave the driven points after the speed-up start the run-up's top speed and gait
			// (UTheatreNavDriverComponent::MaxSpeedCmS is the per-drive top speed; the forced gait gives the integrator that gait's start
			// accel). Here only: note and log the first step of it.
			if (R.Kind == ETakeKind::Route && R.Traversals.IsValidIndex(S.NextTraversal) && S.TraversalRuns.IsValidIndex(S.NextTraversal))
			{
				const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[S.NextTraversal];
				FSimRun::FTraversalRun& TR = S.TraversalRuns[S.NextTraversal];
				const int32 RunUpFrom = P.Piece.RunUpStartDrivenIndex;
				if (P.Item.Resolved.bJump && P.Item.Leg.RunUpSpeedCmS > 0.0 && TR.RunUpStartStep == INDEX_NONE
					&& Next > (RunUpFrom != INDEX_NONE ? RunUpFrom : P.Piece.TakeOffDrivenIndex - 1) && Next <= P.Piece.TakeOffDrivenIndex)
				{
					TR.RunUpStartStep = Step;
					TR.RunUpStartSpeedCmS = Driver->GetGroundSpeedCmS();
					TR.RunUpStartFeet = Driver->GetFeetLocation();
					if (S.bCaptureFrames)
					{
						UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs RUN-UP %s: %s to %.0f cm/s over the last %.0fcm to the take-off, from %.1f cm/s at %s | planned start t=%.3fs (%+.2f frames)"),
							Step * R.Dt, R.Marks.IsValidIndex(P.Item.Event.MarkIndex) ? *R.Marks[P.Item.Event.MarkIndex].Name : TEXT("?"),
							GaitName(Plan.DrivenLegGaitIndex[Next]), Plan.DrivenLegSpeedCmS[Next], P.Item.Leg.RunUpLengthCm, TR.RunUpStartSpeedCmS,
							*TR.RunUpStartFeet.ToString(), P.Piece.RunUpStartTimeSec, (Step * R.Dt - P.Piece.RunUpStartTimeSec) * R.Fps);
					}
				}
			}
			// ROUTE-BAKER/10 - THE RUN-OFF (lead 2026-10-23, "Run it off"; started at a run-up jump's touchdown, SimTraversalStep - never on a
			// GenAnim run). Overrides the two lines above while it lasts: the run-up gait, and a top speed on the curve
			// v(x)^2 = v_land^2 - 2 a x (x = walked since the touchdown, sampled one tick ahead like the stop ramp; a = the run-up gait's stop
			// decel), which the integrator tracks exactly (its own braking is far harder). The approach shaping below runs in that gait, so a
			// STOP / GOAL or a take-off inside the reach is met on its ramp at the same decel - the solver's model (PieceLegWalkTimeSec).
			// Ends (TheatreRouteJump::RunOffStep, the solver's Walk branches): as soon as the curve is at or under the leg's cruise - whatever
			// the ground speed, so a landing slower than the next leg's cruise is that leg's ordinary walk in its own gait at once - unless a
			// stop ramp / take-off cap binds below the curve (then down that ramp in the run-up gait until the arrival / hand-off ends it,
			// EndRunOffAtArrival / SimTraversalStep), or past the last driven point the solver let it reach.
			// ROUTE-BAKER/11 (lead: yes) - ACROSS A PASS INTO A SLOWER LEG: a section that ends at its leg's cruise with reach left goes
			// DORMANT, and resumes - a new curve from the speed it has, same decel, run-up gait - when the drive enters a later leg in the
			// reach whose cruise is lower (TheatreRouteJump::RunOffResumesOnLeg): the solver's per-walk model (each walk in the reach runs
			// off from its own start speed to its own cruise), never the old one-step brake to the slower leg's speed.
			if (S.RunOffTraversal != INDEX_NONE && S.TraversalRuns.IsValidIndex(S.RunOffTraversal) && S.bRunOffDormant)
			{
				FSimRun::FTraversalRun& RO = S.TraversalRuns[S.RunOffTraversal];
				const double LegCmS = Plan.DrivenLegSpeedCmS[Next];
				const double GroundCmS = Driver->GetGroundSpeedCmS();
				if (Next > S.RunOffEndDriven)
				{
					S.RunOffTraversal = INDEX_NONE; // past the reach: nothing more to run off (the record keeps the last section's end)
					S.bRunOffDormant = false;
				}
				else if (TheatreRouteJump::RunOffResumesOnLeg(S.RunOffSectionLeg, Leg, true, GroundCmS, LegCmS))
				{
					S.bRunOffDormant = false;
					S.RunOffSpeedCmS = GroundCmS;
					S.RunOffWalkedCm = 0.0;
					S.RunOffLastFeet = Driver->GetFeetLocation();
					S.bRunOffOnRamp = false;
					++RO.RunOffSections;
					RO.RunOffEndStep = INDEX_NONE;
					if (S.bCaptureFrames)
					{
						UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs RUN-OFF RESUMED (section %d): leg %d's %s at %.0f cm/s is slower than the %.1f cm/s it carries over the PASS - %s slowing at %.1f cm/s2 to it over %.0fcm unless a stop / take-off ramp meets it"),
							Step * R.Dt, RO.RunOffSections, Leg, GaitName(Plan.DrivenLegGaitIndex[Next]), LegCmS, GroundCmS,
							GaitName(static_cast<uint8>(FMath::Clamp(S.RunOffGaitIndex, 0, 2))), S.RunOffDecelCmS2,
							FMath::Max(0.0, (GroundCmS * GroundCmS - LegCmS * LegCmS) / (2.0 * S.RunOffDecelCmS2)));
					}
				}
				S.RunOffSectionLeg = Leg;
			}
			if (S.RunOffTraversal != INDEX_NONE && S.TraversalRuns.IsValidIndex(S.RunOffTraversal) && !S.bRunOffDormant)
			{
				FSimRun::FTraversalRun& RO = S.TraversalRuns[S.RunOffTraversal];
				S.RunOffSectionLeg = Leg;
				const FVector RunOffFeet = Driver->GetFeetLocation();
				S.RunOffWalkedCm += FVector::Dist2D(RunOffFeet, S.RunOffLastFeet);
				S.RunOffLastFeet = RunOffFeet;
				const double LegCmS = Plan.DrivenLegSpeedCmS[Next];
				const double GroundCmS = Driver->GetGroundSpeedCmS();
				const double AheadCm = S.RunOffWalkedCm + GroundCmS * R.Dt;
				const double CapCmS = FMath::Sqrt(FMath::Max(0.0, S.RunOffSpeedCmS * S.RunOffSpeedCmS - 2.0 * S.RunOffDecelCmS2 * AheadCm));
				TheatreRouteJump::FRunOffStepInput StepIn;
				StepIn.CapCmS = CapCmS;
				StepIn.LegCmS = LegCmS;
				StepIn.RampCmS = RunOffApproachRampCmS(R, S, Actor->GetActorLocation(), GroundCmS);
				StepIn.bOnRamp = S.bRunOffOnRamp;
				const TheatreRouteJump::FRunOffStepResult StepOut = TheatreRouteJump::RunOffStep(StepIn);
				S.bRunOffOnRamp = StepOut.bOnRamp;
				const TCHAR* EndHow = Next > S.RunOffEndDriven ? TEXT("past the run-off's reach")
					: StepOut.bEnd ? TEXT("at the leg's cruise") : nullptr;
				if (EndHow)
				{
					RO.RunOffEndStep = Step;
					RO.RunOffEndWalkedCm = S.RunOffWalkedCm;
					RO.RunOffEndSpeedCmS = GroundCmS;
					RO.RunOffEndHow = EndHow;
					S.bRunOffOnRamp = false;
					// Route-baker/11: at the cruise with reach left, the run-off waits (dormant) for a slower leg inside its reach; otherwise over.
					S.bRunOffDormant = StepOut.bEnd && Next <= S.RunOffEndDriven;
					if (!S.bRunOffDormant)
					{
						S.RunOffTraversal = INDEX_NONE;
					}
					if (S.bCaptureFrames)
					{
						UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs RUN-OFF END: %s, %.1fcm after the %s at %.1f cm/s - back to the leg's %s at %.0f cm/s%s"),
							Step * R.Dt, EndHow, S.RunOffWalkedCm, RO.RunOffSections > 1 ? TEXT("section's start") : TEXT("touchdown"), GroundCmS,
							GaitName(Plan.DrivenLegGaitIndex[Next]), LegCmS, S.bRunOffDormant ? TEXT(" (resumes if a slower leg follows inside its reach)") : TEXT(""));
					}
				}
				else
				{
					// (what the two lines above set: an arrival ending the run-off restores it - EndRunOffAtArrival)
					S.RunOffLegGaitIndex = Plan.DrivenLegGaitIndex[Next];
					S.RunOffLegSpeedCmS = LegCmS;
					Driver->MaxSpeedCmS = static_cast<float>(FMath::Max(LegCmS, CapCmS));
					Driver->SetForcedGaitIndex(S.RunOffGaitIndex);
				}
			}
		}
	}

	// ---- Doc 95 "As built (no wait at contact)": THE ARRIVAL CONTROL (ApplyPairArrivalTrim) - after the per-leg cruise above (it overrides
	// it on an attacker's walked last leg) and before the approach shaping (whose stop-ramp cap still ends the leg ON the mark). Never entered
	// on a run without a paired clip, so GenAnim and every other Route take drive exactly as before.
	if (R.PairPlays.Num() > 0 && Step > 0 && PathFollow->GetStatus() == EPathFollowingStatus::Moving && S.ActiveTraversal == INDEX_NONE)
	{
		const int32 TrimNext = static_cast<int32>(PathFollow->GetNextPathIndex()) + S.PathIndexOffset;
		if (Plan.DrivenSourceIndex.IsValidIndex(TrimNext))
		{
			ApplyPairArrivalTrim(R, S, Driver, Actor, Plan, TrimNext, LegForPathedIndex(S.Solve.MarkWaypointIndex, Plan.DrivenSourceIndex[TrimNext]), Step);
		}
	}

	// ---- Doc 103: TURN ON ARRIVAL (Route runs with an onArrival turn only; R.ArrivalTurns is empty on every other run). The next mark not
	// yet arrived at that turns on arrival: from its window start (planned arrival - lead) the body faces travel + an offset growing on the
	// plan's clock, sampled one tick ahead like the stop ramp (it is integrated during the next tick). Cleared once that mark has arrived:
	// its standing turn then turns the rest from the live yaw onto the same facing (TheatreRouteTiming::BuildPlaySteps).
	if (R.ArrivalTurns.Num() > 0)
	{
		double OffsetDeg = 0.0;
		const FTheatreGenAnimBakeRun::FArrivalTurn* Active = nullptr;
		for (const FTheatreGenAnimBakeRun::FArrivalTurn& T : R.ArrivalTurns)
		{
			if (S.MarkFireStep.IsValidIndex(T.MarkIndex) && S.MarkFireStep[T.MarkIndex] == INDEX_NONE)
			{
				Active = &T;
				break;
			}
		}
		if (Active && !S.bPathFinished && !Driver->IsPerformingStandingAction() && S.ActiveTraversal == INDEX_NONE)
		{
			OffsetDeg = TheatreRouteInStride::ArrivalTurnOffsetDeg(Active->TotalTurnDeg, Active->TurnSec, Active->LeadSec, (Step + 1) * R.Dt - Active->WindowStartSec);
		}
		if (S.bCaptureFrames && OffsetDeg != 0.0 && Driver->GetFacingOffsetFromTravelDeg() == 0.0f)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs TURN ON ARRIVAL %s: the body starts turning off its travel heading (%+.1f deg by the arrival, planned t=%.3fs)"),
				Step * R.Dt, *R.Marks[Active->MarkIndex].Name, Active->TotalTurnDeg * FMath::Min(Active->LeadSec, Active->TurnSec) / Active->TurnSec,
				Active->WindowStartSec + Active->LeadSec);
		}
		else if (S.bCaptureFrames && OffsetDeg == 0.0 && Driver->GetFacingOffsetFromTravelDeg() != 0.0f)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs TURN ON ARRIVAL: offset %+.1f deg released (arrived) | yaw %.3fdeg"),
				Step * R.Dt, Driver->GetFacingOffsetFromTravelDeg(), Actor->GetActorRotation().Yaw);
		}
		Driver->SetFacingOffsetFromTravelDeg(static_cast<float>(OffsetDeg));
	}

	// ---- APPROACH SHAPING + VIA-MARK ACTIONS (TheatreNavGroup PumpAuthoredActions, mirrored).
	if (!S.bPathFinished && !Driver->IsPerformingStandingAction() && S.ActiveTraversal == INDEX_NONE)
	{
		const int32 LastIndex = Plan.DrivenActions.Num() - 1;
		while (S.NextActionIndex < LastIndex && Plan.DrivenActions[S.NextActionIndex].IsNoOp())
		{
			++S.NextActionIndex;
		}
		// Theatre.Nav.Group.MarkApproachDecelCmS2 > 0 was refused at StartBake, so this is always the gait's measured stop decel.
		const double DecelCmS2 = FMath::Max(1.0, static_cast<double>(Driver->GetGaitStopDecelCmS2()));
		// Slice X5: a take-off ahead of the next stop is NOT a stop - the character arrives there moving, at the clip's entry speed (the
		// solver's model: decelerate to it from the leg's cruise, never below it). No stop ramp is published for it (the trajectory
		// predictor would play a stop) and the next real stop's ramp waits until the clip has handed back. Never true without a traversal.
		const int32 TakeOffAhead = R.Traversals.IsValidIndex(S.NextTraversal) ? R.Traversals[S.NextTraversal].Piece.TakeOffDrivenIndex : INDEX_NONE;
		if (TakeOffAhead != INDEX_NONE && S.NextActionIndex > TakeOffAhead && Planned.IsValidIndex(TakeOffAhead))
		{
			const double EntryCmS = R.Traversals[S.NextTraversal].Item.Resolved.EntrySpeedCmS;
			const double ToTakeOffCm = FVector::Dist2D(Actor->GetActorLocation(), Planned[TakeOffAhead]);
			// v = sqrt(v_entry^2 + 2 a d), sampled one tick ahead like the stop ramp below; a cap at or above the cruise changes nothing.
			const double CapCmS = FMath::Sqrt(EntryCmS * EntryCmS + 2.0 * DecelCmS2 * FMath::Max(0.0, ToTakeOffCm - Driver->GetGroundSpeedCmS() * R.Dt));
			Driver->ClearApproachStop();
			Driver->SetApproachSpeedLimitCmS(static_cast<float>(CapCmS));
		}
		else if (S.NextActionIndex >= LastIndex)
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
			// THE STOP RAMP ENDS ON THE MARK, the solver's own model (SolveTrapezoidTimeSec: decelerate at the gait's stop decel to
			// V1 = 0 AT the mark), not GViaArrivalCm short of it. The old ramp (arrival = GViaArrivalCm) reached zero 5 cm short:
			// the character arrived there at ~4.5 cm/s, the stall test fired, and the driver's settle glide (TickSettleToStop,
			// constant-decel landing a = v^2 / 2d) then took 2 d / v = ~2.3 s to cover the last 5 cm - measured 2026-10-12: GenAnim
			// m004 +43 frames, Route m002 +46 frames, stop held 5.57 s of a planned 3.5 s. Ending the ramp on the mark makes the
			// GViaArrivalCm radius fire at ~sqrt(2 a 5) = 27 cm/s; the same glide then lands with a = v^2 / 2d = the ramp's own decel,
			// in the solver's time. The goal ramp below the if is untouched (its arrival is already 0).
			//
			// SAMPLED ONE TICK AHEAD: this cap is set in the post-tick and integrated during the NEXT tick, when the character is
			// ~v dt closer. Sampling it at the current distance runs every step slightly fast (v = sqrt(v_ideal^2 + 2 a v dt)) and
			// arrives ~1.3 frames before the prediction on the gate take; at the distance it is applied at it tracks the continuous
			// ramp (~0.3 frames). Both measured on the gate's recorded approach (simulated from its recorded per-step CSV, 2026-10-13).
			Driver->SetApproachStop(Target, static_cast<float>(DecelCmS2), 0.0f, 0.0f);
			Driver->SetApproachSpeedLimitCmS(Driver->GetApproachStopSpeedCap(FMath::Max(0.0, DistCm - SpeedCmS * R.Dt)));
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
				if (S.bCaptureFrames)
				{
					// [creep-probe] 2026-10-13, one line per STOP on run 0: where the arrival radius fired. After the stop-ramp fix this
					// should read ~5 cm out at ~25-30 cm/s, gliding 1, and the mark's measured arrive within ~1 frame of its prediction.
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    [creep-probe] t=%.3fs mark %s: arrival radius fired %.2fcm out at %.2fcm/s (gliding onto the mark %d)"),
						Step * R.Dt, *R.Marks[MarkIndex].Name, DistCm, SpeedCmS, Driver->IsSettlingOntoMark() ? 1 : 0);
				}
				if (!ArriveAndBeginMarkQueue(R, RunIndex, S, Actor, Driver, MarkIndex, Plan.DrivenActions[ActionIndex], TravelDirectionInto(Planned, ActionIndex), Step, false)
					&& !BeginPairDepartureHold(R, S, Driver, MarkIndex, Step)) // doc 95: false at once without an attacker pair
				{
					S.MarkLeaveStep[MarkIndex] = Step;
					LogRouteMarkLeft(R, S, MarkIndex, Step, Actor); // Route only (returns at once on a GenAnim run)
				}
			}
		}
	}

	// ---- Slice X5: TRAVERSALS - the hand-off at a take-off, the hand-back at the landing, who extracts next tick, the pawn seam (the
	// spike's phase logic -> NoteRootMotionInstance -> seam order). Returns at once on every run without a traversal.
	if (!SimTraversalStep(RunIndex, Step, OutAbortReason))
	{
		return false;
	}
	// ---- Doc 95 C4a: PAIRED CLIPS - the start of a dispatched takedown clip, its notifies, its hand-back, its seam. Returns at once on every
	// run without one (GenAnim, and every Route take without a paired beat).
	if (!SimPairedStep(R, S, Parts, Step, OutAbortReason))
	{
		return false;
	}
	// ---- Fall v1: the fall's ragdoll start (and the pose snapshots before it). Returns at once on every run without a fall.
	if (!SimFallStep(R, S, Parts, Step, OutAbortReason))
	{
		return false;
	}
	// ---- sitOn S3: the bench clip's start, its warp landing, the seated idle loop. Returns at once on every run without a sit.
	if (!SimSitStep(R, S, Parts, Step, OutAbortReason))
	{
		return false;
	}
	// ---- Doc 95 "As built (beats after a get-up)": the beats after a victim's get-up begin on the step it ended. At once on every other run.
	if (!SimPairAfterGetUpStep(R, RunIndex, S, Parts, Step, OutAbortReason))
	{
		return false;
	}

	// ---- SETTLE: after the GOAL action completes, ground speed < 0.5 cm/s for 0.5 s; end on the next stage frame.
	// Doc 95 "As built (get-up)": while a victim's get-up is OWED (the ragdoll started, the get-up has not ended or been refused) the run does
	// not settle, so the post-roll records the whole get-up when the range allows. False on every other run: their settle is unchanged.
	const bool bGetUpOwed = PairGetUpOwed(R, S);
	if (S.bGoalDone)
	{
		S.StillSteps = (!bGetUpOwed && Driver->GetGroundSpeedCmS() < GSettleSpeedCmS) ? S.StillSteps + 1 : 0;
		if (S.SettleStartStep == INDEX_NONE && S.StillSteps >= R.SettleSteps)
		{
			S.SettleStartStep = Step - R.SettleSteps + 1;
			S.SettleEndStep = ((Step + GSubsteps - 1) / GSubsteps) * GSubsteps;
		}
	}
	// B3: the range turns the settle end into the run's end. Legacy: EndStep == SettleEndStep, the pre-B3 value (so the
	// gate bake is unchanged). Extended: max(settle end, last + 5 s) - or, for a walk-on, last + 5 s with no settle (Q11).
	S.EndStep = R.Range.ResolveEndStep(R.RangeSteps, S.SettleEndStep, R.bWalkOn);
	if (S.EndStep != INDEX_NONE && Step >= S.EndStep)
	{
		bOutDone = true;
		return true;
	}

	// ---- HARD CAP (simulated time) + progress.
	const double SimSeconds = Step * R.Dt;
	if (R.bLegacyRange)
	{
		if (SimSeconds > R.HardCapSeconds)
		{
			OutAbortReason = FString::Printf(TEXT("hard cap: %.2fs simulated > 2 x predicted %.2fs + 10s without settling (goal done %d, speed %.2f cm/s)."),
				SimSeconds, R.PredictedSeconds, S.bGoalDone ? 1 : 0, Driver->GetGroundSpeedCmS());
			return false;
		}
	}
	else if (R.Range.HardCapReached(R.RangeSteps, Step))
	{
		// 73-A1: reaching last + 15 s ENDS the sim and keeps the samples (a take warning, not an abort) - but only when the
		// character got to its GOAL. A take cut off mid-route would skip the director's remaining marks: MeasureMarks refuses
		// that later anyway ("the authored stop was never reached"), so refuse it here, with the cause.
		if (!S.bGoalDone && R.Kind == ETakeKind::Route)
		{
			// Lead ruling (2026-10-12): "i prefer the take to be cut off mid route". A Route take ends HERE and is still written:
			// outcome cutOff, the marks / beats it never reached carry no times (record_route_bake's reached-prefix rule). The
			// GenAnim adapter keeps its abort below (its record has no "not reached" yet).
			S.bCutOff = true;
			S.CutOffStep = Step;
			S.CutOffNextPathIndex = static_cast<int32>(PathFollow->GetNextPathIndex()) + S.PathIndexOffset;
			if (S.ActiveTraversal != INDEX_NONE)
			{
				// Slice X5: cut off INSIDE a clip - the follower is not driving; the clip has passed its straddled obstacle mark once the
				// hand is on the ledge (the solver's crossing time), never the landing.
				const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[S.ActiveTraversal];
				const int32 HandOff = S.TraversalRuns[S.ActiveTraversal].HandOffStep;
				const bool bOverLedge = HandOff != INDEX_NONE && (Step - HandOff) * R.Dt >= P.Piece.CrossingTimeSec - P.Piece.TakeOffTimeSec;
				S.CutOffNextPathIndex = bOverLedge ? P.Piece.LandingDrivenIndex : P.Piece.TakeOffDrivenIndex + 1;
			}
			if (S.bCaptureFrames)
			{
				const FString CutWarning = FString::Printf(TEXT("hard cap: the take was CUT OFF mid-route at t=%.2fs (last frame + %.0fs) - the character had not finished its route (speed %.2f cm/s, predicted take %.2fs); unreached marks and beats carry no times"),
					SimSeconds, R.Range.HardCapAfterLastSeconds, Driver->GetGroundSpeedCmS(), R.PredictedSeconds);
				R.Warnings.AddUnique(CutWarning);
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  warning: %s"), *CutWarning);
			}
			bOutDone = true;
			return true;
		}
		if (!S.bGoalDone)
		{
			OutAbortReason = FString::Printf(TEXT("hard cap: %.2fs simulated = last frame + %.0fs and the character has not finished its route (goal done 0, speed %.2f cm/s, predicted take %.2fs) - the take would skip authored marks. Shorten the route or lengthen the shot."),
				SimSeconds, R.Range.HardCapAfterLastSeconds, Driver->GetGroundSpeedCmS(), R.PredictedSeconds);
			return false;
		}
		if (bGetUpOwed)
		{
			// Doc 95 "As built (get-up)": the range cap cut the get-up - what fits is recorded (the cutOff rule: written, warned). Every mark
			// and beat was reached (the takedown is the last beat), so the outcome stays "complete"; MY call, doc 95.
			FSimRun::FPairRun& GetUpRun = S.PairRuns[S.RagdollPair];
			const int32 CutMark = R.PairPlays[S.RagdollPair].MarkIndex;
			if (GetUpRun.bAfterStarted && !GetUpRun.bAfterDone && S.MarkLeaveStep.IsValidIndex(CutMark))
			{
				// Doc 95 "As built (beats after a get-up)": cut inside them - the last one ends here in the record (never before it began).
				S.MarkLeaveStep[CutMark] = Step;
			}
			const FString GetUpCut = FString::Printf(TEXT("mark %s: the range cap (last frame + %.0fs, t=%.2fs) cut the victim's get-up off - %s; the take is recorded up to there"),
				*R.Marks[CutMark].Name, R.Range.HardCapAfterLastSeconds, SimSeconds,
				GetUpRun.bAfterStarted ? TEXT("it was still playing the beats after the get-up") : GetUpRun.bGetUpExited ? TEXT("it was still getting up")
				: TEXT("its ragdoll had not come to rest yet"));
			R.Warnings.AddUnique(GetUpCut);
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  warning: PAIR GETUP CUT OFF: %s"), *GetUpCut);
			}
		}
		else if (S.bCaptureFrames)
		{
			const FString CapWarning = FString::Printf(TEXT("hard cap: the take did not settle by last frame + %.0fs (t=%.2fs, speed %.2f cm/s) - the sim ended there; the trailing motion is cut off"),
				R.Range.HardCapAfterLastSeconds, SimSeconds, Driver->GetGroundSpeedCmS());
			R.Warnings.AddUnique(CapWarning);
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  warning: %s"), *CapWarning);
		}
		bOutDone = true;
		return true;
	}
	const int32 StepsPerSecond = FMath::RoundToInt(1.0 / R.Dt);
	if (Step > 0 && Step % StepsPerSecond == 0)
	{
		const float RunShare = 0.8f / R.NumRuns;
		// B3: the progress span is the longer of the legacy estimate and the extended range's minimum end (identical under the legacy range).
		const double ProgressSpanSeconds = R.RangeSteps.MinEndStep != INDEX_NONE ? FMath::Max(R.PredictedSeconds + GSettleSeconds + 0.5, R.RangeSteps.MinEndStep * R.Dt) : R.PredictedSeconds + GSettleSeconds + 0.5;
		const float Fraction = 0.05f + RunShare * RunIndex + RunShare * FMath::Clamp(static_cast<float>(SimSeconds / ProgressSpanSeconds), 0.0f, 0.99f);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  [run %d] t=%.0fs leg %d %s speed %.1f cm/s | off-dt %d | %.1fs wall"),
			RunIndex, SimSeconds, S.LastLeg, GaitName(Driver->GetGaitIndex()), Driver->GetGroundSpeedCmS(), SimTrack(R, RunIndex).OffDt.Count,
			FPlatformTime::Seconds() - SimTrack(R, RunIndex).WallStart);
		BroadcastProgress(R.TakePath, Fraction, RunIndex == 0 ? NSLOCTEXT("TheatreGenAnimBaker", "Simulating", "Simulating")
			: NSLOCTEXT("TheatreGenAnimBaker", "Determinism", "Determinism re-run"));
	}
	return true;
}

namespace TheatreGenAnimBakerPrivate
{
	/** Slice X5: the clip has blended in once its slot weight reaches this (the spike's GP1Weight, TheatreMontageSpike.cpp) - then the
	 *  approach velocity the driver still holds is cleared, so the graph under the clip settles; since route-baker/9 the hand-back then seeds
	 *  the walk on with the clip's exit speed (WalkOnFromHandBack), never the pre-clip approach velocity. */
	static constexpr float GTraversalBlendedInWeight = 0.99f;

	/** Route-baker/9 (relayed lead ruling 2026-10-14, "ease it up now"): a root a clip hands back more than GDescentGroundCm under the
	 *  stage ground is eased up over this long (rounded to whole sim steps: 7 at 72 Hz). TWO-WAY DEFAULT: the driver has no upward
	 *  correction rate to reuse (upward is immediate; its downward GroundSnapDownRateCmS 900 cm/s would lift 4.7 cm inside ONE step). */
	static constexpr double GBuriedHandBackEaseSeconds = 0.1;

	/** 2026-11-11 (decision 5c, "warn > 2 cm, as jumps do"): every clip traversal's hand-back (a vault-then-drop's touchdown) further than
	 *  this, 3D, from its planned landing is a take warning. TWO-WAY DEFAULT: the 2 cm the hand-back logs already compared against
	 *  (GDescentGroundCm / the route-baker/9 "landed 2.01 cm from plan" evidence); the jump's own gate stays 1 cm.
	 *  2026-11-11: raised to 3 cm after the first bake - mantles landing 2.00 / 2.01 cm from plan warned at the line (normal clip drift
	 *  is 1-5 cm); a 5 cm vault still warns. Log + warning only (no record / fingerprint depends on it). */
	static constexpr double GClipLandingCheckCm = 3.0;

	/** Doc 91 step 5b: the horizontal direction a traversal crosses in - the crossing's for a clip, take-off -> landing for a jump. */
	static FVector TraversalDirection(const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P)
	{
		if (P.Item.Resolved.bJump)
		{
			const TheatreRouteJump::FJumpLegResult& J = P.Item.Resolved.Jump;
			return FVector(J.Landing.X - J.TakeOff.X, J.Landing.Y - J.TakeOff.Y, 0.0).GetSafeNormal();
		}
		return P.Item.Resolved.Geometry.CrossDirection.GetSafeNormal2D();
	}

	/** Doc 91 step 5b: "arrives at the landing, N cm past the mark" - the crossing's sentence for a clip, the jump's numbers for a jump. */
	static FString TraversalArrivalText(const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P)
	{
		if (P.Item.Resolved.bJump)
		{
			return FString::Printf(TEXT("arrives at the jump's landing, %.0f cm past the mark"), P.Item.Resolved.Jump.LandingPastMarkCm);
		}
		return TheatreRouteCrossing::DescribeTopArrival(P.Item.Resolved.Crossing.Arrival);
	}

	static const TCHAR* HandBackName(TheatreRouteMontage::EHandBack H)
	{
		switch (H)
		{
		case TheatreRouteMontage::EHandBack::SelfStopped:  return TEXT("grounded, self-stopped");
		case TheatreRouteMontage::EHandBack::HoldGrounded: return TEXT("grounded after the hold");
		case TheatreRouteMontage::EHandBack::StopperFired: return TEXT("grounded, the stopper fired");
		case TheatreRouteMontage::EHandBack::NoDescent:    return TEXT("the clip stopped, no descent");
		default:                                           return TEXT("kept");
		}
	}
}

bool UTheatreGenAnimBaker::SimTraversalStep(int32 RunIndex, int32 Step, FString& OutAbortReason)
{
	namespace TRM = TheatreRouteMontage;
	if (!Run.IsValid() || Run->Kind != ETakeKind::Route || Run->Traversals.Num() == 0)
	{
		return true; // every run without a traversal: nothing here, ever
	}
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	FProxyTickParts Parts;
	UAnimInstance* Anim = ResolveProxyTickParts(SimTrack(R, RunIndex), Parts) ? Parts.Skel->GetAnimInstance() : nullptr;
	UTheatreRouteMontageWarpAdapter* Adapter = S.Adapter.Get();
	UMotionWarpingComponent* MW = Parts.Actor ? Parts.Actor->FindComponentByClass<UMotionWarpingComponent>() : nullptr;
	if (!Anim || !Adapter || !MW)
	{
		OutAbortReason = FString::Printf(TEXT("traversal: the proxy's %s went away mid-bake."), !Anim ? TEXT("anim instance") : !Adapter ? TEXT("warp adapter") : TEXT("motion warping component"));
		return false;
	}
	ATheatreCharacterProxy* Actor = Parts.Actor;
	UTheatreNavDriverComponent* Driver = Parts.Driver;
	const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
	const TArray<FVector>& Planned = Plan.DrivenPoints;

	// ---- Step 0: each traversal's warp targets with THIS proxy's engine warp-point offsets (the anim instance's required bones decide
	// whether a Bone window warps its bone or the root - TheatreRouteMontage::ComputeRootTargets refuses the latter).
	// (Doc 103: on the take's first step - its departure step under a pre-shot start, 0 otherwise.)
	if (Step == R.DepartStep)
	{
		for (int32 T = 0; T < R.Traversals.Num(); ++T)
		{
			if (R.Traversals[T].Item.Resolved.bJump)
			{
				continue; // doc 91 step 5b: a jump warps nothing
			}
			FSimRun::FTraversalRun& TR = S.TraversalRuns[T];
			TR.Targets = R.Traversals[T].Targets;
			FString TargetError;
			if (!TRM::ComputeRootTargets(*Adapter, *Parts.Skel, R.Traversals[T].Facts, TR.Targets, TargetError))
			{
				OutAbortReason = FString::Printf(TEXT("traversal at mark %s: %s"), *R.Marks[R.Traversals[T].Item.Event.MarkIndex].Name, *TargetError);
				return false;
			}
		}
	}

	if (FlightOwnsRoot(R, S))
	{
		// ---- Doc 91 step 5b: A JUMP OWNS THE ROOT (SimSample stepped it before the root was recorded). On its touchdown step - the
		// owner has handed the root back to the driver WITHOUT a velocity reset - the shared walk-on runs, as after a clip.
		// (2026-11-11: also a vault-then-drop's FALL after its clip let go - same owner, touchdown, 1 cm gate, pulse and walk-on; the
		// walk-on seeds the fall's horizontal speed, as after any clip, since the driver was zeroed under the clip. No run-off: 0 decel.)
		const int32 HandBackIndex = S.ActiveTraversal;
		const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[HandBackIndex];
		FSimRun::FTraversalRun& TR = S.TraversalRuns[HandBackIndex];
		if (TR.bJumpLanded)
		{
			S.ActiveTraversal = INDEX_NONE;
			TR.HandBackStep = Step;
			TR.HandBackFeet = Driver->GetFeetLocation();
			TR.HandBackHow = TEXT("touchdown");
			const double TouchdownFrames = (Step * R.Dt - P.Piece.LandingTimeSec) * R.Fps;
			const bool bLandingGate = TR.JumpLandingErrorCm <= 1.0;
			const FString Flown = FlightClassName(P); // "jump" | "drop" (as before) | "vault-then-drop" (2026-11-11)
			TR.bVaultDropFlying = false; // the fall is over (a no-op for a jump)
			if (S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs JUMP TOUCHDOWN %s: %s at %s | landing error %.3fcm vs plan (gate 1 cm: %s) | touchdown %+.2f frames vs the preview (planned %.3fs) | touchdown vz %.1f cm/s | contact steps %d (max %.2fcm), ground misses %d"),
					Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, *Flown, *TR.JumpTouchdownFeet.ToString(), TR.JumpLandingErrorCm,
					bLandingGate ? TEXT("PASS") : TEXT("FAIL"), TouchdownFrames, P.Piece.LandingTimeSec, TR.JumpTouchdownVzCmS, TR.JumpContactSteps, TR.JumpMaxContactCm,
					TR.JumpGroundMisses);
				if (!bLandingGate)
				{
					R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the %s landed %.2fcm from its planned landing (gate 1 cm)"), *R.Marks[P.Item.Event.MarkIndex].Name,
						*Flown, TR.JumpLandingErrorCm));
				}
				if (TR.JumpContactSteps > 0)
				{
					R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the %s's feet went under the stage ground on %d step(s) of the flight (max %.2fcm) - the plan and the stage disagree (a lip, a moved prop)"),
						*R.Marks[P.Item.Event.MarkIndex].Name, *Flown, TR.JumpContactSteps, TR.JumpMaxContactCm));
				}
			}
			if (!WalkOnFromHandBack(RunIndex, Step, HandBackIndex, Actor, Driver, OutAbortReason))
			{
				return false;
			}
			// ROUTE-BAKER/10 - THE RUN-OFF STARTS (lead 2026-10-23, "Run it off"): a run-up jump touched down at its run-up speed (the owner
			// hands back without a velocity reset). Unless it landed ON the GOAL or a STOP that is arrived at the landing (its beats begin
			// standing - nothing to run off), the walk on keeps the run-up gait and slows at its stop decel to the leg's cruise (SimStep's
			// RUN-OFF block every step from the next). This step: the walk-on just set the leg's speed / gait - the run-off's instead.
			const TheatreGenAnimSolver::FSolveResult& RunOffPlan = S.Solve.Solved;
			if (P.Item.Leg.RunOffDecelCmS2 > 0.0 && P.Piece.RunOffEndDrivenIndex != INDEX_NONE && !S.bGoalDone && S.ActiveActionMark == INDEX_NONE
				&& !S.bPathFinished)
			{
				S.RunOffTraversal = HandBackIndex;
				S.RunOffSpeedCmS = P.Item.Leg.ExitSpeedCmS;
				S.RunOffDecelCmS2 = P.Item.Leg.RunOffDecelCmS2;
				S.RunOffGaitIndex = P.Item.Leg.RunOffGaitIndex;
				S.RunOffWalkedCm = 0.0;
				S.RunOffEndDriven = P.Piece.RunOffEndDrivenIndex;
				S.RunOffLastFeet = Driver->GetFeetLocation();
				S.bRunOffOnRamp = false;
				S.RunOffLegGaitIndex = Driver->GetForcedGaitIndex(); // what WalkOnFromHandBack just set: the leg's gait / cruise
				S.bRunOffDormant = false;
				S.RunOffSectionLeg = S.LastLeg;
				TR.RunOffStartStep = Step;
				TR.RunOffSections = 1;
				const double LegCmS = static_cast<double>(Driver->MaxSpeedCmS); // what WalkOnFromHandBack just set: the leg's cruise
				S.RunOffLegSpeedCmS = LegCmS;
				const double CapCmS = FMath::Sqrt(FMath::Max(0.0, S.RunOffSpeedCmS * S.RunOffSpeedCmS - 2.0 * S.RunOffDecelCmS2 * Driver->GetGroundSpeedCmS() * R.Dt));
				// The end rule from this very step (TheatreRouteJump::RunOffStep): a landing at or under the leg's cruise with no ramp binding
				// is no run-off at all in the solver - the walk-on's own leg speed / gait stand, and the run-off is logged as ended here.
				TheatreRouteJump::FRunOffStepInput StepIn;
				StepIn.CapCmS = CapCmS;
				StepIn.LegCmS = LegCmS;
				StepIn.RampCmS = RunOffApproachRampCmS(R, S, Actor->GetActorLocation(), Driver->GetGroundSpeedCmS());
				const TheatreRouteJump::FRunOffStepResult StepOut = TheatreRouteJump::RunOffStep(StepIn);
				S.bRunOffOnRamp = StepOut.bOnRamp;
				if (StepOut.bEnd)
				{
					TR.RunOffEndStep = Step;
					TR.RunOffEndWalkedCm = 0.0;
					TR.RunOffEndSpeedCmS = Driver->GetGroundSpeedCmS();
					TR.RunOffEndHow = TEXT("at the touchdown (landed at or under the leg's cruise)");
					S.bRunOffOnRamp = false;
					// Route-baker/11: dormant, not over - a slower leg after a PASS inside the reach still runs off (the solver's walk does).
					S.bRunOffDormant = true;
				}
				else
				{
					Driver->MaxSpeedCmS = static_cast<float>(FMath::Max(LegCmS, CapCmS));
					Driver->SetForcedGaitIndex(S.RunOffGaitIndex);
				}
				if (S.bCaptureFrames && StepOut.bEnd)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs RUN-OFF %s: none - landed at %.1f cm/s (planned %.1f), at or under the leg's %.0f cm/s: the leg's own gait from here"),
						Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, Driver->GetGroundSpeedCmS(), S.RunOffSpeedCmS, LegCmS);
				}
				else if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs RUN-OFF %s: from %.1f cm/s (planned landing speed %.1f) at %s, %s slowing at %.1f cm/s2 to the leg's %.0f cm/s over %.0fcm unless a stop / take-off ramp meets it (reach: driven point %d of %d)"),
						Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, Driver->GetGroundSpeedCmS(), S.RunOffSpeedCmS, *S.RunOffLastFeet.ToString(),
						GaitName(static_cast<uint8>(FMath::Clamp(S.RunOffGaitIndex, 0, 2))), S.RunOffDecelCmS2, LegCmS,
						FMath::Max(0.0, (S.RunOffSpeedCmS * S.RunOffSpeedCmS - LegCmS * LegCmS) / (2.0 * S.RunOffDecelCmS2)), S.RunOffEndDriven, RunOffPlan.DrivenPoints.Num());
				}
			}
		}
	}
	else if (S.ActiveTraversal != INDEX_NONE)
	{
		// ---- A CLIP OWNS THE ROOT. Once it has blended in, the walk velocity the driver still holds is cleared (it would resume at it).
		const int32 HandBackIndex = S.ActiveTraversal;
		const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[S.ActiveTraversal];
		FSimRun::FTraversalRun& TR = S.TraversalRuns[S.ActiveTraversal];
		if (!S.bDriverZeroed && Anim->GetSlotMontageGlobalWeight(TheatreBeatClips::SlotName()) >= GTraversalBlendedInWeight)
		{
			Driver->StopMovementImmediately(); // also aborts the follower's move - ignored (bIgnorePathFinished)
			S.bDriverZeroed = true;
		}
		if (IsVaultDropPlay(P))
		{
			// ---- 2026-11-11 VAULT-THEN-DROP: the clip plays its track (its stopper held as airborne - SetForceAirborne at the hand-off)
			// to C, the PLANNED step hand-off + ClipSteps, then hands the root to the FALL - never EvaluateHandBack's descent / NoDescent
			// rules, which read a deep drop as "not airborne" and walked the character on air.
			if (!VaultDropToFall(RunIndex, Step, Anim, Actor, Driver, OutAbortReason))
			{
				return false;
			}
		}
		else
		{
			// ---- HAND-BACK: the clip stopped being active (its stopper - the climb-top early stop -, or its own blend-out), unless it stopped
			// airborne: then the consumer's descent keeps the root until it is grounded (the vault touchdown rule). The spike's DescentHandBack.
			float SelfStopBlend = 0.0f;
			const TRM::EHandBack H = S.Consumer.EvaluateHandBack(*Anim, P.Facts, S.bAppliedThisStep ? S.Applied.AppliedSrc : nullptr,
				S.bAppliedThisStep ? S.Applied.AppliedCur : -1.0f, Parts.Skel->GetComponentLocation(), Step, SelfStopBlend);
			if (H == TRM::EHandBack::Keep || H == TRM::EHandBack::StillDescending || H == TRM::EHandBack::HoldStarted)
			{
				if (H == TRM::EHandBack::HoldStarted && S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs traversal %s: the clip stopped AIRBORNE (%+.2fcm over the ground) - the root follows its track until grounded"),
						Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, S.Consumer.Descent().OverCm);
				}
			}
			else
			{
				if (H != TRM::EHandBack::NoDescent)
				{
					S.Consumer.FinishDescent();
				}
				// RECLAIM (the spike's Reclaim): the kinematic source is dropped, the driver takes the transform back.
				S.Consumer.DropKinematicSource();
				S.Consumer.SetOwnsRoot(false);
				S.ActiveTraversal = INDEX_NONE;
				TRM::HandRootToDriver(*Driver, /*bStopMovement=*/!S.bDriverZeroed);
				S.bDriverZeroed = true;
				TR.HandBackStep = Step;
				TR.HandBackFeet = Driver->GetFeetLocation();
				TR.HandBackHow = HandBackName(H);
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs traversal %s: HAND-BACK (%s%s) at %s, %.2fcm from the planned landing %s"),
						Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, *TR.HandBackHow,
						H == TRM::EHandBack::SelfStopped ? *FString::Printf(TEXT(", blend-out %.3fs"), SelfStopBlend) : TEXT(""),
						*TR.HandBackFeet.ToString(), FVector::Dist(TR.HandBackFeet, P.Item.Resolved.Crossing.Landing), *P.Item.Resolved.Crossing.Landing.ToString());
				}
				// 2026-10-14 GUARD (the sc_02 sh002 hurdle handed back with the root 4.73 cm UNDER the stage ground, read as "no descent"):
				// the airborne test is one-sided (FRootMotionConsumer::UpdateDescentGround: OverCm > GDescentGroundCm), so a clip that leaves
				// the root buried is handed back as grounded, and the driver's ground probe would lift it in ONE step (upward corrections are
				// not rate-limited) - a visible pop. ROUTE-BAKER/9 (relayed lead ruling, "ease it up now"): eased up over GBuriedHandBackEaseSeconds
				// of driver ticks instead (UTheatreNavDriverComponent::EaseUpOntoGround - counted in ticks, so run 0 and the verify re-run agree).
				{
					const TRM::FDescentState& Ground = S.Consumer.Descent();
					if (Ground.bGroundHit && Ground.OverCm < -TRM::GDescentGroundCm)
					{
						const int32 EaseTicks = FMath::Max(1, FMath::RoundToInt32(GBuriedHandBackEaseSeconds / R.Dt));
						Driver->EaseUpOntoGround(-Ground.OverCm, EaseTicks);
						if (S.bCaptureFrames)
						{
							UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("    t=%.3fs traversal %s: HAND-BACK BURIED - the clip left the root %.2fcm UNDER the stage ground (ground Z %.3f, root Z %.3f); eased up over %d steps (%.3fs, %.3fcm per step)"),
								Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, -Ground.OverCm, Ground.GroundZ, TR.HandBackFeet.Z, EaseTicks, EaseTicks * R.Dt,
								-Ground.OverCm / EaseTicks);
						}
						R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the %s clip handed back with the root %.1f cm under the stage ground - eased back up over %.2f s"),
							*R.Marks[P.Item.Event.MarkIndex].Name, *P.Item.Event.Kind, -Ground.OverCm, EaseTicks * R.Dt));
					}
				}
				// Doc 91 step 5b: THE walk-on, shared with a jump's touchdown (WalkOnFromHandBack - the block that stood here, moved verbatim).
				if (!WalkOnFromHandBack(RunIndex, Step, HandBackIndex, Actor, Driver, OutAbortReason))
				{
					return false;
				}
			}
		}
	}
	else if (R.Traversals.IsValidIndex(S.NextTraversal) && !S.bPathFinished && !Driver->IsPerformingStandingAction())
	{
		// ---- HAND-OFF at the take-off: on the step whose remaining distance to the take-off, along the walk INTO it, is within half a
		// step of travel (the spike's PATH rule with the clip's hand-off distance already folded into the take-off point - the crossing
		// placed it there from the same clip), or once past it. Only while the follower walks the segment into it.
		const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[S.NextTraversal];
		const int32 TI = P.Piece.TakeOffDrivenIndex;
		const int32 NextPlanIndex = Parts.PathFollow ? static_cast<int32>(Parts.PathFollow->GetNextPathIndex()) + S.PathIndexOffset : INDEX_NONE;
		const FVector Feet = Driver->GetFeetLocation();
		const FVector Into = TravelDirectionInto(Planned, TI);
		const double AheadCm = FVector::DotProduct(FVector(Planned[TI].X - Feet.X, Planned[TI].Y - Feet.Y, 0.0), Into);
		// 2026-10-13: OR the follower has already moved on from the take-off (it calls a waypoint reached ~2 cm short - 5% of the
		// agent radius - or once past it) and the feet are no longer closing on it along the walk-in: a turn of more than 90 deg at
		// the take-off, or a stall on it. Before this, either left AheadCm frozen or growing and the hand-off never came (the sc_02
		// sh002 mantle: turned 1.99 cm short at step 431, then ran the whole take). On a straight or gently turning walk-in AheadCm
		// keeps shrinking after the follower moves on, so the half-step rule fires first, exactly as before (the stored vault).
		const bool bPassedByFollower = NextPlanIndex > TI && AheadCm >= S.TakeOffAheadPrevCm;
		S.TakeOffAheadPrevCm = NextPlanIndex >= TI ? AheadCm : TNumericLimits<double>::Max();
		S.ClosestToTakeOffCm = FMath::Min(S.ClosestToTakeOffCm, FVector::Dist2D(Feet, Planned[TI]));
		if (NextPlanIndex >= TI && (TRM::ReachedHandOff(AheadCm, 0.0, Driver->GetGroundSpeedCmS(), R.Dt) || bPassedByFollower))
		{
			S.TakeOffAheadPrevCm = TNumericLimits<double>::Max();
			S.ClosestToTakeOffCm = TNumericLimits<double>::Max();
			if (bPassedByFollower && S.bCaptureFrames)
			{
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("    t=%.3fs traversal %s: the drive moved on from the take-off %.2fcm short of it along the walk-in and stopped closing on it - handing off here"),
					Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, AheadCm);
			}
			FSimRun::FTraversalRun& TR = S.TraversalRuns[S.NextTraversal];
			TR.HandOffStep = Step;
			TR.HandOffSpeedCmS = Driver->GetGroundSpeedCmS();
			TR.HandOffFeet = Feet;
			// Route-baker/10: a run-off still going reaches this take-off on its cap (the solver's case) and ends here.
			if (S.RunOffTraversal != INDEX_NONE && S.TraversalRuns.IsValidIndex(S.RunOffTraversal) && !S.bRunOffDormant)
			{
				FSimRun::FTraversalRun& RO = S.TraversalRuns[S.RunOffTraversal];
				RO.RunOffEndStep = Step;
				RO.RunOffEndWalkedCm = S.RunOffWalkedCm + FVector::Dist2D(Feet, S.RunOffLastFeet);
				RO.RunOffEndSpeedCmS = TR.HandOffSpeedCmS;
				RO.RunOffEndHow = TEXT("at the next take-off");
				S.RunOffTraversal = INDEX_NONE;
			}
			if (S.bRunOffDormant)
			{
				S.RunOffTraversal = INDEX_NONE; // route-baker/11: a dormant run-off already ended at a cruise - it just clears here
				S.bRunOffDormant = false;
			}
			if (P.Item.Resolved.bJump)
			{
				// ---- Doc 91 step 5b: THE JUMP. The feet are up to half a step off the planned take-off: the arc is re-solved from where they
				// ARE with the PLANNED N (TheatreRouteJump::ReplanFromTakeOff) - the landing stays exact and the flight stays N x dt, so the
				// preview and the bake time it identically. Then the owner takes the root (the spike's passing config: seam InAir, the arc
				// published to the trajectory predictor, the landing pulse) - it releases the driver itself.
				const TheatreRouteJump::FJumpLegResult& J = P.Item.Resolved.Jump;
				FString JumpError;
				if (!TheatreRouteJump::ReplanFromTakeOff(J.Plan, Feet, TR.JumpFlight, JumpError))
				{
					OutAbortReason = FString::Printf(TEXT("jump at mark %s: %s"), *R.Marks[P.Item.Event.MarkIndex].Name, *JumpError);
					return false;
				}
				TheatreRouteJump::FOwnerConfig Config;
				Config.SeamMode = ETheatrePawnModeOverride::InAir;
				Config.bLandingPulse = true;
				Config.bPublishForecast = true;
				Config.ExitSpeedCmS = P.Item.Resolved.ExitSpeedCmS;
				Config.PostLandTravelCm = R.Marks.IsValidIndex(P.Item.Event.MarkIndex) ? FVector::Dist2D(J.Landing, R.Marks[P.Item.Event.MarkIndex].Location) : 0.0;
				if (!S.JumpOwner.Begin(*Actor, TR.JumpFlight, R.GroundIgnored, Config, JumpError))
				{
					OutAbortReason = FString::Printf(TEXT("jump at mark %s: %s"), *R.Marks[P.Item.Event.MarkIndex].Name, *JumpError);
					return false;
				}
				S.bIgnorePathFinished = true; // the follower's move is not the route's end while the jump owns the root
				S.ActiveTraversal = S.NextTraversal++;
				// The 5 % check compares the speed the walk reached at the hand-off with the PLANNED take-off speed (Resolved.EntrySpeedCmS):
				// the approach for a carry / flat / drop; ROUTE-BAKER/10, a run-up jump: the run-up's planned take-off speed, which IS the arc's
				// horizontal speed - so a pass means no visible speed change at the take-off. The arc itself stays the planned one (re-solved
				// from the feet with the planned N, the landing exact): launching at the measured speed instead would move the landing or N
				// and break "the preview and the bake time the jump identically" - the 5 % amber reports any mismatch instead.
				const double Planned_v = P.Item.Resolved.EntrySpeedCmS;
				const double SpeedOffPct = Planned_v > 0.0 ? 100.0 * (TR.HandOffSpeedCmS - Planned_v) / Planned_v : 0.0;
				const bool bRunUp = P.Item.Leg.RunUpSpeedCmS > 0.0;
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs JUMP HAND-OFF %s: %s at %s, %.2fcm short of the take-off %s | %s speed %.1f cm/s vs planned %.1f (%+.1f%%%s)%s | launch %.1f cm/s (%s, needed %.1f) | %+.2f frames vs the preview (planned %.3fs) | flight %d steps (%.3fs), apex %.1fcm, planned touchdown t=%.3fs"),
						Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, TheatreRouteJump::JumpClassName(J), *Feet.ToString(), AheadCm, *Planned[TI].ToString(),
						bRunUp ? TEXT("take-off (run-up)") : TEXT("approach"), TR.HandOffSpeedCmS, Planned_v, SpeedOffPct, FMath::Abs(SpeedOffPct) > 5.0 ? TEXT(", AMBER > 5%") : TEXT(""),
						bRunUp ? *(TR.RunUpStartStep != INDEX_NONE
							? FString::Printf(TEXT(" | run-up from t=%.3fs at %.1f cm/s (%.0fcm planned, %.1fcm walked straight)"), TR.RunUpStartStep * R.Dt, TR.RunUpStartSpeedCmS,
								P.Item.Leg.RunUpLengthCm, FVector::Dist2D(TR.RunUpStartFeet, Feet))
							: FString(TEXT(" | run-up start NOT noted (the drive never walked toward its section)"))) : TEXT(""),
						TR.JumpFlight.HorizontalSpeedCmS, TheatreRouteJump::JumpFlightName(J.Flight), J.NeededSpeedCmS,
						(Step * R.Dt - P.Piece.TakeOffTimeSec) * R.Fps, P.Piece.TakeOffTimeSec, TR.JumpFlight.Steps, TR.JumpFlight.Arc.FlightSeconds,
						TR.JumpFlight.ApexOverTakeOffCm, (Step + TR.JumpFlight.Steps) * R.Dt);
					if (FMath::Abs(SpeedOffPct) > 5.0)
					{
						R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the walk into the %s reached %.0f cm/s, %+.0f%% off the planned %s %.0f cm/s (a visible speed change at the take-off)"),
							*R.Marks[P.Item.Event.MarkIndex].Name, TheatreRouteJump::JumpClassName(J), TR.HandOffSpeedCmS, SpeedOffPct,
							bRunUp ? TEXT("run-up take-off speed") : TEXT("approach"), Planned_v));
					}
				}
			}
			else
			{
				TRM::ReleaseDriver(*Driver); // approach stop + speed limit cleared, tick off - the follower's move stays until the clip blends in
				// LEAD RULING 2026-10-14 ("absolutely"): a mantle / climb whose route goes on from the top holds a movement intent toward the
				// next mark through the clip, so GASP's "With Movement Input" stopper ends it early, as a held stick does. The planner read
				// the clip's stop the same way (FResolvedTraversal::bMovementInput). Cleared at the hand-back (TRM::HandRootToDriver).
				FString HeldInputNote;
				if (P.Item.Resolved.bMovementInput && R.Marks.IsValidIndex(P.Item.Event.MarkIndex + 1))
				{
					const FVector Toward = R.Marks[P.Item.Event.MarkIndex + 1].Location - P.Item.Resolved.Crossing.Landing;
					const FVector Dir = FVector(Toward.X, Toward.Y, 0.0).IsNearlyZero() ? P.Item.Resolved.Geometry.CrossDirection : Toward;
					Driver->SetHeldInputDirection(Dir);
					HeldInputNote = FString::Printf(TEXT(" | movement input held toward %s (the route goes on from the top)"),
						*R.Marks[P.Item.Event.MarkIndex + 1].Name);
				}
				S.bIgnorePathFinished = true;
				TRM::ApplyWarpTargets(*MW, TR.Targets);
				FMontageBlendSettings Blend;
				TRM::FStopperHookReport Hook;
				if (!S.Consumer.PlayMontage(*Anim, P.Facts, Step, /*StartPos=*/0.0f, TOptional<double>(), Blend, Hook))
				{
					OutAbortReason = FString::Printf(TEXT("traversal at mark %s: Montage_PlayWithBlendSettings(%s) refused (wrong skeleton / no valid slot?)."),
						*R.Marks[P.Item.Event.MarkIndex].Name, *P.Facts.Name);
					return false;
				}
				S.Consumer.SetOwnsRoot(true);
				// 2026-11-11 (vault-then-drop): the clip must play to its planned hand-off to the fall - its stopper held as airborne even
				// where the probe cannot reach the far floor. False for every other clip (SetForceAirborne(false) = as before).
				S.Consumer.SetForceAirborne(IsVaultDropPlay(P));
				S.bDriverZeroed = false;
				S.ActiveTraversal = S.NextTraversal++;
				if (Hook.Result == TRM::FStopperHookReport::EResult::Refused)
				{
					R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the clip's stopper guard could not be installed (%s) - an airborne stop falls back to holding the clip's track"),
						*R.Marks[P.Item.Event.MarkIndex].Name, *Hook.Why));
				}
				if (S.bCaptureFrames)
				{
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs traversal %s: HAND-OFF to %s at %s, %.2fcm short of the take-off %s, %.1f cm/s (clip entry %.1f) | blend-in %.3fs | %d warp target(s)%s"),
						Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, *P.Facts.Name, *Feet.ToString(), AheadCm, *Planned[TI].ToString(),
						TR.HandOffSpeedCmS, P.Item.Resolved.EntrySpeedCmS, Blend.Blend.BlendTime, TR.Targets.Num(), *HeldInputNote);
				}
			} // (the clip's hand-off)
		}
	}

	// ---- Who extracts NEXT tick (after any Montage_Play above), then the pawn seam: written after the phase switch, so the first clip
	// step's values reach its first world tick, and the hand-back clears it before the driver's first.
	S.Consumer.NoteRootMotionInstance(*Anim);
	if (FlightOwnsRoot(R, S))
	{
		// Doc 91 step 5b: the jump owner writes its own seam (InAir) every step it flies - nothing to do here. (2026-11-11: a
		// vault-then-drop's fall too - the fall pose, never Traversing.)
	}
	else if (S.ActiveTraversal != INDEX_NONE)
	{
		FTheatrePawnAnimOverride Written;
		FHitResult Hit;
		TRM::WriteRootOwnerSeam(*Actor, ETheatrePawnModeOverride::Traversing, /*bIsPlayingRootMotion=*/true,
			S.bAppliedThisStep ? S.Applied.WorldDeltaT / R.Dt : Driver->GetPlanarVelocity(), Driver->GetGroundLocation(), R.GroundIgnored, Written, Hit);
		S.bSeamSet = true;
	}
	else if (S.bSeamSet && S.ActivePair == INDEX_NONE) // (doc 95 C4a: a paired clip's seam is SimPairedStep's)
	{
		Actor->ClearAnimStateOverride();
		S.bSeamSet = false;
	}
	return true;
}

bool UTheatreGenAnimBaker::VaultDropToFall(int32 RunIndex, int32 Step, UAnimInstance* Anim, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
	FString& OutAbortReason)
{
	// 2026-11-11 VAULT-THEN-DROP (lead: "do the vault then drop now; this is unacceptable"). Decision 4: at the PLANNED hand-off step the
	// clip stops, the arc is re-solved from the ACTUAL feet with the planned N (the clip's drift absorbed, the landing and the flight time
	// exactly the preview's), and the jump owner flies it - from there the jump's touchdown, landing pulse, 1 cm gate and walk-on apply
	// unchanged (SimSample / the jump branch above, through FlightOwnsRoot).
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	const int32 Index = S.ActiveTraversal;
	const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[Index];
	FSimRun::FTraversalRun& TR = S.TraversalRuns[Index];
	const TheatreRouteJump::FVaultDropResult& V = P.Item.Resolved.VaultDrop;
	const FString& MarkName = R.Marks[P.Item.Event.MarkIndex].Name;
	UAnimMontage* Montage = P.Facts.Montage.Get();
	const int32 ClipStepsPlayed = Step - TR.HandOffStep;
	const bool bClipActive = Anim && Montage && Anim->Montage_IsActive(Montage);
	if (bClipActive && ClipStepsPlayed < V.ClipSteps)
	{
		return true; // the clip still carries the root toward C
	}
	// C. The clip's last applied step is this step's (SimSample applied it before this phase logic): its velocity is the seed as played.
	TR.VaultDropClipVelocity = S.bAppliedThisStep && R.Dt > 0.0 ? S.Applied.WorldDeltaT / R.Dt : FVector::ZeroVector;
	if (bClipActive)
	{
		// The clip's own blend-out: its pose fades into the in-air pose the seam asks for below (never cut).
		FMontageBlendSettings BlendOut;
		BlendOut.Blend = FAlphaBlendArgs(Montage->BlendOut);
		BlendOut.BlendMode = Montage->BlendModeOut;
		BlendOut.BlendProfile = Montage->BlendProfileOut;
		Anim->Montage_StopWithBlendSettings(BlendOut, Montage);
	}
	S.Consumer.ClearDescentAfterFallHandOff(); // the forced-airborne descent the clip opened is over; the stopper guard stays installed
	S.Consumer.DropKinematicSource();
	S.Consumer.SetOwnsRoot(false);
	if (!S.bDriverZeroed)
	{
		Driver->StopMovementImmediately(); // (the clip never blended in fully) - nothing of the approach survives into the fall
		S.bDriverZeroed = true;
	}
	const FVector Feet = Driver->GetFeetLocation();
	TR.VaultDropHandOffStep = Step;
	TR.VaultDropHandOffFeet = Feet;
	FString Error;
	if (!TheatreRouteJump::ReplanFromTakeOff(V.Plan, Feet, TR.JumpFlight, Error))
	{
		OutAbortReason = FString::Printf(TEXT("vault-then-drop at mark %s: %s"), *MarkName, *Error);
		return false;
	}
	TheatreRouteJump::FOwnerConfig Config;
	Config.SeamMode = ETheatrePawnModeOverride::InAir; // the fall pose (decision 4) - never Traversing
	Config.bLandingPulse = true;
	Config.bPublishForecast = true;
	Config.ExitSpeedCmS = P.Item.Resolved.ExitSpeedCmS;
	Config.PostLandTravelCm = R.Marks.IsValidIndex(P.Item.Event.MarkIndex + 1) ? FVector::Dist2D(V.Landing, R.Marks[P.Item.Event.MarkIndex + 1].Location) : 0.0;
	if (!S.JumpOwner.Begin(*Actor, TR.JumpFlight, R.GroundIgnored, Config, Error))
	{
		OutAbortReason = FString::Printf(TEXT("vault-then-drop at mark %s: %s"), *MarkName, *Error);
		return false;
	}
	TR.bVaultDropFlying = true;
	S.bIgnorePathFinished = true; // the follower's (aborted) move is not the route's end while the fall owns the root
	const double OffPlanCm = FVector::Dist(Feet, V.HandOff);
	const bool bEarly = ClipStepsPlayed < V.ClipSteps;
	if (S.bCaptureFrames)
	{
		// Grep key: "VAULT-DROP HAND-OFF".
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs VAULT-DROP HAND-OFF %s: the clip %s lets go after %d steps (planned %d)%s at %s, %.2fcm from the planned C %s | clip root velocity as played (%.1f, %.1f, %.1f) cm/s vs the seed vh %.1f vz %.1f | fall re-solved from these feet: %d steps (%.3fs), launch vh %.1f vz %.1f cm/s, apex %.1fcm over C, drop %.1fcm to %s, planned touchdown t=%.3fs (preview %.3fs)"),
			Step * R.Dt, *MarkName, *P.Facts.Name, ClipStepsPlayed, V.ClipSteps, bEarly ? TEXT(" - EARLY: the clip stopped by itself") : TEXT(""),
			*Feet.ToString(), OffPlanCm, *V.HandOff.ToString(), TR.VaultDropClipVelocity.X, TR.VaultDropClipVelocity.Y, TR.VaultDropClipVelocity.Z,
			V.SeedHorizontalSpeedCmS, V.SeedVerticalSpeedCmS, TR.JumpFlight.Steps, TR.JumpFlight.Arc.FlightSeconds, TR.JumpFlight.HorizontalSpeedCmS,
			TR.JumpFlight.Arc.VerticalVelocity, TR.JumpFlight.ApexOverTakeOffCm, Feet.Z - V.Landing.Z, *V.Landing.ToString(),
			(Step + TR.JumpFlight.Steps) * R.Dt, P.Piece.LandingTimeSec);
	}
	if (bEarly)
	{
		R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the %s clip stopped %d step(s) before its planned hand-off to the fall - the fall started early (the landing is kept, the touchdown is early)"),
			*MarkName, *P.Item.Event.Kind, V.ClipSteps - ClipStepsPlayed));
	}
	// Two-way default (= the jump owner's take-off mismatch tolerance): the clip warped the root this far off the planned C - the arc is
	// re-solved from the real feet (landing and time exact), but the director should know the fall starts somewhere else.
	if (OffPlanCm > 10.0)
	{
		R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the %s clip let go %.1f cm from where the fall was planned to start - the fall was re-aimed from there onto the planned landing"),
			*MarkName, *P.Item.Event.Kind, OffPlanCm));
	}
	return true;
}

bool UTheatreGenAnimBaker::WalkOnFromHandBack(int32 RunIndex, int32 Step, int32 HandBackIndex, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
	FString& OutAbortReason)
{
	// Doc 91 step 5b: the walk-on after ANY hand-back - a clip's (SimTraversalStep's clip branch, where this block stood) and a jump's
	// touchdown. Moved verbatim; only the arrival's description and direction ask the traversal what it is (TraversalArrivalText /
	// TraversalDirection - for a clip exactly the values read before).
	FTheatreGenAnimBakeRun& R = *Run;
	FSimRun& S = R.Sims[RunIndex];
	const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[HandBackIndex];
	FSimRun::FTraversalRun& TR = S.TraversalRuns[HandBackIndex];
	const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
	const TArray<FVector>& Planned = Plan.DrivenPoints;
	// The drive goes on from WHERE THE CLIP LEFT THE ROOT along the rest of the solved path (a vault's obstacle mark is behind
	// it: crossed mid-clip, never a drive target). A mantle / climb landing SHORT of its mark walks straight forward on the top to
	// it. Landing ON the GOAL leaves nothing to walk.
	// A landing that IS a stop / the GOAL only by the stitch's 1 cm coincidence is walked onto first - within D13's tolerance the
	// GOAL is simply reached; a mantle / climb landing AT OR PAST its mark arrives where the clip left it (bArrivesAtLanding below,
	// lead ruling 2026-10-13); a vault's landing is never walked back to (the clip may land past it).
	const int32 L = P.Piece.LandingDrivenIndex;
	const bool bLandingIsStop = S.DrivenMark.IsValidIndex(L) && S.DrivenMark[L] != INDEX_NONE;
	const double ToLandingCm = FVector::Dist2D(TR.HandBackFeet, Planned[L]);
	// LEAD RULING 2026-10-13 ("yes, treat landing as arrival"): a mantle / climb that lands at or past its mark (the planner's one
	// decision, FTraversalLeg::bLandingIsArrival - the stitch already made the landing the mark's driven point) ARRIVES where the
	// clip leaves the character: no walk onto the planned landing, no walk back to the authored mark. The mark is measured from
	// these feet (MarkArrivalLocation). False on every other traversal and on every run without one: the code below as before.
	const bool bArrivesAtLanding = P.Item.Leg.bLandingIsArrival && bLandingIsStop && S.DrivenMark[L] == P.Item.Event.MarkIndex;
	if (bArrivesAtLanding && S.MarkArrivedAtLanding.IsValidIndex(P.Item.Event.MarkIndex))
	{
		S.MarkArrivedAtLanding[P.Item.Event.MarkIndex] = TR.HandBackFeet;
		if (S.bCaptureFrames)
		{
			const FVector& Authored = R.Marks[P.Item.Event.MarkIndex].Location;
			if (P.Item.Resolved.bJump)
			{
				// Review fix 15: a jump's own words (no clip, no top) - same numbers.
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: ARRIVES AT THE LANDING (lead ruling 2026-10-13) - %s; the jump touched down %.2fcm from the planned landing, %.1fcm past the mark along the jump, %.2fcm from the authored mark %s - no walk back"),
					Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, *TraversalArrivalText(P), ToLandingCm,
					FVector::DotProduct(FVector(TR.HandBackFeet.X - Authored.X, TR.HandBackFeet.Y - Authored.Y, 0.0), TraversalDirection(P)),
					FVector::Dist2D(TR.HandBackFeet, Authored), *Authored.ToCompactString());
			}
			else
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs mark %s: ARRIVES AT THE LANDING (lead ruling 2026-10-13) - %s; the clip left the feet %.2fcm from the planned landing, %.1fcm past the mark along the crossing, %.2fcm from the authored mark %s - no walk on the top"),
					Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, *TraversalArrivalText(P), ToLandingCm,
					FVector::DotProduct(FVector(TR.HandBackFeet.X - Authored.X, TR.HandBackFeet.Y - Authored.Y, 0.0), TraversalDirection(P)),
					FVector::Dist2D(TR.HandBackFeet, Authored), *Authored.ToCompactString());
			}
		}
	}
	if (L >= Planned.Num() - 1 && (ToLandingCm <= GMarkToleranceCm || bArrivesAtLanding))
	{
		S.bIgnorePathFinished = false;
		CompleteGoal(RunIndex, Step, /*bDriverActsThisStep=*/false, bArrivesAtLanding
			? FString::Printf(TEXT("arrived at the GOAL on the landing (the traversal handed back %.2fcm from the planned landing)"), ToLandingCm)
			: FString::Printf(TEXT("landed ON the GOAL (the traversal handed back %.2fcm from it)"), ToLandingCm));
	}
	else
	{
		TArray<FVector> Rest;
		Rest.Add(TR.HandBackFeet);
		const bool bWalkOntoLanding = bLandingIsStop && ToLandingCm >= 1.0 && !bArrivesAtLanding;
		if (bWalkOntoLanding)
		{
			Rest.Add(Planned[L]);
		}
		for (int32 D = L + 1; D < Planned.Num(); ++D)
		{
			Rest.Add(Planned[D]);
		}
		// OnPathFinished stays bound (since t = 0): the follower finishing THIS move is the route's end, as before the clip.
		FString MoveError;
		if (!RequestPolylineMove(Actor, Rest, MoveError)) // any old move it aborts is ignored (bIgnorePathFinished, cleared after)
		{
			OutAbortReason = FString::Printf(TEXT("traversal at mark %s: the walk on from the landing could not be requested: %s"), *R.Marks[P.Item.Event.MarkIndex].Name, *MoveError);
			return false;
		}
		// PathFollowing index 1 is the first point after the hand-back feet: driven point L (walked onto) or L + 1.
		S.PathIndexOffset = bWalkOntoLanding ? L - 1 : L;
		S.bIgnorePathFinished = false;
		const int32 Next = FMath::Min(S.PathIndexOffset + 1, Planned.Num() - 1);
		Driver->MaxSpeedCmS = Plan.DrivenLegSpeedCmS[Next];
		Driver->SetForcedGaitIndex(Plan.DrivenLegGaitIndex[Next]);
		S.LastLeg = LegForPathedIndex(S.Solve.MarkWaypointIndex, Plan.DrivenSourceIndex[Next]);
		// ROUTE-BAKER/9 - CARRY THE SPEED (relayed lead ruling 2026-10-14): a CLIP's hand-back no longer restarts the walk from rest (the
		// driver was zeroed when the clip blended in). The walk starts at the clip's exit speed - the SAME number the solver starts the
		// walk-out at (TheatreRouteTraversal::WalkAfterHandBackStartCmS -> the piece's ExitSpeedCmS, TheatreGenAnimSolver CursorCmS),
		// capped as the solver caps it (the landing's leg cruise, then the next driven point's) - along the first segment of the walk on.
		// WHICH SPEED: the clip's measured exit (FTraversalFacts::ExitSpeedCmS, the median root speed over the 0.1 s before its stop),
		// not this step's applied root delta: it is what the preview times, so preview and bake agree by construction, and on the
		// hand-back step the montage has already stopped (its last delta is blend-weighted, or absent). Both are logged.
		// Not seeded: a jump (its owner hands back with its velocity untouched) and a landing that IS a STOP / GOAL arrival (the solver
		// starts the next leg from rest there, and the beats begin standing).
		if (!P.Item.Resolved.bJump && Rest.Num() >= 2)
		{
			const int32 ArrivalMark = bArrivesAtLanding ? S.DrivenMark[L] : INDEX_NONE;
			const bool bStopsOnLanding = ArrivalMark != INDEX_NONE && Plan.Marks.IsValidIndex(ArrivalMark)
				&& Plan.Marks[ArrivalMark].Kind != TheatreGenAnimSolver::EMarkKind::Pass;
			if (!bStopsOnLanding)
			{
				const double LegCapped = FMath::Min3(TheatreRouteTraversal::WalkAfterHandBackStartCmS(P.Item.Resolved.ExitSpeedCmS),
					static_cast<double>(Plan.DrivenLegSpeedCmS[L]), static_cast<double>(Plan.DrivenLegSpeedCmS[Next]));
				// REVIEW FIX (2026-10-14, "carried speed into a STOP"): the first driven point of the walk on (Rest[1]: driven point L when
				// walked onto, else L + 1) is a non-PASS mark - a landing that is a STOP 1+ cm away, or a mantle / climb landing short of a
				// STOP / GOAL top. Carry no more than the stop ramp allows over that distance (WalkAfterHandBackIntoStopCmS; the solver's
				// exit walk models the same curve), at the stop decel the ramp below uses (the gait just forced: Next's). Otherwise the
				// ramp + settle glide braked the seeded 190 - 500 cm/s in about one tick. A PASS / corner first: unchanged.
				const int32 FirstDriven = bWalkOntoLanding ? L : L + 1;
				const bool bFirstIsStop = S.DrivenMark.IsValidIndex(FirstDriven) && S.DrivenMark[FirstDriven] != INDEX_NONE;
				const double StopDecelCmS2 = static_cast<double>(Driver->GetGaitStopDecelCmS2());
				const double ToFirstStopCm = FVector::Dist2D(Rest[0], Rest[1]);
				const double Carry = bFirstIsStop ? TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS(LegCapped, StopDecelCmS2, ToFirstStopCm) : LegCapped;
				FVector Dir = FVector(Rest[1].X - Rest[0].X, Rest[1].Y - Rest[0].Y, 0.0).GetSafeNormal();
				if (Dir.IsNearlyZero())
				{
					Dir = TraversalDirection(P).GetSafeNormal2D();
				}
				if (Carry > 0.0 && !Dir.IsNearlyZero())
				{
					Driver->SeedPlanarVelocity(Dir * Carry);
					if (S.bCaptureFrames)
					{
						const double LastStepCmS = S.bAppliedThisStep && R.Dt > 0.0 ? S.Applied.WorldDeltaT.Size2D() / R.Dt : -1.0;
						UE_LOG(LogTheatreGenAnimBake, Log, TEXT("    t=%.3fs traversal %s: the walk on CARRIES %.1f cm/s (clip exit %.1f, capped at the legs' %.0f / %.0f cm/s%s; the root's last applied step %s)"),
							Step * R.Dt, *R.Marks[P.Item.Event.MarkIndex].Name, Carry, P.Item.Resolved.ExitSpeedCmS, Plan.DrivenLegSpeedCmS[L], Plan.DrivenLegSpeedCmS[Next],
							bFirstIsStop ? *FString::Printf(TEXT(", then at the stop ramp's %.1f cm/s for mark %s %.1fcm ahead (decel %.1f)"),
								TheatreGenAnimSolver::StopRampSpeedCapCmS(ToFirstStopCm, StopDecelCmS2), *R.Marks[S.DrivenMark[FirstDriven]].Name, ToFirstStopCm, StopDecelCmS2) : TEXT(""),
							LastStepCmS >= 0.0 ? *FString::Printf(TEXT("%.1f cm/s"), LastStepCmS) : TEXT("not applied this step"));
					}
				}
			}
		}
		// Lead ruling 2026-10-13: a STOP arrived at its landing (the GOAL completed above) begins its beat queue HERE, on the hand-back
		// step, with the very call the pump's arrival radius makes - instead of the pump steering back onto the planned landing.
		// The pump then carries on past it. (The pump's next action is this mark: nothing lies between a take-off and its landing.)
		if (bArrivesAtLanding && S.NextActionIndex == L)
		{
			const int32 MarkIndex = S.DrivenMark[L];
			S.NextActionIndex = L + 1;
			S.MarkFireStep[MarkIndex] = Step;
			S.MarkStalled[MarkIndex] = false;
			if (!ArriveAndBeginMarkQueue(R, RunIndex, S, Actor, Driver, MarkIndex, Plan.DrivenActions[L], TravelDirectionInto(Planned, L), Step, false))
			{
				S.MarkLeaveStep[MarkIndex] = Step;
				LogRouteMarkLeft(R, S, MarkIndex, Step, Actor);
			}
		}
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
				if (M.LeaveStep < 0)
				{
					// Doc 103 (pre-shot start): START was left before the first recorded step - it stood there through the pre-roll.
					// 2026-11-11 "already down": START's queue (the fall) began at R.DepartStep, a step or two before it was left - the arrival
					// is that step, so the fall beat begins on the mark's arrival (the arrival rule). A doc 103 START is left ON DepartStep, so
					// the Min is the leave step it always was.
					M.ArriveStep = FMath::Min(M.LeaveStep, R.DepartStep);
					M.RestDistCm = 0.0;
				}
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
			// The authored mark, or (lead ruling 2026-10-13) the landing a mantle / climb mark was arrived at - identical on GenAnim.
			const FVector& ArrivalAt = MarkArrivalLocation(R, S, I);
			int32 Arrive = INDEX_NONE;
			if (!RestStepFrom(Fire, SearchTo, ArrivalAt, Arrive))
			{
				Arrive = FMath::Min(Fire, LastStep);
				double Closest = TNumericLimits<double>::Max();
				for (int32 Step = FMath::Max(0, Fire); Step <= FMath::Min(SearchTo, LastStep); ++Step)
				{
					Closest = FMath::Min(Closest, FVector::Dist2D(T.Root[Step], ArrivalAt));
				}
				R.Warnings.Add(FString::Printf(TEXT("mark %s: never came to rest within %.1fcm (closest %.1fcm%s) - D13 not met; arrival taken at t=%.3fs"),
					*R.Marks[I].Name, GMarkToleranceCm, Closest, S.MarkStalled[I] ? TEXT(", reached by stall") : TEXT(""), Arrive * R.Dt));
			}
			M.ArriveStep = Arrive;
			M.LeaveStep = FMath::Max(Arrive, ActionEnd != INDEX_NONE ? ActionEnd : Arrive);
			M.RestDistCm = FVector::Dist2D(T.Root[Arrive], ArrivalAt);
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
	// run 1 switch and AbandonRerun. Their take-specific statements are FGenAnimBakeSimClient's hooks (PrepareSimRun,
	// SpawnSimProxy, ReleaseSimProxy, LogSimRunDone). The session calls this (S6: FGenAnimBakeSimClient::TickAfterSimulation)
	// only from the core tick AFTER OnSimulationComplete set Phase = Finalize - the same tick the pre-S5 Finalize ran on -
	// so this is unreachable.
	if (R.Phase == EBakePhase::Simulating)
	{
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------------
	if (R.Phase == EBakePhase::Finalize && R.Kind == ETakeKind::Route)
	{
		return FinalizeRoute(Current); // the Route adapter's measure / record / activate; the verify phases below are shared
	}
	if (R.Phase == EBakePhase::Finalize)
	{
		// B3: the session restored the clock itself in CompleteSimulation (one core tick ago), so this is a no-op on the normal
		// path - kept as an idempotent guard (every proxy is gone and the world tick is unhooked already).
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
		// A Route cache starts 5 s before the shot (its stored pre-roll) and holds RouteCacheFrames; a GenAnim cache starts at the
		// shot's first frame and holds Sims[0].Frames - both exactly as written.
		const bool bRouteVerify = R.Kind == ETakeKind::Route;
		FReadbackVerifySetup Setup;
		Setup.Label = bRouteVerify ? TEXT("Route.Bake verify") : TEXT("GenAnim.Bake verify");
		Setup.CsvDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TheatreGenAnim"), TEXT("bake"));
		Setup.StageActor = StageActor;
		Setup.Target = Target;
		Setup.AnimationPath = R.Binding.AnimationPath;
		Setup.CachePath = R.CachePath;
		Setup.StartTimeCode = bRouteVerify ? R.CacheStartFrame : R.ShotStartFrame;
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
		const TArray<TheatreGenAnim::FSourceFrame>& Written = bRouteVerify ? R.RouteCacheFrames : R.Sims[0].Frames;
		// B5: a converted character was written through its own retarget - expect THAT pose (the same deterministic call as the writer's).
		TArray<TArray<FTransform>> RigWorld;
		if (bRouteVerify && R.bRouteRig)
		{
			FString RigError;
			TArray<FString> RigLog;
			if (!TheatreRouteRig::RetargetCalibrated(R.Cal, Written, R.Fps, RigWorld, RigError, RigLog))
			{
				R.VerifyResult = FString::Printf(TEXT("FAIL: the retarget for the expected pose refused: %s"), *RigError);
				R.Warnings.Add(FString::Printf(TEXT("post-bake verify: %s"), *R.VerifyResult));
				Finish(true, FString());
				return false;
			}
		}
		for (int32 I = 0; I < R.Cal.TargetBoneNames.Num(); ++I)
		{
			if (R.Cal.bMapped.IsValidIndex(I) && R.Cal.bMapped[I])
			{
				Setup.Bones.Add(R.Cal.TargetBoneNames[I]);
			}
		}
		Setup.ExpPos.SetNum(Written.Num());
		Setup.ExpRot.SetNum(Written.Num());
		for (int32 N = 0; N < Written.Num(); ++N)
		{
			for (int32 I = 0; I < R.Cal.TargetBoneNames.Num(); ++I)
			{
				if (R.Cal.bMapped.IsValidIndex(I) && R.Cal.bMapped[I])
				{
					const FTransform W = RigWorld.Num() > 0 ? RigWorld[N][I] : TheatreGenAnim::ExpectedTargetWorld(R.Cal, Written[N], I);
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

// =====================================================================================================================
// Route bakes: Finalize (the Route adapter's measure / timings / reserve / write / record / activate). The simulation, the CSV,
// the cache writer, the joint assertion and the verify phases are the GenAnim bake's; only the take I/O and the frame range differ.
// =====================================================================================================================

namespace TheatreGenAnimBakerPrivate
{
	/**
	 * A CUT-OFF Route take (the sim hit the hard cap with the route unfinished): which marks were reached / left, measured with the
	 * GenAnim rules (MeasureMarks) wherever a mark was reached. A START / STOP / GOAL is reached when its arrival fired; a PASS when the
	 * follower was past its last driven point at the cut. Unreached marks get INDEX_NONE steps. False = the result is not an in-order
	 * prefix (a defect: abort, nothing written).
	 */
	static bool MeasureCutOffMarks(FTheatreGenAnimBakeRun& R, const FSimRun& S, const FShotSimTrack& T, TArray<FMarkMeasure>& Out,
		TArray<bool>& OutReached, TArray<bool>& OutLeft, FString& OutError)
	{
		const int32 NumMarks = R.Marks.Num();
		const int32 LastStep = T.Root.Num() - 1;
		const TheatreGenAnimSolver::FSolveResult& Plan = S.Solve.Solved;
		Out.SetNum(NumMarks);
		OutReached.Init(false, NumMarks);
		OutLeft.Init(false, NumMarks);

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
				OutReached[I] = true;
				OutLeft[I] = S.MarkLeaveStep[0] != INDEX_NONE;
				M.ArriveStep = 0;
				M.LeaveStep = OutLeft[I] ? S.MarkLeaveStep[0] : 0;
				M.RestDistCm = FVector::Dist2D(T.Root[0], R.Marks[0].Location);
				if (M.LeaveStep < 0)
				{
					// Doc 103 (pre-shot start): START was left before the first recorded step - it stood there through the pre-roll.
					// 2026-11-11 "already down": START's queue (the fall) began at R.DepartStep, a step or two before it was left - the arrival
					// is that step, so the fall beat begins on the mark's arrival (the arrival rule). A doc 103 START is left ON DepartStep, so
					// the Min is the leave step it always was.
					M.ArriveStep = FMath::Min(M.LeaveStep, R.DepartStep);
					M.RestDistCm = 0.0;
				}
				continue;
			}
			const int32 Fire = S.MarkFireStep[I];
			if (Fire == INDEX_NONE)
			{
				M.ArriveStep = INDEX_NONE;
				M.LeaveStep = INDEX_NONE;
				continue;
			}
			OutReached[I] = true;
			const int32 ActionEnd = S.MarkLeaveStep[I];
			OutLeft[I] = ActionEnd != INDEX_NONE;
			const int32 SearchTo = OutLeft[I] ? ActionEnd : LastStep;
			// MeasureMarks' rest rule, verbatim: the first step from the arrival on, at rest within D13 of the mark (or of the landing a
			// mantle / climb mark was arrived at, lead ruling 2026-10-13).
			const FVector& ArrivalAt = MarkArrivalLocation(R, S, I);
			int32 Arrive = INDEX_NONE;
			for (int32 Step = FMath::Max(0, Fire); Step <= FMath::Min(SearchTo, LastStep); ++Step)
			{
				if (T.SpeedCmS[Step] < GSettleSpeedCmS && FVector::Dist2D(T.Root[Step], ArrivalAt) <= GMarkToleranceCm)
				{
					Arrive = Step;
					break;
				}
			}
			if (Arrive == INDEX_NONE)
			{
				Arrive = FMath::Min(Fire, LastStep);
				double Closest = TNumericLimits<double>::Max();
				for (int32 Step = FMath::Max(0, Fire); Step <= FMath::Min(SearchTo, LastStep); ++Step)
				{
					Closest = FMath::Min(Closest, FVector::Dist2D(T.Root[Step], ArrivalAt));
				}
				R.Warnings.Add(FString::Printf(TEXT("mark %s: never came to rest within %.1fcm (closest %.1fcm%s) - D13 not met; arrival taken at t=%.3fs"),
					*R.Marks[I].Name, GMarkToleranceCm, Closest, S.MarkStalled[I] ? TEXT(", reached by stall") : TEXT(""), Arrive * R.Dt));
			}
			M.ArriveStep = Arrive;
			M.LeaveStep = OutLeft[I] ? FMath::Max(Arrive, ActionEnd) : Arrive;
			M.RestDistCm = FVector::Dist2D(T.Root[Arrive], ArrivalAt);
		}

		for (int32 I = 1; I + 1 < NumMarks; ++I)
		{
			if (Plan.Marks[I].Kind != TheatreGenAnimSolver::EMarkKind::Pass)
			{
				continue;
			}
			int32 LastDriven = INDEX_NONE;
			for (int32 D = 0; D < Plan.DrivenSourceIndex.Num(); ++D)
			{
				if (Plan.DrivenSourceIndex[D] <= S.Solve.MarkWaypointIndex[I])
				{
					LastDriven = D;
				}
			}
			const bool bPassed = S.bPathFinished || (S.CutOffNextPathIndex != INDEX_NONE && LastDriven != INDEX_NONE && S.CutOffNextPathIndex > LastDriven);
			if (!bPassed || !OutReached[I - 1])
			{
				Out[I].ArriveStep = INDEX_NONE;
				Out[I].LeaveStep = INDEX_NONE;
				continue;
			}
			const int32 From = OutLeft[I - 1] ? Out[I - 1].LeaveStep : Out[I - 1].ArriveStep;
			int32 To = LastStep;
			for (int32 J = I + 1; J < NumMarks; ++J)
			{
				if (Plan.Marks[J].Kind != TheatreGenAnimSolver::EMarkKind::Pass)
				{
					To = OutReached[J] ? Out[J].ArriveStep : LastStep;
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
			OutReached[I] = true;
			OutLeft[I] = true;
		}

		// The record's rule: what happened is an in-order prefix (every reached mark before the last one was also left).
		int32 LastReached = INDEX_NONE;
		for (int32 I = 0; I < NumMarks; ++I)
		{
			if (OutReached[I])
			{
				if (LastReached != I - 1)
				{
					OutError = FString::Printf(TEXT("cut-off measurement: mark %s was reached but %s before it was not - not an in-order prefix."),
						*R.Marks[I].Name, *R.Marks[I - 1].Name);
					return false;
				}
				LastReached = I;
			}
		}
		for (int32 I = 0; I < LastReached; ++I)
		{
			if (!OutLeft[I])
			{
				OutError = FString::Printf(TEXT("cut-off measurement: mark %s was never left, yet the later mark %s was reached."), *R.Marks[I].Name, *R.Marks[LastReached].Name);
				return false;
			}
		}
		return true;
	}

	/** One record_route_bake timing row: {mark, beat?, arrive_seconds?, leave_seconds?, clip?} - a time that did not happen is OMITTED;
	 *  clip (doc 84, lead decision 2026-10-13) = the object path of the clip a montage beat played, chosen at this bake. */
	static TSharedPtr<FJsonValue> RouteTimingRow(const FString& Mark, const FString* Beat, int32 ArriveStep, int32 LeaveStep, double Dt, const FString& Clip = FString())
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("mark"), Mark);
		if (Beat)
		{
			Row->SetStringField(TEXT("beat"), *Beat);
		}
		if (ArriveStep != INDEX_NONE)
		{
			Row->SetNumberField(TEXT("arrive_seconds"), ArriveStep * Dt);
		}
		if (LeaveStep != INDEX_NONE)
		{
			Row->SetNumberField(TEXT("leave_seconds"), LeaveStep * Dt);
		}
		if (!Clip.IsEmpty())
		{
			Row->SetStringField(TEXT("clip"), Clip);
		}
		return MakeShared<FJsonValueObject>(Row);
	}
}

bool UTheatreGenAnimBaker::FinalizeRoute(const TSharedPtr<FTheatreGenAnimBakeRun>& Current)
{
	FTheatreGenAnimBakeRun& R = *Current;
	auto KeepTicking = [this, &Current]() { return Run.IsValid() && Run == Current; };

	// Doc 92 P2: a simulate-only run authors the stage's session layer at its end (FinishRoutePreview), which must happen with no
	// transaction open (the stage actor's transactor would record it into the undo stack). Wait here, BEFORE anything is measured or
	// logged, so the wait never repeats work. A core tick normally has none open; this costs nothing then.
	if (R.Options.bSimulateOnly && (GUndo != nullptr || GIsTransacting))
	{
		return KeepTicking();
	}

	StopSimulation(R); // idempotent: the session restored the clock in CompleteSimulation already
	const FSimRun& A = R.Sims[0];
	const FShotSimTrack& TA = SimTrack(R, 0);
	if (R.NumRuns > 1 && SimTrack(R, 1).bDone)
	{
		bool bPass = false;
		R.DeterminismResult = CompareRoots(A, TA, R.Sims[1], SimTrack(R, 1), bPass);
		R.Warnings.Add(R.DeterminismResult);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  %s"), *R.DeterminismResult);
	}

	// ---- Pre-write checks (anything failing writes nothing).
	const int32 NumShotFrames = A.Frames.Num();
	const int32 LastStep = TA.Root.Num() - 1;
	if (NumShotFrames < 2 || LastStep != (NumShotFrames - 1) * GSubsteps)
	{
		Abort(FString::Printf(TEXT("frame bookkeeping: %d frames for %d record steps (want steps == 3 x (frames - 1))."), NumShotFrames, TA.Root.Num()));
		return false;
	}
	if (A.PreRollFrames.Num() != R.StoredPreRollSteps / GSubsteps)
	{
		Abort(FString::Printf(TEXT("pre-roll frame bookkeeping: %d stored pre-roll frames, want %d (5 s before the shot)."), A.PreRollFrames.Num(), R.StoredPreRollSteps / GSubsteps));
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

	// ---- Measure. A complete take: MeasureMarks, the GenAnim function, unchanged (so equivalent marks measure identically). A cut-off
	// take: the same rules over the marks it reached.
	const bool bCutOff = A.bCutOff;
	R.Outcome = bCutOff ? TEXT("cutOff") : TEXT("complete");
	TArray<FMarkMeasure> Measured;
	TArray<bool> Reached, Left;
	{
		FString MeasureError;
		bool bOk = false;
		if (bCutOff)
		{
			bOk = MeasureCutOffMarks(R, A, TA, Measured, Reached, Left, MeasureError);
		}
		else
		{
			bOk = MeasureMarks(R, A, TA, Measured, MeasureError);
			Reached.Init(true, R.Marks.Num());
			Left.Init(true, R.Marks.Num());
		}
		if (!bOk)
		{
			Abort(MeasureError);
			return false;
		}
	}

	// ---- THE ARRIVAL RULE (2026-10-13, FSimRun::MarkArriveStep): a STOP / GOAL arrives on the step its beat queue is in effect with the
	// character standing on the mark, and its first beat begins on that same step - one number for the mark row, the beat rows and the
	// log. MeasureMarks' rest rule (first sample below GSettleSpeedCmS within GMarkToleranceCm) is kept as the cross-check: it reads the
	// speed of the tick AFTER the character stopped, so on a healthy stop it lands exactly one step later. Anything else (the character
	// still moving after its beats began - the old creep - or resting before they began) is a take warning.
	if (A.PendingArrivalMark != INDEX_NONE)
	{
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  mark %s: the sim ended while it was still gliding onto the mark - its arrival is the rest-rule measurement"),
			*R.Marks[A.PendingArrivalMark].Name);
	}
	for (int32 I = 1; I < R.Marks.Num(); ++I)
	{
		if (!Reached[I] || A.Solve.Solved.Marks[I].Kind == TheatreGenAnimSolver::EMarkKind::Pass || !A.MarkArriveStep.IsValidIndex(I) || A.MarkArriveStep[I] == INDEX_NONE)
		{
			continue;
		}
		const int32 RuleStep = A.MarkArriveStep[I];
		const int32 RestStep = Measured[I].ArriveStep;
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  mark %s %s: arrival rule t=%.3fs (on the mark, beats in effect); rest rule t=%.3fs (%+d step(s); +1 expected)"),
			*R.Marks[I].Name, *R.Marks[I].Kind, RuleStep * R.Dt, RestStep * R.Dt, RestStep - RuleStep);
		if (RestStep - RuleStep < 0 || RestStep - RuleStep > 1)
		{
			R.Warnings.Add(FString::Printf(TEXT("mark %s: its beats began at t=%.3fs but the character came to rest at t=%.3fs (%+d steps) - it was %s"),
				*R.Marks[I].Name, RuleStep * R.Dt, RestStep * R.Dt, RestStep - RuleStep,
				RestStep > RuleStep ? TEXT("still moving after its beats began") : TEXT("already at rest before its beats began")));
		}
		Measured[I].ArriveStep = RuleStep;
		Measured[I].LeaveStep = A.MarkLeaveStep[I] != INDEX_NONE ? FMath::Max(RuleStep, A.MarkLeaveStep[I]) : RuleStep;
		Measured[I].RestDistCm = TA.Root.IsValidIndex(RuleStep) ? FVector::Dist2D(TA.Root[RuleStep], MarkArrivalLocation(R, A, I)) : Measured[I].RestDistCm;
	}

	const double FrameSeconds = 1.0 / R.Fps;
	double GoalArrive = 0.0, GoalPredictedArrive = 0.0, GoalDeltaFrames = 0.0, GoalRestCm = 0.0;
	for (int32 I = 0; I < R.Marks.Num(); ++I)
	{
		const TheatreGenAnimSolver::FMarkResult& Predicted = A.Solve.Solved.Marks[I];
		if (!Reached[I])
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  mark %s %s: NOT REACHED (cut off at t=%.3fs; predicted arrive %.3fs)"), *R.Marks[I].Name, *R.Marks[I].Kind, LastStep * R.Dt, Predicted.ArrivalTimeSec);
			continue;
		}
		const double Arrive = Measured[I].ArriveStep * R.Dt;
		const double DArrive = Arrive - Predicted.ArrivalTimeSec;
		const double DLeave = Left[I] ? Measured[I].LeaveStep * R.Dt - Predicted.DepartureTimeSec : 0.0;
		const FString LeaveText = Left[I]
			? FString::Printf(TEXT("leave %.3fs (predicted %.3fs, %+.2f frames)"), Measured[I].LeaveStep * R.Dt, Predicted.DepartureTimeSec, DLeave / FrameSeconds)
			: FString::Printf(TEXT("NOT LEFT (cut off; predicted leave %.3fs)"), Predicted.DepartureTimeSec);
		// Lead ruling 2026-10-13: a mantle / climb mark arrived at its landing says so, with how far that is from the AUTHORED mark (the
		// rest above is measured from the landing). x5_vault_check.py reads this suffix. Absent on every other mark.
		FString LandingArrival;
		if (A.MarkArrivedAtLanding.IsValidIndex(I) && A.MarkArrivedAtLanding[I].IsSet())
		{
			const FTheatreGenAnimBakeRun::FRouteTraversalPlay* Played = R.Traversals.FindByPredicate([I](const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P) { return P.Item.Event.MarkIndex == I; });
			const FVector Cross = Played ? TraversalDirection(*Played) : FVector::ZeroVector;
			const FVector Feet = TA.Root.IsValidIndex(Measured[I].ArriveStep) ? TA.Root[Measured[I].ArriveStep] : *A.MarkArrivedAtLanding[I];
			const bool bJumpArrival = Played && Played->Item.Resolved.bJump;
			LandingArrival = FString::Printf(TEXT(" | arrives at the landing: planned %.1fcm past the mark (%.1fcm from it), at rest %.1fcm past it along the crossing, %.2fcm from the authored mark"),
				Played ? (bJumpArrival ? Played->Item.Resolved.Jump.LandingPastMarkCm : Played->Item.Resolved.Crossing.Arrival.LandingPastMarkCm) : 0.0,
				Played ? (bJumpArrival ? FVector::Dist2D(Played->Item.Resolved.Jump.Landing, R.Marks[I].Location) : Played->Item.Resolved.Crossing.Arrival.LandingOffMarkCm) : 0.0,
				FVector::DotProduct(FVector(Feet.X - R.Marks[I].Location.X, Feet.Y - R.Marks[I].Location.Y, 0.0), Cross),
				FVector::Dist2D(Feet, R.Marks[I].Location));
		}
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  mark %s %s: arrive %.3fs (predicted %.3fs, %+.2f frames) %s, %s %.2fcm%s"),
			*R.Marks[I].Name, *R.Marks[I].Kind, Arrive, Predicted.ArrivalTimeSec, DArrive / FrameSeconds, *LeaveText,
			R.Marks[I].Kind == TEXT("PASS") ? TEXT("closest approach") : TEXT("rest"), Measured[I].RestDistCm, *LandingArrival);
		if (FMath::Abs(DArrive) > FrameSeconds || FMath::Abs(DLeave) > FrameSeconds)
		{
			const FString LeavePart = Left[I]
				? FString::Printf(TEXT(", leave %.3fs vs %.3fs (%+.1f frames)"), Measured[I].LeaveStep * R.Dt, Predicted.DepartureTimeSec, DLeave / FrameSeconds)
				: FString();
			R.Warnings.Add(FString::Printf(TEXT("mark %s: measured arrive %.3fs vs predicted %.3fs (%+.1f frames)%s"), *R.Marks[I].Name, Arrive, Predicted.ArrivalTimeSec,
				DArrive / FrameSeconds, *LeavePart));
		}
		if (R.Marks[I].Kind != TEXT("PASS") && I > 0 && Measured[I].RestDistCm > GMarkToleranceCm)
		{
			R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: came to rest %.2fcm from the mark (D13 allows %.1fcm)"), *R.Marks[I].Name, Measured[I].RestDistCm, GMarkToleranceCm));
		}
		if (I == R.Marks.Num() - 1)
		{
			GoalArrive = Arrive;
			GoalPredictedArrive = Predicted.ArrivalTimeSec;
			GoalDeltaFrames = DArrive / FrameSeconds;
			GoalRestCm = Measured[I].RestDistCm;
		}
	}
	// Doc 94 S6 (5.4): each synced mark's MEASURED arrival against its target - more than one frame off is a take warning. No closed-loop
	// correction in v1 (doc 94: measure the solver-vs-sim gap on sh002 first, then decide).
	for (const FTheatreGenAnimBakeRun::FRouteSyncBake& S : R.RouteSyncs)
	{
		const bool bArrived = Reached.IsValidIndex(S.MarkIndex) && Reached[S.MarkIndex] && Measured.IsValidIndex(S.MarkIndex) && Measured[S.MarkIndex].ArriveStep != INDEX_NONE;
		const TOptional<double> Arrived = bArrived ? TOptional<double>(Measured[S.MarkIndex].ArriveStep * R.Dt) : TOptional<double>();
		const FString W = TheatreRouteSyncPreview::DescribeBakedArrival(S.MarkName, S.TargetSeconds, Arrived, R.Fps);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  SYNC %s MEASURED: arrive %s, target %.3fs (%s's %s recorded %.3fs), %s"), *S.MarkName,
			Arrived.IsSet() ? *FString::Printf(TEXT("%.3fs (%+.2f frames)"), Arrived.GetValue(), (Arrived.GetValue() - S.TargetSeconds) * R.Fps) : TEXT("- (not reached)"),
			S.TargetSeconds, *S.LeaderCharacter, *S.LeaderMark, S.LeaderArriveSeconds, W.IsEmpty() ? TEXT("within a frame") : *W);
		if (!W.IsEmpty())
		{
			R.Warnings.AddUnique(W);
		}
	}
	CheckStopMarkHeights(R, TA, Measured); // P0b: log-only; an unreached mark (ArriveStep INDEX_NONE) is skipped
	if (Reached.Last())
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("GOALTIMING take=%s measured=%.3fs predicted=%.3fs delta=%.2f frames rest=%.2fcm"),
			*R.TakePath, GoalArrive, GoalPredictedArrive, GoalDeltaFrames, GoalRestCm);
	}
	else
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("GOALTIMING take=%s not reached (cut off at %.3fs)"), *R.TakePath, LastStep * R.Dt);
	}
	R.Recording->WriteRootCsv();

	// ---- Timings for the record: seconds from the SHOT's first frame (record step 0), per mark and per beat; absent = did not happen.
	// A beat begins when the queue reached it (FSimRun::BeatBeginStep - measured on the playback, not planned) and ends when the next
	// one begins; the last beat ends when the mark is left. An untilShotEnd idle (the GOAL's last beat) and its GOAL run to the sim's end.
	TArray<TSharedPtr<FJsonValue>> Timings;
	int32 ExpectedRows = 0;
	for (int32 I = 0; I < R.Marks.Num(); ++I)
	{
		const TheatreRouteTiming::FMarkPlan& Plan = R.RoutePlan.Marks[I];
		ExpectedRows += 1 + Plan.Beats.Num();
		if (!Reached[I])
		{
			continue;
		}
		const bool bLastMark = I == R.Marks.Num() - 1;
		const bool bOpenEnded = bLastMark && Plan.bHeldUntilShotEnd && Left[I];
		const int32 MarkLeave = !Left[I] ? INDEX_NONE : (bOpenEnded ? LastStep : Measured[I].LeaveStep);
		Timings.Add(RouteTimingRow(Plan.Name, nullptr, Measured[I].ArriveStep, MarkLeave, R.Dt));

		const int32 NumBeats = Plan.Beats.Num();
		// The step the mark's queue ran out (it was left): the raw leave step, else (a mark whose queue never began - every beat of it is
		// 0 s long) the measured leave.
		const int32 QueueEnd = A.MarkLeaveStep[I] != INDEX_NONE ? A.MarkLeaveStep[I] : (Left[I] ? Measured[I].LeaveStep : INDEX_NONE);
		TArray<int32> Begin;
		Begin.Init(INDEX_NONE, NumBeats);
		for (int32 B = 0; B < NumBeats; ++B)
		{
			const int32 Recorded = A.BeatBeginStep.IsValidIndex(I) && A.BeatBeginStep[I].IsValidIndex(B) ? A.BeatBeginStep[I][B] : INDEX_NONE;
			Begin[B] = Recorded != INDEX_NONE ? Recorded : QueueEnd; // not recorded = never queued: begins (and ends) as the mark is left
		}
		// The arrival rule's invariant: no beat begins before its mark arrives, and the first one begins exactly on the arrival.
		if (NumBeats > 0 && Begin[0] != INDEX_NONE && Measured[I].ArriveStep != INDEX_NONE)
		{
			bool bOrdered = Begin[0] == Measured[I].ArriveStep;
			for (int32 B = 0; B < NumBeats; ++B)
			{
				bOrdered &= Begin[B] == INDEX_NONE || Begin[B] >= Measured[I].ArriveStep;
			}
			if (!bOrdered)
			{
				const FString W = FString::Printf(TEXT("mark %s: arrival rule broken - arrive %.3fs, first beat begins %.3fs (a beat must not begin before its mark arrives)"),
					*Plan.Name, Measured[I].ArriveStep * R.Dt, Begin[0] * R.Dt);
				R.Warnings.AddUnique(W);
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
			}
		}
		for (int32 B = 0; B < NumBeats; ++B)
		{
			if (Begin[B] == INDEX_NONE)
			{
				continue; // cut off before this beat
			}
			int32 End = INDEX_NONE;
			if (B + 1 < NumBeats)
			{
				End = Begin[B + 1];
			}
			else
			{
				End = (bOpenEnded && Plan.Beats[B].Timing == TheatreRouteTiming::EBeatTiming::OpenEnded) ? LastStep : QueueEnd;
			}
			// Doc 84: a look-around records the clip it played. sitOn S3: a sit records its bench clip once that clip started (never the plan's
			// alone - a sit cut off before its clip records none, and theatre_py requires the clip only on a reached sitOn whose clip played).
			const bool bSitPlayed = R.Sit.IsSet() && I == R.Sit.Plan.MarkIndex && B == R.Sit.Plan.BeatIndex && A.SitPlayStep != INDEX_NONE;
			const bool bPlaysClip = (TheatreBeatClips::IsOverlayKind(Plan.Beats[B].Kind) || bSitPlayed) && !Plan.Beats[B].ClipPath.IsEmpty();
			const FSimRun::FOverlayPlay* Played = nullptr;
			for (const FSimRun::FOverlayPlay& P : A.Overlays)
			{
				Played = (P.Mark == I && P.Beat == B) ? &P : Played;
			}
			const TSharedPtr<FJsonValue> TimingRow = RouteTimingRow(Plan.Name, &Plan.Beats[B].Name, Begin[B], End, R.Dt, bPlaysClip ? Plan.Beats[B].ClipPath : FString());
			// Doc 95 C4a: a paired beat whose clip started records what it played and when / where it started (record_route_bake's
			// pair_clip / pair_clip_id / clip_start_seconds / clip_start_pose - never `clip`, see _route_bake_records A_BK_PAIR_CLIP).
			// clip_start_seconds = the PLAY-CALL step x dt, written exactly as every record time (TheatreFight::StepToSeconds), so the attacker's
			// bake gets the step back with SecondsToStep.
			for (int32 PairIdx = 0; PairIdx < R.PairPlays.Num(); ++PairIdx)
			{
				const FTheatreGenAnimBakeRun::FRoutePairPlay& Pair = R.PairPlays[PairIdx];
				const FSimRun::FPairRun* PairRun = A.PairRuns.IsValidIndex(PairIdx) ? &A.PairRuns[PairIdx] : nullptr;
				if (Pair.MarkIndex != I || Pair.BeatIndex != B)
				{
					continue;
				}
				if (PairRun && PairRun->PlayStep != INDEX_NONE)
				{
					const TSharedPtr<FJsonObject> RowObj = TimingRow->AsObject();
					RowObj->SetStringField(TEXT("pair_clip"), Pair.Clip.ObjectPath);
					RowObj->SetStringField(TEXT("pair_clip_id"), Pair.Facts.Entry.Id);
					RowObj->SetNumberField(TEXT("clip_start_seconds"), TheatreFight::StepToSeconds(PairRun->PlayStep, R.Dt));
					TArray<TSharedPtr<FJsonValue>> Pose;
					Pose.Add(MakeShared<FJsonValueNumber>(PairRun->StartFeet.X));
					Pose.Add(MakeShared<FJsonValueNumber>(PairRun->StartFeet.Y));
					Pose.Add(MakeShared<FJsonValueNumber>(PairRun->StartFeet.Z));
					Pose.Add(MakeShared<FJsonValueNumber>(PairRun->StartYawDeg));
					RowObj->SetArrayField(TEXT("clip_start_pose"), Pose);
					if (Pair.bRagdoll)
					{
						// Doc 95 C5: the ragdoll + its determinism gate (RULED 2026-10-11, lead "yes to 0.5 cm / 1°"): the sim pelvis on the take's
						// last step against the PREVIOUS simulation of this take in this editor session (Play or Record) - log both, PASS / FAIL.
						static TMap<FString, TPair<FVector, FQuat>> GPairLastPelvis;
						FString Gate = TEXT("no pelvis read");
						// Doc 95 "As built (get-up)": a get-up take compares only against the previous get-up simulation (the pelvis ends
						// standing, not lying); a stays-down take keeps its exact key.
						// Doc 95 "As built (beats after a get-up)": a take with beats after the get-up ends somewhere else again - its own key
						// (the beats' count), so adding one never reads FAIL against the take without it.
						const FString GateKey = !Pair.bGetsUp ? R.TakePath : Pair.AfterGetUpFrom == INDEX_NONE ? R.TakePath + TEXT("|getsUp")
							: FString::Printf(TEXT("%s|getsUp|after%d"), *R.TakePath, Pair.AfterGetUpMark.Beats.Num() - Pair.AfterGetUpFrom);
						if (PairRun->bHasPelvis)
						{
							if (const TPair<FVector, FQuat>* Prev = GPairLastPelvis.Find(GateKey))
							{
								const double Cm = FVector::Dist(Prev->Key, PairRun->PelvisCm);
								const double Deg = FMath::RadiansToDegrees(Prev->Value.AngularDistance(PairRun->PelvisRot));
								const bool bPass = Cm <= TheatreRouteMontage::GRagdollDeterminismCm && Deg <= TheatreRouteMontage::GRagdollDeterminismDeg;
								Gate = FString::Printf(TEXT("vs the previous simulation %s: %.3f cm / %.3f deg -> %s (gate %.1f cm / %.0f deg)"),
									*Prev->Key.ToString(), Cm, Deg, bPass ? TEXT("PASS") : TEXT("FAIL"), TheatreRouteMontage::GRagdollDeterminismCm, TheatreRouteMontage::GRagdollDeterminismDeg);
								if (!bPass)
								{
									R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the victim's ragdoll ended %.2f cm / %.2f deg from the previous simulation of this take (gate 0.5 cm / 1 deg)"),
										*Plan.Name, Cm, Deg));
								}
							}
							else
							{
								Gate = TEXT("first simulation of this take in this editor session - Record again to compare");
							}
							GPairLastPelvis.Add(GateKey, TPair<FVector, FQuat>(PairRun->PelvisCm, PairRun->PelvisRot));
						}
						UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR RAGDOLL %s/%s: %s | trigger %.4f (%s) | last-step pelvis %s rot %s | %s"),
							*Plan.Name, *Plan.Beats[B].Name,
							PairRun->RagdollStep != INDEX_NONE ? *FString::Printf(TEXT("started t=%.3fs at clip pos %.4f"), PairRun->RagdollStep * R.Dt, PairRun->RagdollPos) : TEXT("NEVER STARTED"),
							Pair.Ragdoll.NotifyTimeSec, *Pair.RagdollFrom, *PairRun->PelvisCm.ToString(), *PairRun->PelvisRot.Rotator().ToString(), *Gate);
						if (Pair.bGetsUp)
						{
							LogPairGetUpSummary(R, *PairRun, Plan.Name, Plan.Beats[B].Name, LastStep);
						}
						if (Pair.AfterGetUpFrom != INDEX_NONE)
						{
							// Doc 95 "As built (beats after a get-up)": what played after it, or why nothing did (a take warning: their rows are
							// written as starting - and ending - where the takedown's own queue ran out).
							if (PairRun->bAfterStarted)
							{
								UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR AFTER GETUP %s: %d beat(s) from t=%.3fs to %s | from feet %s yaw %.1f%s"),
									*Plan.Name, Pair.AfterGetUpMark.Beats.Num() - Pair.AfterGetUpFrom, PairRun->AfterStartStep * R.Dt,
									PairRun->bAfterDone ? *FString::Printf(TEXT("t=%.3fs"), PairRun->AfterEndStep * R.Dt) : TEXT("the end of the take (cut off)"),
									*PairRun->AfterStartFeet.ToString(), PairRun->AfterStartYawDeg,
									PairRun->bAfterFacesAttacker ? *FString::Printf(TEXT(" | faced %s's end spot (%.1f, %.1f)"), *Pair.AfterFaceAttackerName,
										PairRun->AfterAttackerEnd.FeetCm.X, PairRun->AfterAttackerEnd.FeetCm.Y) : TEXT(""));
							}
							else
							{
								const FString W = FString::Printf(TEXT("mark %s: the beats after the get-up did not play - %s"), *Plan.Name,
									PairRun->bGetUpRefused ? TEXT("the get-up was refused, so the victim stayed down")
									: PairRun->bGetUpExited ? TEXT("the take ended while it was still getting up")
									: TEXT("the take ended before its ragdoll came to rest"));
								R.Warnings.AddUnique(W);
								UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
							}
						}
					}
					if (Pair.Role == TEXT("attacker"))
					{
						// Doc 95 C4b: what the attacker aimed at (the victim numbers its input hash's pair token hashed) and the correction applied.
						auto Four = [](double X, double Y, double Z, double W)
						{
							TArray<TSharedPtr<FJsonValue>> V;
							for (const double C : { X, Y, Z, W })
							{
								V.Add(MakeShared<FJsonValueNumber>(C));
							}
							return V;
						};
						RowObj->SetNumberField(TEXT("pair_leader_clip_start_seconds"), Pair.LeaderClipStartSeconds);
						RowObj->SetArrayField(TEXT("pair_leader_clip_start_pose"), Four(Pair.LeaderPose.FeetCm.X, Pair.LeaderPose.FeetCm.Y, Pair.LeaderPose.FeetCm.Z, Pair.LeaderPose.YawDeg));
						const TheatreFight::FStartCorrection& Corr = PairRun->Correction;
						RowObj->SetArrayField(TEXT("pair_correction"), Four(Corr.DeltaCm.X, Corr.DeltaCm.Y, Corr.DeltaCm.Z, Corr.DeltaYawDeg));
						UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR %s/%s ATTACKER: clip play step %d vs %s's recorded play step %d (%+d) | correction %.2f cm / %+.2f deg%s | ready t=%.3fs, held %d step(s)"),
							*Plan.Name, *Plan.Beats[B].Name, PairRun->PlayStep, *Pair.LeaderName, Pair.LeaderPlayStep, PairRun->PlayStep - Pair.LeaderPlayStep,
							Corr.DistanceCm, Corr.DeltaYawDeg,
							(Corr.DistanceCm > TheatreFight::GStartCorrectionWarnCm || FMath::Abs(Corr.DeltaYawDeg) > TheatreFight::GStartCorrectionWarnDeg) ? TEXT(" - OVER 2 cm / 2 deg") : TEXT(""),
							PairRun->ReadyStep * R.Dt, PairRun->ReadyStep != INDEX_NONE ? PairRun->PlayStep - PairRun->ReadyStep : 0);
						if (Corr.DistanceCm > TheatreFight::GStartCorrectionWarnCm || FMath::Abs(Corr.DeltaYawDeg) > TheatreFight::GStartCorrectionWarnDeg)
						{
							R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the takedown's start was corrected %.1f cm / %.1f deg onto %s's recorded pose (over 2 cm / 2 deg: Re-place the mark)"),
								*Plan.Name, Corr.DistanceCm, Corr.DeltaYawDeg, *Pair.LeaderName));
						}
						// Doc 95 "As built (no wait at contact)": THE ARRIVAL line - planned vs actual arrival on the contact mark, the trim used,
						// the departure (planned delay + run-time hold), and the residue: steps stood on the mark before the clip besides the turn.
						// Over TheatreFight::GArrivalOnTimeSeconds that residue is the LAST-RESORT stand the lead ruled out: a warning with seconds.
						{
							const int32 ArriveStep = A.MarkArriveStep.IsValidIndex(I) ? A.MarkArriveStep[I] : INDEX_NONE;
							const int32 TurnSteps = FMath::RoundToInt(Pair.PlannedTurnSeconds / R.Dt);
							const int32 StoodSteps = ArriveStep != INDEX_NONE && PairRun->PlayStep != INDEX_NONE ? FMath::Max(0, PairRun->PlayStep - ArriveStep - TurnSteps) : 0;
							// Doc 95 (arrive facing): judged against the margin the arrival control aims early ON PURPOSE + the on-time noise
							// (TheatreFight::ArrivalOnTimeSteps: 2 + 4 = 6 steps at 72 Hz), not the whole stand against 0.06 s.
							const int32 OnTimeSteps = TheatreFight::ArrivalOnTimeSteps(R.Dt);
							const bool bStoodTooLong = !TheatreFight::IsArrivalStandOnTime(StoodSteps, R.Dt);
							const FString Trim = PairRun->TrimFirstStep == INDEX_NONE ? FString(TEXT("no trim"))
								: FString::Printf(TEXT("trimmed %d step(s) from t=%.3fs, slowest %.1f cm/s (%.0f%% of the leg's %.0f; floor %.0f, %d step(s) at it)"),
									PairRun->TrimSteps, PairRun->TrimFirstStep * R.Dt, PairRun->TrimMinCmS,
									PairRun->TrimLegCruiseCmS > 0.0 ? 100.0 * PairRun->TrimMinCmS / PairRun->TrimLegCruiseCmS : 0.0, PairRun->TrimLegCruiseCmS,
									Pair.TrimFloorCmS, PairRun->TrimFloorSteps);
							const FString Departure = Pair.DepartureStopIndex == INDEX_NONE ? FString(TEXT("departure: no stop before the takedown can wait"))
								: FString::Printf(TEXT("departure from %s: planned delay %.3fs%s, left t=%.3fs (planned t=%.3fs), run-time hold %d step(s)"),
									*R.Marks[Pair.DepartureStopIndex].Name, Pair.PlannedDepartureDelaySeconds, Pair.bDepartureElastic ? TEXT(" (in its elastic idle)") : TEXT(""),
									A.MarkLeaveStep.IsValidIndex(Pair.DepartureStopIndex) && A.MarkLeaveStep[Pair.DepartureStopIndex] != INDEX_NONE ? A.MarkLeaveStep[Pair.DepartureStopIndex] * R.Dt : -1.0,
									Pair.PlannedLeaveSeconds, PairRun->DepartureHoldSteps);
							UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR ARRIVAL %s/%s: arrived step %d (t=%.3fs) vs target %d (t=%.3fs, %+d) | planned arrival t=%.3fs (%+.2f frames) | %s | %s | clip step %d - stood %d step(s) (%.3fs) on the mark besides the %d-step turn (on time up to %d: the %d-step margin + %.2fs)%s"),
								*Plan.Name, *Plan.Beats[B].Name, ArriveStep, ArriveStep * R.Dt, Pair.TargetArriveStep, Pair.TargetArriveStep * R.Dt,
								ArriveStep != INDEX_NONE ? ArriveStep - Pair.TargetArriveStep : 0, Pair.PlannedArriveSeconds,
								ArriveStep != INDEX_NONE ? (ArriveStep * R.Dt - Pair.PlannedArriveSeconds) * R.Fps : 0.0,
								*Trim, *Departure, PairRun->PlayStep, StoodSteps, StoodSteps * R.Dt, TurnSteps,
								OnTimeSteps, TheatreFight::GArrivalTargetMarginSteps, TheatreFight::GArrivalOnTimeSeconds,
								bStoodTooLong ? TEXT(" - LAST RESORT: OVER the on-time limit") : TEXT(""));
							if (bStoodTooLong)
							{
								R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: %s stood %.2f s on its takedown mark before the clip (the arrival control and the departure hold could not take it: %s)"),
									*Plan.Name, *FPaths::GetCleanFilename(R.CharacterPath), StoodSteps * R.Dt,
									PairRun->TrimFloorSteps > 0 ? TEXT("the last leg was already trimmed to its floor") : PairRun->TrimFirstStep == INDEX_NONE ? TEXT("the last leg could not be trimmed") : TEXT("see PAIR ARRIVAL")));
							}
						}
					}
					const double PlannedStart = A.Solve.Solved.Marks.IsValidIndex(I) && Plan.Beats[B].OffsetSeconds.IsSet()
						? A.Solve.Solved.Marks[I].ArrivalTimeSec + *Plan.Beats[B].OffsetSeconds : -1.0;
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  PAIR %s/%s PLAYED: %s %s | beat began t=%.3fs, clip_start_seconds %.6f (record step %d; planned %s, %+.2f frames) | start pose %s yaw %.3fdeg | hand-back %s"),
						*Plan.Name, *Plan.Beats[B].Name, *Pair.Role, *Pair.Facts.Entry.Id, Begin[B] * R.Dt, TheatreFight::StepToSeconds(PairRun->PlayStep, R.Dt), PairRun->PlayStep,
						PlannedStart >= 0.0 ? *FString::Printf(TEXT("%.3fs"), PlannedStart) : TEXT("unknown"),
						PlannedStart >= 0.0 ? (PairRun->PlayStep * R.Dt - PlannedStart) * R.Fps : 0.0,
						*PairRun->StartFeet.ToString(), PairRun->StartYawDeg,
						PairRun->HandBackStep != INDEX_NONE ? *FString::Printf(TEXT("t=%.3fs at %s yaw %.3fdeg"), PairRun->HandBackStep * R.Dt, *PairRun->HandBackFeet.ToString(), PairRun->HandBackYawDeg)
							: TEXT("- (still playing at the end)"));
				}
				else if (End != INDEX_NONE)
				{
					// A complete take whose takedown beat ran but whose clip never started is not the take that was authored.
					Abort(FString::Printf(TEXT("internal: mark %s beat %s: the takedown beat ran (t=%.3fs..%.3fs) but its clip never started - nothing written."),
						*Plan.Name, *Plan.Beats[B].Name, Begin[B] * R.Dt, End * R.Dt));
					return false;
				}
			}
			Timings.Add(TimingRow);
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  beat %s/%s (%s): began %s, ended %s%s"), *Plan.Name, *Plan.Beats[B].Name, *Plan.Beats[B].Kind,
				*FString::Printf(TEXT("%.3fs"), Begin[B] * R.Dt), End == INDEX_NONE ? TEXT("- (cut off)") : *FString::Printf(TEXT("%.3fs"), End * R.Dt),
				!bPlaysClip ? TEXT("") : *FString::Printf(TEXT(" | clip %s: planned %.3fs of a %.3fs beat; montage started %s, gone %s"), *Plan.Beats[B].ClipPath,
					Plan.Beats[B].ClipSeconds.Get(0.0), Plan.Beats[B].DurationSeconds.Get(0.0),
					Played ? *FString::Printf(TEXT("t=%.3fs"), Played->StartStep * R.Dt) : TEXT("NEVER"),
					Played && Played->EndStep != INDEX_NONE ? *FString::Printf(TEXT("t=%.3fs"), Played->EndStep * R.Dt) : TEXT("- (still playing at the end)")));
			if (bPlaysClip && !Played && End != INDEX_NONE)
			{
				const FString W = FString::Printf(TEXT("mark %s beat %s: its clip %s never started although the beat ran - the look-around was NOT played"),
					*Plan.Name, *Plan.Beats[B].Name, *Plan.Beats[B].ClipPath);
				R.Warnings.AddUnique(W);
				UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  %s"), *W);
			}
		}
	}
	if (!bCutOff && Timings.Num() != ExpectedRows)
	{
		Abort(FString::Printf(TEXT("internal: a complete take produced %d timing rows for %d marks + beats - nothing written."), Timings.Num(), ExpectedRows));
		return false;
	}

	// ---- Fall v1: what the fall did (log only - record_route_bake takes no extra timing keys; the fall beat's row is the open-ended row
	// above, from its start to the end of the take) and its determinism gate: the victim's C5 rule (sim pelvis on the take's LAST step against
	// the previous simulation of this take in this editor session, 0.5 cm / 1 deg), under its own key so a fall never compares against a
	// takedown. The root determinism re-run (CompareRoots) covers the ragdoll window as it does the victim's.
	if (R.Fall.IsSet())
	{
		const FString& FallMark = R.Marks[R.Fall.MarkIndex].Name;
		if (A.FallStep == INDEX_NONE)
		{
			if (!bCutOff)
			{
				// A complete take whose fall never started is not the take that was authored (it would be written standing).
				Abort(FString::Printf(TEXT("internal: mark %s beat %s: the take completed but the fall's ragdoll never started - nothing written."), *FallMark, *R.Fall.BeatName));
				return false;
			}
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  FALL %s/%s: NEVER STARTED (the take was cut off before it)"), *FallMark, *R.Fall.BeatName);
		}
		else
		{
			static TMap<FString, TPair<FVector, FQuat>> GFallLastPelvis;
			// Keyed per variant (code review 2026-11-11): a plain fall and an "already down" fall (ragdoll 3 s before the shot) end differently.
			const FString GateKey = R.TakePath + (R.bFallAlreadyDown ? TEXT("|fall|alreadyDown") : TEXT("|fall"));
			FString Gate = TEXT("no pelvis read");
			if (A.bFallHasPelvis)
			{
				if (const TPair<FVector, FQuat>* Prev = GFallLastPelvis.Find(GateKey))
				{
					const double Cm = FVector::Dist(Prev->Key, A.FallPelvisCm);
					const double Deg = FMath::RadiansToDegrees(Prev->Value.AngularDistance(A.FallPelvisRot));
					const bool bPass = Cm <= TheatreRouteMontage::GRagdollDeterminismCm && Deg <= TheatreRouteMontage::GRagdollDeterminismDeg;
					Gate = FString::Printf(TEXT("vs the previous simulation %s: %.3f cm / %.3f deg -> %s (gate %.1f cm / %.0f deg)"),
						*Prev->Key.ToString(), Cm, Deg, bPass ? TEXT("PASS") : TEXT("FAIL"), TheatreRouteMontage::GRagdollDeterminismCm, TheatreRouteMontage::GRagdollDeterminismDeg);
					if (!bPass)
					{
						R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the fall's ragdoll ended %.2f cm / %.2f deg from the previous simulation of this take (gate 0.5 cm / 1 deg)"),
							*FallMark, Cm, Deg));
					}
				}
				else
				{
					Gate = TEXT("first simulation of this take in this editor session - Record again to compare");
				}
				GFallLastPelvis.Add(GateKey, TPair<FVector, FQuat>(A.FallPelvisCm, A.FallPelvisRot));
			}
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  FALL %s/%s: ragdoll started t=%.3fs (beat reached t=%.3fs), recorded to t=%.3fs (%.3fs down) | at the trigger: feet %s yaw %.3fdeg, driver %.2f cm/s, pelvis %s | last-step pelvis %s rot %s | %s"),
				*FallMark, *R.Fall.BeatName, A.FallStep * R.Dt, A.FallDispatchStep * R.Dt, LastStep * R.Dt, (LastStep - A.FallStep) * R.Dt,
				*A.FallStartFeet.ToString(), A.FallStartYawDeg, A.FallDriverSpeedCmS,
				A.FallPelvisSpeedCmS >= 0.0 ? *FString::Printf(TEXT("%.2f cm/s"), A.FallPelvisSpeedCmS) : TEXT("unknown"),
				*A.FallPelvisCm.ToString(), *A.FallPelvisRot.Rotator().ToString(), *Gate);
		}
	}

	// ---- sitOn S3: the summary (the grep key "  SIT SUMMARY"). A COMPLETE take whose sit never reached its idle loop is not the take that was
	// authored (it would be written standing / mid-clip): nothing written. A cut-off take says how far it got.
	if (R.Sit.IsSet())
	{
		const TheatreRouteSit::FSitPlan& SP = R.Sit.Plan;
		if (A.SitSeatedStep == INDEX_NONE)
		{
			if (!bCutOff)
			{
				Abort(FString::Printf(TEXT("internal: mark %s beat %s: the take completed but the character never sat down (%s) - nothing written."),
					*SP.MarkName, *SP.BeatName, A.SitPlayStep == INDEX_NONE ? TEXT("the bench clip never started") : TEXT("the bench clip never reached its settle pos")));
				return false;
			}
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  SIT SUMMARY %s/%s: NOT SEATED (the take was cut off %s)"), *SP.MarkName, *SP.BeatName,
				A.SitPlayStep == INDEX_NONE ? TEXT("before the bench clip") : TEXT("inside the bench clip"));
		}
		else
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  SIT SUMMARY %s/%s: %s (%s) | beat reached t=%.3fs, clip started t=%.3fs, seated t=%.3fs, held to t=%.3fs (%.3fs seated) | seated drift after the crossfade %.3f cm | pelvis %s from the seat point | contact %s"),
				*SP.MarkName, *SP.BeatName, *SP.Chosen().Direction, *SP.Clip.IntoPath, A.SitDispatchStep * R.Dt, A.SitPlayStep * R.Dt, A.SitSeatedStep * R.Dt,
				LastStep * R.Dt, (LastStep - A.SitSeatedStep) * R.Dt, A.SitMaxSeatedDriftCm,
				A.SitPelvisOffCm >= 0.0 ? *FString::Printf(TEXT("%.2fcm"), A.SitPelvisOffCm) : TEXT("unknown"),
				A.bSitHasContact ? *FString::Printf(TEXT("%+.2fcm vs the probed seat top"), A.SitContactZ - SP.Seat.Location.Z) : TEXT("not measured"));
			if (A.SitMaxSeatedDriftCm > 0.5)
			{
				// MY number (two-way, a warning only): nothing should move the root once seated; 0.5 cm is the settle rule's own tolerance.
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the seated character drifted %.2f cm after sitting down"), *SP.MarkName, A.SitMaxSeatedDriftCm));
			}
		}
	}

	// ---- Slice X5: one record row per traversal the bake PLAYED (lead D3, additive): the MEASURED hand-off / hand-back steps (seconds
	// from the shot's first frame), the clip, the obstacle, the crossing (the pinned / derived point + direction), take-off and landing as
	// planned, the rise, the source and the planner's decision. A cut-off before its hand-off: no row; inside its clip: no hand-back.
	namespace RC = TheatreRouteCrossing;
	TArray<TSharedPtr<FJsonValue>> TraversalRows;
	for (int32 T = 0; T < R.Traversals.Num(); ++T)
	{
		const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P = R.Traversals[T];
		const FSimRun::FTraversalRun& TR = A.TraversalRuns.IsValidIndex(T) ? A.TraversalRuns[T] : FSimRun::FTraversalRun();
		const FString& MarkName = R.Marks[P.Item.Event.MarkIndex].Name;
		if (TR.HandOffStep == INDEX_NONE || (!bCutOff && TR.HandBackStep == INDEX_NONE))
		{
			if (!bCutOff)
			{
				Abort(FString::Printf(TEXT("internal: a complete take never %s the traversal at mark %s - nothing written."),
					TR.HandOffStep == INDEX_NONE ? TEXT("handed off to") : TEXT("took the root back from"), *MarkName));
				return false;
			}
			if (TR.HandOffStep == INDEX_NONE)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TRAVERSAL %s NOT REACHED (cut off at t=%.3fs; planned take-off %.3fs)"), *MarkName, LastStep * R.Dt, P.Piece.TakeOffTimeSec);
				continue;
			}
		}
		if (P.Item.Resolved.bJump)
		{
			// Doc 91 step 5b: the jump row (TheatreRouteJump::MakeJumpRecordRow - kind "jump", class jump | drop, NO obstacle_path / clip /
			// height_cm, cross_point = the landing, cross_direction = take-off -> landing, plus the measured jump numbers; never a null).
			const TheatreRouteJump::FJumpLegResult& J = P.Item.Resolved.Jump;
			TheatreRouteJump::FJumpRecordFacts F;
			F.Mark = MarkName;
			F.Source = TheatreRouteTraversal::LexToString(P.Item.Event.Source);
			F.Class = TheatreRouteJump::JumpClassName(J);
			F.Decision = P.Decision;
			F.TakeOff = J.TakeOff;
			F.Landing = J.Landing;
			F.HandOffSeconds = TR.HandOffStep * R.Dt;
			if (TR.HandBackStep != INDEX_NONE)
			{
				F.HandBackSeconds = TR.HandBackStep * R.Dt;
			}
			F.GapCm = J.GapCm;
			F.DropCm = J.DropCm;
			F.FlightSteps = TR.JumpFlight.Steps > 0 ? TR.JumpFlight.Steps : J.Plan.Steps;
			F.FlightSeconds = F.FlightSteps * R.Dt;
			F.ApexCm = TR.JumpFlight.Steps > 0 ? TR.JumpFlight.ApexOverTakeOffCm : J.ApexCm;
			F.TakeOffSpeedCmS = P.Item.Resolved.EntrySpeedCmS;
			F.HandOffSpeedCmS = TR.HandOffSpeedCmS;
			if (TR.bJumpLanded)
			{
				F.TouchdownVzCmS = TR.JumpTouchdownVzCmS;
				F.LandingErrorCm = TR.JumpLandingErrorCm;
				F.ContactSteps = TR.JumpContactSteps;
			}
			TraversalRows.Add(MakeShared<FJsonValueObject>(TheatreRouteJump::MakeJumpRecordRow(F)));
			// The check script's grep key, as for a clip ("  TRAVERSAL <mark> PLAYED"): measured vs the preview's planned times, in frames.
			const double HandOffDeltaFrames = (TR.HandOffStep * R.Dt - P.Piece.TakeOffTimeSec) * R.Fps;
			const double TouchdownDeltaFrames = TR.HandBackStep == INDEX_NONE ? 0.0 : (TR.HandBackStep * R.Dt - P.Piece.LandingTimeSec) * R.Fps;
			// Route-baker/10: "planned take-off" speed = the run-up's for a run-up jump (the approach for any other), plus when the run-up began.
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TRAVERSAL %s PLAYED: source %s, %s (gap %.0fcm, drop %.0fcm) | flight %s, launch %.1f cm/s%s | hand-off t=%.3fs (planned take-off %.3fs, %+.2f frames) at %.1f cm/s (planned take-off speed %.1f) | %s"),
				*MarkName, *F.Source, *F.Class, J.GapCm, J.DropCm, TheatreRouteJump::JumpFlightName(J.Flight),
				TR.JumpFlight.Steps > 0 ? TR.JumpFlight.HorizontalSpeedCmS : J.LaunchSpeedCmS,
				J.RunUpSpeedCmS <= 0.0 ? TEXT("") : TR.RunUpStartStep == INDEX_NONE ? TEXT(" | run-up start not noted")
					: *FString::Printf(TEXT(" | run-up began t=%.3fs (planned %.3fs, %+.2f frames) at %.1f cm/s"), TR.RunUpStartStep * R.Dt, P.Piece.RunUpStartTimeSec,
						(TR.RunUpStartStep * R.Dt - P.Piece.RunUpStartTimeSec) * R.Fps, TR.RunUpStartSpeedCmS),
				TR.HandOffStep * R.Dt, P.Piece.TakeOffTimeSec, HandOffDeltaFrames, TR.HandOffSpeedCmS, F.TakeOffSpeedCmS,
				TR.HandBackStep == INDEX_NONE ? *FString(TEXT("touchdown - (cut off in flight)"))
					: *FString::Printf(TEXT("touchdown t=%.3fs (planned %.3fs, %+.2f frames) at %s, landing error %.3fcm, %d steps, apex %.1fcm, touchdown vz %.1f cm/s, contact steps %d"),
						TR.HandBackStep * R.Dt, P.Piece.LandingTimeSec, TouchdownDeltaFrames, *TR.JumpTouchdownFeet.ToString(), TR.JumpLandingErrorCm,
						F.FlightSteps, F.ApexCm, TR.JumpTouchdownVzCmS, TR.JumpContactSteps));
			// Route-baker/10 (lead "Run it off"): the run-off after the touchdown - log only (the record is unchanged).
			if (P.Item.Leg.RunOffDecelCmS2 > 0.0)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TRAVERSAL %s RUN-OFF: %s"), *MarkName, TR.RunOffStartStep == INDEX_NONE
					? TEXT("not run (landed on the GOAL / a STOP arrived at the landing, or cut off)")
					: TR.RunOffEndStep == INDEX_NONE ? *FString::Printf(TEXT("began t=%.3fs, still running when the take ended"), TR.RunOffStartStep * R.Dt)
					: *FString::Printf(TEXT("t=%.3fs -> t=%.3fs (%.3fs), %d section(s), the last %.1fcm from its start, ended %s at %.1f cm/s"), TR.RunOffStartStep * R.Dt,
						TR.RunOffEndStep * R.Dt, (TR.RunOffEndStep - TR.RunOffStartStep) * R.Dt, TR.RunOffSections, TR.RunOffEndWalkedCm, *TR.RunOffEndHow, TR.RunOffEndSpeedCmS));
			}
			if (FMath::Abs(HandOffDeltaFrames) > 1.0 || FMath::Abs(TouchdownDeltaFrames) > 1.0)
			{
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the %s played more than a frame off the plan (take-off %+.2f frames, touchdown %+.2f frames)"),
					*MarkName, *F.Class, HandOffDeltaFrames, TouchdownDeltaFrames));
			}
			continue;
		}
		const RC::FCrossingGeometry& G = P.Item.Resolved.Geometry;
		auto Vec = [](const FVector& V)
		{
			TArray<TSharedPtr<FJsonValue>> A3;
			A3.Add(MakeShared<FJsonValueNumber>(V.X));
			A3.Add(MakeShared<FJsonValueNumber>(V.Y));
			A3.Add(MakeShared<FJsonValueNumber>(V.Z));
			return A3;
		};
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("mark"), MarkName);
		Row->SetStringField(TEXT("source"), TheatreRouteTraversal::LexToString(P.Item.Event.Source));
		Row->SetStringField(TEXT("kind"), P.Item.Event.Kind);
		Row->SetStringField(TEXT("class"), RC::TraversalClassName(G.Class));
		Row->SetStringField(TEXT("obstacle_path"), P.Item.Event.ObstaclePath);
		Row->SetStringField(TEXT("clip"), P.Item.Resolved.Entry.ObjectPath);
		if (P.RiseCm.IsSet())
		{
			Row->SetNumberField(TEXT("rise_cm"), *P.RiseCm);
		}
		Row->SetNumberField(TEXT("height_cm"), G.HeightCm);
		Row->SetNumberField(TEXT("hand_off_seconds"), TR.HandOffStep * R.Dt);
		if (TR.HandBackStep != INDEX_NONE)
		{
			Row->SetNumberField(TEXT("hand_back_seconds"), TR.HandBackStep * R.Dt);
		}
		Row->SetArrayField(TEXT("cross_point"), Vec(G.CrossPoint));
		Row->SetArrayField(TEXT("cross_direction"), Vec(G.CrossDirection));
		Row->SetArrayField(TEXT("take_off"), Vec(P.Item.Resolved.Crossing.TakeOff));
		Row->SetArrayField(TEXT("landing"), Vec(P.Item.Resolved.Crossing.Landing));
		Row->SetStringField(TEXT("decision"), P.Decision);
		const bool bVaultDrop = IsVaultDropPlay(P);
		if (bVaultDrop)
		{
			// 2026-11-11 (decision 5d): a vault-then-drop row also carries the FALL's numbers (theatre_py accepts them on a vault / hurdle row
			// only when its decision carries "|vaultdrop="). Only what is known and in range; never a null.
			const TheatreRouteJump::FVaultDropResult& V = P.Item.Resolved.VaultDrop;
			const int32 FlightSteps = TR.JumpFlight.Steps > 0 ? TR.JumpFlight.Steps : V.Plan.Steps;
			Row->SetNumberField(TEXT("drop_cm"), FMath::Max(0.0, V.DropCm));
			if (FlightSteps >= 1)
			{
				Row->SetNumberField(TEXT("flight_steps"), FlightSteps);
				Row->SetNumberField(TEXT("flight_seconds"), FlightSteps * R.Dt);
			}
			const double ApexCm = TR.JumpFlight.Steps > 0 ? TR.JumpFlight.ApexOverTakeOffCm : V.Plan.ApexOverTakeOffCm;
			if (FMath::IsFinite(ApexCm))
			{
				Row->SetNumberField(TEXT("apex_cm"), ApexCm);
			}
			if (TR.bJumpLanded)
			{
				Row->SetNumberField(TEXT("touchdown_vz_cm_s"), TR.JumpTouchdownVzCmS);
				Row->SetNumberField(TEXT("landing_error_cm"), FMath::Max(0.0, TR.JumpLandingErrorCm));
				Row->SetNumberField(TEXT("contact_steps"), FMath::Max(0, TR.JumpContactSteps));
			}
		}
		TraversalRows.Add(MakeShared<FJsonValueObject>(Row));
		// The check script's grep key: measured vs the preview's planned times, in frames, and where the clip left the root.
		const double HandOffDeltaFrames = (TR.HandOffStep * R.Dt - P.Piece.TakeOffTimeSec) * R.Fps;
		const FString Back = TR.HandBackStep == INDEX_NONE ? FString(TEXT("hand-back - (cut off inside the clip)"))
			: FString::Printf(TEXT("hand-back t=%.3fs (planned landing %.3fs, %+.2f frames, %s) at %s, %.2fcm from the planned landing %s"),
				TR.HandBackStep * R.Dt, P.Piece.LandingTimeSec, (TR.HandBackStep * R.Dt - P.Piece.LandingTimeSec) * R.Fps, *TR.HandBackHow,
				*TR.HandBackFeet.ToString(), FVector::Dist(TR.HandBackFeet, P.Item.Resolved.Crossing.Landing), *P.Item.Resolved.Crossing.Landing.ToString());
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TRAVERSAL %s PLAYED: source %s, %s over %s, clip %s | hand-off t=%.3fs (planned take-off %.3fs, %+.2f frames) at %.1f cm/s | %s"),
			*MarkName, TheatreRouteTraversal::LexToString(P.Item.Event.Source), RC::TraversalClassName(G.Class), *P.Item.Event.ObstaclePath,
			*P.Item.Resolved.Entry.ObjectPath, TR.HandOffStep * R.Dt, P.Piece.TakeOffTimeSec, HandOffDeltaFrames, TR.HandOffSpeedCmS, *Back);
		if (FMath::Abs(HandOffDeltaFrames) > 1.0 || (TR.HandBackStep != INDEX_NONE && FMath::Abs((TR.HandBackStep * R.Dt - P.Piece.LandingTimeSec) * R.Fps) > 1.0))
		{
			R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the traversal played more than a frame off the plan (hand-off %+.2f frames%s)"), *MarkName, HandOffDeltaFrames,
				TR.HandBackStep != INDEX_NONE ? *FString::Printf(TEXT(", hand-back %+.2f frames"), (TR.HandBackStep * R.Dt - P.Piece.LandingTimeSec) * R.Fps) : TEXT("")));
		}
		// 2026-11-11 (decision 5c): THE 3D LANDING CHECK for every clip traversal - where the root was handed back (a vault-then-drop: where
		// its fall touched down) against the planned landing, warned past GClipLandingCheckCm (as the jumps' gate is). Never silently
		// passed: one grep-able line per played traversal. The record's rows are unchanged by it (a warning only).
		if (TR.HandBackStep != INDEX_NONE)
		{
			const FVector Landed = bVaultDrop && TR.bJumpLanded ? TR.JumpTouchdownFeet : TR.HandBackFeet;
			const double LandingCheckCm = FVector::Dist(Landed, P.Item.Resolved.Crossing.Landing);
			const bool bLandingCheck = LandingCheckCm <= GClipLandingCheckCm;
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  TRAVERSAL %s LANDING CHECK: %s landed at %s, %.2fcm (3D) from the planned landing %s (check %.0f cm: %s)%s"),
				*MarkName, bVaultDrop ? *FlightClassName(P) : RC::TraversalClassName(G.Class), *Landed.ToString(), LandingCheckCm,
				*P.Item.Resolved.Crossing.Landing.ToString(), GClipLandingCheckCm, bLandingCheck ? TEXT("PASS") : TEXT("WARN"),
				bVaultDrop ? *FString::Printf(TEXT(" | the clip let go at t=%.3fs at %s, %.2fcm from the planned C"), TR.VaultDropHandOffStep * R.Dt,
					*TR.VaultDropHandOffFeet.ToString(), FVector::Dist(TR.VaultDropHandOffFeet, P.Item.Resolved.VaultDrop.HandOff)) : TEXT(""));
			if (!bLandingCheck)
			{
				R.Warnings.AddUnique(FString::Printf(TEXT("mark %s: the %s landed %.1f cm from its planned landing (check %.0f cm)"),
					*MarkName, bVaultDrop ? *FlightClassName(P) : RC::TraversalClassName(G.Class), LandingCheckCm, GClipLandingCheckCm));
			}
		}
	}

	// ---- Doc 92 P4: the CAPTURE is complete - everything the commit reads, off the run. A simulate-only run (the bar's Play) keeps it
	// instead of writing; a bake commits it at once, exactly as before the split.
	const TSharedPtr<FTheatreRoutePreviewKept> Captured = MakeShared<FTheatreRoutePreviewKept>();
	{
		FTheatreRoutePreviewKept& K = *Captured;
		K.TakePath = R.TakePath;
		K.StagePath = R.StagePath;
		K.ShotId = R.ShotId;
		K.Shot = R.Shot;
		K.StageActor = R.StageActor;
		K.CharacterPath = R.CharacterPath;
		K.Binding = R.Binding;
		K.Cal = R.Cal;
		K.InputHash = R.InputHash;
		K.ProjectedInputHash = R.ProjectedInputHash;
		K.SyncBasis = R.Options.SyncBasis;
		K.IslandId = R.IslandId;
		K.IslandHash = R.IslandHash;
		K.Fingerprint = R.Fingerprint;
		// The exact arguments StartRouteBake computed R.Fingerprint with, so a reuse check recomputes the same string.
		K.bFingerprintWithBeatClipList = R.OverlayMontages.Num() > 0;
		K.bFingerprintWithTraversalClips = R.Traversals.Num() > 0;
		for (const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P : R.Traversals)
		{
			const int32 M = P.Item.Event.MarkIndex;
			K.FingerprintTraversalDecisions.Add(FString::Printf(TEXT("%s=%s"), R.RoutePlan.Marks.IsValidIndex(M) ? *R.RoutePlan.Marks[M].Name : *FString::FromInt(M), *P.Decision));
		}
		K.bFingerprintWithSync = R.RouteSyncs.Num() > 0;
		K.bFingerprintWithPairs = R.PairPlays.Num() > 0; // doc 95 C4a
		K.bFingerprintWithGetUp = R.PairPlays.ContainsByPredicate([](const FTheatreGenAnimBakeRun::FRoutePairPlay& P) { return P.bGetsUp; }); // doc 95 get-up
		K.bFingerprintWithStride = (R.DepartStep < 0 && !R.bFallAlreadyDown) || R.ArrivalTurns.Num() > 0; // doc 103 (an already-down fall's pre-roll start is not a stride)
		K.bFingerprintWithUpper = R.Upper.IsValid(); // doc 108
		K.bFingerprintWithFall = R.Fall.IsSet(); // fall v1
		K.bFingerprintWithVaultDrop = R.Traversals.ContainsByPredicate([](const FTheatreGenAnimBakeRun::FRouteTraversalPlay& P) { return IsVaultDropPlay(P); }); // 2026-11-11
		K.bFingerprintWithSit = R.Sit.IsSet(); // 2026-11-11 sitOn S3
		K.bFingerprintWithLoose = R.bRouteLoose; // doc 129
		K.bFingerprintWithRig = R.bRouteRig; // B5
		K.SitFingerprintValue = R.Sit.IsSet() ? TheatreRouteSit::SitFingerprintValue(R.Sit.Plan.Catalogue.Md5) : FString();
		if (R.Upper.IsValid())
		{
			K.UpperRefs = R.Upper->Refs;
		}
		for (const FTheatreGenAnimBakeRun::FRouteSyncBake& S : R.RouteSyncs)
		{
			// Doc 94 s12 point 3: the leader arrival this follower was baked against, from the SAME snapshot as the input hash.
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("mark"), S.MarkName);
			Row->SetNumberField(TEXT("leader_arrive_seconds"), S.LeaderArriveSeconds);
			K.SyncBasisRows.Add(MakeShared<FJsonValueObject>(Row));
		}
		K.ShotStartFrame = R.ShotStartFrame;
		K.ShotEndFrame = R.ShotEndFrame;
		K.CacheStartFrame = R.CacheStartFrame;
		K.RouteCacheFrames = A.PreRollFrames;
		K.RouteCacheFrames.Append(A.Frames);
		K.NumFrames = K.RouteCacheFrames.Num();
		K.NumPreRollFrames = A.PreRollFrames.Num();
		K.Fps = R.Fps;
		K.RouteFile = R.RouteFile;
		K.Outcome = R.Outcome;
		K.CutOffSeconds = bCutOff ? LastStep * R.Dt : -1.0;
		K.Timings = MoveTemp(Timings);
		K.TraversalRows = MoveTemp(TraversalRows);
		K.Warnings = R.Warnings;
	}
	R.NumFrames = Captured->NumFrames;
	if (R.Options.bSimulateOnly)
	{
		return FinishRoutePreview(Current, Captured); // (review fix 12: a preview never copies the frames onto the run - only the verify reads them)
	}
	R.RouteCacheFrames = Captured->RouteCacheFrames; // the shared verify phases read the frames written

	// ---- WRITE. Last chance to refuse: the sequence writes the lay of R.Shot, meaningful only while that shot is still loaded.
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
		Session->MarkCommitted(); // from here failures go through Finish, never Abort (a cancel is refused)
	}
	FTheatreRouteCommitOutcome Commit;
	const bool bRecorded = CommitRouteResult(*Captured, Commit);
	R.CachePath = Commit.CachePath;
	R.bActivated = Commit.bActivated;
	R.RecordState = Commit.RecordState;
	if (!bRecorded)
	{
		Finish(false, Commit.Error);
		return false;
	}
	if (!R.bActivated)
	{
		Finish(true, Commit.Error);
		return false;
	}
	if (!R.Options.bVerifyAfterActivate)
	{
		Finish(true, FString());
		return false;
	}
	R.VerifyResult = TEXT("waiting for the stage actor");
	R.Phase = EBakePhase::AwaitResync; // the shared verify phases (OnCoreTick) read R.CacheStartFrame / R.RouteCacheFrames for a Route run
	R.ResyncWaitStart = FPlatformTime::Seconds();
	BroadcastProgress(R.TakePath, 0.97f, NSLOCTEXT("TheatreGenAnimBaker", "Verifying", "Verifying"));
	return KeepTicking();
}

// =====================================================================================================================
// Doc 92 P4: the Route COMMIT - reserve -> write -> record -> activate. FinalizeRoute's write sequence, moved verbatim (same calls, same
// order, same log lines) so that a bake and Record's commit of a kept Play result are one code path. Never calls Finish / Abort.
// =====================================================================================================================

bool UTheatreGenAnimBaker::CommitRouteResult(const FTheatreRoutePreviewKept& K, FTheatreRouteCommitOutcome& Out)
{
	Out = FTheatreRouteCommitOutcome();
	AUsdStageActor* StageActor = K.StageActor.Get();
	USkeletalMeshComponent* Target = StageActor ? Cast<USkeletalMeshComponent>(StageActor->GetGeneratedComponent(K.Binding.SkeletonPath)) : nullptr;
	if (!Target)
	{
		Out.Error = TEXT("the stage actor / the character's generated skeletal mesh component is gone - nothing written.");
		return false;
	}
	BroadcastProgress(K.TakePath, 0.88f, NSLOCTEXT("TheatreGenAnimBaker", "Writing", "Writing cache"));
	{
		// ONLY now: the reservation creates the version directory, so nothing exists for a failed / cancelled / refused simulation.
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), K.StagePath);
		Kwargs->SetStringField(TEXT("shot"), K.ShotId);
		Kwargs->SetStringField(TEXT("take_path"), K.TakePath);
		TSharedPtr<FJsonValue> PathResult;
		FString PyError;
		if (!TheatreGenAnim::CallPython(TEXT("animlib.new_route_artifact_path"), Kwargs, PathResult, PyError)
			|| !PathResult.IsValid() || !PathResult->TryGetString(Out.CachePath) || Out.CachePath.IsEmpty())
		{
			Out.Error = FString::Printf(TEXT("animlib.new_route_artifact_path failed: %s"), *PyError);
			return false;
		}
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  artifact path reserved: %s"), *Out.CachePath);
	{
		TheatreGenAnim::FWriteParams Params;
		Params.CacheFilePath = Out.CachePath;
		Params.StartTimeCode = K.CacheStartFrame; // 5 s before the shot: the stored pre-roll is the cache's first frames
		Params.TimeCodesPerSecond = K.Fps;
		Params.FramesPerSecond = static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage().GetFramesPerSecond();
		Params.Frames = K.RouteCacheFrames;
		// B5: a converted character is written through its own retarget (TheatreRouteRig), never the proxy's locals.
		TArray<TArray<FTransform>> RigWorld;
		if (K.bFingerprintWithRig)
		{
			FString RigError;
			TArray<FString> RigLog;
			const bool bRig = TheatreRouteRig::RetargetCalibrated(K.Cal, K.RouteCacheFrames, K.Fps, RigWorld, RigError, RigLog);
			for (const FString& Line : RigLog)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("%s"), *Line);
			}
			if (!bRig)
			{
				Out.Error = FString::Printf(TEXT("the converted-character retarget refused: %s. Nothing written."), *RigError);
				return false;
			}
			Params.TargetWorld = &RigWorld;
		}
		TArray<FString> WriterLog;
		if (!TheatreGenAnim::WriteCache(*Target, static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage(), K.Binding, K.Cal, Params, WriterLog))
		{
			Out.Error = FString::Printf(TEXT("the cache writer refused (LogTheatreGenAnimCache above); take unchanged. The reserved version folder %s may remain, empty."),
				*FPaths::GetPath(Out.CachePath));
			return false;
		}
#if USE_USD_SDK && WITH_EDITOR
		FString JointError;
		if (!AssertCacheJoints(Out.CachePath, K.Binding.Joints, JointError))
		{
			Out.Error = FString::Printf(TEXT("JOINT ORDER ASSERTION on the written cache failed: %s Not recorded, not activated (orphan artifact left on disk)."), *JointError);
			return false;
		}
#endif
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  cache written: %d frames %d..%d (%d stored before the shot's first frame %d), joints == bound Skeleton order (%d)."),
			K.NumFrames, K.CacheStartFrame, K.CacheStartFrame + K.NumFrames - 1, K.NumPreRollFrames, K.ShotStartFrame, K.Binding.Joints.Num());
	}

	// ---- RECORD (record_route_bake: the island record, then the take record, each saved). The hashes are the SNAPSHOT's.
	BroadcastProgress(K.TakePath, 0.93f, NSLOCTEXT("TheatreGenAnimBaker", "Recording", "Recording bake"));
	FString IslandBakeId;
	{
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), K.StagePath);
		Kwargs->SetStringField(TEXT("shot"), K.ShotId);
		Kwargs->SetStringField(TEXT("take_path"), K.TakePath);
		Kwargs->SetStringField(TEXT("artifact"), Out.CachePath);
		Kwargs->SetStringField(TEXT("island_id"), K.IslandId);
		Kwargs->SetStringField(TEXT("island_hash"), K.IslandHash);
		Kwargs->SetStringField(TEXT("input_hash"), K.InputHash);
		Kwargs->SetArrayField(TEXT("timings"), K.Timings);
		if (K.TraversalRows.Num() > 0)
		{
			Kwargs->SetArrayField(TEXT("traversals"), K.TraversalRows); // slice X5; absent = the pre-X5 call, byte for byte
		}
		if (K.SyncBasisRows.Num() > 0)
		{
			Kwargs->SetArrayField(TEXT("sync_basis"), K.SyncBasisRows); // doc 94 S6; absent = the pre-S6 call, byte for byte
		}
		Kwargs->SetStringField(TEXT("solver_fingerprint"), K.Fingerprint);
		Kwargs->SetNumberField(TEXT("sim_start"), K.CacheStartFrame);
		Kwargs->SetNumberField(TEXT("sim_end"), K.CacheStartFrame + K.NumFrames - 1);
		Kwargs->SetNumberField(TEXT("substeps"), GSubsteps);
		Kwargs->SetNumberField(TEXT("shot_end_frame"), K.ShotEndFrame);
		Kwargs->SetStringField(TEXT("outcome"), K.Outcome);
		if (K.CutOffSeconds >= 0.0)
		{
			Kwargs->SetNumberField(TEXT("cut_off_seconds"), K.CutOffSeconds);
		}
		TArray<TSharedPtr<FJsonValue>> WarningValues;
		for (const FString& W : K.Warnings)
		{
			WarningValues.Add(MakeShared<FJsonValueString>(W));
		}
		Kwargs->SetArrayField(TEXT("warnings"), WarningValues);
		TSharedPtr<FJsonValue> RecordResult;
		FString PyError;
		if (!TheatreGenAnim::CallPython(TEXT("animlib.record_route_bake"), Kwargs, RecordResult, PyError))
		{
			Out.Error = FString::Printf(TEXT("animlib.record_route_bake refused: %s - take unchanged; the written artifact %s is an orphan (harmless, immutable)."),
				*PyError, *Out.CachePath);
			return false;
		}
		const TSharedPtr<FJsonObject> View = RecordResult.IsValid() ? RecordResult->AsObject() : nullptr;
		IslandBakeId = JsonString(View, TEXT("island_bake_id"));
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  recorded: island bake %s, outcome %s, %d timing rows (marks + beats), frames %d..%d."),
			*IslandBakeId, *K.Outcome, K.Timings.Num(), K.CacheStartFrame, K.CacheStartFrame + K.NumFrames - 1);
	}
	Out.bRecorded = true;

	// ---- ACTIVATE (D8 through TheatreRoute::ActivateTake: refresh, FRESH gate, the shared activation core). Never rolled back.
	BroadcastProgress(K.TakePath, 0.96f, NSLOCTEXT("TheatreGenAnimBaker", "Activating", "Activating"));
	FString ActivateError;
	UTheatreShots* Shot = K.Shot.Get();
	Out.bActivated = Shot && TheatreRoute::ActivateTake(Shot, K.TakePath, ActivateError);
	if (const UTheatreRouteTake* Projected = Shot ? TheatreRoute::FindTakeByPath(Shot, K.TakePath) : nullptr)
	{
		Out.RecordState = FString::Printf(TEXT("%s (island bake %s)"), *Projected->GetStateString(), *IslandBakeId);
	}
	else
	{
		Out.RecordState = FString::Printf(TEXT("? (island bake %s)"), *IslandBakeId);
	}
	if (!Out.bActivated)
	{
		const FString Why = Shot ? ActivateError : FString(TEXT("the shot went away"));
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("  BAKED BUT NOT ACTIVATED: %s - the bake is recorded; Theatre.Route.Take.Activate %s plays it."), *Why, *K.TakePath);
		Out.Error = FString::Printf(TEXT("baked but not activated: %s"), *Why);
		return true;
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  activated (D8): the shot lay now payloads %s; take %s."), *Out.CachePath, *Out.RecordState);
	return true;
}

bool UTheatreGenAnimBaker::CommitKept(const FString& TakePath, FTheatreRouteCommitOutcome& Out)
{
	Out = FTheatreRouteCommitOutcome();
#if !(USE_USD_SDK && WITH_EDITOR)
	Out.Error = TEXT("Record needs USE_USD_SDK && WITH_EDITOR.");
	return false;
#else
	const TSharedPtr<FTheatreRoutePreviewKept>* Found = RoutePreviews.Find(TakePath);
	if (!Found || !Found->IsValid())
	{
		Out.Error = TEXT("no simulation of it is kept.");
		return false;
	}
	const TSharedPtr<FTheatreRoutePreviewKept> Kept = *Found; // a copy: activation drops the map entry
	// Review fix 8: a kept result whose playback was NO-GO was never seen - it is not what the user watched; never written as is.
	if (!Kept->bPlaybackGo)
	{
		Out.Error = TEXT("the kept simulation never played back (its PLAYBACK line was NO-GO) - Record simulates it again.");
		return false;
	}
	// The refusals StartRouteBake would make that the reuse key does not already cover - checked here, before anything is written.
	if (Run.IsValid())
	{
		Out.Error = FString::Printf(TEXT("a bake of %s is running."), *Run->TakePath);
		return false;
	}
	if (GUndo != nullptr || GIsTransacting)
	{
		Out.Error = TEXT("a transaction is open - try again.");
		return false;
	}
	{
		FString Who;
		if (TheatreAgentActivity::IsAgentTurnActive(&Who))
		{
			Out.Error = FString::Printf(TEXT("An agent turn is running (%s). Wait for it to finish or stop it, then record."), *Who);
			return false;
		}
	}
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (!Timeline || !Kept->Shot.IsValid() || Timeline->GetCurrentShot() != Kept->Shot.Get())
		{
			Out.Error = TEXT("the take's shot is no longer the loaded shot - nothing written.");
			return false;
		}
	}
	if (IsLayerDirty(Kept->RouteFile))
	{
		Out.Error = FString::Printf(TEXT("the route file %s has unsaved edits (an open agent proposal?) - accept / reject them or save first; the bake record would otherwise save them."), *Kept->RouteFile);
		return false;
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== Route.Record COMMIT KEPT %s | the Play simulation (scratch %s, md5 %s) is written as it was played - no new simulation ==="),
		*TakePath, *Kept->ScratchPath, *Kept->ScratchMd5);
	const bool bRecorded = CommitRouteResult(*Kept, Out);
	if (bRecorded && !Out.CachePath.IsEmpty() && FPaths::FileExists(Out.CachePath))
	{
		// Doc 92 section 3 self-check: the same writer on the same frames. A mismatch is a warning, not a failure (the crate may hold
		// path-dependent bytes - unproven either way).
		const FString ArtifactMd5 = LexToString(FMD5Hash::HashFile(*Out.CachePath));
		if (ArtifactMd5 == Kept->ScratchMd5)
		{
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  md5 self-check: scratch == artifact (%s)."), *ArtifactMd5);
		}
		else
		{
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  md5 self-check: scratch %s != artifact %s (same writer, same frames - investigate if the take looks different)."),
				*Kept->ScratchMd5, *ArtifactMd5);
		}
	}
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== Route.Record COMMIT KEPT %s %s | artifact %s | record %s | %s ==="), *TakePath,
		!bRecorded ? TEXT("FAILED") : Out.bActivated ? TEXT("OK") : TEXT("RECORDED, NOT ACTIVATED"), Out.CachePath.IsEmpty() ? TEXT("-") : *Out.CachePath,
		*Out.RecordState, Out.Error.IsEmpty() ? TEXT("") : *Out.Error);
	// Written (or failed while writing): the kept simulation is spent either way. Activation dropped it already when it got that far.
	DiscardRoutePreview(TakePath, bRecorded ? TEXT("it was recorded") : TEXT("its Record failed"));
	return bRecorded;
#endif
}

// =====================================================================================================================
// Doc 92 P2: simulate-only Route runs (the timeline bar's Play) - the scratch cache, the session-layer payload, the kept results.
// Nothing here runs for a bake (FTheatreGenAnimBakeOptions::bSimulateOnly is false for every console / GenAnim caller).
// =====================================================================================================================

bool UTheatreGenAnimBaker::FinishRoutePreview(const TSharedPtr<FTheatreGenAnimBakeRun>& Current, const TSharedPtr<FTheatreRoutePreviewKept>& Kept)
{
#if !(USE_USD_SDK && WITH_EDITOR)
	Abort(TEXT("the Route preview needs USE_USD_SDK && WITH_EDITOR."));
	return false;
#else
	FTheatreGenAnimBakeRun& R = *Current;
	// The same last-chance refusal as a bake's write: the preview is authored on the loaded shot's stage.
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (!Timeline || !R.Shot.IsValid() || Timeline->GetCurrentShot() != R.Shot.Get())
		{
			Abort(TEXT("the take's shot is no longer the loaded shot - nothing written."));
			return false;
		}
	}
	AUsdStageActor* StageActor = R.StageActor.Get();
	USkeletalMeshComponent* Target = StageActor ? Cast<USkeletalMeshComponent>(StageActor->GetGeneratedComponent(R.Binding.SkeletonPath)) : nullptr;
	if (!Target)
	{
		Abort(TEXT("the stage actor / the character's generated skeletal mesh component went away during the simulation."));
		return false;
	}
	if (GUndo != nullptr || GIsTransacting)
	{
		Abort(TEXT("internal: a transaction opened during the preview's finalize - the session layer is never written inside one; nothing written."));
		return false;
	}
	BroadcastProgress(R.TakePath, 0.9f, NSLOCTEXT("TheatreGenAnimBaker", "WritingPreview", "Writing preview"));

	// ---- SCRATCH. Under Saved/, never the project tree; a new file per preview (a crate opened in this process stays registered).
	FString Scratch;
	{
		const FString ScratchRoot = TheatreRoutePreview::GetScratchRoot();
		const FString ProjectRoot = UTheatreStageSettings::Get().RootPath.Path;
		FString PathError;
		for (int32 Attempt = 0; Attempt < 1000 && Scratch.IsEmpty(); ++Attempt)
		{
			FString Candidate;
			if (!TheatreRoutePreview::MakeScratchPath(ScratchRoot, ProjectRoot, R.StagePath, R.ShotId, R.TakePath, NextPreviewSerial++, Candidate, PathError))
			{
				Abort(FString::Printf(TEXT("no scratch path: %s"), *PathError));
				return false;
			}
			if (!IFileManager::Get().FileExists(*Candidate))
			{
				Scratch = Candidate;
			}
		}
		if (Scratch.IsEmpty())
		{
			Abort(FString::Printf(TEXT("no free scratch file name under %s after 1000 tries - clear the folder."), *ScratchRoot));
			return false;
		}
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Scratch), /*Tree*/ true);
	}
	auto DeleteScratch = [&Scratch]()
	{
		IFileManager::Get().Delete(*Scratch, /*RequireExists*/ false, /*EvenReadOnly*/ false, /*Quiet*/ true);
	};
	{
		// The bake's WriteCache call with the bake's parameters (CommitRouteResult); only the file differs.
		TheatreGenAnim::FWriteParams Params;
		Params.CacheFilePath = Scratch;
		Params.StartTimeCode = Kept->CacheStartFrame; // 5 s before the shot: the stored pre-roll is the cache's first frames
		Params.TimeCodesPerSecond = Kept->Fps;
		Params.FramesPerSecond = static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage().GetFramesPerSecond();
		Params.Frames = Kept->RouteCacheFrames;
		// B5: the same retarget the commit writes with (CommitRouteResult), so the preview plays what Record would write.
		TArray<TArray<FTransform>> RigWorld;
		if (Kept->bFingerprintWithRig)
		{
			FString RigError;
			TArray<FString> RigLog;
			const bool bRig = TheatreRouteRig::RetargetCalibrated(R.Cal, Kept->RouteCacheFrames, Kept->Fps, RigWorld, RigError, RigLog);
			for (const FString& Line : RigLog)
			{
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("%s"), *Line);
			}
			if (!bRig)
			{
				Abort(FString::Printf(TEXT("the converted-character retarget refused: %s"), *RigError));
				return false;
			}
			Params.TargetWorld = &RigWorld;
		}
		TArray<FString> WriterLog;
		if (!TheatreGenAnim::WriteCache(*Target, static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage(), R.Binding, R.Cal, Params, WriterLog))
		{
			DeleteScratch();
			Abort(TEXT("the cache writer refused the preview (LogTheatreGenAnimCache above); nothing kept."));
			return false;
		}
		FString JointError;
		if (!AssertCacheJoints(Scratch, R.Binding.Joints, JointError))
		{
			DeleteScratch();
			Abort(FString::Printf(TEXT("JOINT ORDER ASSERTION on the preview cache failed: %s Nothing kept."), *JointError));
			return false;
		}
	}
	const FString ScratchMd5 = LexToString(FMD5Hash::HashFile(*Scratch));
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  preview cache written: %s | %d frames %d..%d (%d stored before the shot's first frame %d) | md5 %s"),
		*Scratch, Kept->NumFrames, Kept->CacheStartFrame, Kept->CacheStartFrame + Kept->NumFrames - 1, Kept->NumPreRollFrames, R.ShotStartFrame, *ScratchMd5);

	// ---- SESSION LAYER. One preview per character: another take's preview of this character is removed first.
	DiscardRoutePreviewsForPrim(R.CharacterPath, FString::Printf(TEXT("%s now plays a preview of %s"), *R.CharacterPath, *R.TakePath));
	const FString Leaf = R.Binding.AnimationPath;
	const UE::FUsdStage& Stage = static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage();
	// The resync probe: AUsdStageActor handles a notice synchronously when no transaction is open (USDStageActor.cpp,
	// OnUsdObjectsChanged -> HandleAccumulatedNotices when !GUndo) and broadcasts OnPrimChanged per changed prim, so whatever it
	// does with this edit happens inside AuthorSessionPayload's change block.
	TArray<FString> Covering;
	const FDelegateHandle Probe = StageActor->OnPrimChanged.AddLambda([&Covering, &Leaf](const FString& PrimPath, bool bResync)
	{
		if (TheatreRoutePreview::PrimChangeCoversLeaf(PrimPath, Leaf))
		{
			Covering.Add(FString::Printf(TEXT("%s (%s)"), *PrimPath, bResync ? TEXT("resync") : TEXT("info")));
		}
	});
	FString SessionLayerId, AuthorError;
	const bool bAuthored = TheatreRoutePreview::AuthorSessionPayload(Stage, Leaf, Scratch, SessionLayerId, AuthorError);
	StageActor->OnPrimChanged.Remove(Probe);
	if (!bAuthored)
	{
		DeleteScratch();
		Abort(FString::Printf(TEXT("could not author the session-layer payload on %s: %s - nothing kept."), *Leaf, *AuthorError));
		return false;
	}
	FString ComposedLayer, ComposedError;
	const bool bComposedRead = TheatreRoutePreview::GetComposedSourceLayer(Stage, Leaf, static_cast<double>(R.ShotStartFrame), ComposedLayer, ComposedError);
	const bool bComposedFromScratch = bComposedRead && FPaths::IsSamePath(ComposedLayer, Scratch);
	const bool bResynced = Covering.Num() > 0;
	const bool bGo = bComposedFromScratch && bResynced;
	// THE go / no-go line for session-layer playback (doc 92 P2). Grep key: "Route.Preview PLAYBACK".
	const FString Verdict = FString::Printf(TEXT("=== Route.Preview PLAYBACK %s %s | payload authored in the SESSION layer %s at %s -> @%s@</Animation> | USD composes %s.rotations at frame %d from %s (%s) | stage actor resync: %s ==="),
		bGo ? TEXT("GO") : TEXT("NO-GO"), *R.TakePath, *SessionLayerId, *Leaf, *Scratch, *Leaf, R.ShotStartFrame,
		bComposedRead ? *ComposedLayer : *FString::Printf(TEXT("? (%s)"), *ComposedError), bComposedFromScratch ? TEXT("the scratch file: YES") : TEXT("NOT the scratch file"),
		bResynced ? *FString::Printf(TEXT("YES - OnPrimChanged %s"), *FString::Join(Covering, TEXT(", "))) : TEXT("NO - no OnPrimChanged covered the leaf during the edit (if the viewport still shows the new walk, it resynced later - report that)"));
	if (bGo)
	{
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("%s"), *Verdict);
	}
	else
	{
		UE_LOG(LogTheatreGenAnimBake, Error, TEXT("%s"), *Verdict);
		// TODO(doc 92 P2 fallback, NOT BUILT - the lead's go / no-go decides): author the same explicit payload into an anonymous
		// in-memory sublayer inserted at index 0 of the root layer (never saved) instead of the session layer. Until then a NO-GO
		// preview is still kept, but the viewport may not show it.
	}
	if (TheatreGenAnim::WithRouteRigPart(TheatreGenAnim::WithRouteLoosePart(TheatreGenAnim::WithRouteSitPart(TheatreGenAnim::WithRouteVaultDropPart(TheatreGenAnim::WithRouteFallPart(TheatreGenAnim::WithRouteUpperPart(TheatreGenAnim::WithRouteStridePart(TheatreGenAnim::WithRouteGetUpPart(TheatreGenAnim::WithRoutePairsPart(TheatreGenAnim::WithRouteSyncPart(TheatreGenAnim::ComputeRouteSolverFingerprintWithTraversals(Kept->bFingerprintWithBeatClipList,
		Kept->bFingerprintWithTraversalClips, Kept->FingerprintTraversalDecisions), Kept->bFingerprintWithSync), Kept->bFingerprintWithPairs), Kept->bFingerprintWithGetUp), Kept->bFingerprintWithStride),
		Kept->bFingerprintWithUpper, Kept->bFingerprintWithUpper ? TheatreUpperBody::UpperClipsHash(Kept->UpperRefs) : FString()), Kept->bFingerprintWithFall), Kept->bFingerprintWithVaultDrop),
		Kept->bFingerprintWithSit, Kept->SitFingerprintValue), Kept->bFingerprintWithLoose), Kept->bFingerprintWithRig) != Kept->Fingerprint)
	{
		// Reuse would then never match: say so, rather than re-simulate on every Play with no visible reason.
		UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("  preview: the fingerprint does not recompute from its own inputs - this preview will never be reused."));
	}

	// ---- KEEP.
	Kept->ScratchPath = Scratch;
	Kept->ScratchMd5 = ScratchMd5;
	Kept->SessionLayerId = SessionLayerId;
	Kept->bPlaybackGo = bGo;
	RoutePreviews.Add(R.TakePath, Kept);
	UpdatePreviewWatch();

	R.CachePath = Scratch; // the END line's "scratch" and OnBakeFinished's CachePath
	Finish(true, bGo ? FString() : FString::Printf(TEXT("the simulation finished, but the viewport may not show it: session-layer playback is NO-GO (%s)"),
		!bComposedFromScratch ? TEXT("USD does not compose the leaf from the scratch file") : TEXT("the stage actor did not resync the character")));
	return false;
#endif
}

bool UTheatreGenAnimBaker::IsSimulatingPreview() const
{
	return Run.IsValid() && Run->Options.bSimulateOnly;
}

bool UTheatreGenAnimBaker::HasRoutePreview(const FString& TakePath) const
{
	return RoutePreviews.Contains(TakePath);
}

bool UTheatreGenAnimBaker::GetRoutePreviewRootTrack(const FString& TakePath, int32& OutFirstFrame, TArray<FVector>& OutLocations) const
{
	const TSharedPtr<FTheatreRoutePreviewKept>* Found = RoutePreviews.Find(TakePath);
	if (!Found || !Found->IsValid() || (*Found)->bDiscarded || (*Found)->RouteCacheFrames.Num() == 0)
	{
		return false;
	}
	const FTheatreRoutePreviewKept& Kept = **Found;
	OutFirstFrame = Kept.CacheStartFrame;
	OutLocations.Reset(Kept.RouteCacheFrames.Num());
	for (const TheatreGenAnim::FSourceFrame& Frame : Kept.RouteCacheFrames)
	{
		OutLocations.Add(Frame.MeshToWorld.GetLocation());
	}
	return true;
}

bool UTheatreGenAnimBaker::GetKeptPairClipStart(const FString& VictimTakePath, const FString& Mark, const FString& Beat, double& OutClipStartSeconds,
	FVector& OutFeetCm, double& OutYawDeg) const
{
	const TSharedPtr<FTheatreRoutePreviewKept>* Found = RoutePreviews.Find(VictimTakePath);
	// BuildKeptSyncBasis's rule: only a kept result that PLAYS is a leader's number.
	if (!Found || !Found->IsValid() || (*Found)->bDiscarded || !(*Found)->bPlaybackGo)
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& V : (*Found)->Timings)
	{
		const TSharedPtr<FJsonObject> Row = V.IsValid() && V->Type == EJson::Object ? V->AsObject() : nullptr;
		FString RowMark, RowBeat;
		double ClipStart = 0.0;
		const TArray<TSharedPtr<FJsonValue>>* PoseArr = nullptr;
		if (Row.IsValid() && Row->TryGetStringField(TEXT("mark"), RowMark) && RowMark == Mark && Row->TryGetStringField(TEXT("beat"), RowBeat) && RowBeat == Beat
			&& Row->TryGetNumberField(TEXT("clip_start_seconds"), ClipStart) && Row->TryGetArrayField(TEXT("clip_start_pose"), PoseArr) && PoseArr && PoseArr->Num() == 4)
		{
			OutClipStartSeconds = ClipStart;
			OutFeetCm = FVector((*PoseArr)[0]->AsNumber(), (*PoseArr)[1]->AsNumber(), (*PoseArr)[2]->AsNumber());
			OutYawDeg = (*PoseArr)[3]->AsNumber();
			return true;
		}
	}
	return false;
}

bool UTheatreGenAnimBaker::IsRoutePreviewReusable(const FString& TakePath, FString& OutWhyNot)
{
	return IsRoutePreviewReusableWithBasis(TakePath, TMap<FString, TMap<FString, double>>(), OutWhyNot);
}

bool UTheatreGenAnimBaker::IsRoutePreviewReusableWithBasis(const FString& TakePath, const TMap<FString, TMap<FString, double>>& SyncBasis, FString& OutWhyNot)
{
	OutWhyNot.Reset();
	const TSharedPtr<FTheatreRoutePreviewKept>* Found = RoutePreviews.Find(TakePath);
	if (!Found || !Found->IsValid())
	{
		OutWhyNot = TEXT("no simulation of it is kept");
		return false;
	}
	const FTheatreRoutePreviewKept& K = **Found;
	TheatreRoutePreview::FReuseKey KeptKey;
	KeptKey.bDiscarded = K.bDiscarded;
	KeptKey.InputHash = K.InputHash;
	KeptKey.IslandHash = K.IslandHash;
	KeptKey.Fingerprint = K.Fingerprint;
	KeptKey.StagePath = K.StagePath;
	KeptKey.ShotId = K.ShotId;
	KeptKey.ShotEndFrame = K.ShotEndFrame;
	KeptKey.bHasTargetToWorld = true;
	KeptKey.TargetToWorld = K.Cal.TargetToWorld;
	KeptKey.SessionPayload = K.ScratchPath;

	TheatreRoutePreview::FReuseKey Now;
	// (4) the loaded shot.
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	FString ContextError;
	if (Shot && TheatreGenAnim::GetDispatchContext(Shot, Now.StagePath, Now.ShotId, ContextError))
	{
		Now.ShotEndFrame = Shot->GetEndFrame().Value;
		// (2) a fresh snapshot - the same query and arguments as StartRouteBake's. Doc 94 6.3: in a Play batch a follower's is queried
		// with its leaders' KEPT arrivals, as its simulation was - so the would-be hash it kept matches while those leaders are unchanged.
		// In Record (no basis) the leaders were just committed: the REAL hash equals the would-be one exactly when they were recorded as
		// watched (6.3 rule 4: the key matches by construction).
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), Now.StagePath);
		Kwargs->SetStringField(TEXT("shot"), Now.ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		TheatreRouteSit::AddProbedKwarg(*Kwargs, Now.StagePath, Now.ShotId); // sitOn S1 (nothing on a shot without sits)
		if (SyncBasis.Num() > 0)
		{
			Kwargs->SetObjectField(TEXT("sync_basis"), SyncBasisToJson(SyncBasis));
		}
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		if (TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError))
		{
			const TSharedPtr<FJsonObject> Take = Result.IsValid() ? Result->AsObject() : nullptr;
			Now.InputHash = JsonString(Take, TEXT("input_hash"));
			const TSharedPtr<FJsonObject>* Island = nullptr;
			if (Take.IsValid() && Take->TryGetObjectField(TEXT("island"), Island) && Island)
			{
				Now.IslandHash = JsonString(*Island, TEXT("island_hash"));
			}
		}
		else
		{
			UE_LOG(LogTheatreGenAnimBake, Warning, TEXT("Route.Preview reuse check %s: querylib.get_route_take refused: %s"), *TakePath, *PyError);
		}
	}
	// (3) the current Route fingerprint with the kept traversal decisions.
	Now.Fingerprint = TheatreGenAnim::WithRouteRigPart(TheatreGenAnim::WithRouteLoosePart(TheatreGenAnim::WithRouteSitPart(TheatreGenAnim::WithRouteVaultDropPart(TheatreGenAnim::WithRouteFallPart(TheatreGenAnim::WithRouteUpperPart(TheatreGenAnim::WithRouteStridePart(TheatreGenAnim::WithRouteGetUpPart(TheatreGenAnim::WithRoutePairsPart(TheatreGenAnim::WithRouteSyncPart(TheatreGenAnim::ComputeRouteSolverFingerprintWithTraversals(K.bFingerprintWithBeatClipList,
		K.bFingerprintWithTraversalClips, K.FingerprintTraversalDecisions), K.bFingerprintWithSync), K.bFingerprintWithPairs), K.bFingerprintWithGetUp), K.bFingerprintWithStride),
		K.bFingerprintWithUpper, K.bFingerprintWithUpper ? TheatreUpperBody::UpperClipsHash(K.UpperRefs) : FString()), K.bFingerprintWithFall), K.bFingerprintWithVaultDrop),
		K.bFingerprintWithSit, K.bFingerprintWithSit ? TheatreRouteSit::CurrentSitFingerprintValue() : FString()), // sitOn S3: the CURRENT bench catalogue
		K.bFingerprintWithLoose), // doc 129
		K.bFingerprintWithRig); // B5, outermost

	// (5) W_c, and what the session layer plays now.
	if (AUsdStageActor* StageActor = K.StageActor.Get())
	{
		if (const USceneComponent* Target = StageActor->GetGeneratedComponent(K.Binding.SkeletonPath))
		{
			Now.bHasTargetToWorld = true;
			Now.TargetToWorld = Target->GetComponentTransform();
		}
		Now.SessionPayload = TheatreRoutePreview::ReadSessionPayload(static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage(), K.Binding.AnimationPath);
	}
	const bool bReuse = TheatreRoutePreview::EvaluateReuse(KeptKey, Now, OutWhyNot);
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Preview reuse check %s: %s"), *TakePath,
		bReuse ? TEXT("REUSE (the kept simulation is what plays / is written)") : *FString::Printf(TEXT("no - %s"), *OutWhyNot));
	return bReuse;
}

void UTheatreGenAnimBaker::DiscardRoutePreview(const FString& TakePath, const FString& Why)
{
	const TSharedPtr<FTheatreRoutePreviewKept>* Found = RoutePreviews.Find(TakePath);
	if (Found)
	{
		const TSharedPtr<FTheatreRoutePreviewKept> Kept = *Found; // a copy: DiscardPreviewEntry removes the map entry
		DiscardPreviewEntry(Kept, Why);
	}
}

void UTheatreGenAnimBaker::DiscardRoutePreviewsForPrim(const FString& CharacterPrimPath, const FString& Why)
{
	TArray<TSharedPtr<FTheatreRoutePreviewKept>> Matching;
	for (const TPair<FString, TSharedPtr<FTheatreRoutePreviewKept>>& Pair : RoutePreviews)
	{
		if (Pair.Value.IsValid() && Pair.Value->CharacterPath == CharacterPrimPath)
		{
			Matching.Add(Pair.Value);
		}
	}
	for (const TSharedPtr<FTheatreRoutePreviewKept>& Kept : Matching)
	{
		DiscardPreviewEntry(Kept, Why);
	}
}

void UTheatreGenAnimBaker::DiscardAllRoutePreviews(const FString& Why)
{
	TArray<TSharedPtr<FTheatreRoutePreviewKept>> All;
	RoutePreviews.GenerateValueArray(All);
	for (const TSharedPtr<FTheatreRoutePreviewKept>& Kept : All)
	{
		DiscardPreviewEntry(Kept, Why);
	}
	UpdatePreviewWatch();
	// Doc 93 K8: prop / camera Play previews (session layer, TheatreRouteKinematic) go too. No-op with none.
	TheatreRouteKinematic::DiscardAllPreviews(Why);
}

void UTheatreGenAnimBaker::DiscardPreviewEntry(const TSharedPtr<FTheatreRoutePreviewKept>& Kept, const FString& Why)
{
	if (!Kept.IsValid())
	{
		return;
	}
	Kept->bDiscarded = true;
	RoutePreviews.Remove(Kept->TakePath);
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Preview DISCARD %s (%s): removing its session-layer payload at %s and %s"),
		*Kept->TakePath, *Why, *Kept->Binding.AnimationPath, *Kept->ScratchPath);

	const TWeakObjectPtr<AUsdStageActor> WeakStageActor = Kept->StageActor;
	const FString Leaf = Kept->Binding.AnimationPath;
	const FString Scratch = Kept->ScratchPath;
	auto Remove = [WeakStageActor, Leaf, Scratch](bool bWasDeferred)
	{
		FString Result;
		if (AUsdStageActor* StageActor = WeakStageActor.Get())
		{
			// Removes only a payload that still names THIS scratch file, so a deferred removal can never undo a newer preview.
			TheatreRoutePreview::RemoveSessionPayload(static_cast<const AUsdStageActor*>(StageActor)->GetUsdStage(), Leaf, Scratch, Result);
		}
		else
		{
			Result = TEXT("the stage actor is gone - nothing to remove");
		}
		// A crate is memory-mapped while any stage still holds it: a failed delete is left for the start-up sweep (Initialize).
		const bool bDeleted = !IFileManager::Get().FileExists(*Scratch) || IFileManager::Get().Delete(*Scratch, /*RequireExists*/ false, /*EvenReadOnly*/ false, /*Quiet*/ true);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("  Route.Preview removed%s: %s; scratch %s %s"), bWasDeferred ? TEXT(" (deferred past a transaction)") : TEXT(""), *Result,
			*Scratch, bDeleted ? TEXT("deleted") : TEXT("still open - left for the start-up sweep"));
	};
	// The session layer is never written inside a transaction (the stage actor's transactor would record it). Not through
	// TheatreGenAnim::Edit::RunOutsideTransaction when none is open: its gate also waits for a running bake, and TheatreRoute::ActivateTake
	// (inside the baker's own commit) must find the recorded take, not the preview, on the leaf.
	if (GUndo == nullptr && !GIsTransacting)
	{
		Remove(false);
	}
	else
	{
		TheatreGenAnim::Edit::RunOutsideTransaction(MoveTemp(Remove));
	}
	UpdatePreviewWatch();
}

void UTheatreGenAnimBaker::UpdatePreviewWatch()
{
	UTheatreShots* WantShot = nullptr;
	AUsdStageActor* WantStageActor = nullptr;
	for (const TPair<FString, TSharedPtr<FTheatreRoutePreviewKept>>& Pair : RoutePreviews)
	{
		if (Pair.Value.IsValid() && Pair.Value->Shot.IsValid())
		{
			WantShot = Pair.Value->Shot.Get();
			WantStageActor = Pair.Value->StageActor.Get();
			break; // every kept preview is of the loaded shot: any shot change drops them all
		}
	}
	const bool bWant = RoutePreviews.Num() > 0;

	UTheatreTimeline* Timeline = PreviewWatchTimeline.Get();
	if (!bWant)
	{
		if (Timeline)
		{
			Timeline->OnShotLoaded.Remove(PreviewShotLoadedHandle);
			Timeline->OnShotUnloaded.Remove(PreviewShotUnloadedHandle);
		}
		PreviewShotLoadedHandle.Reset();
		PreviewShotUnloadedHandle.Reset();
		PreviewWatchTimeline.Reset();
	}
	else if (!PreviewShotLoadedHandle.IsValid())
	{
		Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (Timeline)
		{
			PreviewWatchTimeline = Timeline;
			PreviewShotLoadedHandle = Timeline->OnShotLoaded.AddUObject(this, &UTheatreGenAnimBaker::HandlePreviewShotChanged);
			PreviewShotUnloadedHandle = Timeline->OnShotUnloaded.AddUObject(this, &UTheatreGenAnimBaker::HandlePreviewShotChanged);
		}
	}

	if (PreviewWatchShot.Get() != WantShot)
	{
		if (UTheatreShots* Old = PreviewWatchShot.Get())
		{
			Old->OnRouteTakesChanged.Remove(PreviewProjectionHandle);
		}
		PreviewProjectionHandle.Reset();
		PreviewWatchShot = WantShot;
		if (WantShot)
		{
			PreviewProjectionHandle = WantShot->OnRouteTakesChanged.AddUObject(this, &UTheatreGenAnimBaker::HandlePreviewProjectionChanged);
		}
	}

	// P5: the stage's prim notices (an obstacle moved - the navmesh changed, and obstacles are not in the input hash).
	if (PreviewWatchStageActor.Get() != WantStageActor)
	{
		if (AUsdStageActor* Old = PreviewWatchStageActor.Get())
		{
			Old->OnPrimChanged.Remove(PreviewPrimChangedHandle);
		}
		PreviewPrimChangedHandle.Reset();
		PreviewWatchStageActor = WantStageActor;
		if (WantStageActor)
		{
			PreviewPrimChangedHandle = WantStageActor->OnPrimChanged.AddUObject(this, &UTheatreGenAnimBaker::HandlePreviewPrimChanged);
		}
	}
}

void UTheatreGenAnimBaker::HandlePreviewShotChanged(UTheatreShots* /*Shot*/)
{
	// The stage (and its session layer) is the SCENE's, shared by every shot: a preview left in place would play in the next shot.
	DiscardAllRoutePreviews(TEXT("the shot changed"));
}

void UTheatreGenAnimBaker::HandlePreviewProjectionChanged()
{
	// The projection's input hash is take_summary's - the same value get_route_take reports - so a change is an edit of the take
	// (a mark, a beat, its undo / redo, an agent atomic). One compare per kept take, no Python.
	UTheatreShots* Shot = PreviewWatchShot.Get();
	TArray<TSharedPtr<FTheatreRoutePreviewKept>> Stale;
	TArray<FString> Reasons;
	TArray<TSharedPtr<FTheatreRoutePreviewKept>> AskWouldBe; // doc 95 C4b reuse fix: decided by a Python query after the loop
	TArray<FString> AskProjection;
	for (const TPair<FString, TSharedPtr<FTheatreRoutePreviewKept>>& Pair : RoutePreviews)
	{
		const TSharedPtr<FTheatreRoutePreviewKept>& Kept = Pair.Value;
		if (!Kept.IsValid())
		{
			continue;
		}
		const UTheatreRouteTake* Take = Shot ? TheatreRoute::FindTakeByPath(Shot, Kept->TakePath) : nullptr;
		if (!Take)
		{
			Stale.Add(Kept);
			Reasons.Add(TEXT("the take is gone from the shot"));
		}
		else
		{
			// Doc 94 6.3 rule 3: a follower simulated against kept leaders hashes the would-be number (InputHash); until the leader is
			// recorded the projection still shows the hash with the leader's old recording. Either is "not edited".
			// Doc 95 C4b reuse fix: a Record batch passes the projection through a third hash between the leader's record write and its
			// activation (the new record is not playing yet: the follower's token reads null). With a basis, the would-be hash against the
			// same basis decides (TheatreRouteButtons::KeptOnProjection) - asked below, after the loop.
			const TheatreRouteButtons::EKeptOnProjection Verdict = TheatreRouteButtons::KeptOnProjection(Take->GetInputHash(), Kept->InputHash,
				Kept->ProjectedInputHash, Kept->SyncBasis.Num() > 0);
			if (Verdict == TheatreRouteButtons::EKeptOnProjection::Drop)
			{
				Stale.Add(Kept);
				Reasons.Add(TEXT("the take was edited"));
			}
			else if (Verdict == TheatreRouteButtons::EKeptOnProjection::AskWouldBe)
			{
				AskWouldBe.Add(Kept);
				AskProjection.Add(Take->GetInputHash());
			}
		}
	}
	for (int32 I = 0; I < AskWouldBe.Num(); ++I)
	{
		const TSharedPtr<FTheatreRoutePreviewKept>& Kept = AskWouldBe[I];
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), Kept->StagePath);
		Kwargs->SetStringField(TEXT("shot"), Kept->ShotId);
		Kwargs->SetStringField(TEXT("take_path"), Kept->TakePath);
		TheatreRouteSit::AddProbedKwarg(*Kwargs, Kept->StagePath, Kept->ShotId); // sitOn S1 (nothing on a shot without sits)
		Kwargs->SetObjectField(TEXT("sync_basis"), SyncBasisToJson(Kept->SyncBasis));
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bAsked = TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError);
		const FString WouldBe = bAsked && Result.IsValid() ? JsonString(Result->AsObject(), TEXT("input_hash")) : FString();
		const TheatreRouteButtons::EKeptOnProjection Verdict = TheatreRouteButtons::KeptOnProjection(AskProjection[I], Kept->InputHash,
			Kept->ProjectedInputHash, /*bHasBasis=*/true, WouldBe);
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Preview projection check %s: the projection shows %s (kept would-be %s, snapshot %s); against its kept leaders (%s) it hashes %s -> %s"),
			*Kept->TakePath, *AskProjection[I], *Kept->InputHash, Kept->ProjectedInputHash.IsEmpty() ? TEXT("none") : *Kept->ProjectedInputHash,
			*DescribeSyncBasis(Kept->SyncBasis), bAsked ? *WouldBe : *FString::Printf(TEXT("? (%s)"), *PyError),
			Verdict == TheatreRouteButtons::EKeptOnProjection::Keep ? TEXT("KEPT (not edited: its leaders are mid-commit)") : TEXT("dropped (edited)"));
		if (Verdict == TheatreRouteButtons::EKeptOnProjection::Keep)
		{
			Kept->ProjectedInputHash = AskProjection[I]; // the next refresh with the same projection needs no query
		}
		else
		{
			Stale.Add(Kept);
			Reasons.Add(TEXT("the take was edited (its hash against the same kept leaders changed)"));
		}
	}
	for (int32 I = 0; I < Stale.Num(); ++I)
	{
		DiscardPreviewEntry(Stale[I], Reasons[I]);
	}
}

void UTheatreGenAnimBaker::HandlePreviewPrimChanged(const FString& PrimPath, bool /*bResync*/)
{
	if (TheatreRouteKinematic::IsPreviewWatchQuiet())
	{
		// Doc 93 K8: our own prop / camera preview or record is being written. A prop that is an obstacle DOES move what the character sims
		// ran against - and that is acceptable: in a Play / Record batch props are evaluated AFTER the characters (characters first, then
		// props and cameras), so the character previews kept here never claimed to account for the props' motion in the first place.
		return;
	}
	TArray<FString> OwnLeaves;
	for (const TPair<FString, TSharedPtr<FTheatreRoutePreviewKept>>& Pair : RoutePreviews)
	{
		if (Pair.Value.IsValid())
		{
			OwnLeaves.Add(Pair.Value->Binding.AnimationPath);
		}
	}
	if (bPreviewPrimDiscardQueued || !TheatreRoutePreview::ShouldDiscardOnPrimChange(PrimPath, OwnLeaves))
	{
		return;
	}
	// Deferred one tick: discarding removes session specs, which re-enters this very notice broadcast.
	bPreviewPrimDiscardQueued = true;
	const FString Why = FString::Printf(TEXT("%s changed on the stage (an obstacle may have moved)"), *PrimPath);
	TWeakObjectPtr<UTheatreGenAnimBaker> WeakThis(this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, Why](float) -> bool
	{
		if (UTheatreGenAnimBaker* Self = WeakThis.Get())
		{
			Self->bPreviewPrimDiscardQueued = false;
			Self->DiscardAllRoutePreviews(Why);
		}
		return false;
	}));
}

// =====================================================================================================================
// Doc 92 P3 / P4: the Play / Record BATCH - every dirty cast take, one after another, on this one baker. IsBaking() is true for the
// batch's WHOLE length (also between two takes, when Run is empty), so every bake lock - tray / route edits, agent /exec, leaving the
// shot, the ActivateTake carve-out (GetActiveTakePath is the batch's current take) - holds from the first take to the last.
// =====================================================================================================================

TMap<FString, TMap<FString, double>> UTheatreGenAnimBaker::BuildKeptSyncBasis(const FString& FollowerTakePath) const
{
	TMap<FString, TMap<FString, double>> Out;
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	const UTheatreRouteTake* Follower = Shot ? TheatreRoute::FindTakeByPath(Shot, FollowerTakePath) : nullptr;
	if (!Follower)
	{
		return Out;
	}
	for (const TPair<FString, TSharedPtr<FTheatreRoutePreviewKept>>& Pair : RoutePreviews)
	{
		const TSharedPtr<FTheatreRoutePreviewKept>& Kept = Pair.Value;
		// MY call: only a kept result that PLAYS (PLAYBACK GO) is a leader's number - a NO-GO one is not what the timeline shows, and
		// Record would simulate it again anyway (review fix 8). The prims come from the follower's dependency edges (sync and look-at
		// alike); a basis entry for a leader the follower does not sync to changes no token of it.
		if (!Kept.IsValid() || Kept->bDiscarded || !Kept->bPlaybackGo || Kept->TakePath == FollowerTakePath
			|| !Follower->GetDependsOnPrims().Contains(Kept->CharacterPath))
		{
			continue;
		}
		const UTheatreRouteTake* Leader = TheatreRoute::FindTakeByPath(Shot, Kept->TakePath);
		if (!Leader || Leader->GetTakeId().IsEmpty())
		{
			continue;
		}
		TMap<FString, double> Marks;
		for (const TSharedPtr<FJsonValue>& V : Kept->Timings)
		{
			// The MARK rows (no "beat") with an arrival - exactly what record_route_bake writes as the mark's bake:arriveSeconds, which is the
			// leader number a follower's sync token hashes once this kept result is recorded.
			const TSharedPtr<FJsonObject> Row = V.IsValid() ? V->AsObject() : nullptr;
			FString Mark;
			double Arrive = 0.0;
			if (Row.IsValid() && !Row->HasField(TEXT("beat")) && Row->TryGetStringField(TEXT("mark"), Mark) && Row->TryGetNumberField(TEXT("arrive_seconds"), Arrive))
			{
				Marks.Add(Mark, Arrive);
			}
			// Doc 95 C4b: a kept VICTIM's takedown - clip_start_seconds + pose, what an attacker's pair token hashes once it is recorded.
			// Keys "<mark>/<beat>/<field>" (theatre_py _route_pairs.basis_key; MY call: the same basis, so no second channel).
			FString Beat;
			double ClipStart = 0.0;
			const TArray<TSharedPtr<FJsonValue>>* PoseArr = nullptr;
			if (Row.IsValid() && Row->TryGetStringField(TEXT("beat"), Beat) && Row->TryGetStringField(TEXT("mark"), Mark)
				&& Row->TryGetNumberField(TEXT("clip_start_seconds"), ClipStart) && Row->TryGetArrayField(TEXT("clip_start_pose"), PoseArr) && PoseArr && PoseArr->Num() == 4)
			{
				const FString Key = Mark + TEXT("/") + Beat + TEXT("/");
				Marks.Add(Key + TEXT("clip_start_seconds"), ClipStart);
				Marks.Add(Key + TEXT("x"), (*PoseArr)[0]->AsNumber());
				Marks.Add(Key + TEXT("y"), (*PoseArr)[1]->AsNumber());
				Marks.Add(Key + TEXT("z"), (*PoseArr)[2]->AsNumber());
				Marks.Add(Key + TEXT("yaw"), (*PoseArr)[3]->AsNumber());
			}
		}
		if (Marks.Num() > 0)
		{
			Out.Add(Leader->GetTakeId(), MoveTemp(Marks));
		}
	}
	return Out;
}

bool UTheatreGenAnimBaker::StartRouteBatch(const TArray<FString>& TakePaths, ETheatreRouteBatchMode Mode, FString& OutError,
	const TArray<FString>& RecheckTakePaths)
{
	if (Batch.bOpen)
	{
		OutError = TEXT("a Play / Record batch is already running (Esc cancels it).");
		return false;
	}
	if (Run.IsValid())
	{
		OutError = FString::Printf(TEXT("a bake of %s is running."), *Run->TakePath);
		return false;
	}
	FTheatreRouteBatchStatus NewBatch;
	NewBatch.bOpen = true;
	NewBatch.Mode = Mode;
	// Doc 93 K8: props then cameras run AFTER every character (a camera may aim at what the batch plays / records first). An
	// all-character batch keeps its order exactly.
	TMap<FString, int32> BodyRank;
	{
		const UTheatreTimeline* RankTimeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreShots* RankShot = RankTimeline ? RankTimeline->GetCurrentShot() : nullptr;
		for (const FString& Take : TakePaths)
		{
			const UTheatreRouteTake* Projected = RankShot ? TheatreRoute::FindTakeByPath(RankShot, Take) : nullptr;
			const ETheatreRouteBody Body = Projected ? Projected->GetBody() : ETheatreRouteBody::Unknown;
			BodyRank.Add(Take, Body == ETheatreRouteBody::Prop ? 1 : Body == ETheatreRouteBody::Camera ? 2 : 0);
		}
	}
	for (const FString& Take : TheatreRouteKinematic::OrderForBatch(TakePaths, BodyRank))
	{
		if (!Take.IsEmpty() && !NewBatch.Items.ContainsByPredicate([&Take](const FTheatreRouteBatchItem& I) { return I.TakePath == Take; }))
		{
			FTheatreRouteBatchItem Item;
			Item.TakePath = Take;
			Item.bRecheck = RecheckTakePaths.Contains(Take);
			NewBatch.Items.Add(MoveTemp(Item));
		}
	}
	if (NewBatch.Items.Num() == 0)
	{
		OutError = TEXT("no take to process.");
		return false;
	}
	Batch = MoveTemp(NewBatch);
	BatchFinishedHandle = OnBakeFinished.AddUObject(this, &UTheatreGenAnimBaker::HandleBatchBakeFinished);
	// The first take starts on the next core tick (and each next one on the tick after the previous finished), so the bar repaints between.
	BatchTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreGenAnimBaker::TickRouteBatch));
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== Route.Batch BEGIN %s | %d take(s): %s ==="), Mode == ETheatreRouteBatchMode::Play ? TEXT("PLAY") : TEXT("RECORD"),
		Batch.Items.Num(), *FString::JoinBy(Batch.Items, TEXT(", "), [](const FTheatreRouteBatchItem& I)
		{
			return I.bRecheck ? I.TakePath + TEXT(" (re-check after its leader)") : I.TakePath;
		}));
	return true;
}

void UTheatreGenAnimBaker::CancelRouteBatch()
{
	if (!Batch.bOpen || Batch.bCancelled)
	{
		return;
	}
	Batch.bCancelled = true;
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: cancel requested - the running take stops before its write (or finishes a write already begun); the rest are not started."));
	if (Run.IsValid())
	{
		CancelBake();
	}
}

bool UTheatreGenAnimBaker::IsRouteBatchOpen() const
{
	return Batch.bOpen;
}

bool UTheatreGenAnimBaker::TickRouteBatch(float /*DeltaTime*/)
{
	if (!Batch.bOpen)
	{
		BatchTickHandle.Reset();
		return false;
	}
	if (Run.IsValid())
	{
		return true; // the current take's simulation / write is running
	}
	if (Batch.Items.IsValidIndex(Batch.Current) && Batch.Items[Batch.Current].State == ETheatreRouteBatchItemState::Running)
	{
		// Run ended without our OnBakeFinished handler seeing it (it always broadcasts) - never hang the batch on it.
		Batch.Items[Batch.Current].State = ETheatreRouteBatchItemState::Failed;
		Batch.Items[Batch.Current].Detail = TEXT("internal: the take's run ended without a result");
	}
	const int32 Next = Batch.Items.IndexOfByPredicate([](const FTheatreRouteBatchItem& I) { return I.State == ETheatreRouteBatchItemState::Queued; });
	if (Batch.bCancelled || Next == INDEX_NONE)
	{
		// Review fix 11: the handle is released BEFORE EndRouteBatch broadcasts - a handler that starts the next batch registers a new
		// ticker, which a Reset after the broadcast would orphan.
		BatchTickHandle.Reset();
		EndRouteBatch();
		return false;
	}
	// Review fix 7: never pick (and mark) the next take while a transaction is open - CommitKept / StartRouteBake would refuse it and the
	// take would fail for a reason that is gone a tick later. Wait.
	if (GUndo != nullptr || GIsTransacting)
	{
		return true;
	}
	Batch.Current = Next;
	FTheatreRouteBatchItem& Item = Batch.Items[Next];
	Item.State = ETheatreRouteBatchItemState::Running;
	const FString TakePath = Item.TakePath;

	// Doc 93 K8: a PROP / CAMERA take is evaluated kinematically (TheatreRouteKinematic -> theatre_py), synchronously, here - it
	// never reaches StartRouteBake (whose non-character refusal stays the backstop). Characters fall through, unchanged.
	{
		UTheatreTimeline* KinTimeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* KinShot = KinTimeline ? KinTimeline->GetCurrentShot() : nullptr;
		const UTheatreRouteTake* Projected = KinShot ? TheatreRoute::FindTakeByPath(KinShot, TakePath) : nullptr;
		if (Projected && (Projected->GetBody() == ETheatreRouteBody::Prop || Projected->GetBody() == ETheatreRouteBody::Camera))
		{
			const FString BodyName = Projected->GetBodyString(); // read now: Record refreshes the projection (Projected may go)
			if (Item.bRecheck)
			{
				// Doc 99 H5 (D7): a FRESH prop / camera pulled in behind its leader(s) (a held prop behind its holder, a camera behind the
				// character it aims at) runs only when a leader of THIS batch produced new motion; otherwise its recording stands.
				TMap<FString, FString> PrimOfTake;
				for (const FTheatreRouteBatchItem& Other : Batch.Items)
				{
					if (const UTheatreRouteTake* OtherTake = TheatreRoute::FindTakeByPath(KinShot, Other.TakePath))
					{
						PrimOfTake.Add(Other.TakePath, OtherTake->GetRoutePrimPath());
					}
				}
				const FString PropName = FPaths::GetCleanFilename(Projected->GetRoutePrimPath());
				if (TheatreRouteButtons::KinematicRecheck(Projected->GetDependsOnPrims(), Batch.Items, PrimOfTake, Batch.Mode)
					== TheatreRouteButtons::EKinematicRecheck::UpToDate)
				{
					Item.State = ETheatreRouteBatchItemState::UpToDate;
					Item.Detail = Batch.Mode == ETheatreRouteBatchMode::Play
						? TEXT("re-checked after its leader: no leader has new motion - its recording plays")
						: TEXT("re-checked after its leader: no leader was recorded - nothing to record");
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: re-checked %s (%s, kinematic) after its leader(s): up to date - %s"),
						*PropName, *BodyName, *Item.Detail);
					return true;
				}
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: re-checked %s (%s, kinematic) after its leader(s): a leader has new motion - it runs"),
					*PropName, *BodyName);
			}
			TheatreRouteKinematic::FOutcome Outcome;
			bool bDone = false;
			if (Batch.Mode == ETheatreRouteBatchMode::Play)
			{
				// A camera aimed at a character this Play only simulated reads that simulation (its kept scratch cache).
				TMap<FString, FString> Overrides;
				for (const TPair<FString, TSharedPtr<FTheatreRoutePreviewKept>>& Pair : RoutePreviews)
				{
					if (Pair.Value.IsValid() && Pair.Value->bPlaybackGo && !Pair.Value->bDiscarded)
					{
						Overrides.Add(Pair.Value->CharacterPath, Pair.Value->ScratchPath);
					}
				}
				bDone = TheatreRouteKinematic::Play(KinShot, TakePath, /*bFromBatch*/ true, Overrides, Outcome);
				Item.State = bDone ? ETheatreRouteBatchItemState::Simulated
					: Outcome.bSkipped ? ETheatreRouteBatchItemState::Skipped : ETheatreRouteBatchItemState::Failed;
			}
			else
			{
				bDone = TheatreRouteKinematic::Record(KinShot, TakePath, /*bFromBatch*/ true, Outcome);
				Item.ArtifactPath = Outcome.Artifact;
				// The recorded take IS the active one (save_animation sublayers it; AdoptCameraTakeNamed makes it the camera's one).
				Item.State = bDone ? ETheatreRouteBatchItemState::Written
					: Outcome.bSkipped ? ETheatreRouteBatchItemState::Skipped : ETheatreRouteBatchItemState::Failed;
			}
			Item.Detail = bDone ? Outcome.Summary : Outcome.Error;
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: %s (%s, kinematic) %s - %s"), *TakePath, *BodyName, LexToString(Item.State), *Item.Detail);
			return true;
		}
	}
	// A character take reads the projection exactly as before: the refresh the kinematic Records above owe runs first.
	TheatreRoute::FlushDeferredRefreshes();

	// ---- Doc 94 6.3 rules 2-5: a character take that waits for others (an "Arrive with" leader, a look-at target) is decided against
	// what its leaders did in THIS batch. Every other take skips this block (no extra query), so an unsynced batch runs as before.
	FString CharacterName;
	TMap<FString, TMap<FString, double>> PlayBasis;
	{
		UTheatreTimeline* DepTimeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* DepShot = DepTimeline ? DepTimeline->GetCurrentShot() : nullptr;
		const UTheatreRouteTake* Projected = DepShot ? TheatreRoute::FindTakeByPath(DepShot, TakePath) : nullptr;
		CharacterName = Projected ? FPaths::GetCleanFilename(Projected->GetRoutePrimPath()) : FPaths::GetBaseFilename(TakePath);
		if (Projected && Projected->GetDependsOnPrims().Num() > 0)
		{
			// Rule 3: in Play the leaders that play are their KEPT simulations; Record reads their (new) recordings - never a basis.
			if (Batch.Mode == ETheatreRouteBatchMode::Play)
			{
				PlayBasis = BuildKeptSyncBasis(TakePath);
			}
			FString StagePath, ShotId, ContextError;
			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			TSharedPtr<FJsonValue> Result;
			FString PyError;
			bool bQueried = false;
			if (TheatreGenAnim::GetDispatchContext(DepShot, StagePath, ShotId, ContextError))
			{
				Kwargs->SetStringField(TEXT("stage_path"), StagePath);
				Kwargs->SetStringField(TEXT("shot"), ShotId);
				Kwargs->SetStringField(TEXT("take_path"), TakePath);
				TheatreRouteSit::AddProbedKwarg(*Kwargs, StagePath, ShotId); // sitOn S1 (nothing on a shot without sits)
				if (PlayBasis.Num() > 0)
				{
					Kwargs->SetObjectField(TEXT("sync_basis"), SyncBasisToJson(PlayBasis));
				}
				bQueried = TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError);
			}
			else
			{
				PyError = ContextError;
			}
			const TSharedPtr<FJsonObject> Take = bQueried && Result.IsValid() ? Result->AsObject() : nullptr;
			if (!Take.IsValid())
			{
				Item.State = ETheatreRouteBatchItemState::Skipped;
				Item.Detail = FString::Printf(TEXT("could not be checked against its leaders: %s"), *PyError);
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: %s skipped - %s"), *TakePath, *Item.Detail);
				return true;
			}
			// Rule 5: a leader of THIS batch that did not succeed - never simulated / recorded against a stale leader.
			TArray<TheatreRouteButtons::FLeaderRef> Leaders;
			for (const TSharedPtr<FJsonValue>& MV : JsonArray(Take, TEXT("marks")))
			{
				const TSharedPtr<FJsonObject> M = MV.IsValid() ? MV->AsObject() : nullptr;
				const TSharedPtr<FJsonObject>* Sync = nullptr;
				if (M.IsValid() && M->TryGetObjectField(TEXT("sync"), Sync) && Sync && Sync->IsValid())
				{
					Leaders.Add({ JsonString(*Sync, TEXT("leader_take_path")), JsonString(*Sync, TEXT("leader_character")) });
				}
				// Doc 95 C4b: a takedown's victim is a leader too (beats[].pair.leader of an attacker beat).
				for (const TSharedPtr<FJsonValue>& BV : JsonArray(M, TEXT("beats")))
				{
					const TSharedPtr<FJsonObject> BO = BV.IsValid() && BV->Type == EJson::Object ? BV->AsObject() : nullptr;
					const TSharedPtr<FJsonObject>* PairObj = nullptr;
					const TSharedPtr<FJsonObject>* LeaderObj = nullptr;
					if (BO.IsValid() && BO->TryGetObjectField(TEXT("pair"), PairObj) && PairObj && PairObj->IsValid() && JsonString(*PairObj, TEXT("role")) == TEXT("attacker")
						&& (*PairObj)->TryGetObjectField(TEXT("leader"), LeaderObj) && LeaderObj && LeaderObj->IsValid())
					{
						Leaders.Add({ JsonString(*LeaderObj, TEXT("take_path")), JsonString(*LeaderObj, TEXT("character")) });
					}
				}
			}
			const FString Blocked = TheatreRouteButtons::BlockedByLeader(Leaders, Batch.Items, Batch.Mode);
			if (!Blocked.IsEmpty())
			{
				Item.State = ETheatreRouteBatchItemState::Skipped;
				Item.Detail = Blocked;
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: %s skipped - %s"), *TakePath, *Blocked);
				return true;
			}
			// Rule 2: a take pulled in only to be re-checked - its state judged against the leaders as they are now (Play: the would-be hash
			// with their kept arrivals; Record: their new recordings).
			const FString State = JsonString(Take, TEXT("state"));
			const TSharedPtr<FJsonObject>* Bake = nullptr;
			const FString RecordedHash = Take->TryGetObjectField(TEXT("bake"), Bake) && Bake && Bake->IsValid() ? JsonString(*Bake, TEXT("input_hash")) : FString();
			const FString WouldBeHash = JsonString(Take, TEXT("input_hash"));
			if (Item.bRecheck)
			{
				if (State == TEXT("FRESH"))
				{
					Item.State = ETheatreRouteBatchItemState::UpToDate;
					Item.Detail = Batch.Mode == ETheatreRouteBatchMode::Play ? TEXT("re-checked after its leader: its recording still matches - it plays")
						: TEXT("re-checked after its leader: still up to date - nothing to record");
					UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: re-checked %s after its leader(s): up to date (would-be input hash %s == recorded %s)%s - %s"),
						*CharacterName, *WouldBeHash, *RecordedHash, PlayBasis.Num() > 0 ? *FString::Printf(TEXT(" with sync_basis %s"), *DescribeSyncBasis(PlayBasis)) : TEXT(""),
						*Item.Detail);
					return true;
				}
				UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: re-checked %s after its leader(s): %s (would-be input hash %s, recorded %s)%s - it runs"),
					*CharacterName, *State, *WouldBeHash, RecordedHash.IsEmpty() ? TEXT("none") : *RecordedHash,
					PlayBasis.Num() > 0 ? *FString::Printf(TEXT(" with sync_basis %s"), *DescribeSyncBasis(PlayBasis)) : TEXT(""));
			}
		}
	}

	// A kept Play simulation that still matches is not simulated again: Play shows it as it is, Record writes it as it was watched.
	FString WhyNot;
	// Review fix 8: Record never writes a kept result whose PLAYBACK line was NO-GO (USD did not show it) - it simulates again.
	const TSharedPtr<FTheatreRoutePreviewKept>* KeptEntry = RoutePreviews.Find(TakePath);
	const bool bKeptPlayed = KeptEntry && KeptEntry->IsValid() && (*KeptEntry)->bPlaybackGo;
	if (HasRoutePreview(TakePath) && (Batch.Mode == ETheatreRouteBatchMode::Play || bKeptPlayed) && IsRoutePreviewReusableWithBasis(TakePath, PlayBasis, WhyNot))
	{
		if (Batch.Mode == ETheatreRouteBatchMode::Play)
		{
			Item.State = ETheatreRouteBatchItemState::Reused;
			Item.Detail = TEXT("the kept simulation still matches");
			UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: reused kept simulation for %s (%s)"), *CharacterName, *TakePath);
			return true;
		}
		// Doc 94 6.3 rule 4: for a follower simulated in Play against a kept leader, the match above IS "its real hash (after the leader's
		// commit) equals the would-be hash Play computed" - the one line a test greps.
		// (Re-found, not KeptEntry: the reuse check's Python call may have run a drop trigger that rehashed the map.)
		const TSharedPtr<FTheatreRoutePreviewKept> KeptNow = RoutePreviews.FindRef(TakePath);
		const bool bAgainstKeptLeader = KeptNow.IsValid() && KeptNow->SyncBasis.Num() > 0;
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: reused Play result for %s (%s)%s"), *CharacterName, *TakePath,
			bAgainstKeptLeader ? *FString::Printf(TEXT(" - simulated against its leader's kept arrival (%s), which is what was just recorded"),
				*DescribeSyncBasis(KeptNow->SyncBasis)) : TEXT(""));
		FTheatreRouteCommitOutcome Commit;
		const bool bRecorded = CommitKept(TakePath, Commit);
		Item.bReused = true;
		Item.ArtifactPath = Commit.CachePath;
		Item.State = !bRecorded ? ETheatreRouteBatchItemState::Failed
			: Commit.bActivated ? ETheatreRouteBatchItemState::Written : ETheatreRouteBatchItemState::NotActivated;
		Item.Detail = Commit.Error;
		return true;
	}

	FTheatreGenAnimBakeOptions Options;
	Options.bSimulateOnly = Batch.Mode == ETheatreRouteBatchMode::Play;
	Options.bAllowDeterminismRerun = false; // doc 92 section 8: never on the buttons
	Options.SyncBasis = PlayBasis;          // doc 94 6.3 rule 3 (empty in Record and for every take without kept leaders)
	FString Error;
	bBatchStartingTake = true;
	const bool bStarted = StartRouteBake(TakePath, Options, Error);
	bBatchStartingTake = false;
	if (!bStarted)
	{
		// StartRouteBake is the one authority on what can be baked: its refusal is this take's skip reason, in its own words.
		Item.State = ETheatreRouteBatchItemState::Skipped;
		Item.Detail = Error;
		UE_LOG(LogTheatreGenAnimBake, Log, TEXT("Route.Batch: %s skipped - %s"), *TakePath, *Error);
	}
	return true;
}

void UTheatreGenAnimBaker::HandleBatchBakeFinished(const FString& TakePath, bool bSuccess, const FString& Error, const TArray<FString>& /*Warnings*/,
	const FString& CachePath, bool bActivated)
{
	if (!Batch.bOpen || !Batch.Items.IsValidIndex(Batch.Current))
	{
		return;
	}
	FTheatreRouteBatchItem& Item = Batch.Items[Batch.Current];
	if (Item.TakePath != TakePath || Item.State != ETheatreRouteBatchItemState::Running)
	{
		return;
	}
	Item.Detail = Error;
	if (!bSuccess)
	{
		Item.State = (Batch.bCancelled && Error.StartsWith(TEXT("cancelled"))) ? ETheatreRouteBatchItemState::Cancelled : ETheatreRouteBatchItemState::Failed;
	}
	else if (Batch.Mode == ETheatreRouteBatchMode::Play)
	{
		Item.State = ETheatreRouteBatchItemState::Simulated;
	}
	else
	{
		Item.ArtifactPath = CachePath;
		Item.State = bActivated ? ETheatreRouteBatchItemState::Written : ETheatreRouteBatchItemState::NotActivated;
	}
}

void UTheatreGenAnimBaker::EndRouteBatch()
{
	if (!Batch.bOpen)
	{
		return;
	}
	for (FTheatreRouteBatchItem& Item : Batch.Items)
	{
		if (Item.State == ETheatreRouteBatchItemState::Queued || Item.State == ETheatreRouteBatchItemState::Running)
		{
			Item.State = ETheatreRouteBatchItemState::Cancelled;
		}
	}
	OnBakeFinished.Remove(BatchFinishedHandle);
	BatchFinishedHandle.Reset();
	Batch.bOpen = false;
	Batch.Current = INDEX_NONE;
	// Every end (done, cancelled, failed) pays the refresh the batch's prop / camera Records deferred, before anyone hears of it.
	TheatreRoute::FlushDeferredRefreshes();
	UE_LOG(LogTheatreGenAnimBake, Log, TEXT("=== Route.Batch END %s%s | %s ==="), Batch.Mode == ETheatreRouteBatchMode::Play ? TEXT("PLAY") : TEXT("RECORD"),
		Batch.bCancelled ? TEXT(" (cancelled)") : TEXT(""),
		*FString::JoinBy(Batch.Items, TEXT(" | "), [](const FTheatreRouteBatchItem& I)
		{
			return FString::Printf(TEXT("%s: %s%s"), *I.TakePath, LexToString(I.State), I.Detail.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *I.Detail));
		}));
	const FTheatreRouteBatchStatus Finished = Batch; // a copy: a handler may start the next batch
	OnRouteBatchFinished.Broadcast(Finished);
}

const TCHAR* LexToString(ETheatreRouteBatchItemState State)
{
	switch (State)
	{
	case ETheatreRouteBatchItemState::Queued: return TEXT("queued");
	case ETheatreRouteBatchItemState::Running: return TEXT("running");
	case ETheatreRouteBatchItemState::Simulated: return TEXT("simulated");
	case ETheatreRouteBatchItemState::Reused: return TEXT("kept simulation reused");
	case ETheatreRouteBatchItemState::Written: return TEXT("written");
	case ETheatreRouteBatchItemState::NotActivated: return TEXT("written, NOT activated");
	case ETheatreRouteBatchItemState::Skipped: return TEXT("skipped");
	case ETheatreRouteBatchItemState::Failed: return TEXT("failed");
	case ETheatreRouteBatchItemState::Cancelled: return TEXT("cancelled");
	case ETheatreRouteBatchItemState::UpToDate: return TEXT("re-checked, up to date");
	}
	return TEXT("?");
}
