// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteDetect.h"
#include "Blocking/TheatreRouteJump.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 91 steps 2-3: a jump / drop on a Route leg - PURE, no world.
 *    Theatre.Route.Jump.Detect.*   the decision along the leg (TheatreRouteDetect::DetectJump) on an injected ground profile;
 *    Theatre.Route.Jump.Resolve.*  placement + arc + validity (TheatreRouteJump::ResolveJumpLeg), ReplanFromTakeOff, ArcSamples;
 *    Theatre.Route.Jump.Stitch.*   the planner's stitch of a jump leg (TheatreGenAnimSolveWorld::StitchRouteWithTraversals) with an
 *                                  injected path finder, and the solver timing it as N x dt.
 *  The course: box C (top 250) for X <= 400, then whatever each test puts beyond it; floor 0 elsewhere. The leg starts at X 200 on C.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Jump; Quit"
 */

#define ROUTE_JUMP_LEG_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Jump." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob. Every helper carries the JumpLegTest prefix.
	namespace JumpLegTestRD = TheatreRouteDetect;
	namespace JumpLegTestRJ = TheatreRouteJump;
	namespace JumpLegTestSW = TheatreGenAnimSolveWorld;
	namespace JumpLegTestGS = TheatreGenAnimSolver;

	constexpr double GJumpLegTestDt = 1.0 / 72.0;

	/** One box along X: [MinX, MaxX] at TopZ (inclusive ends; the first box listed wins). */
	struct FJumpLegTestBox
	{
		double MinX;
		double MaxX;
		double TopZ;
	};

	/** C (X <= 400, top 250), then Extra boxes, floor 0 elsewhere; an X range in NoGround has no ground at all. */
	TheatreRouteCrossing::FGroundQuery JumpLegTestGround(TArray<FJumpLegTestBox> Extra, double NoGroundMinX = 1e9, double NoGroundMaxX = -1e9)
	{
		Extra.Insert({ -1e6, 400.0, 250.0 }, 0);
		return [Extra, NoGroundMinX, NoGroundMaxX](const FVector& P) -> TOptional<double>
		{
			if (P.X >= NoGroundMinX && P.X <= NoGroundMaxX)
			{
				return TOptional<double>();
			}
			for (const FJumpLegTestBox& B : Extra)
			{
				if (P.X >= B.MinX && P.X <= B.MaxX)
				{
					return B.TopZ;
				}
			}
			return 0.0;
		};
	}

	JumpLegTestRD::FJumpDetection JumpLegTestDetect(const TheatreRouteCrossing::FGroundQuery& Ground, double MarkX, double MarkZ, double StartX = 200.0)
	{
		return JumpLegTestRD::DetectJump(FVector(StartX, 0, 250), 250.0, FVector(MarkX, 0, MarkZ), MarkZ, Ground);
	}

	JumpLegTestRJ::FJumpLegResult JumpLegTestResolve(const TheatreRouteCrossing::FGroundQuery& Ground, double MarkX, double MarkZ, double Speed,
		int32 GaitIndex = 0, double StartX = 200.0, JumpLegTestRJ::FArcSweep Sweep = JumpLegTestRJ::FArcSweep())
	{
		JumpLegTestRJ::FJumpLegInput In;
		In.Detection = JumpLegTestDetect(Ground, MarkX, MarkZ, StartX);
		In.EntrySpeedCmS = Speed;
		In.GaitIndex = GaitIndex;
		In.AgentRadiusCm = 34.0;
		In.GroundAt = Ground;
		In.Sweep = MoveTemp(Sweep);
		In.FromMarkName = TEXT("m003");
		In.LandingMarkName = TEXT("m004");
		In.Dt = GJumpLegTestDt;
		In.GravityCmS2 = 980.0;
		return JumpLegTestRJ::ResolveJumpLeg(In);
	}

	bool JumpLegTestWarns(const JumpLegTestRJ::FJumpLegResult& R, const TCHAR* Needle)
	{
		return R.Warnings.ContainsByPredicate([Needle](const FString& W) { return W.Contains(Needle); });
	}
}

// ---- the decision -----------------------------------------------------------------------------------------------------------

ROUTE_JUMP_LEG_TEST(FRouteJumpDetectLevelGapTest, "Detect.LevelGap")
bool FRouteJumpDetectLevelGapTest::RunTest(const FString&)
{
	// C (250) | 150 cm gap | D (250) from X 550: jump across.
	const JumpLegTestRD::FJumpDetection J = JumpLegTestDetect(JumpLegTestGround({ { 550.0, 800.0, 250.0 } }), 650.0, 250.0);
	TestTrue(FString::Printf(TEXT("a jump (%s)"), *J.Reason), J.Decision == JumpLegTestRD::EJumpDecision::Jump);
	TestTrue(TEXT("take-off edge at C's far face (200 cm along), refined to 0.1 cm"), J.TakeOffEdgeCm <= 200.0 && J.TakeOffEdgeCm > 200.0 - 0.1 - 1e-9);
	TestTrue(TEXT("landing edge at D's near face (350 cm along)"), J.LandingEdgeCm >= 350.0 && J.LandingEdgeCm < 350.0 + 0.1 + 1e-9);
	TestTrue(TEXT("gap 150"), FMath::Abs(J.GapCm - 150.0) < 0.2);
	TestEqual(TEXT("level: no drop"), J.DropCm, 0.0, 1e-9);
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpDetectDropTest, "Detect.DropToTheFloor")
bool FRouteJumpDetectDropTest::RunTest(const FString&)
{
	const JumpLegTestRD::FJumpDetection J = JumpLegTestDetect(JumpLegTestGround({}), 600.0, 0.0);
	TestTrue(FString::Printf(TEXT("a jump down (%s)"), *J.Reason), J.Decision == JumpLegTestRD::EJumpDecision::Jump);
	TestEqual(TEXT("drop 250"), J.DropCm, 250.0, 1e-9);
	TestTrue(TEXT("a step off: the landing edge is the take-off edge"), FMath::Abs(J.GapCm) < 0.2);
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpDetectRefusalsTest, "Detect.NotOffered")
bool FRouteJumpDetectRefusalsTest::RunTest(const FString&)
{
	// Up across a gap: INVALID (lead: jump-up across a gap is not offered).
	const JumpLegTestRD::FJumpDetection Up = JumpLegTestDetect(JumpLegTestGround({ { 550.0, 800.0, 330.0 } }), 650.0, 330.0);
	TestTrue(TEXT("jump up: not offered"), Up.Decision == JumpLegTestRD::EJumpDecision::NotOffered);
	TestEqual(TEXT("... JUMP_UP_NOT_OFFERED"), Up.Code, FString(JumpLegTestRD::JumpCodes::JumpUpNotOffered));
	// Level, but the ground never comes back to the mark's height: nothing to land on.
	const JumpLegTestRD::FJumpDetection NoLanding = JumpLegTestDetect(JumpLegTestGround({ { 550.0, 800.0, 100.0 } }), 650.0, 250.0);
	TestEqual(TEXT("no landing: JUMP_NO_LANDING"), NoLanding.Code, FString(JumpLegTestRD::JumpCodes::JumpNoLanding));
	// A gap with no ground under it at all is still a gap (a void, not a refusal).
	const JumpLegTestRD::FJumpDetection Void = JumpLegTestDetect(JumpLegTestGround({ { 550.0, 800.0, 250.0 } }, 401.0, 549.0), 650.0, 250.0);
	TestTrue(TEXT("a void between the tops: still a jump"), Void.Decision == JumpLegTestRD::EJumpDecision::Jump);
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpDetectNoneTest, "Detect.NotAJump")
bool FRouteJumpDetectNoneTest::RunTest(const FString&)
{
	TestTrue(TEXT("same surface: walked"), JumpLegTestDetect(JumpLegTestGround({}), 300.0, 250.0).Decision == JumpLegTestRD::EJumpDecision::None);
	const JumpLegTestRD::FJumpDetection Rises = JumpLegTestDetect(JumpLegTestGround({ { 400.0, 800.0, 350.0 } }), 500.0, 350.0);
	TestTrue(FString::Printf(TEXT("rises onto a taller box first: a climb, not a jump (%s)"), *Rises.Reason), Rises.Decision == JumpLegTestRD::EJumpDecision::None);
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpDetectTwoDipsTest, "Detect.TwoDipsFirstOnly")
bool FRouteJumpDetectTwoDipsTest::RunTest(const FString&)
{
	// C | gap | D (550-650) | gap | E (from 800), the mark on E: the FIRST gap is the jump; the walk on from D then needs its own mark.
	const JumpLegTestRD::FJumpDetection J = JumpLegTestDetect(JumpLegTestGround({ { 550.0, 650.0, 250.0 }, { 800.0, 1200.0, 250.0 } }), 900.0, 250.0);
	TestTrue(TEXT("a jump"), J.Decision == JumpLegTestRD::EJumpDecision::Jump);
	TestTrue(TEXT("landing edge = D's near face, the first return"), FMath::Abs(J.LandingEdgeCm - 350.0) < 0.2);
	return true;
}

// ---- placement + validity ---------------------------------------------------------------------------------------------------

ROUTE_JUMP_LEG_TEST(FRouteJumpApexFlightTest, "Resolve.ApexFlightTime")
bool FRouteJumpApexFlightTest::RunTest(const FString&)
{
	// Route-baker/7: the flight a natural apex gives, T0 = (Vz0 + sqrt(Vz0^2 - 2 g dz)) / g with Vz0 = sqrt(2 g h); level: 2 sqrt(2h / g).
	double Raw = 0.0;
	FString Error;
	const int32 Level = JumpLegTestRJ::ApexFlightSteps(0.0, JumpLegTestRJ::GApexTargetCm, GJumpLegTestDt, 980.0, Raw, Error);
	TestTrue(TEXT("level, 40 cm: T0 = 2 sqrt(80 / 980) = 0.5714 s"), FMath::IsNearlyEqual(Raw, 2.0 * FMath::Sqrt(80.0 / 980.0), 1e-12));
	TestEqual(TEXT("... 41 steps of 1/72 s"), Level, 41);
	const int32 Down = JumpLegTestRJ::ApexFlightSteps(-100.0, JumpLegTestRJ::GApexTargetCm, GJumpLegTestDt, 980.0, Raw, Error);
	TestTrue(TEXT("100 cm down: T0 = (280 + sqrt(280^2 + 2 x 980 x 100)) / 980 = 0.8202 s"), FMath::Abs(Raw - 0.820237) < 1e-5);
	TestEqual(TEXT("... 59 steps"), Down, 59);
	// A landing above the target apex is reached at the top of its own arc (h = dz): T0 = sqrt(2 dz / g).
	JumpLegTestRJ::ApexFlightSteps(44.0, JumpLegTestRJ::GApexTargetCm, GJumpLegTestDt, 980.0, Raw, Error);
	TestTrue(TEXT("44 cm up: T0 = sqrt(88 / 980)"), FMath::IsNearlyEqual(Raw, FMath::Sqrt(88.0 / 980.0), 1e-9));
	TestEqual(TEXT("bad input: 0 steps"), JumpLegTestRJ::ApexFlightSteps(0.0, 0.0, GJumpLegTestDt, 980.0, Raw, Error), 0);
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpResolveGapTest, "Resolve.LevelGapWalkAndRun")
bool FRouteJumpResolveGapTest::RunTest(const FString&)
{
	const TheatreRouteCrossing::FGroundQuery Ground = JumpLegTestGround({ { 550.0, 800.0, 250.0 } });
	const JumpLegTestRJ::FJumpLegResult Walk = JumpLegTestResolve(Ground, 650.0, 250.0, 200.0, 0);
	if (!TestTrue(FString::Printf(TEXT("planned at walk (%s %s)"), *Walk.Code, *Walk.Reason), Walk.bValid))
	{
		return false;
	}
	TestFalse(TEXT("a gap jump, not a drop"), Walk.bDrop);
	TestTrue(TEXT("take-off 10 cm before the edge, on C"), FMath::Abs(Walk.TakeOff.X - 390.0) < 0.2 && FMath::IsNearlyEqual(Walk.TakeOff.Z, 250.0));
	TestTrue(TEXT("landing radius + 6 = 40 cm past D's edge, on D"), FMath::Abs(Walk.Landing.X - 590.0) < 0.2 && FMath::IsNearlyEqual(Walk.Landing.Z, 250.0));
	// Route-baker/7 (lead 2026-10-14): T from the ~40 cm apex = 41 steps (0.5694 s); 200 cm needs 351.2 cm/s > the walk's 200: BOOST.
	TestEqual(TEXT("41 steps (the apex's flight, not distance / speed)"), Walk.Plan.Steps, 41);
	TestTrue(TEXT("BOOST"), Walk.Flight == JumpLegTestRJ::EJumpFlight::Boost);
	TestTrue(TEXT("needed = launch ~351.2 cm/s"), FMath::Abs(Walk.NeededSpeedCmS - 351.22) < 0.1 && FMath::Abs(Walk.LaunchSpeedCmS - Walk.NeededSpeedCmS) < 1e-6);
	TestTrue(TEXT("apex ~39.7 cm (g T^2 / 8)"), FMath::Abs(Walk.ApexCm - 39.72) < 0.05);
	TestEqual(TEXT("no amber: the needs-a-run and animation-set lines are retired"), Walk.Warnings.Num(), 0);
	TestTrue(TEXT("lands at the mark's arrival? no - 60 cm short, walks on"), !Walk.bLandingIsArrival && FMath::Abs(Walk.LandingPastMarkCm + 60.0) < 0.2);
	TestTrue(TEXT("the plan lands exactly"), FVector::Dist(JumpLegTestRJ::FeetAtStep(Walk.Plan, Walk.Plan.Steps), Walk.Landing) < 1e-6);
	TestEqual(TEXT("walk fingerprint"), JumpLegTestRJ::JumpFingerprint(Walk), FString(TEXT("jump|gap=150|drop=0|n=41|v=200|vh=351|flight=boost")));

	// At a run (500 > 351.2): CARRY - never slowed, the same apex flight, landing (500 - 351.2) x 0.5694 = 84.7 cm past the planned point.
	const JumpLegTestRJ::FJumpLegResult Run = JumpLegTestResolve(Ground, 650.0, 250.0, 500.0, 1);
	TestTrue(TEXT("planned at run"), Run.bValid);
	TestEqual(TEXT("41 steps at a run too"), Run.Plan.Steps, 41);
	TestTrue(TEXT("CARRY"), Run.Flight == JumpLegTestRJ::EJumpFlight::Carry);
	TestTrue(TEXT("launch = the approach 500 cm/s"), FMath::Abs(Run.LaunchSpeedCmS - 500.0) < 1e-6);
	TestTrue(TEXT("carried past = (approach - needed) x T"), FMath::IsNearlyEqual(Run.CarriedPastCm, (500.0 - Run.NeededSpeedCmS) * 41.0 * GJumpLegTestDt, 1e-9)
		&& FMath::Abs(Run.CarriedPastCm - 84.72) < 0.05);
	TestTrue(TEXT("... the landing is that far past the planned landing"), FMath::Abs((Run.Landing.X - Run.PlannedLanding.X) - Run.CarriedPastCm) < 1e-6);
	TestTrue(TEXT("... past the mark (650): its arrival"), Run.bLandingIsArrival && FMath::Abs(Run.LandingPastMarkCm - 24.72) < 0.05);
	TestTrue(TEXT("apex ~39.7 cm (the target, level)"), FMath::Abs(Run.ApexCm - 39.72) < 0.05);
	TestTrue(TEXT("the carried plan lands exactly"), FVector::Dist(JumpLegTestRJ::FeetAtStep(Run.Plan, Run.Plan.Steps), Run.Landing) < 1e-6);
	TestEqual(TEXT("no amber at run"), Run.Warnings.Num(), 0);
	TestEqual(TEXT("run fingerprint"), JumpLegTestRJ::JumpFingerprint(Run), FString(TEXT("jump|gap=150|drop=0|n=41|v=500|vh=500|flight=carry")));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpResolveLeadGapTest, "Resolve.LeadGap301AtWalk")
bool FRouteJumpResolveLeadGapTest::RunTest(const FString&)
{
	// The lead's sc_02 sh002 course: a 301 cm gap between two 350 cm boxes, the leg into the landing mark on auto (= walk, 200 cm/s).
	// Here C (top 250) ends at X 400, D from X 701. Route-baker/6 flew this as a 1.75 s, 375 cm hop. Route-baker/7: ~0.57 s, ~40 cm.
	const TheatreRouteCrossing::FGroundQuery Ground = JumpLegTestGround({ { 701.0, 1200.0, 250.0 } });
	const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(Ground, 900.0, 250.0, 200.0, 0);
	if (!TestTrue(FString::Printf(TEXT("planned (%s %s)"), *R.Code, *R.Reason), R.bValid))
	{
		return false;
	}
	TestTrue(TEXT("a 301 cm gap"), FMath::Abs(R.GapCm - 301.0) < 0.2);
	TestEqual(TEXT("41 steps (0.569 s)"), R.Plan.Steps, 41);
	TestTrue(TEXT("BOOST at walk"), R.Flight == JumpLegTestRJ::EJumpFlight::Boost);
	TestTrue(FString::Printf(TEXT("launch ~616 cm/s (%.2f)"), R.LaunchSpeedCmS), R.LaunchSpeedCmS > 615.0 && R.LaunchSpeedCmS < 618.0);
	TestTrue(FString::Printf(TEXT("apex ~40 cm (%.2f)"), R.ApexCm), R.ApexCm > 39.0 && R.ApexCm <= JumpLegTestRJ::GApexTargetCm + 0.5);
	TestTrue(TEXT("the approach is NOT changed: the plan's entry speed stays the walk's"), FMath::IsNearlyEqual(R.Plan.EntrySpeedCmS, 200.0));
	TestTrue(TEXT("lands exactly on the planned landing (40 cm past D's edge)"), FVector::Dist(R.Landing, R.PlannedLanding) < 1e-9
		&& FMath::Abs(R.Landing.X - 741.0) < 0.2 && FVector::Dist(JumpLegTestRJ::FeetAtStep(R.Plan, R.Plan.Steps), R.Landing) < 1e-6);
	TestEqual(TEXT("no amber (no 'needs a run', no 'animation set')"), R.Warnings.Num(), 0);
	TestEqual(TEXT("fingerprint"), JumpLegTestRJ::JumpFingerprint(R), FString::Printf(TEXT("jump|gap=301|drop=0|n=41|v=200|vh=%d|flight=boost"), FMath::RoundToInt32(R.LaunchSpeedCmS)));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpResolveCarryFallbackTest, "Resolve.CarryOffTheTopFallsBackToFlat")
bool FRouteJumpResolveCarryFallbackTest::RunTest(const FString&)
{
	// D only 550-640: the planned landing (590) is on it, the run's carried landing (~675) is not. Main-agent fallback: the flat momentum
	// arc onto the planned landing (T = 200 / 500 = 0.4 s -> 29 steps, Vh = 200 / (29/72) = 496.6, apex g T^2 / 8 = 19.9) - never a refusal.
	const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(JumpLegTestGround({ { 550.0, 640.0, 250.0 } }), 600.0, 250.0, 500.0, 1);
	if (!TestTrue(FString::Printf(TEXT("planned (%s %s)"), *R.Code, *R.Reason), R.bValid))
	{
		return false;
	}
	TestTrue(TEXT("FLAT"), R.Flight == JumpLegTestRJ::EJumpFlight::Flat);
	TestEqual(TEXT("29 steps"), R.Plan.Steps, 29);
	TestTrue(TEXT("on the planned landing, exactly"), FVector::Dist(R.Landing, R.PlannedLanding) < 1e-9 && FMath::Abs(R.Landing.X - 590.0) < 0.2
		&& FVector::Dist(JumpLegTestRJ::FeetAtStep(R.Plan, R.Plan.Steps), R.Landing) < 1e-6);
	TestTrue(FString::Printf(TEXT("a flatter arc: apex %.2f < the target"), R.ApexCm), R.ApexCm < JumpLegTestRJ::GApexTargetCm && FMath::Abs(R.ApexCm - 19.87) < 0.05);
	TestTrue(TEXT("Vh ~496.6 (the approach, quantised)"), FMath::Abs(R.LaunchSpeedCmS - 496.55) < 0.05);
	TestEqual(TEXT("nothing carried"), R.CarriedPastCm, 0.0);
	TestEqual(TEXT("fingerprint names the branch"), JumpLegTestRJ::JumpFingerprint(R), FString(TEXT("jump|gap=150|drop=0|n=29|v=500|vh=497|flight=flat")));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpResolveDropTest, "Resolve.DropVersusGap")
bool FRouteJumpResolveDropTest::RunTest(const FString&)
{
	// Off C to the floor: a step-off (vertical launch ~0), the landing derived from the speed.
	{
		const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(JumpLegTestGround({}), 600.0, 0.0, 200.0);
		TestTrue(FString::Printf(TEXT("drop planned (%s)"), *R.Reason), R.bValid && R.bDrop);
		// T0 = sqrt(2 x 250 / 980) = 0.714 s -> 200 x 0.714 = 142.9 cm out from the take-off (X 390).
		TestTrue(TEXT("landing derived ~143 cm out, on the floor"), FMath::Abs(R.Landing.X - 532.9) < 1.0 && FMath::IsNearlyEqual(R.Landing.Z, 0.0));
		TestTrue(TEXT("vertical launch a hair off 0 after quantising"), FMath::Abs(R.Plan.Arc.VerticalVelocity) < 15.0);
	}
	// C (250) | 50 cm gap | D (150): at a RUN the gap plan would need a downward launch - the step-off clears it: a drop ...
	const TheatreRouteCrossing::FGroundQuery Lower = JumpLegTestGround({ { 450.0, 800.0, 150.0 } });
	{
		const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(Lower, 650.0, 150.0, 500.0, 1);
		TestTrue(FString::Printf(TEXT("run: a drop (%s)"), *R.Reason), R.bValid && R.bDrop);
		TestTrue(TEXT("... landing ~226 cm out, on D"), FMath::Abs(R.Landing.X - 615.9) < 1.0 && FMath::IsNearlyEqual(R.Landing.Z, 150.0));
	}
	// ... at a WALK the momentum plan needs an upward launch: a gap jump down (today's classifier). Route-baker/7 flies it by the apex
	// rule: dz -100 -> 59 steps (0.8194 s); 100 cm needs 122.0 cm/s < the walk's 200: CARRY, (200 - 122.0) x 0.8194 = 63.9 cm past 490.
	{
		const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(Lower, 650.0, 150.0, 200.0, 0);
		TestTrue(FString::Printf(TEXT("walk: a gap jump (%s)"), *R.Reason), R.bValid && !R.bDrop);
		TestTrue(TEXT("... the planned landing 40 cm past D's edge"), FMath::Abs(R.PlannedLanding.X - 490.0) < 0.2);
		TestTrue(TEXT("... CARRY, 59 steps"), R.Flight == JumpLegTestRJ::EJumpFlight::Carry && R.Plan.Steps == 59);
		TestTrue(TEXT("... landing ~553.9, on D"), FMath::Abs(R.Landing.X - 553.89) < 0.05 && FMath::IsNearlyEqual(R.Landing.Z, 150.0));
		TestTrue(TEXT("... an upward launch to ~40 cm over the take-off"), R.Plan.Arc.VerticalVelocity > 0.0 && FMath::Abs(R.ApexCm - 39.86) < 0.05);
	}
	// A drop carried past a narrow lower box: no room to land.
	{
		const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(JumpLegTestGround({ { 400.0, 450.0, 150.0 } }), 425.0, 150.0, 500.0, 1);
		TestFalse(TEXT("a run carries the drop past the box"), R.bValid);
		TestEqual(TEXT("... NO_ROOM_TO_LAND"), R.Code, FString(JumpLegTestRJ::Codes::NoRoomToLand));
	}
	// A 350 cm drop: an amber "heavy landing", never a refusal.
	{
		JumpLegTestRJ::FJumpLegInput In;
		const TheatreRouteCrossing::FGroundQuery Deep = [](const FVector& P) -> TOptional<double> { return P.X <= 400.0 ? 350.0 : 0.0; };
		In.Detection = JumpLegTestRD::DetectJump(FVector(200, 0, 350), 350.0, FVector(700, 0, 0), 0.0, Deep);
		In.EntrySpeedCmS = 200.0;
		In.GroundAt = Deep;
		In.Dt = GJumpLegTestDt;
		In.GravityCmS2 = 980.0;
		const JumpLegTestRJ::FJumpLegResult R = JumpLegTestRJ::ResolveJumpLeg(In);
		TestTrue(TEXT("350 cm: still a drop"), R.bValid && R.bDrop);
		TestTrue(TEXT("... with the heavy-landing line"), JumpLegTestWarns(R, TEXT("heavy landing")));
	}
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpResolveRefusalsTest, "Resolve.Refusals")
bool FRouteJumpResolveRefusalsTest::RunTest(const FString&)
{
	const TheatreRouteCrossing::FGroundQuery Ground = JumpLegTestGround({ { 550.0, 800.0, 250.0 } });
	// No run-up (the take-off is a stop): the momentum rule has nothing to carry the body.
	const JumpLegTestRJ::FJumpLegResult Still = JumpLegTestResolve(Ground, 650.0, 250.0, 0.0);
	TestEqual(TEXT("speed 0: JUMP_NO_RUN_UP"), Still.Code, FString(JumpLegTestRJ::Codes::JumpNoRunUp));
	// D only 20 cm deep: the landing (40 cm past its edge) is off it.
	const JumpLegTestRJ::FJumpLegResult Narrow = JumpLegTestResolve(JumpLegTestGround({ { 550.0, 570.0, 250.0 } }), 560.0, 250.0, 500.0, 1);
	TestEqual(TEXT("landing off the far box: NO_ROOM_TO_LAND"), Narrow.Code, FString(JumpLegTestRJ::Codes::NoRoomToLand));
	// A beam low over the gap the walk arc (apex ~39.7, feet up to Z ~289.7) reaches: blocked, named.
	const JumpLegTestRJ::FJumpLegResult Blocked = JumpLegTestResolve(Ground, 650.0, 250.0, 200.0, 0, 200.0,
		[](const FVector& A, const FVector& B) { return FMath::Max(A.Z, B.Z) > 280.0 ? FString(TEXT("beam_1")) : FString(); });
	TestEqual(TEXT("the arc hits a beam: JUMP_ARC_BLOCKED"), Blocked.Code, FString(JumpLegTestRJ::Codes::JumpArcBlocked));
	TestTrue(TEXT("... naming it"), Blocked.Reason.Contains(TEXT("beam_1")));
	// A beam above the ~40 cm apex is clear of the walk and the run arcs alike: the gap is never INVALID by its length.
	TestTrue(TEXT("the walking arc passes under a beam at 300"), JumpLegTestResolve(Ground, 650.0, 250.0, 200.0, 0, 200.0,
		[](const FVector& A, const FVector& B) { return FMath::Max(A.Z, B.Z) > 300.0 ? FString(TEXT("beam_1")) : FString(); }).bValid);
	TestTrue(TEXT("the running arc passes under it"), JumpLegTestResolve(Ground, 650.0, 250.0, 500.0, 1, 200.0,
		[](const FVector& A, const FVector& B) { return FMath::Max(A.Z, B.Z) > 300.0 ? FString(TEXT("beam_1")) : FString(); }).bValid);
	// An up-across-a-gap decision passes through with its own code.
	const JumpLegTestRJ::FJumpLegResult Up = JumpLegTestResolve(JumpLegTestGround({ { 550.0, 800.0, 330.0 } }), 650.0, 330.0, 500.0, 1);
	TestEqual(TEXT("jump up: JUMP_UP_NOT_OFFERED"), Up.Code, FString(JumpLegTestRD::JumpCodes::JumpUpNotOffered));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpResolveTakeOffAtStartTest, "Resolve.TakeOffNeverBehindTheStart")
bool FRouteJumpResolveTakeOffAtStartTest::RunTest(const FString&)
{
	// The leg starts 5 cm from the edge: the take-off is the start itself, never 5 cm behind it.
	const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(JumpLegTestGround({ { 550.0, 800.0, 250.0 } }), 650.0, 250.0, 500.0, 1, 395.0);
	TestTrue(TEXT("planned"), R.bValid);
	TestTrue(TEXT("take-off = the start"), FMath::IsNearlyEqual(R.TakeOff.X, 395.0, 1e-9));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpReplanTest, "Resolve.ReplanKeepsNAndTheLanding")
bool FRouteJumpReplanTest::RunTest(const FString&)
{
	const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(JumpLegTestGround({ { 550.0, 800.0, 250.0 } }), 650.0, 250.0, 500.0, 1);
	if (!TestTrue(TEXT("planned"), R.bValid))
	{
		return false;
	}
	// The bake's hand-off lands the feet up to half a step off the planned take-off: re-solved from there with the PLANNED N.
	const FVector Actual = R.TakeOff + FVector(-2.5, 0.4, 0.0);
	JumpLegTestRJ::FJumpPlan Re;
	FString Error;
	TestTrue(TEXT("re-planned"), JumpLegTestRJ::ReplanFromTakeOff(R.Plan, Actual, Re, Error));
	TestEqual(TEXT("N kept"), Re.Steps, R.Plan.Steps);
	TestTrue(TEXT("flight time kept"), FMath::IsNearlyEqual(Re.Arc.FlightSeconds, R.Plan.Arc.FlightSeconds, 1e-12));
	TestTrue(TEXT("starts at the actual feet"), JumpLegTestRJ::FeetAtStep(Re, 0).Equals(Actual, 1e-12));
	TestTrue(TEXT("still lands exactly on the planned landing"), FVector::Dist(JumpLegTestRJ::FeetAtStep(Re, Re.Steps), R.Landing) < 1e-6);
	const TArray<FVector> Arc = JumpLegTestRJ::ArcSamples(R.Plan);
	TestTrue(TEXT("arc: take-off first, landing last"), Arc.Num() >= 2 && Arc[0].Equals(R.TakeOff, 1e-9) && Arc.Last().Equals(R.Landing, 1e-9));
	TestEqual(TEXT("arc: one sample per 1/24 s, plus the landing"), Arc.Num(), FMath::CeilToInt32(R.Plan.Arc.FlightSeconds * 24.0 - 1e-9) + 1);
	return true;
}

// ---- the stitch and the solver ----------------------------------------------------------------------------------------------

namespace
{
	/** A box top (X 500-700, Z 100) with NO navmesh left on it: a query that starts on it snaps down to the floor; one that ends on it
	 *  is refused. Everything else is a straight two-point path. Records the queries. */
	struct FJumpLegTestFinder
	{
		TArray<TPair<FVector, FVector>> Calls;
		static bool OnTop(const FVector& P) { return P.X >= 500.0 && P.X <= 700.0 && P.Z > 50.0; }
		bool Find(const FVector& From, const FVector& To, TArray<FVector>& OutPoints, FString& OutError)
		{
			Calls.Emplace(From, To);
			if (OnTop(To))
			{
				OutError = TEXT("test: the query ends on the top (no navmesh there)");
				return false;
			}
			OutPoints = { OnTop(From) ? FVector(From.X, From.Y, 0.0) : From, To };
			return true;
		}
	};

	/** The mantle onto the top: P (0,0,0) -> O (600,0,100); lands at X 560 (short of O: the straight walk on the top to O). */
	JumpLegTestSW::FTraversalLeg JumpLegTestMantle()
	{
		JumpLegTestSW::FTraversalLeg Leg;
		Leg.ToMarkIndex = 1;
		Leg.TakeOffUE = FVector(380, 0, 0);
		Leg.LandingUE = FVector(560, 0, 100);
		Leg.SecondsToLedge = 0.5;
		Leg.SecondsToHandBack = 1.8;
		Leg.EntrySpeedCmS = 150.0;
		Leg.ExitSpeedCmS = 150.0;
		Leg.ClipGaitIndex = 0;
		Leg.Label = TEXT("mantle onto the test box");
		return Leg;
	}

	/** The drop off the top's far edge toward M: take-off X 690 on the top, landing at X LandingX on the floor; 32 steps. */
	JumpLegTestSW::FTraversalLeg JumpLegTestDropLeg(double LandingX, bool bLandingIsArrival)
	{
		JumpLegTestSW::FTraversalLeg Leg;
		Leg.ToMarkIndex = 2;
		Leg.bJump = true;
		Leg.bLandingIsArrival = bLandingIsArrival;
		Leg.TakeOffUE = FVector(690, 0, 100);
		Leg.LandingUE = FVector(LandingX, 0, 0);
		Leg.SecondsToHandBack = 32.0 * GJumpLegTestDt;
		Leg.EntrySpeedCmS = 200.0;
		Leg.ExitSpeedCmS = 200.0;
		Leg.ClipGaitIndex = 0;
		Leg.Label = TEXT("drop to m2");
		return Leg;
	}
}

ROUTE_JUMP_LEG_TEST(FRouteJumpStitchOffATopTest, "Stitch.JumpOffAMantleTop")
bool FRouteJumpStitchOffATopTest::RunTest(const FString&)
{
	// M far enough past the landing for the walk to stop on it (the test gait table's walk stops in 200 cm).
	const TArray<FVector> Marks = { FVector(0, 0, 0), FVector(600, 0, 100), FVector(1300, 0, 0) };
	const TArray<JumpLegTestSW::FTraversalLeg> Legs = { JumpLegTestMantle(), JumpLegTestDropLeg(780.0, false) };
	FJumpLegTestFinder Finder;
	const JumpLegTestSW::FTraversalStitch S = JumpLegTestSW::StitchRouteWithTraversals(Marks, Legs,
		[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
	if (!TestTrue(FString::Printf(TEXT("stitched: the no-climb-down refusal does not apply to a leg that jumps down (%s)"), *S.Message), S.bOk))
	{
		return false;
	}
	// P, mantle take-off, landing, O, jump take-off (a straight walk on the top: its query would snap to the floor), landing, M.
	if (!TestEqual(TEXT("7 points"), S.Points.Num(), 7))
	{
		return false;
	}
	TestTrue(TEXT("the jump's take-off, exact, on the top"), S.Points[4].Equals(FVector(690, 0, 100), 0.0));
	TestTrue(TEXT("the jump's landing, exact, on the floor"), S.Points[5].Equals(FVector(780, 0, 0), 0.0));
	TestTrue(TEXT("one-leg piece: T 4 < L 5 <= W[2] 6"), S.Pieces.Num() == 2 && S.Pieces[1].TakeOffWaypointIndex == 4 && S.Pieces[1].LandingWaypointIndex == 5
		&& S.MarkWaypointIndex[2] == 6 && !S.Pieces[1].bStraddlesMark);
	TestTrue(TEXT("landing short of M: a navmesh query from the landing (a drop lands on open ground)"),
		Finder.Calls.ContainsByPredicate([](const TPair<FVector, FVector>& C) { return C.Key.Equals(FVector(780, 0, 0), 0.0); }));
	TestTrue(TEXT("the piece is timed N x dt"), FMath::IsNearlyEqual(S.Pieces[1].SecondsToHandBack, 32.0 * GJumpLegTestDt, 1e-12));

	// The solver times the jump as a fixed piece: hand-back - hand-off = N x dt.
	TArray<JumpLegTestGS::FMarkInput> MarkInputs;
	for (const FVector& M : Marks)
	{
		JumpLegTestGS::FMarkInput MI;
		MI.LocationUE = M;
		MarkInputs.Add(MI);
	}
	JumpLegTestGS::FSolveParams Params;
	Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
	Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
	Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
	Params.Gaits.RunFromCmS = 350.0;
	Params.Gaits.SprintFromCmS = 600.0;
	Params.TurnRateDegS = 120.0;
	Params.CornerSettings = TheatreNavCornerRounding::FSettings();
	Params.CornerSettings.MinRadiusCm = 50.0f;
	Params.CornerSettings.LatAccelCmS2 = 600.0f;
	Params.TraversalPieces = S.Pieces;
	const JumpLegTestGS::FSolveResult R = JumpLegTestGS::Solve(MarkInputs, S.Points, S.MarkWaypointIndex, TConstArrayView<float>(), Params);
	if (TestTrue(FString::Printf(TEXT("solved (%s)"), R.Warnings.Num() ? *R.Warnings[0] : TEXT("")), R.bOk) && TestEqual(TEXT("two pieces"), R.TraversalPieces.Num(), 2))
	{
		TestTrue(TEXT("flight = 32 x 1/72 s"), FMath::IsNearlyEqual(R.TraversalPieces[1].LandingTimeSec - R.TraversalPieces[1].TakeOffTimeSec, 32.0 * GJumpLegTestDt, 1e-9));
		TestTrue(TEXT("M arrives after the touchdown"), R.Marks[2].ArrivalTimeSec > R.TraversalPieces[1].LandingTimeSec);
	}

	// The same take WITHOUT the jump (a plain leg out of the top): still refused - leaving a top is not offered (no climb-down).
	FJumpLegTestFinder Plain;
	const TArray<JumpLegTestSW::FTraversalLeg> MantleOnly = { JumpLegTestMantle() };
	const JumpLegTestSW::FTraversalStitch NoWayDown = JumpLegTestSW::StitchRouteWithTraversals(Marks, MantleOnly,
		[&Plain](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Plain.Find(A, B, Out, Err); });
	TestFalse(TEXT("no jump: refused"), NoWayDown.bOk);
	TestTrue(FString::Printf(TEXT("... no climb-down (%s)"), *NoWayDown.Message), NoWayDown.Message.Contains(TEXT("no climb-down")));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpStitchLandingIsArrivalTest, "Stitch.LandingAtOrPastTheMarkIsArrival")
bool FRouteJumpStitchLandingIsArrivalTest::RunTest(const FString&)
{
	// M at X 760, the landing at X 780 (past it): the landing IS M's arrival - no walk back, no query from the landing.
	const TArray<FVector> Marks = { FVector(0, 0, 0), FVector(600, 0, 100), FVector(760, 0, 0) };
	const TArray<JumpLegTestSW::FTraversalLeg> Legs = { JumpLegTestMantle(), JumpLegTestDropLeg(780.0, true) };
	FJumpLegTestFinder Finder;
	const JumpLegTestSW::FTraversalStitch S = JumpLegTestSW::StitchRouteWithTraversals(Marks, Legs,
		[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); });
	if (!TestTrue(FString::Printf(TEXT("stitched (%s)"), *S.Message), S.bOk))
	{
		return false;
	}
	TestTrue(TEXT("M's waypoint is the landing"), S.Points.IsValidIndex(S.MarkWaypointIndex[2]) && S.Points[S.MarkWaypointIndex[2]].Equals(FVector(780, 0, 0), 0.0));
	TestEqual(TEXT("the landing is the last point"), S.MarkWaypointIndex[2], S.Points.Num() - 1);
	TestFalse(TEXT("no query from the landing"),
		Finder.Calls.ContainsByPredicate([](const TPair<FVector, FVector>& C) { return C.Key.Equals(FVector(780, 0, 0), 0.0); }));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpStitchStraightOnTopTest, "Stitch.StraightWalkOnASmallTop")
bool FRouteJumpStitchStraightOnTopTest::RunTest(const FString&)
{
	// Mantle onto the top, then a second mark on the SAME top where erosion left no navmesh: one straight segment, no query, and the
	// no-climb-down refusal does not fire (the walk never leaves the top).
	const TArray<FVector> Marks = { FVector(0, 0, 0), FVector(600, 0, 100), FVector(660, 0, 100) };
	const TArray<JumpLegTestSW::FTraversalLeg> Legs = { JumpLegTestMantle() };
	const TArray<bool> Straight = { false, false, true };
	FJumpLegTestFinder Finder;
	const JumpLegTestSW::FTraversalStitch S = JumpLegTestSW::StitchRouteWithTraversals(Marks, Legs,
		[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); }, Straight);
	if (!TestTrue(FString::Printf(TEXT("stitched (%s)"), *S.Message), S.bOk))
	{
		return false;
	}
	TestTrue(TEXT("the second top mark, exact, last"), S.Points.Last().Equals(FVector(660, 0, 100), 0.0) && S.MarkWaypointIndex[2] == S.Points.Num() - 1);
	TestEqual(TEXT("one query only (P -> the mantle take-off)"), Finder.Calls.Num(), 1);
	// Without the flag the same take is refused (the query from the top snaps to the floor: no climb-down).
	FJumpLegTestFinder Plain;
	TestFalse(TEXT("without the straight-walk flag: refused"), JumpLegTestSW::StitchRouteWithTraversals(Marks, Legs,
		[&Plain](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Plain.Find(A, B, Out, Err); }).bOk);
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpArcBlockerRuleTest, "Resolve.ArcBlockerRule")
bool FRouteJumpArcBlockerRuleTest::RunTest(const FString&)
{
	// Review fix 2: what an arc step's multi-sweep may count. The slow step-off (~100 cm/s) clips the corner of its OWN top: never a block.
	auto Hit = [](bool bBlocking, bool bStart, bool bGround, const TCHAR* Prim)
	{
		JumpLegTestRJ::FArcHitFacts H;
		H.bBlocking = bBlocking;
		H.bStartPenetrating = bStart;
		H.bStageGround = bGround;
		H.PrimPath = Prim;
		H.Name = Prim;
		return H;
	};
	const TSet<FString> Surfaces = { TEXT("/world/sc_02/prp/box_c"), TEXT("/world/sc_02/prp/box_d") };
	TestEqual(TEXT("its own top's corner: clear"), JumpLegTestRJ::FirstArcBlocker(TArray<JumpLegTestRJ::FArcHitFacts>({ Hit(true, false, true, TEXT("/world/sc_02/prp/box_c")) }), Surfaces), FString());
	TestEqual(TEXT("the landing surface: clear"), JumpLegTestRJ::FirstArcBlocker(TArray<JumpLegTestRJ::FArcHitFacts>({ Hit(true, false, true, TEXT("/world/sc_02/prp/box_d")) }), Surfaces), FString());
	TestEqual(TEXT("a pawn / proxy / nav mark / editor helper (not stage ground): clear"),
		JumpLegTestRJ::FirstArcBlocker(TArray<JumpLegTestRJ::FArcHitFacts>({ Hit(true, false, false, TEXT("/world/sc_02/chr/hero")) }), Surfaces), FString());
	TestEqual(TEXT("an overlap already there at the step's start: clear"),
		JumpLegTestRJ::FirstArcBlocker(TArray<JumpLegTestRJ::FArcHitFacts>({ Hit(true, true, true, TEXT("/world/sc_02/prp/wall")) }), Surfaces), FString());
	TestEqual(TEXT("a non-blocking touch: clear"), JumpLegTestRJ::FirstArcBlocker(TArray<JumpLegTestRJ::FArcHitFacts>({ Hit(false, false, true, TEXT("/world/sc_02/prp/wall")) }), Surfaces), FString());
	TestEqual(TEXT("a beam over the gap, after ignorable hits: the FIRST real blocker"),
		JumpLegTestRJ::FirstArcBlocker(TArray<JumpLegTestRJ::FArcHitFacts>({ Hit(true, false, true, TEXT("/world/sc_02/prp/box_c")), Hit(true, false, false, TEXT("/world/sc_02/chr/hero")),
			Hit(true, false, true, TEXT("/world/sc_02/prp/beam_1")), Hit(true, false, true, TEXT("/world/sc_02/prp/beam_2")) }), Surfaces),
		FString(TEXT("/world/sc_02/prp/beam_1")));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpStitchIgnoredJumpSaysWhyTest, "Stitch.IgnoredJumpSaysWhy")
bool FRouteJumpStitchIgnoredJumpSaysWhyTest::RunTest(const FString&)
{
	// Review fix 5: the leg out of a top whose jump the planner ignored fails with THAT jump's code + reason, not "no climb-down".
	const TArray<FVector> Marks = { FVector(0, 0, 0), FVector(600, 0, 100), FVector(1300, 0, 0) };
	const TArray<JumpLegTestSW::FTraversalLeg> Legs = { JumpLegTestMantle() };
	const TArray<FString> Refused = { FString(), FString(), FString(TEXT("the drop from mark 1 is INVALID (JUMP_NO_RUN_UP): m1 stops 4 cm from the edge")) };
	FJumpLegTestFinder Finder;
	const JumpLegTestSW::FTraversalStitch S = JumpLegTestSW::StitchRouteWithTraversals(Marks, Legs,
		[&Finder](const FVector& A, const FVector& B, TArray<FVector>& Out, FString& Err) { return Finder.Find(A, B, Out, Err); }, TArray<bool>(), Refused);
	TestFalse(TEXT("refused"), S.bOk);
	TestTrue(FString::Printf(TEXT("... with the jump's code and reason (%s)"), *S.Message), S.Message.Contains(TEXT("JUMP_NO_RUN_UP")) && !S.Message.Contains(TEXT("no climb-down")));
	TestEqual(TEXT("... on the leg into mark 2"), S.FailedRefusedMark, 2);
	TestEqual(TEXT("... never blamed on a used piece"), S.FailedTraversal, static_cast<int32>(INDEX_NONE));
	return true;
}

ROUTE_JUMP_LEG_TEST(FRouteJumpTakeOffAtTheMarkTest, "Stitch.TakeOffAtTheLegStart")
bool FRouteJumpTakeOffAtTheMarkTest::RunTest(const FString&)
{
	// Review fix 16: the mark the leg leaves is within 10 cm of the edge, so the take-off IS the leg's start. A standing mark: no run-up,
	// JUMP_NO_RUN_UP before any solve. A PASS (moving through it): a valid piece the stitch and the solver accept - never a rejection.
	const TheatreRouteCrossing::FGroundQuery Ground = JumpLegTestGround({ { 550.0, 1400.0, 250.0 } });
	{
		JumpLegTestRJ::FJumpLegInput In;
		In.Detection = JumpLegTestDetect(Ground, 650.0, 250.0, 395.0);
		In.EntrySpeedCmS = 200.0;
		In.GroundAt = Ground;
		In.Dt = GJumpLegTestDt;
		In.GravityCmS2 = 980.0;
		In.bStartsAtRest = true;
		TestEqual(TEXT("a STOP at the edge: JUMP_NO_RUN_UP"), JumpLegTestRJ::ResolveJumpLeg(In).Code, FString(JumpLegTestRJ::Codes::JumpNoRunUp));
	}
	const JumpLegTestRJ::FJumpLegResult R = JumpLegTestResolve(Ground, 1300.0, 250.0, 200.0, 0, 395.0);
	if (!TestTrue(FString::Printf(TEXT("a PASS at the edge: planned (%s)"), *R.Reason), R.bValid) || !TestTrue(TEXT("... taking off AT the mark"), FMath::IsNearlyEqual(R.TakeOff.X, 395.0, 1e-9)))
	{
		return false;
	}
	const TArray<FVector> Marks = { FVector(-300, 0, 250), FVector(395, 0, 250), FVector(1300, 0, 250) };
	JumpLegTestSW::FTraversalLeg Leg;
	Leg.ToMarkIndex = 2;
	Leg.bJump = true;
	Leg.TakeOffUE = R.TakeOff;
	Leg.LandingUE = R.Landing;
	Leg.bLandingIsArrival = R.bLandingIsArrival;
	Leg.SecondsToHandBack = R.Plan.Steps * R.Plan.Dt;
	Leg.EntrySpeedCmS = 200.0;
	Leg.ExitSpeedCmS = 200.0;
	Leg.ClipGaitIndex = 0;
	const TArray<JumpLegTestSW::FTraversalLeg> Legs = { Leg };
	const JumpLegTestSW::FTraversalStitch S = JumpLegTestSW::StitchRouteWithTraversals(Marks, Legs,
		[](const FVector& A, const FVector& B, TArray<FVector>& Out, FString&) { Out = { A, B }; return true; });
	if (!TestTrue(FString::Printf(TEXT("stitched (%s)"), *S.Message), S.bOk))
	{
		return false;
	}
	TestEqual(TEXT("the take-off IS the mark's waypoint (W[1] <= T)"), S.Pieces[0].TakeOffWaypointIndex, S.MarkWaypointIndex[1]);
	TArray<JumpLegTestGS::FMarkInput> MarkInputs;
	for (const FVector& M : Marks)
	{
		JumpLegTestGS::FMarkInput MI;
		MI.LocationUE = M;
		MarkInputs.Add(MI);
	}
	JumpLegTestGS::FSolveParams Params;
	Params.Gaits.Rows[0] = { TEXT("walk"), 200.0, 500.0, 100.0 };
	Params.Gaits.Rows[1] = { TEXT("run"), 500.0, 700.0, 300.0 };
	Params.Gaits.Rows[2] = { TEXT("sprint"), 700.0, 450.0, 500.0 };
	Params.Gaits.RunFromCmS = 350.0;
	Params.Gaits.SprintFromCmS = 600.0;
	Params.TurnRateDegS = 120.0;
	Params.CornerSettings = TheatreNavCornerRounding::FSettings();
	Params.CornerSettings.MinRadiusCm = 50.0f;
	Params.CornerSettings.LatAccelCmS2 = 600.0f;
	Params.TraversalPieces = S.Pieces;
	const JumpLegTestGS::FSolveResult Solved = JumpLegTestGS::Solve(MarkInputs, S.Points, S.MarkWaypointIndex, TConstArrayView<float>(), Params);
	TestTrue(FString::Printf(TEXT("the solver accepts a take-off at the mark (%s)"), Solved.Warnings.Num() ? *Solved.Warnings[0] : TEXT("")), Solved.bOk);
	return true;
}

// ---- the bake record row (doc 91 step 5b) ------------------------------------------------------------------------------------

ROUTE_JUMP_LEG_TEST(FRouteJumpRecordRowTest, "Record.RowShape")
bool FRouteJumpRecordRowTest::RunTest(const FString&)
{
	// record_route_bake's validator (theatre_py animlib/_route_bake_records.py) refuses unknown keys, nulls, obstacle_path / clip on a
	// jump, a cross_point more than 1 cm from the landing, a zero direction, and out-of-range numbers - the row must never carry them.
	JumpLegTestRJ::FJumpRecordFacts F;
	F.Mark = TEXT("m005");
	F.Source = TEXT("auto");
	F.Class = TEXT("jump");
	F.Decision = TEXT("auto|jump|-|-|gap=150|drop=0|n=41|v=500|vh=500|flight=carry|used");
	F.TakeOff = FVector(390, 0, 250);
	F.Landing = FVector(590, 0, 250);
	F.HandOffSeconds = 3.5;
	F.HandBackSeconds = 3.5 + 29.0 / 72.0;
	F.GapCm = 150.0;
	F.DropCm = 0.0;
	F.FlightSteps = 29;
	F.FlightSeconds = 29.0 / 72.0;
	F.ApexCm = 19.9;
	F.TakeOffSpeedCmS = 500.0;
	F.HandOffSpeedCmS = 498.7;
	F.TouchdownVzCmS = -197.0;
	F.LandingErrorCm = 0.0;
	F.ContactSteps = 0;
	const TSharedRef<FJsonObject> Row = JumpLegTestRJ::MakeJumpRecordRow(F);

	static const TCHAR* Allowed[] = { TEXT("mark"), TEXT("source"), TEXT("kind"), TEXT("class"), TEXT("decision"), TEXT("hand_off_seconds"),
		TEXT("hand_back_seconds"), TEXT("cross_point"), TEXT("cross_direction"), TEXT("take_off"), TEXT("landing"), TEXT("gap_cm"), TEXT("drop_cm"),
		TEXT("flight_steps"), TEXT("flight_seconds"), TEXT("apex_cm"), TEXT("take_off_speed_cm_s"), TEXT("hand_off_speed_cm_s"),
		TEXT("touchdown_vz_cm_s"), TEXT("landing_error_cm"), TEXT("contact_steps") };
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Row->Values)
	{
		bool bKnown = false;
		for (const TCHAR* Key : Allowed)
		{
			bKnown |= Field.Key == Key;
		}
		TestTrue(FString::Printf(TEXT("only the validator's keys (%s)"), *Field.Key), bKnown);
		TestTrue(FString::Printf(TEXT("never a null (%s)"), *Field.Key), Field.Value.IsValid() && !Field.Value->IsNull());
	}
	TestEqual(TEXT("every key written for a complete jump"), Row->Values.Num(), static_cast<int32>(UE_ARRAY_COUNT(Allowed)));
	TestFalse(TEXT("no obstacle_path"), Row->HasField(TEXT("obstacle_path")));
	TestFalse(TEXT("no clip"), Row->HasField(TEXT("clip")));
	TestFalse(TEXT("no height_cm"), Row->HasField(TEXT("height_cm")));
	TestEqual(TEXT("kind jump"), Row->GetStringField(TEXT("kind")), FString(TEXT("jump")));
	const TArray<TSharedPtr<FJsonValue>>& Cross = Row->GetArrayField(TEXT("cross_point"));
	const TArray<TSharedPtr<FJsonValue>>& Landing = Row->GetArrayField(TEXT("landing"));
	TestTrue(TEXT("cross_point IS the landing"), Cross.Num() == 3 && Landing.Num() == 3
		&& FVector(Cross[0]->AsNumber(), Cross[1]->AsNumber(), Cross[2]->AsNumber()).Equals(FVector(Landing[0]->AsNumber(), Landing[1]->AsNumber(), Landing[2]->AsNumber()), 0.0));
	const TArray<TSharedPtr<FJsonValue>>& Dir = Row->GetArrayField(TEXT("cross_direction"));
	TestTrue(TEXT("cross_direction = horizontal unit take-off -> landing"), Dir.Num() == 3
		&& FVector(Dir[0]->AsNumber(), Dir[1]->AsNumber(), Dir[2]->AsNumber()).Equals(FVector(1, 0, 0), 1e-12));
	TestEqual(TEXT("flight_steps an integer"), Row->GetNumberField(TEXT("flight_steps")), 29.0);
	TestEqual(TEXT("contact_steps an integer"), Row->GetNumberField(TEXT("contact_steps")), 0.0);

	// A jump cut off in flight: no hand-back, no touchdown numbers - OMITTED, never null; a landing higher than the take-off by less than
	// a step (a negative drop) is omitted too (the validator wants drop_cm >= 0).
	JumpLegTestRJ::FJumpRecordFacts Cut = F;
	Cut.HandBackSeconds.Reset();
	Cut.TouchdownVzCmS.Reset();
	Cut.LandingErrorCm.Reset();
	Cut.ContactSteps.Reset();
	Cut.DropCm = -20.0;
	const TSharedRef<FJsonObject> CutRow = JumpLegTestRJ::MakeJumpRecordRow(Cut);
	TestFalse(TEXT("cut off: no hand_back_seconds"), CutRow->HasField(TEXT("hand_back_seconds")));
	TestFalse(TEXT("cut off: no touchdown_vz_cm_s"), CutRow->HasField(TEXT("touchdown_vz_cm_s")));
	TestFalse(TEXT("cut off: no landing_error_cm"), CutRow->HasField(TEXT("landing_error_cm")));
	TestFalse(TEXT("cut off: no contact_steps"), CutRow->HasField(TEXT("contact_steps")));
	TestFalse(TEXT("a negative drop is omitted"), CutRow->HasField(TEXT("drop_cm")));
	return true;
}

#undef ROUTE_JUMP_LEG_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
