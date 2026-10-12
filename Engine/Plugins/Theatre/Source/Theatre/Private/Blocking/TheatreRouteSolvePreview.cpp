// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteSolvePreview.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimSequenceBase.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/SoftObjectPath.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStageSettings.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreRoutePreview, Log, All);

namespace TheatreRouteSolvePreview
{
	namespace
	{
		const TCHAR* GPredictionNote =
			TEXT("PREDICTION, not measurement. Times are the navmesh solver's, in seconds from the shot start. On the GenAnim gate take ")
			TEXT("the bake measured arrivals within ~0.3 frames of them; that agreement exists only for hold/turn marks. Beats other than ")
			TEXT("idle and turn have no baked counterpart yet - see marks[].beats[].status and the arrive/leave caveats. A face-direction turn ")
			TEXT("is timed from the arrival heading of the solved path (second pass, solve_passes 2); a turn toward a target is not. ")
			TEXT("Per-character: a moment chip does not synchronise participants here.");

		// ---- tiny JSON readers (null-tolerant: the Route view uses null for "unauthored") --------------------------------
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

		// ---- tiny JSON builders ------------------------------------------------------------------------------------------
		TSharedRef<FJsonValue> JNum(double V) { return MakeShared<FJsonValueNumber>(V); }
		TSharedRef<FJsonValue> JStr(const FString& V) { return MakeShared<FJsonValueString>(V); }
		TSharedRef<FJsonValue> JBool(bool V) { return MakeShared<FJsonValueBoolean>(V); }
		TSharedRef<FJsonValue> JObj(const TSharedRef<FJsonObject>& V) { return MakeShared<FJsonValueObject>(V); }
		TSharedRef<FJsonValue> JVec(const FVector& V)
		{
			TArray<TSharedPtr<FJsonValue>> A;
			A.Add(JNum(V.X)); A.Add(JNum(V.Y)); A.Add(JNum(V.Z));
			return MakeShared<FJsonValueArray>(A);
		}
		TSharedRef<FJsonValue> JStrArray(const TArray<FString>& In)
		{
			TArray<TSharedPtr<FJsonValue>> A;
			for (const FString& S : In) { A.Add(JStr(S)); }
			return MakeShared<FJsonValueArray>(A);
		}

		FString Serialize(const TSharedRef<FJsonObject>& Obj)
		{
			FString Out;
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
			FJsonSerializer::Serialize(Obj, Writer);
			Writer->Close();
			return Out;
		}

		// ---- the Route -> solver mapping (80a sections 4-5). The BEAT schedule itself is TheatreRouteTiming (doc 81 C2c): one
		// function shared with the bake. This file only keeps the per-mark facts that are not about beats.
		struct FMarkMap
		{
			FString PlaceRef;
			int32 NumEvents = 0;
		};

		/** The animation a beat's `variant` names, when it names one: an object path to a UAnimSequenceBase (sequence, composite or
		 *  montage). Registries of providers are unbuilt (direction_kinds.json: providers are empty), so a path is the only thing
		 *  that can IDENTIFY an asset today; anything else (a plain variant label, no variant) is not resolvable. Playback time =
		 *  play length / |rate scale|. Game thread (a sync load). */
		bool ResolveClipFromVariant(const TheatreRouteTiming::FBeatInput& Beat, double& OutSeconds, FString& OutSource)
		{
			if (!Beat.Variant.StartsWith(TEXT("/")))
			{
				return false;
			}
			const FSoftObjectPath Path(Beat.Variant);
			const UAnimSequenceBase* Anim = Path.IsValid() ? Cast<UAnimSequenceBase>(Path.TryLoad()) : nullptr;
			if (!Anim)
			{
				return false;
			}
			const double Rate = FMath::Abs(static_cast<double>(Anim->RateScale));
			const double Length = Anim->GetPlayLength();
			if (Rate < UE_KINDA_SMALL_NUMBER || Length <= 0.0)
			{
				return false;
			}
			OutSeconds = Length / Rate;
			OutSource = FString::Printf(TEXT("%s: play length %.3f s / rate scale %.3f"), *Beat.Variant, Length, Rate);
			return true;
		}

		TSharedRef<FJsonObject> MakeFailure(const FString& Stage, const FString& Message, const TArray<FString>* Warnings = nullptr)
		{
			const TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
			R->SetBoolField(TEXT("ok"), false);
			R->SetStringField(TEXT("failed_stage"), Stage);
			R->SetStringField(TEXT("message"), Message);
			R->SetField(TEXT("warnings"), JStrArray(Warnings ? *Warnings : TArray<FString>()));
			R->SetStringField(TEXT("prediction_note"), GPredictionNote);
			return R;
		}

		/** The solver's Warnings also carry its per-corner LOG; those are information (the baker filters them the same way). */
		bool IsCornerInfoLine(const FString& Line)
		{
			return Line.StartsWith(TEXT("corner "))
				&& (Line.Contains(TEXT(" rounded r=")) || Line.Contains(TEXT("kept sharp (D13)")));
		}

		FString NormalizePath(const FString& P)
		{
			FString Out = FPaths::ConvertRelativePathToFull(P);
			FPaths::NormalizeFilename(Out);
			return Out;
		}
	}

	bool Run(const FString& InInputJson, FString& OutResultJson, FString& OutMessage)
	{
		OutResultJson.Reset();
		OutMessage.Reset();
		if (!IsInGameThread())
		{
			OutMessage = TEXT("PreviewRouteSolve must run on the game thread.");
			return false;
		}

		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(InInputJson), Root) || !Root.IsValid())
		{
			OutMessage = TEXT("input is not a JSON object.");
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* MarkValues = nullptr;
		if (!Root->TryGetArrayField(TEXT("marks"), MarkValues) || !MarkValues)
		{
			OutMessage = TEXT("input has no 'marks' array.");
			return false;
		}
		const FString StagePath = ReadString(Root, TEXT("stage_path"));

		auto Emit = [&OutResultJson](const TSharedRef<FJsonObject>& R)
		{
			OutResultJson = Serialize(R);
			return true;
		};

		if (MarkValues->Num() < 2)
		{
			return Emit(MakeFailure(TEXT("input"), FString::Printf(TEXT("need a START and at least one more mark; got %d."), MarkValues->Num())));
		}
		if (!GEditor)
		{
			OutMessage = TEXT("no editor.");
			return false;
		}

		// ---- the turn rate, from the SAME source the baker uses (the proxy class CDO's driver - no spawn).
		const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();
		UClass* ProxyClass = Settings.SimulationProxyClass.Get() ? Settings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
		const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
		const UTheatreNavDriverComponent* CdoDriver = Cdo ? Cdo->GetNavDriver() : nullptr;
		if (!CdoDriver)
		{
			return Emit(MakeFailure(TEXT("driver"), FString::Printf(TEXT("cannot read the proxy CDO's nav driver (%s)."), *ProxyClass->GetName())));
		}
		if (!CdoDriver->bUseMeasuredGaitProfile)
		{
			return Emit(MakeFailure(TEXT("driver"), FString::Printf(TEXT("%s's nav driver has bUseMeasuredGaitProfile off - the solver's ramps are the measured profile's (the baker refuses the same)."), *ProxyClass->GetName())));
		}
		const double TurnRateDegS = CdoDriver->StandingTurnRateDegS;

		// ---- the beat schedule: ONE function, shared with the bake (TheatreRouteTiming, doc 81 C2c). Hold, net turn, per-beat
		// offset / duration and the sequential facing all come from it; nothing below re-derives them.
		TheatreRouteTiming::FOptions TimingOptions;
		TimingOptions.TurnRateDegS = TurnRateDegS;
		TimingOptions.ResolveAnimDuration = &ResolveClipFromVariant;
		TArray<TheatreRouteTiming::FMarkInput> TimingMarks;
		FString TimingError;
		if (!TheatreRouteTiming::ParseMarksJson(*MarkValues, TimingMarks, TimingError))
		{
			return Emit(MakeFailure(TEXT("input"), TimingError));
		}
		// Pass-1 plan: names and Route kinds for the mapping below (the arrival headings the second pass adds change neither). The plan
		// the result reports is PlanAndSolve's final one.
		const TheatreRouteTiming::FTakePlan FirstPlan = TheatreRouteTiming::PlanTake(TimingMarks, TimingOptions);

		// ---- map every mark. Refusals happen here, before any navmesh work.
		const int32 NumMarks = MarkValues->Num();
		TArray<TheatreGenAnimSolver::FMarkInput> SolverMarks;
		TArray<FMarkMap> Maps;
		TArray<FString> TopLevelIgnored; // flat, human-readable: every Route feature the solver cannot express
		for (int32 I = 0; I < NumMarks; ++I)
		{
			const TSharedPtr<FJsonObject> M = (*MarkValues)[I].IsValid() ? (*MarkValues)[I]->AsObject() : nullptr;
			if (!M.IsValid())
			{
				return Emit(MakeFailure(TEXT("input"), FString::Printf(TEXT("mark %d is not an object."), I)));
			}
			FMarkMap Map;
			const TheatreRouteTiming::FMarkPlan& Plan = FirstPlan.Marks[I];
			const FString& MarkName = Plan.Name;
			Map.PlaceRef = ReadString(M, TEXT("place_ref"));

			const TArray<TSharedPtr<FJsonValue>>* Loc = nullptr;
			if (!M->TryGetArrayField(TEXT("location"), Loc) || !Loc || Loc->Num() != 3)
			{
				return Emit(MakeFailure(TEXT("input"), FString::Printf(
					TEXT("mark %s has no location[3]. A place-ref mark's location is derived from its place slot; the preview does not resolve places - pass the resolved location."), *MarkName)));
			}
			TheatreGenAnimSolver::FMarkInput In;
			In.LocationUE = FVector((*Loc)[0]->AsNumber(), (*Loc)[1]->AsNumber(), (*Loc)[2]->AsNumber());

			const FString LegPath = ReadString(M, TEXT("leg_path"));
			if (I > 0 && LegPath.Equals(TEXT("direct"), ESearchCase::IgnoreCase))
			{
				return Emit(MakeFailure(TEXT("input"), FString::Printf(
					TEXT("mark %s: legPath 'direct' is not expressible - the solver navmesh-routes every leg and a direct leg would get the wrong polyline and a silently wrong time. Use 'navmesh' for the preview."), *MarkName)));
			}

			// START has nothing travelling into it (the baker forces -1 / "" the same way).
			double Travel = -1.0;
			if (I > 0 && ReadNumber(M, TEXT("travel_seconds"), Travel) && Travel > 0.0)
			{
				In.TravelSeconds = Travel;
			}
			else
			{
				In.TravelSeconds = -1.0;
			}
			In.GaitName = I == 0 ? FString() : ReadString(M, TEXT("gait"));

			const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
			if (M->TryGetArrayField(TEXT("events"), Events) && Events)
			{
				Map.NumEvents = Events->Num();
				for (const TSharedPtr<FJsonValue>& E : *Events)
				{
					const TSharedPtr<FJsonObject> EO = E.IsValid() ? E->AsObject() : nullptr;
					TopLevelIgnored.Add(FString::Printf(TEXT("mark %s: leg event '%s' (%s) is not modelled - a montage replaces part of the leg; the plain leg is timed"),
						*MarkName, EO.IsValid() ? *ReadString(EO, TEXT("name")) : TEXT("?"), EO.IsValid() ? *ReadString(EO, TEXT("kind")) : TEXT("?")));
				}
			}

			if (Plan.RouteKind == TEXT("GOAL_PASS"))
			{
				TopLevelIgnored.Add(FString::Printf(TEXT("mark %s: endBehavior walkOn is not expressible - the solver's last mark is always a full stop, so its arrival is solved as a stop"), *MarkName));
			}

			// HoldSeconds / TurnDeltaDeg are fed per solve from the plan of that pass (PlanAndSolve below); the beat lines in `ignored` come
			// from the FINAL plan (a faceDirection turn the second pass timed is no longer ignored).
			SolverMarks.Add(In);
			Maps.Add(MoveTemp(Map));
		}

		// ---- the world: the editor world, the stage the marks belong to.
		UWorld* World = GEditor->GetEditorWorldContext().World();
		if (!World)
		{
			return Emit(MakeFailure(TEXT("world"), TEXT("no editor world.")));
		}
		if (!StagePath.IsEmpty())
		{
			bool bFound = false;
			for (TActorIterator<AUsdStageActor> It(World); It && !bFound; ++It)
			{
				const UE::FUsdStage& Stage = static_cast<const AUsdStageActor*>(*It)->GetUsdStage();
				if (Stage && FPaths::IsSamePath(NormalizePath(Stage.GetRootLayer().GetRealPath()), NormalizePath(StagePath)))
				{
					bFound = true;
				}
			}
			if (!bFound)
			{
				return Emit(MakeFailure(TEXT("stage"), FString::Printf(TEXT("no AUsdStageActor in the editor world shows %s - the navmesh would be baked from the wrong geometry."), *StagePath)));
			}
		}

		// ---- THE SOLVE, in two passes (doc 82 section 4): solve -> each mark's arrival heading from the solved driven polyline ->
		// re-plan (faceDirection turns get an angle and a duration) -> re-solve only if that changed a solver input. A relative-turn-only
		// take is solved ONCE (its numbers cannot move). StartYawDeg 0: it is output-only in the solver (80a section 3); START's own
		// arrival facing stays unknown here (the placed yaw is the bake's), so a START faceDirection turn stays "unknown until baked".
		TheatreGenAnimSolveWorld::FWorldSolveOutput Solve;
		FString SolveShapeError;
		auto SolveOnce = [&](const TheatreRouteTiming::FTakePlan& PassPlan, TheatreRouteTiming::FSolvedPath& OutPath) -> bool
		{
			TArray<TheatreGenAnimSolver::FMarkInput> Fed = SolverMarks;
			for (int32 I = 0; I < NumMarks; ++I)
			{
				Fed[I].HoldSeconds = PassPlan.Marks[I].SolverHoldSeconds;
				Fed[I].TurnDeltaDeg = PassPlan.Marks[I].NetTurnDeg;
			}
			Solve = TheatreGenAnimSolveWorld::FWorldSolveOutput();
			TheatreGenAnimSolveWorld::SolveOnWorldNavmesh(World, Fed, /*StartYawDeg=*/0.0, TurnRateDegS,
				TheatreGenAnimSolveWorld::ComputeSearchBox(Fed), Solve);
			if (!Solve.bOk)
			{
				return false;
			}
			const TheatreGenAnimSolver::FSolveResult& S = Solve.Solved;
			if (S.Marks.Num() != NumMarks || Solve.MarkWaypointIndex.Num() != NumMarks || S.DrivenSourceIndex.Num() != S.DrivenPoints.Num())
			{
				SolveShapeError = FString::Printf(TEXT("solver returned %d marks / %d mark waypoints / %d driven sources for %d inputs and %d driven points."),
					S.Marks.Num(), Solve.MarkWaypointIndex.Num(), S.DrivenSourceIndex.Num(), NumMarks, S.DrivenPoints.Num());
				return false;
			}
			// A START / STOP / GOAL is ONE sharp driven vertex (the baker's IndexDrivenMarks rule); a PASS is rounded into an arc and has
			// no beats, so it needs no heading. A mark that does not map to exactly one point gets no heading (its turns stay unknown).
			OutPath.Points = S.DrivenPoints;
			OutPath.MarkPointIndex.Init(INDEX_NONE, NumMarks);
			for (int32 I = 0; I < NumMarks; ++I)
			{
				if (S.Marks[I].Kind == TheatreGenAnimSolver::EMarkKind::Pass)
				{
					continue;
				}
				int32 Hit = INDEX_NONE;
				int32 Hits = 0;
				for (int32 D = 0; D < S.DrivenSourceIndex.Num(); ++D)
				{
					if (S.DrivenSourceIndex[D] == Solve.MarkWaypointIndex[I])
					{
						Hit = D;
						++Hits;
					}
				}
				OutPath.MarkPointIndex[I] = Hits == 1 ? Hit : INDEX_NONE;
			}
			return true;
		};
		TheatreRouteTiming::FTwoPassResult TwoPass;
		if (!TheatreRouteTiming::PlanAndSolve(TimingMarks, TimingOptions, SolveOnce, TwoPass))
		{
			if (!SolveShapeError.IsEmpty())
			{
				return Emit(MakeFailure(TEXT("solve"), SolveShapeError, &Solve.Solved.Warnings));
			}
			return Emit(MakeFailure(Solve.FailedStage, TwoPass.NumSolves > 1 ? FString::Printf(TEXT("second solve (after the arrival headings timed the turns): %s"), *Solve.Message) : Solve.Message,
				&Solve.Solved.Warnings));
		}
		const TheatreRouteTiming::FTakePlan& TimingPlan = TwoPass.Plan;
		const TheatreGenAnimSolver::FSolveResult& Solved = Solve.Solved;
		for (int32 I = 0; I < NumMarks; ++I)
		{
			for (const TheatreRouteTiming::FBeatPlan& B : TimingPlan.Marks[I].Beats)
			{
				if (B.Status != TEXT("modeled"))
				{
					TopLevelIgnored.Add(FString::Printf(TEXT("mark %s beat %s (%s): %s - %s"), *TimingPlan.Marks[I].Name, *B.Name, *B.Kind, *B.Status, *B.Reason));
				}
			}
		}

		// ---- result
		const TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetBoolField(TEXT("ok"), true);
		R->SetStringField(TEXT("failed_stage"), FString());
		R->SetStringField(TEXT("message"), FString());
		R->SetStringField(TEXT("prediction_note"), GPredictionNote);
		R->SetNumberField(TEXT("turn_rate_deg_s"), TurnRateDegS);
		R->SetNumberField(TEXT("gait_style_index"), Solve.GaitStyleIndex);
		R->SetNumberField(TEXT("start_yaw_deg_assumed"), 0.0);
		R->SetNumberField(TEXT("triangles_gathered"), Solve.TrianglesGathered);
		R->SetNumberField(TEXT("predicted_total_seconds"), Solved.Marks.Last().DepartureTimeSec);
		R->SetNumberField(TEXT("solve_passes"), TwoPass.NumSolves); // doc 82: 2 = the arrival headings timed a turn and the take was re-solved

		TArray<FString> Warnings, CornerLog;
		for (const FString& W : Solved.Warnings)
		{
			(IsCornerInfoLine(W) ? CornerLog : Warnings).AddUnique(W);
		}
		for (const FString& Note : TwoPass.Notes)
		{
			Warnings.AddUnique(Note);
		}

		// legs (index 0 is a placeholder: Legs[i] is the leg INTO mark i)
		TArray<TSharedPtr<FJsonValue>> LegValues;
		static const TCHAR* GaitNames[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
		for (int32 I = 1; I < Solved.Legs.Num(); ++I)
		{
			const TheatreGenAnimSolver::FLegResult& Leg = Solved.Legs[I];
			const TSharedRef<FJsonObject> L = MakeShared<FJsonObject>();
			L->SetNumberField(TEXT("from_mark"), Leg.FromMarkIndex);
			L->SetNumberField(TEXT("to_mark"), Leg.ToMarkIndex);
			L->SetStringField(TEXT("gait"), GaitNames[FMath::Clamp(Leg.GaitIndex, 0, 2)]);
			L->SetBoolField(TEXT("gait_auto"), Leg.bGaitWasAuto);
			L->SetNumberField(TEXT("cruise_cm_s"), Leg.CruiseCmS);
			L->SetNumberField(TEXT("straight_length_cm"), Leg.StraightLengthCm);
			L->SetNumberField(TEXT("rounded_length_cm"), Leg.RoundedLengthCm);
			L->SetNumberField(TEXT("travel_seconds"), Leg.TravelSecondsSolved);
			L->SetStringField(TEXT("travel_source"), Leg.bAuthoredTravel ? TEXT("authored") : TEXT("natural"));
			L->SetBoolField(TEXT("outside_gait_band"), Leg.bOutsideGaitBand);
			L->SetBoolField(TEXT("infeasible"), Leg.bInfeasible);
			L->SetNumberField(TEXT("start_speed_cm_s"), Leg.StartSpeedCmS);
			L->SetNumberField(TEXT("end_speed_cm_s"), Leg.EndSpeedCmS);
			TArray<FString> LW;
			for (const FString& W : Leg.Warnings)
			{
				if (!IsCornerInfoLine(W)) { LW.Add(W); }
			}
			L->SetField(TEXT("warnings"), JStrArray(LW));
			LegValues.Add(JObj(L));
			if (Leg.bOutsideGaitBand)
			{
				bool bMentioned = false;
				for (const FString& W : Leg.Warnings) { bMentioned |= W.Contains(TEXT("band")); }
				if (!bMentioned)
				{
					Warnings.AddUnique(FString::Printf(TEXT("leg %d: %s driven outside its band at %.0f cm/s to hit the authored time (D20)"),
						I, GaitNames[FMath::Clamp(Leg.GaitIndex, 0, 2)], Leg.CruiseCmS));
				}
			}
		}
		R->SetField(TEXT("legs"), MakeShared<FJsonValueArray>(LegValues));

		// marks, with the caveat codes that accumulate forward (80a section 5)
		TArray<FString> Running;
		TArray<TSharedPtr<FJsonValue>> MarkOut;
		for (int32 I = 0; I < NumMarks; ++I)
		{
			const FMarkMap& Map = Maps[I];
			const TheatreRouteTiming::FMarkPlan& Plan = TimingPlan.Marks[I];
			const TheatreGenAnimSolver::FMarkResult& SM = Solved.Marks[I];
			if (!Plan.RouteKind.Equals(TheatreGenAnimSolver::LexToString(SM.Kind)) && !(Plan.RouteKind == TEXT("GOAL_PASS") && SM.Kind == TheatreGenAnimSolver::EMarkKind::Goal))
			{
				Warnings.AddUnique(FString::Printf(TEXT("mark %s: Route says %s, the solver classified it %s"), *Plan.Name, *Plan.RouteKind, TheatreGenAnimSolver::LexToString(SM.Kind)));
			}
			if (Map.NumEvents > 0)
			{
				Running.AddUnique(TEXT("leg_event_unmodeled")); // the leg INTO this mark - affects its arrival
			}
			const TArray<FString> ArriveCaveats = Running;
			if (Plan.bLosesTime) { Running.AddUnique(TEXT("lower_bound")); }
			if (Plan.bHasChip) { Running.AddUnique(TEXT("unsynchronised")); }
			const TArray<FString> LeaveCaveats = Running;

			const TSharedRef<FJsonObject> M = MakeShared<FJsonObject>();
			M->SetNumberField(TEXT("index"), I);
			M->SetStringField(TEXT("name"), Plan.Name);
			M->SetStringField(TEXT("route_kind"), Plan.RouteKind);
			M->SetStringField(TEXT("solver_kind"), TheatreGenAnimSolver::LexToString(SM.Kind));
			M->SetField(TEXT("location"), JVec(SM.LocationUE));
			M->SetNumberField(TEXT("predicted_arrive_seconds"), SM.ArrivalTimeSec);
			M->SetNumberField(TEXT("predicted_leave_seconds"), SM.DepartureTimeSec);
			M->SetNumberField(TEXT("hold_seconds"), SM.HoldSeconds);
			M->SetBoolField(TEXT("hold_is_epsilon"), Plan.bHoldEpsilon);
			M->SetNumberField(TEXT("turn_degrees"), SM.TurnDeltaDeg);
			M->SetNumberField(TEXT("turn_duration_seconds"), SM.TurnDurationSec);
			M->SetBoolField(TEXT("held_until_shot_end"), Plan.bHeldUntilShotEnd);
			M->SetBoolField(TEXT("all_beats_timed"), Plan.AllBeatsTimed());
			M->SetBoolField(TEXT("net_turn_known"), Plan.bNetTurnKnown);
			// doc 82: the facing the second pass read off the solved path (null: START in the preview, a PASS, no usable segment) and
			// the facing the beats leave the character with (null when an earlier turn's angle is unknown).
			M->SetField(TEXT("arrival_yaw_deg"), TwoPass.ArrivalYawDeg.IsValidIndex(I) && TwoPass.ArrivalYawDeg[I].IsSet()
				? JNum(*TwoPass.ArrivalYawDeg[I]) : TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
			M->SetField(TEXT("departure_yaw_deg"), Plan.DepartureYawDeg.IsSet() ? JNum(*Plan.DepartureYawDeg) : TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
			M->SetField(TEXT("arrive_caveats"), JStrArray(ArriveCaveats));
			M->SetField(TEXT("leave_caveats"), JStrArray(LeaveCaveats));
			if (!Map.PlaceRef.IsEmpty())
			{
				M->SetStringField(TEXT("place_ref"), Map.PlaceRef);
			}
			TArray<TSharedPtr<FJsonValue>> BeatOut;
			// The schedule (offset_seconds / duration_seconds, null = unknown; see TheatreRouteTiming.h) comes straight from the
			// shared plan - the manual beat editor reads exactly these two fields.
			for (const TheatreRouteTiming::FBeatPlan& B : Plan.Beats)
			{
				BeatOut.Add(JObj(TheatreRouteTiming::BeatPlanToJson(B)));
			}
			M->SetField(TEXT("beats"), MakeShared<FJsonValueArray>(BeatOut));
			MarkOut.Add(JObj(M));
		}
		R->SetField(TEXT("marks"), MakeShared<FJsonValueArray>(MarkOut));
		R->SetField(TEXT("ignored"), JStrArray(TopLevelIgnored));
		R->SetField(TEXT("untimed_beats"), JStrArray(TimingPlan.DescribeUntimedBeats()));

		// the driven (corner-rounded) polyline + the per-point leg speed / gait the ghost path can colour by
		TArray<TSharedPtr<FJsonValue>> Poly, PolySpeed, PolyGait;
		for (int32 I = 0; I < Solved.DrivenPoints.Num(); ++I)
		{
			Poly.Add(JVec(Solved.DrivenPoints[I]));
			PolySpeed.Add(JNum(Solved.DrivenLegSpeedCmS.IsValidIndex(I) ? Solved.DrivenLegSpeedCmS[I] : 0.0));
			PolyGait.Add(JStr(Solved.DrivenLegGaitIndex.IsValidIndex(I) ? GaitNames[FMath::Clamp<int32>(Solved.DrivenLegGaitIndex[I], 0, 2)] : TEXT("")));
		}
		R->SetField(TEXT("driven_polyline"), MakeShared<FJsonValueArray>(Poly));
		R->SetField(TEXT("driven_leg_speed_cm_s"), MakeShared<FJsonValueArray>(PolySpeed));
		R->SetField(TEXT("driven_leg_gait"), MakeShared<FJsonValueArray>(PolyGait));

		R->SetField(TEXT("warnings"), JStrArray(Warnings));
		R->SetField(TEXT("corner_log"), JStrArray(CornerLog));
		return Emit(R);
	}

	void LogSummary(const FString& InResultJson)
	{
		TSharedPtr<FJsonObject> R;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(InResultJson), R) || !R.IsValid())
		{
			UE_LOG(LogTheatreRoutePreview, Error, TEXT("result is not a JSON object."));
			return;
		}
		auto Strings = [](const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			TArray<FString> Out;
			const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
			if (O->TryGetArrayField(Field, A) && A)
			{
				for (const TSharedPtr<FJsonValue>& V : *A) { FString S; if (V->TryGetString(S)) { Out.Add(S); } }
			}
			return Out;
		};
		auto Joined = [](const TArray<FString>& A) { return A.Num() ? FString::Join(A, TEXT(",")) : FString(TEXT("-")); };

		if (!ReadBool(R, TEXT("ok")))
		{
			UE_LOG(LogTheatreRoutePreview, Error, TEXT("=== Route solve preview FAILED (%s): %s ==="), *ReadString(R, TEXT("failed_stage")), *ReadString(R, TEXT("message")));
			for (const FString& W : Strings(R, TEXT("warnings"))) { UE_LOG(LogTheatreRoutePreview, Error, TEXT("  solver: %s"), *W); }
			return;
		}
		double Total = 0.0, Rate = 0.0, Passes = 1.0;
		R->TryGetNumberField(TEXT("predicted_total_seconds"), Total);
		R->TryGetNumberField(TEXT("turn_rate_deg_s"), Rate);
		R->TryGetNumberField(TEXT("solve_passes"), Passes);
		const TArray<TSharedPtr<FJsonValue>>* Poly = nullptr;
		R->TryGetArrayField(TEXT("driven_polyline"), Poly);
		UE_LOG(LogTheatreRoutePreview, Log, TEXT("=== Route solve preview: predicted take %.3fs, %d driven points, standing turn %.0f deg/s, %d solve pass(es) ==="),
			Total, Poly ? Poly->Num() : 0, Rate, FMath::RoundToInt32(Passes));
		UE_LOG(LogTheatreRoutePreview, Log, TEXT("  NOTE: %s"), *ReadString(R, TEXT("prediction_note")));

		const TArray<TSharedPtr<FJsonValue>>* Legs = nullptr;
		if (R->TryGetArrayField(TEXT("legs"), Legs) && Legs)
		{
			for (const TSharedPtr<FJsonValue>& V : *Legs)
			{
				const TSharedPtr<FJsonObject> L = V->AsObject();
				double From = 0, To = 0, Cruise = 0, Len = 0, Travel = 0;
				L->TryGetNumberField(TEXT("from_mark"), From); L->TryGetNumberField(TEXT("to_mark"), To);
				L->TryGetNumberField(TEXT("cruise_cm_s"), Cruise); L->TryGetNumberField(TEXT("rounded_length_cm"), Len);
				L->TryGetNumberField(TEXT("travel_seconds"), Travel);
				UE_LOG(LogTheatreRoutePreview, Log, TEXT("  leg %d->%d: %s%s cruise %.0f cm/s%s, %.0fcm, travel %.3fs (%s)%s"),
					int32(From), int32(To), *ReadString(L, TEXT("gait")), ReadBool(L, TEXT("gait_auto")) ? TEXT(" (auto)") : TEXT(" (explicit)"),
					Cruise, ReadBool(L, TEXT("outside_gait_band")) ? TEXT(" OUTSIDE ITS BAND") : TEXT(""), Len, Travel,
					*ReadString(L, TEXT("travel_source")), ReadBool(L, TEXT("infeasible")) ? TEXT(" INFEASIBLE") : TEXT(""));
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
		if (R->TryGetArrayField(TEXT("marks"), Marks) && Marks)
		{
			for (const TSharedPtr<FJsonValue>& V : *Marks)
			{
				const TSharedPtr<FJsonObject> M = V->AsObject();
				double Idx = 0, Arr = 0, Lv = 0, Hold = 0, Turn = 0;
				M->TryGetNumberField(TEXT("index"), Idx); M->TryGetNumberField(TEXT("predicted_arrive_seconds"), Arr);
				M->TryGetNumberField(TEXT("predicted_leave_seconds"), Lv); M->TryGetNumberField(TEXT("hold_seconds"), Hold);
				M->TryGetNumberField(TEXT("turn_degrees"), Turn);
				auto Yaw = [&M](const TCHAR* Field)
				{
					double V = 0.0;
					return M->TryGetNumberField(Field, V) ? FString::Printf(TEXT("%.1f"), V) : FString(TEXT("?"));
				};
				UE_LOG(LogTheatreRoutePreview, Log, TEXT("  mark %s [%d] %s: predicted arrive %.3fs leave %.3fs (hold %.2fs%s, turn %+.1fdeg)  caveats arrive[%s] leave[%s]  facing %s -> %s deg"),
					*ReadString(M, TEXT("name")), int32(Idx), *ReadString(M, TEXT("route_kind")), Arr, Lv, Hold,
					ReadBool(M, TEXT("hold_is_epsilon")) ? TEXT(" EPSILON") : TEXT(""), Turn,
					*Joined(Strings(M, TEXT("arrive_caveats"))), *Joined(Strings(M, TEXT("leave_caveats"))),
					*Yaw(TEXT("arrival_yaw_deg")), *Yaw(TEXT("departure_yaw_deg")));
				const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
				if (M->TryGetArrayField(TEXT("beats"), Beats) && Beats)
				{
					auto Seconds = [](const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
					{
						double V = 0.0;
						return O->TryGetNumberField(Field, V) ? FString::Printf(TEXT("%.3fs"), V) : FString(TEXT("unknown"));
					};
					for (const TSharedPtr<FJsonValue>& BV : *Beats)
					{
						const TSharedPtr<FJsonObject> B = BV->AsObject();
						UE_LOG(LogTheatreRoutePreview, Log, TEXT("      beat %s %s: offset %s duration %s [%s / %s]"),
							*ReadString(B, TEXT("name")), *ReadString(B, TEXT("kind")), *Seconds(B, TEXT("offset_seconds")),
							*Seconds(B, TEXT("duration_seconds")), *ReadString(B, TEXT("status")), *ReadString(B, TEXT("timing")));
					}
				}
			}
		}
		for (const FString& S : Strings(R, TEXT("ignored"))) { UE_LOG(LogTheatreRoutePreview, Warning, TEXT("  IGNORED: %s"), *S); }
		for (const FString& S : Strings(R, TEXT("warnings"))) { UE_LOG(LogTheatreRoutePreview, Warning, TEXT("  warning: %s"), *S); }
		UE_LOG(LogTheatreRoutePreview, Log, TEXT("  (%d corner log line(s) omitted)"), Strings(R, TEXT("corner_log")).Num());
	}

	namespace
	{
		void RunConsole(const TArray<FString>& Args)
		{
			if (Args.Num() < 1)
			{
				UE_LOG(LogTheatreRoutePreview, Warning, TEXT("Usage: Theatre.Route.PreviewSolve <take_path>   e.g. /world/sc_02/takes/paler_1_ab12cd34/rt_0123abcd  (the entered shot's Character Route take; READ-ONLY)"));
				return;
			}
			UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
			if (!Shot)
			{
				UE_LOG(LogTheatreRoutePreview, Error, TEXT("Theatre.Route.PreviewSolve: no shot is entered."));
				return;
			}
			FString StagePath, ShotId, CtxError;
			if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, CtxError))
			{
				UE_LOG(LogTheatreRoutePreview, Error, TEXT("Theatre.Route.PreviewSolve: %s"), *CtxError);
				return;
			}
			const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), StagePath);
			Kwargs->SetStringField(TEXT("shot"), ShotId);
			Kwargs->SetStringField(TEXT("take_path"), Args[0]);

			// The whole chain on purpose: console -> querylib.preview_route_take_solve -> get_route_take -> ue_bridge -> Run().
			TSharedPtr<FJsonValue> Result;
			FString PyError;
			if (!TheatreGenAnim::CallPython(TEXT("querylib.preview_route_take_solve"), Kwargs, Result, PyError))
			{
				UE_LOG(LogTheatreRoutePreview, Error, TEXT("Theatre.Route.PreviewSolve: %s"), *PyError);
				return;
			}
			if (!Result.IsValid() || Result->Type != EJson::Object)
			{
				UE_LOG(LogTheatreRoutePreview, Error, TEXT("Theatre.Route.PreviewSolve: unexpected result shape."));
				return;
			}
			UE_LOG(LogTheatreRoutePreview, Log, TEXT("Theatre.Route.PreviewSolve %s (stage %s, shot %s)"), *Args[0], *StagePath, *ShotId);
			LogSummary(Serialize(Result->AsObject().ToSharedRef()));
		}

		static FAutoConsoleCommand GPreviewSolveCmd(
			TEXT("Theatre.Route.PreviewSolve"),
			TEXT("BA1. READ-ONLY navmesh solve preview of a CHARACTER Route take in the entered shot: driven polyline, per-leg gait/speed, ")
			TEXT("predicted arrive/leave per mark, ignored beats. No proxy, no clock, no write. Usage: Theatre.Route.PreviewSolve <take_path>"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&RunConsole));
	}
}
