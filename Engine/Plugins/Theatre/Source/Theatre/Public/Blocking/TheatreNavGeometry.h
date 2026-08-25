// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"
#include "Blocking/TheatreNavTypes.h"

class UWorld;
class UPrimitiveComponent;
class AUsdStageActor;

// PhysicsCore type, forward-declared so this header does not drag PhysicsCore into every consumer.
// Callers of AppendTriMeshToSoup need the full type and must include
// "Interface_CollisionDataProviderCore.h" themselves — in practice only Private/Blocking/ and its
// tests do.
struct FTriMeshCollisionData;

/**
 *  Stage 1 of the nav pipeline: turn the live scene inside a box into a triangle soup.
 *  Design record: .crew/design/33-ADR-bounded-aabb-nav-solve.md D1, D3, D9 and traps T3, T4, T6;
 *  ADR 30 D3 (gather from live components) and D4 (report gaps, never exclude silently).
 *
 *  OUTPUT CONTRACT: UE world space, UE winding, per FTheatreNavTriSoup. The Unreal->Recast basis flip
 *  is NOT applied here — it belongs to the conversion step, applied once and uniformly. This stage
 *  resolves only the two gather-time flip sources (mirrored component transforms, per-mesh
 *  bFlipNormals) so that its output is a valid UE-space mesh that can be dumped to OBJ and opened
 *  next to the exported scene.
 */
namespace TheatreNavGeometry
{
	/** Inputs to a gather. Deliberately no defaults on the parts that must be a decision. */
	struct FGatherParams
	{
		FGatherParams() = delete;

		FGatherParams(const FBox& InSearchBoxUE, const FTheatreNavAgentParams& InAgent)
			: SearchBoxUE(InSearchBoxUE)
			, Agent(InAgent)
		{
		}

		/** UE world space, cm. Derived by the caller from the two endpoints plus margin (ADR 33 D1). */
		FBox SearchBoxUE;

		/** ADR 33 D3 — carried through to the report so a solve can never quietly claim authority it
		 *  does not have. Not used for gathering itself; the box already encodes the margin. */
		FTheatreNavAgentParams Agent;

		/** ADR 30 D4. An uncollided component whose world bounds have max extent at or below this gets
		 *  a conservative 12-triangle box obstacle. Above it, the component is skipped and reported:
		 *  a cliff's bounding box would cover the walkable valley floor and make everything
		 *  unreachable, and over-blocking at that scale is worse than under-blocking. */
		double ObbFallbackMaxExtentCm = 500.0;

		/** Skeletal meshes are characters, not set geometry — and the rehearsal proxy must never be an
		 *  obstacle to itself. Off by default as a decision, not an oversight. Flipping it on is
		 *  supported so the behaviour can be tested rather than argued about. */
		bool bIncludeSkeletalMeshes = false;
	};

	/**
	 *  Appends one component's complex-collision triangles, transformed into UE world space.
	 *
	 *  Pure: no world, no UObject, no editor. This is where a winding or precision bug would live, so
	 *  it is separated from enumeration specifically to be unit-testable with synthetic input.
	 *
	 *  Resolves both gather-time winding flips internally (T3 sources 2 and 3) from InLocalToWorld's
	 *  determinant and InData.bFlipNormals — the caller cannot forget one.
	 *
	 *  @return true if the winding was flipped, for FTheatreBakeReport::ComponentsWindingFlipped.
	 */
	THEATRE_API bool AppendTriMeshToSoup(
		const FTriMeshCollisionData& InData,
		const FTransform& InLocalToWorld,
		FTheatreNavTriSoup& InOutSoup);

	/**
	 *  Appends an axis-aligned box, expressed in the local space of InLocalToWorld, as 12 triangles
	 *  wound outward in UE space. Used for FKBoxElem simple collision and for D4's conservative
	 *  fallback. Also pure and unit-testable.
	 *
	 *  @return true if the winding was flipped (mirrored transform).
	 */
	THEATRE_API bool AppendBoxToSoup(
		const FBox& InLocalBox,
		const FTransform& InLocalToWorld,
		FTheatreNavTriSoup& InOutSoup);

	/**
	 *  Enumerates primitive components overlapping the search box and gathers their collision
	 *  geometry. Game thread only — it touches components and the USD stage actor.
	 *
	 *  Enumeration is COMPONENT-FIRST, which amends ADR 30 D3's prim-first mechanism while inheriting
	 *  its rationale. Three reasons, recorded so this is not read as drift:
	 *    1. Deciding which *prims* overlap needs USD bounds reads, i.e. pxr in this module — which has
	 *       no bUseRTTI (only TheatreUsdOutlinerViewModels does). Prim-first buys an RTTI dependency
	 *       for nothing.
	 *    2. GetGeneratedComponent "may correspond to a parent prim, if the prim at PrimPath was
	 *       collapsed" (USDStageActor.h:291-292). With collapsed static subtrees, prim-first
	 *       double-counts and misses. Component-first sees each component exactly once.
	 *    3. It is more faithful to D3's actual argument — the live components are the already-resolved
	 *       answer to transform composition, units, instancing and collision approximation.
	 *  Attribution back to a prim path, for the report and the gap list, uses the reverse lookup
	 *  AUsdStageActor::GetSourcePrimPath (USDStageActor.h:313).
	 *
	 *  Never returns a silent empty result: a gather that found nothing sets a failure reason and a
	 *  message, and every component that contributed nothing is enumerated in OutReport.Gaps.
	 *
	 *  @return true if at least one triangle was gathered.
	 */
	THEATRE_API bool GatherNavGeometry(
		UWorld* InWorld,
		const FGatherParams& InParams,
		FTheatreNavTriSoup& OutSoup,
		FTheatreBakeReport& OutReport);

	/** Builds the search box from two endpoints plus margin. ADR 33 D1. Asserts the margin floor
	 *  (> agentRadius + 2*cs) is respected, since a box that erodes to nothing reports a false
	 *  "unreachable" rather than an error. */
	THEATRE_API FBox MakeSearchBox(
		const FVector& InStartUE,
		const FVector& InEndUE,
		double InXYMarginCm,
		double InZBelowCm,
		double InZAboveCm);
}
