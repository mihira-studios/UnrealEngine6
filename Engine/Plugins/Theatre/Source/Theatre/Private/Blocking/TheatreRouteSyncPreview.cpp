// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteSyncPreview.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace TheatreRouteSyncPreview
{
	namespace
	{
		// Unity blobs merge anonymous namespaces: every helper here carries an Rsp prefix.
		using TheatreRouteSync::FSyncOutcome;
		using TheatreRouteSync::ESyncStatus;

		/** Two knobs this close are the same (s). */
		constexpr double RspSameSeconds = 1e-4;

		bool RspReadNumber(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, double& Out)
		{
			const TSharedPtr<FJsonValue> V = O.IsValid() ? O->TryGetField(Field) : nullptr;
			return V.IsValid() && !V->IsNull() && V->TryGetNumber(Out);
		}

		FString RspReadString(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			FString S;
			const TSharedPtr<FJsonValue> V = O.IsValid() ? O->TryGetField(Field) : nullptr;
			if (V.IsValid() && !V->IsNull())
			{
				V->TryGetString(S);
			}
			return S;
		}

		TSharedRef<FJsonValue> RspNumOrNull(const TOptional<double>& V)
		{
			return V.IsSet() ? TSharedRef<FJsonValue>(MakeShared<FJsonValueNumber>(V.GetValue())) : TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>());
		}

		TSharedRef<FJsonValue> RspStrOrNull(const FString& S)
		{
			return S.IsEmpty() ? TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : TSharedRef<FJsonValue>(MakeShared<FJsonValueString>(S));
		}

		FString RspLastSegment(const FString& Path)
		{
			FString Head, Tail;
			return Path.Split(TEXT("/"), &Head, &Tail, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? Tail : Path;
		}

		/** The knobs RetimeForSyncs chose, relative to the AUTHORED marks it was given (Follower.Marks). */
		FOverrides RspOverridesFrom(const TheatreRouteSync::FFollowerSolve& Follower, const TheatreRouteSync::FRetimeResult& Retime)
		{
			FOverrides O;
			const int32 N = Follower.Marks.Num();
			O.bLegChanged.Init(false, N);
			O.TravelSeconds.Init(-1.0, N);
			O.GaitName.SetNum(N);
			O.ElasticSlackSeconds.Init(0.0, N);
			O.LooseDelayAdjustSeconds.Init(0.0, N);
			for (int32 I = 0; I < N && I < Retime.Marks.Num(); ++I)
			{
				const TheatreGenAnimSolver::FMarkInput& Authored = Follower.Marks[I];
				const TheatreGenAnimSolver::FMarkInput& Fed = Retime.Marks[I];
				if (Fed.TravelSeconds != Authored.TravelSeconds || Fed.GaitName != Authored.GaitName)
				{
					O.bLegChanged[I] = true;
					O.TravelSeconds[I] = Fed.TravelSeconds;
					O.GaitName[I] = Fed.GaitName;
				}
				O.ElasticSlackSeconds[I] = Retime.ElasticSlackSeconds.IsValidIndex(I) ? Retime.ElasticSlackSeconds[I] : 0.0;
				O.LooseDelayAdjustSeconds[I] = Retime.LooseDelayAdjustSeconds.IsValidIndex(I) ? Retime.LooseDelayAdjustSeconds[I] : 0.0;
			}
			return O;
		}

		const FSyncOutcome* RspFindOutcome(const TheatreRouteSync::FRetimeResult& Retime, int32 MarkIndex)
		{
			return Retime.Syncs.FindByPredicate([MarkIndex](const FSyncOutcome& O) { return O.MarkIndex == MarkIndex; });
		}

		/** Did the planner land a synced mark more than a frame from where the pure search put it (doc 94 K1: a clip switched)? */
		bool RspPlannerMissed(const TheatreRouteSync::FRetimeResult& Retime, const FPlannerResult& Verify, const TArray<TheatreRouteSync::FSyncRequest>& Requests,
			double FrameTolSec)
		{
			for (const TheatreRouteSync::FSyncRequest& R : Requests)
			{
				if (!Retime.Solved.Marks.IsValidIndex(R.MarkIndex) || !Verify.ArrivalSeconds.IsValidIndex(R.MarkIndex))
				{
					continue;
				}
				if (FMath::Abs(Verify.ArrivalSeconds[R.MarkIndex] - Retime.Solved.Marks[R.MarkIndex].ArrivalTimeSec) > FrameTolSec)
				{
					return true;
				}
			}
			return false;
		}
	}

	const TCHAR* LexToString(EStatus Status)
	{
		switch (Status)
		{
		case EStatus::Met: return TEXT("met");
		case EStatus::Late: return TEXT("late");
		case EStatus::Early: return TEXT("early");
		case EStatus::Refused: return TEXT("refused");
		case EStatus::NotPlaying: return TEXT("not_playing");
		case EStatus::Broken: return TEXT("broken");
		}
		return TEXT("refused");
	}

	bool ParseMarkSyncs(const TArray<TSharedPtr<FJsonValue>>& Marks, TArray<FMarkSync>& Out, FString& OutError)
	{
		Out.Reset();
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = Marks[I].IsValid() ? Marks[I]->AsObject() : nullptr;
			const TSharedPtr<FJsonValue> SV = M.IsValid() ? M->TryGetField(TEXT("sync")) : nullptr;
			if (!SV.IsValid() || SV->IsNull())
			{
				continue;
			}
			const TSharedPtr<FJsonObject>* SO = nullptr;
			if (!SV->TryGetObject(SO) || !SO || !SO->IsValid())
			{
				OutError = FString::Printf(TEXT("mark %d: sync must be an object or null."), I);
				return false;
			}
			const TSharedPtr<FJsonObject>& S = *SO;
			FMarkSync Sync;
			Sync.MarkIndex = I;
			Sync.MarkName = RspReadString(M, TEXT("name"));
			Sync.LeaderCharacter = RspReadString(S, TEXT("leader_character"));
			Sync.LeaderTakePath = RspReadString(S, TEXT("leader_take_path"));
			Sync.LeaderMark = RspReadString(S, TEXT("leader_mark"));
			RspReadNumber(S, TEXT("offset_seconds"), Sync.OffsetSeconds);
			double Arrive = 0.0;
			if (RspReadNumber(S, TEXT("leader_arrive_seconds"), Arrive))
			{
				Sync.LeaderArriveSeconds = Arrive;
			}
			Sync.Basis = RspReadString(S, TEXT("basis"));
			S->TryGetBoolField(TEXT("leader_not_playing"), Sync.bLeaderNotPlaying);
			Sync.ProblemCode = RspReadString(S, TEXT("problem_code"));
			Sync.Problem = RspReadString(S, TEXT("problem"));
			Sync.Unavailable = RspReadString(S, TEXT("unavailable"));
			if (!Sync.ProblemCode.IsEmpty() && Sync.Problem.IsEmpty())
			{
				Sync.Problem = Sync.ProblemCode; // never an empty card line
			}
			Out.Add(MoveTemp(Sync));
		}
		return true;
	}

	void ParseLeaderStats(const TSharedPtr<FJsonObject>& Root, FLeaderStats& Out)
	{
		Out = FLeaderStats();
		const TSharedPtr<FJsonObject>* Stats = nullptr;
		if (!Root.IsValid() || !Root->TryGetObjectField(TEXT("sync_stats"), Stats) || !Stats || !Stats->IsValid())
		{
			return;
		}
		double V = 0.0;
		if (RspReadNumber(*Stats, TEXT("leader_preview_ms"), V)) { Out.LeaderPreviewMs = V; }
		if (RspReadNumber(*Stats, TEXT("leader_previews"), V)) { Out.LeaderPreviews = FMath::RoundToInt32(V); }
		if (RspReadNumber(*Stats, TEXT("leader_cache_hits"), V)) { Out.LeaderCacheHits = FMath::RoundToInt32(V); }
		if (RspReadNumber(*Stats, TEXT("resolve_ms"), V)) { Out.ResolveMs = V; }
	}

	bool FOverrides::HasAny() const
	{
		return bLegChanged.Contains(true) || ElasticSlackSeconds.ContainsByPredicate([](double S) { return S > 0.0; })
			|| LooseDelayAdjustSeconds.ContainsByPredicate([](double S) { return S != 0.0; });
	}

	bool FOverrides::SameAs(const FOverrides& Other) const
	{
		if (bLegChanged != Other.bLegChanged || ElasticSlackSeconds.Num() != Other.ElasticSlackSeconds.Num()
			|| LooseDelayAdjustSeconds.Num() != Other.LooseDelayAdjustSeconds.Num())
		{
			return false;
		}
		for (int32 I = 0; I < bLegChanged.Num(); ++I)
		{
			if (bLegChanged[I] && (FMath::Abs(TravelSeconds[I] - Other.TravelSeconds[I]) > RspSameSeconds || GaitName[I] != Other.GaitName[I]))
			{
				return false;
			}
		}
		for (int32 I = 0; I < ElasticSlackSeconds.Num(); ++I)
		{
			if (FMath::Abs(ElasticSlackSeconds[I] - Other.ElasticSlackSeconds[I]) > RspSameSeconds)
			{
				return false;
			}
		}
		for (int32 I = 0; I < LooseDelayAdjustSeconds.Num(); ++I)
		{
			if (FMath::Abs(LooseDelayAdjustSeconds[I] - Other.LooseDelayAdjustSeconds[I]) > RspSameSeconds)
			{
				return false;
			}
		}
		return true;
	}

	FString DescribeNotPlaying(const FMarkSync& Sync)
	{
		return FString::Printf(TEXT("follows %s's take %s, which is not the one playing - its times are from that take"),
			Sync.LeaderCharacter.IsEmpty() ? TEXT("the leader") : *Sync.LeaderCharacter, *RspLastSegment(Sync.LeaderTakePath));
	}

	FResult Run(const FPlannerResult& Plain, const TArray<FMarkSync>& Syncs, const TheatreRouteSync::FSyncOptions& Options, FPlanner Planner)
	{
		FResult Result;
		const double Fps = Options.Fps > 0.0 ? Options.Fps : TheatreRouteSync::GDefaultFps;
		const double FrameTolSec = 1.0 / Fps + 1e-9;

		TArray<FMarkSync> Ordered = Syncs;
		Ordered.StableSort([](const FMarkSync& A, const FMarkSync& B) { return A.MarkIndex < B.MarkIndex; });

		// ---- 1. what is shown without a re-time (problems, no number), and the requests for the rest.
		TArray<TheatreRouteSync::FSyncRequest> Requests;
		for (const FMarkSync& S : Ordered)
		{
			FMarkOutcome O;
			O.Sync = S;
			if (Plain.ArrivalSeconds.IsValidIndex(S.MarkIndex))
			{
				O.OwnPaceArriveSeconds = Plain.ArrivalSeconds[S.MarkIndex];
				O.ArriveSeconds = O.OwnPaceArriveSeconds;
			}
			if (!S.Problem.IsEmpty())
			{
				O.Status = EStatus::Broken;
				O.Message = S.Problem;
			}
			else if (!S.LeaderArriveSeconds.IsSet())
			{
				O.Status = EStatus::Refused;
				O.Message = !S.Unavailable.IsEmpty() ? S.Unavailable
					: FString::Printf(TEXT("no time is known for %s's %s, so %s keeps its own pace"),
						S.LeaderCharacter.IsEmpty() ? TEXT("the leader") : *S.LeaderCharacter, *S.LeaderMark, *S.MarkName);
			}
			else if (!Plain.bOk)
			{
				O.Status = EStatus::Refused;
				O.Message = FString::Printf(TEXT("the take's own pace could not be predicted (%s), so it cannot be re-timed"), *Plain.Error);
			}
			else
			{
				O.TargetSeconds = S.LeaderArriveSeconds.GetValue() + S.OffsetSeconds;
				TheatreRouteSync::FSyncRequest R;
				R.MarkIndex = S.MarkIndex;
				R.TargetArrivalSeconds = O.TargetSeconds.GetValue();
				R.LeaderName = S.LeaderCharacter;
				Requests.Add(R);
			}
			Result.Marks.Add(MoveTemp(O));
		}
		if (Requests.Num() == 0)
		{
			return Result;
		}

		// ---- 2. the pure re-time on the plain solve's path / pieces, then ONE verify on the real planner.
		TheatreRouteSync::FRetimeResult Pure = TheatreRouteSync::RetimeForSyncs(Plain.Follower, Requests, Options);
		Result.PureSolveCalls += Pure.SolveCalls;
		Result.Notes.Append(Pure.Notes); // doc 129: empty unless a loosened follower's reference solve failed
		if (!Pure.bOk)
		{
			for (FMarkOutcome& O : Result.Marks)
			{
				if (O.TargetSeconds.IsSet())
				{
					O.Status = EStatus::Refused;
					O.Message = FString::Printf(TEXT("the take's own pace could not be re-solved (%s), so it cannot be re-timed"), *Pure.Error);
				}
			}
			return Result;
		}
		TArray<double> FinalArrivals = Plain.ArrivalSeconds;
		const FOverrides First = RspOverridesFrom(Plain.Follower, Pure);
		if (First.HasAny())
		{
			FPlannerResult Verify;
			++Result.PlannerCalls;
			if (!Planner(First, Verify) || !Verify.bOk)
			{
				// The re-timed take could not be planned: report its own pace, never a time nobody solved.
				Result.Notes.Add(FString::Printf(TEXT("Arrive with: the re-timed take could not be planned (%s); its own pace is shown"), *Verify.Error));
				for (FMarkOutcome& O : Result.Marks)
				{
					if (O.TargetSeconds.IsSet())
					{
						O.Status = EStatus::Refused;
						O.Message = FString::Printf(TEXT("re-timing %s could not be planned (%s) - its own pace is shown"), *O.Sync.MarkName, *Verify.Error);
					}
				}
				return Result;
			}
			Result.ReportedCall = 1;
			Result.Reported = First;
			FinalArrivals = Verify.ArrivalSeconds;

			// ---- 3. K1: the planner switched a clip and the arrival moved: ONE correction from the verify's path, ONE more verify.
			if (RspPlannerMissed(Pure, Verify, Requests, FrameTolSec))
			{
				TheatreRouteSync::FRetimeResult Corrected = TheatreRouteSync::RetimeForSyncs(Verify.Follower, Requests, Options);
				Result.PureSolveCalls += Corrected.SolveCalls;
				for (const FString& Note : Corrected.Notes)
				{
					Result.Notes.AddUnique(Note);
				}
				const FOverrides Second = Corrected.bOk ? RspOverridesFrom(Verify.Follower, Corrected) : FOverrides();
				if (!Corrected.bOk)
				{
					Result.Notes.Add(FString::Printf(TEXT("Arrive with: the correction pass could not re-solve the verified path (%s)"), *Corrected.Error));
				}
				else if (Second.SameAs(First))
				{
					Result.Notes.Add(TEXT("Arrive with: the correction pass chose the same pace; the planner's residual stands"));
				}
				else
				{
					FPlannerResult Again;
					++Result.PlannerCalls;
					if (Planner(Second, Again) && Again.bOk)
					{
						Result.ReportedCall = 2;
						Result.Reported = Second;
						Result.bCorrected = true;
						FinalArrivals = Again.ArrivalSeconds;
						Pure = MoveTemp(Corrected);
					}
					else
					{
						Result.Notes.Add(FString::Printf(TEXT("Arrive with: the corrected take could not be planned (%s); the first re-time is shown"), *Again.Error));
					}
				}
			}
		}

		// ---- 4. the outcome per mark: the REPORTED planner arrival against the target, in the pure re-time's words where they agree.
		for (FMarkOutcome& O : Result.Marks)
		{
			if (!O.TargetSeconds.IsSet())
			{
				continue;
			}
			const int32 M = O.Sync.MarkIndex;
			const FSyncOutcome* PureOutcome = RspFindOutcome(Pure, M);
			if (!PureOutcome || PureOutcome->Status == ESyncStatus::Refused || !FinalArrivals.IsValidIndex(M))
			{
				O.Status = EStatus::Refused;
				O.Message = PureOutcome ? PureOutcome->Message : FString::Printf(TEXT("%s is not a mark of this take"), *O.Sync.MarkName);
				continue;
			}
			if (PureOutcome->bLoose)
			{
				// Doc 129: a loosened follower aims at leader + offset + its allowance - the reported arrival is judged against that.
				O.TargetSeconds = PureOutcome->TargetSeconds;
				O.bLoose = true;
				O.LooseNaturalSeconds = PureOutcome->LooseNaturalSeconds;
				O.LooseAllowanceSeconds = PureOutcome->LooseAllowanceSeconds;
				O.bLooseCapped = PureOutcome->bLooseCapped;
				O.LooseCapSeconds = PureOutcome->LooseCapSeconds;
				O.LooseDepartAdjustSeconds = PureOutcome->LooseDepartAdjustSeconds;
			}
			FSyncOutcome Shown = *PureOutcome;
			Shown.ArrivalSeconds = FinalArrivals[M];
			Shown.LateSeconds = 0.0;
			Shown.EarlySeconds = 0.0;
			const double Residual = Shown.ArrivalSeconds - O.TargetSeconds.GetValue();
			if (FMath::Abs(Residual) <= FrameTolSec)
			{
				Shown.Status = ESyncStatus::Met;
			}
			else if (Residual > 0.0)
			{
				Shown.Status = ESyncStatus::Late;
				Shown.LateSeconds = Residual;
			}
			else
			{
				Shown.Status = ESyncStatus::Early;
				Shown.EarlySeconds = -Residual;
			}
			O.ArriveSeconds = Shown.ArrivalSeconds;
			O.LateSeconds = Shown.LateSeconds;
			O.EarlySeconds = Shown.EarlySeconds;
			O.ElasticWaitSeconds = Shown.ElasticSlackSeconds;
			O.RetimeStatus = TheatreRouteSync::LexToString(Shown.Status);
			if (Shown.Status == ESyncStatus::Met || Shown.Status == PureOutcome->Status)
			{
				// The gaits' own verdict (met, or the amber shortfall "even at a sprint"), with the planner's seconds.
				O.Message = TheatreRouteSync::DescribeOutcome(Shown, Options.FollowerName);
			}
			else
			{
				// Doc 94 K1: the pure search met it (or missed the other way) but the planner's clip choice at the new pace moved the
				// arrival, and the one correction did not bring it back. Said plainly, never hidden.
				O.Message = FString::Printf(TEXT("arrives %.2f s %s at %s: a traversal clip changes at this pace (re-checked once)"),
					FMath::Abs(Residual), Residual > 0.0 ? TEXT("late") : TEXT("early"), *O.Sync.MarkName);
			}
			switch (Shown.Status)
			{
			case ESyncStatus::Met: O.Status = EStatus::Met; break;
			case ESyncStatus::Late: O.Status = EStatus::Late; break;
			default: O.Status = EStatus::Early; break;
			}
			if (O.Sync.bLeaderNotPlaying)
			{
				O.Status = EStatus::NotPlaying;
				O.Message = DescribeNotPlaying(O.Sync) + TEXT("; ") + O.Message;
			}
		}
		return Result;
	}

	TSharedRef<FJsonObject> OutcomeToJson(const FMarkOutcome& O)
	{
		const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("status"), LexToString(O.Status));
		J->SetField(TEXT("retime_status"), RspStrOrNull(O.RetimeStatus));
		J->SetStringField(TEXT("message"), O.Message);
		J->SetField(TEXT("target_seconds"), RspNumOrNull(O.TargetSeconds));
		J->SetField(TEXT("basis"), RspStrOrNull(O.Sync.Basis));
		J->SetNumberField(TEXT("late_seconds"), O.LateSeconds);
		J->SetNumberField(TEXT("early_seconds"), O.EarlySeconds);
		J->SetField(TEXT("arrive_seconds"), RspNumOrNull(O.ArriveSeconds));
		J->SetField(TEXT("own_pace_arrive_seconds"), RspNumOrNull(O.OwnPaceArriveSeconds));
		J->SetNumberField(TEXT("elastic_wait_seconds"), O.ElasticWaitSeconds);
		J->SetStringField(TEXT("leader_character"), O.Sync.LeaderCharacter);
		J->SetStringField(TEXT("leader_take_path"), O.Sync.LeaderTakePath);
		J->SetStringField(TEXT("leader_mark"), O.Sync.LeaderMark);
		J->SetNumberField(TEXT("offset_seconds"), O.Sync.OffsetSeconds);
		J->SetField(TEXT("leader_arrive_seconds"), RspNumOrNull(O.Sync.LeaderArriveSeconds));
		J->SetField(TEXT("problem_code"), RspStrOrNull(O.Sync.ProblemCode));
		if (O.bLoose)
		{
			// Doc 129, additive: only on a loosened follower's re-timed mark (every other sync object is exactly what it was).
			J->SetNumberField(TEXT("loose_natural_seconds"), O.LooseNaturalSeconds);
			J->SetNumberField(TEXT("loose_allowance_seconds"), O.LooseAllowanceSeconds);
			J->SetBoolField(TEXT("loose_capped"), O.bLooseCapped);
			J->SetNumberField(TEXT("loose_cap_seconds"), O.LooseCapSeconds);
			J->SetNumberField(TEXT("loose_depart_adjust_seconds"), O.LooseDepartAdjustSeconds);
		}
		return J;
	}

	TSharedRef<FJsonObject> SummaryToJson(const FResult& Result, const FLeaderStats& Leaders, double RetimeMs)
	{
		const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetNumberField(TEXT("synced_marks"), Result.Marks.Num());
		J->SetNumberField(TEXT("planner_calls"), Result.PlannerCalls);
		J->SetNumberField(TEXT("pure_solve_calls"), Result.PureSolveCalls);
		J->SetBoolField(TEXT("corrected"), Result.bCorrected);
		J->SetNumberField(TEXT("retime_ms"), RetimeMs);
		J->SetNumberField(TEXT("leader_preview_ms"), Leaders.LeaderPreviewMs);
		J->SetNumberField(TEXT("leader_previews"), Leaders.LeaderPreviews);
		J->SetNumberField(TEXT("leader_cache_hits"), Leaders.LeaderCacheHits);
		J->SetNumberField(TEXT("leader_resolve_ms"), Leaders.ResolveMs);
		TArray<TSharedPtr<FJsonValue>> Notes;
		for (const FString& N : Result.Notes)
		{
			Notes.Add(MakeShared<FJsonValueString>(N));
		}
		J->SetArrayField(TEXT("notes"), Notes);
		return J;
	}

	FString DescribeCost(const FResult& Result, const FLeaderStats& Leaders, double RetimeMs)
	{
		TArray<FString> Statuses;
		for (const FMarkOutcome& O : Result.Marks)
		{
			Statuses.Add(FString::Printf(TEXT("%s=%s"), *O.Sync.MarkName, LexToString(O.Status)));
		}
		return FString::Printf(TEXT("arrive-with: %d synced mark(s) [%s]: %d planner call(s) after the plain one%s, %d pure solve(s), %.0f ms re-timing; leaders: %.0f ms resolving (%d preview(s) %.0f ms, %d cache hit(s))"),
			Result.Marks.Num(), *FString::Join(Statuses, TEXT(", ")), Result.PlannerCalls, Result.bCorrected ? TEXT(" (corrected)") : TEXT(""),
			Result.PureSolveCalls, RetimeMs, Leaders.ResolveMs, Leaders.LeaderPreviews, Leaders.LeaderPreviewMs, Leaders.LeaderCacheHits);
	}

	// Doc 94 S6 - the bake's side. (This anonymous namespace merges with the one above; the helpers carry the Rsp prefix.)
	namespace
	{
		/** "Manny2 arrives with Manny1 at m004" - the bake refusal's opening (doc 94 5.4's sentence). */
		FString RspBakeOpening(const FString& FollowerName, const FMarkSync& S)
		{
			const FString Leader = S.LeaderCharacter.IsEmpty() ? FString(TEXT("its leader")) : S.LeaderCharacter;
			return FString::Printf(TEXT("%s arrives with %s at %s (%s's %s)"), FollowerName.IsEmpty() ? TEXT("this character") : *FollowerName,
				*Leader, *S.MarkName, *Leader, *S.LeaderMark);
		}

		FString RspProblemDetail(const TSharedPtr<FJsonValue>& V)
		{
			FString S;
			if (V.IsValid() && V->TryGetString(S))
			{
				return S;
			}
			const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
			const FString Detail = RspReadString(O, TEXT("detail"));
			return !Detail.IsEmpty() ? Detail : RspReadString(O, TEXT("code"));
		}
	}

	bool BakeSyncsFromSnapshot(const TArray<TSharedPtr<FJsonValue>>& Marks, const FString& FollowerName, TArray<FMarkSync>& Out, FString& OutRefusal,
		const TMap<FString, TMap<FString, double>>* KeptLeaderArrivals)
	{
		Out.Reset();
		OutRefusal.Reset();
		TArray<FString> Refusals;
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const TSharedPtr<FJsonObject> M = Marks[I].IsValid() ? Marks[I]->AsObject() : nullptr;
			const TSharedPtr<FJsonValue> SV = M.IsValid() ? M->TryGetField(TEXT("sync")) : nullptr;
			if (!SV.IsValid() || SV->IsNull())
			{
				continue;
			}
			const TSharedPtr<FJsonObject> S = SV->AsObject();
			FMarkSync Sync;
			Sync.MarkIndex = I;
			Sync.MarkName = RspReadString(M, TEXT("name"));
			if (!S.IsValid())
			{
				Refusals.Add(FString::Printf(TEXT("mark %s: its arrive-with could not be read"), *Sync.MarkName));
				continue;
			}
			Sync.LeaderCharacter = RspReadString(S, TEXT("leader_character"));
			Sync.LeaderTakePath = RspReadString(S, TEXT("leader_take_path"));
			Sync.LeaderMark = RspReadString(S, TEXT("leader_mark"));
			RspReadNumber(S, TEXT("offset_seconds"), Sync.OffsetSeconds);
			const FString Opening = RspBakeOpening(FollowerName, Sync);
			const FString Leader = Sync.LeaderCharacter.IsEmpty() ? FString(TEXT("the leader")) : Sync.LeaderCharacter;
			const TArray<TSharedPtr<FJsonValue>>* Problems = nullptr;
			if (S->TryGetArrayField(TEXT("problems"), Problems) && Problems && Problems->Num() > 0)
			{
				// Validity (SYNC_*): get_route_take already reads the take not bakeable on it - this is the backstop, in its own words.
				Refusals.Add(FString::Printf(TEXT("mark %s: %s"), *Sync.MarkName, *RspProblemDetail((*Problems)[0])));
				continue;
			}
			if (Sync.LeaderTakePath.IsEmpty())
			{
				Refusals.Add(FString::Printf(TEXT("%s, but that take no longer exists - pick the mark again, or clear Arrive with"), *Opening));
				continue;
			}
			// Doc 94 6.3 rule 3: the Play batch's leader is its KEPT simulation (what plays), not a recording.
			const TMap<FString, double>* KeptMarks = KeptLeaderArrivals ? KeptLeaderArrivals->Find(RspReadString(S, TEXT("leader_take_id"))) : nullptr;
			const double* KeptArrive = KeptMarks ? KeptMarks->Find(Sync.LeaderMark) : nullptr;
			if (KeptArrive)
			{
				if (RspReadString(S, TEXT("leader_arrive_source")) != TEXT("sync_basis"))
				{
					Refusals.Add(FString::Printf(TEXT("%s, but the snapshot did not take %s's simulated arrival (internal: sync_basis not applied)"), *Opening, *Leader));
					continue;
				}
				Sync.LeaderArriveSeconds = *KeptArrive; // the caller's double: bit-identical to what the leader's Record writes
				Sync.Basis = TEXT("simulated");
				Out.Add(MoveTemp(Sync));
				continue;
			}
			bool bPlaying = false;
			S->TryGetBoolField(TEXT("leader_playing"), bPlaying);
			const FString LeaderState = RspReadString(S, TEXT("leader_state"));
			double Arrive = 0.0;
			const bool bHasArrive = RspReadNumber(S, TEXT("leader_recorded_arrive_seconds"), Arrive);
			if (!bPlaying)
			{
				if (LeaderState == TEXT("NEVER_BAKED") || LeaderState.IsEmpty())
				{
					Refusals.Add(FString::Printf(TEXT("%s, but %s has no recording playing - record %s first (Record does both, %s first)"),
						*Opening, *Leader, *Leader, *Leader));
				}
				else
				{
					// Doc 94 5.5: never re-aimed silently at whichever take of the leader plays.
					Refusals.Add(FString::Printf(TEXT("%s, but %s - activate that take (Theatre.Route.Take.Activate %s) or record it first"),
						*Opening, *DescribeNotPlaying(Sync), *Sync.LeaderTakePath));
				}
				continue;
			}
			if (LeaderState != TEXT("FRESH"))
			{
				Refusals.Add(FString::Printf(TEXT("%s, but %s's recording is out of date (%s) - record %s again first (Record does both, %s first)"),
					*Opening, *Leader, LeaderState.IsEmpty() ? TEXT("state unknown") : *LeaderState, *Leader, *Leader));
				continue;
			}
			if (!bHasArrive)
			{
				Refusals.Add(FString::Printf(TEXT("%s, but %s's playing recording never reached %s (it was cut off) - lengthen the shot or fix %s's take, then record it again"),
					*Opening, *Leader, *Sync.LeaderMark, *Leader));
				continue;
			}
			Sync.LeaderArriveSeconds = Arrive;
			Sync.Basis = TEXT("recorded");
			Out.Add(MoveTemp(Sync));
		}
		if (Refusals.Num() > 0)
		{
			OutRefusal = FString::Join(Refusals, TEXT("; "));
			Out.Reset();
			return false;
		}
		return true;
	}

	bool BakeVerdict(const FResult& Result, TArray<FString>& OutWarnings, FString& OutRefusal)
	{
		OutRefusal.Reset();
		TArray<FString> Refusals;
		for (const FMarkOutcome& O : Result.Marks)
		{
			switch (O.Status)
			{
			case EStatus::Met:
				break;
			case EStatus::Late:
			case EStatus::Early:
				OutWarnings.AddUnique(FString::Printf(TEXT("arrive with: mark %s: %s"), *O.Sync.MarkName, *O.Message));
				break;
			case EStatus::Refused:
			case EStatus::Broken:
			case EStatus::NotPlaying:
				Refusals.Add(FString::Printf(TEXT("mark %s: %s"), *O.Sync.MarkName, *O.Message));
				break;
			}
		}
		for (const FString& Note : Result.Notes)
		{
			OutWarnings.AddUnique(Note);
		}
		if (Refusals.Num() > 0)
		{
			OutRefusal = FString::Join(Refusals, TEXT("; "));
			return false;
		}
		return true;
	}

	FString DescribeBakedArrival(const FString& MarkName, double TargetSeconds, const TOptional<double>& ArrivedSeconds, double Fps)
	{
		if (!ArrivedSeconds.IsSet())
		{
			return FString::Printf(TEXT("never reached %s (aimed for %.2f s): the take was cut off"), *MarkName, TargetSeconds);
		}
		const double FrameTolSec = 1.0 / (Fps > 0.0 ? Fps : TheatreRouteSync::GDefaultFps) + 1e-9;
		const double Off = ArrivedSeconds.GetValue() - TargetSeconds;
		if (FMath::Abs(Off) <= FrameTolSec)
		{
			return FString();
		}
		return FString::Printf(TEXT("arrived %.2f s %s at %s (aimed for %.2f s)"), FMath::Abs(Off), Off > 0.0 ? TEXT("late") : TEXT("early"), *MarkName, TargetSeconds);
	}
}
