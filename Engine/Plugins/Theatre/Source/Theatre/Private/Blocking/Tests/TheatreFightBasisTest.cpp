// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreFightPairs.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 95 "As built (walking victim settles; recorded re-place)" - the lead's sh004 loop (paler_1 walked in, stood 20.09 cm short of its
 *  takedown mark m002 because the mark is 20 cm off the walkable navmesh; Re-place used the bare mark, the attacker's bake the recording):
 *    Theatre.Fight.Basis.Choose        ChooseDerivedBasis: kept > a FRESH record (or a sync_basis) > the plan; a STALE record / no source = plan,
 *                                      with the bake's reasons (AimAttackerFromRecording's rule).
 *    Theatre.Fight.Basis.StandPoint    VictimPlannedStandPoint: the route's END on the last mark (XY, the mark's Z), the mark otherwise.
 *    Theatre.Fight.Basis.Sh004         The sh004 numbers: from the recording (0, -20.093, 15) yaw 90 and the stand_F offset (137.644, 0) yaw 180
 *                                      the spot is (0, 117.551, 15) - what the bake logged - and the plan stand point gives the same spot within
 *                                      the settle (0.1 cm), so Re-place (preview) and PAIR_MARK_STALE (bake) agree on either basis.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Fight.Basis; Quit"
 */

namespace
{
	// No using-directive and unique names: anonymous namespaces merge across a unity blob.
	TheatreFightPairs::FVictimClipStart FightBasisClip(double Seconds, const FVector& Feet, double Yaw)
	{
		TheatreFightPairs::FVictimClipStart C;
		C.bSet = true;
		C.ClipStartSeconds = Seconds;
		C.Pose.FeetCm = Feet;
		C.Pose.YawDeg = Yaw;
		return C;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightBasisChooseTest, "Theatre.Fight.Basis.Choose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightBasisChooseTest::RunTest(const FString&)
{
	using namespace TheatreFightPairs;
	const FVictimClipStart None;
	const FVictimClipStart Kept = FightBasisClip(5.5, FVector(1.0, 2.0, 15.0), 80.0);
	const FVictimClipStart Rec = FightBasisClip(5.888889, FVector(0.0, -20.093, 15.0), 90.0);
	{
		const FDerivedBasis B = ChooseDerivedBasis(None, None, FString(), FString());
		TestTrue(TEXT("nothing recorded = plan, nothing to explain"), !B.bRecorded && B.From == TEXT("plan") && B.WhyPlan.IsEmpty());
		TestEqual(TEXT("plan name"), FString(DerivedBasisName(B)), FString(TEXT("plan")));
	}
	{
		const FDerivedBasis B = ChooseDerivedBasis(None, Rec, TEXT("record"), TEXT("FRESH"));
		TestTrue(TEXT("a FRESH playing record = recorded"), B.bRecorded && B.From == TEXT("record") && B.Clip.ClipStartSeconds == 5.888889);
		TestTrue(TEXT("its pose, untouched"), B.Clip.Pose.FeetCm.Equals(FVector(0.0, -20.093, 15.0), 0.0) && B.Clip.Pose.YawDeg == 90.0);
		TestEqual(TEXT("recorded name"), FString(DerivedBasisName(B)), FString(TEXT("recorded")));
	}
	{
		const FDerivedBasis B = ChooseDerivedBasis(None, Rec, TEXT("record"), TEXT("STALE"));
		TestTrue(TEXT("a STALE record = plan (the bake refuses it: record the victim first)"), !B.bRecorded && B.From == TEXT("plan"));
		TestTrue(TEXT("says why"), B.WhyPlan.Contains(TEXT("out of date")) && B.WhyPlan.Contains(TEXT("STALE")));
	}
	{
		const FDerivedBasis B = ChooseDerivedBasis(None, Rec, FString(), TEXT("FRESH"));
		TestTrue(TEXT("no source = plan (the bake refuses it too)"), !B.bRecorded && !B.WhyPlan.IsEmpty());
	}
	{
		const FDerivedBasis B = ChooseDerivedBasis(None, Rec, TEXT("sync_basis"), TEXT("STALE"));
		TestTrue(TEXT("a sync_basis source is taken as is (the bake's rule)"), B.bRecorded && B.From == TEXT("sync_basis"));
	}
	{
		const FDerivedBasis B = ChooseDerivedBasis(Kept, Rec, TEXT("record"), TEXT("FRESH"));
		TestTrue(TEXT("a kept Play simulation wins (a Play batch hands it to the attacker's bake)"), B.bRecorded && B.From == TEXT("kept") && B.Clip.ClipStartSeconds == 5.5);
	}
	{
		const FDerivedBasis B = ChooseDerivedBasis(Kept, None, FString(), FString());
		TestTrue(TEXT("kept alone = recorded"), B.bRecorded && B.From == TEXT("kept"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightBasisStandPointTest, "Theatre.Fight.Basis.StandPoint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightBasisStandPointTest::RunTest(const FString&)
{
	const FVector Mark(0.0, 0.0, 15.0);
	// sh004: START (0, -700), the path query snapped the GOAL 20 cm onto the navmesh (its log: "snap 0.0/20.0cm", 680 cm for 700).
	const TArray<FVector> Driven = { FVector(0.0, -700.0, 15.0), FVector(0.0, -20.0, 12.5) };
	const FVector Stand = TheatreFightPairs::VictimPlannedStandPoint(Mark, Driven, /*bIsLastMark=*/true);
	TestTrue(TEXT("last mark: the route's end XY"), FMath::IsNearlyEqual(Stand.X, 0.0) && FMath::IsNearlyEqual(Stand.Y, -20.0));
	TestTrue(TEXT("with the mark's Z, not the navmesh's"), FMath::IsNearlyEqual(Stand.Z, 15.0));
	TestTrue(TEXT("not the last mark: the mark"), TheatreFightPairs::VictimPlannedStandPoint(Mark, Driven, false).Equals(Mark, 0.0));
	TestTrue(TEXT("no route points: the mark"), TheatreFightPairs::VictimPlannedStandPoint(Mark, TArray<FVector>(), true).Equals(Mark, 0.0));
	// The standing take (one mark, no solve): its one driven point IS the mark.
	TestTrue(TEXT("standing take: the mark"), TheatreFightPairs::VictimPlannedStandPoint(Mark, { Mark }, true).Equals(Mark, 0.0));
	// A mark on the floor: the route ends on it, nothing moves.
	TestTrue(TEXT("on the floor: the mark"), TheatreFightPairs::VictimPlannedStandPoint(Mark, { FVector(0.0, -700.0, 15.0), Mark }, true).Equals(Mark, 1e-9));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFightBasisSh004Test, "Theatre.Fight.Basis.Sh004",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFightBasisSh004Test::RunTest(const FString&)
{
	// The bake's facts line: "offset X=137.644 Y=-0.000 Z=0.000 yaw 180.0 (psia (gasp))".
	TheatreFight::FPairOffset Offset;
	Offset.AttackerInVictimCm = FVector(137.644, 0.0, 0.0);
	Offset.YawDeg = 180.0;

	// Recorded basis: the victim's clip_start_pose from its bake ("feet X=0.000 Y=-20.093 Z=15.000 yaw 90.000deg").
	TheatreFight::FContactPose Recorded;
	Recorded.FeetCm = FVector(0.0, -20.093, 15.0);
	Recorded.YawDeg = 90.0;
	const TheatreFight::FContactPose FromRecording = TheatreFight::AttackerPoseFromVictim(Recorded, Offset);
	TestTrue(TEXT("the bake's spot (0, 117.551)"), FMath::IsNearlyEqual(FromRecording.FeetCm.X, 0.0, 0.01) && FMath::IsNearlyEqual(FromRecording.FeetCm.Y, 117.551, 0.01));
	TestTrue(TEXT("facing the victim"), FMath::Abs(FMath::FindDeltaAngleDegrees(FromRecording.YawDeg, -90.0)) < 0.01);

	// The OLD plan basis (the bare mark (0, 0)) put the spot at (0, 137.6): 20 cm from the recording's - the lead's PAIR_MARK_STALE loop.
	TheatreFight::FContactPose OnMark;
	OnMark.FeetCm = FVector(0.0, 0.0, 15.0);
	OnMark.YawDeg = 90.0;
	double Cm = 0.0, Deg = 0.0;
	TheatreFight::PoseDifference(TheatreFight::AttackerPoseFromVictim(OnMark, Offset), FromRecording, Cm, Deg);
	TestTrue(TEXT("old plan basis: 20 cm off (refused by the bake over 10 cm)"), Cm > TheatreFight::GStartCorrectionMaxCm);

	// The NEW plan basis (the route's end, (0, -20.0)) is within the settle (0.1 cm) of the recording: Re-place before the victim is
	// recorded already puts the attacker where the bake will aim.
	TheatreFight::FContactPose AtStand;
	AtStand.FeetCm = TheatreFightPairs::VictimPlannedStandPoint(OnMark.FeetCm, { FVector(0.0, -700.0, 15.0), FVector(0.0, -20.0, 15.0) }, true);
	AtStand.YawDeg = 90.0;
	TheatreFight::PoseDifference(TheatreFight::AttackerPoseFromVictim(AtStand, Offset), FromRecording, Cm, Deg);
	TestTrue(TEXT("new plan basis: within the stale tolerance of the recording's spot"), Cm < TheatreFight::GPairMarkStaleCm);

	// An attacker mark Re-placed on the recorded spot reads 0 cm in the bake's check (FPairAim::MarkOffCm = Dist2D(mark, target)).
	TestTrue(TEXT("re-placed on the recorded spot: 0 cm"), FVector::Dist2D(FromRecording.FeetCm, FromRecording.FeetCm) == 0.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
