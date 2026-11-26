// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreGenAnimSolveWorld.h"

#include "Blocking/TheatreNavCornerRounding.h"
#include "Blocking/TheatreNavDetour.h"
#include "Blocking/TheatreNavGeometry.h"
#include "Blocking/TheatreNavMeshHandle.h"
#include "Blocking/TheatreNavQuery.h"
#include "Blocking/TheatreNavRecast.h"
#include "Blocking/TheatreNavTypes.h"
#include "Blocking/TheatreRouteSync.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace TheatreGenAnimSolveWorld
{
	namespace
	{
		double ReadFloatCVar(const TCHAR* InName, double InFallback)
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(InName))
			{
				return static_cast<double>(Var->GetFloat());
			}
			return InFallback;
		}

		int32 ReadIntCVar(const TCHAR* InName, int32 InFallback)
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(InName))
			{
				return Var->GetInt();
			}
			return InFallback;
		}

		/**
		 *  Mirrors TheatreNavGroup.cpp's Private::SolveAgentRoute's stitching loop, minus the
		 *  FTheatreNavAction pairing (TheatreGenAnimSolver attaches actions itself, from FMarkInput, once
		 *  the whole route is stitched) — see that function's own comments for why the leading-waypoint
		 *  drop AND the coincident-point dedupe are both necessary, not just one of them.
		 */
		bool StitchRoute(
			const FTheatreNavMeshHandle& InHandle, const TArray<FVector>& InMarks, double InSnapXY, double InSnapZ,
			TArray<FVector>& OutPoints, TArray<int32>& OutMarkWaypointIndex, FTheatreBakeReport& OutReport)
		{
			OutPoints.Reset();
			OutMarkWaypointIndex.SetNum(InMarks.Num());

			for (int32 Leg = 0; Leg + 1 < InMarks.Num(); ++Leg)
			{
				TheatreNavQuery::FTheatreNavPath LegPath;
				FTheatreBakeReport LegReport = OutReport;
				if (!TheatreNavQuery::FindPath(InHandle, InMarks[Leg], InMarks[Leg + 1], InSnapXY, InSnapZ, LegPath, LegReport))
				{
					OutReport = LegReport;
					OutReport.Message = FString::Printf(TEXT("%s  (leg %d of %d: mark %d -> %d)"),
						*LegReport.Message, Leg + 1, InMarks.Num() - 1, Leg, Leg + 1);
					return false;
				}

				if (Leg == 0)
				{
					OutMarkWaypointIndex[0] = 0;
				}

				const double CoincidentCm = 1.0;
				const int32 FirstToCopy = (Leg == 0) ? 0 : 1;
				for (int32 W = FirstToCopy; W < LegPath.WaypointsUE.Num(); ++W)
				{
					const FVector& Point = LegPath.WaypointsUE[W];
					if (OutPoints.Num() > 0 && FVector::Dist2D(OutPoints.Last(), Point) < CoincidentCm)
					{
						OutPoints.Last() = Point;
						continue;
					}
					OutPoints.Add(Point);
				}
				OutMarkWaypointIndex[Leg + 1] = OutPoints.Num() - 1;
			}
			return OutPoints.Num() >= 2;
		}
	}

	FTraversalStitch StitchRouteWithTraversals(const TArray<FVector>& MarkLocations, TConstArrayView<FTraversalLeg> Traversals,
		FLegPathFinder FindLegPath, TConstArrayView<bool> StraightLegInto, TConstArrayView<FString> RefusedLegInto,
		TConstArrayView<FLegApproach> Approaches)
	{
		FTraversalStitch Out;
		const int32 NumMarks = MarkLocations.Num();
		// Doc 95 (arrive facing): one outcome per approach passed in. Until a plain navmesh leg into its mark takes it up, it says why not.
		Out.Approaches.SetNum(Approaches.Num());
		for (int32 A = 0; A < Approaches.Num(); ++A)
		{
			Out.Approaches[A].ToMarkIndex = Approaches[A].ToMarkIndex;
			Out.Approaches[A].WhyNot = Approaches[A].ToMarkIndex >= 1 && Approaches[A].ToMarkIndex < NumMarks
				? FString(TEXT("the leg into the mark is not a plain navmesh walk (it carries a traversal, starts from a landing or walks straight on a top)"))
				: FString::Printf(TEXT("there is no leg into mark %d (%d marks)"), Approaches[A].ToMarkIndex, NumMarks);
		}
		auto Fail = [&Out](const FString& Message, int32 Traversal)
		{
			Out.bOk = false;
			Out.Message = Message;
			Out.FailedTraversal = Traversal;
		};
		if (NumMarks < 2)
		{
			Fail(FString::Printf(TEXT("need >= 2 marks (%d marks)."), NumMarks), INDEX_NONE);
			return Out;
		}

		// Which traversal (if any) has its take-off on the leg into each mark.
		TArray<int32> TraversalInto;
		TraversalInto.Init(INDEX_NONE, NumMarks);
		for (int32 K = 0; K < Traversals.Num(); ++K)
		{
			const FTraversalLeg& T = Traversals[K];
			if (T.ToMarkIndex < 1 || T.ToMarkIndex >= NumMarks)
			{
				Fail(FString::Printf(TEXT("internal: traversal %d (%s) is on the leg into mark %d, which does not exist (%d marks)."), K, *T.Label, T.ToMarkIndex, NumMarks), K);
				return Out;
			}
			if (T.bStraddlesMark && T.ToMarkIndex >= NumMarks - 1)
			{
				Fail(FString::Printf(TEXT("internal: traversal %d (%s) passes through mark %d, the last mark - there is no leg out of it to land on."), K, *T.Label, T.ToMarkIndex), K);
				return Out;
			}
			if (TraversalInto[T.ToMarkIndex] != INDEX_NONE)
			{
				Fail(FString::Printf(TEXT("internal: two traversals (%d and %d) on the leg into mark %d."), TraversalInto[T.ToMarkIndex], K, T.ToMarkIndex), K);
				return Out;
			}
			TraversalInto[T.ToMarkIndex] = K;
		}

		Out.MarkWaypointIndex.Init(INDEX_NONE, NumMarks);
		if (NumMarks > 0)
		{
			// START is always the first query's leading point (the snapped START), as in the plain stitch; the solver requires 0.
			Out.MarkWaypointIndex[0] = 0;
		}
		Out.Pieces.SetNum(Traversals.Num());
		Out.TakeOffSnapCm.Init(0.0, Traversals.Num());
		Out.LandingSnapCm.Init(0.0, Traversals.Num());
		const double CoincidentCm = 1.0; // the plain stitch's own dedupe distance
		TArray<FVector>& Points = Out.Points;

		// The plain stitch's point rule, for one point.
		auto AddPoint = [&Points, CoincidentCm](const FVector& Point)
		{
			if (Points.Num() > 0 && FVector::Dist2D(Points.Last(), Point) < CoincidentCm)
			{
				Points.Last() = Point;
				return;
			}
			Points.Add(Point);
		};
		// One query's points: the plain stitch keeps the first query's leading point (the snapped START) and drops every later one's.
		auto AddQuery = [&](const FVector& From, const FVector& To, int32 Leg, int32 Traversal, const TCHAR* What, TArray<FVector>& OutQuery) -> bool
		{
			OutQuery.Reset();
			FString Error;
			if (!FindLegPath(From, To, OutQuery, Error) || OutQuery.Num() == 0)
			{
				Fail(FString::Printf(TEXT("%s  (leg %d of %d: mark %d -> %d%s%s)"), *Error, Leg + 1, NumMarks - 1, Leg, Leg + 1,
					What ? TEXT(", ") : TEXT(""), What ? What : TEXT("")), Traversal);
				// The leg's first query starts from a landing exactly when the previous leg straddled a mark (see the loop below).
				Out.bFailedFromLanding = Traversal != INDEX_NONE && From.Equals(Traversals[Traversal].LandingUE, 0.0);
				return false;
			}
			for (int32 W = Points.Num() == 0 ? 0 : 1; W < OutQuery.Num(); ++W)
			{
				AddPoint(OutQuery[W]);
			}
			return true;
		};

		// A straddling traversal's landing waits for the leg out of its mark.
		int32 PendingLanding = INDEX_NONE;
		// Where each mark is ARRIVED at: its authored location, except a mantle / climb mark whose clip lands at or past it (lead ruling
		// 2026-10-13, FTraversalLeg::bLandingIsArrival) - its landing. A leg out of a mark starts there. Without such a leg every entry IS
		// the authored location, so the queries below are exactly the ones made before the ruling.
		TArray<FVector> ArrivedAt = MarkLocations;
		TArray<FVector> Query;
		for (int32 Leg = 0; Leg + 1 < NumMarks; ++Leg)
		{
			const int32 Mark = Leg + 1;
			// Review fix 5: the leg's own traversal was refused (an ignored jump off a top) - say THAT, with its code, not what the plain
			// walk it falls back to would hit (no climb-down, no path).
			if (TraversalInto[Mark] == INDEX_NONE && RefusedLegInto.IsValidIndex(Mark) && !RefusedLegInto[Mark].IsEmpty())
			{
				Fail(FString::Printf(TEXT("%s  (leg %d of %d: mark %d -> %d)"), *RefusedLegInto[Mark], Leg + 1, NumMarks - 1, Leg, Mark), INDEX_NONE);
				Out.FailedRefusedMark = Mark;
				return Out;
			}
			FVector From = ArrivedAt[Leg];
			int32 FromTraversal = INDEX_NONE; // the traversal whose landing this leg's first query starts from

			if (PendingLanding != INDEX_NONE)
			{
				// The rest of the clip: the obstacle mark (already in) -> the landing, straight, no query.
				const FTraversalLeg& T = Traversals[PendingLanding];
				AddPoint(T.LandingUE);
				Out.Pieces[PendingLanding].LandingWaypointIndex = Points.Num() - 1;
				From = T.LandingUE;
				FromTraversal = PendingLanding;
				PendingLanding = INDEX_NONE;
			}
			else if (TraversalInto[Leg] != INDEX_NONE && !Traversals[TraversalInto[Leg]].bStraddlesMark
				&& !(TraversalInto[Mark] != INDEX_NONE && Traversals[TraversalInto[Mark]].bJump)
				&& !(StraightLegInto.IsValidIndex(Mark) && StraightLegInto[Mark]))
			{
				// (Doc 91 step 3: skipped when the leg out of the top carries a jump / drop - the jump IS the way down - and when it is a
				// straight walk on the same top, which never leaves it.)
				// Leaving a mantle / climb mark: the character stands on the obstacle's top. Leaving it is not offered (no climb-down
				// clip), so a query that starts well below the mark means the navmesh snapped it to the ground - refuse, never walk it.
				const FTraversalLeg& T = Traversals[TraversalInto[Leg]];
				FString Error;
				if (FindLegPath(From, MarkLocations[Mark], Query, Error) && Query.Num() > 0)
				{
					const double ClimbCm = T.LandingUE.Z - T.TakeOffUE.Z;
					if (From.Z - Query[0].Z > 0.5 * FMath::Max(ClimbCm, 0.0))
					{
						Fail(FString::Printf(TEXT("mark %d is on top of the obstacle (%s) and the leg out of it would start on the ground %.0f cm below - leaving a top is not offered (no climb-down): end the take on that mark or remove the marks after it"),
							Leg, *T.Label, From.Z - Query[0].Z), INDEX_NONE);
						return Out;
					}
				}
			}

			const int32 K = TraversalInto[Mark];
			if (K == INDEX_NONE && FromTraversal == INDEX_NONE && StraightLegInto.IsValidIndex(Mark) && StraightLegInto[Mark])
			{
				// Doc 91 step 3: the mark is on the same small top as the leg's start and erosion left no navmesh there - one straight
				// segment on the top (the detector checked the ground along it never leaves the top by a step).
				if (Points.Num() == 0)
				{
					Points.Add(From);
				}
				AddPoint(MarkLocations[Mark]);
				Out.MarkWaypointIndex[Mark] = Points.Num() - 1;
				continue;
			}
			if (K == INDEX_NONE)
			{
				// Doc 95 (arrive facing): a plain navmesh leg with an approach point - From -> Via (navmesh), Via -> the mark (one straight
				// segment). Any refusal leaves Points untouched and falls through to the query every leg has always had.
				int32 ApproachIndex = INDEX_NONE;
				for (int32 A = 0; A < Approaches.Num() && FromTraversal == INDEX_NONE; ++A)
				{
					if (Approaches[A].ToMarkIndex == Mark)
					{
						ApproachIndex = A;
						break;
					}
				}
				if (ApproachIndex != INDEX_NONE)
				{
					const FLegApproach& Approach = Approaches[ApproachIndex];
					FLegApproachOutcome& Outcome = Out.Approaches[ApproachIndex];
					TArray<FVector> ToVia;
					TArray<FVector> ViaToMark;
					FString Error;
					Outcome.WhyNot.Reset();
					if (!FindLegPath(From, Approach.ViaUE, ToVia, Error) || ToVia.Num() == 0)
					{
						Outcome.WhyNot = FString::Printf(TEXT("no navmesh path to the approach point (%s)"), *Error);
					}
					else
					{
						Outcome.ViaSnappedUE = ToVia.Last();
						Outcome.SnapCm = FVector::Dist2D(ToVia.Last(), Approach.ViaUE);
						if (Outcome.SnapCm > Approach.MaxSnapCm)
						{
							Outcome.WhyNot = FString::Printf(TEXT("the approach point is off the walkable area (the navmesh moves it %.0f cm, over %.0f)"), Outcome.SnapCm, Approach.MaxSnapCm);
						}
						else if (!FindLegPath(ToVia.Last(), MarkLocations[Mark], ViaToMark, Error) || ViaToMark.Num() < 2)
						{
							Outcome.WhyNot = FString::Printf(TEXT("no navmesh path from the approach point to the mark (%s)"), Error.IsEmpty() ? TEXT("an empty path") : *Error);
						}
						else if (ViaToMark.Num() != 2)
						{
							Outcome.WhyNot = FString::Printf(TEXT("the straight walk from the approach point to the mark is blocked (the navmesh path bends %d time(s))"), ViaToMark.Num() - 2);
						}
						else
						{
							// The turn AT the approach point: the walk's last segment into it, then the straight.
							const FVector InFrom = ToVia.Num() >= 2 ? ToVia[ToVia.Num() - 2] : (Points.Num() > 0 ? Points.Last() : From);
							const FVector Via = ToVia.Last();
							const FVector2D In(Via.X - InFrom.X, Via.Y - InFrom.Y);
							const FVector2D OutDir(ViaToMark.Last().X - Via.X, ViaToMark.Last().Y - Via.Y);
							const double LenProduct = In.Size() * OutDir.Size();
							Outcome.CornerDeg = LenProduct > 1e-6 ? FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp((In.X * OutDir.X + In.Y * OutDir.Y) / LenProduct, -1.0, 1.0))) : 0.0;
							if (Outcome.CornerDeg > Approach.MaxCornerDeg)
							{
								Outcome.WhyNot = FString::Printf(TEXT("the walk would double back (a %.0f deg turn at the approach point, over %.0f)"), Outcome.CornerDeg, Approach.MaxCornerDeg);
							}
						}
					}
					if (Outcome.WhyNot.IsEmpty())
					{
						// The plain stitch's point rule on both queries: the first query keeps its leading point only when nothing is in yet.
						for (int32 W = Points.Num() == 0 ? 0 : 1; W < ToVia.Num(); ++W)
						{
							AddPoint(ToVia[W]);
						}
						for (int32 W = 1; W < ViaToMark.Num(); ++W)
						{
							AddPoint(ViaToMark[W]);
						}
						Outcome.bUsed = true;
						Out.MarkWaypointIndex[Mark] = Points.Num() - 1;
						continue;
					}
				}
				if (!AddQuery(From, MarkLocations[Mark], Leg, FromTraversal, FromTraversal != INDEX_NONE ? TEXT("from the landing") : nullptr, Query))
				{
					return Out;
				}
				if (FromTraversal != INDEX_NONE)
				{
					Out.LandingSnapCm[FromTraversal] = FVector::Dist(Query[0], Traversals[FromTraversal].LandingUE);
				}
				Out.MarkWaypointIndex[Mark] = Points.Num() - 1;
				continue;
			}

			// This leg carries a take-off: walk to it (navmesh), then the clip.
			const FTraversalLeg& T = Traversals[K];
			// Route-baker/10: the approach's first point (the previous mark's waypoint / a landing, or START's snap on the first leg) - a
			// run-up never starts before it.
			const int32 ApproachFirst = FMath::Max(0, Points.Num() - 1);
			bool bStraightToTakeOff = false;
			if (T.bJump && FromTraversal == INDEX_NONE)
			{
				// Doc 91 step 3: a jump's take-off is on the surface the leg starts on, between its start and the edge. A top with no
				// navmesh left (or one the query only reaches by snapping to another surface) is walked as a straight segment.
				TArray<FVector> Probe;
				FString ProbeError;
				bStraightToTakeOff = !FindLegPath(From, T.TakeOffUE, Probe, ProbeError) || Probe.Num() == 0
					|| FMath::Abs(Probe[0].Z - From.Z) > GStitchStepCm || FMath::Abs(Probe.Last().Z - T.TakeOffUE.Z) > GStitchStepCm;
			}
			if (bStraightToTakeOff)
			{
				if (Points.Num() == 0)
				{
					Points.Add(From);
				}
				AddPoint(T.TakeOffUE);
				Out.TakeOffSnapCm[K] = 0.0;
			}
			else if (!AddQuery(From, T.TakeOffUE, Leg, FromTraversal != INDEX_NONE ? FromTraversal : K,
					FromTraversal != INDEX_NONE ? TEXT("from a landing to the next take-off") : TEXT("to the take-off"), Query))
			{
				return Out;
			}
			if (FromTraversal != INDEX_NONE)
			{
				Out.LandingSnapCm[FromTraversal] = FVector::Dist(Query[0], Traversals[FromTraversal].LandingUE);
			}
			if (!bStraightToTakeOff)
			{
				Out.TakeOffSnapCm[K] = FVector::Dist(Query.Last(), T.TakeOffUE);
			}
			// The take-off is the crossing's exact point (the clip's hand-off distance is measured from it), not the query's snap.
			Points.Last() = T.TakeOffUE;
			// Route-baker/10 - THE RUN-UP'S START: walked back RunUpLengthCm along the approach (3D segment lengths, the solver's measure) and
			// put in as an EXACT point; within 1 cm of an existing point it IS that point; a path shorter than the run-up starts it at the
			// approach's first point. Entered only for a jump with a run-up: every other leg is stitched exactly as before.
			int32 RunUpStartIndex = INDEX_NONE;
			if (T.RunUpSpeedCmS > 0.0)
			{
				double Remaining = FMath::Max(0.0, T.RunUpLengthCm);
				RunUpStartIndex = ApproachFirst; // (the path ran out first: the run-up starts where the approach does)
				for (int32 Seg = Points.Num() - 1; Seg > ApproachFirst; --Seg)
				{
					const double SegCm = FVector::Dist(Points[Seg - 1], Points[Seg]);
					if (Remaining <= SegCm)
					{
						if (Remaining < CoincidentCm)
						{
							RunUpStartIndex = Seg;
						}
						else if (SegCm - Remaining < CoincidentCm)
						{
							RunUpStartIndex = Seg - 1;
						}
						else
						{
							Points.Insert(Points[Seg] + (Points[Seg - 1] - Points[Seg]) * (Remaining / SegCm), Seg);
							RunUpStartIndex = Seg;
						}
						break;
					}
					Remaining -= SegCm;
				}
			}
			TheatreGenAnimSolver::FTraversalPieceInput& Piece = Out.Pieces[K];
			Piece.ToMarkIndex = T.ToMarkIndex;
			Piece.bStraddlesMark = T.bStraddlesMark;
			Piece.TakeOffWaypointIndex = Points.Num() - 1;
			Piece.SecondsToHandBack = T.SecondsToHandBack;
			Piece.SecondsToLedge = T.SecondsToLedge;
			Piece.EntrySpeedCmS = T.EntrySpeedCmS;
			Piece.ExitSpeedCmS = T.ExitSpeedCmS;
			Piece.ClipGaitIndex = T.ClipGaitIndex;
			Piece.Label = T.Label;
			if (RunUpStartIndex != INDEX_NONE)
			{
				Piece.RunUpSpeedCmS = T.RunUpSpeedCmS;
				Piece.RunUpAccelCmS2 = T.RunUpAccelCmS2;
				Piece.RunUpGaitIndex = T.RunUpGaitIndex;
				Piece.RunUpStartWaypointIndex = RunUpStartIndex;
			}
			if (T.RunOffDecelCmS2 > 0.0 && !T.bStraddlesMark)
			{
				Piece.RunOffDecelCmS2 = T.RunOffDecelCmS2;
				Piece.RunOffGaitIndex = T.RunOffGaitIndex;
			}
			if (T.bStraddlesMark)
			{
				// Vault / hurdle: the obstacle mark is crossed mid-clip - its AUTHORED location, never a query endpoint, never snapped.
				Points.Add(MarkLocations[Mark]);
				Out.MarkWaypointIndex[Mark] = Points.Num() - 1;
				PendingLanding = K;
			}
			else if (T.bLandingIsArrival)
			{
				// Mantle / climb landing AT OR PAST the mark (lead ruling 2026-10-13, "yes, treat landing as arrival"): the landing IS the
				// mark's arrival - no walk on the top (it would be a short walk BACKWARDS out of the clip: a snap). The mark's waypoint is
				// the landing (the solver's one-leg form with L == W[M]: the exit walk is empty), and a leg out of the mark starts there.
				Points.Add(T.LandingUE);
				Piece.LandingWaypointIndex = Points.Num() - 1;
				Out.MarkWaypointIndex[Mark] = Points.Num() - 1;
				ArrivedAt[Mark] = T.LandingUE;
			}
			else if (T.bJump)
			{
				// Doc 91 step 3: a jump / drop landing SHORT of its mark: it lands on open ground (not a top's footprint the crossing checked),
				// so the walk on to the mark is a navmesh query from the landing.
				Points.Add(T.LandingUE);
				Piece.LandingWaypointIndex = Points.Num() - 1;
				if (!AddQuery(T.LandingUE, MarkLocations[Mark], Leg, K, TEXT("from the jump's landing"), Query))
				{
					return Out;
				}
				Out.LandingSnapCm[K] = FVector::Dist(Query[0], T.LandingUE);
				Out.MarkWaypointIndex[Mark] = Points.Num() - 1;
			}
			else
			{
				// Mantle / climb landing SHORT of the mark: the clip ends on the top at the landing, then a straight walk FORWARD on the top
				// to the mark (no query: the crossing has checked both stand on the top's footprint; a small top may have no navmesh left
				// after erosion).
				Points.Add(T.LandingUE);
				Piece.LandingWaypointIndex = Points.Num() - 1;
				AddPoint(MarkLocations[Mark]); // within 1 cm of the landing it REPLACES it: the landing IS the mark then
				Out.MarkWaypointIndex[Mark] = Points.Num() - 1;
			}
		}
		Out.bOk = Points.Num() >= 2;
		if (!Out.bOk)
		{
			Out.Message = TEXT("the stitched route has fewer than 2 points.");
		}
		return Out;
	}

	double ReadXYMarginCm()
	{
		return ReadFloatCVar(TEXT("Theatre.Nav.XYMarginCm"), 500.0);
	}

	FBox ComputeSearchBox(const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double ExtraXYMarginCm)
	{
		// ---- ONE bake over the union of every mark — same shape as RunNavGroupSolve's union box. GenAnim and the spike pass
		// ExtraXYMarginCm = 0: margin + 0.0 is the same double, so the same box, bit for bit.
		const double XYMargin = ReadXYMarginCm() + ExtraXYMarginCm;
		FBox SearchBox(ForceInit);
		for (const TheatreGenAnimSolver::FMarkInput& M : Marks)
		{
			SearchBox += M.LocationUE;
		}
		SearchBox.Min.X -= XYMargin; SearchBox.Min.Y -= XYMargin;
		SearchBox.Max.X += XYMargin; SearchBox.Max.Y += XYMargin;
		SearchBox.Min.Z -= ReadFloatCVar(TEXT("Theatre.Nav.ZBelowCm"), 500.0);
		SearchBox.Max.Z += ReadFloatCVar(TEXT("Theatre.Nav.ZAboveCm"), 500.0);
		return SearchBox;
	}

	double ComputeRunUpAreaGrowthCm()
	{
		// Both styles, every gait: the box must not depend on Theatre.Nav.Gait.Style, and the longest row wins anyway.
		double Longest = 0.0;
		for (int32 Style = 0; Style < 2; ++Style)
		{
			for (int32 Gait = 0; Gait < 3; ++Gait)
			{
				const UTheatreNavDriverComponent::FGaitProfileRow Row = UTheatreNavDriverComponent::GetMeasuredGaitRow(Gait, Style);
				if (Row.NominalCruiseCmS <= 0.0 || Row.StartAccelCmS2 <= 0.0)
				{
					continue;
				}
				const double V = Row.NominalCruiseCmS;
				Longest = FMath::Max(Longest, V * V / (2.0 * Row.StartAccelCmS2) + V * GRunUpCruiseSeconds);
			}
		}
		const double CellCm = ReadFloatCVar(TEXT("Theatre.Nav.CellSizeCm"), 10.0);
		return CellCm > 0.0 ? FMath::CeilToDouble(Longest / CellCm - 1e-9) * CellCm : Longest;
	}

	void BuildWorldNavmesh(UWorld* World, const FVector& StartMarkUE, const FVector& GoalMarkUE, const FBox& SearchBox, FWorldNavmesh& Out,
		TConstArrayView<FVector> ExtraAnchorsUE)
	{
		Out.bOk = false;
		Out.FailedStage.Reset();
		Out.Message.Reset();
		Out.SearchBox = SearchBox;
		Out.TrianglesGathered = 0;
		Out.StartMarkUE = StartMarkUE;
		Out.GoalMarkUE = GoalMarkUE;
		Out.SnapXY = 0.0;
		Out.SnapZ = 0.0;
		Out.Report = FTheatreBakeReport();
		Out.Handle.Reset();
		Out.ExtraAnchorsUE = TArray<FVector>(ExtraAnchorsUE.GetData(), ExtraAnchorsUE.Num());
		auto Fail = [&Out](const TCHAR* Stage, const FString& Message)
		{
			Out.bOk = false;
			Out.FailedStage = Stage;
			Out.Message = Message;
		};

		if (!World)
		{
			Fail(TEXT("input"), TEXT("need a world to build the navmesh."));
			return;
		}

		// Mirrors TheatreNavGroup.cpp's Private::ResolveAgentParams (and TheatreNavHarness's own copy) exactly.
		const FTheatreNavAgentParams Agent(
			ReadFloatCVar(TEXT("Theatre.Nav.AgentRadiusCm"), 0.0),
			ReadFloatCVar(TEXT("Theatre.Nav.AgentHeightCm"), 0.0),
			ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxClimbCm"), -1.0),
			ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxSlopeDeg"), -1.0),
			/*bMeasured=*/false);
		if (!Agent.IsValid())
		{
			Fail(TEXT("agent"), Agent.DescribeInvalid());
			return;
		}

		FTheatreBakeReport& Report = Out.Report;
		TheatreNavGeometry::FGatherParams GatherParams(SearchBox, Agent);
		GatherParams.ObbFallbackMaxExtentCm = ReadFloatCVar(TEXT("Theatre.Nav.ObbFallbackMaxExtentCm"), 500.0);
		GatherParams.bIncludeCharacters = ReadIntCVar(TEXT("Theatre.Nav.IncludeCharacters"), 0) != 0;

		FTheatreNavTriSoup Soup;
		if (!TheatreNavGeometry::GatherNavGeometry(World, GatherParams, Soup, Report))
		{
			Fail(TEXT("gather"), Report.Message);
			return;
		}

		TheatreNavRecast::FRecastBuildParams BuildParams(SearchBox, Agent);
		BuildParams.CellSizeCm = ReadFloatCVar(TEXT("Theatre.Nav.CellSizeCm"), 10.0);
		BuildParams.CellHeightCm = ReadFloatCVar(TEXT("Theatre.Nav.CellHeightCm"), 5.0);
		const double CVarSnapXY = ReadFloatCVar(TEXT("Theatre.Nav.SnapExtentXYCm"), -1.0);
		const double CVarSnapZ = ReadFloatCVar(TEXT("Theatre.Nav.SnapExtentZCm"), -1.0);
		Out.SnapXY = CVarSnapXY >= 0.0 ? CVarSnapXY : TheatreNavQuery::DeriveSnapExtentXYCm(Agent.RadiusCm, BuildParams.CellSizeCm);
		Out.SnapZ = CVarSnapZ >= 0.0 ? CVarSnapZ : TheatreNavQuery::DeriveSnapExtentZCm(Agent.MaxClimbCm);
		BuildParams.AnchorSearchRadiusCm = Out.SnapXY;
		BuildParams.SurfaceFuseToleranceCm = ReadFloatCVar(TEXT("Theatre.Nav.SurfaceFuseToleranceCm"), -1.0);
		BuildParams.bCoincidentSurfaceMerge = ReadIntCVar(TEXT("Theatre.Nav.CoincidentSurfaceMerge"), 1) != 0;
		BuildParams.bMarkAnchoredPruning = ReadIntCVar(TEXT("Theatre.Nav.MarkAnchoredPruning"), 1) != 0;
		BuildParams.bMedianFilterWalkableArea = ReadIntCVar(TEXT("Theatre.Nav.MedianFilterWalkableArea"), 1) != 0;
		BuildParams.StartMarkUE = StartMarkUE;
		BuildParams.GoalMarkUE = GoalMarkUE;
		// Doc 89a X4: empty for every build without a traversal (the Recast pass then never reads it).
		BuildParams.ExtraAnchorsUE = Out.ExtraAnchorsUE;

		TheatreNavRecast::FRecastBuild Build;
		if (!TheatreNavRecast::BuildRecastNavData(Soup, BuildParams, Build, Report))
		{
			Fail(TEXT("recast"), Report.Message);
			return;
		}

		if (!TheatreNavDetour::BuildDetourNavMesh(Build, Agent, BuildParams.CellSizeCm, BuildParams.CellHeightCm,
				TheatreNavDetour::DefaultMaxSearchNodes, Out.Handle, Report))
		{
			Fail(TEXT("detour"), Report.Message);
			return;
		}
		Out.TrianglesGathered = Report.TrianglesGathered;
		Out.bOk = true;
	}

	void StitchOnBuiltNavmesh(const FWorldNavmesh& Nav, const TArray<FVector>& MarkLocations, TConstArrayView<FTraversalLeg> Traversals,
		FTraversalStitch& Out, TConstArrayView<bool> StraightLegInto, TConstArrayView<FString> RefusedLegInto, TConstArrayView<FLegApproach> Approaches)
	{
		Out = FTraversalStitch();
		if (!Nav.bOk)
		{
			Out.Message = Nav.FailedStage.IsEmpty() ? FString(TEXT("the navmesh was never built.")) : FString::Printf(TEXT("%s: %s"), *Nav.FailedStage, *Nav.Message);
			return;
		}
		const FTheatreNavMeshHandle& NavHandle = Nav.Handle;
		const double SnapXY = Nav.SnapXY;
		const double SnapZ = Nav.SnapZ;
		const FTheatreBakeReport& Report = Nav.Report;
		Out = StitchRouteWithTraversals(MarkLocations, Traversals,
			[&NavHandle, SnapXY, SnapZ, &Report](const FVector& From, const FVector& To, TArray<FVector>& OutPoints, FString& OutError)
			{
				TheatreNavQuery::FTheatreNavPath Path;
				FTheatreBakeReport LegReport = Report;
				if (!TheatreNavQuery::FindPath(NavHandle, From, To, SnapXY, SnapZ, Path, LegReport))
				{
					OutError = LegReport.Message;
					return false;
				}
				OutPoints = Path.WaypointsUE;
				return true;
			}, StraightLegInto, RefusedLegInto, Approaches);
	}

	void SolveOnBuiltNavmesh(const FWorldNavmesh& Nav, const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double StartYawDeg,
		double TurnRateDegS, double Leg1StartSpeedCmS, FWorldSolveOutput& Out, TConstArrayView<FTraversalLeg> Traversals,
		TConstArrayView<bool> StraightLegInto, TConstArrayView<FString> RefusedLegInto, bool bRouteAutoGaitCarry, TConstArrayView<FLegApproach> Approaches,
		TOptional<double> PacePercent)
	{
		Out = FWorldSolveOutput();
		Out.SearchBox = Nav.SearchBox;
		auto Fail = [&Out](const FString& Stage, const FString& Message)
		{
			Out.bOk = false;
			Out.FailedStage = Stage;
			Out.Message = Message;
		};

		if (!Nav.bOk)
		{
			if (Nav.FailedStage.IsEmpty())
			{
				Fail(TEXT("input"), TEXT("the navmesh was never built."));
			}
			else
			{
				Fail(Nav.FailedStage, Nav.Message);
			}
			return;
		}
		if (Marks.Num() < 2)
		{
			Fail(TEXT("input"), FString::Printf(TEXT("need >= 2 marks (%d marks)."), Marks.Num()));
			return;
		}
		// Mark-anchored pruning kept the walkable islands under START and GOAL; a solve whose START / GOAL moved needs its own build.
		if (!Marks[0].LocationUE.Equals(Nav.StartMarkUE, 0.0) || !Marks.Last().LocationUE.Equals(Nav.GoalMarkUE, 0.0))
		{
			Fail(TEXT("input"), FString::Printf(TEXT("the navmesh was built for START %s / GOAL %s, not this solve's %s / %s - rebuild it."),
				*Nav.StartMarkUE.ToString(), *Nav.GoalMarkUE.ToString(), *Marks[0].LocationUE.ToString(), *Marks.Last().LocationUE.ToString()));
			return;
		}
		Out.TrianglesGathered = Nav.TrianglesGathered;

		const FTheatreNavMeshHandle& NavHandle = Nav.Handle;
		const double SnapXY = Nav.SnapXY;
		const double SnapZ = Nav.SnapZ;
		FTheatreBakeReport Report = Nav.Report;

		TArray<FVector> RawMarkPoints;
		for (const TheatreGenAnimSolver::FMarkInput& M : Marks)
		{
			RawMarkPoints.Add(M.LocationUE);
		}

		TArray<TheatreGenAnimSolver::FTraversalPieceInput> Pieces;
		const bool bAnyStraightLeg = StraightLegInto.Contains(true);
		const bool bAnyRefusedLeg = RefusedLegInto.ContainsByPredicate([](const FString& Why) { return !Why.IsEmpty(); });
		if (Traversals.Num() == 0 && !bAnyStraightLeg && !bAnyRefusedLeg && Approaches.Num() == 0)
		{
			// Every caller without a traversal (or a doc 95 approach point): the plain stitch, unchanged.
			if (!StitchRoute(NavHandle, RawMarkPoints, SnapXY, SnapZ, Out.PathedPoints, Out.MarkWaypointIndex, Report))
			{
				Fail(TEXT("route"), Report.Message);
				return;
			}
		}
		else
		{
			FTraversalStitch Stitch;
			StitchOnBuiltNavmesh(Nav, RawMarkPoints, Traversals, Stitch, StraightLegInto, RefusedLegInto, Approaches);
			Out.TakeOffSnapCm = Stitch.TakeOffSnapCm;
			Out.LandingSnapCm = Stitch.LandingSnapCm;
			Out.Approaches = Stitch.Approaches;
			if (!Stitch.bOk)
			{
				Out.FailedTraversalIndex = Stitch.FailedTraversal;
				Fail(TEXT("route"), Stitch.Message);
				return;
			}
			Out.PathedPoints = MoveTemp(Stitch.Points);
			Out.MarkWaypointIndex = MoveTemp(Stitch.MarkWaypointIndex);
			Pieces = MoveTemp(Stitch.Pieces);
		}

		const TheatreNavCornerRounding::FSettings CornerSettings = TheatreNavCornerRounding::ReadSettings();
		const TArray<float> MaxRadiiCm = TheatreNavCornerRounding::FindMaxWalkableRadii(
			Out.PathedPoints, CornerSettings,
			[&NavHandle, SnapXY, SnapZ](const FVector& A, const FVector& B)
			{
				return TheatreNavQuery::IsSegmentWalkable(NavHandle, A, B, SnapXY, SnapZ);
			});

		// ---- The measured gait table, read ONCE from the driver's static accessors (never a second
		// hardcoded copy — see the accessor's own header comment on TheatreNavDriverComponent.h).
		const int32 StyleIndex = UTheatreNavDriverComponent::GetGaitStyleIndex();
		TheatreGenAnimSolver::FGaitTable GaitTable;
		static const TCHAR* GaitNames[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
		for (int32 G = 0; G < 3; ++G)
		{
			const UTheatreNavDriverComponent::FGaitProfileRow Row = UTheatreNavDriverComponent::GetMeasuredGaitRow(G, StyleIndex);
			GaitTable.Rows[G].Name = GaitNames[G];
			GaitTable.Rows[G].NominalCruiseCmS = Row.NominalCruiseCmS;
			GaitTable.Rows[G].StartAccelCmS2 = Row.StartAccelCmS2;
			GaitTable.Rows[G].StopDecelCmS2 = Row.StopDecelCmS2;
		}
		UTheatreNavDriverComponent::GetGaitBandEdgesCmS(StyleIndex, GaitTable.RunFromCmS, GaitTable.SprintFromCmS);

		Out.GaitStyleIndex = StyleIndex;
		Out.Params.StartYawDeg = StartYawDeg;
		Out.Params.TurnRateDegS = TurnRateDegS;
		Out.Params.Gaits = GaitTable;
		if (PacePercent.IsSet())
		{
			// Doc 129: the take's pace - a per-take copy of the measured table, each cruise scaled and clamped inside its own band. Never
			// x 1.0: without a pace the table above is used untouched.
			Out.StockGaits = GaitTable;
			Out.PacePercent = PacePercent;
			Out.Params.Gaits = TheatreRouteSync::PacedGaitTable(GaitTable, PacePercent.GetValue());
		}
		Out.Params.CornerSettings = CornerSettings;
		Out.Params.Leg1StartSpeedCmS = Leg1StartSpeedCmS;
		Out.Params.TraversalPieces = MoveTemp(Pieces); // empty without traversals: the solve every caller has always had
		Out.Params.bAutoGaitCarriesThroughPass = bRouteAutoGaitCarry; // route-baker/11: Route only (false for GenAnim, byte for byte)
		Out.Params.bTimedLegMayCruiseBelowCarryIn = bRouteAutoGaitCarry; // route-baker/12: Route only, same switch (false for GenAnim)

		Out.MaxWalkableRadiusCm = MaxRadiiCm; // doc 94 S4: kept for the arrive-with re-time; the solve below is unchanged
		Out.Solved = TheatreGenAnimSolver::Solve(Marks, Out.PathedPoints, Out.MarkWaypointIndex, MaxRadiiCm, Out.Params);
		if (!Out.Solved.bOk)
		{
			Fail(TEXT("solve"), Out.Solved.Warnings.Num() > 0 ? Out.Solved.Warnings[0] : FString(TEXT("Solve() returned bOk = false")));
			return;
		}
		Out.bOk = true;
	}

	void SolveOnWorldNavmesh(UWorld* World, const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double StartYawDeg,
		double TurnRateDegS, const FBox& SearchBox, FWorldSolveOutput& Out, bool bRouteAutoGaitCarry, TOptional<double> PacePercent)
	{
		Out = FWorldSolveOutput();
		Out.SearchBox = SearchBox;
		if (!World || Marks.Num() < 2)
		{
			Out.bOk = false;
			Out.FailedStage = TEXT("input");
			Out.Message = FString::Printf(TEXT("need a world and >= 2 marks (world %d, %d marks)."), World ? 1 : 0, Marks.Num());
			return;
		}
		// The same calls with the same inputs in the same order as before the split (agent -> gather -> Recast -> Detour -> stitch ->
		// walkable radii -> gait table -> solve), on a navmesh that lives for this one call: GenAnim's output cannot move.
		FWorldNavmesh Nav;
		BuildWorldNavmesh(World, Marks[0].LocationUE, Marks.Last().LocationUE, SearchBox, Nav);
		SolveOnBuiltNavmesh(Nav, Marks, StartYawDeg, TurnRateDegS, /*Leg1StartSpeedCmS=*/0.0, Out, TConstArrayView<FTraversalLeg>(), TConstArrayView<bool>(),
			TConstArrayView<FString>(), bRouteAutoGaitCarry, TConstArrayView<FLegApproach>(), PacePercent);
	}
}
