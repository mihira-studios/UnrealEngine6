// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteDetect.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 89 lead rulings 2026-10-13 ("DETECT AND SUGGEST", "CLIMB IS AUTOMATIC"): the pure detector (TheatreRouteDetect). Facts in by
 *  hand (what TheatreRouteTraversal's world probes would find), decisions out.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Detect; Quit"
 */

namespace
{
	namespace RouteDetectTestRD = TheatreRouteDetect;

	/** A mark in the middle of an upright box's top: box 200 x 200 footprint centred at X 600, TopZ tall; the nearest walkable point
	 *  120 cm toward -X at ground level (in front of the -X face). */
	RouteDetectTestRD::FClimbProbe RouteDetectTestOnBox(double TopZ)
	{
		RouteDetectTestRD::FClimbProbe P;
		P.Mark = FVector(600, 0, TopZ);
		P.SurfaceZ = TopZ;
		P.bReachable = false;
		P.NearestWalkable = FVector(480, 0, 0);
		P.ObstaclePath = TEXT("/world/sc_02/prp/box_1");
		TheatreRouteCrossing::FObstacleBox Box;
		Box.BoxToWorld = FTransform(FVector(600, 0, TopZ * 0.5));
		Box.HalfExtentCm = FVector(100, 100, TopZ * 0.5);
		P.ObstacleBox = Box;
		return P;
	}
}

#define ROUTE_DETECT_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Detect." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

ROUTE_DETECT_TEST(FRouteDetectMantleBoxTest, "Climb.MarkOn100cmBoxIsMantle")
bool FRouteDetectMantleBoxTest::RunTest(const FString&)
{
	const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestOnBox(100.0));
	TestTrue(FString::Printf(TEXT("needed (%s)"), *D.Reason), D.bNeeded);
	TestTrue(TEXT("mantle"), D.Class == RouteDetectTestRD::EClimbClass::Mantle);
	TestTrue(TEXT("rise 100"), D.RiseCm.IsSet() && FMath::IsNearlyEqual(*D.RiseCm, 100.0));
	TestEqual(TEXT("obstacle reported"), D.ObstaclePath, FString(TEXT("/world/sc_02/prp/box_1")));
	TestEqual(TEXT("face: the X face ..."), D.FaceAxis, 0);
	TestEqual(TEXT("... on the -X side (toward the walkable point)"), D.FaceSign, -1);
	TestTrue(TEXT("face normal -X"), D.FaceNormal.Equals(FVector(-1, 0, 0), 1e-9));
	TestEqual(TEXT("no warnings"), D.Warnings.Num(), 0);
	TestEqual(TEXT("fingerprint"), RouteDetectTestRD::ClimbFingerprint(D), FString(TEXT("mantle|/world/sc_02/prp/box_1|rise=100")));
	return true;
}

ROUTE_DETECT_TEST(FRouteDetectClimbBoxTest, "Climb.MarkOn200cmBoxIsClimb")
bool FRouteDetectClimbBoxTest::RunTest(const FString&)
{
	const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestOnBox(200.0));
	TestTrue(TEXT("needed"), D.bNeeded);
	TestTrue(TEXT("climb"), D.Class == RouteDetectTestRD::EClimbClass::Climb);
	TestEqual(TEXT("inside the guideline: no warning"), D.Warnings.Num(), 0);
	const RouteDetectTestRD::FClimbDetection Tall = RouteDetectTestRD::DetectClimb(RouteDetectTestOnBox(300.0));
	TestTrue(TEXT("300 cm: still a climb"), Tall.bNeeded && Tall.Class == RouteDetectTestRD::EClimbClass::Climb);
	TestEqual(TEXT("... with one warning (a guideline, never INVALID)"), Tall.Warnings.Num(), 1);
	return true;
}

ROUTE_DETECT_TEST(FRouteDetectStepTest, "Climb.ThirtyCmIsAStep")
bool FRouteDetectStepTest::RunTest(const FString&)
{
	const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestOnBox(30.0));
	TestFalse(TEXT("not needed"), D.bNeeded);
	TestTrue(TEXT("a step"), D.Class == RouteDetectTestRD::EClimbClass::Step);
	TestEqual(TEXT("fingerprint none"), RouteDetectTestRD::ClimbFingerprint(D), FString(TEXT("none")));

	RouteDetectTestRD::FClimbProbe Reachable = RouteDetectTestOnBox(100.0);
	Reachable.bReachable = true; // e.g. a platform with stairs: walked
	TestFalse(TEXT("reachable: nothing"), RouteDetectTestRD::DetectClimb(Reachable).bNeeded);

	RouteDetectTestRD::FClimbProbe Nothing = RouteDetectTestOnBox(100.0);
	Nothing.NearestWalkable.Reset();
	TestFalse(TEXT("nothing walkable near: no climb inferred"), RouteDetectTestRD::DetectClimb(Nothing).bNeeded);

	RouteDetectTestRD::FClimbProbe NoBox = RouteDetectTestOnBox(100.0);
	NoBox.ObstacleBox.Reset();
	const RouteDetectTestRD::FClimbDetection Unplaceable = RouteDetectTestRD::DetectClimb(NoBox);
	TestTrue(TEXT("no measurable obstacle: still needed, with a warning the planner turns into INVALID"), Unplaceable.bNeeded && Unplaceable.Warnings.Num() == 1);
	return true;
}

ROUTE_DETECT_TEST(FRouteDetectHysteresisTest, "Climb.HysteresisAtTheSplit")
bool FRouteDetectHysteresisTest::RunTest(const FString&)
{
	using RouteDetectTestRD::EClimbClass;
	bool bHeld = false;
	TestTrue(TEXT("152, no previous: climb"), RouteDetectTestRD::ClassifyRise(152.0, TOptional<EClimbClass>(), &bHeld) == EClimbClass::Climb && !bHeld);
	TestTrue(TEXT("152, previous mantle: mantle (held)"), RouteDetectTestRD::ClassifyRise(152.0, EClimbClass::Mantle, &bHeld) == EClimbClass::Mantle && bHeld);
	TestTrue(TEXT("156, previous mantle: climb (outside the band)"), RouteDetectTestRD::ClassifyRise(156.0, EClimbClass::Mantle, &bHeld) == EClimbClass::Climb && !bHeld);
	TestTrue(TEXT("148, previous climb: climb (held)"), RouteDetectTestRD::ClassifyRise(148.0, EClimbClass::Climb, &bHeld) == EClimbClass::Climb && bHeld);
	TestTrue(TEXT("148, no previous: mantle"), RouteDetectTestRD::ClassifyRise(148.0, TOptional<EClimbClass>()) == EClimbClass::Mantle);
	TestTrue(TEXT("150 exactly: mantle (inclusive split)"), RouteDetectTestRD::ClassifyRise(150.0, TOptional<EClimbClass>()) == EClimbClass::Mantle);
	TestTrue(TEXT("43, previous mantle: mantle (the step edge has a band too)"), RouteDetectTestRD::ClassifyRise(43.0, EClimbClass::Mantle) == EClimbClass::Mantle);
	TestTrue(TEXT("152, previous step: climb (a step is not a neighbour of the split)"), RouteDetectTestRD::ClassifyRise(152.0, EClimbClass::Step) == EClimbClass::Climb);

	// Through DetectClimb: the previous decision counts only for the SAME obstacle.
	const RouteDetectTestRD::FClimbProbe P = RouteDetectTestOnBox(152.0);
	TestTrue(TEXT("same obstacle: held"), RouteDetectTestRD::DetectClimb(P, EClimbClass::Mantle, P.ObstaclePath).Class == EClimbClass::Mantle);
	TestTrue(TEXT("another obstacle: a new decision"), RouteDetectTestRD::DetectClimb(P, EClimbClass::Mantle, TEXT("/world/sc_02/prp/other")).Class == EClimbClass::Climb);
	// Deterministic: the same facts give the same string.
	TestEqual(TEXT("deterministic fingerprint"), RouteDetectTestRD::ClimbFingerprint(RouteDetectTestRD::DetectClimb(P)),
		RouteDetectTestRD::ClimbFingerprint(RouteDetectTestRD::DetectClimb(P)));
	return true;
}

ROUTE_DETECT_TEST(FRouteDetectVaultTest, "Vault.BoxAcrossAStraightLeg")
bool FRouteDetectVaultTest::RunTest(const FString&)
{
	RouteDetectTestRD::FLineObstacle Box;
	Box.Path = TEXT("/world/sc_02/prp/dirtester_1");
	Box.Box.BoxToWorld = FTransform(FVector(600, 0, 50));
	Box.Box.HalfExtentCm = FVector(15, 100, 50);
	Box.GroundZ = 0.0;
	const FVector From(0, 0, 0), To(1200, 0, 0);
	const TArray<RouteDetectTestRD::FLineObstacle> One = { Box };
	const RouteDetectTestRD::FVaultSuggestion S = RouteDetectTestRD::DetectVault(2, From, To, One, 1440.0);
	TestTrue(FString::Printf(TEXT("suggested (%s)"), *S.Text), S.bSuggested);
	TestEqual(TEXT("the obstacle"), S.ObstaclePath, Box.Path);
	TestEqual(TEXT("height"), S.HeightCm, 100.0, 1e-6);
	TestEqual(TEXT("depth along the leg"), S.DepthCm, 30.0, 1e-6);
	TestEqual(TEXT("detour = walked - straight"), S.DetourCm, 240.0, 1e-6);
	TestTrue(TEXT("plain text names it"), S.Text.Contains(TEXT("dirtester_1")) && S.Text.Contains(TEXT("240")));

	RouteDetectTestRD::FLineObstacle Tall = Box;
	Tall.Box.BoxToWorld = FTransform(FVector(600, 0, 100));
	Tall.Box.HalfExtentCm = FVector(15, 100, 100);
	const TArray<RouteDetectTestRD::FLineObstacle> TallOnly = { Tall };
	const RouteDetectTestRD::FVaultSuggestion T = RouteDetectTestRD::DetectVault(2, From, To, TallOnly, 1440.0);
	TestFalse(TEXT("200 cm: no vault suggested"), T.bSuggested);
	TestEqual(TEXT("... and why"), T.Rejected.Num(), 1);

	const RouteDetectTestRD::FVaultSuggestion Miss = RouteDetectTestRD::DetectVault(2, From, FVector(0, 1200, 0), One, 1200.0);
	TestFalse(TEXT("a leg that misses the box: nothing"), Miss.bSuggested);
	const RouteDetectTestRD::FVaultSuggestion OnIt = RouteDetectTestRD::DetectVault(2, From, FVector(600, 0, 100), One, 700.0);
	TestFalse(TEXT("a leg ending ON the box: not a vault in the way (a climb / pass mark)"), OnIt.bSuggested);

	// The first obstacle in the way decides: a too-tall wall before the box blocks the suggestion.
	RouteDetectTestRD::FLineObstacle Wall = Tall;
	Wall.Path = TEXT("/world/sc_02/prp/wall_1");
	Wall.Box.BoxToWorld = FTransform(FVector(300, 0, 100));
	const TArray<RouteDetectTestRD::FLineObstacle> Both = { Box, Wall };
	TestFalse(TEXT("a wall first: no vault"), RouteDetectTestRD::DetectVault(2, From, To, Both, 1600.0).bSuggested);
	return true;
}

// ---- doc 91 step 1: legs that start on a top ----------------------------------------------------------------------------------

namespace
{
	/** The lead's course, around the climb: box B (top Z BTopZ) spans X [0, 500]; box C (top Z CTopZ) spans X [500, 700], both 200 wide.
	 *  The mark before (m3) stands on B's top at X 300, the mark (m4) on C's top at X 600. The nearest walkable point below C's top is the
	 *  FLOOR at X 480 (B's top was pruned from START's navmesh) - exactly what made the old rule measure from the floor. */
	RouteDetectTestRD::FClimbProbe RouteDetectTestTopToTop(double BTopZ, double CTopZ, RouteDetectTestRD::ELegProfile Profile, bool bJoined = false)
	{
		RouteDetectTestRD::FClimbProbe P;
		P.Mark = FVector(600, 0, CTopZ);
		P.SurfaceZ = CTopZ;
		P.bReachable = false;
		P.NearestWalkable = FVector(480, 0, 0);
		P.ObstaclePath = TEXT("/world/sc_02/prp/box_c");
		TheatreRouteCrossing::FObstacleBox Box;
		Box.BoxToWorld = FTransform(FVector(600, 0, CTopZ * 0.5));
		Box.HalfExtentCm = FVector(100, 100, CTopZ * 0.5);
		P.ObstacleBox = Box;
		RouteDetectTestRD::FLegFromTop Top;
		Top.Start = FVector(300, 0, BTopZ);
		Top.StartSurfaceZ = BTopZ;
		Top.bJoined = bJoined;
		Top.Profile = Profile;
		P.FromTop = Top;
		return P;
	}

	TArray<TOptional<double>> RouteDetectTestProfile(std::initializer_list<double> Zs)
	{
		TArray<TOptional<double>> Out;
		for (const double Z : Zs)
		{
			Out.Add(Z);
		}
		return Out;
	}
}

ROUTE_DETECT_TEST(FRouteDetectLegProfileTest, "LegProfile")
bool FRouteDetectLegProfileTest::RunTest(const FString&)
{
	using RouteDetectTestRD::ELegProfile;
	TestTrue(TEXT("no samples: unknown"), RouteDetectTestRD::ClassifyLegProfile(150.0, TArray<TOptional<double>>()) == ELegProfile::Unknown);
	TestTrue(TEXT("flat top: same surface"), RouteDetectTestRD::ClassifyLegProfile(150.0, RouteDetectTestProfile({ 150, 150, 150 })) == ELegProfile::SameSurface);
	TestTrue(TEXT("bumps under a step either way: same surface"), RouteDetectTestRD::ClassifyLegProfile(150.0, RouteDetectTestProfile({ 150, 190, 110, 150 })) == ELegProfile::SameSurface);
	TestTrue(TEXT("onto a taller box with no dip: rises first"), RouteDetectTestRD::ClassifyLegProfile(150.0, RouteDetectTestProfile({ 150, 150, 250, 250 })) == ELegProfile::RisesFirst);
	TestTrue(TEXT("exactly a step up: rises first (a rise of 45 is not a step)"), RouteDetectTestRD::ClassifyLegProfile(150.0, RouteDetectTestProfile({ 150, 195 })) == ELegProfile::RisesFirst);
	TestTrue(TEXT("a gap to the floor first, then up: dips first"), RouteDetectTestRD::ClassifyLegProfile(150.0, RouteDetectTestProfile({ 150, 0, 250 })) == ELegProfile::DipsFirst);
	TArray<TOptional<double>> Hole = RouteDetectTestProfile({ 150, 150 });
	Hole.Insert(TOptional<double>(), 1);
	TestTrue(TEXT("no ground under the line: dips first"), RouteDetectTestRD::ClassifyLegProfile(150.0, Hole) == ELegProfile::DipsFirst);
	return true;
}

ROUTE_DETECT_TEST(FRouteDetectLegStartsOnTopTest, "LegStartsOnTop")
bool FRouteDetectLegStartsOnTopTest::RunTest(const FString&)
{
	RouteDetectTestRD::FClimbProbe Top = RouteDetectTestOnBox(120.0);
	TestTrue(TEXT("a mark off START's walkable surface, on a top: the leg out of it starts on that top"), RouteDetectTestRD::LegStartsOnTop(Top, false));
	TestFalse(TEXT("... but not a vault / hurdle pass-through mark (its leg out starts at the landing)"), RouteDetectTestRD::LegStartsOnTop(Top, true));
	RouteDetectTestRD::FClimbProbe Floor = Top;
	Floor.bReachable = true;
	TestFalse(TEXT("a mark on START's walkable surface: today's rule"), RouteDetectTestRD::LegStartsOnTop(Floor, false));
	RouteDetectTestRD::FClimbProbe Nothing = Top;
	Nothing.SurfaceZ.Reset();
	TestFalse(TEXT("no surface under the mark: not a top"), RouteDetectTestRD::LegStartsOnTop(Nothing, false));
	return true;
}

ROUTE_DETECT_TEST(FRouteDetectWalkOnTopTest, "WalkOnTop")
bool FRouteDetectWalkOnTopTest::RunTest(const FString&)
{
	using RouteDetectTestRD::ELegProfile;
	// THE first break on the lead's course: a mark walked to on the top just mantled onto. Off START's navmesh (unreachable), with the
	// floor the nearest walkable point below - the old rule said "mantle" and the crossing then refused STARTS_INSIDE.
	RouteDetectTestRD::FClimbProbe OnB = RouteDetectTestTopToTop(120.0, 120.0, ELegProfile::SameSurface, /*bJoined*/ true);
	OnB.ObstaclePath = TEXT("/world/sc_02/prp/box_b");
	RouteDetectTestRD::FClimbProbe Old = OnB;
	Old.FromTop.Reset();
	TestTrue(TEXT("(the old rule, judged from START / the floor: an automatic mantle)"), RouteDetectTestRD::DetectClimb(Old).bNeeded);

	const RouteDetectTestRD::FClimbDetection Joined = RouteDetectTestRD::DetectClimb(OnB);
	TestFalse(FString::Printf(TEXT("joined to the mark before on the top: walked (%s)"), *Joined.Reason), Joined.bNeeded);
	TestTrue(TEXT("... judged from the top"), Joined.bFromTop);
	TestEqual(TEXT("... nothing to fingerprint"), RouteDetectTestRD::ClimbFingerprint(Joined), FString(TEXT("none")));

	// A small top with no navmesh left after erosion: not joined, but the ground along the leg never leaves the top.
	RouteDetectTestRD::FClimbProbe Eroded = OnB;
	Eroded.FromTop->bJoined = false;
	Eroded.FromTop->StartObstaclePath = OnB.ObstaclePath; // both ends on box_b's top
	Eroded.FromTop->bEveryMarkNavOk = true;
	const RouteDetectTestRD::FClimbDetection Straight = RouteDetectTestRD::DetectClimb(Eroded);
	TestFalse(FString::Printf(TEXT("same surface, no navmesh: walked straight on the top (%s)"), *Straight.Reason), Straight.bNeeded);
	TestTrue(TEXT("... flagged for the stitch's straight segment (doc 91 step 3)"), Straight.bWalkStraightOnTop);
	// Review fix 4: never straight through a wall - two different prims level with each other, or an every-mark build that failed.
	{
		RouteDetectTestRD::FClimbProbe Abutting = Eroded;
		Abutting.FromTop->StartObstaclePath = TEXT("/world/sc_02/prp/box_a");
		TestFalse(TEXT("ends on two different prims: not a straight walk"), RouteDetectTestRD::DetectClimb(Abutting).bWalkStraightOnTop);
		RouteDetectTestRD::FClimbProbe NoNav = Eroded;
		NoNav.FromTop->bEveryMarkNavOk = false;
		TestFalse(TEXT("the every-mark navmesh failed: not a straight walk"), RouteDetectTestRD::DetectClimb(NoNav).bWalkStraightOnTop);
	}
	TestFalse(TEXT("a JOINED walk on the top is a navmesh walk, not a straight one"), Joined.bWalkStraightOnTop);

	// Previous decisions (hysteresis memory) never turn a walk into a climb.
	TestFalse(TEXT("a previous mantle at this mark does not bring it back"),
		RouteDetectTestRD::DetectClimb(OnB, RouteDetectTestRD::EClimbClass::Mantle, OnB.ObstaclePath).bNeeded);
	return true;
}

ROUTE_DETECT_TEST(FRouteDetectClimbFromTopTest, "ClimbFromTop")
bool FRouteDetectClimbFromTopTest::RunTest(const FString&)
{
	using RouteDetectTestRD::EClimbClass;
	using RouteDetectTestRD::ELegProfile;
	// THE second break: C (250) beside B (150). Measured from the floor it is a 250 cm climb; from B's top - where the leg starts and
	// the take-off stands - it is a 100 cm mantle.
	{
		const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestTopToTop(150.0, 250.0, ELegProfile::RisesFirst));
		TestTrue(FString::Printf(TEXT("needed (%s)"), *D.Reason), D.bNeeded);
		TestTrue(TEXT("a mantle, not a climb"), D.Class == EClimbClass::Mantle);
		TestTrue(TEXT("rise 100 = C's top - B's top"), D.RiseCm.IsSet() && FMath::IsNearlyEqual(*D.RiseCm, 100.0));
		TestTrue(TEXT("measured from the top"), D.bFromTop);
		TestTrue(TEXT("the face toward the mark before (-X)"), D.FaceAxis == 0 && D.FaceSign == -1);
		TestEqual(TEXT("fingerprint"), RouteDetectTestRD::ClimbFingerprint(D), FString(TEXT("mantle|/world/sc_02/prp/box_c|rise=100")));
		TestTrue(TEXT("the reference is HeightReferenceZ (the one place it is chosen)"),
			FMath::IsNearlyEqual(*D.RiseCm, 250.0 - TheatreRouteCrossing::HeightReferenceZ(150.0)));
	}
	{
		// B 100, C 275: 175 from B's top - a climb, and inside the climb guideline (no warning; from the floor it would be 275).
		const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestTopToTop(100.0, 275.0, ELegProfile::RisesFirst));
		TestTrue(TEXT("175 from the top: a climb"), D.bNeeded && D.Class == EClimbClass::Climb);
		TestTrue(TEXT("rise 175"), D.RiseCm.IsSet() && FMath::IsNearlyEqual(*D.RiseCm, 175.0));
		TestEqual(TEXT("no warning"), D.Warnings.Num(), 0);
	}
	{
		// Hysteresis is the same rule from a top: 152 with a previous mantle on the same obstacle is held.
		const RouteDetectTestRD::FClimbProbe P = RouteDetectTestTopToTop(100.0, 252.0, ELegProfile::RisesFirst);
		TestTrue(TEXT("152 from the top, previous mantle: held"), RouteDetectTestRD::DetectClimb(P, EClimbClass::Mantle, P.ObstaclePath).Class == EClimbClass::Mantle);
	}
	{
		// A gap between the tops: not a climb from the top (jumping up is not offered) - nothing automatic, said plainly.
		const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestTopToTop(150.0, 250.0, ELegProfile::DipsFirst));
		TestFalse(FString::Printf(TEXT("across a gap: not a climb (%s)"), *D.Reason), D.bNeeded);
		TestTrue(TEXT("... the reason hands the leg to the jump decision (doc 91)"), D.Reason.Contains(TEXT("jump decision")));
	}
	{
		// Down from a top, not joined: never a climb (no climb-down; drops are doc 91 steps 2-3).
		const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestTopToTop(250.0, 150.0, ELegProfile::DipsFirst));
		TestFalse(TEXT("lower than the top: nothing automatic"), D.bNeeded);
	}
	{
		// A rise of less than a step from the top: walked.
		const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(RouteDetectTestTopToTop(150.0, 180.0, ELegProfile::SameSurface));
		TestFalse(TEXT("30 cm above the top: walked"), D.bNeeded);
	}
	{
		// A leg that starts on START's walkable surface (no FromTop) keeps the old rule exactly: the walkable point below.
		RouteDetectTestRD::FClimbProbe Floor = RouteDetectTestTopToTop(150.0, 250.0, ELegProfile::RisesFirst);
		Floor.FromTop.Reset();
		const RouteDetectTestRD::FClimbDetection D = RouteDetectTestRD::DetectClimb(Floor);
		TestTrue(TEXT("from the floor: a 250 cm climb, as before"), D.bNeeded && D.Class == EClimbClass::Climb && FMath::IsNearlyEqual(*D.RiseCm, 250.0));
		TestFalse(TEXT("... not from a top"), D.bFromTop);
	}
	return true;
}

#undef ROUTE_DETECT_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
