// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavCornerRounding.h"

#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarCornerRound(
	TEXT("Theatre.Nav.Corner.Round"), 1,
	TEXT("1 = round pass-through path corners into arcs (doc 51 D13; stop marks stay sharp). 0 = raw polyline "
		 "corners, taken as a one-tick direction snap."));

static TAutoConsoleVariable<float> CVarCornerMinRadiusCm(
	TEXT("Theatre.Nav.Corner.MinRadiusCm"), 50.0f,
	TEXT("Smallest corner radius the rounding asks for (cm), whatever the speed. The navmesh and leg length "
		 "can still force a smaller one."));

namespace TheatreNavCornerRounding
{
	namespace
	{
		double Cross2D(const FVector& A, const FVector& B)
		{
			return A.X * B.Y - A.Y * B.X;
		}

		/** Turn angle (radians, 0..PI) at vertex I, with the leg directions. False on a degenerate leg. */
		bool TurnAt(TConstArrayView<FVector> P, int32 I, FVector& OutIn, FVector& OutOut, double& OutTurnRad)
		{
			OutIn = FVector(P[I] - P[I - 1]).GetSafeNormal2D();
			OutOut = FVector(P[I + 1] - P[I]).GetSafeNormal2D();
			if (OutIn.IsNearlyZero() || OutOut.IsNearlyZero())
			{
				return false;
			}
			OutTurnRad = FMath::Acos(FMath::Clamp(FVector::DotProduct(OutIn, OutOut), -1.0, 1.0));
			return true;
		}
	}

	FSettings ReadSettings()
	{
		FSettings S;
		S.bEnabled = CVarCornerRound.GetValueOnGameThread() != 0;
		S.MinRadiusCm = FMath::Max(1.0f, CVarCornerMinRadiusCm.GetValueOnGameThread());
		// Owned by the driver (its curvature cap uses the same number) - read by name, not duplicated.
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("Theatre.Nav.Corner.LatAccelCmS2")))
		{
			S.LatAccelCmS2 = FMath::Max(1.0f, Var->GetFloat());
		}
		return S;
	}

	float GeometricMaxRadiusCm(TConstArrayView<FVector> P, int32 I, const FSettings& Settings)
	{
		if (I <= 0 || I >= P.Num() - 1)
		{
			return 0.0f;
		}
		FVector In, Out;
		double Turn = 0.0;
		if (!TurnAt(P, I, In, Out, Turn) || FMath::RadiansToDegrees(Turn) < Settings.MinTurnDeg)
		{
			return 0.0f;
		}
		// Half of each leg, so the fillets at both ends of one leg can never overlap.
		const double HalfLeg = 0.5 * FMath::Min(FVector::Dist2D(P[I - 1], P[I]), FVector::Dist2D(P[I], P[I + 1]));
		return static_cast<float>(HalfLeg / FMath::Tan(0.5 * Turn));
	}

	bool BuildFillet(TConstArrayView<FVector> P, int32 I, float RadiusCm, const FSettings& Settings, TArray<FVector>& OutArc)
	{
		OutArc.Reset();
		if (I <= 0 || I >= P.Num() - 1 || RadiusCm < 1.0f)
		{
			return false;
		}
		FVector In, Out;
		double Turn = 0.0;
		if (!TurnAt(P, I, In, Out, Turn) || FMath::RadiansToDegrees(Turn) < Settings.MinTurnDeg)
		{
			return false;
		}

		const double R = RadiusCm;
		const double Tangent = R * FMath::Tan(0.5 * Turn);
		const FVector& B = P[I];
		const FVector T1 = B - In * Tangent;
		const FVector T2 = B + Out * Tangent;

		// Centre on the inside bisector, R / cos(turn/2) from the vertex.
		const FVector Bisector = FVector(Out - In).GetSafeNormal2D();
		if (Bisector.IsNearlyZero())
		{
			return false; // a full reversal - no fillet exists
		}
		const FVector Centre2D = B + Bisector * (R / FMath::Cos(0.5 * Turn));
		const double Sign = Cross2D(In, Out) >= 0.0 ? 1.0 : -1.0;

		const double ArcLen = R * Turn;
		const int32 Steps = FMath::Max(2, FMath::CeilToInt(FMath::Max(
			ArcLen / FMath::Max(1.0f, Settings.SampleSpacingCm),
			FMath::RadiansToDegrees(Turn) / FMath::Max(1.0f, Settings.MaxSampleStepDeg))));

		const double A0 = FMath::Atan2(T1.Y - Centre2D.Y, T1.X - Centre2D.X);
		OutArc.Reserve(Steps + 1);
		for (int32 K = 0; K <= Steps; ++K)
		{
			const double Alpha = static_cast<double>(K) / Steps;
			const double A = A0 + Sign * Turn * Alpha;
			// Z interpolated tangent to tangent: the navmesh here is flat or gently sloped, and the driver
			// traces ground under the feet every tick anyway.
			OutArc.Add(FVector(Centre2D.X + R * FMath::Cos(A), Centre2D.Y + R * FMath::Sin(A), FMath::Lerp(T1.Z, T2.Z, Alpha)));
		}
		// Exact tangent points at both ends - the legs must meet the arc without a kink.
		OutArc[0] = T1;
		OutArc.Last() = T2;
		return true;
	}

	TArray<float> FindMaxWalkableRadii(TConstArrayView<FVector> P, const FSettings& Settings,
		TFunctionRef<bool(const FVector&, const FVector&)> IsWalkable)
	{
		TArray<float> Radii;
		Radii.Init(0.0f, P.Num());
		TArray<FVector> Arc;
		for (int32 I = 1; I + 1 < P.Num(); ++I)
		{
			float R = GeometricMaxRadiusCm(P, I, Settings);
			const float Floor = 0.25f * Settings.MinRadiusCm;
			while (R >= Floor)
			{
				bool bClear = BuildFillet(P, I, R, Settings, Arc);
				for (int32 K = 1; bClear && K < Arc.Num(); ++K)
				{
					bClear = IsWalkable(Arc[K - 1], Arc[K]);
				}
				if (bClear)
				{
					Radii[I] = R;
					break;
				}
				R *= 0.7f;
			}
		}
		return Radii;
	}

	void RoundCorners(TArray<FVector>& InOutPoints, TArray<FTheatreNavAction>* InOutActions,
		TConstArrayView<float> MaxRadiiCm, float CruiseCmS, const FSettings& Settings, TArray<FString>& OutLog,
		TConstArrayView<float> CruisePerVertexCmS, TArray<int32>* OutSourceIndex)
	{
		if (OutSourceIndex)
		{
			OutSourceIndex->Reset();
			for (int32 I = 0; I < InOutPoints.Num(); ++I)
			{
				OutSourceIndex->Add(I); // identity until something is actually rounded
			}
		}
		if (!Settings.bEnabled || InOutPoints.Num() < 3)
		{
			return;
		}
		if (InOutActions && InOutActions->Num() != InOutPoints.Num())
		{
			OutLog.Add(FString::Printf(TEXT("corner rounding SKIPPED: %d actions for %d points (F6 pairing broken upstream)"),
				InOutActions->Num(), InOutPoints.Num()));
			return;
		}
		const bool bHaveMax = MaxRadiiCm.Num() == InOutPoints.Num();
		if (!bHaveMax && MaxRadiiCm.Num() > 0)
		{
			OutLog.Add(FString::Printf(TEXT("corner rounding SKIPPED: %d max radii for %d points (path changed after the solve)"),
				MaxRadiiCm.Num(), InOutPoints.Num()));
			return;
		}

		const bool bPerVertexSpeed = CruisePerVertexCmS.Num() == InOutPoints.Num();

		// Built from the ORIGINAL points throughout, so every fillet sees the legs as authored/solved.
		const TArray<FVector> Src = InOutPoints;
		TArray<FVector> OutPoints;
		TArray<FTheatreNavAction> OutActions;
		TArray<int32> OutSource;
		OutPoints.Add(Src[0]);
		OutSource.Add(0);
		if (InOutActions)
		{
			OutActions.Add((*InOutActions)[0]);
		}

		TArray<FVector> Arc;
		for (int32 I = 1; I + 1 < Src.Num(); ++I)
		{
			const bool bStop = InOutActions && !(*InOutActions)[I].IsNoOp();
			const float Speed = bPerVertexSpeed ? CruisePerVertexCmS[I] : CruiseCmS;
			const float Wanted = FMath::Max(Settings.MinRadiusCm, Speed * Speed / Settings.LatAccelCmS2);
			float R = 0.0f;
			if (!bStop)
			{
				R = FMath::Min(Wanted, GeometricMaxRadiusCm(Src, I, Settings));
				if (bHaveMax)
				{
					R = FMath::Min(R, MaxRadiiCm[I]);
				}
			}

			if (!bStop && R >= 1.0f && BuildFillet(Src, I, R, Settings, Arc))
			{
				FVector In, Out;
				double Turn = 0.0;
				TurnAt(Src, I, In, Out, Turn);
				OutLog.Add(FString::Printf(
					TEXT("corner %d: %.0fdeg rounded r=%.0fcm (wanted %.0f at %.0f cm/s%s), passes %.0fcm from the vertex, %d samples"),
					I, FMath::RadiansToDegrees(Turn), R, Wanted, Speed,
					R < Wanted - 0.5f ? (bHaveMax && MaxRadiiCm[I] <= R + 0.5f ? TEXT("; NAVMESH-limited") : TEXT("; leg-limited")) : TEXT(""),
					R * (1.0 / FMath::Cos(0.5 * Turn) - 1.0), Arc.Num()));
				for (const FVector& A : Arc)
				{
					OutPoints.Add(A);
					OutSource.Add(I);
					if (InOutActions)
					{
						OutActions.Add(FTheatreNavAction());
					}
				}
			}
			else
			{
				if (bStop)
				{
					OutLog.Add(FString::Printf(TEXT("corner %d: STOP mark - kept sharp (D13)"), I));
				}
				else if (GeometricMaxRadiusCm(Src, I, Settings) > 0.0f)
				{
					OutLog.Add(FString::Printf(TEXT("corner %d: could NOT be rounded (walkable radius %.1fcm) - left sharp, the curvature cap slows it"),
						I, bHaveMax ? MaxRadiiCm[I] : 0.0f));
				}
				OutPoints.Add(Src[I]);
				OutSource.Add(I);
				if (InOutActions)
				{
					OutActions.Add((*InOutActions)[I]);
				}
			}
		}

		OutPoints.Add(Src.Last());
		OutSource.Add(Src.Num() - 1);
		if (OutSourceIndex)
		{
			*OutSourceIndex = MoveTemp(OutSource);
		}
		if (InOutActions)
		{
			OutActions.Add(InOutActions->Last());
			*InOutActions = MoveTemp(OutActions);
		}
		InOutPoints = MoveTemp(OutPoints);
	}
}
