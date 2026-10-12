// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreShotSimSession - the generic fixed-step shot-simulation session that the GenAnim baker's lifecycle
// plumbing lifts into (doc 76 sections 6.1 / 7).
//
// B2 slice S3: the session OWNS the lifecycle plumbing of one run -
//   * the FApp fixed-step clock (engage in Begin, RestoreClock / End on every exit path),
//   * the world post-tick registration (its own, since S4) and the client's core-ticker delegate (UnhookWorldTick / End),
//   * the cancel bindings (map change, PIE, world cleanup, engine exit, shot load/unload, stage changed/destroyed),
//     each forwarded to the client's OnCancel - the PHASE-aware decision stays with the client,
//   * the undo barrier (pushed in Begin, popped exactly once in End),
//   * the commit flag (MarkCommitted / RefuseCancelIfCommitted) and the deferred-abort slot (SetPendingAbort ...).
//
// B2 slice S4 (this state): the session also OWNS the world post-tick SKELETON (doc 76 section 3.2) - the strict
// off-dt accounting, the world-tick / record-step counter, the pre-roll skip, the per-step root / speed / gait /
// leg arrays, the sample-alignment assert and the per-step root CSV - in an FShotSimRecording the client shares.
// The character work inside a record step stays client-side, called back in the PRE-S4 ORDER (see
// OnWorldPostActorTick): TickGate -> [off-dt, counter, pre-roll] -> Sample -> [arrays, alignment] -> CaptureSample
// -> Step. That is four hooks, not the single Step callback doc 76 section 6.1 sketched: since P3 the capture gate
// sits between the pre-roll skip and the record, and the recorded values are the driver's, so one callback after
// the skeleton would reorder the post-tick (doc 76 section 4.2 items 7/8).
// Still client-side: spawn / seed / teardown of proxies (S5), and the write / record / activate / verify sequence
// (doc 76 section 6.2: adapter-side until Route C2).
//
// Shutdown order between this subsystem and the baker is not guaranteed (RUN-STATE B2 S2): whichever
// Deinitialize runs first with a live run cancels it through the client (same reason string), and the session
// then releases anything still held by itself. Startup stays inert (the render child creates this subsystem too).
//
// Module-private (Private/, no THEATRE_API): only the baker, in this module, uses it. Export it only when
// something outside the Theatre module needs it. Game thread only, like everything it wraps.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Engine/World.h"
#include "Templates/Function.h"
#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreShotSimCommon.h"

#include "TheatreShotSimSession.generated.h"

class AActor;
class AUsdStageActor;
/** The running session's state. Private type (TheatreShotSimSession.cpp); the subsystem only holds it. */
struct FShotSimRun;

/** S4: what the client's per-step body (FShotSimClient::Step) reports. */
enum class EShotSimStepResult : uint8
{
	Continue,
	/** The run ended AT this step (it stays recorded); the session steps this track no more. */
	Done,
	/** Deferred abort with OutAbortReason - acted on by the client's core ticker, never inside the world tick. */
	Abort,
};

/** S4: one record step's root state, as the client reads it from its driver. Types are the pre-S4 arrays' own. */
struct FShotSimRootSample
{
	FVector Root = FVector::ZeroVector;
	float SpeedCmS = 0.0f;
	uint8 Gait = 0;
	int32 Leg = INDEX_NONE;
};

/**
 * S4: one simulated run's skeleton state, written by the session's world post-tick, read by the client
 * (moved verbatim out of the baker's FSimRun: OffDt, WorldTicks, LastTickWall, Root / SpeedCmS / Gait / Leg, bDone).
 */
struct FShotSimTrack
{
	/** Armed in Begin at (float)Dt, as the baker armed it at StartBake. Every tick counts - pre-roll included. */
	TheatreGenAnimBakeCommon::FOffDtCounter OffDt;
	/** World ticks since BeginTrack (pre-roll included). The session's own step counter - never GFrameCounter. */
	int32 WorldTicks = 0;
	/** Wall time of the last world tick that passed TickGate (the client's stall guard reads it). */
	double LastTickWall = 0.0;
	/** This track captures pose samples every GSubsteps-th record step (the client's CaptureSample). */
	bool bCaptureSamples = false;
	/** Pose samples captured so far: the alignment assert's count (== the client's frame array length). */
	int32 NumCapturedSamples = 0;
	/** The client's Step returned Done; the post-tick ignores this track from then on. */
	bool bDone = false;

	// Per RECORD step r (r = 0 is t = 0).
	TArray<FVector> Root;
	TArray<float> SpeedCmS;
	TArray<uint8> Gait;
	TArray<int32> Leg;
};

/**
 * S4: everything the skeleton records, SHARED with the client (Begin creates it, the client holds it from
 * GetRecording) so it outlives the session's run: the client's finalize reads it after StopSimulation, and the two
 * subsystems' shutdown order is not guaranteed.
 */
struct FShotSimRecording
{
	/** Begin's Client.Dt, the same double the client's own timing uses. */
	double Dt = 0.0;
	/**
	 * [0] = the bake, [1] = the optional root-determinism re-run (always present; empty when not run, which the CSV's
	 * b_ columns rely on). ISLAND TODO (doc 76 section 6.3): indexed by the client's RunIndex - a re-run, not a member.
	 */
	FShotSimTrack Tracks[2];

	/**
	 * Writes Saved/TheatreGenAnim/bake/bake-<yyyymmdd-hhmmss>.csv from Tracks[0] (+ Tracks[1] as the b_ columns) and logs
	 * "  per-step trajectory csv -> <path>" to LogTheatreGenAnimBake. Byte-identical to the pre-S4 baker's CSV. Returns the path.
	 */
	FString WriteRootCsv() const;
};

/**
 * S2 PLACEHOLDER (doc 76 section 6.1, "Range as parameters from day one"). Each rule has ONE value today - the
 * legacy N=1 behaviour the baker runs now - so S3/S4 can thread the parameter through without deciding B3's
 * semantics here. B3 adds the new values and flips the defaults; adding an enumerator is a two-way door.
 */
enum class EShotSimSettleRule : uint8
{
	/** Baker.cpp:1533-1547: after the GOAL action, ground speed < GSettleSpeedCmS for GSettleSeconds; end on the next stage frame. */
	LegacyCharacterGoalSettle,
};

enum class EShotSimHardCapRule : uint8
{
	/** Baker.cpp:907 (2 x predicted + 10 s) checked at :1549-1556 - an ABORT, samples discarded. */
	LegacyAbortAtTwicePredictedPlus10,
};

struct FShotSimRange
{
	/** Baker.cpp:904 derives PreRollSteps from this. Defaults to the existing constant, not a new literal. */
	double PreRollSeconds = TheatreShotSim::GPreRollSeconds;
	EShotSimSettleRule SettleRule = EShotSimSettleRule::LegacyCharacterGoalSettle;
	EShotSimHardCapRule HardCapRule = EShotSimHardCapRule::LegacyAbortAtTwicePredictedPlus10;
};

/**
 * What a client (the GenAnim baker adapter now, FRouteCharacterSim later) supplies. Plain struct + callables, not a
 * UINTERFACE: the S5 signatures are still open and a struct of callables is the cheapest shape to change.
 * S4 USES: Dt, PreRollSteps, TakeKey, CoreTick, OnCancel and the four per-step hooks TickGate / Sample / CaptureSample /
 * Step (Begin refuses without TickGate, Sample and Step). Spawn / Finalize are still S2 placeholders nothing calls.
 *
 * The per-step hooks run INSIDE the world post-tick, in this order, at most once each per tick (see
 * UTheatreShotSimSession::OnWorldPostActorTick). Any of them may abort: the reason goes into the deferred-abort slot
 * and the tick ends there; nothing is ever torn down from inside the world tick.
 */
struct FShotSimClient
{
	/** Fixed step, seconds (baker: 1 / (fps x GSubsteps)). Begin engages the clock at exactly this value. */
	double Dt = 0.0;
	/** S4: pre-roll world ticks held in place before record step 0: Step = Tick - (PreRollSteps - 1). */
	int32 PreRollSteps = 0;
	/** Display key for the session's own log lines. For GenAnim this is the take prim path; the baker's
	 *  GetActiveTakePath() still reads its OWN run (doc 76 section 2, ActivateTake carve-out), never this. */
	FString TakeKey;

	/** S3: registered on the core ticker by Begin (after the post-tick), removed by End. Returning false stops it, as before. */
	FTickerDelegate CoreTick;
	/** S3: every cancel binding lands here with its reason. The client decides by its own phase (verify-only stop,
	 *  RefuseCancelIfCommitted, else abort). Must tolerate being called from the session's Deinitialize. */
	TFunction<void (const TCHAR* /*Why*/)> OnCancel;

	/** S4, first in every post-tick of the active track (before the off-dt accounting): true = step this tick. False =
	 *  skip it; a non-empty OutAbortReason also aborts. The client's phase and "is the proxy still whole" checks. */
	TFunction<bool (FString& /*OutAbortReason*/)> TickGate;
	/** S4, record steps (Step >= 0) only, BEFORE anything is recorded: the client's pre-record checks, then this step's
	 *  root state. False = abort with OutAbortReason; nothing is recorded for this step. */
	TFunction<bool (int32 /*Step*/, FShotSimRootSample& /*OutSample*/, FString& /*OutAbortReason*/)> Sample;
	/** S4, every GSubsteps-th record step of a capturing track, after the alignment assert passed: take the pose sample.
	 *  False = abort with OutAbortReason. */
	TFunction<bool (int32 /*Step*/, FString& /*OutAbortReason*/)> CaptureSample;
	/** S4, last: the per-step body of record step Step (>= 0; pre-roll never reaches it). */
	TFunction<EShotSimStepResult (int32 /*Step*/, float /*DeltaSeconds*/, FString& /*OutAbortReason*/)> Step;

	/** S5 placeholder: spawn the run's proxy once the frame is on the fixed step. Not called in S4. */
	TFunction<AActor* (int32 /*RunIndex*/, FString& /*OutError*/)> Spawn;
	/** S5/S6 placeholder: runs after the clock is restored. Not called in S4. */
	TFunction<void ()> Finalize;
};

UCLASS()
class UTheatreShotSimSession : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/**
	 * Starts the one run: engages the fixed-step clock at Client.Dt, then - in this order, which is the baker's
	 * pre-lift order (doc 76 piece 2) - registers the session's world post-tick (the S4 skeleton), Client.CoreTick
	 * on the core ticker, binds the cancel events (World / StageActor filter and bind their own), and pushes the undo
	 * barrier. The CALLER must already have published its own run state (the baker's `Run = R`) so a cancel that
	 * fires immediately finds it. False + OutError (nothing engaged, nothing bound) if a run is already active, the
	 * client lacks a per-step hook, or the clock cannot be taken. No track is stepped until BeginTrack.
	 */
	bool Begin(FShotSimClient InClient, UWorld* World, AUsdStageActor* StageActor, FString& OutError);

	bool IsRunning() const;

	/** S4: the running session's recording (null when idle). The client keeps the pointer for the life of ITS run. */
	TSharedPtr<FShotSimRecording> GetRecording() const;

	/**
	 * S4: from the next world post-tick on, step Tracks[TrackIndex] (the client's RunIndex). Called by the client the
	 * moment its proxy is spawned on the fixed step; NowWall seeds the track's LastTickWall (the stall guard's origin).
	 * A previous track simply stops being stepped (it is Done, or the client's TickGate refuses it).
	 */
	void BeginTrack(int32 TrackIndex, bool bCaptureSamples, double NowWall);

	/** The FApp fixed-step values the clock saved at Begin (for the client's "was" log line). 0 / false when idle. */
	bool GetPrevUseFixedTimeStep() const;
	double GetPrevFixedDeltaTime() const;

	/** Removes the post-tick registration. Idempotent. First half of the baker's StopSimulation. */
	void UnhookWorldTick();
	/** Restores FApp's fixed step and logs "fixed time step restored ...". Idempotent. Last step of StopSimulation. */
	void RestoreClock();
	/**
	 * Terminal release, the baker's Finish order: (unhook + restore, both no-ops after StopSimulation) -> unbind the
	 * cancel events -> pop the undo barrier -> remove the core ticker (FTSTicker defers removal, so this is safe from
	 * inside the ticker's own callback) -> drop the run state. Idempotent; a no-op when idle.
	 */
	void End();

	/** The write sequence has started: from here the client finishes, never aborts (doc 76 piece 10). */
	void MarkCommitted();
	bool IsCommitted() const;
	/** True (and the warning logged) if committed: the cancel is ignored. False = the client should abort. */
	bool RefuseCancelIfCommitted(const TCHAR* Why) const;

	/** Deferred abort (doc 76 piece 8): set from inside the world tick, acted on from the core ticker. Last writer
	 *  wins, as before. Returned BY VALUE: the consumer's abort path ends the run and frees the slot. */
	void SetPendingAbort(const FString& Why);
	bool HasPendingAbort() const;
	FString GetPendingAbort() const;
	void ClearPendingAbort();

private:
	/** S4: the post-tick skeleton (registered in Begin, removed by UnhookWorldTick / End). See the .cpp for the order. */
	void OnWorldPostActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);

	void BindCancelEvents();
	void UnbindCancelEvents();
	void OnCancelEvent(const TCHAR* Why);

	/** Null when idle. S3: the single running session's lifecycle state (mirrors UTheatreGenAnimBaker::Run's lifetime:
	 *  set in Begin, dropped in End, which the baker calls from Finish just before it drops its own Run). */
	TSharedPtr<FShotSimRun> Run;
};
