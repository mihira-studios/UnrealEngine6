// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreFightMath.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 95 slice C2: directed fights v1, the PURE maths (TheatreFightMath) - no world, no USD.
 *    Theatre.Fight.Pose.*      victim-anchored attacker placement
 *    Theatre.Fight.Offset.*    the pair offset from the interaction asset's two roles
 *    Theatre.Fight.Direction.* front / back / left / right
 *    Theatre.Fight.Pin.*       the attacker's clip start pinned to the victim's step
 *    Theatre.Fight.Approach.*  slow down (lead Q2), then leave later - never stand at contact (doc 95 "As built (no wait at contact)")
 *    Theatre.Fight.Departure.* where the slack is stood before the walk; the bake's run-time departure hold
 *    Theatre.Fight.Trim.*      the bake's closed-loop arrival control
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Fight; Quit"
 */

#define FIGHT_MATH_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Fight." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	constexpr double GFightTestDt = 1.0 / 72.0;

	TheatreFight::FPairOffset FightTestOffset(double X, double Y, double Z, double Yaw)
	{
		TheatreFight::FPairOffset O;
		O.AttackerInVictimCm = FVector(X, Y, Z);
		O.YawDeg = Yaw;
		return O;
	}

	/** The proxy's sim-mesh relative transform shape (TheatreCharacterProxy: (0,0,-half height), yaw -90). */
	FTransform FightTestMeshToActor(double HalfHeight = 90.0)
	{
		return FTransform(FRotator(0.0, -90.0, 0.0), FVector(0.0, 0.0, -HalfHeight));
	}

	/** Large ramps: a trapezoid's time is then L / C to within C / a. */
	TheatreGenAnimSolver::FGaitRow FightTestRow(double Cruise, double Accel = 1.0e6)
	{
		TheatreGenAnimSolver::FGaitRow R;
		R.NominalCruiseCmS = Cruise;
		R.StartAccelCmS2 = Accel;
		R.StopDecelCmS2 = Accel;
		return R;
	}

	TheatreFight::FApproachInput FightTestApproach(double LeaderStart)
	{
		// A 1000 cm run leg at 400 cm/s (2.5 s), walk floor 200 cm/s (5.0 s), arriving at 2.5 s, 0.2 s turn.
		TheatreFight::FApproachInput In;
		In.LegLengthCm = 1000.0;
		In.LegStartSpeedCmS = 0.0;
		In.NaturalTravelSec = 2.5;
		In.NaturalCruiseCmS = 400.0;
		In.ArriveSec = 2.5;
		In.TurnSec = 0.2;
		In.LeaderClipStartSec = LeaderStart;
		In.FloorRow = FightTestRow(200.0);
		In.LegGaitIndex = 1; // 400 cm/s is a run: not trimmed unless slowed into the walk
		return In;
	}

	/** The departure stop most tests use: START, named m001, no elastic idle. */
	TheatreFight::FDepartureStop FightTestStart()
	{
		TheatreFight::FDepartureStop S;
		S.MarkIndex = 0;
		S.Name = TEXT("m001");
		return S;
	}
}

// ---- Pose -------------------------------------------------------------------------------------------------------------------

FIGHT_MATH_TEST(FFightPoseBehindTest, "Pose.BehindTheVictim")
bool FFightPoseBehindTest::RunTest(const FString&)
{
	// Victim at (100, 200, 15) facing +Y (yaw 90). Attacker 80 cm behind, same facing.
	TheatreFight::FContactPose V;
	V.FeetCm = FVector(100.0, 200.0, 15.0);
	V.YawDeg = 90.0;
	const TheatreFight::FContactPose A = TheatreFight::AttackerPoseFromVictim(V, FightTestOffset(-80.0, 0.0, 0.0, 0.0));
	TestTrue(TEXT("behind a +Y-facing victim is -Y"), A.FeetCm.Equals(FVector(100.0, 120.0, 15.0), 1e-9));
	TestTrue(TEXT("same facing"), FMath::IsNearlyEqual(A.YawDeg, 90.0, 1e-9));

	// In front, facing back at the victim: yaw wraps into (-180, 180].
	const TheatreFight::FContactPose F = TheatreFight::AttackerPoseFromVictim(V, FightTestOffset(100.0, 0.0, 0.0, 180.0));
	TestTrue(TEXT("in front of a +Y-facing victim is +Y"), F.FeetCm.Equals(FVector(100.0, 300.0, 15.0), 1e-9));
	TestTrue(TEXT("90 + 180 wraps to -90"), FMath::IsNearlyEqual(F.YawDeg, -90.0, 1e-9));

	// Right of the victim (UE +Y in its frame) for a victim facing +X is world +Y.
	TheatreFight::FContactPose V0;
	const TheatreFight::FContactPose R = TheatreFight::AttackerPoseFromVictim(V0, FightTestOffset(0.0, 50.0, 0.0, -90.0));
	TestTrue(TEXT("victim's right, facing +X, is world +Y"), R.FeetCm.Equals(FVector(0.0, 50.0, 0.0), 1e-9));
	return true;
}

FIGHT_MATH_TEST(FFightPoseRoundTripTest, "Pose.RoundTrip")
bool FFightPoseRoundTripTest::RunTest(const FString&)
{
	const double Yaws[] = { -179.5, -135.0, -45.0, 0.0, 12.25, 90.0, 180.0 };
	const TheatreFight::FPairOffset Offsets[] = {
		FightTestOffset(-80.0, 0.0, 0.0, 0.0), FightTestOffset(65.5, -12.0, 0.4, 178.0), FightTestOffset(3.0, 91.0, -0.2, -93.5), FightTestOffset(0.0, 0.0, 0.0, 0.0) };
	double WorstCm = 0.0, WorstDeg = 0.0;
	for (const double Yaw : Yaws)
	{
		for (const TheatreFight::FPairOffset& O : Offsets)
		{
			TheatreFight::FContactPose V;
			V.FeetCm = FVector(-1234.5, 987.25, 15.0);
			V.YawDeg = Yaw;
			const TheatreFight::FContactPose Back = TheatreFight::VictimPoseFromAttacker(TheatreFight::AttackerPoseFromVictim(V, O), O);
			double Cm = 0.0, Deg = 0.0;
			TheatreFight::PoseDifference(V, Back, Cm, Deg);
			WorstCm = FMath::Max(WorstCm, Cm);
			WorstDeg = FMath::Max(WorstDeg, Deg);
			TestTrue(TEXT("round trip keeps Z"), FMath::IsNearlyEqual(Back.FeetCm.Z, V.FeetCm.Z, 1e-9));
		}
	}
	TestTrue(FString::Printf(TEXT("victim -> attacker -> victim within 1e-9 cm / 1e-9 deg (worst %.3g cm %.3g deg)"), WorstCm, WorstDeg), WorstCm < 1e-9 && WorstDeg < 1e-9);
	return true;
}

FIGHT_MATH_TEST(FFightPoseDifferenceWrapsTest, "Pose.DifferenceWraps")
bool FFightPoseDifferenceWrapsTest::RunTest(const FString&)
{
	TheatreFight::FContactPose A, B;
	A.YawDeg = 179.0;
	B.YawDeg = -179.0;
	B.FeetCm = FVector(3.0, 4.0, 50.0); // Z ignored
	double Cm = 0.0, Deg = 0.0;
	TheatreFight::PoseDifference(A, B, Cm, Deg);
	TestTrue(TEXT("planar distance"), FMath::IsNearlyEqual(Cm, 5.0, 1e-9));
	TestTrue(TEXT("179 vs -179 is 2 deg, not 358"), FMath::IsNearlyEqual(Deg, 2.0, 1e-9));
	return true;
}

// ---- Offset -----------------------------------------------------------------------------------------------------------------

FIGHT_MATH_TEST(FFightOffsetIdentityTest, "Offset.IdenticalRolesCoincide")
bool FFightOffsetIdentityTest::RunTest(const FString&)
{
	const TheatreFight::FPairRoleClip Same;
	for (const TheatreFight::EPairOffsetModel M : { TheatreFight::EPairOffsetModel::Gasp, TheatreFight::EPairOffsetModel::Track })
	{
		TheatreFight::FPairOffset O;
		FString Error;
		TestTrue(TEXT("computed"), TheatreFight::ComputePairOffset(Same, Same, FightTestMeshToActor(), M, O, Error));
		TestTrue(TEXT("zero offset"), O.AttackerInVictimCm.IsNearlyZero(1e-9) && FMath::IsNearlyZero(O.YawDeg, 1e-9) && FMath::IsNearlyZero(O.TiltDeg, 1e-6));
	}
	return true;
}

FIGHT_MATH_TEST(FFightOffsetMeshConjugationTest, "Offset.MeshFrameToActorFrame")
bool FFightOffsetMeshConjugationTest::RunTest(const FString&)
{
	// The UEFN mesh faces +Y in its own space; the proxy turns it -90 so the actor faces +X. An attacker authored 80 cm along the
	// mesh's -Y (behind, in mesh space) must come out 80 cm along the victim actor's -X (behind), whatever the half height.
	TheatreFight::FPairRoleClip A, V;
	A.Origin = FTransform(FVector(0.0, -80.0, 0.0));
	for (const double HalfHeight : { 0.0, 90.0, 123.4 })
	{
		TheatreFight::FPairOffset O;
		FString Error;
		TestTrue(TEXT("computed"), TheatreFight::ComputePairOffset(A, V, FightTestMeshToActor(HalfHeight), TheatreFight::EPairOffsetModel::Gasp, O, Error));
		TestTrue(FString::Printf(TEXT("half height %.1f: behind = actor -X (got %s)"), HalfHeight, *O.AttackerInVictimCm.ToCompactString()),
			O.AttackerInVictimCm.Equals(FVector(-80.0, 0.0, 0.0), 1e-6));
		TestTrue(TEXT("same facing"), FMath::IsNearlyZero(O.YawDeg, 1e-6));
	}

	// Facing each other: the attacker's Origin turned 180 about Z, 100 cm along the mesh's +Y (in front).
	A.Origin = FTransform(FRotator(0.0, 180.0, 0.0), FVector(0.0, 100.0, 0.0));
	TheatreFight::FPairOffset O;
	FString Error;
	TestTrue(TEXT("computed"), TheatreFight::ComputePairOffset(A, V, FightTestMeshToActor(), TheatreFight::EPairOffsetModel::Gasp, O, Error));
	TestTrue(TEXT("in front = actor +X"), O.AttackerInVictimCm.Equals(FVector(100.0, 0.0, 0.0), 1e-6));
	TestTrue(TEXT("faces the victim (yaw 180)"), FMath::IsNearlyEqual(FMath::Abs(O.YawDeg), 180.0, 1e-6));
	return true;
}

FIGHT_MATH_TEST(FFightOffsetModelsTest, "Offset.ModelsAgreeOnlyWithoutATrackStart")
bool FFightOffsetModelsTest::RunTest(const FString&)
{
	// The attacker's root TRACK starts 80 cm along the mesh's -Y (behind); both Origins identity; the victim's clip all identity.
	// This is the case the two readings disagree on - the probe's PAIR line prints both for the real assets.
	const FTransform Mesh = FightTestMeshToActor();
	TheatreFight::FPairRoleClip A, V;
	A.RootAtStart = FTransform(FVector(0.0, -80.0, 0.0));
	FString Error;

	// (1) Root locked at the first frame (lock == the track's start): the visible root already sits 80 cm behind the actor.
	A.RootLock = A.RootAtStart;
	TheatreFight::FPairOffset G1, T1;
	TestTrue(TEXT("gasp computed"), TheatreFight::ComputePairOffset(A, V, Mesh, TheatreFight::EPairOffsetModel::Gasp, G1, Error));
	TestTrue(TEXT("track computed"), TheatreFight::ComputePairOffset(A, V, Mesh, TheatreFight::EPairOffsetModel::Track, T1, Error));
	TestTrue(FString::Printf(TEXT("lock=first frame, track: the actors coincide (got %s)"), *T1.AttackerInVictimCm.ToCompactString()), T1.AttackerInVictimCm.IsNearlyZero(1e-6));
	TestTrue(FString::Printf(TEXT("lock=first frame, gasp: the actor moves 80 cm forward so the locked roots coincide (got %s)"), *G1.AttackerInVictimCm.ToCompactString()),
		G1.AttackerInVictimCm.Equals(FVector(80.0, 0.0, 0.0), 1e-6));

	// (2) Root locked at the reference pose (identity): the track's offset is dropped while playing, so the actor must carry it.
	A.RootLock = FTransform::Identity;
	TheatreFight::FPairOffset G2, T2;
	TestTrue(TEXT("gasp computed"), TheatreFight::ComputePairOffset(A, V, Mesh, TheatreFight::EPairOffsetModel::Gasp, G2, Error));
	TestTrue(TEXT("track computed"), TheatreFight::ComputePairOffset(A, V, Mesh, TheatreFight::EPairOffsetModel::Track, T2, Error));
	TestTrue(FString::Printf(TEXT("lock=ref pose, track: the attacker's actor 80 cm behind (got %s)"), *T2.AttackerInVictimCm.ToCompactString()),
		T2.AttackerInVictimCm.Equals(FVector(-80.0, 0.0, 0.0), 1e-6));
	TestTrue(TEXT("lock=ref pose, gasp: the actors coincide"), G2.AttackerInVictimCm.IsNearlyZero(1e-6));

	double Cm = 0.0, Deg = 0.0;
	TheatreFight::OffsetDifference(G2, T2, Cm, Deg);
	TestTrue(TEXT("the models differ by the track offset"), FMath::IsNearlyEqual(Cm, 80.0, 1e-6) && Cm > TheatreFight::GModelAgreeCm);

	// (3) No track offset (both starts identity, any Origins): the readings agree exactly.
	TheatreFight::FPairRoleClip A3, V3;
	A3.Origin = FTransform(FRotator(0.0, 30.0, 0.0), FVector(10.0, -75.0, 0.0));
	V3.Origin = FTransform(FRotator(0.0, -5.0, 0.0), FVector(2.0, 3.0, 0.0));
	TheatreFight::FPairOffset G3, T3;
	TestTrue(TEXT("gasp computed"), TheatreFight::ComputePairOffset(A3, V3, Mesh, TheatreFight::EPairOffsetModel::Gasp, G3, Error));
	TestTrue(TEXT("track computed"), TheatreFight::ComputePairOffset(A3, V3, Mesh, TheatreFight::EPairOffsetModel::Track, T3, Error));
	TheatreFight::OffsetDifference(G3, T3, Cm, Deg);
	TestTrue(TEXT("identity track starts: the models agree"), Cm < 1e-9 && Deg < 1e-9);
	return true;
}

FIGHT_MATH_TEST(FFightOffsetScaleRefusedTest, "Offset.ScaledRootRefused")
bool FFightOffsetScaleRefusedTest::RunTest(const FString&)
{
	TheatreFight::FPairRoleClip A, V;
	A.RootAtStart = FTransform(FQuat::Identity, FVector::ZeroVector, FVector(1.0, 1.0, 1.5));
	TheatreFight::FPairOffset O;
	FString Error;
	TestFalse(TEXT("a scaled root is refused"), TheatreFight::ComputePairOffset(A, V, FightTestMeshToActor(), TheatreFight::EPairOffsetModel::Track, O, Error));
	TestTrue(TEXT("the refusal names it"), Error.Contains(TEXT("attacker root at start")));
	return true;
}

FIGHT_MATH_TEST(FFightOffsetTiltReportedTest, "Offset.TiltReportedNotDropped")
bool FFightOffsetTiltReportedTest::RunTest(const FString&)
{
	TheatreFight::FPairRoleClip A, V;
	A.Origin = FTransform(FRotator(5.0, 0.0, 0.0), FVector(0.0, -80.0, 0.0)); // 5 deg pitch
	TheatreFight::FPairOffset O;
	FString Error;
	TestTrue(TEXT("computed (tilt is the caller's call)"), TheatreFight::ComputePairOffset(A, V, FightTestMeshToActor(), TheatreFight::EPairOffsetModel::Gasp, O, Error));
	TestTrue(FString::Printf(TEXT("tilt 5 deg reported (got %.4f)"), O.TiltDeg), FMath::IsNearlyEqual(O.TiltDeg, 5.0, 1e-3));
	TestTrue(TEXT("over the limit"), O.TiltDeg > TheatreFight::GMaxPairTiltDeg);
	return true;
}

// ---- Direction --------------------------------------------------------------------------------------------------------------

FIGHT_MATH_TEST(FFightDirectionTest, "Direction.Classify")
bool FFightDirectionTest::RunTest(const FString&)
{
	using TheatreFight::EPairDirection;
	struct FCase { double X, Y; EPairDirection Want; };
	const FCase Cases[] = {
		{ 100.0, 0.0, EPairDirection::Front }, { -80.0, 0.0, EPairDirection::Back }, { 0.0, 60.0, EPairDirection::Right }, { 0.0, -60.0, EPairDirection::Left },
		{ 50.0, 50.0, EPairDirection::Front }, { -50.0, 50.0, EPairDirection::Back }, { 50.0, -49.0, EPairDirection::Front }, { 49.0, -50.0, EPairDirection::Left },
		{ 0.0, 0.0, EPairDirection::Front } };
	for (const FCase& C : Cases)
	{
		double Angle = 0.0;
		const EPairDirection Got = TheatreFight::ClassifyDirection(FightTestOffset(C.X, C.Y, 0.0, 0.0), &Angle);
		TestEqual(FString::Printf(TEXT("(%.0f, %.0f) at %.1f deg"), C.X, C.Y, Angle), FString(TheatreFight::LexToString(Got)), FString(TheatreFight::LexToString(C.Want)));
	}
	EPairDirection P = EPairDirection::Front;
	TestTrue(TEXT("parse 'B'"), TheatreFight::ParsePairDirection(TEXT("B"), P) && P == EPairDirection::Back);
	TestTrue(TEXT("parse 'Left'"), TheatreFight::ParsePairDirection(TEXT("Left"), P) && P == EPairDirection::Left);
	TestFalse(TEXT("'up' is not a direction"), TheatreFight::ParsePairDirection(TEXT("up"), P));
	return true;
}

// ---- Pin --------------------------------------------------------------------------------------------------------------------

FIGHT_MATH_TEST(FFightPinStepRoundTripTest, "Pin.StepRoundTrip")
bool FFightPinStepRoundTripTest::RunTest(const FString&)
{
	// doc 95 R13: the seconds the record stores (Step * Dt, the bake's own expression) come back to the same step, over the whole
	// range a take can have: 5 s of pre-shot steps to an hour.
	int32 Bad = 0, First = 0;
	for (int32 K = -5 * 72; K <= 3600 * 72; ++K)
	{
		if (TheatreFight::SecondsToStep(TheatreFight::StepToSeconds(K, GFightTestDt), GFightTestDt) != K)
		{
			First = Bad++ == 0 ? K : First;
		}
	}
	TestEqual(FString::Printf(TEXT("every step round-trips (first bad %d)"), First), Bad, 0);
	TestEqual(TEXT("Dt 0 -> INDEX_NONE, never a guess"), TheatreFight::SecondsToStep(1.0, 0.0), INDEX_NONE);
	TestEqual(TEXT("half a step rounds to nearest"), TheatreFight::SecondsToStep(10.4 * GFightTestDt, GFightTestDt), 10);
	return true;
}

FIGHT_MATH_TEST(FFightPinHoldAndLateTest, "Pin.HoldAndLate")
bool FFightPinHoldAndLateTest::RunTest(const FString&)
{
	const TheatreFight::FPinnedStart Early = TheatreFight::PinFollowerStart(500, 470, GFightTestDt);
	TestEqual(TEXT("plays on the leader's play step"), Early.PlayStep, 500);
	TestEqual(TEXT("holds the difference"), Early.HoldSteps, 30);
	TestTrue(TEXT("hold seconds"), FMath::IsNearlyEqual(Early.HoldSeconds, 30.0 * GFightTestDt, 1e-12));
	TestFalse(TEXT("not late"), Early.bLate);

	const TheatreFight::FPinnedStart Exact = TheatreFight::PinFollowerStart(500, 500, GFightTestDt);
	TestTrue(TEXT("ready on the step itself: no hold, not late"), Exact.HoldSteps == 0 && !Exact.bLate);

	const TheatreFight::FPinnedStart Late = TheatreFight::PinFollowerStart(500, 503, GFightTestDt);
	TestTrue(TEXT("3 steps late"), Late.bLate && Late.LateSteps == 3 && Late.HoldSteps == 0);
	TestTrue(TEXT("late seconds"), FMath::IsNearlyEqual(Late.LateSeconds, 3.0 * GFightTestDt, 1e-12));
	TestEqual(TEXT("still names the leader's step"), Late.PlayStep, 500);
	return true;
}

// ---- Approach: slow down, leave later, arrive on the clip start (doc 95 "As built (no wait at contact)") -------------------------
// FightTestApproach: a 1000 cm RUN leg at 400 cm/s (2.5 s), walk floor 200 cm/s (5.0 s; the trim floor 160 cm/s = 6.25 s), arriving at
// 2.5 s, 0.2 s turn. Ramps are ~instant (1e6), so every trapezoid is L / C.

FIGHT_MATH_TEST(FFightApproachSlowsFirstTest, "Approach.SlowsFirst")
bool FFightApproachSlowsFirstTest::RunTest(const FString&)
{
	// Leader at 4.0 s: ready at 2.7 s -> 1.3 s slack, fits under the 5.0 s walk time -> all slowdown; nothing left to delay or stand.
	TheatreFight::FApproachInput In = FightTestApproach(4.0);
	In.Departure = FightTestStart();
	const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
	TestFalse(TEXT("not late"), P.bLate);
	TestTrue(TEXT("slowed"), P.bSlowed);
	TestTrue(FString::Printf(TEXT("travel = 2.5 + 1.3 (got %.6f)"), P.TravelSec), FMath::IsNearlyEqual(P.TravelSec, 3.8, 1e-9));
	TestTrue(TEXT("no wait, no departure delay, no trim"), P.WaitSec == 0.0 && P.DepartureDelaySec == 0.0 && P.TrimSec == 0.0 && !P.bContactWait);
	TestTrue(FString::Printf(TEXT("slowest = walk time ~5.0 s (got %.6f)"), P.SlowestTravelSec), FMath::IsNearlyEqual(P.SlowestTravelSec, 5.0, 1e-2));
	TestTrue(FString::Printf(TEXT("trim capacity = 6.25 - 3.8 (got %.6f)"), P.TrimCapacitySec), FMath::IsNearlyEqual(P.TrimCapacitySec, 2.45, 1e-2));
	return true;
}

FIGHT_MATH_TEST(FFightApproachThenLeavesLaterTest, "Approach.ThenLeavesLater")
bool FFightApproachThenLeavesLaterTest::RunTest(const FString&)
{
	// Leader at 7.0 s: 4.3 s slack; the walk takes the leg to ~5.0 s (2.5 s), the rest (~1.8 s) is stood BEFORE the walk - never at contact -
	// minus the 0.05 s margin the plan keeps for the bake's arrival control.
	TheatreFight::FApproachInput In = FightTestApproach(7.0);
	In.Departure = FightTestStart();
	const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
	TestTrue(TEXT("slowed to the floor"), P.bSlowed && FMath::IsNearlyEqual(P.TravelSec, P.SlowestTravelSec, 1e-12));
	TestTrue(TEXT("never below the walk: travel <= slowest"), P.TravelSec <= P.SlowestTravelSec);
	const double Rest = 4.3 - (P.SlowestTravelSec - 2.5);
	TestTrue(FString::Printf(TEXT("trim = the plan margin (got %.6f)"), P.TrimSec), FMath::IsNearlyEqual(P.TrimSec, TheatreFight::GArrivalPlanMarginSeconds, 1e-12));
	TestTrue(FString::Printf(TEXT("departure delay = rest - margin (got %.6f)"), P.DepartureDelaySec), FMath::IsNearlyEqual(P.DepartureDelaySec, Rest - TheatreFight::GArrivalPlanMarginSeconds, 1e-9));
	TestTrue(TEXT("at START, not elastic"), P.DepartureMarkIndex == 0 && P.DepartureMarkName == TEXT("m001") && !P.bDepartureElastic);
	TestTrue(TEXT("NO stand at contact"), P.WaitSec == 0.0 && !P.bContactWait);
	TestTrue(TEXT("the slack is all accounted for"), FMath::IsNearlyEqual((P.TravelSec - 2.5) + P.DepartureDelaySec + P.TrimSec + P.WaitSec, 4.3, 1e-9));
	return true;
}

FIGHT_MATH_TEST(FFightApproachElasticFirstTest, "Approach.ElasticIdleFirst")
bool FFightApproachElasticFirstTest::RunTest(const FString&)
{
	// Doc 94's early-follower order: a departure stop with an elastic idle absorbs the delay in that idle.
	TheatreFight::FApproachInput In = FightTestApproach(7.0);
	In.Departure.MarkIndex = 2;
	In.Departure.Name = TEXT("m003");
	In.Departure.bElastic = true;
	const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
	TestTrue(TEXT("delayed at m003, in its elastic idle"), P.DepartureDelaySec > 1.0 && P.DepartureMarkIndex == 2 && P.bDepartureElastic && P.DepartureMarkName == TEXT("m003"));
	TestTrue(TEXT("no stand at contact"), P.WaitSec == 0.0);
	return true;
}

FIGHT_MATH_TEST(FFightApproachLastResortTest, "Approach.LastResortStandsAtContact")
bool FFightApproachLastResortTest::RunTest(const FString&)
{
	// No stop before the takedown can wait: the trim takes all it can (6.25 - 5.0 = 1.25 s), only the rest is stood at contact - amber.
	TheatreFight::FApproachInput In = FightTestApproach(7.0);
	In.Departure.WhyNone = TEXT("the attacker's take starts moving, so there is no START to wait at");
	const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
	const double Rest = 4.3 - (P.SlowestTravelSec - 2.5);
	TestTrue(FString::Printf(TEXT("trim = its capacity (got %.6f of %.6f)"), P.TrimSec, P.TrimCapacitySec),
		FMath::IsNearlyEqual(P.TrimSec, P.TrimCapacitySec, 1e-12) && FMath::IsNearlyEqual(P.TrimCapacitySec, 1.25, 1e-2));
	TestTrue(FString::Printf(TEXT("wait = rest - trim (got %.6f)"), P.WaitSec), FMath::IsNearlyEqual(P.WaitSec, Rest - P.TrimSec, 1e-9));
	TestTrue(TEXT("amber, with the reason"), P.bContactWait && P.NoDepartureReason == In.Departure.WhyNone);
	TestTrue(TEXT("no departure delay"), P.DepartureDelaySec == 0.0 && P.DepartureMarkIndex == INDEX_NONE);
	return true;
}

FIGHT_MATH_TEST(FFightApproachNoReplanTest, "Approach.NoReplan")
bool FFightApproachNoReplanTest::RunTest(const FString&)
{
	// A take also re-timed by an "Arrive with": neither the slow-down nor a departure delay; a RUN leg has no trim -> all slack is stood.
	TheatreFight::FApproachInput In = FightTestApproach(4.0);
	In.Departure = FightTestStart();
	In.NoReplanReason = TEXT("re-timed by an Arrive with");
	const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
	TestTrue(TEXT("not slowed, says why"), !P.bSlowed && P.NoSlowReason == In.NoReplanReason);
	TestTrue(TEXT("no departure delay"), P.DepartureDelaySec == 0.0);
	TestTrue(FString::Printf(TEXT("a run is not trimmed: stands the whole 1.3 s (got %.6f)"), P.WaitSec), P.TrimCapacitySec == 0.0 && FMath::IsNearlyEqual(P.WaitSec, 1.3, 1e-9));
	TestTrue(TEXT("amber, same reason"), P.bContactWait && P.NoDepartureReason == In.NoReplanReason);
	return true;
}

FIGHT_MATH_TEST(FFightApproachLateTest, "Approach.Late")
bool FFightApproachLateTest::RunTest(const FString&)
{
	TheatreFight::FApproachInput In = FightTestApproach(2.6);
	In.Departure = FightTestStart();
	const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
	TestTrue(TEXT("late"), P.bLate);
	TestTrue(FString::Printf(TEXT("by 0.1 s (got %.6f)"), P.LateSec), FMath::IsNearlyEqual(P.LateSec, 0.1, 1e-9));
	TestTrue(TEXT("nothing slowed, delayed or stood"), !P.bSlowed && P.WaitSec == 0.0 && P.DepartureDelaySec == 0.0 && FMath::IsNearlyEqual(P.TravelSec, 2.5, 1e-12));
	return true;
}

FIGHT_MATH_TEST(FFightApproachCannotSlowTest, "Approach.LeavesLaterWhenItCannotSlow")
bool FFightApproachCannotSlowTest::RunTest(const FString&)
{
	{
		// Authored travel time on a run: never slowed, never trimmed -> the whole 1.3 s leaves later.
		TheatreFight::FApproachInput In = FightTestApproach(4.0);
		In.Departure = FightTestStart();
		In.bLegTimeAuthored = true;
		const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
		TestTrue(TEXT("authored: leaves 1.3 s later"), !P.bSlowed && !P.NoSlowReason.IsEmpty() && FMath::IsNearlyEqual(P.DepartureDelaySec, 1.3, 1e-9) && P.WaitSec == 0.0);
	}
	{
		// Already walking at the floor: not slowed; a walk is trimmed, so the plan keeps the margin and leaves the rest later.
		TheatreFight::FApproachInput In = FightTestApproach(4.0);
		In.Departure = FightTestStart();
		In.NaturalCruiseCmS = 200.0;
		In.LegGaitIndex = 0;
		const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
		TestTrue(TEXT("at the floor: margin + later departure"), !P.bSlowed && FMath::IsNearlyEqual(P.TrimSec, TheatreFight::GArrivalPlanMarginSeconds, 1e-12)
			&& FMath::IsNearlyEqual(P.DepartureDelaySec, 1.3 - TheatreFight::GArrivalPlanMarginSeconds, 1e-9) && P.WaitSec == 0.0);
	}
	{
		TheatreFight::FApproachInput In = FightTestApproach(4.0);
		In.Departure = FightTestStart();
		In.LegLengthCm = 0.0;
		const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
		TestTrue(TEXT("no leg: leaves 1.3 s later"), !P.bSlowed && P.TrimCapacitySec == 0.0 && FMath::IsNearlyEqual(P.DepartureDelaySec, 1.3, 1e-9));
	}
	{
		TheatreFight::FApproachInput In = FightTestApproach(2.7);
		In.Departure = FightTestStart();
		const TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
		TestTrue(TEXT("exactly on time: nothing"), !P.bLate && !P.bSlowed && P.WaitSec == 0.0 && P.DepartureDelaySec == 0.0 && P.TrimSec == 0.0);
	}
	return true;
}

FIGHT_MATH_TEST(FFightApproachOnTimeLimitTest, "Approach.StandIsAmberOnlyOverTheOnTimeLimit")
bool FFightApproachOnTimeLimitTest::RunTest(const FString&)
{
	// A run leg (no trim), no departure stop: the whole slack is a stand at contact. Amber only above GArrivalOnTimeSeconds (0.06 s).
	TheatreFight::FApproachInput In = FightTestApproach(0.0);
	In.bLegTimeAuthored = true;
	In.TurnSec = 0.25;
	In.LeaderClipStartSec = 2.75 + 0.05;
	TheatreFight::FApproachPlan P = TheatreFight::PlanApproach(In);
	TestTrue(FString::Printf(TEXT("a 0.05 s stand is on time (got %.6f)"), P.WaitSec), FMath::IsNearlyEqual(P.WaitSec, 0.05, 1e-9) && !P.bContactWait);
	In.LeaderClipStartSec = 2.75 + 0.07;
	P = TheatreFight::PlanApproach(In);
	TestTrue(FString::Printf(TEXT("a 0.07 s stand is amber (got %.6f)"), P.WaitSec), FMath::IsNearlyEqual(P.WaitSec, 0.07, 1e-9) && P.bContactWait);
	return true;
}

// ---- Departure stop + the bake's arrival control (pure) -------------------------------------------------------------------------

FIGHT_MATH_TEST(FFightDepartureStopTest, "Departure.FindStop")
bool FFightDepartureStopTest::RunTest(const FString&)
{
	auto Mk = [](const TCHAR* Name, bool bCanHold, bool bSynced = false, bool bElastic = false)
	{
		TheatreFight::FDepartureMarkInfo I;
		I.Name = Name;
		I.bCanHold = bCanHold;
		I.bSynced = bSynced;
		I.bElastic = bElastic;
		return I;
	};
	{
		const TArray<TheatreFight::FDepartureMarkInfo> M = { Mk(TEXT("m001"), true), Mk(TEXT("m002"), false), Mk(TEXT("m003"), false), Mk(TEXT("m004"), true) };
		const TheatreFight::FDepartureStop S = TheatreFight::FindDepartureStop(M, 3, false);
		TestTrue(TEXT("pass-throughs walked over -> START"), S.MarkIndex == 0 && S.Name == TEXT("m001") && S.WhyNone.IsEmpty());
	}
	{
		const TArray<TheatreFight::FDepartureMarkInfo> M = { Mk(TEXT("m001"), true), Mk(TEXT("m002"), true, false, true), Mk(TEXT("m003"), false), Mk(TEXT("m004"), true) };
		const TheatreFight::FDepartureStop S = TheatreFight::FindDepartureStop(M, 3, false);
		TestTrue(TEXT("the nearest STOP, its elastic idle carried"), S.MarkIndex == 1 && S.bElastic);
	}
	{
		const TArray<TheatreFight::FDepartureMarkInfo> M = { Mk(TEXT("m001"), true), Mk(TEXT("m002"), false, true), Mk(TEXT("m003"), true) };
		const TheatreFight::FDepartureStop S = TheatreFight::FindDepartureStop(M, 2, false);
		TestTrue(TEXT("an Arrive-with pass-through in between: nowhere"), S.MarkIndex == INDEX_NONE && S.WhyNone.Contains(TEXT("m002")));
	}
	{
		const TArray<TheatreFight::FDepartureMarkInfo> M = { Mk(TEXT("m001"), true, true), Mk(TEXT("m002"), true) };
		TestEqual(TEXT("a synced START can still leave later"), TheatreFight::FindDepartureStop(M, 1, false).MarkIndex, 0);
	}
	{
		const TArray<TheatreFight::FDepartureMarkInfo> M = { Mk(TEXT("m001"), true), Mk(TEXT("m002"), false), Mk(TEXT("m003"), true) };
		const TheatreFight::FDepartureStop S = TheatreFight::FindDepartureStop(M, 2, true);
		TestTrue(TEXT("a moving start cannot wait"), S.MarkIndex == INDEX_NONE && !S.WhyNone.IsEmpty());
		TestTrue(TEXT("contact on START: nowhere"), TheatreFight::FindDepartureStop(M, 0, false).MarkIndex == INDEX_NONE);
	}
	return true;
}

FIGHT_MATH_TEST(FFightTrimTest, "Trim.ArrivalControl")
bool FFightTrimTest::RunTest(const FString&)
{
	TheatreFight::FArrivalTrimInput In;
	In.RemainingCm = 200.0;
	In.StopDecelCmS2 = 500.0;
	In.LegCruiseCmS = 160.0;
	In.FloorCmS = 128.0;
	In.Dt = GFightTestDt;
	{
		// T = 1.5 s: v = a (T - sqrt(T^2 - 2 d / a)) = 147.9 cm/s, inside [floor, leg]; and T(v) = d / v + v / 2a is exactly 1.5.
		In.SecondsLeft = 1.5;
		const TheatreFight::FArrivalTrim T = TheatreFight::PlanArrivalTrim(In);
		const double Back = In.RemainingCm / T.RequiredCmS + T.RequiredCmS / (2.0 * In.StopDecelCmS2);
		TestTrue(FString::Printf(TEXT("required lands exactly on time (T(v) = %.9f)"), Back), FMath::IsNearlyEqual(Back, 1.5, 1e-9));
		TestTrue(FString::Printf(TEXT("cruise = required from rest (%.4f)"), T.CruiseCmS), FMath::IsNearlyEqual(T.CruiseCmS, T.RequiredCmS, 1e-9) && !T.bAtFloor && !T.bCannotMakeIt);
	}
	{
		// Moving at the leg's 160: the drop is limited to one step of the stop decel (no braking jerk).
		In.SecondsLeft = 1.5;
		In.CurrentSpeedCmS = 160.0;
		const TheatreFight::FArrivalTrim T = TheatreFight::PlanArrivalTrim(In);
		TestTrue(FString::Printf(TEXT("rate-limited to 160 - a dt (%.4f)"), T.CruiseCmS), FMath::IsNearlyEqual(T.CruiseCmS, 160.0 - 500.0 * GFightTestDt, 1e-9));
		In.CurrentSpeedCmS = 0.0;
	}
	{
		In.SecondsLeft = 2.0; // required 105.6 < floor 128
		const TheatreFight::FArrivalTrim T = TheatreFight::PlanArrivalTrim(In);
		TestTrue(FString::Printf(TEXT("held at the floor (%.4f, required %.4f)"), T.CruiseCmS, T.RequiredCmS), T.bAtFloor && T.CruiseCmS == 128.0 && T.RequiredCmS < 128.0);
	}
	{
		In.SecondsLeft = 0.5; // T^2 < 2 d / a
		const TheatreFight::FArrivalTrim T = TheatreFight::PlanArrivalTrim(In);
		TestTrue(TEXT("cannot make it: the leg's cruise, never faster"), T.bCannotMakeIt && T.CruiseCmS == 160.0);
	}
	{
		In.SecondsLeft = 1.2; // required 186 > leg 160
		const TheatreFight::FArrivalTrim T = TheatreFight::PlanArrivalTrim(In);
		TestTrue(TEXT("late-ish: capped at the leg's cruise"), !T.bCannotMakeIt && T.CruiseCmS == 160.0 && T.RequiredCmS > 160.0);
	}
	{
		In.SecondsLeft = 2.0;
		In.FloorCmS = 300.0; // a floor above the leg
		TestTrue(TEXT("a floor above the leg: the leg's cruise"), TheatreFight::PlanArrivalTrim(In).CruiseCmS == 160.0);
		In.FloorCmS = 128.0;
		In.SecondsLeft = 0.0;
		TestTrue(TEXT("no time left: cannot, the leg's cruise"), TheatreFight::PlanArrivalTrim(In).bCannotMakeIt);
	}
	return true;
}

FIGHT_MATH_TEST(FFightDepartureHoldTest, "Departure.RunTimeHold")
bool FFightDepartureHoldTest::RunTest(const FString&)
{
	// Leaving on step 100, the plan says ready 2.0 s (144 steps) later = step 244; target 300 -> 56 steps early; the trim takes 0.5 s (36).
	TestEqual(TEXT("stands only what the trim cannot take"), TheatreFight::DepartureHoldSteps(100, 2.0, 300, 0.5, GFightTestDt), 20);
	TestEqual(TEXT("inside the trim: no hold"), TheatreFight::DepartureHoldSteps(100, 2.0, 270, 0.5, GFightTestDt), 0);
	TestEqual(TEXT("late: no hold"), TheatreFight::DepartureHoldSteps(100, 2.0, 200, 0.5, GFightTestDt), 0);
	TestEqual(TEXT("no trim: the whole early part"), TheatreFight::DepartureHoldSteps(100, 2.0, 300, 0.0, GFightTestDt), 56);
	TestEqual(TEXT("Dt 0: never a guess"), TheatreFight::DepartureHoldSteps(100, 2.0, 300, 0.0, 0.0), 0);
	TestEqual(TEXT("no target: none"), TheatreFight::DepartureHoldSteps(100, 2.0, INDEX_NONE, 0.0, GFightTestDt), 0);
	return true;
}

FIGHT_MATH_TEST(FFightApproachFloorRowTest, "Approach.FloorRow")
bool FFightApproachFloorRowTest::RunTest(const FString&)
{
	TheatreGenAnimSolver::FGaitTable G;
	G.Rows[0] = FightTestRow(160.0, 300.0);
	G.Rows[1] = FightTestRow(375.0, 400.0);
	G.Rows[2] = FightTestRow(700.0, 456.6);
	G.RunFromCmS = 250.0;
	G.SprintFromCmS = 550.0;
	const TheatreGenAnimSolver::FGaitRow Auto = TheatreFight::SlowdownFloorRow(G, -1);
	TestTrue(TEXT("auto -> the walk row"), Auto.NominalCruiseCmS == 160.0 && Auto.StartAccelCmS2 == 300.0);
	TestTrue(TEXT("walk -> the walk row"), TheatreFight::SlowdownFloorRow(G, 0).NominalCruiseCmS == 160.0);
	const TheatreGenAnimSolver::FGaitRow Run = TheatreFight::SlowdownFloorRow(G, 1);
	TestTrue(TEXT("explicit run -> the run band edge with run's ramps"), Run.NominalCruiseCmS == 250.0 && Run.StartAccelCmS2 == 400.0);
	TestTrue(TEXT("explicit sprint -> the sprint band edge"), TheatreFight::SlowdownFloorRow(G, 2).NominalCruiseCmS == 550.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
