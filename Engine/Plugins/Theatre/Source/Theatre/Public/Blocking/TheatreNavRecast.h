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
