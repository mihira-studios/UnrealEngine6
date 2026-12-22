// Copyright 2026 Mihira Visual Labs


#include "Misc/AutomationTest.h"

#include "Blocking/TheatreNavCoords.h"
#include "Blocking/TheatreNavTypes.h"

// For quiet_NaN. UE has FMath::IsNaN / FMath::IsFinite (GenericPlatformMath.h:587) but exposes no
// constant for *producing* a NaN, so the standard library is the portable route.
#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Guards for the coordinate/winding traps catalogued in
 *  .crew/design/33-ADR-bounded-aabb-nav-solve.md — T1, T2, T3.
 *
 *  Every one of those traps compiles, runs, and produces a plausible wrong answer with nothing raised
 *  anywhere. None of them can be caught by inspection of a built navmesh, because the failure looks
 *  like "the scene just isn't walkable" or "this rock isn't an obstacle" rather than like an error.
 *  These are the only tests in the nav pipeline that need no editor world, no USD stage and no
 *  geometry, which is exactly why they are worth having before any of that exists.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Blocking, or
 *       -ExecCmds="Automation RunTests Theatre.Blocking; Quit"
 */

namespace
{
	/** Exact for these transforms — every operation is a negation or a component copy, both exact in
	 *  IEEE-754. A tolerance is used anyway so a future refactor introducing real arithmetic does not
	 *  fail mysteriously. Literal rather than a KINDA_SMALL_NUMBER macro to avoid the 5.5+ rename. */
	constexpr double CoordTolerance = 1e-8;

	/** Deliberately asymmetric on every axis, with mixed signs and a non-integer component. A test
	 *  vector like (1,0,0) would pass under several wrong implementations. */
	const FVector TestVectors[] = {
		FVector(100.0, 200.0, 300.0),
		FVector(-1234.5, 6789.0, -42.25),
		FVector(0.0, 0.0, 0.0),
		FVector(1.0, -1.0, 1.0),
		// Far from origin: bb3 sets are 4km x 6km, and this is where a float narrowing would show up.
		FVector(412345.75, -598765.5, 24680.125),
	};
}


//------------------------------------------------------------------------------------------------
// T1 — the transform is not self-inverse
//------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavCoordsRoundTripTest,
	"Theatre.Blocking.NavCoords.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavCoordsRoundTripTest::RunTest(const FString& Parameters)
{
	for (const FVector& V : TestVectors)
	{
		const FVector Recast = TheatreNav::UnrealToRecast(V);
		const FVector Back = TheatreNav::RecastToUnreal(Recast);

		TestTrue(
			FString::Printf(TEXT("UE -> Recast -> UE round-trips for %s (got %s)"),
				*V.ToString(), *Back.ToString()),
			Back.Equals(V, CoordTolerance));

		// And the other way round, starting in Recast space.
		const FVector Unreal = TheatreNav::RecastToUnreal(V);
		const FVector BackToRecast = TheatreNav::UnrealToRecast(Unreal);

		TestTrue(
			FString::Printf(TEXT("Recast -> UE -> Recast round-trips for %s (got %s)"),
				*V.ToString(), *BackToRecast.ToString()),
			BackToRecast.Equals(V, CoordTolerance));
	}

	// Spot-check the literal mapping, so a sign error cannot hide behind a self-consistent pair of
	// wrong functions. RecastHelpers.cpp:5-8 and :32-35.
	const FVector Probe(1.0, 2.0, 3.0);
	TestTrue(TEXT("UnrealToRecast((1,2,3)) == (-1,3,-2)"),
		TheatreNav::UnrealToRecast(Probe).Equals(FVector(-1.0, 3.0, -2.0), CoordTolerance));
	TestTrue(TEXT("RecastToUnreal((1,2,3)) == (-1,-3,2)"),
		TheatreNav::RecastToUnreal(Probe).Equals(FVector(-1.0, -3.0, 2.0), CoordTolerance));

	// UE up (+Z) must land on Recast up (+Y) — Recast is Y-up. If this fails, the whole heightfield
	// is built against the wrong axis and nothing else in the pipeline is meaningful.
	TestTrue(TEXT("UE +Z maps to Recast +Y (Recast is Y-up)"),
		TheatreNav::UnrealToRecast(FVector::UpVector).Equals(FVector(0.0, 1.0, 0.0), CoordTolerance));

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavCoordsNotSelfInverseTest,
	"Theatre.Blocking.NavCoords.NotSelfInverse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavCoordsNotSelfInverseTest::RunTest(const FString& Parameters)
{
	// This test exists to fail loudly if someone "simplifies" RecastToUnreal into a second call to
	// UnrealToRecast. The basis change is a reflection, not an involution: applying it twice does NOT
	// return the original vector, so reusing one direction for both silently corrupts every position
	// read back out of Detour.
	const FVector V(1.0, 2.0, 3.0);

	const FVector Twice = TheatreNav::UnrealToRecast(TheatreNav::UnrealToRecast(V));
	TestFalse(
		FString::Printf(TEXT("UnrealToRecast applied twice must NOT be identity (got %s)"),
			*Twice.ToString()),
		Twice.Equals(V, CoordTolerance));

	// Concretely: (1,2,3) -> (-1,3,-2) -> (1,-2,-3). Wrong on two axes, right magnitude on all
	// three — which is why an eyeball check of logged values does not catch it.
	TestTrue(TEXT("UnrealToRecast twice gives (1,-2,-3), not (1,2,3)"),
		Twice.Equals(FVector(1.0, -2.0, -3.0), CoordTolerance));

	return true;
}


//------------------------------------------------------------------------------------------------
// T2 — box conversion cannot be componentwise
//------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavCoordsBoxTest,
	"Theatre.Blocking.NavCoords.BoxConversion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavCoordsBoxTest::RunTest(const FString& Parameters)
{
	const FBox UeBox(FVector(-100.0, -200.0, 0.0), FVector(300.0, 400.0, 250.0));

	const FBox RecastBox = TheatreNav::UnrealToRecastBox(UeBox);

	// The whole point of T2: two axes are negated, so a naive {Min->Min, Max->Max} mapping inverts the
	// box. Demonstrate that the naive result really is inverted, then that the real one is not — so
	// this test documents WHY the implementation looks the way it does, not just that it works.
	const FVector NaiveMin = TheatreNav::UnrealToRecast(UeBox.Min);
	const FVector NaiveMax = TheatreNav::UnrealToRecast(UeBox.Max);
	TestTrue(
		TEXT("naive componentwise mapping really does invert an axis (this is the trap)"),
		NaiveMin.Z > NaiveMax.Z);

	TestTrue(TEXT("converted box Min <= Max on X"), RecastBox.Min.X <= RecastBox.Max.X);
	TestTrue(TEXT("converted box Min <= Max on Y"), RecastBox.Min.Y <= RecastBox.Max.Y);
	TestTrue(TEXT("converted box Min <= Max on Z"), RecastBox.Min.Z <= RecastBox.Max.Z);
	TestTrue(TEXT("converted box is valid"), static_cast<bool>(RecastBox.IsValid));

	// Volume is preserved: the transform is a pure axis permutation with sign flips, so extents are
	// permuted, never scaled. A wrong box would almost always change this.
	TestTrue(TEXT("box volume is preserved through conversion"),
		FMath::IsNearlyEqual(RecastBox.GetVolume(), UeBox.GetVolume(), 1e-6));

	const FBox Back = TheatreNav::RecastToUnrealBox(RecastBox);
	TestTrue(FString::Printf(TEXT("box round-trips (got %s)"), *Back.ToString()),
		Back.Min.Equals(UeBox.Min, CoordTolerance) && Back.Max.Equals(UeBox.Max, CoordTolerance));

	return true;
}


//------------------------------------------------------------------------------------------------
// T3 — winding
//------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavCoordsBasisFlipsWindingTest,
	"Theatre.Blocking.NavCoords.BasisFlipsWinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavCoordsBasisFlipsWindingTest::RunTest(const FString& Parameters)
{
	// Proves T3 flip source 1 from first principles rather than trusting the citation at
	// RecastNavMeshGenerator.cpp:1096-1098. If this test ever passes without FlipTriangleWinding, the
	// engine's basis changed and the whole gather contract needs revisiting.
	//
	// A flat ground triangle, wound counter-clockwise seen from above, so its UE normal is +Z (up).
	const FVector V0(0.0, 0.0, 0.0);
	const FVector V1(100.0, 0.0, 0.0);
	const FVector V2(0.0, 100.0, 0.0);

	const FVector UeNormal = FVector::CrossProduct(V1 - V0, V2 - V0).GetSafeNormal();
	TestTrue(TEXT("source triangle's UE normal points up (+Z)"), UeNormal.Z > 0.9);

	// Convert the vertices, keep the index order.
	const FVector R0 = TheatreNav::UnrealToRecast(V0);
	const FVector R1 = TheatreNav::UnrealToRecast(V1);
	const FVector R2 = TheatreNav::UnrealToRecast(V2);

	const FVector SameOrderNormal = FVector::CrossProduct(R1 - R0, R2 - R0).GetSafeNormal();

	// Recast is Y-up, so a walkable floor must have a positive-Y normal. It does not: the basis has
	// determinant -1, so preserving index order inverts the face. This is the bug that makes floors
	// unwalkable and ceilings walkable, and rcMarkWalkableTriangles reports nothing wrong.
	TestTrue(
		FString::Printf(TEXT("same index order in Recast space points DOWN (-Y), got %s"),
			*SameOrderNormal.ToString()),
		SameOrderNormal.Y < -0.9);

	// Now apply the flip the conversion is required to perform, and confirm the floor is a floor.
	int32 I0 = 0, I1 = 1, I2 = 2;
	TheatreNav::FlipTriangleWinding(I0, I1, I2);

	const FVector Verts[3] = { R0, R1, R2 };
	const FVector FlippedNormal =
		FVector::CrossProduct(Verts[I1] - Verts[I0], Verts[I2] - Verts[I0]).GetSafeNormal();

	TestTrue(
		FString::Printf(TEXT("after FlipTriangleWinding the normal points UP (+Y), got %s"),
			*FlippedNormal.ToString()),
		FlippedNormal.Y > 0.9);

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavCoordsWindingHelpersTest,
	"Theatre.Blocking.NavCoords.WindingHelpers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavCoordsWindingHelpersTest::RunTest(const FString& Parameters)
{
	// FlipTriangleWinding is an involution: applying it twice restores the original order. Matters
	// because the gather and conversion stages each apply a flip, and getting the count wrong by one
	// is the failure mode.
	int32 I0 = 7, I1 = 8, I2 = 9;
	TheatreNav::FlipTriangleWinding(I0, I1, I2);
	TestTrue(TEXT("flip swaps first and last, leaves middle"), I0 == 9 && I1 == 8 && I2 == 7);

	TheatreNav::FlipTriangleWinding(I0, I1, I2);
	TestTrue(TEXT("flipping twice is identity"), I0 == 7 && I1 == 8 && I2 == 9);

	// T3 flip source 2 — mirrored component transforms. FTransform::GetDeterminant is scale-only
	// (TransformNonVectorized.h:579-582), so the sign of the product of the three scale axes is the
	// whole test. Two negated axes cancel; that is the case a naive "any negative scale" check gets
	// wrong.
	auto MirrorsWithScale = [](const FVector& InScale)
	{
		return TheatreNav::TransformMirrors(FTransform(FQuat::Identity, FVector::ZeroVector, InScale));
	};

	TestFalse(TEXT("identity scale does not mirror"),       MirrorsWithScale(FVector(1.0, 1.0, 1.0)));
	TestTrue (TEXT("one negative axis mirrors"),            MirrorsWithScale(FVector(-1.0, 1.0, 1.0)));
	TestFalse(TEXT("two negative axes cancel, no mirror"),  MirrorsWithScale(FVector(-1.0, -1.0, 1.0)));
	TestTrue (TEXT("three negative axes mirror"),           MirrorsWithScale(FVector(-1.0, -1.0, -1.0)));
	TestTrue (TEXT("non-uniform with one negative mirrors"),MirrorsWithScale(FVector(2.0, 3.0, -0.5)));

	// Rotation alone must never register as a mirror, or every rotated prop would be flipped.
	const FTransform Rotated(FRotator(30.0, 45.0, 60.0).Quaternion(), FVector(10.0, 20.0, 30.0), FVector(1.0));
	TestFalse(TEXT("rotation alone does not mirror"), TheatreNav::TransformMirrors(Rotated));

	// The XOR of source 2 and source 3. Source 1 is deliberately excluded — see the header note and
	// ADR 33's T3 discussion.
	const FTransform Identity = FTransform::Identity;
	const FTransform Mirrored(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));

	TestFalse(TEXT("XOR: not mirrored, no bFlipNormals -> no flip"),
		TheatreNav::NeedsGatherTimeWindingFlip(Identity, false));
	TestTrue (TEXT("XOR: not mirrored, bFlipNormals -> flip"),
		TheatreNav::NeedsGatherTimeWindingFlip(Identity, true));
	TestTrue (TEXT("XOR: mirrored, no bFlipNormals -> flip"),
		TheatreNav::NeedsGatherTimeWindingFlip(Mirrored, false));
	TestFalse(TEXT("XOR: mirrored AND bFlipNormals -> they cancel, no flip"),
		TheatreNav::NeedsGatherTimeWindingFlip(Mirrored, true));

	return true;
}


//------------------------------------------------------------------------------------------------
// Flat buffer, the shape Recast actually consumes
//------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavCoordsFlatBufferTest,
	"Theatre.Blocking.NavCoords.FlatBuffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavCoordsFlatBufferTest::RunTest(const FString& Parameters)
{
	for (const FVector& V : TestVectors)
	{
		double Buffer[3] = { 0.0, 0.0, 0.0 };
		TheatreNav::UnrealToRecastFlat(V, Buffer);

		// Same result as the FVector overload — the two must not drift apart.
		const FVector Expected = TheatreNav::UnrealToRecast(V);
		TestTrue(
			FString::Printf(TEXT("flat write matches FVector overload for %s"), *V.ToString()),
			FMath::IsNearlyEqual(Buffer[0], Expected.X, CoordTolerance)
			&& FMath::IsNearlyEqual(Buffer[1], Expected.Y, CoordTolerance)
			&& FMath::IsNearlyEqual(Buffer[2], Expected.Z, CoordTolerance));

		const FVector Back = TheatreNav::RecastFlatToUnreal(Buffer);
		TestTrue(
			FString::Printf(TEXT("flat round-trips for %s (got %s)"), *V.ToString(), *Back.ToString()),
			Back.Equals(V, CoordTolerance));
	}

	// Interleaved multi-vertex buffer, the way rcRasterizeTriangles is actually fed. Catches an
	// off-by-one stride, which a single-vertex test cannot.
	double Verts[9] = {};
	for (int32 i = 0; i < 3; ++i)
	{
		TheatreNav::UnrealToRecastFlat(TestVectors[i], &Verts[i * 3]);
	}

	for (int32 i = 0; i < 3; ++i)
	{
		TestTrue(
			FString::Printf(TEXT("interleaved vertex %d survives at stride 3"), i),
			TheatreNav::RecastFlatToUnreal(&Verts[i * 3]).Equals(TestVectors[i], CoordTolerance));
	}

	return true;
}


//------------------------------------------------------------------------------------------------
// Agent params — ADR 33 D3's "no invented values" rule
//------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavAgentParamsTest,
	"Theatre.Blocking.NavTypes.AgentParams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavAgentParamsTest::RunTest(const FString& Parameters)
{
	// A plausible measured biped.
	const FTheatreNavAgentParams Good(34.0, 144.0, 35.0, 44.0, /*bMeasured=*/true);
	TestTrue(TEXT("a well-formed agent validates"), Good.IsValid());
	TestTrue(TEXT("a valid agent describes no problem"), Good.DescribeInvalid().IsEmpty());

	// Zero climb and zero slope are LEGITIMATE — a character that cannot step up, or flat ground only.
	// IsValid() is deliberately not a uniform "> 0" check; do not let anyone simplify it into one.
	const FTheatreNavAgentParams NoClimb(34.0, 144.0, 0.0, 0.0, true);
	TestTrue(TEXT("zero climb and zero slope are valid configurations"), NoClimb.IsValid());

	// Radius and height are not optional.
	TestFalse(TEXT("zero radius is invalid"), FTheatreNavAgentParams(0.0, 144.0, 35.0, 44.0, true).IsValid());
	TestFalse(TEXT("zero height is invalid"), FTheatreNavAgentParams(34.0, 0.0, 35.0, 44.0, true).IsValid());
	TestFalse(TEXT("negative radius is invalid"), FTheatreNavAgentParams(-34.0, 144.0, 35.0, 44.0, true).IsValid());

	// 90 degrees or more would classify a vertical wall as walkable floor.
	TestFalse(TEXT("90 degree slope is invalid"), FTheatreNavAgentParams(34.0, 144.0, 35.0, 90.0, true).IsValid());
	TestTrue (TEXT("89 degree slope is valid"),   FTheatreNavAgentParams(34.0, 144.0, 35.0, 89.0, true).IsValid());

	// NaN must be rejected rather than propagating into rcConfig's int voxel fields, where the cast is
	// undefined behaviour.
	const double Nan = std::numeric_limits<double>::quiet_NaN();
	TestFalse(TEXT("NaN radius is invalid"), FTheatreNavAgentParams(Nan, 144.0, 35.0, 44.0, true).IsValid());
	TestFalse(TEXT("NaN slope is invalid"),  FTheatreNavAgentParams(34.0, 144.0, 35.0, Nan, true).IsValid());

	// The diagnostic must name every failing field, not just the first.
	const FString Described = FTheatreNavAgentParams(0.0, -1.0, 35.0, 44.0, true).DescribeInvalid();
	TestFalse(TEXT("an invalid agent describes the problem"), Described.IsEmpty());
	TestTrue(TEXT("diagnostic names RadiusCm"), Described.Contains(TEXT("RadiusCm")));
	TestTrue(TEXT("diagnostic names HeightCm too, not just the first failure"),
		Described.Contains(TEXT("HeightCm")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
