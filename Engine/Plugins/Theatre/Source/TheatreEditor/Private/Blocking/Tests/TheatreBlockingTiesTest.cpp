// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "../TheatreBlockingTies.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  PURE tests for choreoGRAPH's ties (lead 2026-10-25: "i couldn't figure out which two mannys are animated together") and the cast on
 *  Enter: tie groups (connected components, root leader, chains, separate sets, untied, mixed kinds), stable colours, the Ties-row /
 *  lane-label / Together wording, and the cast seeding order. No world, no Python, no widgets.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Blocking.Ties; Quit"
 */

namespace
{
	const FString TA = TEXT("/world/sc_02/chr/scaler_1");
	const FString TB = TEXT("/world/sc_02/chr/Bro_1");
	const FString TC = TEXT("/world/sc_02/chr/paler_1");
	const FString TD = TEXT("/world/sc_02/chr/trailer_1");
	const FString TE = TEXT("/world/sc_02/chr/extra_1");

	FString TiesTake(const FString& Prim) { return Prim + TEXT("_take"); }

	TheatreBlockingTies::FTieLink TiesArrive(const FString& Follower, const FString& FollowerMark, const FString& Leader, const FString& LeaderMark)
	{
		TheatreBlockingTies::FTieLink L;
		L.Kind = TheatreBlockingTies::ETieKind::ArriveWith;
		L.FollowerPrim = Follower;
		L.FollowerTake = TiesTake(Follower);
		L.FollowerMark = FollowerMark;
		L.LeaderPrim = Leader;
		L.LeaderTake = TiesTake(Leader);
		L.LeaderMark = LeaderMark;
		return L;
	}

	TheatreBlockingTies::FTieLink TiesTakedown(const FString& Attacker, const FString& Victim, const FString& Label)
	{
		TheatreBlockingTies::FTieLink L;
		L.Kind = TheatreBlockingTies::ETieKind::Takedown;
		L.FollowerPrim = Attacker;
		L.FollowerTake = TiesTake(Attacker);
		L.FollowerMark = TEXT("m002");
		L.LeaderPrim = Victim;
		L.LeaderTake = TiesTake(Victim);
		L.LeaderMark = TEXT("m001");
		L.TakedownLabel = Label;
		return L;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingTiesComponentsTest, "Theatre.Blocking.Ties.Components",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingTiesComponentsTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingTies;
	const TArray<FString> Cast = { TA, TB, TC, TD, TE };

	// The lead's shot: scaler leads Bro and paler (arrive with); trailer attacks... nobody here; extra untied.
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")), TiesArrive(TC, TEXT("m002"), TA, TEXT("m002")) });
		TestEqual(TEXT("star: one set"), G.Groups.Num(), 1);
		if (G.Groups.Num() == 1)
		{
			TestEqual(TEXT("star: root = the leader"), G.Groups[0].RootLeader, TA);
			TestTrue(TEXT("star: leader first, followers in cast order"), G.Groups[0].Members == TArray<FString>({ TA, TB, TC }));
		}
		TestTrue(TEXT("star: untied = trailer, extra (cast order)"), G.Untied == TArray<FString>({ TD, TE }));
		TestEqual(TEXT("untied index"), G.GroupIndexOf(TE), (int32)INDEX_NONE);
	}

	// A chain: paler follows Bro, Bro follows scaler -> root scaler; order scaler, Bro, paler (leaders before followers).
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesArrive(TC, TEXT("m003"), TB, TEXT("m003")), TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")) });
		TestEqual(TEXT("chain: one set"), G.Groups.Num(), 1);
		if (G.Groups.Num() == 1)
		{
			TestEqual(TEXT("chain: root = the one who follows nobody"), G.Groups[0].RootLeader, TA);
			TestTrue(TEXT("chain: order root, middle, end"), G.Groups[0].Members == TArray<FString>({ TA, TB, TC }));
		}
	}

	// Two separate sets: scaler + Bro (arrive with), trailer attacks paler (takedown). The extra is untied.
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesTakedown(TD, TC, TEXT("Rear punch and knee")), TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")) });
		TestEqual(TEXT("two sets"), G.Groups.Num(), 2);
		if (G.Groups.Num() == 2)
		{
			TestTrue(TEXT("sets ordered by first member in cast order: scaler's first"), G.Groups[0].Members.Contains(TA));
			TestEqual(TEXT("takedown root = the victim (it leads)"), G.Groups[1].RootLeader, TC);
			TestTrue(TEXT("takedown set has the takedown kind only"), G.GroupHasKind(1, ETieKind::Takedown) && !G.GroupHasKind(1, ETieKind::ArriveWith));
		}
		TestTrue(TEXT("two sets: untied = extra"), G.Untied == TArray<FString>({ TE }));
		TestTrue(TEXT("paler and scaler are in different sets"), G.GroupIndexOf(TC) != G.GroupIndexOf(TA));
	}

	// A takedown and an arrive with in ONE set: Bro arrives with scaler, trailer attacks Bro -> root scaler.
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")), TiesTakedown(TD, TB, FString()) });
		TestEqual(TEXT("mixed: one set"), G.Groups.Num(), 1);
		if (G.Groups.Num() == 1)
		{
			TestEqual(TEXT("mixed: root scaler"), G.Groups[0].RootLeader, TA);
			TestTrue(TEXT("mixed: both kinds"), G.GroupHasKind(0, ETieKind::Takedown) && G.GroupHasKind(0, ETieKind::ArriveWith));
			TestTrue(TEXT("mixed: order scaler, Bro, trailer"), G.Groups[0].Members == TArray<FString>({ TA, TB, TD }));
		}
	}

	// Duplicate links are kept once; a link from a character to itself is not a tie.
	{
		const FTieLink L = TiesArrive(TB, TEXT("m002"), TA, TEXT("m002"));
		const FTieGraph G = ComputeGraph(Cast, { L, L, TiesArrive(TC, TEXT("m002"), TC, TEXT("m003")) });
		TestEqual(TEXT("dup: one link"), G.Links.Num(), 1);
		TestEqual(TEXT("self link: no set for paler"), G.GroupIndexOf(TC), (int32)INDEX_NONE);
	}

	// Two roots in one set (Bro follows scaler AND extra): the root is the one more characters wait for.
	{
		const FTieGraph G = ComputeGraph(Cast, {
			TiesArrive(TB, TEXT("m002"), TE, TEXT("m002")),
			TiesArrive(TB, TEXT("m003"), TA, TEXT("m003")),
			TiesArrive(TC, TEXT("m003"), TA, TEXT("m003")) });
		TestEqual(TEXT("two roots: one set"), G.Groups.Num(), 1);
		if (G.Groups.Num() == 1)
		{
			TestEqual(TEXT("two roots: scaler (Bro + paler wait) beats extra (Bro waits)"), G.Groups[0].RootLeader, TA);
		}
	}

	// A loop (theatre_py flags DEPENDENCY_CYCLE): still one set, root = first in cast order.
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")), TiesArrive(TA, TEXT("m003"), TB, TEXT("m003")) });
		TestEqual(TEXT("loop: one set"), G.Groups.Num(), 1);
		if (G.Groups.Num() == 1)
		{
			TestEqual(TEXT("loop: root = first in cast order"), G.Groups[0].RootLeader, TA);
		}
	}

	// Row action: arrive with -> select Together (root leads); a takedown pair -> focus the attacker.
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesTakedown(TD, TC, TEXT("x")), TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")) });
		FString Focus;
		TestTrue(TEXT("row action: arrive with = together"), RowAction(G, 0, Focus) == ERowAction::SelectTogether && Focus == TA);
		TestTrue(TEXT("row action: takedown = focus attacker"), RowAction(G, 1, Focus) == ERowAction::FocusPair && Focus == TD);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingTiesColoursTest, "Theatre.Blocking.Ties.Colours",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingTiesColoursTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingTies;
	const TArray<FString> Cast = { TA, TB, TC, TD, TE };
	TMap<FString, int32> Memory;

	FTieGraph G1 = ComputeGraph(Cast, { TiesTakedown(TD, TC, FString()), TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")) });
	AssignColours(G1, Memory);
	TestTrue(TEXT("first assignment: 0 and 1"), G1.Groups.Num() == 2 && G1.Groups[0].Colour == 0 && G1.Groups[1].Colour == 1);

	// The scaler set dissolves: the takedown set keeps its colour (1), it does not slide to 0.
	FTieGraph G2 = ComputeGraph(Cast, { TiesTakedown(TD, TC, FString()) });
	AssignColours(G2, Memory);
	TestTrue(TEXT("kept colour after another set vanished"), G2.Groups.Num() == 1 && G2.Groups[0].Colour == 1);

	// A new set appears: it takes the lowest free colour (0), the takedown keeps 1.
	FTieGraph G3 = ComputeGraph(Cast, { TiesTakedown(TD, TC, FString()), TiesArrive(TE, TEXT("m002"), TA, TEXT("m002")) });
	AssignColours(G3, Memory);
	TestTrue(TEXT("new set takes the lowest free colour"), G3.Groups.Num() == 2 && G3.Groups[0].Colour == 0 && G3.Groups[1].Colour == 1);

	// Palette cycles, opaque.
	TestTrue(TEXT("palette cycles"), PaletteColour(PaletteSize()) == PaletteColour(0) && PaletteColour(3).A == 1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingTiesWordingTest, "Theatre.Blocking.Ties.Wording",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingTiesWordingTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingTies;
	const TArray<FString> Cast = { TA, TB, TC, TD, TE };

	// The brief's own examples.
	{
		const FTieGraph G = ComputeGraph(Cast, {
			TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")), TiesArrive(TB, TEXT("m003"), TA, TEXT("m003")),
			TiesArrive(TC, TEXT("m002"), TA, TEXT("m002")), TiesArrive(TC, TEXT("m003"), TA, TEXT("m003")) });
		TestEqual(TEXT("row: star, same counts"), TiesRowText(G, 0), FString(TEXT("scaler_1 leads Bro_1, paler_1 - arrive with (2 marks each)")));
		TestEqual(TEXT("lane: leader"), LaneLabel(G, TA), FString(TEXT("leads Bro_1, paler_1")));
		TestEqual(TEXT("lane: follower"), LaneLabel(G, TB), FString(TEXT("arrives with scaler_1")));
		TestEqual(TEXT("lane: untied"), LaneLabel(G, TE), FString());
		TestEqual(TEXT("untied line"), UntiedLine(G), FString(TEXT("No ties: trailer_1, extra_1")));
		TestEqual(TEXT("name"), GroupName(G, 0), FString(TEXT("scaler_1 + Bro_1 + paler_1")));
	}
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesTakedown(TD, TC, TEXT("Rear punch and knee")) });
		TestEqual(TEXT("row: takedown"), TiesRowText(G, 0), FString(TEXT("trailer_1 attacks paler_1 - takedown (Rear punch and knee)")));
		TestEqual(TEXT("lane: attacker"), LaneLabel(G, TD), FString(TEXT("attacks paler_1")));
		TestEqual(TEXT("lane: victim"), LaneLabel(G, TC), FString(TEXT("taken down by trailer_1")));
	}
	// Different counts; one follower; both kinds in one set; a link to another take.
	{
		FTieLink Other = TiesArrive(TC, TEXT("m002"), TA, TEXT("m002"));
		Other.bLeaderTakeIsChosen = false;
		const FTieGraph G = ComputeGraph(Cast, {
			TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")), TiesArrive(TB, TEXT("m003"), TA, TEXT("m003")), Other });
		TestEqual(TEXT("row: different counts + other take"), TiesRowText(G, 0),
			FString(TEXT("scaler_1 leads Bro_1, paler_1 - arrive with (Bro_1 2 marks, paler_1 1 mark) (names scaler_1's other take)")));
	}
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")), TiesTakedown(TD, TB, FString()) });
		TestEqual(TEXT("row: both kinds"), TiesRowText(G, 0), FString(TEXT("scaler_1 leads Bro_1 - arrive with (1 mark); trailer_1 attacks Bro_1 - takedown")));
		TestEqual(TEXT("lane: two roles"), LaneLabel(G, TB), FString(TEXT("arrives with scaler_1, taken down by trailer_1")));
	}
	// A chain: one clause per leader.
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesArrive(TC, TEXT("m003"), TB, TEXT("m003")), TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")) });
		TestEqual(TEXT("row: chain"), TiesRowText(G, 0), FString(TEXT("scaler_1 leads Bro_1 - arrive with (1 mark); Bro_1 leads paler_1 - arrive with (1 mark)")));
		TestEqual(TEXT("lane: middle of a chain"), LaneLabel(G, TB), FString(TEXT("arrives with scaler_1, leads paler_1")));
	}

	// Together notes - the lead's "what if i pick up paler and scaler?".
	{
		const FTieGraph G = ComputeGraph(Cast, { TiesTakedown(TD, TC, FString()), TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")) });
		const TArray<FTogetherLine> Lines = TogetherNote(G, { TC, TA }, TA);
		TestTrue(TEXT("note: not tied first, amber"), Lines.Num() >= 1 && Lines[0].bWarning
			&& Lines[0].Text == TEXT("paler_1 and scaler_1 are not tied: + Row will tie them (scaler_1 leads)"));
		TestTrue(TEXT("note: paler's takedown"), Lines.ContainsByPredicate([](const FTogetherLine& L)
			{ return L.Text == TEXT("paler_1 is already in trailer_1's takedown - rows can still be added") && !L.bWarning; }));

		const TArray<FTogetherLine> Attacker = TogetherNote(G, { TA, TD }, TA);
		TestTrue(TEXT("note: attacker"), Attacker.ContainsByPredicate([](const FTogetherLine& L)
			{ return L.Text == TEXT("trailer_1 already attacks paler_1 - rows can still be added"); }));

		const TArray<FTogetherLine> Tied = TogetherNote(G, { TA, TB }, TA);
		TestTrue(TEXT("note: already tied"), Tied.Num() == 1 && !Tied[0].bWarning
			&& Tied[0].Text == TEXT("Already tied: scaler_1 leads Bro_1 - arrive with (1 mark)"));

		const TArray<FTogetherLine> Elsewhere = TogetherNote(G, { TE, TB, TC }, TE);
		TestTrue(TEXT("note: several not tied"), Elsewhere.Num() >= 1
			&& Elsewhere[0].Text == TEXT("Bro_1 and paler_1 are not tied to extra_1: + Row will tie them (extra_1 leads)"));
		TestTrue(TEXT("note: tied elsewhere"), Elsewhere.ContainsByPredicate([](const FTogetherLine& L) { return L.Text == TEXT("Bro_1 already arrives with scaler_1"); }));

		TestEqual(TEXT("note: one selected = nothing"), TogetherNote(G, { TA }, TA).Num(), 0);
	}

	// Short forms (tray round 2, lead: "i feel our messages there are too verbose"): chips + one line, the sentences in the tooltips.
	{
		const FString Arrow = TEXT(" → ");
		const FString Dot = TEXT(" · ");
		// The lead's sh003 row: "paler_1 leads Bro_1 - arrive with (1 mark) (names paler_1's other take); trailer_1 attacks paler_1 - takedown (...)".
		FTieLink Other = TiesArrive(TB, TEXT("m002"), TC, TEXT("m001"));
		Other.bLeaderTakeIsChosen = false;
		const FTieGraph G = ComputeGraph(Cast, { Other, TiesTakedown(TD, TC, TEXT("Right knee to the ribs and left hook")) });
		const TArray<FTieChip> Chips = TieChips(G, 0);
		TestEqual(TEXT("chips: one per tie"), Chips.Num(), 2);
		if (Chips.Num() == 2)
		{
			TestEqual(TEXT("chip: arrive with"), Chips[0].Text, TEXT("paler_1") + Arrow + TEXT("Bro_1") + Dot + TEXT("with"));
			TestTrue(TEXT("chip: other take = glyph + explained in the tooltip"), Chips[0].bOtherTake
				&& Chips[0].Tooltip.StartsWith(TEXT("paler_1 leads Bro_1 - arrive with (1 mark) (names paler_1's other take)"))
				&& Chips[0].Tooltip.Contains(TEXT("does not show for paler_1")));
			TestFalse(TEXT("chip text never carries the old parenthetical"), Chips[0].Text.Contains(TEXT("other take")));
			TestEqual(TEXT("chip: takedown"), Chips[1].Text, TEXT("trailer_1") + Arrow + TEXT("paler_1") + Dot + TEXT("takedown"));
			TestEqual(TEXT("chip: takedown tooltip = the clause"), Chips[1].Tooltip, FString(TEXT("trailer_1 attacks paler_1 - takedown (Right knee to the ribs and left hook)")));
			TestTrue(TEXT("chip: kinds"), Chips[0].Kind == ETieKind::ArriveWith && Chips[1].Kind == ETieKind::Takedown && !Chips[1].bOtherTake);
		}
		// A star: one chip for the leader, its followers listed.
		const FTieGraph Star = ComputeGraph(Cast, { TiesArrive(TB, TEXT("m002"), TA, TEXT("m002")), TiesArrive(TC, TEXT("m002"), TA, TEXT("m002")) });
		const TArray<FTieChip> StarChips = TieChips(Star, 0);
		TestTrue(TEXT("chip: star"), StarChips.Num() == 1 && StarChips[0].Text == TEXT("scaler_1") + Arrow + TEXT("Bro_1, paler_1") + Dot + TEXT("with")
			&& StarChips[0].Tooltip == TEXT("scaler_1 leads Bro_1, paler_1 - arrive with (1 mark each)"));
		TestEqual(TEXT("chips: bad index"), TieChips(Star, 5).Num(), 0);

		// The Together header's one line (shot_01: paler_1 leading, trailer_1 - all tied, a takedown involved).
		const FTogetherSummary Tied = TogetherSummary(G, { TC, TD }, TC);
		TestTrue(TEXT("summary: tied with a takedown"), Tied.Text == TEXT("already tied - rows can still be added") && !Tied.bWarning
			&& Tied.Tooltip.Contains(TEXT("Already tied:")) && Tied.Tooltip.Contains(TEXT("already attacks paler_1")));
		const FTogetherSummary NotTied = TogetherSummary(G, { TA, TC }, TA);
		TestTrue(TEXT("summary: not tied, amber"), NotTied.Text == TEXT("+ Row will tie paler_1 to scaler_1") && NotTied.bWarning);
		const FTogetherSummary PlainTied = TogetherSummary(Star, { TA, TB }, TA);
		TestEqual(TEXT("summary: tied, no takedown"), PlainTied.Text, FString(TEXT("already tied")));
		TestTrue(TEXT("summary: one selected = empty"), TogetherSummary(G, { TC }, TC).Text.IsEmpty());

		const FTogetherSummary Mismatch = RowMismatchLine({ TEXT("paler_1 0"), TEXT("trailer_1 1") });
		TestTrue(TEXT("rows mismatch: short, full sentence in the tooltip"), Mismatch.Text == TEXT("rows: marks don't line up") && Mismatch.bWarning
			&& Mismatch.Tooltip == TEXT("These pass-through marks are no longer a row - the characters have different numbers of them (paler_1 0, trailer_1 1); they move alone."));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingTiesCastOnEnterTest, "Theatre.Blocking.Ties.CastOnEnter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingTiesCastOnEnterTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingTies;
	const FString Prop = TEXT("/world/sc_02/prp/crate_1");
	const FString Cam = TEXT("/world/sc_02/cameras/cam_a");

	// The lead's complaint: it opened blank / with the first selection only. Every character with a take loads.
	{
		FCastSeedInput In;
		In.WithTakes = { TD, TA, TC, TB };
		const FCastSeed S = SeedCast(In);
		TestTrue(TEXT("blank before: every animated character, by name"), S.Cast == TArray<FString>({ TB, TC, TA, TD }));
		TestEqual(TEXT("focus = first with a take"), S.Focus, TB);
		TestFalse(TEXT("focus not from a selection"), S.bFocusFromSelection);
	}
	// Remembered order wins for characters with takes; then new ones by name; then the rest (remembered, then selected).
	{
		FCastSeedInput In;
		In.Persisted = { Prop, TC, TE, TA };
		In.Selection = { Cam, TE };
		In.WithTakes = { TA, TC, TD };
		const FCastSeed S = SeedCast(In);
		TestTrue(TEXT("order"), S.Cast == TArray<FString>({ TC, TA, TD, Prop, TE, Cam }));
		TestEqual(TEXT("selection's character focuses"), S.Focus, TE);
		TestTrue(TEXT("focus from selection"), S.bFocusFromSelection);
		TestEqual(TEXT("why: paler"), S.Why[0], FString(TEXT("take, remembered")));
		TestEqual(TEXT("why: extra"), S.Why[4], FString(TEXT("remembered, selected")));
	}
	// A selected prop does not take the focus; a prop with a "take" is not a character (props keep their old rules).
	{
		FCastSeedInput In;
		In.Selection = { Prop };
		In.WithTakes = { Prop, TB };
		const FCastSeed S = SeedCast(In);
		TestTrue(TEXT("prop only via selection"), S.Cast == TArray<FString>({ TB, Prop }));
		TestEqual(TEXT("prop selection: focus falls back to the first with a take"), S.Focus, TB);
	}
	// Lead 2026-11-04: props and cameras with takes load too - after the characters with takes, remembered order then by name, before
	// the remembered rest; never the focus; a character path in the kinematic list is ignored.
	{
		const FString Prop2 = TEXT("/world/sc_02/prp/aaa_jeep");
		FCastSeedInput In;
		In.Persisted = { Prop, TE };
		In.WithTakes = { TB };
		In.KinematicWithTakes = { Cam, Prop2, Prop, TA };
		const FCastSeed S = SeedCast(In);
		TestTrue(TEXT("kinematic order"), S.Cast == TArray<FString>({ TB, Prop, Prop2, Cam, TE }));
		TestEqual(TEXT("kinematic why"), S.Why[1], FString(TEXT("take, remembered")));
		TestEqual(TEXT("kinematic never focuses"), S.Focus, TB);
	}
	{
		FCastSeedInput In;
		In.KinematicWithTakes = { Cam };
		const FCastSeed S = SeedCast(In);
		TestTrue(TEXT("camera alone loads"), S.Cast == TArray<FString>({ Cam }));
		TestTrue(TEXT("camera alone: no focus"), S.Focus.IsEmpty());
	}
	// Nothing at all.
	{
		const FCastSeed S = SeedCast(FCastSeedInput());
		TestTrue(TEXT("empty"), S.Cast.Num() == 0 && S.Focus.IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
