// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Animation/AnimMontage.h"
#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreRouteTiming.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 84: the beat clip list and the ONE clip resolver the preview and the Route bake share (TheatreBeatClips).
 *  Theatre.Route.Clips.List.* / .Select.* are pure (no asset). Theatre.Route.Clips.Content loads the SHIPPED list's clips (the lead's
 *  content call): every clip must load and make a playable montage; the facts are printed, and the default must resolve for a beat.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Clips; Quit"
 */

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob, and a using-directive there would leak into other tests.
	const TCHAR* GTwoClips = TEXT(R"json({"schemaVersion": 1, "notes": "test",
		"beats": {"lookAround": {"clips": ["/Mount/Idle/Break_A.Break_A", "/Mount/Idle/Break_B.Break_B"]}}})json");
}

#define ROUTE_CLIPS_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Clips." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

ROUTE_CLIPS_TEST(FRouteClipsListParseTest, "List.Parse")
bool FRouteClipsListParseTest::RunTest(const FString&)
{
	TheatreBeatClips::FClipList List;
	FString Error;
	TestTrue(TEXT("parses"), TheatreBeatClips::ParseClipList(GTwoClips, TEXT("t.json"), List, Error));
	const TArray<FString>* Clips = List.ClipsByKind.Find(TEXT("lookAround"));
	if (TestNotNull(TEXT("lookAround listed"), Clips))
	{
		TestEqual(TEXT("two clips, in order"), Clips->Num(), 2);
		TestEqual(TEXT("first"), (*Clips)[0], FString(TEXT("/Mount/Idle/Break_A.Break_A")));
	}
	auto Refuses = [this](const TCHAR* Label, const TCHAR* Json, const TCHAR* MustContain)
	{
		TheatreBeatClips::FClipList L;
		FString E;
		TestFalse(FString::Printf(TEXT("%s: refused"), Label), TheatreBeatClips::ParseClipList(Json, TEXT("t.json"), L, E));
		TestTrue(FString::Printf(TEXT("%s: '%s' contains '%s'"), Label, *E, MustContain), E.Contains(MustContain));
		TestEqual(FString::Printf(TEXT("%s: never a partial list"), Label), L.ClipsByKind.Num(), 0);
	};
	Refuses(TEXT("not json"), TEXT("nope"), TEXT("not a JSON object"));
	Refuses(TEXT("wrong version"), TEXT(R"({"schemaVersion": 2, "beats": {}})"), TEXT("schemaVersion"));
	Refuses(TEXT("unknown key"), TEXT(R"({"schemaVersion": 1, "beats": {}, "extra": 1})"), TEXT("unknown top-level key"));
	Refuses(TEXT("empty clips"), TEXT(R"({"schemaVersion": 1, "beats": {"lookAround": {"clips": []}}})"), TEXT("non-empty"));
	Refuses(TEXT("not a path"), TEXT(R"({"schemaVersion": 1, "beats": {"lookAround": {"clips": ["Break_A"]}}})"), TEXT("starting with '/'"));
	Refuses(TEXT("duplicate"), TEXT(R"({"schemaVersion": 1, "beats": {"lookAround": {"clips": ["/A.A", "/a.a"]}}})"), TEXT("twice"));
	Refuses(TEXT("unknown kind key"), TEXT(R"({"schemaVersion": 1, "beats": {"lookAround": {"clips": ["/A.A"], "x": 1}}})"), TEXT("clips only"));
	Refuses(TEXT("pairs not an object"), TEXT(R"({"schemaVersion": 1, "beats": {}, "pairs": []})"), TEXT("'pairs' must be an object"));
	{
		// Doc 95: the lead's "pairs" section rides in the same file; the beat list still parses, unchanged by it.
		TheatreBeatClips::FClipList WithPairs;
		FString E;
		TestTrue(TEXT("a pairs section does not break the beat list"), TheatreBeatClips::ParseClipList(TEXT(R"json({"schemaVersion": 1,
			"beats": {"lookAround": {"clips": ["/Mount/Idle/Break_A.Break_A"]}}, "pairs": {"takedown": [{"id": "x"}]}})json"), TEXT("t.json"), WithPairs, E));
		TestEqual(TEXT("beats intact beside pairs"), WithPairs.ClipsByKind.Num(), 1);
	}
	return true;
}

ROUTE_CLIPS_TEST(FRouteClipsSelectTest, "Select.VariantOverridesDefault")
bool FRouteClipsSelectTest::RunTest(const FString&)
{
	TheatreBeatClips::FClipList List;
	FString Error;
	if (!TestTrue(TEXT("parses"), TheatreBeatClips::ParseClipList(GTwoClips, TEXT("beat_clips.json"), List, Error)))
	{
		return false;
	}
	FString Path, How, Why;
	// No variant: the FIRST listed clip (deterministic).
	TestTrue(TEXT("default"), TheatreBeatClips::SelectClip(List, TEXT("lookAround"), FString(), Path, How, Why));
	TestEqual(TEXT("default = first"), Path, FString(TEXT("/Mount/Idle/Break_A.Break_A")));
	TestTrue(TEXT("default says so"), How.Contains(TEXT("default")));
	// A variant naming a listed clip by its asset name (case-insensitive).
	TestTrue(TEXT("by name"), TheatreBeatClips::SelectClip(List, TEXT("lookAround"), TEXT("break_b"), Path, How, Why));
	TestEqual(TEXT("by name = B"), Path, FString(TEXT("/Mount/Idle/Break_B.Break_B")));
	// A variant that is an object path: taken as is, listed or not.
	TestTrue(TEXT("by path"), TheatreBeatClips::SelectClip(List, TEXT("lookAround"), TEXT("/Other/Clip.Clip"), Path, How, Why));
	TestEqual(TEXT("by path"), Path, FString(TEXT("/Other/Clip.Clip")));
	// A variant that names nothing: refused - never the default in its place.
	TestFalse(TEXT("unknown name refused"), TheatreBeatClips::SelectClip(List, TEXT("lookAround"), TEXT("Break_Z"), Path, How, Why));
	TestTrue(TEXT("unknown name: says why"), Why.Contains(TEXT("names none")));
	TestTrue(TEXT("unknown name: no path"), Path.IsEmpty());
	// A kind with no list: refused without a variant path; a variant path still works.
	TestFalse(TEXT("sitOn, no list, no variant"), TheatreBeatClips::SelectClip(List, TEXT("sitOn"), FString(), Path, How, Why));
	TestTrue(TEXT("sitOn: says no list"), Why.Contains(TEXT("lists no sitOn clips")));
	TestTrue(TEXT("sitOn, variant path"), TheatreBeatClips::SelectClip(List, TEXT("sitOn"), TEXT("/Bench/Into.Into"), Path, How, Why));
	return true;
}

ROUTE_CLIPS_TEST(FRouteClipsContentTest, "Content.ShippedListPlays")
bool FRouteClipsContentTest::RunTest(const FString&)
{
	TheatreBeatClips::FClipList List;
	FString Error;
	const bool bListLoaded = TheatreBeatClips::LoadClipList(List, Error);
	if (!TestTrue(FString::Printf(TEXT("the shipped list loads (%s)"), *Error), bListLoaded))
	{
		return false;
	}
	const TArray<FString>* Clips = List.ClipsByKind.Find(TEXT("lookAround"));
	if (!TestNotNull(TEXT("lists lookAround clips"), Clips))
	{
		return false;
	}
	for (const FString& Path : *Clips)
	{
		TStrongObjectPtr<UAnimMontage> Montage;
		TheatreBeatClips::FClipFacts Facts;
		FString LoadError;
		const bool bLoaded = TheatreBeatClips::LoadPlayable(Path, Montage, Facts, LoadError);
		TestTrue(FString::Printf(TEXT("%s loads as a playable montage (%s)"), *Path, *LoadError), bLoaded);
		if (bLoaded)
		{
			FString WhyNot;
			const bool bOverlay = TheatreBeatClips::CheckOverlayPlayable(Facts, WhyNot);
			// Information for the lead's content call, not a gate: a clip that moves its root is refused at bake time anyway.
			AddInfo(FString::Printf(TEXT("%s %s%s"), bOverlay ? TEXT("PLAYABLE") : TEXT("REFUSED"), *TheatreBeatClips::DescribeFacts(Facts),
				bOverlay ? TEXT("") : *FString::Printf(TEXT(" | why: %s"), *WhyNot)));
			TestTrue(FString::Printf(TEXT("%s plays for a positive time"), *Path), Facts.PlaySeconds > 0.0);
		}
	}
	// The default resolves for a beat through THE resolver, or the reason is printed.
	TheatreRouteTiming::FBeatInput Beat;
	Beat.Kind = TEXT("lookAround");
	TheatreRouteTiming::FBeatClip Clip;
	FString WhyNot;
	const bool bResolved = TheatreBeatClips::ResolveBeatClip(Beat, Clip, WhyNot);
	TestTrue(FString::Printf(TEXT("the default look-around clip resolves (%s)"), *WhyNot), bResolved);
	if (bResolved)
	{
		TestEqual(TEXT("the default is the first listed"), Clip.ObjectPath, (*Clips)[0]);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
