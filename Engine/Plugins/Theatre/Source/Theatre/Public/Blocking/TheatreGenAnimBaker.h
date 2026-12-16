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
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Engine/EngineBaseTypes.h"

#include "TheatreGenAnimBaker.generated.h"

class UTheatreShots;
class UTheatreTimeline;
class UWorld;
struct FAIRequestID;
struct FPathFollowingResult;
/** B2 S4: one record step's root state (module-private TheatreShotSimSession.h). */
struct FShotSimRootSample;
/** The running bake. Private type (TheatreGenAnimBaker.cpp); the subsystem only holds it. */
struct FTheatreGenAnimBakeRun;
/** Doc 92 P2: one kept simulate-only result. Private type (TheatreGenAnimBaker.cpp). */
struct FTheatreRoutePreviewKept;
/** Doc 92 P4: what one Route commit did. Private type (TheatreGenAnimBaker.cpp). */
struct FTheatreRouteCommitOutcome;
class AUsdStageActor;
class ATheatreCharacterProxy;
class UAnimInstance;
class UTheatreNavDriverComponent;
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

	/**
	 * The CURRENT Route fingerprint: ComputeSolverFingerprint WITHOUT its CVar-dependent ";range=" tail (a Route bake always runs its own
	 * range, whatever Theatre.GenAnim.Bake.LegacyRange says) + the Route part (route-baker code version, the stored range, the beat
	 * split). Exactly what a Route bake records as bake:solverFingerprint, and what the Route take projection compares against. Game thread.
	 *
	 * bWithBeatClipList (2026-10-13, lead: editing the clip list makes Route takes that baked a clip out of date): appends, LAST,
	 * ";beat_clips.json=<md5 of the parsed Content/Direction/beat_clips.json>". The bake asks for it when it plays a clip (any montage
	 * step); the projection asks for it when the take's record carries it OR names a clip (RouteFingerprintHasBeatClipList / timings).
	 * A take that played no clip keeps its exact old string. A list edit then reads as a SETTINGS change naming beat_clips.json.
	 */
	THEATRE_API FString ComputeRouteSolverFingerprint(bool bWithBeatClipList = false);

	/**
	 * Slice X5 (doc 89a, traversals): ComputeRouteSolverFingerprint(bWithBeatClipList), then - only for a bake that PLAYED a traversal
	 * clip - ";beat_clips.json/events=<md5 of the parsed 'events' section>" (an edit of the traversal clip list reads it out of date,
	 * a SETTINGS change naming that key), then one ";traversal@<mark>=<decision>" per mark with a traversal decision (lead ruling
	 * 2026-10-13: "the bake record stores the decision made ... so a flip reads out of date"; the decision string is
	 * TheatreRouteTraversal's FRouteSolveResult::MarkDecisions entry). With neither, the string is exactly
	 * ComputeRouteSolverFingerprint(bWithBeatClipList) - a take that played no traversal never changes.
	 * TraversalDecisions = "<mark name>=<decision>" entries, in mark order.
	 */
	THEATRE_API FString ComputeRouteSolverFingerprintWithTraversals(bool bWithBeatClipList, bool bWithTraversalClips, const TArray<FString>& TraversalDecisions);

	/** True when a recorded Route fingerprint carries the beat clip list part (ComputeRouteSolverFingerprint(true)). */
	THEATRE_API bool RouteFingerprintHasBeatClipList(const FString& Fingerprint);

	/** True when a recorded Route fingerprint carries the traversal clip list part (";beat_clips.json/events="). */
	THEATRE_API bool RouteFingerprintHasTraversalClips(const FString& Fingerprint);

	/** The recorded fingerprint's traversal decisions as "<mark name>=<decision>" (in order; empty when it has none). The take projection
	 *  cannot re-derive a decision without a navmesh solve, so it compares against these verbatim - a FLIP is caught by the next solve
	 *  that runs the planner (the bake's BEGIN line), not by the timeline badge. */
	THEATRE_API TArray<FString> RouteFingerprintTraversalDecisions(const FString& Fingerprint);

	/**
	 * Doc 94 6.2: Fingerprint + ";sync=<GRouteSyncCodeVersion>" when bSynced (the take baked at least one "Arrive with" mark), else
	 * Fingerprint unchanged. Appended LAST (after the traversal parts), so an unsynced take keeps its exact string.
	 */
	THEATRE_API FString WithRouteSyncPart(const FString& Fingerprint, bool bSynced);

	/** True when a recorded Route fingerprint carries the arrive-with part (";sync="). */
	THEATRE_API bool RouteFingerprintHasSync(const FString& Fingerprint);

	/**
	 * Doc 95: Fingerprint + ";pair=<GRoutePairCodeVersion>;pairs=<md5 of the parsed beat_clips.json pairs section>" when bPaired (the take
	 * baked a paired beat), else Fingerprint unchanged. Appended LAST (after the sync part), so an unpaired take keeps its exact string
	 * and a catalogue edit never flips it. The projection recomputes it when the record carries it (RouteFingerprintHasPairs).
	 */
	THEATRE_API FString WithRoutePairsPart(const FString& Fingerprint, bool bPaired);

	/** True when a recorded Route fingerprint carries the paired part (";pair="). */
	THEATRE_API bool RouteFingerprintHasPairs(const FString& Fingerprint);

	/**
	 * Doc 95 "As built (get-up)": Fingerprint + ";getup=<GRouteGetUpCodeVersion>" when bGetsUp (the take baked a victim set to get up after
	 * its ragdoll), else Fingerprint unchanged. Appended LAST (after the pairs part), so a stays-down takedown and every other take keep their
	 * exact string. The projection recomputes it when the record carries it (RouteFingerprintHasGetUp).
	 */
	THEATRE_API FString WithRouteGetUpPart(const FString& Fingerprint, bool bGetsUp);

	/** True when a recorded Route fingerprint carries the get-up part (";getup="). */
	THEATRE_API bool RouteFingerprintHasGetUp(const FString& Fingerprint);

	/** Doc 103: Fingerprint + ";stride=<GRouteStrideCodeVersion>" when bStride (the take baked a pre-shot start or a turn on arrival),
	 *  else Fingerprint unchanged. Appended LAST (after the get-up part). */
	THEATRE_API FString WithRouteStridePart(const FString& Fingerprint, bool bStride);

	/** True when a recorded Route fingerprint carries the doc 103 part (";stride="). */
	THEATRE_API bool RouteFingerprintHasStride(const FString& Fingerprint);

	/** Doc 108 (stream C): Fingerprint + ";upper=<GRouteUpperCodeVersion>;upperclips=<UpperClipsMd5>" when bUpper (the take has upper-body
	 *  items or a perform beat), else Fingerprint unchanged. Appended LAST (after the stride part). UpperClipsMd5 =
	 *  TheatreUpperBody::UpperClipsHash of the take's clip references (empty prints "none"). The projection appends it whenever the TAKE
	 *  has items / a perform beat (not only when the record carries it): a record without it reads BAKE CODE CHANGED. */
	THEATRE_API FString WithRouteUpperPart(const FString& Fingerprint, bool bUpper, const FString& UpperClipsMd5);

	/** True when a recorded Route fingerprint carries the doc 108 part (";upper="). */
	THEATRE_API bool RouteFingerprintHasUpper(const FString& Fingerprint);

	/** Fall v1 (stays down, 2026-11-11): Fingerprint + ";fall=<GRouteFallCodeVersion>" when bFall (the take baked a fall beat), else
	 *  Fingerprint unchanged. Appended LAST (after the upper part), so every take without a fall keeps its exact string. The projection
	 *  recomputes it when the record carries it (RouteFingerprintHasFall). */
	THEATRE_API FString WithRouteFallPart(const FString& Fingerprint, bool bFall);

	/** True when a recorded Route fingerprint carries the fall part (";fall="). */
	THEATRE_API bool RouteFingerprintHasFall(const FString& Fingerprint);

	/** 2026-11-11: Fingerprint + ";vaultdrop=<GRouteVaultDropCodeVersion>" when bVaultDrop (the take baked at least one vault / hurdle over a
	 *  lower far side), else Fingerprint unchanged. Appended LAST (after the fall part), so every other take keeps its exact string. The
	 *  projection recomputes it when the record carries it (RouteFingerprintHasVaultDrop). */
	THEATRE_API FString WithRouteVaultDropPart(const FString& Fingerprint, bool bVaultDrop);

	/** True when a recorded Route fingerprint carries the vault-then-drop part (";vaultdrop="). */
	THEATRE_API bool RouteFingerprintHasVaultDrop(const FString& Fingerprint);

	/** 2026-11-11 (choreoGRAPH sitOn, S3): Fingerprint + ";sit=<SitValue>" when bSit (the take baked a sit), else Fingerprint unchanged.
	 *  SitValue = TheatreRouteSit::SitFingerprintValue (the sit code version, the PrecomputedWarp engine-edit marker, the bench catalogue's
	 *  md5). Appended LAST (after the vault-then-drop part), so every other take keeps its exact string. The projection recomputes it when
	 *  the record carries it (RouteFingerprintHasSit). */
	THEATRE_API FString WithRouteSitPart(const FString& Fingerprint, bool bSit, const FString& SitValue);

	/** True when a recorded Route fingerprint carries the sit part (";sit="). */
	THEATRE_API bool RouteFingerprintHasSit(const FString& Fingerprint);

	/** Doc 129 ("Loosen a group"): Fingerprint + ";loose=<GRouteLooseCodeVersion>" when bLoose (the take CARRIES at least one Loose value -
	 *  a departure delay or a pace, applied or not), else Fingerprint unchanged. Appended OUTERMOST (after the sit part), so every take
	 *  without a Loose value keeps its exact string. "loose" is a CODE key. The projection appends it when the TAKE carries a value (its
	 *  view's "loose"), not only when the record does. */
	THEATRE_API FString WithRouteLoosePart(const FString& Fingerprint, bool bLoose);

	/** True when a recorded Route fingerprint carries the Loose part (";loose="). */
	THEATRE_API bool RouteFingerprintHasLoose(const FString& Fingerprint);

	/** B5 (2026-12-14): Fingerprint + ";rig=<GRouteRigCodeVersion>" when bConverted (the take's character is a converted DCC character,
	 *  baked by its own retarget, TheatreRouteRig), else Fingerprint unchanged. Appended OUTERMOST (after the loose part), so every kit
	 *  Manny take keeps its exact string. "rig" is a CODE key. The projection appends it when the RECORD carries it (a converted take could
	 *  not be recorded before this part existed). */
	THEATRE_API FString WithRouteRigPart(const FString& Fingerprint, bool bConverted);

	/** True when a recorded Route fingerprint carries the rig part (";rig="). */
	THEATRE_API bool RouteFingerprintHasRig(const FString& Fingerprint);

	/** CompareSolverFingerprints' answer. */
	struct FSolverDrift
	{
		/** The take was baked under a different fingerprint: SOLVER_DRIFT (a soft badge - the take still plays). */
		bool bDrift = false;
		/** The difference includes the bake code (code= / route= / engine=), not only settings. */
		bool bBakeCodeChanged = false;
		/** One plain-words line for the badge tooltip / Take.List / the BEGIN log; empty when !bDrift. */
		FString Reason;
	};

	/**
	 * THE out-of-date rule for every character bake, GenAnim and Route alike (2026-10-13): a take whose recorded bake:solverFingerprint
	 * is non-empty and differs from the current one (ComputeSolverFingerprint for GenAnim, ComputeRouteSolverFingerprint for Route) is
	 * SOLVER_DRIFT. Python never reports it (it compares input hashes only), so the C++ projections and the bakers' BEGIN lines apply it.
	 * The Reason names the bake code first when that changed ("the bake code changed since this take was baked ...") - so a code-version bump reads as exactly
	 * that, not as a generic settings change - and otherwise lists the settings that differ. An empty recorded fingerprint (an old record
	 * without one) is not drift: there is nothing to compare.
	 */
	THEATRE_API FSolverDrift CompareSolverFingerprints(const FString& Recorded, const FString& Current);
}

struct FTheatreGenAnimBakeOptions
{
	/** After activation, wait for the stage actor to resync and run the stage-actor read-back comparison. */
	bool bVerifyAfterActivate = false;
	/**
	 * Doc 92 P2, StartRouteBake ONLY (StartBake never reads it): the timeline bar's Play of an unrecorded take. Every refusal,
	 * the solve, the simulation and the measure are a bake's, exactly; then, instead of reserve / write / record / activate, the
	 * cache is written by the same writer to a scratch file under Saved/Theatre/RoutePreview, the character is pointed at it from
	 * the stage's SESSION layer (never saved) and the result is KEPT (HasRoutePreview). Nothing in the project tree is written.
	 * bVerifyAfterActivate is not used.
	 */
	bool bSimulateOnly = false;
	/** Route only. False = no root-determinism re-run whatever Theatre.GenAnim.Bake.VerifyRootDeterminism says (the bar's buttons;
	 *  doc 92 section 8). That CVar is outside the fingerprint, so this changes nothing a bake records. */
	bool bAllowDeterminismRerun = true;
	/**
	 * Doc 94 6.3 rule 3, StartRouteBake with bSimulateOnly ONLY (the Play batch; a bake that writes refuses a non-empty one - 5.4: Record
	 * reads the leader's RECORDED arrival, nothing else): {leaderTakeId: {leaderMark: arriveSeconds}} from the leaders' KEPT Play results,
	 * seconds from the shot's first frame. Sent to querylib.get_route_take as sync_basis, so the snapshot's hashes are the follower's
	 * WOULD-BE hashes once those leaders are recorded as watched, and each synced mark naming such a leader mark is re-timed to this exact
	 * number instead of requiring a playing, FRESH recording. Empty (the default) = the call and the bake exactly as before.
	 */
	TMap<FString, TMap<FString, double>> SyncBasis;
};

/** Doc 92 P3 / P4: what the bar's batch does with its takes. */
enum class ETheatreRouteBatchMode : uint8
{
	/** Simulate-only (kept, played from the session layer; nothing written). */
	Play,
	/** Write: commit a kept result that still matches, else simulate and write (a full Route bake). */
	Record,
};

enum class ETheatreRouteBatchItemState : uint8
{
	Queued,
	Running,
	/** Play: simulated now and kept. */
	Simulated,
	/** Play: its kept simulation still matched - not simulated again. */
	Reused,
	/** Record: recorded and activated. */
	Written,
	/** Record: recorded, but activation was refused ("baked but not activated"; never rolled back). */
	NotActivated,
	/** StartRouteBake refused it (Detail = its reason). */
	Skipped,
	Failed,
	/** Not run, or stopped by Esc / leaving the mode before its write. */
	Cancelled,
	/** Doc 94 6.3 rule 2: a take pulled in only to be RE-CHECKED after its leader(s) ran (FTheatreRouteBatchItem::bRecheck) is still
	 *  up to date - Play: its would-be hash is its recording's, so the recording plays; Record: nothing to write. */
	UpToDate,
};
THEATRE_API const TCHAR* LexToString(ETheatreRouteBatchItemState State);

struct FTheatreRouteBatchItem
{
	FString TakePath;
	ETheatreRouteBatchItemState State = ETheatreRouteBatchItemState::Queued;
	/** The reason (Skipped / Failed / Cancelled / NotActivated), or a note. */
	FString Detail;
	/** Record: the artifact written. */
	FString ArtifactPath;
	/** Record: the kept Play result was written, no simulation ran. */
	bool bReused = false;
	/** Doc 94 6.3 rule 2: not dirty when the batch started - queued only to be decided after its leader(s) (UpToDate, or run as dirty). */
	bool bRecheck = false;
};

struct FTheatreRouteBatchStatus
{
	bool bOpen = false;
	ETheatreRouteBatchMode Mode = ETheatreRouteBatchMode::Play;
	/** Index of the take being processed; INDEX_NONE before the first / after the last. */
	int32 Current = INDEX_NONE;
	bool bCancelled = false;
	TArray<FTheatreRouteBatchItem> Items;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnTheatreRouteBatchFinished, const FTheatreRouteBatchStatus& /*Finished*/);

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

	// ---- Doc 92 P2: kept simulate-only results (the bar's Play). One per take; at most one per character on the stage. -----------
	// A kept result = its scratch file + the session-layer payload that plays it + everything the capture half measured (what a later
	// Record commits without simulating again, P4). Dropped - payload removed, scratch file deleted (or left for the start-up sweep
	// when the crate is still mapped) - on: an edit of the take (its projected input hash changes), a re-simulation, a recorded take
	// being activated on the character (TheatreRoute::ActivateTake), any shot load / unload, an obstacle (prp / fol / env) changing
	// on the stage (P5), being recorded (CommitKept), leaving choreoGRAPH (its controller), and subsystem shutdown; the scratch
	// folder is swept at start-up. Game thread.

	/** True while the running bake is a simulate-only one (FTheatreGenAnimBakeOptions::bSimulateOnly). */
	bool IsSimulatingPreview() const;
	bool HasRoutePreview(const FString& TakePath) const;
	/**
	 * Doc 94 S7 (clearance): the kept simulation's root path - the proxy mesh's world location (UE cm) for every stored frame, the first at
	 * OutFirstFrame (the cache's first stage frame: the 5 s pre-roll is in it). False (Outs untouched) when nothing is kept for TakePath.
	 * Reads the capture only; nothing is simulated or written.
	 */
	bool GetRoutePreviewRootTrack(const FString& TakePath, int32& OutFirstFrame, TArray<FVector>& OutLocations) const;
	/**
	 * Doc 95 "As built (walking victim settles; recorded re-place)": the KEPT Play result of VictimTakePath (not dropped, PLAYBACK GO -
	 * BuildKeptSyncBasis's rule) - its paired beat Mark / Beat's clip_start_seconds and clip_start_pose (feet UE cm, actor yaw deg), the very
	 * doubles a Play batch hands the attacker's bake. False (Outs untouched) when nothing usable is kept. Reads the capture only. Game thread.
	 */
	bool GetKeptPairClipStart(const FString& VictimTakePath, const FString& Mark, const FString& Beat, double& OutClipStartSeconds,
		FVector& OutFeetCm, double& OutYawDeg) const;
	/**
	 * Whether the kept result of TakePath can be played as it is (doc 92 section 3: not dropped; a fresh querylib.get_route_take has the
	 * same input and island hash; the Route fingerprint with its traversal decisions is unchanged; same shot and shot end; the
	 * character's mesh where calibration saw it; the session payload still names its scratch file). False + OutWhyNot otherwise
	 * (one Python call).
	 */
	bool IsRoutePreviewReusable(const FString& TakePath, FString& OutWhyNot);
	void DiscardRoutePreview(const FString& TakePath, const FString& Why);
	void DiscardRoutePreviewsForPrim(const FString& CharacterPrimPath, const FString& Why);
	void DiscardAllRoutePreviews(const FString& Why);

	// ---- Doc 92 P3 / P4: the bar's Play / Record over SEVERAL takes, one after another, on this baker. ---------------------------
	/**
	 * Queue TakePaths (duplicates dropped, order kept) and process them one per core tick after the previous one finished:
	 *  - a kept Play result that still matches (IsRoutePreviewReusable) is not simulated again: Play reuses it, Record commits it
	 *    (CommitKept - written exactly as it was watched);
	 *  - else StartRouteBake: simulate-only for Play, a full bake (simulate, write, record, activate) for Record; never the
	 *    determinism re-run. A refusal is that take's skip reason, in StartRouteBake's own words.
	 * IsBaking() is true from here until OnRouteBatchFinished (every bake lock holds between two takes too). False + OutError =
	 * not started (a batch or a bake is running, nothing to do); nothing is broadcast then. Game thread.
	 *
	 * Doc 94 6.3 (rules 2-5), for a CHARACTER take that waits for others (UTheatreRouteTake::GetDependsOnPrims non-empty; every other
	 * take takes no extra step): one querylib.get_route_take first - in Play with sync_basis = its leaders' KEPT arrivals - whose
	 * marks' syncs name the leader takes. A leader in this batch that did not succeed skips it ("waits for Manny1, which was not
	 * simulated", TheatreRouteButtons::BlockedByLeader). A RecheckTakePaths take (pulled in by the closure, not dirty) that reads FRESH
	 * there is UpToDate. Otherwise as above, the reuse check and the Play simulation fed the same sync_basis (Record: never - it reads
	 * the leaders' new recordings). RecheckTakePaths must also be in TakePaths; empty = the batch exactly as before.
	 */
	bool StartRouteBatch(const TArray<FString>& TakePaths, ETheatreRouteBatchMode Mode, FString& OutError,
		const TArray<FString>& RecheckTakePaths = TArray<FString>());
	/** Esc: the running take stops before its write (a write already begun finishes - never rolled back); the rest never start. */
	void CancelRouteBatch();
	bool IsRouteBatchOpen() const;
	/** The open batch, or the last one (bOpen false) - cheap, safe every paint. */
	const FTheatreRouteBatchStatus& GetRouteBatchStatus() const { return Batch; }
	FOnTheatreRouteBatchFinished OnRouteBatchFinished;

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
	/** Doc 92 P2: FinalizeRoute's end for a simulate-only run, with its capture: scratch cache, session-layer payload, the PLAYBACK
	 *  GO / NO-GO line, keep, Finish. */
	bool FinishRoutePreview(const TSharedPtr<FTheatreGenAnimBakeRun>& Current, const TSharedPtr<FTheatreRoutePreviewKept>& Kept);
	/** Doc 92 P4: reserve -> write -> record -> activate one capture (a bake's own, or a kept Play result). Never calls Finish / Abort.
	 *  False = nothing recorded (Out.Error); true = recorded, Out.bActivated says whether it also plays (else Out.Error says why). */
	bool CommitRouteResult(const FTheatreRoutePreviewKept& Kept, FTheatreRouteCommitOutcome& Out);
	/** Doc 92 P4: Record of a kept Play result that still matches (the caller checked IsRoutePreviewReusable): StartRouteBake's
	 *  remaining refusals (a bake running, an agent turn, sq01, the shot, the route file's unsaved edits), then CommitRouteResult,
	 *  the scratch-vs-artifact md5 self-check, and the kept result is dropped. No simulation, no clock. */
	bool CommitKept(const FString& TakePath, FTheatreRouteCommitOutcome& Out);
	void DiscardPreviewEntry(const TSharedPtr<FTheatreRoutePreviewKept>& Kept, const FString& Why);
	/** Binds the drop triggers (shot load / unload, the shot's projection, the stage's prim notices) while anything is kept. */
	void UpdatePreviewWatch();
	void HandlePreviewShotChanged(UTheatreShots* Shot);
	void HandlePreviewProjectionChanged();
	/** Doc 92 P5: an obstacle (prp / fol / env) changed - the navmesh the kept simulations ran on is gone: drop them all (next tick). */
	void HandlePreviewPrimChanged(const FString& PrimPath, bool bResync);

	// ---- Doc 92 P3 / P4 batch
	bool TickRouteBatch(float DeltaTime);
	void HandleBatchBakeFinished(const FString& TakePath, bool bSuccess, const FString& Error, const TArray<FString>& Warnings,
		const FString& CachePath, bool bActivated);
	/** Marks what never ran as cancelled, closes the batch (IsBaking() drops) and broadcasts OnRouteBatchFinished. */
	void EndRouteBatch();
	/** Doc 94 6.3 rule 3: {leaderTakeId: {mark: arrive seconds}} of every KEPT Play result (not dropped, PLAYBACK GO) of a prim
	 *  FollowerTakePath waits for - the exact doubles its timings rows hold (what CommitKept would record). Empty when none. */
	TMap<FString, TMap<FString, double>> BuildKeptSyncBasis(const FString& FollowerTakePath) const;
	/** IsRoutePreviewReusable with the fresh snapshot queried with SyncBasis (empty = exactly IsRoutePreviewReusable). */
	bool IsRoutePreviewReusableWithBasis(const FString& TakePath, const TMap<FString, TMap<FString, double>>& SyncBasis, FString& OutWhyNot);
	/** S6: RunIndex is the binding's payload (bound at that run's t = 0), not a mirror of the session's run index. */
	void OnPathFinished(FAIRequestID RequestID, const FPathFollowingResult& Result, int32 RunIndex);
	/** Slice X5: the GOAL is reached (the follower finished, or a traversal handed back ON the GOAL) at record step Step: its queue. */
	void CompleteGoal(int32 RunIndex, int32 Step, bool bDriverActsThisStep, const FString& How);
	/** Slice X5 (Route takes with a traversal only; returns true at once otherwise): the hand-off at a take-off and the hand-back at
	 *  the landing, in SimStep after the per-leg cruise. False + OutAbortReason = abort. */
	bool SimTraversalStep(int32 RunIndex, int32 Step, FString& OutAbortReason);
	/** Doc 91 step 5b: THE ONE walk-on after a traversal hands the root back - a clip's hand-back and a jump's touchdown alike: the
	 *  GOAL reached on the landing, landing-as-arrival (the mark's queue begins on this step), or the rest of the solved path requested
	 *  from the feet. TraversalIndex indexes the run's traversals; Actor / Driver are the run's proxy parts. False + OutAbortReason = abort. */
	bool WalkOnFromHandBack(int32 RunIndex, int32 Step, int32 TraversalIndex, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
		FString& OutAbortReason);
	/** 2026-11-11 VAULT-THEN-DROP (SimTraversalStep's clip branch, the active traversal only): while the clip plays toward C, nothing; on
	 *  the planned hand-off step (hand-off + ClipSteps, or earlier if the clip stopped by itself - logged) the clip is stopped with its
	 *  own blend-out, the consumer lets go of the root, and the jump owner flies the fall (TheatreRouteJump::ReplanFromTakeOff from the
	 *  real feet with the planned N; seam InAir). False + OutAbortReason = abort. */
	bool VaultDropToFall(int32 RunIndex, int32 Step, UAnimInstance* Anim, ATheatreCharacterProxy* Actor, UTheatreNavDriverComponent* Driver,
		FString& OutAbortReason);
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

	// ---- Doc 92 P2 kept previews (keyed by take path) and their drop triggers ---------------------------
	TMap<FString, TSharedPtr<FTheatreRoutePreviewKept>> RoutePreviews;
	/** Next scratch file serial (a used name is skipped: a crate opened in this process stays registered under its path). */
	int32 NextPreviewSerial = 0;
	TWeakObjectPtr<UTheatreTimeline> PreviewWatchTimeline;
	FDelegateHandle PreviewShotLoadedHandle;
	FDelegateHandle PreviewShotUnloadedHandle;
	TWeakObjectPtr<UTheatreShots> PreviewWatchShot;
	FDelegateHandle PreviewProjectionHandle;
	TWeakObjectPtr<AUsdStageActor> PreviewWatchStageActor;
	FDelegateHandle PreviewPrimChangedHandle;
	bool bPreviewPrimDiscardQueued = false;

	// ---- Doc 92 P3 / P4: the open (or last) batch ------------------------------------------------------
	FTheatreRouteBatchStatus Batch;
	/** True only inside TickRouteBatch's own StartRouteBake call (StartRouteBake refuses every other caller while a batch is open). */
	bool bBatchStartingTake = false;
	FTSTicker::FDelegateHandle BatchTickHandle;
	FDelegateHandle BatchFinishedHandle;
};
