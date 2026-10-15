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
// B2 slice S4: the session also OWNS the world post-tick SKELETON (doc 76 section 3.2) - the strict
// off-dt accounting, the world-tick / record-step counter, the pre-roll skip, the per-step root / speed / gait /
// leg arrays, the sample-alignment assert and the per-step root CSV - in an FShotSimRecording the client shares.
// The character work inside a record step stays client-side, called back in the PRE-S4 ORDER (see
// OnWorldPostActorTick): TickGate -> [off-dt, counter, pre-roll] -> Sample -> [arrays, alignment] -> CaptureSample
// -> Step. That is four hooks, not the single Step callback doc 76 section 6.1 sketched: since P3 the capture gate
// sits between the pre-roll skip and the record, and the recorded values are the driver's, so one callback after
// the skeleton would reorder the post-tick (doc 76 section 4.2 items 7/8).
// B2 slice S5: the session also OWNS the simulation phases of the core tick (doc 76 section 3.2,
// "AwaitSpawn / Simulating are session"): the deferred-abort consumer, the spawn gate (spawn on the first core tick
// already on the fixed step), the RNG seed immediately before the spawn, the GAllowActorScriptExecutionInEditor
// window around it, the live-proxy check, the forced LOD / forced gait set before the first world tick, the stall
// guard, proxy teardown, and the determinism re-run orchestration (run 0 -> run 1, AbandonRerun: the diagnostic
// never aborts the bake). WHAT is spawned stays the client's: Spawn builds the spawn parameters and returns the
// proxy (doc 76 section 6.1, "spawn callback (returns the proxy)"), PrepareRun is the re-solve. Hook shape extended
// the S4 way - see IShotSimClient for each hook and why it exists. The client's CoreTick now runs only once the
// simulation is complete (GenAnim: finalize / write / record / activate / verify, doc 76 section 6.2: adapter-side
// until Route C2).
// B3 (this state, on top of S6): the sim range is a real parameter (FShotSimConfig::Range, types in TheatreShotSimCommon.h;
// design doc 76b) - the session derives the pre-roll from it, the client applies the end / settle / hard cap with the same
// range; and the session restores the clock itself in CompleteSimulation (no client can leave the editor on fake time).
// B2 slice S6: adapter hygiene, no behaviour change. The 11 client TFunctions + the CoreTick delegate are
// one abstract class, IShotSimClient (required hooks pure virtual; Begin's two "no hooks" refusals are gone with them),
// the run parameters are FShotSimConfig, the per-step hooks receive the RunIndex they step (the baker's Phase /
// RunIndex mirrors are removed), the unused Finalize placeholder is gone (TickAfterSimulation is the post-simulation
// callback), and IsSimulating / GetActiveRunIndex expose the session's phase to the client's own delegates.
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
#include "Templates/SharedPointer.h"
#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Blocking/TheatreShotSimCommon.h"

#include "TheatreShotSimSession.generated.h"

class ATheatreCharacterProxy;
class AUsdStageActor;
/** The running session's state. Private type (TheatreShotSimSession.cpp); the subsystem only holds it. */
struct FShotSimRun;

/** S4: what the client's per-step body (IShotSimClient::Step) reports. */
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
	/** World ticks since this track's spawn (pre-roll included). The session's own step counter - never GFrameCounter. */
	int32 WorldTicks = 0;
	/** Wall time of the last world tick that passed TickGate (the stall guard reads it - the session's since S5). */
	double LastTickWall = 0.0;
	/** This track captures pose samples every GSubsteps-th record step (the client's CaptureSample). */
	bool bCaptureSamples = false;
	/** Pose samples captured so far: the alignment assert's count (== the client's frame array length). */
	int32 NumCapturedSamples = 0;
	/** The client's Step returned Done; the post-tick ignores this track from then on. */
	bool bDone = false;

	// ---- S5: spawn / teardown state (moved out of the baker's FSimRun: Actor, SpawnWaitFrames, WallStart).
	/** The proxy the client's Spawn returned for this run. The session destroys it (DestroyProxy); weak, as before. */
	TWeakObjectPtr<ATheatreCharacterProxy> Proxy;
	/** Core ticks this run waited for the fixed step before its spawn (the spawn gate, GSpawnGateMaxFrames). */
	int32 SpawnWaitFrames = 0;
	/** Wall time of this run's spawn (the client's progress / run-done lines). */
	double WallStart = 0.0;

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
	/** Begin's Config.Dt, the same double the client's own timing uses. */
	double Dt = 0.0;
	/**
	 * [0] = the bake, [1] = the optional root-determinism re-run (always present; empty when not run, which the CSV's
	 * b_ columns rely on). ISLAND TODO (doc 76 section 6.3): indexed by the client's RunIndex - a re-run, not a member.
	 */
	static constexpr int32 MaxTracks = 2;
	FShotSimTrack Tracks[MaxTracks];

	/**
	 * Writes Saved/TheatreGenAnim/bake/bake-<yyyymmdd-hhmmss>.csv from Tracks[0] (+ Tracks[1] as the b_ columns) and logs
	 * "  per-step trajectory csv -> <path>" to LogTheatreGenAnimBake. Byte-identical to the pre-S4 baker's CSV. Returns the path.
	 */
	FString WriteRootCsv() const;
};

/** S5: what the client's Spawn reports next to the proxy it returns. */
struct FShotSimSpawned
{
	/** Forced on the proxy's nav driver BEFORE its first tick (baker: leg 1's solved gait, so the ABP does not switch
	 *  gait at t = 0). -1 = the driver's classify-from-cruise. */
	int32 ForcedGaitIndex = -1;
	/** This run's track captures pose samples (the client's CaptureSample). Baker: run 0 only. */
	bool bCaptureSamples = false;
};

/** S6: the run's fixed parameters (FShotSimClient's data members until S5). */
struct FShotSimConfig
{
	/** Fixed step, seconds (baker: 1 / (fps x GSubsteps)). Begin engages the clock at exactly this value. */
	double Dt = 0.0;
	/**
	 * B3: the sim range (was only a placeholder inside the session's run; nothing could set it - CR2). The session derives
	 * the pre-roll from it (Range.ResolveSteps(Dt).PreRollSteps: world ticks held in place before record step 0,
	 * Step = Tick - (PreRollSteps - 1); the former Config.PreRollSteps is gone, one source of truth). The END of the range is
	 * the client's to apply - its settle predicate is the client's driver state - by resolving the SAME range against the
	 * SAME Dt (FShotSimRange::ResolveSteps / ResolveEndStep / HardCapReached). Default = FShotSimRange::Legacy().
	 */
	FShotSimRange Range;
	/** S5: 1 = the bake only, 2 = plus the root-determinism re-run (Tracks[1]). Begin refuses anything else. */
	int32 NumRuns = 1;
	/** Display key for the session's own log lines. For GenAnim this is the take prim path; the baker's
	 *  GetActiveTakePath() still reads its OWN run (doc 76 section 2, ActivateTake carve-out), never this. */
	FString TakeKey;
};

/**
 * What a client (the GenAnim baker adapter now, FRouteCharacterSim later) implements. S6: an abstract C++ class - not a
 * UINTERFACE, and no longer a struct of 11 TFunctions. The required hooks are pure virtual (a missing one is a compile
 * error, where S5 refused it at Begin); the optional ones default to S5's "unbound" behaviour (each says which). The
 * session holds the client by TSharedPtr for the life of its run; a client wrapping a UObject holds it WEAKLY and treats
 * "gone" exactly as a dead lambda capture / unbound delegate was treated in S5.
 *
 * Per-step hooks run INSIDE the world post-tick, in this order, at most once each per tick (see
 * UTheatreShotSimSession::OnWorldPostActorTick): TickGate -> Sample -> CaptureSample -> Step. Any of them may abort: the
 * reason goes into the deferred-abort slot and the tick ends there - the SESSION never tears down inside the world tick.
 * (A client hook can: Step's progress broadcast -> a handler that cancels -> the client's StopSimulation -> DestroyActor,
 * all inside the post-tick. The session tolerates it - it holds its run and stops after any hook that ended it - CR2.)
 * RunIndex = the track being stepped (0 = the bake, 1 = the determinism re-run). S6: passed in, so the client keeps no
 * mirror of the session's run index.
 *
 * Run hooks run from the session's CORE TICK (never inside the world tick). Why each is a hook and not session code:
 * PrepareRun = the re-solve (take-specific solver, doc 76 section 1 row 17); Spawn = the spawn parameters and the proxy's
 * identity (row 12, ADAPT); OnTrackStarted / OnTrackDone = the client's progress numbers and its run-done line, which
 * prints a settle step that is the client's driver state (rows 5, 20); ReleaseProxy = the client's own delegate bindings
 * on the proxy, which must be unbound BEFORE the destroy (row 13); Abort = the client's terminal path (its Finish order,
 * row 21); OnSimulationComplete = the client's result fields and its hand-off to finalize; TickAfterSimulation = the
 * client's post-simulation phases (GenAnim: finalize / write / record / activate / verify - doc 76 section 6.2:
 * adapter-side until Route C2).
 */
class IShotSimClient
{
public:
	virtual ~IShotSimClient() = default;

	/** S3: every cancel binding lands here with its reason. The client decides by its own phase (verify-only stop,
	 *  RefuseCancelIfCommitted, else abort). Must tolerate being called from the session's Deinitialize. */
	virtual void OnCancel(const TCHAR* Why) = 0;

	// ---- per-step hooks (S4) ---------------------------------------------------------------------------------------
	/** First in every post-tick of the active track (before the off-dt accounting): true = step this tick. False = skip
	 *  it; a non-empty OutAbortReason also aborts. The client's "is the proxy still whole" check. */
	virtual bool TickGate(int32 RunIndex, FString& OutAbortReason) = 0;
	/** Record steps (Step >= 0) only, BEFORE anything is recorded: the client's pre-record checks, then this step's root
	 *  state. False = abort with OutAbortReason; nothing is recorded for this step. */
	virtual bool Sample(int32 RunIndex, int32 RecordStep, FShotSimRootSample& OutSample, FString& OutAbortReason) = 0;
	/** Every GSubsteps-th record step of a capturing track, after the alignment assert passed: take the pose sample.
	 *  False = abort with OutAbortReason (empty = the session's "could not capture" text). Default false = S5 unbound. */
	virtual bool CaptureSample(int32 /*RunIndex*/, int32 /*RecordStep*/, FString& /*OutAbortReason*/) { return false; }
	/** Last: the per-step body of record step Step (>= 0; pre-roll never reaches it). */
	virtual EShotSimStepResult Step(int32 RunIndex, int32 RecordStep, float DeltaSeconds, FString& OutAbortReason) = 0;
	/** Route bakes (doc 81 / the Route-bakes slice): every PRE-ROLL world tick (PreRollStep < 0, after the off-dt accounting and the
	 *  tick count, where the skeleton used to just return). Nothing is recorded into the track for a pre-roll step; the client may
	 *  keep its own samples (the Route cache stores the 5 s before the shot). False = abort with OutAbortReason. Default true and no
	 *  side effect: a client that does not override it (GenAnim) runs exactly the pre-hook statement sequence. */
	virtual bool PreRollStep(int32 /*RunIndex*/, int32 /*PreRollStep*/, FString& /*OutAbortReason*/) { return true; }

	// ---- run hooks (S5) --------------------------------------------------------------------------------------------
	/** On the spawn frame (gate passed, world valid), BEFORE the RNG seed: run RunIndex begins. Baker: run 1 re-SOLVES
	 *  from the same snapshot and resets its per-run driver bookkeeping. False = OutError: run 0 aborts, run > 0 is
	 *  abandoned (a determinism warning). Default true = S5 unbound. */
	virtual bool PrepareRun(int32 /*RunIndex*/, UWorld& /*World*/, FString& /*OutError*/) { return true; }
	/** Immediately after the RNG seed, inside the script-execution window: build the spawn parameters and spawn the run's
	 *  proxy (baker: SpawnConfiguredProxy). Must not draw on FMath's RNG before the spawn itself (doc 76 section 4.2
	 *  item 3). Null = failure with OutError (logged as "proxy <OutError>"). */
	virtual ATheatreCharacterProxy* Spawn(int32 RunIndex, UWorld& World, FShotSimSpawned& OutSpawned, FString& OutError) = 0;
	/** After the spawn passed every check, the forced LOD / gait are set and the track is stepping. */
	virtual void OnTrackStarted(int32 /*RunIndex*/) {}
	/** On the core tick that sees run RunIndex's track Done, BEFORE its proxy is destroyed. NowWall = that tick's wall time. */
	virtual void OnTrackDone(int32 /*RunIndex*/, double /*NowWall*/) {}
	/** First thing in every proxy teardown of track RunIndex (Proxy may be null - the track has none): unbind the client's
	 *  delegates on it (aborting a move on destroy fires OnRequestFinished). */
	virtual void ReleaseProxy(int32 /*RunIndex*/, ATheatreCharacterProxy* /*Proxy*/) {}
	/** A strict failure of the simulation (run 0, or anything the re-run may not abandon). The client must end the run
	 *  (StopSimulation -> End); if it does not, the session releases itself (with a warning). */
	virtual void Abort(const FString& Error) = 0;
	/** The simulation is over - every run done, or the re-run abandoned (RerunAbandoned = the "re-run ABANDONED: <why>"
	 *  result, already logged; empty when every run completed). TickAfterSimulation takes over from the next core tick. */
	virtual void OnSimulationComplete(const FString& RerunAbandoned) = 0;
	/** S6 (was the CoreTick delegate): from the core tick AFTER OnSimulationComplete on, every core tick, exactly as the
	 *  pre-S5 Finalize phase ran (the session's ticker sits at the client's old ticker slot, registered in Begin). False
	 *  stops the session's ticker; a client whose owner is gone returns false (S5: an unbound delegate stopped it). */
	virtual bool TickAfterSimulation(float DeltaTime) = 0;
};

UCLASS()
class UTheatreShotSimSession : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/**
	 * Starts the one run: engages the fixed-step clock at Config.Dt, then - in this order, which is the baker's
	 * pre-lift order (doc 76 piece 2) - registers the session's world post-tick (the S4 skeleton), the session's core
	 * ticker (S5; it runs the simulation phases, then the client's TickAfterSimulation), binds the cancel events (World /
	 * StageActor filter and bind their own), and pushes the undo barrier. The CALLER must already have published its
	 * own run state (the baker's `Run = R`) so a cancel that fires immediately finds it. False + OutError (nothing
	 * engaged, nothing bound) if a run is already active, NumRuns is out of range, or the clock cannot be taken. Run 0
	 * spawns on the first core tick already on the fixed step. The session holds Client until End.
	 */
	bool Begin(const FShotSimConfig& Config, TSharedRef<IShotSimClient> Client, UWorld* World, AUsdStageActor* StageActor, FString& OutError);

	bool IsRunning() const;

	/** S6: a track is being stepped (the post-tick only steps then). False when idle. The client's own delegates (GenAnim:
	 *  OnPathFinished) read this instead of keeping a mirror of the session's phase. */
	bool IsSimulating() const;
	/** S6: the run being spawned / stepped (0 = the bake, 1 = the determinism re-run); INDEX_NONE when idle. */
	int32 GetActiveRunIndex() const;

	/** S4: the running session's recording (null when idle). The client keeps the pointer for the life of ITS run. */
	TSharedPtr<FShotSimRecording> GetRecording() const;

	/** The FApp fixed-step values the clock saved at Begin (for the client's "was" log line). 0 / false when idle. */
	bool GetPrevUseFixedTimeStep() const;
	double GetPrevFixedDeltaTime() const;

	/**
	 * S5: the baker's StopSimulation, now the session's - unhook the world post-tick -> destroy every track's proxy
	 * (client ReleaseProxy first, then forced gait -1, then DestroyActor) -> restore the clock (logs "fixed time step
	 * restored ..."). In that order; idempotent. B3: the NORMAL path no longer needs the client to call it - the session
	 * itself unhooks and restores the clock in CompleteSimulation, right after the last proxy is destroyed (CR2 finding 5:
	 * no client can leave the editor on fake time), so the client's finalize call is a no-op. The client still calls it on
	 * its abort / cancel / finish paths (the simulation may not have completed).
	 */
	void StopSimulation();
	/** Removes the post-tick registration. Idempotent. First step of StopSimulation (and of CompleteSimulation, B3). */
	void UnhookWorldTick();
	/** Restores FApp's fixed step and logs "fixed time step restored ..." (exactly once per run: it acts only while the
	 *  clock is engaged). Idempotent. Last step of StopSimulation and of CompleteSimulation (B3). */
	void RestoreClock();
	/**
	 * Terminal release, the baker's Finish order: (StopSimulation - a no-op after the client's own) -> unbind the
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

	/** S5: the session's core ticker - the simulation phases (TickSimulation), then the client's TickAfterSimulation (S6). */
	bool OnCoreTick(float DeltaTime);
	/** S5: AwaitSpawn / Simulating, moved out of the baker's OnCoreTick in its order. Returns the ticker's keep-ticking. */
	bool TickSimulation(const TSharedPtr<FShotSimRun>& Keep);
	/** S5: PrepareRun -> seed -> script window [client Spawn] -> live-proxy check -> forced LOD / gait -> start the track. */
	bool SpawnTrack(const TSharedPtr<FShotSimRun>& Keep, UWorld& World, double NowWall);
	/** S5: the client's Abort; a backstop End if the client did not end the run. Always false (stop ticking). */
	bool AbortRun(const TSharedPtr<FShotSimRun>& Keep, const FString& Why);
	/** S5: the determinism re-run is a DIAGNOSTIC - a failure in it is a warning, never an abort. Always true. */
	bool AbandonRerun(const TSharedPtr<FShotSimRun>& Keep, const FString& Why);
	/** S5: the simulation is over; the client's TickAfterSimulation runs from the next core tick. B3: first unhooks the world
	 *  tick and restores the clock (every proxy is already destroyed by then), before the client hears of it. */
	void CompleteSimulation(const TSharedPtr<FShotSimRun>& Keep, const FString& RerunAbandoned);
	/** S5: one track's proxy teardown (the baker's DestroySimProxy). */
	void DestroyProxy(FShotSimRun& InRun, int32 TrackIndex);

	void BindCancelEvents();
	void UnbindCancelEvents();
	void OnCancelEvent(const TCHAR* Why);

	/** Null when idle. S3: the single running session's lifecycle state (mirrors UTheatreGenAnimBaker::Run's lifetime:
	 *  set in Begin, dropped in End, which the baker calls from Finish just before it drops its own Run). */
	TSharedPtr<FShotSimRun> Run;
};
