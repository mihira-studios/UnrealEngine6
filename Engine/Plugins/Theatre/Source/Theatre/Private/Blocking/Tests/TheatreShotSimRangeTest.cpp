// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreShotSimCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE arithmetic of FShotSimRange (B3, doc 76b): no world, no session, no UObject.
 *  The B gate itself (root CSV md5 under the legacy range) is a bake the lead runs; these pin the two things a bake cannot:
 *  the legacy range resolves to exactly the pre-B3 numbers, and the extended range's step / settle / walk-on / cap rules.
 *
 *  Run: Session Frontend -> Automation -> Theatre.GenAnim.ShotSimRange, or
 *       -ExecCmds="Automation RunTests Theatre.GenAnim.ShotSimRange; Quit"
 */

namespace
{
	/** 24 fps x GSubsteps (3): the baker's Dt. */
	constexpr double TestDt = 1.0 / (24.0 * TheatreShotSim::GSubsteps);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreShotSimRangeLegacyTest, "Theatre.GenAnim.ShotSimRange.LegacyIsThePreB3Numbers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreShotSimRangeLegacyTest::RunTest(const FString& /*Parameters*/)
{
	const FShotSimRange Range = FShotSimRange::Legacy();
	const FShotSimRangeSteps Steps = Range.ResolveSteps(TestDt);

	// The exact expression the baker used before B3.
	// int32 on both sides: FMath::RoundToInt(double) is int64 in UE5 (TestEqual(int32, int64) is ambiguous, C2666); the
	// baker always stored this expression into an int32 field, so the narrowing is the pre-B3 behaviour.
	const int32 PreB3PreRollSteps = static_cast<int32>(FMath::Max<int64>(1, FMath::RoundToInt(TheatreShotSim::GPreRollSeconds / TestDt)));
	TestEqual(TEXT("legacy pre-roll steps == the pre-B3 expression"), Steps.PreRollSteps, PreB3PreRollSteps);
	TestEqual(TEXT("legacy has no minimum end"), Steps.MinEndStep, static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("legacy has no extended hard cap"), Steps.HardCapStep, static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("legacy end step is the settle end, undecided"), Range.ResolveEndStep(Steps, INDEX_NONE, false), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("legacy end step is the settle end, settled"), Range.ResolveEndStep(Steps, 301, false), 301);
	TestEqual(TEXT("legacy ignores walk-on (there is no extended settle to exclude it from)"), Range.ResolveEndStep(Steps, 301, true), 301);
	TestFalse(TEXT("legacy never reports the extended cap"), Range.HardCapReached(Steps, 100000));

	FString Error;
	TestTrue(TEXT("legacy validates"), Range.Validate(Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreShotSimRangeExtendedStepsTest, "Theatre.GenAnim.ShotSimRange.ExtendedSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreShotSimRangeExtendedStepsTest::RunTest(const FString& /*Parameters*/)
{
	// A 5 s shot (1001..1121 at 24 fps, the cor sc_02 sh001 case): last = 5 s.
	{
		const FShotSimRange Range = FShotSimRange::Extended(5.0);
		const FShotSimRangeSteps Steps = Range.ResolveSteps(TestDt);
		TestEqual(TEXT("pre-roll 5 s = 360 steps at 72 Hz"), Steps.PreRollSteps, 360);
		TestEqual(TEXT("min end = last + 5 s = 10 s = step 720"), Steps.MinEndStep, 720);
		TestEqual(TEXT("hard cap = last + 15 s = 20 s = step 1440"), Steps.HardCapStep, 1440);
		TestEqual(TEXT("min end is a stage frame"), Steps.MinEndStep % TheatreShotSim::GSubsteps, 0);
		TestEqual(TEXT("hard cap is a stage frame"), Steps.HardCapStep % TheatreShotSim::GSubsteps, 0);
	}
	// A last frame that is not a whole step count past 5 s still rounds UP to a stage frame, never down.
	{
		const FShotSimRange Range = FShotSimRange::Extended(5.05);
		const FShotSimRangeSteps Steps = Range.ResolveSteps(TestDt);
		TestTrue(TEXT("min end >= last + 5 s"), Steps.MinEndStep * TestDt >= 10.05 - 1e-6);
		TestEqual(TEXT("min end is a stage frame"), Steps.MinEndStep % TheatreShotSim::GSubsteps, 0);
		TestTrue(TEXT("min end is the NEAREST stage frame at or above"), (Steps.MinEndStep - TheatreShotSim::GSubsteps) * TestDt < 10.05);
	}
	FString Error;
	TestTrue(TEXT("extended validates"), FShotSimRange::Extended(5.0).Validate(Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreShotSimRangeEndRulesTest, "Theatre.GenAnim.ShotSimRange.SettleWalkOnAndCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreShotSimRangeEndRulesTest::RunTest(const FString& /*Parameters*/)
{
	const FShotSimRange Range = FShotSimRange::Extended(5.0);
	const FShotSimRangeSteps Steps = Range.ResolveSteps(TestDt); // min end 720, cap 1440

	// Settled early: the range minimum wins (the character idles to last + 5 s).
	TestEqual(TEXT("settled at step 300: runs on to last + 5 s"), Range.ResolveEndStep(Steps, 300, false), 720);
	// Settled late: the settle wins (73-A1: "if the simulation goes on for longer, then let it").
	TestEqual(TEXT("settled at step 801: ends at the settle"), Range.ResolveEndStep(Steps, 801, false), 801);
	// Not settled yet: undecided, however late.
	TestEqual(TEXT("not settled: undecided"), Range.ResolveEndStep(Steps, INDEX_NONE, false), static_cast<int32>(INDEX_NONE));
	// Q11: a walk-on member is excluded from the settle test - it ends at last + 5 s whether or not it ever settled.
	TestEqual(TEXT("walk-on, never settled: ends at last + 5 s"), Range.ResolveEndStep(Steps, INDEX_NONE, true), 720);
	TestEqual(TEXT("walk-on, settle ignored even when later: ends at last + 5 s"), Range.ResolveEndStep(Steps, 801, true), 720);

	// The cap: at last + 15 s exactly.
	TestFalse(TEXT("one step before the cap"), Range.HardCapReached(Steps, 1439));
	TestTrue(TEXT("at the cap"), Range.HardCapReached(Steps, 1440));
	TestTrue(TEXT("past the cap"), Range.HardCapReached(Steps, 2000));
	// A walk-on that ends at last + 5 s never gets near the cap (the plan's "a walkOn take does not trip the cap").
	TestTrue(TEXT("walk-on end is before the cap"), Range.ResolveEndStep(Steps, INDEX_NONE, true) < Steps.HardCapStep);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreShotSimRangeValidateTest, "Theatre.GenAnim.ShotSimRange.ValidateRefusesNonsense",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreShotSimRangeValidateTest::RunTest(const FString& /*Parameters*/)
{
	FString Error;
	FShotSimRange Bad = FShotSimRange::Legacy();
	Bad.PreRollSeconds = 0.0;
	TestFalse(TEXT("zero pre-roll refused"), Bad.Validate(Error));

	Bad = FShotSimRange::Extended(-1.0);
	TestFalse(TEXT("negative last refused"), Bad.Validate(Error));

	Bad = FShotSimRange::Extended(5.0);
	Bad.HardCapAfterLastSeconds = 2.0; // below the post-roll: the cap would fire before the minimum end
	TestFalse(TEXT("cap before the post-roll refused"), Bad.Validate(Error));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
