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
//
// Steps 2-3 now live in TheatreGenAnimSolveWorld (OD6, shared with the production baker so both run the
// SAME bake, stitch and CVar reads); this file keeps the parsing and the logging, line for line.
// =====================================================================================

#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimSolve, Log, All);

namespace TheatreGenAnimSolveSpike
{
	namespace
	{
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

		// ---- ONE bake over the union of every mark, the per-leg stitch and the solve: TheatreGenAnimSolveWorld (OD6).
		const FBox SearchBox = TheatreGenAnimSolveWorld::ComputeSearchBox(Marks);
		const double TurnRateDegS = GetDefault<UTheatreNavDriverComponent>()->StandingTurnRateDegS;

		TheatreGenAnimSolveWorld::FWorldSolveOutput WorldSolve;
		TheatreGenAnimSolveWorld::SolveOnWorldNavmesh(World, Marks, StartYawDeg, TurnRateDegS, SearchBox, WorldSolve);
		if (WorldSolve.FailedStage == TEXT("agent"))
		{
			UE_LOG(LogTheatreGenAnimSolve, Error,
				TEXT("Theatre.GenAnim.SolveSpike: agent dimensions are not set. %s  Set Theatre.Nav.AgentRadiusCm / ")
				TEXT("AgentHeightCm / AgentMaxClimbCm / AgentMaxSlopeDeg first."),
				*WorldSolve.Message);
			return;
		}

		UE_LOG(LogTheatreGenAnimSolve, Log, TEXT("=== SolveSpike BEGIN %d marks, box=%s ==="), Marks.Num(), *SearchBox.ToString());

		if (!WorldSolve.bOk && WorldSolve.FailedStage != TEXT("solve"))
		{
			UE_LOG(LogTheatreGenAnimSolve, Error, TEXT("=== SolveSpike FAILED (%s): %s ==="), *WorldSolve.FailedStage, *WorldSolve.Message);
			return;
		}

		const TheatreGenAnimSolver::FSolveParams& Params = WorldSolve.Params;
		const TheatreGenAnimSolver::FGaitTable& GaitTable = Params.Gaits;
		UE_LOG(LogTheatreGenAnimSolve, Log,
			TEXT("  navmesh: %d tris, %d driven waypoints; gait table style %d (0 Neutral, 1 Relaxed): ")
			TEXT("walk %.0f/%.0f/%.0f  run %.0f/%.0f/%.0f  sprint %.0f/%.0f/%.0f cm/s|cm/s^2|cm/s^2, bands %.0f/%.0f"),
			WorldSolve.TrianglesGathered, WorldSolve.PathedPoints.Num(), WorldSolve.GaitStyleIndex,
			GaitTable.Rows[0].NominalCruiseCmS, GaitTable.Rows[0].StartAccelCmS2, GaitTable.Rows[0].StopDecelCmS2,
			GaitTable.Rows[1].NominalCruiseCmS, GaitTable.Rows[1].StartAccelCmS2, GaitTable.Rows[1].StopDecelCmS2,
			GaitTable.Rows[2].NominalCruiseCmS, GaitTable.Rows[2].StartAccelCmS2, GaitTable.Rows[2].StopDecelCmS2,
			GaitTable.RunFromCmS, GaitTable.SprintFromCmS);

		const TheatreGenAnimSolver::FSolveResult& Solved = WorldSolve.Solved;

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
			// 72 Hz = k 3 x 24 fps, the ratified bake rate (doc 51 D16(11)); 60 is not a multiple of 24.
			FString Line = FString::Printf(TEXT("Theatre.GenAnim.RecordPathSpike %.1f 72"), RecordSeconds);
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
