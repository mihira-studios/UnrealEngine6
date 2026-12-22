// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteButtons.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Blocking/TheatreRouteKinematic.h"
#include "Blocking/TheatreRoutePreviewLayer.h"
#include "Blocking/TheatreRouteSyncPreview.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE decisions behind the choreoGRAPH bar's Play / Record (doc 92 P3 / P4): which takes each button acts on and
 *  how (the section 5 table, every row, both buttons), the order a batch runs the cast in, and that the take a prim's row / Play /
 *  Record target does not move while a Play preview makes Python read the recorded take inactive. No world, no Python.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Buttons, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Buttons; Quit"
 */

namespace
{
	TheatreRouteButtons::FTakeFacts RouteButtonsFacts(ETheatreRouteTakeState State, const TCHAR* StateString, bool bBakeable,
		const TCHAR* Reason = TEXT(""), ETheatreRouteBody Body = ETheatreRouteBody::Character)
	{
		TheatreRouteButtons::FTakeFacts Facts;
		Facts.State = State;
		Facts.StateString = StateString;
		Facts.bBakeable = bBakeable;
		Facts.Reason = Reason;
		Facts.Body = Body;
		return Facts;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsClassifyTest, "Theatre.Route.Buttons.Classify",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsClassifyTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRouteButtons;
	using S = ETheatreRouteTakeState;
	const ETheatreRouteBatchMode Play = ETheatreRouteBatchMode::Play;
	const ETheatreRouteBatchMode Record = ETheatreRouteBatchMode::Record;
	FString Why;

	// FRESH: Play plays its recording, Record has nothing to do.
	TestTrue(TEXT("FRESH / Play -> plays its recording"), Classify(RouteButtonsFacts(S::Fresh, TEXT("FRESH"), true), Play, Why) == EAction::PlayRecording);
	TestTrue(TEXT("FRESH / Record -> nothing"), Classify(RouteButtonsFacts(S::Fresh, TEXT("FRESH"), true), Record, Why) == EAction::Nothing);
	TestTrue(TEXT("FRESH -> no reason"), Why.IsEmpty());

	// Dirty (D1 + D3): simulate on Play, write on Record - SOLVER_DRIFT included (lead: "Treat it as dirty").
	const TArray<TPair<S, const TCHAR*>> Dirty = { { S::NeverBaked, TEXT("NEVER_BAKED") }, { S::MissingArtifact, TEXT("MISSING_ARTIFACT") },
		{ S::Stale, TEXT("STALE") }, { S::SolverDrift, TEXT("SOLVER_DRIFT") } };
	for (const TPair<S, const TCHAR*>& D : Dirty)
	{
		TestTrue(FString::Printf(TEXT("%s is dirty"), D.Value), IsDirty(D.Key));
		TestTrue(FString::Printf(TEXT("%s / Play -> simulate"), D.Value), Classify(RouteButtonsFacts(D.Key, D.Value, true), Play, Why) == EAction::Simulate);
		TestTrue(FString::Printf(TEXT("%s / Record -> write"), D.Value), Classify(RouteButtonsFacts(D.Key, D.Value, true), Record, Why) == EAction::Write);
		// Dirty but not bakeable (an island problem): skipped on both, with a sentence.
		TestTrue(FString::Printf(TEXT("%s not bakeable / Play -> skip"), D.Value), Classify(RouteButtonsFacts(D.Key, D.Value, false), Play, Why) == EAction::Skip);
		TestFalse(FString::Printf(TEXT("%s not bakeable -> a reason"), D.Value), Why.IsEmpty());
		TestTrue(FString::Printf(TEXT("%s not bakeable / Record -> skip"), D.Value), Classify(RouteButtonsFacts(D.Key, D.Value, false), Record, Why) == EAction::Skip);
		// Doc 95 (2026-10-26, sh005): a lone take never says "island"; its own first problem is named (with how many more).
		TestFalse(FString::Printf(TEXT("%s not bakeable, alone -> no island"), D.Value), Why.Contains(TEXT("island")));
		TheatreRouteButtons::FTakeFacts WithProblems = RouteButtonsFacts(D.Key, D.Value, false);
		WithProblems.Problems = { TEXT("PAIR_NOT_LAST: paler_1's takedown (m002/b004) must be the last beat"), TEXT("PAIR_TWICE: two attackers") };
		Classify(WithProblems, Play, Why);
		TestTrue(FString::Printf(TEXT("%s not bakeable -> names its first problem"), D.Value),
			Why.Contains(TEXT("PAIR_NOT_LAST: paler_1's takedown")) && Why.Contains(TEXT("(and 1 more)")) && !Why.Contains(TEXT("island")));
		TheatreRouteButtons::FTakeFacts InIsland = RouteButtonsFacts(D.Key, D.Value, false);
		InIsland.IslandSize = 2;
		Classify(InIsland, Play, Why);
		TestTrue(FString::Printf(TEXT("%s not bakeable, in an island of 2 -> says island"), D.Value), Why.Contains(TEXT("island")));
		// Doc 93 K8: a dirty prop / camera take is played / recorded like a character's (the batch evaluates it kinematically).
		for (const ETheatreRouteBody Body : { ETheatreRouteBody::Prop, ETheatreRouteBody::Camera })
		{
			TestTrue(FString::Printf(TEXT("%s prop/camera / Play -> simulate"), D.Value),
				Classify(RouteButtonsFacts(D.Key, D.Value, true, TEXT(""), Body), Play, Why) == EAction::Simulate);
			TestTrue(FString::Printf(TEXT("%s prop/camera / Record -> write"), D.Value),
				Classify(RouteButtonsFacts(D.Key, D.Value, true, TEXT(""), Body), Record, Why) == EAction::Write);
		}
		TestTrue(FString::Printf(TEXT("%s unknown body / Record -> skip"), D.Value),
			Classify(RouteButtonsFacts(D.Key, D.Value, true, TEXT(""), ETheatreRouteBody::Unknown), Record, Why) == EAction::Skip);
		TestTrue(TEXT("... saying the body is unreadable"), Why.Contains(TEXT("body")));
	}
	TestFalse(TEXT("FRESH is not dirty"), IsDirty(S::Fresh));
	TestFalse(TEXT("INVALID is not dirty"), IsDirty(S::Invalid));

	// INVALID (readable rule): skipped on both, the rule's own sentence.
	const TCHAR* Rule = TEXT("mark m002 beat b001 (sitOn) has no standUp after it");
	TestTrue(TEXT("INVALID / Play -> skip"), Classify(RouteButtonsFacts(S::Invalid, TEXT("INVALID"), false, Rule), Play, Why) == EAction::Skip);
	TestEqual(TEXT("INVALID -> the rule's sentence"), Why, FString(Rule));
	TestTrue(TEXT("INVALID / Record -> skip"), Classify(RouteButtonsFacts(S::Invalid, TEXT("INVALID"), false, Rule), Record, Why) == EAction::Skip);

	// UNVERIFIED, every hard state, Unknown: skipped, with the reason or the state.
	const TArray<TPair<S, const TCHAR*>> Others = { { S::Unverified, TEXT("UNVERIFIED") }, { S::Orphaned, TEXT("ORPHANED") }, { S::Shadowed, TEXT("SHADOWED") },
		{ S::Unreferenced, TEXT("UNREFERENCED") }, { S::BodyChanged, TEXT("BODY_CHANGED") }, { S::DuplicateSlot, TEXT("DUPLICATE_SLOT") }, { S::Unknown, TEXT("WHAT") } };
	for (const TPair<S, const TCHAR*>& O : Others)
	{
		TestTrue(FString::Printf(TEXT("%s / Play -> skip"), O.Value), Classify(RouteButtonsFacts(O.Key, O.Value, false), Play, Why) == EAction::Skip);
		TestTrue(FString::Printf(TEXT("%s -> names its state"), O.Value), Why.Contains(O.Value));
		TestTrue(FString::Printf(TEXT("%s / Record -> skip"), O.Value), Classify(RouteButtonsFacts(O.Key, O.Value, false, TEXT("the route file is gone")), Record, Why) == EAction::Skip);
		TestEqual(FString::Printf(TEXT("%s -> its reason when it has one"), O.Value), Why, FString(TEXT("the route file is gone")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsOrderTest, "Theatre.Route.Buttons.Order",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsOrderTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRouteButtons;
	const TArray<FString> Cast = { TEXT("/world/s/chr/a"), TEXT("/world/s/chr/b"), TEXT("/world/s/chr/c") };
	TestTrue(TEXT("selected first, then cast order"), OrderCast(Cast, TEXT("/world/s/chr/b"))
		== TArray<FString>({ TEXT("/world/s/chr/b"), TEXT("/world/s/chr/a"), TEXT("/world/s/chr/c") }));
	TestTrue(TEXT("Scene tab -> cast order"), OrderCast(Cast, FString()) == Cast);
	TestTrue(TEXT("a selected prim not in the cast is ignored"), OrderCast(Cast, TEXT("/world/s/prp/box")) == Cast);
	TestTrue(TEXT("each prim once"), OrderCast({ TEXT("/x"), TEXT("/y"), TEXT("/x") }, TEXT("/y")) == TArray<FString>({ TEXT("/y"), TEXT("/x") }));
	TestEqual(TEXT("empty cast -> nothing"), OrderCast(TArray<FString>(), TEXT("/x")).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsOrderLeadersFirstTest, "Theatre.Route.Buttons.OrderLeadersFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsOrderLeadersFirstTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 6.3 rule 1: leaders first; ties keep the selected-first / cast-order rule; then the selected group (15.9 R11).
	using namespace TheatreRouteButtons;
	const FString A = TEXT("/world/s/chr/a");
	const FString B = TEXT("/world/s/chr/b");
	const FString C = TEXT("/world/s/chr/c");
	const FString D = TEXT("/world/s/chr/d");
	const TArray<FString> Cast = { A, B, C, D };
	using FOrder = TArray<FString>;

	TMap<FString, TArray<FString>> Leaders;
	Leaders.Add(C, TArray<FString>({ A })); // c arrives with a
	TestTrue(TEXT("no selection: the leader already comes first"), OrderCast(Cast, FString(), Leaders) == FOrder({ A, B, C, D }));
	TestTrue(TEXT("selected follower: its leader is pulled in just before it, ahead of unrelated b"),
		OrderCast(Cast, C, Leaders) == FOrder({ A, C, B, D }));
	{
		// The leader late in the cast: still before its follower; the unrelated keep the cast order.
		const TArray<FString> Late = { B, C, D, A };
		TestTrue(TEXT("leader last in the cast still runs before its follower"), OrderCast(Late, FString(), Leaders) == FOrder({ B, A, C, D }));
		TestTrue(TEXT("... and selected: leader, follower, then the rest"), OrderCast(Late, C, Leaders) == FOrder({ A, C, B, D }));
	}
	{
		// A chain d -> c -> a: a, c, d in that order whoever is selected.
		TMap<FString, TArray<FString>> Chain = Leaders;
		Chain.Add(D, TArray<FString>({ C }));
		TestTrue(TEXT("chain, d selected"), OrderCast(Cast, D, Chain) == FOrder({ A, C, D, B }));
		TestTrue(TEXT("chain, b selected"), OrderCast(Cast, B, Chain) == FOrder({ B, A, C, D }));
	}
	{
		// The group goes ahead of the rest (after the selected tab); dependencies still hold inside it.
		TestTrue(TEXT("group first (cast order), then the rest"), OrderCast(Cast, FString(), TMap<FString, TArray<FString>>(), { D, B })
			== FOrder({ B, D, A, C }));
		TestTrue(TEXT("selected tab before the group"), OrderCast(Cast, C, TMap<FString, TArray<FString>>(), { D, B }) == FOrder({ C, B, D, A }));
		TestTrue(TEXT("a group member's leader outside the group is pulled ahead of it"), OrderCast(Cast, FString(), Leaders, { C, D })
			== FOrder({ A, C, D, B }));
		TestTrue(TEXT("a group member not in the cast is ignored"), OrderCast(Cast, FString(), TMap<FString, TArray<FString>>(), { TEXT("/x") }) == Cast);
	}
	{
		// A leader outside the cast is not in the batch: ignored, never added.
		TMap<FString, TArray<FString>> Outside;
		Outside.Add(B, TArray<FString>({ TEXT("/world/s/chr/zed") }));
		TestTrue(TEXT("leader outside the cast ignored"), OrderCast(Cast, B, Outside) == FOrder({ B, A, C, D }));
	}
	{
		// A cycle (Python refuses it, but the order must still hold every prim once).
		TMap<FString, TArray<FString>> Cycle;
		Cycle.Add(A, TArray<FString>({ B }));
		Cycle.Add(B, TArray<FString>({ A }));
		const FOrder Out = OrderCast(Cast, FString(), Cycle);
		TestEqual(TEXT("cycle: every prim once"), Out.Num(), 4);
		TestTrue(TEXT("... c and d after the pair"), Out.Num() == 4 && Out[2] == C && Out[3] == D);
	}
	// No dependencies, no group: exactly the earlier rule.
	TestTrue(TEXT("defaults = selected first, then cast order"), OrderCast(Cast, B, TMap<FString, TArray<FString>>(), TArray<FString>()) == OrderCast(Cast, B));
	TestTrue(TEXT("... = b, a, c, d"), OrderCast(Cast, B) == FOrder({ B, A, C, D }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsChoiceStableTest, "Theatre.Route.Buttons.ChoiceStableAcrossPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsChoiceStableTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRouteChoice;
	auto Takes = [](bool bAActive, bool bBActive)
	{
		TArray<FCandidate> Out;
		Out.Add({ TEXT("/world/s/takes/manny1/rt_a"), bAActive, false });
		Out.Add({ TEXT("/world/s/takes/manny1/rt_b"), bBActive, false });
		return Out;
	};
	const FString Prim = TEXT("/world/s/chr/manny1");
	TMap<FString, FString> Pins;

	// The rule itself, unpinned.
	TestEqual(TEXT("the active readable take"), Pick(Takes(false, true), nullptr), FString(TEXT("/world/s/takes/manny1/rt_b")));
	TestEqual(TEXT("no active one -> the first readable"), Pick(Takes(false, false), nullptr), FString(TEXT("/world/s/takes/manny1/rt_a")));
	{
		TArray<FCandidate> Hard = Takes(true, false);
		Hard[0].bHard = true;
		TestEqual(TEXT("an active HARD take is passed over"), Pick(Hard, nullptr), FString(TEXT("/world/s/takes/manny1/rt_b")));
	}

	// rt_b is recorded and active when the row first resolves: pinned.
	TestEqual(TEXT("first resolution: the active take"), ResolvePinned(Pins, Prim, Takes(false, true)), FString(TEXT("/world/s/takes/manny1/rt_b")));
	// Play previews rt_b: Python now reads it NOT active (the session payload names the scratch file). The choice must not move.
	TestEqual(TEXT("during a preview (nothing active): unchanged"), ResolvePinned(Pins, Prim, Takes(false, false)), FString(TEXT("/world/s/takes/manny1/rt_b")));
	TestEqual(TEXT("... even if another take reads active"), ResolvePinned(Pins, Prim, Takes(true, false)), FString(TEXT("/world/s/takes/manny1/rt_b")));
	// The user picks rt_a in the tray: that is the new pin.
	Pins.Add(Prim, TEXT("/world/s/takes/manny1/rt_a"));
	TestEqual(TEXT("the user's pick wins"), ResolvePinned(Pins, Prim, Takes(false, true)), FString(TEXT("/world/s/takes/manny1/rt_a")));
	// The pinned take is deleted: the rule picks again and pins that.
	{
		TArray<FCandidate> OnlyB;
		OnlyB.Add({ TEXT("/world/s/takes/manny1/rt_b"), false, false });
		TestEqual(TEXT("pinned take gone -> the rule"), ResolvePinned(Pins, Prim, OnlyB), FString(TEXT("/world/s/takes/manny1/rt_b")));
		TestEqual(TEXT("... and it is pinned"), Pins.FindRef(Prim), FString(TEXT("/world/s/takes/manny1/rt_b")));
	}
	// No take: nothing chosen, nothing pinned.
	TMap<FString, FString> Empty;
	TestTrue(TEXT("no take -> empty"), ResolvePinned(Empty, Prim, TArray<FCandidate>()).IsEmpty());
	TestFalse(TEXT("... and no pin"), Empty.Contains(Prim));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsChoiceFollowsActivationTest, "Theatre.Route.Buttons.ChoiceFollowsActivationWithoutPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsChoiceFollowsActivationTest::RunTest(const FString& /*Parameters*/)
{
	// Review fix 3: the bar's rows ask per paint with NO side effect; a Play / Record pin holds only while its preview is shown.
	using namespace TheatreRouteChoice;
	auto Takes = [](bool bAActive, bool bBActive)
	{
		TArray<FCandidate> Out;
		Out.Add({ TEXT("/world/s/takes/manny1/rt_a"), bAActive, false });
		Out.Add({ TEXT("/world/s/takes/manny1/rt_b"), bBActive, false });
		return Out;
	};
	const FString Prim = TEXT("/world/s/chr/manny1");
	const FString A = TEXT("/world/s/takes/manny1/rt_a");
	const FString B = TEXT("/world/s/takes/manny1/rt_b");
	TMap<FString, FString> UserPicks;
	TMap<FString, FString> Pins;
	auto NoPreview = [](const FString&) { return false; };

	TestEqual(TEXT("nothing pinned, rt_b active: rt_b"), ResolveChoice(UserPicks, Pins, Prim, Takes(false, true), NoPreview), B);
	TestEqual(TEXT("rt_a is activated (no preview shown): the choice FOLLOWS it"), ResolveChoice(UserPicks, Pins, Prim, Takes(true, false), NoPreview), A);
	TestEqual(TEXT("... and asking pinned nothing"), Pins.Num(), 0);

	// Play started for rt_b and its preview is shown: rt_b holds, whatever reads active.
	Pins.Add(Prim, B);
	auto ShowsB = [&B](const FString& T) { return T == B; };
	TestEqual(TEXT("pinned and shown: held"), ResolveChoice(UserPicks, Pins, Prim, Takes(true, false), ShowsB), B);
	TestEqual(TEXT("pinned, preview gone (recorded / dropped): the rule again"), ResolveChoice(UserPicks, Pins, Prim, Takes(true, false), NoPreview), A);
	// The pinned take is deleted: never chosen.
	{
		TArray<FCandidate> OnlyA;
		OnlyA.Add({ A, false, false });
		TestEqual(TEXT("pinned take gone: the rule"), ResolveChoice(UserPicks, Pins, Prim, OnlyA, ShowsB), A);
	}
	// The user's tray pick is the rule's remembered take.
	UserPicks.Add(Prim, A);
	TestEqual(TEXT("the user's pick, no preview"), ResolveChoice(UserPicks, Pins, Prim, Takes(false, true), NoPreview), A);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsChoiceNewestUnrecordedTest, "Theatre.Route.Buttons.ChoiceNewestUnrecorded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsChoiceNewestUnrecordedTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 17d (agreed by the lead 2026-10-25: "agree on newest unrecorded take wins, go"): with no active take, the NEWEST readable
	// unrecorded take wins - newest = the route file's authoring order (UTheatreRouteTake::GetAuthoredOrder). The list is in take-path
	// order (a random uuid), which is what used to decide.
	using namespace TheatreRouteChoice;
	const FString A = TEXT("/world/s/takes/manny1/rt_aaaaaaaa");
	const FString B = TEXT("/world/s/takes/manny1/rt_bbbbbbbb");
	const FString C = TEXT("/world/s/takes/manny1/rt_cccccccc");
	auto Cand = [](const FString& Path, bool bActive, bool bHard, bool bUnrecorded, int32 Order)
	{
		FCandidate X;
		X.TakePath = Path;
		X.bActive = bActive;
		X.bHard = bHard;
		X.bUnrecorded = bUnrecorded;
		X.AuthoredOrder = Order;
		return X;
	};

	// The test run's case: a stray earlier take (A, authored first) and the new one (B). Neither can be active (never recorded).
	TestEqual(TEXT("two unrecorded: the newer one, not the first by path"), Pick({ Cand(A, false, false, true, 0), Cand(B, false, false, true, 1) }, nullptr), B);
	TestEqual(TEXT("... whatever the list order"), Pick({ Cand(B, false, false, true, 1), Cand(A, false, false, true, 0) }, nullptr), B);
	// "active + not hard first" is unchanged.
	TestEqual(TEXT("an active readable take still wins"), Pick({ Cand(A, true, false, false, 0), Cand(B, false, false, true, 1) }, nullptr), A);
	TestEqual(TEXT("an active HARD take does not"), Pick({ Cand(A, true, true, false, 0), Cand(B, false, false, true, 1) }, nullptr), B);
	// Hard unrecorded takes are never chosen by the new step.
	TestEqual(TEXT("the newest is hard: the next newest readable"), Pick({ Cand(A, false, false, true, 0), Cand(B, false, false, true, 1), Cand(C, false, true, true, 2) }, nullptr), B);
	// An unrecorded take beats a recorded one that is not active, even one authored later.
	TestEqual(TEXT("unrecorded beats recorded-but-inactive"), Pick({ Cand(A, false, false, false, 5), Cand(B, false, false, true, 1) }, nullptr), B);
	// Nothing unrecorded: the first readable, as before.
	TestEqual(TEXT("all recorded, none active: the first readable"), Pick({ Cand(A, false, false, false, 0), Cand(B, false, false, false, 1) }, nullptr), A);
	// An older summary (no authored_order): ties keep the list order = the old fallback.
	TestEqual(TEXT("orders not reported: the first unrecorded"), Pick({ Cand(A, false, false, true, INDEX_NONE), Cand(B, false, false, true, INDEX_NONE) }, nullptr), A);
	// The user's tray pick still wins while it exists.
	TestEqual(TEXT("remembered wins"), Pick({ Cand(A, false, false, true, 0), Cand(B, false, false, true, 1) }, &A), A);
	// And through the shared choice (tray, rows, Play / Record, the group service).
	TMap<FString, FString> NoPicks, NoPins;
	TestEqual(TEXT("ResolveChoice follows the same rule"), ResolveChoice(NoPicks, NoPins, TEXT("/world/s/chr/manny1"),
		{ Cand(A, false, false, true, 0), Cand(B, false, false, true, 1) }, [](const FString&) { return false; }), B);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsLeaderPullsFollowerTest, "Theatre.Route.Buttons.LeaderPullsFollowerForCheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsLeaderPullsFollowerTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 6.3 rule 2: a dirty leader pulls in its FRESH followers (transitively) to be re-checked after it - never a skipped take.
	using namespace TheatreRouteButtons;
	const FString A = TEXT("/world/s/chr/a");
	const FString B = TEXT("/world/s/chr/b");
	const FString C = TEXT("/world/s/chr/c");
	const FString D = TEXT("/world/s/chr/d");
	const TArray<FString> Ordered = { A, B, C, D };
	using FOrder = TArray<FString>;
	TMap<FString, TArray<FString>> Leaders;
	Leaders.Add(C, TArray<FString>({ A })); // c arrives with a

	TestTrue(TEXT("a dirty, c fresh and waits for a -> c is re-checked"),
		FollowersToRecheck(Ordered, TSet<FString>({ A }), TSet<FString>({ B, C, D }), Leaders) == FOrder({ C }));
	TestEqual(TEXT("nothing dirty -> nothing pulled"), FollowersToRecheck(Ordered, TSet<FString>(), TSet<FString>({ A, B, C, D }), Leaders).Num(), 0);
	TestEqual(TEXT("the follower dirty itself -> already queued, not a re-check"),
		FollowersToRecheck(Ordered, TSet<FString>({ A, C }), TSet<FString>({ B, D }), Leaders).Num(), 0);
	TestEqual(TEXT("only the follower dirty -> its fresh leader is not pulled (leaders never wait for followers)"),
		FollowersToRecheck(Ordered, TSet<FString>({ C }), TSet<FString>({ A, B, D }), Leaders).Num(), 0);
	TestEqual(TEXT("a skipped follower (not pullable) is never pulled"),
		FollowersToRecheck(Ordered, TSet<FString>({ A }), TSet<FString>({ B, D }), Leaders).Num(), 0);
	{
		// Transitive: d waits for c, c waits for a; only a dirty -> c, then d (through c).
		TMap<FString, TArray<FString>> Chain = Leaders;
		Chain.Add(D, TArray<FString>({ C }));
		TestTrue(TEXT("chain: c and d, in order"), FollowersToRecheck(Ordered, TSet<FString>({ A }), TSet<FString>({ B, C, D }), Chain) == FOrder({ C, D }));
		// The cast lists d BEFORE c: still both (the fixed point does not depend on the order), returned in Ordered's order.
		TestTrue(TEXT("chain listed backwards: both, in that order"),
			FollowersToRecheck(FOrder({ A, D, C, B }), TSet<FString>({ A }), TSet<FString>({ B, C, D }), Chain) == FOrder({ D, C }));
		// c skipped (INVALID): d is not pulled through it.
		TestEqual(TEXT("chain through a skipped take stops there"),
			FollowersToRecheck(Ordered, TSet<FString>({ A }), TSet<FString>({ B, D }), Chain).Num(), 0);
		// c dirty itself: d is pulled by the queued c.
		TestTrue(TEXT("a dirty middle pulls its own follower"),
			FollowersToRecheck(Ordered, TSet<FString>({ A, C }), TSet<FString>({ B, D }), Chain) == FOrder({ D }));
	}
	{
		// Two leaders: b waits for a AND d; d dirty -> b pulled once.
		TMap<FString, TArray<FString>> Two;
		Two.Add(B, TArray<FString>({ A, D }));
		TestTrue(TEXT("pulled once by either leader"), FollowersToRecheck(Ordered, TSet<FString>({ D }), TSet<FString>({ A, B, C }), Two) == FOrder({ B }));
	}
	{
		// A cycle (Python refuses those, but the closure must still end): a <-> c, b dirty, c waits for b too.
		TMap<FString, TArray<FString>> Cycle;
		Cycle.Add(A, TArray<FString>({ C }));
		Cycle.Add(C, TArray<FString>({ A, B }));
		TestTrue(TEXT("cycle ends: c (waits for b), then a (waits for c)"),
			FollowersToRecheck(Ordered, TSet<FString>({ B }), TSet<FString>({ A, C, D }), Cycle) == FOrder({ A, C }));
	}
	return true;
}

namespace
{
	FTheatreRouteBatchItem RouteButtonsItem(const TCHAR* TakePath, ETheatreRouteBatchItemState State)
	{
		FTheatreRouteBatchItem Item;
		Item.TakePath = TakePath;
		Item.State = State;
		return Item;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsSkippedLeaderTest, "Theatre.Route.Buttons.SkippedLeaderSkipsFollower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsSkippedLeaderTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 6.3 rule 5: a leader of THIS batch that was skipped / failed / cancelled skips its followers, in one plain sentence.
	using namespace TheatreRouteButtons;
	using S = ETheatreRouteBatchItemState;
	const TCHAR* Leader = TEXT("/world/sc_02/takes/manny1/rt_1a2b3c4d");
	const TArray<FLeaderRef> Manny1 = { { Leader, TEXT("Manny1") } };
	const ETheatreRouteBatchMode Play = ETheatreRouteBatchMode::Play;
	const ETheatreRouteBatchMode Record = ETheatreRouteBatchMode::Record;
	auto Batch = [Leader](S State) { return TArray<FTheatreRouteBatchItem>({ RouteButtonsItem(Leader, State), RouteButtonsItem(TEXT("/world/sc_02/takes/manny2/rt_00000002"), S::Running) }); };

	for (const S Bad : { S::Skipped, S::Failed, S::Cancelled, S::Queued, S::Running })
	{
		TestEqual(FString::Printf(TEXT("Play: leader %s -> skipped with the sentence"), LexToString(Bad)), BlockedByLeader(Manny1, Batch(Bad), Play),
			FString(TEXT("waits for Manny1, which was not simulated")));
		TestEqual(FString::Printf(TEXT("Record: leader %s -> not recorded"), LexToString(Bad)), BlockedByLeader(Manny1, Batch(Bad), Record),
			FString(TEXT("waits for Manny1, which was not recorded")));
	}
	TestEqual(TEXT("Record: leader recorded, not activated"), BlockedByLeader(Manny1, Batch(S::NotActivated), Record),
		FString(TEXT("waits for Manny1, which was recorded but not activated")));

	// Leaders that ran: the follower may run.
	TestTrue(TEXT("Play: simulated leader -> runs"), BlockedByLeader(Manny1, Batch(S::Simulated), Play).IsEmpty());
	TestTrue(TEXT("Play: reused leader -> runs"), BlockedByLeader(Manny1, Batch(S::Reused), Play).IsEmpty());
	TestTrue(TEXT("Record: written leader -> runs"), BlockedByLeader(Manny1, Batch(S::Written), Record).IsEmpty());
	TestTrue(TEXT("re-checked, up to date leader (its recording plays) -> runs"), BlockedByLeader(Manny1, Batch(S::UpToDate), Play).IsEmpty()
		&& BlockedByLeader(Manny1, Batch(S::UpToDate), Record).IsEmpty());
	TestFalse(TEXT("Record: a 'simulated' leader is not recorded"), BlockedByLeader(Manny1, Batch(S::Simulated), Record).IsEmpty());

	// A leader that is not in the batch never blocks here (the bake reads its recording, and refuses a missing one in its own words).
	TestTrue(TEXT("leader outside the batch -> runs"),
		BlockedByLeader(Manny1, TArray<FTheatreRouteBatchItem>({ RouteButtonsItem(TEXT("/world/sc_02/takes/manny3/rt_3"), S::Failed) }), Play).IsEmpty());
	TestTrue(TEXT("no leaders (an unsynced take) -> runs"), BlockedByLeader(TArray<FLeaderRef>(), Batch(S::Failed), Play).IsEmpty());
	// The first failing leader of several is named; the take path stands in for a missing name.
	{
		const TArray<FLeaderRef> Two = { { TEXT("/t/ok"), TEXT("Ok") }, { TEXT("/t/bad"), TEXT("") } };
		const TArray<FTheatreRouteBatchItem> Items = { RouteButtonsItem(TEXT("/t/ok"), S::Simulated), RouteButtonsItem(TEXT("/t/bad"), S::Failed) };
		TestEqual(TEXT("second leader failed, no name"), BlockedByLeader(Two, Items, Play), FString(TEXT("waits for /t/bad, which was not simulated")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsReuseAfterLeaderTest, "Theatre.Route.Buttons.ReuseKeyAfterLeaderCommit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsReuseAfterLeaderTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 6.3 rule 4: the follower's kept Play result carries the WOULD-BE hash (queried with the leader's kept arrival); after the leader
	// is committed as watched, the follower's REAL hash is that same string, so the unchanged reuse rule (TheatreRoutePreview::EvaluateReuse)
	// reuses it. A leader recorded with any other arrival gives another real hash: not reused (simulated again).
	TheatreRoutePreview::FReuseKey Kept;
	Kept.InputHash = TEXT("sha256:wouldbe");
	Kept.IslandHash = TEXT("sha256:islandwouldbe");
	Kept.Fingerprint = TEXT("code=1;route=2;sync=1");
	Kept.StagePath = TEXT("C:/projects/cor/sequences/sc_02/sc_02_scene.usda");
	Kept.ShotId = TEXT("sh002");
	Kept.ShotEndFrame = 1100;
	Kept.bHasTargetToWorld = true;
	Kept.SessionPayload = TEXT("C:/Saved/Theatre/RoutePreview/x_0001.usdc");

	TheatreRoutePreview::FReuseKey Real = Kept; // what Record reads after the leader's commit (same hash function, the record's arrival)
	FString WhyNot;
	TestTrue(TEXT("real == would-be -> reused"), TheatreRoutePreview::EvaluateReuse(Kept, Real, WhyNot));

	TheatreRoutePreview::FReuseKey Moved = Kept;
	Moved.InputHash = TEXT("sha256:leaderrecordedanotherarrival");
	TestFalse(TEXT("leader recorded with another arrival -> not reused"), TheatreRoutePreview::EvaluateReuse(Kept, Moved, WhyNot));
	TestFalse(TEXT("... with a reason"), WhyNot.IsEmpty());

	TheatreRoutePreview::FReuseKey IslandMoved = Kept;
	IslandMoved.IslandHash = TEXT("sha256:islandother");
	TestFalse(TEXT("island hash is in the key too"), TheatreRoutePreview::EvaluateReuse(Kept, IslandMoved, WhyNot));

	// The plain hash Play saw before the leader was recorded (the projection's, the leader's OLD recording) never matches the kept key -
	// which is why the edit check accepts it separately (ProjectedInputHash) and why the reuse check queries WITH the basis during Play.
	TheatreRoutePreview::FReuseKey Plain = Kept;
	Plain.InputHash = TEXT("sha256:plainbeforeleader");
	TestFalse(TEXT("plain pre-commit hash -> not the key"), TheatreRoutePreview::EvaluateReuse(Kept, Plain, WhyNot));
	return true;
}

namespace
{
	TArray<TSharedPtr<FJsonValue>> RouteButtonsMarks(const FString& Json)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Out);
		return Out;
	}

	/** m003 arrives with Manny1's m002 (leader take id 0f0e...), the leader row's fields spliced in. */
	FString RouteButtonsSyncTake(const FString& LeaderFields)
	{
		return FString::Printf(TEXT("[{\"name\":\"m001\",\"sync\":null},{\"name\":\"m002\",\"sync\":null},")
			TEXT("{\"name\":\"m003\",\"sync\":{\"leader_take_id\":\"0f0e0d0c-0000-0000-0000-000000000001\",\"leader_mark\":\"m002\",\"offset_seconds\":0.0,")
			TEXT("\"leader_take_path\":\"/world/sc_02/takes/manny1/rt_1a2b3c4d\",\"leader_character\":\"Manny1\",%s}}]"), *LeaderFields);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsKeptLeaderNumberTest, "Theatre.Route.Buttons.KeptLeaderNumber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsKeptLeaderNumberTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 6.3 rule 3: in the Play batch the follower bakes against the leader's KEPT arrival (the caller's exact double), though the leader
	// has no playing / FRESH recording - and only when Python applied the basis to the snapshot.
	namespace PV = TheatreRouteSyncPreview;
	TMap<FString, TMap<FString, double>> Basis;
	const double Kept = 3.2083333333333335; // 77 steps at 24 Hz: not short in decimal - the exact bits must survive
	Basis.FindOrAdd(TEXT("0f0e0d0c-0000-0000-0000-000000000001")).Add(TEXT("m002"), Kept);
	TArray<PV::FMarkSync> Syncs;
	FString Refusal;

	const FString Applied = RouteButtonsSyncTake(TEXT("\"leader_state\":\"NEVER_BAKED\",\"leader_playing\":false,\"leader_recorded_arrive_seconds\":3.2083333333333335,")
		TEXT("\"leader_arrive_source\":\"sync_basis\",\"problems\":[]"));
	TestTrue(TEXT("kept leader accepted (no recording)"), PV::BakeSyncsFromSnapshot(RouteButtonsMarks(Applied), TEXT("Manny2"), Syncs, Refusal, &Basis));
	if (TestEqual(TEXT("one synced mark"), Syncs.Num(), 1))
	{
		TestTrue(TEXT("the caller's exact double"), Syncs[0].LeaderArriveSeconds.IsSet() && Syncs[0].LeaderArriveSeconds.GetValue() == Kept);
		TestEqual(TEXT("basis simulated"), Syncs[0].Basis, FString(TEXT("simulated")));
	}

	// Python did not apply it (no leader_arrive_source): the snapshot's hashes are not the would-be ones -> refused, never baked on them.
	const FString NotApplied = RouteButtonsSyncTake(TEXT("\"leader_state\":\"NEVER_BAKED\",\"leader_playing\":false,\"leader_recorded_arrive_seconds\":null,\"problems\":[]"));
	TestFalse(TEXT("basis not applied -> refused"), PV::BakeSyncsFromSnapshot(RouteButtonsMarks(NotApplied), TEXT("Manny2"), Syncs, Refusal, &Basis));
	TestTrue(TEXT("... saying so"), Refusal.Contains(TEXT("sync_basis not applied")));

	// No basis (console bake / Record): exactly the S6 rule - never recorded refuses.
	TestFalse(TEXT("no basis -> record Manny1 first"), PV::BakeSyncsFromSnapshot(RouteButtonsMarks(NotApplied), TEXT("Manny2"), Syncs, Refusal));
	TestTrue(TEXT("... the S6 sentence"), Refusal.Contains(TEXT("record Manny1 first")));

	// A basis for ANOTHER leader take: this mark keeps the S6 rule.
	TMap<FString, TMap<FString, double>> Other;
	Other.FindOrAdd(TEXT("aaaaaaaa-0000-0000-0000-000000000009")).Add(TEXT("m002"), 1.0);
	TestFalse(TEXT("basis for another take -> S6 rule"), PV::BakeSyncsFromSnapshot(RouteButtonsMarks(NotApplied), TEXT("Manny2"), Syncs, Refusal, &Other));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsLosslessSecondsTest, "Theatre.Route.Buttons.LosslessLeaderSeconds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsLosslessSecondsTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 94 6.3: leaderArriveSeconds / sync_basis seconds go C++ -> JSON -> Python, and Python hashes them with float.hex() (exact) and
	// compares them at 1e-6 s. The kwargs writer (UTheatreStatics::TheatreExecutePythonCmdJson: FJsonSerializer, condensed policy) writes a
	// double with %.17g, which round-trips every finite double. Proven here on the C++ reader; Python's float() of the same text is
	// correctly rounded, so it lands on the same bits.
	const double Values[] = { 77.0 / 24.0, 0.1 + 0.2, 1.0 / 3.0, 3.2083333333333335, 1234.5678901234567, -0.0416666666666666643537, 2.0 / 72.0 * 77.0 };
	for (const double V : Values)
	{
		const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("leader_arrive_seconds"), V);
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(O, Writer);
		TSharedPtr<FJsonObject> Back;
		double Read = 0.0;
		const bool bRead = FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Back) && Back.IsValid()
			&& Back->TryGetNumberField(TEXT("leader_arrive_seconds"), Read);
		TestTrue(FString::Printf(TEXT("%s round-trips bit for bit"), *Text), bRead && FMemory::Memcmp(&Read, &V, sizeof(double)) == 0);
	}
	return true;
}

// ---- Doc 99 H5 (D7): a holder in the batch pulls its held props in; a re-recorded character the cameras aimed at it ----------------

namespace
{
	/** One cast member as FTheatreBlockingBakeController::GatherCast sees it. */
	struct FRouteButtonsMember
	{
		FString Prim;
		ETheatreRouteBody Body = ETheatreRouteBody::Character;
		ETheatreRouteTakeState State = ETheatreRouteTakeState::Fresh;
		TArray<FString> DependsOn;
	};

	struct FRouteButtonsBatch
	{
		TArray<FString> Queue;       // prims, in the order the baker's batch runs them (after OrderForBatch)
		TArray<FString> Rechecks;    // prims pulled in only to be re-checked
	};

	/** GatherCast + StartRouteBatch's ordering, with the Pullable rule passed in (so the old rule can be compared with the new one). */
	FRouteButtonsBatch RouteButtonsGather(const TArray<FRouteButtonsMember>& Cast, ETheatreRouteBatchMode Mode,
		TFunctionRef<bool(TheatreRouteButtons::EAction, ETheatreRouteBody)> Pullable)
	{
		using namespace TheatreRouteButtons;
		TArray<FString> CastPrims;
		TMap<FString, TArray<FString>> LeadersOf;
		TMap<FString, const FRouteButtonsMember*> ByPrim;
		for (const FRouteButtonsMember& M : Cast)
		{
			CastPrims.Add(M.Prim);
			ByPrim.Add(M.Prim, &M);
			if (M.DependsOn.Num() > 0)
			{
				LeadersOf.Add(M.Prim, M.DependsOn);
			}
		}
		const TArray<FString> Ordered = OrderCast(CastPrims, FString(), LeadersOf);
		TSet<FString> Queued, Fresh;
		for (const FString& Prim : Ordered)
		{
			const FRouteButtonsMember& M = *ByPrim[Prim];
			FTakeFacts Facts;
			Facts.State = M.State;
			Facts.StateString = TEXT("x");
			Facts.bBakeable = true;
			Facts.Body = M.Body;
			FString Reason;
			const EAction Action = Classify(Facts, Mode, Reason);
			if (Action == EAction::Simulate || Action == EAction::Write)
			{
				Queued.Add(Prim);
			}
			else if (Pullable(Action, M.Body))
			{
				Fresh.Add(Prim);
			}
		}
		FRouteButtonsBatch Out;
		Out.Rechecks = FollowersToRecheck(Ordered, Queued, Fresh, LeadersOf);
		TArray<FString> Queue;
		TMap<FString, int32> Rank;
		for (const FString& Prim : Ordered)
		{
			if (Queued.Contains(Prim) || Out.Rechecks.Contains(Prim))
			{
				Queue.Add(Prim);
				const ETheatreRouteBody Body = ByPrim[Prim]->Body;
				Rank.Add(Prim, Body == ETheatreRouteBody::Prop ? 1 : Body == ETheatreRouteBody::Camera ? 2 : 0);
			}
		}
		Out.Queue = TheatreRouteKinematic::OrderForBatch(Queue, Rank);
		return Out;
	}

	/** The Pullable rule before doc 99 H5: FRESH character takes only. */
	bool RouteButtonsPullableBeforeH5(TheatreRouteButtons::EAction Action, ETheatreRouteBody Body)
	{
		return (Action == TheatreRouteButtons::EAction::PlayRecording || Action == TheatreRouteButtons::EAction::Nothing)
			&& Body == ETheatreRouteBody::Character;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsHolderPullsHeldPropTest, "Theatre.Route.Buttons.HolderPullsHeldProp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsHolderPullsHeldPropTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 99 H5 / D7: edit hero_1, press Play (or Record) - the FRESH rifle it holds and the FRESH camera aimed at it come into the batch,
	// AFTER hero_1, as re-checks; an unrelated FRESH prop does not.
	using namespace TheatreRouteButtons;
	using B = ETheatreRouteBody;
	using T = ETheatreRouteTakeState;
	const FString Hero = TEXT("/world/sc_05/chr/hero_1");
	const FString Other = TEXT("/world/sc_05/chr/hero_2");
	const FString Rifle = TEXT("/world/sc_05/prp/rifle_1");
	const FString Crate = TEXT("/world/sc_05/prp/crate_1");
	const FString Cam = TEXT("/world/sc_05/cameras/cam_a");
	const FString Scope = TEXT("/world/sc_05/cameras/cam_scope");
	TestTrue(TEXT("FRESH character pullable"), IsPullableForRecheck(EAction::PlayRecording, B::Character));
	TestTrue(TEXT("FRESH prop pullable (Record's Nothing)"), IsPullableForRecheck(EAction::Nothing, B::Prop));
	TestTrue(TEXT("FRESH camera pullable"), IsPullableForRecheck(EAction::PlayRecording, B::Camera));
	TestFalse(TEXT("unknown body never pullable"), IsPullableForRecheck(EAction::PlayRecording, B::Unknown));
	TestFalse(TEXT("a skipped take never pullable"), IsPullableForRecheck(EAction::Skip, B::Prop));
	TestFalse(TEXT("a dirty take is queued, not pulled"), IsPullableForRecheck(EAction::Simulate, B::Prop));

	// The camera lists FIRST in the cast and the rifle before its holder: dependency order and the body ranks still put them after hero_1.
	const TArray<FRouteButtonsMember> Cast = {
		{ Cam, B::Camera, T::Fresh, { Hero } },
		{ Rifle, B::Prop, T::Fresh, { Hero } },
		{ Crate, B::Prop, T::Fresh, {} },
		{ Hero, B::Character, T::Stale, {} },
		{ Other, B::Character, T::Fresh, {} },
		{ Scope, B::Camera, T::Fresh, { Rifle } }, // a camera aimed at the held rifle: pulled through it (transitively)
	};
	for (const ETheatreRouteBatchMode Mode : { ETheatreRouteBatchMode::Play, ETheatreRouteBatchMode::Record })
	{
		const FRouteButtonsBatch Got = RouteButtonsGather(Cast, Mode, &IsPullableForRecheck);
		TestTrue(TEXT("queue: hero_1, then the rifle, then the cameras"), Got.Queue == TArray<FString>({ Hero, Rifle, Cam, Scope }));
		TestTrue(TEXT("rifle and both cameras are re-checks; hero_1 is dirty"), Got.Rechecks.Num() == 3 && Got.Rechecks.Contains(Rifle)
			&& Got.Rechecks.Contains(Cam) && Got.Rechecks.Contains(Scope) && !Got.Rechecks.Contains(Hero));
		TestFalse(TEXT("an unrelated FRESH prop stays out"), Got.Queue.Contains(Crate));
		// Before H5 the rifle was left out: it played its old recording beside the new hero_1 (the gap doc 99 section 7 names).
		const FRouteButtonsBatch Old = RouteButtonsGather(Cast, Mode, &RouteButtonsPullableBeforeH5);
		TestTrue(TEXT("before H5: hero_1 alone"), Old.Queue == TArray<FString>({ Hero }));
	}
	{
		// Nothing dirty: nothing pulled. Only the rifle dirty (its grip edited): its FRESH holder is never pulled (holders never wait for props).
		TArray<FRouteButtonsMember> Clean = Cast;
		Clean[3].State = T::Fresh;
		TestEqual(TEXT("all FRESH: empty batch"), RouteButtonsGather(Clean, ETheatreRouteBatchMode::Play, &IsPullableForRecheck).Queue.Num(), 0);
		Clean[1].State = T::Stale;
		const FRouteButtonsBatch RifleOnly = RouteButtonsGather(Clean, ETheatreRouteBatchMode::Record, &IsPullableForRecheck);
		TestTrue(TEXT("rifle dirty: rifle, then the camera aimed at it (re-check); hero_1 not pulled"),
			RifleOnly.Queue == TArray<FString>({ Rifle, Scope }) && RifleOnly.Rechecks == TArray<FString>({ Scope }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsCharactersOnlyUnchangedTest, "Theatre.Route.Buttons.CharactersOnlyPullUnchanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsCharactersOnlyUnchangedTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 99 H5 hard requirement: a characters-only cast (and an Unknown body) queues, pulls and orders EXACTLY as before.
	using namespace TheatreRouteButtons;
	using B = ETheatreRouteBody;
	using T = ETheatreRouteTakeState;
	for (const EAction Action : { EAction::PlayRecording, EAction::Simulate, EAction::Write, EAction::Nothing, EAction::Skip })
	{
		for (const B Body : { B::Character, B::Unknown })
		{
			TestEqual(FString::Printf(TEXT("pullable(%d, %d) unchanged"), (int32)Action, (int32)Body), IsPullableForRecheck(Action, Body),
				RouteButtonsPullableBeforeH5(Action, Body));
		}
	}
	const FString A = TEXT("/world/s/chr/a"), Bc = TEXT("/world/s/chr/b"), C = TEXT("/world/s/chr/c"), D = TEXT("/world/s/chr/d"), E = TEXT("/world/s/chr/e");
	const TArray<TArray<FRouteButtonsMember>> Casts = {
		{ { A, B::Character, T::Stale, {} }, { Bc, B::Character, T::Fresh, { A } }, { C, B::Character, T::Fresh, { Bc } }, { D, B::Character, T::NeverBaked, {} } },
		{ { C, B::Character, T::Fresh, { A } }, { A, B::Character, T::SolverDrift, {} }, { D, B::Character, T::Invalid, { A } }, { E, B::Character, T::Fresh, { D } } },
		{ { A, B::Character, T::Fresh, {} }, { Bc, B::Character, T::Fresh, { A } }, { C, B::Unknown, T::Fresh, { Bc } } },
		{ { E, B::Character, T::MissingArtifact, { D } }, { D, B::Character, T::Stale, { E } }, { A, B::Unknown, T::Stale, { E } }, { Bc, B::Character, T::Fresh, { A, D } } },
	};
	for (int32 I = 0; I < Casts.Num(); ++I)
	{
		for (const ETheatreRouteBatchMode Mode : { ETheatreRouteBatchMode::Play, ETheatreRouteBatchMode::Record })
		{
			const FRouteButtonsBatch New = RouteButtonsGather(Casts[I], Mode, &IsPullableForRecheck);
			const FRouteButtonsBatch Old = RouteButtonsGather(Casts[I], Mode, &RouteButtonsPullableBeforeH5);
			TestTrue(FString::Printf(TEXT("cast %d mode %d: same queue, same order"), I, (int32)Mode), New.Queue == Old.Queue);
			TestTrue(FString::Printf(TEXT("cast %d mode %d: same re-checks"), I, (int32)Mode), New.Rechecks == Old.Rechecks);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsKinematicRecheckTest, "Theatre.Route.Buttons.KinematicRecheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsKinematicRecheckTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 99 H5: a pulled prop / camera runs only when a leader of THIS batch has new motion (Play: Simulated / Reused; Record: Written).
	using namespace TheatreRouteButtons;
	using S = ETheatreRouteBatchItemState;
	const ETheatreRouteBatchMode Play = ETheatreRouteBatchMode::Play;
	const ETheatreRouteBatchMode Record = ETheatreRouteBatchMode::Record;
	const TCHAR* HeroTake = TEXT("/world/sc_05/takes/hero_1/rt_00000001");
	const TCHAR* OtherTake = TEXT("/world/sc_05/takes/hero_2/rt_00000002");
	const TCHAR* RifleTake = TEXT("/world/sc_05/takes/rifle_1/rt_00000003");
	TMap<FString, FString> PrimOf;
	PrimOf.Add(HeroTake, TEXT("/world/sc_05/chr/hero_1"));
	PrimOf.Add(OtherTake, TEXT("/world/sc_05/chr/hero_2"));
	PrimOf.Add(RifleTake, TEXT("/world/sc_05/prp/rifle_1"));
	const TArray<FString> HeldBy = { TEXT("/world/sc_05/chr/hero_1") };
	auto Batch = [&](S Hero, S Other) { return TArray<FTheatreRouteBatchItem>({ RouteButtonsItem(HeroTake, Hero), RouteButtonsItem(OtherTake, Other),
		RouteButtonsItem(RifleTake, S::Running) }); };

	for (const S State : { S::Simulated, S::Reused })
	{
		TestTrue(FString::Printf(TEXT("Play, holder %s -> preview"), LexToString(State)), KinematicRecheck(HeldBy, Batch(State, S::Queued), PrimOf, Play) == EKinematicRecheck::Run);
		TestTrue(FString::Printf(TEXT("Record, holder %s (never in a Record) -> up to date"), LexToString(State)),
			KinematicRecheck(HeldBy, Batch(State, S::Queued), PrimOf, Record) == EKinematicRecheck::UpToDate);
	}
	TestTrue(TEXT("Record, holder Written -> record"), KinematicRecheck(HeldBy, Batch(S::Written, S::Queued), PrimOf, Record) == EKinematicRecheck::Run);
	TestTrue(TEXT("Play, holder Written (never in a Play) -> up to date"), KinematicRecheck(HeldBy, Batch(S::Written, S::Queued), PrimOf, Play) == EKinematicRecheck::UpToDate);
	for (const S State : { S::UpToDate, S::Skipped, S::Failed, S::Cancelled, S::NotActivated, S::Queued })
	{
		for (const ETheatreRouteBatchMode Mode : { Play, Record })
		{
			TestTrue(FString::Printf(TEXT("holder %s, mode %d -> its recording stands"), LexToString(State), (int32)Mode),
				KinematicRecheck(HeldBy, Batch(State, S::Written), PrimOf, Mode) == EKinematicRecheck::UpToDate);
		}
	}
	TestTrue(TEXT("another character's new motion is not this prop's"), KinematicRecheck(HeldBy, Batch(S::UpToDate, S::Simulated), PrimOf, Play) == EKinematicRecheck::UpToDate);
	TestTrue(TEXT("an item missing from PrimOfTake is not a leader"), KinematicRecheck(HeldBy, Batch(S::Written, S::Queued), TMap<FString, FString>(), Record) == EKinematicRecheck::UpToDate);
	TestTrue(TEXT("no leaders -> up to date"), KinematicRecheck(TArray<FString>(), Batch(S::Written, S::Written), PrimOf, Record) == EKinematicRecheck::UpToDate);
	// A camera aimed at the held rifle: the rifle (a kinematic leader) recorded in this batch -> the camera records too.
	const TArray<FString> AimsAtRifle = { TEXT("/world/sc_05/prp/rifle_1") };
	TArray<FTheatreRouteBatchItem> RifleWritten = Batch(S::UpToDate, S::Queued);
	RifleWritten[2].State = S::Written;
	TestTrue(TEXT("camera behind a recorded rifle -> record"), KinematicRecheck(AimsAtRifle, RifleWritten, PrimOf, Record) == EKinematicRecheck::Run);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteButtonsLeaderPropPullsConvoyTest, "Theatre.Route.Buttons.LeaderPropPullsConvoy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteButtonsLeaderPropPullsConvoyTest::RunTest(const FString& /*Parameters*/)
{
	// Doc 101 (convoy, no new batch code): a re-recorded leader PROP pulls its FRESH follower props in behind it, transitively along a
	// chain (truck_3 follows truck_2 follows truck_1), through H5's generic depends_on pull; each runs only after its leader has new motion.
	using namespace TheatreRouteButtons;
	using B = ETheatreRouteBody;
	using T = ETheatreRouteTakeState;
	using S = ETheatreRouteBatchItemState;
	const FString T1 = TEXT("/world/sc_05/prp/truck_1");
	const FString T2 = TEXT("/world/sc_05/prp/truck_2");
	const FString T3 = TEXT("/world/sc_05/prp/truck_3");
	const FString Jeep = TEXT("/world/sc_05/prp/jeep_1");
	// Followers listed BEFORE their leaders: dependency order still puts the leader first.
	const TArray<FRouteButtonsMember> Cast = {
		{ T3, B::Prop, T::Fresh, { T2 } },
		{ T2, B::Prop, T::Fresh, { T1 } },
		{ Jeep, B::Prop, T::Fresh, {} },
		{ T1, B::Prop, T::Stale, {} },
	};
	for (const ETheatreRouteBatchMode Mode : { ETheatreRouteBatchMode::Play, ETheatreRouteBatchMode::Record })
	{
		const FRouteButtonsBatch Got = RouteButtonsGather(Cast, Mode, &IsPullableForRecheck);
		TestTrue(TEXT("queue: truck_1, truck_2, truck_3"), Got.Queue == TArray<FString>({ T1, T2, T3 }));
		TestTrue(TEXT("both followers are re-checks"), Got.Rechecks.Num() == 2 && Got.Rechecks.Contains(T2) && Got.Rechecks.Contains(T3));
		TestFalse(TEXT("an unrelated FRESH prop stays out"), Got.Queue.Contains(Jeep));
	}

	const TCHAR* Take1 = TEXT("/world/sc_05/takes/truck_1/rt_00000001");
	const TCHAR* Take2 = TEXT("/world/sc_05/takes/truck_2/rt_00000002");
	const TCHAR* Take3 = TEXT("/world/sc_05/takes/truck_3/rt_00000003");
	TMap<FString, FString> PrimOf;
	PrimOf.Add(Take1, T1);
	PrimOf.Add(Take2, T2);
	PrimOf.Add(Take3, T3);
	auto Batch = [&](S One, S Two) { return TArray<FTheatreRouteBatchItem>({ RouteButtonsItem(Take1, One), RouteButtonsItem(Take2, Two),
		RouteButtonsItem(Take3, S::Running) }); };
	const ETheatreRouteBatchMode Record = ETheatreRouteBatchMode::Record;
	const ETheatreRouteBatchMode Play = ETheatreRouteBatchMode::Play;
	TestTrue(TEXT("Record: truck_1 Written -> truck_2 records"), KinematicRecheck({ T1 }, Batch(S::Written, S::Running), PrimOf, Record) == EKinematicRecheck::Run);
	TestTrue(TEXT("Record: truck_2 Written -> truck_3 records"), KinematicRecheck({ T2 }, Batch(S::Written, S::Written), PrimOf, Record) == EKinematicRecheck::Run);
	TestTrue(TEXT("Record: truck_2 UpToDate -> truck_3 stands"), KinematicRecheck({ T2 }, Batch(S::Written, S::UpToDate), PrimOf, Record) == EKinematicRecheck::UpToDate);
	TestTrue(TEXT("Play: truck_1 previewed (Simulated) -> truck_2 previews"), KinematicRecheck({ T1 }, Batch(S::Simulated, S::Running), PrimOf, Play) == EKinematicRecheck::Run);
	TestTrue(TEXT("Play: truck_1 skipped -> truck_2's recording plays"), KinematicRecheck({ T1 }, Batch(S::Skipped, S::Running), PrimOf, Play) == EKinematicRecheck::UpToDate);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
