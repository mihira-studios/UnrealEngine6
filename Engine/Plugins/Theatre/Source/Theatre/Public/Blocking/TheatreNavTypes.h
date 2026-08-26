// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"

/**
 *  POD types crossing the gather -> build -> query boundary.
 *
 *  Zero Recast/Detour includes, zero UObject types, zero UWorld/AActor. That is what lets the Recast
 *  stage be unit-tested with no editor world and moved off the game thread later without touching this contract.
 *
 *  Global scope, not namespaced, and using ADR 33's names verbatim — see the note at the bottom.  
 */

/** Terminal state of a solve. */
enum class ETheatreNavSolveStatus : uint8
{
	NotRun,
	Solved,
	// A route was found, but the box contained geo that couldn't be gathered.
	// Never report as a clean success.
	SolvedWithGaps,
	Failed
};

/** Why a solve failed. Populated iff Status == Failed. */
enum class ETheatreNavFailureReason : uint8
{
	None,
	/** Endpoints further apart than v_max * duration allows. fail fast, never grow the
	 *  box. This is the feasibility gate, not an error. */
	OverMaxDistance,
	/** agent params absent or non-positive. Never substitute literals. */
	InvalidAgentParams,
	/** XY_MARGIN <= agentRadius + 2*cs, so the box would erode to nothing and report a false "unreachable". */
	BoxMarginTooSmall,
	/** rcCalcGridSize returned an extent inconsistent with the derived box. This
	 *  means the box derivation is wrong, not that the scene is large. */
	GridSizeUnexpected,
	/** A Recast stage returned false or produced a zero count. Stage named in Message. */
	RecastStageFailed,
	/** dtCreateNavMeshData returned false. Hard error, never a warning. */
	DetourCreateFailed,
	StartOffNavMesh,
	GoalOffNavMesh,
	NoRouteFound
};

/** Why one component contributed no geometry. Every value here is REPORTED, never silent (ADR 30 D4). */
enum class ETheatreNavGatherSkipReason : uint8
{
	None,
	/** No tri mesh and no AggGeom primitives. Small ones get boxed; large ones are skipped and
	 *  reported so the asset gets fixed. ADR 30 D4. */
	NoCollisionData,
	/** Uncollided but within OBB_FALLBACK_MAX_EXTENT, so its oriented bounds were rasterised as 12
	 *  triangles. Contributed geometry, but conservative — still a reported gap. */
	BoxedAsConservativeObstacle,
	/** Uncollided and too large to box. Boxing a cliff would cover the walkable valley floor and make
	 *  everything unreachable; over-blocking at that scale is worse than under-blocking. ADR 30 D4. */
	TooLargeToBox,
	/** GetGeneratedComponent returned nothing for the prim path. */
	ComponentUnresolved,
	/** Tri mesh data claimed to exist but came back empty or malformed. Means the ASSET is wrong.
	 *  Never used for "the component was outside the box" — see AllTrianglesCulled, which is the
	 *  case this reason used to swallow. */
	CollisionDataUnreadable,
	/** Collision data read fine; every triangle fell outside the clip box, so the component
	 *  contributed nothing.
	 *
	 *  This is NOT an asset defect and must never be reported as one. Before this reason existed the
	 *  case was labelled CollisionDataUnreadable, which sent a reader to re-cook collision on a
	 *  perfectly good mesh: /world/sq01/env/cliff1/tergnd gathered cleanly from one probe box and was
	 *  reported "unreadable" from another, on the same asset in the same session (2026-08-26).
	 *  Collision data is a property of the mesh, not of where the box is pointed. */
	AllTrianglesCulled,
	/** Component bounds have effectively zero extent, so there is nothing to box.
	 *
	 *  Caught explicitly because a zero-extent box trivially satisfies ObbFallbackMaxExtentCm and
	 *  would otherwise emit 12 zero-area triangles AND increment ComponentsGathered — coverage the
	 *  report claims and Recast silently discards. Observed on /world/sq01/fol/gclmpe1 and gclmpd1. */
	DegenerateBounds
};

const TCHAR* LexToString(ETheatreNavSolveStatus InStatus);
const TCHAR* LexToString(ETheatreNavFailureReason InReason);
const TCHAR* LexToString(ETheatreNavGatherSkipReason InReason);

/**
 * Agent dimensions driving the Recast build.
 */
struct FTheatreNavAgentParams
{
	// deleting the default constructor; makes "FORGOT TO SET THIS" a compile error.
	FTheatreNavAgentParams() = delete;
	
	FTheatreNavAgentParams(
		double InRadiusCm,
		double InHeightCm,
		double InMaxClimbCm,
		double InMaxSlopeDegrees,
		bool bInMeasured)
			: RadiusCm(InRadiusCm),
			  HeightCm(InHeightCm),
			  MaxClimbCm(InMaxClimbCm),
			  MaxSlopeDegrees(InMaxSlopeDegrees),
			  bMeasured(bInMeasured)
	{}
	
	/** World Unit Cm, not voxels. */
	double RadiusCm;
	double HeightCm;
	double MaxClimbCm;
	
	/** Degrees. Feeds rcConfig::walkableSlopeAngle */
	double MaxSlopeDegrees;
	
	/** False means these came from a configured fallback, rather than the measurement of an actual proxy */
	bool bMeasured;
	
	/** True iff every dimension is finite and usable. */
	bool IsValid() const
	{
		return FMath::IsFinite(RadiusCm) && RadiusCm > 0.0f
			&& FMath::IsFinite(HeightCm) && HeightCm > 0.0f
			&& FMath::IsFinite(MaxClimbCm) && MaxClimbCm >= 0.0f
			&& FMath::IsFinite(MaxSlopeDegrees) && MaxSlopeDegrees >= 0.0f && MaxSlopeDegrees < 90.f;
	}
	
	/** Human-readable reason IsValid() failed, for FTheatreBakeReport::Message. Empty when valid. */
	FString DescribeInvalid() const;
};

/** Which component contributed which slice of a tri soup. Provenance for the bake report and for
 *  attributing a bad triangle back to a prim in the OBJ dump. */
struct FTheatreNavSourceSpan
{
	/** USD prim path the component was resolved from. The identity a human can act on. */
	FString PrimPath;

	FName ComponentName;

	/** Index into FTheatreNavTriSoup::Indices, and a count — both in indices, not triangles. */
	int32 FirstIndex = 0;
	int32 IndexCount = 0;

	/** True if this component needed the gather-time winding flip (mirrored transform XOR
	 *  bFlipNormals). Recorded because a scene where this is unexpectedly true for everything, or
	 *  nothing, is the signature of T3 having been got wrong. */
	bool bGatherTimeWindingFlipped = false;

	/** Raw `theatre:navArea` value authored on the prim, or empty when absent (ADR 33 A1 D10).
	 *
	 *  Carried on the span rather than re-read downstream because the Recast stage has no USD access at
	 *  all — ADR 30 D2 keeps pxr out of it — so the gather is the only place this can be obtained.
	 *  Stored RAW, not pre-parsed, so a malformed value survives to the point where it can be reported
	 *  against a named prim instead of being silently normalised away here. */
	FString NavAreaOverride;

	/** Set when geometry was approximated rather than read exactly. */
	ETheatreNavGatherSkipReason Approximation = ETheatreNavGatherSkipReason::None;
};

/** A component inside the box that contributed nothing. Always reported, never silent. */
struct FTheatreNavGatherGap
{
	FString PrimPath;
	FName ComponentName;
	ETheatreNavGatherSkipReason Reason = ETheatreNavGatherSkipReason::None;

	/** World-space extent, so a human can tell a missing doorknob from a missing cliff. */
	FVector WorldBoundsExtentCm = FVector::ZeroVector;

	/** Triangles this component lost to the clip box. Meaningful only for the trimesh paths; 0
	 *  elsewhere. Carried per-gap rather than only in the report total because the total cannot say
	 *  WHICH component vanished, and that is the question a gap row exists to answer. */
	int32 TrianglesCulled = 0;
};

/**
 *  Gathered collision geometry: UE WORLD SPACE, UE WINDING.
 *
 *  The space and winding are a hard part of the contract, not an implementation detail. The gather stage 
 *  resolves flip sources 2 and 3 — mirrored component transforms and per-mesh bFlipNormals — so
 *  this struct is a valid UE-space mesh that can be dumped to OBJ and
 *  opened in Maya beside the exported scene. The Unreal->Recast basis flip (source 1) is applied
 *  once, uniformly, inside the build TU. Do not pre-apply it here.
 *
 *  Verts is TArray<FVector> (double under LWC) rather than a flat double array. Converting to the
 *  flat rcReal buffer allocates anyway because the swizzle changes every value, so there is no copy
 *  to save — only readability to lose.
 */
struct FTheatreNavTriSoup
{
	/** UE world space, cm. Transform local -> world in double and widen; never narrow a world
	 *  position to float. FTriMeshCollisionData::Vertices is FVector3f mesh-local, and bb3 sets are
	 *  4km x 6km — exactly where float32 world coordinates start losing centimetres. ADR 33 T6. */
	TArray<FVector> Verts;

	/** 3 per triangle, UE winding. */
	TArray<int32> Indices;

	TArray<FTheatreNavSourceSpan> Sources;

	/** Accumulated during gather. NOT contained by the requested box, and must never be asserted to
	 *  be — the clip test is a conservative triangle-AABB test, so a triangle whose AABB clips the
	 *  box is kept WHOLE, vertices and all. One coarse terrain triangle spanning the set drags its
	 *  far vertices thousands of cm outside. Measured 2026-08-26: soup area 5.1x the box area, from
	 *  ordinary geometry with nothing wrong with it.
	 *
	 *  Consequence for the Recast stage: size the heightfield from the REQUESTED BOX, never from
	 *  this. At cs=10cm that 5.1x is ~8x the cells for no added coverage, and the factor is unbounded
	 *  — it scales with how coarse the source triangles are. This field is a diagnostic, not an
	 *  extent. */
	FBox WorldBounds = FBox(ForceInit);

	int32 NumTriangles() const { return Indices.Num() / 3; }
	bool IsEmpty() const { return Indices.Num() < 3 || Verts.Num() < 3; }

	void Reset()
	{
		Verts.Reset();
		Indices.Reset();
		Sources.Reset();
		WorldBounds = FBox(ForceInit);
	}
};

/**
 *  Per-stage diagnostics for one solve.
 *  
 *  A zero at any stage is a hard error naming the stage, never a warning.
 */
struct FTheatreBakeReport
{
      ETheatreNavSolveStatus Status = ETheatreNavSolveStatus::NotRun;
      ETheatreNavFailureReason FailureReason = ETheatreNavFailureReason::None;

      /** Names the failing stage or the offending value. Must be non-empty when Status == Failed —
       *  the no-silent-failure invariant from brief 21's acceptance criteria (as amended by A6). */
      FString Message;

      // --- Agent parameters actually used. Denormalised rather than holding an FTheatreNavAgentParams
      //     because that type has no default constructor by design (ADR 33 D3).
      double AgentRadiusCm = 0.0;
      double AgentHeightCm = 0.0;
      double AgentMaxClimbCm = 0.0;
      double AgentMaxSlopeDegrees = 0.0;
      bool bParamsMeasured = false;

      // --- Box derivation
      FBox RequestedBoxUE = FBox(ForceInit);
      double CellSizeCm = 0.0;
      double CellHeightCm = 0.0;
      int32 GridWidth = 0;
      int32 GridHeight = 0;

      // --- Gather
      int32 ComponentsConsidered = 0;
      int32 ComponentsGathered = 0;
      int32 ComponentsWindingFlipped = 0;
      int32 TrianglesGathered = 0;
      int32 VerticesGathered = 0;

      /** Triangles rejected by the clip-box test during gather. Reported because the pair
       *  (gathered, culled) is diagnostic in a way neither number is alone: gathered=0 with
       *  culled=0 means nothing was found, while gathered=0 with culled=10,000,000 means the box is
       *  in the wrong place. A bare zero cannot distinguish those. */
      int32 TrianglesCulled = 0;

      // --- Nav area policy (ADR 33 A1 D10). Counted per TRIANGLE, before slope is applied.
      int32 WalkableCandidateTriangles = 0;
      int32 BlockingTriangles = 0;

      /** Triangles whose component resolved no prim category. Under D10 these are BLOCKING, so a
       *  non-zero value here is the first thing to check when a navmesh comes back empty — an
       *  unattributed landscape becomes an obstacle and takes the whole floor with it. */
      int32 UnattributedTriangles = 0;

      /** Walkable spans dropped by the coincident-surface merge (ADR 33 A1 D11).
       *
       *  Mandatory diagnostic, on the same reasoning as TrianglesCulled: zero confirms the set really
       *  was single-valued as the zero-down-face evidence predicts, and a large count means either a
       *  set that violates that or — under D10, with prp/ walkable — a TALL PROP EATING THE GROUND
       *  beneath it, which is D11's specific failure mode caught rather than shipped. */
      int32 WalkableSpansDiscardedByMerge = 0;

      /** Walkable spans pruned as unreachable from any mark (ADR 33 A2 B).
       *
       *  Read this WITH MarkAnchorsFound. A large prune with 2 anchors is the feature working: layers
       *  nobody asked for, removed. A large prune with 1 anchor means half the navmesh was kept for one
       *  mark and the other mark had nowhere to anchor, so the solve is about to report off-navmesh. A
       *  large prune with 0 anchors cannot happen -- with no anchors the pass leaves the field alone
       *  rather than deleting everything, so that the query stage reports the real cause. */
      int32 WalkableSpansPrunedByAnchor = 0;

      /** How many of the two marks found a span to anchor to. Anything below 2 means the solve cannot
       *  succeed, and knowing it HERE rather than at the query stage says whether the mark is off the
       *  surface or the surface is missing. */
      int32 MarkAnchorsFound = 0;

      /** Walkable spans the prune KEPT. The number that matters, and the one whose absence let a prune
       *  delete 475,774 of 475,902 spans and surface three stages later as "zero contours". Read as a
       *  fraction of kept+pruned: a small fraction means the anchors are on isolated fragments, not on
       *  the real surface. */
      int32 WalkableSpansKeptByAnchor = 0;

      /** Anchors whose own span was walkable when the mark was anchored and had been filtered away by
       *  the time the prune ran — i.e. a mark standing on ground occluded by the very object it was
       *  placed against. The specific diagnosis for a mark authored at a tree or a rock. */
      int32 MarkAnchorsOccluded = 0;

      /** True only when the mark-anchored pass actually ran. Needed because "0 anchors, 0 kept, 0
       *  pruned" is what a DISABLED pass looks like AND what a pass that found nothing looks like, and
       *  the report drew a "the solve CANNOT succeed" conclusion from the ambiguity on a run where the
       *  pass was simply switched off. Same class of mistake as the pre-gather refusal printing a wall
       *  of zero stages: a report must not invent findings for work that was never asked for. */
      bool bMarkAnchoredPruningRan = false;

      /** Non-empty => Status must be SolvedWithGaps, never Solved. Surfaces to the human
       *  through the same clarification_needed channel as a feasibility failure. */
      TArray<FTheatreNavGatherGap> Gaps;

      // --- Recast stages, in call order. Each is a stage that can silently produce nothing.
      int32 WalkableTrianglesMarked = 0;   // after rcMarkWalkableTriangles      (Recast.h:980)
      int32 HeightfieldSpanCount = 0;      // rcGetHeightFieldSpanCount          (Recast.h:1170)
      int32 CompactSpanCount = 0;          // after rcBuildCompactHeightfield    (Recast.h:1187)
      int32 RegionCount = 0;               // after rcBuildRegions               (Recast.h:1327)
      int32 ContourCount = 0;              // after rcBuildContours              (Recast.h:1466)
      int32 PolyMeshPolyCount = 0;         // after rcBuildPolyMesh              (Recast.h:1489)
      int32 PolyMeshVertCount = 0;
      int32 DetailMeshTriCount = 0;        // after rcBuildPolyMeshDetail        (Recast.h:1510)

      /** Polygons carrying a non-zero dtQueryFilter flag, i.e. the ones pathfinding can actually see.
       *
       *  Reported separately from PolyMeshPolyCount because the two diverging is the signature of the
       *  flag-assignment bug that produces a healthy-looking navmesh which finds no paths:
       *  rcBuildPolyMesh leaves rcPolyMesh::flags zeroed and 0 fails every default filter. Equal counts
       *  are the normal case in v1, where the only areas are walkable and null. */
      int32 WalkablePolyCount = 0;

      /** Raw dtStatus from dtCreateNavMeshData. uint32 rather than dtStatus so this header needs no
       *  Detour include — dtStatus is an unsigned int typedef in Detour/DetourStatus.h. */
      uint32 DetourStatus = 0;
      int32 NavMeshDataBytes = 0;

      // --- Timings, seconds. Which stage dominates decides whether deferred triangle-soup
      //     cache or async split ever gets built. Guessing that is how the old design got here.
      double GatherSeconds = 0.0;
      double RasterizeSeconds = 0.0;
      double RegionSeconds = 0.0;
      double PolyMeshSeconds = 0.0;
      double DetourSeconds = 0.0;
      double QuerySeconds = 0.0;

      double TotalSeconds() const
      {
              return GatherSeconds + RasterizeSeconds + RegionSeconds
                      + PolyMeshSeconds + DetourSeconds + QuerySeconds;
      }

      bool HasGaps() const { return Gaps.Num() > 0; }

      /** Multi-line, human-readable. Goes to UE_LOG on every solve and into the clarification text. */
      FString ToDetailedString() const;
};