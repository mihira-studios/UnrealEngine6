// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavQuery.h"

#include "Blocking/TheatreNavCoords.h"
#include "Blocking/TheatreNavDetour.h"

#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Detour/DetourStatus.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavQuery, Log, All);

namespace TheatreNavQuery
{
	namespace Private
	{
		/**
		 *  Candidate cap for the snap's own polygon ranking.
		 *
		 *  128 matches Detour's internal findNearestPoly buffer (DetourNavMeshQuery.cpp:1199) so the
		 *  candidate set we rank is the same one Detour would have considered — nothing is excluded here
		 *  that Detour would have seen. Detour's header warns that a search overlapping more than 128
		 *  polygons "may return an invalid result"; the snap extents are tens of centimetres against
		 *  polygons metres across, so the cap is unreachable in practice. It is a bound, not a policy.
		 */
		constexpr int32 kMaxSnapCandidates = 128;

		static bool Fail(
			FTheatreBakeReport& OutReport,
			ETheatreNavFailureReason InReason,
			const FString& InMessage)
		{
			OutReport.Status = ETheatreNavSolveStatus::Failed;
			OutReport.FailureReason = InReason;
			OutReport.Message = InMessage;
			return false;
		}

		/**
		 *  Best-effort "how far away IS the nearest walkable surface" for a failure message.
		 *
		 *  Deliberately separate from SnapMark and used ONLY on the failure path. It widens the search
		 *  well past the snap tolerance on purpose — the point is to report the distance, never to
		 *  rescue the mark with it. Keeping the diagnostic search and the snap search as different
		 *  functions is what stops a future edit from quietly promoting one into the other.
		 */
		static FString DescribeNearestSurface(
			const dtNavMeshQuery& InQuery,
			const dtQueryFilter& InFilter,
			const FVector& InMarkUE)
		{
			dtReal MarkRecast[3];
			TheatreNav::UnrealToRecastFlat(InMarkUE, MarkRecast);

			// Wide, and only for reporting. 100m covers "the mark is in mid-air over a cliff".
			const dtReal WideExtents[3] = { 10000.0, 10000.0, 10000.0 };

			dtPolyRef Ref = 0;
			dtReal Nearest[3] = { 0.0, 0.0, 0.0 };
			const dtStatus Status = InQuery.findNearestPoly(
				MarkRecast, WideExtents, &InFilter, &Ref, Nearest);

			if (dtStatusFailed(Status) || Ref == 0)
			{
				return TEXT("none anywhere within 100m");
			}

			const FVector NearestUE = TheatreNav::RecastFlatToUnreal(Nearest);
			const FVector Delta = NearestUE - InMarkUE;
			return FString::Printf(
				TEXT("%.0fcm away (%.0fcm horizontally, %+.0fcm vertically)"),
				Delta.Size(), FVector(Delta.X, Delta.Y, 0.0).Size(), Delta.Z);
		}

		/**
		 *  Snaps one UE-space mark onto the navmesh.
		 *
		 *  findNearestPoly returns DT_SUCCESS with a ZERO polyRef when it finds nothing in the extent.
		 *  That is the trap: a bare dtStatusSucceed() check passes, and the zero ref is then handed to
		 *  findPath, which fails for an unrelated-looking reason several lines later. The ref must be
		 *  checked separately from the status.
		 */
		static bool SnapMark(
			const dtNavMeshQuery& InQuery,
			const dtQueryFilter& InFilter,
			const FVector& InMarkUE,
			const FVector& InTowardUE,
			const dtReal* InExtents,
			double InSnapExtentXYCm,
			double InSnapExtentZCm,
			dtPolyRef& OutRef,
			FVector& OutSnappedUE,
			double& OutSnapDistanceCm)
		{
			OutRef = 0;

			dtReal MarkRecast[3];
			TheatreNav::UnrealToRecastFlat(InMarkUE, MarkRecast);

			// InTowardUE stays in UE space — the score below is measured in UE cm alongside the
			// tolerances, and swizzling it to Recast only to swizzle candidates back would add a
			// conversion with nothing to gain.
			dtPolyRef Candidates[kMaxSnapCandidates];
			int32 CandidateCount = 0;

			// WHY NOT findNearestPoly's referencePt OVERLOAD — UE-fork divergence, verified in source.
			//
			// It reads as "bias the choice toward the reference". It is not. It re-anchors the WHOLE
			// query: DetourNavMeshQuery.cpp:1215 computes closestPointOnPoly(ref, referenceLocation, ..)
			// and :1221 scores dtVdistSqr(referenceLocation, closestPtPoly), so THE MARK'S OWN DISTANCE
			// NEVER ENTERS THE RANKING, and the nearestPt out-param comes back as the winning polygon's
			// goal-facing extremity rather than the point nearest the mark. :1227-1228 additionally
			// disable BOTH horizontal extent tests (`insideX = referencePt || ...`), and the vertical
			// test at :1222 measures that same goal-anchored point. Supplying a referencePt voids every
			// bound AND corrupts the returned point.
			//
			// Measured 2026-08-27, two refusals on marks that were fine: one 121cm from surface refused
			// because the pull reached 175cm goal-ward, and one standing ON the navmesh (0cm horizontal,
			// 5cm vertical) refused the same way. It is an unconditional goal-ward pull, not a tie-break.
			//
			// So we take the candidate set and rank it ourselves.
			//
			// The other mark's ORIGINAL position is the reference, never its snapped one: the director's
			// intent is the stable thing, and using snapped positions would make the result depend on
			// which mark was processed first.
			const dtStatus Status = InQuery.queryPolygons(
				MarkRecast, InExtents, &InFilter, Candidates, &CandidateCount, kMaxSnapCandidates);

			if (dtStatusFailed(Status) || CandidateCount <= 0)
			{
				// Distinct from the refusal below ON PURPOSE. "Nothing in the extent" and "candidates
				// found, all too far once measured" are different diagnoses that used to print
				// identically, which cost a session working out which one had happened.
				UE_LOG(LogTheatreNavQuery, Log,
					TEXT("SnapMark: no navmesh polygon found within %.0fcm XY / %.0fcm Z of %s."),
					InSnapExtentXYCm, InSnapExtentZCm, *InMarkUE.ToString());
				return false;
			}

			// THE OBJECTIVE:  minimise  d(mark -> candidate)  +  dist2D(candidate -> other mark).
			//
			// Counting the snap displacement as travel is the whole trick, and it needs no tuning
			// constant. Both cases fall out of the one expression:
			//
			//   Mark on open ground — its own polygon scores (0 + separation) and wins outright. The
			//   direction term cannot drag a mark off a surface it is already standing on, which is
			//   precisely the failure the referencePt overload produced.
			//
			//   Mark inside an erosion hole (the semicircle case) — every rim point costs about the same
			//   to reach, so the second term decides it, and the goal-facing rim wins because the
			//   remaining walk is shorter. Without this the near-side rim wins on raw proximity and the
			//   path leaves a tree on the wrong side of the trunk before setting off.
			//
			// dist2D to the other mark is a PROXY for the real remaining path length. It can mislead when
			// the goal-facing candidate is behind a wall — findPath catches that immediately afterwards,
			// and the tolerance test below bounds displacement either way, so A6 holds regardless.
			double BestScore = TNumericLimits<double>::Max();
			FVector BestSnappedUE = FVector::ZeroVector;
			dtPolyRef BestRef = 0;

			// Kept so the refusal below can name how close the nearest REJECTED candidate was. A bare
			// "none within tolerance" cannot distinguish "missed by 3cm" from "missed by 40m", and those
			// send a reader to completely different places.
			double NearestRejectedXYCm = TNumericLimits<double>::Max();
			double NearestRejectedZCm = 0.0;

			for (int32 Index = 0; Index < CandidateCount; ++Index)
			{
				const dtPolyRef Candidate = Candidates[Index];

				// Anchored on the MARK, deliberately. This is the point the character would stand on if
				// this polygon were chosen, so it is the only point either the tolerance or the score may
				// be measured from.
				dtReal PointOnPolyRecast[3] = { 0.0, 0.0, 0.0 };
				if (dtStatusFailed(InQuery.closestPointOnPoly(Candidate, MarkRecast, PointOnPolyRecast)))
				{
					continue;
				}

				const FVector CandidateUE = TheatreNav::RecastFlatToUnreal(PointOnPolyRecast);
				const double HorizontalOffsetCm = FVector::Dist2D(InMarkUE, CandidateUE);
				const double VerticalOffsetCm = FMath::Abs(InMarkUE.Z - CandidateUE.Z);

				// THE A6 GUARD. queryPolygons selects on polygon BOUNDS via the BV tree, so a polygon
				// qualifies as a candidate while its geometry lies outside the box entirely. No candidate
				// beyond tolerance is ever selectable — the mark is reported, never moved.
				if (HorizontalOffsetCm > InSnapExtentXYCm || VerticalOffsetCm > InSnapExtentZCm)
				{
					if (HorizontalOffsetCm < NearestRejectedXYCm)
					{
						NearestRejectedXYCm = HorizontalOffsetCm;
						NearestRejectedZCm = VerticalOffsetCm;
					}
					continue;
				}

				const double Score = HorizontalOffsetCm + FVector::Dist2D(CandidateUE, InTowardUE);
				if (Score < BestScore)
				{
					BestScore = Score;
					BestSnappedUE = CandidateUE;
					BestRef = Candidate;
				}
			}

			if (BestRef == 0)
			{
				UE_LOG(LogTheatreNavQuery, Log,
					TEXT("SnapMark: %d candidate polygons near %s, none within the %.0fcm XY / %.0fcm Z ")
					TEXT("tolerance. Nearest rejected was %.0fcm XY / %.0fcm Z. Refused, not moved."),
					CandidateCount, *InMarkUE.ToString(), InSnapExtentXYCm, InSnapExtentZCm,
					NearestRejectedXYCm, NearestRejectedZCm);
				return false;
			}

			OutRef = BestRef;
			OutSnappedUE = BestSnappedUE;
			OutSnapDistanceCm = FVector::Dist(InMarkUE, OutSnappedUE);

			return true;
		}
	}


	double DeriveSnapExtentXYCm(double InAgentRadiusCm, double InCellSizeCm)
	{
		checkf(InAgentRadiusCm > 0.0 && InCellSizeCm > 0.0,
			TEXT("DeriveSnapExtentXYCm: radius %f and cell size %f must both be positive."),
			InAgentRadiusCm, InCellSizeCm);

		// EXACTLY rcErodeWalkableArea's inset, quantisation included. The erosion radius it applies is
		// ceil(radius / cs) cells, so the navmesh edge sits that many WHOLE CELLS inside the true
		// walkable boundary. Using the raw radius instead would be short by up to one cell and would
		// refuse marks placed correctly against a wall.
		return FMath::CeilToDouble(InAgentRadiusCm / InCellSizeCm) * InCellSizeCm;
	}

	double DeriveSnapExtentZCm(double InAgentMaxClimbCm)
	{
		// One agent step. Within a step of a surface means standing on it; beyond means somewhere else.
		// Zero climb is a legitimate agent (flat ground only), so floor this at something non-zero or a
		// mark authored a millimetre off would be refused for a rounding reason.
		return FMath::Max(InAgentMaxClimbCm, 1.0);
	}


	namespace
	{
		/** The filter every query in this file uses. Kept in one place so a post-process cannot
		 *  accidentally test against a different walkability rule than the solve did. */
		static void MakeFilter(dtQueryFilter& OutFilter)
		{
			OutFilter.setIncludeFlags(TheatreNavDetour::WalkablePolyFlag);
		}

		static void MakeExtents(double InXYCm, double InZCm, dtReal* OutExtents)
		{
			// Recast is Y-up: extents are (x, y=height, z). Same swizzle the solve uses.
			OutExtents[0] = static_cast<dtReal>(InXYCm);
			OutExtents[1] = static_cast<dtReal>(InZCm);
			OutExtents[2] = static_cast<dtReal>(InXYCm);
		}
	}


	bool SnapPointToNavMesh(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InPointUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm,
		FVector& OutSnappedUE)
	{
		const dtNavMeshQuery* Query = InHandle.GetQuery();
		if (!Query)
		{
			return false;
		}

		dtQueryFilter Filter;
		MakeFilter(Filter);

		dtReal Extents[3];
		MakeExtents(InSnapExtentXYCm, InSnapExtentZCm, Extents);

		dtReal PointRecast[3];
		TheatreNav::UnrealToRecastFlat(InPointUE, PointRecast);

		dtPolyRef Ref = 0;
		dtReal Nearest[3] = { 0.0, 0.0, 0.0 };

		const dtStatus Status = Query->findNearestPoly(PointRecast, Extents, &Filter, &Ref, Nearest);

		// Ref checked SEPARATELY from the status: findNearestPoly returns DT_SUCCESS with a zero ref
		// when the extent contains nothing.
		if (dtStatusFailed(Status) || Ref == 0)
		{
			return false;
		}

		OutSnappedUE = TheatreNav::RecastFlatToUnreal(Nearest);
		return true;
	}


	bool IsSegmentWalkable(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InFromUE,
		const FVector& InToUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm)
	{
		const dtNavMeshQuery* Query = InHandle.GetQuery();
		if (!Query)
		{
			return false;
		}

		dtQueryFilter Filter;
		MakeFilter(Filter);

		dtReal Extents[3];
		MakeExtents(InSnapExtentXYCm, InSnapExtentZCm, Extents);

		dtReal FromRecast[3];
		dtReal ToRecast[3];
		TheatreNav::UnrealToRecastFlat(InFromUE, FromRecast);
		TheatreNav::UnrealToRecastFlat(InToUE, ToRecast);

		dtPolyRef StartRef = 0;
		dtReal StartNearest[3] = { 0.0, 0.0, 0.0 };
		const dtStatus SnapStatus =
			Query->findNearestPoly(FromRecast, Extents, &Filter, &StartRef, StartNearest);

		if (dtStatusFailed(SnapStatus) || StartRef == 0)
		{
			return false;
		}

		dtReal T = 0.0;
		dtReal HitNormal[3] = { 0.0, 0.0, 0.0 };
		// 256, not 32. On overflow dtNavMeshQuery::raycast sets DT_BUFFER_TOO_SMALL, stops early and
		// returns the last tmax — which is < 1.0 and therefore reads as a HIT. A perfectly valid long
		// segment then reports as blocked, and every spurious block snaps a waypoint back onto the
		// reference line, costing formation AND manufacturing a kink. The approach legs on bb3 sq02
		// are ~1300cm over a 10cm cell grid, which chews through 32 polygons easily.
		dtPolyRef Corridor[256];
		int32 CorridorCount = 0;

		const dtStatus Status = Query->raycast(
			StartRef, StartNearest, ToRecast, &Filter,
			&T, HitNormal, Corridor, &CorridorCount, UE_ARRAY_COUNT(Corridor));

		if (dtStatusFailed(Status))
		{
			return false;
		}

		// dtNavMeshQuery::raycast reports t = FLT_MAX when the ray reached the end WITHOUT hitting a
		// wall. Anything finite is a hit, and a hit means the straight move leaves the navmesh. This
		// is the one place the sentinel matters: comparing t against 1.0 would read "no wall" as a
		// hit at the far end and reject every valid segment.
		return T >= 1.0;
	}


	bool GetBoundaryClearanceCm(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InPointUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm,
		double InMaxRadiusCm,
		double& OutClearanceCm)
	{
		OutClearanceCm = 0.0;

		const dtNavMeshQuery* Query = InHandle.GetQuery();
		if (!Query)
		{
			return false;
		}

		dtQueryFilter Filter;
		MakeFilter(Filter);

		dtReal Extents[3];
		MakeExtents(InSnapExtentXYCm, InSnapExtentZCm, Extents);

		dtReal PointRecast[3];
		TheatreNav::UnrealToRecastFlat(InPointUE, PointRecast);

		dtPolyRef Ref = 0;
		dtReal Nearest[3] = { 0.0, 0.0, 0.0 };
		const dtStatus SnapStatus = Query->findNearestPoly(PointRecast, Extents, &Filter, &Ref, Nearest);

		if (dtStatusFailed(SnapStatus) || Ref == 0)
		{
			// NOT clearance zero. Off-mesh and hard-against-a-wall are different answers and the
			// caller must be able to tell them apart — one is "reduce the push", the other is
			// "this edit is invalid".
			return false;
		}

		dtReal HitDist = 0.0;
		dtReal HitPos[3] = { 0.0, 0.0, 0.0 };
		dtReal HitNormal[3] = { 0.0, 0.0, 0.0 };

		const dtStatus Status = Query->findDistanceToWall(
			Ref, Nearest, static_cast<dtReal>(InMaxRadiusCm), &Filter, &HitDist, HitPos, HitNormal);

		if (dtStatusFailed(Status))
		{
			return false;
		}

		OutClearanceCm = static_cast<double>(HitDist);
		return true;
	}


	bool FindPath(
		const FTheatreNavMeshHandle& InHandle,
		const FVector& InStartUE,
		const FVector& InGoalUE,
		double InSnapExtentXYCm,
		double InSnapExtentZCm,
		FTheatreNavPath& OutPath,
		FTheatreBakeReport& OutReport)
	{
		using namespace Private;

		const double StartSeconds = FPlatformTime::Seconds();
		OutPath = FTheatreNavPath();

		if (!InHandle.IsValid())
		{
			return Fail(OutReport, ETheatreNavFailureReason::DetourCreateFailed,
				TEXT("Query: no navmesh. The Detour stage did not produce a usable handle."));
		}

		const dtNavMeshQuery* Query = InHandle.GetQuery();
		checkf(Query != nullptr, TEXT("FindPath: IsValid() was true but the query is null."));

		// The filter must accept exactly what sub-step 4 flagged. Its default include mask is 0xffff,
		// which already matches WalkablePolyFlag — set explicitly anyway so a future second area type
		// cannot silently become traversable just because nobody revisited this line.
		dtQueryFilter Filter;
		Filter.setIncludeFlags(TheatreNavDetour::WalkablePolyFlag);
		Filter.setExcludeFlags(0);

		// Detour extents are half-sizes per axis, in RECAST axis order: [x, y(up), z]. The UE Z tolerance
		// therefore goes in slot 1, not slot 2. Putting it in 2 compiles and silently swaps the
		// horizontal and vertical search tolerances.
		const dtReal Extents[3] = {
			static_cast<dtReal>(InSnapExtentXYCm),
			static_cast<dtReal>(InSnapExtentZCm),
			static_cast<dtReal>(InSnapExtentXYCm)
		};

		dtPolyRef StartRef = 0;
		dtPolyRef GoalRef = 0;
		FVector SnappedStartUE = InStartUE;
		FVector SnappedGoalUE = InGoalUE;

		if (!SnapMark(*Query, Filter, InStartUE, /*InTowardUE=*/InGoalUE, Extents,
				InSnapExtentXYCm, InSnapExtentZCm,
				StartRef, SnappedStartUE, OutPath.SnapDistanceCm[0]))
		{
			// A REPORT, not a relocation (ADR 33 D9 / brief A6). Naming the searched extent is what makes
			// this actionable: the director needs to know the mark is inside something, not that
			// pathfinding "failed".
			// The nearest surface distance is in the message even though the snap FAILED, because that
			// number is the entire diagnosis: "274cm above the ground" says the mark is in mid-air,
			// where a bare "not on the navmesh" sent three rounds of investigation at the wrong thing.
			return Fail(OutReport, ETheatreNavFailureReason::StartOffNavMesh, FString::Printf(
				TEXT("Start mark %s is not on the navmesh within %.0fcm horizontally / %.0fcm vertically ")
				TEXT("(nearest walkable surface found: %s). The mark is inside an obstacle or off the ")
				TEXT("walkable surface — it is reported, never moved."),
				*InStartUE.ToString(), InSnapExtentXYCm, InSnapExtentZCm,
				*DescribeNearestSurface(*Query, Filter, InStartUE)));
		}

		if (!SnapMark(*Query, Filter, InGoalUE, /*InTowardUE=*/InStartUE, Extents,
				InSnapExtentXYCm, InSnapExtentZCm,
				GoalRef, SnappedGoalUE, OutPath.SnapDistanceCm[1]))
		{
			return Fail(OutReport, ETheatreNavFailureReason::GoalOffNavMesh, FString::Printf(
				TEXT("Goal mark %s is not on the navmesh within %.0fcm horizontally / %.0fcm vertically ")
				TEXT("(nearest walkable surface found: %s). The mark is inside an obstacle or off the ")
				TEXT("walkable surface — it is reported, never moved."),
				*InGoalUE.ToString(), InSnapExtentXYCm, InSnapExtentZCm,
				*DescribeNearestSurface(*Query, Filter, InGoalUE)));
		}

		dtReal StartRecast[3];
		dtReal GoalRecast[3];
		TheatreNav::UnrealToRecastFlat(SnappedStartUE, StartRecast);
		TheatreNav::UnrealToRecastFlat(SnappedGoalUE, GoalRecast);

		// UE-only parameter with no upstream equivalent. Unbounded, matching Epic's own use
		// (PImplRecastNavMesh.cpp:1420) — the feasibility gate here is mark separation under FR3, which
		// the caller has already applied, not path cost. A finite limit would silently truncate a valid
		// route into a partial result.
		const dtReal CostLimit = TNumericLimits<dtReal>::Max();

		dtQueryResult Corridor;
		dtReal TotalCost = 0.0;

		const dtStatus PathStatus = Query->findPath(
			StartRef, GoalRef, StartRecast, GoalRecast, CostLimit, &Filter, Corridor, &TotalCost);

		if (dtStatusFailed(PathStatus))
		{
			return Fail(OutReport, ETheatreNavFailureReason::NoRouteFound, FString::Printf(
				TEXT("findPath failed, status 0x%08x, between polys %llu and %llu."),
				static_cast<uint32>(PathStatus),
				static_cast<uint64>(StartRef), static_cast<uint64>(GoalRef)));
		}

		OutPath.CorridorPolyCount = Corridor.size();
		OutPath.TotalCost = TotalCost;

		if (OutPath.CorridorPolyCount <= 0)
		{
			return Fail(OutReport, ETheatreNavFailureReason::NoRouteFound,
				TEXT("findPath succeeded with an empty corridor — the marks are on the navmesh but in "
					 "disconnected regions."));
		}

		// DT_PARTIAL_RESULT IS A FAILURE HERE. Detour reports it as a SUCCESS status carrying its best
		// guess, so dtStatusSucceed() is true and the corridor is non-empty — it simply stops short of
		// the goal. Accepting it would hand the director a path that walks the character partway and
		// stops, with nothing in the output saying so. The marks being in disconnected regions is a
		// feasibility answer, not a route.
		if (dtStatusDetail(PathStatus, DT_PARTIAL_RESULT))
		{
			return Fail(OutReport, ETheatreNavFailureReason::NoRouteFound, FString::Printf(
				TEXT("findPath returned DT_PARTIAL_RESULT: it reached %d polys but never the goal. The ")
				TEXT("two marks are on the navmesh but not connected — a partial route is reported as ")
				TEXT("infeasible, never delivered as a path. Marks snapped %.1fcm and %.1fcm; if either ")
				TEXT("is large they landed on different stacked surfaces rather than the one they were ")
				TEXT("authored against."),
				OutPath.CorridorPolyCount, OutPath.SnapDistanceCm[0], OutPath.SnapDistanceCm[1]));
		}

		// Also worth refusing rather than ignoring: the search hit its node budget, so "no route" may
		// simply mean "gave up". Distinct message because the fix is a bigger budget, not a different
		// scene.
		if (dtStatusDetail(PathStatus, DT_OUT_OF_NODES))
		{
			return Fail(OutReport, ETheatreNavFailureReason::NoRouteFound, FString::Printf(
				TEXT("findPath ran out of search nodes after %d polys. Raise the node budget passed to ")
				TEXT("CreateSingleTile; this is a budget exhaustion, not a scene answer."),
				OutPath.CorridorPolyCount));
		}

		// String-pull the polygon corridor into a waypoint list. Needs the refs as a flat array, which
		// dtQueryResult only exposes through copyRefs.
		TArray<dtPolyRef> CorridorRefs;
		CorridorRefs.SetNumUninitialized(OutPath.CorridorPolyCount);
		Corridor.copyRefs(CorridorRefs.GetData(), CorridorRefs.Num());

		dtQueryResult Straight;
		const dtStatus StraightStatus = Query->findStraightPath(
			StartRecast, GoalRecast, CorridorRefs.GetData(), CorridorRefs.Num(), Straight);

		if (dtStatusFailed(StraightStatus) || Straight.size() < 2)
		{
			return Fail(OutReport, ETheatreNavFailureReason::NoRouteFound, FString::Printf(
				TEXT("findStraightPath failed or produced %d points from a %d-poly corridor, status ")
				TEXT("0x%08x. The corridor solved, so this is a string-pull failure rather than an ")
				TEXT("unreachable goal."),
				Straight.size(), OutPath.CorridorPolyCount, static_cast<uint32>(StraightStatus)));
		}

		OutPath.WaypointsUE.Reserve(Straight.size());
		for (int32 PointIndex = 0; PointIndex < Straight.size(); ++PointIndex)
		{
			OutPath.WaypointsUE.Add(TheatreNav::RecastFlatToUnreal(Straight.getPos(PointIndex)));
		}

		OutReport.QuerySeconds = FPlatformTime::Seconds() - StartSeconds;

		UE_LOG(LogTheatreNavQuery, Log,
			TEXT("path: %d waypoints over %d polys, %.0fcm travelled for %.0fcm of separation, ")
			TEXT("snap %.1f/%.1fcm, cost %.1f"),
			OutPath.WaypointsUE.Num(), OutPath.CorridorPolyCount,
			OutPath.GetPathLengthCm(), FVector::Dist(InStartUE, InGoalUE),
			OutPath.SnapDistanceCm[0], OutPath.SnapDistanceCm[1], OutPath.TotalCost);

		// Never upgrade a status: gaps recorded by the gather survive a clean query (ADR 30 D4).
		if (OutReport.Status != ETheatreNavSolveStatus::SolvedWithGaps)
		{
			OutReport.Status = ETheatreNavSolveStatus::Solved;
		}

		return true;
	}
}
