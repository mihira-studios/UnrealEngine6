// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteClearance.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE close-approach rule behind choreoGRAPH's clearance warnings (doc 94 slice S7, lead 2026-10-23): one warning per
 *  close stretch at its closest frame, the shot range only, the threshold setting (68 cm default, 0 = off), a take never paired with
 *  itself or another take of the same character, and the words / "which leg" lookup the cards use. No world, no Python.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.Clearance, or
 *       -ExecCmds="Automation RunTests Theatre.Route.Clearance; Quit"
 */

namespace
{
	using namespace TheatreRouteClearance;

	/** A track that holds Rest at every frame of [First, Last] except [CloseFirst, CloseLast], where it is at Close. */
	FTrack ClearanceTrack(const TCHAR* Character, const TCHAR* Take, int32 First, int32 Last, const FVector& Rest, const FVector& Close = FVector::ZeroVector,
		int32 CloseFirst = 0, int32 CloseLast = -1)
	{
		FTrack T;
		T.CharacterPath = Character;
		T.TakePath = Take;
		T.FirstFrame = First;
		for (int32 F = First; F <= Last; ++F)
		{
			T.Locations.Add((F >= CloseFirst && F <= CloseLast) ? Close : Rest);
		}
		return T;
	}

	FSettings ClearanceSettings(int32 ShotStart, int32 ShotEnd, double ThresholdCm = GDefaultWarnCm)
	{
		FSettings S;
		S.ShotStartFrame = ShotStart;
		S.ShotEndFrame = ShotEnd;
		S.ThresholdCm = ThresholdCm;
		S.Fps = 24.0;
		return S;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteClearanceEpisodesTest, "Theatre.Route.Clearance.Episodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteClearanceEpisodesTest::RunTest(const FString& /*Parameters*/)
{
	// A stands still at the origin; B walks past it along x (20 cm a frame, 30 cm to the side) and comes back: two passes.
	FTrack A = ClearanceTrack(TEXT("/world/s/chr/a"), TEXT("/t/a"), 1001, 1041, FVector::ZeroVector);
	FTrack B;
	B.CharacterPath = TEXT("/world/s/chr/b");
	B.TakePath = TEXT("/t/b");
	B.FirstFrame = 1001;
	for (int32 I = 0; I <= 40; ++I)
	{
		const double X = I <= 20 ? -200.0 + 20.0 * I : 200.0 - 20.0 * (I - 20);
		B.Locations.Add(FVector(X, 30.0, 0.0));
	}
	const TArray<FTrack> Tracks = { A, B };
	const TArray<FEpisode> Episodes = ComputeEpisodes(Tracks, ClearanceSettings(1001, 1041));

	TestEqual(TEXT("two passes = two warnings, not one per frame"), Episodes.Num(), 2);
	if (Episodes.Num() == 2)
	{
		// |x| < sqrt(68^2 - 30^2) = 61 cm: x = -60..60 is 7 frames per pass.
		TestEqual(TEXT("first stretch starts 3 frames before the closest"), Episodes[0].FirstFrame, 1001 + 10 - 3);
		TestEqual(TEXT("first stretch ends 3 frames after the closest"), Episodes[0].LastFrame, 1001 + 10 + 3);
		TestEqual(TEXT("reported at its closest frame"), Episodes[0].Frame, 1001 + 10);
		TestEqual(TEXT("closest distance is the side-step"), Episodes[0].ClosestCm, 30.0, 1e-6);
		TestEqual(TEXT("seconds from the shot's first frame"), Episodes[0].TimeSeconds, 10.0 / 24.0, 1e-9);
		TestTrue(TEXT("both positions at that frame"), Episodes[0].LocationA.Equals(FVector::ZeroVector) && Episodes[0].LocationB.Equals(FVector(0.0, 30.0, 0.0)));
		TestEqual(TEXT("second pass is its own warning"), Episodes[1].Frame, 1001 + 30);
		TestTrue(TEXT("in time order"), Episodes[0].Frame < Episodes[1].Frame);
		TestEqual(TEXT("pair is named A then B"), Episodes[0].PrimA, FString(TEXT("/world/s/chr/a")));
		TestEqual(TEXT("... and B"), Episodes[0].PrimB, FString(TEXT("/world/s/chr/b")));
	}

	// A plateau of equal distances is ONE stretch reported at its EARLIEST closest frame.
	const TArray<FTrack> Plateau = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 1001, 1020, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 1001, 1020, FVector(500.0, 0.0, 0.0), FVector(30.0, 0.0, 0.0), 1005, 1010) };
	const TArray<FEpisode> PlateauEpisodes = ComputeEpisodes(Plateau, ClearanceSettings(1001, 1020));
	TestEqual(TEXT("a plateau is one warning"), PlateauEpisodes.Num(), 1);
	if (PlateauEpisodes.Num() == 1)
	{
		TestEqual(TEXT("... at its earliest closest frame"), PlateauEpisodes[0].Frame, 1005);
		TestEqual(TEXT("... spanning the whole plateau"), PlateauEpisodes[0].LastFrame, 1010);
	}

	// A stretch still open at the shot's last frame is emitted, not lost.
	const TArray<FTrack> Open = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 1001, 1020, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 1001, 1020, FVector(500.0, 0.0, 0.0), FVector(30.0, 0.0, 0.0), 1018, 1020) };
	TestEqual(TEXT("a stretch open at the end is emitted"), ComputeEpisodes(Open, ClearanceSettings(1001, 1020)).Num(), 1);

	// Height is ignored (2D): one character on a balcony above the other still reads as close.
	const TArray<FTrack> Stacked = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 1001, 1010, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 1001, 1010, FVector(10.0, 0.0, 400.0)) };
	TestEqual(TEXT("2D centre distance"), ComputeEpisodes(Stacked, ClearanceSettings(1001, 1010)).Num(), 1);

	// Far apart: nothing.
	const TArray<FTrack> Far = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 1001, 1010, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 1001, 1010, FVector(500.0, 0.0, 0.0)) };
	TestEqual(TEXT("far apart is quiet"), ComputeEpisodes(Far, ClearanceSettings(1001, 1010)).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteClearanceShotRangeOnlyTest, "Theatre.Route.Clearance.ShotRangeOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteClearanceShotRangeOnlyTest::RunTest(const FString& /*Parameters*/)
{
	// Both takes store 880..1200 (5 s of pre-roll before the shot, post-roll after it); the shot is 1001..1100.
	const FVector Rest(1000.0, 0.0, 0.0);
	const FVector Close(30.0, 0.0, 0.0);

	// Close only in the pre-roll and again in the post-roll: not on screen, no warning.
	const TArray<FTrack> OffScreen = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 880, 1200, FVector::ZeroVector),
		[&]() { FTrack T = ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 880, 1200, Rest, Close, 900, 930); for (int32 F = 1150; F <= 1160; ++F) { T.Locations[F - 880] = Close; } return T; }() };
	TestEqual(TEXT("pre-roll and post-roll closeness is not reported"), ComputeEpisodes(OffScreen, ClearanceSettings(1001, 1100)).Num(), 0);

	// Close from before the shot into it: reported, clipped to the shot - the stretch begins at the shot's first frame and the closest
	// frame is a shot frame.
	const TArray<FTrack> Straddle = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 880, 1200, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 880, 1200, Rest, Close, 990, 1010) };
	const TArray<FEpisode> Clipped = ComputeEpisodes(Straddle, ClearanceSettings(1001, 1100));
	TestEqual(TEXT("a stretch that reaches into the shot is reported once"), Clipped.Num(), 1);
	if (Clipped.Num() == 1)
	{
		TestEqual(TEXT("... starting at the shot's first frame"), Clipped[0].FirstFrame, 1001);
		TestEqual(TEXT("... ending where the closeness ends"), Clipped[0].LastFrame, 1010);
		TestTrue(TEXT("... reported at a frame inside the shot"), Clipped[0].Frame >= 1001 && Clipped[0].Frame <= 1100);
		TestTrue(TEXT("... with non-negative seconds"), Clipped[0].TimeSeconds >= 0.0);
	}

	// A take that stores only part of the shot (cut off): nothing is held or invented past its last frame.
	const TArray<FTrack> Short = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 880, 1050, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 880, 1200, Close) };
	const TArray<FEpisode> ShortEpisodes = ComputeEpisodes(Short, ClearanceSettings(1001, 1100));
	TestEqual(TEXT("one stretch, stopping at the shorter take's last frame"), ShortEpisodes.Num(), 1);
	if (ShortEpisodes.Num() == 1)
	{
		TestEqual(TEXT("... which ends at its last stored frame"), ShortEpisodes[0].LastFrame, 1050);
	}

	// A degenerate shot range gives nothing.
	TestEqual(TEXT("end before start"), ComputeEpisodes(Short, ClearanceSettings(1100, 1001)).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteClearanceThresholdSettingTest, "Theatre.Route.Clearance.ThresholdSetting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteClearanceThresholdSettingTest::RunTest(const FString& /*Parameters*/)
{
	TestEqual(TEXT("the default is capsules touching: 2 x 34 cm"), GDefaultWarnCm, 68.0);

	const TArray<FTrack> At100 = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 1001, 1010, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 1001, 1010, FVector(100.0, 0.0, 0.0)) };
	TestEqual(TEXT("100 cm apart is clear at the default 68"), ComputeEpisodes(At100, ClearanceSettings(1001, 1010)).Num(), 0);
	TestEqual(TEXT("... but too close at 136 (the setting is honoured)"), ComputeEpisodes(At100, ClearanceSettings(1001, 1010, 136.0)).Num(), 1);
	TestEqual(TEXT("... and clear again at 100 exactly (strictly below)"), ComputeEpisodes(At100, ClearanceSettings(1001, 1010, 100.0)).Num(), 0);

	const TArray<FTrack> Touching = { ClearanceTrack(TEXT("/c/a"), TEXT("/t/a"), 1001, 1010, FVector::ZeroVector),
		ClearanceTrack(TEXT("/c/b"), TEXT("/t/b"), 1001, 1010, FVector(67.0, 0.0, 0.0)) };
	TestEqual(TEXT("67 cm is inside the default"), ComputeEpisodes(Touching, ClearanceSettings(1001, 1010)).Num(), 1);
	TestEqual(TEXT("a threshold of 0 switches it off"), ComputeEpisodes(Touching, ClearanceSettings(1001, 1010, 0.0)).Num(), 0);
	TestEqual(TEXT("a negative threshold switches it off"), ComputeEpisodes(Touching, ClearanceSettings(1001, 1010, -1.0)).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteClearanceSameCharacterNeverPairedTest, "Theatre.Route.Clearance.SameCharacterNeverPaired",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteClearanceSameCharacterNeverPairedTest::RunTest(const FString& /*Parameters*/)
{
	// Two takes of ONE character in the same place never play together: no warning between them.
	const FTrack A1 = ClearanceTrack(TEXT("/world/s/chr/a"), TEXT("/t/a1"), 1001, 1010, FVector::ZeroVector);
	const FTrack A2 = ClearanceTrack(TEXT("/world/s/chr/a"), TEXT("/t/a2"), 1001, 1010, FVector::ZeroVector);
	TestEqual(TEXT("alternates of the same character are not paired"), ComputeEpisodes({ A1, A2 }, ClearanceSettings(1001, 1010)).Num(), 0);
	// A take is not paired with itself either.
	TestEqual(TEXT("a lone track has nobody to be close to"), ComputeEpisodes({ A1 }, ClearanceSettings(1001, 1010)).Num(), 0);

	// A different character near them pairs with each take of A (two pairs), never A1 with A2.
	const FTrack C = ClearanceTrack(TEXT("/world/s/chr/c"), TEXT("/t/c"), 1001, 1010, FVector(20.0, 0.0, 0.0));
	const TArray<FEpisode> Episodes = ComputeEpisodes({ A1, A2, C }, ClearanceSettings(1001, 1010));
	TestEqual(TEXT("each take of A meets C once"), Episodes.Num(), 2);
	for (const FEpisode& E : Episodes)
	{
		TestTrue(TEXT("never A with A"), E.PrimA != E.PrimB);
		TestTrue(TEXT("C is one side of every pair"), E.PrimA == C.CharacterPath || E.PrimB == C.CharacterPath);
	}

	// Empty tracks are ignored.
	TestEqual(TEXT("an empty track is ignored"), ComputeEpisodes({ A1, FTrack() }, ClearanceSettings(1001, 1010)).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteClearanceWordsTest, "Theatre.Route.Clearance.MarkSpanAndWords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteClearanceWordsTest::RunTest(const FString& /*Parameters*/)
{
	auto Mark = [](const TCHAR* Name, TOptional<double> Arrive, TOptional<double> Leave)
	{
		FMarkTime M;
		M.Name = Name;
		M.ArriveSeconds = Arrive;
		M.LeaveSeconds = Leave;
		return M;
	};
	// m000 START leaves at 0.5; m001 arrives 2, leaves 2 (pass); m002 arrives 4, holds to 6; m003 (goal) arrives 8.
	const TArray<FMarkTime> Marks = { Mark(TEXT("m000"), 0.0, 0.5), Mark(TEXT("m001"), 2.0, 2.0), Mark(TEXT("m002"), 4.0, 6.0), Mark(TEXT("m003"), 8.0, TOptional<double>()) };

	FMarkSpan Span = ResolveMarkSpan(Marks, 0.2);
	TestTrue(TEXT("still on START"), Span.IsAtMark() && Span.From == 0);
	Span = ResolveMarkSpan(Marks, 1.0);
	TestTrue(TEXT("between START and m001"), Span.From == 0 && Span.To == 1);
	Span = ResolveMarkSpan(Marks, 3.4);
	TestTrue(TEXT("between m001 and m002: m004 -> m005 style"), Span.From == 1 && Span.To == 2);
	Span = ResolveMarkSpan(Marks, 5.0);
	TestTrue(TEXT("holding on m002"), Span.IsAtMark() && Span.From == 2);
	Span = ResolveMarkSpan(Marks, 7.0);
	TestTrue(TEXT("between m002 and m003"), Span.From == 2 && Span.To == 3);
	Span = ResolveMarkSpan(Marks, 20.0);
	TestTrue(TEXT("after the last mark: standing on it"), Span.IsAtMark() && Span.From == 3);

	// No predicted times (no solve preview yet): unknown, never guessed.
	const TArray<FMarkTime> NoTimes = { Mark(TEXT("m000"), TOptional<double>(), TOptional<double>()), Mark(TEXT("m001"), TOptional<double>(), TOptional<double>()) };
	TestFalse(TEXT("no times -> unknown"), ResolveMarkSpan(NoTimes, 3.0).IsKnown());
	TestFalse(TEXT("no marks -> unknown"), ResolveMarkSpan(TArray<FMarkTime>(), 3.0).IsKnown());

	// The words.
	FEpisode E;
	E.ClosestCm = 51.2;
	E.TimeSeconds = 3.4;
	TestEqual(TEXT("between two marks"), DescribeForCharacter(E, TEXT("Manny2"), ResolveMarkSpan(Marks, 3.4), Marks),
		FString(TEXT("comes within 52 cm of Manny2 at 3.4 s (m001 -> m002)")));
	TestEqual(TEXT("on a mark"), DescribeForCharacter(E, TEXT("Manny2"), ResolveMarkSpan(Marks, 5.0), Marks),
		FString(TEXT("comes within 52 cm of Manny2 at 3.4 s (at m002)")));
	TestEqual(TEXT("leg unknown: no bracket"), DescribeForCharacter(E, TEXT("Manny2"), FMarkSpan(), Marks),
		FString(TEXT("comes within 52 cm of Manny2 at 3.4 s")));
	E.ClosestCm = 52.0;
	TestTrue(TEXT("a whole number of cm is not bumped up"), DescribeForCharacter(E, TEXT("M"), FMarkSpan(), Marks).Contains(TEXT("within 52 cm")));
	TestEqual(TEXT("the batch summary line"), DescribePair(E, TEXT("Manny1"), TEXT("Manny2")), FString(TEXT("Manny1 and Manny2 come within 52 cm at 3.4 s")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
