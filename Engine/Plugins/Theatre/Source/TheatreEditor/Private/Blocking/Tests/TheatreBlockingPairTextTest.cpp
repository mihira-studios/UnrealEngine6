// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "../TheatreBlockingPairText.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  PURE tests for choreoGRAPH's directed takedowns in the tray (doc 95 slice C3): the catalogue read for the "Takedown..." picker, the
 *  defensive parse of get_route_take's and the solve preview's beat "pair", the victim / attacker card lines, the problem lines, the Cast
 *  view badge, the Place / Re-place decision and the "Tie to takedown..." candidates. No world, no Python, no widgets.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Edit.PairCardText; Quit"
 */

namespace
{
	TSharedPtr<FJsonObject> PairTestJson(const TCHAR* Text)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FString(Text));
		FJsonSerializer::Deserialize(Reader, Root);
		return Root;
	}

	// Two of the lead's entries, verbatim shape (Content/Direction/beat_clips.json, 2026-10-25).
	const TCHAR* PairTestCatalogue = TEXT(R"({
		"beats": {},
		"pairs": { "takedown": [
			{ "id": "takedown_stand_front", "label": "Right jab and left hook", "strike": "punch, punch",
			  "psia": "/X/PSIA_F.PSIA_F", "direction": "front", "entry": "stand", "contactSeconds": 0.64,
			  "victimEnds": "ragdoll", "attackerEnds": "standing",
			  "hits": [ { "strike": "punch", "seconds": 0.64 }, { "strike": "punch", "seconds": 1.37 } ] },
			{ "id": "takedown_stand_back", "label": "Rear punch and knee", "strike": "punch, knee",
			  "psia": "/X/PSIA_B.PSIA_B", "direction": "back", "entry": "stand", "contactSeconds": 1.03,
			  "victimEnds": "ragdoll", "attackerEnds": "standing",
			  "hits": [ { "strike": "punch", "seconds": 1.03 }, { "strike": "knee", "seconds": 2.08 } ] }
		] } })");

	// get_route_take's resolved victim beat (animlib/_route_pairs.row over _route_take.pair_view).
	const TCHAR* PairTestVictim = TEXT(R"({
		"role": "victim", "kind": "takedown", "direction": "back", "entry": "stand",
		"leader_take_id": null, "leader_mark": null, "leader_beat": null,
		"takedown": { "kind": "takedown", "direction": "back", "entry": "stand", "variant": "takedown_stand_back" },
		"leader": null,
		"followed_by": [ { "take_id": "t2", "take_path": "/world/sc_02/takes/manny2/route_a", "prim_path": "/world/sc_02/chr/Manny2",
		                   "character": "Manny2", "display_name": "route a", "mark": "m003", "beat": "b004" } ],
		"clip": { "id": "takedown_stand_back", "label": "Rear punch and knee", "strike": "punch, knee", "contact_seconds": 1.03,
		          "hits": [ { "strike": "punch", "seconds": 1.03 }, { "strike": "knee", "seconds": 2.08 } ] },
		"derived_pose": null, "status": "PAIR_NOT_BAKED_YET",
		"problems": [ { "code": "PAIR_NOT_BAKED_YET", "mark": "m001", "beat": "b002", "detail": "Manny1's takedown (m001/b002): a takedown does not bake yet" } ] })");

	// The same beat as an EDIT's returned view gives it (stored fields only: no takedown / clip / followers / problems).
	const TCHAR* PairTestVictimRaw = TEXT(R"({ "role": "victim", "kind": "takedown", "direction": "back", "entry": "stand",
		"leader_take_id": null, "leader_mark": null, "leader_beat": null })");

	const TCHAR* PairTestAttacker = TEXT(R"({
		"role": "attacker", "kind": null, "direction": null, "entry": null,
		"leader_take_id": "t1", "leader_mark": "m001", "leader_beat": "b002",
		"takedown": { "kind": "takedown", "direction": "back", "entry": "stand", "variant": null },
		"leader": { "take_id": "t1", "mark": "m001", "beat": "b002", "take_path": "/world/sc_02/takes/manny1/route_a",
		            "prim_path": "/world/sc_02/chr/Manny1", "character": "Manny1", "display_name": "route a", "state": "NEVER_BAKED", "playing": false },
		"followed_by": [],
		"clip": { "id": "takedown_stand_back", "label": "Rear punch and knee", "strike": "punch, knee", "contact_seconds": 1.03, "hits": [] },
		"derived_pose": null, "status": "PAIR_NOT_BAKED_YET",
		"problems": [ { "code": "PAIR_NOT_BAKED_YET", "mark": "m003", "beat": "b004", "detail": "x" } ] })");

	// The solve preview's beat "pair" (the doc 95 C2/C3 contract).
	const TCHAR* PairTestPreview = TEXT(R"({
		"role": "attacker", "clip_id": "takedown_stand_back", "label": "Rear punch and knee", "strike": "punch, knee",
		"contact_seconds_real": 0.858, "hits_real": [ { "strike": "punch", "seconds": 3.858 }, { "strike": "knee", "seconds": 4.733 } ],
		"partner_take_path": "/world/sc_02/takes/manny1/route_a", "partner_mark": "m001", "partner_beat": "b002",
		"derived_attacker": { "location": [ 120.5, -40.0, 0.0 ], "yaw_deg": 35.0 },
		"status": "amber", "message": "Manny2 waits 1.40 s behind Manny1" })");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteEditPairCardTextTest, "Theatre.Route.Edit.PairCardText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteEditPairCardTextTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingPair;
	using TheatreBlockingCast::ESyncTone;

	// ---- catalogue (the picker) ----
	{
		const FCatalogue Cat = ParseCatalogue(PairTestCatalogue, TEXT("beat_clips.json"));
		TestTrue(TEXT("catalogue reads clean"), Cat.Problem.IsEmpty());
		TestEqual(TEXT("two takedowns"), Cat.Takedowns.Num(), 2);
		const TArray<FCatalogueEntry> Back = EntriesFor(Cat, TEXT("back"), TEXT("stand"));
		TestEqual(TEXT("one from behind"), Back.Num(), 1);
		if (Back.Num() == 1)
		{
			TestEqual(TEXT("picker label"), Back[0].Label, FString(TEXT("Rear punch and knee")));
			TestEqual(TEXT("picker id = the variant written"), Back[0].Id, FString(TEXT("takedown_stand_back")));
			TestEqual(TEXT("picker second line = the strike text"), PickerSecondLine(Back[0]), FString(TEXT("punch, knee")));
			TestEqual(TEXT("hits kept in clip seconds"), Back[0].Hits.Num(), 2);
		}
		TestEqual(TEXT("no walk takedowns listed"), EntriesFor(Cat, TEXT("back"), TEXT("walk")).Num(), 0);

		FCatalogueEntry NoStrike;
		NoStrike.Hits = { FHit{ TEXT("knee"), 1.0 }, FHit{ TEXT("punch"), 2.0 } };
		TestEqual(TEXT("second line falls back to the blows"), PickerSecondLine(NoStrike), FString(TEXT("knee, punch")));

		TestFalse(TEXT("no pairs section: said"), ParseCatalogue(TEXT("{\"beats\":{}}"), TEXT("beat_clips.json")).Problem.IsEmpty());
		TestFalse(TEXT("not JSON: said"), ParseCatalogue(TEXT("{ nope"), TEXT("beat_clips.json")).Problem.IsEmpty());
		const FCatalogue Partial = ParseCatalogue(TEXT(R"({"pairs":{"takedown":[{"id":"a","label":"A","direction":"back","entry":"stand"},{"id":"broken","label":"B"}]}})"), TEXT("beat_clips.json"));
		TestEqual(TEXT("a broken entry is skipped"), Partial.Takedowns.Num(), 1);
		TestTrue(TEXT("and named"), Partial.Problem.Contains(TEXT("broken")));
	}

	// ---- words ----
	TestEqual(TEXT("front"), DirectionPhrase(TEXT("front")), FString(TEXT("from the front")));
	TestEqual(TEXT("back"), DirectionPhrase(TEXT("back")), FString(TEXT("from behind")));
	TestEqual(TEXT("left"), DirectionPhrase(TEXT("left")), FString(TEXT("from the left")));
	TestEqual(TEXT("right"), DirectionPhrase(TEXT("right")), FString(TEXT("from the right")));
	TestTrue(TEXT("no direction: nothing"), DirectionPhrase(FString()).IsEmpty());
	TestEqual(TEXT("hit times"), FormatHits({ FHit{ TEXT("punch"), 3.858 }, FHit{ TEXT("knee"), 4.733 } }), FString(TEXT("hit 3.86 s, 4.73 s")));
	TestTrue(TEXT("no hits: nothing"), FormatHits({}).IsEmpty());

	// ---- defensive parse ----
	{
		TestFalse(TEXT("null pair = not paired"), ParseAuthored(nullptr).bPaired);
		TestFalse(TEXT("null preview = not present"), ParsePreview(nullptr).bPresent);
		const FAuthored Raw = ParseAuthored(PairTestJson(PairTestVictimRaw));
		TestTrue(TEXT("edit view: paired victim"), Raw.IsVictim() && Raw.Direction == TEXT("back"));
		TestFalse(TEXT("edit view: not resolved"), Raw.bResolved);
		const FPreview NoSpot = ParsePreview(PairTestJson(TEXT(R"({"role":"attacker","derived_attacker":null,"status":null})")));
		TestTrue(TEXT("null derived = no spot, null status = empty"), NoSpot.bPresent && !NoSpot.DerivedLocation.IsSet() && NoSpot.Status.IsEmpty());
		const FPreview BadSpot = ParsePreview(PairTestJson(TEXT(R"({"derived_attacker":{"location":[1,2],"yaw_deg":"x"}})")));
		TestTrue(TEXT("a two-number location is not a spot"), !BadSpot.DerivedLocation.IsSet() && !BadSpot.DerivedYawDeg.IsSet());
		const FPreview Full = ParsePreview(PairTestJson(PairTestPreview));
		TestTrue(TEXT("spot read"), Full.DerivedLocation.IsSet() && Full.DerivedLocation->Equals(FVector(120.5, -40.0, 0.0)) && Full.DerivedYawDeg.Get(0.0) == 35.0);
		TestTrue(TEXT("partner read"), Full.Partner.TakePath == TEXT("/world/sc_02/takes/manny1/route_a") && Full.Partner.Mark == TEXT("m001") && Full.Partner.Beat == TEXT("b002"));
	}

	// ---- victim card ----
	{
		const FAuthored V = ParseAuthored(PairTestJson(PairTestVictim));
		FPreview VP = ParsePreview(PairTestJson(PairTestPreview));
		VP.Status = TEXT("ok");
		VP.Message.Reset();
		const TArray<FLine> Lines = VictimCardLines(V, VP, false);
		TestEqual(TEXT("victim: three lines"), Lines.Num(), 3);
		if (Lines.Num() == 3)
		{
			TestTrue(TEXT("title"), Lines[0].bStrong && Lines[0].Text == TEXT("Takedown from behind: Rear punch and knee"));
			TestEqual(TEXT("strikes + hit times"), Lines[1].Text, FString(TEXT("punch, knee - hit 3.86 s, 4.73 s")));
			TestEqual(TEXT("who is tied"), Lines[2].Text, FString(TEXT("Manny2 attacks from behind")));
		}
		const TArray<FLine> Predicting = VictimCardLines(V, FPreview(), true);
		TestTrue(TEXT("no preview yet: hit times predicting"), Predicting.Num() >= 2 && Predicting[1].Text == TEXT("punch, knee - hit times: predicting..."));
		const TArray<FLine> NoPreview = VictimCardLines(V, FPreview(), false);
		TestTrue(TEXT("no preview, none due: strikes only"), NoPreview.Num() >= 2 && NoPreview[1].Text == TEXT("punch, knee"));
		TestTrue(TEXT("not recordable yet, from the problem"), IsNotRecordableYet(V));
		TestEqual(TEXT("PAIR_NOT_BAKED_YET is not a red line"), ProblemLines(V).Num(), 0);

		const FAuthored Raw = ParseAuthored(PairTestJson(PairTestVictimRaw));
		const TArray<FLine> RawLines = VictimCardLines(Raw, FPreview(), false);
		TestTrue(TEXT("edit view: title without a label, no tie line"), RawLines.Num() == 1 && RawLines[0].Text == TEXT("Takedown from behind"));
		TestFalse(TEXT("edit view: recordability unknown, not claimed"), IsNotRecordableYet(Raw));

		FAuthored Alone = V;
		Alone.FollowedBy.Reset();
		const TArray<FLine> AloneLines = VictimCardLines(Alone, FPreview(), false);
		TestTrue(TEXT("no attacker yet said"), AloneLines.Num() >= 3 && AloneLines[2].Text.StartsWith(TEXT("No attacker yet")));
		FAuthored Two = V;
		Two.FollowedBy.Add(FPartner{ TEXT("Manny3") });
		const TArray<FLine> TwoLines = VictimCardLines(Two, FPreview(), false);
		TestTrue(TEXT("two attackers named"), TwoLines.Num() >= 3 && TwoLines[2].Text == TEXT("Manny2 and Manny3 attack from behind"));
	}

	// ---- attacker card ----
	{
		const FAuthored A = ParseAuthored(PairTestJson(PairTestAttacker));
		const FPreview P = ParsePreview(PairTestJson(PairTestPreview));
		TestTrue(TEXT("tied attacker"), A.IsTied() && A.Direction == TEXT("back") && A.Leader.Character == TEXT("Manny1"));
		const TArray<FLine> Lines = AttackerCardLines(A, P, TOptional<double>(3.21), FString(), false);
		TestEqual(TEXT("attacker: three lines"), Lines.Num(), 3);
		if (Lines.Num() == 3)
		{
			TestEqual(TEXT("title"), Lines[0].Text, FString(TEXT("attacks Manny1 from behind - arrives 3.21 s")));
			TestEqual(TEXT("clip"), Lines[1].Text, FString(TEXT("Rear punch and knee (punch, knee) - hit 3.86 s, 4.73 s")));
			TestTrue(TEXT("amber status: the preview's sentence, amber"), Lines[2].Text == TEXT("Manny2 waits 1.40 s behind Manny1") && Lines[2].Tone == ESyncTone::Warning);
		}
		FPreview Refused = P;
		Refused.Status = TEXT("refused");
		Refused.Message = TEXT("Manny2 gets there 0.60 s after Manny1's takedown starts.");
		const TArray<FLine> Late = AttackerCardLines(A, Refused, TOptional<double>(), FString(), false);
		TestTrue(TEXT("refused: red, no arrival without a preview number"), Late.Num() == 3 && Late[2].Tone == ESyncTone::Problem && Late[0].Text == TEXT("attacks Manny1 from behind"));
		const TArray<FLine> Waiting = AttackerCardLines(A, FPreview(), TOptional<double>(), FString(), true);
		TestTrue(TEXT("no preview yet: predicting"), Waiting.Num() >= 2 && Waiting.Last().Text == TEXT("predicting..."));

		FAuthored Untied = A;
		Untied.LeaderTakeId.Reset();
		Untied.LeaderMark.Reset();
		Untied.LeaderBeat.Reset();
		const TArray<FLine> UntiedLines = AttackerCardLines(Untied, P, TOptional<double>(3.0), FString(), false);
		TestTrue(TEXT("untied: says so"), UntiedLines.Num() == 2 && UntiedLines[0].Text == TEXT("Attack: not tied to a takedown yet"));

		FAuthored NoName = A;
		NoName.Leader = FPartner();
		const TArray<FLine> FromPreview = AttackerCardLines(NoName, P, TOptional<double>(), TEXT("Manny1"), false);
		TestTrue(TEXT("leader name from the preview's partner"), FromPreview.Num() > 0 && FromPreview[0].Text == TEXT("attacks Manny1 from behind"));
	}

	// ---- problem lines ----
	{
		FAuthored A;
		A.bPaired = true;
		A.Role = TEXT("victim");
		A.Problems.Add(FProblem{ TEXT("PAIR_NOT_LAST"), TEXT("Manny1's takedown (m001/b002) must be the last beat of the last mark") });
		A.Problems.Add(FProblem{ TEXT("PAIR_MARK_STALE"), FString() });
		A.Problems.Add(FProblem{ TEXT("PAIR_NOT_BAKED_YET"), TEXT("x") });
		A.Problems.Add(FProblem{ TEXT("PAIR_NOT_LAST"), TEXT("Manny1's takedown (m001/b002) must be the last beat of the last mark") });
		const TArray<FLine> Lines = ProblemLines(A);
		TestEqual(TEXT("two red lines (duplicate dropped, not-baked-yet left out)"), Lines.Num(), 2);
		if (Lines.Num() == 2)
		{
			TestTrue(TEXT("detail verbatim, red"), Lines[0].Text.StartsWith(TEXT("Manny1's takedown")) && Lines[0].Tone == ESyncTone::Problem);
			TestEqual(TEXT("no detail: plain fallback"), Lines[1].Text, ProblemFallback(TEXT("PAIR_MARK_STALE")));
		}
		TestEqual(TEXT("unknown code: the code"), ProblemFallback(TEXT("PAIR_NEW")), FString(TEXT("PAIR_NEW")));
	}

	// ---- cast badge ----
	{
		const FAuthored V = ParseAuthored(PairTestJson(PairTestVictim));
		const FAuthored A = ParseAuthored(PairTestJson(PairTestAttacker));
		const FPreview P = ParsePreview(PairTestJson(PairTestPreview));
		const TheatreBlockingCast::FSyncStatusLine VB = CellBadge(V, FPreview(), FString());
		TestTrue(TEXT("victim badge"), VB.Text == TEXT("takedown by Manny2") && VB.Tone == ESyncTone::Neutral);
		const TheatreBlockingCast::FSyncStatusLine AB = CellBadge(A, P, FString());
		TestTrue(TEXT("attacker badge, amber preview"), AB.Text == TEXT("takedown of Manny1") && AB.Tone == ESyncTone::Warning);
		FAuthored Broken = A;
		Broken.Problems.Add(FProblem{ TEXT("PAIR_BROKEN"), TEXT("gone") });
		TestTrue(TEXT("a validity problem: red"), CellBadge(Broken, P, FString()).Tone == ESyncTone::Problem);
		TestTrue(TEXT("no pair: no badge"), CellBadge(FAuthored(), P, FString()).Text.IsEmpty());
	}

	// ---- Place / Re-place ----
	{
		const FAuthored A = ParseAuthored(PairTestJson(PairTestAttacker));
		const FPreview P = ParsePreview(PairTestJson(PairTestPreview));
		const FPlaceDecision Waiting = DecidePlace(A, FPreview(), true, false, false, false);
		TestTrue(TEXT("no prediction: disabled, waiting"), Waiting.bShow && !Waiting.bEnabled && Waiting.Reason == TEXT("waiting for the takedown's prediction"));
		const FPlaceDecision Replace = DecidePlace(A, P, true, false, false, false);
		TestTrue(TEXT("last beat of the last mark: Re-place"), Replace.bEnabled && Replace.bReplace && Replace.Label == TEXT("Re-place"));
		TestTrue(TEXT("the derived spot and the tie"), Replace.Location.Equals(FVector(120.5, -40.0, 0.0))
			&& Replace.LeaderTakePath == TEXT("/world/sc_02/takes/manny1/route_a") && Replace.LeaderMark == TEXT("m001") && Replace.LeaderBeat == TEXT("b002"));
		const FPlaceDecision OnStart = DecidePlace(A, P, true, true, false, false);
		TestTrue(TEXT("on START: Place (a new mark)"), OnStart.bEnabled && !OnStart.bReplace && OnStart.Label == TEXT("Place attacker"));
		TestTrue(TEXT("not the last beat: Place"), !DecidePlace(A, P, false, false, false, false).bReplace);
		TestTrue(TEXT("at a place: Place"), !DecidePlace(A, P, true, false, true, false).bReplace);
		TestFalse(TEXT("stale prediction: disabled"), DecidePlace(A, P, true, false, false, true).bEnabled);
		FPreview Other = P;
		Other.Partner.Beat = TEXT("b009");
		TestFalse(TEXT("a prediction for another tie: disabled"), DecidePlace(A, Other, true, false, false, false).bEnabled);
		FAuthored Untied = A;
		Untied.LeaderTakeId.Reset();
		const FPlaceDecision TieFirst = DecidePlace(Untied, P, true, false, false, false);
		TestTrue(TEXT("untied: tie first"), !TieFirst.bEnabled && TieFirst.Reason.StartsWith(TEXT("Tie it")));
		TestFalse(TEXT("a victim has no Place"), DecidePlace(ParseAuthored(PairTestJson(PairTestVictim)), P, true, false, false, false).bShow);
	}

	// ---- where a takedown / attack may be added ----
	TestTrue(TEXT("last mark, none yet: allowed"), AddPairedBlockedReason(true, TEXT("m003"), FString()).IsEmpty());
	TestTrue(TEXT("not the last mark: the reason names it"), AddPairedBlockedReason(false, TEXT("m003"), FString()).Contains(TEXT("m003")));
	TestTrue(TEXT("already one: the reason names it"), AddPairedBlockedReason(true, TEXT("m003"), TEXT("b002 on m001")).Contains(TEXT("b002 on m001")));

	// ---- "Tie to takedown..." ----
	{
		FTieSource Manny1;
		Manny1.Prim = TEXT("/world/sc_02/chr/Manny1");
		Manny1.Character = TEXT("Manny1");
		Manny1.TakePath = TEXT("/world/sc_02/takes/manny1/route_a");
		Manny1.Beats.Add(FTieSource::FBeat{ TEXT("m001"), TEXT("b002"), PairTestJson(PairTestVictim) });
		Manny1.Beats.Add(FTieSource::FBeat{ TEXT("m003"), TEXT("b009"), PairTestJson(PairTestAttacker) }); // an attacker beat: never listed
		FTieSource Manny3;
		Manny3.Character = TEXT("Manny3");
		Manny3.bFollowsThis = true;
		Manny3.Beats.Add(FTieSource::FBeat{ TEXT("m001"), TEXT("b002"), PairTestJson(PairTestVictim) });

		TArray<FString> LeftOut;
		// Followed by Manny2's take: as Manny2 it is a re-tie (enabled); as Manny4 it is taken.
		const TArray<FTieCandidate> AsManny2 = BuildTieCandidates({ Manny1, Manny3 }, TEXT("/world/sc_02/takes/manny2/route_a"), TEXT("Manny2"),
			TEXT("/world/sc_02/takes/manny1/route_a"), TEXT("m001"), TEXT("b002"), LeftOut);
		TestEqual(TEXT("one candidate (victim beats only, looping character left out)"), AsManny2.Num(), 1);
		TestEqual(TEXT("one left-out line"), LeftOut.Num(), 1);
		TestTrue(TEXT("left-out says why"), LeftOut.Num() == 1 && LeftOut[0] == TEXT("Manny3 is not listed: it already waits for Manny2."));
		if (AsManny2.Num() == 1)
		{
			TestEqual(TEXT("candidate label"), AsManny2[0].Label, FString(TEXT("Manny1: Rear punch and knee, from behind (m001 / b002)")));
			TestTrue(TEXT("re-tie by the same take: enabled, current"), AsManny2[0].bEnabled && AsManny2[0].bCurrent);
		}
		const TArray<FTieCandidate> AsManny4 = BuildTieCandidates({ Manny1 }, TEXT("/world/sc_02/takes/manny4/route_a"), TEXT("Manny4"),
			FString(), FString(), FString(), LeftOut);
		TestTrue(TEXT("taken by another attacker: disabled with the name"), AsManny4.Num() == 1 && !AsManny4[0].bEnabled
			&& AsManny4[0].Why == TEXT("Manny2 already attacks here - one attacker per takedown.") && !AsManny4[0].bCurrent);
	}

	// ---- the card's SHORT lines (doc 95 "As built (tray layout + takedown setup)"; lead: "too verbose") ----
	{
		const FAuthored V = ParseAuthored(PairTestJson(PairTestVictim));
		FPreview VP = ParsePreview(PairTestJson(PairTestPreview));
		VP.Status = TEXT("ok");
		VP.Message.Reset();
		const TArray<FLine> Victim = ShortVictimLines(V, VP, false);
		TestEqual(TEXT("short victim: three lines"), Victim.Num(), 3);
		if (Victim.Num() == 3)
		{
			TestTrue(TEXT("short victim title + long tooltip"), Victim[0].bStrong && Victim[0].Text == TEXT("takedown: Rear punch and knee")
				&& Victim[0].Tooltip == TEXT("Takedown from behind: Rear punch and knee"));
			TestEqual(TEXT("short victim: side + attacker"), Victim[1].Text, FString(TEXT("from behind - by Manny2")));
			TestEqual(TEXT("short victim: hits"), Victim[2].Text, FString(TEXT("hits 3.86, 4.73 s")));
		}
		FAuthored Alone = V;
		Alone.FollowedBy.Reset();
		const TArray<FLine> AloneLines = ShortVictimLines(Alone, VP, false);
		TestTrue(TEXT("short victim: no attacker yet, amber"), AloneLines.Num() >= 2 && AloneLines[1].Text == TEXT("from behind - no attacker yet")
			&& AloneLines[1].Tone == ESyncTone::Warning);

		const FAuthored A = ParseAuthored(PairTestJson(PairTestAttacker));
		const FPreview P = ParsePreview(PairTestJson(PairTestPreview));
		const TArray<FLine> Attacker = ShortAttackerLines(A, P, TOptional<double>(3.21), FString(), false);
		TestEqual(TEXT("short attacker: four lines"), Attacker.Num(), 4);
		if (Attacker.Num() == 4)
		{
			TestTrue(TEXT("short attacker title + long tooltip"), Attacker[0].Text == TEXT("attacks Manny1 from behind")
				&& Attacker[0].Tooltip == TEXT("attacks Manny1 from behind - arrives 3.21 s"));
			TestEqual(TEXT("short attacker: the takedown"), Attacker[1].Text, FString(TEXT("takedown: Rear punch and knee")));
			TestEqual(TEXT("short attacker: timing"), Attacker[2].Text, FString(TEXT("arrive 3.2 s")));
			TestTrue(TEXT("short attacker: amber status, sentence kept whole when short"), Attacker[3].Tone == ESyncTone::Warning
				&& Attacker[3].Text == TEXT("Manny2 waits 1.40 s behind Manny1") && Attacker[3].Tooltip == TEXT("Manny2 waits 1.40 s behind Manny1"));
		}

		// Doc 95 "As built (no wait at contact)": the slack goes BEFORE departure; wait_seconds = the last-resort stand at contact (normally 0).
		{
			const FPreview Leaves = ParsePreview(PairTestJson(TEXT(R"({ "role": "attacker", "status": "ok",
				"message": "trailer_1 leaves its start (m001) 0.13 s later, arrives as the takedown starts.",
				"wait_seconds": 0.0, "departure_delay_seconds": 0.134, "departure_mark": "m001", "departure_elastic": false, "derived_attacker": null })")));
			TestTrue(TEXT("departure read"), Leaves.DepartureDelaySeconds.IsSet() && FMath::IsNearlyEqual(Leaves.DepartureDelaySeconds.GetValue(), 0.134)
				&& Leaves.DepartureMark == TEXT("m001") && !Leaves.bDepartureElastic);
			const TArray<FLine> LeavesLines = ShortAttackerLines(A, Leaves, TOptional<double>(2.83), FString(), false);
			TestTrue(TEXT("leaves later: one timing line, no stand"), LeavesLines.ContainsByPredicate([](const FLine& L) { return L.Text == TEXT("arrive 2.8 s, leaves 0.1 s later"); }));
			TestTrue(TEXT("leaves later: the mark in the tooltip"), LeavesLines.ContainsByPredicate([](const FLine& L) { return L.Tooltip.Contains(TEXT("leaves m001 0.13 s later")); }));
			TestFalse(TEXT("ok status: no status line"), LeavesLines.ContainsByPredicate([](const FLine& L) { return L.Tone != ESyncTone::Neutral; }));
			TestEqual(TEXT("departure words, short"), DepartureWords(Leaves, false), FString(TEXT("leaves 0.1 s later")));

			const FPreview Idle = ParsePreview(PairTestJson(TEXT(R"({ "role": "attacker", "status": "ok", "message": "x",
				"wait_seconds": 0.0, "departure_delay_seconds": 0.27, "departure_mark": "m003", "departure_elastic": true })")));
			TestEqual(TEXT("elastic: waits longer in its idle"), DepartureWords(Idle, false), FString(TEXT("waits 0.3 s longer in its idle")));
			TestTrue(TEXT("elastic, long: names the mark"), DepartureWords(Idle, true).StartsWith(TEXT("waits 0.27 s longer in its idle at m003")));

			const FPreview Tiny = ParsePreview(PairTestJson(TEXT(R"({ "role": "attacker", "status": "ok", "departure_delay_seconds": 0.02, "departure_elastic": false })")));
			TestTrue(TEXT("under 0.05 s: not said"), DepartureWords(Tiny, false).IsEmpty());
			const FPreview Null = ParsePreview(PairTestJson(TEXT(R"({ "role": "attacker", "status": "ok", "departure_delay_seconds": null, "departure_mark": null })")));
			TestTrue(TEXT("null delay: unset, no mark, not elastic"), !Null.DepartureDelaySeconds.IsSet() && Null.DepartureMark.IsEmpty() && !Null.bDepartureElastic);

			// The last-resort stand: amber BY THE PREVIEW'S STATUS (over its 0.06 s on-time limit), worded "stands", never the old "long wait".
			const FPreview Stand = ParsePreview(PairTestJson(TEXT(R"({ "role": "attacker", "status": "amber",
				"message": "trailer_1 stands 0.40 s on its mark before the takedown (no stop before it can wait): give paler_1 less before the takedown, or start trailer_1 farther away - stands 0.40 s, takedown.",
				"wait_seconds": 0.4, "departure_delay_seconds": 0.0 })")));
			const TArray<FLine> StandLines = ShortAttackerLines(A, Stand, TOptional<double>(3.21), FString(), false);
			TestTrue(TEXT("stand at contact in the timing line"), StandLines.ContainsByPredicate([](const FLine& L) { return L.Text == TEXT("arrive 3.2 s, stands 0.4 s at contact"); }));
			TestTrue(TEXT("amber stand: short, amber, sentence kept"), StandLines.Num() > 0 && StandLines.Last().Text == TEXT("stands 0.4 s at contact")
				&& StandLines.Last().Tone == ESyncTone::Warning && StandLines.Last().Tooltip == Stand.Message);
			TestFalse(TEXT("no 'long wait' any more"), StandLines.ContainsByPredicate([](const FLine& L) { return L.Text.Contains(TEXT("long wait")); }));

			// An ok preview with a small stand (under the preview's limit: not amber) still says the stand, never as a status.
			FPreview SmallStand = Stand;
			SmallStand.Status = TEXT("ok");
			SmallStand.WaitSeconds = 0.05;
			TestTrue(TEXT("ok status with a stand: no status line"), ShortPreviewStatus(SmallStand).Text.IsEmpty());
		}

		// The late sentence (TheatreRouteSolvePreview's words, the lead's sh003 case).
		{
			const FString LateMessage = TEXT("trailer_1 gets there 0.36 s after paler_1's takedown starts. Give paler_1 0.36 s more before it, or shorten trailer_1's route.");
			TestTrue(TEXT("late parsed"), FMath::IsNearlyEqual(ParseLateSeconds(LateMessage).Get(-1.0), 0.36));
			TestFalse(TEXT("other sentences: not late"), ParseLateSeconds(TEXT("trailer_1 stands 0.40 s on its mark")).IsSet());
			TestFalse(TEXT("garbled number: not late"), ParseLateSeconds(TEXT("x gets there soon s after y's takedown starts.")).IsSet());
			FPreview Late;
			Late.bPresent = true;
			Late.Status = TEXT("refused");
			Late.Message = LateMessage;
			const FLine LateLine = ShortPreviewStatus(Late);
			TestTrue(TEXT("late: short, red, sentence in the tooltip"), LateLine.Text == TEXT("late 0.4 s") && LateLine.Tone == ESyncTone::Problem && LateLine.Tooltip == LateMessage);
		}

		FPreview Stale = P;
		Stale.Status = TEXT("refused");
		Stale.Message = TEXT("PAIR_MARK_STALE: trailer_1's mark is 14.2 cm from where paler_1's takedown needs it - press Re-place");
		const TArray<FLine> StaleLines = ShortAttackerLines(A, Stale, TOptional<double>(), FString(), false);
		TestTrue(TEXT("stale: mark off the spot, red, sentence in the tooltip"), StaleLines.Num() > 0 && StaleLines.Last().Text == TEXT("mark off the spot - Re-place")
			&& StaleLines.Last().Tone == ESyncTone::Problem && StaleLines.Last().Tooltip == Stale.Message);

		const FLine Problem = ShortProblemLine(FProblem{ TEXT("PAIR_MARK_STALE"), FString() });
		TestTrue(TEXT("short problem + fallback tooltip"), Problem.Text == TEXT("mark off the spot - Re-place") && Problem.Tooltip == ProblemFallback(TEXT("PAIR_MARK_STALE")));
		TestEqual(TEXT("short problems skip not-baked-yet"), ShortProblemLines(V).Num(), 0);
		TestTrue(TEXT("short lines are short"), ShortProblemLine(FProblem{ TEXT("PAIR_NEW"), TEXT("Something very long that a validity rule might say about the takedown and its marks") }).Text.Len() <= 32);
	}

	// ---- the card HEADLINE (tray round 2: the worst status in the card's fixed header, never below the fold) ----
	{
		const FString Dot = TEXT(" · ");
		// Nothing known yet.
		TestEqual(TEXT("headline: nothing"), CardHeadline(FHeadlineInput()).Text, FString(TEXT("arrive -")));

		// The lead's sh003 attacker: 0.36 s late -> red, in the header.
		FHeadlineInput Late;
		Late.ArriveSeconds = 3.5;
		Late.Pair = ParseAuthored(PairTestJson(PairTestAttacker));
		Late.PairPreview.bPresent = true;
		Late.PairPreview.Status = TEXT("refused");
		Late.PairPreview.Message = TEXT("trailer_1 gets there 0.36 s after paler_1's takedown starts. Give paler_1 0.36 s more before it, or shorten trailer_1's route.");
		const FHeadline LateH = CardHeadline(Late);
		TestEqual(TEXT("headline: late attacker"), LateH.Text, TEXT("arrive 3.5s") + Dot + TEXT("late 0.4 s"));
		TestTrue(TEXT("headline: late is red"), LateH.Tone == ESyncTone::Problem);
		TestTrue(TEXT("headline: the sentence is the tooltip"), LateH.Tooltip.Contains(TEXT("gets there 0.36 s after")));

		// Predicting: no stale status, the takedown named instead.
		FHeadlineInput Predicting = Late;
		Predicting.bPredicting = true;
		const FHeadline PredH = CardHeadline(Predicting);
		TestEqual(TEXT("headline: predicting = the takedown"), PredH.Text, TEXT("arrive 3.5s") + Dot + TEXT("takedown: Rear punch and knee"));
		TestTrue(TEXT("headline: predicting is neutral"), PredH.Tone == ESyncTone::Neutral);

		// A stale preview reads "~".
		FHeadlineInput Stale = Predicting;
		Stale.bPreviewStale = true;
		TestTrue(TEXT("headline: stale ~"), CardHeadline(Stale).Text.StartsWith(TEXT("arrive ~3.5s")));

		// A validity problem beats an amber status (red over amber), whatever the order.
		FHeadlineInput Problem = Late;
		Problem.Pair.Problems.Add(FProblem{ TEXT("PAIR_BROKEN"), FString() });
		Problem.PairPreview.Status = TEXT("amber");
		Problem.PairPreview.Message = TEXT("trailer_1 stands 0.40 s on its mark before the takedown");
		Problem.PairPreview.WaitSeconds = 0.4;
		TestEqual(TEXT("headline: red beats amber"), CardHeadline(Problem).Text, TEXT("arrive 3.5s") + Dot + TEXT("tie broken - tie again"));
		FHeadlineInput Amber = Problem;
		Amber.Pair.Problems.Reset();
		const FHeadline AmberH = CardHeadline(Amber);
		TestTrue(TEXT("headline: amber stand"), AmberH.Text == TEXT("arrive 3.5s") + Dot + TEXT("stands 0.4 s at contact") && AmberH.Tone == ESyncTone::Warning);

		// The victim's one-mark take (doc 95 standing take): arrive + the takedown's start.
		FHeadlineInput Victim;
		Victim.ArriveSeconds = 0.0;
		Victim.Pair = ParseAuthored(PairTestJson(PairTestVictim));
		Victim.PairPreview.bPresent = true;
		Victim.PairPreview.Status = TEXT("ok");
		Victim.PairOffsetSeconds = 4.0;
		TestEqual(TEXT("headline: victim = takedown start"), CardHeadline(Victim).Text,
			TEXT("arrive 0.0s") + Dot + TEXT("takedown at 4.0s: Rear punch and knee"));

		// No pair: an "Arrive with" late beats a warning only by tone order; met reads "with Manny1"; a leader reads "leads ...".
		FHeadlineInput Sync;
		Sync.ArriveSeconds = 2.0;
		Sync.bSyncSet = true;
		Sync.SyncShort = TheatreBlockingCast::FSyncStatusLine{ TEXT("with Manny1"), ESyncTone::Neutral };
		Sync.SyncLong = TEXT("keeps up with Manny1: arrives 2.00 s");
		TestEqual(TEXT("headline: met"), CardHeadline(Sync).Text, TEXT("arrive 2.0s") + Dot + TEXT("with Manny1"));
		Sync.Warnings.Add(TEXT("Close to Bro_1 (40 cm) on the leg into m002 - they pass through each other"));
		const FHeadline WarnH = CardHeadline(Sync);
		TestTrue(TEXT("headline: a warning shows, shortened, amber"), WarnH.Tone == ESyncTone::Warning && WarnH.Text.Len() <= FString(TEXT("arrive 2.0s")).Len() + Dot.Len() + 30
			&& WarnH.Tooltip.Contains(TEXT("they pass through each other")));
		FHeadlineInput Leader;
		Leader.ArriveSeconds = 2.0;
		Leader.FollowedShort = TEXT("leads Bro_1");
		Leader.FollowedLong = TEXT("Bro_1 arrives with this mark");
		TestEqual(TEXT("headline: leader"), CardHeadline(Leader).Text, TEXT("arrive 2.0s") + Dot + TEXT("leads Bro_1"));
	}

	// ---- the attack side (lead: "tried to place trailer 1 to the right of the paler ... ask for a right side attack") ----
	{
		TestEqual(TEXT("side words"), FString::Join(TArray<FString>{ SideWord(TEXT("front")), SideWord(TEXT("back")), SideWord(TEXT("left")), SideWord(TEXT("right")) }, TEXT(",")),
			FString(TEXT("front,behind,left,right")));
		const FVector Victim(0.0, 0.0, 0.0);
		// UE: +X forward, +Y right (yaw +90 = right).
		TestEqual(TEXT("nearest: front"), NearestSide(Victim, 0.0, FVector(100.0, 0.0, 0.0)), FString(TEXT("front")));
		TestEqual(TEXT("nearest: right is +Y"), NearestSide(Victim, 0.0, FVector(0.0, 100.0, 0.0)), FString(TEXT("right")));
		TestEqual(TEXT("nearest: back"), NearestSide(Victim, 0.0, FVector(-100.0, 0.0, 0.0)), FString(TEXT("back")));
		TestEqual(TEXT("nearest: left is -Y"), NearestSide(Victim, 0.0, FVector(0.0, -100.0, 0.0)), FString(TEXT("left")));
		TestEqual(TEXT("dead diagonal front/right: front"), NearestSide(Victim, 0.0, FVector(100.0, 100.0, 0.0)), FString(TEXT("front")));
		TestEqual(TEXT("dead diagonal right/back: right"), NearestSide(Victim, 0.0, FVector(-100.0, 100.0, 0.0)), FString(TEXT("right")));
		TestEqual(TEXT("dead diagonal back/left: left"), NearestSide(Victim, 0.0, FVector(-100.0, -100.0, 0.0)), FString(TEXT("left")));
		TestEqual(TEXT("victim facing +Y: +X is its left"), NearestSide(Victim, 90.0, FVector(100.0, 0.0, 0.0)), FString(TEXT("left")));
		TestTrue(TEXT("on top of the victim: no side"), NearestSide(Victim, 0.0, FVector(0.5, 0.0, 30.0)).IsEmpty());

		// The victim's facing recovered from the derived spot of the side it is set to.
		const TOptional<double> FromBack = VictimFacingFromDerived(Victim, FVector(-91.4, 0.0, 0.0), TEXT("back"));
		TestTrue(TEXT("facing from a back spot"), FromBack.IsSet() && FMath::IsNearlyEqual(FromBack.GetValue(), 0.0, 1e-6));
		const TOptional<double> FacingY = VictimFacingFromDerived(Victim, FVector(0.0, -91.0, 0.0), TEXT("back"));
		TestTrue(TEXT("facing +Y from a back spot at -Y"), FacingY.IsSet() && FMath::IsNearlyEqual(FacingY.GetValue(), 90.0, 1e-6));
		TestFalse(TEXT("unknown side: no facing"), VictimFacingFromDerived(Victim, FVector(-91.4, 0.0, 0.0), TEXT("up")).IsSet());

		// The lead's case: paler_1 set up for a takedown from behind, trailer_1 walked to paler_1's right -> "right" is nearest.
		const TOptional<double> PalerFacing = VictimFacingFromDerived(Victim, FVector(-91.4, 0.0, 0.0), TEXT("back"));
		TestEqual(TEXT("the lead's right-side attacker"), NearestSide(Victim, PalerFacing.Get(0.0), FVector(10.0, 150.0, 0.0)), FString(TEXT("right")));

		FPreview Spot;
		Spot.DerivedLocation = FVector(120.5, -40.0, 0.0);
		TestTrue(TEXT("contact off: horizontal only"), FMath::IsNearlyEqual(ContactOffCm(Spot, FVector(130.5, -40.0, 50.0)).Get(-1.0), 10.0));
		TestFalse(TEXT("contact off: no spot"), ContactOffCm(FPreview(), FVector::ZeroVector).IsSet());

		const FCatalogue Cat = ParseCatalogue(PairTestCatalogue, TEXT("beat_clips.json"));
		const FCatalogueEntry* Back = DefaultEntryFor(Cat, TEXT("back"));
		TestTrue(TEXT("default entry for a side"), Back && Back->Id == TEXT("takedown_stand_back"));
		TestTrue(TEXT("no entry for a side"), DefaultEntryFor(Cat, TEXT("left")) == nullptr);
	}
	return true;
}

// Doc 95 "As built (get-up)" (lead 2026-10-26: "go ahead, stays down as default."): the victim's "after:" pill and its parse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteEditPairAfterPillTest, "Theatre.Route.Edit.PairAfterPill",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTheatreRouteEditPairAfterPillTest::RunTest(const FString&)
{
	using namespace TheatreBlockingPair;
	// No "after" anywhere (a take written before the get-up existed): stays down.
	const FAuthored Old = ParseAuthored(PairTestJson(PairTestVictim));
	TestEqual(TEXT("absent = stays down"), Old.After, FString(TEXT("staysDown")));
	TestFalse(TEXT("absent: not getting up"), Old.GetsUp());

	// get_route_take's resolved takedown.after, and an edit's view's stored "after" (null = the default).
	const FAuthored Up = ParseAuthored(PairTestJson(TEXT(R"({ "role": "victim", "after": "getsUp",
		"takedown": { "kind": "takedown", "direction": "back", "entry": "stand", "variant": null, "after": "getsUp" },
		"clip": { "id": "x", "label": "Rear punch and knee", "strike": "punch", "victim_ends": "ragdoll", "hits": [] }, "problems": [] })")));
	TestTrue(TEXT("resolved getsUp"), Up.GetsUp() && Up.ClipVictimEnds == TEXT("ragdoll"));
	TestTrue(TEXT("edit view getsUp"), ParseAuthored(PairTestJson(TEXT(R"({ "role": "victim", "kind": "takedown", "direction": "back", "entry": "stand", "after": "getsUp" })"))).GetsUp());
	TestFalse(TEXT("edit view null"), ParseAuthored(PairTestJson(TEXT(R"({ "role": "victim", "kind": "takedown", "direction": "back", "entry": "stand", "after": null })"))).GetsUp());
	TestFalse(TEXT("an odd spelling stays down"), ParseAuthored(PairTestJson(TEXT(R"({ "role": "victim", "after": "GetsUp" })"))).GetsUp());

	// The row: two pills, the current one on; short labels, the explanation in the tooltip.
	const FAfterRow Row = AfterRow(Up, TEXT("Manny1"));
	TestTrue(TEXT("shown on a victim"), Row.bShow && Row.Caption == TEXT("after:") && Row.Pills.Num() == 2);
	if (Row.Pills.Num() == 2)
	{
		TestTrue(TEXT("stays down / gets up"), Row.Pills[0].Label == TEXT("stays down") && Row.Pills[1].Label == TEXT("gets up"));
		TestTrue(TEXT("values"), Row.Pills[0].Value == TEXT("staysDown") && Row.Pills[1].Value == TEXT("getsUp"));
		TestTrue(TEXT("gets up is on"), !Row.Pills[0].bOn && Row.Pills[1].bOn && Row.Pills[1].bEnabled);
		TestTrue(TEXT("tooltip: at rest, not directable, holds where it stood"), Row.Pills[1].Tooltip.Contains(TEXT("comes to rest"))
			&& Row.Pills[1].Tooltip.Contains(TEXT("not directable")) && Row.Pills[1].Tooltip.Contains(TEXT("holds standing where they got up")));
	}
	const FAfterRow DownRow = AfterRow(Old, TEXT("Manny1"));
	TestTrue(TEXT("default: stays down is on"), DownRow.Pills.Num() == 2 && DownRow.Pills[0].bOn && !DownRow.Pills[1].bOn && DownRow.Pills[1].bEnabled);

	// A takedown that does not end on the ground: "gets up" greyed with the reason - unless already chosen (so it can be switched off).
	const FAuthored Standing = ParseAuthored(PairTestJson(TEXT(R"({ "role": "victim", "takedown": { "kind": "takedown", "direction": "back", "entry": "stand" },
		"clip": { "id": "x", "label": "Shove", "strike": "shove", "victim_ends": "standing", "hits": [] }, "problems": [] })")));
	const FAfterRow Greyed = AfterRow(Standing, TEXT("Manny1"));
	TestTrue(TEXT("no fall: gets up greyed with why"), Greyed.Pills.Num() == 2 && !Greyed.Pills[1].bEnabled && Greyed.Pills[1].Tooltip.Contains(TEXT("nothing to get up from")));
	FAuthored StandingUp = Standing;
	StandingUp.After = TEXT("getsUp");
	TestTrue(TEXT("no fall but chosen: still clickable"), AfterRow(StandingUp, TEXT("Manny1")).Pills[1].bEnabled);
	TestEqual(TEXT("the code's short line"), ShortProblemLine(FProblem{ TEXT("PAIR_AFTER_NOT_RAGDOLL"), FString() }).Text, FString(TEXT("can't get up - no fall")));

	// Not a victim: no row.
	TestFalse(TEXT("attacker: no row"), AfterRow(ParseAuthored(PairTestJson(PairTestAttacker)), TEXT("Manny2")).bShow);

	// Doc 95 "As built (beats after a get-up)": the attacker's prim path (what "face <attacker>" writes), the short lines.
	const FAuthored Tied = ParseAuthored(PairTestJson(PairTestVictim));
	TestTrue(TEXT("followed_by carries the attacker's prim"), Tied.FollowedBy.Num() > 0 && Tied.FollowedBy[0].PrimPath == TEXT("/world/sc_02/chr/Manny2"));
	TestEqual(TEXT("PAIR_AFTER_TARGET short line"), ShortProblemLine(FProblem{ TEXT("PAIR_AFTER_TARGET"), FString() }).Text, FString(TEXT("turn faces the attacker only")));
	FAuthored UpNotLast = Up;
	UpNotLast.Problems.Add(FProblem{ TEXT("PAIR_NOT_LAST"), TEXT("paler_1's takedown (m002/b004) gets up, and after a get-up only turn / idle / look around can follow it") });
	const TArray<FLine> UpLines = ShortProblemLines(UpNotLast);
	TestTrue(TEXT("getsUp + PAIR_NOT_LAST: the get-up wording"), UpLines.Num() == 1 && UpLines[0].Text == TEXT("after a get-up: turn / idle / look around"));
	FAuthored DownNotLast = Old;
	DownNotLast.Problems.Add(FProblem{ TEXT("PAIR_NOT_LAST"), FString() });
	const TArray<FLine> DownLines = ShortProblemLines(DownNotLast);
	TestTrue(TEXT("stays down + PAIR_NOT_LAST: must be the last beat"), DownLines.Num() == 1 && DownLines[0].Text == TEXT("must be the last beat"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
