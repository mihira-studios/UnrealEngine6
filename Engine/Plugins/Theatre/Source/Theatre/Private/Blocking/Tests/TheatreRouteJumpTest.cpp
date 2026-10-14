// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Animation/TheatreJumpArc.h"
#include "Blocking/TheatreRouteJump.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 90 §3.2: the jump planner (TheatreRouteJump) - PURE, no world. The jump spike (Theatre.GenAnim.JumpSpike) is the runtime half.
 *    Theatre.Route.Jump.Rules.*
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Jump; Quit"
 */

#define ROUTE_JUMP_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Jump." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob.
	constexpr double GRouteJumpTestDt = 1.0 / 72.0;
}

ROUTE_JUMP_TEST(FRouteJumpGapLandsExactlyTest, "Rules.GapLandsExactly")
bool FRouteJumpGapLandsExactlyTest::RunTest(const FString&)
{
	const FVector A(100.0, 50.0, 60.0);
	const FVector L(300.0, 50.0, 60.0);
	TheatreRouteJump::FJumpPlan P;
	FString Error;
	TestTrue(TEXT("planned"), TheatreRouteJump::PlanGapJump(A, L, 160.0, TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P, Error));
	// T0 = 200 / 160 = 1.25 s -> N = round(90) = 90.
	TestEqual(TEXT("N = round(T0 / dt)"), P.Steps, 90);
	TestTrue(TEXT("T = N * dt"), FMath::IsNearlyEqual(P.Arc.FlightSeconds, 90.0 * GRouteJumpTestDt, 1e-12));
	TestTrue(TEXT("step 0 is the take-off"), TheatreRouteJump::FeetAtStep(P, 0).Equals(A, 1e-12));
	TestTrue(TEXT("step N is the landing (residue only)"), FVector::Dist(TheatreRouteJump::FeetAtStep(P, P.Steps), L) < 1e-9);
	TestTrue(TEXT("flat jump: apex v^2 / 2g"), FMath::IsNearlyEqual(P.ApexOverTakeOffCm, P.Arc.VerticalVelocity * P.Arc.VerticalVelocity / (2.0 * 980.0), 1e-9));
	TestTrue(TEXT("horizontal speed = d / T"), FMath::IsNearlyEqual(P.HorizontalSpeedCmS, 200.0 / P.Arc.FlightSeconds, 1e-9));
	return true;
}

ROUTE_JUMP_TEST(FRouteJumpDeterministicTest, "Rules.Deterministic")
bool FRouteJumpDeterministicTest::RunTest(const FString&)
{
	const FVector A(-1234.5678, 987.654, 12.5);
	const FVector L(-1034.25, 1001.5, -20.0);
	TheatreRouteJump::FJumpPlan P1, P2;
	FString E1, E2;
	TestTrue(TEXT("plan 1"), TheatreRouteJump::PlanGapJump(A, L, 371.0, TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P1, E1));
	TestTrue(TEXT("plan 2"), TheatreRouteJump::PlanGapJump(A, L, 371.0, TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P2, E2));
	bool bIdentical = P1.Steps == P2.Steps;
	for (int32 K = 0; K <= P1.Steps && bIdentical; ++K)
	{
		const FVector X = TheatreRouteJump::FeetAtStep(P1, K), Y = TheatreRouteJump::FeetAtStep(P2, K);
		bIdentical = X.X == Y.X && X.Y == Y.Y && X.Z == Y.Z; // bit for bit, not "nearly"
	}
	TestTrue(TEXT("two plans of the same inputs place every step at bit-identical points"), bIdentical);
	TestTrue(TEXT("a drop jump lands on the lower ground"), FVector::Dist(TheatreRouteJump::FeetAtStep(P1, P1.Steps), L) < 1e-9);
	return true;
}

ROUTE_JUMP_TEST(FRouteJumpLaunchRuleTest, "Rules.LaunchRule")
bool FRouteJumpLaunchRuleTest::RunTest(const FString&)
{
	TheatreRouteJump::FJumpPlan P;
	FString Error;
	// Flat, 500 cm/s launch: T0 = 2 * 500 / 980 = 1.0204 s -> N = round(73.47) = 73, T = 73/72 s; Vz is re-solved for that T
	// (490 * T = 496.81 cm/s), so the apex is 125.93 cm, not Mover's unquantised 127.55.
	TestTrue(TEXT("planned"), TheatreRouteJump::PlanGapJump(FVector::ZeroVector, FVector(200.0, 0.0, 0.0), 0.0, TheatreRouteJump::EFlightTimeRule::LaunchSpeed,
		500.0, GRouteJumpTestDt, 980.0, P, Error));
	TestEqual(TEXT("N"), P.Steps, 73);
	TestTrue(TEXT("Vz re-solved for the quantised flight"), FMath::IsNearlyEqual(P.Arc.VerticalVelocity, 490.0 * 73.0 / 72.0, 1e-9));
	TestTrue(TEXT("apex 125.93 cm"), FMath::Abs(P.ApexOverTakeOffCm - 125.9264) < 1e-3);
	// A landing above the apex cannot be reached: refused, not clamped.
	TestFalse(TEXT("above the apex"), TheatreRouteJump::PlanGapJump(FVector::ZeroVector, FVector(200.0, 0.0, 200.0), 0.0,
		TheatreRouteJump::EFlightTimeRule::LaunchSpeed, 500.0, GRouteJumpTestDt, 980.0, P, Error));
	TestTrue(TEXT("says why"), Error.Contains(TEXT("apex")));
	return true;
}

ROUTE_JUMP_TEST(FRouteJumpRefusalsTest, "Rules.Refusals")
bool FRouteJumpRefusalsTest::RunTest(const FString&)
{
	TheatreRouteJump::FJumpPlan P;
	FString Error;
	TestFalse(TEXT("no horizontal distance"), TheatreRouteJump::PlanGapJump(FVector::ZeroVector, FVector(0.5, 0.0, 0.0), 160.0,
		TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P, Error));
	TestFalse(TEXT("no momentum"), TheatreRouteJump::PlanGapJump(FVector::ZeroVector, FVector(200.0, 0.0, 0.0), 0.0,
		TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P, Error));
	TestFalse(TEXT("flight over the cap"), TheatreRouteJump::PlanGapJump(FVector::ZeroVector, FVector(2000.0, 0.0, 0.0), 100.0,
		TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P, Error));
	TestFalse(TEXT("a drop needs lower ground"), TheatreRouteJump::PlanDropJump(FVector::ZeroVector, FVector(1.0, 0.0, 0.0), 160.0, 10.0,
		GRouteJumpTestDt, 980.0, P, Error));
	return true;
}

ROUTE_JUMP_TEST(FRouteJumpDropTest, "Rules.Drop")
bool FRouteJumpDropTest::RunTest(const FString&)
{
	TheatreRouteJump::FJumpPlan P;
	FString Error;
	// 100 cm drop at 160 cm/s: T0 = sqrt(200 / 980) = 0.4518 s -> the landing derived 72.3 cm on; N = round(32.53) = 33.
	TestTrue(TEXT("planned"), TheatreRouteJump::PlanDropJump(FVector(0.0, 0.0, 100.0), FVector(1.0, 0.0, 0.0), 160.0, 0.0, GRouteJumpTestDt, 980.0, P, Error));
	TestEqual(TEXT("N"), P.Steps, 33);
	TestTrue(TEXT("lands on the ground Z"), FMath::IsNearlyEqual(TheatreRouteJump::FeetAtStep(P, P.Steps).Z, 0.0, 1e-9));
	TestTrue(TEXT("landing derived along the walk"), FMath::Abs(P.Arc.LandingFeet.X - 160.0 * FMath::Sqrt(200.0 / 980.0)) < 1e-9);
	TestTrue(TEXT("quantising leaves only a small vertical launch"), FMath::Abs(P.Arc.VerticalVelocity) < 0.5 * 980.0 * GRouteJumpTestDt);
	return true;
}

ROUTE_JUMP_TEST(FRouteJumpSeamVelocityTest, "Rules.SeamVelocity")
bool FRouteJumpSeamVelocityTest::RunTest(const FString&)
{
	TheatreRouteJump::FJumpPlan P;
	FString Error;
	TestTrue(TEXT("planned"), TheatreRouteJump::PlanGapJump(FVector::ZeroVector, FVector(200.0, 0.0, 0.0), 400.0,
		TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P, Error));
	TestTrue(TEXT("step 0 = the launch velocity"), TheatreRouteJump::SeamVelocityAtStep(P, 0).Equals(P.Arc.VelocityAt(0.0), 1e-12));
	const FVector V3 = TheatreRouteJump::SeamVelocityAtStep(P, 3);
	const FVector D3 = (TheatreRouteJump::FeetAtStep(P, 3) - TheatreRouteJump::FeetAtStep(P, 2)) / P.Dt;
	TestTrue(TEXT("step k = the applied displacement / dt"), V3.Equals(D3, 1e-12));
	TestTrue(TEXT("touchdown Vz analytic"), FMath::IsNearlyEqual(P.TouchdownVzCmS, P.Arc.VelocityAt(P.Arc.FlightSeconds).Z, 1e-9));
	return true;
}

ROUTE_JUMP_TEST(FRouteJumpForecastTest, "Rules.Forecast")
bool FRouteJumpForecastTest::RunTest(const FString&)
{
	TheatreRouteJump::FJumpPlan P;
	FString Error;
	TestTrue(TEXT("planned"), TheatreRouteJump::PlanGapJump(FVector::ZeroVector, FVector(200.0, 0.0, 0.0), 400.0,
		TheatreRouteJump::EFlightTimeRule::Momentum, 0.0, GRouteJumpTestDt, 980.0, P, Error));
	FTheatreJumpArcForecast F;
	F.Arc = P.Arc;
	F.ExitSpeedCmS = 150.0;
	F.PostLandTravelCm = 100.0;
	TestTrue(TEXT("on the arc"), F.ForecastFeetAt(0.25).Equals(P.Arc.FeetAt(0.25), 1e-12));
	TestTrue(TEXT("walks on past the landing"), F.ForecastFeetAt(P.Arc.FlightSeconds + 0.5).Equals(FVector(275.0, 0.0, 0.0), 1e-9));
	TestTrue(TEXT("then stands"), F.ForecastFeetAt(P.Arc.FlightSeconds + 5.0).Equals(FVector(300.0, 0.0, 0.0), 1e-9));
	TestTrue(TEXT("standing velocity is zero"), F.ForecastVelocityAt(P.Arc.FlightSeconds + 5.0).IsZero());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
