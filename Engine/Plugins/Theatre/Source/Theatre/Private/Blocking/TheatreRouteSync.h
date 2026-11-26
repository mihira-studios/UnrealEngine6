// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteSync - "Arrive with": re-timing a FOLLOWER's legs so one of its marks is reached when the leader reaches the leader's
// mark (+ an offset). Doc 94 section 5.2 (slice S3), with the lead's 2026-10-23 answers (doc 94 section 9, "Resolved 2026-10-23").
//
// PURE: no world, no UObject, no CVar, no Python. It feeds TheatreGenAnimSolver::Solve (a black box, unchanged) different numbers from
// OUTSIDE and reads its answers; nothing in the solver, and nothing GenAnim, changes. Not wired anywhere yet (S4 wires the preview,
// S6 the bake).
//
// The lead's rules (doc 94 section 1 and 9):
//   - only the FOLLOWER adapts; the leader's arrival is a given number (the caller's: recorded or planned, doc 94 section 5.4);
//   - never fake timing: a pace no gait can walk is never asked for (no off-band gait, no "hit the time, warn", no 1.4x rule);
//   - EARLY (the follower would arrive before the target): (a) an ELASTIC beat the director authored on the window's anchor mark absorbs
//     it; else (b) the flexible legs walk slower, never below a natural walk (an explicit gait never below its own band); else AMBER
//     naming the shortfall. NO automatic wait is ever added at a stop (the lead dropped it: lengthening a hold is the solver directing);
//   - LATE: the flexible legs speed up within their gaits - an explicit gait stays inside its own band (walk below run's edge, run below
//     sprint's edge, sprint at most its natural cruise), an auto leg at most a natural sprint; else AMBER "0.40 s late at m005 even at a
//     sprint";
//   - a leg with an AUTHORED travel time is the director's word and never flexes;
//   - the sped-up gait carries on after a synced PASS mark through the ONE carry rule (route-baker/11, TheatreGenAnimSolver::
//     AutoGaitCarriesThroughPass) - nothing here re-implements it: a flexed leg is fed an explicit gait, the blank auto leg after a PASS
//     carries it inside the solver.
//
// THE WINDOW of a synced mark M: the legs from its ANCHOR (the latest of START, the previous STOP, the previous synced mark) up to M.
// Its FLEXIBLE legs are the ones whose authored travel is blank.
//
// THE KNOBS, in this order (doc 94 section 5.2 as amended by the lead):
//   1. within one frame (1 / fps) of the target: nothing changes - the take solves exactly as today;
//   2. early + an elastic beat on the anchor: the anchor's hold grows by the slack (ElasticSlackSeconds) - no leg changes;
//   3. otherwise ONE pace factor k over the flexible legs' WALK time (clip time is fixed): each leg wants clip + k x walk, projected onto
//      the travel times its allowed gaits can actually walk (per gait: the travel at the gait's speed ceiling .. at its floor, measured
//      on the solver itself with everything else held). Shared k keeps the director's relative pacing; a leg that hits its limit stops
//      there and the others carry the rest. The chosen time is fed as an authored travel time with an explicit gait (the lowest gait
//      that walks it - the solver's own staging order for an authored auto leg);
//   4. whatever is left beyond every limit is the AMBER shortfall, in plain words.
//
// What the solver already models, and so is respected here by construction (every candidate is solved, never estimated):
//   - running-clip entry speed: a leg with a clip take-off never walks slower than the clip's entry speed (a speed floor here as well -
//     the clip needs it); a faster pace that would suit a different clip is the PLANNER's re-selection (S4's verify pass, doc 94 K1);
//   - jump run-ups / run-offs: fixed pieces inside the leg's time, timed by the solver; the run-up's top is not a floor;
//   - STOP holds: never touched (only an elastic anchor's, by the slack, and only when early);
//   - a moving START (FSolveParams::Leg1StartSpeedCmS > 0) can hold no beat, so it never absorbs slack.
//
// Units: seconds from the shot's first frame (the solver's t = 0), cm, cm/s. UE convention throughout (nothing here is spatial).
//
// Pieces (clips, run-ups) and the path are held FIXED here: this is doc 94 section 5.2 step 5's "search cheaply". The caller (S4)
// verifies with ONE TheatreRouteTraversal::SolveRouteTake fed Marks' travel / gait; if a clip was re-selected and the arrival moved by
// more than a frame, it calls RetimeForSyncs ONCE more with the SAME authored marks and the verify solve's path / pieces (the correction
// pass), then reports what is left. Never a loop.
// =====================================================================================

#include "CoreMinimal.h"

#include "Blocking/TheatreGenAnimSolver.h"

namespace TheatreRouteSync
{
	// ---- constants (each: where it came from) -------------------------------------------------------------------------------------

	/** The tolerance "met" uses is one frame at this rate unless the caller passes the shot's fps (doc 94 section 9: "tolerance one frame"). */
	inline constexpr double GDefaultFps = 24.0;

	/** TWO-WAY DEFAULT. A gait's speed ceiling below the NEXT gait's band edge (FGaitTable::ClassifySpeed: at or above the edge IS the next
	 *  gait): walk stays under RunFromCmS - this, run under SprintFromCmS - this. The solver's own 1 cm/s numerical tolerance
	 *  (FSolveParams::RadiusConvergeToleranceCmS): the corner fixed point may move a solved cruise that much. */
	inline constexpr double GBandEdgeMarginCmS = 1.0;

	/** TWO-WAY DEFAULT. A solved cruise within this of a limit counts as on it when a candidate is CHECKED (the same 1 cm/s - search
	 *  noise, never a pace a director could see). The search itself aims at the exact limit. */
	inline constexpr double GLimitToleranceCmS = 1.0;

	/** Distribute -> solve -> check rounds per synced mark. Each round that misses re-measures every flexible leg's limits around the new
	 *  candidate (a leg's limits move with its neighbours: carry-in from the leg before, corner rounding); it ends when the target is met or
	 *  the limits stop moving. Carry-in runs forward, so a window of N legs settles in about N rounds; 4 covers the usual 1-3 leg window.
	 *  Bounded: never a loop. When the budget runs out unsettled the card never claims "even at a sprint". */
	inline constexpr int32 GMaxRefineRounds = 4;

	/** Doc 129 s2.3 ("Loosen a group"): the seconds of walking a follower's pace is allowed to drift it by before the cap bites - the
	 *  cap C = max(largest departure delay, 0) + this x |pacePercent| / 100 (Neutral: 5 % pace alone = 0.5 s). ONE constant, tuned on
	 *  the lead's first look (doc 129 question 4). */
	inline constexpr double GLoosePaceHorizonSeconds = 10.0;

	// ---- input -------------------------------------------------------------------------------------------------------------------

	/**
	 * The follower's solve inputs: EXACTLY what its plain solve was fed, with the AUTHORED travel / gait per mark (blank stays blank - that
	 * is how a flexible leg is recognised). S4 fills this from TheatreRouteTraversal::SolveRouteTake's result: the solver marks (locations,
	 * authored travel, authored gait) with each mark's HoldSeconds / TurnDeltaDeg as the final timing plan fed them (TwoPass.Plan's
	 * SolverHoldSeconds / NetTurnDeg), Solve.PathedPoints / MarkWaypointIndex / Params (incl. the traversal pieces and
	 * bAutoGaitCarriesThroughPass), and the walkable radii the world solve used (FWorldSolveOutput::MaxWalkableRadiusCm since S4; empty =
	 * no navmesh limit, which can round a corner differently than the real solve). S4 fills it in TheatreRouteSolvePreview.cpp
	 * (FollowerFromRoute) and drives the verify / correction through TheatreRouteSyncPreview::Run.
	 */
	struct FFollowerSolve
	{
		TArray<TheatreGenAnimSolver::FMarkInput> Marks;
		TArray<FVector> PathedPoints;
		TArray<int32> MarkWaypointIndex;
		TArray<float> MaxWalkableRadiusCm;
		TheatreGenAnimSolver::FSolveParams Params;

		/** Parallel to Marks (empty = none): the mark holds at least one ELASTIC beat the director authored (TheatreRouteTiming
		 *  FBeatInput::bElastic) - the only place an early follower may wait. */
		TArray<bool> MarkHasElasticBeat;

		/** Parallel to Marks (optional): the mark spec names ("m005") for the card sentences; empty = "mark <index>". */
		TArray<FString> MarkNames;

		// ---- doc 129 "Loosen a group" (all empty / unset / 0 on a follower with no Loose value: no reference solve, no allowance, the
		// re-time bit for bit what it was).

		/** Parallel to Marks (empty = none): the part of each HoldSeconds that is the follower's Loose departure delay. */
		TArray<double> LooseDelaySeconds;
		/** The STOCK gait table, set only when the follower is paced (Params.Gaits is then the paced copy, PacedGaitTable). */
		TOptional<TheatreGenAnimSolver::FGaitTable> StockGaits;
		/** The allowance cap C (LooseCapSeconds of the follower's own stored values). Read only when the follower is loosened. */
		double LooseCapSeconds = 0.0;

		/** The follower carries an applied Loose value: RetimeForSyncs runs the reference solve and the allowance. */
		bool IsLoosened() const { return LooseDelaySeconds.Num() > 0 || StockGaits.IsSet(); }
	};

	/** One "Arrive with" on one of the follower's marks. */
	struct FSyncRequest
	{
		/** The follower's synced mark (1 .. last; START cannot be synced - SYNC_ON_START). */
		int32 MarkIndex = INDEX_NONE;
		/** The target: the leader's arrival at the leader's mark + the offset, seconds from the shot's first frame (the caller's number -
		 *  recorded or planned, doc 94 section 5.4). */
		double TargetArrivalSeconds = 0.0;
		/** Card text only ("keeps up with Manny1 ..."); may be empty. */
		FString LeaderName;
	};

	struct FSyncOptions
	{
		/** The shot's frame rate: "met" = within one frame (1 / Fps). <= 0 = GDefaultFps. */
		double Fps = GDefaultFps;
		/** Card text only: "Manny2 is 0.40 s late at m005 ..." when set, "0.40 s late at m005 ..." (the follower's own card) when empty. */
		FString FollowerName;
	};

	// ---- output ------------------------------------------------------------------------------------------------------------------

	enum class ESyncStatus : uint8
	{
		/** Arrives within one frame of the target (unchanged, by an elastic wait, or by re-timed legs). */
		Met,
		/** AMBER: still late beyond one frame after every allowed speed-up (or nothing may flex). */
		Late,
		/** AMBER: still early beyond one frame after the elastic beat / every allowed slow-down (or nothing may flex). */
		Early,
		/** The request itself is unusable (mark out of range, START, a second sync on the same mark). Nothing changed for it. */
		Refused,
	};

	/** "met" | "late" | "early" | "refused" (the preview JSON's sync.status, S4). */
	const TCHAR* LexToString(ESyncStatus Status);

	/** What the re-time did to one flexible leg (the leg INTO MarkIndex). */
	struct FLegKnob
	{
		int32 MarkIndex = INDEX_NONE;
		/** The director's gait for the leg: 0 walk / 1 run / 2 sprint, INDEX_NONE = auto (which may use any of the three). */
		int32 AuthoredGaitIndex = INDEX_NONE;
		/** As the plain solve had it. */
		double PlainTravelSeconds = 0.0;
		int32 PlainGaitIndex = 0;
		double PlainCruiseCmS = 0.0;
		/** True when the leg is fed a new travel time / gait (false: left blank, exactly as authored). */
		bool bChanged = false;
		/** The in-memory authored travel and gait name ("walk" / "run" / "sprint") the leg is fed when bChanged. */
		double TravelSeconds = -1.0;
		FString GaitName;
		/** As the final solve has it. */
		int32 GaitIndex = 0;
		double CruiseCmS = 0.0;
		/** The leg stopped at its limit in the direction it was pushed (late: its fastest; early: its slowest). */
		bool bAtLimit = false;
	};

	struct FSyncOutcome
	{
		int32 MarkIndex = INDEX_NONE;
		FString MarkName;
		/** From the request (card text). */
		FString LeaderName;
		ESyncStatus Status = ESyncStatus::Refused;
		/** Refused only: why, in one sentence. */
		FString RefusedReason;

		/** Doc 129 (a LOOSENED follower only; false / 0 otherwise): the natural lateness N = loose plain arrival - reference arrival, the
		 *  carried + clamped allowance A (TargetSeconds = the request's target + A), whether the clamp bit, and the cap C. */
		bool bLoose = false;
		double LooseNaturalSeconds = 0.0;
		double LooseAllowanceSeconds = 0.0;
		bool bLooseCapped = false;
		double LooseCapSeconds = 0.0;
		/** Doc 129 leader-departure rule (2026-11-23, lead: "go with leader departure"): the change to this synced STOP's Loose departure
		 *  delay d. The follower leaves d after where the LEADER leaves (its own beats assumed the leader's), so after arriving A late it
		 *  still needs clamp(d - A, 0, d): Adjust = that - d (<= 0; never > 0 - an early follower never waits extra, lead: "let them be
		 *  amber"). 0 on a mark with no delay. */
		double LooseDepartAdjustSeconds = 0.0;
		/** The window's anchor (START, the previous STOP, or the previous synced mark). INDEX_NONE when refused. */
		int32 AnchorMarkIndex = INDEX_NONE;
		FString AnchorMarkName;

		/** What the knobs aimed at: the request's target + LooseAllowanceSeconds (exactly the request's target on an unloosened follower). */
		double TargetSeconds = 0.0;
		/** The arrival before this sync's knobs (after earlier syncs'), and after them. */
		double PlainArrivalSeconds = 0.0;
		double ArrivalSeconds = 0.0;
		/** > 0 only for the AMBER shortfall (Late / Early): arrival - target, target - arrival. */
		double LateSeconds = 0.0;
		double EarlySeconds = 0.0;

		/** Early, absorbed by the anchor's elastic beat(s): the seconds added to the anchor's hold. */
		double ElasticSlackSeconds = 0.0;
		/** Every flexible leg of the window (empty when none flexed or none exist). */
		TArray<FLegKnob> Legs;
		/** The window has no leg with blank travel ("every leg into m005 has a set travel time"). */
		bool bNoFlexibleLeg = false;
		/** Every flexible leg ended at its limit in the needed direction (the shortfall is the gaits', not the search's). */
		bool bAllLegsAtLimit = false;

		/** The card's plain sentence (see DescribeOutcome). */
		FString Message;
		/** Solver calls this sync cost (diagnostic). */
		int32 SolveCalls = 0;
	};

	struct FRetimeResult
	{
		/** False only when the follower's own plain solve fails (Error says why); every per-sync problem is an outcome. */
		bool bOk = false;
		FString Error;

		/** One per request, in MARK order (the order they were solved in - each synced mark is the next window's anchor). */
		TArray<FSyncOutcome> Syncs;

		/** The follower's marks with every knob applied: what S4 feeds SolveRouteTake (travel / gait per leg, in memory, never written).
		 *  HoldSeconds here INCLUDES ElasticSlackSeconds - S4 must instead hand the slack to the timing plan's elastic beats (ADR 69: split
		 *  in proportion to their authored durations), because SolveRouteTake re-derives holds from the timing plan on every pass. */
		TArray<TheatreGenAnimSolver::FMarkInput> Marks;
		/** Per mark: the elastic slack added to its hold (0 almost everywhere). */
		TArray<double> ElasticSlackSeconds;
		/** Per mark: the leader-departure change to its Loose departure delay (FSyncOutcome::LooseDepartAdjustSeconds; <= 0, 0 almost
		 *  everywhere). Marks[i].HoldSeconds already includes it; S4 hands it to the timing plan (DepartureHoldSeconds, LooseDepartureSeconds). */
		TArray<double> LooseDelayAdjustSeconds;

		/** The final pure solve with Marks (the fixed-piece prediction; S4's planner verify may still move a clip - doc 94 K1). */
		TheatreGenAnimSolver::FSolveResult Solved;
		int32 SolveCalls = 0;
		/** Plain sentences (doc 129: the reference solve of a loosened follower failed, so no allowance was given). Empty almost always. */
		TArray<FString> Notes;
	};

	/**
	 * THE function. Solves the follower as given, then each sync in mark order (refused requests are reported and skipped), returning the
	 * knobs and one outcome per request. Deterministic: the same inputs give the same knobs (preview and bake call it with the same
	 * inputs, doc 94 section 5.2 "recomputed by preview and bake from the same inputs by the same function").
	 */
	FRetimeResult RetimeForSyncs(const FFollowerSolve& Follower, const TArray<FSyncRequest>& Syncs, const FSyncOptions& Options);

	// ---- pieces exposed for the tests and the card ----------------------------------------------------------------------------------

	/** The window's anchor for synced mark InMarkIndex: the latest of START (0), a STOP before it (TheatreGenAnimSolver::ClassifyMarkKind on
	 *  the marks' hold / turn) and an earlier synced mark (InEarlierSyncedMarks). INDEX_NONE for an index outside 1 .. last. */
	int32 FindWindowAnchor(const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, int32 InMarkIndex, const TArray<int32>& InEarlierSyncedMarks);

	/** The speed band a flexible leg may be driven at in gait InGaitIndex (0 walk / 1 run / 2 sprint), before any clip entry floor:
	 *  walk [walk natural, RunFrom - margin], run [RunFrom, SprintFrom - margin], sprint [SprintFrom, sprint natural]. Floor > ceiling =
	 *  the gait cannot be used (a table whose natural cruise lies outside its own band). */
	void GaitSpeedLimits(const TheatreGenAnimSolver::FGaitTable& Gaits, int32 InGaitIndex, double& OutFloorCmS, double& OutCeilingCmS);

	/** The card sentence for one outcome (doc 94 section 4.4):
	 *    met            "keeps up with Manny1: arrives 3.20 s" (+ ", waits 1.20 s at m003" when an elastic beat absorbed it);
	 *                   no leader name: "on time at m005: arrives 3.20 s"
	 *    late           "0.40 s late at m005 even at a sprint" - the fastest gait the legs were ALLOWED (auto: sprint, so the director is never
	 *                   told "even at a run" when a sprint was tried and was no faster - from rest over a short leg run's stronger start
	 *                   can beat it); "... even at a run" when every leg is an explicit run (or slower);
	 *                   not every leg at its limit: "0.10 s late at m005 - the nearest pace its gaits allow"
	 *    early          "0.60 s early at m005 even at a walk - nowhere to wait" (the slowest gait allowed: auto = walk)
	 *    no flexible    "can't adjust: every leg into m005 has a set travel time (0.40 s late)"
	 *    refused        the reason.
	 *  With FollowerName set the shortfall lines begin "Manny2 is ...". Seconds always with two decimals: a shortfall over one frame never
	 *  prints as 0.0. */
	FString DescribeOutcome(const FSyncOutcome& Outcome, const FString& FollowerName);

	// ---- doc 129 "Loosen a group" (pure) ---------------------------------------------------------------------------------------------

	/**
	 * The take's PACED gait table (doc 129 s2.2): each NominalCruiseCmS x (1 + PacePercent / 100), then clamped inside its own band so the
	 * gait index never changes: walk <= RunFromCmS - GBandEdgeMarginCmS (no floor: a pace below stock walk is allowed, lead ruling);
	 * run in [RunFromCmS, SprintFromCmS - margin]; sprint in [SprintFromCmS, the stock sprint] (never faster than stock). Band edges, accels
	 * and decels are NOT scaled. A row whose own band is empty (floor above ceiling) keeps its stock value. Callers apply it only when the take
	 * HAS a pace - never x 1.0 (the stock table stays untouched, bit for bit).
	 */
	TheatreGenAnimSolver::FGaitTable PacedGaitTable(const TheatreGenAnimSolver::FGaitTable& Stock, double PacePercent);

	/** The allowance cap C = max(InMaxDelaySeconds, 0) + GLoosePaceHorizonSeconds x |InPacePercent| / 100 (doc 129 s2.3, item 4). */
	double LooseCapSeconds(double InMaxDelaySeconds, double InPacePercent);
}
