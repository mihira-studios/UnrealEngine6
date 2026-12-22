// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteSyncPreview - "Arrive with" in the solve PREVIEW (doc 94 slice S4, sections 5.2 step 5, 5.4, 5.5).
//
// PURE: the planner (TheatreRouteTraversal::SolveRouteTake, navmesh builds) is INJECTED, so the call budget is testable
// (Theatre.Route.Sync.VerifyOnce) and the JSON shape too (Theatre.Route.Sync.PreviewJson). TheatreRouteSolvePreview.cpp is the one
// caller today; the bake (S6) calls the same Run with the same inputs.
//
// WHO DECIDES THE LEADER'S NUMBER: theatre_py (querylib/_route_sync_preview.py), before the payload is sent - leaders first, the
// leader's PLAYING + FRESH recording ("recorded") else its own preview ("plan", cached per leader input hash), a proposal's ghost
// leader from the same proposal (K8). Each synced mark arrives here as payload marks[i].sync (ParseMarkSyncs). This file never reads
// another take.
//
// THE BUDGET (doc 94 5.2 step 5; at most 3 planner calls per synced mark, never a loop). All synced marks of the take are handled
// TOGETHER, so the budget is per TAKE - 3 calls however many marks are synced:
//   0. the plain SolveRouteTake (the caller's; unsynced takes stop here, byte for byte as before S4);
//   1. TheatreRouteSync::RetimeForSyncs on the plain solve's path / pieces (pure solver, no navmesh) -> in-memory travel / gait per
//      flexed leg + elastic slack per anchor -> ONE verify SolveRouteTake with them (clip re-selection by gait, run-ups: the real
//      planner, doc 94 K1);
//   2. only when the verify's arrival at a synced mark lands more than a frame from where the pure search put it (a clip switched):
//      ONE correction RetimeForSyncs with the AUTHORED marks on the verify's path / pieces, and ONE more verify. Then stop: what is
//      left is the residual, reported in plain words.
// A pure re-time that changes nothing (every sync met within a frame, or nothing may flex) makes NO planner call.
//
// Nothing is written: the overrides live in this call only (doc 94 5.2: "recomputed by preview and bake from the same inputs by the
// same function"). Elastic slack goes to the timing plan's elastic beats (TheatreRouteTiming::FMarkInput::ElasticSlackSeconds), never
// into a hold, because SolveRouteTake re-derives holds from the plan on every pass.
// =====================================================================================

#include "CoreMinimal.h"

#include "Blocking/TheatreRouteSync.h"

class FJsonObject;
class FJsonValue;

namespace TheatreRouteSyncPreview
{
	/** The preview JSON's marks[i].sync.status. */
	enum class EStatus : uint8
	{
		/** Arrives within one frame of the target. */
		Met,
		/** AMBER: later than the target by more than a frame after every allowed speed-up (LateSeconds). */
		Late,
		/** AMBER: earlier than the target by more than a frame after the elastic beat / every allowed slow-down (EarlySeconds). */
		Early,
		/** No re-time: no leader number (its plan could not be predicted), or the request was unusable. Message says why. */
		Refused,
		/** AMBER (doc 94 5.5): the named leader take is not the one playing for its character - re-timed against THAT take's times,
		 *  RetimeStatus says how it went. */
		NotPlaying,
		/** A SYNC_* problem from theatre_py (validity, doc 94 4.2): shown, the re-time skipped. */
		Broken,
	};

	/** "met" | "late" | "early" | "refused" | "not_playing" | "broken". */
	const TCHAR* LexToString(EStatus Status);

	/** One synced mark of the follower, exactly as the payload's marks[i].sync carries it (theatre_py `_route_sync_preview`). */
	struct FMarkSync
	{
		int32 MarkIndex = INDEX_NONE;
		FString MarkName;
		/** The leader prim's name (what the tray shows, e.g. "Manny1"), its named take, its mark spec name, and the offset (+ = later). */
		FString LeaderCharacter;
		FString LeaderTakePath;
		FString LeaderMark;
		double OffsetSeconds = 0.0;
		/** The leader's arrival at LeaderMark, seconds from the shot's first frame. Unset = no number (Problem / Unavailable says why). */
		TOptional<double> LeaderArriveSeconds;
		/** "recorded" (the leader's PLAYING + FRESH recording) | "plan" (its own preview, or a proposal ghost's) | "" (no number). */
		FString Basis;
		/** Another take of the leader's character is the one playing (doc 94 5.5). */
		bool bLeaderNotPlaying = false;
		/** The first SYNC_* problem (code + its plain sentence): status Broken, no re-time. */
		FString ProblemCode;
		FString Problem;
		/** Why there is no leader number (e.g. the leader's own plan failed): status Refused, no re-time. */
		FString Unavailable;
	};

	/** Reads marks[i].sync of every payload mark that has one, in mark order. False + OutError only for a malformed sync object. */
	bool ParseMarkSyncs(const TArray<TSharedPtr<FJsonValue>>& Marks, TArray<FMarkSync>& Out, FString& OutError);

	/** theatre_py's leader-side cost (payload "sync_stats"), for the one log line per follower preview. */
	struct FLeaderStats
	{
		double LeaderPreviewMs = 0.0;
		int32 LeaderPreviews = 0;
		int32 LeaderCacheHits = 0;
		/** The whole leader resolution for this take (shot model read + leader previews), ms. */
		double ResolveMs = 0.0;
	};
	void ParseLeaderStats(const TSharedPtr<FJsonObject>& Root, FLeaderStats& Out);

	/** The in-memory knobs one planner call is fed (never written). Parallel to the marks. */
	struct FOverrides
	{
		/** The leg INTO mark i is fed TravelSeconds[i] / GaitName[i] instead of what is authored. */
		TArray<bool> bLegChanged;
		TArray<double> TravelSeconds;
		TArray<FString> GaitName;
		/** Seconds the mark's elastic beats absorb (TheatreRouteTiming::FMarkInput::ElasticSlackSeconds). */
		TArray<double> ElasticSlackSeconds;
		/** Doc 129 leader-departure rule: the cut (<= 0) of the mark's Loose departure delay (TheatreRouteSync::FRetimeResult). */
		TArray<double> LooseDelayAdjustSeconds;

		bool HasAny() const;
		/** Same knobs within 0.1 ms (a correction that reproduces the verify's knobs is not run). */
		bool SameAs(const FOverrides& Other) const;
	};

	/** What one planner call hands back, reduced to what the re-time needs. */
	struct FPlannerResult
	{
		bool bOk = false;
		FString Error;
		/** The follower's solve inputs on THIS call's path / pieces / radii, with the AUTHORED travel / gait and slack-free holds (what
		 *  RetimeForSyncs re-times from - the correction pass's "same authored marks, the verify's path"). */
		TheatreRouteSync::FFollowerSolve Follower;
		/** Per mark: this call's predicted arrival, seconds from the shot's first frame. */
		TArray<double> ArrivalSeconds;
	};

	/** One planner call with Overrides applied. False (or Out.bOk false) = the planner failed; Out.Error says why. */
	using FPlanner = TFunctionRef<bool(const FOverrides& Overrides, FPlannerResult& Out)>;

	struct FMarkOutcome
	{
		FMarkSync Sync;
		EStatus Status = EStatus::Refused;
		/** "met" | "late" | "early" of the re-time itself (kept under NotPlaying); empty when it was skipped. */
		FString RetimeStatus;
		/** Leader arrival + offset (+ the Loose allowance on a loosened follower, doc 129: what the re-time aimed at). Unset when there was
		 *  no leader number. */
		TOptional<double> TargetSeconds;
		/** The follower's arrival at this mark in the REPORTED solve, and at its own pace (the plain solve). */
		TOptional<double> ArriveSeconds;
		TOptional<double> OwnPaceArriveSeconds;
		/** > 0 only for an amber shortfall beyond one frame. */
		double LateSeconds = 0.0;
		double EarlySeconds = 0.0;
		/** Seconds the window's anchor waits in its elastic beat(s) for this mark (0 almost always). */
		double ElasticWaitSeconds = 0.0;
		/** The card's one sentence. */
		FString Message;
		/** Doc 129, a LOOSENED follower's re-timed mark only (TheatreRouteSync::FSyncOutcome's numbers; false / 0 otherwise). */
		bool bLoose = false;
		double LooseNaturalSeconds = 0.0;
		double LooseAllowanceSeconds = 0.0;
		bool bLooseCapped = false;
		double LooseCapSeconds = 0.0;
		/** The leader-departure cut (<= 0) of this mark's Loose departure delay (TheatreRouteSync::FSyncOutcome). */
		double LooseDepartAdjustSeconds = 0.0;
	};

	struct FResult
	{
		/** One per FMarkSync, in mark order. */
		TArray<FMarkOutcome> Marks;
		/** Which planner result the preview reports: 0 = the plain one (nothing was re-timed), 1 = the verify, 2 = the correction's verify. */
		int32 ReportedCall = 0;
		/** What that result was fed (empty for 0). */
		FOverrides Reported;
		/** Planner calls made HERE (the plain one excluded): 0, 1 or 2. */
		int32 PlannerCalls = 0;
		/** Pure solver calls the re-time searches made (milliseconds, never navmesh). */
		int32 PureSolveCalls = 0;
		bool bCorrected = false;
		/** Plain sentences for the preview's warnings (a verify that failed, a correction that changed nothing). */
		TArray<FString> Notes;
	};

	/** THE function (see the file header). Plain = the caller's plain planner result. */
	FResult Run(const FPlannerResult& Plain, const TArray<FMarkSync>& Syncs, const TheatreRouteSync::FSyncOptions& Options, FPlanner Planner);

	/** The note on an amber NotPlaying card: "follows Manny1's take rt_1a2b3c4d, which is not the one playing - its times are from that take". */
	FString DescribeNotPlaying(const FMarkSync& Sync);

	/**
	 * The preview JSON's marks[i].sync (doc 94 section 14):
	 *   {status, retime_status|null, message, target_seconds|null, basis|null, late_seconds, early_seconds, arrive_seconds|null,
	 *    own_pace_arrive_seconds|null, elastic_wait_seconds, leader_character, leader_take_path, leader_mark, offset_seconds,
	 *    leader_arrive_seconds|null, problem_code|null}
	 * plus, ONLY on a loosened follower's re-timed mark (doc 129): loose_natural_seconds, loose_allowance_seconds, loose_capped,
	 * loose_cap_seconds (target_seconds then includes the allowance).
	 */
	TSharedRef<FJsonObject> OutcomeToJson(const FMarkOutcome& Outcome);

	/** The preview JSON's top-level "sync" summary: {synced_marks, planner_calls, pure_solve_calls, corrected, retime_ms,
	 *  leader_preview_ms, leader_previews, leader_cache_hits, leader_resolve_ms, notes}. */
	TSharedRef<FJsonObject> SummaryToJson(const FResult& Result, const FLeaderStats& Leaders, double RetimeMs);

	/** The one log line per follower preview (the lead measures the cost on sh002). */
	FString DescribeCost(const FResult& Result, const FLeaderStats& Leaders, double RetimeMs);

	// ---- Doc 94 S6: the BAKE's side. Same Run, same overrides (TheatreRouteSyncPlanner::Retime); only the leader's number and what an
	// amber / refused verdict does differ (doc 94 5.4).

	/**
	 * The bake's FMarkSync per synced mark, read from the bake SNAPSHOT (querylib.get_route_take marks[i].sync, the resolved row:
	 * leader_take_path, leader_character, leader_mark, offset_seconds, leader_state, leader_playing, leader_recorded_arrive_seconds,
	 * problems). The leader's number is its PLAYING, FRESH recording's arrival at leader_mark - nothing else (doc 94 5.4 bake row; the
	 * preview's "recorded" basis is the same rule, so preview and bake agree whenever the leader is recorded and fresh). Basis "recorded".
	 * False + OutRefusal (every refused mark, "; "-joined, plain words) when ANY synced mark has a problem, a leader that is not playing,
	 * a leader recording that is not FRESH, or a recording that never reached the leader mark. FollowerName = the follower prim's name.
	 *
	 * Doc 94 6.3 rule 3 (the Play batch): KeptLeaderArrivals = the sync_basis the snapshot was queried with ({leaderTakeId: {leaderMark:
	 * seconds}}, FTheatreGenAnimBakeOptions::SyncBasis). A synced mark whose leader_take_id + leader_mark is in it takes THAT number - the
	 * caller's exact double, never the echoed one - with basis "simulated", whether or not the leader has a playing / FRESH recording (its
	 * kept simulation is what plays). Python must have applied it (the row's leader_arrive_source "sync_basis"), else the snapshot's hashes
	 * are not the would-be ones and the mark is refused. Null / empty = exactly the rule above.
	 */
	bool BakeSyncsFromSnapshot(const TArray<TSharedPtr<FJsonValue>>& Marks, const FString& FollowerName, TArray<FMarkSync>& Out, FString& OutRefusal,
		const TMap<FString, TMap<FString, double>>* KeptLeaderArrivals = nullptr);

	/**
	 * What the bake does with Run's verdict: Refused / Broken / NotPlaying -> false + OutRefusal ("mark <m>: <message>", "; "-joined);
	 * Late / Early (amber: the gaits cannot make it) -> the bake goes ahead and each becomes a take warning ("arrive with: mark <m>:
	 * <message>"); Met -> nothing. Run's notes are warnings too.
	 */
	bool BakeVerdict(const FResult& Result, TArray<FString>& OutWarnings, FString& OutRefusal);

	/**
	 * After the sim (doc 94 5.4): the take warning for a synced mark whose MEASURED arrival is more than one frame from its target -
	 * "arrived 0.08 s late at m005 (aimed for 3.20 s)" - or that was never reached ("never reached m005 (aimed for 3.20 s): the take was
	 * cut off"). Empty when it arrived within one frame (1 / Fps; Fps <= 0 = TheatreRouteSync::GDefaultFps).
	 */
	FString DescribeBakedArrival(const FString& MarkName, double TargetSeconds, const TOptional<double>& ArrivedSeconds, double Fps);
}
