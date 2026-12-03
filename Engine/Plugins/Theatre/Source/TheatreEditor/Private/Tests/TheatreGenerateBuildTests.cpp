// Copyright Mihira Visual Labs Pvt Ltd.

// Generate It build service (doc 140 sections 2-4): the PURE half. No Python, no HTTP, no Slate is touched by any test here.
//   Theatre.Generate.Queue          FIFO order, ONE in flight, a key never twice, a dropped pending key, positions
//   Theatre.Generate.SeedCandidates the dressing view's in_script / catalog_category / published -> who builds on seed
//                                   (once per code, case-insensitive; a null in_script or category is not offered)
//   Theatre.Generate.SkipRule       "already built" = a building or ready version; failed / stopped do not count
//   Theatre.Generate.SeedDirection  the doc 140 s2 direction text, first description line, no dangling colon
//   Theatre.Generate.StatusText     the panel's "Generate It: ..." line and its precedence
//   Theatre.Generate.NotOffered     the seed warning -> the "not offered (<why>)" reason
//   Theatre.Generate.SequenceDir    root layer -> sequence directory (theatre_py find_sequence_dir's rule)
//
// Run: -ExecCmds="Automation RunTests Theatre.Generate; Quit"

#include "Generate/TheatreGenerateBuildModel.h"
#include "SetDesign/TheatreDressingView.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace TheatreGenerateBuildTests
{
	const TCHAR* ScriptPropsView = TEXT(R"JSON(
{
  "format": "dressing_proposal_view/1",
  "stage_path": "C:/projects/hem/sequences/sc_01/sc_01_scene.usda",
  "sequence": "sc_01",
  "proposal_id": "p-1",
  "revision": 1,
  "state": "OPEN",
  "warnings": [
    "'Old lamp' (old_lamp) is in the script but has several props categories in the catalog (furniture, lighting), so it cannot be built in Generate It."
  ],
  "entries": [
    {"entry_id": "e1", "dressing_id": "d1", "name": "Work table", "code": "work_table", "in_script": true, "catalog_category": "furniture"},
    {"entry_id": "e2", "dressing_id": "d1", "name": "Work table", "code": "Work_Table", "in_script": true, "catalog_category": "furniture"},
    {"entry_id": "e3", "dressing_id": "d2", "name": "Old lamp", "code": "old_lamp", "in_script": true, "catalog_category": null},
    {"entry_id": "e4", "dressing_id": "d3", "name": "Mug", "code": "mug", "in_script": false, "catalog_category": "kitchen"},
    {"entry_id": "e5", "dressing_id": "d4", "name": "Radio", "code": "radio", "in_script": null, "catalog_category": "props_misc"},
    {"entry_id": "e6", "dressing_id": "d5", "name": "Binoculars", "code": "binoculars", "in_script": true, "catalog_category": "gear", "published": true},
    {"entry_id": "e7", "dressing_id": "d6", "name": "Rope", "code": "rope", "in_script": true, "catalog_category": "gear"}
  ]
}
)JSON");

	FTheatreGenerateVersion Row(int32 Version, ETheatreGenerateState State)
	{
		FTheatreGenerateVersion R;
		R.Version = Version;
		R.State = State;
		return R;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateQueueTest, "Theatre.Generate.Queue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateQueueTest::RunTest(const FString&)
{
	FTheatreGenerateQueue Q;
	TestTrue(TEXT("empty: nothing starts"), Q.StartNext().IsEmpty());

	TestTrue(TEXT("a queued"), Q.Enqueue(TEXT("props|gear|a")) == FTheatreGenerateQueue::EEnqueue::Queued);
	TestTrue(TEXT("b queued"), Q.Enqueue(TEXT("props|gear|b")) == FTheatreGenerateQueue::EEnqueue::Queued);
	TestTrue(TEXT("c queued"), Q.Enqueue(TEXT("props|gear|c")) == FTheatreGenerateQueue::EEnqueue::Queued);
	TestTrue(TEXT("a again = already queued"), Q.Enqueue(TEXT("props|gear|a")) == FTheatreGenerateQueue::EEnqueue::AlreadyQueued);
	TestTrue(TEXT("key compare is case-insensitive"), Q.Enqueue(TEXT("Props|Gear|A")) == FTheatreGenerateQueue::EEnqueue::AlreadyQueued);
	TestEqual(TEXT("b is 2nd"), Q.PendingPosition(TEXT("props|gear|b")), 2);

	TestEqual(TEXT("FIFO: a first"), Q.StartNext(), FString(TEXT("props|gear|a")));
	TestTrue(TEXT("a active"), Q.IsActive(TEXT("props|gear|a")));
	TestFalse(TEXT("a no longer pending"), Q.IsPending(TEXT("props|gear|a")));
	TestTrue(TEXT("ONE in flight: nothing else starts"), Q.StartNext().IsEmpty());
	TestTrue(TEXT("a while active = already active"), Q.Enqueue(TEXT("props|gear|a")) == FTheatreGenerateQueue::EEnqueue::AlreadyActive);
	TestEqual(TEXT("b is now next"), Q.PendingPosition(TEXT("props|gear|b")), 1);

	TestTrue(TEXT("b dropped from the queue"), Q.RemovePending(TEXT("props|gear|b")));
	TestFalse(TEXT("dropping a non-pending key is false"), Q.RemovePending(TEXT("props|gear|a")));
	TestEqual(TEXT("not pending = position 0"), Q.PendingPosition(TEXT("props|gear|b")), 0);

	Q.FinishActive();
	TestFalse(TEXT("nothing active after finish"), Q.HasActive());
	TestEqual(TEXT("c next (b was dropped)"), Q.StartNext(), FString(TEXT("props|gear|c")));
	TestTrue(TEXT("a may be queued again once finished"), Q.Enqueue(TEXT("props|gear|a")) == FTheatreGenerateQueue::EEnqueue::Queued);
	Q.FinishActive();
	TestEqual(TEXT("then a"), Q.StartNext(), FString(TEXT("props|gear|a")));
	Q.FinishActive();
	TestTrue(TEXT("drained"), Q.StartNext().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateSeedCandidatesTest, "Theatre.Generate.SeedCandidates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateSeedCandidatesTest::RunTest(const FString&)
{
	FTheatreDressingView View;
	FString Error;
	if (!TestTrue(TEXT("view parses"), TheatreDressing::ParseView(TheatreGenerateBuildTests::ScriptPropsView, View, Error)))
	{
		AddError(Error);
		return false;
	}
	const FTheatreDressingEntry* E1 = View.FindEntry(TEXT("e1"));
	const FTheatreDressingEntry* E3 = View.FindEntry(TEXT("e3"));
	const FTheatreDressingEntry* E5 = View.FindEntry(TEXT("e5"));
	const FTheatreDressingEntry* E6 = View.FindEntry(TEXT("e6"));
	if (!TestTrue(TEXT("entries present"), E1 && E3 && E5 && E6))
	{
		return false;
	}
	TestTrue(TEXT("in_script true parsed"), E1->bInScript);
	TestEqual(TEXT("catalog_category parsed"), E1->CatalogCategory, FString(TEXT("furniture")));
	TestTrue(TEXT("catalog_category null = empty"), E3->CatalogCategory.IsEmpty());
	TestFalse(TEXT("in_script null = not a script prop"), E5->bInScript);
	TestTrue(TEXT("published parsed"), E6->bPublished);
	TestFalse(TEXT("published absent = false"), E1->bPublished);

	const TArray<FTheatreGenerateTarget> Candidates = TheatreGenerateBuild::SeedCandidates(View);
	// work_table (once, despite the second entry spelling the code differently) and rope. Not: old_lamp (no category),
	// mug (not in the script), radio (in_script null), binoculars (already published).
	if (!TestEqual(TEXT("two candidates"), Candidates.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("view order: work_table first"), Candidates[0].Code, FString(TEXT("work_table")));
	TestEqual(TEXT("type is props"), Candidates[0].Type, FString(TEXT("props")));
	TestEqual(TEXT("its OWN catalog category"), Candidates[0].Category, FString(TEXT("furniture")));
	TestEqual(TEXT("name carried"), Candidates[0].Name, FString(TEXT("Work table")));
	TestEqual(TEXT("then rope"), Candidates[1].Code, FString(TEXT("rope")));
	TestEqual(TEXT("key"), Candidates[1].Key(), FString(TEXT("props|gear|rope")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateSkipRuleTest, "Theatre.Generate.SkipRule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateSkipRuleTest::RunTest(const FString&)
{
	using namespace TheatreGenerateBuildTests;
	TestFalse(TEXT("no versions: build"), TheatreGenerateBuild::HasLiveVersion({}));
	TestFalse(TEXT("only failed / stopped: build"), TheatreGenerateBuild::HasLiveVersion({ Row(2, ETheatreGenerateState::Stopped), Row(1, ETheatreGenerateState::Failed) }));
	TestTrue(TEXT("a ready version: already built"), TheatreGenerateBuild::HasLiveVersion({ Row(2, ETheatreGenerateState::Failed), Row(1, ETheatreGenerateState::Ready) }));
	TestTrue(TEXT("a building version: already built"), TheatreGenerateBuild::HasLiveVersion({ Row(1, ETheatreGenerateState::Building) }));

	const FTheatreGenerateKeySummary S = FTheatreGenerateKeySummary::FromVersions({ Row(3, ETheatreGenerateState::Failed), Row(2, ETheatreGenerateState::Ready), Row(1, ETheatreGenerateState::Ready) });
	TestEqual(TEXT("summary: newest version"), S.LatestVersion, 3);
	TestTrue(TEXT("summary: newest state"), S.LatestState == ETheatreGenerateState::Failed);
	TestEqual(TEXT("summary: newest ready"), S.LatestReadyVersion, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateSeedDirectionTest, "Theatre.Generate.SeedDirection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateSeedDirectionTest::RunTest(const FString&)
{
	TestEqual(TEXT("first line"),
		TheatreGenerateBuild::MakeSeedDirection(TEXT("sc_01"), TEXT("p-1"), TEXT("Look (default): a battered oak table\nwood: oak\nFrom the script:")),
		FString(TEXT("Built with the room (set dressing, sc_01, proposal p-1): Look (default): a battered oak table.")));
	TestEqual(TEXT("leading blank lines and its own full stop"),
		TheatreGenerateBuild::MakeSeedDirection(TEXT("sc_01"), TEXT("p-1"), TEXT("\n  \n  A chipped mug.  \nmore")),
		FString(TEXT("Built with the room (set dressing, sc_01, proposal p-1): A chipped mug.")));
	TestEqual(TEXT("no description: no dangling colon"),
		TheatreGenerateBuild::MakeSeedDirection(TEXT("sc_01"), TEXT("p-1"), TEXT("")),
		FString(TEXT("Built with the room (set dressing, sc_01, proposal p-1).")));
	// hem sc14 2026-12-01: an empty catalog description left only its heading; the proposal's brief carries the size.
	TestEqual(TEXT("a heading alone is not a description"),
		TheatreGenerateBuild::MakeSeedDirection(TEXT("sc14"), TEXT("p-2"), TEXT("From the script:")),
		FString(TEXT("Built with the room (set dressing, sc14, proposal p-2).")));
	{
		const FString Brief = TheatreGenerateBuild::MakeSeedBrief(TEXT("Leon Family Photos"), FVector(25, 3, 30), TEXT("From the script"));
		TestEqual(TEXT("brief"), Brief, FString(TEXT("The room's stand-in for Leon Family Photos is 25 x 3 x 30 cm (width x depth x height): build it to about that size. Why it is in the room: From the script.")));
		TestTrue(TEXT("brief appended"), TheatreGenerateBuild::MakeSeedDirection(TEXT("sc14"), TEXT("p-2"), FString(), Brief)
			.EndsWith(TEXT("Why it is in the room: From the script.")));
		TestEqual(TEXT("no size, no reason = no brief"), TheatreGenerateBuild::MakeSeedBrief(TEXT("x"), FVector::ZeroVector, FString()), FString());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateStatusTextTest, "Theatre.Generate.StatusText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateStatusTextTest::RunTest(const FString&)
{
	using namespace TheatreGenerateBuild;
	FTheatreScriptPropStatusInput In;
	TestTrue(TEXT("not a script prop: no line"), FormatScriptPropStatus(In).IsEmpty());

	In.bInScript = true;
	In.NotOfferedReason = TEXT("has several props categories in the catalog (a, b)");
	TestEqual(TEXT("no category: not offered + why"), FormatScriptPropStatus(In),
		FString(TEXT("Generate It: not offered (has several props categories in the catalog (a, b))")));
	In.bPublished = true;
	In.bBuilding = true;
	TestTrue(TEXT("not offered wins over everything"), FormatScriptPropStatus(In).StartsWith(TEXT("Generate It: not offered")));

	In = FTheatreScriptPropStatusInput();
	In.bInScript = true;
	In.CatalogCategory = TEXT("gear");
	TestEqual(TEXT("nothing known"), FormatScriptPropStatus(In), FString(TEXT("Generate It: not built yet")));

	In.Summary = FTheatreGenerateKeySummary();
	In.Summary.bKnown = true;
	In.Summary.LatestVersion = 2;
	In.Summary.LatestState = ETheatreGenerateState::Failed;
	TestEqual(TEXT("only a failed version"), FormatScriptPropStatus(In), FString(TEXT("Generate It: v002 failed")));
	In.Summary.LatestReadyVersion = 1;
	TestEqual(TEXT("newest READY wins over a later failure"), FormatScriptPropStatus(In), FString(TEXT("Generate It: v001 ready")));

	In.bQueued = true;
	In.QueuePosition = 3;
	TestEqual(TEXT("queued, two ahead"), FormatScriptPropStatus(In), FString(TEXT("Generate It: queued (2 ahead)")));
	In.QueuePosition = 1;
	TestEqual(TEXT("queued next"), FormatScriptPropStatus(In), FString(TEXT("Generate It: queued (next)")));

	In.bBuilding = true;
	In.BuildingVersion = 3;
	TestEqual(TEXT("building wins over queued / ready"), FormatScriptPropStatus(In), FString(TEXT("Generate It: building v003")));

	In.bPublished = true;
	TestEqual(TEXT("published wins over building"), FormatScriptPropStatus(In), FString(TEXT("Generate It: published")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateNotOfferedTest, "Theatre.Generate.NotOffered",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateNotOfferedTest::RunTest(const FString&)
{
	const TArray<FString> Warnings = {
		TEXT("No staging origin was given: the row starts at the world origin [0, 0, 0]."),
		TEXT("'Old lamp' (old_lamp) is in the script but has several props categories in the catalog (furniture, lighting), so it cannot be built in Generate It."),
		TEXT("'Rope' (rope) is in the script but is not in this machine's asset listing (open the asset library once, then re-seed), so it cannot be built in Generate It."),
	};
	TestEqual(TEXT("several categories"), TheatreGenerateBuild::NotOfferedReason(Warnings, TEXT("old_lamp")),
		FString(TEXT("has several props categories in the catalog (furniture, lighting)")));
	TestEqual(TEXT("not in the listing (a comma inside the reason is kept)"), TheatreGenerateBuild::NotOfferedReason(Warnings, TEXT("rope")),
		FString(TEXT("is not in this machine's asset listing (open the asset library once, then re-seed)")));
	TestEqual(TEXT("a code no warning names: the generic reason"), TheatreGenerateBuild::NotOfferedReason(Warnings, TEXT("lamp")),
		FString(TEXT("no single props category in the catalog listing")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreGenerateSequenceDirTest, "Theatre.Generate.SequenceDir",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreGenerateSequenceDirTest::RunTest(const FString&)
{
	const TSet<FString> Files = { TEXT("C:/projects/hem/sequences/sc_01/master/sc_01_master.usda") };
	auto Exists = [&Files](const FString& Path) { return Files.Contains(Path); };
	TestEqual(TEXT("scene root"), TheatreGenerateBuild::FindSequenceDir(TEXT("C:/projects/hem/sequences/sc_01/sc_01_scene.usda"), Exists),
		FString(TEXT("C:/projects/hem/sequences/sc_01")));
	TestEqual(TEXT("shot root, backslashes"), TheatreGenerateBuild::FindSequenceDir(TEXT("C:\\projects\\hem\\sequences\\sc_01\\sh010\\sc_01_sh010.usda"), Exists),
		FString(TEXT("C:/projects/hem/sequences/sc_01")));
	TestEqual(TEXT("a take layer deep inside"), TheatreGenerateBuild::FindSequenceDir(TEXT("C:/projects/hem/sequences/sc_01/sh010/lay/layout/v001/x.usda"), Exists),
		FString(TEXT("C:/projects/hem/sequences/sc_01")));
	TestTrue(TEXT("outside any sequence"), TheatreGenerateBuild::FindSequenceDir(TEXT("C:/temp/loose.usda"), Exists).IsEmpty());
	TestTrue(TEXT("empty path"), TheatreGenerateBuild::FindSequenceDir(FString(), Exists).IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
