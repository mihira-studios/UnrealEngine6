// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteButtons.h"
#include "Blocking/TheatreRouteEdit.h"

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

#endif // WITH_DEV_AUTOMATION_TESTS
