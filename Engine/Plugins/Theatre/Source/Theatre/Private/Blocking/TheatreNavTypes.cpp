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

	Out += FString::Printf(TEXT("  recast stages\n"));
	Out += FString::Printf(TEXT("    walkable tris   : %d%s\n"), WalkableTrianglesMarked, Flag(WalkableTrianglesMarked));
	Out += FString::Printf(TEXT("    hf spans        : %d%s\n"), HeightfieldSpanCount,   Flag(HeightfieldSpanCount));
	Out += FString::Printf(TEXT("    compact spans   : %d%s\n"), CompactSpanCount,       Flag(CompactSpanCount));
	Out += FString::Printf(TEXT("    regions         : %d%s\n"), RegionCount,            Flag(RegionCount));
	Out += FString::Printf(TEXT("    contours        : %d%s\n"), ContourCount,           Flag(ContourCount));
	Out += FString::Printf(TEXT("    poly mesh       : %d polys, %d verts%s\n"),
		PolyMeshPolyCount, PolyMeshVertCount, Flag(PolyMeshPolyCount));
	Out += FString::Printf(TEXT("    detail mesh     : %d tris\n"), DetailMeshTriCount);

	Out += FString::Printf(TEXT("  detour            : status 0x%08x, %d bytes\n"),
		DetourStatus, NavMeshDataBytes);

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
			Out += FString::Printf(TEXT("    %-28s  extent %8.1f cm  %s\n"),
				LexToString(Gap.Reason),
				Gap.WorldBoundsExtentCm.GetMax(),
				Gap.PrimPath.IsEmpty() ? *Gap.ComponentName.ToString() : *Gap.PrimPath);
		}

		if (Status == ETheatreNavSolveStatus::Solved)
		{
			Out += TEXT("    INVARIANT VIOLATION: gaps present but status is Solved, not SolvedWithGaps.\n");
		}
	}

	return Out;
}
