// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "../TheatreBlockingCastLayout.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  PURE tests for the tray's layout rules factored out of the mark cards (doc 95 "As built (tray layout + takedown setup)"; lead 2026-10-25:
 *  "the current mark + beat cards are leaking ALL over the place", "i feel our messages there are too verbose"): the one-line short form
 *  of a card sentence, the width elision used to clamp pills / drop-down buttons to the card, and the short "Arrive with" wording.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Blocking.Tray.Layout; Quit"
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreBlockingTrayLayoutTest, "Theatre.Blocking.Tray.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreBlockingTrayLayoutTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreBlockingCast;

	// ---- Shorten ----
	TestEqual(TEXT("short stays"), Shorten(TEXT("keeps up with Manny1: arrives 3.20 s")), FString(TEXT("keeps up with Manny1: arrives 3.20 s")));
	TestEqual(TEXT("first clause"), Shorten(TEXT("0.40 s late at m005 even at a sprint - nothing faster is allowed here")),
		FString(TEXT("0.40 s late at m005 even at a sprint")));
	TestEqual(TEXT("word boundary + dots"), Shorten(TEXT("aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj"), 20), FString(TEXT("aaaa bbbb cccc...")));
	TestEqual(TEXT("one long word is cut"), Shorten(TEXT("abcdefghijklmnopqrstuvwxyz"), 10), FString(TEXT("abcdefg...")));
	TestEqual(TEXT("trailing full stop dropped"), Shorten(TEXT("Done.")), FString(TEXT("Done")));
	TestEqual(TEXT("a two-letter lead-in is not a clause"), Shorten(TEXT("m3: the obstacle is not on the stage any more, pick another one"), 40),
		FString(TEXT("m3: the obstacle is not on the stage...")));
	TestTrue(TEXT("never longer than asked"), Shorten(TEXT("Hero's takedown mark is 14 cm / 6 deg from where Guard's takedown needs him. Press Re-place."), 30).Len() <= 30);

	// ---- ElideToWidth (10 px per character) ----
	{
		auto Measure = [](const FString& S) { return 10.f * S.Len(); };
		TestEqual(TEXT("fits: unchanged"), ElideToWidth(TEXT("Hello world"), 200.f, Measure), FString(TEXT("Hello world")));
		TestEqual(TEXT("elided to fit"), ElideToWidth(TEXT("Hello world"), 60.f, Measure), FString(TEXT("Hel...")));
		TestTrue(TEXT("elided fits"), Measure(ElideToWidth(TEXT("Pass by: vault over a_very_long_obstacle_name (set)"), 150.f, Measure)) <= 150.f);
		TestEqual(TEXT("nothing fits: dots"), ElideToWidth(TEXT("Hello"), 20.f, Measure), FString(TEXT("...")));
		TestEqual(TEXT("empty"), ElideToWidth(FString(), 10.f, Measure), FString());
		TestEqual(TEXT("no space left dangling before the dots"), ElideToWidth(TEXT("ab cdef"), 60.f, Measure), FString(TEXT("ab...")));
	}

	// ---- short "Arrive with" wording ----
	{
		FTheatreRouteSyncView S;
		TestTrue(TEXT("no sync: nothing"), ShortSyncStatus(S).Text.IsEmpty());
		S.bSet = true;
		S.LeaderCharacter = TEXT("Manny1");
		S.LeaderMark = TEXT("m004");
		TestEqual(TEXT("no preview: predicting"), ShortSyncStatus(S).Text, FString(TEXT("predicting...")));
		S.bHasPreview = true;
		S.Status = TEXT("met");
		TestEqual(TEXT("met: with"), ShortSyncStatus(S).Text, FString(TEXT("with Manny1")));
		S.Status = TEXT("late");
		S.LateSeconds = 0.4;
		S.Message = TEXT("0.40 s late at m005 even at a sprint");
		const FSyncStatusLine Late = ShortSyncStatus(S);
		TestTrue(TEXT("late: short, amber"), Late.Text == TEXT("late 0.4 s") && Late.Tone == ESyncTone::Warning);
		S.Status = TEXT("early");
		S.EarlySeconds = 1.1;
		TestEqual(TEXT("early"), ShortSyncStatus(S).Text, FString(TEXT("early 1.1 s")));
		S.Status = TEXT("not_playing");
		TestEqual(TEXT("not playing"), ShortSyncStatus(S).Text, FString(TEXT("Manny1 not playing")));
		S.Problems.Add(TEXT("SYNC_BROKEN: the leader take rt_1234 no longer exists in this shot"));
		const FSyncStatusLine Problem = ShortSyncStatus(S);
		TestTrue(TEXT("stored problem: short, red"), Problem.Text.StartsWith(TEXT("problem: ")) && Problem.Tone == ESyncTone::Problem && Problem.Text.Len() <= 40);
	}
	{
		TArray<FTheatreRouteFollowerView> Followers;
		Followers.Add(FTheatreRouteFollowerView{ TEXT("Manny2"), TEXT("/t2"), TEXT("route a"), TEXT("m003") });
		Followers.Add(FTheatreRouteFollowerView{ TEXT("Manny3"), TEXT("/t3"), TEXT("route a"), TEXT("m003") });
		TestEqual(TEXT("leader side, short"), ShortFollowedByNote(Followers), FString(TEXT("leads Manny2, Manny3")));
		TestTrue(TEXT("none"), ShortFollowedByNote({}).IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
