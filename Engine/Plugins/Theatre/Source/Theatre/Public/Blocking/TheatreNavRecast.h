// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

#include "Blocking/TheatreNavTypes.h"

// Forward declarations only — both are `struct` in Recast.h. Declaring either as `class` is an ODR
// violation, not a warning. Recast includes stay inside Private/Blocking/ so ADR 30 D2's containment
// rule holds and no consumer inherits the dependency.
struct rcPolyMesh;
struct rcPolyMeshDetail;

/**
 *  Sub-step 3 — the Recast build stage. Soup in, poly mesh out.
 *
 *  Implements ADR 33 Amendment A1 D10 (nav area policy) and D11 (coincident-surface merge), both
 *  lead-ratified 2026-08-26. The DECISIONS live in TheatreNavAreas.h and TheatreNavSpanMerge.h and are
 *  unit-tested there; this is the traversal that calls them, and it is verified by Theatre.NavProbe
 *  against a real set because it cannot be constructed without a build context.
 *
 *  UE's Recast is NOT stock, and four of these bite silently:
 *   - `rcSpan` fields are nested: `span->data.smin` / `.smax` / `.area`, never `span->smin`.
 *   - `RC_SPAN_HEIGHT_BITS` is 29, not upstream's 13.
 *   - `RC_WALKABLE_AREA` is 63 — the max of a 6-bit field — not 1.
 *   - `rcReal` is `double` here (RC_LARGE_WORLD_COORDINATES_DISABLED == 0), which is why
 *     TheatreNav::UnrealToRecastFlat's double output can feed Recast with no conversion.
 */
namespace TheatreNavRecast
{
	/** Inputs to a Recast build. No defaults on the parts that must be a decision. */
	struct FRecastBuildParams
	{
		FRecastBuildParams() = delete;

		FRecastBuildParams(const FBox& InRequestedBoxUE, const FTheatreNavAgentParams& InAgent)
			: RequestedBoxUE(InRequestedBoxUE)
			, Agent(InAgent)
		{
		}

		/**
		 *  UE world space, cm. The SAME box handed to the gather.
		 *
		 *  The heightfield is sized from THIS, never from FTheatreNavTriSoup::WorldBounds. Measured
		 *  2026-08-26: soup area is 5.1x box area on ordinary geometry, because the gather's clip test
		 *  is a conservative triangle-AABB test and a clipping triangle is kept WHOLE — one coarse
		 *  terrain triangle drags its far vertices thousands of cm outside. Sizing from the soup would
		 *  cost ~8x the cells for no added coverage, and the factor is unbounded.
		 */
		FBox RequestedBoxUE;

		FTheatreNavAgentParams Agent;

		/** Recast cs. Cell count scales with 1/cs^2, so this is the dominant cost knob. */
		double CellSizeCm = 10.0;

		/** Recast ch. Also the quantisation of every vertical tolerance below — walkableClimb and the
		 *  fuse tolerance both become ceil(cm / this), so a coarse value silently rounds them. */
		double CellHeightCm = 5.0;

		/**
		 *  D11's tolerance. Negative means "use Agent.MaxClimbCm", which is both the default AND the
		 *  principled ceiling: two surfaces within one step height are surfaces Recast would have
		 *  connected anyway, so fusing them removes a seam without changing reachability. Fusing
		 *  beyond one step height DOES change reachability, so exceeding MaxClimbCm is a correctness
		 *  change rather than a tuning choice.
		 *
		 *  Deliberately NOT the same field as walkableClimb. Reusing one number for "how high can the
		 *  mannequin step" and "how far apart are two surfaces still the same surface" is how that
		 *  conflation gets locked in.
		 */
		double SurfaceFuseToleranceCm = -1.0;

		/** D11 on/off, exposed so its effect can be measured rather than argued about. */
		bool bCoincidentSurfaceMerge = true;

		/**
		 *  ADR 33 A2 (B) — mark-anchored layer pruning. The two marks, UE world space cm.
		 *
		 *  Required when bMarkAnchoredPruning is on: the pruning is SEEDED from these, so without them
		 *  there is nothing to anchor to. They are the same two points the search box was derived from.
		 */
		FVector StartMarkUE = FVector::ZeroVector;
		FVector GoalMarkUE = FVector::ZeroVector;

		/**
		 *  Doc 89a slice X4: further points whose walkable patch the mark-anchored prune must KEEP - a Route take
		 *  with a traversal (vault / hurdle / mantle) passes every other mark, each take-off and landing, and an
		 *  obstacle's top for a mantle / climb. Each keeps the component its own nearest-by-height span is in (the
		 *  largest-nearby preference is START / GOAL's only: it would trade an obstacle top for the floor beside it).
		 *  They only ADD kept components. EMPTY for every other build (GenAnim, a Route take with no traversal):
		 *  nothing reads it then, so those builds are unchanged.
		 */
		TArray<FVector> ExtraAnchorsUE;

		/**
		 *  Discard every walkable span not reachable from a mark.
		 *
		 *  The lead's rule: "if there is no end mark on the scaffolding, we never need to calculate the
		 *  nav mesh that goes up there." It is justified by the AUTHORING CONVENTION, not by geometry —
		 *  in this set `env/cliff1/clifwh` (the hero walkable surface) is placed ON `env/cliff1/tergnd`
		 *  (a coarse base terrain), so where the hero surface exists the base is never what anyone walks
		 *  on. Measured 2026-08-26: navigating both produced 4 components stacked 210/270/700cm apart,
		 *  and the two marks anchored into two different ones, which is why the path solve failed.
		 *
		 *  COMPLEMENTARY to D11, not a replacement. The merge fuses surfaces that are near-coincident
		 *  (within one step); this removes surfaces that are genuinely separated AND irrelevant. Turning
		 *  the merge off does not turn this on, or vice versa.
		 *
		 *  Why it also gets walk-under right, which a plain "topmost wins" does not: scaffolding with no
		 *  mark on it is unreachable, so its deck is pruned, while its geometry still blocks — and
		 *  rcFilterWalkableLowHeightSpans leaves the ground beneath intact because the clearance exceeds
		 *  agent height. A solid crate gets the opposite and equally correct treatment: its top is
		 *  pruned, and the ground under it was already removed as low-ceiling, so the footprint is a hole
		 *  a ground path routes around.
		 */
		bool bMarkAnchoredPruning = true;

		/** How far from a mark, in cm, to look for a span to anchor to. Same reasoning as the query
		 *  stage's horizontal snap tolerance: the navmesh is inset from the true walkable boundary by
		 *  the erosion radius, so a mark placed against a wall is that far from any span. Negative
		 *  derives it as ceil(AgentRadius / cs) * cs. */
		double AnchorSearchRadiusCm = -1.0;

		/**
		 *  ADR 33 A2 (C) — rcMedianFilterWalkableArea, which exists in UE's Recast and was never called.
		 *
		 *  Smooths single-cell area speckle. Measured 2026-08-26: 41% of navmesh triangles had an aspect
		 *  ratio over 50 (p90 480, max 7151), which is what produces the small bumps and ridges. This
		 *  treats the symptom — the cause is env collision proxies at 11-103m triangle edges meeting
		 *  prop collision at 4-9cm, and the durable fix for that is upstream in the assets.
		 */
		bool bMedianFilterWalkableArea = true;

		int32 MinRegionAreaCells = 8;
		int32 MergeRegionAreaCells = 20;
		int32 MaxEdgeLenCells = 12;
		double MaxSimplificationError = 1.3;
		double DetailSampleDistCells = 6.0;
		double DetailSampleMaxErrorCells = 1.0;

		/** Resolves SurfaceFuseToleranceCm's "use the agent" sentinel. */
		double GetEffectiveFuseToleranceCm() const
		{
			return SurfaceFuseToleranceCm < 0.0 ? Agent.MaxClimbCm : SurfaceFuseToleranceCm;
		}
	};

	/**
	 *  Move-only RAII owner of the poly mesh and detail mesh.
	 *
	 *  Separate from FTheatreNavMeshHandle on purpose: that owns the DETOUR side (dtNavMesh +
	 *  dtNavMeshQuery), this owns the RECAST side, and dtCreateNavMeshData in sub-step 4 needs both
	 *  alive at once — the poly mesh is its input, the navmesh its output. Merging them would make the
	 *  Recast intermediates outlive the one call that needs them.
	 *
	 *  Not a UObject, for the same reason FTheatreNavMeshHandle is not: plain C++ allocations, lifetime
	 *  is one solve, no GC entanglement.
	 */
	class THEATRE_API FRecastBuild
	{
	public:
		FRecastBuild() = default;
		~FRecastBuild();

		FRecastBuild(const FRecastBuild&) = delete;
		FRecastBuild& operator=(const FRecastBuild&) = delete;

		FRecastBuild(FRecastBuild&& InOther) noexcept;
		FRecastBuild& operator=(FRecastBuild&& InOther) noexcept;

		bool IsValid() const { return PolyMesh != nullptr; }

		/** Frees both and returns to empty. Safe on an already-empty build. */
		void Reset();

		/** Non-owning; valid only while this object is. Dereferencing needs a Recast include, so in
		 *  practice only Private/Blocking/ can use these. */
		rcPolyMesh* GetPolyMesh() const { return PolyMesh; }
		rcPolyMeshDetail* GetDetailMesh() const { return DetailMesh; }

		/** Takes ownership. Used only by BuildRecastNavData. */
		void AdoptMeshes(rcPolyMesh* InPolyMesh, rcPolyMeshDetail* InDetailMesh);

	private:
		rcPolyMesh* PolyMesh = nullptr;
		rcPolyMeshDetail* DetailMesh = nullptr;
	};

	/**
	 *  Runs the Recast pipeline over a gathered soup.
	 *
	 *  Every stage that can silently produce nothing is counted into OutReport and a zero is a HARD
	 *  FAILURE naming the stage (ADR 33 D7). Recast's own log messages are routed into the report's
	 *  Message on failure, because otherwise a stage returning false has no explanation attached.
	 *
	 *  @return true on a usable poly mesh. False leaves OutBuild empty and OutReport::Message
	 *          non-empty, always.
	 */
	THEATRE_API bool BuildRecastNavData(
		const FTheatreNavTriSoup& InSoup,
		const FRecastBuildParams& InParams,
		FRecastBuild& OutBuild,
		FTheatreBakeReport& OutReport);

	/**
	 *  Converts the built DETAIL mesh back to UE space as a plain triangle list, for the OBJ dump.
	 *
	 *  The detail mesh rather than the poly mesh because its vertices are already rcReal world
	 *  positions, where rcPolyMesh stores quantised cell coordinates that have to be rescaled by
	 *  bmin/cs/ch — one less conversion to get wrong in a diagnostic.
	 *
	 *  Output is in UE WINDING, matching the soup dump, so the two OBJs can be loaded together and
	 *  compared without one appearing inside-out. This is the artefact that answers "where is my
	 *  navmesh", which no count in the report can.
	 */
	THEATRE_API bool ExtractDetailMeshUE(
		const FRecastBuild& InBuild,
		TArray<FVector>& OutVerts,
		TArray<int32>& OutIndices);
}
