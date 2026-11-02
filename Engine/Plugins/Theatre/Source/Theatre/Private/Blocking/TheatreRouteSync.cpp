// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteSync.h"

namespace TheatreRouteSync
{
	namespace
	{
		// Unity blobs merge anonymous namespaces: every helper here carries a Sync prefix.
		using TheatreGenAnimSolver::FMarkInput;
		using TheatreGenAnimSolver::FLegResult;
		using TheatreGenAnimSolver::FSolveResult;

		const TCHAR* const GSyncGaitNames[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
		const TCHAR* const GSyncGaitPhrases[3] = { TEXT("a walk"), TEXT("a run"), TEXT("a sprint") };

		/** A leg is "all clip" (nothing to walk faster or slower) below this much walk time. */
		constexpr double GSyncMinWalkSec = 1e-3;
		/** Travel-time searches stop when the bracket is this narrow (s) - two orders under one frame. */
		constexpr double GSyncTravelSearchTolSec = 1e-5;
		constexpr int32 GSyncMaxSearchIterations = 60;
		/** Two travel times this close are the same (s): no knob is fed for a leg whose choice equals its plain solve. */
		constexpr double GSyncSameTravelSec = 1e-4;
		/** A measured limit this close to the plain travel is snapped onto it (s): ten times the solver's 1 ms authored-time tolerance,
		 *  still a quarter of a frame. See SyncMeasureSpan. */
		constexpr double GSyncPlainSnapSec = 0.01;

		/** The fixed geometry every candidate is solved on (the follower's path, radii and params - only marks vary). */
		struct FSyncSolver
		{
			const FFollowerSolve& Follower;
			int32 Calls = 0;

			explicit FSyncSolver(const FFollowerSolve& InFollower) : Follower(InFollower) {}

			FSolveResult Run(const TArray<FMarkInput>& Marks)
			{
				++Calls;
				return TheatreGenAnimSolver::Solve(Marks, Follower.PathedPoints, Follower.MarkWaypointIndex,
					TConstArrayView<float>(Follower.MaxWalkableRadiusCm), Follower.Params);
			}
		};

		/** The travel times one gait can walk a leg in: [MinTravel (at its ceiling), MaxTravel (at its floor)]. */
		struct FSyncGaitSpan
		{
			int32 Gait = 0;
			double FloorCmS = 0.0;
			double CeilingCmS = 0.0;
			double MinTravel = 0.0;
			double MaxTravel = 0.0;
		};

		struct FSyncFlexLeg
		{
			int32 Mark = INDEX_NONE;
			/** Explicit gait -> that one; auto -> walk, run, sprint. */
			TArray<int32> AllowedGaits;
			/** A clip take-off on this leg needs at least its entry speed (a run-up's top is not a floor - see the header). */
			double EntryFloorCmS = 0.0;
			double ClipSec = 0.0;
			double WalkSec = 0.0;
			double PlainTravel = 0.0;
			int32 PlainGait = 0;
			double PlainCruise = 0.0;
			/** Ascending gait order. */
			TArray<FSyncGaitSpan> Spans;
			double Chosen = 0.0;
			int32 ChosenSpan = INDEX_NONE;

			double FastestTravel() const
			{
				double T = TNumericLimits<double>::Max();
				for (const FSyncGaitSpan& S : Spans)
				{
					T = FMath::Min(T, S.MinTravel);
				}
				return T;
			}

			double SlowestTravel() const
			{
				double T = -TNumericLimits<double>::Max();
				for (const FSyncGaitSpan& S : Spans)
				{
					T = FMath::Max(T, S.MaxTravel);
				}
				return T;
			}

			/** The legal travel nearest Desired (a leg whose wish no gait walks takes the nearest edge), and the span it lies in - the
			 *  LOWEST gait that walks it (the solver's own staging order for an authored auto leg). Monotone in Desired. */
			double Project(double Desired, int32& OutSpan) const
			{
				OutSpan = INDEX_NONE;
				double Best = Desired;
				double BestDistance = TNumericLimits<double>::Max();
				for (int32 S = 0; S < Spans.Num(); ++S)
				{
					const double Clamped = FMath::Clamp(Desired, Spans[S].MinTravel, Spans[S].MaxTravel);
					const double Distance = FMath::Abs(Clamped - Desired);
					if (Distance < BestDistance - 1e-12)
					{
						BestDistance = Distance;
						Best = Clamped;
						OutSpan = S;
					}
				}
				return Best;
			}
		};

		FString SyncMarkName(const FFollowerSolve& Follower, int32 Index)
		{
			if (Follower.MarkNames.IsValidIndex(Index) && !Follower.MarkNames[Index].IsEmpty())
			{
				return Follower.MarkNames[Index];
			}
			return FString::Printf(TEXT("mark %d"), Index);
		}

		/**
		 * The legal travel times of one flexible leg in one gait, measured on the solver with every other mark as in Context: the shortest
		 * travel the gait walks at or under its ceiling with the time MET, and the longest at or over its floor with the time met. Each edge
		 * is a monotone predicate in the travel (a faster cruise for a shorter time), so a bisection finds it exactly - the solver is never
		 * modelled here, only asked.
		 */
		bool SyncMeasureSpan(FSyncSolver& Solver, const TArray<FMarkInput>& Context, const FSyncFlexLeg& Leg, int32 Gait, double TimeTolSec,
			FSyncGaitSpan& Out)
		{
			double Floor = 0.0;
			double Ceiling = 0.0;
			GaitSpeedLimits(Solver.Follower.Params.Gaits, Gait, Floor, Ceiling);
			Floor = FMath::Max(Floor, Leg.EntryFloorCmS);
			if (!(Floor <= Ceiling))
			{
				return false;
			}

			TArray<FMarkInput> Marks = Context;
			Marks[Leg.Mark].GaitName = GSyncGaitNames[Gait];
			auto Eval = [&](double Travel, FLegResult& OutLeg) -> bool
			{
				Marks[Leg.Mark].TravelSeconds = Travel;
				const FSolveResult R = Solver.Run(Marks);
				if (!R.bOk || !R.Legs.IsValidIndex(Leg.Mark))
				{
					return false;
				}
				OutLeg = R.Legs[Leg.Mark];
				return true;
			};
			auto TooFast = [&](double Travel) -> bool
			{
				FLegResult L;
				return !Eval(Travel, L) || L.TravelSecondsSolved > Travel + TimeTolSec || L.CruiseCmS > Ceiling;
			};
			auto TooSlow = [&](double Travel) -> bool
			{
				FLegResult L;
				return !Eval(Travel, L) || L.TravelSecondsSolved < Travel - TimeTolSec || L.CruiseCmS < Floor;
			};

			const double Lo = FMath::Max(1e-3, Leg.ClipSec + 1e-3);
			// Far beyond any floor: a sprint leg slowed to a natural walk is ~3.5x its time.
			const double Hi = 8.0 * FMath::Max(Leg.PlainTravel, Lo) + 30.0;

			double MinTravel = Lo;
			if (TooFast(Hi))
			{
				return false;
			}
			if (TooFast(Lo))
			{
				double A = Lo; // too fast
				double B = Hi; // legal on this side
				for (int32 It = 0; It < GSyncMaxSearchIterations && B - A > GSyncTravelSearchTolSec; ++It)
				{
					const double Mid = 0.5 * (A + B);
					(TooFast(Mid) ? A : B) = Mid;
				}
				MinTravel = B;
			}

			double MaxTravel = Hi;
			if (TooSlow(Lo))
			{
				return false;
			}
			if (TooSlow(Hi))
			{
				double A = Lo; // legal on this side
				double B = Hi; // too slow
				for (int32 It = 0; It < GSyncMaxSearchIterations && B - A > GSyncTravelSearchTolSec; ++It)
				{
					const double Mid = 0.5 * (A + B);
					(TooSlow(Mid) ? B : A) = Mid;
				}
				MaxTravel = A;
			}
			// The plain solve is the director's own pace and legal by definition. When a limit IS that pace (a blank walk at its natural
			// cruise = the walk floor; a natural sprint = the sprint ceiling) the bisection lands a hair beside it - the solver meets an
			// authored time only to TravelSolveToleranceSec, so its cruise there reads a fraction of a cm/s off. Snap that edge onto the plain
			// travel, so "cannot go slower" leaves the leg exactly as authored instead of re-feeding it a time 1 ms shorter. Both ways: an
			// edge a hair PAST the plain travel is snapped back too (the bisection can find a cruise a fraction OVER the floor that still meets a
			// time 1 ms longer within tolerance - fed, it arrives earlier than the plain solve; Theatre.Route.Sync.ExplicitGaitStaysInBand).
			if (Gait == Leg.PlainGait && Leg.PlainTravel >= MinTravel - GSyncPlainSnapSec && Leg.PlainTravel <= MaxTravel + GSyncPlainSnapSec)
			{
				MinTravel = FMath::Abs(MinTravel - Leg.PlainTravel) <= GSyncPlainSnapSec ? Leg.PlainTravel : FMath::Min(MinTravel, Leg.PlainTravel);
				MaxTravel = FMath::Abs(MaxTravel - Leg.PlainTravel) <= GSyncPlainSnapSec ? Leg.PlainTravel : FMath::Max(MaxTravel, Leg.PlainTravel);
			}
			if (MinTravel > MaxTravel)
			{
				return false;
			}
			Out.Gait = Gait;
			Out.FloorCmS = Floor;
			Out.CeilingCmS = Ceiling;
			Out.MinTravel = MinTravel;
			Out.MaxTravel = MaxTravel;
			return true;
		}

		void SyncMeasureSpans(FSyncSolver& Solver, const TArray<FMarkInput>& Context, FSyncFlexLeg& Leg, double TimeTolSec)
		{
			Leg.Spans.Reset();
			for (const int32 Gait : Leg.AllowedGaits)
			{
				FSyncGaitSpan Span;
				if (SyncMeasureSpan(Solver, Context, Leg, Gait, TimeTolSec, Span))
				{
					Leg.Spans.Add(Span);
				}
			}
		}

		/**
		 * ONE pace factor k over the legs' walk time: leg i wants ClipSec + k x WalkSec, projected onto what its gaits can walk; the k whose
		 * projected sum is WantSec is found by bisection (the sum is monotone in k). A gait gap can make the sum jump past WantSec: the
		 * remainder is then filled leg by leg inside each leg's chosen span. Sets every leg's Chosen / ChosenSpan.
		 */
		void SyncDistribute(TArray<FSyncFlexLeg>& Legs, double WantSec)
		{
			auto SumAt = [&Legs](double K) -> double
			{
				double Sum = 0.0;
				for (const FSyncFlexLeg& Leg : Legs)
				{
					int32 Span = INDEX_NONE;
					Sum += Leg.Project(Leg.ClipSec + K * Leg.WalkSec, Span);
				}
				return Sum;
			};
			auto AssignAt = [&Legs](double K)
			{
				for (FSyncFlexLeg& Leg : Legs)
				{
					Leg.Chosen = Leg.Project(Leg.ClipSec + K * Leg.WalkSec, Leg.ChosenSpan);
				}
			};

			double KLo = 0.0;
			double KHi = 1.0;
			for (int32 It = 0; It < 40 && SumAt(KHi) < WantSec; ++It)
			{
				KHi *= 2.0;
			}
			double K = 1.0;
			if (WantSec <= SumAt(KLo))
			{
				K = KLo;
			}
			else if (WantSec >= SumAt(KHi))
			{
				K = KHi;
			}
			else
			{
				for (int32 It = 0; It < 100 && KHi - KLo > 1e-12; ++It)
				{
					const double Mid = 0.5 * (KLo + KHi);
					(SumAt(Mid) < WantSec ? KLo : KHi) = Mid;
				}
				K = FMath::Abs(SumAt(KLo) - WantSec) <= FMath::Abs(SumAt(KHi) - WantSec) ? KLo : KHi;
			}
			AssignAt(K);

			double Remainder = WantSec - SumAt(K);
			for (FSyncFlexLeg& Leg : Legs)
			{
				if (FMath::Abs(Remainder) <= GSyncTravelSearchTolSec || !Leg.Spans.IsValidIndex(Leg.ChosenSpan))
				{
					continue;
				}
				const FSyncGaitSpan& Span = Leg.Spans[Leg.ChosenSpan];
				const double Move = FMath::Clamp(Remainder, Span.MinTravel - Leg.Chosen, Span.MaxTravel - Leg.Chosen);
				Leg.Chosen += Move;
				Remainder -= Move;
			}
			// The lowest gait that walks the final time (a fill can move a time into a lower gait's span too).
			for (FSyncFlexLeg& Leg : Legs)
			{
				for (int32 S = 0; S < Leg.Spans.Num(); ++S)
				{
					if (Leg.Chosen >= Leg.Spans[S].MinTravel - 1e-12 && Leg.Chosen <= Leg.Spans[S].MaxTravel + 1e-12)
					{
						Leg.ChosenSpan = S;
						break;
					}
				}
			}
		}

		bool SyncLegIsUnchanged(const FSyncFlexLeg& Leg)
		{
			return !Leg.Spans.IsValidIndex(Leg.ChosenSpan)
				|| (FMath::Abs(Leg.Chosen - Leg.PlainTravel) <= GSyncSameTravelSec && Leg.Spans[Leg.ChosenSpan].Gait == Leg.PlainGait);
		}

		/** The flexible legs' knobs applied over Base (a leg whose choice equals its plain solve stays exactly as authored). */
		TArray<FMarkInput> SyncApply(const TArray<FMarkInput>& Base, const TArray<FSyncFlexLeg>& Legs)
		{
			TArray<FMarkInput> Marks = Base;
			for (const FSyncFlexLeg& Leg : Legs)
			{
				if (SyncLegIsUnchanged(Leg))
				{
					continue;
				}
				Marks[Leg.Mark].TravelSeconds = Leg.Chosen;
				Marks[Leg.Mark].GaitName = GSyncGaitNames[Leg.Spans[Leg.ChosenSpan].Gait];
			}
			return Marks;
		}

		/** A changed leg is legal when the solve met its time in the chosen gait, inside that gait's band (never "hit the time, warn"). */
		bool SyncLegIsLegal(const FSyncFlexLeg& Leg, const FSolveResult& Solved, double TimeTolSec)
		{
			if (SyncLegIsUnchanged(Leg))
			{
				return true;
			}
			if (!Solved.Legs.IsValidIndex(Leg.Mark))
			{
				return false;
			}
			const FLegResult& L = Solved.Legs[Leg.Mark];
			const FSyncGaitSpan& Span = Leg.Spans[Leg.ChosenSpan];
			return L.GaitIndex == Span.Gait && !L.bOutsideGaitBand && FMath::Abs(L.TravelSecondsSolved - Leg.Chosen) <= TimeTolSec
				&& L.CruiseCmS >= Span.FloorCmS - GLimitToleranceCmS && L.CruiseCmS <= Span.CeilingCmS + GLimitToleranceCmS;
		}

		FString SyncSeconds(double Seconds)
		{
			return FString::Printf(TEXT("%.2f s"), Seconds);
		}
	}

	const TCHAR* LexToString(ESyncStatus Status)
	{
		switch (Status)
		{
		case ESyncStatus::Met: return TEXT("met");
		case ESyncStatus::Late: return TEXT("late");
		case ESyncStatus::Early: return TEXT("early");
		case ESyncStatus::Refused: return TEXT("refused");
		}
		return TEXT("refused");
	}

	void GaitSpeedLimits(const TheatreGenAnimSolver::FGaitTable& Gaits, int32 InGaitIndex, double& OutFloorCmS, double& OutCeilingCmS)
	{
		switch (FMath::Clamp(InGaitIndex, 0, 2))
		{
		case 0:
			// "never below a natural walk" (lead 2026-10-23); under run's edge.
			OutFloorCmS = Gaits.Rows[0].NominalCruiseCmS;
			OutCeilingCmS = Gaits.RunFromCmS - GBandEdgeMarginCmS;
			break;
		case 1:
			OutFloorCmS = Gaits.RunFromCmS;
			OutCeilingCmS = Gaits.SprintFromCmS - GBandEdgeMarginCmS;
			break;
		default:
			// "even at sprint": a natural sprint is the fastest any leg is asked for (never the solver's 1.4x line).
			OutFloorCmS = Gaits.SprintFromCmS;
			OutCeilingCmS = Gaits.Rows[2].NominalCruiseCmS;
			break;
		}
	}

	int32 FindWindowAnchor(const TArray<FMarkInput>& Marks, int32 InMarkIndex, const TArray<int32>& InEarlierSyncedMarks)
	{
		const int32 Last = Marks.Num() - 1;
		if (InMarkIndex < 1 || InMarkIndex > Last)
		{
			return INDEX_NONE;
		}
		for (int32 J = InMarkIndex - 1; J >= 1; --J)
		{
			const bool bStop = TheatreGenAnimSolver::ClassifyMarkKind(J, Last, Marks[J].HoldSeconds, Marks[J].TurnDeltaDeg)
				== TheatreGenAnimSolver::EMarkKind::Stop;
			if (bStop || InEarlierSyncedMarks.Contains(J))
			{
				return J;
			}
		}
		return 0;
	}

	FString DescribeOutcome(const FSyncOutcome& O, const FString& FollowerName)
	{
		if (O.Status == ESyncStatus::Refused)
		{
			return O.RefusedReason;
		}
		if (O.Status == ESyncStatus::Met)
		{
			FString Line = O.LeaderName.IsEmpty()
				? FString::Printf(TEXT("on time at %s: arrives %s"), *O.MarkName, *SyncSeconds(O.ArrivalSeconds))
				: FString::Printf(TEXT("keeps up with %s: arrives %s"), *O.LeaderName, *SyncSeconds(O.ArrivalSeconds));
			if (O.ElasticSlackSeconds > 0.0)
			{
				Line += FString::Printf(TEXT(", waits %s at %s"), *SyncSeconds(O.ElasticSlackSeconds), *O.AnchorMarkName);
			}
			return Line;
		}

		const bool bLate = O.Status == ESyncStatus::Late;
		const double Shortfall = bLate ? O.LateSeconds : O.EarlySeconds;
		const TCHAR* Way = bLate ? TEXT("late") : TEXT("early");
		if (O.bNoFlexibleLeg)
		{
			return FString::Printf(TEXT("%scan't adjust: every leg into %s has a set travel time (%s %s)"),
				FollowerName.IsEmpty() ? TEXT("") : *(FollowerName + TEXT(" ")), *O.MarkName, *SyncSeconds(Shortfall), Way);
		}
		const FString Who = FollowerName.IsEmpty() ? FString() : FollowerName + TEXT(" is ");
		if (!O.bAllLegsAtLimit)
		{
			return FString::Printf(TEXT("%s%s %s at %s - the nearest pace its gaits allow"), *Who, *SyncSeconds(Shortfall), Way, *O.MarkName);
		}
		// Late: the fastest gait any leg was ALLOWED (auto = sprint); early: the slowest allowed (auto = walk). Not the gait a leg ended in:
		// over a short leg from rest a run at its ceiling can beat a natural sprint, and "even at a run" would send the director to try one.
		int32 Gait = bLate ? 0 : 2;
		for (const FLegKnob& Leg : O.Legs)
		{
			const int32 Allowed = Leg.AuthoredGaitIndex >= 0 ? Leg.AuthoredGaitIndex : (bLate ? 2 : 0);
			Gait = bLate ? FMath::Max(Gait, Allowed) : FMath::Min(Gait, Allowed);
		}
		Gait = FMath::Clamp(Gait, 0, 2);
		return bLate
			? FString::Printf(TEXT("%s%s late at %s even at %s"), *Who, *SyncSeconds(Shortfall), *O.MarkName, GSyncGaitPhrases[Gait])
			: FString::Printf(TEXT("%s%s early at %s even at %s - nowhere to wait"), *Who, *SyncSeconds(Shortfall), *O.MarkName, GSyncGaitPhrases[Gait]);
	}

	FRetimeResult RetimeForSyncs(const FFollowerSolve& Follower, const TArray<FSyncRequest>& Syncs, const FSyncOptions& Options)
	{
		FRetimeResult Result;
		FSyncSolver Solver(Follower);
		const double Fps = Options.Fps > 0.0 ? Options.Fps : GDefaultFps;
		const double FrameTolSec = 1.0 / Fps + 1e-9;
		const double TimeTolSec = FMath::Max(2.0 * Follower.Params.TravelSolveToleranceSec, 1e-4);
		const int32 NumMarks = Follower.Marks.Num();

		Result.Marks = Follower.Marks;
		Result.ElasticSlackSeconds.Init(0.0, NumMarks);
		FSolveResult Current = Solver.Run(Result.Marks);
		if (!Current.bOk)
		{
			Result.Error = Current.Warnings.Num() > 0 ? Current.Warnings[0] : FString(TEXT("the follower's own solve failed"));
			Result.Solved = MoveTemp(Current);
			Result.SolveCalls = Solver.Calls;
			return Result;
		}
		Result.bOk = true;

		// Mark order: each synced mark is the next window's anchor (doc 94 section 5.1).
		TArray<FSyncRequest> Ordered = Syncs;
		Ordered.StableSort([](const FSyncRequest& A, const FSyncRequest& B) { return A.MarkIndex < B.MarkIndex; });
		TArray<int32> Done;

		for (const FSyncRequest& Request : Ordered)
		{
			const int32 CallsBefore = Solver.Calls;
			FSyncOutcome O;
			O.MarkIndex = Request.MarkIndex;
			O.MarkName = SyncMarkName(Follower, Request.MarkIndex);
			O.LeaderName = Request.LeaderName;
			O.TargetSeconds = Request.TargetArrivalSeconds;

			if (Request.MarkIndex < 1 || Request.MarkIndex >= NumMarks)
			{
				O.RefusedReason = Request.MarkIndex == 0
					? FString(TEXT("START is at the shot's first frame and cannot be synced - sync a later mark"))
					: FString::Printf(TEXT("mark %d is not a mark of this take"), Request.MarkIndex);
			}
			else if (Done.Contains(Request.MarkIndex))
			{
				O.RefusedReason = FString::Printf(TEXT("%s already arrives with another mark - a mark syncs once"), *O.MarkName);
			}
			else if (!FMath::IsFinite(Request.TargetArrivalSeconds))
			{
				O.RefusedReason = FString::Printf(TEXT("%s has no target time"), *O.MarkName);
			}
			if (!O.RefusedReason.IsEmpty())
			{
				O.Status = ESyncStatus::Refused;
				O.Message = DescribeOutcome(O, Options.FollowerName);
				Result.Syncs.Add(MoveTemp(O));
				continue;
			}

			const int32 M = Request.MarkIndex;
			const double Target = Request.TargetArrivalSeconds;
			O.AnchorMarkIndex = FindWindowAnchor(Result.Marks, M, Done);
			O.AnchorMarkName = SyncMarkName(Follower, O.AnchorMarkIndex);
			O.PlainArrivalSeconds = Current.Marks[M].ArrivalTimeSec;
			const double Delta = Target - O.PlainArrivalSeconds; // > 0: early (needs more time), < 0: late

			auto Finish = [&](const FSolveResult& Final)
			{
				O.ArrivalSeconds = Final.Marks[M].ArrivalTimeSec;
				const double Residual = O.ArrivalSeconds - Target;
				if (FMath::Abs(Residual) <= FrameTolSec)
				{
					O.Status = ESyncStatus::Met;
				}
				else if (Residual > 0.0)
				{
					O.Status = ESyncStatus::Late;
					O.LateSeconds = Residual;
				}
				else
				{
					O.Status = ESyncStatus::Early;
					O.EarlySeconds = -Residual;
				}
			};

			// 1. Within one frame: nothing changes.
			if (FMath::Abs(Delta) <= FrameTolSec)
			{
				Finish(Current);
			}
			// 2. Early + an elastic beat the director authored on the anchor: it absorbs the slack (a moving START holds no beat).
			// A beat makes a mark a STOP (ADR 69), so a PASS anchor never qualifies - a wait there would be a different motion.
			else if (Delta > 0.0 && Follower.MarkHasElasticBeat.IsValidIndex(O.AnchorMarkIndex) && Follower.MarkHasElasticBeat[O.AnchorMarkIndex]
				&& !(O.AnchorMarkIndex == 0 && Follower.Params.Leg1StartSpeedCmS > 0.0)
				&& TheatreGenAnimSolver::ClassifyMarkKind(O.AnchorMarkIndex, NumMarks - 1, Result.Marks[O.AnchorMarkIndex].HoldSeconds,
					Result.Marks[O.AnchorMarkIndex].TurnDeltaDeg) != TheatreGenAnimSolver::EMarkKind::Pass)
			{
				const double BaseHold = Result.Marks[O.AnchorMarkIndex].HoldSeconds;
				double Slack = Delta;
				TArray<FMarkInput> Trial = Result.Marks;
				FSolveResult TrialSolve;
				// The hold extends the departure 1:1 unless a turn longer than the hold already set it; a couple of corrections cover that.
				for (int32 It = 0; It < 4; ++It)
				{
					Trial[O.AnchorMarkIndex].HoldSeconds = BaseHold + Slack;
					TrialSolve = Solver.Run(Trial);
					if (!TrialSolve.bOk)
					{
						break;
					}
					const double Miss = Target - TrialSolve.Marks[M].ArrivalTimeSec;
					if (FMath::Abs(Miss) <= GSyncSameTravelSec)
					{
						break;
					}
					Slack = FMath::Max(0.0, Slack + Miss);
				}
				if (TrialSolve.bOk)
				{
					// What the solve was actually fed (the loop may end on its budget after a last correction it did not apply).
					const double Applied = Trial[O.AnchorMarkIndex].HoldSeconds - BaseHold;
					Result.Marks = MoveTemp(Trial);
					Current = MoveTemp(TrialSolve);
					O.ElasticSlackSeconds = Applied;
					Result.ElasticSlackSeconds[O.AnchorMarkIndex] += Applied;
				}
				Finish(Current);
			}
			// 3. The pace factor over the flexible legs.
			else
			{
				TArray<FSyncFlexLeg> Legs;
				for (int32 I = O.AnchorMarkIndex + 1; I <= M; ++I)
				{
					// The AUTHORED travel decides (an earlier window's knob never lands in this one: windows do not overlap).
					if (Follower.Marks[I].TravelSeconds >= 0.0)
					{
						continue;
					}
					const FLegResult& Plain = Current.Legs[I];
					FSyncFlexLeg Leg;
					Leg.Mark = I;
					// All clip time inside the leg (a head clip included); 0 without a piece. TravelSecondsSolved = approach + clips + exit.
					Leg.ClipSec = Plain.PieceSec;
					Leg.PlainTravel = Plain.TravelSecondsSolved;
					Leg.WalkSec = Leg.PlainTravel - Leg.ClipSec;
					Leg.PlainGait = Plain.GaitIndex;
					Leg.PlainCruise = Plain.CruiseCmS;
					if (Leg.WalkSec < GSyncMinWalkSec)
					{
						continue; // all clip: nothing to pace
					}
					const int32 Explicit = Follower.Params.Gaits.ParseGaitName(Follower.Marks[I].GaitName);
					if (Explicit >= 0)
					{
						Leg.AllowedGaits = { Explicit };
					}
					else
					{
						Leg.AllowedGaits = { 0, 1, 2 };
					}
					for (const TheatreGenAnimSolver::FTraversalPieceInput& Piece : Follower.Params.TraversalPieces)
					{
						if (Piece.ToMarkIndex == I && !(Piece.RunUpSpeedCmS > 0.0))
						{
							Leg.EntryFloorCmS = FMath::Max(Leg.EntryFloorCmS, Piece.EntrySpeedCmS);
						}
					}
					Legs.Add(MoveTemp(Leg));
				}

				if (Legs.Num() == 0)
				{
					O.bNoFlexibleLeg = true;
					Finish(Current);
				}
				else
				{
					for (FSyncFlexLeg& Leg : Legs)
					{
						SyncMeasureSpans(Solver, Result.Marks, Leg, TimeTolSec);
					}
					Legs.RemoveAll([](const FSyncFlexLeg& Leg) { return Leg.Spans.Num() == 0; });

					// The last LEGAL candidate wins; the plain solve is legal by definition, so nothing illegal is ever kept.
					TArray<FMarkInput> BestMarks = Result.Marks;
					FSolveResult BestSolve = Current;
					TArray<FSyncFlexLeg> BestLegs;
					for (FSyncFlexLeg& Leg : Legs)
					{
						Leg.Chosen = Leg.PlainTravel;
						Leg.ChosenSpan = INDEX_NONE;
					}
					BestLegs = Legs;
					// Settled = the last candidate met the target, or its limits no longer move: only then may the card say "even at".
					bool bSettled = false;
					for (int32 Round = 0; Round < GMaxRefineRounds && Legs.Num() > 0; ++Round)
					{
						// The flexible legs' total, as the best solve so far needs it to land on the target (fixed legs as they solved).
						double Want = Target - BestSolve.Marks[M].ArrivalTimeSec;
						for (const FSyncFlexLeg& Leg : Legs)
						{
							Want += BestSolve.Legs[Leg.Mark].TravelSecondsSolved;
						}
						SyncDistribute(Legs, Want);
						TArray<FMarkInput> Trial = SyncApply(Result.Marks, Legs);
						const FSolveResult TrialSolve = Solver.Run(Trial);
						if (!TrialSolve.bOk)
						{
							break;
						}
						bool bLegal = true;
						for (FSyncFlexLeg& Leg : Legs)
						{
							if (!SyncLegIsLegal(Leg, TrialSolve, TimeTolSec))
							{
								bLegal = false;
								// A neighbour's new pace moved this leg's limits: measure them again around the trial.
								SyncMeasureSpans(Solver, Trial, Leg, TimeTolSec);
							}
						}
						if (!bLegal)
						{
							// A leg no gait can walk around the trial goes back to blank (SyncApply skips it next round).
							Legs.RemoveAll([](const FSyncFlexLeg& Leg) { return Leg.Spans.Num() == 0; });
							continue;
						}
						BestMarks = MoveTemp(Trial);
						BestSolve = TrialSolve;
						BestLegs = Legs;
						if (FMath::Abs(BestSolve.Marks[M].ArrivalTimeSec - Target) <= FrameTolSec)
						{
							bSettled = true;
							break;
						}
						// Not there yet. The limits were measured with the neighbours at their OLD paces, and a leg's limits move with its
						// neighbours (a faster leg before it hands it a faster carry-in): measure every leg again around this candidate. When
						// nothing moved, the shortfall is the gaits' own - stop.
						bool bMoved = false;
						for (FSyncFlexLeg& Leg : Legs)
						{
							const TArray<FSyncGaitSpan> Old = Leg.Spans;
							SyncMeasureSpans(Solver, BestMarks, Leg, TimeTolSec);
							if (Leg.Spans.Num() == 0)
							{
								Leg.Spans = Old; // nothing walkable around this candidate: keep the limits it was chosen within
							}
							bool bSame = Old.Num() == Leg.Spans.Num();
							for (int32 S = 0; bSame && S < Old.Num(); ++S)
							{
								bSame = Old[S].Gait == Leg.Spans[S].Gait && FMath::Abs(Old[S].MinTravel - Leg.Spans[S].MinTravel) <= GSyncSameTravelSec
									&& FMath::Abs(Old[S].MaxTravel - Leg.Spans[S].MaxTravel) <= GSyncSameTravelSec;
							}
							bMoved |= !bSame;
						}
						BestLegs = Legs; // the same choices, judged against the fresh limits
						if (!bMoved)
						{
							bSettled = true;
							break;
						}
					}

					Result.Marks = MoveTemp(BestMarks);
					Current = MoveTemp(BestSolve);
					Finish(Current);

					const double Residual = O.ArrivalSeconds - Target;
					bool bAllAtLimit = BestLegs.Num() > 0;
					for (const FSyncFlexLeg& Leg : BestLegs)
					{
						FLegKnob Knob;
						Knob.MarkIndex = Leg.Mark;
						Knob.AuthoredGaitIndex = Leg.AllowedGaits.Num() == 1 ? Leg.AllowedGaits[0] : INDEX_NONE;
						Knob.PlainTravelSeconds = Leg.PlainTravel;
						Knob.PlainGaitIndex = Leg.PlainGait;
						Knob.PlainCruiseCmS = Leg.PlainCruise;
						Knob.bChanged = Result.Marks[Leg.Mark].TravelSeconds >= 0.0;
						if (Knob.bChanged)
						{
							Knob.TravelSeconds = Result.Marks[Leg.Mark].TravelSeconds;
							Knob.GaitName = Result.Marks[Leg.Mark].GaitName;
						}
						Knob.GaitIndex = Current.Legs[Leg.Mark].GaitIndex;
						Knob.CruiseCmS = Current.Legs[Leg.Mark].CruiseCmS;
						const double Chosen = Knob.bChanged ? Knob.TravelSeconds : Leg.PlainTravel;
						Knob.bAtLimit = Residual > 0.0 ? Chosen <= Leg.FastestTravel() + GSyncSameTravelSec : Chosen >= Leg.SlowestTravel() - GSyncSameTravelSec;
						bAllAtLimit &= Knob.bAtLimit;
						O.Legs.Add(MoveTemp(Knob));
					}
					// (Blank legs no gait can walk at all - a table whose natural cruise lies outside its own band - leave BestLegs empty:
					// that is not "every leg has a set travel time", so the card says "the nearest pace its gaits allow".)
					O.bAllLegsAtLimit = bAllAtLimit && bSettled;
				}
			}

			O.Message = DescribeOutcome(O, Options.FollowerName);
			O.SolveCalls = Solver.Calls - CallsBefore;
			Done.Add(M);
			Result.Syncs.Add(MoveTemp(O));
		}

		Result.Solved = MoveTemp(Current);
		Result.SolveCalls = Solver.Calls;
		return Result;
	}
}
