// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "Blocking/TheatreRouteMontage.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 89a slice X2: the traversal clips (the "events" section of beat_clips.json) and the facts the crossing needs from a clip
 *  (TheatreBeatClips' traversal functions, kept apart from the beat functions in the same file).
 *  Theatre.Route.Clips.Traversal.List.* / .Select.* / .Geometry are pure (no asset). Theatre.Route.Clips.Traversal.SpikeClipFacts loads
 *  the clips the climb / vault spikes passed with (TheatreLocomotion content must be mounted) and prints their facts.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Clips.Traversal; Quit"
 */

namespace
{
	const TCHAR* GTraversalTestList = TEXT(R"json({"schemaVersion": 1, "notes": "test",
		"beats": {"lookAround": {"clips": ["/Mount/Idle/Break_A.Break_A"]}},
		"events": {
			"mantle": {"clips": [
				{"path": "/Mount/Mantle/Mantle_walk.Mantle_walk", "gait": "walk", "minHeightCm": 0, "maxHeightCm": 150},
				{"path": "/Mount/Mantle/Mantle_run.Mantle_run", "gait": "run", "minHeightCm": 0, "maxHeightCm": 150},
				{"path": "/Mount/Mantle/Mantle_any.Mantle_any", "gait": "any", "minHeightCm": 0, "maxHeightCm": 120}]},
			"climb": {"clips": [
				{"path": "/Mount/Climb/Climb_walk.Climb_walk", "gait": "walk", "minHeightCm": 150, "maxHeightCm": 275}]},
			"vault": {"clips": [
				{"path": "/Mount/Vault/Vault_walk.Vault_walk", "gait": "walk", "minHeightCm": 50, "maxHeightCm": 110, "maxClearDepthCm": 60}]}}})json");

	TheatreBeatClips::FTraversalClipList TraversalTestParsed()
	{
		TheatreBeatClips::FTraversalClipList List;
		FString Error;
		TheatreBeatClips::ParseTraversalClips(GTraversalTestList, TEXT("beat_clips.json"), List, Error);
		return List;
	}
}

#define ROUTE_TRAVERSAL_CLIPS_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Clips.Traversal." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

ROUTE_TRAVERSAL_CLIPS_TEST(FRouteTraversalClipsParseTest, "List.Parse")
bool FRouteTraversalClipsParseTest::RunTest(const FString&)
{
	TheatreBeatClips::FTraversalClipList List;
	FString Error;
	TestTrue(FString::Printf(TEXT("parses (%s)"), *Error), TheatreBeatClips::ParseTraversalClips(GTraversalTestList, TEXT("t.json"), List, Error));
	const TArray<TheatreBeatClips::FTraversalClipEntry>* Mantles = List.ClipsByClass.Find(TEXT("mantle"));
	if (TestNotNull(TEXT("mantle listed"), Mantles))
	{
		TestEqual(TEXT("three mantles, in order"), Mantles->Num(), 3);
		TestEqual(TEXT("first gait"), (*Mantles)[0].Gait, FString(TEXT("walk")));
		TestEqual(TEXT("band"), (*Mantles)[0].MaxHeightCm, 150.0);
	}
	const TArray<TheatreBeatClips::FTraversalClipEntry>* Vaults = List.ClipsByClass.Find(TEXT("vault"));
	if (TestNotNull(TEXT("vault listed"), Vaults))
	{
		TestEqual(TEXT("clearance depth"), (*Vaults)[0].MaxClearDepthCm, 60.0);
	}

	// The beat list still parses the same file, and its beats are unchanged by the events section (BeatClipListHash reads only beats).
	TheatreBeatClips::FClipList Beats;
	TestTrue(TEXT("the beat parser accepts an events section"), TheatreBeatClips::ParseClipList(GTraversalTestList, TEXT("t.json"), Beats, Error));
	TestEqual(TEXT("beats only"), Beats.ClipsByKind.Num(), 1);
	TestFalse(TEXT("the beat parser refuses a non-object events"),
		TheatreBeatClips::ParseClipList(TEXT(R"({"schemaVersion": 1, "beats": {}, "events": []})"), TEXT("t.json"), Beats, Error));

	// No events section: an empty traversal list, not an error (the shipped file has none yet).
	TheatreBeatClips::FTraversalClipList Empty;
	TestTrue(TEXT("absent = empty"), TheatreBeatClips::ParseTraversalClips(TEXT(R"({"schemaVersion": 1, "beats": {}})"), TEXT("t.json"), Empty, Error));
	TestEqual(TEXT("empty"), Empty.ClipsByClass.Num(), 0);

	auto Refuses = [this](const TCHAR* Label, const TCHAR* Json, const TCHAR* MustContain)
	{
		TheatreBeatClips::FTraversalClipList L;
		FString E;
		TestFalse(FString::Printf(TEXT("%s: refused"), Label), TheatreBeatClips::ParseTraversalClips(Json, TEXT("t.json"), L, E));
		TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), Label, *E, MustContain), E.Contains(MustContain));
		TestEqual(FString::Printf(TEXT("%s: never a partial list"), Label), L.ClipsByClass.Num(), 0);
	};
	Refuses(TEXT("unknown class"), TEXT(R"({"events": {"leap": {"clips": [{"path": "/A.A", "gait": "walk", "minHeightCm": 0, "maxHeightCm": 1}]}}})"), TEXT("unknown traversal class"));
	Refuses(TEXT("no band"), TEXT(R"({"events": {"mantle": {"clips": [{"path": "/A.A", "gait": "walk"}]}}})"), TEXT("its own band"));
	Refuses(TEXT("inverted band"), TEXT(R"({"events": {"mantle": {"clips": [{"path": "/A.A", "gait": "walk", "minHeightCm": 100, "maxHeightCm": 50}]}}})"), TEXT("its own band"));
	Refuses(TEXT("bad gait"), TEXT(R"({"events": {"mantle": {"clips": [{"path": "/A.A", "gait": "jog", "minHeightCm": 0, "maxHeightCm": 1}]}}})"), TEXT("gait"));
	Refuses(TEXT("not a path"), TEXT(R"({"events": {"mantle": {"clips": [{"path": "A", "gait": "walk", "minHeightCm": 0, "maxHeightCm": 1}]}}})"), TEXT("starting with '/'"));
	Refuses(TEXT("unknown key"), TEXT(R"({"events": {"mantle": {"clips": [{"path": "/A.A", "gait": "walk", "minHeightCm": 0, "maxHeightCm": 1, "speed": 2}]}}})"), TEXT("unknown key"));
	Refuses(TEXT("bad depth"), TEXT(R"({"events": {"vault": {"clips": [{"path": "/A.A", "gait": "walk", "minHeightCm": 0, "maxHeightCm": 1, "maxClearDepthCm": 0}]}}})"), TEXT("maxClearDepthCm"));
	Refuses(TEXT("duplicate"), TEXT(R"({"events": {"mantle": {"clips": [{"path": "/A.A", "gait": "walk", "minHeightCm": 0, "maxHeightCm": 1}, {"path": "/a.a", "gait": "run", "minHeightCm": 0, "maxHeightCm": 1}]}}})"), TEXT("twice"));
	Refuses(TEXT("empty clips"), TEXT(R"({"events": {"mantle": {"clips": []}}})"), TEXT("non-empty"));
	return true;
}

ROUTE_TRAVERSAL_CLIPS_TEST(FRouteTraversalClipsSelectTest, "Select.GaitBandVariant")
bool FRouteTraversalClipsSelectTest::RunTest(const FString&)
{
	using TheatreRouteCrossing::ETraversalClass;
	const TheatreBeatClips::FTraversalClipList List = TraversalTestParsed();
	TheatreBeatClips::FTraversalClipEntry E;
	FString How, Why;
	TArray<FString> Warnings;
	auto Select = [&](ETraversalClass Class, const TCHAR* Gait, double Height, const FString& Variant)
	{
		Warnings.Reset();
		return TheatreBeatClips::SelectTraversalClip(List, Class, Gait, Height, Variant, E, How, Why, Warnings);
	};
	TestTrue(TEXT("walk mantle"), Select(ETraversalClass::Mantle, TEXT("walk"), 100.0, FString()));
	TestEqual(TEXT("in band: no warning"), Warnings.Num(), 0);
	TestEqual(TEXT("walk mantle = walk clip"), E.ObjectPath, FString(TEXT("/Mount/Mantle/Mantle_walk.Mantle_walk")));
	TestTrue(TEXT("run mantle"), Select(ETraversalClass::Mantle, TEXT("run"), 100.0, FString()));
	TestEqual(TEXT("run mantle = run clip"), E.ObjectPath, FString(TEXT("/Mount/Mantle/Mantle_run.Mantle_run")));
	TestTrue(TEXT("stand mantle falls back to 'any'"), Select(ETraversalClass::Mantle, TEXT("stand"), 100.0, FString()));
	TestEqual(TEXT("the any clip"), E.ObjectPath, FString(TEXT("/Mount/Mantle/Mantle_any.Mantle_any")));
	TestTrue(TEXT("climb"), Select(ETraversalClass::Climb, TEXT("walk"), 250.0, FString()));
	TestFalse(TEXT("climb run: no clip listed for run or any"), Select(ETraversalClass::Climb, TEXT("run"), 250.0, FString()));
	TestTrue(TEXT("refusal says no clip listed"), Why.Contains(TEXT("no clip listed")));

	// Bands are GUIDELINES (lead 2026-10-13): a height no band holds still gets the nearest clip of the gait, with a warning.
	TestTrue(TEXT("walk mantle at 200 cm: nearest walk clip"), Select(ETraversalClass::Mantle, TEXT("walk"), 200.0, FString()));
	TestEqual(TEXT("nearest = the walk clip"), E.ObjectPath, FString(TEXT("/Mount/Mantle/Mantle_walk.Mantle_walk")));
	TestEqual(TEXT("warned once"), Warnings.Num(), 1);
	TestTrue(TEXT("stand mantle at 130 cm: the any clip, off its band"), Select(ETraversalClass::Mantle, TEXT("stand"), 130.0, FString()));
	TestEqual(TEXT("the any clip again"), E.ObjectPath, FString(TEXT("/Mount/Mantle/Mantle_any.Mantle_any")));
	TestEqual(TEXT("warned"), Warnings.Num(), 1);

	// Variants: a listed clip by name / path (off its band = a warning); an unlisted object path plays, with a warning.
	TestTrue(TEXT("variant by name"), Select(ETraversalClass::Mantle, TEXT("walk"), 100.0, TEXT("mantle_run")));
	TestEqual(TEXT("variant overrides the gait"), E.ObjectPath, FString(TEXT("/Mount/Mantle/Mantle_run.Mantle_run")));
	TestTrue(TEXT("variant off its band plays"), Select(ETraversalClass::Mantle, TEXT("walk"), 130.0, TEXT("Mantle_any")));
	TestTrue(TEXT("variant off its band warned"), Warnings.Num() == 1 && Warnings[0].Contains(TEXT("listed for")));
	TestTrue(TEXT("unlisted path plays"), Select(ETraversalClass::Mantle, TEXT("walk"), 100.0, TEXT("/Other/X.X")));
	TestTrue(TEXT("unlisted path warned"), Warnings.Num() == 1 && Warnings[0].Contains(TEXT("not listed")));
	TestFalse(TEXT("unlisted NAME refused"), Select(ETraversalClass::Mantle, TEXT("walk"), 100.0, TEXT("Nope")));

	// Vault: no special gate any more - a listed vault clip is chosen; outside its band it still plays, warned.
	TestTrue(TEXT("vault"), Select(ETraversalClass::Vault, TEXT("walk"), 90.0, FString()));
	TestEqual(TEXT("vault in band: no warning"), Warnings.Num(), 0);
	TestTrue(TEXT("vault at 130 cm plays"), Select(ETraversalClass::Vault, TEXT("walk"), 130.0, FString()));
	TestEqual(TEXT("vault at 130 cm warned"), Warnings.Num(), 1);
	TestFalse(TEXT("hurdle: none listed"), Select(ETraversalClass::Hurdle, TEXT("walk"), 90.0, FString()));
	return true;
}

ROUTE_TRAVERSAL_CLIPS_TEST(FRouteTraversalClipsGeometryTest, "Geometry.FromClipPoints")
bool FRouteTraversalClipsGeometryTest::RunTest(const FString&)
{
	TheatreBeatClips::FTraversalClipEntry Entry;
	Entry.ObjectPath = TEXT("/Mount/Mantle/Mantle_walk.Mantle_walk");
	Entry.MinHeightCm = 0.0;
	Entry.MaxHeightCm = 150.0;
	// The clip travels along its own +Y (a mannequin clip's forward): starts 95 cm before the ledge contact, lands 115 cm past it.
	TheatreBeatClips::FTraversalFacts Facts;
	Facts.RootAtStartCs = FVector(0, 0, 0);
	Facts.AttachAtFrontLedgeEndCs = FVector(3, 95, 100);
	Facts.RootAtStopCs = FVector(0, 210, 100);
	Facts.FrontLedgeEndSeconds = 0.9;
	Facts.StopSeconds = 1.6;
	Facts.Clip.RateScale = 2.0;
	TheatreRouteCrossing::FTraversalClipGeometry G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	TestEqual(TEXT("seconds to the ledge, play time (the vault mark's time after the take-off)"), G.SecondsToLedge, 0.45, 1e-9);
	TestEqual(TEXT("seconds to the hand-back, play time"), G.SecondsToHandBack, 0.8, 1e-9);
	TestEqual(TEXT("take-off to ledge"), G.TakeOffToLedgeCm, 95.0, 1e-9);
	TestEqual(TEXT("ledge to landing"), G.LandingFromLedgeCm, 115.0, 1e-9);
	TestEqual(TEXT("authored ledge height"), G.AuthoredLedgeHeightCm, 100.0, 1e-9);
	TestEqual(TEXT("band carried"), G.MaxHeightCm, 150.0);

	// The same clip described along +X: the distances do not depend on the clip's axis convention.
	Facts.AttachAtFrontLedgeEndCs = FVector(95, -3, 100);
	Facts.RootAtStopCs = FVector(210, 0, 100);
	G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	TestEqual(TEXT("axis-free take-off"), G.TakeOffToLedgeCm, 95.0, 1e-9);
	TestEqual(TEXT("axis-free landing"), G.LandingFromLedgeCm, 115.0, 1e-9);

	// The montage player's walk-in direction, when the facts carry one, is the measuring axis (not the start -> stop travel): a clip
	// that drifts sideways after the ledge still measures its take-off along its walk-in.
	Facts.ApproachDirLocal = FVector(1, 0, 0);
	Facts.RootAtStopCs = FVector(210, 60, 100);
	G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	TestEqual(TEXT("walk-in axis: take-off"), G.TakeOffToLedgeCm, 95.0, 1e-9);
	TestEqual(TEXT("walk-in axis: landing"), G.LandingFromLedgeCm, 115.0, 1e-9);
	return true;
}

ROUTE_TRAVERSAL_CLIPS_TEST(FRouteTraversalClipsBackWindowGeometryTest, "Geometry.BackWindowAnchor")
bool FRouteTraversalClipsBackWindowGeometryTest::RunTest(const FString&)
{
	// 2026-10-14 (the sc_02 sh002 hurdle): a clip whose LAST pinned window before the stop is a BackLedge / BackFloor is measured from
	// that window's warp point (the bake warps it onto the real back ledge / floor); everything else keeps the front-ledge measure.
	using EAnchor = TheatreRouteCrossing::FTraversalClipGeometry::ELandingAnchor;
	TheatreBeatClips::FTraversalClipEntry Entry;
	Entry.ObjectPath = TEXT("/Mount/Hurdle/Hurdle_walk.Hurdle_walk");
	TheatreBeatClips::FTraversalFacts Facts;
	Facts.RootAtStartCs = FVector(0, 0, 0);
	Facts.AttachAtFrontLedgeEndCs = FVector(3, 95, 100);
	Facts.RootAtStopCs = FVector(0, 210, 0);
	Facts.ApproachDirLocal = FVector(0, 1, 0);
	Facts.FrontLedgeEndSeconds = 0.9;
	Facts.StopSeconds = 1.6;

	TheatreRouteCrossing::FTraversalClipGeometry G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	TestTrue(TEXT("no back window: the front ledge"), G.LandingAnchor == EAnchor::FrontLedge);
	TestEqual(TEXT("no back window: landing 115 past the front ledge, as before"), G.LandingFromLedgeCm, 115.0, 1e-9);

	Facts.BackWindowTarget = TheatreRouteMontage::BackFloorName();
	Facts.BackWindowEndSeconds = 1.3;
	Facts.WarpPointAtBackEndCs = FVector(-2, 180, 0);
	Facts.BackFloorBeyondCm = 12.0;
	Facts.bBackWindowModelled = false;
	G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	TestTrue(TEXT("a back window the planner could not measure: still the front ledge"), G.LandingAnchor == EAnchor::FrontLedge);

	Facts.bBackWindowModelled = true;
	G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	TestTrue(TEXT("BackFloor window: anchored on the back floor"), G.LandingAnchor == EAnchor::BackFloor);
	TestEqual(TEXT("after the window: 30 cm along the walk-in (the sideways 2 cm ignored)"), G.LandingFromAnchorCm, 30.0, 1e-9);
	TestEqual(TEXT("the BackFloor distance carried"), G.BackFloorBeyondCm, 12.0, 1e-9);
	TestEqual(TEXT("the authored front-ledge distance still reported"), G.LandingFromLedgeCm, 115.0, 1e-9);
	TestEqual(TEXT("the take-off is the front ledge's, unchanged"), G.TakeOffToLedgeCm, 95.0, 1e-9);

	Facts.BackWindowTarget = TheatreRouteMontage::BackLedgeName();
	G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	TestTrue(TEXT("BackLedge window: anchored on the back ledge"), G.LandingAnchor == EAnchor::BackLedge);
	TestEqual(TEXT("BackLedge window: no BackFloor distance"), G.BackFloorBeyondCm, 0.0, 1e-9);
	return true;
}

ROUTE_TRAVERSAL_CLIPS_TEST(FRouteTraversalClipsHurdleFactsTest, "HurdleClipFacts")
bool FRouteTraversalClipsHurdleFactsTest::RunTest(const FString&)
{
	// The never-spiked hurdle the sc_02 sh002 course played (2026-10-14): prints its warp windows and both landing measures, so the
	// planner's new back-window landing can be read against the bake's hand-back (TRAVERSAL ... PLAYED) without a bake. Asset test.
	const TCHAR* Path = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Hurdle/AM_M_Neutral_Traversal_Hurdle_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Hurdle_1_0_walk_F_Rfoot");
	TheatreBeatClips::FTraversalFacts Facts;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("facts read (%s)"), *Error), TheatreBeatClips::ReadTraversalFacts(Path, TheatreRouteCrossing::ETraversalClass::Hurdle, Facts, Error)))
	{
		return false;
	}
	FString Windows;
	for (const TheatreBeatClips::FTraversalWarpWindow& W : Facts.Windows)
	{
		Windows += FString::Printf(TEXT(" %s[%.4f..%.4f]"), *W.Target.ToString(), W.StartSeconds, W.EndSeconds);
	}
	TheatreBeatClips::FTraversalClipEntry Entry;
	Entry.ObjectPath = Path;
	const TheatreRouteCrossing::FTraversalClipGeometry G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
	AddInfo(FString::Printf(TEXT("hurdle: windows%s | stop %.4f s (%s) | root Z at the stop %+.2f cm vs its start | back window %s ending %.4f s, modelled %d%s | front-ledge landing %.2f cm, anchor %d, after the anchor %.2f cm, BackFloor distance %.2f cm -> over a 60 cm box it lands %.2f cm past the front ledge"),
		*Windows, Facts.StopSeconds, *Facts.StopRule, Facts.RootAtStopCs.Z - Facts.RootAtStartCs.Z, *Facts.BackWindowTarget.ToString(),
		Facts.BackWindowEndSeconds, Facts.bBackWindowModelled ? 1 : 0, Facts.BackWindowNote.IsEmpty() ? TEXT("") : *(TEXT(" (") + Facts.BackWindowNote + TEXT(")")),
		G.LandingFromLedgeCm, static_cast<int32>(G.LandingAnchor), G.LandingFromAnchorCm, G.BackFloorBeyondCm,
		G.LandingAnchor == TheatreRouteCrossing::FTraversalClipGeometry::ELandingAnchor::BackFloor ? 60.0 + G.BackFloorBeyondCm + G.LandingFromAnchorCm
			: (G.LandingAnchor == TheatreRouteCrossing::FTraversalClipGeometry::ELandingAnchor::BackLedge ? 60.0 + G.LandingFromAnchorCm : G.LandingFromLedgeCm)));
	return true;
}

ROUTE_TRAVERSAL_CLIPS_TEST(FRouteTraversalClipsSpikeFactsTest, "SpikeClipFacts")
bool FRouteTraversalClipsSpikeFactsTest::RunTest(const FString&)
{
	// The clips the spikes PASSED with (TheatreMontageSpike.cpp GClimbClips / GVaultClips): 1 m mantle walk, 2.5 m climb walk, the walk vault.
	// Spike = the numbers the montage spike logged for the same clip on the same skeleton ("VAULT AUTHORED" / "CLIMB AUTHORED":
	// 'attach' z / fwd over the pos-0 floor along the walk-in, TheatreEditor.log 2026-10-13 10:15-10:16); < 0 = no spike number.
	struct FCase { const TCHAR* Path; TheatreRouteCrossing::ETraversalClass Class; double SpikeAttachFwdCm; double SpikeAttachZCm; };
	const FCase Cases[] = {
		{ TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Mantle/AM_M_Neutral_Traversal_Mantle_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Mantle_1_0_walk_F_Rfoot"), TheatreRouteCrossing::ETraversalClass::Mantle, 266.46, 100.00 },
		{ TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Climb/AM_M_Neutral_Traversal_Climb_Start_2_5_walk_F_Rfoot.AM_M_Neutral_Traversal_Climb_Start_2_5_walk_F_Rfoot"), TheatreRouteCrossing::ETraversalClass::Climb, -1.0, -1.0 },
		{ TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Vault/AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot"), TheatreRouteCrossing::ETraversalClass::Vault, 225.80, 100.00 },
	};
	// The spike prints 2 decimals; 0.05 cm covers its rounding.
	constexpr double SpikeTolCm = 0.05;
	for (const FCase& C : Cases)
	{
		TheatreBeatClips::FTraversalFacts Facts;
		FString Error;
		const bool bOk = TheatreBeatClips::ReadTraversalFacts(C.Path, C.Class, Facts, Error);
		if (!TestTrue(FString::Printf(TEXT("%s: facts read (%s)"), C.Path, *Error), bOk))
		{
			continue;
		}
		TheatreBeatClips::FTraversalClipEntry Entry;
		Entry.ObjectPath = C.Path;
		Entry.MaxHeightCm = 1.0;
		const TheatreRouteCrossing::FTraversalClipGeometry G = TheatreBeatClips::MakeTraversalGeometry(Facts, Entry);
		AddInfo(FString::Printf(TEXT("%s [%s]: FrontLedge window end %.4f s, stop %.4f s (%s), take-off %.1f cm before the ledge, lands %.1f cm past it, authored ledge %.1f cm | %s"),
			C.Path, TheatreRouteCrossing::TraversalClassName(C.Class), Facts.FrontLedgeEndSeconds, Facts.StopSeconds, *Facts.StopRule,
			G.TakeOffToLedgeCm, G.LandingFromLedgeCm, G.AuthoredLedgeHeightCm, *TheatreBeatClips::DescribeFacts(Facts.Clip)));
		TestTrue(TEXT("takes off before the ledge"), G.TakeOffToLedgeCm > 0.0);
		TestTrue(TEXT("lands past the ledge"), G.LandingFromLedgeCm > 0.0);
		TestTrue(TEXT("the ledge is above the start"), G.AuthoredLedgeHeightCm > 0.0);
		TestTrue(TEXT("stop after the FrontLedge window"), Facts.StopSeconds >= Facts.FrontLedgeEndSeconds);
		// One source of truth: the stop is the montage player's (ModelTraversalStop); only a vault / hurdle may move it later (touchdown).
		if (TheatreRouteCrossing::EndsOnTop(C.Class))
		{
			TestEqual(TEXT("mantle / climb stop = the montage player's stop"), Facts.StopSeconds, Facts.ModelStopSeconds, 1e-9);
		}
		else
		{
			// 2026-10-14: the stop or the touchdown - the touchdown also when a non-firing stopper window opens airborne before it.
			TestTrue(TEXT("vault / hurdle stop = the montage player's stop or the touchdown"),
				Facts.StopSeconds == Facts.ModelStopSeconds || Facts.StopSeconds == Facts.TouchdownSeconds);
			TestTrue(TEXT("vault / hurdle never hands back before its touchdown"), Facts.StopSeconds >= Facts.TouchdownSeconds);
		}
		if (C.SpikeAttachFwdCm >= 0.0)
		{
			TestEqual(TEXT("take-off to the ledge = the spike's 'attach' fwd"), G.TakeOffToLedgeCm, C.SpikeAttachFwdCm, SpikeTolCm);
			TestEqual(TEXT("authored ledge = the spike's 'attach' z"), G.AuthoredLedgeHeightCm, C.SpikeAttachZCm, SpikeTolCm);
		}
	}
	return true;
}

#undef ROUTE_TRAVERSAL_CLIPS_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
