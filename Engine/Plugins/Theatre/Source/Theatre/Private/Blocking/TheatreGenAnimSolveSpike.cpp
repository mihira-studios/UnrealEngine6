// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// Theatre.GenAnim.SolveSpike — Phase D world-facing wrapper (doc 53 S11 / doc 51 rulings).
//
// Thin on purpose: everything CVar-shaped or navmesh-shaped lives here; everything else is
// TheatreGenAnimSolver::Solve(), which is pure and knows about neither. This file's job is exactly
// three things:
//   1. Parse the console line into marks.
//   2. Bake ONE navmesh over the union of every mark (same bake shape as TheatreNavGroup::RunNavGroupSolve
//      and TheatreNavHarness::RunNavProbe — Theatre.Nav.Agent*/XYMarginCm/CellSizeCm/etc.), then path
//      mark-to-mark and stitch exactly as TheatreNavGroup::SolveAgentRoute stitches its own legs (that
//      function is a file-local static in TheatreNavGroup.cpp and cannot be called from here — duplicated
//      rather than exported, same tradeoff TheatreNavHarness/TheatreNavGroup already make for
//      ResolveAgentParams).
//   3. Hand the stitched polyline, the measured gait table (read once from
//      UTheatreNavDriverComponent's static accessors), and Theatre.Nav.Corner.* to the pure solver, then
//      log the result and — for a PASS-only route — print a ready-to-paste RecordPathSpike line so a run
//      can be compared predicted-vs-driven without hand transcription.
// =====================================================================================

#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreNavCornerRounding.h"
#include "Blocking/TheatreNavDetour.h"
#include "Blocking/TheatreNavGeometry.h"
#include "Blocking/TheatreNavMeshHandle.h"
#include "Blocking/TheatreNavQuery.h"
#include "Blocking/TheatreNavRecast.h"
#include "Blocking/TheatreNavTypes.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimSolve, Log, All);

namespace TheatreGenAnimSolveSpike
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

		/** Mirrors TheatreNavGroup.cpp's Private::ResolveAgentParams (and TheatreNavHarness's own copy)
		 *  exactly — the same duplication tradeoff both of those already accept, documented there: the
		 *  CVar objects it reads are file-local, and widening their visibility for one shared helper is
		 *  not worth it. */
		TOptional<FTheatreNavAgentParams> ResolveAgentParams()
		{
			const FTheatreNavAgentParams Params(
				ReadFloatCVar(TEXT("Theatre.Nav.AgentRadiusCm"), 0.0),
				ReadFloatCVar(TEXT("Theatre.Nav.AgentHeightCm"), 0.0),
				ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxClimbCm"), -1.0),
				ReadFloatCVar(TEXT("Theatre.Nav.AgentMaxSlopeDeg"), -1.0),
				/*bMeasured=*/false);
			if (!Params.IsValid())
			{
				UE_LOG(LogTheatreGenAnimSolve, Error,
					TEXT("Theatre.GenAnim.SolveSpike: agent dimensions are not set. %s  Set Theatre.Nav.AgentRadiusCm / ")
					TEXT("AgentHeightCm / AgentMaxClimbCm / AgentMaxSlopeDeg first."),
					*Params.DescribeInvalid());
				return TOptional<FTheatreNavAgentParams>();
			}
			return Params;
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

		FString FormatFrame(double InSeconds, int32 InStartFrame, double InFps)
		{
			const int32 Frame = InStartFrame + FMath::RoundToInt(InSeconds * InFps);
			return FString::Printf(TEXT("%.3fs (frame %d)"), InSeconds, Frame);
		}
	}

	static void RunSolveSpike(const TArray<FString>& Args)
	{
		if (Args.Num() < 6)
		{
			UE_LOG(LogTheatreGenAnimSolve, Warning,
				TEXT("Usage: Theatre.GenAnim.SolveSpike startFrame fps  x0 y0 z0 yaw0  | x y z hold travel(-1=blank) gait(auto|walk|run|sprint) turn  [| x y z hold travel gait turn ...]\n")
				TEXT("  Paths each leg on the CURRENT world's navmesh (bakes ONE navmesh over the union of every mark,\n")
				TEXT("  Theatre.Nav.Agent*/XYMarginCm/etc.), then solves timing/gait/corner-rounding and logs the full result."));
			return;
		}

		int32 ArgI = 0;
		const int32 StartFrame = FCString::Atoi(*Args[ArgI++]);
		const double Fps = FCString::Atod(*Args[ArgI++]);
		if (Fps <= 0.0)
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("Theatre.GenAnim.SolveSpike: fps must be > 0."));
			return;
		}
		if (Args.Num() < ArgI + 4)
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("Theatre.GenAnim.SolveSpike: missing START (x0 y0 z0 yaw0)."));
			return;
		}

		TArray<TheatreGenAnimSolver::FMarkInput> Marks;
		{
			TheatreGenAnimSolver::FMarkInput Start;
			Start.LocationUE = FVector(FCString::Atod(*Args[ArgI]), FCString::Atod(*Args[ArgI + 1]), FCString::Atod(*Args[ArgI + 2]));
			Marks.Add(Start);
		}
		const double StartYawDeg = FCString::Atod(*Args[ArgI + 3]);
		ArgI += 4;

		while (ArgI < Args.Num())
		{
			if (Args[ArgI] != TEXT("|"))
			{
				UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("Theatre.GenAnim.SolveSpike: expected '|' before mark %d, got '%s'."),
					Marks.Num(), *Args[ArgI]);
				return;
			}
			++ArgI;
			if (ArgI + 7 > Args.Num())
			{
				UE_LOG(LogTheatreGenAnimSolve, Error,
					TEXT("Theatre.GenAnim.SolveSpike: mark %d needs 7 tokens (x y z hold travel gait turn), only %d remain."),
					Marks.Num(), Args.Num() - ArgI);
				return;
			}
			TheatreGenAnimSolver::FMarkInput M;
			M.LocationUE = FVector(FCString::Atod(*Args[ArgI]), FCString::Atod(*Args[ArgI + 1]), FCString::Atod(*Args[ArgI + 2]));
			M.HoldSeconds = FCString::Atod(*Args[ArgI + 3]);
			M.TravelSeconds = FCString::Atod(*Args[ArgI + 4]);
			M.GaitName = Args[ArgI + 5];
			M.TurnDeltaDeg = FCString::Atod(*Args[ArgI + 6]);
			Marks.Add(M);
			ArgI += 7;
		}

		if (Marks.Num() < 2)
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("Theatre.GenAnim.SolveSpike: need START plus at least one more mark (the GOAL)."));
			return;
		}

		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World)
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("Theatre.GenAnim.SolveSpike: no editor world."));
			return;
		}

		const TOptional<FTheatreNavAgentParams> Agent = ResolveAgentParams();
		if (!Agent.IsSet())
		{
			return;
		}

		// ---- ONE bake over the union of every mark — same shape as RunNavGroupSolve's union box.
		const double XYMargin = ReadFloatCVar(TEXT("Theatre.Nav.XYMarginCm"), 500.0);
		FBox SearchBox(ForceInit);
		for (const TheatreGenAnimSolver::FMarkInput& M : Marks)
		{
			SearchBox += M.LocationUE;
		}
		SearchBox.Min.X -= XYMargin; SearchBox.Min.Y -= XYMargin;
		SearchBox.Max.X += XYMargin; SearchBox.Max.Y += XYMargin;
		SearchBox.Min.Z -= ReadFloatCVar(TEXT("Theatre.Nav.ZBelowCm"), 500.0);
		SearchBox.Max.Z += ReadFloatCVar(TEXT("Theatre.Nav.ZAboveCm"), 500.0);

		UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("=== SolveSpike BEGIN %d marks, box=%s ==="), Marks.Num(), *SearchBox.ToString());

		FTheatreBakeReport Report;
		TheatreNavGeometry::FGatherParams GatherParams(SearchBox, Agent.GetValue());
		GatherParams.ObbFallbackMaxExtentCm = ReadFloatCVar(TEXT("Theatre.Nav.ObbFallbackMaxExtentCm"), 500.0);
		GatherParams.bIncludeCharacters = ReadIntCVar(TEXT("Theatre.Nav.IncludeCharacters"), 0) != 0;

		FTheatreNavTriSoup Soup;
		if (!TheatreNavGeometry::GatherNavGeometry(World, GatherParams, Soup, Report))
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("=== SolveSpike FAILED (gather): %s ==="), *Report.Message);
			return;
		}

		TheatreNavRecast::FRecastBuildParams BuildParams(SearchBox, Agent.GetValue());
		BuildParams.CellSizeCm = ReadFloatCVar(TEXT("Theatre.Nav.CellSizeCm"), 10.0);
		BuildParams.CellHeightCm = ReadFloatCVar(TEXT("Theatre.Nav.CellHeightCm"), 5.0);
		const double CVarSnapXY = ReadFloatCVar(TEXT("Theatre.Nav.SnapExtentXYCm"), -1.0);
		const double CVarSnapZ = ReadFloatCVar(TEXT("Theatre.Nav.SnapExtentZCm"), -1.0);
		const double SnapXY = CVarSnapXY >= 0.0 ? CVarSnapXY : TheatreNavQuery::DeriveSnapExtentXYCm(Agent->RadiusCm, BuildParams.CellSizeCm);
		const double SnapZ = CVarSnapZ >= 0.0 ? CVarSnapZ : TheatreNavQuery::DeriveSnapExtentZCm(Agent->MaxClimbCm);
		BuildParams.AnchorSearchRadiusCm = SnapXY;
		BuildParams.SurfaceFuseToleranceCm = ReadFloatCVar(TEXT("Theatre.Nav.SurfaceFuseToleranceCm"), -1.0);
		BuildParams.bCoincidentSurfaceMerge = ReadIntCVar(TEXT("Theatre.Nav.CoincidentSurfaceMerge"), 1) != 0;
		BuildParams.bMarkAnchoredPruning = ReadIntCVar(TEXT("Theatre.Nav.MarkAnchoredPruning"), 1) != 0;
		BuildParams.bMedianFilterWalkableArea = ReadIntCVar(TEXT("Theatre.Nav.MedianFilterWalkableArea"), 1) != 0;
		BuildParams.StartMarkUE = Marks[0].LocationUE;
		BuildParams.GoalMarkUE = Marks.Last().LocationUE;

		TheatreNavRecast::FRecastBuild Build;
		if (!TheatreNavRecast::BuildRecastNavData(Soup, BuildParams, Build, Report))
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("=== SolveSpike FAILED (recast): %s ==="), *Report.Message);
			return;
		}

		FTheatreNavMeshHandle NavHandle;
		if (!TheatreNavDetour::BuildDetourNavMesh(Build, Agent.GetValue(), BuildParams.CellSizeCm, BuildParams.CellHeightCm,
				TheatreNavDetour::DefaultMaxSearchNodes, NavHandle, Report))
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("=== SolveSpike FAILED (detour): %s ==="), *Report.Message);
			return;
		}

		TArray<FVector> RawMarkPoints;
		for (const TheatreGenAnimSolver::FMarkInput& M : Marks)
		{
			RawMarkPoints.Add(M.LocationUE);
		}

		TArray<FVector> PathedPoints;
		TArray<int32> MarkWaypointIndex;
		if (!StitchRoute(NavHandle, RawMarkPoints, SnapXY, SnapZ, PathedPoints, MarkWaypointIndex, Report))
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("=== SolveSpike FAILED (route): %s ==="), *Report.Message);
			return;
		}

		const TheatreNavCornerRounding::FSettings CornerSettings = TheatreNavCornerRounding::ReadSettings();
		const TArray<float> MaxRadiiCm = TheatreNavCornerRounding::FindMaxWalkableRadii(
			PathedPoints, CornerSettings,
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

		TheatreGenAnimSolver::FSolveParams Params;
		Params.StartYawDeg = StartYawDeg;
		Params.TurnRateDegS = GetDefault<UTheatreNavDriverComponent>()->StandingTurnRateDegS;
		Params.Gaits = GaitTable;
		Params.CornerSettings = CornerSettings;

		UE_LOG(LogTheatreGenAnimSolve, Log,
			TEXT("  navmesh: %d tris, %d driven waypoints; gait table style %d (0 Neutral, 1 Relaxed): ")
			TEXT("walk %.0f/%.0f/%.0f  run %.0f/%.0f/%.0f  sprint %.0f/%.0f/%.0f cm/s|cm/s^2|cm/s^2, bands %.0f/%.0f"),
			Report.TrianglesGathered, PathedPoints.Num(), StyleIndex,
			GaitTable.Rows[0].NominalCruiseCmS, GaitTable.Rows[0].StartAccelCmS2, GaitTable.Rows[0].StopDecelCmS2,
			GaitTable.Rows[1].NominalCruiseCmS, GaitTable.Rows[1].StartAccelCmS2, GaitTable.Rows[1].StopDecelCmS2,
			GaitTable.Rows[2].NominalCruiseCmS, GaitTable.Rows[2].StartAccelCmS2, GaitTable.Rows[2].StopDecelCmS2,
			GaitTable.RunFromCmS, GaitTable.SprintFromCmS);

		const TheatreGenAnimSolver::FSolveResult Solved = TheatreGenAnimSolver::Solve(
			Marks, PathedPoints, MarkWaypointIndex, MaxRadiiCm, Params);

		if (!Solved.bOk)
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("=== SolveSpike FAILED (solve): ==="));
			for (const FString& W : Solved.Warnings)
			{
				UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("  %s"), *W);
			}
			return;
		}

		bool bAllPass = true;
		for (int32 I = 1; I + 1 < Solved.Marks.Num(); ++I)
		{
			if (Solved.Marks[I].Kind == TheatreGenAnimSolver::EMarkKind::Stop)
			{
				bAllPass = false;
			}
		}

		UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("  --- LEGS ---"));
		for (int32 I = 1; I < Solved.Legs.Num(); ++I)
		{
			const TheatreGenAnimSolver::FLegResult& Leg = Solved.Legs[I];
			UE_LOG(LogTheatreGenAnimSolve, Log,
				TEXT("  leg %d->%d: %.0fcm straight / %.0fcm rounded, gait %s(%d)%s, cruise %.0f cm/s (v0 %.0f -> v1 %.0f), ")
				TEXT("travel %.3fs%s, radius fixed point: %d pass(es)%s"),
				Leg.FromMarkIndex, Leg.ToMarkIndex, Leg.StraightLengthCm, Leg.RoundedLengthCm,
				*Params.Gaits.Rows[Leg.GaitIndex].Name, Leg.GaitIndex, Leg.bGaitWasAuto ? TEXT(" (auto)") : TEXT(" (explicit)"),
				Leg.CruiseCmS, Leg.StartSpeedCmS, Leg.EndSpeedCmS, Leg.TravelSecondsSolved,
				Leg.bAuthoredTravel ? TEXT(" (authored)") : TEXT(" (blank/natural)"),
				Leg.RadiusFixedPointPasses, Leg.bRadiusFixedPointConverged ? TEXT("") : TEXT(" NOT CONVERGED"));
			for (const FString& W : Leg.Warnings)
			{
				UE_LOG(LogTheatreGenAnimSolve, Warning, TEXT("    WARN: %s"), *W);
			}
		}

		UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("  --- MARKS ---"));
		for (int32 I = 0; I < Solved.Marks.Num(); ++I)
		{
			const TheatreGenAnimSolver::FMarkResult& Mark = Solved.Marks[I];
			UE_LOG(LogTheatreGenAnimSolve, Log,
				TEXT("  [%d] %s %s  arrive %s  leave %s  hold %.2fs  turn %.1fdeg (%.2fs)"),
				I, TheatreGenAnimSolver::LexToString(Mark.Kind), *Mark.LocationUE.ToString(),
				*FormatFrame(Mark.ArrivalTimeSec, StartFrame, Fps), *FormatFrame(Mark.DepartureTimeSec, StartFrame, Fps),
				Mark.HoldSeconds, Mark.TurnDeltaDeg, Mark.TurnDurationSec);
		}
		UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("  START facing: arrival %.1fdeg, departure %.1fdeg"),
			Solved.Marks[0].FacingYawAtArrivalDeg, Solved.Marks[0].FacingYawAtDepartureDeg);

		if (Solved.Warnings.Num() > 0)
		{
			UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("  --- WARNINGS / CORNER LOG ---"));
			for (const FString& W : Solved.Warnings)
			{
				UE_LOG(LogTheatreGenAnimSolve, Warning, TEXT("  %s"), *W);
			}
		}

		if (bAllPass)
		{
			// RecordPathSpike takes the RAW marks (it rounds corners itself, from cruise speeds) — never
			// the solver's already-rounded DrivenPoints, which would be rounded a second time.
			const double TotalSec = Solved.Marks.Last().DepartureTimeSec;
			const double RecordSeconds = FMath::CeilToDouble(TotalSec + 2.0); // margin for the settle glide
			FString Line = FString::Printf(TEXT("Theatre.GenAnim.RecordPathSpike %.1f 60"), RecordSeconds);
			for (int32 I = 0; I < Marks.Num(); ++I)
			{
				Line += FString::Printf(TEXT(" %.1f %.1f %.1f"), Marks[I].LocationUE.X, Marks[I].LocationUE.Y, Marks[I].LocationUE.Z);
				if (I > 0)
				{
					Line += FString::Printf(TEXT(" %.1f"), Solved.Legs[I].CruiseCmS);
				}
			}
			UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("  --- PASTE TO COMPARE PREDICTED VS DRIVEN ---"));
			UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("  %s"), *Line);
		}
		else
		{
			UE_LOG(LogTheatreGenAnimSolve, Log,
				TEXT("  (route has a STOP mark — RecordPathSpike has no hold/turn support, so no paste-back line is offered.)"));
		}

		UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("=== SolveSpike END take length %.3fs ==="), Solved.Marks.Last().DepartureTimeSec);
	}

	static FAutoConsoleCommand GSolveSpikeCmd(
		TEXT("Theatre.GenAnim.SolveSpike"),
		TEXT("Phase D (doc 53 S11). Paths marks on the current world's navmesh and solves the take's timing/gait/corner ")
			 TEXT("schedule. Usage: Theatre.GenAnim.SolveSpike startFrame fps  x0 y0 z0 yaw0  | x y z hold travel(-1=blank) gait turn  [...]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunSolveSpike));
}
