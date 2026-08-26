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
			// Not fatal — gathering works on any component. But prim attribution will be empty, which
			// makes the gap list much harder to act on, so say so once.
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

				// Characters, not set geometry. Reported rather than dropped so a scene where the
				// obstacle set looks wrong shows the exclusion instead of hiding it.
				if (Component->IsA<USkeletalMeshComponent>() && !InParams.bIncludeSkeletalMeshes)
				{
					AddGap(OutReport, PrimPath, ComponentName,
						ETheatreNavGatherSkipReason::NoCollisionData, BoundsExtent);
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
							const int32 CulledBefore = OutReport.TrianglesCulled;

							FTheatreNavSourceSpan& Span = BeginSpan(OutSoup, PrimPath, ComponentName, NavAreaOverride);
							const bool bFlipped = AppendTriMeshToSoup(
								TriData, ComponentToWorld, SearchBox, OutSoup, OutReport.TrianglesCulled);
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
