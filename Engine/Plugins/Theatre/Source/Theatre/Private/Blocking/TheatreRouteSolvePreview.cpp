// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteSolvePreview.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimSequenceBase.h"
#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreFightPairs.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreRouteSync.h"
#include "Blocking/TheatreRouteSyncPreview.h"
#include "Blocking/TheatreRouteSyncPlanner.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreRouteTraversal.h"
#include "Blocking/TheatreRouteInStride.h"
#include "Blocking/TheatreRouteSit.h"
#include "Blocking/TheatreShotSimCommon.h"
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
			TEXT("the bake measured arrivals within ~0.3 frames of them; that agreement exists only for hold/turn marks. A look-around is timed ")
			TEXT("from the clip the bake plays (marks[].beats[].clip); sitOn / standUp have no baked counterpart yet - see marks[].beats[].status ")
			TEXT("and the arrive/leave caveats. A face-direction turn ")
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

		/** Doc 89a X4: printed only for a take that carries a traversal (a take without one gets the pre-X4 result, field for field). */
		const TCHAR* GTraversalNote =
			TEXT("Traversals (vault / hurdle / mantle / climb): the leg is planned navmesh -> take-off, the clip straight from the take-off to the ")
			TEXT("landing (through / over the obstacle, no navmesh), navmesh from the landing on (a mantle / climb: a straight walk forward on the top to its ")
			TEXT("mark - or, when the clip lands at or past the mark, the landing IS the mark's arrival, at the hand-back, with no walk: traversals[].arrival / ")
			TEXT("marks[].traversal.arrival say how far past). A vault / hurdle mark is crossed mid-clip at take-off + the clip's time to the ledge. Clip times and speeds are read off the ")
			TEXT("clip (traversals[].speed_source); no traversal has been baked yet (slice X5), so these are the plan the bake will be held to. An ")
			TEXT("INVALID traversal is ignored and its leg is solved plainly (traversals[].code / reason).");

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

		/** Doc 94 S4: printed only for a take with an "Arrive with" (a take without one gets the pre-S4 result, field for field). */
		const TCHAR* GSyncNote =
			TEXT("Arrive with: a synced mark's legs were re-timed IN MEMORY (nothing written) so it is reached when the leader reaches the leader's ")
			TEXT("mark + the offset. The leader's number is its PLAYING, up-to-date recording (marks[].sync.basis \"recorded\") or else its own ")
			TEXT("prediction (\"plan\"). Only legs with no authored travel time flex, within their gaits (never off-band, never past a natural sprint, ")
			TEXT("never below a natural walk); an early mark first waits in an elastic idle on the leg's anchor. What cannot be met is amber with the ")
			TEXT("shortfall (marks[].sync.status late / early). The legs and times below are the RE-TIMED take; legs[].travel_source \"sync\" marks a flexed leg.");

		// (Doc 94 S6: FollowerFromRoute moved to TheatreRouteSyncPlanner, shared with the Route bake.)

		// ---- Doc 95 (directed contact): the paired beat's preview -------------------------------------------------------------

		/** What theatre_py resolved about a paired beat's PARTNER (payload marks[].beats[].pair; _route_solve_preview._payload_pair). */
		struct FPreviewPairPayload
		{
			FString Role;
			FString PartnerTakePath;
			FString PartnerMark;
			FString PartnerBeat;
			FString PartnerCharacter;
			/** Attacker: the victim's planned clip start (shot seconds) and the attacker pose the victim's planned pose derives. */
			TOptional<double> LeaderClipStartSeconds;
			TOptional<TheatreFight::FContactPose> LeaderDerivedAttacker;
			/** Attacker: why the victim's numbers are missing (a plain sentence), empty otherwise. */
			FString LeaderUnavailable;
			/** Attacker (doc 95 "As built (walking victim settles; recorded re-place)"): what LeaderClipStartSeconds / LeaderDerivedAttacker
			 *  were built from - "recorded" | "plan" (ApplyVictimRecordingToAttackers) - and the source ("kept" / "record" / "sync_basis" /
			 *  "plan"). Empty when not decided (no numbers). */
			FString LeaderDerivedBasis;
			FString LeaderDerivedFrom;
		};

		/** marks[i].beats[j].pair -> (i, j) -> payload. Beats with no pair object are absent. */
		TMap<FIntPoint, FPreviewPairPayload> ParsePreviewPairs(const TArray<TSharedPtr<FJsonValue>>& Marks)
		{
			TMap<FIntPoint, FPreviewPairPayload> Out;
			for (int32 I = 0; I < Marks.Num(); ++I)
			{
				const TSharedPtr<FJsonObject> M = Marks[I].IsValid() ? Marks[I]->AsObject() : nullptr;
				const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
				if (!M.IsValid() || !M->TryGetArrayField(TEXT("beats"), Beats) || !Beats)
				{
					continue;
				}
				for (int32 J = 0; J < Beats->Num(); ++J)
				{
					const TSharedPtr<FJsonObject> B = (*Beats)[J].IsValid() ? (*Beats)[J]->AsObject() : nullptr;
					const TSharedPtr<FJsonValue> PV = B.IsValid() ? B->TryGetField(TEXT("pair")) : nullptr;
					if (!PV.IsValid() || PV->Type != EJson::Object)
					{
						continue;
					}
					const TSharedPtr<FJsonObject> P = PV->AsObject();
					FPreviewPairPayload Row;
					Row.Role = ReadString(P, TEXT("role"));
					Row.PartnerTakePath = ReadString(P, TEXT("partner_take_path"));
					Row.PartnerMark = ReadString(P, TEXT("partner_mark"));
					Row.PartnerBeat = ReadString(P, TEXT("partner_beat"));
					Row.PartnerCharacter = ReadString(P, TEXT("partner_character"));
					Row.LeaderUnavailable = ReadString(P, TEXT("leader_unavailable"));
					Row.LeaderDerivedBasis = ReadString(P, TEXT("leader_derived_basis"));
					Row.LeaderDerivedFrom = ReadString(P, TEXT("leader_derived_from"));
					double Start = 0.0;
					if (ReadNumber(P, TEXT("leader_clip_start_seconds"), Start))
					{
						Row.LeaderClipStartSeconds = Start;
					}
					const TSharedPtr<FJsonValue> DV = P->TryGetField(TEXT("leader_derived_attacker"));
					const TSharedPtr<FJsonObject> D = DV.IsValid() && DV->Type == EJson::Object ? DV->AsObject() : nullptr;
					const TArray<TSharedPtr<FJsonValue>>* Loc = nullptr;
					double Yaw = 0.0;
					if (D.IsValid() && D->TryGetArrayField(TEXT("location"), Loc) && Loc && Loc->Num() == 3 && ReadNumber(D, TEXT("yaw_deg"), Yaw))
					{
						TheatreFight::FContactPose Pose;
						Pose.FeetCm = FVector((*Loc)[0]->AsNumber(), (*Loc)[1]->AsNumber(), (*Loc)[2]->AsNumber());
						Pose.YawDeg = Yaw;
						Row.LeaderDerivedAttacker = Pose;
					}
					Out.Add(FIntPoint(I, J), MoveTemp(Row));
				}
			}
			return Out;
		}

		/** Sets leader_derived_attacker {location[3], yaw_deg} on a payload pair object. */
		void SetDerivedAttackerField(const TSharedPtr<FJsonObject>& P, const TheatreFight::FContactPose& Pose)
		{
			const TSharedRef<FJsonObject> Derived = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> Xyz;
			Xyz.Add(MakeShared<FJsonValueNumber>(Pose.FeetCm.X));
			Xyz.Add(MakeShared<FJsonValueNumber>(Pose.FeetCm.Y));
			Xyz.Add(MakeShared<FJsonValueNumber>(Pose.FeetCm.Z));
			Derived->SetArrayField(TEXT("location"), Xyz);
			Derived->SetNumberField(TEXT("yaw_deg"), Pose.YawDeg);
			P->SetObjectField(TEXT("leader_derived_attacker"), Derived);
		}

		/**
		 * Doc 95 "As built (walking victim settles; recorded re-place)": every ATTACKER pair object in the payload gets its victim numbers
		 * from the victim's RECORDED (or kept) clip start when the bake would aim there - TheatreFightPairs::ChooseDerivedBasis over the
		 * kept Play simulation (UTheatreGenAnimBaker::GetKeptPairClipStart) and theatre_py's leader_recorded_* (get_route_take's
		 * pair.leader.recorded_*) - so leader_clip_start_seconds and leader_derived_attacker are the very numbers AimAttackerFromRecording
		 * derives (same catalogue entry, same AttackerPoseFromVictim). Done BEFORE the timing parse, as the bake writes
		 * leader_derived_attacker before its own: the turn yaw, the approach point and the approach plan all follow. Otherwise the plan
		 * numbers theatre_py sent stay. Writes leader_derived_basis ("recorded" | "plan") + leader_derived_from on every attacker pair.
		 * Victim pairs and takes without a paired beat are untouched (nothing is read, nothing is written).
		 */
		void ApplyVictimRecordingToAttackers(const TArray<TSharedPtr<FJsonValue>>& Marks, TArray<FString>& OutLog)
		{
			const UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
			for (const TSharedPtr<FJsonValue>& MV : Marks)
			{
				const TSharedPtr<FJsonObject> M = MV.IsValid() && MV->Type == EJson::Object ? MV->AsObject() : nullptr;
				const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
				if (!M.IsValid() || !M->TryGetArrayField(TEXT("beats"), Beats) || !Beats)
				{
					continue;
				}
				for (const TSharedPtr<FJsonValue>& BV : *Beats)
				{
					const TSharedPtr<FJsonObject> B = BV.IsValid() && BV->Type == EJson::Object ? BV->AsObject() : nullptr;
					const TSharedPtr<FJsonValue> PV = B.IsValid() ? B->TryGetField(TEXT("pair")) : nullptr;
					const TSharedPtr<FJsonObject> P = PV.IsValid() && PV->Type == EJson::Object ? PV->AsObject() : nullptr;
					if (!P.IsValid() || ReadString(P, TEXT("role")) != TEXT("attacker"))
					{
						continue;
					}
					const FString Where = ReadString(M, TEXT("name")) + TEXT("/") + ReadString(B, TEXT("name"));
					const FString VictimTake = ReadString(P, TEXT("partner_take_path"));
					const FString VictimMark = ReadString(P, TEXT("partner_mark"));
					const FString VictimBeat = ReadString(P, TEXT("partner_beat"));

					// A proposal's victim (theatre_py leader_proposed): its PROPOSED marks are the truth - no recording / kept simulation of the
					// file describes them, so the plan, always.
					bool bProposedVictim = false;
					P->TryGetBoolField(TEXT("leader_proposed"), bProposedVictim);
					if (bProposedVictim)
					{
						OutLog.Add(FString::Printf(TEXT("pair: %s derived from the victim's PLAN (the victim is a take of the open proposal)"), *Where));
						P->SetStringField(TEXT("leader_derived_basis"), TEXT("plan"));
						P->SetStringField(TEXT("leader_derived_from"), TEXT("plan"));
						continue;
					}
					TheatreFightPairs::FVictimClipStart Kept;
					if (Baker && !VictimTake.IsEmpty() && !VictimMark.IsEmpty() && !VictimBeat.IsEmpty())
					{
						Kept.bSet = Baker->GetKeptPairClipStart(VictimTake, VictimMark, VictimBeat, Kept.ClipStartSeconds, Kept.Pose.FeetCm, Kept.Pose.YawDeg);
					}
					TheatreFightPairs::FVictimClipStart Recorded;
					{
						double Start = 0.0;
						const TArray<TSharedPtr<FJsonValue>>* Pose = nullptr;
						if (ReadNumber(P, TEXT("leader_recorded_clip_start_seconds"), Start) && P->TryGetArrayField(TEXT("leader_recorded_clip_start_pose"), Pose)
							&& Pose && Pose->Num() == 4)
						{
							Recorded.bSet = true;
							Recorded.ClipStartSeconds = Start;
							Recorded.Pose.FeetCm = FVector((*Pose)[0]->AsNumber(), (*Pose)[1]->AsNumber(), (*Pose)[2]->AsNumber());
							Recorded.Pose.YawDeg = (*Pose)[3]->AsNumber();
						}
					}
					TheatreFightPairs::FDerivedBasis Basis = TheatreFightPairs::ChooseDerivedBasis(Kept, Recorded,
						ReadString(P, TEXT("leader_recorded_from")), ReadString(P, TEXT("leader_recorded_state")));
					if (Basis.bRecorded)
					{
						// The attacker plays its victim's catalogue entry (the intent theatre_py copied onto this pair object): the bake's resolve.
						TheatreRouteTiming::FBeatInput Intent;
						Intent.Name = ReadString(B, TEXT("name"));
						Intent.Kind = TEXT("paired");
						Intent.PairRole = TEXT("attacker");
						Intent.PairKind = ReadString(P, TEXT("kind"));
						Intent.PairDirection = ReadString(P, TEXT("direction"));
						Intent.PairEntry = ReadString(P, TEXT("entry"));
						Intent.PairVariant = ReadString(P, TEXT("variant"));
						TheatreFightPairs::FPairFacts Facts;
						FString Why;
						if (TheatreFightPairs::ResolvePairForBeat(Intent, Facts, Why))
						{
							const TheatreFight::FContactPose Target = TheatreFight::AttackerPoseFromVictim(Basis.Clip.Pose, Facts.Offset);
							SetDerivedAttackerField(P, Target);
							P->SetNumberField(TEXT("leader_clip_start_seconds"), Basis.Clip.ClipStartSeconds);
							P->SetField(TEXT("leader_unavailable"), MakeShared<FJsonValueNull>()); // the recording is everything the bake needs
							OutLog.Add(FString::Printf(TEXT("pair: %s derived from the victim's RECORDED takedown (%s): clip start %.6f s, pose (%.3f, %.3f, %.3f) yaw %.3f -> attacker spot (%.3f, %.3f, %.3f) yaw %.3f - the attacker's bake aims at the same numbers"),
								*Where, *Basis.From, Basis.Clip.ClipStartSeconds, Basis.Clip.Pose.FeetCm.X, Basis.Clip.Pose.FeetCm.Y, Basis.Clip.Pose.FeetCm.Z, Basis.Clip.Pose.YawDeg,
								Target.FeetCm.X, Target.FeetCm.Y, Target.FeetCm.Z, Target.YawDeg));
						}
						else
						{
							Basis.bRecorded = false;
							Basis.From = TEXT("plan");
							Basis.WhyPlan = FString::Printf(TEXT("the takedown cannot be read for the recording (%s)"), *Why);
						}
					}
					if (!Basis.bRecorded)
					{
						OutLog.Add(FString::Printf(TEXT("pair: %s derived from the victim's PLAN%s"), *Where,
							Basis.WhyPlan.IsEmpty() ? TEXT(" (no recording of it is playing)") : *FString::Printf(TEXT(" (%s)"), *Basis.WhyPlan)));
					}
					P->SetStringField(TEXT("leader_derived_basis"), TheatreFightPairs::DerivedBasisName(Basis));
					P->SetStringField(TEXT("leader_derived_from"), Basis.From);
				}
			}
		}

		/** The attacker's approach (doc 95 "As built (no wait at contact)") against one solve: the leg into mark I, its paired beat B. THE
		 *  rule is TheatreFight::PlanApproach fed by TheatreFightPairs::MakeApproachInput / DepartureMarksFromPlan - the bake's very calls. */
		TheatreFight::FApproachPlan PreviewPairApproach(const TheatreRouteTraversal::FRouteSolveResult& Route, const TheatreRouteTraversal::FRouteSolveRequest& Request,
			const TArray<int32>& SyncedMarks, int32 I, const TheatreRouteTiming::FBeatPlan& B, double LeaderClipStartSec, const FString& NoReplanReason)
		{
			const TArray<TheatreFight::FDepartureMarkInfo> Infos = TheatreFightPairs::DepartureMarksFromPlan(Route.TwoPass.Plan, Request.TimingMarks, SyncedMarks);
			const TheatreFight::FDepartureStop Departure = TheatreFight::FindDepartureStop(Infos, I, Request.Leg1StartSpeedCmS > 0.0);
			TheatreFight::FApproachInput In = TheatreFightPairs::MakeApproachInput(Route.Solve.Solved, Route.Solve.Params.Gaits, Request.SolverMarks, I, B,
				LeaderClipStartSec, Departure);
			In.NoReplanReason = NoReplanReason;
			return TheatreFight::PlanApproach(In);
		}

		TSharedRef<FJsonValue> PreviewPairPoseJson(const TOptional<TheatreFight::FContactPose>& Pose)
		{
			if (!Pose.IsSet())
			{
				return MakeShared<FJsonValueNull>();
			}
			const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetField(TEXT("location"), JVec(Pose->FeetCm));
			O->SetNumberField(TEXT("yaw_deg"), Pose->YawDeg);
			return JObj(O);
		}

		TSharedRef<FJsonValue> PreviewPairStr(const FString& S)
		{
			return S.IsEmpty() ? TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : JStr(S);
		}

		FString PreviewPairSide(const FString& Direction)
		{
			if (Direction == TEXT("front")) return TEXT("the front");
			if (Direction == TEXT("back"))  return TEXT("behind");
			if (Direction == TEXT("left"))  return TEXT("the left");
			if (Direction == TEXT("right")) return TEXT("the right");
			return Direction;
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

		// A one-mark STANDING take (TheatreRouteTiming::IsStandingTakeJson, the bake's rule: no beats, only in-place beats, or the doc 95
		// standing victim) is previewed without a solve; any other one-mark take keeps the refusal, so its result is exactly what it was.
		const bool bStandingTake = TheatreRouteTiming::IsStandingTakeJson(*MarkValues);
		if (MarkValues->Num() < 2 && !bStandingTake)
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
		// Doc 84: the ONE clip resolver, shared with the bake (TheatreBeatClips; the list is Content/Direction/beat_clips.json, a beat's
		// variant overrides it), so a look-around is timed from the very clip the bake will play.
		TimingOptions.ResolveAnimClip = &TheatreBeatClips::ResolveBeatClip;
		// Doc 95: the ONE pair resolver, shared with the bake (TheatreFightPairs: the beat_clips.json "pairs" catalogue + the PSIA).
		TimingOptions.ResolvePairClip = &TheatreFightPairs::ResolvePairBeatClip;
		// Doc 95 "As built (walking victim settles; recorded re-place)": an attacker's victim numbers from the victim's RECORDED / kept clip
		// start when there is one the bake would aim at - before the timing parse reads leader_derived_attacker (the turn yaw).
		{
			TArray<FString> BasisLog;
			ApplyVictimRecordingToAttackers(*MarkValues, BasisLog);
			for (const FString& Line : BasisLog)
			{
				UE_LOG(LogTheatreRoutePreview, Log, TEXT("%s"), *Line);
			}
		}
		// ---- sitOn S1-S3 (2026-11-11): THE sit resolver the bake runs (TheatreRouteSit::ResolveSitTake) - the seat probed, the bench clip
		// chosen by approach side, the GOAL's location (null for a place-ref mark) set to the approach point the clip starts from. Only a take
		// whose GOAL ends in a sitOn enters; every other take's payload and result are exactly what they were.
		TheatreRouteSit::FSitPlan SitPlan;
		if (TheatreRouteSit::IsSitAtGoalEnd(*MarkValues))
		{
			const AUsdStageActor* SitStage = nullptr;
			if (UWorld* SitWorld = GEditor->GetEditorWorldContext().World())
			{
				for (TActorIterator<AUsdStageActor> It(SitWorld); It && !SitStage; ++It)
				{
					const UE::FUsdStage& Stage = static_cast<const AUsdStageActor*>(*It)->GetUsdStage();
					if (StagePath.IsEmpty() || (Stage && FPaths::IsSamePath(NormalizePath(Stage.GetRootLayer().GetRealPath()), NormalizePath(StagePath))))
					{
						SitStage = *It;
					}
				}
			}
			const USkeletalMeshComponent* CdoMesh = Cdo ? Cdo->GetSimMesh() : nullptr;
			if (!CdoMesh)
			{
				return Emit(MakeFailure(TEXT("sit"), FString::Printf(TEXT("cannot read the proxy CDO's sim mesh (%s), so the bench clip cannot be placed."), *ProxyClass->GetName())));
			}
			FString SitRefusal;
			if (!TheatreRouteSit::ResolveSitTake(SitStage, *MarkValues, CdoMesh->GetRelativeRotation().Yaw, SitPlan, SitRefusal))
			{
				return Emit(MakeFailure(TEXT("sit"), SitRefusal));
			}
			for (const FString& Line : SitPlan.Log)
			{
				UE_LOG(LogTheatreRoutePreview, Log, TEXT("%s"), *Line);
			}
		}
		TArray<TheatreRouteTiming::FMarkInput> TimingMarks;
		FString TimingError;
		if (!TheatreRouteTiming::ParseMarksJson(*MarkValues, TimingMarks, TimingError))
		{
			return Emit(MakeFailure(TEXT("input"), TimingError));
		}
		TheatreRouteSit::ApplyToTimingMarks(SitPlan, TimingMarks); // nothing on a take without a sit
		// Doc 129 ("Loosen a group"): THE Loose parse the bake runs too (TheatreRouteTiming::ParseLooseJson) - each START / STOP departure
		// delay stood after its beats (DepartureHoldSeconds), the pace on the request's gait table. An INVALID value is shown and applied
		// nowhere (the bake refuses the take); a take with no Loose value finds nothing and plans exactly as before.
		TheatreRouteTiming::FLooseValues Loose;
		TheatreRouteTiming::ParseLooseJson(Root, *MarkValues, Loose);
		TheatreRouteTiming::ApplyLooseDelays(Loose, TimingMarks);
		// Doc 95: theatre_py sends the character's placed yaw ("start_yaw_deg", the slot's rig-convention facing - the bake measures its own)
		// ONLY for a take with a paired beat, so the victim's pose at a START takedown is known. Every other take: START's facing stays
		// unknown here, exactly as before.
		const TMap<FIntPoint, FPreviewPairPayload> PairPayloads = ParsePreviewPairs(*MarkValues);
		const FString PairCharacter = ReadString(Root, TEXT("character"));
		{
			double StartYaw = 0.0;
			if (PairPayloads.Num() > 0 && ReadNumber(Root, TEXT("start_yaw_deg"), StartYaw) && TimingMarks.Num() > 0)
			{
				TimingMarks[0].ArrivalYawDeg = StartYaw;
			}
		}
		// Pass-1 plan: names and Route kinds for the mapping below (the arrival headings the second pass adds change neither). The plan
		// the result reports is PlanAndSolve's final one.
		const TheatreRouteTiming::FTakePlan FirstPlan = TheatreRouteTiming::PlanTake(TimingMarks, TimingOptions);
		// Doc 94 S4: "Arrive with" per mark, the leader's number already resolved by theatre_py (empty for every unsynced take).
		TArray<TheatreRouteSyncPreview::FMarkSync> MarkSyncs;
		FString SyncError;
		if (!TheatreRouteSyncPreview::ParseMarkSyncs(*MarkValues, MarkSyncs, SyncError))
		{
			return Emit(MakeFailure(TEXT("input"), SyncError));
		}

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
				// Doc 89a X4: traversals are PLANNED now (TheatreRouteTraversal); an INVALID one is reported after the solve.
				Map.NumEvents = Events->Num();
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
		// The stage actor whose prims a traversal's obstacle is read from (doc 89a X4): the one showing StagePath, else the first.
		const AUsdStageActor* StageActor = nullptr;
		if (!StagePath.IsEmpty())
		{
			bool bFound = false;
			for (TActorIterator<AUsdStageActor> It(World); It && !bFound; ++It)
			{
				const UE::FUsdStage& Stage = static_cast<const AUsdStageActor*>(*It)->GetUsdStage();
				if (Stage && FPaths::IsSamePath(NormalizePath(Stage.GetRootLayer().GetRealPath()), NormalizePath(StagePath)))
				{
					bFound = true;
					StageActor = *It;
				}
			}
			if (!bFound)
			{
				return Emit(MakeFailure(TEXT("stage"), FString::Printf(TEXT("no AUsdStageActor in the editor world shows %s - the navmesh would be baked from the wrong geometry."), *StagePath)));
			}
		}
		else
		{
			TActorIterator<AUsdStageActor> It(World);
			StageActor = It ? *It : nullptr;
		}
		TArray<TheatreRouteTraversal::FTraversalRequest> EventSpecs;
		FString EventError;
		if (!TheatreRouteTraversal::ParseEvents(*MarkValues, EventSpecs, EventError))
		{
			return Emit(MakeFailure(TEXT("input"), EventError));
		}

		// ---- THE SOLVE, in two passes (doc 82 section 4): solve -> each mark's arrival heading from the solved driven polyline ->
		// re-plan (faceDirection turns get an angle and a duration) -> re-solve only if that changed a solver input. A relative-turn-only
		// take is solved ONCE (its numbers cannot move). StartYawDeg 0: it is output-only in the solver (80a section 3); START's own
		// arrival facing stays unknown here (the placed yaw is the bake's), so a START faceDirection turn stays "unknown until baked".
		// ONE navmesh for both passes, over the same box the Route bake builds (the marks' box grown by the longest run-up, doc 85), so
		// the preview's mark times and the bake's come from the same mesh. The passes change holds / turns only, never a location.
		// Doc 89a X4: TheatreRouteTraversal::SolveRouteTake is that build + the two passes, shared with the bake; a take without a
		// traversal makes exactly the calls this function made before X4 (one two-anchor build, the plain stitch, a piece-free solve).
		const double RunUpGrowthCm = TheatreGenAnimSolveWorld::ComputeRunUpAreaGrowthCm();
		TheatreRouteTraversal::FRouteSolveRequest Request;
		Request.World = World;
		Request.StageActor = StageActor;
		Request.SolverMarks = SolverMarks;
		for (const TheatreRouteTiming::FMarkInput& TM : TimingMarks)
		{
			Request.NumBeats.Add(TM.Beats.Num());
		}
		Request.Events = EventSpecs;
		Request.TimingMarks = TimingMarks;
		Request.TimingOptions = TimingOptions;
		Request.StartYawDeg = 0.0;
		Request.TurnRateDegS = TurnRateDegS;
		Request.Leg1StartSpeedCmS = 0.0;
		Request.SearchBox = TheatreGenAnimSolveWorld::ComputeSearchBox(SolverMarks, RunUpGrowthCm);
		Request.PacePercent = Loose.PacePercent; // doc 129: unset on every take without a pace (the measured table, untouched)
		// Review fix 9: a jump's flight is a whole number of the BAKE's steps, 1 / (fps x GSubsteps) - the shot's own rate, not an assumed
		// 24: the payload's "fps" when the caller sends it, else the timeline's frame rate (the shot the editor plays); 0 = the 24 fps default.
		double Fps = 0.0;
		{
			if (!Root->TryGetNumberField(TEXT("fps"), Fps) || !(Fps > 0.0))
			{
				const UTheatreTimeline* FpsTimeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
				Fps = FpsTimeline ? static_cast<double>(FpsTimeline->GetTargetFrameRate()) : 0.0;
			}
			Request.StepSeconds = Fps > 0.0 ? 1.0 / (Fps * TheatreShotSim::GSubsteps) : 0.0;
		}
		// Doc 103 (PRE-SHOT START): START's start_seconds, snapped to the bake's step (24 fps when the rate is unknown, as the jump rule);
		// absent on every other take, which then solves exactly as before. The combinations the bake refuses are refused here too.
		double PreShotStartSec = 0.0;
		{
			const TSharedPtr<FJsonObject> StartMark = (*MarkValues)[0].IsValid() ? (*MarkValues)[0]->AsObject() : nullptr;
			double Authored = 0.0;
			if (StartMark.IsValid() && ReadNumber(StartMark, TEXT("start_seconds"), Authored) && Authored < 0.0)
			{
				const double Step = Request.StepSeconds > 0.0 ? Request.StepSeconds : 1.0 / (24.0 * TheatreShotSim::GSubsteps);
				PreShotStartSec = TheatreRouteInStride::SnapStartSeconds(Authored, Step);
				const bool bPaired = PairPayloads.Num() > 0 || TimingMarks.ContainsByPredicate([](const TheatreRouteTiming::FMarkInput& M)
				{
					return M.Beats.ContainsByPredicate([](const TheatreRouteTiming::FBeatInput& B) { return B.Kind == TEXT("paired"); });
				});
				const TCHAR* Code = TimingMarks[0].Beats.Num() > 0 ? TheatreRouteInStride::GCodeStartBeats
					: MarkSyncs.Num() > 0 ? TheatreRouteInStride::GCodeWithSync : bPaired ? TheatreRouteInStride::GCodeWithPair : nullptr;
				if (Code)
				{
					return Emit(MakeFailure(TEXT("preshot"), FString::Printf(TEXT("%s: START leaves %.2f s before the shot, which this take cannot do yet (%s) - clear the pre-shot start or that."),
						Code, -PreShotStartSec, Code == TheatreRouteInStride::GCodeStartBeats ? TEXT("START has beats")
						: Code == TheatreRouteInStride::GCodeWithSync ? TEXT("it has an \"Arrive with\" mark") : TEXT("it has a takedown"))));
				}
				Request.StartTimeSec = PreShotStartSec;
			}
		}
		// Doc 95 "As built (arrive facing + proposal victim)" (lead 2026-10-25 on the attacker turning in place before its punch: "we should
		// theoretically be able to blend to the correct pose faster than stand about a bit and then punch"): a takedown attacker walks into
		// its contact mark through an implicit approach point behind it on the derived facing, so it arrives facing the victim and the
		// standing turn is ~0. The bake's rule (TheatreFightPairs::MakeContactApproach); every take without an attacker beat adds nothing.
		TheatreGenAnimSolveWorld::FLegApproach ContactApproach;
		FString ContactApproachWhyNot;
		const bool bContactApproach = !bStandingTake && TheatreFightPairs::MakeContactApproach(TimingMarks, SolverMarks, ContactApproach, ContactApproachWhyNot);
		if (bContactApproach)
		{
			Request.Approaches.Add(ContactApproach);
		}
		TheatreRouteTraversal::FRouteSolveResult Route;
		if (bStandingTake)
		{
			// A standing take (one mark: the doc 95 victim, or START's in-place beats only). Nothing moves, so there is no navmesh and no solve: the
			// plan alone, START arriving at 0 and leaving after its beats. Filled into the solve's shape so every field below reads as usual.
			Route.bOk = true;
			Route.Solve.bOk = true;
			Route.TwoPass.Plan = TheatreRouteTiming::PlanTake(TimingMarks, TimingOptions);
			Route.TwoPass.ArrivalYawDeg = { TimingMarks[0].ArrivalYawDeg };
			Route.TwoPass.NumSolves = 0;
			TheatreGenAnimSolver::FSolveResult& Standing = Route.Solve.Solved;
			Standing.bOk = true;
			TheatreGenAnimSolver::FMarkResult Start;
			Start.Kind = TheatreGenAnimSolver::EMarkKind::Start;
			Start.LocationUE = SolverMarks[0].LocationUE;
			Start.HoldSeconds = Route.TwoPass.Plan.Marks[0].SolverHoldSeconds;
			Start.TurnDeltaDeg = Route.TwoPass.Plan.Marks[0].NetTurnDeg;
			Start.TurnDurationSec = TurnRateDegS > 0.0 ? FMath::Abs(Start.TurnDeltaDeg) / TurnRateDegS : 0.0;
			Start.ArrivalTimeSec = 0.0;
			Start.DepartureTimeSec = Start.HoldSeconds;
			Standing.Marks.Add(Start);
			Standing.Legs.SetNum(1); // index 0 is the placeholder (Legs[i] is the leg INTO mark i)
			Standing.DrivenPoints.Add(Start.LocationUE);
		}
		else
		{
			TheatreRouteTraversal::SolveRouteTake(Request, Route);
		}

		// ---- Doc 94 S4: "Arrive with". The plain solve above is the follower's own pace; TheatreRouteSyncPreview re-times the synced
		// marks on it (pure), verifies ONCE on the planner with the in-memory travel / gait / elastic slack, corrects ONCE if a clip
		// switched, and says which result to report. An unsynced take never enters this block (byte for byte the pre-S4 preview).
		TheatreRouteSyncPreview::FResult SyncResult;
		TheatreRouteSyncPreview::FLeaderStats SyncLeaders;
		double SyncMs = 0.0;
		const bool bSynced = Route.bOk && MarkSyncs.Num() > 0;
		if (bSynced)
		{
			TheatreRouteSyncPreview::ParseLeaderStats(Root, SyncLeaders);
			TheatreRouteSync::FSyncOptions SyncOptions;
			SyncOptions.Fps = Fps > 0.0 ? Fps : TheatreRouteSync::GDefaultFps;
			// Doc 94 S6: the ONE re-time on the planner, shared with the Route bake (TheatreRouteSyncPlanner::Retime). On return Route is the
			// reported (re-timed) solve - its legs, times, path and traversals are what the preview shows.
			TheatreRouteSyncPlanner::FRetimed Retimed;
			TheatreRouteSyncPlanner::Retime(Request, Route, MarkSyncs, SyncOptions, Retimed);
			SyncResult = MoveTemp(Retimed.Sync);
			SyncMs = Retimed.RetimeMs;
			UE_LOG(LogTheatreRoutePreview, Log, TEXT("%s"), *TheatreRouteSyncPreview::DescribeCost(SyncResult, SyncLeaders, SyncMs));
		}
		// ---- Doc 95 "As built (no wait at contact)" (lead 2026-10-25 on the sh003 takedown: standing about before the punch is "definitely
		// not acceptable"): an EARLY attacker never stands at its contact mark. Its last leg is slowed first (never below a walk, lead Q2), the
		// rest is stood BEFORE it leaves its previous stop (that stop's elastic idle first, doc 94's order) - ONE more solve in memory (nothing
		// written), the arrive-with re-time's pattern - and the bake's arrival control walks off the small early margin the plan keeps. A take
		// also re-timed by an "Arrive with" gets neither (the re-time owns its legs): its slack goes to the trim, then a wait at contact
		// (amber). The card reports the plan made on the solve BEFORE the re-plan (PairApproaches). A take with no attacker paired beat never
		// enters this block.
		int32 PairSlowedMark = INDEX_NONE;
		FString PairSlowNote;
		TMap<FIntPoint, TheatreFight::FApproachPlan> PairApproaches;
		if (Route.bOk && !bStandingTake)
		{
			TArray<int32> SyncedMarks;
			for (const TheatreRouteSyncPreview::FMarkSync& S : MarkSyncs)
			{
				SyncedMarks.Add(S.MarkIndex);
			}
			const FString NoReplan = bSynced ? FString(TEXT("the attacker's take is also re-timed by an \"Arrive with\", which owns its legs")) : FString();
			for (const TPair<FIntPoint, FPreviewPairPayload>& P : PairPayloads)
			{
				const int32 I = P.Key.X;
				const TheatreRouteTiming::FTakePlan& Plan = Route.TwoPass.Plan;
				if (P.Value.Role != TEXT("attacker") || !P.Value.LeaderClipStartSeconds.IsSet() || !Plan.Marks.IsValidIndex(I) || !Plan.Marks[I].Beats.IsValidIndex(P.Key.Y))
				{
					continue;
				}
				const TheatreRouteTiming::FBeatPlan B = Plan.Marks[I].Beats[P.Key.Y]; // a copy: Route is replaced below
				if (B.Timing != TheatreRouteTiming::EBeatTiming::Timed || !B.OffsetSeconds.IsSet())
				{
					continue;
				}
				const FString MarkName = Plan.Marks[I].Name;
				const double SlackBefore = *P.Value.LeaderClipStartSeconds
					- ((Route.Solve.Solved.Marks.IsValidIndex(I) ? Route.Solve.Solved.Marks[I].ArrivalTimeSec : 0.0) + B.OffsetSeconds.Get(0.0) + B.PairTurnSeconds);
				TheatreFight::FApproachPlan Approach = PreviewPairApproach(Route, Request, SyncedMarks, I, B, *P.Value.LeaderClipStartSeconds, NoReplan);
				if (!Approach.bLate && (Approach.bSlowed || Approach.DepartureDelaySec > 0.0))
				{
					TheatreRouteTraversal::FRouteSolveRequest Replanned = Request;
					if (Approach.bSlowed)
					{
						Replanned.SolverMarks[I].TravelSeconds = Approach.TravelSec;
					}
					TheatreFightPairs::ApplyDepartureDelay(Approach, Replanned.TimingMarks);
					TheatreRouteTraversal::FRouteSolveResult ReplannedRoute;
					TheatreRouteTraversal::SolveRouteTake(Replanned, ReplannedRoute);
					if (ReplannedRoute.bOk)
					{
						Route = MoveTemp(ReplannedRoute);
						Request = MoveTemp(Replanned);
						PairSlowedMark = Approach.bSlowed ? I : INDEX_NONE;
					}
					else
					{
						// Shown at its own pace: the same rule with the re-plan refused, so the slack is the trim's, then a wait at contact.
						const FString Why = FString::Printf(TEXT("the slower / later plan could not be solved (%s: %s)"), *ReplannedRoute.FailedStage, *ReplannedRoute.Message);
						PairSlowNote = FString::Printf(TEXT("the takedown's approach is shown at its own pace: %s"), *Why);
						Approach = PreviewPairApproach(Route, Request, SyncedMarks, I, B, *P.Value.LeaderClipStartSeconds, Why);
					}
				}
				UE_LOG(LogTheatreRoutePreview, Log, TEXT("pair: %s/%s approach: slack %.3f s | %s | %s | trim %.3f s of %.3f s | wait at contact %.3f s%s"),
					*MarkName, *B.Name, SlackBefore,
					Approach.bSlowed ? *FString::Printf(TEXT("last leg %.3f s"), Approach.TravelSec) : (Approach.NoSlowReason.IsEmpty() ? TEXT("own pace") : *Approach.NoSlowReason),
					Approach.DepartureDelaySec > 0.0 ? *TheatreFightPairs::DescribeDeparture(Approach) : (Approach.NoDepartureReason.IsEmpty() ? TEXT("no departure delay") : *Approach.NoDepartureReason),
					Approach.TrimSec, Approach.TrimCapacitySec, Approach.WaitSec, Approach.bContactWait ? TEXT(" - AMBER") : TEXT(""));
				PairApproaches.Add(P.Key, Approach);
				break; // v1: one attacker beat per take (PAIR_NOT_LAST)
			}
			if (!PairSlowNote.IsEmpty())
			{
				UE_LOG(LogTheatreRoutePreview, Log, TEXT("pair: %s"), *PairSlowNote);
			}
		}
		if (bContactApproach && Route.bOk && TimingMarks.IsValidIndex(ContactApproach.ToMarkIndex))
		{
			UE_LOG(LogTheatreRoutePreview, Log, TEXT("pair: %s approach point: %s"), *TimingMarks[ContactApproach.ToMarkIndex].Name,
				*TheatreFightPairs::DescribeContactApproach(ContactApproach, Route.Solve.Approaches, SolverMarks[ContactApproach.ToMarkIndex].LocationUE));
		}
		else if (!ContactApproachWhyNot.IsEmpty())
		{
			UE_LOG(LogTheatreRoutePreview, Log, TEXT("pair: no approach point: %s"), *ContactApproachWhyNot);
		}

		// A traversal = a stored event (override) or an automatic climb / mantle (TheatreRouteDetect, nothing stored).
		const bool bTraversals = Route.Traversals.Items.Num() > 0;
		auto TraversalsJson = [&Route](const TheatreGenAnimSolveWorld::FWorldSolveOutput* SolveOut)
		{
			TArray<TSharedPtr<FJsonValue>> Items;
			for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
			{
				Items.Add(JObj(TheatreRouteTraversal::ItemToJson(Item, SolveOut)));
			}
			return MakeShared<FJsonValueArray>(Items);
		};
		if (!Route.bOk)
		{
			const TSharedRef<FJsonObject> Failure = MakeFailure(Route.FailedStage, Route.Message, &Route.Solve.Solved.Warnings);
			if (bTraversals)
			{
				// What each traversal was when the solve failed (an INVALID one was already being solved without).
				Failure->SetField(TEXT("traversals"), TraversalsJson(nullptr));
				Failure->SetField(TEXT("traversal_notes"), JStrArray(Route.Notes));
			}
			// Doc 89 "CLIMB IS AUTOMATIC": what the detector decided per mark, even when the solve then failed.
			TArray<TSharedPtr<FJsonValue>> PerMark;
			for (int32 I = 0; I < Route.ClimbPerMark.Num(); ++I)
			{
				PerMark.Add(JObj(TheatreRouteTraversal::MarkTraversalToJson(Route, I)));
			}
			Failure->SetField(TEXT("mark_traversals"), MakeShared<FJsonValueArray>(PerMark));
			return Emit(Failure);
		}
		const TheatreGenAnimSolveWorld::FWorldSolveOutput& Solve = Route.Solve;
		const TheatreRouteTiming::FTwoPassResult& TwoPass = Route.TwoPass;
		const TheatreRouteTiming::FTakePlan& TimingPlan = TwoPass.Plan;
		const TheatreGenAnimSolver::FSolveResult& Solved = Solve.Solved;
		// Doc 103: what the bake cannot play before the shot's first frame (PRESHOT_PAST_MARK) - refused with the bake's own sentence.
		if (PreShotStartSec < 0.0)
		{
			TArray<FString> Names;
			for (const TheatreRouteTiming::FMarkPlan& P : TimingPlan.Marks)
			{
				Names.Add(P.Name);
			}
			const FString PastMark = TheatreRouteInStride::CheckPreShotSolve(Solved, Names);
			if (!PastMark.IsEmpty())
			{
				return Emit(MakeFailure(TEXT("preshot"), PastMark, &Solved.Warnings));
			}
		}
		// Doc 103 s3: an explicit gait solved far outside its band - refused here, in plain words, instead of a 14x-walk solve that fails
		// in the bake. Additive JSON (refusals[] and legs[].infeasible_reason), only when it happens.
		TArray<FString> InfeasibleRefusals;
		TMap<int32, FString> InfeasibleByLeg;
		for (int32 I = 1; I < Solved.Legs.Num() && I < TimingPlan.Marks.Num(); ++I)
		{
			const TOptional<FString> Why = TheatreRouteInStride::DescribeInfeasibleLeg(I, TimingPlan.Marks[I - 1].Name, TimingPlan.Marks[I].Name, Solved.Legs[I], Solve.Params.Gaits);
			if (Why.IsSet())
			{
				InfeasibleRefusals.Add(*Why);
				InfeasibleByLeg.Add(I, *Why);
			}
		}
		// Doc 89a X4: an INVALID traversal is ignored (its leg solved plainly) and says so; a used one is timed (traversals[] below).
		TSet<int32> MarksWithIgnoredTraversal;
		for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
		{
			if (!Item.bUsed)
			{
				MarksWithIgnoredTraversal.Add(Item.Event.MarkIndex);
				TopLevelIgnored.Add(FString::Printf(TEXT("mark %s: %s traversal '%s' (%s over %s) is IGNORED - %s: %s; the leg is solved without it"),
					TimingPlan.Marks.IsValidIndex(Item.Event.MarkIndex) ? *TimingPlan.Marks[Item.Event.MarkIndex].Name : TEXT("?"),
					TheatreRouteTraversal::LexToString(Item.Event.Source), *Item.Event.Name, *Item.Event.Kind, *Item.Event.ObstaclePath,
					*Item.IgnoredCode, *Item.IgnoredReason));
			}
		}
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
		R->SetNumberField(TEXT("navmesh_run_up_growth_cm"), RunUpGrowthCm); // doc 85: the build area's growth for run-ups (same as the bake's)
		R->SetNumberField(TEXT("predicted_total_seconds"), Solved.Marks.Last().DepartureTimeSec);
		R->SetNumberField(TEXT("solve_passes"), TwoPass.NumSolves); // doc 82: 2 = the arrival headings timed a turn and the take was re-solved
		if (PreShotStartSec < 0.0)
		{
			R->SetNumberField(TEXT("start_seconds"), PreShotStartSec); // doc 103, additive: the snapped pre-shot departure
		}
		if (InfeasibleRefusals.Num() > 0)
		{
			R->SetField(TEXT("refusals"), JStrArray(InfeasibleRefusals)); // doc 103 s3, additive: a set time no gait can honestly walk
		}

		TArray<FString> Warnings, CornerLog;
		for (const FString& W : Solved.Warnings)
		{
			(IsCornerInfoLine(W) ? CornerLog : Warnings).AddUnique(W);
		}
		for (const FString& Note : TwoPass.Notes)
		{
			Warnings.AddUnique(Note);
		}
		if (!PairSlowNote.IsEmpty())
		{
			Warnings.AddUnique(PairSlowNote);
		}
		// Doc 129: a Loose value that is INVALID (the bake refuses it) or ignored (a delay on a PASS / GOAL), with its code.
		for (const FString& W : Loose.Invalid)
		{
			Warnings.AddUnique(FString::Printf(TEXT("INVALID %s"), *W));
		}
		for (const FString& W : Loose.Warnings)
		{
			Warnings.AddUnique(W);
		}
		if (bStandingTake)
		{
			R->SetBoolField(TEXT("standing_take"), true); // additive: a one-mark standing take (doc 95 victim, or in-place beats) - no navmesh, no solve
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
			// Doc 94 S4: a leg the arrive-with re-time flexed was FED an explicit gait + travel; the card still describes what is authored.
			const bool bRetimedLeg = bSynced && SyncResult.Reported.bLegChanged.IsValidIndex(I) && SyncResult.Reported.bLegChanged[I];
			L->SetBoolField(TEXT("gait_auto"), bRetimedLeg ? SolverMarks[I].GaitName.IsEmpty() : Leg.bGaitWasAuto);
			// Route-baker/11 (additive): an auto leg that kept the gait it arrived with over a PASS mark (TheatreGenAnimSolver::
			// AutoGaitCarriesThroughPass); "gait" is then the carried gait. False for every other leg.
			L->SetBoolField(TEXT("gait_carried"), Leg.bGaitCarried);
			L->SetNumberField(TEXT("cruise_cm_s"), Leg.CruiseCmS);
			L->SetNumberField(TEXT("straight_length_cm"), Leg.StraightLengthCm);
			L->SetNumberField(TEXT("rounded_length_cm"), Leg.RoundedLengthCm);
			L->SetNumberField(TEXT("travel_seconds"), Leg.TravelSecondsSolved);
			L->SetStringField(TEXT("travel_source"), bRetimedLeg ? TEXT("sync") : PairSlowedMark == I ? TEXT("pair") : Leg.bAuthoredTravel ? TEXT("authored") : TEXT("natural"));
			if (bSynced)
			{
				L->SetBoolField(TEXT("sync_retimed"), bRetimedLeg); // additive, synced takes only
			}
			if (PairSlowedMark == I)
			{
				L->SetBoolField(TEXT("pair_slowed"), true); // doc 95 Q2, additive: only on the attacker's slowed last leg
			}
			L->SetBoolField(TEXT("outside_gait_band"), Leg.bOutsideGaitBand);
			L->SetBoolField(TEXT("infeasible"), Leg.bInfeasible || InfeasibleByLeg.Contains(I));
			if (const FString* Why = InfeasibleByLeg.Find(I))
			{
				L->SetStringField(TEXT("infeasible_reason"), *Why); // doc 103 s3, additive
			}
			L->SetNumberField(TEXT("start_speed_cm_s"), Leg.StartSpeedCmS);
			L->SetNumberField(TEXT("end_speed_cm_s"), Leg.EndSpeedCmS);
			TArray<FString> LW;
			for (const FString& W : Leg.Warnings)
			{
				if (!IsCornerInfoLine(W)) { LW.Add(W); }
			}
			L->SetField(TEXT("warnings"), JStrArray(LW));
			if (Leg.bHasTraversalPiece)
			{
				// Doc 89a X4 (additive, only on a leg a traversal touches): how the leg's time splits around the clip.
				const TSharedRef<FJsonObject> P = MakeShared<FJsonObject>();
				P->SetBoolField(TEXT("starts_inside_clip"), Leg.bStartsInsideClip);
				P->SetBoolField(TEXT("ends_inside_clip"), Leg.bEndsInsideClip);
				P->SetNumberField(TEXT("approach_length_cm"), Leg.ApproachLengthCm);
				P->SetNumberField(TEXT("piece_length_cm"), Leg.PieceLengthCm);
				P->SetNumberField(TEXT("exit_length_cm"), Leg.ExitLengthCm);
				P->SetNumberField(TEXT("approach_seconds"), Leg.ApproachSec);
				P->SetNumberField(TEXT("clip_seconds"), Leg.PieceSec);
				P->SetNumberField(TEXT("head_clip_seconds"), Leg.HeadClipSec);
				P->SetNumberField(TEXT("exit_seconds"), Leg.ExitSec);
				P->SetNumberField(TEXT("take_off_speed_cm_s"), Leg.TakeOffSpeedCmS);
				P->SetNumberField(TEXT("landing_speed_cm_s"), Leg.LandingSpeedCmS);
				L->SetObjectField(TEXT("traversal"), P);
			}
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

		// Doc 95: a paired beat's `pair` (the contract the tray builds against): role, clip_id, label, strike, contact_seconds_real,
		// hits_real [{strike, seconds}], partner_take_path / partner_mark / partner_beat, derived_attacker {location, yaw_deg} | null, status
		// ok | amber | refused, message, and on the attacker wait_seconds (the last-resort stand at contact) + departure_delay_seconds /
		// departure_mark (doc 95 "As built (no wait at contact)"). "_real" seconds are SHOT seconds: the CLIP start + clip seconds /
		// the attacker montage's rate. MY call: the clip start on BOTH roles is the victim's (the attacker's clip is pinned to it), so both
		// cards show the same hit times; an attacker's own beat starts earlier (its turn and wait come first).
		auto PairJson = [&](int32 I, int32 J, const TheatreRouteTiming::FBeatPlan& B, const TheatreGenAnimSolver::FMarkResult& SM) -> TSharedRef<FJsonObject>
		{
			const FPreviewPairPayload* Payload = PairPayloads.Find(FIntPoint(I, J));
			const bool bVictim = B.PairRole == TEXT("victim");
			const bool bAttacker = B.PairRole == TEXT("attacker");
			const FString Me = PairCharacter.IsEmpty() ? FString(TEXT("This character")) : PairCharacter;
			const FString Partner = Payload && !Payload->PartnerCharacter.IsEmpty() ? Payload->PartnerCharacter : FString(bVictim ? TEXT("the attacker") : TEXT("the victim"));
			const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetStringField(TEXT("role"), B.PairRole);
			O->SetField(TEXT("clip_id"), PreviewPairStr(B.PairClipId));
			O->SetField(TEXT("label"), PreviewPairStr(B.PairLabel));
			O->SetField(TEXT("strike"), PreviewPairStr(B.PairStrike));

			TOptional<double> ClipStart;
			if (bVictim && B.OffsetSeconds.IsSet())
			{
				ClipStart = SM.ArrivalTimeSec + *B.OffsetSeconds;
			}
			else if (bAttacker && Payload && Payload->LeaderClipStartSeconds.IsSet())
			{
				ClipStart = *Payload->LeaderClipStartSeconds;
			}
			O->SetField(TEXT("contact_seconds_real"), ClipStart.IsSet() && B.PairContactSeconds.IsSet() ? JNum(*ClipStart + *B.PairContactSeconds)
				: TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
			TArray<TSharedPtr<FJsonValue>> Hits;
			for (const TPair<FString, double>& H : B.PairHits)
			{
				const TSharedRef<FJsonObject> HO = MakeShared<FJsonObject>();
				HO->SetStringField(TEXT("strike"), H.Key);
				HO->SetField(TEXT("seconds"), ClipStart.IsSet() ? JNum(*ClipStart + H.Value) : TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
				Hits.Add(JObj(HO));
			}
			O->SetField(TEXT("hits_real"), MakeShared<FJsonValueArray>(Hits));
			O->SetField(TEXT("partner_take_path"), PreviewPairStr(Payload ? Payload->PartnerTakePath : FString()));
			O->SetField(TEXT("partner_mark"), PreviewPairStr(Payload ? Payload->PartnerMark : FString()));
			O->SetField(TEXT("partner_beat"), PreviewPairStr(Payload ? Payload->PartnerBeat : FString()));
			// Doc 95 "As built (get-up)": what the victim does after the takedown - "staysDown" | "getsUp" (the beat's pairAfter, default
			// spelled out). Victim only; the get-up is not timed (it starts when the body comes to rest, which only the bake knows).
			if (bVictim && TimingMarks.IsValidIndex(I) && TimingMarks[I].Beats.IsValidIndex(J))
			{
				O->SetStringField(TEXT("after"), TheatreFightPairs::IsGetsUp(TimingMarks[I].Beats[J].PairAfter) ? TEXT("getsUp") : TEXT("staysDown"));
			}

			FString Status = TEXT("ok");
			FString Message;
			auto Set = [&Status, &Message](const TCHAR* InStatus, const FString& InMessage)
			{
				// The worst status wins; its message is the one shown.
				const int32 Rank = FCString::Strcmp(InStatus, TEXT("refused")) == 0 ? 2 : FCString::Strcmp(InStatus, TEXT("amber")) == 0 ? 1 : 0;
				const int32 Have = Status == TEXT("refused") ? 2 : Status == TEXT("amber") ? 1 : 0;
				if (Message.IsEmpty() || Rank > Have)
				{
					Status = InStatus;
					Message = InMessage;
				}
			};
			TOptional<TheatreFight::FContactPose> Derived;
			FString DerivedBasis; // doc 95 (recorded re-place): "recorded" | "plan", set with Derived
			FString DerivedFrom;  // "kept" | "record" | "sync_basis" | "plan"
			if (!bVictim && !bAttacker)
			{
				Set(TEXT("refused"), FString::Printf(TEXT("A paired beat must be a victim's or an attacker's (it says '%s')."), *B.PairRole));
			}
			else if (B.ClipPath.IsEmpty())
			{
				Set(TEXT("refused"), FString::Printf(TEXT("No takedown clip: %s."), *B.ClipWhyNot));
			}
			else if (bVictim)
			{
				TheatreFightPairs::FPairFacts Facts;
				FString WhyNot;
				if (!B.PairFacingAtStartDeg.IsSet())
				{
					Set(TEXT("amber"), FString::Printf(TEXT("The way %s faces when the takedown starts is unknown, so the attacker's spot cannot be worked out yet."), *Me));
				}
				else if (!TimingMarks.IsValidIndex(I) || !TimingMarks[I].Beats.IsValidIndex(J) || !TheatreFightPairs::ResolvePairForBeat(TimingMarks[I].Beats[J], Facts, WhyNot))
				{
					Set(TEXT("refused"), FString::Printf(TEXT("The takedown's offset cannot be read: %s."), *WhyNot));
				}
				else
				{
					// Doc 95 "As built (walking victim settles; recorded re-place)": the victim's PLANNED pose is where its route ENDS - the
					// point the bake settles it onto (the navmesh-snapped mark when the mark is off the walkable floor), never the bare mark.
					TheatreFight::FContactPose Victim;
					Victim.FeetCm = TheatreFightPairs::VictimPlannedStandPoint(SM.LocationUE, Solved.DrivenPoints, I == NumMarks - 1);
					Victim.YawDeg = *B.PairFacingAtStartDeg;
					Derived = TheatreFight::AttackerPoseFromVictim(Victim, Facts.Offset);
					DerivedBasis = TEXT("plan");
					DerivedFrom = TEXT("plan");
					const double OffFloorCm = FVector::Dist2D(Victim.FeetCm, SM.LocationUE);
					if (OffFloorCm > TheatreFight::GPairMarkStaleCm)
					{
						Set(TEXT("amber"), FString::Printf(TEXT("%s's takedown mark %s is %.0f cm off the walkable floor: %s stops %.0f cm short of it and takes the takedown there (the attacker's spot follows). Move the mark onto the floor to take it on the mark."),
							*Me, TimingPlan.Marks.IsValidIndex(I) ? *TimingPlan.Marks[I].Name : TEXT("?"), OffFloorCm, *Me, OffFloorCm));
					}
				}
				for (const FString& W : B.PairWarnings)
				{
					Set(TEXT("amber"), W);
				}
				if (!Payload || Payload->PartnerTakePath.IsEmpty())
				{
					Set(TEXT("amber"), FString::Printf(TEXT("%s: no attacker is tied to this takedown yet - Place attacker."), *B.PairLabel));
				}
				Set(TEXT("ok"), ClipStart.IsSet() && B.PairContactSeconds.IsSet()
					? FString::Printf(TEXT("%s (%s): %s's clip starts at %.2f s, first hit at %.2f s."), *B.PairLabel, *B.PairStrike, *Me, *ClipStart, *ClipStart + *B.PairContactSeconds)
					: FString::Printf(TEXT("%s (%s)."), *B.PairLabel, *B.PairStrike));
			}
			else
			{
				if (Payload && Payload->LeaderDerivedAttacker.IsSet())
				{
					Derived = Payload->LeaderDerivedAttacker;
					// ApplyVictimRecordingToAttackers decided it (recorded = what the bake aims at); "plan" when it did not run.
					DerivedBasis = Payload->LeaderDerivedBasis.IsEmpty() ? FString(TEXT("plan")) : Payload->LeaderDerivedBasis;
					DerivedFrom = Payload->LeaderDerivedFrom.IsEmpty() ? FString(TEXT("plan")) : Payload->LeaderDerivedFrom;
				}
				if (!Payload || !Derived.IsSet() || !Payload->LeaderClipStartSeconds.IsSet())
				{
					Set(TEXT("refused"), Payload && !Payload->LeaderUnavailable.IsEmpty() ? Payload->LeaderUnavailable
						: FString::Printf(TEXT("%s's takedown has no planned start or spot yet, so %s cannot be timed against it."), *Partner, *Me));
				}
				else
				{
					double Cm = 0.0, Deg = 0.0;
					TheatreFight::FContactPose Mine;
					Mine.FeetCm = SM.LocationUE;
					Mine.YawDeg = Derived->YawDeg; // the attacker's mark stores no facing (it turns onto the derived yaw): distance only
					TheatreFight::PoseDifference(Mine, *Derived, Cm, Deg);
					if (Cm > TheatreFight::GPairMarkStaleCm)
					{
						Set(TEXT("refused"), FString::Printf(TEXT("PAIR_MARK_STALE: %s's takedown mark is %.0f cm from where %s's takedown needs %s. Press Re-place. (spot from %s's %s)"),
							*Me, Cm, *Partner, *Me, *Partner, DerivedBasis == TEXT("recorded") ? TEXT("recording") : TEXT("plan")));
					}
					if (B.Timing != TheatreRouteTiming::EBeatTiming::Timed || !B.OffsetSeconds.IsSet())
					{
						Set(TEXT("refused"), FString::Printf(TEXT("%s's takedown cannot be timed yet: %s."), *Me, *B.Reason));
					}
					else
					{
						// Doc 95 "As built (no wait at contact)": the numbers are the approach plan's (PairApproaches - made on the solve before
						// the re-plan, the bake's rule); "late" is judged on the solve shown (after the re-plan).
						const double Ready = SM.ArrivalTimeSec + *B.OffsetSeconds + B.PairTurnSeconds;
						const double Slack = *Payload->LeaderClipStartSeconds - Ready;
						const TheatreFight::FApproachPlan* Approach = PairApproaches.Find(FIntPoint(I, J));
						if (Slack < -1e-6)
						{
							O->SetNumberField(TEXT("wait_seconds"), 0.0);
							O->SetNumberField(TEXT("departure_delay_seconds"), 0.0);
							Set(TEXT("refused"), FString::Printf(TEXT("%s gets there %.2f s after %s's takedown starts. Give %s %.2f s more before it, or shorten %s's route."),
								*Me, -Slack, *Partner, *Partner, -Slack, *Me));
						}
						else if (Approach)
						{
							O->SetNumberField(TEXT("wait_seconds"), Approach->WaitSec);
							O->SetNumberField(TEXT("departure_delay_seconds"), Approach->DepartureDelaySec);
							O->SetField(TEXT("departure_mark"), PreviewPairStr(Approach->DepartureDelaySec > 0.0 ? Approach->DepartureMarkName : FString()));
							O->SetBoolField(TEXT("departure_elastic"), Approach->DepartureDelaySec > 0.0 && Approach->bDepartureElastic);
							TArray<FString> Parts;
							if (PairSlowedMark == I)
							{
								Parts.Add(FString::Printf(TEXT("slows its last leg to %.2f s"), Route.Solve.Solved.Legs.IsValidIndex(I) ? Route.Solve.Solved.Legs[I].TravelSecondsSolved : 0.0));
							}
							if (Approach->DepartureDelaySec > 0.0)
							{
								Parts.Add(TheatreFightPairs::DescribeDeparture(*Approach));
							}
							if (FMath::Abs(B.PairTurnDeg) >= TheatreFight::GTurnSkipDeg)
							{
								Parts.Add(FString::Printf(TEXT("turns %.0f deg"), FMath::Abs(B.PairTurnDeg)));
							}
							Parts.Add(Approach->WaitSec > 0.0 ? FString::Printf(TEXT("stands %.2f s, takedown."), Approach->WaitSec) : FString(TEXT("arrives as the takedown starts.")));
							const FString Plan = FString::Join(Parts, TEXT(", "));
							if (Approach->bContactWait)
							{
								Set(TEXT("amber"), FString::Printf(TEXT("%s stands %.2f s on its mark before the takedown (%s): give %s less before the takedown, or start %s farther away - %s"),
									*Me, Approach->WaitSec, *Approach->NoDepartureReason, *Partner, *Me, *Plan));
							}
							// Doc 95 (arrive facing): the walk-in should line the attacker up; a turn still left on the mark is amber.
							if (FMath::Abs(B.PairTurnDeg) >= TheatreFight::GArrivalTurnWarnDeg)
							{
								const TheatreGenAnimSolveWorld::FLegApproachOutcome* Used = bContactApproach
									? TheatreFightPairs::FindContactApproachOutcome(ContactApproach, Route.Solve.Approaches) : nullptr;
								const FString Why = Used && !Used->bUsed ? Used->WhyNot
									: !bContactApproach && !ContactApproachWhyNot.IsEmpty() ? ContactApproachWhyNot
									: FString(TEXT("the walk-in could not line it up"));
								Set(TEXT("amber"), FString::Printf(TEXT("%s still turns %.0f deg on its mark before the takedown (%s) - %s"), *Me, FMath::Abs(B.PairTurnDeg), *Why, *Plan));
							}
							Set(TEXT("ok"), FString::Printf(TEXT("%s %s"), *Me, *Plan));
						}
						else
						{
							Set(TEXT("refused"), FString::Printf(TEXT("internal: %s's approach to the takedown was not planned."), *Me));
						}
					}
				}
				if (!O->HasField(TEXT("wait_seconds")))
				{
					O->SetField(TEXT("wait_seconds"), MakeShared<FJsonValueNull>());
				}
				if (!O->HasField(TEXT("departure_delay_seconds")))
				{
					O->SetField(TEXT("departure_delay_seconds"), MakeShared<FJsonValueNull>());
				}
				if (!O->HasField(TEXT("departure_mark")))
				{
					O->SetField(TEXT("departure_mark"), MakeShared<FJsonValueNull>());
				}
				if (!O->HasField(TEXT("departure_elastic")))
				{
					O->SetBoolField(TEXT("departure_elastic"), false);
				}
				// Doc 95 (arrive facing), additive: {used, via [x, y, z] | null, distance_cm | null, corner_deg | null, turn_deg, why_not | null}.
				const TSharedRef<FJsonObject> AJ = MakeShared<FJsonObject>();
				const TheatreGenAnimSolveWorld::FLegApproachOutcome* AO = bContactApproach && ContactApproach.ToMarkIndex == I
					? TheatreFightPairs::FindContactApproachOutcome(ContactApproach, Route.Solve.Approaches) : nullptr;
				AJ->SetBoolField(TEXT("used"), AO && AO->bUsed);
				if (AO && AO->bUsed)
				{
					TArray<TSharedPtr<FJsonValue>> Via;
					Via.Add(JNum(AO->ViaSnappedUE.X));
					Via.Add(JNum(AO->ViaSnappedUE.Y));
					Via.Add(JNum(AO->ViaSnappedUE.Z));
					AJ->SetArrayField(TEXT("via"), Via);
					AJ->SetField(TEXT("distance_cm"), JNum(FVector::Dist2D(AO->ViaSnappedUE, SM.LocationUE)));
					AJ->SetField(TEXT("corner_deg"), JNum(AO->CornerDeg));
					AJ->SetField(TEXT("why_not"), MakeShared<FJsonValueNull>());
				}
				else
				{
					AJ->SetField(TEXT("via"), MakeShared<FJsonValueNull>());
					AJ->SetField(TEXT("distance_cm"), MakeShared<FJsonValueNull>());
					AJ->SetField(TEXT("corner_deg"), MakeShared<FJsonValueNull>());
					AJ->SetField(TEXT("why_not"), PreviewPairStr(AO ? AO->WhyNot : ContactApproachWhyNot));
				}
				AJ->SetField(TEXT("turn_deg"), JNum(B.PairTurnDeg));
				O->SetObjectField(TEXT("approach"), AJ);
			}
			O->SetField(TEXT("derived_attacker"), PreviewPairPoseJson(Derived));
			// Doc 95 "As built (walking victim settles; recorded re-place)", additive: what derived_attacker was built from - "recorded" (the
			// victim's recorded / kept clip-start pose: the attacker's bake aims at the same numbers) or "plan"; null without a spot.
			O->SetField(TEXT("derived_basis"), Derived.IsSet() ? PreviewPairStr(DerivedBasis) : TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
			O->SetField(TEXT("derived_from"), Derived.IsSet() ? PreviewPairStr(DerivedFrom) : TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
			O->SetStringField(TEXT("status"), Status);
			O->SetStringField(TEXT("message"), Message);
			return O;
		};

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
			if (MarksWithIgnoredTraversal.Contains(I))
			{
				Running.AddUnique(TEXT("leg_event_unmodeled")); // an IGNORED traversal on the leg INTO this mark - affects its arrival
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
			// Doc 89 "DETECT AND SUGGEST" / "CLIMB IS AUTOMATIC" (additive): source auto | stored | none, kind, obstacle, rise, suggestion.
			M->SetObjectField(TEXT("traversal"), TheatreRouteTraversal::MarkTraversalToJson(Route, I));
			// Doc 94 S4 (additive, only on a synced mark): the arrive-with status (TheatreRouteSyncPreview::OutcomeToJson).
			if (const TheatreRouteSyncPreview::FMarkOutcome* Sync = SyncResult.Marks.FindByPredicate(
				[I](const TheatreRouteSyncPreview::FMarkOutcome& O) { return O.Sync.MarkIndex == I; }))
			{
				M->SetObjectField(TEXT("sync"), TheatreRouteSyncPreview::OutcomeToJson(*Sync));
			}
			TArray<TSharedPtr<FJsonValue>> BeatOut;
			// The schedule (offset_seconds / duration_seconds, null = unknown; see TheatreRouteTiming.h) comes straight from the
			// shared plan - the manual beat editor reads exactly these two fields.
			// Doc 95 "As built (beats after a get-up)": the beats after a get-up start when it ENDS (a bake fact - offset_seconds stays null);
			// additive approx_offset_seconds = the takedown's start + its ragdoll trigger + TheatreFightPairs::GApproxTriggerToStoodSeconds (+ the
			// known lengths of the beats before it), display only. Null when any part is unknown.
			TOptional<double> ApproxCursor;
			if (Plan.AfterGetUpFrom != INDEX_NONE && Plan.Beats.IsValidIndex(Plan.AfterGetUpFrom - 1))
			{
				const TheatreRouteTiming::FBeatPlan& Takedown = Plan.Beats[Plan.AfterGetUpFrom - 1];
				if (Takedown.OffsetSeconds.IsSet() && Takedown.PairRagdollSeconds >= 0.0)
				{
					ApproxCursor = *Takedown.OffsetSeconds + Takedown.PairRagdollSeconds + TheatreFightPairs::GApproxTriggerToStoodSeconds;
				}
			}
			for (int32 J = 0; J < Plan.Beats.Num(); ++J)
			{
				const TSharedRef<FJsonObject> BeatJson = TheatreRouteTiming::BeatPlanToJson(Plan.Beats[J]);
				if (Plan.Beats[J].Kind == TEXT("paired"))
				{
					BeatJson->SetObjectField(TEXT("pair"), PairJson(I, J, Plan.Beats[J], SM)); // doc 95, additive: paired beats only
				}
				if (Plan.Beats[J].bAfterGetUp)
				{
					BeatJson->SetField(TEXT("approx_offset_seconds"), ApproxCursor.IsSet() ? JNum(*ApproxCursor) : TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
					ApproxCursor = ApproxCursor.IsSet() && Plan.Beats[J].DurationSeconds.IsSet() ? TOptional<double>(*ApproxCursor + *Plan.Beats[J].DurationSeconds) : TOptional<double>();
				}
				BeatOut.Add(JObj(BeatJson));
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

		// Doc 89 (additive, every take): vault / hurdle SUGGESTIONS (the take walks around until one is accepted) and the decision the
		// bake will record.
		{
			TArray<FString> Suggestions;
			for (int32 I = 1; I < Route.VaultPerMark.Num(); ++I)
			{
				if (Route.VaultPerMark[I].bSuggested)
				{
					Suggestions.Add(FString::Printf(TEXT("leg into %s: %s"), *TimingPlan.Marks[I].Name, *Route.VaultPerMark[I].Text));
				}
			}
			R->SetField(TEXT("suggestions"), JStrArray(Suggestions));
			R->SetStringField(TEXT("traversal_decision"), Route.DecisionFingerprint);
		}
		if (bTraversals)
		{
			// Doc 89a X4 (additive, present only for a take with a traversal): per event, its verdict, clip, points and times.
			for (const FString& Note : Route.Notes)
			{
				Warnings.AddUnique(Note);
			}
			for (const TheatreRouteTraversal::FTakeTraversal& Item : Route.Traversals.Items)
			{
				for (const FString& W : Item.Resolved.Warnings)
				{
					Warnings.AddUnique(FString::Printf(TEXT("traversal %s: %s"), *Item.Event.Name, *W));
				}
			}
			R->SetField(TEXT("traversals"), TraversalsJson(&Solve));
			R->SetField(TEXT("traversal_notes"), JStrArray(Route.Notes));
			R->SetBoolField(TEXT("traversal_gait_reselected"), Route.bGaitReselected);
			R->SetNumberField(TEXT("navmesh_builds"), Route.NumNavBuilds);
			R->SetStringField(TEXT("traversal_note"), GTraversalNote);
		}

		if (SitPlan.IsSet())
		{
			// sitOn S3 (additive, present only for a take that sits): what the bake will play and where, with the bake's own checks - the
			// approach point against the SOLVE (SIT_APPROACH_OFF_NAV, which the bake refuses) and the seat-height warning.
			for (const FString& W : SitPlan.Warnings)
			{
				Warnings.AddUnique(W);
			}
			const FString OffNav = TheatreRouteSit::CheckApproachOnNav(SitPlan.MarkName, SitPlan.Geometry.ApproachFeet,
				Solved.DrivenPoints.Num() > 0 ? Solved.DrivenPoints.Last() : SitPlan.Geometry.ApproachFeet);
			const TSharedRef<FJsonObject> Sit = MakeShared<FJsonObject>();
			Sit->SetStringField(TEXT("mark"), SitPlan.MarkName);
			Sit->SetStringField(TEXT("beat"), SitPlan.BeatName);
			Sit->SetStringField(TEXT("place_id"), SitPlan.PlaceId);
			Sit->SetNumberField(TEXT("slot"), SitPlan.Slot);
			Sit->SetNumberField(TEXT("seat_z"), SitPlan.Seat.Location.Z);
			Sit->SetNumberField(TEXT("floor_z"), SitPlan.Seat.FloorZ);
			Sit->SetNumberField(TEXT("seat_yaw_deg"), SitPlan.Seat.YawDeg);
			Sit->SetStringField(TEXT("direction"), SitPlan.Chosen().Direction);
			Sit->SetStringField(TEXT("foot"), SitPlan.Chosen().Foot);
			Sit->SetStringField(TEXT("clip"), SitPlan.Clip.IntoPath);
			Sit->SetStringField(TEXT("chosen_how"), SitPlan.EntryHow);
			Sit->SetNumberField(TEXT("clip_start_pos"), SitPlan.Clip.TurnPos);
			Sit->SetNumberField(TEXT("clip_seconds"), SitPlan.Clip.PlaySeconds);
			Sit->SetNumberField(TEXT("clip_seat_height_cm"), SitPlan.Clip.ClipSeatHeightCm);
			Sit->SetField(TEXT("approach"), JVec(SitPlan.Geometry.ApproachFeet));
			Sit->SetNumberField(TEXT("approach_yaw_deg"), SitPlan.Geometry.ApproachYawDeg);
			Sit->SetField(TEXT("problem"), OffNav.IsEmpty() ? TSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : JStr(OffNav));
			if (!OffNav.IsEmpty())
			{
				Warnings.AddUnique(OffNav);
			}
			R->SetObjectField(TEXT("sit"), Sit);
		}

		if (bSynced)
		{
			// Doc 94 S4 (additive, present only for a take with an "Arrive with"): the cost the lead measures, and the plain-words note.
			for (const FString& Note : SyncResult.Notes)
			{
				Warnings.AddUnique(Note);
			}
			R->SetObjectField(TEXT("sync"), TheatreRouteSyncPreview::SummaryToJson(SyncResult, SyncLeaders, SyncMs));
			R->SetStringField(TEXT("sync_note"), GSyncNote);
		}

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
					int32(From), int32(To), *ReadString(L, TEXT("gait")),
					ReadBool(L, TEXT("gait_carried")) ? TEXT(" (auto, carried)") : ReadBool(L, TEXT("gait_auto")) ? TEXT(" (auto)") : TEXT(" (explicit)"),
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
				const TSharedPtr<FJsonObject>* SyncField = nullptr;
				if (M->TryGetObjectField(TEXT("sync"), SyncField) && SyncField && SyncField->IsValid())
				{
					// Doc 94 S4: the arrive-with line, as the card shows it.
					const TSharedPtr<FJsonObject>& S = *SyncField;
					double Target = 0.0;
					const bool bTarget = S->TryGetNumberField(TEXT("target_seconds"), Target);
					UE_LOG(LogTheatreRoutePreview, Log, TEXT("      ARRIVE WITH %s's %s: %s (target %s, basis %s) - %s"), *ReadString(S, TEXT("leader_character")),
						*ReadString(S, TEXT("leader_mark")), *ReadString(S, TEXT("status")), bTarget ? *FString::Printf(TEXT("%.3fs"), Target) : TEXT("none"),
						*ReadString(S, TEXT("basis")), *ReadString(S, TEXT("message")));
				}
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
						const FString Clip = ReadString(B, TEXT("clip"));
						UE_LOG(LogTheatreRoutePreview, Log, TEXT("      beat %s %s: offset %s duration %s [%s / %s]%s"),
							*ReadString(B, TEXT("name")), *ReadString(B, TEXT("kind")), *Seconds(B, TEXT("offset_seconds")),
							*Seconds(B, TEXT("duration_seconds")), *ReadString(B, TEXT("status")), *ReadString(B, TEXT("timing")),
							Clip.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" clip %s (%s)"), *Clip, *Seconds(B, TEXT("clip_seconds"))));
						const TSharedPtr<FJsonObject>* PairField = nullptr;
						if (B->TryGetObjectField(TEXT("pair"), PairField) && PairField && PairField->IsValid())
						{
							// Doc 95: the grep key "      PAIR <role>".
							const TSharedPtr<FJsonObject>& P = *PairField;
							const TSharedPtr<FJsonObject>* D = nullptr;
							FString DerivedText = TEXT("none");
							if (P->TryGetObjectField(TEXT("derived_attacker"), D) && D && D->IsValid())
							{
								const TArray<TSharedPtr<FJsonValue>>* L = nullptr;
								double DerivedYaw = 0.0;
								(*D)->TryGetNumberField(TEXT("yaw_deg"), DerivedYaw);
								if ((*D)->TryGetArrayField(TEXT("location"), L) && L && L->Num() == 3)
								{
									DerivedText = FString::Printf(TEXT("(%.1f, %.1f, %.1f) yaw %.1f [basis %s, from %s]"), (*L)[0]->AsNumber(), (*L)[1]->AsNumber(), (*L)[2]->AsNumber(), DerivedYaw,
										*ReadString(P, TEXT("derived_basis")), *ReadString(P, TEXT("derived_from")));
								}
							}
							UE_LOG(LogTheatreRoutePreview, Log, TEXT("      PAIR %s %s [%s]: contact %s, wait %s, departure delay %s%s, derived attacker %s, partner %s %s/%s - %s"),
								*ReadString(P, TEXT("role")), *ReadString(P, TEXT("clip_id")), *ReadString(P, TEXT("status")), *Seconds(P, TEXT("contact_seconds_real")),
								*Seconds(P, TEXT("wait_seconds")), *Seconds(P, TEXT("departure_delay_seconds")),
								ReadString(P, TEXT("departure_mark")).IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" at %s"), *ReadString(P, TEXT("departure_mark"))), *DerivedText, *ReadString(P, TEXT("partner_take_path")), *ReadString(P, TEXT("partner_mark")),
								*ReadString(P, TEXT("partner_beat")), *ReadString(P, TEXT("message")));
						}
					}
				}
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Traversals = nullptr;
		if (R->TryGetArrayField(TEXT("traversals"), Traversals) && Traversals)
		{
			auto Num = [](const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
			{
				double V = 0.0;
				return O->TryGetNumberField(Field, V) ? FString::Printf(TEXT("%.3f"), V) : FString(TEXT("-"));
			};
			for (const TSharedPtr<FJsonValue>& V : *Traversals)
			{
				const TSharedPtr<FJsonObject> T = V->AsObject();
				if (!T.IsValid())
				{
					continue;
				}
				if (!ReadBool(T, TEXT("used")))
				{
					UE_LOG(LogTheatreRoutePreview, Warning, TEXT("  traversal %s [%s] (%s over %s): IGNORED %s - %s"), *ReadString(T, TEXT("event")), *ReadString(T, TEXT("source")),
						*ReadString(T, TEXT("kind")), *ReadString(T, TEXT("obstacle_path")), *ReadString(T, TEXT("code")), *ReadString(T, TEXT("reason")));
					continue;
				}
				const TSharedPtr<FJsonObject>* JumpField = nullptr;
				if (T->TryGetObjectField(TEXT("jump"), JumpField) && JumpField && JumpField->IsValid())
				{
					// Doc 91: a jump / drop - its plan instead of a clip.
					const TSharedPtr<FJsonObject>& J = *JumpField;
					UE_LOG(LogTheatreRoutePreview, Log, TEXT("  JUMP %s [%s]: %s | gap %s cm drop %s cm | take-off %ss landing %ss | %s steps (%s s) apex %s cm | run-up %s cm/s | %s"),
						*ReadString(T, TEXT("event")), *ReadString(T, TEXT("source")), *ReadString(J, TEXT("class")), *Num(J, TEXT("gap_cm")), *Num(J, TEXT("drop_cm")),
						*Num(T, TEXT("take_off_seconds")), *Num(T, TEXT("landing_seconds")), *Num(J, TEXT("steps")), *Num(J, TEXT("flight_seconds")),
						*Num(J, TEXT("apex_cm")), *Num(J, TEXT("entry_speed_cm_s")), *ReadString(J, TEXT("fingerprint")));
					continue;
				}
				UE_LOG(LogTheatreRoutePreview, Log, TEXT("  traversal %s [%s]: %s over %s, height %s cm | take-off %ss, crossing %ss, landing %ss | clip %s (for %s%s) | entry %s / exit %s cm/s"),
					*ReadString(T, TEXT("event")), *ReadString(T, TEXT("source")), *ReadString(T, TEXT("class")), *ReadString(T, TEXT("obstacle_path")), *Num(T, TEXT("height_cm")),
					*Num(T, TEXT("take_off_seconds")), *Num(T, TEXT("crossing_seconds")), *Num(T, TEXT("landing_seconds")), *ReadString(T, TEXT("clip")),
					*ReadString(T, TEXT("chosen_for_gait")), ReadBool(T, TEXT("gait_reselected")) ? TEXT(", re-selected") : TEXT(""),
					*Num(T, TEXT("entry_speed_cm_s")), *Num(T, TEXT("exit_speed_cm_s")));
			}
		}
		for (const FString& S : Strings(R, TEXT("suggestions"))) { UE_LOG(LogTheatreRoutePreview, Log, TEXT("  SUGGESTION: %s"), *S); }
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
