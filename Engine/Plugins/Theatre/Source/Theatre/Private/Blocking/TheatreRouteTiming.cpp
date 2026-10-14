// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteTiming.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace TheatreRouteTiming
{
	const TCHAR* LexToString(EBeatTiming Timing)
	{
		switch (Timing)
		{
		case EBeatTiming::Timed:             return TEXT("timed");
		case EBeatTiming::UnknownUntilBaked: return TEXT("duration_unknown_until_baked");
		case EBeatTiming::OpenEnded:         return TEXT("open_ended");
		case EBeatTiming::NotTimed:          return TEXT("not_timed");
		}
		return TEXT("not_timed");
	}

	bool FMarkPlan::AllBeatsTimed() const
	{
		for (const FBeatPlan& B : Beats)
		{
			if (B.Timing == EBeatTiming::UnknownUntilBaked || B.Timing == EBeatTiming::NotTimed)
			{
				return false;
			}
		}
		return true;
	}

	TArray<FString> FTakePlan::DescribeUntimedBeats() const
	{
		TArray<FString> Out;
		for (const FMarkPlan& M : Marks)
		{
			for (const FBeatPlan& B : M.Beats)
			{
				if (B.Timing == EBeatTiming::UnknownUntilBaked || B.Timing == EBeatTiming::NotTimed)
				{
					Out.Add(FString::Printf(TEXT("mark %s beat %s (%s): %s - %s"), *M.Name, *B.Name, *B.Kind, LexToString(B.Timing), *B.Reason));
				}
			}
		}
		return Out;
	}

	namespace
	{
		/** The facing state while one mark's beats are applied in order. */
		struct FFacing
		{
			TOptional<double> ArrivalYawDeg;
			double DeltaDeg = 0.0;      // cumulative relative turn since arrival
			bool bDeltaKnown = true;    // false after a turn whose angle could not be resolved
		};

		bool IsAnimationDriven(const FString& Kind)
		{
			return Kind == TEXT("lookAround") || Kind == TEXT("sitOn") || Kind == TEXT("standUp");
		}

		FString DescribePin(const FBeatInput& B)
		{
			if (B.Provider.IsEmpty() && B.Variant.IsEmpty())
			{
				return FString();
			}
			return FString::Printf(TEXT(" (provider '%s', variant '%s')"), *B.Provider, *B.Variant);
		}

		/** Plans ONE beat. Mutates the mark's flags / the running facing; the caller owns the schedule cursor. */
		FBeatPlan PlanBeat(const FBeatInput& B, const FOptions& Opt, bool bTakeHasChip, FMarkPlan& M, FFacing& Facing)
		{
			FBeatPlan R;
			R.Name = B.Name;
			R.Kind = B.Kind;

			const bool bHasDuration = B.DurationSeconds.IsSet() && *B.DurationSeconds > 0.0;
			const double Authored = bHasDuration ? *B.DurationSeconds : 0.0;

			auto Timed = [&R](const TCHAR* Status, double Seconds, const FString& Reason)
			{
				R.Status = Status;
				R.Timing = EBeatTiming::Timed;
				R.DurationSeconds = Seconds;
				R.SolverSeconds = Seconds;
				R.Reason = Reason;
			};
			// Unknown length: the solver gets the authored lower bound (or 0) and EVERYTHING says so.
			auto Unknown = [&R, &M](double SolverLowerBound, bool bTimeLost, const FString& Reason)
			{
				R.Status = SolverLowerBound > 0.0 ? TEXT("partial") : TEXT("ignored");
				R.Timing = EBeatTiming::UnknownUntilBaked;
				R.SolverSeconds = SolverLowerBound;
				R.Reason = FString::Printf(TEXT("duration unknown until baked: %s"), *Reason);
				M.bLosesTime |= bTimeLost;
			};
			auto NotTimed = [&R, &M](const FString& Reason, bool bTimeLost)
			{
				R.Status = TEXT("ignored");
				R.Timing = EBeatTiming::NotTimed;
				R.Reason = Reason;
				M.bLosesTime |= bTimeLost;
			};

			if (B.Kind == TEXT("idle"))
			{
				if (B.bUntilShotEnd)
				{
					R.Status = TEXT("ignored");
					R.Timing = EBeatTiming::OpenEnded;
					R.Reason = TEXT("runs through the end of the sim range (untilShotEnd, C69-1): no time to add, and nothing follows the GOAL");
					M.bHeldUntilShotEnd = true;
				}
				else if (bHasDuration)
				{
					if (!B.bElastic)
					{
						Timed(TEXT("modeled"), Authored, FString());
					}
					else if (bTakeHasChip)
					{
						Timed(TEXT("partial"), Authored, TEXT("elastic: the authored duration is used; the slack a moment / synced arrival adds is not modelled"));
					}
					else
					{
						Timed(TEXT("modeled"), Authored, TEXT("elastic: the authored duration is used; a take without moments has no slack to add"));
					}
				}
				else if (B.bElastic)
				{
					if (bTakeHasChip)
					{
						Unknown(0.0, true, TEXT("elastic idle with no authored duration, in a take with a moment chip: its length is slack that only the moments / synced arrivals produce"));
					}
					else
					{
						Timed(TEXT("modeled"), 0.0, TEXT("elastic idle with no authored duration, in a take without moments: there is no slack to absorb, so it is exactly 0 s"));
					}
				}
				else
				{
					Unknown(0.0, true, TEXT("idle without a duration (the validator requires one unless elastic or untilShotEnd)"));
				}
			}
			else if (B.Kind == TEXT("turn"))
			{
				double DeltaDeg = 0.0;
				bool bAngleKnown = false;
				FString WhyUnknown;
				if (B.TurnDegrees.IsSet())
				{
					DeltaDeg = *B.TurnDegrees;
					bAngleKnown = true;
				}
				else if (B.bAbsoluteTurn)
				{
					if (!B.FaceYawDeg.IsSet())
					{
						WhyUnknown = TEXT("absolute turn toward a target: the angle needs the target's direction, which only a world knows");
					}
					else if (!Facing.ArrivalYawDeg.IsSet() || !Facing.bDeltaKnown)
					{
						WhyUnknown = TEXT("absolute turn (faceDirection): the angle needs the facing the character arrives with, known only after the solve");
					}
					else
					{
						// The shortest signed turn from the facing the previous beats left behind to the target yaw.
						DeltaDeg = FMath::UnwindDegrees(*B.FaceYawDeg - (*Facing.ArrivalYawDeg + Facing.DeltaDeg));
						bAngleKnown = true;
					}
				}
				else
				{
					WhyUnknown = TEXT("turn beat carries no angle");
				}

				if (bAngleKnown)
				{
					if (Opt.TurnRateDegS > 0.0)
					{
						// ADR 69 / D16(5): the time at a turn beat = max(authored duration, turn time), per beat.
						Timed(TEXT("modeled"), FMath::Max(Authored, FMath::Abs(DeltaDeg) / Opt.TurnRateDegS), FString());
					}
					else if (FMath::IsNearlyZero(DeltaDeg))
					{
						Timed(TEXT("modeled"), Authored, FString());
					}
					else
					{
						Unknown(Authored, true, TEXT("no standing-turn rate is available, so the turn's own time cannot be computed (the authored duration, if any, is a lower bound)"));
					}
					R.TurnDeg = DeltaDeg;
					Facing.DeltaDeg += DeltaDeg;
					M.NetTurnDeg += DeltaDeg;
				}
				else
				{
					Unknown(Authored, true, FString::Printf(TEXT("%s%s"), *WhyUnknown,
						bHasDuration ? *FString::Printf(TEXT("; the authored %.3f s is a lower bound"), Authored) : TEXT("")));
					Facing.bDeltaKnown = false;
					M.bNetTurnKnown = false;
				}
			}
			else if (IsAnimationDriven(B.Kind))
			{
				// The clip, through the ONE resolver the preview and the bake share (doc 84). Asked once per beat.
				FBeatClip Clip;
				FString ClipWhyNot;
				const bool bClip = Opt.ResolveAnimClip && Opt.ResolveAnimClip(B, Clip, ClipWhyNot) && Clip.Seconds > 0.0 && !Clip.ObjectPath.IsEmpty();
				if (bClip)
				{
					R.ClipPath = Clip.ObjectPath;
					R.ClipSeconds = Clip.Seconds;
				}
				else
				{
					R.ClipWhyNot = !ClipWhyNot.IsEmpty() ? ClipWhyNot
						: (Opt.ResolveAnimClip ? FString::Printf(TEXT("no animation clip could be identified%s"), *DescribePin(B)) : FString(TEXT("no clip resolver was given to the plan")));
				}

				if (B.Kind == TEXT("lookAround") && bClip)
				{
					// Doc 84 section 4 (two-way default): the beat lasts max(authored, clip). The clip plays first; authored slack is stood AFTER it
					// (a turn stands its slack before - that is GenAnim parity, which an overlay has no reason to copy). A clip longer than the
					// authored time is never cut short: the beat grows, and says so.
					const double Seconds = FMath::Max(Authored, Clip.Seconds);
					FString Why = FString::Printf(TEXT("clip %s"), *Clip.Source);
					if (bHasDuration && Authored > Clip.Seconds)
					{
						Why += FString::Printf(TEXT("; the authored %.3f s adds %.3f s of standing after the clip"), Authored, Authored - Clip.Seconds);
					}
					else if (bHasDuration && Authored < Clip.Seconds)
					{
						Why += FString::Printf(TEXT("; the clip is longer than the authored %.3f s, so the beat lasts the clip (it is never cut short)"), Authored);
					}
					Timed(TEXT("modeled"), Seconds, Why);
				}
				else if (bHasDuration)
				{
					// ADR 69: an authored duration is the beat's length; whether the clip fits it is a bake matter.
					Timed(TEXT("partial"), Authored, FString::Printf(TEXT("the authored duration is used; whether the provider's clip fits it is checked at bake%s"),
						bClip ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *R.ClipWhyNot)));
					M.bLosesTime = true;
				}
				else if (bClip)
				{
					Timed(TEXT("modeled"), Clip.Seconds, FString::Printf(TEXT("duration from the animation asset: %s"), *Clip.Source));
				}
				else
				{
					Unknown(0.0, true, FString::Printf(TEXT("no authored duration and no animation asset could be identified%s (%s); its length is the provider's natural clip length"),
						*DescribePin(B), *R.ClipWhyNot));
				}
			}
			else if (B.Kind == TEXT("fall"))
			{
				// A known kind (doc 89, lead D2), not "unknown": the Route bake has no fall playback yet.
				NotTimed(TEXT("not timed: a fall is not baked yet (doc 89)"), false);
			}
			else if (B.Kind == TEXT("lookAt"))
			{
				NotTimed(TEXT("not timed: lookAt is disabled until spike S4 (the planner will not bake it)"), false);
			}
			else if (B.Kind == TEXT("moment"))
			{
				NotTimed(TEXT("not timed: a moment chip belongs to an island (a multi-character sim, later); this plan is per-character"), false);
				M.bHasChip = true;
			}
			else
			{
				NotTimed(FString::Printf(TEXT("not timed: unknown beat kind '%s'"), *B.Kind), true);
			}

			// The facing AFTER this beat (non-turn beats leave it where the previous beat did).
			if (Facing.bDeltaKnown)
			{
				R.FacingDeltaAfterDeg = Facing.DeltaDeg;
				if (Facing.ArrivalYawDeg.IsSet())
				{
					R.FacingYawAfterDeg = FMath::UnwindDegrees(*Facing.ArrivalYawDeg + Facing.DeltaDeg);
				}
			}
			return R;
		}
	}

	FTakePlan PlanTake(const TArray<FMarkInput>& Marks, const FOptions& Options)
	{
		FTakePlan Plan;
		for (const FMarkInput& M : Marks)
		{
			for (const FBeatInput& B : M.Beats)
			{
				Plan.bTakeHasMomentChip |= B.Kind == TEXT("moment");
			}
		}

		const int32 NumMarks = Marks.Num();
		for (int32 I = 0; I < NumMarks; ++I)
		{
			const FMarkInput& In = Marks[I];
			const bool bFirst = I == 0;
			const bool bLast = I == NumMarks - 1;

			FMarkPlan M;
			M.Name = In.Name;
			if (bFirst)
			{
				M.RouteKind = TEXT("START");
			}
			else if (bLast)
			{
				M.RouteKind = In.bWalkOn ? TEXT("GOAL_PASS") : TEXT("GOAL");
			}
			else
			{
				M.RouteKind = In.Beats.Num() > 0 ? TEXT("STOP") : TEXT("PASS");
			}

			FFacing Facing;
			Facing.ArrivalYawDeg = In.ArrivalYawDeg;

			// The schedule cursor: seconds after arrival at which the NEXT beat starts; unknown once a beat of unknown length passed.
			double Cursor = 0.0;
			bool bCursorKnown = true;
			for (const FBeatInput& B : In.Beats)
			{
				FBeatPlan BP = PlanBeat(B, Options, Plan.bTakeHasMomentChip, M, Facing);
				if (bCursorKnown)
				{
					BP.OffsetSeconds = Cursor;
				}
				if (BP.DurationSeconds.IsSet() && bCursorKnown)
				{
					Cursor += *BP.DurationSeconds;
				}
				else
				{
					bCursorKnown = false;
				}
				M.HoldSeconds += BP.SolverSeconds;
				M.Beats.Add(MoveTemp(BP));
			}

			// Interior STOP whose beats added no time and no net turn: keep it a STOP (see GStopEpsilonSeconds).
			M.SolverHoldSeconds = M.HoldSeconds;
			if (!bLast && !bFirst && In.Beats.Num() > 0 && M.HoldSeconds <= 0.0 && FMath::IsNearlyZero(M.NetTurnDeg))
			{
				M.SolverHoldSeconds = GStopEpsilonSeconds;
				M.bHoldEpsilon = true;
			}

			if (Facing.bDeltaKnown && In.ArrivalYawDeg.IsSet())
			{
				M.DepartureYawDeg = FMath::UnwindDegrees(*In.ArrivalYawDeg + Facing.DeltaDeg);
			}
			Plan.Marks.Add(MoveTemp(M));
		}
		return Plan;
	}

	// ---- the second pass (doc 82 section 4) ---------------------------------------------------------------------------------------

	TOptional<double> ArrivalYawAt(const TArray<FVector>& Points, int32 Index)
	{
		if (Index <= 0 || !Points.IsValidIndex(Index))
		{
			return TOptional<double>();
		}
		const FVector& Target = Points[Index];
		for (int32 Back = Index - 1; Back >= 0; --Back)
		{
			if (FVector::Dist2D(Target, Points[Back]) >= GUsableSegmentCm)
			{
				const FVector Delta = Target - Points[Back];
				// UE basis, Z-up: yaw 0 looks +X, + yaw turns right (toward +Y) - the same convention as ParseMarksJson's face_direction.
				return FMath::RadiansToDegrees(FMath::Atan2(Delta.Y, Delta.X));
			}
		}
		return TOptional<double>();
	}

	namespace
	{
		/** Two plans feed the solver different numbers - the only reason to solve again. Bitwise compare on purpose: an unchanged
		 *  value comes out of the same arithmetic on the same inputs. */
		bool SolverInputsDiffer(const FTakePlan& A, const FTakePlan& B)
		{
			if (A.Marks.Num() != B.Marks.Num())
			{
				return true;
			}
			for (int32 I = 0; I < A.Marks.Num(); ++I)
			{
				if (A.Marks[I].SolverHoldSeconds != B.Marks[I].SolverHoldSeconds || A.Marks[I].NetTurnDeg != B.Marks[I].NetTurnDeg)
				{
					return true;
				}
			}
			return false;
		}

		/** Per mark, the arrival yaw one solved path gives. START (index 0) and marks without a driven point stay unset. */
		TArray<TOptional<double>> HeadingsFrom(const FSolvedPath& Path, int32 NumMarks)
		{
			TArray<TOptional<double>> Out;
			Out.SetNum(NumMarks);
			for (int32 I = 1; I < NumMarks; ++I)
			{
				if (Path.MarkPointIndex.IsValidIndex(I) && Path.MarkPointIndex[I] != INDEX_NONE)
				{
					Out[I] = ArrivalYawAt(Path.Points, Path.MarkPointIndex[I]);
				}
			}
			return Out;
		}

		FString DescribeYaw(const TOptional<double>& Yaw)
		{
			return Yaw.IsSet() ? FString::Printf(TEXT("%.6f"), *Yaw) : FString(TEXT("unknown"));
		}
	}

	bool PlanAndSolve(TArray<FMarkInput> Marks, const FOptions& Options, FSolveFunction Solve, FTwoPassResult& Out)
	{
		Out = FTwoPassResult();
		const int32 NumMarks = Marks.Num();

		// Pass 1: no headings yet - a faceDirection turn is "unknown until baked" and the solver gets its lower bound.
		const FTakePlan First = PlanTake(Marks, Options);
		Out.Plan = First;
		Out.NumSolves = 1;
		FSolvedPath FirstPath;
		if (!Solve(First, FirstPath))
		{
			return false;
		}

		// Every mark after START arrives along the path's last usable segment into it; START keeps the caller's (the placed yaw).
		const TArray<TOptional<double>> Headings = HeadingsFrom(FirstPath, NumMarks);
		Out.ArrivalYawDeg.SetNum(NumMarks);
		for (int32 I = 0; I < NumMarks; ++I)
		{
			if (I > 0)
			{
				Marks[I].ArrivalYawDeg = Headings[I];
			}
			Out.ArrivalYawDeg[I] = Marks[I].ArrivalYawDeg;
		}
		Out.Plan = PlanTake(Marks, Options);

		// The headings only add facings (relative turns) unless they resolved an angle the solver did not have: solve again only then.
		// (The polyline depends on each mark's STOP/PASS class, not on hold magnitudes - doc 82 R11 - so pass 2 keeps pass 1's path.)
		if (!SolverInputsDiffer(First, Out.Plan))
		{
			return true;
		}
		Out.NumSolves = 2;
		FSolvedPath SecondPath;
		if (!Solve(Out.Plan, SecondPath))
		{
			return false;
		}
		const TArray<TOptional<double>> Again = HeadingsFrom(SecondPath, NumMarks);
		for (int32 I = 1; I < NumMarks; ++I)
		{
			const bool bSameSet = Headings[I].IsSet() == Again[I].IsSet();
			const bool bMoved = !bSameSet || (Headings[I].IsSet() && FMath::Abs(FMath::FindDeltaAngleDegrees(*Headings[I], *Again[I])) > 1e-6);
			if (bMoved)
			{
				Out.bHeadingsStable = false;
				Out.Notes.Add(FString::Printf(TEXT("mark %s: the arrival heading moved between the two solves (%s -> %s deg); its turn times use the first solve's heading"),
					*Out.Plan.Marks[I].Name, *DescribeYaw(Headings[I]), *DescribeYaw(Again[I])));
			}
		}
		return true;
	}

	// ---- beat playback (doc 82 section 2) -----------------------------------------------------------------------------------------

	double HoldBeforeTurnSeconds(double BudgetSeconds, double TurnSeconds)
	{
		const double Remainder = BudgetSeconds - TurnSeconds;
		return Remainder < GHoldSnapSeconds ? 0.0 : Remainder;
	}

	bool BuildPlaySteps(const FMarkPlan& Mark, double TurnRateDegS, TArray<FPlayStep>& OutSteps, FString& OutRefusal)
	{
		OutSteps.Reset();
		OutRefusal.Reset();
		const bool bGoal = Mark.RouteKind.StartsWith(TEXT("GOAL"));
		const int32 NumBeats = Mark.Beats.Num();

		auto Refuse = [&Mark, &OutSteps, &OutRefusal](int32 BeatIndex, const FString& Why)
		{
			const FBeatPlan& B = Mark.Beats[BeatIndex];
			OutRefusal = FString::Printf(TEXT("mark %s beat %s (%s): %s"), *Mark.Name, *B.Name, *B.Kind, *Why);
			OutSteps.Reset();
			return false;
		};

		for (int32 I = 0; I < NumBeats; ++I)
		{
			const FBeatPlan& B = Mark.Beats[I];

			// Doc 84: a look-around plays its clip as an in-place overlay while the character stands on the mark. Checked BEFORE the
			// generic timing rule: without a clip an authored duration still makes it "timed", and holding still for it would be a fake.
			if (B.Kind == TEXT("lookAround"))
			{
				if (B.ClipPath.IsEmpty() || !B.ClipSeconds.IsSet())
				{
					return Refuse(I, FString::Printf(TEXT("no animation clip was resolved for this look-around (%s), so there is no montage to play. Refused rather than standing still for its length or skipping it"),
						B.ClipWhyNot.IsEmpty() ? TEXT("no reason given") : *B.ClipWhyNot));
				}
				if (B.Timing != EBeatTiming::Timed || !B.DurationSeconds.IsSet() || *B.DurationSeconds + 1e-9 < *B.ClipSeconds)
				{
					return Refuse(I, FString::Printf(TEXT("internal: the look-around's plan (%s, %.3f s) does not cover its clip (%.3f s)"),
						LexToString(B.Timing), B.DurationSeconds.Get(-1.0), *B.ClipSeconds));
				}
				FPlayStep S;
				S.Kind = EPlayStep::Montage;
				S.BeatIndex = I;
				S.BeatName = B.Name;
				S.BeatKind = B.Kind;
				S.BudgetSeconds = *B.DurationSeconds;
				S.ClipPath = B.ClipPath;
				S.ClipSeconds = *B.ClipSeconds;
				OutSteps.Add(MoveTemp(S));
				continue;
			}
			// sitOn / standUp: their clip owns the ROOT (it carries the character onto / off a seat) - the root-owning montage mode, the
			// places and the seat probe are later work (doc 84 steps 7-9). Checked BEFORE the timing for the same reason as above.
			if (IsAnimationDriven(B.Kind))
			{
				return Refuse(I, TEXT("this beat plays an animation clip (a montage) that moves the character onto or off a seat, and the character simulation has no root-owning montage playback yet (only look-around's in-place overlay is built). Refused rather than standing still for its length or skipping it (doc 84 steps 7-9)"));
			}
			if (B.Timing == EBeatTiming::OpenEnded)
			{
				if (B.Kind != TEXT("idle") || !bGoal || I != NumBeats - 1)
				{
					return Refuse(I, TEXT("untilShotEnd is playable only as the GOAL mark's final idle beat"));
				}
				continue; // the character stands through the rest of the sim range (C69-1): nothing to drive
			}
			if (B.Timing != EBeatTiming::Timed || !B.DurationSeconds.IsSet())
			{
				return Refuse(I, FString::Printf(TEXT("not playable - %s"), *B.Reason));
			}
			const double Budget = *B.DurationSeconds;

			if (B.Kind == TEXT("idle"))
			{
				if (Budget > 0.0) // an elastic idle in a moment-free take is exactly 0 s: nothing to play
				{
					FPlayStep S;
					S.Kind = EPlayStep::Hold;
					S.BeatIndex = I;
					S.BeatName = B.Name;
					S.BeatKind = B.Kind;
					S.BudgetSeconds = Budget;
					OutSteps.Add(MoveTemp(S));
				}
				continue;
			}

			if (B.Kind == TEXT("turn"))
			{
				if (!B.FacingYawAfterDeg.IsSet())
				{
					return Refuse(I, TEXT("the facing this turn starts from is unknown (the mark's arrival heading was not given to the plan), so the turn cannot be aimed"));
				}
				const double Deg = B.TurnDeg;
				const double TurnSeconds = TurnRateDegS > 0.0 ? FMath::Abs(Deg) / TurnRateDegS : 0.0;
				// ADR 69: the beat lasts max(duration, turn time); D16(5): the slack is stood BEFORE the turn.
				const double Slack = FMath::Max(0.0, Budget - TurnSeconds);
				// Split so every chunk turns the authored way under the driver's shortest-way rule (doc 82 section 2.2).
				const int32 Chunks = FMath::Max(1, FMath::CeilToInt32(FMath::Abs(Deg) / GMaxTurnStepDeg));
				const double ChunkDeg = Deg / Chunks;
				const double StartYawDeg = *B.FacingYawAfterDeg - Deg;
				for (int32 C = 0; C < Chunks; ++C)
				{
					FPlayStep S;
					S.Kind = EPlayStep::Turn;
					S.BeatIndex = I;
					S.BeatName = B.Name;
					S.BeatKind = B.Kind;
					S.TurnDeg = ChunkDeg;
					// The last chunk lands on the plan's own facing (no re-accumulated rounding).
					S.TargetYawDeg = C == Chunks - 1 ? *B.FacingYawAfterDeg : FMath::UnwindDegrees(StartYawDeg + ChunkDeg * (C + 1));
					S.PlannedTurnSeconds = TurnRateDegS > 0.0 ? FMath::Abs(ChunkDeg) / TurnRateDegS : 0.0;
					S.BudgetSeconds = S.PlannedTurnSeconds + (C == 0 ? Slack : 0.0);
					OutSteps.Add(MoveTemp(S));
				}
				continue;
			}

			return Refuse(I, FString::Printf(TEXT("beat kind '%s' has no playback in the character simulation"), *B.Kind));
		}
		return true;
	}

	// ---- JSON edge ---------------------------------------------------------------------------------------------------------------

	namespace
	{
		bool HasValue(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			return V.IsValid() && !V->IsNull();
		}

		bool ReadNumber(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, double& Out)
		{
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			return V.IsValid() && !V->IsNull() && V->TryGetNumber(Out);
		}

		FString ReadString(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			FString S;
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			if (V.IsValid() && !V->IsNull())
			{
				V->TryGetString(S);
			}
			return S;
		}

		bool ReadBool(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			bool b = false;
			O->TryGetBoolField(Field, b);
			return b;
		}

		TSharedRef<FJsonValue> OptionalNumber(const TOptional<double>& V)
		{
			if (V.IsSet())
			{
				return MakeShared<FJsonValueNumber>(*V);
			}
			return MakeShared<FJsonValueNull>();
		}
	}

	bool ParseMarksJson(const TArray<TSharedPtr<FJsonValue>>& Marks, TArray<FMarkInput>& OutMarks, FString& OutError)
	{
		OutMarks.Reset();
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = Marks[I].IsValid() ? Marks[I]->AsObject() : nullptr;
			if (!M.IsValid())
			{
				OutError = FString::Printf(TEXT("mark %d is not an object."), I);
				return false;
			}
			FMarkInput Mark;
			Mark.Name = ReadString(M, TEXT("name"));
			if (Mark.Name.IsEmpty())
			{
				Mark.Name = FString::Printf(TEXT("p%d"), I);
			}
			Mark.bWalkOn = ReadString(M, TEXT("end_behavior")).Equals(TEXT("walkOn"), ESearchCase::IgnoreCase);

			const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
			if (M->TryGetArrayField(TEXT("beats"), Beats) && Beats)
			{
				for (const TSharedPtr<FJsonValue>& Value : *Beats)
				{
					const TSharedPtr<FJsonObject> B = Value.IsValid() ? Value->AsObject() : nullptr;
					if (!B.IsValid())
					{
						continue; // a non-object beat entry is skipped, as the preview always did
					}
					FBeatInput Beat;
					Beat.Name = ReadString(B, TEXT("name"));
					Beat.Kind = ReadString(B, TEXT("kind"));
					double D = 0.0;
					if (ReadNumber(B, TEXT("duration_seconds"), D))
					{
						Beat.DurationSeconds = D;
					}
					Beat.bElastic = ReadBool(B, TEXT("elastic"));
					Beat.bUntilShotEnd = ReadBool(B, TEXT("until_shot_end"));
					if (ReadNumber(B, TEXT("turn_degrees"), D))
					{
						Beat.TurnDegrees = D;
					}
					const bool bHasDirection = HasValue(B, TEXT("face_direction"));
					Beat.bAbsoluteTurn = !Beat.TurnDegrees.IsSet() && (bHasDirection || HasValue(B, TEXT("target")));
					const TArray<TSharedPtr<FJsonValue>>* Dir = nullptr;
					if (bHasDirection && B->TryGetArrayField(TEXT("face_direction"), Dir) && Dir && Dir->Num() == 3)
					{
						const double X = (*Dir)[0]->AsNumber();
						const double Y = (*Dir)[1]->AsNumber();
						if (FMath::Square(X) + FMath::Square(Y) > UE_DOUBLE_SMALL_NUMBER)
						{
							// UE basis, Z-up: yaw 0 looks +X, + yaw turns right (toward +Y). The horizontal part only.
							Beat.FaceYawDeg = FMath::RadiansToDegrees(FMath::Atan2(Y, X));
						}
					}
					Beat.Provider = ReadString(B, TEXT("provider"));
					Beat.Variant = ReadString(B, TEXT("variant"));
					Mark.Beats.Add(MoveTemp(Beat));
				}
			}
			OutMarks.Add(MoveTemp(Mark));
		}
		return true;
	}

	TSharedRef<FJsonObject> BeatPlanToJson(const FBeatPlan& Beat)
	{
		const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("name"), Beat.Name);
		O->SetStringField(TEXT("kind"), Beat.Kind);
		O->SetStringField(TEXT("status"), Beat.Status);
		O->SetStringField(TEXT("timing"), LexToString(Beat.Timing));
		O->SetField(TEXT("offset_seconds"), OptionalNumber(Beat.OffsetSeconds));
		O->SetField(TEXT("duration_seconds"), OptionalNumber(Beat.DurationSeconds));
		O->SetNumberField(TEXT("seconds"), Beat.SolverSeconds);
		O->SetField(TEXT("facing_delta_after_deg"), OptionalNumber(Beat.FacingDeltaAfterDeg));
		O->SetField(TEXT("facing_yaw_after_deg"), OptionalNumber(Beat.FacingYawAfterDeg));
		O->SetField(TEXT("clip"), Beat.ClipPath.IsEmpty() ? TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(Beat.ClipPath)));
		O->SetField(TEXT("clip_seconds"), OptionalNumber(Beat.ClipSeconds));
		O->SetStringField(TEXT("reason"), Beat.Reason);
		return O;
	}
}
