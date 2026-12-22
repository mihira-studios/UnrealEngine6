// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteInStride.h"

#include "Blocking/TheatreGenAnimSolver.h"

namespace TheatreRouteInStride
{
	double SnapStartSeconds(TOptional<double> InAuthoredSeconds, double InStepSeconds)
	{
		if (!InAuthoredSeconds.IsSet() || !FMath::IsFinite(*InAuthoredSeconds) || *InAuthoredSeconds >= 0.0)
		{
			return 0.0;
		}
		const double Clamped = FMath::Max(*InAuthoredSeconds, -GMaxPreShotSeconds);
		if (!(InStepSeconds > 0.0))
		{
			return Clamped;
		}
		const double Snapped = FMath::RoundToDouble(Clamped / InStepSeconds) * InStepSeconds;
		return Snapped < 0.0 ? Snapped : 0.0;
	}

	int32 DepartStep(double InStartSeconds, double InStepSeconds)
	{
		if (!(InStepSeconds > 0.0) || !(InStartSeconds < 0.0))
		{
			return 0;
		}
		return FMath::Min(0, FMath::RoundToInt32(InStartSeconds / InStepSeconds));
	}

	FString CheckPreShotSolve(const TheatreGenAnimSolver::FSolveResult& InSolve, const TArray<FString>& InMarkNames)
	{
		if (InSolve.Marks.Num() < 2 || !(InSolve.Marks[0].DepartureTimeSec < 0.0))
		{
			return FString();
		}
		auto Name = [&InMarkNames](int32 I) { return InMarkNames.IsValidIndex(I) ? InMarkNames[I] : FString::Printf(TEXT("mark %d"), I); };
		// A tolerance of a microsecond: an arrival planned exactly on the first frame is fine.
		constexpr double Eps = 1e-6;
		for (const TheatreGenAnimSolver::FTraversalPieceResult& P : InSolve.TraversalPieces)
		{
			if (P.TakeOffTimeSec < -Eps)
			{
				return FString::Printf(TEXT("%s: the character would take off for the traversal into %s at %.2f s, before the shot's first frame - a pre-shot start may only walk. Leave START later (startSeconds %.2f s now) or move the traversal."),
					GCodePastMark, *Name(P.ToMarkIndex), P.TakeOffTimeSec, InSolve.Marks[0].DepartureTimeSec);
			}
		}
		const double FirstArrive = InSolve.Marks[1].ArrivalTimeSec;
		if (FirstArrive < -Eps)
		{
			return FString::Printf(TEXT("%s: leaving START at %.2f s the character would reach %s at %.2f s, before the shot's first frame - the pre-shot start may only cover the walk out of START. Leave START later (at most %.2f s before the shot)."),
				GCodePastMark, InSolve.Marks[0].DepartureTimeSec, *Name(1), FirstArrive, FMath::Max(0.0, FirstArrive - InSolve.Marks[0].DepartureTimeSec));
		}
		return FString();
	}

	double ArrivalTurnLeadSeconds(double InTurnSeconds, double InLegSeconds)
	{
		if (!(InTurnSeconds > 0.0) || !(InLegSeconds > 0.0))
		{
			return 0.0;
		}
		return FMath::Min(InTurnSeconds, InLegSeconds);
	}

	double ArrivalTurnOffsetDeg(double InTotalTurnDeg, double InTurnSeconds, double InLeadSeconds, double InSecondsIntoWindow)
	{
		if (!(InTurnSeconds > 0.0) || !(InLeadSeconds > 0.0))
		{
			return 0.0;
		}
		const double T = FMath::Clamp(InSecondsIntoWindow, 0.0, FMath::Min(InLeadSeconds, InTurnSeconds));
		return InTotalTurnDeg * T / InTurnSeconds;
	}

	double GaitBandTopCmS(const TheatreGenAnimSolver::FGaitTable& InGaits, int32 InGaitIndex)
	{
		switch (InGaitIndex)
		{
		case 0: return InGaits.RunFromCmS;
		case 1: return InGaits.SprintFromCmS;
		case 2: return InGaits.Rows[2].NominalCruiseCmS * GSprintTopOverNominal;
		default: return 0.0;
		}
	}

	TOptional<FString> DescribeInfeasibleLeg(int32 InLegIndex, const FString& InFromName, const FString& InToName,
		const TheatreGenAnimSolver::FLegResult& InLeg, const TheatreGenAnimSolver::FGaitTable& InGaits)
	{
		if (!InLeg.bGaitExplicit || InLeg.GaitIndex < 0 || InLeg.GaitIndex > 2)
		{
			return TOptional<FString>();
		}
		const double Top = GaitBandTopCmS(InGaits, InLeg.GaitIndex);
		if (!(Top > 0.0) || !(InLeg.CruiseCmS > Top * GInfeasibleOverBandFactor))
		{
			return TOptional<FString>();
		}
		static const TCHAR* Names[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
		return FString::Printf(TEXT("leg %d (%s -> %s) needs ~%.1f m/s; a %s tops out at ~%.1f m/s - add a pre-shot start, turn on arrival, or change the gait"),
			InLegIndex, *InFromName, *InToName, InLeg.CruiseCmS / 100.0, Names[InLeg.GaitIndex], Top / 100.0);
	}
}
