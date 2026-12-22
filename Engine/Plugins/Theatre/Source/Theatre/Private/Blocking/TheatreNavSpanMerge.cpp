// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavSpanMerge.h"

namespace TheatreNavSpanMerge
{
	void SelectDiscards(
		TArrayView<const FTheatreNavSpanRange> InColumnTopDown,
		int32 InFuseToleranceCells,
		uint8 InNullAreaId,
		TArray<int32>& OutDiscardIndices)
	{
		OutDiscardIndices.Reset();

		// A negative tolerance is a caller-side unit conversion gone wrong (cm/ch with a zero or
		// negative cell height), not a data condition. Silently clamping it to zero would turn a
		// broken config into "merge nothing", which looks exactly like a correctly-configured set that
		// happens to have no coincident surfaces.
		checkf(InFuseToleranceCells >= 0,
			TEXT("SelectDiscards: negative fuse tolerance (%d cells) — check the cm/cellHeight conversion."),
			InFuseToleranceCells);

		if (InColumnTopDown.Num() < 2)
		{
			return;
		}

#if DO_CHECK
		// Ordering is a precondition, not something to fix up here. Recast stores columns bottom-up,
		// so a caller that forgot to reverse would otherwise get a merge that keeps the LOWEST surface
		// and discards everything above it — a navmesh under the floor, which renders as a plausible
		// path and is nearly impossible to attribute back to this function.
		for (int32 Index = 1; Index < InColumnTopDown.Num(); ++Index)
		{
			checkf(InColumnTopDown[Index].MaxCell <= InColumnTopDown[Index - 1].MaxCell,
				TEXT("SelectDiscards: column is not ordered top-down at index %d (%u above %u)."),
				Index, InColumnTopDown[Index - 1].MaxCell, InColumnTopDown[Index].MaxCell);
		}
#endif

		// Index of the last span kept as a walkable reference surface. INDEX_NONE until the first
		// walkable span is seen, so a column whose upper spans are all foliage still anchors on the
		// first real floor rather than on a leaf.
		int32 LastKeptIndex = INDEX_NONE;

		for (int32 Index = 0; Index < InColumnTopDown.Num(); ++Index)
		{
			const FTheatreNavSpanRange& Span = InColumnTopDown[Index];

			// Blocking spans neither compete nor anchor. Occlusion is rcFilterWalkableLowHeightSpans'
			// job; letting a canopy span become the reference here would measure the next real floor
			// against a leaf and either fuse or split it for entirely the wrong reason.
			if (Span.AreaId == InNullAreaId)
			{
				continue;
			}

			if (LastKeptIndex == INDEX_NONE)
			{
				LastKeptIndex = Index;
				continue;
			}

			// Top-to-top, and unsigned-safe: the ordering precondition above guarantees the kept span
			// is at or above this one, so the subtraction cannot wrap. Doing it the other way round
			// would underflow into a huge value and read as "genuinely separated", keeping every span.
			const uint32 SeparationCells =
				InColumnTopDown[LastKeptIndex].MaxCell - Span.MaxCell;

			if (SeparationCells <= static_cast<uint32>(InFuseToleranceCells))
			{
				// Same surface, offset. Drop it — and crucially do NOT move the reference, so a long
				// run of near-coincident surfaces collapses onto one rather than walking downward a
				// tolerance at a time.
				OutDiscardIndices.Add(Index);
				continue;
			}

			// Genuinely separated: a real second layer. Keep it and re-anchor.
			LastKeptIndex = Index;
		}
	}
}
