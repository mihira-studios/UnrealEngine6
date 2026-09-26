// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreGenAnimSolver.h"

namespace TheatreGenAnimSolver
{
	namespace
	{
		constexpr double KTinySpeedCmS = 1.0;

		/**
		 *  Turn angle (radians, 0..PI) at interior point I. Mirrors
		 *  TheatreNavCornerRounding::(anonymous)::TurnAt exactly (same dot-product formula) — duplicated
		 *  rather than exported because it is eight lines of pure geometry with no policy or CVar in it,
		 *  and widening that module's Public contract for one static helper is not worth it (same
		 *  reasoning TheatreNavGroup.cpp gives for duplicating ResolveAgentParams from TheatreNavHarness).
		 *  If TheatreNavCornerRounding's own TurnAt ever changes shape, this must change with it — there
		 *  is no compile-time guard for that, only this comment.
		 */
		double ComputeTurnAngleRad(TConstArrayView<FVector> P, int32 I)
		{
			if (I <= 0 || I + 1 >= P.Num())
			{
				return 0.0;
			}
			const FVector In = FVector(P[I] - P[I - 1]).GetSafeNormal2D();
			const FVector Out = FVector(P[I + 1] - P[I]).GetSafeNormal2D();
			if (In.IsNearlyZero() || Out.IsNearlyZero())
			{
				return 0.0;
			}
			return FMath::Acos(FMath::Clamp(FVector::DotProduct(In, Out), -1.0, 1.0));
		}

		/**
		 *  THE PREDICTIVE HALF of the radius <-> length <-> cruise fixed point (see Solve()'s pass loop).
		 *  Mirrors TheatreNavCornerRounding::RoundCorners' own R-selection arithmetic exactly (Wanted =
		 *  max(MinRadius, v^2/LatAccel); R = min(Wanted, geometric max, navmesh max)) so that the length
		 *  this predicts for a not-yet-rounded leg matches what RoundCorners will ACTUALLY produce on the
		 *  final pass. Reuses the real GeometricMaxRadiusCm rather than re-deriving it, so only the small
		 *  R-selection formula itself is duplicated, not the half-leg-clamp geometry behind it. Returns 0
		 *  (sharp, not rounded) for a STOP vertex, a too-gentle turn, or a degenerate radius — exactly
		 *  RoundCorners' own "left sharp" cases.
		 */
		double SelectCornerRadiusCm(
			TConstArrayView<FVector> Points, int32 I, bool bIsStop, double CruiseCmS,
			const TheatreNavCornerRounding::FSettings& Settings, TConstArrayView<float> MaxRadiiCm,
			double& OutTurnRad)
		{
			OutTurnRad = 0.0;
			if (bIsStop || I <= 0 || I + 1 >= Points.Num())
			{
				return 0.0;
			}
			const double Turn = ComputeTurnAngleRad(Points, I);
			if (Turn <= 0.0 || FMath::RadiansToDegrees(Turn) < Settings.MinTurnDeg)
			{
				return 0.0;
			}
			const float GeoMax = TheatreNavCornerRounding::GeometricMaxRadiusCm(Points, I, Settings);
			if (GeoMax <= 0.0f)
			{
				return 0.0;
			}
			OutTurnRad = Turn;
			const double Wanted = FMath::Max(
				static_cast<double>(Settings.MinRadiusCm),
				(CruiseCmS * CruiseCmS) / FMath::Max(1.0, static_cast<double>(Settings.LatAccelCmS2)));
			double R = FMath::Min(Wanted, static_cast<double>(GeoMax));
			if (MaxRadiiCm.Num() == Points.Num())
			{
				R = FMath::Min(R, static_cast<double>(MaxRadiiCm[I]));
			}
			return (R < 1.0) ? 0.0 : R;
		}

		/** Which leg (1-based, i.e. the leg arriving AT mark i) owns pathed-polyline index K. Leg i owns
		 *  (MarkWaypointIndex[i-1], MarkWaypointIndex[i]]; K == 0 (the START point) is never itself a
		 *  rounding candidate, so its nominal assignment to leg 1 is never read for that purpose. */
		int32 FindLegForPathedIndex(const TArray<int32>& MarkWaypointIndex, int32 K)
		{
			for (int32 I = 1; I < MarkWaypointIndex.Num(); ++I)
			{
				if (K <= MarkWaypointIndex[I])
				{
					return I;
				}
			}
			return FMath::Max(1, MarkWaypointIndex.Num() - 1);
		}

		/** Fixed target V1 (STOP/GOAL-ending legs: V1 = 0 always). Bisects InCruise's public contract. */
		double BisectCruiseForFixedV1(
			double L, double V0, double V1, double Target, double Au, double Ad, double UpperBound,
			double Tol, int32 MaxIter, bool& OutConverged)
		{
			OutConverged = false;
			auto TimeAt = [&](double C)
			{
				double Peak = 0.0;
				return SolveTrapezoidTimeSec(L, FMath::Min(V0, C), FMath::Min(V1, C), C, Au, Ad, Peak);
			};

			double Lo = FMath::Max3(V0, V1, KTinySpeedCmS);
			double Hi = FMath::Max(Lo + 1.0, UpperBound);
			const double TimeAtLo = TimeAt(Lo);
			const double TimeAtHi = TimeAt(Hi);

			// Time is monotonic non-increasing in C: TimeAtLo is the longest reachable time (slowest
			// searched cruise), TimeAtHi the shortest (fastest searched). A target outside that bracket
			// cannot be met by any C in [Lo, Hi] — return the best available bound, unconverged.
			if (Target >= TimeAtLo)
			{
				return Lo;
			}
			if (Target <= TimeAtHi)
			{
				return Hi;
			}

			double C = 0.5 * (Lo + Hi);
			for (int32 Iter = 0; Iter < MaxIter; ++Iter)
			{
				C = 0.5 * (Lo + Hi);
				const double T = TimeAt(C);
				if (FMath::Abs(T - Target) <= Tol)
				{
					OutConverged = true;
					return C;
				}
				if (T > Target)
				{
					Lo = C;
				}
				else
				{
					Hi = C;
				}
			}
			return C;
		}

		/**
		 *  V1 TRACKS C (a leg landing on a PASS mark — D5/D11b: the character carries its own cruise
		 *  through the corner, no decel phase is authored at that boundary). SolveTrapezoidTimeSec's own
		 *  three-branch fallback already does the right thing when the leg is too short to reach C at
		 *  all (the monotonic-accelerate branch, since d3 collapses to 0 whenever V1 == C), so this needs
		 *  no separate short-leg handling of its own.
		 */
		double BisectCruiseEndingAtOwnCruise(
			double L, double V0, double Target, double Au, double Ad, double UpperBound,
			double Tol, int32 MaxIter, bool& OutConverged)
		{
			OutConverged = false;
			auto TimeAt = [&](double C)
			{
				double Peak = 0.0;
				return SolveTrapezoidTimeSec(L, FMath::Min(V0, C), C, C, Au, Ad, Peak);
			};

			double Lo = FMath::Max(V0, KTinySpeedCmS);
			double Hi = FMath::Max(Lo + 1.0, UpperBound);
			const double TimeAtLo = TimeAt(Lo);
			const double TimeAtHi = TimeAt(Hi);

			if (Target >= TimeAtLo)
			{
				return Lo;
			}
			if (Target <= TimeAtHi)
			{
				return Hi;
			}

			double C = 0.5 * (Lo + Hi);
			for (int32 Iter = 0; Iter < MaxIter; ++Iter)
			{
				C = 0.5 * (Lo + Hi);
				const double T = TimeAt(C);
				if (FMath::Abs(T - Target) <= Tol)
				{
					OutConverged = true;
					return C;
				}
				if (T > Target)
				{
					Lo = C;
				}
				else
				{
					Hi = C;
				}
			}
			return C;
		}
	}

	const TCHAR* LexToString(EMarkKind InKind)
	{
		switch (InKind)
		{
		case EMarkKind::Start: return TEXT("START");
		case EMarkKind::Pass: return TEXT("PASS");
		case EMarkKind::Stop: return TEXT("STOP");
		case EMarkKind::Goal: return TEXT("GOAL");
		default: return TEXT("?");
		}
	}

	EMarkKind ClassifyMarkKind(int32 InIndex, int32 InLastIndex, double InHoldSeconds, double InTurnDeltaDeg)
	{
		if (InIndex == 0)
		{
			return EMarkKind::Start;
		}
		if (InIndex == InLastIndex)
		{
			return EMarkKind::Goal;
		}
		return (InHoldSeconds > 0.0 || !FMath::IsNearlyZero(InTurnDeltaDeg)) ? EMarkKind::Stop : EMarkKind::Pass;
	}

	double GaitBandDistanceCmS(const FGaitTable& InGaits, int32 InGaitIndex, double InCruiseCmS)
	{
		const int32 Gait = FMath::Clamp(InGaitIndex, 0, 2);
		if (Gait == 2)
		{
			// Sprint's band has no upper edge -- only "below" is possible.
			return (InCruiseCmS < InGaits.SprintFromCmS) ? (InGaits.SprintFromCmS - InCruiseCmS) : 0.0;
		}
		const double Lower = (Gait == 0) ? 0.0 : InGaits.RunFromCmS;
		const double Upper = (Gait == 0) ? InGaits.RunFromCmS : InGaits.SprintFromCmS;
		if (InCruiseCmS < Lower)
		{
			return Lower - InCruiseCmS;
		}
		if (InCruiseCmS >= Upper)
		{
			return InCruiseCmS - Upper;
		}
		return 0.0;
	}

	int32 SelectNearestBandGait(const FGaitTable& InGaits, const double InCandidateCruiseCmS[3], double& OutBestDistanceCmS)
	{
		int32 Best = 0;
		OutBestDistanceCmS = TNumericLimits<double>::Max();
		for (int32 Gait = 0; Gait < 3; ++Gait)
		{
			const double Distance = GaitBandDistanceCmS(InGaits, Gait, InCandidateCruiseCmS[Gait]);
			// Strictly-less-than (with an epsilon guard against fp noise) so an exact or near tie never
			// displaces the incumbent -- Gait iterates low to high, so the incumbent is always the LOWER
			// index, satisfying "tie -> lower gait" without a separate branch.
			if (Distance < OutBestDistanceCmS - KINDA_SMALL_NUMBER)
			{
				OutBestDistanceCmS = Distance;
				Best = Gait;
			}
		}
		return Best;
	}

	double SolveTrapezoidTimeSec(
		double InLengthCm, double InV0CmS, double InV1CmS, double InCruiseCmS,
		double InAccelUpCmS2, double InAccelDownCmS2, double& OutPeakSpeedCmS)
	{
		const double Au = FMath::Max(1.0, InAccelUpCmS2);
		const double Ad = FMath::Max(1.0, InAccelDownCmS2);
		const double C = FMath::Max(0.0, InCruiseCmS);
		const double L = FMath::Max(0.0, InLengthCm);
		const double V0 = FMath::Clamp(InV0CmS, 0.0, C);
		const double V1 = FMath::Clamp(InV1CmS, 0.0, C);

		const double d1 = (C * C - V0 * V0) / (2.0 * Au);
		const double d3 = (C * C - V1 * V1) / (2.0 * Ad);

		if (d1 + d3 <= L)
		{
			const double d2 = L - d1 - d3;
			const double t1 = (C - V0) / Au;
			const double t2 = (C > KINDA_SMALL_NUMBER) ? d2 / C : 0.0;
			const double t3 = (C - V1) / Ad;
			OutPeakSpeedCmS = C;
			return t1 + t2 + t3;
		}

		// Not enough distance for the full profile. Solve the peak Vp a mixed accelerate-then-decelerate
		// shape would reach; if that peak is not physically consistent (below either boundary speed —
		// meaning there is in fact no decel phase, or no accel phase, at all) fall back to whichever
		// single-phase profile actually applies. Both fallbacks are needed: a leg landing on a PASS mark
		// is solved with V1 == C exactly (Solve()'s boundary-speed model), which forces d3 to 0 whenever
		// the branch above is taken but can still land HERE (leg too short to even reach C) — that case
		// needs the pure-accelerate fallback, never the mixed one.
		const double A = 1.0 / (2.0 * Au) + 1.0 / (2.0 * Ad);
		const double B = L + (V0 * V0) / (2.0 * Au) + (V1 * V1) / (2.0 * Ad);
		const double Vp = FMath::Sqrt(FMath::Max(0.0, (A > 0.0) ? (B / A) : 0.0));

		if (Vp >= V0 && Vp >= V1)
		{
			OutPeakSpeedCmS = Vp;
			return (Vp - V0) / Au + (Vp - V1) / Ad;
		}
		if (V0 >= V1)
		{
			// Monotonic decelerate-only: never reaches a peak above V0, and does not fully reach V1.
			const double VEnd = FMath::Sqrt(FMath::Max(0.0, V0 * V0 - 2.0 * Ad * L));
			OutPeakSpeedCmS = V0;
			return (V0 - VEnd) / Ad;
		}
		// Monotonic accelerate-only: too short to reach C (or V1), ends below both.
		const double VEnd = FMath::Sqrt(V0 * V0 + 2.0 * Au * L);
		OutPeakSpeedCmS = VEnd;
		return (VEnd - V0) / Au;
	}

	double SolveCruiseForTravelTimeSec(
		double InLengthCm, double InV0CmS, double InV1CmS, double InTargetSec,
		double InAccelUpCmS2, double InAccelDownCmS2, double InUpperBoundCmS,
		double InToleranceSec, int32 InMaxIterations, bool& OutConverged)
	{
		return BisectCruiseForFixedV1(
			InLengthCm, InV0CmS, InV1CmS, InTargetSec, InAccelUpCmS2, InAccelDownCmS2, InUpperBoundCmS,
			InToleranceSec, InMaxIterations, OutConverged);
	}

	FSolveResult Solve(
		const TArray<FMarkInput>& InMarks,
		const TArray<FVector>& InPathedPoints,
		const TArray<int32>& InMarkWaypointIndex,
		TConstArrayView<float> InMaxWalkableRadiusCm,
		const FSolveParams& InParams)
	{
		FSolveResult Result;

		if (InMarks.Num() < 2 || InMarkWaypointIndex.Num() != InMarks.Num() || InPathedPoints.Num() < 2)
		{
			Result.Warnings.Add(TEXT("Solve: need >= 2 marks, a matching InMarkWaypointIndex, and >= 2 pathed points."));
			return Result;
		}
		for (int32 I = 0; I < InMarkWaypointIndex.Num(); ++I)
		{
			const bool bIncreasing = (I == 0) ? (InMarkWaypointIndex[I] == 0)
				: (InMarkWaypointIndex[I] > InMarkWaypointIndex[I - 1]);
			if (!bIncreasing || !InPathedPoints.IsValidIndex(InMarkWaypointIndex[I]))
			{
				Result.Warnings.Add(FString::Printf(
					TEXT("Solve: InMarkWaypointIndex is not strictly increasing / in range at mark %d."), I));
				return Result;
			}
		}
		if (InMarkWaypointIndex.Last() != InPathedPoints.Num() - 1)
		{
			Result.Warnings.Add(TEXT("Solve: the last mark must land on the last pathed point."));
			return Result;
		}

		const int32 NumMarks = InMarks.Num();
		const int32 LastMark = NumMarks - 1;
		const int32 NumPoints = InPathedPoints.Num();

		// ---- Per-mark kind + FTheatreNavAction, sized to the PATHED polyline (RoundCorners needs one
		// action per point; every non-mark point — a navmesh-invented corner — gets the default no-op,
		// exactly as TheatreNavGroup::SolveAgentRoute leaves them). bAuthored = true unconditionally on
		// every MARK regardless of kind, matching SolveAgentRoute's own precedent — IsNoOp(), not
		// bAuthored, is what the corner-rounding pass reads to decide PASS vs STOP.
		TArray<EMarkKind> MarkKinds;
		MarkKinds.SetNum(NumMarks);
		TArray<FTheatreNavAction> PointActions;
		PointActions.SetNum(NumPoints);
		for (int32 I = 0; I < NumMarks; ++I)
		{
			const FMarkInput& Mark = InMarks[I];
			MarkKinds[I] = ClassifyMarkKind(I, LastMark, Mark.HoldSeconds, Mark.TurnDeltaDeg);

			FTheatreNavAction Action;
			Action.HoldSeconds = FMath::Max(0.0, Mark.HoldSeconds);
			Action.Facing = FMath::IsNearlyZero(Mark.TurnDeltaDeg)
				? ETheatreNavFacing::KeepTravelDirection : ETheatreNavFacing::RelativeDelta;
			Action.TurnDeltaDeg = static_cast<float>(Mark.TurnDeltaDeg);
			Action.bTurnBeforeHold = false;
			Action.bAuthored = true;
			PointActions[InMarkWaypointIndex[I]] = Action;
		}

		// ---- Straight (unrounded) length per leg, over the ALREADY-PATHED polyline — this is not the
		// mark-to-mark chord, it already includes any navmesh detour, and never changes across passes.
		TArray<double> StraightLengthCm;
		StraightLengthCm.SetNum(NumMarks); // index 0 unused
		for (int32 I = 1; I < NumMarks; ++I)
		{
			double Length = 0.0;
			for (int32 K = InMarkWaypointIndex[I - 1]; K < InMarkWaypointIndex[I]; ++K)
			{
				Length += FVector::Dist(InPathedPoints[K], InPathedPoints[K + 1]);
			}
			StraightLengthCm[I] = Length;
		}

		Result.Legs.SetNum(NumMarks); // index 0 unused, mirrors StraightLengthCm

		// ---- ONE leg solve, given this leg's LENGTH (straight on pass 0, rounded thereafter) and the
		// PREVIOUS leg's actually-achieved end speed as carry-in. Sequential in mark order — no circular
		// dependency here; the only circularity in this function is radius <-> length <-> cruise for a
		// SINGLE leg across fixed-point passes, handled by the caller re-invoking this per leg.
		auto SolveOneLeg = [&](int32 LegIndex, double LengthCm, double CarryInCmS) -> FLegResult
		{
			FLegResult Leg;
			Leg.FromMarkIndex = LegIndex - 1;
			Leg.ToMarkIndex = LegIndex;
			Leg.StraightLengthCm = StraightLengthCm[LegIndex];
			Leg.RoundedLengthCm = LengthCm;

			const FMarkInput& ToMark = InMarks[LegIndex];
			const bool bEndsAtRest = (MarkKinds[LegIndex] == EMarkKind::Stop || MarkKinds[LegIndex] == EMarkKind::Goal);
			const bool bAuthoredTravel = ToMark.TravelSeconds >= 0.0;
			Leg.bAuthoredTravel = bAuthoredTravel;

			const int32 RequestedGait = InParams.Gaits.ParseGaitName(ToMark.GaitName);
			const bool bAuto = (RequestedGait < 0);
			Leg.bGaitWasAuto = bAuto;
			Leg.bGaitExplicit = !bAuto;

			// Carry-in clamp (documented limitation — see TheatreGenAnimSolver.h's header note and the
			// build report): a leg never has to decelerate INTO its own cruise from a faster PASS carry-
			// in. If the previous leg left this mark faster than this leg's own target, this solver
			// models the character as having already been at the SLOWER speed for the whole approach,
			// rather than a genuine decel-into-corner ramp. Applied AFTER the cruise is known below.

			const double UpperBoundCmS = 4.0 * InParams.Gaits.Rows[2].NominalCruiseCmS;

			auto SolveAtGait = [&](int32 GaitIndex, double& OutV0, bool& OutClamped) -> double
			{
				const FGaitRow& Row = InParams.Gaits.Rows[GaitIndex];
				OutClamped = false;
				double CruiseCmS;
				if (!bAuthoredTravel)
				{
					// Carry-in applies to untimed legs too (same as both timed branches and ComputeCruiseForGait):
					// without this OutV0 stayed at the caller's 0.0 and every untimed leg after a PASS mark was
					// modelled as starting from rest, predicting its arrival late.
					CruiseCmS = Row.NominalCruiseCmS;
					OutV0 = CarryInCmS;
					OutClamped = CarryInCmS > CruiseCmS + KINDA_SMALL_NUMBER;
					return CruiseCmS;
				}
				else if (bEndsAtRest)
				{
					// V0 is clamped against the SOLVED cruise, not the nominal — BisectCruiseForFixedV1
					// clamps per-candidate C internally (FMath::Min(V0, C) inside its TimeAt lambda), so
					// the raw carry-in is handed through unclamped here.
					const double V0Raw = CarryInCmS;
					OutV0 = V0Raw;
					bool bConverged = false;
					CruiseCmS = BisectCruiseForFixedV1(
						LengthCm, V0Raw, 0.0, ToMark.TravelSeconds, Row.StartAccelCmS2, Row.StopDecelCmS2,
						UpperBoundCmS, InParams.TravelSolveToleranceSec, InParams.MaxTravelSolveIterations,
						bConverged);
					OutClamped = V0Raw > CruiseCmS + KINDA_SMALL_NUMBER;
					if (!bConverged)
					{
						Leg.bInfeasible = true;
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: authored travel %.3fs could not be matched exactly (search bracket [%.0f, %.0f] cm/s) — using %.1f cm/s"),
							LegIndex, ToMark.TravelSeconds, FMath::Max3(V0Raw, 0.0, KTinySpeedCmS), UpperBoundCmS, CruiseCmS));
					}
					return CruiseCmS;
				}
				else
				{
					const double V0Raw = CarryInCmS;
					OutV0 = V0Raw;
					bool bConverged = false;
					CruiseCmS = BisectCruiseEndingAtOwnCruise(
						LengthCm, V0Raw, ToMark.TravelSeconds, Row.StartAccelCmS2, Row.StopDecelCmS2,
						UpperBoundCmS, InParams.TravelSolveToleranceSec, InParams.MaxTravelSolveIterations,
						bConverged);
					OutClamped = V0Raw > CruiseCmS + KINDA_SMALL_NUMBER;
					if (!bConverged)
					{
						Leg.bInfeasible = true;
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: authored travel %.3fs could not be matched exactly (search bracket [%.0f, %.0f] cm/s) — using %.1f cm/s"),
							LegIndex, ToMark.TravelSeconds, FMath::Max(V0Raw, KTinySpeedCmS), UpperBoundCmS, CruiseCmS));
					}
					return CruiseCmS;
				}
			};

			double V0Used = 0.0;
			bool bClamped = false;
			int32 GaitIndex = 0;
			double CruiseCmS = 0.0;

			// Pure, side-effect-free re-derivation of SolveAtGait's cruise for an ARBITRARY gait index,
			// used only by the D20(1) nearest-band fallback below (never on the already-tested
			// self-consistent path) so trial candidates never pollute Leg.Warnings/bInfeasible with
			// bisection non-convergence for a gait that is not ultimately chosen.
			auto ComputeCruiseForGait = [&](int32 GaitIndexIn, double& OutV0) -> double
			{
				const FGaitRow& Row = InParams.Gaits.Rows[GaitIndexIn];
				OutV0 = CarryInCmS;
				if (!bAuthoredTravel)
				{
					return Row.NominalCruiseCmS;
				}
				bool bConvergedUnused = false;
				if (bEndsAtRest)
				{
					return BisectCruiseForFixedV1(
						LengthCm, CarryInCmS, 0.0, ToMark.TravelSeconds, Row.StartAccelCmS2, Row.StopDecelCmS2,
						UpperBoundCmS, InParams.TravelSolveToleranceSec, InParams.MaxTravelSolveIterations, bConvergedUnused);
				}
				return BisectCruiseEndingAtOwnCruise(
					LengthCm, CarryInCmS, ToMark.TravelSeconds, Row.StartAccelCmS2, Row.StopDecelCmS2,
					UpperBoundCmS, InParams.TravelSolveToleranceSec, InParams.MaxTravelSolveIterations, bConvergedUnused);
			};

			// The gerund is cosmetic card text only (doc 51 D20(1)'s example phrasing, "walking at ...");
			// it does not affect any numeric result. Table is fixed at exactly 3 known gaits throughout
			// this file (FGaitTable::Rows[3]), so a 3-entry lookup is complete, not a partial special case.
			auto GaitGerund = [](const FString& GaitName) -> FString
			{
				if (GaitName.Equals(TEXT("walk"), ESearchCase::IgnoreCase)) return TEXT("walking");
				if (GaitName.Equals(TEXT("run"), ESearchCase::IgnoreCase)) return TEXT("running");
				if (GaitName.Equals(TEXT("sprint"), ESearchCase::IgnoreCase)) return TEXT("sprinting");
				return GaitName.ToLower() + TEXT("ing");
			};

			if (!bAuto)
			{
				GaitIndex = RequestedGait;
				CruiseCmS = SolveAtGait(GaitIndex, V0Used, bClamped);
				Leg.GaitStagePasses = 1;

				// doc 51 D16(2): an EXPLICIT gait is honoured as given even when its own solved cruise
				// lands outside its own band -- not previously checked at all (only the AUTO path
				// checked self-consistency). The authored travel time is still hit exactly by
				// construction (SolveAtGait's bisection already targeted it); only the ramp/gait choice
				// is flagged.
				if (bAuthoredTravel)
				{
					const double ExplicitDistance = GaitBandDistanceCmS(InParams.Gaits, GaitIndex, CruiseCmS);
					if (ExplicitDistance > KINDA_SMALL_NUMBER)
					{
						Leg.bOutsideGaitBand = true;
						const bool bAboveOwn = CruiseCmS >= ((GaitIndex == 0) ? InParams.Gaits.RunFromCmS
							: (GaitIndex == 1 ? InParams.Gaits.SprintFromCmS : TNumericLimits<double>::Max()));
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: explicit gait %s honoured at %.0f cm/s for the %.3fs authored travel, %s its own band by %.0f cm/s"),
							LegIndex, *InParams.Gaits.Rows[GaitIndex].Name, CruiseCmS, ToMark.TravelSeconds,
							bAboveOwn ? TEXT("above") : TEXT("below"), ExplicitDistance));
					}
				}
			}
			else
			{
				// D16(2): blank travel -> Walk, no staging needed. Authored travel -> stage up through the
				// measured bands (Walk -> Run -> Sprint) until GaitIndex is a FIXED POINT: solving with
				// that gait's own accel/decel produces a cruise that classifies as THAT SAME gait. Exact
				// equality is required, not "classifies at or below" — GetGaitIndex on the live driver
				// classifies PURELY from the cruise, with no memory of which profile produced it, so a
				// leg reported as "Run" whose cruise actually reclassifies as Walk would be driven and
				// animated as Walk at bake time, using Walk's own (weaker) accel/decel — a DIFFERENT,
				// unpredicted travel time than the one this solver would have reported.
				//
				// Found by hand-verification before this shipped, twice: (1) escalating straight to
				// whatever a clamped, UNCONVERGED solve classifies as can skip the gait that actually
				// solves cleanly — a 1000cm leg needing 3.0s classified Walk's clamped 2800 cm/s as
				// Sprint, but Run's OWN profile solves it cleanly at 483 cm/s (Run) — fixed by moving
				// exactly one band at a time toward the classification, never jumping. (2) Even stepping
				// one band at a time, a stage can UNDERCUT below the gait just tried (Run's own profile
				// for a 4.0s target on the same leg solved to 285 cm/s, which classifies as Walk, not
				// Run) — fixed by stepping straight to the classification when it undercuts, since a
				// lower classification is not "close enough", it is simply the wrong gait.
				//
				// Not every (length, travel, carry-in) triple HAS a self-consistent gait under a 3-band
				// discrete model — e.g. this same leg has no consistent gait anywhere from roughly 3.1s
				// to 5.4s (verified by direct search: every one of the three candidates reclassifies as
				// a DIFFERENT gait). That is a structural property of collapsing a continuous speed onto
				// three discrete bands, not a solver defect. When the budget is exhausted without a fixed
				// point, the leg is marked infeasible and a warning names it.
				GaitIndex = 0;
				bool bGaitSelfConsistent = false;
				for (int32 Stage = 0; Stage < InParams.MaxGaitStagePasses; ++Stage)
				{
					Leg.GaitStagePasses = Stage + 1;
					CruiseCmS = SolveAtGait(GaitIndex, V0Used, bClamped);
					if (!bAuthoredTravel)
					{
						bGaitSelfConsistent = true;
						break; // nominal cruise never reclassifies itself away from Walk
					}
					const int32 Classified = InParams.Gaits.ClassifySpeed(CruiseCmS);
					if (Classified == GaitIndex)
					{
						bGaitSelfConsistent = true;
						break;
					}
					if (Stage + 1 >= InParams.MaxGaitStagePasses)
					{
						break; // budget exhausted with no fixed point found — see the warning below
					}
					GaitIndex = (Classified > GaitIndex) ? (GaitIndex + 1) : Classified;
				}
				if (bAuthoredTravel && !bGaitSelfConsistent)
				{
					// doc 51 D20(1), lead ruling: "Hit the time, warn" -- use the gait whose band is
					// nearest the needed speed, run it outside its band if needed, warn on the card; the
					// authored time is still honoured. Orchestrator decision OD3 fixes the exact
					// selection: solve EACH of the three gaits independently against its OWN ramps for
					// this leg's authored travel time (not just the ones the staging loop happened to
					// visit before its budget ran out -- the old "use last tried" behaviour was
					// implicitly path-dependent on stepping order, not a real nearest-band search), then
					// pick the minimum GaitBandDistanceCmS (tie -> lower gait, via SelectNearestBandGait).
					double Candidates[3];
					double CandidateV0[3];
					for (int32 Candidate = 0; Candidate < 3; ++Candidate)
					{
						Candidates[Candidate] = ComputeCruiseForGait(Candidate, CandidateV0[Candidate]);
					}
					double BestDistance = 0.0;
					const int32 BestGait = SelectNearestBandGait(InParams.Gaits, Candidates, BestDistance);

					GaitIndex = BestGait;
					CruiseCmS = Candidates[BestGait];
					V0Used = CandidateV0[BestGait];
					// Re-derive the carry-in clamp against the FINAL chosen (GaitIndex, CruiseCmS) --
					// `bClamped` otherwise still holds whatever the last (abandoned) staging attempt
					// computed against a DIFFERENT gait's cruise, which is no longer meaningful.
					bClamped = V0Used > CruiseCmS + KINDA_SMALL_NUMBER;
					Leg.bInfeasible = true;
					Leg.bOutsideGaitBand = (BestDistance > KINDA_SMALL_NUMBER);

					if (Leg.bOutsideGaitBand)
					{
						const bool bAbove = CruiseCmS >= ((GaitIndex == 0) ? InParams.Gaits.RunFromCmS
							: (GaitIndex == 1 ? InParams.Gaits.SprintFromCmS : TNumericLimits<double>::Max()));
						const double EdgeCmS = (GaitIndex == 0) ? InParams.Gaits.RunFromCmS
							: (GaitIndex == 1 ? (bAbove ? InParams.Gaits.SprintFromCmS : InParams.Gaits.RunFromCmS)
								: InParams.Gaits.SprintFromCmS);
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: no gait fits %.3fs; %s at %.0f cm/s, %s %s's band (%s %.0f cm/s) - feet may slide"),
							LegIndex, ToMark.TravelSeconds, *GaitGerund(InParams.Gaits.Rows[GaitIndex].Name), CruiseCmS,
							bAbove ? TEXT("above") : TEXT("below"), *InParams.Gaits.Rows[GaitIndex].Name.ToLower(),
							bAbove ? TEXT("<=") : TEXT(">="), EdgeCmS));
					}
					else
					{
						// The nearest-band search landed EXACTLY on a self-consistent gait even though the
						// staging loop's own step-by-one-band walk did not reach it within its budget
						// (e.g. an oscillation that never climbed to the gait the direct search finds
						// immediately). Still correct -- just not what staging would have found -- so
						// this is worth a distinct, lower-alarm note rather than "no gait fits".
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the staged walk/run/sprint search did not settle within its budget, but %s at %.0f cm/s independently hits the %.3fs authored travel inside its own band"),
							LegIndex, *InParams.Gaits.Rows[GaitIndex].Name, CruiseCmS, ToMark.TravelSeconds));
					}
				}
			}

			Leg.GaitIndex = GaitIndex;
			Leg.CruiseCmS = CruiseCmS;
			Leg.bCarryInClamped = bClamped;
			if (bClamped)
			{
				Leg.Warnings.Add(FString::Printf(
					TEXT("leg %d: carry-in from the previous leg (%.0f cm/s) exceeds this leg's cruise (%.0f cm/s) — modelled as departing at the slower speed; a decel-into-corner ramp is not modelled by this solver"),
					LegIndex, V0Used, CruiseCmS));
			}

			const double V1Target = bEndsAtRest ? 0.0 : CruiseCmS;
			double PeakReached = 0.0;
			const double V0Final = FMath::Min(V0Used, CruiseCmS);
			const double TimeSec = SolveTrapezoidTimeSec(
				LengthCm, V0Final, V1Target, CruiseCmS, InParams.Gaits.Rows[GaitIndex].StartAccelCmS2,
				InParams.Gaits.Rows[GaitIndex].StopDecelCmS2, PeakReached);

			Leg.StartSpeedCmS = V0Final;
			Leg.EndSpeedCmS = PeakReached;
			Leg.TravelSecondsSolved = TimeSec;

			if (!bEndsAtRest && PeakReached < CruiseCmS - 1.0)
			{
				Leg.Warnings.Add(FString::Printf(
					TEXT("leg %d: too short to reach its own cruise (%.0f cm/s) from a %.0f cm/s carry-in over %.0fcm — peaked at %.0f cm/s"),
					LegIndex, CruiseCmS, V0Final, LengthCm, PeakReached));
			}

			// Feasibility classification against the measured nominal for the CHOSEN gait — policy
			// thresholds, not measurement (matching the driver's own corner-speed curve, which is
			// documented the same way): 1.4x nominal reads as "feet will slide", well under half of
			// Walk's nominal reads as a mincing "slow walk". Neither threshold changes the arrival/leave
			// timing computed above; both only decide whether a warning is printed.
			const double Nominal = InParams.Gaits.Rows[GaitIndex].NominalCruiseCmS;
			if (Nominal > 0.0)
			{
				const double Ratio = CruiseCmS / Nominal;
				if (Ratio > 1.4)
				{
					Leg.bInfeasible = true;
					Leg.Warnings.Add(FString::Printf(
						TEXT("leg %d: %.0f cm/s, %.1fx %s — feet will slide"),
						LegIndex, CruiseCmS, Ratio, *InParams.Gaits.Rows[GaitIndex].Name));
				}
				else if (GaitIndex == 0 && Ratio < 0.6)
				{
					Leg.bInfeasible = true;
					Leg.Warnings.Add(FString::Printf(
						TEXT("leg %d: %.0f cm/s, slow walk (%.0f%% of nominal)"),
						LegIndex, CruiseCmS, Ratio * 100.0));
				}
			}

			return Leg;
		};

		// ---- PASS 0: initial per-leg solve against the STRAIGHT (unrounded) pathed length. Sequential
		// in mark order because leg i's carry-in is leg i-1's ACTUALLY-ACHIEVED end speed.
		{
			double CarryIn = 0.0; // the character starts the take at rest on the START mark
			for (int32 I = 1; I < NumMarks; ++I)
			{
				Result.Legs[I] = SolveOneLeg(I, StraightLengthCm[I], CarryIn);
				CarryIn = (MarkKinds[I] == EMarkKind::Pass) ? Result.Legs[I].EndSpeedCmS : 0.0;
			}
		}

		// ---- THE RADIUS <-> LENGTH <-> CRUISE FIXED POINT (doc 53 S11 point 7).
		//
		// A PASS corner's fillet radius depends on the SOLVED speed at that corner (not a flat cruise);
		// rounding a corner shortens the straight run either side of it and replaces it with an arc,
		// which changes BOTH adjacent legs' lengths; a changed length changes the solved cruise for any
		// AUTHORED-travel leg on either side; a changed cruise changes the radius the next pass would
		// pick. Two to three passes is the brief's own bound. Each pass:
		//   1. recompute every interior point's chosen radius from the CURRENT per-leg cruises,
		//   2. recompute each leg's ROUNDED length from those radii (tangent-cut / half-arc bookkeeping,
		//      see the per-leg loop below — this needs no reconstruction of the driven polyline at all),
		//   3. re-solve only the AUTHORED-TRAVEL legs' cruise against the new length (blank-travel legs
		//      always cruise at their gait's nominal, independent of length, so re-solving them is a
		//      no-op and is skipped).
		// Converged when every authored-travel leg's cruise moved less than RadiusConvergeToleranceCmS
		// from the previous pass. NOT converged after the pass budget is a WARNING, not a failure — the
		// last iterate is used, same "warn and solve anyway" policy as an infeasible leg.
		TArray<double> CornerRadiusCm;
		CornerRadiusCm.Init(0.0, NumPoints);
		TArray<double> CornerTangentCm;
		CornerTangentCm.Init(0.0, NumPoints);
		TArray<double> CornerArcLenCm;
		CornerArcLenCm.Init(0.0, NumPoints);

		int32 PassesRun = 0;
		bool bAllConverged = true;
		for (int32 Pass = 0; Pass < FMath::Max(1, InParams.MaxRadiusFixedPointPasses); ++Pass)
		{
			++PassesRun;

			// Step 1: radius per interior point, from THIS pass's incoming per-leg cruises.
			for (int32 K = 1; K + 1 < NumPoints; ++K)
			{
				const bool bIsStop = !PointActions[K].IsNoOp();
				const int32 LegOfK = FindLegForPathedIndex(InMarkWaypointIndex, K);
				double Turn = 0.0;
				const double R = SelectCornerRadiusCm(
					InPathedPoints, K, bIsStop, Result.Legs[LegOfK].CruiseCmS, InParams.CornerSettings,
					InMaxWalkableRadiusCm, Turn);
				CornerRadiusCm[K] = R;
				CornerTangentCm[K] = (R > 0.0) ? R * FMath::Tan(0.5 * Turn) : 0.0;
				CornerArcLenCm[K] = (R > 0.0) ? R * Turn : 0.0;
			}

			// Step 2: rounded length per leg from the tangent-cut / half-arc bookkeeping. A corner
			// STRICTLY INSIDE a leg (a navmesh-invented vertex, never a mark) loses both its tangent cuts
			// and gains its WHOLE arc, entirely within that one leg. A corner AT a shared mark boundary
			// loses one tangent cut and gains HALF its arc on each side — exact for a fillet built
			// symmetrically on both legs (BuildFillet's tangent distance is the same on both sides), and
			// this is the only assumption load-bearing here.
			double MaxCruiseDeltaCmS = 0.0;
			for (int32 I = 1; I < NumMarks; ++I)
			{
				const int32 PrevIdx = InMarkWaypointIndex[I - 1];
				const int32 ThisIdx = InMarkWaypointIndex[I];
				double Rounded = StraightLengthCm[I];
				for (int32 K = PrevIdx + 1; K < ThisIdx; ++K)
				{
					if (CornerRadiusCm[K] > 0.0)
					{
						Rounded += CornerArcLenCm[K] - 2.0 * CornerTangentCm[K];
					}
				}
				if (CornerRadiusCm[PrevIdx] > 0.0)
				{
					Rounded += 0.5 * CornerArcLenCm[PrevIdx] - CornerTangentCm[PrevIdx];
				}
				if (CornerRadiusCm[ThisIdx] > 0.0)
				{
					Rounded += 0.5 * CornerArcLenCm[ThisIdx] - CornerTangentCm[ThisIdx];
				}
				Rounded = FMath::Max(0.0, Rounded);

				const double PrevCruise = Result.Legs[I].CruiseCmS;
				if (Result.Legs[I].bAuthoredTravel)
				{
					const double CarryIn = (I > 1 && MarkKinds[I - 1] == EMarkKind::Pass) ? Result.Legs[I - 1].EndSpeedCmS : 0.0;
					Result.Legs[I] = SolveOneLeg(I, Rounded, CarryIn);
					MaxCruiseDeltaCmS = FMath::Max(MaxCruiseDeltaCmS, FMath::Abs(Result.Legs[I].CruiseCmS - PrevCruise));
				}
				else
				{
					Result.Legs[I].RoundedLengthCm = Rounded;
					double Peak = 0.0;
					const bool bEndsAtRest = (MarkKinds[I] == EMarkKind::Stop || MarkKinds[I] == EMarkKind::Goal);
					const double CarryIn = (I > 1 && MarkKinds[I - 1] == EMarkKind::Pass) ? Result.Legs[I - 1].EndSpeedCmS : 0.0;
					const double V0 = FMath::Min(CarryIn, Result.Legs[I].CruiseCmS);
					const double V1 = bEndsAtRest ? 0.0 : Result.Legs[I].CruiseCmS;
					Result.Legs[I].TravelSecondsSolved = SolveTrapezoidTimeSec(
						Rounded, V0, V1, Result.Legs[I].CruiseCmS, InParams.Gaits.Rows[Result.Legs[I].GaitIndex].StartAccelCmS2,
						InParams.Gaits.Rows[Result.Legs[I].GaitIndex].StopDecelCmS2, Peak);
					Result.Legs[I].StartSpeedCmS = V0;
					Result.Legs[I].EndSpeedCmS = Peak;
				}
			}

			// Downstream legs consumed an UPSTREAM leg's PRE-recompute EndSpeedCmS above (I > 1 branch
			// reads Legs[I-1] before it may itself be re-solved later in this same pass's loop order,
			// which runs low-to-high mark index — so Legs[I-1] is already this pass's final value by the
			// time leg I reads it). No further correction needed; noted for the reader tracing this loop.

			if (MaxCruiseDeltaCmS <= InParams.RadiusConvergeToleranceCmS)
			{
				bAllConverged = true;
				break;
			}
			bAllConverged = false;
		}
		for (int32 I = 1; I < NumMarks; ++I)
		{
			Result.Legs[I].RadiusFixedPointPasses = PassesRun;
			Result.Legs[I].bRadiusFixedPointConverged = bAllConverged;
		}
		if (!bAllConverged)
		{
			Result.Warnings.Add(FString::Printf(
				TEXT("corner radius/speed fixed point did not converge within tolerance (%.1f cm/s) after %d pass(es); using the last iterate"),
				InParams.RadiusConvergeToleranceCmS, PassesRun));
		}

		// ---- FINAL rounding pass, for real: the actual driven polyline, via the shared, tested
		// TheatreNavCornerRounding::RoundCorners, using the CONVERGED per-leg cruises as the per-vertex
		// speed. This is the one and only place the real RoundCorners runs — everything above predicted
		// its answer without calling it, so that the fixed point does not cost N navmesh-shaped calls.
		TArray<float> CruisePerVertexCmS;
		CruisePerVertexCmS.SetNum(NumPoints);
		for (int32 K = 0; K < NumPoints; ++K)
		{
			const int32 LegOfK = FindLegForPathedIndex(InMarkWaypointIndex, K);
			CruisePerVertexCmS[K] = static_cast<float>(Result.Legs[LegOfK].CruiseCmS);
		}

		TArray<FVector> DrivenPoints = InPathedPoints;
		TArray<FTheatreNavAction> DrivenActions = PointActions;
		TArray<int32> DrivenSource;
		TArray<FString> RoundLog;
		TheatreNavCornerRounding::RoundCorners(
			DrivenPoints, &DrivenActions, InMaxWalkableRadiusCm,
			Result.Legs.IsValidIndex(1) ? static_cast<float>(Result.Legs[1].CruiseCmS) : 0.0f,
			InParams.CornerSettings, RoundLog, CruisePerVertexCmS, &DrivenSource);
		Result.DrivenPoints = MoveTemp(DrivenPoints);
		Result.DrivenActions = MoveTemp(DrivenActions);
		Result.DrivenSourceIndex = MoveTemp(DrivenSource);
		Result.DrivenLegSpeedCmS.SetNum(Result.DrivenPoints.Num());
		Result.DrivenLegGaitIndex.SetNum(Result.DrivenPoints.Num());
		for (int32 D = 0; D < Result.DrivenPoints.Num(); ++D)
		{
			const int32 Source = Result.DrivenSourceIndex.IsValidIndex(D) ? Result.DrivenSourceIndex[D] : D;
			const int32 LegOfD = FindLegForPathedIndex(InMarkWaypointIndex, Source);
			Result.DrivenLegSpeedCmS[D] = static_cast<float>(Result.Legs[LegOfD].CruiseCmS);
			Result.DrivenLegGaitIndex[D] = static_cast<uint8>(Result.Legs[LegOfD].GaitIndex);
		}
		Result.Warnings.Append(RoundLog);

		// ---- Mark timing: arrival = previous departure + this leg's solved travel; departure = arrival
		// + max(hold, turnDuration), warning when the turn extends the hold (D16(5)).
		Result.Marks.SetNum(NumMarks);
		{
			double T = 0.0; // take-relative seconds; the caller adds the shot's start time code
			for (int32 I = 0; I < NumMarks; ++I)
			{
				FMarkResult& MarkRes = Result.Marks[I];
				MarkRes.Kind = MarkKinds[I];
				MarkRes.LocationUE = InMarks[I].LocationUE;
				MarkRes.HoldSeconds = FMath::Max(0.0, InMarks[I].HoldSeconds);
				MarkRes.TurnDeltaDeg = InMarks[I].TurnDeltaDeg;

				if (I > 0)
				{
					T += Result.Legs[I].TravelSecondsSolved;
				}
				MarkRes.ArrivalTimeSec = T;

				MarkRes.TurnDurationSec = (InParams.TurnRateDegS > 0.0)
					? FMath::Abs(InMarks[I].TurnDeltaDeg) / InParams.TurnRateDegS : 0.0;
				const double DepartureDelay = FMath::Max(MarkRes.HoldSeconds, MarkRes.TurnDurationSec);
				if (MarkRes.TurnDurationSec > MarkRes.HoldSeconds + KINDA_SMALL_NUMBER)
				{
					Result.Warnings.Add(FString::Printf(
						TEXT("mark %d: turn (%.1fdeg, %.2fs) is longer than the authored hold (%.2fs) — hold extended to %.2fs"),
						I, InMarks[I].TurnDeltaDeg, MarkRes.TurnDurationSec, MarkRes.HoldSeconds, DepartureDelay));
				}
				T += DepartureDelay;
				MarkRes.DepartureTimeSec = T;
			}

			// START facing (D16(3)): the slot's placed yaw; a turn authored on the START mark itself is
			// relative to it. No other mark's facing is derived here — see the header note on FMarkResult.
			Result.Marks[0].FacingYawAtArrivalDeg = InParams.StartYawDeg;
			Result.Marks[0].FacingYawAtDepartureDeg = InParams.StartYawDeg
				+ ((PointActions[0].Facing == ETheatreNavFacing::RelativeDelta) ? InMarks[0].TurnDeltaDeg : 0.0);
		}

		for (int32 I = 1; I < NumMarks; ++I)
		{
			for (const FString& W : Result.Legs[I].Warnings)
			{
				Result.Warnings.Add(W);
			}
		}

		Result.bOk = true;
		return Result;
	}
}
