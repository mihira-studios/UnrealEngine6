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

		/** Lower bound on the same fallback. A component whose bounds are smaller than this in every
		 *  axis is reported DegenerateBounds and contributes nothing.
		 *
		 *  Needed because the max-extent gate above is satisfied MOST easily by a zero-extent box, so
		 *  the degenerate case sails through the guard meant to catch cliffs. It then emits 8
		 *  coincident verts and 12 zero-area triangles and increments ComponentsGathered — the report
		 *  claims coverage that Recast discards. Default is deliberately tiny: this exists to catch
		 *  degeneracy, not to filter small props. */
		double ObbFallbackMinExtentCm = 1.0;

		/** Skeletal meshes are characters, not set geometry — and the rehearsal proxy must never be an
		 *  obstacle to itself. Off by default as a decision, not an oversight. Flipping it on is
		 *  supported so the behaviour can be tested rather than argued about. */
		bool bIncludeSkeletalMeshes = false;

		/** The PATH-based half of "characters are not set geometry", and the half that actually holds.
		 *
		 *  bIncludeSkeletalMeshes above tests component CLASS. A blockout character imports as a
		 *  STATIC mesh, sails past it, and is then classified Chr -> not walkable -> NULL AREA, which
		 *  BLOCKS. For the walkers themselves that is exactly backwards, and it fails silently: the
		 *  solve reports an infeasible mark, never a self-collision.
		 *
		 *  Off by default, matching bIncludeSkeletalMeshes, because that decision was already taken
		 *  for characters and this only makes it effective. Flip it on for the genuinely different
		 *  question — a STATIONARY character the group should walk around — which nothing asks yet. */
		bool bIncludeCharacters = false;

		/** Gate on PROVENANCE, not on class: a component with no USD prim path is not part of the shot.
		 *
		 *  Lead directive 2026-08-27 — "ignore any camera actors, or any future unreal actors which may
		 *  or may not contain volumes". A class deny-list cannot satisfy the second half of that, because
		 *  it cannot name what does not exist yet. Provenance can: every Unreal actor type added from
		 *  here on has no prim path and is excluded without anyone touching this code.
		 *
		 *  On by default. Off is supported so a scene can be gathered without a stage for testing, and
		 *  ONLY for that — see the hard refusal in GatherNavGeometry when no AUsdStageActor exists,
		 *  which stops this flag turning "no attribution" into "exclude the entire world". */
		bool bRequireUsdPrimAttribution = true;

		/** Substitute render geometry when complex collision does not represent the object.
		 *
		 *  Lead directive 2026-08-27, after bb3 sq01 showed env collision authored at 11-103m triangle
		 *  edges: cliff_hero_rock_03/_04 resolve to a slab, so Recast builds walkable floor across them
		 *  and a path walks through the rock. */
		bool bSubstituteRenderGeometry = true;

		/** Which categories may have render geometry substituted.
		 *
		 *  fol/ IS DELIBERATELY ABSENT and must stay absent unless someone rules otherwise with their
		 *  eyes open. Foliage render geometry is every leaf card; rasterising it as blocking carves
		 *  holes the size of tree canopies. The record already has 223 canopy triangles reaching the
		 *  WALKABLE set from slope alone (ADR 33 A1 D10) — substituting canopy render geo would be that
		 *  failure with three orders of magnitude more triangles behind it.
		 *
		 *  Grass with degenerate collision is CORRECTLY ignorable. A rock with degenerate collision is
		 *  not. That asymmetry is the whole reason this is a category list rather than a bool. */
		bool bSubstituteRenderGeometryForEnv = true;
		bool bSubstituteRenderGeometryForPrp = true;

		/** Collision is judged unrepresentative when its own bounds are this fraction (or less) of the
		 *  component's render bounds on the vertical axis.
		 *
		 *  VERTICAL, not volume, and that is the point: the failure being detected is a 3D object whose
		 *  collision is a flat slab. A rock 3m tall whose collision has no height is not a rock to
		 *  Recast. Volume ratio would false-negative here, because a slab spanning the rock's footprint
		 *  has a similar XY extent and only the Z tells the truth.
		 *
		 *  Ground is safe from this test by construction — real ground IS flat, so its collision Z and
		 *  render Z agree and the ratio stays near 1. */
		double DegenerateCollisionHeightRatio = 0.25;

		/** Collision is ALSO unrepresentative when one triangle stands in for more than this multiple of
		 *  the agent's footprint (radius squared).
		 *
		 *  This is the test that actually fires on bb3, and the height-ratio one above is kept only
		 *  because it catches a different failure. Measured 2026-08-27 on sq01, cm2 per collision
		 *  triangle:
		 *
		 *      env/cliff1/tergnd     4 tris   98,824,378   <-- ~100m square PER TRIANGLE
		 *      env/cliff1/cliffw    28 tris    3,631,305
		 *      env/cliff1/clifwh    78 tris      383,794
		 *      fol/bantrc12       2915 tris        1,343
		 *      prp/grocka1        8842 tris           38
		 *      prp/medrka1        6728 tris            2
		 *
		 *  The population is BIMODAL with two orders of magnitude of empty space between 1,343 and
		 *  383,794, so this factor is a separator rather than a tuning knob — anything from ~10x to
		 *  ~250x agent footprint partitions the same set. 100x (115,600 cm2, a 3.4m square) sits in the
		 *  middle of the gap, which is where a threshold belongs when one is available.
		 *
		 *  Why the height test could never catch this: tergnd's collision IS the ground. It is not a
		 *  slab standing in for a tall object, so its collision Z matches its render Z and the ratio
		 *  sits near 1. The defect is RESOLUTION, and only area per triangle sees it. */
		double CoarseCollisionAgentFootprintFactor = 100.0;

		/** Per-component ceiling on substituted render triangles.
		 *
		 *  A bound, and one that REPORTS when it bites (FTheatreBakeReport::RenderFallbackTrianglesDropped).
		 *  A silent truncation leaves a hole in exactly the object the substitution existed to represent,
		 *  which reads as full coverage in every count the report prints. */
		int32 RenderFallbackMaxTrianglesPerComponent = 50000;
	};

	/**
	 *  FR3's feasibility gate, and the ONLY thing that should ever look at raw mark separation.
	 *
	 *  ADR 33 declared this (ETheatreNavFailureReason::OverMaxDistance, "fail fast, never grow the
	 *  box") and nothing implemented it, so an out-of-envelope hop was solved anyway: a 8919cm probe on
	 *  2026-08-26 built an 834x603 grid with 527k heightfield spans over 163ms before discovering the
	 *  marks were in disconnected regions. The answer was correct; spending a Recast build to reach it
	 *  was not.
	 *
	 *  FR3 is a ratified forcing ruling: film shots run 3-5 seconds and marks are bounded in separation
	 *  by the shot. The default ceiling is the same 5s-at-~10m/s physical bound the worst-case box test
	 *  in Theatre.Blocking.NavGeometry.SearchBox already asserts against, so the two cannot drift apart
	 *  silently.
	 *
	 *  This is a FEASIBILITY ANSWER, not an error — same class as a mark that will not snap. Growing the
	 *  box to accommodate a longer hop is explicitly forbidden, because the whole bounded-AABB scoping
	 *  decision (D1) is what FR3 bought.
	 *
	 *  @return true when the hop is within the envelope. False sets Status/FailureReason/Message.
	 */
	THEATRE_API bool CheckHopFeasible(
		const FVector& InStartUE,
		const FVector& InGoalUE,
		double InMaxHopDistanceCm,
		FTheatreBakeReport& OutReport);

	/** FR3's ceiling in cm: 5 seconds at ~10 m/s, the physical bound ADR 33's worst-case box test
	 *  already uses. Not a tuning knob — raising it reopens D1's scoping decision. */
	constexpr double DefaultMaxHopDistanceCm = 5000.0;

	/** Which reason an empty span earned, given how many triangles the clip box took from it.
	 *
	 *  Public because this single comparison is the difference between "move your box" and "re-cook
	 *  this asset", and getting it wrong is not visible in the output — it produces a confident,
	 *  well-formatted, wrong instruction. It is exposed so it can be tested, not because callers
	 *  outside the gather need it. */
	THEATRE_API ETheatreNavGatherSkipReason ClassifyEmptySpan(int32 InCulledByThisComponent);

	/**
	 *  Appends one component's complex-collision triangles, transformed into UE world space and
	 *  culled to InClipBoxUE.
	 *
	 *  Pure: no world, no UObject, no editor. This is where a winding or precision bug would live, so
	 *  it is separated from enumeration specifically to be unit-testable with synthetic input.
	 *
	 *  Resolves both gather-time winding flips internally (T3 sources 2 and 3) from InLocalToWorld's
	 *  determinant and InData.bFlipNormals — the caller cannot forget one.
	 *
	 *  CULLING IS NOT AN OPTIMISATION HERE, IT IS LOAD-BEARING. bb3's heavy environment meshes are
	 *  9.8-10.8M triangles each. Without culling, a box clipping one corner of a cliff pulls the whole
	 *  mesh: GetPhysicsTriMeshData allocates a full copy and the soup copies it again as doubles,
	 *  ~235MB of vertices alone, for geometry where a few thousand triangles were inside the box.
	 *  ADR 30 D3 anticipated clipping but placed it at rasterisation (rcRasterizeTriangles'
	 *  vertsbmin/vertsbmax), which trims what Recast PROCESSES, not what the soup HOLDS — a
	 *  distinction that did not matter for corridor-sized boxes and does for ADR 33's.
	 *
	 *  Vertices are emitted lazily through a remap: a source vertex is transformed and stored only
	 *  when a surviving triangle first references it. Culling triangles alone would not help, because
	 *  the vertex array is where the memory actually goes.
	 *
	 *  The test is a conservative triangle-AABB vs box overlap, deliberately not exact SAT. It keeps
	 *  some triangles that do not truly intersect, which is the safe direction: over-including costs
	 *  a few triangles, under-including punches invisible holes in the navmesh.
	 *
	 *  @param InClipBoxUE  UE world space. Must be valid — an invalid box is a programmer error in the
	 *                      caller's box derivation, not a data condition, and is asserted rather than
	 *                      silently treated as "cull everything" or "cull nothing". Pass a
	 *                      deliberately huge box to disable culling.
	 *  @param OutTrianglesCulled  Incremented (not reset) by the number of triangles rejected.
	 *  @return true if the winding was flipped, for FTheatreBakeReport::ComponentsWindingFlipped.
	 */
	THEATRE_API bool AppendTriMeshToSoup(
		const FTriMeshCollisionData& InData,
		const FTransform& InLocalToWorld,
		const FBox& InClipBoxUE,
		FTheatreNavTriSoup& InOutSoup,
		int32& OutTrianglesCulled);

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
