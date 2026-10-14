// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Animation/AnimMontage.h"
#include "Blocking/TheatreRouteMontage.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 89a slice X1: the montage player lifted out of the spikes (TheatreRouteMontage). The spikes are its numeric regression
 *  (their CSVs byte-identical to the pre-lift runs); these tests pin the pure rules and, on the shipped GASP clips, the two numbers
 *  the passing spike runs printed.
 *    Theatre.Route.Montage.Rules.*   - pure (no asset).
 *    Theatre.Route.Montage.Content.* - loads the vault / mantle montages the spikes passed with.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Montage; Quit"
 */

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob.
	const TCHAR* GRouteMontageWalkVault = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Vault/AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Vault_1_0_walk_F_Rfoot");
	const TCHAR* GRouteMontageWalkMantle = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Mantle/AM_M_Neutral_Traversal_Mantle_1_0_walk_F_Rfoot.AM_M_Neutral_Traversal_Mantle_1_0_walk_F_Rfoot");
	const TCHAR* GRouteMontageStandMantle = TEXT("/TheatreLocomotion/Characters/UEFN_Mannequin/Animations/Traversal/Mantle/AM_M_Neutral_Traversal_Mantle_1_0_stand_F_Lfoot.AM_M_Neutral_Traversal_Mantle_1_0_stand_F_Lfoot");
}

#define ROUTE_MONTAGE_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Montage." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

ROUTE_MONTAGE_TEST(FRouteMontageHandOffRuleTest, "Rules.HandOff")
bool FRouteMontageHandOffRuleTest::RunTest(const FString&)
{
	const double Dt = 1.0 / 72.0;
	const double Half = 0.5 * 150.0 * Dt; // 150 cm/s -> half a step of travel
	// Hand-off distance 0 keeps the residual exact (Remaining - 0 == Remaining).
	TestTrue(TEXT("exactly half a step out: hand off"), TheatreRouteMontage::ReachedHandOff(Half, 0.0, 150.0f, Dt));
	TestFalse(TEXT("a little more than half a step out: keep walking"), TheatreRouteMontage::ReachedHandOff(Half + 0.01, 0.0, 150.0f, Dt));
	TestTrue(TEXT("already inside the hand-off distance: hand off"), TheatreRouteMontage::ReachedHandOff(390.0, 400.0, 150.0f, Dt));
	// Standing still: the half step uses 1 cm/s, never 0.
	TestTrue(TEXT("speed 0 uses 1 cm/s"), TheatreRouteMontage::ReachedHandOff(0.5 * Dt, 0.0, 0.0f, Dt));
	TestFalse(TEXT("speed 0 uses 1 cm/s (just past)"), TheatreRouteMontage::ReachedHandOff(0.5 * Dt + 1e-6, 0.0, 0.0f, Dt));
	return true;
}

ROUTE_MONTAGE_TEST(FRouteMontageTakeOffRuleTest, "Rules.TakeOff")
bool FRouteMontageTakeOffRuleTest::RunTest(const FString&)
{
	const FVector P = TheatreRouteMontage::TakeOffPoint(FVector(500.0, 100.0, 105.0), FVector(1.0, 0.0, 0.0), 120.0, 15.0);
	TestTrue(TEXT("moved back along the crossing, Z = ground"), P.Equals(FVector(380.0, 100.0, 15.0), 1e-9));
	return true;
}

ROUTE_MONTAGE_TEST(FRouteMontageRagdollRulesTest, "Rules.Ragdoll")
bool FRouteMontageRagdollRulesTest::RunTest(const FString&)
{
	TestTrue(TEXT("trigger at the notify time"), TheatreRouteMontage::ReachedRagdollTrigger(1.1026f, 1.1026f));
	TestFalse(TEXT("not before it"), TheatreRouteMontage::ReachedRagdollTrigger(1.0900f, 1.1026f));
	FTheatreRagdollStats St;
	TestFalse(TEXT("moving: no exit"), TheatreRouteMontage::ShouldExitRagdollToGetUp(St));
	St.RestStep = 79;
	TestTrue(TEXT("at rest: exit"), TheatreRouteMontage::ShouldExitRagdollToGetUp(St));
	St.RestStep = INDEX_NONE;
	St.bSettleCapReached = true;
	TestTrue(TEXT("settle cap: exit"), TheatreRouteMontage::ShouldExitRagdollToGetUp(St));
	// RULED 2026-10-11 ("yes to 0.5 cm / 1°") - a change here is a change to a lead ruling.
	TestEqual(TEXT("ragdoll tolerance cm"), TheatreRouteMontage::GRagdollDeterminismCm, 0.5);
	TestEqual(TEXT("ragdoll tolerance deg"), TheatreRouteMontage::GRagdollDeterminismDeg, 1.0);
	return true;
}

ROUTE_MONTAGE_TEST(FRouteMontageVaultTargetsTest, "Content.VaultTargets")
bool FRouteMontageVaultTargetsTest::RunTest(const FString&)
{
	UAnimMontage* M = LoadObject<UAnimMontage>(nullptr, GRouteMontageWalkVault);
	if (!TestNotNull(TEXT("walk vault loads"), M))
	{
		return false;
	}
	TheatreRouteMontage::FMontageFacts Facts;
	TheatreRouteMontage::ReadMontageFacts(M, Facts);
	TestTrue(TEXT("has root motion"), Facts.bHasRootMotion);
	const TheatreRouteMontage::FWarpWindow* FL = Facts.Windows.FindByPredicate([](const TheatreRouteMontage::FWarpWindow& W) { return W.Target == TheatreRouteMontage::FrontLedgeName(); });
	if (!TestNotNull(TEXT("a FrontLedge window"), FL))
	{
		return false;
	}
	TheatreRouteMontage::FRootTrackFacts Root;
	Facts.WindowEnd = FL->End; // the spike forces the "first window" to FrontLedge for traversal clips
	TheatreRouteMontage::ComputeRootTrackFacts(Facts, 1.0 / 72.0, TOptional<double>(), Root);
	TestTrue(TEXT("a walking entry speed (>= 30 cm/s)"), Root.WalkSpeedCmS >= 30.0);
	TestTrue(TEXT("a positive hand-off distance"), Root.DispToWarpEndCm > 0.0);

	// A 90 x 30 cm box crossed along +Y at Z 15: the targets sit on the ledges, every rotation looks along the crossing.
	TheatreRouteMontage::FTraversalLedges L;
	L.CrossDirection = FVector(0.0, 1.0, 0.0);
	L.FrontLedge = FVector(266.4, 926.2, 105.0);
	L.BackLedge = FVector(266.4, 956.2, 105.0);
	L.FloorZ = 15.0;
	TArray<TheatreRouteMontage::FWarpTarget> Targets;
	TheatreRouteMontage::FBackFloorInfo BF;
	TArray<int32> Skipped;
	FString Error;
	TestTrue(FString::Printf(TEXT("builds (%s)"), *Error), TheatreRouteMontage::BuildWarpTargets(Facts, L, Root.ApproachDirLocal, Targets, BF, Skipped, Error));
	const TheatreRouteMontage::FWarpTarget* T = TheatreRouteMontage::FindTarget(Targets, TheatreRouteMontage::FrontLedgeName());
	if (TestNotNull(TEXT("FrontLedge target"), T))
	{
		TestTrue(TEXT("on the front ledge"), T->Target.GetLocation().Equals(L.FrontLedge, 1e-9));
		TestTrue(TEXT("looks along the crossing (yaw 90)"), FMath::IsNearlyEqual(T->Target.GetRotation().Rotator().Yaw, 90.0, 1e-6));
	}
	return true;
}

ROUTE_MONTAGE_TEST(FRouteMontageMantleStopTest, "Content.MantleEarlyStop")
bool FRouteMontageMantleStopTest::RunTest(const FString&)
{
	UAnimMontage* M = LoadObject<UAnimMontage>(nullptr, GRouteMontageWalkMantle);
	if (!TestNotNull(TEXT("walk mantle loads"), M))
	{
		return false;
	}
	TheatreRouteMontage::FMontageFacts Facts;
	TheatreRouteMontage::ReadMontageFacts(M, Facts);
	const TheatreRouteMontage::FTraversalStop Stop = TheatreRouteMontage::ModelTraversalStop(Facts, FVector(0.0, 1.0, 0.0), 0.0);
	// RUNSHEET 2026-10-12 results (RUN-STATE): "CLIMB TOP models the stop at 1.6720" - GASP's stopper window start, not the clip's end.
	TestTrue(TEXT("stopped by GASP's stopper"), Stop.bByStopper);
	TestTrue(FString::Printf(TEXT("stop at 1.6720 (got %.5f)"), Stop.StopPos), FMath::Abs(Stop.StopPos - 1.6720f) <= 0.00006f);
	TestTrue(TEXT("the stop comes before the clip's end"), Stop.StopPos < Facts.Length);
	TestTrue(FString::Printf(TEXT("no refusal (%s)"), *Stop.Refusal), Stop.Refusal.IsEmpty());
	return true;
}

ROUTE_MONTAGE_TEST(FRouteMontageStandMantleStopTest, "Content.StandMantleConditionalStopper")
bool FRouteMontageStandMantleStopTest::RunTest(const FString&)
{
	// 2026-10-14, sc_02 sh002 rt_18fa3c3b: the standing mantle's ONLY stopper window (1.4212 s) is GASP's "With Movement Input". The
	// bake gives no movement input during a clip, so it never fires: the bake handed back 1.764 s after the hand-off (the 2.0 s clip's
	// auto blend-out at 1.75 s, seen one step later), the preview at 1.421 s. The model must say the auto blend-out.
	UAnimMontage* M = LoadObject<UAnimMontage>(nullptr, GRouteMontageStandMantle);
	if (!TestNotNull(TEXT("stand mantle loads"), M))
	{
		return false;
	}
	TheatreRouteMontage::FMontageFacts Facts;
	TheatreRouteMontage::ReadMontageFacts(M, Facts);
	const TheatreRouteMontage::FTraversalStop Stop = TheatreRouteMontage::ModelTraversalStop(Facts, FVector(0.0, 1.0, 0.0), 0.0);
	AddInfo(FString::Printf(TEXT("stand mantle: length %.4f, auto blend-out lead %.4f, stop %.4f (by stopper %d), stopper windows: %s"),
		Facts.Length, Facts.AutoBlendOutLead, Stop.StopPos, Stop.bByStopper ? 1 : 0, *Stop.Stoppers));
	TestTrue(FString::Printf(TEXT("no refusal (%s)"), *Stop.Refusal), Stop.Refusal.IsEmpty());
	TestTrue(FString::Printf(TEXT("a stopper window at 1.4212 (got %.5f)"), Stop.AnyStopperPos), FMath::Abs(Stop.AnyStopperPos - 1.4212f) <= 0.0002f);
	TestTrue(FString::Printf(TEXT("it is \"With Movement Input\" (%s)"), *Stop.Stoppers), Stop.Stoppers.Contains(TEXT("With Movement Input")));
	TestFalse(TEXT("not stopped by the stopper"), Stop.bByStopper);
	TestTrue(FString::Printf(TEXT("stop = the auto blend-out, length - lead (got %.5f, want %.5f)"), Stop.StopPos, Facts.Length - Facts.AutoBlendOutLead),
		FMath::IsNearlyEqual(Stop.StopPos, Facts.Length - Facts.AutoBlendOutLead, 1e-5f));
	return true;
}

ROUTE_MONTAGE_TEST(FRouteMontageStandMantleHeldInputTest, "Content.StandMantleHeldInput")
bool FRouteMontageStandMantleHeldInputTest::RunTest(const FString&)
{
	// Lead ruling 2026-10-14 ("absolutely"): a mantle whose route goes on from the top holds a movement intent through the clip, so the
	// same "With Movement Input" window FIRES - the stop is its window start (1.4212 s), not the auto blend-out.
	UAnimMontage* M = LoadObject<UAnimMontage>(nullptr, GRouteMontageStandMantle);
	if (!TestNotNull(TEXT("stand mantle loads"), M))
	{
		return false;
	}
	TheatreRouteMontage::FMontageFacts Facts;
	TheatreRouteMontage::ReadMontageFacts(M, Facts);
	const TheatreRouteMontage::FTraversalStop Stop = TheatreRouteMontage::ModelTraversalStop(Facts, FVector(0.0, 1.0, 0.0), 0.0, /*bMovementInput=*/true);
	AddInfo(FString::Printf(TEXT("stand mantle, held input: stop %.4f (by stopper %d), stopper windows: %s"), Stop.StopPos, Stop.bByStopper ? 1 : 0, *Stop.Stoppers));
	TestTrue(FString::Printf(TEXT("no refusal (%s)"), *Stop.Refusal), Stop.Refusal.IsEmpty());
	TestTrue(TEXT("stopped by the stopper"), Stop.bByStopper);
	TestTrue(FString::Printf(TEXT("stop at the window start 1.4212 (got %.5f)"), Stop.StopPos), FMath::Abs(Stop.StopPos - 1.4212f) <= 0.0002f);
	TestTrue(TEXT("before the auto blend-out"), Stop.StopPos < Facts.Length - Facts.AutoBlendOutLead);

	// The walk mantle's stop (Force Blend Out, 1.6720) does not depend on the input.
	if (UAnimMontage* Walk = LoadObject<UAnimMontage>(nullptr, GRouteMontageWalkMantle))
	{
		TheatreRouteMontage::FMontageFacts WalkFacts;
		TheatreRouteMontage::ReadMontageFacts(Walk, WalkFacts);
		const TheatreRouteMontage::FTraversalStop A = TheatreRouteMontage::ModelTraversalStop(WalkFacts, FVector(0.0, 1.0, 0.0), 0.0, false);
		const TheatreRouteMontage::FTraversalStop B = TheatreRouteMontage::ModelTraversalStop(WalkFacts, FVector(0.0, 1.0, 0.0), 0.0, true);
		TestTrue(FString::Printf(TEXT("walk mantle: the unconditional stop stays at 1.6720 and held input never makes it later (%.5f vs %.5f)"), A.StopPos, B.StopPos),
			A.StopPos >= B.StopPos && FMath::Abs(A.StopPos - 1.6720f) <= 0.00006f);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
