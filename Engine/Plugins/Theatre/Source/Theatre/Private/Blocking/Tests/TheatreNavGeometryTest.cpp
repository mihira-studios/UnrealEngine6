// Copyright 2026 Mihira Visual Labs


#include "Misc/AutomationTest.h"

#include "Blocking/TheatreNavCoords.h"
#include "Blocking/TheatreNavGeometry.h"
#include "Blocking/TheatreNavTypes.h"

#include "Interface_CollisionDataProviderCore.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Guards for the pure half of the gather stage.
 *
 *  GatherNavGeometry itself needs a world and a loaded USD stage, so it is exercised by
 *  Theatre.NavProbe against a real set, not here. But the two functions it delegates to —
 *  AppendTriMeshToSoup and AppendBoxToSoup — are pure, and they are where a winding, transform or
 *  index-offset bug would actually live. Those bugs are invisible downstream: Recast happily
 *  rasterises an inward-facing box, and an obstacle that silently stops blocking looks like "the
 *  navmesh is a bit wrong" rather than like an error.
 *
 *  Sub-step 1 taught the lesson these tests are written around: WindingHelpers caught a wrong
 *  permutation that BasisFlipsWinding could not, because the semantic test only checked the effect.
 *  So here, normals are checked per-face against the specific axis they must point along, not just
 *  "outward-ish".
 */

namespace
{
	constexpr double NormalTolerance = 0.9;

	/** Face normal of triangle T in a soup, using the same cross-product convention as Recast's
	 *  walkability classification. */
	FVector SoupTriangleNormal(const FTheatreNavTriSoup& InSoup, int32 InTriangleIndex)
	{
		const int32 Base = InTriangleIndex * 3;
		const FVector& V0 = InSoup.Verts[InSoup.Indices[Base]];
		const FVector& V1 = InSoup.Verts[InSoup.Indices[Base + 1]];
		const FVector& V2 = InSoup.Verts[InSoup.Indices[Base + 2]];
		return FVector::CrossProduct(V1 - V0, V2 - V0).GetSafeNormal();
	}

	/** A box large enough to keep any test geometry, for the tests that are not about culling. */
	const FBox NoCullBox(FVector(-1.0e9, -1.0e9, -1.0e9), FVector(1.0e9, 1.0e9, 1.0e9));

	/**
	 *  Wrapper for tests whose subject is winding, precision or indexing rather than culling. Asserts
	 *  nothing was culled, so a future change that makes the cull test over-eager fails HERE — in the
	 *  tests that are not about culling — rather than quietly shrinking their inputs and weakening
	 *  what they check.
	 */
	bool AppendNoCull(
		const FTriMeshCollisionData& InData,
		const FTransform& InTransform,
		FTheatreNavTriSoup& InOutSoup)
	{
		int32 Culled = 0;
		const bool bFlipped = TheatreNavGeometry::AppendTriMeshToSoup(
			InData, InTransform, NoCullBox, InOutSoup, Culled);
		check(Culled == 0);
		return bFlipped;
	}

	/** A single flat ground triangle, CCW from above, so its UE normal is +Z. */
	FTriMeshCollisionData MakeGroundTriangle(bool bInFlipNormals)
	{
		FTriMeshCollisionData Data;
		Data.Vertices.Add(FVector3f(0.0f, 0.0f, 0.0f));
		Data.Vertices.Add(FVector3f(100.0f, 0.0f, 0.0f));
		Data.Vertices.Add(FVector3f(0.0f, 100.0f, 0.0f));

		FTriIndices Tri;
		Tri.v0 = 0;
		Tri.v1 = 1;
		Tri.v2 = 2;
		Data.Indices.Add(Tri);

		Data.bFlipNormals = bInFlipNormals;
		return Data;
	}
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavGeometryTriMeshTest,
	"Theatre.Blocking.NavGeometry.TriMeshAppend",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavGeometryTriMeshTest::RunTest(const FString& Parameters)
{
	// Identity transform, no bFlipNormals: the source winding must survive untouched.
	{
		FTheatreNavTriSoup Soup;
		const bool bFlipped = AppendNoCull(
			MakeGroundTriangle(false), FTransform::Identity, Soup);

		TestFalse(TEXT("identity + no bFlipNormals does not flip"), bFlipped);
		TestEqual(TEXT("one triangle appended"), Soup.NumTriangles(), 1);
		TestEqual(TEXT("three vertices appended"), Soup.Verts.Num(), 3);
		TestTrue(TEXT("normal still points up"), SoupTriangleNormal(Soup, 0).Z > NormalTolerance);
	}

	// bFlipNormals alone must reverse it.
	{
		FTheatreNavTriSoup Soup;
		const bool bFlipped = AppendNoCull(
			MakeGroundTriangle(true), FTransform::Identity, Soup);

		TestTrue(TEXT("bFlipNormals flips"), bFlipped);
		TestTrue(TEXT("normal now points down"), SoupTriangleNormal(Soup, 0).Z < -NormalTolerance);
	}

	// A mirrored transform alone must also reverse it. Without this the mesh would render correctly
	// and be classified as a ceiling by Recast.
	{
		FTheatreNavTriSoup Soup;
		const FTransform Mirrored(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
		const bool bFlipped = AppendNoCull(
			MakeGroundTriangle(false), Mirrored, Soup);

		TestTrue(TEXT("mirrored transform flips"), bFlipped);
		// The mirror negates X, which alone would invert the normal; the winding flip restores it.
		TestTrue(TEXT("mirrored geometry still reads as a floor"),
			SoupTriangleNormal(Soup, 0).Z > NormalTolerance);
	}

	// Mirrored AND bFlipNormals cancel — the XOR case. Getting this wrong flips exactly the subset of
	// props that have both, which is the hardest kind of bug to spot in a viewer.
	{
		FTheatreNavTriSoup Soup;
		const FTransform Mirrored(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
		const bool bFlipped = AppendNoCull(
			MakeGroundTriangle(true), Mirrored, Soup);

		TestFalse(TEXT("mirrored + bFlipNormals cancel"), bFlipped);
		TestTrue(TEXT("and the result is an upside-down floor, as the data asks for"),
			SoupTriangleNormal(Soup, 0).Z < -NormalTolerance);
	}

	// Translation must actually be applied, in double, at a distance where float32 would lose
	// centimetres — bb3 sets are 4km x 6km (T6).
	{
		FTheatreNavTriSoup Soup;
		const FVector FarOffset(412345.75, -598765.5, 24680.125);
		const FTransform FarTransform(FQuat::Identity, FarOffset, FVector::OneVector);

		AppendNoCull(MakeGroundTriangle(false), FarTransform, Soup);

		TestTrue(TEXT("far-from-origin vertex keeps sub-cm precision"),
			Soup.Verts[0].Equals(FarOffset, 1e-6));
	}

	// Appending twice must offset the second batch's indices, not alias the first's vertices.
	{
		FTheatreNavTriSoup Soup;
		AppendNoCull(MakeGroundTriangle(false), FTransform::Identity, Soup);
		AppendNoCull(
			MakeGroundTriangle(false),
			FTransform(FQuat::Identity, FVector(1000.0, 0.0, 0.0), FVector::OneVector),
			Soup);

		TestEqual(TEXT("two triangles"), Soup.NumTriangles(), 2);
		TestEqual(TEXT("six vertices"), Soup.Verts.Num(), 6);

		// If the offset were missing, the second triangle would reuse verts 0-2 and sit at the origin.
		TestTrue(TEXT("second triangle's indices are offset into its own vertices"),
			Soup.Indices[3] >= 3 && Soup.Indices[4] >= 3 && Soup.Indices[5] >= 3);
		TestTrue(TEXT("second triangle is actually 1000cm away"),
			Soup.Verts[Soup.Indices[3]].X > 999.0);
	}

	// Bounds must accumulate across appends — the gather asserts gathered geometry against the
	// requested box, and that check is worthless if bounds only track the last component.
	{
		FTheatreNavTriSoup Soup;
		AppendNoCull(MakeGroundTriangle(false), FTransform::Identity, Soup);
		AppendNoCull(
			MakeGroundTriangle(false),
			FTransform(FQuat::Identity, FVector(1000.0, 0.0, 0.0), FVector::OneVector),
			Soup);

		TestTrue(TEXT("bounds are valid"), static_cast<bool>(Soup.WorldBounds.IsValid));
		TestTrue(TEXT("bounds cover both appends"),
			Soup.WorldBounds.Min.X <= 0.0 && Soup.WorldBounds.Max.X >= 1000.0);
	}

	// Degenerate input must be refused quietly rather than appending garbage indices.
	{
		FTheatreNavTriSoup Soup;
		FTriMeshCollisionData Empty;
		AppendNoCull(Empty, FTransform::Identity, Soup);

		TestTrue(TEXT("empty collision data appends nothing"), Soup.IsEmpty());
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavGeometryCullTest,
	"Theatre.Blocking.NavGeometry.TriMeshCulling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavGeometryCullTest::RunTest(const FString& Parameters)
{
	// The ground triangle spans (0,0,0)-(100,0,0)-(0,100,0).
	const FBox TightBox(FVector(-10.0, -10.0, -10.0), FVector(200.0, 200.0, 10.0));

	// Inside: kept, nothing culled.
	{
		FTheatreNavTriSoup Soup;
		int32 Culled = 0;
		TheatreNavGeometry::AppendTriMeshToSoup(
			MakeGroundTriangle(false), FTransform::Identity, TightBox, Soup, Culled);

		TestEqual(TEXT("a triangle inside the box is kept"), Soup.NumTriangles(), 1);
		TestEqual(TEXT("nothing culled"), Culled, 0);
		TestEqual(TEXT("its three vertices were emitted"), Soup.Verts.Num(), 3);
	}

	// Far outside: culled, and — the point of the whole change — NO vertices are emitted. Culling
	// triangles while still materialising every vertex would not have fixed anything, since the
	// vertex array is where the 235MB actually goes.
	{
		FTheatreNavTriSoup Soup;
		int32 Culled = 0;
		const FTransform FarAway(FQuat::Identity, FVector(100000.0, 0.0, 0.0), FVector::OneVector);
		TheatreNavGeometry::AppendTriMeshToSoup(
			MakeGroundTriangle(false), FarAway, TightBox, Soup, Culled);

		TestEqual(TEXT("a triangle outside the box is culled"), Soup.NumTriangles(), 0);
		TestEqual(TEXT("one triangle counted as culled"), Culled, 1);
		TestEqual(TEXT("NO orphan vertices are emitted for culled triangles"), Soup.Verts.Num(), 0);
		TestTrue(TEXT("bounds stay untouched when everything is culled"),
			!static_cast<bool>(Soup.WorldBounds.IsValid));
	}

	// Straddling the boundary: kept. Under-including here would punch an invisible hole in the
	// navmesh at exactly the place a character walks out of the box, so the test must be conservative.
	{
		FTheatreNavTriSoup Soup;
		int32 Culled = 0;
		// Shifted so the triangle hangs mostly outside but clips the corner.
		const FTransform Straddle(FQuat::Identity, FVector(150.0, 150.0, 0.0), FVector::OneVector);
		TheatreNavGeometry::AppendTriMeshToSoup(
			MakeGroundTriangle(false), Straddle, TightBox, Soup, Culled);

		TestEqual(TEXT("a straddling triangle is kept"), Soup.NumTriangles(), 1);
		TestEqual(TEXT("nothing culled"), Culled, 0);
	}

	// Mixed mesh: shared vertices must be emitted once, and only for surviving triangles. This is the
	// remap's real job — an implementation that emitted per-triangle would pass the counts above and
	// fail here with duplicated vertices.
	{
		FTriMeshCollisionData Data;
		// Two triangles sharing an edge, near the origin.
		Data.Vertices.Add(FVector3f(0.0f, 0.0f, 0.0f));      // 0  shared
		Data.Vertices.Add(FVector3f(100.0f, 0.0f, 0.0f));    // 1  shared
		Data.Vertices.Add(FVector3f(0.0f, 100.0f, 0.0f));    // 2
		Data.Vertices.Add(FVector3f(100.0f, 100.0f, 0.0f));  // 3
		// And a third triangle far away, which must contribute nothing at all.
		Data.Vertices.Add(FVector3f(500000.0f, 0.0f, 0.0f)); // 4
		Data.Vertices.Add(FVector3f(500100.0f, 0.0f, 0.0f)); // 5
		Data.Vertices.Add(FVector3f(500000.0f, 100.0f, 0.0f));// 6

		auto AddTri = [&Data](int32 A, int32 B, int32 C)
		{
			FTriIndices Tri;
			Tri.v0 = A;
			Tri.v1 = B;
			Tri.v2 = C;
			Data.Indices.Add(Tri);
		};
		AddTri(0, 1, 2);
		AddTri(1, 3, 2);
		AddTri(4, 5, 6);

		FTheatreNavTriSoup Soup;
		int32 Culled = 0;
		TheatreNavGeometry::AppendTriMeshToSoup(Data, FTransform::Identity, TightBox, Soup, Culled);

		TestEqual(TEXT("two near triangles kept"), Soup.NumTriangles(), 2);
		TestEqual(TEXT("one far triangle culled"), Culled, 1);
		// 4 unique vertices, not 6 (per-triangle emission) and not 7 (no culling at all).
		TestEqual(TEXT("shared vertices emitted once, far vertices not at all"), Soup.Verts.Num(), 4);

		// The surviving indices must actually address the right positions after remapping — an
		// off-by-one in the remap would still produce the counts above.
		for (int32 Index : Soup.Indices)
		{
			TestTrue(TEXT("every index is in range"), Soup.Verts.IsValidIndex(Index));
			TestTrue(TEXT("no index addresses a far-away vertex"), Soup.Verts[Index].X < 1000.0);
		}
	}

	// The counter accumulates rather than resetting, so a caller can total across many components.
	{
		FTheatreNavTriSoup Soup;
		int32 Culled = 7;
		const FTransform FarAway(FQuat::Identity, FVector(100000.0, 0.0, 0.0), FVector::OneVector);
		TheatreNavGeometry::AppendTriMeshToSoup(
			MakeGroundTriangle(false), FarAway, TightBox, Soup, Culled);

		TestEqual(TEXT("cull counter accumulates, never resets"), Culled, 8);
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavGeometryBoxTest,
	"Theatre.Blocking.NavGeometry.BoxAppend",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavGeometryBoxTest::RunTest(const FString& Parameters)
{
	const FBox UnitBox(FVector(-50.0, -50.0, -50.0), FVector(50.0, 50.0, 50.0));

	FTheatreNavTriSoup Soup;
	const bool bFlipped = TheatreNavGeometry::AppendBoxToSoup(UnitBox, FTransform::Identity, Soup);

	TestFalse(TEXT("identity transform does not flip"), bFlipped);
	TestEqual(TEXT("a box is 12 triangles"), Soup.NumTriangles(), 12);
	TestEqual(TEXT("a box is 8 vertices"), Soup.Verts.Num(), 8);

	// EVERY face must point outward. An inward-facing box is the invisible failure: Recast rasterises
	// it happily and the obstacle silently stops blocking. Checking the centroid-to-normal dot product
	// per face catches a single transposed row in the face table, which a "most faces look right"
	// check would not.
	const FVector BoxCentre = UnitBox.GetCenter();
	int32 OutwardFaces = 0;

	for (int32 TriangleIndex = 0; TriangleIndex < Soup.NumTriangles(); ++TriangleIndex)
	{
		const int32 Base = TriangleIndex * 3;
		const FVector Centroid =
			(Soup.Verts[Soup.Indices[Base]]
			+ Soup.Verts[Soup.Indices[Base + 1]]
			+ Soup.Verts[Soup.Indices[Base + 2]]) / 3.0;

		const FVector Outward = (Centroid - BoxCentre).GetSafeNormal();
		const FVector Normal = SoupTriangleNormal(Soup, TriangleIndex);

		if (FVector::DotProduct(Normal, Outward) > 0.0)
		{
			++OutwardFaces;
		}
		else
		{
			AddError(FString::Printf(
				TEXT("box triangle %d faces inward: normal %s, outward %s"),
				TriangleIndex, *Normal.ToString(), *Outward.ToString()));
		}
	}

	TestEqual(TEXT("all 12 box faces point outward"), OutwardFaces, 12);

	// The box must have a walkable top and a floor-facing bottom specifically, since that is what
	// Recast will classify. Confirms the top/bottom rows are not merely "outward" but the right way up.
	bool bFoundUpFace = false;
	bool bFoundDownFace = false;
	for (int32 TriangleIndex = 0; TriangleIndex < Soup.NumTriangles(); ++TriangleIndex)
	{
		const FVector Normal = SoupTriangleNormal(Soup, TriangleIndex);
		bFoundUpFace |= Normal.Z > NormalTolerance;
		bFoundDownFace |= Normal.Z < -NormalTolerance;
	}
	TestTrue(TEXT("box has an upward-facing top"), bFoundUpFace);
	TestTrue(TEXT("box has a downward-facing bottom"), bFoundDownFace);

	// A mirrored transform must flip the winding, or a negatively-scaled prop becomes a hollow shell
	// that Recast sees inside-out.
	{
		FTheatreNavTriSoup MirroredSoup;
		const FTransform Mirrored(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
		const bool bMirrorFlipped =
			TheatreNavGeometry::AppendBoxToSoup(UnitBox, Mirrored, MirroredSoup);

		TestTrue(TEXT("mirrored transform flips the box"), bMirrorFlipped);

		int32 MirroredOutward = 0;
		const FVector MirroredCentre = FVector::ZeroVector; // box is centred, mirror keeps it there
		for (int32 TriangleIndex = 0; TriangleIndex < MirroredSoup.NumTriangles(); ++TriangleIndex)
		{
			const int32 Base = TriangleIndex * 3;
			const FVector Centroid =
				(MirroredSoup.Verts[MirroredSoup.Indices[Base]]
				+ MirroredSoup.Verts[MirroredSoup.Indices[Base + 1]]
				+ MirroredSoup.Verts[MirroredSoup.Indices[Base + 2]]) / 3.0;

			const FVector Outward = (Centroid - MirroredCentre).GetSafeNormal();
			if (FVector::DotProduct(SoupTriangleNormal(MirroredSoup, TriangleIndex), Outward) > 0.0)
			{
				++MirroredOutward;
			}
		}

		TestEqual(TEXT("a mirrored box still faces outward on all 12"), MirroredOutward, 12);
	}

	// Translation applied, bounds accumulated.
	{
		FTheatreNavTriSoup MovedSoup;
		const FTransform Moved(FQuat::Identity, FVector(1000.0, 2000.0, 3000.0), FVector::OneVector);
		TheatreNavGeometry::AppendBoxToSoup(UnitBox, Moved, MovedSoup);

		TestTrue(TEXT("moved box bounds are centred on the transform"),
			MovedSoup.WorldBounds.GetCenter().Equals(FVector(1000.0, 2000.0, 3000.0), 1e-6));
	}

	// An invalid box must append nothing rather than emitting 12 degenerate triangles.
	{
		FTheatreNavTriSoup EmptySoup;
		TheatreNavGeometry::AppendBoxToSoup(FBox(ForceInit), FTransform::Identity, EmptySoup);
		TestTrue(TEXT("invalid box appends nothing"), EmptySoup.IsEmpty());
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavGeometrySearchBoxTest,
	"Theatre.Blocking.NavGeometry.SearchBox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavGeometrySearchBoxTest::RunTest(const FString& Parameters)
{
	const FVector Start(0.0, 0.0, 0.0);
	const FVector End(500.0, 0.0, 0.0);

	const FBox Box = TheatreNavGeometry::MakeSearchBox(Start, End, 500.0, 300.0, 400.0);

	TestTrue(TEXT("box contains both endpoints"), Box.IsInside(Start) && Box.IsInside(End));
	TestTrue(TEXT("horizontal margin applied on both sides"),
		Box.Min.X <= -500.0 && Box.Max.X >= 1000.0);
	TestTrue(TEXT("vertical margins are asymmetric as specified"),
		FMath::IsNearlyEqual(Box.Min.Z, -300.0, 1e-6) && FMath::IsNearlyEqual(Box.Max.Z, 400.0, 1e-6));

	// Endpoint order must not matter — FBox(Points, 2) sorts, so a reversed hop yields the same box.
	const FBox Reversed = TheatreNavGeometry::MakeSearchBox(End, Start, 500.0, 300.0, 400.0);
	TestTrue(TEXT("endpoint order does not change the box"),
		Reversed.Min.Equals(Box.Min, 1e-6) && Reversed.Max.Equals(Box.Max, 1e-6));

	// The sizing claim ADR 33 rests on: at the physical ceiling (5s at ~10m/s) the box stays small
	// enough to be a single Recast tile. If this ever fails, the bounded-AABB decision needs revisiting.
	const FBox Worst = TheatreNavGeometry::MakeSearchBox(
		FVector::ZeroVector, FVector(5000.0, 0.0, 0.0), 500.0, 500.0, 500.0);
	const double LongestSideCm = Worst.GetSize().GetMax();
	TestTrue(
		FString::Printf(TEXT("worst-case hop box stays under 70m (got %.0fcm)"), LongestSideCm),
		LongestSideCm < 7000.0);

	return true;
}


/**
 *  The gap-reason split.
 *
 *  Guards the regression this reason pair was created for: /world/sq01/env/cliff1/tergnd gathered
 *  cleanly from one probe box and was reported CollisionDataUnreadable from another, in the same
 *  session, on the same asset. Collision data is a property of the mesh, not of where the box points,
 *  so at most one of those two reports could be true. The culled delta is the only available signal
 *  that separates them.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavGeometryEmptySpanReasonTest,
	"Theatre.Blocking.NavGeometry.EmptySpanReason",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavGeometryEmptySpanReasonTest::RunTest(const FString& Parameters)
{
	using namespace TheatreNavGeometry;

	// Nothing culled => the data really was unusable. This is the asset-defect verdict and it must
	// stay reachable; a classifier that always blamed the box would be just as wrong in reverse.
	TestTrue(TEXT("no culled triangles reads as an asset defect"),
		ClassifyEmptySpan(0) == ETheatreNavGatherSkipReason::CollisionDataUnreadable);

	// Anything culled => the component was outside the box. One triangle is enough: the span is empty
	// and something was rejected, so rejection is the whole explanation.
	TestTrue(TEXT("a single culled triangle already means outside-the-box"),
		ClassifyEmptySpan(1) == ETheatreNavGatherSkipReason::AllTrianglesCulled);
	TestTrue(TEXT("a large culled count means the same thing"),
		ClassifyEmptySpan(10000000) == ETheatreNavGatherSkipReason::AllTrianglesCulled);

	// A negative delta is arithmetically impossible — the counter only increments — so if one ever
	// arrives the subtraction that produced it is wrong. Blame the asset rather than silently
	// claiming the box is misplaced: the asset verdict sends a human to look at the data, and looking
	// is what surfaces the real bug.
	TestTrue(TEXT("an impossible negative delta does not read as outside-the-box"),
		ClassifyEmptySpan(-1) == ETheatreNavGatherSkipReason::CollisionDataUnreadable);

	return true;
}


/**
 *  Per-component culled deltas.
 *
 *  ClassifyEmptySpan is only correct if the number handed to it is this component's own culled count.
 *  AppendTriMeshToSoup deliberately ACCUMULATES into a shared counter so a caller can total across
 *  components, which means the per-component value has to be recovered by subtraction. This guards
 *  that recovery: if the accumulator were ever reset per call, every delta would equal the running
 *  total and the second component in any gather would be misclassified.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavGeometryCulledDeltaTest,
	"Theatre.Blocking.NavGeometry.CulledDelta",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavGeometryCulledDeltaTest::RunTest(const FString& Parameters)
{
	const FBox TightBox(FVector(-10.0, -10.0, -10.0), FVector(200.0, 200.0, 10.0));
	const FTriMeshCollisionData Data = MakeGroundTriangle(false);

	FTheatreNavTriSoup Soup;
	int32 Running = 0;

	// Component A: inside the box, contributes, culls nothing.
	const int32 BeforeA = Running;
	TheatreNavGeometry::AppendTriMeshToSoup(Data, FTransform::Identity, TightBox, Soup, Running);
	const int32 DeltaA = Running - BeforeA;

	// Component B: far outside, contributes nothing, culls its one triangle.
	const int32 BeforeB = Running;
	const FTransform FarAway(FQuat::Identity, FVector(100000.0, 0.0, 0.0), FVector::OneVector);
	TheatreNavGeometry::AppendTriMeshToSoup(Data, FarAway, TightBox, Soup, Running);
	const int32 DeltaB = Running - BeforeB;

	TestEqual(TEXT("component A culled nothing"), DeltaA, 0);
	TestEqual(TEXT("component B culled its own triangle"), DeltaB, 1);
	TestEqual(TEXT("the shared counter holds the total, not the last delta"), Running, 1);

	// The point of the whole exercise: the same soup, two components, opposite verdicts.
	TestTrue(TEXT("A is not blamed for B's rejection"),
		TheatreNavGeometry::ClassifyEmptySpan(DeltaA) == ETheatreNavGatherSkipReason::CollisionDataUnreadable);
	TestTrue(TEXT("B is correctly reported as outside the box"),
		TheatreNavGeometry::ClassifyEmptySpan(DeltaB) == ETheatreNavGatherSkipReason::AllTrianglesCulled);

	return true;
}


/**
 *  The gap row a human actually reads.
 *
 *  A correct reason that renders as an unreadable row helps nobody, and the culled count is the half
 *  of an AllTrianglesCulled row that says HOW far outside the box the component was.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavGeometryGapReportTest,
	"Theatre.Blocking.NavGeometry.GapReport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavGeometryGapReportTest::RunTest(const FString& Parameters)
{
	FTheatreBakeReport Report;
	Report.Status = ETheatreNavSolveStatus::SolvedWithGaps;

	FTheatreNavGatherGap& Culled = Report.Gaps.AddDefaulted_GetRef();
	Culled.PrimPath = TEXT("/world/sq01/env/cliff1/tergnd");
	Culled.Reason = ETheatreNavGatherSkipReason::AllTrianglesCulled;
	Culled.TrianglesCulled = 4242;

	FTheatreNavGatherGap& Bad = Report.Gaps.AddDefaulted_GetRef();
	Bad.PrimPath = TEXT("/world/sq01/prp/brokenc1");
	Bad.Reason = ETheatreNavGatherSkipReason::CollisionDataUnreadable;

	FTheatreNavGatherGap& Degenerate = Report.Gaps.AddDefaulted_GetRef();
	Degenerate.PrimPath = TEXT("/world/sq01/fol/gclmpe1");
	Degenerate.Reason = ETheatreNavGatherSkipReason::DegenerateBounds;

	const FString Text = Report.ToDetailedString();

	TestTrue(TEXT("the culled reason is named"), Text.Contains(TEXT("AllTrianglesCulled")));
	TestTrue(TEXT("the degenerate reason is named"), Text.Contains(TEXT("DegenerateBounds")));
	TestTrue(TEXT("the culled count is shown"), Text.Contains(TEXT("4242 tris culled")));
	TestTrue(TEXT("the culpable prim is named"), Text.Contains(TEXT("/world/sq01/env/cliff1/tergnd")));

	// A zero count must not render, or every genuine asset defect grows a "(0 tris culled)" tail that
	// reads as a measurement rather than an absence.
	TestFalse(TEXT("a zero culled count is not printed"), Text.Contains(TEXT("(0 tris culled)")));

	// LexToString must not fall through to its <unhandled> arm for anything the gather can emit.
	TestFalse(TEXT("no unhandled reason reaches the report"), Text.Contains(TEXT("<unhandled")));

	return true;
}


/**
 *  FR3's feasibility gate.
 *
 *  Guards a gap that was live for the whole of spike 1: ETheatreNavFailureReason::OverMaxDistance was
 *  declared and stringified but never set by anything, so an out-of-envelope hop was solved anyway. On
 *  2026-08-26 an 8919cm probe built an 834x603 grid with 527k heightfield spans over 163ms before
 *  discovering the marks were in disconnected regions. The verdict was right; paying a full Recast
 *  build to reach it was not.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavHopFeasibilityTest,
	"Theatre.Blocking.NavGeometry.HopFeasibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavHopFeasibilityTest::RunTest(const FString& Parameters)
{
	using namespace TheatreNavGeometry;

	const FVector Origin = FVector::ZeroVector;

	// The DOCUMENTED ceiling must match the physical bound the worst-case box test above already asserts,
	// or the two drift apart and one of them starts lying. This constant is what production sets; the
	// harness cvar currently defaults to disabled for exploration, which is a separate decision.
	TestEqual(TEXT("documented ceiling is FR3's 5s at ~10m/s"), DefaultMaxHopDistanceCm, 5000.0);

	{
		FTheatreBakeReport Report;
		TestTrue(TEXT("a hop inside the envelope passes"),
			CheckHopFeasible(Origin, FVector(4000.0, 0.0, 0.0), DefaultMaxHopDistanceCm, Report));
		TestTrue(TEXT("...and does not touch the report"),
			Report.Status == ETheatreNavSolveStatus::NotRun && Report.Message.IsEmpty());
	}

	{
		// Exactly at the ceiling is IN. A gate that rejects its own stated limit makes the documented
		// number wrong by one epsilon and nothing says so.
		FTheatreBakeReport Report;
		TestTrue(TEXT("exactly at the ceiling is feasible"),
			CheckHopFeasible(Origin, FVector(5000.0, 0.0, 0.0), DefaultMaxHopDistanceCm, Report));
	}

	{
		// The measured failure: 8919cm between the marks that cost 163ms to refuse.
		FTheatreBakeReport Report;
		TestFalse(TEXT("the 8919cm probe is refused"),
			CheckHopFeasible(Origin, FVector(8919.0, 0.0, 0.0), DefaultMaxHopDistanceCm, Report));
		TestTrue(TEXT("...as OverMaxDistance, not a generic failure"),
			Report.FailureReason == ETheatreNavFailureReason::OverMaxDistance);
		TestTrue(TEXT("...with a reason naming both numbers"),
			Report.Message.Contains(TEXT("8919")) && Report.Message.Contains(TEXT("5000")));
		TestFalse(TEXT("...and it renders without an unhandled reason"),
			Report.ToDetailedString().Contains(TEXT("<unhandled")));
	}

	{
		// Non-positive means NO CEILING and must be a supported value, not an assert. The original
		// asserted on <= 0, which made a ratified bound un-disableable — and a constraint that cannot be
		// switched off for investigation gets worked around by editing the constant instead, which is how
		// the bound quietly becomes a different number.
		FTheatreBakeReport Report;
		TestTrue(TEXT("a zero ceiling disables the gate"),
			CheckHopFeasible(Origin, FVector(1.0e6, 0.0, 0.0), 0.0, Report));
		TestTrue(TEXT("a negative ceiling disables the gate"),
			CheckHopFeasible(Origin, FVector(1.0e6, 0.0, 0.0), -1.0, Report));
		TestTrue(TEXT("...and a disabled gate leaves the report untouched"),
			Report.Status == ETheatreNavSolveStatus::NotRun && Report.Message.IsEmpty());
	}

	{
		// An early refusal must NOT print a stage wall. Every stage line would read zero and every
		// "<-- ZERO" / "solve CANNOT succeed" callout would fire for stages never asked to run, which
		// reads as eight extra malfunctions on top of the one real answer.
		FTheatreBakeReport Report;
		CheckHopFeasible(Origin, FVector(9000.0, 0.0, 0.0), DefaultMaxHopDistanceCm, Report);
		const FString Text = Report.ToDetailedString();

		TestTrue(TEXT("the real reason is still named"), Text.Contains(TEXT("OverMaxDistance")));
		TestTrue(TEXT("and it says why nothing else ran"),
			Text.Contains(TEXT("refused before the gather")));
		TestFalse(TEXT("no invented ZERO-stage callouts"), Text.Contains(TEXT("<-- ZERO")));
		TestFalse(TEXT("no false anchor warning"), Text.Contains(TEXT("CANNOT succeed")));
		TestFalse(TEXT("no recast stage block at all"), Text.Contains(TEXT("recast stages")));
	}

	{
		// Distance is 3D, not planar. A mark directly above another is not a short hop just because its
		// XY separation is zero — that is a climb, and FR3 bounds the move, not its footprint.
		FTheatreBakeReport Report;
		TestFalse(TEXT("vertical separation counts toward the ceiling"),
			CheckHopFeasible(Origin, FVector(0.0, 0.0, 6000.0), DefaultMaxHopDistanceCm, Report));
	}

	{
		// Order must not matter; a gate that depends on which mark is "first" would pass or fail the
		// same shot depending on authoring order.
		FTheatreBakeReport Forward, Reverse;
		const FVector Far(9000.0, 0.0, 0.0);
		TestEqual(TEXT("the gate is symmetric"),
			CheckHopFeasible(Origin, Far, DefaultMaxHopDistanceCm, Forward),
			CheckHopFeasible(Far, Origin, DefaultMaxHopDistanceCm, Reverse));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
