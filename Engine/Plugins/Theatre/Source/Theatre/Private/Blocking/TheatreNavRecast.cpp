// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavRecast.h"

#include "Blocking/TheatreNavAreas.h"
#include "Blocking/TheatreNavCoords.h"
#include "Blocking/TheatreNavSpanMerge.h"

#include "Algo/Reverse.h"
#include "Misc/ScopeExit.h"

#include "Recast/Recast.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavRecast, Log, All);

// The two IDs are mirrored in TheatreNavAreas.h so that header (and its tests) compile against Core
// alone. This is the one translation unit that sees both, so it is the only place the mirror can be
// checked. If Recast ever renumbers, this fails at compile time rather than producing a navmesh where
// every triangle is silently non-walkable.
static_assert(TheatreNavAreas::WalkableAreaId == RC_WALKABLE_AREA,
	"TheatreNavAreas::WalkableAreaId has drifted from RC_WALKABLE_AREA.");
static_assert(TheatreNavAreas::NullAreaId == RC_NULL_AREA,
	"TheatreNavAreas::NullAreaId has drifted from RC_NULL_AREA.");

namespace TheatreNavRecast
{
	namespace Private
	{
		/**
		 *  Routes Recast's own log into UE_LOG and keeps the last error for the report.
		 *
		 *  Not optional polish. Every Recast stage returns a bare bool; when one fails, its message is
		 *  the ONLY explanation of why, and ADR 33 D7 requires a failure to name its cause. Without
		 *  this, a failed build reports "rcBuildRegions returned false" and nothing else.
		 */
		class FTheatreRecastContext final : public rcContext
		{
		public:
			FTheatreRecastContext() : rcContext(/*state=*/true) {}

			/** Last RC_LOG_ERROR seen, for FTheatreBakeReport::Message. */
			FString LastError;

		protected:
			virtual void doLog(const rcLogCategory InCategory, const char* InMsg, const int InLen) override
			{
				if (!InMsg || InLen <= 0)
				{
					return;
				}

				// Recast hands back a non-terminated buffer plus a length; constructing from the
				// pointer alone would read past the end.
				const FString Message = FString(InLen, ANSI_TO_TCHAR(InMsg));

				switch (InCategory)
				{
				case RC_LOG_ERROR:
					LastError = Message;
					UE_LOG(LogTheatreNavRecast, Error, TEXT("recast: %s"), *Message);
					break;
				case RC_LOG_WARNING:
					UE_LOG(LogTheatreNavRecast, Warning, TEXT("recast: %s"), *Message);
					break;
				default:
					UE_LOG(LogTheatreNavRecast, Verbose, TEXT("recast: %s"), *Message);
					break;
				}
			}
		};

		/** Vertical cm -> cells, rounded UP. Rounding down would quietly make a tolerance smaller than
		 *  asked for, which reads as "the merge did not work" rather than "the cell height is coarse". */
		static int32 VerticalCmToCells(double InCm, double InCellHeightCm)
		{
			checkf(InCellHeightCm > 0.0, TEXT("VerticalCmToCells: cell height must be positive."));
			return FMath::Max(0, FMath::CeilToInt(InCm / InCellHeightCm));
		}

		/** Fails the report with a named stage, always carrying a reason. */
		static bool FailStage(
			FTheatreBakeReport& OutReport,
			ETheatreNavFailureReason InReason,
			const FString& InStage,
			const FString& InRecastError)
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = InReason;
			OutReport.Message = InRecastError.IsEmpty()
				? FString::Printf(TEXT("Recast stage '%s' failed or produced zero, and Recast logged no reason."), *InStage)
				: FString::Printf(TEXT("Recast stage '%s' failed: %s"), *InStage, *InRecastError);
			return false;
		}

		/**
		 *  D10 applied to the whole soup: one area ID per triangle, from the owning span's prim path.
		 *
		 *  Replaces rcMarkWalkableTriangles, which decides on SLOPE ALONE. Slope alone put 223
		 *  triangles of tree canopy into the walkable set on a real probe (ADR 33 A1 E1) — navmesh
		 *  floor in the branches. Slope still applies afterwards via rcClearUnwalkableTriangles, so a
		 *  vertical env wall is still not floor; category decides ELIGIBILITY, slope decides the rest.
		 *
		 *  theatre:navArea is not read yet — nothing queries the attribute — so the override is passed
		 *  empty and every prim takes its category default. That is a known gap, not an oversight: the
		 *  USD read is a separate piece, and wiring the resolution path now means it is the only thing
		 *  left to add.
		 */
		static void AssignTriangleAreas(
			const FTheatreNavTriSoup& InSoup,
			TArray<unsigned char>& OutAreas,
			int32& OutWalkableCandidateTris,
			int32& OutBlockingTris,
			int32& OutUnattributedTris)
		{
			const int32 TriangleCount = InSoup.NumTriangles();

			// RC_NULL_AREA is the safe default for any triangle no span claims: it blocks rather than
			// becoming floor, so an indexing mistake here fails visibly as missing navmesh instead of
			// inventing walkable surface out of unowned geometry.
			OutAreas.Init(RC_NULL_AREA, TriangleCount);

			OutWalkableCandidateTris = 0;
			OutBlockingTris = 0;
			OutUnattributedTris = 0;

			for (const FTheatreNavSourceSpan& Span : InSoup.Sources)
			{
				ETheatreNavCategory Category = ETheatreNavCategory::Unknown;
				ETheatreNavAreaOverride Override = ETheatreNavAreaOverride::Absent;

				const uint8 AreaId = TheatreNavAreas::ResolveAreaId(
					Span.PrimPath, /*InOverrideValue=*/FString(), Category, Override);

				if (Override == ETheatreNavAreaOverride::Malformed)
				{
					// Required by TheatreNavAreas: a malformed value falls back to the category default
					// but must never be silent, or the strict parse achieves nothing.
					UE_LOG(LogTheatreNavRecast, Warning,
						TEXT("%s authors an unparseable %s; using the %s category default."),
						*Span.PrimPath, TheatreNavAreas::NavAreaAttributeName,
						TheatreNavAreas::LexToString(Category));
				}

				if (Category == ETheatreNavCategory::Unknown)
				{
					// Reported because Unknown is NOT walkable, and an unattributed landscape would
					// therefore come back as an empty navmesh. The count is what points a human at the
					// cause instead of at Recast.
					UE_LOG(LogTheatreNavRecast, Warning,
						TEXT("Component %s resolved no prim category; treated as blocking. %d triangles."),
						*Span.ComponentName.ToString(), Span.IndexCount / 3);
				}

				// FirstIndex/IndexCount are in INDICES, not triangles — the struct says so and getting
				// it wrong scales every span's range by three, which lands inside the array for small
				// soups and produces a plausible, wrong area assignment.
				const int32 FirstTri = Span.FirstIndex / 3;
				const int32 TriCount = Span.IndexCount / 3;

				for (int32 Offset = 0; Offset < TriCount; ++Offset)
				{
					const int32 TriIndex = FirstTri + Offset;
					if (!OutAreas.IsValidIndex(TriIndex))
					{
						continue;
					}
					OutAreas[TriIndex] = AreaId;
				}

				if (Category == ETheatreNavCategory::Unknown)
				{
					OutUnattributedTris += TriCount;
				}

				if (AreaId == RC_WALKABLE_AREA)
				{
					OutWalkableCandidateTris += TriCount;
				}
				else
				{
					OutBlockingTris += TriCount;
				}
			}
		}

		/**
		 *  D11 applied to the heightfield.
		 *
		 *  Runs BEFORE rcFilterLedgeSpans, and that ordering is the whole point. The gaps this exists
		 *  to remove ARE ledge marks: where two intersecting env surfaces diverge, the lower one
		 *  becomes a ledge and its walkable flag is cleared, leaving a hole. Merging first deletes the
		 *  redundant lower surface, so there is no drop for the ledge filter to find. Merging after
		 *  would arrive to find the holes already punched.
		 *
		 *  Discards by clearing the area to RC_NULL_AREA rather than unlinking the span. The span still
		 *  occludes — which is correct, it is still solid geometry — it just stops being floor. This
		 *  also keeps the pass non-destructive to Recast's span pool.
		 */
		static int32 MergeCoincidentSurfaces(
			rcHeightfield& InOutHeightfield,
			int32 InFuseToleranceCells)
		{
			int32 TotalDiscarded = 0;

			TArray<FTheatreNavSpanRange> ColumnTopDown;
			TArray<rcSpan*> ColumnSpans;
			TArray<int32> Discards;

			const int32 ColumnCount = InOutHeightfield.width * InOutHeightfield.height;

			for (int32 ColumnIndex = 0; ColumnIndex < ColumnCount; ++ColumnIndex)
			{
				ColumnTopDown.Reset();
				ColumnSpans.Reset();

				// Recast stores columns BOTTOM-UP. SelectDiscards asserts top-down input rather than
				// sorting, so the reversal happens here, deliberately and visibly.
				for (rcSpan* Span = InOutHeightfield.spans[ColumnIndex]; Span; Span = Span->next)
				{
					ColumnSpans.Add(Span);
				}
				if (ColumnSpans.Num() < 2)
				{
					continue;
				}

				Algo::Reverse(ColumnSpans);

				ColumnTopDown.Reserve(ColumnSpans.Num());
				for (const rcSpan* Span : ColumnSpans)
				{
					// Nested under `data` — UE's rcSpan, not upstream's.
					FTheatreNavSpanRange Range;
					Range.MinCell = Span->data.smin;
					Range.MaxCell = Span->data.smax;
					Range.AreaId = static_cast<uint8>(Span->data.area);
					ColumnTopDown.Add(Range);
				}

				TheatreNavSpanMerge::SelectDiscards(
					ColumnTopDown, InFuseToleranceCells, RC_NULL_AREA, Discards);

				for (const int32 DiscardIndex : Discards)
				{
					ColumnSpans[DiscardIndex]->data.area = RC_NULL_AREA;
				}
				TotalDiscarded += Discards.Num();
			}

			return TotalDiscarded;
		}
	}


	FRecastBuild::~FRecastBuild()
	{
		Reset();
	}

	FRecastBuild::FRecastBuild(FRecastBuild&& InOther) noexcept
		: PolyMesh(InOther.PolyMesh)
		, DetailMesh(InOther.DetailMesh)
	{
		InOther.PolyMesh = nullptr;
		InOther.DetailMesh = nullptr;
	}

	FRecastBuild& FRecastBuild::operator=(FRecastBuild&& InOther) noexcept
	{
		if (this != &InOther)
		{
			Reset();
			PolyMesh = InOther.PolyMesh;
			DetailMesh = InOther.DetailMesh;
			InOther.PolyMesh = nullptr;
			InOther.DetailMesh = nullptr;
		}
		return *this;
	}

	void FRecastBuild::Reset()
	{
		// Detail mesh first: it is derived from the poly mesh, mirroring the query-before-mesh order in
		// FTheatreNavMeshHandle.
		if (DetailMesh)
		{
			rcFreePolyMeshDetail(DetailMesh);
			DetailMesh = nullptr;
		}
		if (PolyMesh)
		{
			rcFreePolyMesh(PolyMesh);
			PolyMesh = nullptr;
		}
	}

	void FRecastBuild::AdoptMeshes(rcPolyMesh* InPolyMesh, rcPolyMeshDetail* InDetailMesh)
	{
		Reset();
		PolyMesh = InPolyMesh;
		DetailMesh = InDetailMesh;
	}


	bool BuildRecastNavData(
		const FTheatreNavTriSoup& InSoup,
		const FRecastBuildParams& InParams,
		FRecastBuild& OutBuild,
		FTheatreBakeReport& OutReport)
	{
		using namespace Private;

		const double StartSeconds = FPlatformTime::Seconds();
		OutBuild.Reset();

		if (!InParams.Agent.IsValid())
		{
			return FailStage(OutReport, ETheatreNavFailureReason::InvalidAgentParams,
				TEXT("params"), InParams.Agent.DescribeInvalid());
		}
		if (InSoup.IsEmpty())
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("input"), TEXT("the gathered soup is empty; nothing to rasterise."));
		}
		if (InParams.CellSizeCm <= 0.0 || InParams.CellHeightCm <= 0.0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::GridSizeUnexpected,
				TEXT("params"), FString::Printf(
					TEXT("cell size/height must be positive (cs %.3f, ch %.3f)."),
					InParams.CellSizeCm, InParams.CellHeightCm));
		}

		FTheatreRecastContext Ctx;

		// --- Box. From the REQUESTED box, never the soup's bounds. See FRecastBuildParams.
		const FBox RecastBox = TheatreNav::UnrealToRecastBox(InParams.RequestedBoxUE);

		rcReal BMin[3] = { RecastBox.Min.X, RecastBox.Min.Y, RecastBox.Min.Z };
		rcReal BMax[3] = { RecastBox.Max.X, RecastBox.Max.Y, RecastBox.Max.Z };

		const rcReal CellSize = InParams.CellSizeCm;
		const rcReal CellHeight = InParams.CellHeightCm;

		int32 GridWidth = 0;
		int32 GridHeight = 0;
		rcCalcGridSize(BMin, BMax, CellSize, &GridWidth, &GridHeight);

		OutReport.CellSizeCm = InParams.CellSizeCm;
		OutReport.CellHeightCm = InParams.CellHeightCm;
		OutReport.GridWidth = GridWidth;
		OutReport.GridHeight = GridHeight;

		if (GridWidth <= 0 || GridHeight <= 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::GridSizeUnexpected,
				TEXT("rcCalcGridSize"), FString::Printf(
					TEXT("grid is %dx%d for box %s — the box derivation is wrong, not the scene."),
					GridWidth, GridHeight, *InParams.RequestedBoxUE.ToString()));
		}

		// --- Vertices: UE cm/Z-up/left-handed -> Recast. Flat 3-double stride, which is what every
		//     Recast entry point consumes, and rcReal IS double here so no narrowing happens.
		TArray<rcReal> Verts;
		Verts.SetNumUninitialized(InSoup.Verts.Num() * 3);
		for (int32 VertIndex = 0; VertIndex < InSoup.Verts.Num(); ++VertIndex)
		{
			TheatreNav::UnrealToRecastFlat(InSoup.Verts[VertIndex], &Verts[VertIndex * 3]);
		}

		// --- Indices, with the BASIS winding flip applied here.
		//
		// T3 flip source 1 of 3, and the one the gather deliberately does NOT do: the OBJ dump header
		// says "UE winding (basis flip NOT applied)" because the soup is held in UE winding. The
		// UE->Recast basis has determinant -1, so every triangle reverses under conversion. Sources 2
		// and 3 (mirrored transform, bFlipNormals) were already resolved per-component at gather time.
		// Applying this twice, or not at all, inverts every normal and yields a navmesh on the
		// undersides of surfaces — which still generates polygons and still looks like it worked.
		TArray<int32> Indices = InSoup.Indices;
		for (int32 Base = 0; Base + 2 < Indices.Num(); Base += 3)
		{
			TheatreNav::FlipTriangleWinding(Indices[Base], Indices[Base + 1], Indices[Base + 2]);
		}

		// --- D10: areas per triangle, by category.
		TArray<unsigned char> Areas;
		int32 WalkableCandidateTris = 0;
		int32 BlockingTris = 0;
		int32 UnattributedTris = 0;
		AssignTriangleAreas(InSoup, Areas, WalkableCandidateTris, BlockingTris, UnattributedTris);

		// Into the REPORT, not just the log. A count that exists only in a log line is not a
		// diagnostic — ToDetailedString is what a human reads and what the clarification channel
		// carries, and it would otherwise print zeros for a build that worked.
		OutReport.WalkableCandidateTriangles = WalkableCandidateTris;
		OutReport.BlockingTriangles = BlockingTris;
		OutReport.UnattributedTriangles = UnattributedTris;

		UE_LOG(LogTheatreNavRecast, Log,
			TEXT("areas: %d walkable-candidate tris, %d blocking, %d unattributed (of %d)"),
			WalkableCandidateTris, BlockingTris, UnattributedTris, InSoup.NumTriangles());

		if (WalkableCandidateTris == 0)
		{
			// Distinct from an empty gather, and worth failing early on: under D10 this means the box
			// contains geometry but none of it is env/ or prp/, so no amount of Recast tuning will
			// produce a path. Reported as the category question it is.
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("area assignment"), FString::Printf(
					TEXT("no triangle is walkable-eligible under D10: %d blocking, %d unattributed. ")
					TEXT("The box contains geometry but none of it is env/ or prp/."),
					BlockingTris, UnattributedTris));
		}

		// --- Slope still applies, ON TOP of category. Category decides eligibility; this clears the
		//     ones too steep to stand on. rcClearUnwalkableTriangles only ever moves a triangle TO
		//     RC_NULL_AREA, so it cannot resurrect a category-blocked one.
		rcClearUnwalkableTriangles(
			&Ctx, InParams.Agent.MaxSlopeDegrees,
			Verts.GetData(), InSoup.Verts.Num(),
			Indices.GetData(), InSoup.NumTriangles(),
			Areas.GetData());

		int32 WalkableAfterSlope = 0;
		for (const unsigned char Area : Areas)
		{
			WalkableAfterSlope += (Area == RC_WALKABLE_AREA) ? 1 : 0;
		}
		OutReport.WalkableTrianglesMarked = WalkableAfterSlope;

		if (WalkableAfterSlope == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcClearUnwalkableTriangles"), FString::Printf(
					TEXT("%d category-eligible triangles were all steeper than %.1f degrees."),
					WalkableCandidateTris, InParams.Agent.MaxSlopeDegrees));
		}

		// --- Heightfield.
		rcHeightfield* Heightfield = rcAllocHeightfield();
		if (!Heightfield)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocHeightfield"), Ctx.LastError);
		}

		// Freed on every exit path below. A ScopeExit rather than a bare call at the end because there
		// are nine early returns after this point and the compact heightfield has the same problem.
		ON_SCOPE_EXIT{ rcFreeHeightField(Heightfield); };

		if (!rcCreateHeightfield(&Ctx, *Heightfield, GridWidth, GridHeight, BMin, BMax, CellSize, CellHeight))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcCreateHeightfield"), Ctx.LastError);
		}

		const int32 WalkableClimbCells = VerticalCmToCells(InParams.Agent.MaxClimbCm, InParams.CellHeightCm);
		const int32 WalkableHeightCells = VerticalCmToCells(InParams.Agent.HeightCm, InParams.CellHeightCm);
		const int32 WalkableRadiusCells = FMath::CeilToInt(InParams.Agent.RadiusCm / InParams.CellSizeCm);

		// flagMergeThr is walkableClimb here only because that is Recast's own convention for
		// rasterisation; D11's surface fusion is a SEPARATE tolerance applied below, deliberately not
		// folded into this argument.
		rcRasterizeTriangles(
			&Ctx, Verts.GetData(), InSoup.Verts.Num(),
			Indices.GetData(), Areas.GetData(), InSoup.NumTriangles(),
			*Heightfield, WalkableClimbCells);

		OutReport.HeightfieldSpanCount = rcGetHeightFieldSpanCount(&Ctx, *Heightfield);
		if (OutReport.HeightfieldSpanCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcRasterizeTriangles"), FString::Printf(
					TEXT("%d triangles rasterised to zero spans. Geometry is outside the heightfield ")
					TEXT("bounds, which means the UE->Recast box conversion is wrong, not the scene."),
					InSoup.NumTriangles()));
		}

		// --- Filters, in the order the outcome depends on.
		rcFilterLowHangingWalkableObstacles(&Ctx, WalkableClimbCells, *Heightfield);

		// D11 BEFORE the ledge filter. See MergeCoincidentSurfaces: the seams are ledge marks, so the
		// redundant surface has to be gone before the ledge filter looks for a drop.
		if (InParams.bCoincidentSurfaceMerge)
		{
			const double FuseToleranceCm = InParams.GetEffectiveFuseToleranceCm();
			const int32 FuseToleranceCells = VerticalCmToCells(FuseToleranceCm, InParams.CellHeightCm);

			OutReport.WalkableSpansDiscardedByMerge =
				MergeCoincidentSurfaces(*Heightfield, FuseToleranceCells);

			UE_LOG(LogTheatreNavRecast, Log,
				TEXT("coincident-surface merge: tolerance %.1fcm (%d cells), %d walkable spans discarded"),
				FuseToleranceCm, FuseToleranceCells, OutReport.WalkableSpansDiscardedByMerge);
		}

		// UE's rcFilterLedgeSpans is NOT the upstream 4-arg form — it takes three extra parameters
		// (Recast.h:1153). Upstream docs and RecastDemo will both mislead here.
		//
		// RC_SLOPE_FILTER_RECAST is the mode that filters on walkableClimb, i.e. stock Recast
		// behaviour. Chosen deliberately, not defaulted into: every piece of D11's reasoning is built
		// on the seams being walkableClimb-derived ledge marks, so switching to
		// RC_SLOPE_FILTER_USE_HEIGHT_FROM_WALKABLE_SLOPE would change what the merge is compensating
		// for. RC_SLOPE_FILTER_NONE would remove the holes outright but also remove genuine cliff-edge
		// protection, and the lead's requirement is explicitly that a real gap STAYS a hole.
		//
		// maxStepFromWalkableSlope is unused in RECAST mode but must still be a sane value rather than
		// garbage. Epic's own formula, RecastNavMeshGenerator.cpp:5261.
		const rcReal MaxStepFromWalkableSlope =
			CellSize * FMath::Tan(FMath::DegreesToRadians(InParams.Agent.MaxSlopeDegrees));

		rcFilterLedgeSpans(
			&Ctx, WalkableHeightCells, WalkableClimbCells,
			RC_SLOPE_FILTER_RECAST, MaxStepFromWalkableSlope, CellHeight,
			*Heightfield);

		rcFilterWalkableLowHeightSpans(&Ctx, WalkableHeightCells, *Heightfield);

		// Timings are split per stage, not lumped. FTheatreBakeReport says why: which stage dominates
		// decides whether a deferred soup cache or an async split ever gets built, and guessing that is
		// how the previous design ended up where it did. One total under "rasterize" would be a guess
		// wearing a measurement's clothes.
		const double RasterizeEndSeconds = FPlatformTime::Seconds();
		OutReport.RasterizeSeconds = RasterizeEndSeconds - StartSeconds;

		// --- Compact heightfield.
		rcCompactHeightfield* Compact = rcAllocCompactHeightfield();
		if (!Compact)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocCompactHeightfield"), Ctx.LastError);
		}
		ON_SCOPE_EXIT{ rcFreeCompactHeightfield(Compact); };

		if (!rcBuildCompactHeightfield(&Ctx, WalkableHeightCells, WalkableClimbCells, *Heightfield, *Compact))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildCompactHeightfield"), Ctx.LastError);
		}

		OutReport.CompactSpanCount = Compact->spanCount;
		if (OutReport.CompactSpanCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildCompactHeightfield"), FString::Printf(
					TEXT("%d heightfield spans compacted to zero — every walkable span was filtered ")
					TEXT("out. Agent height %.1fcm (%d cells) or climb %.1fcm (%d cells) may exceed ")
					TEXT("what this geometry offers."),
					OutReport.HeightfieldSpanCount,
					InParams.Agent.HeightCm, WalkableHeightCells,
					InParams.Agent.MaxClimbCm, WalkableClimbCells));
		}

		if (WalkableRadiusCells > 0 && !rcErodeWalkableArea(&Ctx, WalkableRadiusCells, *Compact))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcErodeWalkableArea"), Ctx.LastError);
		}

		// MONOTONE, not watershed — and NOT a quality preference. Watershed is unreachable.
		//
		// UE's Recast DECLARES rcBuildRegions with `const int borderSize` (Recast.h:1328) but DEFINES
		// it with `const rcBorderSize borderSize` (RecastRegion.cpp:1472). Epic changed all three
		// region functions' definitions to the struct and updated only Monotone's and Chunky's
		// declarations. A call written against the header therefore compiles and then fails to link
		// against a symbol that was never emitted — and passing rcBorderSize instead does not compile,
		// because the header says int. There is no way to reach watershed through the public header.
		// Verified in this checkout; do not "fix" this back.
		//
		// The distance field is consequently NOT built: it exists to feed watershed, and monotone has
		// no use for it. Reinstate it only alongside a working watershed call.
		//
		// borderSize is {0, 0} because ADR 33 D1 makes this one self-contained tile with no neighbours
		// to border against.
		//
		// What monotone costs is region SHAPE — longer, thinner regions than watershed, which can mean
		// more polygons and worse-shaped ones. rcBuildRegionsChunky is the middle ground if that shows
		// up. It is now measurable rather than arguable: the navmesh OBJ dump shows the actual
		// polygons, so judge it there instead of guessing here.
		const rcBorderSize RegionBorderSize{ /*low=*/0, /*high=*/0 };

		if (!rcBuildRegionsMonotone(&Ctx, *Compact, RegionBorderSize,
			InParams.MinRegionAreaCells, InParams.MergeRegionAreaCells))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildRegionsMonotone"), Ctx.LastError);
		}

		OutReport.RegionCount = Compact->maxRegions;
		if (OutReport.RegionCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildRegionsMonotone"), FString::Printf(
					TEXT("%d compact spans produced zero regions; minRegionArea %d cells may be ")
					TEXT("larger than any walkable patch in the box."),
					OutReport.CompactSpanCount, InParams.MinRegionAreaCells));
		}

		const double RegionEndSeconds = FPlatformTime::Seconds();
		OutReport.RegionSeconds = RegionEndSeconds - RasterizeEndSeconds;

		// --- Contours.
		rcContourSet* Contours = rcAllocContourSet();
		if (!Contours)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocContourSet"), Ctx.LastError);
		}
		ON_SCOPE_EXIT{ rcFreeContourSet(Contours); };

		if (!rcBuildContours(&Ctx, *Compact, InParams.MaxSimplificationError,
			InParams.MaxEdgeLenCells, *Contours))
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildContours"), Ctx.LastError);
		}

		OutReport.ContourCount = Contours->nconts;
		if (OutReport.ContourCount == 0)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildContours"), TEXT("regions produced zero contours."));
		}

		// --- Poly mesh. Owned by OutBuild from here on, so these two are NOT scope-freed.
		rcPolyMesh* PolyMesh = rcAllocPolyMesh();
		if (!PolyMesh)
		{
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocPolyMesh"), Ctx.LastError);
		}

		// DT_VERTS_PER_POLYGON is Detour's hard ceiling on nvp. Hard-coded 6 rather than including
		// DetourNavMesh.h purely for the constant; sub-step 4 asserts the match where it does include it.
		if (!rcBuildPolyMesh(&Ctx, *Contours, /*nvp=*/6, *PolyMesh))
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMesh"), Ctx.LastError);
		}

		OutReport.PolyMeshPolyCount = PolyMesh->npolys;
		OutReport.PolyMeshVertCount = PolyMesh->nverts;

		if (OutReport.PolyMeshPolyCount == 0)
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMesh"), FString::Printf(
					TEXT("%d contours produced zero polygons."), OutReport.ContourCount));
		}

		// ADR 33 D6 — the vertex budget is an assertion, not a ladder. dtCreateNavMeshData rejects a
		// tile at or above 65535 verts, and it does so by returning false with no explanation, which
		// would surface in sub-step 4 as an unattributable Detour failure. Caught here, where the
		// number and its cause are both in hand.
		constexpr int32 DetourVertexCeiling = 65535;
		if (OutReport.PolyMeshVertCount >= DetourVertexCeiling)
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMesh"), FString::Printf(
					TEXT("poly mesh has %d verts, at or over Detour's %d ceiling for one tile. ")
					TEXT("Shrink the box or coarsen cs (%.1fcm); do not raise this."),
					OutReport.PolyMeshVertCount, DetourVertexCeiling, InParams.CellSizeCm));
		}

		// --- Detail mesh.
		rcPolyMeshDetail* DetailMesh = rcAllocPolyMeshDetail();
		if (!DetailMesh)
		{
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcAllocPolyMeshDetail"), Ctx.LastError);
		}

		if (!rcBuildPolyMeshDetail(&Ctx, *PolyMesh, *Compact,
			InParams.DetailSampleDistCells * InParams.CellSizeCm,
			InParams.DetailSampleMaxErrorCells * InParams.CellHeightCm,
			*DetailMesh))
		{
			rcFreePolyMeshDetail(DetailMesh);
			rcFreePolyMesh(PolyMesh);
			return FailStage(OutReport, ETheatreNavFailureReason::RecastStageFailed,
				TEXT("rcBuildPolyMeshDetail"), Ctx.LastError);
		}

		OutReport.DetailMeshTriCount = DetailMesh->ntris;

		OutBuild.AdoptMeshes(PolyMesh, DetailMesh);

		OutReport.PolyMeshSeconds = FPlatformTime::Seconds() - RegionEndSeconds;

		// Never upgrade a status. The gather may already have set SolvedWithGaps, and a clean Recast
		// stage does not make missing geometry present (ADR 30 D4).
		if (OutReport.Status != ETheatreNavSolveStatus::SolvedWithGaps)
		{
			OutReport.Status = ETheatreNavSolveStatus::Solved;
		}

		return true;
	}


	bool ExtractDetailMeshUE(
		const FRecastBuild& InBuild,
		TArray<FVector>& OutVerts,
		TArray<int32>& OutIndices)
	{
		OutVerts.Reset();
		OutIndices.Reset();

		const rcPolyMeshDetail* Detail = InBuild.GetDetailMesh();
		if (!Detail || Detail->nverts <= 0 || Detail->ntris <= 0)
		{
			return false;
		}

		OutVerts.Reserve(Detail->nverts);
		for (int32 VertIndex = 0; VertIndex < Detail->nverts; ++VertIndex)
		{
			OutVerts.Add(TheatreNav::RecastFlatToUnreal(&Detail->verts[VertIndex * 3]));
		}

		OutIndices.Reserve(Detail->ntris * 3);

		// meshes is 4 uints per sub-mesh: [baseVert, vertCount, baseTri, triCount]. tris is 4 bytes per
		// triangle: [v0, v1, v2, edgeFlags], and those three indices are RELATIVE TO baseVert, not
		// absolute. Reading them as absolute indexes the wrong vertices while staying in bounds for
		// small meshes — a dump that looks like scrambled geometry rather than an error.
		for (int32 MeshIndex = 0; MeshIndex < Detail->nmeshes; ++MeshIndex)
		{
			const unsigned int BaseVert = Detail->meshes[MeshIndex * 4 + 0];
			const unsigned int BaseTri  = Detail->meshes[MeshIndex * 4 + 2];
			const unsigned int TriCount = Detail->meshes[MeshIndex * 4 + 3];

			for (unsigned int TriOffset = 0; TriOffset < TriCount; ++TriOffset)
			{
				const unsigned char* Tri = &Detail->tris[(BaseTri + TriOffset) * 4];

				int32 I0 = static_cast<int32>(BaseVert + Tri[0]);
				int32 I1 = static_cast<int32>(BaseVert + Tri[1]);
				int32 I2 = static_cast<int32>(BaseVert + Tri[2]);

				if (!OutVerts.IsValidIndex(I0) || !OutVerts.IsValidIndex(I1) || !OutVerts.IsValidIndex(I2))
				{
					continue;
				}

				// Recast -> UE is the same determinant -1 basis change as the inbound conversion, so
				// the winding reverses again. Flipped here so this dump and the soup dump are both in
				// UE winding and can be loaded into the same scene without one reading inside-out.
				TheatreNav::FlipTriangleWinding(I0, I1, I2);

				OutIndices.Add(I0);
				OutIndices.Add(I1);
				OutIndices.Add(I2);
			}
		}

		return OutIndices.Num() >= 3;
	}
}
