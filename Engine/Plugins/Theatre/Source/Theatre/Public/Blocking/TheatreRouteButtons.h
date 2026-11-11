// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteButtons - what the choreoGRAPH timeline bar's Play and Record do with each cast member's Route take (doc 92 sections
// 5 and 10). Pure (no world, no Python), so the table is automation-tested (Theatre.Route.Buttons.*). The controller in
// TheatreEditor (FTheatreBlockingBakeController) and the baker's batch act on these answers.
//
// Dirty (doc 92 D1 + D3, lead: "Treat it as dirty") = NEVER_BAKED, MISSING_ARTIFACT, STALE (edited since recorded) or SOLVER_DRIFT
// (out of date: the bake code or settings changed). Everything StartRouteBake still refuses at run time (an open agent proposal on
// the route file, a not-yet-bakeable beat kind, an island) becomes that take's skip reason in the baker's own words.
// =====================================================================================

#include "CoreMinimal.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "TimelineObjects/TheatreRouteTake.h"

namespace TheatreRouteButtons
{
	enum class EAction : uint8
	{
		/** Play: a clean (FRESH) take plays its recording. */
		PlayRecording,
		/** Play: a dirty take is simulated first (or its kept simulation reused). */
		Simulate,
		/** Record: a dirty take is written (its kept simulation, or simulate then write). */
		Write,
		/** Record: a clean take - nothing to do. */
		Nothing,
		/** Neither: OutReason says why (the recording, if any, still plays). */
		Skip,
	};

	/** What Classify reads of a take - the projection's fields, so the table is testable without a UObject. */
	struct FTakeFacts
	{
		ETheatreRouteTakeState State = ETheatreRouteTakeState::Unknown;
		FString StateString;
		/** UTheatreRouteTake::GetReason (INVALID's rule sentence, a hard state's reason, SOLVER_DRIFT's reason). */
		FString Reason;
		bool bBakeable = false;
		ETheatreRouteBody Body = ETheatreRouteBody::Unknown;
		/** UTheatreRouteTake::GetProblems (the take's own validity problems, "CODE: detail") and GetIslandSize: why a dirty take is not
		 *  bakeable, in Classify's skip sentence. Empty / 0 = not known. */
		TArray<FString> Problems;
		int32 IslandSize = 0;
	};

	THEATRE_API FTakeFacts FactsOf(const UTheatreRouteTake& Take);

	THEATRE_API bool IsDirty(ETheatreRouteTakeState State);

	/** The doc 92 section 5 table. OutReason is set (a plain sentence) exactly when the answer is Skip. A dirty take that is not bakeable
	 *  names its first problem (and how many more); only a take in an island of more than one says "its island" (NotBakeableReason). */
	THEATRE_API EAction Classify(const FTakeFacts& Take, ETheatreRouteBatchMode Mode, FString& OutReason);

	/** Why a DIRTY take is not bakeable, one clause: its first problem ("PAIR_NOT_LAST: paler_1's takedown ... (and 1 more)"); with none,
	 *  "its island has a problem the tray shows" only for an island of more than one take, else "the tray shows why". */
	THEATRE_API FString NotBakeableReason(const FTakeFacts& Take);

	/**
	 * The order a batch runs the cast in; each prim once, empty prims dropped.
	 *  - DEPENDENCY first (doc 94 6.3 rule 1, "leaders first"): a prim never runs before a prim it waits for. LeadersOf maps a cast prim to
	 *    the prims it waits for ("Arrive with" leaders - and any other dependency edge of querylib.get_shot_direction's dependency_edges,
	 *    mapped from islands / takes to cast prims by the caller). A leader outside the cast is ignored (it is not in the batch; doc 94 6.3
	 *    rule 5 is the batch's). A cycle (Python refuses those as DEPENDENCY_CYCLE, so the takes are not bakeable) never drops a prim: the
	 *    loop is broken where it is met.
	 *  - TIES keep today's rule, then the group (doc 94 15.9 R11): the selected tab's prim (when in the cast), then the selected group's
	 *    members (Group, cast order), then the rest of the cast in cast order. A preferred prim that waits for others pulls its leaders in
	 *    just before itself, ahead of unrelated prims.
	 * Why a dependency MAP and not get_shot_direction's bake_order list: bake_order is a TOTAL order (Kahn with alphabetical ties over
	 * island ids), so taken as the order it leaves no ties and the selected-first rule could never apply. The map keeps only what must be
	 * ordered. No LeadersOf / Group = exactly the earlier rule (selected tab first, then the cast order).
	 */
	THEATRE_API TArray<FString> OrderCast(const TArray<FString>& Cast, const FString& SelectedTab,
		const TMap<FString, TArray<FString>>& LeadersOf = TMap<FString, TArray<FString>>(), const TArray<FString>& Group = TArray<FString>());

	/**
	 * Doc 94 6.3 rule 2 (closure): the prims a batch must RE-CHECK after their leaders run - every prim of Ordered that is not Queued,
	 * is Pullable, and waits (LeadersOf, transitively through prims already pulled) for a Queued prim. NOT dirty: the batch decides once
	 * its leaders have run (Play: would-be hash vs its recording; Record: the real hash after the leader's commit). Returned in Ordered's
	 * order (OrderCast's, so after their leaders). Pullable = the caller's FRESH takes (Classify said PlayRecording / Nothing); a skipped
	 * take is never pulled - it is skipped anyway, with its own reason.
	 */
	THEATRE_API TArray<FString> FollowersToRecheck(const TArray<FString>& Ordered, const TSet<FString>& Queued, const TSet<FString>& Pullable,
		const TMap<FString, TArray<FString>>& LeadersOf);

	/**
	 * FollowersToRecheck's Pullable rule, for one cast member's take: Classify said PlayRecording / Nothing (FRESH) and its body is known.
	 * Characters since doc 94 6.3 rule 2; PROP / CAMERA takes since doc 99 H5 (D7): a holder in the batch pulls its held props in after
	 * it, and - the same rule - a camera aimed at a re-recorded character comes with it (a behaviour change for cameras, called out in
	 * D7). A pulled prop / camera is decided by KinematicRecheck once its leaders ran. A characters-only cast pulls exactly as before.
	 */
	THEATRE_API bool IsPullableForRecheck(EAction Action, ETheatreRouteBody Body);

	/** Doc 99 H5: what a PULLED prop / camera take does once its leaders ran. */
	enum class EKinematicRecheck : uint8
	{
		/** A leader of THIS batch produced new motion: Play previews the take against it, Record records it (it reads STALE now). */
		Run,
		/** No leader did: what plays for every leader is what the take was recorded against - its recording stands, nothing written. */
		UpToDate,
	};

	/**
	 * Doc 99 H5 (doc 99 section 7): a pulled prop / camera take runs only when a leader of this batch ended Simulated / Reused (Play) or
	 * Written (Record) - so a FRESH prop is never re-recorded unasked (the reason prop / camera takes were not pulled before). A leader
	 * that was skipped, failed, cancelled, NotActivated or UpToDate leaves its recording playing, and the prop's recording follows exactly
	 * that (no "waits for" skip is needed for kinematic takes: they stay together). LeaderPrims = the take's GetDependsOnPrims;
	 * PrimOfTake maps a batch item's take path to its prim (items missing from it are not leaders).
	 */
	THEATRE_API EKinematicRecheck KinematicRecheck(const TArray<FString>& LeaderPrims, const TArray<FTheatreRouteBatchItem>& Items,
		const TMap<FString, FString>& PrimOfTake, ETheatreRouteBatchMode Mode);

	/** One take a follower's "Arrive with" marks name (get_route_take marks[i].sync.leader_take_path / leader_character). */
	struct FLeaderRef
	{
		FString TakePath;
		/** What the tray shows (the leader prim's name); the take path when empty. */
		FString Name;
	};

	/**
	 * Doc 94 6.3 rule 5: why a follower must NOT run in this batch - empty when it may. A leader that is an item of this batch and did not
	 * end Simulated / Reused (Play) or Written (Record) - or that ended UpToDate (its recording still matches: that is what plays) -
	 * blocks it: "waits for Manny1, which was not simulated" (Play; skipped, failed, cancelled, or not run yet), "... which was not
	 * recorded" (Record), "... which was recorded but not activated" (Record, NotActivated). A leader that is NOT in the batch never
	 * blocks here: what plays for it is its recording, and the bake refuses a missing / out-of-date one in its own words.
	 */
	THEATRE_API FString BlockedByLeader(const TArray<FLeaderRef>& Leaders, const TArray<FTheatreRouteBatchItem>& Items, ETheatreRouteBatchMode Mode);

	/** Doc 95 C4b reuse fix: what a take-projection refresh does with one KEPT Play simulation. */
	enum class EKeptOnProjection : uint8
	{
		Keep,
		Drop,
		/** Simulated against kept leaders (a sync / pair basis) and the projection shows neither known hash: ask theatre_py for the take's
		 *  would-be hash against the SAME basis - unchanged = not edited (keep), changed = edited (drop). */
		AskWouldBe,
	};

	/**
	 * Doc 95 C4b reuse fix (the Play -> Record batch): a kept follower simulated against kept leaders is "not edited" while the projection
	 * shows its would-be hash (KeptInputHash) or the hash it showed at the snapshot (KeptProjectedHash). But a Record batch passes the
	 * projection through a THIRD value between a leader's record write and its activation: the leader's new record is written and not yet
	 * playing, so the follower's token reads "nothing playing" (null). Dropping on that intermediate hash threw the kept attacker away and
	 * re-simulated it. With a basis the follower's would-be hash against the same basis is the exact "was it edited" test, so a hash outside
	 * the two known ones is decided by it (AskWouldBe); without a basis the old rule stands (Drop). WouldBeNow (when asked): the answer.
	 */
	THEATRE_API EKeptOnProjection KeptOnProjection(const FString& ProjectionHash, const FString& KeptInputHash, const FString& KeptProjectedHash,
		bool bHasBasis, const TOptional<FString>& WouldBeNow = TOptional<FString>());
}
