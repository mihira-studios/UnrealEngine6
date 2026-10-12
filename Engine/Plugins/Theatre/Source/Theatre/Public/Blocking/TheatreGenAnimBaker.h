// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreGenAnimBaker - the production GenAnimTake bake (doc 53 section 12, Phase E).
//
// One bake at a time, process-wide (FApp's fixed step is global). For one take:
//   snapshot (querylib.get_gen_anim_take) -> navmesh solve (TheatreGenAnimSolver) -> fixed-step world-ticked
//   record of ONE proxy at fps x 3 (72 Hz at 24 fps) -> [optional root-determinism re-run] -> cache
//   (animlib.new_gen_anim_cache_path + TheatreGenAnim::WriteCache) -> animlib.record_gen_anim_bake ->
//   TheatreGenAnim::ActivateTake (D8) -> [optional stage-actor read-back verify].
//
// The Phase F card drives it through StartBake / CancelBake and the two delegates; until then the console is
// the only UI: Theatre.GenAnim.Bake <take_prim_path> [verify], Theatre.GenAnim.Bake.Cancel.
//
// The WHOLE EDITOR RUNS ON FAKE TIME while a bake simulates (FApp fixed step): the card must stay locked from
// OnBakeProgress's first broadcast until OnBakeFinished.
//
// Route takes (doc 81 / 82): the SECOND take adapter on this same baker - StartRouteBake. One baker, one Run, so every bake
// lock (card edits, the agent /exec refusal, ActivateTake's carve-out, the timeline) covers a Route bake too. A Route bake always
// runs the extended range and its cache also STORES the 5 s before the shot; the GenAnim path is unchanged (its cache starts at
// the shot's first frame, its record format is the old one).
// =====================================================================================

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "Engine/EngineBaseTypes.h"

#include "TheatreGenAnimBaker.generated.h"

class UTheatreShots;
class UWorld;
struct FAIRequestID;
struct FPathFollowingResult;
/** B2 S4: one record step's root state (module-private TheatreShotSimSession.h). */
struct FShotSimRootSample;
/** The running bake. Private type (TheatreGenAnimBaker.cpp); the subsystem only holds it. */
struct FTheatreGenAnimBakeRun;
/** B2 S6: the baker's shot-sim client adapter (file-local in TheatreGenAnimBaker.cpp, implements the module-private IShotSimClient). */
class FGenAnimBakeSimClient;

namespace TheatreGenAnim
{
	/**
	 * The CURRENT solver fingerprint (doc 53 section 8.1 / 8.3, D16(6)): a stable, human-readable string of the
	 * baker/solver code version, engine version, the measured gait table the driver actually uses, every
	 * Theatre.Nav.* / Theatre.GenAnim.* CVar value (debug-only ones excluded), substeps, settle and pre-roll
	 * parameters, and the proxy class / mesh / ABP / driver tunables. Deterministically ordered. A take whose
	 * recorded bake:solverFingerprint differs is SOLVER_DRIFT (soft badge, still plays). Game thread.
	 */
	THEATRE_API FString ComputeSolverFingerprint();
}

struct FTheatreGenAnimBakeOptions
{
	/** After activation, wait for the stage actor to resync and run the stage-actor read-back comparison. */
	bool bVerifyAfterActivate = false;
};

DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnTheatreGenAnimBakeProgress,
	const FString& /*TakePath*/, float /*Fraction 0..1*/, const FText& /*Phase*/);

DECLARE_MULTICAST_DELEGATE_SixParams(FOnTheatreGenAnimBakeFinished,
	const FString& /*TakePath*/, bool /*bSuccess*/, const FString& /*Error*/, const TArray<FString>& /*Warnings*/,
	const FString& /*CachePath*/, bool /*bActivated*/);

UCLASS()
class THEATRE_API UTheatreGenAnimBaker : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/**
	 * Starts a bake of the take at TakePrimPath (composed, /world/{scope}/takes/{slot}/genAnim_<8hex>) in the
	 * timeline's current shot. False + OutError if it cannot start (nothing changed; OnBakeFinished does NOT fire).
	 * True: exactly one OnBakeFinished follows.
	 */
	bool StartBake(const FString& TakePrimPath, const FTheatreGenAnimBakeOptions& Options, FString& OutError);

	/**
	 * Starts a bake of the CHARACTER Route take at TakePath (composed, /world/{scope}/takes/{slotKey}/rt_<8hex>) in the timeline's
	 * current shot - the second take adapter on this one character baker (doc 81: one baker, so every bake lock covers it).
	 * Snapshot (querylib.get_route_take) -> refusals -> two-pass solve -> the beat schedule played in authored order -> the
	 * extended range with the 5 s before the shot STORED in the cache -> animlib.new_route_artifact_path + WriteCache ->
	 * animlib.record_route_bake -> TheatreRoute::ActivateTake -> [verify]. Every refusal happens here, before anything is written
	 * or the clock is taken. False + OutError = not started (OnBakeFinished does NOT fire); true = exactly one OnBakeFinished
	 * follows. The tray's Record button's entry point; console Theatre.Route.Bake. Never reachable from an agent.
	 */
	bool StartRouteBake(const FString& TakePath, const FTheatreGenAnimBakeOptions& Options, FString& OutError);

	bool IsBaking() const;
	/** True while the running bake is a Route take's (StartRouteBake). */
	bool IsBakingRoute() const;
	FString GetActiveTakePath() const;

	// ---- Phase F card / timeline-bar progress accessors (doc 55 section 3.4) --------------------------
	// All read the last OnBakeProgress broadcast (or the running FTheatreGenAnimBakeRun once one exists);
	// every one of them is a cheap snapshot read, safe to call every paint/tick. Idle (no Run): -1 / empty /
	// 0.0, as documented per accessor below.

	/** Last OnBakeProgress fraction (0..1); -1 when idle. */
	float GetActiveFraction() const;
	/** Last OnBakeProgress phase; empty when idle. */
	FText GetActivePhase() const;
	/** Wall-clock seconds since StartBake; 0 when idle. */
	double GetActiveElapsedWallSeconds() const;
	/** Run 0's simulated seconds so far (WorldTicks * Dt - see the .cpp for why WorldTicks stands in for
	 *  "Step"); 0 when idle. */
	double GetActiveSimSeconds() const;
	/** The solved leg plan's total predicted seconds (R.PredictedSeconds) once the solve has completed; 0
	 *  before that point or when idle. */
	double GetActivePredictedSeconds() const;
	/** Run 0's solved, corner-rounded driven polyline (Sims[0].Solve.Solved.DrivenPoints) once the solve
	 *  has completed. False (Out untouched) before that point, when idle, and during a ROUTE bake (the GenAnim editor draws
	 *  this; a Route bake's path is not a GenAnim take's - doc 81 finding F9). */
	bool GetActiveDrivenPolyline(TArray<FVector>& OutPoints) const;

	/**
	 * Before the cache write: restores the clock, destroys the proxy, writes nothing. Once the cache write has
	 * started the write/record/activate sequence finishes (it is never interrupted mid-way, doc 53 section 4.4(iii));
	 * during the post-bake verify only the verify is stopped.
	 */
	void CancelBake();

	FOnTheatreGenAnimBakeProgress OnBakeProgress;
	FOnTheatreGenAnimBakeFinished OnBakeFinished;

private:
	/** B2 S6: the session's client adapter calls the private hooks below (it replaced S5's StartBake lambdas). */
	friend class FGenAnimBakeSimClient;

	bool OnCoreTick(float DeltaTime);
	// B2 S4: the world post-tick skeleton is UTheatreShotSimSession's (module-private); it calls these four back, in this
	// order, inside each post-tick (TheatreShotSimSession.h, IShotSimClient). No session enum here - other modules include
	// this header and the session's types are module-private (FShotSimRootSample is only forward-declared).
	// False + non-empty OutAbortReason = a deferred abort. S6: RunIndex = the track the session is stepping (no mirror).
	/** Before the off-dt accounting: false = do not step this tick (OutAbortReason set = also abort). */
	bool SimTickGate(int32 RunIndex, FString& OutAbortReason);
	/** Record step >= 0, before anything is recorded: the P3 capture gate, then the driver's root state. */
	bool SimSample(int32 RunIndex, int32 Step, FShotSimRootSample& OutSample, FString& OutAbortReason);
	/** Every k-th record step of run 0, after the session's alignment assert: the pose sample for the cache. */
	bool SimCaptureSample(int32 RunIndex, int32 Step, FString& OutAbortReason);
	/** The per-step body (t = 0 move request, actions, legs, approach, settle, hard cap, progress). bOutDone = run ended. */
	bool SimStep(int32 RunIndex, int32 Step, float DeltaSeconds, bool& bOutDone, FString& OutAbortReason);
	/** Route bakes only (a GenAnim run returns true at once): every pre-roll tick; captures the stored pre-roll pose samples of run 0. */
	bool SimPreRollStep(int32 RunIndex, int32 PreRollStep, FString& OutAbortReason);
	/** Route bakes: the Finalize phase (measure, timings, reserve, write, record, activate, then the shared verify phases). */
	bool FinalizeRoute(const TSharedPtr<FTheatreGenAnimBakeRun>& Current);
	/** S6: RunIndex is the binding's payload (bound at that run's t = 0), not a mirror of the session's run index. */
	void OnPathFinished(FAIRequestID RequestID, const FPathFollowingResult& Result, int32 RunIndex);
	void OnCancelEvent(const TCHAR* Why);

	void Abort(const FString& Error);
	void Finish(bool bSuccess, const FString& Error);

	/** Every OnBakeProgress.Broadcast site goes through this wrapper (doc 55 section 3.4) so the last
	 *  fraction/phase are always available to GetActiveFraction/GetActivePhase without threading a new
	 *  out-param through the whole bake state machine. */
	void BroadcastProgress(const FString& TakePath, float Fraction, const FText& Phase);

	// (BindCancelEvents / UnbindCancelEvents moved to the module-private UTheatreShotSimSession in B2 S3.)

	TSharedPtr<FTheatreGenAnimBakeRun> Run;

	// ---- Phase F progress snapshot (written only by BroadcastProgress) ---------------------------------
	float LastProgressFraction = -1.0f;
	FText LastProgressPhase;
};
