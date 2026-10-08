// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreGenAnimSolveWorld.h"

#include "Blocking/TheatreNavCornerRounding.h"
#include "Blocking/TheatreNavDetour.h"
#include "Blocking/TheatreNavGeometry.h"
#include "Blocking/TheatreNavMeshHandle.h"
#include "Blocking/TheatreNavQuery.h"
#include "Blocking/TheatreNavRecast.h"
#include "Blocking/TheatreNavTypes.h"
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

	FBox ComputeSearchBox(const TArray<TheatreGenAnimSolver::FMarkInput>& Marks)
	{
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
		return SearchBox;
	}

	void SolveOnWorldNavmesh(UWorld* World, const TArray<TheatreGenAnimSolver::FMarkInput>& Marks, double StartYawDeg,
		double TurnRateDegS, const FBox& SearchBox, FWorldSolveOutput& Out)
	{
		Out = FWorldSolveOutput();
		Out.SearchBox = SearchBox;
		auto Fail = [&Out](const TCHAR* Stage, const FString& Message)
		{
			Out.bOk = false;
			Out.FailedStage = Stage;
			Out.Message = Message;
		};

		if (!World || Marks.Num() < 2)
		{
			Fail(TEXT("input"), FString::Printf(TEXT("need a world and >= 2 marks (world %d, %d marks)."), World ? 1 : 0, Marks.Num()));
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

		FTheatreBakeReport Report;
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
		const double SnapXY = CVarSnapXY >= 0.0 ? CVarSnapXY : TheatreNavQuery::DeriveSnapExtentXYCm(Agent.RadiusCm, BuildParams.CellSizeCm);
		const double SnapZ = CVarSnapZ >= 0.0 ? CVarSnapZ : TheatreNavQuery::DeriveSnapExtentZCm(Agent.MaxClimbCm);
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
			Fail(TEXT("recast"), Report.Message);
			return;
		}

		FTheatreNavMeshHandle NavHandle;
		if (!TheatreNavDetour::BuildDetourNavMesh(Build, Agent, BuildParams.CellSizeCm, BuildParams.CellHeightCm,
				TheatreNavDetour::DefaultMaxSearchNodes, NavHandle, Report))
		{
			Fail(TEXT("detour"), Report.Message);
			return;
		}
		Out.TrianglesGathered = Report.TrianglesGathered;

		TArray<FVector> RawMarkPoints;
		for (const TheatreGenAnimSolver::FMarkInput& M : Marks)
		{
			RawMarkPoints.Add(M.LocationUE);
		}

		if (!StitchRoute(NavHandle, RawMarkPoints, SnapXY, SnapZ, Out.PathedPoints, Out.MarkWaypointIndex, Report))
		{
			Fail(TEXT("route"), Report.Message);
			return;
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
		Out.Params.CornerSettings = CornerSettings;

		Out.Solved = TheatreGenAnimSolver::Solve(Marks, Out.PathedPoints, Out.MarkWaypointIndex, MaxRadiiCm, Out.Params);
		if (!Out.Solved.bOk)
		{
			Fail(TEXT("solve"), Out.Solved.Warnings.Num() > 0 ? Out.Solved.Warnings[0] : FString(TEXT("Solve() returned bOk = false")));
			return;
		}
		Out.bOk = true;
	}
}
