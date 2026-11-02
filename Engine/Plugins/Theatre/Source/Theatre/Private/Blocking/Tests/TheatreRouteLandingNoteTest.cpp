// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteLandingNote.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the amber "lands 2.5 m past m008" line on a STOP / GOAL card (doc 94 slice S7, lead 2026-10-23): only a used traversal whose
 *  landing IS a STOP / GOAL's arrival, and only when it lands more than 50 cm from the authored mark. Pure: the tray feeds it the solve
 *  preview's numbers. No world, no Python.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Route.LandingNote, or
 *       -ExecCmds="Automation RunTests Theatre.Route.LandingNote; Quit"
 */

namespace
{
	TheatreRouteLandingNote::FInput LandingNoteInput(const TCHAR* Kind, double OffCm, TOptional<double> PastCm)
	{
		TheatreRouteLandingNote::FInput In;
		In.MarkName = TEXT("m008");
		In.MarkKind = Kind;
		In.bUsed = true;
		In.bLandingIsArrival = true;
		In.OffMarkCm = OffCm;
		In.PastMarkCm = PastCm;
		return In;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreRouteLandingNoteDescribeTest, "Theatre.Route.LandingNote.Describe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreRouteLandingNoteDescribeTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatreRouteLandingNote;

	// The lead's own case: 252 cm past a STOP.
	TestEqual(TEXT("252 cm past a STOP"), Describe(LandingNoteInput(TEXT("STOP"), 252.0, 252.0)),
		FString(TEXT("lands 2.5 m past m008 - set the leg into it to walk, or move the mark")));
	TestEqual(TEXT("... and a GOAL says the same"), Describe(LandingNoteInput(TEXT("GOAL"), 252.0, 252.0)),
		FString(TEXT("lands 2.5 m past m008 - set the leg into it to walk, or move the mark")));

	// Past only counts when the landing is on the far side by (about) the whole distance; a sideways drift reads "from".
	TestTrue(TEXT("a sideways landing says 'from'"), Describe(LandingNoteInput(TEXT("STOP"), 252.0, 40.0)).StartsWith(TEXT("lands 2.5 m from m008")));
	TestTrue(TEXT("an unknown 'past' says 'from'"), Describe(LandingNoteInput(TEXT("STOP"), 252.0, TOptional<double>())).StartsWith(TEXT("lands 2.5 m from m008")));

	// The threshold: more than 50 cm, strictly.
	TestEqual(TEXT("the named constant is the lead's ~50 cm"), GMinOffMarkCm, 50.0);
	TestTrue(TEXT("exactly 50 cm is quiet"), Describe(LandingNoteInput(TEXT("STOP"), 50.0, 50.0)).IsEmpty());
	TestTrue(TEXT("a few cm is quiet"), Describe(LandingNoteInput(TEXT("STOP"), 3.0, 3.0)).IsEmpty());
	TestFalse(TEXT("51 cm speaks"), Describe(LandingNoteInput(TEXT("STOP"), 51.0, 51.0)).IsEmpty());

	// Only the marks a character ARRIVES at.
	TestTrue(TEXT("a pass-through mark has no arrival to carry"), Describe(LandingNoteInput(TEXT("PASS"), 252.0, 252.0)).IsEmpty());
	TestTrue(TEXT("a goal walked through has none either"), Describe(LandingNoteInput(TEXT("GOAL_PASS"), 252.0, 252.0)).IsEmpty());
	TestTrue(TEXT("START has none"), Describe(LandingNoteInput(TEXT("START"), 252.0, 252.0)).IsEmpty());
	TestTrue(TEXT("STOP / GOAL are the arrival marks"), IsArrivalMark(TEXT("STOP")) && IsArrivalMark(TEXT("GOAL")) && !IsArrivalMark(TEXT("")));

	// Only a traversal that is used, whose landing IS the arrival, with a known distance.
	FInput NotUsed = LandingNoteInput(TEXT("STOP"), 252.0, 252.0);
	NotUsed.bUsed = false;
	TestTrue(TEXT("an ignored traversal says nothing"), Describe(NotUsed).IsEmpty());
	FInput WalksOn = LandingNoteInput(TEXT("STOP"), 252.0, 252.0);
	WalksOn.bLandingIsArrival = false;
	TestTrue(TEXT("a landing short of the mark walks on to it: nothing to warn"), Describe(WalksOn).IsEmpty());
	FInput Unknown = LandingNoteInput(TEXT("STOP"), 252.0, 252.0);
	Unknown.OffMarkCm.Reset();
	TestTrue(TEXT("no distance in the preview: nothing guessed"), Describe(Unknown).IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
