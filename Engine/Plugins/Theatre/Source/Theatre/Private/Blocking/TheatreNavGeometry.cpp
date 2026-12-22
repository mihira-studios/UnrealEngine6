// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavGeometry.h"

#include "Blocking/TheatreNavAreas.h"
#include "Blocking/TheatreNavCoords.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "Interface_CollisionDataProviderCore.h"
#include "PhysicsEngine/BodySetup.h"
// Render geometry substitution for unrepresentative collision. Editor-only path — Theatre is an
// editor plugin, so LODResources is populated and CPU-readable without bAllowCPUAccess.
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "USDStageActor.h"
#include "UsdWrappers/UsdAttribute.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/SdfPath.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavGather, Log, All);

namespace TheatreNavGeometry
{
	namespace Private
	{
		/** Corner layout used by AppendBoxToSoup. Index order matters — the face table below is
		 *  written against it and both were verified by hand against FVector::CrossProduct. */
		static void BuildBoxCorners(const FBox& InBox, FVector OutCorners[8])
		{
			const FVector& Lo = InBox.Min;
			const FVector& Hi = InBox.Max;

			OutCorners[0] = FVector(Lo.X, Lo.Y, Lo.Z);
			OutCorners[1] = FVector(Hi.X, Lo.Y, Lo.Z);
			OutCorners[2] = FVector(Hi.X, Hi.Y, Lo.Z);
			OutCorners[3] = FVector(Lo.X, Hi.Y, Lo.Z);
			OutCorners[4] = FVector(Lo.X, Lo.Y, Hi.Z);
			OutCorners[5] = FVector(Hi.X, Lo.Y, Hi.Z);
			OutCorners[6] = FVector(Hi.X, Hi.Y, Hi.Z);
			OutCorners[7] = FVector(Lo.X, Hi.Y, Hi.Z);
		}

		/** 12 triangles, wound so every normal points OUT of the box in UE space. Each row was
		 *  verified by evaluating FVector::CrossProduct(V1-V0, V2-V0) and checking the sign of the
		 *  expected axis — an inward-facing box is an invisible bug: Recast happily rasterises it and
		 *  the obstacle silently stops blocking. */
		static const int32 GBoxFaces[12][3] = {
			{ 0, 3, 2 }, { 0, 2, 1 },   // -Z  bottom
			{ 4, 5, 6 }, { 4, 6, 7 },   // +Z  top
			{ 0, 1, 5 }, { 0, 5, 4 },   // -Y
			{ 3, 7, 6 }, { 3, 6, 2 },   // +Y
			{ 0, 4, 7 }, { 0, 7, 3 },   // -X
			{ 1, 2, 6 }, { 1, 6, 5 },   // +X
		};

		/** Opens a source span for the component about to be gathered. */
		static FTheatreNavSourceSpan& BeginSpan(
			FTheatreNavTriSoup& InOutSoup,
			const FString& InPrimPath,
			FName InComponentName,
			const FString& InNavAreaOverride)
		{
			FTheatreNavSourceSpan& Span = InOutSoup.Sources.AddDefaulted_GetRef();
			Span.PrimPath = InPrimPath;
			Span.ComponentName = InComponentName;
			Span.NavAreaOverride = InNavAreaOverride;
			Span.FirstIndex = InOutSoup.Indices.Num();
			return Span;
		}

		static void EndSpan(FTheatreNavTriSoup& InOutSoup, FTheatreNavSourceSpan& InOutSpan, bool bInFlipped)
		{
			InOutSpan.IndexCount = InOutSoup.Indices.Num() - InOutSpan.FirstIndex;
			InOutSpan.bGatherTimeWindingFlipped = bInFlipped;
		}

		/** Drops a span that turned out to contribute nothing, so Sources never contains empty rows
		 *  that would confuse the OBJ dump's object grouping. */
		static void DiscardSpanIfEmpty(FTheatreNavTriSoup& InOutSoup, const FTheatreNavSourceSpan& InSpan)
		{
			if (InSpan.IndexCount == 0 && InOutSoup.Sources.Num() > 0)
			{
				InOutSoup.Sources.Pop(EAllowShrinking::No);
			}
		}

		static void AddGap(
			FTheatreBakeReport& InOutReport,
			const FString& InPrimPath,
			FName InComponentName,
			ETheatreNavGatherSkipReason InReason,
			const FVector& InExtent,
			int32 InTrianglesCulled = 0)
		{
			FTheatreNavGatherGap& Gap = InOutReport.Gaps.AddDefaulted_GetRef();
			Gap.PrimPath = InPrimPath;
			Gap.ComponentName = InComponentName;
			Gap.Reason = InReason;
			Gap.WorldBoundsExtentCm = InExtent;
			Gap.TrianglesCulled = InTrianglesCulled;
		}


		static AUsdStageActor* FindStageActor(UWorld* InWorld)
		{
			if (!InWorld)
			{
				return nullptr;
			}

			// TActorIterator, deliberately, NOT the Python/EditorLevelLibrary enumeration. ADR 30's
			// failure mode 1: EditorLevelLibrary.get_all_level_actors() filters RF_Transient and
			// silently misses every USD-spawned actor. TActorIterator does not filter it.
			for (TActorIterator<AUsdStageActor> It(InWorld); It; ++It)
			{
				return *It;
			}
			return nullptr;
		}

		/** Best-effort prim attribution. Empty string is acceptable — the report falls back to the
		 *  component name — but a prim path is what a human can actually act on. */
		static FString ResolvePrimPath(AUsdStageActor* InStageActor, const UPrimitiveComponent* InComponent)
		{
			if (!InStageActor || !InComponent)
			{
				return FString();
			}
			return InStageActor->GetSourcePrimPath(InComponent);
		}

		/**
		 *  Reads the `theatre:navArea` override off a prim, or empty if it is not authored.
		 *
		 *  ADR 33 A1 D10's escape hatch, and the reason it exists: category policy is keyed off
		 *  prim-path prefixes, which WILL be wrong for anything walkable authored under fol/ or
		 *  anything unwalkable under prp/. Without this the rule has no override and a stage that needs
		 *  one has to be re-organised instead.
		 *
		 *  GetAuthoredAttributeValue, deliberately, not GetAttributeValue: "authored" returns false when
		 *  the attribute is absent, which is exactly the Absent case. The non-authored variant returns a
		 *  default-constructed value instead, so an unauthored prim would come back as an empty string
		 *  that the strict parser then has to treat as Absent anyway — same answer by a route that
		 *  cannot distinguish "not authored" from "authored empty".
		 *
		 *  Empty on every failure path, which the parser reads as Absent, which falls through to the
		 *  category default. A missing stage actor or an unresolvable prim must never silently flip a
		 *  component's walkability.
		 */
		static FString ResolveNavAreaOverride(AUsdStageActor* InStageActor, const FString& InPrimPath)
		{
			if (!InStageActor || InPrimPath.IsEmpty())
			{
				return FString();
			}

			const UE::FUsdPrim Prim = InStageActor->GetUsdStage().GetPrimAtPath(UE::FSdfPath(*InPrimPath));
			if (!Prim)
			{
				return FString();
			}

			FString Value;
			if (!UsdUtils::GetAuthoredAttributeValue<FString>(
					Prim, TheatreNavAreas::NavAreaAttributeName, Value))
			{
				return FString();
			}

			return Value;
		}
	}


	/** Which reason an empty span earned.
	 *
	 *  An empty span has exactly two causes and they demand opposite responses: the clip box
	 *  rejected every triangle (move the box; the asset is fine), or the collision data really was
	 *  unusable (fix the asset; the box is fine). Collapsing them into one reason is how the
	 *  gather came to report /world/sq01/env/cliff1/tergnd as "unreadable" from one probe and
	 *  gather it cleanly from another. The culled delta is the only signal that separates them, so
	 *  the choice is made HERE, once, rather than at each of the two call sites. */
	bool CheckHopFeasible(
		const FVector& InStartUE,
		const FVector& InGoalUE,
		double InMaxHopDistanceCm,
		FTheatreBakeReport& OutReport)
	{
		// Non-positive means NO CEILING, and it must be a supported value rather than an assert.
		//
		// The original asserted on <= 0, which made FR3's bound un-disableable — and that is wrong for a
		// reason worth keeping: the gate is correct for the PRODUCTION path, where the orchestrator
		// authors marks within a shot, and an obstruction for EXPLORATION, where a human probes wide
		// areas using whatever prims exist as stand-in marks. A constraint that cannot be switched off
		// for investigation gets worked around by editing the constant, which is how a ratified bound
		// quietly becomes a different number.
		if (InMaxHopDistanceCm <= 0.0)
		{
			return true;
		}

		const double SeparationCm = FVector::Dist(InStartUE, InGoalUE);
		if (SeparationCm <= InMaxHopDistanceCm)
		{
			return true;
		}

		OutReport.Status = ETheatreNavSolveStatus::Failed;
		OutReport.FailureReason = ETheatreNavFailureReason::OverMaxDistance;
		OutReport.Message = FString::Printf(
			TEXT("Marks are %.0fcm apart, over the %.0fcm hop ceiling FR3 bounds this to. Refused ")
			TEXT("BEFORE gathering: the box is never grown to fit a longer hop, because the bounded-AABB ")
			TEXT("scoping in D1 is exactly what FR3 buys. Split the move into intermediate marks."),
			SeparationCm, InMaxHopDistanceCm);
		return false;
	}


	ETheatreNavGatherSkipReason ClassifyEmptySpan(int32 InCulledByThisComponent)
	{
		return InCulledByThisComponent > 0
			? ETheatreNavGatherSkipReason::AllTrianglesCulled
			: ETheatreNavGatherSkipReason::CollisionDataUnreadable;
	}


	/**
	 *  Does this collision mesh actually REPRESENT the object, or is it a proxy standing in for it?
	 *
	 *  The failure being detected, measured on bb3 sq01 2026-08-27: env assets ship collision authored
	 *  at 11-103m triangle edges, so `cliff_hero_rock_03`/`_04` collapse into a flat slab. Recast then
	 *  sees no obstacle, builds walkable floor straight across them, and a path walks THROUGH the rock
	 *  with every count in the report reading as success. Under-blocking is silent; that is what makes
	 *  it worse than over-blocking, which announces itself as an unreachable scene.
	 *
	 *  THE TEST IS VERTICAL EXTENT, not triangle count and not volume, and each rejection matters:
	 *
	 *  - Triangle count would condemn a legitimately simple object. A cube's collision IS 12 triangles
	 *    and is a perfect representation of it.
	 *  - Volume ratio false-negatives on exactly the case this exists for: a slab spanning the rock's
	 *    footprint has almost the same XY extent as the rock, so the ratio stays high while the object
	 *    has no height at all. Only Z tells the truth.
	 *  - Vertical extent asks the one question that matters — "can the agent be stopped by this?" A 3m
	 *    rock whose collision has no height cannot stop anybody.
	 *
	 *  Ground is safe by construction rather than by exemption: real ground IS flat, so its collision Z
	 *  and its render Z agree and the ratio sits near 1. Nothing has to know that ground is special.
	 */
	bool IsCollisionUnrepresentative(
		const FTriMeshCollisionData& InData,
		const UStaticMesh& InMesh,
		const FVector& InScale3D,
		const FGatherParams& InParams,
		FString& OutWhy)
	{
		OutWhy.Reset();

		if (InData.Vertices.Num() < 3 || InData.Indices.Num() < 1)
		{
			return false;
		}

		// Both boxes in MESH LOCAL space, so the component transform cancels and a scaled or rotated
		// placement cannot change the verdict. The same asset must be judged identically everywhere it
		// is placed, or the navmesh depends on which instance the box happened to catch.
		FBox CollisionLocal(ForceInit);
		for (const FVector3f& Vertex : InData.Vertices)
		{
			CollisionLocal += FVector(Vertex);
		}

		const FBox RenderLocal = InMesh.GetBoundingBox();
		if (!CollisionLocal.IsValid || !RenderLocal.IsValid)
		{
			return false;
		}

		// --- TEST 1: RESOLUTION. The one that actually fires on bb3.
		//
		// Scaled to world before measuring, because a 4-triangle plane scaled 100x is a hundred times
		// worse and the same asset placed at two scales is genuinely two different qualities of
		// collision. Judging in local space would give a 1m prop and a 100m terrain built from the same
		// mesh the same verdict.
		//
		// XY footprint rather than true surface area: this asks how much GROUND one triangle stands in
		// for, and ground is what the agent walks on. A vertical wall collapsing to few triangles is
		// harmless — the agent cannot walk on it either way.
		const FVector ScaledSize = CollisionLocal.GetSize() * InScale3D.GetAbs();
		const int32 TriangleCount = InData.Indices.Num();
		const double AgentFootprintCm2 = InParams.Agent.RadiusCm * InParams.Agent.RadiusCm;
		const double AreaPerTriangleCm2 =
			(ScaledSize.X * ScaledSize.Y) / static_cast<double>(FMath::Max(TriangleCount, 1));

		if (AreaPerTriangleCm2 > AgentFootprintCm2 * InParams.CoarseCollisionAgentFootprintFactor)
		{
			OutWhy = FString::Printf(
				TEXT("%d tris at %.0f cm2/tri, over %.0fx the agent footprint"),
				TriangleCount, AreaPerTriangleCm2, InParams.CoarseCollisionAgentFootprintFactor);
			return true;
		}

		// --- TEST 2: FLATNESS. A DIFFERENT failure, kept because it is real even though bb3 does not
		// exhibit it: a tall object whose collision is a flat slab. That one can have perfectly
		// respectable triangle density and still not be an obstacle, so resolution cannot see it.
		const double RenderHeight = RenderLocal.GetSize().Z;
		if (RenderHeight <= KINDA_SMALL_NUMBER)
		{
			// A flat asset (a decal plane, a ground card) has no height to lose. Not degenerate — there
			// is simply nothing here for the test to be about.
			return false;
		}

		const double HeightRatio = CollisionLocal.GetSize().Z / RenderHeight;
		if (HeightRatio <= InParams.DegenerateCollisionHeightRatio)
		{
			OutWhy = FString::Printf(
				TEXT("collision is %.0f%% of the object's height"), HeightRatio * 100.0);
			return true;
		}

		return false;
	}


	/**
	 *  Builds an FTriMeshCollisionData from a static mesh's RENDER geometry, for substitution.
	 *
	 *  Returns the COARSEST LOD, deliberately. What the substitution needs is silhouette — enough shape
	 *  that the agent can be stopped by the object — not surface detail, and the coarsest LOD carries
	 *  the silhouette at the lowest cost. Taking LOD0 would pay six figures of triangles per cliff for
	 *  detail that Recast quantises into 10cm cells and throws away immediately.
	 *
	 *  KNOWN RISK, and it is why FTheatreBakeReport prints components-substituted next to triangles-
	 *  yielded: on a Nanite mesh, LODResources holds the Nanite FALLBACK mesh, which can be as coarse as
	 *  the collision it is replacing. When that happens the substitution succeeds mechanically and
	 *  achieves nothing, and only the pair of counts makes it visible.
	 *
	 *  Editor-only path. Theatre is an editor plugin (Type: "Editor"), so LODResources is populated and
	 *  CPU-readable; this would need bAllowCPUAccess in a cooked build.
	 */
	/**
	 *  Source geometry from the mesh description — the FIRST place to look, ahead of LODResources.
	 *
	 *  On a Nanite asset LODResources holds the generated coarse FALLBACK mesh, and a static mesh's
	 *  complex collision is built from that same fallback. So both hand back the identical triangles
	 *  and substituting one for the other gains exactly nothing — measured on bb3 sq01 2026-08-27,
	 *  `cliffw` came back 10217 -> 10217 and `tergnd` 736 -> 736. The mesh description is the imported
	 *  SOURCE, which for a Nanite asset is the full-resolution mesh, and is the only route to that
	 *  detail that does not involve traversing Nanite's own cluster data.
	 *
	 *  Editor-only, and Theatre is an editor plugin. Returns false rather than asserting when the
	 *  description is absent — some assets have no source description retained, and LODResources is
	 *  then a legitimate second choice rather than an error.
	 */
	bool TryBuildFromMeshDescription(
		const UStaticMesh& InMesh,
		const FTransform& InLocalToWorld,
		const FBox& InClipBoxUE,
		int32 InMaxTriangles,
		FTriMeshCollisionData& OutData,
		int32& OutTrianglesDropped)
	{
#if WITH_EDITOR
		UStaticMesh& MutableMesh = const_cast<UStaticMesh&>(InMesh);
		if (!MutableMesh.IsMeshDescriptionValid(0))
		{
			return false;
		}

		const FMeshDescription* Description = MutableMesh.GetMeshDescription(0);
		if (!Description)
		{
			return false;
		}

		if (Description->Triangles().Num() < 1)
		{
			return false;
		}

		TVertexAttributesConstRef<FVector3f> Positions =
			Description->GetVertexPositions();

		// Vertex IDs are SPARSE — the description keeps deleted slots — so a remap is required rather
		// than using GetValue() as a direct index. Sized by array size, not by count, for that reason.
		TArray<int32> Remap;
		Remap.Init(INDEX_NONE, Description->Vertices().GetArraySize());

		OutData.Vertices.Reset();
		OutData.Indices.Reset();

		// CULL TO THE BOX FIRST, BUDGET SECOND. The order is the whole correctness argument.
		//
		// The first version budgeted by INDEX ORDER and culled afterwards, which on a 4.78-million-
		// triangle Nanite source meant keeping an arbitrary, spatially incoherent 1% of the mesh.
		// Measured on bb3 sq01 2026-08-27: in one box all 50,000 kept triangles fell outside it and the
		// component contributed nothing after a 6.8s read; in another, 474 survived and the walkable
		// field went from 7 components to 463 — Recast handed a random sample of a cliff and
		// reconstructing a shattered surface from it.
		//
		// It also POISONED THE ACCEPTANCE TEST. `tergnd` was declined for still being coarse at 50,000
		// triangles, but the truncation is what made it coarse: an index-order slice keeps the mesh's
		// full spatial extent while dropping 99% of its density. The budget was causing the rejection
		// it was then blamed for.
		//
		// Culled by triangle AABB against the clip box: conservative (keeps a few triangles that only
		// graze it) and never wrongly drops one, which matters because a dropped triangle is a hole in
		// an obstacle and nothing downstream can tell.
		// Cull in MESH LOCAL space: bring the clip box back through the transform ONCE, rather than
		// pushing every vertex forward through it. On a 4.78-million-triangle source that is the
		// difference between one inverse transform and fourteen million forward ones, and the cull is
		// the only thing most of those triangles will ever be used for.
		//
		// InverseTransformBy on a rotated transform yields a CONSERVATIVE local box — it can only ever
		// be larger than the true swept region, so it keeps a few triangles it need not. That is the
		// safe direction: a wrongly-kept triangle costs a little rasterisation, a wrongly-dropped one is
		// a hole in an obstacle that nothing downstream can detect.
		const FBox LocalClipBox = InClipBoxUE.InverseTransformBy(InLocalToWorld);

		int32 InBoxTriangles = 0;

		for (const FTriangleID TriangleID : Description->Triangles().GetElementIDs())
		{
			TArrayView<const FVertexID> TriangleVerts = Description->GetTriangleVertices(TriangleID);
			if (TriangleVerts.Num() != 3)
			{
				continue;
			}

			FBox TriangleBox(ForceInit);
			TriangleBox += FVector(Positions[TriangleVerts[0]]);
			TriangleBox += FVector(Positions[TriangleVerts[1]]);
			TriangleBox += FVector(Positions[TriangleVerts[2]]);

			if (!TriangleBox.Intersect(LocalClipBox))
			{
				continue;
			}

			++InBoxTriangles;

			// Counted before the budget test so OutTrianglesDropped means "in-box triangles we could
			// not afford" — the number that actually describes missing coverage. Under the old ordering
			// it meant "triangles beyond the first N anywhere in the asset", which was unactionable.
			if (OutData.Indices.Num() >= InMaxTriangles)
			{
				continue;
			}

			FTriIndices Tri;
			int32* const Slots[3] = { &Tri.v0, &Tri.v1, &Tri.v2 };

			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 SourceIndex = TriangleVerts[Corner].GetValue();
				if (!Remap.IsValidIndex(SourceIndex))
				{
					return false;
				}

				if (Remap[SourceIndex] == INDEX_NONE)
				{
					Remap[SourceIndex] = OutData.Vertices.Add(Positions[TriangleVerts[Corner]]);
				}

				*Slots[Corner] = Remap[SourceIndex];
			}

			OutData.Indices.Add(Tri);
		}

		OutTrianglesDropped = InBoxTriangles - OutData.Indices.Num();

		return OutData.Indices.Num() > 0 && OutData.Vertices.Num() >= 3;
#else
		return false;
#endif
	}


	bool BuildRenderGeometry(
		const UStaticMesh& InMesh,
		const FTransform& InLocalToWorld,
		const FBox& InClipBoxUE,
		int32 InMaxTriangles,
		bool bInFlipNormals,
		FTriMeshCollisionData& OutData,
		int32& OutTrianglesDropped,
		const TCHAR*& OutSourceName)
	{
		OutTrianglesDropped = 0;
		OutSourceName = TEXT("none");

		// SOURCE FIRST, fallback second. Ordering is the whole point of this function — see
		// TryBuildFromMeshDescription for why LODResources cannot help on a Nanite asset.
		//
		// WHICH ONE WON IS REPORTED, always. Without it a substitution that quietly fell through to
		// LODResources is indistinguishable from one that read the source mesh, and those two have
		// opposite meanings for whether this approach works at all.
		if (TryBuildFromMeshDescription(
				InMesh, InLocalToWorld, InClipBoxUE, InMaxTriangles, OutData, OutTrianglesDropped))
		{
			OutData.bFlipNormals = bInFlipNormals;
			OutSourceName = TEXT("MeshDescription(0)");
			return true;
		}

		OutTrianglesDropped = 0;
		OutSourceName = TEXT("LODResources(coarsest)");

		const FStaticMeshRenderData* RenderData = InMesh.GetRenderData();
		if (!RenderData || RenderData->LODResources.Num() == 0)
		{
			return false;
		}

		const int32 LodIndex = RenderData->LODResources.Num() - 1;
		const FStaticMeshLODResources& Lod = RenderData->LODResources[LodIndex];

		const int32 VertexCount = Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices();
		if (VertexCount < 3)
		{
			return false;
		}

		TArray<uint32> Indices;
		Lod.IndexBuffer.GetCopy(Indices);
		if (Indices.Num() < 3)
		{
			return false;
		}

		const int32 AvailableTriangles = Indices.Num() / 3;
		const int32 TriangleCount = FMath::Min(AvailableTriangles, InMaxTriangles);
		OutTrianglesDropped = AvailableTriangles - TriangleCount;

		OutData.Vertices.Reset(VertexCount);
		for (int32 Index = 0; Index < VertexCount; ++Index)
		{
			OutData.Vertices.Add(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Index));
		}

		OutData.Indices.Reset(TriangleCount);
		for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
		{
			FTriIndices Tri;
			Tri.v0 = static_cast<int32>(Indices[Triangle * 3 + 0]);
			Tri.v1 = static_cast<int32>(Indices[Triangle * 3 + 1]);
			Tri.v2 = static_cast<int32>(Indices[Triangle * 3 + 2]);
			OutData.Indices.Add(Tri);
		}

		// CARRY THE COLLISION'S bFlipNormals THROUGH. It is describing THIS geometry.
		//
		// The first version of this hardcoded false, reasoning that "render index buffers do not carry
		// collision's convention". That was wrong, and the way it was wrong is worth keeping: a static
		// mesh's COMPLEX COLLISION IS ITS RENDER MESH, so the flag GetPhysicsTriMeshData returned was
		// describing exactly these triangles. Dropping it inverted two ground surfaces on bb3 sq01
		// (2026-08-27) — Recast read the terrain as facing down, walkable spans fell 475,902 -> 93,714,
		// anchors went 2/2 -> 1/2, and the probe reported the start mark's own ground as "6457cm away".
		//
		// It presented as a scene problem and was a normals bug. The tell was in the gather line:
		// winding-flipped 7 -> 5, exactly the two substituted components.
		OutData.bFlipNormals = bInFlipNormals;

		return true;
	}


	/**
	 *  How many of these triangles lie in the clip box, measured in MESH LOCAL space.
	 *
	 *  Exists so the substitution can be judged like against like. Comparing a box-culled replacement
	 *  against a whole-asset original is what made the first acceptance rule reject a 390x improvement:
	 *  `cliffw` offered 10,933 in-box triangles against collision's 28 and was refused because the
	 *  culled slice was "4% of the object's height" — inevitable, since the box is 772cm tall and the
	 *  asset is 1.2km. Both sides must be measured over the same region or the ratio is meaningless.
	 */
	int32 CountTrianglesInLocalBox(const FTriMeshCollisionData& InData, const FBox& InLocalBox)
	{
		int32 Count = 0;
		for (const FTriIndices& Tri : InData.Indices)
		{
			if (!InData.Vertices.IsValidIndex(Tri.v0)
				|| !InData.Vertices.IsValidIndex(Tri.v1)
				|| !InData.Vertices.IsValidIndex(Tri.v2))
			{
				continue;
			}

			FBox TriangleBox(ForceInit);
			TriangleBox += FVector(InData.Vertices[Tri.v0]);
			TriangleBox += FVector(InData.Vertices[Tri.v1]);
			TriangleBox += FVector(InData.Vertices[Tri.v2]);

			Count += TriangleBox.Intersect(InLocalBox) ? 1 : 0;
		}
		return Count;
	}


	/** May this category have render geometry substituted for unrepresentative collision?
	 *
	 *  fol/ IS ABSENT DELIBERATELY — see FGatherParams. Foliage render geometry is every leaf card, and
	 *  the record already has 223 canopy triangles reaching the walkable set from slope alone. */
	bool IsCategorySubstitutable(
		ETheatreNavCategory InCategory,
		const TheatreNavGeometry::FGatherParams& InParams)
	{
		switch (InCategory)
		{
		case ETheatreNavCategory::Env: return InParams.bSubstituteRenderGeometryForEnv;
		case ETheatreNavCategory::Prp: return InParams.bSubstituteRenderGeometryForPrp;
		default:                       return false;
		}
	}


	bool AppendTriMeshToSoup(
		const FTriMeshCollisionData& InData,
		const FTransform& InLocalToWorld,
		const FBox& InClipBoxUE,
		FTheatreNavTriSoup& InOutSoup,
		int32& OutTrianglesCulled)
	{
		// T3 sources 2 and 3, resolved here so no call site can apply one and forget the other.
		const bool bFlip = TheatreNav::NeedsGatherTimeWindingFlip(InLocalToWorld, InData.bFlipNormals);

		// A programmer error in the caller's box derivation, not a data condition. Asserting beats
		// either silent interpretation: "cull nothing" reintroduces the 235MB case the culling exists
		// to prevent, and "cull everything" would masquerade as an empty scene.
		checkf(InClipBoxUE.IsValid, TEXT("AppendTriMeshToSoup: clip box is invalid."));

		if (InData.Vertices.Num() < 3 || InData.Indices.Num() < 1)
		{
			return bFlip;
		}

		// Lazy vertex emission. SourceToSoup[i] is the soup index for source vertex i, or INDEX_NONE
		// if no surviving triangle has referenced it yet. One transient int32 per source vertex
		// (~39MB for a 9.8M-vert cliff) instead of a permanent transformed double vertex each
		// (~235MB) — and vertices outside the box are never transformed at all.
		TArray<int32> SourceToSoup;
		SourceToSoup.Init(INDEX_NONE, InData.Vertices.Num());

		auto TransformSourceVert = [&InData, &InLocalToWorld](int32 InSourceIndex) -> FVector
		{
			// T6: widen float32 mesh-local to double, THEN transform in double. Never the reverse.
			// FTriMeshCollisionData::Vertices is FVector3f and bb3 sets are 4km x 6km, which is
			// exactly where a narrowed world position starts losing centimetres.
			return InLocalToWorld.TransformPosition(FVector(InData.Vertices[InSourceIndex]));
		};

		// Commits a source vertex to the soup on first use, returning its soup index.
		auto EmitVert = [&SourceToSoup, &InOutSoup](int32 InSourceIndex, const FVector& InWorldVert) -> int32
		{
			int32& SoupIndex = SourceToSoup[InSourceIndex];
			if (SoupIndex == INDEX_NONE)
			{
				SoupIndex = InOutSoup.Verts.Add(InWorldVert);
				InOutSoup.WorldBounds += InWorldVert;
			}
			return SoupIndex;
		};

		for (const FTriIndices& Tri : InData.Indices)
		{
			// Defensive: malformed collision data must not index out of bounds.
			if (!InData.Vertices.IsValidIndex(Tri.v0)
				|| !InData.Vertices.IsValidIndex(Tri.v1)
				|| !InData.Vertices.IsValidIndex(Tri.v2))
			{
				++OutTrianglesCulled;
				continue;
			}

			// Transformed up front because the cull test needs world positions. A rejected triangle
			// costs three transforms and nothing else; a vertex shared by several kept triangles is
			// transformed more than once but stored exactly once. Both are far cheaper than
			// materialising every vertex in the mesh.
			const FVector W0 = TransformSourceVert(Tri.v0);
			const FVector W1 = TransformSourceVert(Tri.v1);
			const FVector W2 = TransformSourceVert(Tri.v2);

			// Conservative triangle-AABB vs box. Over-including costs a few triangles; under-including
			// punches invisible holes in the navmesh, so the test must never be tightened into exact
			// SAT without a very good reason.
			FBox TriBounds(ForceInit);
			TriBounds += W0;
			TriBounds += W1;
			TriBounds += W2;

			if (!TriBounds.Intersect(InClipBoxUE))
			{
				++OutTrianglesCulled;
				continue;
			}

			int32 I0 = EmitVert(Tri.v0, W0);
			int32 I1 = EmitVert(Tri.v1, W1);
			int32 I2 = EmitVert(Tri.v2, W2);

			if (bFlip)
			{
				TheatreNav::FlipTriangleWinding(I0, I1, I2);
			}

			InOutSoup.Indices.Add(I0);
			InOutSoup.Indices.Add(I1);
			InOutSoup.Indices.Add(I2);
		}

		return bFlip;
	}


	bool AppendBoxToSoup(
		const FBox& InLocalBox,
		const FTransform& InLocalToWorld,
		FTheatreNavTriSoup& InOutSoup)
	{
		// A box has no bFlipNormals of its own — we author its winding — so only the transform's
		// mirroring can reverse it.
		const bool bFlip = TheatreNav::TransformMirrors(InLocalToWorld);

		if (!InLocalBox.IsValid)
		{
			return bFlip;
		}

		FVector LocalCorners[8];
		Private::BuildBoxCorners(InLocalBox, LocalCorners);

		const int32 VertBase = InOutSoup.Verts.Num();
		InOutSoup.Verts.Reserve(VertBase + 8);

		for (const FVector& LocalCorner : LocalCorners)
		{
			const FVector WorldCorner = InLocalToWorld.TransformPosition(LocalCorner);
			InOutSoup.Verts.Add(WorldCorner);
			InOutSoup.WorldBounds += WorldCorner;
		}

		InOutSoup.Indices.Reserve(InOutSoup.Indices.Num() + 36);

		for (const int32(&Face)[3] : Private::GBoxFaces)
		{
			int32 I0 = VertBase + Face[0];
			int32 I1 = VertBase + Face[1];
			int32 I2 = VertBase + Face[2];

			if (bFlip)
			{
				TheatreNav::FlipTriangleWinding(I0, I1, I2);
			}

			InOutSoup.Indices.Add(I0);
			InOutSoup.Indices.Add(I1);
			InOutSoup.Indices.Add(I2);
		}

		return bFlip;
	}


	FBox MakeSearchBox(
		const FVector& InStartUE,
		const FVector& InEndUE,
		double InXYMarginCm,
		double InZBelowCm,
		double InZAboveCm)
	{
		const FVector Points[2] = { InStartUE, InEndUE };
		FBox Box(Points, 2);

		Box.Min.X -= InXYMarginCm;
		Box.Min.Y -= InXYMarginCm;
		Box.Max.X += InXYMarginCm;
		Box.Max.Y += InXYMarginCm;
		Box.Min.Z -= InZBelowCm;
		Box.Max.Z += InZAboveCm;

		return Box;
	}


	bool GatherNavGeometry(
		UWorld* InWorld,
		const FGatherParams& InParams,
		FTheatreNavTriSoup& OutSoup,
		FTheatreBakeReport& OutReport)
	{
		using namespace Private;

		const double StartSeconds = FPlatformTime::Seconds();

		OutSoup.Reset();

		// Zeroed explicitly because AppendTriMeshToSoup ACCUMULATES into it across every component,
		// unlike the other counters which are assigned once at the end. Re-using a report would
		// otherwise double-count.
		OutReport.TrianglesCulled = 0;

		OutReport.RequestedBoxUE = InParams.SearchBoxUE;
		OutReport.AgentRadiusCm = InParams.Agent.RadiusCm;
		OutReport.AgentHeightCm = InParams.Agent.HeightCm;
		OutReport.AgentMaxClimbCm = InParams.Agent.MaxClimbCm;
		OutReport.AgentMaxSlopeDegrees = InParams.Agent.MaxSlopeDegrees;
		OutReport.bParamsMeasured = InParams.Agent.bMeasured;

		// ADR 33 D3 — refuse before touching geometry rather than gathering against a wrong-sized
		// agent and producing a plausible navmesh.
		if (!InParams.Agent.IsValid())
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = ETheatreNavFailureReason::InvalidAgentParams;
			OutReport.Message = InParams.Agent.DescribeInvalid();
			return false;
		}

		if (!InWorld)
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = ETheatreNavFailureReason::RecastStageFailed;
			OutReport.Message = TEXT("Gather: no world.");
			return false;
		}

		if (!InParams.SearchBoxUE.IsValid || InParams.SearchBoxUE.GetVolume() <= 0.0)
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = ETheatreNavFailureReason::GridSizeUnexpected;
			OutReport.Message = FString::Printf(
				TEXT("Gather: search box is degenerate (%s). The box derivation is wrong, not the scene."),
				*InParams.SearchBoxUE.ToString());
			return false;
		}

		AUsdStageActor* StageActor = FindStageActor(InWorld);
		if (!StageActor)
		{
			// HARD REFUSAL when provenance gating is on, and this is not defensive coding.
			//
			// With bRequireUsdPrimAttribution, "no stage actor" stops meaning "worse diagnostics" and
			// starts meaning ResolvePrimPath returns empty for EVERY component — so the gate excludes
			// the entire world and the run produces a clean, well-formatted, confident report describing
			// an empty scene. That is the exact silently-wrong-output class this subsystem exists to
			// refuse. A run that cannot tell scene geometry from editor geometry must not proceed.
			if (InParams.bRequireUsdPrimAttribution)
			{
				OutReport.Status = ETheatreNavSolveStatus::Failed;
				OutReport.FailureReason = ETheatreNavFailureReason::RecastStageFailed;
				OutReport.Message = TEXT(
					"Gather: no AUsdStageActor in the world, so no component can be attributed to a prim. "
					"With bRequireUsdPrimAttribution set, every component would be excluded as "
					"non-scene geometry and the solve would report an empty scene as though it succeeded. "
					"Open a stage, or clear bRequireUsdPrimAttribution deliberately for a stage-less test.");
				UE_LOG(LogTheatreNavGather, Error, TEXT("%s"), *OutReport.Message);
				return false;
			}

			// Only reachable with the gate deliberately cleared. Gathering works on any component, but
			// prim attribution will be empty, which makes the gap list much harder to act on.
			UE_LOG(LogTheatreNavGather, Warning,
				TEXT("No AUsdStageActor in the world; gathered geometry will have no prim attribution."));
		}

		const FBox& SearchBox = InParams.SearchBoxUE;

		for (TActorIterator<AActor> ActorIt(InWorld); ActorIt; ++ActorIt)
		{
			AActor* Actor = *ActorIt;
			if (!Actor)
			{
				continue;
			}

			TInlineComponentArray<UPrimitiveComponent*> Components;
			Actor->GetComponents(Components);

			for (UPrimitiveComponent* Component : Components)
			{
				if (!Component)
				{
					continue;
				}

				const FBox ComponentBox = Component->Bounds.GetBox();
				if (!ComponentBox.Intersect(SearchBox))
				{
					continue;
				}

				++OutReport.ComponentsConsidered;

				const FString PrimPath = ResolvePrimPath(StageActor, Component);
				const FName ComponentName = Component->GetFName();

				// Read ONCE per component, here, rather than at rasterisation time. The Recast stage has
				// no stage actor and no USD access by design (ADR 30 D2 keeps pxr out of it), so the
				// gather is the only place this value can be obtained — and doing it per component
				// rather than per triangle keeps it one stage read instead of thousands.
				const FString NavAreaOverride = ResolveNavAreaOverride(StageActor, PrimPath);
				const FVector BoundsExtent = ComponentBox.GetExtent();

				// PROVENANCE GATE — before the collision read, before D10, before anything costs money.
				//
				// No prim path means this was never scene geometry: camera proxies, draw frustums,
				// editor gizmos, and every Unreal actor type added in future. Tested on provenance
				// rather than a class deny-list because a deny-list cannot name what does not exist yet
				// (lead directive 2026-08-27).
				//
				// This is NOT the same condition as ETheatreNavCategory::Unknown, which means a prim
				// path exists but does not match the convention — that correctly stays BLOCKING under
				// D10 and must keep doing so. Measured on bb3 sq01 2026-08-27, this gate is what stops
				// CameraProxyMeshComponent_0 contributing 9340 blocking triangles, 35% of that box's
				// entire gather, and being asked a D10 question it should never have reached.
				//
				// Counted, never silent: the day a native UE mesh is legitimately placed as a set piece,
				// a path walks through it and this counter is the only thing that will say why.
				if (InParams.bRequireUsdPrimAttribution && PrimPath.IsEmpty())
				{
					++OutReport.ComponentsExcludedNotSceneGeometry;
					UE_LOG(LogTheatreNavGather, Verbose,
						TEXT("Excluded %s (%s): no USD prim path, not scene geometry."),
						*ComponentName.ToString(), *Component->GetClass()->GetName());
					continue;
				}

				// Characters, not set geometry. Reported rather than dropped so a scene where the
				// obstacle set looks wrong shows the exclusion instead of hiding it.
				if (Component->IsA<USkeletalMeshComponent>() && !InParams.bIncludeSkeletalMeshes)
				{
					AddGap(OutReport, PrimPath, ComponentName,
						ETheatreNavGatherSkipReason::ExcludedAsCharacter, BoundsExtent);
					continue;
				}

				// The same decision, keyed on PROVENANCE rather than on class — and this is the half
				// that actually catches a blockout character.
				//
				// The check above tests for USkeletalMeshComponent. A kit character payloads geometry
				// that imports as a STATIC mesh (bb3 sq02: /world/sq02/chr/heroN_1/manny/manny_geo),
				// so it passes that test, reaches the area policy, is correctly classified Chr, and is
				// correctly found NOT walkable — which means NULL AREA, which BLOCKS. Three characters
				// standing abreast then contributed 8442 of 8442 blocking triangles and every one of
				// their own start marks refused to snap, 56cm inside its own footprint. Nothing errored:
				// the solve reported three infeasible marks, which reads as bad mark placement.
				//
				// A walker must never be an obstacle to itself, and "it is a character" is a fact about
				// the prim path, not about which component class the importer happened to produce.
				if (!InParams.bIncludeCharacters
					&& TheatreNavAreas::CategoryFromPrimPath(PrimPath) == ETheatreNavCategory::Chr)
				{
					AddGap(OutReport, PrimPath, ComponentName,
						ETheatreNavGatherSkipReason::ExcludedAsCharacter, BoundsExtent);
					continue;
				}

				// ORDER MATTERS: UInstancedStaticMeshComponent derives from UStaticMeshComponent, so
				// the ISM cast must come first. Getting this backwards would gather only the
				// component transform and stack every instance at the ISM's origin — a
				// plausible-looking catastrophe with no error anywhere. USD point instancers import as
				// ISM/HISM, so this is a live case, not a theoretical one.
				if (UInstancedStaticMeshComponent* Ism = Cast<UInstancedStaticMeshComponent>(Component))
				{
					UStaticMesh* Mesh = Ism->GetStaticMesh();
					if (!Mesh || !Mesh->ContainsPhysicsTriMeshData(true))
					{
						AddGap(OutReport, PrimPath, ComponentName,
							ETheatreNavGatherSkipReason::NoCollisionData, BoundsExtent);
						continue;
					}

					FTriMeshCollisionData TriData;
					if (!Mesh->GetPhysicsTriMeshData(&TriData, true))
					{
						AddGap(OutReport, PrimPath, ComponentName,
							ETheatreNavGatherSkipReason::CollisionDataUnreadable, BoundsExtent);
						continue;
					}

					const int32 InstanceCount = Ism->GetInstanceCount();
					bool bAnyFlipped = false;
					int32 InstancesGathered = 0;

					// Snapshot so this component's contribution to the running total can be recovered.
					// AppendTriMeshToSoup accumulates into the report-wide counter by design (a caller
					// totals across components); the per-component delta is what classifies a gap.
					const int32 CulledBefore = OutReport.TrianglesCulled;

					FTheatreNavSourceSpan& Span = BeginSpan(OutSoup, PrimPath, ComponentName, NavAreaOverride);

					for (int32 InstanceIndex = 0; InstanceIndex < InstanceCount; ++InstanceIndex)
					{
						FTransform InstanceToWorld;
						if (!Ism->GetInstanceTransform(InstanceIndex, InstanceToWorld, /*bWorldSpace=*/true))
						{
							continue;
						}

						// Culling per instance, not per component, is a large win here: a scattered
						// prop typically has most of its instances outside the box entirely.
						bAnyFlipped |= AppendTriMeshToSoup(
							TriData, InstanceToWorld, SearchBox, OutSoup, OutReport.TrianglesCulled);
						++InstancesGathered;
					}

					EndSpan(OutSoup, Span, bAnyFlipped);

					const int32 CulledByThis = OutReport.TrianglesCulled - CulledBefore;

					if (Span.IndexCount == 0)
					{
						DiscardSpanIfEmpty(OutSoup, Span);
						AddGap(OutReport, PrimPath, ComponentName,
							ClassifyEmptySpan(CulledByThis), BoundsExtent, CulledByThis);
						continue;
					}

					++OutReport.ComponentsGathered;
					OutReport.ComponentsWindingFlipped += bAnyFlipped ? 1 : 0;

					UE_LOG(LogTheatreNavGather, Verbose,
						TEXT("ISM %s: %d/%d instances, %d tris%s"),
						*ComponentName.ToString(), InstancesGathered, InstanceCount,
						Span.IndexCount / 3, bAnyFlipped ? TEXT(" (winding flipped)") : TEXT(""));
					continue;
				}

				if (UStaticMeshComponent* SmComponent = Cast<UStaticMeshComponent>(Component))
				{
					UStaticMesh* Mesh = SmComponent->GetStaticMesh();
					const FTransform ComponentToWorld = SmComponent->GetComponentTransform();

					// T4: GetPhysicsTriMeshData lives on IInterface_CollisionDataProvider, implemented
					// by UStaticMesh (StaticMesh.h:602, :2255) — NOT on UBodySetup as ADR 30 D3 says.
					//
					// Read the tri mesh regardless of CollisionTraceFlag. That flag governs which
					// representation physics QUERIES use, not whether the data exists — which is what
					// deletes ADR 30's failure mode 2, where Epic's own exporter reads complex
					// collision only when the flag is exactly CTF_UseComplexAsSimple.
					if (Mesh && Mesh->ContainsPhysicsTriMeshData(true))
					{
						FTriMeshCollisionData TriData;
						int32 CulledByThis = 0;

						if (Mesh->GetPhysicsTriMeshData(&TriData, true))
						{
							// --- Does that collision represent the object, or stand in for it?
							//
							// Detection runs even where substitution is DECLINED. A rock that cannot
							// stop the agent is a finding whether or not we can fix it here, and a
							// gather that quietly moves on has hidden the reason a path walks through
							// a rock. Reported either way; substituted only where it is safe.
							ETheatreNavGatherSkipReason Substitution = ETheatreNavGatherSkipReason::None;
							FString UnrepresentativeWhy;

							if (InParams.bSubstituteRenderGeometry
								&& IsCollisionUnrepresentative(
									TriData, *Mesh, ComponentToWorld.GetScale3D(),
									InParams, UnrepresentativeWhy))
							{
								const ETheatreNavCategory Category =
									TheatreNavAreas::CategoryFromPrimPath(PrimPath);

								if (IsCategorySubstitutable(Category, InParams))
								{
									FTriMeshCollisionData RenderData;
									int32 Dropped = 0;

									const TCHAR* RenderSource = TEXT("none");

									// ACCEPT ON IMPROVEMENT, IN THE BOX. Both halves matter.
									//
									// IN THE BOX, because judging a box-culled replacement against the
									// whole asset compares different regions. The first rule ran
									// IsCollisionUnrepresentative on the culled slice, whose height is
									// necessarily a small fraction of a 1.2km cliff, and so refused
									// cliffw's 10,933 in-box triangles against collision's 28.
									//
									// ON IMPROVEMENT, because "is the replacement good?" is the wrong
									// question — the alternative is not perfect geometry, it is the
									// collision we already condemned. tergnd offered 30 in-box triangles
									// against 4 and was refused for not clearing an absolute bar, which
									// left the 4-triangle version in place. Better beats good here.
									const FBox LocalClipBox = SearchBox.InverseTransformBy(ComponentToWorld);
									const int32 CollisionInBox =
										CountTrianglesInLocalBox(TriData, LocalClipBox);

									// SHORT-CIRCUIT: nothing of this asset is in the box, so there is nothing
									// to substitute and no reason to pay for the source read.
									//
									// Sound because collision is COARSER than the source: a coarse
									// triangle's AABB strictly contains the region its finer counterparts
									// occupy, so no collision triangle intersecting the box implies no
									// source triangle does either. Worth the reasoning — without this,
									// probe 1 spent 7.14s deserialising 4.78M source triangles for two
									// components the GAPS list had already reported as fully culled.
									const bool bBuilt = CollisionInBox > 0
										&& BuildRenderGeometry(
											*Mesh, ComponentToWorld, SearchBox,
											InParams.RenderFallbackMaxTrianglesPerComponent,
											TriData.bFlipNormals,
											RenderData, Dropped, RenderSource);

									const int32 SubstituteInBox = bBuilt ? RenderData.Indices.Num() : 0;
									const bool bMaterialGain =
										SubstituteInBox > FMath::Max(CollisionInBox, 1) * 2;

									if (bBuilt && bMaterialGain)
									{
										UE_LOG(LogTheatreNavGather, Log,
											TEXT("%s (%s): collision unrepresentative (%s); substituting ")
											TEXT("from %s — IN BOX %d -> %d tris (%.0fx)%s."),
											*PrimPath, *ComponentName.ToString(), *UnrepresentativeWhy,
											RenderSource, CollisionInBox, SubstituteInBox,
											SubstituteInBox / static_cast<double>(FMath::Max(CollisionInBox, 1)),
											Dropped > 0
												? *FString::Printf(TEXT(", %d over budget DROPPED"), Dropped)
												: TEXT(""));

										TriData = MoveTemp(RenderData);
										Substitution = ETheatreNavGatherSkipReason::RenderGeometryFallback;
										++OutReport.ComponentsUsingRenderFallback;
										OutReport.TrianglesFromRenderFallback += TriData.Indices.Num();
										OutReport.RenderFallbackTrianglesDropped += Dropped;
									}
									else
									{
										Substitution = ETheatreNavGatherSkipReason::DegenerateCollisionNoFallback;
										++OutReport.ComponentsDegenerateCollisionUnfixed;

										// Two DIFFERENT outcomes, said differently. "Nothing of this asset
										// is in the box" is not a verdict on the asset at all, and
										// reporting it as "no source carries more detail" sent a reader
										// after an asset defect that did not exist.
										if (CollisionInBox == 0 && SubstituteInBox == 0)
										{
											UE_LOG(LogTheatreNavGather, Log,
												TEXT("%s (%s): collision unrepresentative (%s), but no ")
												TEXT("geometry of it lies inside the box. Nothing to ")
												TEXT("substitute; not an asset verdict."),
												*PrimPath, *ComponentName.ToString(), *UnrepresentativeWhy);
										}
										else
										{
											UE_LOG(LogTheatreNavGather, Warning,
												TEXT("%s (%s): collision unrepresentative (%s); best source ")
												TEXT("(%s) offers IN BOX %d -> %d tris, not a material gain. ")
												TEXT("Left as authored — it will not block. The asset's ")
												TEXT("collision needs fixing."),
												*PrimPath, *ComponentName.ToString(), *UnrepresentativeWhy,
												RenderSource, CollisionInBox, SubstituteInBox);
										}
									}
								}
								else
								{
									Substitution = ETheatreNavGatherSkipReason::DegenerateCollisionNoFallback;
									++OutReport.ComponentsDegenerateCollisionUnfixed;
									UE_LOG(LogTheatreNavGather, Log,
										TEXT("%s (%s): collision unrepresentative (%s), but category %s is ")
										TEXT("not substitutable. Left as authored."),
										*PrimPath, *ComponentName.ToString(), *UnrepresentativeWhy,
										TheatreNavAreas::LexToString(Category));
								}
							}

							const int32 CulledBefore = OutReport.TrianglesCulled;

							FTheatreNavSourceSpan& Span = BeginSpan(OutSoup, PrimPath, ComponentName, NavAreaOverride);
							const bool bFlipped = AppendTriMeshToSoup(
								TriData, ComponentToWorld, SearchBox, OutSoup, OutReport.TrianglesCulled);
							Span.Approximation = Substitution;
							EndSpan(OutSoup, Span, bFlipped);

							CulledByThis = OutReport.TrianglesCulled - CulledBefore;

							if (Span.IndexCount > 0)
							{
								++OutReport.ComponentsGathered;
								OutReport.ComponentsWindingFlipped += bFlipped ? 1 : 0;
								continue;
							}

							DiscardSpanIfEmpty(OutSoup, Span);
						}

						// CulledByThis stays 0 when GetPhysicsTriMeshData itself failed, which is
						// exactly the case that IS a genuine asset defect — so the classifier lands on
						// CollisionDataUnreadable there without needing a separate branch.
						AddGap(OutReport, PrimPath, ComponentName,
							ClassifyEmptySpan(CulledByThis), BoundsExtent, CulledByThis);
						continue;
					}

					// No complex collision. Try exact simple boxes before falling back to bounds.
					//
					// SCOPE DEVIATION from ADR 30 D3 step 2, stated rather than slipped in: D3 says
					// tessellate every AggGeom primitive (box, sphere, sphyl, convex) the way
					// RecastNavMeshGenerator.cpp does. v1 handles FKBoxElem exactly — it IS a box, so
					// it is free — and treats sphere/sphyl/convex conservatively via the fallback
					// below, REPORTED as an approximation. A box around a barrel over-blocks slightly,
					// which for a filmmaking tool fails in the safe direction and into a mechanism
					// that already exists. Writing three primitive tessellators is deferred, not
					// forgotten.
					UBodySetup* BodySetup = Mesh ? Mesh->GetBodySetup() : nullptr;
					if (BodySetup && BodySetup->AggGeom.BoxElems.Num() > 0)
					{
						FTheatreNavSourceSpan& Span = BeginSpan(OutSoup, PrimPath, ComponentName, NavAreaOverride);
						bool bAnyFlipped = false;

						for (const FKBoxElem& BoxElem : BodySetup->AggGeom.BoxElems)
						{
							// FKBoxElem::X/Y/Z are FULL dimensions, not half-extents — halved here,
							// exactly as RecastNavMeshGenerator.cpp:824 does. Using them unhalved is a
							// silent 2x over-block.
							const FVector HalfExtent(BoxElem.X * 0.5, BoxElem.Y * 0.5, BoxElem.Z * 0.5);
							const FBox ElemBox(-HalfExtent, HalfExtent);
							const FTransform ElemToWorld = BoxElem.GetTransform() * ComponentToWorld;

							bAnyFlipped |= AppendBoxToSoup(ElemBox, ElemToWorld, OutSoup);
						}

						EndSpan(OutSoup, Span, bAnyFlipped);

						const int32 OtherElems =
							BodySetup->AggGeom.SphereElems.Num()
							+ BodySetup->AggGeom.SphylElems.Num()
							+ BodySetup->AggGeom.ConvexElems.Num();

						if (OtherElems > 0)
						{
							// Gathered the boxes but not these — a partial result must be visible.
							AddGap(OutReport, PrimPath, ComponentName,
								ETheatreNavGatherSkipReason::BoxedAsConservativeObstacle, BoundsExtent);
						}

						++OutReport.ComponentsGathered;
						OutReport.ComponentsWindingFlipped += bAnyFlipped ? 1 : 0;
						continue;
					}

					// ADR 30 D4: conservative box for small uncollided components, skip-and-report for
					// large ones.
					const double MaxExtent = BoundsExtent.GetMax();

					// Ordered before the max-extent gate on purpose: a zero-extent box passes that gate
					// most easily of all, so checking it second would let the degenerate case through
					// the guard written to catch the opposite problem.
					if (MaxExtent < InParams.ObbFallbackMinExtentCm)
					{
						AddGap(OutReport, PrimPath, ComponentName,
							ETheatreNavGatherSkipReason::DegenerateBounds, BoundsExtent);
						continue;
					}

					if (MaxExtent <= InParams.ObbFallbackMaxExtentCm)
					{
						FTheatreNavSourceSpan& Span = BeginSpan(OutSoup, PrimPath, ComponentName, NavAreaOverride);
						// Bounds are already world-space and axis-aligned, so identity transform. 12
						// triangles regardless of how complex the source mesh was.
						const bool bFlipped = AppendBoxToSoup(ComponentBox, FTransform::Identity, OutSoup);
						EndSpan(OutSoup, Span, bFlipped);

						++OutReport.ComponentsGathered;
						AddGap(OutReport, PrimPath, ComponentName,
							ETheatreNavGatherSkipReason::BoxedAsConservativeObstacle, BoundsExtent);
						continue;
					}

					AddGap(OutReport, PrimPath, ComponentName,
						ETheatreNavGatherSkipReason::TooLargeToBox, BoundsExtent);
					continue;
				}

				// Some other primitive type inside the box. Not gathered, but counted and named — an
				// unexpected entry here is a finding, not noise.
				AddGap(OutReport, PrimPath, ComponentName,
					ETheatreNavGatherSkipReason::NoCollisionData, BoundsExtent);
			}
		}

		OutReport.TrianglesGathered = OutSoup.NumTriangles();
		OutReport.VerticesGathered = OutSoup.Verts.Num();
		OutReport.GatherSeconds = FPlatformTime::Seconds() - StartSeconds;

		// PER-COMPONENT CENSUS. The totals have never been able to answer the question that actually
		// matters about a coarse gather — WHICH component is coarse. "3220 triangles from 7 components
		// across a 41x30m box" is a number you cannot act on; "this cliff contributed 12" is.
		//
		// Density is printed next to the count deliberately, on the same reasoning as every other paired
		// count here: 12 triangles is correct for a crate and catastrophic for a cliff, and only the
		// count beside the footprint distinguishes them. cm2/tri is the mean area each triangle is
		// standing in for — compare it against the agent radius squared (34^2 = 1156) to see whether a
		// triangle can encode any feature the agent could navigate around.
		if (OutSoup.Sources.Num() > 0)
		{
			struct FCensusRow
			{
				const FTheatreNavSourceSpan* Span = nullptr;
				int32 Triangles = 0;
				double AreaPerTriangleCm2 = 0.0;
			};

			TArray<FCensusRow> Ranked;
			Ranked.Reserve(OutSoup.Sources.Num());

			for (const FTheatreNavSourceSpan& Source : OutSoup.Sources)
			{
				FCensusRow Row;
				Row.Span = &Source;
				Row.Triangles = Source.IndexCount / 3;

				// Footprint from the span's own vertices, IN THE BOX — so this measures what the gather
				// actually handed Recast, not what the asset contains. A cliff mostly outside the box
				// must not be judged coarse on the strength of the part that was culled.
				FBox Footprint(ForceInit);
				for (int32 Offset = 0; Offset < Source.IndexCount; ++Offset)
				{
					Footprint += OutSoup.Verts[OutSoup.Indices[Source.FirstIndex + Offset]];
				}

				if (Row.Triangles > 0 && Footprint.IsValid)
				{
					const FVector Size = Footprint.GetSize();
					Row.AreaPerTriangleCm2 = (Size.X * Size.Y) / static_cast<double>(Row.Triangles);
				}

				Ranked.Add(Row);
			}

			// Coarsest FIRST, by area per triangle. Sorting by triangle count would put a crate at the
			// top and bury the cliff, which is the opposite of useful — the offender is the component
			// standing the most ground per triangle, not the one with the fewest.
			Ranked.Sort([](const FCensusRow& A, const FCensusRow& B)
			{
				return A.AreaPerTriangleCm2 > B.AreaPerTriangleCm2;
			});

			// THE SAME NUMBER the substitution decision uses, read from the same param. It must be one
			// value, not two that happen to agree: A2 attempt 3 took three tries to land because the
			// anchor radius and the snap tolerance were separately-derived numbers that drifted, and the
			// build and the query then disagreed about which surface a mark was on. A census that flags
			// a component the detector does not act on — or the reverse — would be the same bug wearing
			// a different hat, and it would be read as evidence about the scene rather than about us.
			const double AgentFootprintCm2 =
				InParams.Agent.RadiusCm * InParams.Agent.RadiusCm;
			const double CoarseThresholdCm2 =
				AgentFootprintCm2 * InParams.CoarseCollisionAgentFootprintFactor;

			UE_LOG(LogTheatreNavGather, Log,
				TEXT("per-component census (%d gathered), COARSEST FIRST; agent footprint %.0f cm2, ")
				TEXT("coarse above %.0f cm2/tri:"),
				Ranked.Num(), AgentFootprintCm2, CoarseThresholdCm2);

			for (const FCensusRow& Row : Ranked)
			{
				UE_LOG(LogTheatreNavGather, Log, TEXT("    %6d tris  %10.0f cm2/tri  %s  (%s)%s%s"),
					Row.Triangles,
					Row.AreaPerTriangleCm2,
					Row.Span->PrimPath.IsEmpty() ? TEXT("<no prim>") : *Row.Span->PrimPath,
					*Row.Span->ComponentName.ToString(),
					Row.AreaPerTriangleCm2 > CoarseThresholdCm2 ? TEXT("  <-- COARSE") : TEXT(""),
					Row.Span->Approximation != ETheatreNavGatherSkipReason::None
						? *FString::Printf(TEXT("  [%s]"), LexToString(Row.Span->Approximation))
						: TEXT(""));
			}
		}

		if (OutSoup.IsEmpty())
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = ETheatreNavFailureReason::RecastStageFailed;
			// The culled count is in the message deliberately: it separates the two very different
			// causes of an empty gather. 0 culled means nothing was found at all (wrong world, wrong
			// component types, no collision anywhere); a large culled count means geometry WAS found
			// and all of it sat outside the box, i.e. the box is in the wrong place. A bare "no
			// triangles" cannot distinguish those and would send you debugging the wrong stage.
			OutReport.Message = FString::Printf(
				TEXT("Gather produced no triangles. %d components considered, %d gaps, %d triangles culled ")
				TEXT("as outside the box. Box %s. An empty gather is never a clean result — if the culled ")
				TEXT("count is large the box is misplaced, if it is zero nothing was found at all."),
				OutReport.ComponentsConsidered, OutReport.Gaps.Num(), OutReport.TrianglesCulled,
				*SearchBox.ToString());
			return false;
		}

		// A gather that ran over geometry it could not read is SolvedWithGaps, never Solved
		// (ADR 30 D4, lead-ratified 2026-08-21). Later stages may downgrade further, never upgrade.
		OutReport.Status = OutReport.HasGaps()
			? ETheatreNavSolveStatus::SolvedWithGaps
			: ETheatreNavSolveStatus::Solved;

		// The gathered geometry must lie inside the box we asked for. A component transform applied
		// wrongly is otherwise invisible: the triangles are self-consistent, just in the wrong place.
		// Bounds legitimately exceed the box (a mesh straddling the boundary is clipped later by
		// rcRasterizeTriangles' vertsbmin/vertsbmax), so this is a sanity ratio, not equality.
		if (!OutSoup.WorldBounds.Intersect(SearchBox))
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = ETheatreNavFailureReason::GridSizeUnexpected;
			OutReport.Message = FString::Printf(
				TEXT("Gathered geometry bounds %s do not intersect the search box %s. ")
				TEXT("A component transform was misapplied."),
				*OutSoup.WorldBounds.ToString(), *SearchBox.ToString());
			return false;
		}

		return true;
	}
}
