// Copyright 2026 Mihira Visual Labs

#include "Misc/AutomationTest.h"

#include "Blocking/TheatreRouteCrossing.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Doc 89a slice X2 (adapted to the lead's 2026-10-13 authoring change: the traversal is a MARK ON THE OBSTACLE): how a character
 *  crosses an obstacle at an obstacle mark (TheatreRouteCrossing). PURE - boxes, marks and an injected ground function, no world.
 *  Each test names the rule of the header it pins.
 *
 *  Run: -ExecCmds="Automation RunTests Theatre.Route.Crossing; Quit"
 */

namespace
{
	// No using-directive: anonymous namespaces merge across a unity blob.
	namespace RC = TheatreRouteCrossing;

	/** An upright box: centre, half extents, yaw / pitch (deg). */
	RC::FObstacleBox CrossingTestBox(const FVector& Centre, const FVector& Half, double YawDeg = 0.0, double PitchDeg = 0.0)
	{
		RC::FObstacleBox Box;
		Box.BoxToWorld = FTransform(FRotator(PitchDeg, YawDeg, 0.0), Centre);
		Box.HalfExtentCm = Half;
		return Box;
	}

	/** The test stage: flat ground at Z 0, the obstacle's top inside its footprint (it is stage ground), no ground for X in
	 *  [HoleMinX, HoleMaxX], and ground at FarZ for X >= FarFromX. */
	RC::FGroundQuery CrossingTestGround(const RC::FObstacleBox& Box, double HoleMinX = 1e9, double HoleMaxX = -1e9, double FarFromX = 1e9, double FarZ = 0.0)
	{
		return [Box, HoleMinX, HoleMaxX, FarFromX, FarZ](const FVector& P) -> TOptional<double>
		{
			const FVector L = Box.BoxToWorld.InverseTransformPositionNoScale(P);
			if (FMath::Abs(L.X) <= Box.HalfExtentCm.X && FMath::Abs(L.Y) <= Box.HalfExtentCm.Y)
			{
				return Box.BoxToWorld.GetLocation().Z + Box.HalfExtentCm.Z;
			}
			if (P.X >= HoleMinX && P.X <= HoleMaxX)
			{
				return TOptional<double>();
			}
			return P.X >= FarFromX ? FarZ : 0.0;
		};
	}

	/** The spike's vault box: 30 deep (X), 120 wide (Y), 100 tall, near face at X = 485. Vault mark O on its top, between P and N. */
	RC::FCrossingInput CrossingTestVault(const FVector& Prev = FVector(0, 0, 0), const FVector& Mark = FVector(500, 0, 100),
		const TOptional<FVector>& Next = FVector(1000, 0, 0))
	{
		RC::FCrossingInput In;
		In.Prev = Prev;
		In.Mark = Mark;
		In.Next = Next;
		In.Kind = RC::EEventKind::Vault;
		In.Obstacle = CrossingTestBox(FVector(500, 0, 50), FVector(15, 60, 50));
		In.GroundZAt = CrossingTestGround(In.Obstacle);
		In.AgentRadiusCm = 34.0;
		In.ObstacleName = TEXT("/world/sc_02/prp/vault_box");
		return In;
	}

	RC::FTraversalClipGeometry CrossingTestVaultClip()
	{
		RC::FTraversalClipGeometry C;
		C.TakeOffToLedgeCm = 120.0;
		C.LandingFromLedgeCm = 150.0;
		C.MaxClearDepthCm = 60.0;
		C.MinHeightCm = 50.0;
		C.MaxHeightCm = 120.0;
		C.ClipPath = TEXT("/Test/Vault.Vault");
		return C;
	}

	/** A mantle box: 200 deep (X), 120 wide, HeightCm tall, near face at X = 500. The mantle mark is on its top. */
	RC::FCrossingInput CrossingTestMantle(double HeightCm, const FVector& Mark)
	{
		RC::FCrossingInput In;
		In.Prev = FVector(0, 0, 0);
		In.Mark = Mark;
		In.Kind = RC::EEventKind::Mantle;
		In.Obstacle = CrossingTestBox(FVector(600, 0, HeightCm * 0.5), FVector(100, 60, HeightCm * 0.5));
		In.GroundZAt = CrossingTestGround(In.Obstacle);
		In.AgentRadiusCm = 34.0;
		return In;
	}

	RC::FCrossingResult CrossingTestPlace(const RC::FCrossingInput& In, const RC::FTraversalClipGeometry& Clip)
	{
		return RC::PlaceTakeOffAndLanding(In, RC::ResolveCrossingGeometry(In), Clip);
	}
}

#define ROUTE_CROSSING_TEST(Class, Name) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(Class, "Theatre.Route.Crossing." Name, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

ROUTE_CROSSING_TEST(FRouteCrossingSquareVaultTest, "Vault.SquareOn")
bool FRouteCrossingSquareVaultTest::RunTest(const FString&)
{
	const RC::FCrossingInput In = CrossingTestVault();
	const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
	if (!TestTrue(FString::Printf(TEXT("valid (%s %s)"), *G.Code, *G.Reason), G.bValid))
	{
		return false;
	}
	TestTrue(TEXT("front ledge = where the approach meets the near face, at the top"), G.CrossPoint.Equals(FVector(485, 0, 100), 1e-6));
	TestTrue(TEXT("direction into the obstacle"), G.CrossDirection.Equals(FVector(1, 0, 0), 1e-9));
	TestEqual(TEXT("height"), G.HeightCm, 100.0, 1e-9);
	TestEqual(TEXT("depth"), G.DepthCm, 30.0, 1e-9);
	TestEqual(TEXT("approach square-on"), G.ApproachObliqueDeg, 0.0, 1e-6);
	TestEqual(TEXT("exit square-on"), G.ExitObliqueDeg, 0.0, 1e-6);
	TestTrue(TEXT("class vault"), G.Class == RC::ETraversalClass::Vault);
	TestEqual(TEXT("inside every guideline: no warnings"), G.Warnings.Num(), 0);
	// Storage option 1: the pin to write is the obstacle mark itself and the square-on direction.
	TestTrue(TEXT("pin point = the obstacle mark"), G.PinPoint.Equals(In.Mark, 0.0));
	TestTrue(TEXT("pin direction = the crossing direction"), G.PinDirection.Equals(G.CrossDirection, 0.0));
	const RC::FCrossingResult R = RC::PlaceTakeOffAndLanding(In, G, CrossingTestVaultClip());
	TestTrue(FString::Printf(TEXT("placed (%s)"), *RC::Describe(R)), R.bValid);
	TestTrue(TEXT("take-off: 120 cm before the ledge, on the ground (on the leg into the mark)"), R.TakeOff.Equals(FVector(365, 0, 0), 1e-6));
	TestTrue(TEXT("landing: 150 cm past the ledge, on the far ground (on the leg out of it)"), R.Landing.Equals(FVector(635, 0, 0), 1e-6));
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingRotatedBoxTest, "Vault.RotatedBoxSameAnswer")
bool FRouteCrossingRotatedBoxTest::RunTest(const FString&)
{
	// The same footprint described as a box yawed 90 deg (its own X is world Y): the answer must not depend on the description.
	RC::FCrossingInput In = CrossingTestVault();
	In.Obstacle = CrossingTestBox(FVector(500, 0, 50), FVector(60, 15, 50), 90.0);
	In.GroundZAt = CrossingTestGround(In.Obstacle);
	const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
	TestTrue(FString::Printf(TEXT("valid (%s)"), *G.Reason), G.bValid);
	TestTrue(TEXT("same crossing point"), G.CrossPoint.Equals(FVector(485, 0, 100), 1e-6));
	TestTrue(TEXT("same direction"), G.CrossDirection.Equals(FVector(1, 0, 0), 1e-6));
	TestEqual(TEXT("same depth"), G.DepthCm, 30.0, 1e-6);
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingObliqueTest, "Vault.ObliqueApproachSquaresToTheFace")
bool FRouteCrossingObliqueTest::RunTest(const FString&)
{
	const FVector Mark(500, 0, 100);
	// 30 deg off square: valid, and the clip still runs square-on to the face (GASP's FrontLedge rule).
	const FVector Dir30(FMath::Cos(FMath::DegreesToRadians(30.0)), FMath::Sin(FMath::DegreesToRadians(30.0)), 0.0);
	RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(CrossingTestVault(FVector(500, 0, 0) - Dir30 * 400.0, Mark));
	TestTrue(FString::Printf(TEXT("30 deg valid (%s)"), *G.Reason), G.bValid);
	TestEqual(TEXT("30 deg measured"), G.ApproachObliqueDeg, 30.0, 1e-6);
	TestTrue(TEXT("direction is the face's, not the approach's"), G.CrossDirection.Equals(FVector(1, 0, 0), 1e-9));
	TestEqual(TEXT("ledge where the approach meets the face"), G.CrossPoint.Y, -15.0 * FMath::Tan(FMath::DegreesToRadians(30.0)), 1e-6);

	// 60 deg: refused; the limit is one named constant.
	const FVector Dir60(FMath::Cos(FMath::DegreesToRadians(60.0)), FMath::Sin(FMath::DegreesToRadians(60.0)), 0.0);
	G = RC::ResolveCrossingGeometry(CrossingTestVault(FVector(500, 0, 0) - Dir60 * 400.0, Mark));
	TestEqual(TEXT("60 deg approach refused"), G.Code, FString(RC::Codes::TooOblique));
	TestEqual(TEXT("the limit"), RC::GMaxObliqueDeg, 45.0);

	// The exit is held to the same limit.
	G = RC::ResolveCrossingGeometry(CrossingTestVault(FVector(0, 0, 0), Mark, FVector(500, 0, 0) + Dir60 * 500.0));
	TestEqual(FString::Printf(TEXT("60 deg exit refused (%s)"), *G.Reason), G.Code, FString(RC::Codes::ExitTooOblique));
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingInvalidMarksTest, "Invalid.MarkRules")
bool FRouteCrossingInvalidMarksTest::RunTest(const FString&)
{
	auto Expect = [this](const TCHAR* Label, const RC::FCrossingInput& In, const TCHAR* Code)
	{
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		TestFalse(FString::Printf(TEXT("%s: invalid"), Label), G.bValid);
		TestEqual(FString::Printf(TEXT("%s: code (%s)"), Label, *G.Reason), G.Code, FString(Code));
		TestFalse(FString::Printf(TEXT("%s: has a reason"), Label), G.Reason.IsEmpty());
	};
	Expect(TEXT("obstacle mark off the obstacle"), CrossingTestVault(FVector(0, 0, 0), FVector(600, 0, 0)), RC::Codes::MarkNotOverObstacle);
	Expect(TEXT("previous mark on the obstacle"), CrossingTestVault(FVector(505, 0, 100), FVector(495, 0, 100)), RC::Codes::StartsInside);
	Expect(TEXT("near the corner"), CrossingTestVault(FVector(0, 40, 0), FVector(500, 40, 100), FVector(1000, 40, 0)), RC::Codes::NearCorner);
	Expect(TEXT("degenerate"), CrossingTestVault(FVector(500, 0, 0), FVector(500, 0, 100)), RC::Codes::DegenerateLeg);
	Expect(TEXT("vault with no next mark"), CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 100), TOptional<FVector>()), RC::Codes::NoNextMark);
	Expect(TEXT("exit back the way it came"), CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 100), FVector(0, 50, 0)), RC::Codes::ExitNotFarSide);
	Expect(TEXT("exit over the side"), CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 100), FVector(500, 500, 0)), RC::Codes::ExitNotFarSide);
	Expect(TEXT("next mark on the obstacle"), CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 100), FVector(510, 0, 100)), RC::Codes::ExitNotFarSide);

	RC::FCrossingInput Tilted = CrossingTestVault();
	Tilted.Obstacle = CrossingTestBox(FVector(500, 0, 50), FVector(15, 60, 50), 0.0, 10.0);
	Tilted.GroundZAt = CrossingTestGround(Tilted.Obstacle);
	Expect(TEXT("tilted"), Tilted, RC::Codes::TiltedObstacle);

	RC::FCrossingInput Scaled = CrossingTestVault();
	Scaled.Obstacle.BoxToWorld.SetScale3D(FVector(2, 1, 1));
	Expect(TEXT("scale in the transform"), Scaled, RC::Codes::BadObstacle);

	RC::FCrossingInput Flat = CrossingTestVault();
	Flat.Obstacle.HalfExtentCm.Z = 0.0;
	Expect(TEXT("no bounds"), Flat, RC::Codes::BadObstacle);
	return true;
}

namespace
{
	/** Valid, and at least one warning contains Text. */
	bool CrossingTestWarns(const RC::FCrossingResult& R, const TCHAR* Text)
	{
		return R.bValid && R.Warnings.ContainsByPredicate([Text](const FString& W) { return W.Contains(Text); });
	}
}

ROUTE_CROSSING_TEST(FRouteCrossingPlacementTest, "Vault.PlacementRules")
bool FRouteCrossingPlacementTest::RunTest(const FString&)
{
	// Lead ruling 2026-10-13: "these sizes should be a guideline and not a rule" - outside a band = a warning, never INVALID.
	{
		RC::FCrossingInput In = CrossingTestVault(FVector(0, 0, 0), FVector(525, 0, 100));
		In.Obstacle = CrossingTestBox(FVector(525, 0, 50), FVector(40, 60, 50)); // 80 deep, near face still at 485
		In.GroundZAt = CrossingTestGround(In.Obstacle);
		const RC::FCrossingResult R = CrossingTestPlace(In, CrossingTestVaultClip());
		TestTrue(FString::Printf(TEXT("deeper than the guideline: plays, warned (%s)"), *RC::Describe(R)), CrossingTestWarns(R, TEXT("deeper than a vault is made for")));
		TestTrue(TEXT("deeper than the clip's listed clearance: warned"), CrossingTestWarns(R, TEXT("listed to clear")));
	}
	{
		RC::FTraversalClipGeometry Low = CrossingTestVaultClip();
		Low.MaxHeightCm = 80.0;
		TestTrue(TEXT("off the clip's listed band: plays, warned"), CrossingTestWarns(CrossingTestPlace(CrossingTestVault(), Low), TEXT("is listed for")));
	}
	TestTrue(TEXT("previous mark inside the take-off run: plays, warned"),
		CrossingTestWarns(CrossingTestPlace(CrossingTestVault(FVector(420, 0, 0)), CrossingTestVaultClip()), TEXT("step back to take off")));
	TestTrue(TEXT("next mark before the landing: plays, warned"),
		CrossingTestWarns(CrossingTestPlace(CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 100), FVector(550, 0, 0)), CrossingTestVaultClip()), TEXT("turn back")));
	{
		RC::FTraversalClipGeometry Short = CrossingTestVaultClip();
		Short.LandingFromLedgeCm = 20.0;
		TestEqual(TEXT("lands on the box"), CrossingTestPlace(CrossingTestVault(), Short).Code, FString(RC::Codes::NoRoomToLand));
	}
	TestEqual(TEXT("an invalid geometry passes through"),
		CrossingTestPlace(CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 100), TOptional<FVector>()), CrossingTestVaultClip()).Code, FString(RC::Codes::NoNextMark));
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingMantleClimbTest, "Mantle.ClimbByHeight")
bool FRouteCrossingMantleClimbTest::RunTest(const FString&)
{
	// RULED (lead D4, 2026-10-13): no climb kind; a mantle above 150 cm plays a climb. GASP's climb band ends at 275 cm (decoded).
	RC::ETraversalClass Class;
	FString Why;
	TestTrue(TEXT("100 = mantle"), RC::ClassifyTraversal(RC::EEventKind::Mantle, 100.0, Class, Why) && Class == RC::ETraversalClass::Mantle);
	TestTrue(TEXT("150 = mantle (inclusive)"), RC::ClassifyTraversal(RC::EEventKind::Mantle, 150.0, Class, Why) && Class == RC::ETraversalClass::Mantle);
	TestTrue(TEXT("150.5 = climb"), RC::ClassifyTraversal(RC::EEventKind::Mantle, 150.5, Class, Why) && Class == RC::ETraversalClass::Climb);
	TestTrue(TEXT("300 = still a climb (the 275 cm top is a guideline)"), RC::ClassifyTraversal(RC::EEventKind::Mantle, 300.0, Class, Why) && Class == RC::ETraversalClass::Climb);
	TestFalse(TEXT("0 refused: nothing to cross"), RC::ClassifyTraversal(RC::EEventKind::Vault, 0.0, Class, Why));
	TestEqual(TEXT("the split"), RC::GMantleClimbSplitCm, 150.0);
	RC::EEventKind Kind;
	TestFalse(TEXT("'climb' is not an authorable kind"), RC::ParseEventKind(TEXT("climb"), Kind));

	RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(CrossingTestMantle(100.0, FVector(650, 0, 100)));
	TestTrue(FString::Printf(TEXT("mantle valid (%s)"), *G.Reason), G.bValid && G.Class == RC::ETraversalClass::Mantle);
	G = RC::ResolveCrossingGeometry(CrossingTestMantle(250.0, FVector(650, 0, 250)));
	TestTrue(FString::Printf(TEXT("climb valid (%s)"), *G.Reason), G.bValid && G.Class == RC::ETraversalClass::Climb);
	TestEqual(TEXT("250 cm: inside the guideline, no warning"), G.Warnings.Num(), 0);
	G = RC::ResolveCrossingGeometry(CrossingTestMantle(300.0, FVector(650, 0, 300)));
	TestTrue(FString::Printf(TEXT("300 cm box: still a climb (%s)"), *G.Reason), G.bValid && G.Class == RC::ETraversalClass::Climb);
	TestTrue(TEXT("300 cm box: warned"), G.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("taller than a climb is made for")); }));
	// ON the top: over the footprint and nearer the top's height than the ground's.
	G = RC::ResolveCrossingGeometry(CrossingTestMantle(100.0, FVector(650, 0, 40)));
	TestEqual(TEXT("mark over the box but at ground-ish height"), G.Code, FString(RC::Codes::MarkNotOnTop));
	G = RC::ResolveCrossingGeometry(CrossingTestMantle(100.0, FVector(900, 0, 0)));
	TestEqual(TEXT("mark past the box"), G.Code, FString(RC::Codes::MarkNotOverObstacle));
	// No next mark is needed for a mantle: the character ends on the obstacle mark.
	TestFalse(TEXT("mantle without a next mark"), CrossingTestMantle(100.0, FVector(650, 0, 100)).Next.IsSet());
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingMantleLandingTest, "Mantle.LandsOnTheTop")
bool FRouteCrossingMantleLandingTest::RunTest(const FString&)
{
	RC::FTraversalClipGeometry Clip;
	Clip.TakeOffToLedgeCm = 100.0;
	Clip.LandingFromLedgeCm = 60.0;
	Clip.MinHeightCm = 0.0;
	Clip.MaxHeightCm = 150.0;
	{
		const RC::FCrossingResult R = CrossingTestPlace(CrossingTestMantle(100.0, FVector(650, 0, 100)), Clip);
		TestTrue(FString::Printf(TEXT("placed (%s)"), *RC::Describe(R)), R.bValid);
		TestTrue(TEXT("take-off on the ground"), R.TakeOff.Equals(FVector(400, 0, 0), 1e-6));
		TestTrue(TEXT("landing on the top"), R.Landing.Equals(FVector(560, 0, 100), 1e-6));
	}
	{
		// A top only 64 cm deep: 60 cm in leaves the feet 4 cm from the far edge, less than GLandingFeetMarginCm (10 cm).
		RC::FCrossingInput In = CrossingTestMantle(100.0, FVector(532, 0, 100));
		In.Obstacle = CrossingTestBox(FVector(532, 0, 50), FVector(32, 60, 50));
		In.GroundZAt = CrossingTestGround(In.Obstacle);
		TestEqual(TEXT("top too small"), CrossingTestPlace(In, Clip).Code, FString(RC::Codes::NoRoomToLand));
	}
	{
		// 2026-10-14, sh002 trailer_1: GASP's run mantle lands 24.8 cm onto the top - under the 34 cm agent radius, over the 10 cm
		// feet margin. It plays (the clip is authored that way); before, it was refused NO_ROOM_TO_LAND and the solve failed.
		RC::FTraversalClipGeometry RunClip = Clip;
		RunClip.LandingFromLedgeCm = 24.8;
		const RC::FCrossingResult R = CrossingTestPlace(CrossingTestMantle(100.0, FVector(650, 0, 100)), RunClip);
		TestTrue(FString::Printf(TEXT("a 24.8 cm landing is placed (%s)"), *RC::Describe(R)), R.bValid);
	}
	// Lead ruling 2026-10-13 ("yes, treat landing as arrival"): the mark nearer the edge than the landing is ARRIVED AT THE LANDING -
	// said on the card, never "step back to the mark".
	{
		const RC::FCrossingResult R = CrossingTestPlace(CrossingTestMantle(100.0, FVector(520, 0, 100)), Clip);
		TestTrue(TEXT("mark 20 cm in, landing 60 cm in: the landing is the arrival"), R.bValid && R.Arrival.bEndsOnTop && R.Arrival.bLandingIsArrival);
		TestEqual(TEXT("... 40 cm past the mark along the crossing"), R.Arrival.LandingPastMarkCm, 40.0, 1e-9);
		TestTrue(TEXT("... said in the lead's words"), CrossingTestWarns(R, TEXT("arrives at the landing, 40 cm past the mark")));
		TestFalse(TEXT("... and no step back"), CrossingTestWarns(R, TEXT("step back to the mark")));
	}
	{
		const RC::FCrossingResult R = CrossingTestPlace(CrossingTestMantle(100.0, FVector(650, 0, 100)), Clip);
		TestTrue(TEXT("mark 150 cm in, landing 60 cm in: short of the mark - the walk forward stays"), R.bValid && R.Arrival.bEndsOnTop && !R.Arrival.bLandingIsArrival);
		TestEqual(TEXT("... 90 cm short"), R.Arrival.LandingPastMarkCm, -90.0, 1e-9);
		TestFalse(TEXT("... nothing said about arriving at the landing"), CrossingTestWarns(R, TEXT("arrives at the landing")));
	}
	TestFalse(TEXT("a vault never arrives at its landing (its mark is crossed mid-clip)"),
		CrossingTestPlace(CrossingTestVault(), CrossingTestVaultClip()).Arrival.bEndsOnTop);
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingTopArrivalRuleTest, "Mantle.LandingIsArrivalRule")
bool FRouteCrossingTopArrivalRuleTest::RunTest(const FString&)
{
	// THE ONE RULE (ResolveTopArrival): along the crossing, landing >= mark - GLandingIsArrivalToleranceCm. Mantle box: near face X 500.
	const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(CrossingTestMantle(100.0, FVector(560, 0, 100)));
	if (!TestTrue(FString::Printf(TEXT("geometry valid (%s)"), *G.Reason), G.bValid))
	{
		return false;
	}
	const FVector Landing(560, 0, 100); // 60 cm in
	TestEqual(TEXT("the tolerance is one named constant"), RC::GLandingIsArrivalToleranceCm, 1.0);
	TestTrue(TEXT("landing ON the mark: arrival"), RC::ResolveTopArrival(G, FVector(560, 0, 100), Landing).bLandingIsArrival);
	TestTrue(TEXT("landing 0.5 cm short: arrival (inside the tolerance)"), RC::ResolveTopArrival(G, FVector(560.5, 0, 100), Landing).bLandingIsArrival);
	TestFalse(TEXT("landing 2 cm short: the walk forward"), RC::ResolveTopArrival(G, FVector(562, 0, 100), Landing).bLandingIsArrival);
	// Projected on the crossing: a mark off to the side but behind the landing is still arrived at the landing; the sideways part is
	// reported, not hidden.
	const RC::FTopArrival Side = RC::ResolveTopArrival(G, FVector(545, 20, 100), Landing);
	TestTrue(TEXT("mark 15 cm before the landing and 20 cm aside: arrival"), Side.bLandingIsArrival);
	TestEqual(TEXT("... 15 cm past along the crossing"), Side.LandingPastMarkCm, 15.0, 1e-9);
	TestEqual(TEXT("... 25 cm from the authored mark"), Side.LandingOffMarkCm, 25.0, 1e-9);
	TestTrue(TEXT("... the sentence carries both"), RC::DescribeTopArrival(Side) == TEXT("arrives at the landing, 15 cm past the mark (25 cm from it)"));
	TestTrue(TEXT("... no sentence when the landing is not the arrival"), RC::DescribeTopArrival(RC::ResolveTopArrival(G, FVector(562, 0, 100), Landing)).IsEmpty());
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingVaultGuidelineTest, "Vault.SizeIsAGuideline")
bool FRouteCrossingVaultGuidelineTest::RunTest(const FString&)
{
	// Lead ruling 2026-10-13: vault guideline ~70-110 cm tall, up to ~60 cm deep - outside it the vault still plays, with a warning.
	TestEqual(TEXT("guideline min"), RC::GVaultGuideMinHeightCm, 70.0);
	TestEqual(TEXT("guideline max"), RC::GVaultGuideMaxHeightCm, 110.0);
	TestEqual(TEXT("guideline depth"), RC::GVaultGuideMaxDepthCm, 60.0);
	{
		RC::FCrossingInput In = CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 130));
		In.Obstacle = CrossingTestBox(FVector(500, 0, 65), FVector(15, 60, 65)); // 130 cm tall
		In.GroundZAt = CrossingTestGround(In.Obstacle);
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		TestTrue(FString::Printf(TEXT("130 cm vault valid (%s)"), *G.Reason), G.bValid);
		TestTrue(TEXT("130 cm vault warned"), G.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("taller than a vault is made for")); }));
		TestTrue(TEXT("placed too, with the clip's own band warned"), CrossingTestWarns(RC::PlaceTakeOffAndLanding(In, G, CrossingTestVaultClip()), TEXT("is listed for")));
	}
	{
		RC::FCrossingInput In = CrossingTestVault(FVector(0, 0, 0), FVector(500, 0, 50));
		In.Obstacle = CrossingTestBox(FVector(500, 0, 25), FVector(15, 60, 25)); // 50 cm tall
		In.GroundZAt = CrossingTestGround(In.Obstacle);
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		TestTrue(TEXT("50 cm vault valid"), G.bValid);
		TestTrue(TEXT("50 cm vault warned"), G.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("lower than a vault is made for")); }));
	}
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingPinTest, "StoredPin")
bool FRouteCrossingPinTest::RunTest(const FString&)
{
	// Storage option 1: the event stores the obstacle mark and the square-on direction; a stale pin is loud, never re-derived silently.
	RC::FCrossingInput In = CrossingTestVault();
	In.StoredPinPoint = In.Mark;
	In.StoredPinDirection = FVector(1, 0, 0);
	TestTrue(TEXT("matching pin valid"), RC::ResolveCrossingGeometry(In).bValid);

	In.StoredPinPoint = In.Mark + FVector(0, 5, 0);
	TestEqual(TEXT("mark moved since the pin was written"), RC::ResolveCrossingGeometry(In).Code, FString(RC::Codes::PinStale));

	In.StoredPinPoint = In.Mark;
	In.StoredPinDirection = FVector(0.9, 0.1, 0.0);
	TestEqual(TEXT("direction no longer square-on"), RC::ResolveCrossingGeometry(In).Code, FString(RC::Codes::PinStale));

	In.StoredPinDirection.Reset();
	TestEqual(TEXT("point without direction"), RC::ResolveCrossingGeometry(In).Code, FString(RC::Codes::BadPin));
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingGroundTest, "Ground.Queried")
bool FRouteCrossingGroundTest::RunTest(const FString&)
{
	// Every ground height is asked of the injected stage-ground query - never assumed level.
	{
		RC::FCrossingInput In = CrossingTestVault();
		In.GroundZAt = CrossingTestGround(In.Obstacle, /*HoleMinX=*/440.0, /*HoleMaxX=*/480.0);
		TestEqual(TEXT("no ground in front of the face"), RC::ResolveCrossingGeometry(In).Code, FString(RC::Codes::NoGround));
	}
	{
		RC::FCrossingInput In = CrossingTestVault();
		In.GroundZAt = CrossingTestGround(In.Obstacle, /*HoleMinX=*/350.0, /*HoleMaxX=*/380.0);
		TestEqual(TEXT("no ground at the take-off"), CrossingTestPlace(In, CrossingTestVaultClip()).Code, FString(RC::Codes::NoGround));
	}
	{
		RC::FCrossingInput In = CrossingTestVault();
		In.GroundZAt = CrossingTestGround(In.Obstacle, /*HoleMinX=*/600.0, /*HoleMaxX=*/700.0);
		TestEqual(TEXT("no ground at the landing"), CrossingTestPlace(In, CrossingTestVaultClip()).Code, FString(RC::Codes::NoRoomToLand));
	}
	{
		// A far floor 20 cm lower: the landing stands on it; the height is still measured in front of the face.
		RC::FCrossingInput In = CrossingTestVault();
		In.GroundZAt = CrossingTestGround(In.Obstacle, 1e9, -1e9, /*FarFromX=*/520.0, /*FarZ=*/-20.0);
		const RC::FCrossingResult R = CrossingTestPlace(In, CrossingTestVaultClip());
		TestTrue(FString::Printf(TEXT("placed (%s)"), *RC::Describe(R)), R.bValid);
		TestEqual(TEXT("landing on the lower floor"), R.Landing.Z, -20.0, 1e-9);
		TestEqual(TEXT("height over the NEAR ground"), R.Geometry.HeightCm, 100.0, 1e-9);
	}
	{
		RC::FCrossingInput In = CrossingTestVault();
		In.GroundZAt = nullptr;
		TestEqual(TEXT("no query given"), RC::ResolveCrossingGeometry(In).Code, FString(RC::Codes::NoGround));
	}
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingDeterminismTest, "Deterministic")
bool FRouteCrossingDeterminismTest::RunTest(const FString&)
{
	// The preview and the bake call the same function on the same inputs: the answer must be bit-identical.
	const FVector Dir(FMath::Cos(0.3), FMath::Sin(0.3), 0.0);
	const RC::FCrossingInput In = CrossingTestVault(FVector(500, 0, 0) - Dir * 400.0);
	const RC::FCrossingResult A = CrossingTestPlace(In, CrossingTestVaultClip());
	const RC::FCrossingResult B = CrossingTestPlace(In, CrossingTestVaultClip());
	TestTrue(FString::Printf(TEXT("valid (%s)"), *A.Reason), A.bValid);
	TestTrue(TEXT("identical"), A.TakeOff == B.TakeOff && A.Landing == B.Landing && A.Geometry.CrossPoint == B.Geometry.CrossPoint
		&& RC::Describe(A) == RC::Describe(B));
	return true;
}

// ---- lead 2026-10-14: "i should be able to designate a climb from wherever i want"; height = top - the TAKE-OFF's surface -------

namespace
{
	/** Box B (top BTopZ) spans X [0, BEndX]; box C (top CTopZ) spans X [500, 700]; both 120 wide; floor at Z 0 elsewhere. P stands on
	 *  B's top at X 300, the climb mark O on C's top at X 600. A STORED mantle (no ForcedClass): the director's own choice. */
	RC::FCrossingInput CrossingTestTopToTop(double BTopZ, double CTopZ, double BEndX = 500.0)
	{
		RC::FCrossingInput In;
		In.Prev = FVector(300, 0, BTopZ);
		In.Mark = FVector(600, 0, CTopZ);
		In.Kind = RC::EEventKind::Mantle;
		In.Obstacle = CrossingTestBox(FVector(600, 0, CTopZ * 0.5), FVector(100, 60, CTopZ * 0.5));
		const RC::FObstacleBox C = In.Obstacle;
		const RC::FObstacleBox B = CrossingTestBox(FVector(BEndX * 0.5, 0, BTopZ * 0.5), FVector(BEndX * 0.5, 60, BTopZ * 0.5));
		In.GroundZAt = [B, C](const FVector& P) -> TOptional<double>
		{
			for (const RC::FObstacleBox& Box : { C, B })
			{
				const FVector L = Box.BoxToWorld.InverseTransformPositionNoScale(P);
				if (FMath::Abs(L.X) <= Box.HalfExtentCm.X && FMath::Abs(L.Y) <= Box.HalfExtentCm.Y)
				{
					return Box.BoxToWorld.GetLocation().Z + Box.HalfExtentCm.Z;
				}
			}
			return 0.0;
		};
		In.AgentRadiusCm = 34.0;
		In.ObstacleName = TEXT("box_c");
		return In;
	}

	RC::FTraversalClipGeometry CrossingTestMantleClip()
	{
		RC::FTraversalClipGeometry Clip;
		Clip.TakeOffToLedgeCm = 100.0;
		Clip.LandingFromLedgeCm = 60.0;
		Clip.MinHeightCm = 0.0;
		Clip.MaxHeightCm = 150.0;
		Clip.ClipPath = TEXT("/Test/Mantle.Mantle");
		return Clip;
	}
}

ROUTE_CROSSING_TEST(FRouteCrossingStoredClimbFromTopTest, "Mantle.StoredClimbFromABoxTop")
bool FRouteCrossingStoredClimbFromTopTest::RunTest(const FString&)
{
	// B (150) against C (250): the leg starts on B's top, the take-off stands on it, the height is 100 - a mantle, not a 250 climb.
	{
		const RC::FCrossingInput In = CrossingTestTopToTop(150.0, 250.0);
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		if (!TestTrue(FString::Printf(TEXT("valid from B's top (%s %s)"), *G.Code, *G.Reason), G.bValid))
		{
			return false;
		}
		TestEqual(TEXT("height from B's top"), G.HeightCm, 100.0, 1e-9);
		TestTrue(TEXT("a mantle"), G.Class == RC::ETraversalClass::Mantle);
		TestEqual(TEXT("the floor of the traversal is B's top"), G.NearGroundZ, 150.0, 1e-9);
		const RC::FCrossingResult R = RC::PlaceTakeOffAndLanding(In, G, CrossingTestMantleClip());
		TestTrue(FString::Printf(TEXT("placed (%s)"), *RC::Describe(R)), R.bValid);
		TestTrue(TEXT("take-off on B's top"), R.TakeOff.Equals(FVector(400, 0, 150), 1e-6));
		TestTrue(TEXT("landing on C's top"), R.Landing.Equals(FVector(560, 0, 250), 1e-6));
		double Surface = 0.0;
		TestFalse(TEXT("the take-off stands where the height was measured: one pass"), RC::WantsTakeOffSurfacePass(In, R, Surface));
	}
	// A 60 cm gap between B (ending at X 440) and C: the ground in front of C's face is the floor, but the take-off (100 cm back) stands
	// on B's top. First pass: 250 from the floor (a climb). The take-off surface rule re-measures from B's top: 100, a mantle.
	{
		const RC::FCrossingInput In = CrossingTestTopToTop(150.0, 250.0, 440.0);
		const RC::FCrossingGeometry G1 = RC::ResolveCrossingGeometry(In);
		TestTrue(TEXT("first estimate: the floor in front of the face"), G1.bValid && FMath::IsNearlyEqual(G1.HeightCm, 250.0) && G1.Class == RC::ETraversalClass::Climb);
		const RC::FCrossingResult R1 = RC::PlaceTakeOffAndLanding(In, G1, CrossingTestMantleClip());
		double Surface = 0.0;
		if (!TestTrue(TEXT("the take-off stands on another surface: a second pass"), RC::WantsTakeOffSurfacePass(In, R1, Surface)))
		{
			return false;
		}
		TestEqual(TEXT("... from B's top"), Surface, 150.0, 1e-9);
		RC::FCrossingInput Second = In;
		Second.TakeOffSurfaceZ = Surface;
		const RC::FCrossingGeometry G2 = RC::ResolveCrossingGeometry(Second);
		TestTrue(TEXT("second pass: 100 from the take-off's surface, a mantle"), G2.bValid && FMath::IsNearlyEqual(G2.HeightCm, 100.0) && G2.Class == RC::ETraversalClass::Mantle);
		TestTrue(TEXT("... said where it came from"), G2.bHeightFromTakeOff && FMath::IsNearlyEqual(G2.FaceGroundZ, 0.0) && FMath::IsNearlyEqual(G2.NearGroundZ, 150.0));
		const RC::FCrossingResult R2 = RC::PlaceTakeOffAndLanding(Second, G2, CrossingTestMantleClip());
		TestTrue(FString::Printf(TEXT("placed (%s)"), *RC::Describe(R2)), R2.bValid);
		TestFalse(TEXT("never a third pass"), RC::WantsTakeOffSurfacePass(Second, R2, Surface));
	}
	// The one refusal kept: the approach starting inside the SAME obstacle.
	{
		RC::FCrossingInput In = CrossingTestTopToTop(150.0, 250.0);
		In.Prev = FVector(530, 0, 250);
		TestEqual(TEXT("the mark before on C itself"), RC::ResolveCrossingGeometry(In).Code, FString(RC::Codes::StartsInside));
	}
	// From the floor (every crossing so far): one pass, exactly as before.
	{
		const RC::FCrossingInput In = CrossingTestMantle(100.0, FVector(650, 0, 100));
		const RC::FCrossingResult R = CrossingTestPlace(In, CrossingTestMantleClip());
		double Surface = 0.0;
		TestTrue(TEXT("floor mantle placed"), R.bValid && FMath::IsNearlyEqual(R.Geometry.HeightCm, 100.0) && !R.Geometry.bHeightFromTakeOff);
		TestFalse(TEXT("floor mantle: one pass"), RC::WantsTakeOffSurfacePass(In, R, Surface));
	}
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingForcedClassTest, "Mantle.AutomaticClassAgainstTheTakeOffHeight")
bool FRouteCrossingForcedClassTest::RunTest(const FString&)
{
	// Near the split the automatic decision holds (hysteresis); far from it the take-off's own height wins, said in amber.
	{
		RC::FCrossingInput In = CrossingTestMantle(147.0, FVector(650, 0, 147));
		In.ForcedClass = RC::ETraversalClass::Climb;
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		TestTrue(TEXT("147 with an automatic climb: held (within the band)"), G.bValid && G.Class == RC::ETraversalClass::Climb);
		TestFalse(TEXT("... nothing said"), G.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("automatic decision")); }));
	}
	{
		RC::FCrossingInput In = CrossingTestTopToTop(150.0, 250.0);
		In.ForcedClass = RC::ETraversalClass::Climb; // what the old detector said, from the floor
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		TestTrue(TEXT("100 from the take-off, automatic climb: plays the mantle"), G.bValid && G.Class == RC::ETraversalClass::Mantle);
		TestTrue(TEXT("... and says so"), G.Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("automatic decision was a climb")); }));
	}
	{
		RC::FCrossingInput In = CrossingTestMantle(100.0, FVector(650, 0, 100));
		In.ForcedClass = RC::ETraversalClass::Mantle;
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		TestTrue(TEXT("agreeing: unchanged, nothing said"), G.bValid && G.Class == RC::ETraversalClass::Mantle && G.Warnings.Num() == 0);
	}
	return true;
}

ROUTE_CROSSING_TEST(FRouteCrossingBackWindowLandingTest, "Landing.FromTheLastWarpWindow")
bool FRouteCrossingBackWindowLandingTest::RunTest(const FString&)
{
	// 2026-10-14 (the sc_02 sh002 hurdle handed back 37.7 cm PAST its planned landing, on time): the bake warps a clip's BackLedge /
	// BackFloor window onto the REAL back ledge (front ledge + depth) / back floor (+ the BackFloor distance), so a clip with such a
	// window lands from there; a clip without one (the vault) keeps the front-ledge measure exactly. Vault box: near face X 485, 30 deep.
	using EAnchor = RC::FTraversalClipGeometry::ELandingAnchor;
	const RC::FCrossingInput In = CrossingTestVault();
	const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
	if (!TestTrue(FString::Printf(TEXT("valid (%s %s)"), *G.Code, *G.Reason), G.bValid))
	{
		return false;
	}
	RC::FTraversalClipGeometry Front = CrossingTestVaultClip();
	TestTrue(TEXT("default anchor = the front ledge"), Front.LandingAnchor == EAnchor::FrontLedge);
	TestEqual(TEXT("front ledge: the clip's own landing distance, unchanged"), RC::LandingAlongCm(G, Front), 150.0, 1e-9);

	RC::FTraversalClipGeometry Floor = Front;
	Floor.LandingAnchor = EAnchor::BackFloor;
	Floor.BackFloorBeyondCm = 40.0;
	Floor.LandingFromAnchorCm = 25.0;
	TestEqual(TEXT("back floor: depth 30 + beyond 40 + after the window 25"), RC::LandingAlongCm(G, Floor), 95.0, 1e-9);
	RC::FTraversalClipGeometry Ledge = Front;
	Ledge.LandingAnchor = EAnchor::BackLedge;
	Ledge.BackFloorBeyondCm = 40.0; // ignored for a BackLedge anchor
	Ledge.LandingFromAnchorCm = 50.0;
	TestEqual(TEXT("back ledge: depth 30 + after the window 50"), RC::LandingAlongCm(G, Ledge), 80.0, 1e-9);

	{
		const RC::FCrossingResult R = RC::PlaceTakeOffAndLanding(In, G, Floor);
		TestTrue(FString::Printf(TEXT("placed (%s)"), *RC::Describe(R)), R.bValid);
		TestTrue(TEXT("take-off unchanged: 120 cm before the front ledge"), R.TakeOff.Equals(FVector(365, 0, 0), 1e-6));
		TestTrue(TEXT("landing 95 cm past the front ledge"), R.Landing.Equals(FVector(580, 0, 0), 1e-6));
	}
	{
		// The same clips over a box twice as deep (60 cm, near face still at X 485): the back-anchored landing moves with the depth, the
		// front-anchored one does not - the hurdle's 37.7 cm.
		RC::FCrossingInput Deep = CrossingTestVault();
		Deep.Obstacle = CrossingTestBox(FVector(515, 0, 50), FVector(30, 60, 50));
		Deep.GroundZAt = CrossingTestGround(Deep.Obstacle);
		const RC::FCrossingGeometry GD = RC::ResolveCrossingGeometry(Deep);
		TestEqual(TEXT("deep box: depth 60"), GD.DepthCm, 60.0, 1e-9);
		TestTrue(TEXT("deep box: same front ledge"), GD.CrossPoint.Equals(FVector(485, 0, 100), 1e-6));
		const RC::FCrossingResult RF = RC::PlaceTakeOffAndLanding(Deep, GD, Floor);
		TestTrue(TEXT("back floor over the deep box: 30 cm further"), RF.bValid && RF.Landing.Equals(FVector(610, 0, 0), 1e-6));
		const RC::FCrossingResult RV = RC::PlaceTakeOffAndLanding(Deep, GD, Front);
		TestTrue(TEXT("front ledge over the deep box: unchanged"), RV.bValid && RV.Landing.Equals(FVector(635, 0, 0), 1e-6));
	}
	return true;
}

#undef ROUTE_CROSSING_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
