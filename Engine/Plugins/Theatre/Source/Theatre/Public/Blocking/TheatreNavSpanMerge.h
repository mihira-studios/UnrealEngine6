// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

/**
 *  ADR 33 Amendment A1 D11 — coincident-surface merge.
 *
 *  The requirement, in the lead's words: as long as surfaces overlap, the result is one continuous
 *  navmesh even if offset from the true surface; a genuine gap appears as a hole. Offset is cheap
 *  here specifically because ADR 29's two-bone IK pass corrects foot placement against real geometry
 *  at bake time — the navmesh must be topologically right, not geometrically exact. That reasoning
 *  does NOT transfer to a game navmesh.
 *
 *  NOT "keep the topmost walkable span." That was the original proposal and D10 breaks it: with
 *  `prp/` walkable, a 3m crate's top becomes the topmost walkable span, the ground beneath it is
 *  discarded, and its near-vertical sides put it far beyond walkableClimb from anything — leaving a
 *  hole in the ground where the crate stands PLUS an unreachable island on top of it. Strictly worse
 *  than either policy alone, and it fails silently as a plausible-looking wrong path. Expect a reader
 *  to reinvent the naive form; this is why it is written down.
 *
 *  Pure, and Recast-free on purpose. The real pass walks rcSpan linked lists inside a heightfield —
 *  which cannot be constructed without a build context — so the DECISION is separated from the
 *  traversal and unit-tested with synthetic columns. UE's rcSpan is also not stock Recast: its fields
 *  are nested under `data` (`span->data.smin`, not `span->smin`) and RC_SPAN_HEIGHT_BITS is 29 rather
 *  than the upstream 13, so heights are unsigned 29-bit. Keeping this half free of that is what lets
 *  the rule be tested at all.
 */

/** One span in a heightfield column, reduced to what the merge rule needs. Cell units, not cm. */
struct FTheatreNavSpanRange
{
	/** rcSpanData::smin — the bottom of the solid span. */
	uint32 MinCell = 0;

	/** rcSpanData::smax — the TOP of the solid span, and therefore the walkable surface. Separation
	 *  between two surfaces is measured top-to-top; measuring bottom-to-bottom would compare the
	 *  undersides of two solids, which is not what a character stands on. */
	uint32 MaxCell = 0;

	/** rcSpanData::area. Compared against the null area ID passed to SelectDiscards rather than
	 *  hard-coded, so this struct carries no Recast dependency. */
	uint8 AreaId = 0;
};

namespace TheatreNavSpanMerge
{
	/**
	 *  Decides which spans in one column are redundant.
	 *
	 *  The rule:
	 *
	 *      Walk WALKABLE spans top-down. Keep the first. For each subsequent walkable span, measure
	 *      its separation from the last KEPT span, top to top. Within InFuseToleranceCells it is the
	 *      same surface seen twice — discard it. Beyond the tolerance it is a genuine second layer —
	 *      KEEP it, and it becomes the new reference.
	 *
	 *  Measuring against the last KEPT span rather than the immediately preceding one is load-bearing.
	 *  Against the previous span, a staircase of N treads each one tolerance below the last would
	 *  collapse the entire flight into its top step, because every neighbouring pair is individually
	 *  within tolerance. Against the last kept span, the flight survives as distinct layers. The
	 *  difference only shows up with three or more spans in a column, which is exactly the case a
	 *  two-span test would miss.
	 *
	 *  Non-walkable spans are never discarded and never become the reference. They still occlude —
	 *  that is rcFilterWalkableLowHeightSpans' job, not this pass's — so a low foliage canopy still
	 *  correctly removes the floor beneath it. D10 and D11 compose rather than fight.
	 *
	 *  @param InColumnTopDown       Spans in one column, ordered TOP FIRST (descending MaxCell).
	 *                               Asserted, not sorted: Recast stores columns bottom-up, so the
	 *                               caller must reverse deliberately. Silently sorting here would hide
	 *                               a traversal-direction bug that produces a plausible navmesh.
	 *  @param InFuseToleranceCells  Separation at or below which two surfaces are the same surface.
	 *                               Derived from Theatre.Nav.SurfaceFuseToleranceCm / cellHeight.
	 *                               Zero is legal and means "fuse only exactly coincident surfaces".
	 *  @param InNullAreaId          The area ID meaning "blocks, never floor" (Recast's RC_NULL_AREA).
	 *  @param OutDiscardIndices     Indices into InColumnTopDown to drop. Reset by this call. Its
	 *                               COUNT is the diagnostic ADR 33 A1 requires be reported: zero
	 *                               confirms the set really was single-valued, and a large count under
	 *                               D10 means a tall prop is eating the ground beneath it.
	 */
	THEATRE_API void SelectDiscards(
		TArrayView<const FTheatreNavSpanRange> InColumnTopDown,
		int32 InFuseToleranceCells,
		uint8 InNullAreaId,
		TArray<int32>& OutDiscardIndices);
}
