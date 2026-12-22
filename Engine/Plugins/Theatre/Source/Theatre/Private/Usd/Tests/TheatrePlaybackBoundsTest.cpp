// Copyright Mihira Visual Labs Pvt Ltd.

#include "Misc/AutomationTest.h"

#include "Algo/Reverse.h"

#include "Usd/TheatrePlaybackBounds.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Tests for the PURE arithmetic behind TheatrePlaybackBounds: the skin margin read off the bind pose, the smallest
 *  BoundsScale at which the engine's bind-pose box (scaled about its centre, as USkinnedMeshComponent::CalcMeshBound
 *  scales it) holds the current pose, and the grow-at-once / shrink-late rule. No world, no USD.
 *
 *  Run: Session Frontend -> Automation -> Theatre.PlaybackBounds, or
 *       -ExecCmds="Automation RunTests Theatre.PlaybackBounds; Quit"
 */

namespace
{
	/** The engine's box after BoundsScale: same centre, extent times Scale. Scale is rounded up by the same 1e-6 the
	 *  pass applies before writing it (so a bone exactly on the required box is not lost to one ULP). */
	FBox ScaledAboutCenter(const FBox& Box, double Scale)
	{
		const double Applied = Scale * (1.0 + 1e-6);
		return FBox(Box.GetCenter() - Box.GetExtent() * Applied, Box.GetCenter() + Box.GetExtent() * Applied);
	}

	/** A standing ~180 cm character's bind-pose box, root at the feet (component origin). */
	const FBox GStandingBox(FVector(-45.0, -25.0, 0.0), FVector(45.0, 25.0, 180.0));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatrePlaybackBoundsMarginTest, "Theatre.PlaybackBounds.SkinMargin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatrePlaybackBoundsMarginTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatrePlaybackBounds;
	const TArray<FVector> Joints = { FVector(0.0, 0.0, 0.0), FVector(0.0, 0.0, 95.0), FVector(0.0, 0.0, 160.0) };	// root, pelvis, head
	const TArray<FVector3f> Vertices = {
		FVector3f(10.0f, 0.0f, 0.0f),	// foot: 10 from the root
		FVector3f(0.0f, 0.0f, 175.0f),	// scalp: 15 above the head joint
		FVector3f(0.0f, 12.0f, 95.0f),	// hip: 12 from the pelvis
		FVector3f(0.0f, 0.0f, 127.5f),	// chest, halfway between pelvis and head: 32.5 from either - the worst
	};
	TestEqual(TEXT("farthest vertex from its nearest joint"), SkinReach(Vertices, Joints), 32.5, 1e-6);

	// The early break (stop scanning joints once a vertex cannot raise the maximum) must not depend on order.
	TArray<FVector3f> Reversed = Vertices;
	Algo::Reverse(Reversed);
	TestEqual(TEXT("order-independent"), SkinReach(Reversed, Joints), 32.5, 1e-6);

	// Regression (sh003, 2026-10-25): the first version read the margin off the mesh asset's bounds, which the USD
	// importer inflates (X/Y doubled, top +50% of the height). On this body that box's top sits ~105 above the head
	// joint, and that "margin" was logged as 10822 component units (~108 cm). The vertex-based reach ignores the box.
	TestTrue(TEXT("a sane few tens at most for a 175-tall body"), SkinReach(Vertices, Joints) < 40.0);

	// Component units are not always cm (a cm-authored asset on a metersPerUnit = 1 stage: component scale 0.01, so
	// everything in component space is 100x). The reach scales with the data and the required BoundsScale does not.
	TArray<FVector> Joints100;
	for (const FVector& Joint : Joints)
	{
		Joints100.Add(Joint * 100.0);
	}
	TArray<FVector3f> Vertices100;
	for (const FVector3f& Vertex : Vertices)
	{
		Vertices100.Add(Vertex * 100.0f);
	}
	const double Reach100 = SkinReach(Vertices100, Joints100);
	TestEqual(TEXT("reach scales with the units"), Reach100, 3250.0, 1e-3);
	const FBox Folded(FVector(-20.0, -15.0, 2.0), FVector(110.0, 15.0, 70.0));
	const FBox Folded100(Folded.Min * 100.0, Folded.Max * 100.0);
	const FBox Standing100(GStandingBox.Min * 100.0, GStandingBox.Max * 100.0);
	TestEqual(TEXT("BoundsScale is unit-free"),
		RequiredBoundsScale(Standing100, Folded100, Reach100), RequiredBoundsScale(GStandingBox, Folded, 32.5), 1e-9);

	TestEqual(TEXT("no vertices"), SkinReach(TArray<FVector3f>(), Joints), 0.0, 1e-9);
	TestEqual(TEXT("no joints"), SkinReach(Vertices, TArray<FVector>()), 0.0, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatrePlaybackBoundsRequiredTest, "Theatre.PlaybackBounds.RequiredScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatrePlaybackBoundsRequiredTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatrePlaybackBounds;
	constexpr double Margin = 15.0;

	// Standing, joints + margin exactly filling the box (X 30+15 = 45, Y 10+15 = 25, Z 15-15 = 0 and 165+15 = 180): nothing to do.
	const FBox Standing(FVector(-30.0, -10.0, 15.0), FVector(30.0, 10.0, 165.0));
	TestEqual(TEXT("standing pose needs 1"), RequiredBoundsScale(GStandingBox, Standing, Margin), 1.0, 1e-9);

	// The sh003 takedown victim's shape: folded low and forward of the root, pelvis ~110 cm ahead of the root bone.
	// Centre (0,0,90), half extents (45,25,90): +X needs 110+15 = 125 -> 125/45.
	const FBox Folded(FVector(-20.0, -15.0, 2.0), FVector(110.0, 15.0, 70.0));
	const double FoldedScale = RequiredBoundsScale(GStandingBox, Folded, Margin);
	TestEqual(TEXT("folded forward"), FoldedScale, 125.0 / 45.0, 1e-9);
	TestTrue(TEXT("folded pose (+margin) inside the scaled box"), ScaledAboutCenter(GStandingBox, FoldedScale).IsInsideOrOn(Folded.ExpandBy(Margin)));
	TestFalse(TEXT("...and NOT inside the unscaled box (the bug)"), GStandingBox.IsInsideOrOn(Folded.Max));

	// Lying flat on the floor along -Y: the -Y side drives it (centre y 0, head joint at y -175 -> 175+15 over 25).
	const FBox Lying(FVector(-20.0, -175.0, 0.0), FVector(20.0, 5.0, 25.0));
	const double LyingScale = RequiredBoundsScale(GStandingBox, Lying, Margin);
	TestEqual(TEXT("lying along -Y"), LyingScale, 190.0 / 25.0, 1e-9);
	TestTrue(TEXT("lying pose (+margin) inside the scaled box"), ScaledAboutCenter(GStandingBox, LyingScale).IsInsideOrOn(Lying.ExpandBy(Margin)));

	// Every result covers, on a spread of poses (including a body thrown far from a root that stayed put).
	const FBox Poses[] = {
		FBox(FVector(-200.0, -10.0, 0.0), FVector(-150.0, 10.0, 40.0)),
		FBox(FVector(300.0, 300.0, 0.0), FVector(480.0, 340.0, 60.0)),
		FBox(FVector(-5.0, -5.0, 150.0), FVector(5.0, 5.0, 400.0)),
		FBox(FVector(-1.0, -1.0, -50.0), FVector(1.0, 1.0, -10.0)),
	};
	for (const FBox& Pose : Poses)
	{
		const double Scale = RequiredBoundsScale(GStandingBox, Pose, Margin);
		TestTrue(*FString::Printf(TEXT("covers %s at %.4f"), *Pose.ToString(), Scale), ScaledAboutCenter(GStandingBox, Scale).IsInsideOrOn(Pose.ExpandBy(Margin)));
		TestTrue(TEXT("never below 1"), Scale >= 1.0);
	}

	// A flat asset axis (extent 0) is treated as 1 cm, never a division by zero.
	const FBox Flat(FVector(-50.0, -50.0, 0.0), FVector(50.0, 50.0, 0.0));
	const double FlatScale = RequiredBoundsScale(Flat, FBox(FVector(0.0, 0.0, 0.0), FVector(0.0, 0.0, 10.0)), 0.0);
	TestEqual(TEXT("flat axis uses 1 cm"), FlatScale, 10.0, 1e-9);

	TestEqual(TEXT("invalid unscaled box"), RequiredBoundsScale(FBox(ForceInit), Folded, Margin), 1.0, 1e-9);
	TestEqual(TEXT("invalid bone box"), RequiredBoundsScale(GStandingBox, FBox(ForceInit), Margin), 1.0, 1e-9);
	TestEqual(TEXT("negative margin is 0"), RequiredBoundsScale(GStandingBox, Standing, -100.0), 1.0, 1e-9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatrePlaybackBoundsNextTest, "Theatre.PlaybackBounds.NextScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatrePlaybackBoundsNextTest::RunTest(const FString& /*Parameters*/)
{
	using namespace TheatrePlaybackBounds;
	TestEqual(TEXT("grows at once, even by a hair"), NextBoundsScale(2.0, 2.0001), 2.0001, 1e-12);
	TestEqual(TEXT("holds within the shrink band"), NextBoundsScale(2.0, 1.95), 2.0, 1e-12);
	TestEqual(TEXT("shrinks once clearly below"), NextBoundsScale(2.0, 1.5), 1.5, 1e-12);
	TestEqual(TEXT("back to 1 when standing again"), NextBoundsScale(2.78, 1.0), 1.0, 1e-12);
	TestEqual(TEXT("never below 1"), NextBoundsScale(1.0, 0.5), 1.0, 1e-12);
	TestEqual(TEXT("unchanged stays exactly unchanged"), NextBoundsScale(1.0, 1.0), 1.0, 0.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
