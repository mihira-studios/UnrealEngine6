// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavTypes.h"

const TCHAR* LexToString(ETheatreNavSolveStatus InStatus)
{
	switch (InStatus)
	{
	case ETheatreNavSolveStatus::NotRun:         return TEXT("NotRun");
	case ETheatreNavSolveStatus::Solved:         return TEXT("Solved");
	case ETheatreNavSolveStatus::SolvedWithGaps: return TEXT("SolvedWithGaps");
	case ETheatreNavSolveStatus::Failed:         return TEXT("Failed");
	}
	return TEXT("<unhandled ETheatreNavSolveStatus>");
}

const TCHAR* LexToString(ETheatreNavFailureReason InReason)
{
	switch (InReason)
	{
	case ETheatreNavFailureReason::None:                return TEXT("None");
	case ETheatreNavFailureReason::OverMaxDistance:     return TEXT("OverMaxDistance");
	case ETheatreNavFailureReason::InvalidAgentParams:  return TEXT("InvalidAgentParams");
	case ETheatreNavFailureReason::BoxMarginTooSmall:   return TEXT("BoxMarginTooSmall");
	case ETheatreNavFailureReason::GridSizeUnexpected:  return TEXT("GridSizeUnexpected");
	case ETheatreNavFailureReason::RecastStageFailed:   return TEXT("RecastStageFailed");
	case ETheatreNavFailureReason::DetourCreateFailed:  return TEXT("DetourCreateFailed");
	case ETheatreNavFailureReason::StartOffNavMesh:     return TEXT("StartOffNavMesh");
	case ETheatreNavFailureReason::GoalOffNavMesh:      return TEXT("GoalOffNavMesh");
	case ETheatreNavFailureReason::NoRouteFound:        return TEXT("NoRouteFound");
	}
	return TEXT("<unhandled ETheatreNavFailureReason>");
}

const TCHAR* LexToString(ETheatreNavGatherSkipReason InReason)
{
	switch (InReason)
	{
	case ETheatreNavGatherSkipReason::None:                        return TEXT("None");
	case ETheatreNavGatherSkipReason::NoCollisionData:             return TEXT("NoCollisionData");
	case ETheatreNavGatherSkipReason::BoxedAsConservativeObstacle: return TEXT("BoxedAsConservativeObstacle");
	case ETheatreNavGatherSkipReason::TooLargeToBox:               return TEXT("TooLargeToBox");
	case ETheatreNavGatherSkipReason::ComponentUnresolved:         return TEXT("ComponentUnresolved");
	case ETheatreNavGatherSkipReason::CollisionDataUnreadable:     return TEXT("CollisionDataUnreadable");
	case ETheatreNavGatherSkipReason::AllTrianglesCulled:          return TEXT("AllTrianglesCulled");
	case ETheatreNavGatherSkipReason::DegenerateBounds:            return TEXT("DegenerateBounds");
	}
	return TEXT("<unhandled ETheatreNavGatherSkipReason>");
}


FString FTheatreNavAgentParams::DescribeInvalid() const
{
	if (IsValid())
	{
		return FString();
	}

	// Name every failing field rather than the first. A caller fixing one and rebuilding only to hit
	// the next is exactly the kind of avoidable round trip this exists to prevent.
	TArray<FString> Problems;

	if (!FMath::IsFinite(RadiusCm) || RadiusCm <= 0.0)
	{
		Problems.Add(FString::Printf(TEXT("RadiusCm must be finite and > 0 (got %g)"), RadiusCm));
	}
	if (!FMath::IsFinite(HeightCm) || HeightCm <= 0.0)
	{
		Problems.Add(FString::Printf(TEXT("HeightCm must be finite and > 0 (got %g)"), HeightCm));
	}
	// MaxClimbCm may legitimately be 0 — a character that cannot step up at all is a valid config.
	if (!FMath::IsFinite(MaxClimbCm) || MaxClimbCm < 0.0)
	{
		Problems.Add(FString::Printf(TEXT("MaxClimbCm must be finite and >= 0 (got %g)"), MaxClimbCm));
	}
	// Likewise MaxSlopeDegrees == 0 (flat ground only). 90 and above is meaningless to Recast: it
	// feeds rcConfig::walkableSlopeAngle, where a vertical wall would classify as walkable floor.
	if (!FMath::IsFinite(MaxSlopeDegrees) || MaxSlopeDegrees < 0.0 || MaxSlopeDegrees >= 90.0)
	{
		Problems.Add(FString::Printf(
			TEXT("MaxSlopeDegrees must be finite and in [0, 90) (got %g)"), MaxSlopeDegrees));
	}

	return FString::Printf(
		TEXT("Invalid FTheatreNavAgentParams: %s. These are never defaulted or substituted — supply "
			 "measured values, or configured values with bMeasured = false."),
		*FString::Join(Problems, TEXT("; ")));
}


FString FTheatreBakeReport::ToDetailedString() const
{
	// Annotates a stage count of zero. Under ADR 30 D10 / ADR 33 D7 a zero at any Recast stage is a
	// hard error, so the value of this string is that a human scanning it can see WHERE the pipeline
	// went empty without correlating against separate log lines.
	auto Flag = [](int32 InCount) -> const TCHAR*
	{
		return InCount == 0 ? TEXT("   <-- ZERO") : TEXT("");
	};

	FString Out;

	Out += FString::Printf(TEXT("Theatre nav bake report\n"));
	Out += FString::Printf(TEXT("  status            : %s\n"), LexToString(Status));

	if (Status == ETheatreNavSolveStatus::Failed)
	{
		Out += FString::Printf(TEXT("  failure           : %s\n"), LexToString(FailureReason));
		// Message being empty here is itself a defect — brief 21's acceptance criteria (as amended by
		// A6) require every failure to carry a rationale naming the specific cause.
		Out += FString::Printf(TEXT("  message           : %s\n"),
			Message.IsEmpty() ? TEXT("<MISSING — a failure must always name its cause>") : *Message);
	}
	else if (!Message.IsEmpty())
	{
		Out += FString::Printf(TEXT("  message           : %s\n"), *Message);
	}

	// A solve refused BEFORE the gather ran stops here.
	//
	// Every stage line below would print a zero, and every "<-- ZERO" and "solve CANNOT succeed" callout
	// would fire — for stages that were never asked to do anything. That is not a report of a failure,
	// it is a report of a failure PLUS eight invented ones, and it reads as a malfunction. The one real
	// case today is OverMaxDistance (FR3's gate, which runs first by design), but the test is on the
	// evidence rather than the reason so any future pre-gather refusal inherits it.
	const bool bRefusedBeforeGather =
		Status == ETheatreNavSolveStatus::Failed && ComponentsConsidered == 0 && !RequestedBoxUE.IsValid;

	if (bRefusedBeforeGather)
	{
		Out += TEXT("  (refused before the gather ran; no stage below was executed)\n");
		return Out;
	}

	Out += FString::Printf(TEXT("  agent             : radius %.1f  height %.1f  climb %.1f  slope %.1f deg  (%s)\n"),
		AgentRadiusCm, AgentHeightCm, AgentMaxClimbCm, AgentMaxSlopeDegrees,
		bParamsMeasured ? TEXT("measured") : TEXT("CONFIGURED, not measured"));

	Out += FString::Printf(TEXT("  box (UE)          : %s  extent %s\n"),
		*RequestedBoxUE.ToString(), *RequestedBoxUE.GetExtent().ToString());
	Out += FString::Printf(TEXT("  cells             : cs %.2f  ch %.2f  grid %d x %d\n"),
		CellSizeCm, CellHeightCm, GridWidth, GridHeight);

	Out += FString::Printf(TEXT("  gather            : %d/%d components, %d tris, %d verts, %d winding-flipped\n"),
		ComponentsGathered, ComponentsConsidered, TrianglesGathered, VerticesGathered,
		ComponentsWindingFlipped);
	Out += FString::Printf(TEXT("  culled            : %d tris outside the box%s\n"),
		TrianglesCulled,
		// The diagnostic case worth calling out inline: everything was rejected, which means the box
		// is in the wrong place rather than the scene being empty.
		(TrianglesGathered == 0 && TrianglesCulled > 0)
			? TEXT("   <-- ALL of it; the box is in the wrong place") : TEXT(""));

	// D10's split, printed before the Recast stages because it is what DECIDES those stages' inputs.
	// An unattributed count is called out inline: under D10 unattributed geometry blocks, so it is the
	// first suspect when the walkable stages come back at zero.
	Out += FString::Printf(TEXT("  areas (D10)       : %d walkable-candidate tris, %d blocking, %d unattributed%s\n"),
		WalkableCandidateTriangles, BlockingTriangles, UnattributedTriangles,
		UnattributedTriangles > 0
			? TEXT("   <-- unattributed geometry BLOCKS; check prim paths before blaming Recast")
			: TEXT(""));

	Out += FString::Printf(TEXT("  merge (D11)       : %d walkable spans discarded as coincident\n"),
		WalkableSpansDiscardedByMerge);

	// Anchors first, because the prune count is uninterpretable without them: a big prune with 2 anchors
	// is the feature working, with 1 it means the other mark has nowhere to stand.
	// Kept is printed next to pruned because pruned ALONE is uninterpretable: "475,774 pruned" reads as
	// the feature working hard right up until you notice only 128 were kept.
	//
	// And the callouts are gated on the pass having RUN. A disabled pass reports 0/0/0, which is
	// indistinguishable from a pass that found nothing — and drawing "the solve CANNOT succeed" from
	// that ambiguity is inventing a finding for work nobody asked for.
	if (!bMarkAnchoredPruningRan)
	{
		Out += TEXT("  prune (A2 B)      : disabled\n");
	}
	else
	{
		const int32 WalkableBeforePrune = WalkableSpansKeptByAnchor + WalkableSpansPrunedByAnchor;
		Out += FString::Printf(
			TEXT("  prune (A2 B)      : %d/2 anchors (%d occluded), kept %d of %d walkable spans, pruned %d%s%s\n"),
			MarkAnchorsFound, MarkAnchorsOccluded,
			WalkableSpansKeptByAnchor, WalkableBeforePrune, WalkableSpansPrunedByAnchor,
			MarkAnchorsFound < 2
				? TEXT("   <-- fewer than 2 anchors; the solve CANNOT succeed") : TEXT(""),
			(WalkableBeforePrune > 1000 && WalkableSpansKeptByAnchor * 100 < WalkableBeforePrune)
				? TEXT("   <-- kept under 1%; anchors are on fragments, not the surface") : TEXT(""));
	}

	Out += FString::Printf(TEXT("  recast stages\n"));
	Out += FString::Printf(TEXT("    walkable tris   : %d%s\n"), WalkableTrianglesMarked, Flag(WalkableTrianglesMarked));
	Out += FString::Printf(TEXT("    hf spans        : %d%s\n"), HeightfieldSpanCount,   Flag(HeightfieldSpanCount));
	Out += FString::Printf(TEXT("    compact spans   : %d%s\n"), CompactSpanCount,       Flag(CompactSpanCount));
	Out += FString::Printf(TEXT("    regions         : %d%s\n"), RegionCount,            Flag(RegionCount));
	Out += FString::Printf(TEXT("    contours        : %d%s\n"), ContourCount,           Flag(ContourCount));
	Out += FString::Printf(TEXT("    poly mesh       : %d polys, %d verts%s\n"),
		PolyMeshPolyCount, PolyMeshVertCount, Flag(PolyMeshPolyCount));
	Out += FString::Printf(TEXT("    detail mesh     : %d tris\n"), DetailMeshTriCount);

	Out += FString::Printf(TEXT("  detour            : status 0x%08x, %d bytes, %d/%d polys pathable%s\n"),
		DetourStatus, NavMeshDataBytes, WalkablePolyCount, PolyMeshPolyCount,
		// The specific catastrophe worth naming inline: a navmesh that builds, loads and renders, and
		// then finds no paths at all because every polygon fails dtQueryFilter's flag test.
		(PolyMeshPolyCount > 0 && WalkablePolyCount == 0)
			? TEXT("   <-- NO poly carries a filter flag; findPath can never succeed") : TEXT(""));

	Out += FString::Printf(TEXT("  timings (s)       : gather %.4f  rasterize %.4f  region %.4f  poly %.4f  detour %.4f  query %.4f  TOTAL %.4f\n"),
		GatherSeconds, RasterizeSeconds, RegionSeconds, PolyMeshSeconds, DetourSeconds, QuerySeconds,
		TotalSeconds());

	// ADR 30 D4, lead-ratified 2026-08-21: gaps are always enumerated. A solve over a box containing
	// geometry we could not gather is SolvedWithGaps, never a clean success.
	if (HasGaps())
	{
		Out += FString::Printf(TEXT("  GAPS (%d) — geometry inside the box that could not be gathered:\n"),
			Gaps.Num());

		for (const FTheatreNavGatherGap& Gap : Gaps)
		{
			// The culled count is printed only where it is meaningful. On an AllTrianglesCulled row it
			// is the whole explanation — "this component is outside your box, by this much" — and on a
			// CollisionDataUnreadable row a non-zero value says the asset is genuinely bad AND partly
			// out of frame, which are two separate things to act on. A zero is suppressed rather than
			// printed: "(0 tris culled)" reads as a measurement when it is an absence.
			const FString Culled = Gap.TrianglesCulled > 0
				? FString::Printf(TEXT("  (%d tris culled)"), Gap.TrianglesCulled)
				: FString();

			Out += FString::Printf(TEXT("    %-28s  extent %8.1f cm  %s%s\n"),
				LexToString(Gap.Reason),
				Gap.WorldBoundsExtentCm.GetMax(),
				Gap.PrimPath.IsEmpty() ? *Gap.ComponentName.ToString() : *Gap.PrimPath,
				*Culled);
		}

		if (Status == ETheatreNavSolveStatus::Solved)
		{
			Out += TEXT("    INVARIANT VIOLATION: gaps present but status is Solved, not SolvedWithGaps.\n");
		}
	}

	return Out;
}
