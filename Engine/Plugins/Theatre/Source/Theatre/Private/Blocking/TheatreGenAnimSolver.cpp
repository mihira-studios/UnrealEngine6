// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreGenAnimSolver.h"

namespace TheatreGenAnimSolver
{
	namespace
	{
		constexpr double KTinySpeedCmS = 1.0;

		/** A traversal-piece leg whose authored time would need a walk cruise above this multiple of the FASTEST gait's
		 *  (Rows[2], sprint) natural cruise walks at its natural pace instead and arrives late. The sprint band has no top edge
		 *  in FGaitTable, so the solver's own "too fast" line stands in for it: the same 1.4x nominal that SolveOneLeg's
		 *  feasibility check calls "feet will slide". (The 4x-sprint UpperBoundCmS is only a search bracket, never a speed.) */
		constexpr double KPieceMaxCruiseOverSprintNominal = 1.4;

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

		/** Fixed target V1 (STOP/GOAL-ending legs: V1 = 0 always). Bisects InCruise's public contract.
		 *  bMayCruiseBelowV0 (Route solves, FSolveParams::bTimedLegMayCruiseBelowCarryIn): the search reaches below the carry-in, which
		 *  TimeAt already models as departing at the slower speed (the same instant drop an untimed leg gets). Off = the old floor at V0. */
		double BisectCruiseForFixedV1(
			double L, double V0, double V1, double Target, double Au, double Ad, double UpperBound,
			double Tol, int32 MaxIter, bool& OutConverged, bool bMayCruiseBelowV0 = false)
		{
			OutConverged = false;
			auto TimeAt = [&](double C)
			{
				double Peak = 0.0;
				return SolveTrapezoidTimeSec(L, FMath::Min(V0, C), FMath::Min(V1, C), C, Au, Ad, Peak);
			};

			double Lo = FMath::Max3(bMayCruiseBelowV0 ? 0.0 : V0, V1, KTinySpeedCmS);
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
			double Tol, int32 MaxIter, bool& OutConverged, bool bMayCruiseBelowV0 = false)
		{
			OutConverged = false;
			auto TimeAt = [&](double C)
			{
				double Peak = 0.0;
				return SolveTrapezoidTimeSec(L, FMath::Min(V0, C), C, C, Au, Ad, Peak);
			};

			// bMayCruiseBelowV0: see BisectCruiseForFixedV1.
			double Lo = FMath::Max(bMayCruiseBelowV0 ? 0.0 : V0, KTinySpeedCmS);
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

		/** One walked span of a traversal-piece leg (pathed indices From -> To). It starts from the leg's carry-in or from a clip's
		 *  exit speed, and ends at a clip's entry speed or at this leg's mark (0 for a STOP / GOAL, the cruise for a PASS). */
		struct FPieceWalk
		{
			int32 From = 0;
			int32 To = 0;
			bool bFromCarry = false;
			double StartCmS = 0.0;
			bool bToMark = false;
			double EndCmS = 0.0;
			double StraightCm = 0.0;
			/** Route-baker/10 (approach only): the walk ends in a jump's RUN-UP - from pathed point RunUpFrom (S) to To it accelerates at
			 *  RunUpAccelCmS2 toward RunUpTopCmS (above the cruise) instead of easing onto EndCmS. RunUpStraightCm = S -> To (kept sharp,
			 *  so straight IS walked). Never set for a clip or for a jump without a run-up. */
			bool bRunUp = false;
			int32 RunUpFrom = INDEX_NONE;
			double RunUpStraightCm = 0.0;
			double RunUpTopCmS = 0.0;
			double RunUpAccelCmS2 = 0.0;
			/** Route-baker/10 (lead "Run it off"): the walk may START ABOVE the cruise - the run-off after a run-up jump's touchdown. While
			 *  its speed is over the cruise it slows at RunOffDecelCmS2 (sprint's stop decel) instead of being clamped to the cruise; see
			 *  RunOffWalk. Set only on the jump leg's exit walk and the walks from the carry that follow it (BuildRunOff). */
			bool bRunOff = false;
			double RunOffDecelCmS2 = 0.0;
		};

		/** Route-baker/10: what a walk's run-off did (PieceLegWalkTimeSec's optional report; the first run-off walk of the leg). */
		struct FRunOffWalkOut
		{
			bool bUsed = false;
			double LengthCm = 0.0;
			double Sec = 0.0;
			double StartSpeedCmS = 0.0;
			double EndSpeedCmS = 0.0;
			/** The run-off met a STOP / GOAL inside its stopping distance: it slowed onto the stop ramp (the stop-on-the-mark rule). */
			bool bOntoStopRamp = false;
		};

		/** Route-baker/10: what the approach's run-up did at cruise C (PieceLegWalkTimeSec's optional report). */
		struct FRunUpWalkOut
		{
			double LengthCm = 0.0;
			double Sec = 0.0;
			double StartSpeedCmS = 0.0;
			double EndSpeedCmS = 0.0;
		};

		/**
		 *  How the traversal pieces cut ONE leg (built once from FSolveParams::TraversalPieces, never changes across passes):
		 *  [head: the rest of a clip that took off on the previous leg and straddles the previous mark]
		 *  [approach walk -> take-off of the piece that takes off on this leg] [that clip: all of it, or up to the crossing of
		 *  this leg's mark when it straddles that mark] [exit walk -> this leg's mark, unless the leg ends inside a clip].
		 *  ClipSec is the total clip time inside this leg - fixed, whatever the cruise.
		 */
		struct FPieceLegPlan
		{
			bool bActive = false;
			int32 HeadPiece = INDEX_NONE;
			int32 TakeOffPiece = INDEX_NONE;
			bool bStartsInsideClip = false;
			bool bEndsInsideClip = false;
			bool bHasApproach = false;
			bool bHasExit = false;
			FPieceWalk Approach;
			FPieceWalk Exit;
			double HeadClipSec = 0.0;
			double ClipSec = 0.0;
			double UnwalkedStraightCm = 0.0;
			/** Route-baker/9: the exit walk ends at a PASS mark whose NEXT leg walks straight on (from the carry) into a traversal
			 *  take-off - the bake's take-off speed cap already reaches back over this walk. < 0 = no such take-off ahead. */
			double ExitCapEntryCmS = -1.0;
			double ExitCapDistAfterCm = 0.0;
			/** Route-baker/10: a leg no piece touches, made active ONLY to carry a run-off on its walk from the carry (one exit walk). */
			bool bRunOffOnly = false;
		};

		/**
		 *  The WALKED time of a traversal-piece leg at cruise C (the caller adds Plan.ClipSec): each walk is the trapezoid
		 *  between its boundary speeds at C with the same ramps, every boundary capped at C the way SolveOneLeg caps a carry-in.
		 *  OutLastPeakCmS = the exit walk's end speed (the leg's carry-out), or the approach's when the leg ends inside a clip.
		 */
		double PieceLegWalkTimeSec(
			const FPieceLegPlan& Plan, double ApproachCm, double ExitCm, double CarryIn, bool bEndsAtRest, double C,
			double Au, double Ad, double& OutApproachSec, double& OutExitSec, double& OutLastPeakCmS, FRunUpWalkOut* OutRunUp = nullptr,
			FRunOffWalkOut* OutRunOff = nullptr)
		{
			auto BaseWalk = [&](const FPieceWalk& W, double LengthCm, double& OutPeak)
			{
				const double V0 = W.bFromCarry ? CarryIn : W.StartCmS;
				const double V1 = W.bToMark ? (bEndsAtRest ? 0.0 : C) : W.EndCmS;
				const double V0c = FMath::Min(V0, C);
				const double V1c = FMath::Min(V1, C);
				// Route-baker/10 - A JUMP'S RUN-UP (only a walk flagged bRunUp; every other walk below is untouched): [the leg's cruise to S]
				// [S -> the take-off: accelerate at the run-up gait's start accel toward its top, hold it if reached]. The bake drives exactly
				// this: the leg's MaxSpeed / gait up to S, then the run-up top / gait (DrivenLegSpeedCmS / DrivenLegGaitIndex), and its
				// integrator accelerates at the forced gait's start accel. No slowdown into the take-off: the take-off speed IS what it reaches.
				if (!W.bToMark && W.bRunUp)
				{
					const double L2 = FMath::Clamp(W.RunUpStraightCm, 0.0, FMath::Max(0.0, LengthCm));
					const double L1 = FMath::Max(0.0, LengthCm - L2);
					double Peak1 = V0c;
					const double T1 = L1 > 0.0 ? SolveTrapezoidTimeSec(L1, V0c, C, C, Au, Ad, Peak1) : 0.0;
					const double Top = FMath::Max(KTinySpeedCmS, W.RunUpTopCmS);
					const double VS = FMath::Min(Peak1, Top); // (a cruise above the top - never planned - enters the run-up at the top)
					double Peak2 = VS;
					const double T2 = L2 > 0.0 ? SolveTrapezoidTimeSec(L2, VS, Top, Top, W.RunUpAccelCmS2, Ad, Peak2) : 0.0;
					if (OutRunUp)
					{
						OutRunUp->LengthCm = L2;
						OutRunUp->Sec = T2;
						OutRunUp->StartSpeedCmS = VS;
						OutRunUp->EndSpeedCmS = Peak2;
					}
					OutPeak = Peak2;
					return T1 + T2;
				}
				// Route-baker/9 review fix (2026-10-14) - CARRIED SPEED INTO A STOP: the exit walk from a hand-back to a STOP / GOAL starts
				// faster than it can stop in its length. The bake caps its carried seed at the stop ramp, sqrt(2 a_d d)
				// (TheatreRouteTraversal::WalkAfterHandBackIntoStopCmS), and brakes down that ramp onto the mark - so the model drops onto
				// the same curve and arrives AT REST (it used to arrive still moving: the trapezoid's decelerate-only fallback). Only where
				// it binds; a start the ramp allows is the trapezoid, unchanged to the bit. Piece legs only - never a GenAnim leg.
				if (W.bToMark && bEndsAtRest && !W.bFromCarry && V0c > StopRampSpeedCapCmS(LengthCm, Ad))
				{
					return SolveCappedWalkTimeSec(LengthCm, V0c, C, Au, Ad, 0.0, 0.0, OutPeak);
				}
				// Route-baker/9 - THE BAKE'S TAKE-OFF CAP, only where it binds (everything else: the trapezoid, unchanged to the bit).
				// (a) The approach INTO a take-off whose planned slowdown cannot reach the clip's entry speed: the bake drops onto
				//     sqrt(v_entry^2 + 2 a_d d) and brakes down it, arriving AT the entry speed.
				if (!W.bToMark && V0c > V1c && (V0c * V0c - V1c * V1c) / (2.0 * FMath::Max(1.0, Ad)) > LengthCm + 0.5)
				{
					return SolveCappedWalkTimeSec(LengthCm, V0c, C, Au, Ad, V1c, 0.0, OutPeak);
				}
				const double Time = SolveTrapezoidTimeSec(LengthCm, V0c, V1c, C, Au, Ad, OutPeak);
				// (b) The exit walk to a PASS mark with a take-off straight after it: the same cap reaches back over this walk. Only
				//     when the trapezoid's end speed (its highest - it ends at the cruise) is over the cap at the walk's end.
				if (W.bToMark && !bEndsAtRest && Plan.ExitCapEntryCmS >= 0.0)
				{
					const double CapAtEnd = FMath::Sqrt(Plan.ExitCapEntryCmS * Plan.ExitCapEntryCmS + 2.0 * FMath::Max(1.0, Ad) * FMath::Max(0.0, Plan.ExitCapDistAfterCm));
					if (OutPeak > CapAtEnd + 1e-6)
					{
						return SolveCappedWalkTimeSec(LengthCm, V0c, C, Au, Ad, Plan.ExitCapEntryCmS, Plan.ExitCapDistAfterCm, OutPeak);
					}
				}
				return Time;
			};
			// Route-baker/10 - THE RUN-OFF (lead, 2026-10-23: "Run it off"). A walk flagged bRunOff that starts above the cruise (a run-up
			// jump's landing speed, or that speed carried over a PASS mark) slows at A = sprint's stop decel - v(x)^2 = V0^2 - 2 A x - down to
			// the cruise over (V0^2 - C^2) / (2 A), then walks on as any walk from the cruise (BaseWalk). The bake drives the same curve: the
			// sprint gait and a top speed of v(x) through the run-off section, then the leg's gait (UTheatreGenAnimBaker, RUN-OFF).
			// HOW IT COMPOSES WITH A STOP / A TAKE-OFF: the stop ramp sqrt(2 A d) and the take-off cap sqrt(v_e^2 + 2 A d) are the bake's
			// approach shaping at the gait's stop decel - sprint's during the run-off, the SAME A - so either curve lies below the run-off
			// curve along the whole section or nowhere (same slope). A STOP / GOAL within V0^2 / (2 A) (a take-off within (V0^2 - v_e^2) /
			// (2 A)): the speed drops onto that ramp at once (the existing stop-on-the-mark rule, SolveCappedWalkTimeSec) and brakes down it
			// at A onto the mark / to the entry speed, still in the sprint gait. Further away: the run-off ends at the cruise first and the
			// leg's own ramp (its gait's decel) applies to the rest, exactly as before. Walks not flagged, or starting at / under the
			// cruise: BaseWalk, unchanged to the bit.
			auto Walk = [&](const FPieceWalk& W, double LengthCm, double& OutPeak) -> double
			{
				const double V0 = W.bFromCarry ? CarryIn : W.StartCmS;
				if (!W.bRunOff || !(W.RunOffDecelCmS2 > 0.0) || V0 <= C + KINDA_SMALL_NUMBER)
				{
					return BaseWalk(W, LengthCm, OutPeak);
				}
				const double A = W.RunOffDecelCmS2;
				const double L = FMath::Max(0.0, LengthCm);
				const double XRo = (V0 * V0 - C * C) / (2.0 * A);
				auto Report = [&](double Len, double Sec, double EndCmS, bool bStopRamp)
				{
					if (OutRunOff && !OutRunOff->bUsed)
					{
						OutRunOff->bUsed = true;
						OutRunOff->LengthCm = Len;
						OutRunOff->Sec = Sec;
						OutRunOff->StartSpeedCmS = V0;
						OutRunOff->EndSpeedCmS = EndCmS;
						OutRunOff->bOntoStopRamp = bStopRamp;
					}
				};
				double Time = 0.0;
				if (W.bToMark && bEndsAtRest)
				{
					if (L <= V0 * V0 / (2.0 * A))
					{
						Time = SolveCappedWalkTimeSec(L, V0, V0, Au, A, 0.0, 0.0, OutPeak);
						Report(L, Time, OutPeak, true);
						return Time;
					}
				}
				else if (W.bToMark)
				{
					if (Plan.ExitCapEntryCmS >= 0.0)
					{
						const double VE = Plan.ExitCapEntryCmS;
						const double After = FMath::Max(0.0, Plan.ExitCapDistAfterCm);
						if ((V0 * V0 - VE * VE) / (2.0 * A) > L + After)
						{
							Time = SolveCappedWalkTimeSec(L, V0, V0, Au, A, VE, After, OutPeak);
							Report(L, Time, OutPeak, false);
							return Time;
						}
					}
					if (XRo >= L)
					{
						// Still above the cruise at the PASS mark: the carry-out (the next leg's walk runs off the rest).
						const double VEnd = FMath::Sqrt(FMath::Max(0.0, V0 * V0 - 2.0 * A * L));
						OutPeak = VEnd;
						Time = (V0 - VEnd) / A;
						Report(L, Time, VEnd, false);
						return Time;
					}
				}
				else
				{
					const double VE = FMath::Min(W.EndCmS, C);
					if ((V0 * V0 - VE * VE) / (2.0 * A) > L)
					{
						Time = SolveCappedWalkTimeSec(L, V0, V0, Au, A, VE, 0.0, OutPeak);
						Report(L, Time, OutPeak, false);
						return Time;
					}
				}
				// Run off to the cruise, then the ordinary walk from the cruise (the leg's own gait and ramps from here).
				const double T1 = (V0 - C) / A;
				Report(XRo, T1, C, false);
				FPieceWalk Rest = W;
				Rest.bRunOff = false;
				Rest.bFromCarry = false;
				Rest.StartCmS = C;
				return T1 + BaseWalk(Rest, FMath::Max(0.0, L - XRo), OutPeak);
			};
			OutApproachSec = 0.0;
			OutExitSec = 0.0;
			OutLastPeakCmS = 0.0;
			if (Plan.bHasApproach)
			{
				OutApproachSec = Walk(Plan.Approach, ApproachCm, OutLastPeakCmS);
			}
			if (Plan.bHasExit)
			{
				OutExitSec = Walk(Plan.Exit, ExitCm, OutLastPeakCmS);
			}
			return OutApproachSec + OutExitSec;
		}

		/** The slowest cruise a piece leg may walk at: a walk must still reach a clip's entry speed, and (as for every leg) a
		 *  walk starting from the carry-in never models a decel into its own cruise. */
		double PieceLegCruiseFloorCmS(const FPieceLegPlan& Plan, double CarryIn)
		{
			double Floor = KTinySpeedCmS;
			if (Plan.bHasApproach)
			{
				// Route-baker/10: a run-up reaches the take-off speed above the cruise - the walk's cruise need not.
				Floor = Plan.Approach.bRunUp ? Floor : FMath::Max(Floor, Plan.Approach.EndCmS);
				if (Plan.Approach.bFromCarry && !Plan.Approach.bRunOff) // (a run-off carry slows down to the cruise: never a floor)
				{
					Floor = FMath::Max(Floor, CarryIn);
				}
			}
			if (Plan.bHasExit && Plan.Exit.bFromCarry && !Plan.Exit.bRunOff)
			{
				Floor = FMath::Max(Floor, CarryIn);
			}
			return Floor;
		}

		/**
		 *  The cruise C whose walked time (PieceLegWalkTimeSec) equals InTargetWalkSec = authored travel - Plan.ClipSec. Same
		 *  bracket-then-bisect shape as the two bisections above, floored at PieceLegCruiseFloorCmS: a target that needs a
		 *  slower walk than that is out of reach (arrives early). The caller never asks for a negative target (the clip alone
		 *  outlasting the authored time walks at the natural pace instead - see SolveOneLeg).
		 */
		double BisectCruiseForPieceLeg(
			const FPieceLegPlan& Plan, double ApproachCm, double ExitCm, double CarryIn, bool bEndsAtRest, double InTargetWalkSec,
			double Au, double Ad, double UpperBound, double Tol, int32 MaxIter, bool& OutConverged)
		{
			OutConverged = false;
			auto TimeAt = [&](double C)
			{
				double ApproachSec = 0.0, ExitSec = 0.0, Peak = 0.0;
				return PieceLegWalkTimeSec(Plan, ApproachCm, ExitCm, CarryIn, bEndsAtRest, C, Au, Ad, ApproachSec, ExitSec, Peak);
			};

			double Lo = PieceLegCruiseFloorCmS(Plan, CarryIn);
			double Hi = FMath::Max(Lo + 1.0, UpperBound);
			const double TimeAtLo = TimeAt(Lo);
			const double TimeAtHi = TimeAt(Hi);

			// Unlike the two plain bisections, an end of the bracket that already meets the target counts: a piece leg can have
			// no walk at all (take-off on the previous mark, landing on this one), and then TimeAt is 0 for every C.
			if (FMath::Abs(TimeAtLo - InTargetWalkSec) <= Tol)
			{
				OutConverged = true;
				return Lo;
			}
			if (InTargetWalkSec >= TimeAtLo)
			{
				return Lo;
			}
			if (InTargetWalkSec <= TimeAtHi)
			{
				OutConverged = FMath::Abs(TimeAtHi - InTargetWalkSec) <= Tol;
				return Hi;
			}

			double C = 0.5 * (Lo + Hi);
			for (int32 Iter = 0; Iter < MaxIter; ++Iter)
			{
				C = 0.5 * (Lo + Hi);
				const double T = TimeAt(C);
				if (FMath::Abs(T - InTargetWalkSec) <= Tol)
				{
					OutConverged = true;
					return C;
				}
				if (T > InTargetWalkSec)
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

		/** Can a walk of InLengthCm get from InFromCmS to InToCmS with these ramps? (The trapezoid helper silently falls back
		 *  to a one-phase profile when it cannot - right for its time, wrong to report as "arrived at the clip's speed".) */
		bool CanReachSpeed(double InLengthCm, double InFromCmS, double InToCmS, double Au, double Ad)
		{
			const double Need = (InToCmS >= InFromCmS)
				? (InToCmS * InToCmS - InFromCmS * InFromCmS) / (2.0 * FMath::Max(1.0, Au))
				: (InFromCmS * InFromCmS - InToCmS * InToCmS) / (2.0 * FMath::Max(1.0, Ad));
			return Need <= InLengthCm + 0.5; // half a cm: fp slack, far under anything visible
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

	bool AutoGaitCarriesThroughPass(bool bRuleOn, EMarkKind InFromMarkKind, const FString& InGaitName, double InTravelSeconds)
	{
		// ParseGaitName reads no table field: a default table gives the same "auto" verdict the solve's own table does.
		return bRuleOn && InFromMarkKind == EMarkKind::Pass && InTravelSeconds < 0.0 && FGaitTable().ParseGaitName(InGaitName) < 0;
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

	double SolveCappedWalkTimeSec(
		double InLengthCm, double InV0CmS, double InCruiseCmS, double InAccelUpCmS2, double InAccelDownCmS2,
		double InEntryCmS, double InDistAfterCm, double& OutEndSpeedCmS)
	{
		const double Au = FMath::Max(1.0, InAccelUpCmS2);
		const double Ad = FMath::Max(1.0, InAccelDownCmS2);
		const double C = FMath::Max(KTinySpeedCmS, InCruiseCmS);
		const double L = FMath::Max(0.0, InLengthCm);
		const double VE = FMath::Max(0.0, InEntryCmS);
		const double K = VE * VE + 2.0 * Ad * (L + FMath::Max(0.0, InDistAfterCm)); // cap(x)^2 = K - 2 Ad x
		auto Cap = [K, Ad](double X) { return FMath::Sqrt(FMath::Max(0.0, K - 2.0 * Ad * X)); };
		const double V0 = FMath::Min3(FMath::Max(0.0, InV0CmS), C, Cap(0.0)); // a faster start drops onto the cap / the cruise
		auto Acc = [V0, Au](double X) { return FMath::Sqrt(V0 * V0 + 2.0 * Au * X); };

		// Breakpoints where the binding curve can change: accel meets cruise, cap meets cruise, accel meets cap.
		TArray<double, TInlineAllocator<5>> Cuts = { 0.0, L };
		for (const double X : { (C * C - V0 * V0) / (2.0 * Au), (K - C * C) / (2.0 * Ad), (K - V0 * V0) / (2.0 * (Au + Ad)) })
		{
			if (X > 0.0 && X < L)
			{
				Cuts.Add(X);
			}
		}
		Cuts.Sort();
		double Time = 0.0;
		for (int32 I = 0; I + 1 < Cuts.Num(); ++I)
		{
			const double P = Cuts[I];
			const double Q = Cuts[I + 1];
			if (Q - P <= 0.0)
			{
				continue;
			}
			const double M = 0.5 * (P + Q);
			const double A = Acc(M);
			const double Cp = Cap(M);
			if (Cp <= A && Cp <= C)
			{
				Time += (Cap(P) - Cap(Q)) / Ad; // braking down the cap
			}
			else if (A <= C)
			{
				Time += (Acc(Q) - Acc(P)) / Au; // accelerating
			}
			else
			{
				Time += (Q - P) / C; // cruising
			}
		}
		OutEndSpeedCmS = FMath::Min3(Acc(L), C, Cap(L));
		return Time;
	}

	double StopRampSpeedCapCmS(double InDistCm, double InStopDecelCmS2)
	{
		return FMath::Sqrt(2.0 * FMath::Max(1.0, InStopDecelCmS2) * FMath::Max(0.0, InDistCm));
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
		// Only when the moving-start option is on (the default 0 skips this whole block, so a standing start is untouched).
		if (InParams.Leg1StartSpeedCmS != 0.0)
		{
			if (!FMath::IsFinite(InParams.Leg1StartSpeedCmS) || InParams.Leg1StartSpeedCmS < 0.0)
			{
				Result.Warnings.Add(FString::Printf(TEXT("Solve: leg 1's start speed must be a finite speed >= 0 cm/s (got %f)."), InParams.Leg1StartSpeedCmS));
				return Result;
			}
			if (InMarks[0].HoldSeconds > 0.0 || !FMath::IsNearlyZero(InMarks[0].TurnDeltaDeg))
			{
				Result.Warnings.Add(FString::Printf(
					TEXT("Solve: leg 1 cannot start already moving (%.0f cm/s) when START has a hold (%.2fs) or a turn (%.1fdeg) - a moving start passes START without stopping."),
					InParams.Leg1StartSpeedCmS, InMarks[0].HoldSeconds, InMarks[0].TurnDeltaDeg));
				return Result;
			}
		}

		const int32 NumMarks = InMarks.Num();
		const int32 LastMark = NumMarks - 1;
		const int32 NumPoints = InPathedPoints.Num();

		// ---- Traversal pieces (doc 89a X3). TakeOffPieceOfLeg[i] = the piece whose take-off is on leg i; HeadPieceOfLeg[i] = the
		// STRADDLING piece that took off on leg i-1 and lands on leg i. Both index InParams.TraversalPieces or are INDEX_NONE.
		// With the list empty (the default) every entry stays INDEX_NONE and nothing below takes a piece branch.
		TArray<int32> TakeOffPieceOfLeg;
		TakeOffPieceOfLeg.Init(INDEX_NONE, NumMarks);
		TArray<int32> HeadPieceOfLeg;
		HeadPieceOfLeg.Init(INDEX_NONE, NumMarks);
		const bool bHavePieces = InParams.TraversalPieces.Num() > 0;
		for (int32 N = 0; N < InParams.TraversalPieces.Num(); ++N)
		{
			const FTraversalPieceInput& Piece = InParams.TraversalPieces[N];
			const int32 LastTakeOffLeg = Piece.bStraddlesMark ? LastMark - 1 : LastMark;
			if (Piece.ToMarkIndex < 1 || Piece.ToMarkIndex > LastTakeOffLeg)
			{
				Result.Warnings.Add(FString::Printf(TEXT("Solve: traversal piece %d takes off on leg %d - %s run 1 .. %d."), N, Piece.ToMarkIndex,
					Piece.bStraddlesMark ? TEXT("a piece straddling a mark needs a leg after it; its take-off legs") : TEXT("legs"), LastTakeOffLeg));
				return Result;
			}
			if (TakeOffPieceOfLeg[Piece.ToMarkIndex] != INDEX_NONE)
			{
				Result.Warnings.Add(FString::Printf(TEXT("Solve: leg %d carries two traversal take-offs (pieces %d and %d) - at most one per leg."),
					Piece.ToMarkIndex, TakeOffPieceOfLeg[Piece.ToMarkIndex], N));
				return Result;
			}
			const int32 LegFirst = InMarkWaypointIndex[Piece.ToMarkIndex - 1];
			const int32 MarkPoint = InMarkWaypointIndex[Piece.ToMarkIndex];
			if (!Piece.bStraddlesMark)
			{
				if (Piece.TakeOffWaypointIndex < LegFirst || Piece.TakeOffWaypointIndex >= Piece.LandingWaypointIndex
					|| Piece.LandingWaypointIndex > MarkPoint)
				{
					Result.Warnings.Add(FString::Printf(
						TEXT("Solve: traversal piece %d on leg %d: take-off point %d / landing point %d must satisfy %d <= take-off < landing <= %d."),
						N, Piece.ToMarkIndex, Piece.TakeOffWaypointIndex, Piece.LandingWaypointIndex, LegFirst, MarkPoint));
					return Result;
				}
			}
			else
			{
				const int32 NextMarkPoint = InMarkWaypointIndex[Piece.ToMarkIndex + 1];
				if (Piece.TakeOffWaypointIndex < LegFirst || Piece.TakeOffWaypointIndex >= MarkPoint
					|| Piece.LandingWaypointIndex <= MarkPoint || Piece.LandingWaypointIndex > NextMarkPoint)
				{
					Result.Warnings.Add(FString::Printf(
						TEXT("Solve: traversal piece %d straddling mark %d: take-off point %d / landing point %d must satisfy %d <= take-off < %d (the mark) < landing <= %d."),
						N, Piece.ToMarkIndex, Piece.TakeOffWaypointIndex, Piece.LandingWaypointIndex, LegFirst, MarkPoint, NextMarkPoint));
					return Result;
				}
				const FMarkInput& Straddled = InMarks[Piece.ToMarkIndex];
				if (ClassifyMarkKind(Piece.ToMarkIndex, LastMark, Straddled.HoldSeconds, Straddled.TurnDeltaDeg) != EMarkKind::Pass)
				{
					Result.Warnings.Add(FString::Printf(
						TEXT("Solve: traversal piece %d straddles mark %d, which has a hold (%.2fs) or a turn (%.1fdeg) - a mark passed by a clip must be a pass-through mark."),
						N, Piece.ToMarkIndex, Straddled.HoldSeconds, Straddled.TurnDeltaDeg));
					return Result;
				}
			}
			if (!FMath::IsFinite(Piece.SecondsToHandBack) || Piece.SecondsToHandBack <= 0.0
				|| !FMath::IsFinite(Piece.EntrySpeedCmS) || Piece.EntrySpeedCmS < 0.0
				|| !FMath::IsFinite(Piece.ExitSpeedCmS) || Piece.ExitSpeedCmS < 0.0
				|| !FMath::IsFinite(Piece.SecondsToLedge) || Piece.SecondsToLedge < 0.0
				|| Piece.SecondsToLedge > Piece.SecondsToHandBack)
			{
				Result.Warnings.Add(FString::Printf(
					TEXT("Solve: traversal piece %d on leg %d: SecondsToHandBack must be > 0, both speeds finite and >= 0 cm/s, and SecondsToLedge within 0 .. SecondsToHandBack (got %f s, entry %f, exit %f, to ledge %f s)."),
					N, Piece.ToMarkIndex, Piece.SecondsToHandBack, Piece.EntrySpeedCmS, Piece.ExitSpeedCmS, Piece.SecondsToLedge));
				return Result;
			}
			// Route-baker/10: the optional run-up (entered only when set - a piece without one never reads these fields).
			if (Piece.RunUpSpeedCmS != 0.0)
			{
				if (Piece.bStraddlesMark || !FMath::IsFinite(Piece.RunUpSpeedCmS) || Piece.RunUpSpeedCmS < 0.0
					|| !FMath::IsFinite(Piece.RunUpAccelCmS2) || Piece.RunUpAccelCmS2 <= 0.0 || Piece.RunUpGaitIndex < 0 || Piece.RunUpGaitIndex > 2
					|| Piece.RunUpStartWaypointIndex < LegFirst || Piece.RunUpStartWaypointIndex > Piece.TakeOffWaypointIndex)
				{
					Result.Warnings.Add(FString::Printf(
						TEXT("Solve: traversal piece %d on leg %d: a run-up needs the one-leg form, a top speed > 0, an accel > 0, a gait 0..2 and its start point within %d .. the take-off %d (got %s, %f cm/s, %f cm/s2, gait %d, start %d)."),
						N, Piece.ToMarkIndex, LegFirst, Piece.TakeOffWaypointIndex, Piece.bStraddlesMark ? TEXT("straddling") : TEXT("one-leg"),
						Piece.RunUpSpeedCmS, Piece.RunUpAccelCmS2, Piece.RunUpGaitIndex, Piece.RunUpStartWaypointIndex));
					return Result;
				}
			}
			// Route-baker/10: the optional run-off (entered only when set).
			if (Piece.RunOffDecelCmS2 != 0.0)
			{
				if (Piece.bStraddlesMark || !FMath::IsFinite(Piece.RunOffDecelCmS2) || Piece.RunOffDecelCmS2 < 0.0 || Piece.RunOffGaitIndex < 0 || Piece.RunOffGaitIndex > 2)
				{
					Result.Warnings.Add(FString::Printf(
						TEXT("Solve: traversal piece %d on leg %d: a run-off needs the one-leg form, a decel > 0 and a gait 0..2 (got %s, %f cm/s2, gait %d)."),
						N, Piece.ToMarkIndex, Piece.bStraddlesMark ? TEXT("straddling") : TEXT("one-leg"), Piece.RunOffDecelCmS2, Piece.RunOffGaitIndex));
					return Result;
				}
			}
			TakeOffPieceOfLeg[Piece.ToMarkIndex] = N;
			if (Piece.bStraddlesMark)
			{
				HeadPieceOfLeg[Piece.ToMarkIndex + 1] = N;
			}
		}
		// A straddling piece's landing and the next piece's take-off share a leg: the take-off may not come before the landing.
		for (int32 I = 1; I < NumMarks; ++I)
		{
			if (HeadPieceOfLeg[I] != INDEX_NONE && TakeOffPieceOfLeg[I] != INDEX_NONE)
			{
				const FTraversalPieceInput& Head = InParams.TraversalPieces[HeadPieceOfLeg[I]];
				const FTraversalPieceInput& Next = InParams.TraversalPieces[TakeOffPieceOfLeg[I]];
				if (Next.TakeOffWaypointIndex < Head.LandingWaypointIndex)
				{
					Result.Warnings.Add(FString::Printf(
						TEXT("Solve: on leg %d, piece %d takes off (point %d) before piece %d has landed (point %d)."),
						I, TakeOffPieceOfLeg[I], Next.TakeOffWaypointIndex, HeadPieceOfLeg[I], Head.LandingWaypointIndex));
					return Result;
				}
			}
		}

		// Take-off, landing and every pathed point between them stay SHARP: their walkable-radius limit is forced to 0, which
		// both the radius prediction (SelectCornerRadiusCm) and the real RoundCorners read as "cannot be rounded". Built only
		// with pieces - otherwise EffectiveMaxRadiiCm IS the caller's view, so a no-piece solve reads exactly what it always did.
		TArray<float> PieceMaxRadiiCm;
		TConstArrayView<float> EffectiveMaxRadiiCm = InMaxWalkableRadiusCm;
		// (A wrong-sized caller array is left alone: RoundCorners then skips rounding altogether and logs why - sharp everywhere.)
		if (bHavePieces && (InMaxWalkableRadiusCm.Num() == NumPoints || InMaxWalkableRadiusCm.Num() == 0))
		{
			if (InMaxWalkableRadiusCm.Num() == NumPoints)
			{
				PieceMaxRadiiCm = TArray<float>(InMaxWalkableRadiusCm.GetData(), InMaxWalkableRadiusCm.Num());
			}
			else
			{
				// No navmesh limit supplied (a test vouching for the space): "no limit" everywhere but the pieces.
				PieceMaxRadiiCm.Init(TNumericLimits<float>::Max(), NumPoints);
			}
			for (const FTraversalPieceInput& Piece : InParams.TraversalPieces)
			{
				// Route-baker/10: a run-up keeps its section sharp from S, so its walked length is its straight length - except S itself when S
				// IS the previous mark (a run-up from the leg's start): that mark's corner belongs to the leg before too and keeps its rounding.
				int32 SharpFrom = Piece.TakeOffWaypointIndex;
				if (Piece.RunUpSpeedCmS > 0.0)
				{
					const bool bStartsAtMark = Piece.RunUpStartWaypointIndex == InMarkWaypointIndex[Piece.ToMarkIndex - 1];
					SharpFrom = FMath::Min(Piece.TakeOffWaypointIndex, Piece.RunUpStartWaypointIndex + (bStartsAtMark ? 1 : 0));
				}
				for (int32 K = SharpFrom; K <= Piece.LandingWaypointIndex; ++K)
				{
					PieceMaxRadiiCm[K] = 0.0f;
				}
			}
			EffectiveMaxRadiiCm = PieceMaxRadiiCm;
		}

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

		// ---- How the pieces cut each leg (FPieceLegPlan): built once, read by every pass. Only legs a piece touches are active.
		auto PathedLengthCm = [&InPathedPoints](int32 From, int32 To)
		{
			double Length = 0.0;
			for (int32 K = From; K < To; ++K)
			{
				Length += FVector::Dist(InPathedPoints[K], InPathedPoints[K + 1]);
			}
			return Length;
		};
		TArray<FPieceLegPlan> LegPlans;
		LegPlans.SetNum(NumMarks); // index 0 unused, mirrors StraightLengthCm
		for (int32 I = 1; I < NumMarks; ++I)
		{
			if (HeadPieceOfLeg[I] == INDEX_NONE && TakeOffPieceOfLeg[I] == INDEX_NONE)
			{
				continue;
			}
			FPieceLegPlan& Plan = LegPlans[I];
			Plan.bActive = true;
			Plan.HeadPiece = HeadPieceOfLeg[I];
			Plan.TakeOffPiece = TakeOffPieceOfLeg[I];

			// Walk the leg in order: where the next walk starts, and at what speed.
			int32 Cursor = InMarkWaypointIndex[I - 1];
			bool bCursorIsCarry = true;
			double CursorCmS = 0.0;
			if (Plan.HeadPiece != INDEX_NONE)
			{
				// The rest of a clip that crossed mark I-1: from the crossing to RECLAIM at its landing.
				const FTraversalPieceInput& Head = InParams.TraversalPieces[Plan.HeadPiece];
				Plan.bStartsInsideClip = true;
				Plan.HeadClipSec = Head.SecondsToHandBack - Head.SecondsToLedge;
				Plan.ClipSec += Plan.HeadClipSec;
				Cursor = Head.LandingWaypointIndex;
				bCursorIsCarry = false;
				CursorCmS = Head.ExitSpeedCmS;
			}
			if (Plan.TakeOffPiece != INDEX_NONE)
			{
				const FTraversalPieceInput& Piece = InParams.TraversalPieces[Plan.TakeOffPiece];
				Plan.bHasApproach = true;
				Plan.Approach.From = Cursor;
				Plan.Approach.To = Piece.TakeOffWaypointIndex;
				Plan.Approach.bFromCarry = bCursorIsCarry;
				Plan.Approach.StartCmS = CursorCmS;
				Plan.Approach.bToMark = false;
				Plan.Approach.EndCmS = Piece.EntrySpeedCmS;
				if (Piece.RunUpSpeedCmS > 0.0)
				{
					// Route-baker/10: the approach ends in the jump's run-up (validated above; S after a head piece's landing checked here).
					if (Piece.RunUpStartWaypointIndex < Cursor)
					{
						Result.Warnings.Add(FString::Printf(TEXT("Solve: traversal piece %d on leg %d: its run-up starts at point %d, before the walk to its take-off does (point %d)."),
							Plan.TakeOffPiece, I, Piece.RunUpStartWaypointIndex, Cursor));
						return Result;
					}
					Plan.Approach.bRunUp = true;
					Plan.Approach.RunUpFrom = Piece.RunUpStartWaypointIndex;
					Plan.Approach.RunUpStraightCm = PathedLengthCm(Piece.RunUpStartWaypointIndex, Piece.TakeOffWaypointIndex);
					Plan.Approach.RunUpTopCmS = Piece.RunUpSpeedCmS;
					Plan.Approach.RunUpAccelCmS2 = Piece.RunUpAccelCmS2;
					// The bake's driver brakes at a corner it walks at speed (its own corner cap) - this model does not: say so if the
					// run-up is not straight (the planner lays it on the straight start -> take-off line; a navmesh detour can bend it).
					for (int32 K = Piece.RunUpStartWaypointIndex + 1; K < Piece.TakeOffWaypointIndex; ++K)
					{
						const double TurnDeg = FMath::RadiansToDegrees(ComputeTurnAngleRad(InPathedPoints, K));
						if (TurnDeg >= static_cast<double>(InParams.CornerSettings.MinTurnDeg))
						{
							Result.Warnings.Add(FString::Printf(TEXT("leg %d: the run-up into the %s turns %.0f deg on the way - the bake may brake at that corner, which this timing does not model"),
								I, Piece.Label.IsEmpty() ? TEXT("jump") : *Piece.Label, TurnDeg));
							break;
						}
					}
				}
				if (Piece.bStraddlesMark)
				{
					// The clip is still running when the leg ends: mark I is crossed SecondsToLedge after the take-off.
					Plan.ClipSec += Piece.SecondsToLedge;
					Plan.bEndsInsideClip = true;
				}
				else
				{
					Plan.ClipSec += Piece.SecondsToHandBack;
					Cursor = Piece.LandingWaypointIndex;
					bCursorIsCarry = false;
					CursorCmS = Piece.ExitSpeedCmS;
				}
			}
			if (!Plan.bEndsInsideClip)
			{
				Plan.bHasExit = true;
				Plan.Exit.From = Cursor;
				Plan.Exit.To = InMarkWaypointIndex[I];
				Plan.Exit.bFromCarry = bCursorIsCarry;
				Plan.Exit.StartCmS = CursorCmS;
				Plan.Exit.bToMark = true;
			}
			double Walked = 0.0;
			if (Plan.bHasApproach)
			{
				Plan.Approach.StraightCm = PathedLengthCm(Plan.Approach.From, Plan.Approach.To);
				Walked += Plan.Approach.StraightCm;
			}
			if (Plan.bHasExit)
			{
				Plan.Exit.StraightCm = PathedLengthCm(Plan.Exit.From, Plan.Exit.To);
				Walked += Plan.Exit.StraightCm;
			}
			// The pathed distance the clips cover inside this leg - diagnostic only (the clip moves the root, not the driver).
			Plan.UnwalkedStraightCm = FMath::Max(0.0, StraightLengthCm[I] - Walked);
		}
		// Route-baker/10 - THE RUN-OFF'S REACH (lead "Run it off"; see PieceLegWalkTimeSec): the jump leg's walk from the landing, then over
		// each PASS mark the walk from the carry of the next leg - a plain leg is made active for it (one exit walk from the carry), a leg
		// that takes off (without a run-up, from the carry) runs off on its approach and ends the reach there. Never into a leg with a head
		// piece or a run-up take-off, never past a STOP / GOAL, never into a leg that starts beyond the landing speed's stopping distance.
		// Whether a walk actually runs off is decided as it is solved (its start speed above its cruise). RunOffEndPathed: the bake's reach.
		TArray<int32> RunOffEndPathed;
		RunOffEndPathed.Init(INDEX_NONE, InParams.TraversalPieces.Num());
		for (int32 N = 0; N < InParams.TraversalPieces.Num(); ++N)
		{
			const FTraversalPieceInput& Piece = InParams.TraversalPieces[N];
			const int32 M = Piece.ToMarkIndex;
			if (!(Piece.RunOffDecelCmS2 > 0.0) || !LegPlans[M].bActive || !LegPlans[M].bHasExit || LegPlans[M].Exit.bFromCarry
				|| LegPlans[M].TakeOffPiece != N)
			{
				continue;
			}
			LegPlans[M].Exit.bRunOff = true;
			LegPlans[M].Exit.RunOffDecelCmS2 = Piece.RunOffDecelCmS2;
			RunOffEndPathed[N] = InMarkWaypointIndex[M];
			const double ReachCm = Piece.ExitSpeedCmS * Piece.ExitSpeedCmS / (2.0 * Piece.RunOffDecelCmS2);
			double FromLandingCm = LegPlans[M].Exit.StraightCm; // the landing -> mark M
			for (int32 I = M + 1; I < NumMarks && MarkKinds[I - 1] == EMarkKind::Pass && FromLandingCm < ReachCm; ++I)
			{
				FPieceLegPlan& Next = LegPlans[I];
				if (Next.HeadPiece != INDEX_NONE)
				{
					break;
				}
				if (Next.TakeOffPiece != INDEX_NONE)
				{
					const FTraversalPieceInput& TakeOff = InParams.TraversalPieces[Next.TakeOffPiece];
					if (TakeOff.RunUpSpeedCmS > 0.0 || !Next.bHasApproach || !Next.Approach.bFromCarry)
					{
						break;
					}
					Next.Approach.bRunOff = true;
					Next.Approach.RunOffDecelCmS2 = Piece.RunOffDecelCmS2;
					RunOffEndPathed[N] = TakeOff.TakeOffWaypointIndex;
					break;
				}
				if (!Next.bActive)
				{
					Next.bActive = true;
					Next.bRunOffOnly = true;
					Next.bHasExit = true;
					Next.Exit.From = InMarkWaypointIndex[I - 1];
					Next.Exit.To = InMarkWaypointIndex[I];
					Next.Exit.bFromCarry = true;
					Next.Exit.bToMark = true;
					Next.Exit.StraightCm = StraightLengthCm[I];
					Next.UnwalkedStraightCm = 0.0;
				}
				Next.Exit.bRunOff = true;
				Next.Exit.RunOffDecelCmS2 = Piece.RunOffDecelCmS2;
				RunOffEndPathed[N] = InMarkWaypointIndex[I];
				FromLandingCm += StraightLengthCm[I];
			}
		}

		// Route-baker/9: an exit walk to a PASS mark whose next leg walks on from the carry into a take-off lies under the bake's take-off
		// cap too (the PASS is no action, so the cap reaches back to the hand-back). Bound only where it binds (PieceLegWalkTimeSec).
		// Route-baker/10: a run-off walk from the carry is bound the same way (its run-off branch reads the cap); every other as before.
		for (int32 I = 1; I + 1 < NumMarks; ++I)
		{
			FPieceLegPlan& Here = LegPlans[I];
			const FPieceLegPlan& Next = LegPlans[I + 1];
			if (Here.bActive && Here.bHasExit && (!Here.Exit.bFromCarry || Here.Exit.bRunOff) && MarkKinds[I] == EMarkKind::Pass && Next.bActive && Next.bHasApproach
				&& Next.Approach.bFromCarry && InParams.TraversalPieces.IsValidIndex(Next.TakeOffPiece))
			{
				Here.ExitCapEntryCmS = InParams.TraversalPieces[Next.TakeOffPiece].EntrySpeedCmS;
				Here.ExitCapDistAfterCm = Next.Approach.StraightCm;
			}
		}

		Result.Legs.SetNum(NumMarks); // index 0 unused, mirrors StraightLengthCm

		// ---- ONE leg solve, given this leg's LENGTH (straight on pass 0, rounded thereafter) and the
		// PREVIOUS leg's actually-achieved end speed as carry-in. Sequential in mark order — no circular
		// dependency here; the only circularity in this function is radius <-> length <-> cruise for a
		// SINGLE leg across fixed-point passes, handled by the caller re-invoking this per leg.
		//
		// ApproachCm / ExitCm are read only for a leg a traversal piece touches (its approach / exit walks, straight or rounded
		// like LengthCm, which is then the walks + the pathed distance the clips cover); every other leg ignores them and is
		// solved exactly as before. A leg that starts inside a straddling clip has no carry-in: it starts at the clip's exit.
		auto SolveOneLeg = [&](int32 LegIndex, double LengthCm, double InCarryInCmS, double ApproachCm, double ExitCm) -> FLegResult
		{
			const FPieceLegPlan* Plan = LegPlans[LegIndex].bActive ? &LegPlans[LegIndex] : nullptr;
			const double CarryInCmS = (Plan && Plan->bStartsInsideClip) ? 0.0 : InCarryInCmS;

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
			// Route-baker/11: an auto, blank-travel leg out of a PASS mark keeps the gait it arrives with (Route only; the rule is off on
			// every GenAnim solve). Legs are solved in mark order, so the leg before is already this pass's.
			const bool bCarryGait = LegIndex >= 2 && Result.Legs.IsValidIndex(LegIndex - 1)
				&& AutoGaitCarriesThroughPass(InParams.bAutoGaitCarriesThroughPass, MarkKinds[LegIndex - 1], ToMark.GaitName, ToMark.TravelSeconds);

			// Carry-in clamp (documented limitation — see TheatreGenAnimSolver.h's header note and the
			// build report): a leg never has to decelerate INTO its own cruise from a faster PASS carry-
			// in. If the previous leg left this mark faster than this leg's own target, this solver
			// models the character as having already been at the SLOWER speed for the whole approach,
			// rather than a genuine decel-into-corner ramp. Applied AFTER the cruise is known below.

			const double UpperBoundCmS = 4.0 * InParams.Gaits.Rows[2].NominalCruiseCmS;

			// Traversal-piece legs only: can ANY walk meet the authored time? Measured with the fastest gait's ramps (the most
			// any gait could do); if the cruise it needs is above sprint's natural pace x1.4 - which includes the clip time alone
			// filling the authored time, where it needs the search ceiling - no pace fixes it: walk at the natural pace, arrive
			// late (flagged and warned below). Never evaluated for a leg without a piece.
			const double PieceMaxCruiseCmS = KPieceMaxCruiseOverSprintNominal * InParams.Gaits.Rows[2].NominalCruiseCmS;
			double PieceNeededCruiseCmS = 0.0;
			bool bPieceTimeUnreachable = false;
			if (Plan && bAuthoredTravel)
			{
				bool bConvergedUnused = false;
				PieceNeededCruiseCmS = BisectCruiseForPieceLeg(
					*Plan, ApproachCm, ExitCm, CarryInCmS, bEndsAtRest, ToMark.TravelSeconds - Plan->ClipSec,
					InParams.Gaits.Rows[2].StartAccelCmS2, InParams.Gaits.Rows[2].StopDecelCmS2, UpperBoundCmS,
					InParams.TravelSolveToleranceSec, InParams.MaxTravelSolveIterations, bConvergedUnused);
				bPieceTimeUnreachable = ToMark.TravelSeconds <= Plan->ClipSec || PieceNeededCruiseCmS > PieceMaxCruiseCmS;
			}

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
				else if (bPieceTimeUnreachable)
				{
					// No walk can meet the authored travel around this leg's clip time (see bPieceTimeUnreachable): walk at the
					// gait's natural pace (never a sprint-plus speed) and let the timing block below flag the lateness.
					CruiseCmS = Row.NominalCruiseCmS;
					OutV0 = CarryInCmS;
					OutClamped = CarryInCmS > CruiseCmS + KINDA_SMALL_NUMBER;
					return CruiseCmS;
				}
				else if (Plan)
				{
					// Traversal piece(s): the leg's walks share one cruise and must fill the authored time minus the clip time.
					const double V0Raw = CarryInCmS;
					OutV0 = V0Raw;
					bool bConverged = false;
					CruiseCmS = BisectCruiseForPieceLeg(
						*Plan, ApproachCm, ExitCm, V0Raw, bEndsAtRest, ToMark.TravelSeconds - Plan->ClipSec,
						Row.StartAccelCmS2, Row.StopDecelCmS2, UpperBoundCmS, InParams.TravelSolveToleranceSec,
						InParams.MaxTravelSolveIterations, bConverged);
					OutClamped = V0Raw > CruiseCmS + KINDA_SMALL_NUMBER;
					if (!bConverged)
					{
						Leg.bInfeasible = true;
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: authored travel %.3fs could not be matched exactly around its %.3fs of traversal clip (search bracket [%.0f, %.0f] cm/s) — using %.1f cm/s"),
							LegIndex, ToMark.TravelSeconds, Plan->ClipSec, PieceLegCruiseFloorCmS(*Plan, V0Raw), UpperBoundCmS, CruiseCmS));
					}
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
						bConverged, InParams.bTimedLegMayCruiseBelowCarryIn);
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
						bConverged, InParams.bTimedLegMayCruiseBelowCarryIn);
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
				if (bPieceTimeUnreachable)
				{
					return Row.NominalCruiseCmS; // same rule as SolveAtGait: unreachable around the clip -> natural pace
				}
				if (Plan)
				{
					return BisectCruiseForPieceLeg(
						*Plan, ApproachCm, ExitCm, CarryInCmS, bEndsAtRest, ToMark.TravelSeconds - Plan->ClipSec,
						Row.StartAccelCmS2, Row.StopDecelCmS2, UpperBoundCmS, InParams.TravelSolveToleranceSec,
						InParams.MaxTravelSolveIterations, bConvergedUnused);
				}
				if (bEndsAtRest)
				{
					return BisectCruiseForFixedV1(
						LengthCm, CarryInCmS, 0.0, ToMark.TravelSeconds, Row.StartAccelCmS2, Row.StopDecelCmS2,
						UpperBoundCmS, InParams.TravelSolveToleranceSec, InParams.MaxTravelSolveIterations, bConvergedUnused,
						InParams.bTimedLegMayCruiseBelowCarryIn);
				}
				return BisectCruiseEndingAtOwnCruise(
					LengthCm, CarryInCmS, ToMark.TravelSeconds, Row.StartAccelCmS2, Row.StopDecelCmS2,
					UpperBoundCmS, InParams.TravelSolveToleranceSec, InParams.MaxTravelSolveIterations, bConvergedUnused,
					InParams.bTimedLegMayCruiseBelowCarryIn);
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

			if (bCarryGait)
			{
				// Blank travel (AutoGaitCarriesThroughPass requires it): the carried gait's natural cruise, exactly as an explicit gait's.
				GaitIndex = FMath::Clamp(Result.Legs[LegIndex - 1].GaitIndex, 0, 2);
				CruiseCmS = SolveAtGait(GaitIndex, V0Used, bClamped);
				Leg.GaitStagePasses = 1;
				Leg.bGaitCarried = true;
			}
			else if (!bAuto)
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
			// Leg 1's carry-in is the moving-start speed (FSolveParams::Leg1StartSpeedCmS); with the option off it is 0, which can never
			// clamp, so the PASS carry-in warning below is unchanged for every standing start. Leg 1 gets its own wording.
			// Route-baker/10: a walk from the carry that RUNS OFF a run-up jump's landing speed (PieceLegWalkTimeSec) takes the carry as it
			// is - modelled, so not warned as a clamp.
			const bool bRunOffCarry = Plan && ((Plan->bHasApproach && Plan->Approach.bFromCarry && Plan->Approach.bRunOff)
				|| (!Plan->bHasApproach && Plan->bHasExit && Plan->Exit.bFromCarry && Plan->Exit.bRunOff));
			if (bClamped && LegIndex == 1 && !bRunOffCarry)
			{
				Leg.Warnings.Add(FString::Printf(
					TEXT("leg 1: the moving start (%.0f cm/s at START) exceeds this leg's cruise (%.0f cm/s) - modelled as crossing START at the slower speed"),
					V0Used, CruiseCmS));
			}
			else if (bClamped && !bRunOffCarry)
			{
				Leg.Warnings.Add(FString::Printf(
					TEXT("leg %d: carry-in from the previous leg (%.0f cm/s) exceeds this leg's cruise (%.0f cm/s) — modelled as departing at the slower speed; a decel-into-corner ramp is not modelled by this solver"),
					LegIndex, V0Used, CruiseCmS));
			}

			const double V1Target = bEndsAtRest ? 0.0 : CruiseCmS;
			double PeakReached = 0.0;
			const double V0Final = bRunOffCarry ? V0Used : FMath::Min(V0Used, CruiseCmS);
			double TimeSec = 0.0;
			if (!Plan)
			{
				TimeSec = SolveTrapezoidTimeSec(
					LengthCm, V0Final, V1Target, CruiseCmS, InParams.Gaits.Rows[GaitIndex].StartAccelCmS2,
					InParams.Gaits.Rows[GaitIndex].StopDecelCmS2, PeakReached);
			}
			else
			{
				// [head clip] [approach walk] [clip] [exit walk]. PeakReached is the last walk's end speed - the exit walk's, the
				// leg's carry-out to a PASS mark (unread when the leg ends inside a clip: the next leg starts at that clip's exit).
				const double Au = InParams.Gaits.Rows[GaitIndex].StartAccelCmS2;
				const double Ad = InParams.Gaits.Rows[GaitIndex].StopDecelCmS2;
				Leg.bHasTraversalPiece = !Plan->bRunOffOnly; // (a leg made active only for a run-off carries no piece)
				Leg.bStartsInsideClip = Plan->bStartsInsideClip;
				Leg.bEndsInsideClip = Plan->bEndsInsideClip;
				Leg.ApproachLengthCm = ApproachCm;
				Leg.PieceLengthCm = FMath::Max(0.0, LengthCm - ApproachCm - ExitCm);
				Leg.ExitLengthCm = ExitCm;
				Leg.HeadClipSec = Plan->HeadClipSec;
				Leg.PieceSec = Plan->ClipSec;
				FRunUpWalkOut RunUp;
				FRunOffWalkOut RunOff;
				PieceLegWalkTimeSec(*Plan, ApproachCm, ExitCm, V0Final, bEndsAtRest, CruiseCmS, Au, Ad, Leg.ApproachSec, Leg.ExitSec, PeakReached, &RunUp,
					&RunOff);
				TimeSec = Leg.ApproachSec + Leg.PieceSec + Leg.ExitSec;
				if (RunOff.bUsed)
				{
					// Route-baker/10: the run-off this leg walked (the bake's RUN-OFF section inside it).
					Leg.bHasRunOff = true;
					Leg.RunOffLengthCm = RunOff.LengthCm;
					Leg.RunOffSec = RunOff.Sec;
					Leg.RunOffStartSpeedCmS = RunOff.StartSpeedCmS;
					Leg.RunOffEndSpeedCmS = RunOff.EndSpeedCmS;
					Leg.bRunOffOntoStopRamp = RunOff.bOntoStopRamp;
				}

				auto NameOf = [](const FTraversalPieceInput& InPiece) -> FString
				{
					return InPiece.Label.IsEmpty() ? FString(TEXT("traversal clip")) : InPiece.Label;
				};
				if (bPieceTimeUnreachable)
				{
					Leg.bInfeasible = true;
					if (ToMark.TravelSeconds <= Plan->ClipSec)
					{
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: its %.3fs of traversal clip alone fills the authored travel %.3fs - walking at the natural pace, arrives %.3fs late"),
							LegIndex, Plan->ClipSec, ToMark.TravelSeconds, TimeSec - ToMark.TravelSeconds));
					}
					else
					{
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the authored travel %.3fs around its %.3fs of traversal clip would need a walk faster than %.0f cm/s (sprint's natural pace x%.1f) - walking at the natural pace, arrives %.3fs late"),
							LegIndex, ToMark.TravelSeconds, Plan->ClipSec, PieceMaxCruiseCmS, KPieceMaxCruiseOverSprintNominal,
							TimeSec - ToMark.TravelSeconds));
					}
				}
				else if (bAuthoredTravel && TimeSec < ToMark.TravelSeconds - InParams.TravelSolveToleranceSec)
				{
					Leg.bInfeasible = true;
					Leg.Warnings.Add(FString::Printf(
						TEXT("leg %d: the authored travel %.3fs needs a walk slower than %.0f cm/s (a clip's entry speed or the carry-in) - arrives %.3fs early"),
						LegIndex, ToMark.TravelSeconds, PieceLegCruiseFloorCmS(*Plan, V0Final), ToMark.TravelSeconds - TimeSec));
				}
				if (Plan->bHasApproach && Plan->Approach.bRunUp)
				{
					// Route-baker/10 - THE RUN-UP: the take-off speed is what the run-up reaches (its top, or less when its section is too
					// short). Above the leg's cruise by design - none of the clip entry checks below apply (a jump has no clip to enter).
					const FTraversalPieceInput& Piece = InParams.TraversalPieces[Plan->TakeOffPiece];
					Leg.bHasRunUp = true;
					Leg.RunUpLengthCm = RunUp.LengthCm;
					Leg.RunUpSec = RunUp.Sec;
					Leg.RunUpStartSpeedCmS = RunUp.StartSpeedCmS;
					Leg.TakeOffSpeedCmS = RunUp.EndSpeedCmS;
					Leg.ReachableTakeOffSpeedCmS = RunUp.EndSpeedCmS;
					if (RunUp.EndSpeedCmS < Piece.EntrySpeedCmS - KTinySpeedCmS)
					{
						// Read by the planner's one re-plan (TheatreRouteTraversal step 4c): the arc is then planned at what this reaches.
						Leg.TakeOffShortOfEntryPiece = Plan->TakeOffPiece;
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the %.0fcm run-up into the %s reaches %.0f of its planned %.0f cm/s take-off speed (from %.0f cm/s where it starts)"),
							LegIndex, RunUp.LengthCm, *NameOf(Piece), RunUp.EndSpeedCmS, Piece.EntrySpeedCmS, RunUp.StartSpeedCmS));
					}
				}
				else if (Plan->bHasApproach)
				{
					const FTraversalPieceInput& Piece = InParams.TraversalPieces[Plan->TakeOffPiece];
					const double ApproachStart = Plan->Approach.bFromCarry ? FMath::Min(V0Final, CruiseCmS) : FMath::Min(Plan->Approach.StartCmS, CruiseCmS);
					Leg.TakeOffSpeedCmS = FMath::Min(Piece.EntrySpeedCmS, CruiseCmS);
					Leg.ReachableTakeOffSpeedCmS = FMath::Min(CruiseCmS, FMath::Sqrt(FMath::Max(0.0, ApproachStart * ApproachStart + 2.0 * FMath::Max(1.0, Au) * ApproachCm)));
					// 2026-10-13 (sc_02 mantle): the APPROACH <-> CLIP rule's input, set whatever the warnings below say - the walk cannot
					// ACCELERATE from its start (rest after a stop / START, or a pass's carry-in) to the take-off speed in the walked
					// approach. Decelerating onto a slower entry is not this case (a standing clip would only make it worse).
					if (Leg.TakeOffSpeedCmS > ApproachStart + KINDA_SMALL_NUMBER && !CanReachSpeed(ApproachCm, ApproachStart, Leg.TakeOffSpeedCmS, Au, Ad))
					{
						Leg.TakeOffShortOfEntryPiece = Plan->TakeOffPiece;
					}
					if (Piece.EntrySpeedCmS > CruiseCmS + KINDA_SMALL_NUMBER)
					{
						Leg.bInfeasible = true;
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the %s enters at %.0f cm/s, faster than this leg's cruise (%.0f cm/s) - modelled as taking off at the slower speed; the clip starts slower than it was cut for"),
							LegIndex, *NameOf(Piece), Piece.EntrySpeedCmS, CruiseCmS));
					}
					else if (!CanReachSpeed(ApproachCm, ApproachStart, Leg.TakeOffSpeedCmS, Au, Ad))
					{
						Leg.bInfeasible = true;
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the %.0fcm walk to the take-off is too short to go from %.0f to the %s's entry speed %.0f cm/s"),
							LegIndex, ApproachCm, ApproachStart, *NameOf(Piece), Leg.TakeOffSpeedCmS));
					}
				}
				if (Plan->bHasExit && !Plan->Exit.bFromCarry && Plan->Exit.bRunOff)
				{
					// Route-baker/10 - THE RUN-OFF from a run-up jump's landing: modelled (PieceLegWalkTimeSec), so nothing here is a clamp.
					Leg.LandingSpeedCmS = Plan->Exit.StartCmS;
					if (RunOff.bUsed && RunOff.bOntoStopRamp)
					{
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: mark %d is %.0fcm past the landing, inside the %.0f cm/s run-off's stopping distance - it slows at once to the stop ramp's %.0f cm/s and brakes onto the mark at %.1f cm/s2"),
							LegIndex, LegIndex, ExitCm, Plan->Exit.StartCmS, StopRampSpeedCapCmS(ExitCm, Plan->Exit.RunOffDecelCmS2), Plan->Exit.RunOffDecelCmS2));
					}
				}
				else if (Plan->bHasExit && !Plan->Exit.bFromCarry)
				{
					Leg.LandingSpeedCmS = FMath::Min(Plan->Exit.StartCmS, CruiseCmS);
					if (Plan->Exit.StartCmS > CruiseCmS + KINDA_SMALL_NUMBER)
					{
						// The carry-in clamp's own simplification, one boundary further on - warned the same way, not flagged.
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the traversal clip lands at %.0f cm/s, faster than this leg's cruise (%.0f cm/s) - modelled as leaving the landing at the slower speed"),
							LegIndex, Plan->Exit.StartCmS, CruiseCmS));
					}
					// No exit walk at all (the landing IS the mark: a mantle / climb landing at or past it, lead ruling 2026-10-13 - or within
					// 1 cm of it, as before): the mark is arrived at the hand-back, where the clip leaves the character standing; there is no
					// walk to stop, so there is nothing infeasible to warn about.
					const bool bLandingIsMark = Plan->Exit.From == Plan->Exit.To;
					if (bEndsAtRest && !bLandingIsMark && !CanReachSpeed(ExitCm, Leg.LandingSpeedCmS, 0.0, Au, Ad))
					{
						Leg.bInfeasible = true;
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the %.0fcm walk from the landing is too short to stop from %.0f cm/s before mark %d - modelled (as the bake drives it) leaving the landing at the stop ramp's %.0f cm/s"),
							LegIndex, ExitCm, Leg.LandingSpeedCmS, LegIndex, StopRampSpeedCapCmS(ExitCm, Ad)));
					}
				}
				const int32 TouchingPieces[2] = { Plan->HeadPiece, Plan->TakeOffPiece };
				for (const int32 Touching : TouchingPieces)
				{
					if (Touching == INDEX_NONE)
					{
						continue;
					}
					const FTraversalPieceInput& Piece = InParams.TraversalPieces[Touching];
					if (Piece.ClipGaitIndex != INDEX_NONE && Piece.ClipGaitIndex != GaitIndex)
					{
						Leg.Warnings.Add(FString::Printf(
							TEXT("leg %d: the %s was chosen for %s but the leg solved to %s"),
							LegIndex, *NameOf(Piece), *InParams.Gaits.Rows[FMath::Clamp(Piece.ClipGaitIndex, 0, 2)].Name,
							*InParams.Gaits.Rows[GaitIndex].Name));
					}
				}
			}

			Leg.StartSpeedCmS = V0Final;
			Leg.EndSpeedCmS = PeakReached;
			Leg.TravelSecondsSolved = TimeSec;

			if (!bEndsAtRest && PeakReached < CruiseCmS - 1.0 && !(Plan && Plan->bEndsInsideClip))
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
			// Leg 1's carry-in: 0 = the character starts the take at rest on the START mark (the default); the moving-start option
			// (doc 85, the run-up) sets the speed it crosses START with. Site 1 of 3 - the fixed point below reads it at both others.
			double CarryIn = InParams.Leg1StartSpeedCmS;
			for (int32 I = 1; I < NumMarks; ++I)
			{
				Result.Legs[I] = SolveOneLeg(I, StraightLengthCm[I], CarryIn,
					LegPlans[I].bHasApproach ? LegPlans[I].Approach.StraightCm : 0.0, LegPlans[I].bHasExit ? LegPlans[I].Exit.StraightCm : 0.0);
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
					EffectiveMaxRadiiCm, Turn);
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

				// A leg a traversal piece touches: the same bookkeeping per walked span (take-off, landing and anything between
				// have radius 0, so a span's clip end adds nothing), re-solved whatever its travel - the time is the walks plus the
				// clip time, not one trapezoid.
				if (LegPlans[I].bActive)
				{
					const FPieceLegPlan& Plan = LegPlans[I];
					auto RoundedSpanCm = [&](int32 From, int32 To, double Straight)
					{
						double Span = Straight;
						for (int32 K = From + 1; K < To; ++K)
						{
							if (CornerRadiusCm[K] > 0.0)
							{
								Span += CornerArcLenCm[K] - 2.0 * CornerTangentCm[K];
							}
						}
						if (From != To && CornerRadiusCm[From] > 0.0)
						{
							Span += 0.5 * CornerArcLenCm[From] - CornerTangentCm[From];
						}
						if (From != To && CornerRadiusCm[To] > 0.0)
						{
							Span += 0.5 * CornerArcLenCm[To] - CornerTangentCm[To];
						}
						return FMath::Max(0.0, Span);
					};
					const double ApproachCm = Plan.bHasApproach ? RoundedSpanCm(Plan.Approach.From, Plan.Approach.To, Plan.Approach.StraightCm) : 0.0;
					const double ExitCm = Plan.bHasExit ? RoundedSpanCm(Plan.Exit.From, Plan.Exit.To, Plan.Exit.StraightCm) : 0.0;
					const double PrevCruise = Result.Legs[I].CruiseCmS;
					const double CarryIn = (I > 1 && MarkKinds[I - 1] == EMarkKind::Pass) ? Result.Legs[I - 1].EndSpeedCmS
						: (I == 1 ? InParams.Leg1StartSpeedCmS : 0.0);
					Result.Legs[I] = SolveOneLeg(I, ApproachCm + Plan.UnwalkedStraightCm + ExitCm, CarryIn, ApproachCm, ExitCm);
					if (Result.Legs[I].bAuthoredTravel)
					{
						MaxCruiseDeltaCmS = FMath::Max(MaxCruiseDeltaCmS, FMath::Abs(Result.Legs[I].CruiseCmS - PrevCruise));
					}
					continue;
				}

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
				// Route-baker/11: a carried gait follows the leg before it - re-solved if that leg's gait moved this pass (only an authored-
				// travel auto leg's staging can move it; never on a GenAnim solve, where nothing carries).
				const bool bCarriedGaitMoved = Result.Legs[I].bGaitCarried && Result.Legs[I].GaitIndex != Result.Legs[I - 1].GaitIndex;
				if (Result.Legs[I].bAuthoredTravel || bCarriedGaitMoved)
				{
					// Site 2 of 3: leg 1 carries the moving-start speed (0 = standing start, as before), later legs a PASS carry-in.
					const double CarryIn = (I > 1 && MarkKinds[I - 1] == EMarkKind::Pass) ? Result.Legs[I - 1].EndSpeedCmS
						: (I == 1 ? InParams.Leg1StartSpeedCmS : 0.0);
					Result.Legs[I] = SolveOneLeg(I, Rounded, CarryIn, 0.0, 0.0);
					MaxCruiseDeltaCmS = FMath::Max(MaxCruiseDeltaCmS, FMath::Abs(Result.Legs[I].CruiseCmS - PrevCruise));
				}
				else
				{
					Result.Legs[I].RoundedLengthCm = Rounded;
					double Peak = 0.0;
					const bool bEndsAtRest = (MarkKinds[I] == EMarkKind::Stop || MarkKinds[I] == EMarkKind::Goal);
					// Site 3 of 3: the same carry-in rule as site 2.
					const double CarryIn = (I > 1 && MarkKinds[I - 1] == EMarkKind::Pass) ? Result.Legs[I - 1].EndSpeedCmS
						: (I == 1 ? InParams.Leg1StartSpeedCmS : 0.0);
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
			DrivenPoints, &DrivenActions, EffectiveMaxRadiiCm,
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
		// Route-baker/10: a run-up's section is driven at the run-up's top speed and gait - the driven points after S up to the take-off
		// (the speed / gait of the point being walked TOWARD, the bake's rule). Only pieces with a run-up: nothing changes for any other.
		for (const FTraversalPieceInput& Piece : InParams.TraversalPieces)
		{
			if (!(Piece.RunUpSpeedCmS > 0.0))
			{
				continue;
			}
			for (int32 D = 0; D < Result.DrivenPoints.Num(); ++D)
			{
				const int32 Source = Result.DrivenSourceIndex.IsValidIndex(D) ? Result.DrivenSourceIndex[D] : D;
				if (Source > Piece.RunUpStartWaypointIndex && Source <= Piece.TakeOffWaypointIndex)
				{
					Result.DrivenLegSpeedCmS[D] = static_cast<float>(Piece.RunUpSpeedCmS);
					Result.DrivenLegGaitIndex[D] = static_cast<uint8>(FMath::Clamp(Piece.RunUpGaitIndex, 0, 2));
				}
			}
		}
		if (bHavePieces)
		{
			// RoundCorners reads a piece point's forced 0 radius as "could NOT be rounded (walkable radius 0.0cm)" - say what
			// actually kept it sharp instead of blaming the navmesh.
			for (const FTraversalPieceInput& Piece : InParams.TraversalPieces)
			{
				for (int32 K = Piece.RunUpSpeedCmS > 0.0 ? FMath::Min(Piece.RunUpStartWaypointIndex, Piece.TakeOffWaypointIndex) : Piece.TakeOffWaypointIndex;
					K <= Piece.LandingWaypointIndex; ++K)
				{
					const FString Prefix = FString::Printf(TEXT("corner %d: "), K);
					for (FString& Line : RoundLog)
					{
						if (Line.StartsWith(Prefix) && Line.Contains(TEXT("could NOT be rounded")))
						{
							Line = FString::Printf(TEXT("corner %d: traversal piece on leg %d (take-off %d .. landing %d) - kept sharp"),
								K, Piece.ToMarkIndex, Piece.TakeOffWaypointIndex, Piece.LandingWaypointIndex);
						}
					}
				}
			}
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

		// ---- Where and when each traversal piece happens: hand-off = the previous mark's departure + the approach walk. For a
		// straddling piece the straddled mark's arrival (its leg = approach + SecondsToLedge) IS CrossingTimeSec by construction.
		Result.TraversalPieces.SetNum(InParams.TraversalPieces.Num());
		for (int32 N = 0; N < InParams.TraversalPieces.Num(); ++N)
		{
			const FTraversalPieceInput& Piece = InParams.TraversalPieces[N];
			const FLegResult& Leg = Result.Legs[Piece.ToMarkIndex];
			FTraversalPieceResult& PieceRes = Result.TraversalPieces[N];
			PieceRes.ToMarkIndex = Piece.ToMarkIndex;
			PieceRes.bStraddlesMark = Piece.bStraddlesMark;
			// Leg.HeadClipSec: a straddling clip from the previous leg that lands before this take-off.
			PieceRes.TakeOffTimeSec = Result.Marks[Piece.ToMarkIndex - 1].DepartureTimeSec + Leg.HeadClipSec + Leg.ApproachSec;
			PieceRes.CrossingTimeSec = PieceRes.TakeOffTimeSec + Piece.SecondsToLedge;
			PieceRes.LandingTimeSec = PieceRes.TakeOffTimeSec + Piece.SecondsToHandBack;
			PieceRes.TakeOffUE = InPathedPoints[Piece.TakeOffWaypointIndex];
			PieceRes.LandingUE = InPathedPoints[Piece.LandingWaypointIndex];
			PieceRes.TakeOffDrivenIndex = Result.DrivenSourceIndex.IndexOfByKey(Piece.TakeOffWaypointIndex);
			PieceRes.LandingDrivenIndex = Result.DrivenSourceIndex.IndexOfByKey(Piece.LandingWaypointIndex);
			if (Piece.RunUpSpeedCmS > 0.0 && Leg.bHasRunUp)
			{
				// Route-baker/10: S is the take-off minus the run-up's own time (the run-up section is the approach's last part).
				PieceRes.RunUpStartTimeSec = PieceRes.TakeOffTimeSec - Leg.RunUpSec;
				const int32 SDriven = Result.DrivenSourceIndex.IndexOfByKey(Piece.RunUpStartWaypointIndex);
				// (a rounded S maps several arc samples to its source: only an unrounded, single S is reported as a driven point)
				PieceRes.RunUpStartDrivenIndex = SDriven != INDEX_NONE && Result.DrivenSourceIndex.FindLast(Piece.RunUpStartWaypointIndex) == SDriven ? SDriven : INDEX_NONE;
			}
			if (RunOffEndPathed.IsValidIndex(N) && RunOffEndPathed[N] != INDEX_NONE)
			{
				// Route-baker/10: the last driven point the run-off may head for (arc samples map to their corner: the last one of the end's).
				for (int32 D = 0; D < Result.DrivenSourceIndex.Num(); ++D)
				{
					if (Result.DrivenSourceIndex[D] <= RunOffEndPathed[N])
					{
						PieceRes.RunOffEndDrivenIndex = D;
					}
				}
			}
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

	void ShiftSolveTimes(FSolveResult& InOutResult, double InOffsetSec)
	{
		// Doc 103: an exact no-op at 0 (every caller without a pre-shot start), so no time is ever touched for them.
		if (InOffsetSec == 0.0 || !FMath::IsFinite(InOffsetSec))
		{
			return;
		}
		for (FMarkResult& M : InOutResult.Marks)
		{
			M.ArrivalTimeSec += InOffsetSec;
			M.DepartureTimeSec += InOffsetSec;
		}
		for (FTraversalPieceResult& P : InOutResult.TraversalPieces)
		{
			P.TakeOffTimeSec += InOffsetSec;
			P.CrossingTimeSec += InOffsetSec;
			P.LandingTimeSec += InOffsetSec;
			if (P.RunUpStartTimeSec != 0.0 || P.RunUpStartDrivenIndex != INDEX_NONE)
			{
				P.RunUpStartTimeSec += InOffsetSec;
			}
		}
	}

	double StopRampChainTimeSec(double InSCm, double InTotalCm, double InV0CmS, double InCruiseCmS, double InAccelUpCmS2,
		double InStopDecelCmS2, double& OutSpeedCmS)
	{
		const double Au = FMath::Max(1.0, InAccelUpCmS2);
		const double Ad = FMath::Max(1.0, InStopDecelCmS2);
		const double L = FMath::Max(0.0, InTotalCm);
		const double C = FMath::Max(KINDA_SMALL_NUMBER, InCruiseCmS);
		const double S = FMath::Clamp(InSCm, 0.0, L);
		auto Ramp = [&](double X) { return FMath::Sqrt(2.0 * Ad * FMath::Max(0.0, L - X)); };
		// A faster start drops onto the lower of cruise / ramp at once (the bake's integrator brakes at 4000 cm/s2: ~instant).
		const double V0 = FMath::Clamp(InV0CmS, 0.0, FMath::Min(C, Ramp(0.0)));
		auto Accel = [&](double X) { return FMath::Sqrt(V0 * V0 + 2.0 * Au * X); };

		// Breakpoints: the climb meets the cruise at SA, the ramp drops below the cruise at SR, the climb meets the ramp at SX.
		const double SA = (C * C - V0 * V0) / (2.0 * Au);
		const double SR = L - (C * C) / (2.0 * Ad);
		const double SX = FMath::Max(0.0, (2.0 * Ad * L - V0 * V0) / (2.0 * (Au + Ad)));
		const bool bCruises = SA < SR; // reaches the cruise before the ramp binds
		const double EndAccel = bCruises ? FMath::Max(0.0, SA) : SX;
		const double EndCruise = bCruises ? SR : SX;

		double T = 0.0;
		// Accelerate [0, EndAccel].
		const double A1 = FMath::Min(S, EndAccel);
		T += (Accel(A1) - V0) / Au;
		if (S <= EndAccel)
		{
			OutSpeedCmS = Accel(S);
			return T;
		}
		// Cruise [EndAccel, EndCruise].
		const double C1 = FMath::Min(S, EndCruise);
		T += (C1 - EndAccel) / C;
		if (S <= EndCruise)
		{
			OutSpeedCmS = C;
			return T;
		}
		// Ramp [EndCruise, S].
		T += (Ramp(EndCruise) - Ramp(S)) / Ad;
		OutSpeedCmS = Ramp(S);
		return T;
	}

	int32 ApplyStopRampAcrossPass(FSolveResult& InOutResult, const FGaitTable& InGaits)
	{
		const int32 NumMarks = InOutResult.Marks.Num();
		if (NumMarks < 3 || InOutResult.Legs.Num() != NumMarks)
		{
			return 0;
		}
		auto IsRest = [](EMarkKind K) { return K == EMarkKind::Stop || K == EMarkKind::Goal; };
		auto PlainLeg = [](const FLegResult& L)
		{
			return !L.bAuthoredTravel && !L.bHasTraversalPiece && !L.bHasRunOff && !L.bStartsInsideClip && !L.bEndsInsideClip
				&& L.ApproachLengthCm == 0.0 && L.ExitLengthCm == 0.0 && L.PieceLengthCm == 0.0;
		};

		int32 Chains = 0;
		int32 From = 0; // the chain's first mark: START or the previous rest mark
		for (int32 J = 1; J < NumMarks; ++J)
		{
			if (!IsRest(InOutResult.Marks[J].Kind))
			{
				continue;
			}
			const int32 A = From;
			From = J;
			if (J - A < 2)
			{
				continue; // no PASS between: Solve()'s own leg is the whole walk
			}
			const FLegResult& Last = InOutResult.Legs[J];
			const int32 Gait = Last.GaitIndex;
			if (Gait < 0 || Gait > 2)
			{
				continue;
			}
			const double Au = InGaits.Rows[Gait].StartAccelCmS2;
			const double Ad = InGaits.Rows[Gait].StopDecelCmS2;
			bool bEligible = true;
			double TotalCm = 0.0;
			for (int32 K = A + 1; K <= J && bEligible; ++K)
			{
				const FLegResult& L = InOutResult.Legs[K];
				bEligible = PlainLeg(L) && L.GaitIndex == Gait && FMath::IsNearlyEqual(L.CruiseCmS, Last.CruiseCmS, 0.01);
				if (K < J)
				{
					const FMarkResult& P = InOutResult.Marks[K];
					bEligible = bEligible && P.Kind == EMarkKind::Pass && FMath::IsNearlyEqual(P.DepartureTimeSec, P.ArrivalTimeSec, 1e-9);
				}
				TotalCm += L.RoundedLengthCm;
			}
			// The trigger: the leg into the rest mark carries in faster than its own stop ramp allows - Solve()'s decelerate-only branch.
			if (!bEligible || !(Last.StartSpeedCmS > StopRampSpeedCapCmS(Last.RoundedLengthCm, Ad) + 0.5))
			{
				continue;
			}

			const double V0 = InOutResult.Legs[A + 1].StartSpeedCmS;
			const double C = Last.CruiseCmS;
			const double Depart = InOutResult.Marks[A].DepartureTimeSec;
			double OldTotal = 0.0;
			double NewTotal = 0.0;
			double PrevT = 0.0;
			double PrevV = 0.0;
			StopRampChainTimeSec(0.0, TotalCm, V0, C, Au, Ad, PrevV);
			double AlongCm = 0.0;
			for (int32 K = A + 1; K <= J; ++K)
			{
				FLegResult& L = InOutResult.Legs[K];
				AlongCm += L.RoundedLengthCm;
				double V = 0.0;
				const double T = StopRampChainTimeSec(K == J ? TotalCm : AlongCm, TotalCm, V0, C, Au, Ad, V);
				OldTotal += L.TravelSecondsSolved;
				L.TravelSecondsSolved = T - PrevT;
				L.StartSpeedCmS = PrevV;
				L.EndSpeedCmS = K == J ? 0.0 : V;
				NewTotal = T;
				if (K < J)
				{
					InOutResult.Marks[K].ArrivalTimeSec = Depart + T;
					InOutResult.Marks[K].DepartureTimeSec = Depart + T;
				}
				PrevT = T;
				PrevV = V;
			}
			const double Delta = NewTotal - OldTotal;
			const FString Note = FString::Printf(
				TEXT("legs %d-%d: the stop at mark %d is braked across the PASS mark(s) before it (a %s stop from %.0f cm/s needs %.0f cm, the last leg is %.0f cm) - re-timed as one walk of %.0f cm, %+.3f s"),
				A + 1, J, J, *InGaits.Rows[Gait].Name, C, C * C / (2.0 * FMath::Max(1.0, Ad)), Last.RoundedLengthCm, TotalCm, Delta);
			InOutResult.Legs[J].Warnings.Add(Note);
			InOutResult.Warnings.Add(Note);
			// Everything from the rest mark on moves by the chain's change.
			for (int32 M = J; M < NumMarks; ++M)
			{
				InOutResult.Marks[M].ArrivalTimeSec += Delta;
				InOutResult.Marks[M].DepartureTimeSec += Delta;
			}
			for (FTraversalPieceResult& P : InOutResult.TraversalPieces)
			{
				if (P.ToMarkIndex > J)
				{
					P.TakeOffTimeSec += Delta;
					P.CrossingTimeSec += Delta;
					P.LandingTimeSec += Delta;
					if (P.RunUpStartTimeSec != 0.0 || P.RunUpStartDrivenIndex != INDEX_NONE)
					{
						P.RunUpStartTimeSec += Delta;
					}
				}
			}
			++Chains;
		}
		return Chains;
	}
}
