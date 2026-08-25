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
		const bool bFlipped = TheatreNavGeometry::AppendTriMeshToSoup(
			MakeGroundTriangle(false), FTransform::Identity, Soup);

		TestFalse(TEXT("identity + no bFlipNormals does not flip"), bFlipped);
		TestEqual(TEXT("one triangle appended"), Soup.NumTriangles(), 1);
		TestEqual(TEXT("three vertices appended"), Soup.Verts.Num(), 3);
		TestTrue(TEXT("normal still points up"), SoupTriangleNormal(Soup, 0).Z > NormalTolerance);
	}

	// bFlipNormals alone must reverse it.
	{
		FTheatreNavTriSoup Soup;
		const bool bFlipped = TheatreNavGeometry::AppendTriMeshToSoup(
			MakeGroundTriangle(true), FTransform::Identity, Soup);

		TestTrue(TEXT("bFlipNormals flips"), bFlipped);
		TestTrue(TEXT("normal now points down"), SoupTriangleNormal(Soup, 0).Z < -NormalTolerance);
	}

	// A mirrored transform alone must also reverse it. Without this the mesh would render correctly
	// and be classified as a ceiling by Recast.
	{
		FTheatreNavTriSoup Soup;
		const FTransform Mirrored(FQuat::Identity, FVector::ZeroVector, FVector(-1.0, 1.0, 1.0));
		const bool bFlipped = TheatreNavGeometry::AppendTriMeshToSoup(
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
		const bool bFlipped = TheatreNavGeometry::AppendTriMeshToSoup(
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

		TheatreNavGeometry::AppendTriMeshToSoup(MakeGroundTriangle(false), FarTransform, Soup);

		TestTrue(TEXT("far-from-origin vertex keeps sub-cm precision"),
			Soup.Verts[0].Equals(FarOffset, 1e-6));
	}

	// Appending twice must offset the second batch's indices, not alias the first's vertices.
	{
		FTheatreNavTriSoup Soup;
		TheatreNavGeometry::AppendTriMeshToSoup(MakeGroundTriangle(false), FTransform::Identity, Soup);
		TheatreNavGeometry::AppendTriMeshToSoup(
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
		TheatreNavGeometry::AppendTriMeshToSoup(MakeGroundTriangle(false), FTransform::Identity, Soup);
		TheatreNavGeometry::AppendTriMeshToSoup(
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
		TheatreNavGeometry::AppendTriMeshToSoup(Empty, FTransform::Identity, Soup);

		TestTrue(TEXT("empty collision data appends nothing"), Soup.IsEmpty());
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

#endif // WITH_DEV_AUTOMATION_TESTS
