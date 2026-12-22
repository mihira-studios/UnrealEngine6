// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteEdit.h"

#include "Actors/TheatreGhostActor.h"
#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreBlockingProposal.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreMarkStyle.h"
#include "Blocking/TheatreRouteClearanceService.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "Blocking/TheatreRouteLandingNote.h"
#include "Blocking/TheatreRoutePropTray.h"
#include "Blocking/TheatreRouteSit.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreRouteTraversal.h"
#include "TheatreGround.h"
#include "ITheatreViewportService.h"
#include "Input/TheatreInputSubsystem.h"
#include "Input/TheatreViewportClick.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "USDStageActor.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "CollisionQueryParams.h"
#include "Components/LineBatchComponent.h"
#include "Components/PrimitiveComponent.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "InputCoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Change.h"
#include "Misc/ITransaction.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreRouteEdit, Log, All);

#define LOCTEXT_NAMESPACE "TheatreRouteEdit"

namespace
{
	// The preview costs a navmesh solve on the game thread (~300-400 ms of Python round trip today). Debounced, and switchable
	// so the lead can measure an edit's own cost without it. Same shape as BA3b's Theatre.Blocking.ProposalPreview*.
	TAutoConsoleVariable<int32> CVarRoutePreview(
		TEXT("Theatre.Blocking.RoutePreview"), 1,
		TEXT("1 = solve-preview the selected character's Route take after an edit or a selection (debounced): arrive times, beat offsets, the path line. 0 = off."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarRoutePreviewDebounce(
		TEXT("Theatre.Blocking.RoutePreviewDebounceSeconds"), 0.6f,
		TEXT("Seconds the selected Route take must stay unchanged (and no mouse button down) before its preview is solved."),
		ECVF_Default);
	TAutoConsoleVariable<int32> CVarRouteHandles(
		TEXT("Theatre.Blocking.RouteHandles"), 1,
		TEXT("1 = draggable character ghosts on the REAL marks of the selected Route take. 0 = marks and path line only (no drag)."),
		ECVF_Default);

	// The path / mark look is GenAnim's, shared through TheatreMarkStyle.h (colours, thickness, dashes, mark ring). Only the jump arc's
	// "ok" colour is picked here: GenAnim's lighter violet, so a jump reads as a different leg from the walk without leaving its palette.
	const FLinearColor RteColourJump = TheatreMarkStyle::MarkPassColour;
	const FLinearColor RteColourHandle(0.55f, 0.75f, 1.00f, 0.35f);

	// ---------------------------------------------------------------------------------------------------------
	// small helpers (Rte-prefixed: the Blocking .cpp files share unity blobs, and the proposal file has Bp* twins)
	// ---------------------------------------------------------------------------------------------------------

	FString RteShotKey(const FString& StagePath, const FString& ShotId)
	{
		return StagePath.Replace(TEXT("\\"), TEXT("/")).ToLower() + TEXT("|") + ShotId;
	}

	bool RteIsMouseDown()
	{
		return FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Num() > 0;
	}

	FString RteStr(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		FString Out;
		if (Obj.IsValid())
		{
			Obj->TryGetStringField(Field, Out);
		}
		return Out;
	}

	TOptional<double> RteNum(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
	{
		double Value = 0.0;
		if (Obj.IsValid() && Obj->TryGetNumberField(Field, Value))
		{
			return Value;
		}
		return TOptional<double>();
	}

	bool RteReadVec(const TSharedPtr<FJsonValue>& Value, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (Value.IsValid() && Value->TryGetArray(Array) && Array && Array->Num() >= 3)
		{
			Out = FVector((*Array)[0]->AsNumber(), (*Array)[1]->AsNumber(), (*Array)[2]->AsNumber());
			return true;
		}
		return false;
	}

	TSharedPtr<FJsonObject> RteAsObject(const TSharedPtr<FJsonValue>& Value)
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		return (Value.IsValid() && Value->TryGetObject(Obj) && Obj) ? *Obj : nullptr;
	}

	void RtePostNotification(const FText& Message, bool bFailure, float DurationSeconds = 8.f)
	{
		FNotificationInfo Info(Message);
		Info.ExpireDuration = DurationSeconds;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bFailure ? SNotificationItem::CS_Fail : SNotificationItem::CS_Success);
		}
	}

	/** CallPython's error is "<cmd>: Python exception: <traceback...>". The USER wants the raised message, not the stack:
	 *  the last non-empty line, minus a leading dotted exception-class name. Never empty for a non-empty input. */
	FString RteExtractRefusal(const FString& PyError)
	{
		TArray<FString> Lines;
		PyError.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
		FString Line = Lines.Num() > 0 ? Lines.Last() : PyError;
		Line.TrimStartAndEndInline();
		for (const TCHAR* Marker : { TEXT("Error: "), TEXT("Exception: "), TEXT("Refused: ") })
		{
			const int32 At = Line.Find(Marker, ESearchCase::CaseSensitive);
			if (At != INDEX_NONE && At < 80)
			{
				Line = Line.Mid(At + FCString::Strlen(Marker));
				break;
			}
		}
		return Line.IsEmpty() ? PyError : Line;
	}

	bool RteResolveCurrentShot(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId)
	{
		OutShot = nullptr;
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			return false;
		}
		FString Error;
		if (!TheatreGenAnim::GetDispatchContext(Shot, OutStagePath, OutShotId, Error))
		{
			return false;
		}
		OutShot = Shot;
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------
	// per-shot undo-history invalidation (BA3b's pattern, its own map: Python's block keys are the real safety net)
	// ---------------------------------------------------------------------------------------------------------

	TMap<FString, int32>& RteGetUndoGenerations()
	{
		static TMap<FString, int32> Generations;
		return Generations;
	}

	int32 RteGetUndoGeneration(const FString& Key)
	{
		const int32* Found = RteGetUndoGenerations().Find(Key);
		return Found ? *Found : 0;
	}

	/** UE's undo buffer has already moved when Apply/Revert run, so a REFUSED restore leaves buffer and USD out of step for
	 *  every older manual-edit step of this shot too: bump the generation so each reports HasExpired and UE skips it. */
	void RteInvalidateUndoHistory(const FString& Key, const FString& ShotId, const FString& Why)
	{
		++RteGetUndoGenerations().FindOrAdd(Key);
		UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit: undo history for %s cleared: %s"), *ShotId, *Why);
		RtePostNotification(FText::Format(
			LOCTEXT("UndoHistoryCleared", "Undo history for manual Route edits on {0} was cleared: {1}"),
			FText::FromString(ShotId), FText::FromString(Why)), /*bFailure*/ true);
	}

	// ---------------------------------------------------------------------------------------------------------
	// ONE edit = ONE undo step (copy of FTheatreBlockingAcceptChange; the snapshot rows are accept_blocking_proposal's shape)
	// ---------------------------------------------------------------------------------------------------------

	struct FRteLayerSnapshot
	{
		FString Path;
		FString Kind;
		int32 Order = 0;
		FString BeforeText;
		FString AfterText;
		FString BeforeKey;
		FString AfterKey;
	};

	class FTheatreRouteEditChange : public FCommandChange
	{
	public:
		FString StagePath;
		FString ShotId;
		FString Label;
		TArray<FRteLayerSnapshot> Layers;
		/** RteGetUndoGeneration(shot key) when recorded; a later refusal bumps it and expires this step. */
		int32 Generation = 0;

		virtual void Apply(UObject* /*Object*/) override
		{
			EnqueueRestore(/*bToAfter*/ true, TEXT("redo"));
		}

		virtual void Revert(UObject* /*Object*/) override
		{
			EnqueueRestore(/*bToAfter*/ false, TEXT("undo"));
		}

		virtual bool HasExpired(UObject* /*Object*/) const override
		{
			if (RteGetUndoGeneration(RteShotKey(StagePath, ShotId)) != Generation)
			{
				return true;
			}
			// During a bake the whole editor is on fake time: steps are skipped, never applied (restore treats "already at
			// the target" as a no-op, so a skipped step replayed later is harmless).
			if (TheatreGenAnim::Edit::IsLocked(nullptr))
			{
				return true;
			}
			UTheatreShots* Shot = nullptr;
			FString CurStagePath, CurShotId;
			if (!RteResolveCurrentShot(Shot, CurStagePath, CurShotId))
			{
				return true;
			}
			return RteShotKey(CurStagePath, CurShotId) != RteShotKey(StagePath, ShotId);
		}

		virtual FString ToString() const override
		{
			return TEXT("Route edit: ") + Label;
		}

		virtual SIZE_T GetSize() const override
		{
			SIZE_T Total = StagePath.GetAllocatedSize() + ShotId.GetAllocatedSize() + Label.GetAllocatedSize();
			for (const FRteLayerSnapshot& L : Layers)
			{
				Total += L.Path.GetAllocatedSize() + L.Kind.GetAllocatedSize() + L.BeforeText.GetAllocatedSize()
					+ L.AfterText.GetAllocatedSize() + L.BeforeKey.GetAllocatedSize() + L.AfterKey.GetAllocatedSize();
			}
			return Total;
		}

	private:
		/** Never runs inline: Apply/Revert are called from inside UTransBuffer::Undo/Redo, i.e. while GIsTransacting is true
		 *  (doc 55 F-2). RunOutsideTransaction's gate guarantees the queued branch there. */
		void EnqueueRestore(bool bToAfter, const TCHAR* Verb) const
		{
			const FString CapturedStagePath = StagePath;
			const FString CapturedShotId = ShotId;
			const FString CapturedLabel = Label;
			const FString Key = RteShotKey(StagePath, ShotId);
			const FString VerbStr = Verb;

			FString LockedWhy;
			if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
			{
				RteInvalidateUndoHistory(Key, CapturedShotId, FString::Printf(TEXT("%s refused: %s"), *VerbStr, *LockedWhy));
				return;
			}

			// undo: restore(target = before_text, expected = after_key); redo: restore(target = after_text, expected = before_key).
			TArray<TSharedPtr<FJsonValue>> LayerValues;
			for (const FRteLayerSnapshot& L : Layers)
			{
				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("path"), L.Path);
				Entry->SetStringField(TEXT("kind"), L.Kind);
				Entry->SetNumberField(TEXT("order"), L.Order);
				Entry->SetStringField(TEXT("target_text"), bToAfter ? L.AfterText : L.BeforeText);
				Entry->SetStringField(TEXT("expected_key"), bToAfter ? L.BeforeKey : L.AfterKey);
				LayerValues.Add(MakeShared<FJsonValueObject>(Entry));
			}

			TheatreGenAnim::Edit::RunOutsideTransaction([CapturedStagePath, CapturedShotId, CapturedLabel, Key, VerbStr, LayerValues](bool /*bWasDeferred*/)
			{
				UTheatreShots* Shot = nullptr;
				FString CurStagePath, CurShotId;
				if (!RteResolveCurrentShot(Shot, CurStagePath, CurShotId) || RteShotKey(CurStagePath, CurShotId) != Key)
				{
					RteInvalidateUndoHistory(Key, CapturedShotId, FString::Printf(TEXT("%s refused: the shot changed"), *VerbStr));
					return;
				}

				const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
				Kwargs->SetStringField(TEXT("stage_path"), CapturedStagePath);
				Kwargs->SetStringField(TEXT("shot"), CapturedShotId);
				Kwargs->SetArrayField(TEXT("layers"), LayerValues);

				check(GUndo == nullptr && !GIsTransacting);
				const double T0 = FPlatformTime::Seconds();
				TSharedPtr<FJsonValue> Result;
				FString PyError;
				const bool bOk = TheatreGenAnim::CallPython(TEXT("animlib.restore_blocking_layers"), Kwargs, Result, PyError);
				const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
				if (!bOk)
				{
					// Refused: an edit landed in between, or the restore would add a cycle / deadlock. Nothing was written.
					RteInvalidateUndoHistory(Key, CapturedShotId, FString::Printf(TEXT("%s refused: %s"), *VerbStr, *RteExtractRefusal(PyError)));
				}
				else
				{
					bool bChanged = false;
					if (const TSharedPtr<FJsonObject> Obj = RteAsObject(Result))
					{
						Obj->TryGetBoolField(TEXT("changed"), bChanged);
						const TArray<TSharedPtr<FJsonValue>>* Unsaved = nullptr;
						if (Obj->TryGetArrayField(TEXT("unsaved"), Unsaved) && Unsaved && Unsaved->Num() > 0)
						{
							FString Detail;
							for (const TSharedPtr<FJsonValue>& U : *Unsaved)
							{
								const TSharedPtr<FJsonObject> UO = RteAsObject(U);
								Detail += FString::Printf(TEXT("%s: %s\n"), *RteStr(UO, TEXT("path")), *RteStr(UO, TEXT("error")));
							}
							UE_LOG(LogTheatreRouteEdit, Error, TEXT("route edit %s of '%s': %d file(s) could not be saved: %s"), *VerbStr, *CapturedLabel, Unsaved->Num(), *Detail);
							RtePostNotification(FText::Format(LOCTEXT("RestorePartialSave", "Route edit {0} applied in memory, but a file could not be saved:\n{1}"),
								FText::FromString(VerbStr), FText::FromString(Detail)), /*bFailure*/ true, 12.f);
						}
					}
					UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit %s '%s' for %s: restore_blocking_layers changed=%s (%d layer(s), %.1f ms)"),
						*VerbStr, *CapturedLabel, *CapturedShotId, bChanged ? TEXT("True") : TEXT("False"), LayerValues.Num(), Ms);
				}

				// Refresh either way (the refusal paths also leave the projection stale).
				TheatreRoute::RefreshProjection(Shot);
				if (UTheatreRouteEditService* Service = UTheatreRouteEditService::Get())
				{
					Service->HandleRestored(Key);
				}
			});
		}
	};

	// ---------------------------------------------------------------------------------------------------------
	// parsing
	// ---------------------------------------------------------------------------------------------------------

	void RteParseBeat(const TSharedPtr<FJsonObject>& B, FTheatreRouteBeatView& Out)
	{
		Out.Name = RteStr(B, TEXT("name"));
		Out.Kind = RteStr(B, TEXT("kind"));
		Out.DurationSeconds = RteNum(B, TEXT("duration_seconds"));
		B->TryGetBoolField(TEXT("elastic"), Out.bElastic);
		B->TryGetBoolField(TEXT("until_shot_end"), Out.bUntilShotEnd);
		B->TryGetBoolField(TEXT("on_arrival"), Out.bOnArrival); // doc 103
		B->TryGetBoolField(TEXT("already_down"), Out.bAlreadyDown); // 2026-11-11 (absent on a view from an older theatre_py: false)
		Out.TurnDegrees = RteNum(B, TEXT("turn_degrees"));
		FVector Face;
		if (RteReadVec(B->TryGetField(TEXT("face_direction")), Face))
		{
			Out.FaceDirection = Face;
		}
		Out.Target = RteStr(B, TEXT("target"));
		Out.PlaceRef = RteStr(B, TEXT("place_ref"));
		if (const TOptional<double> Slot = RteNum(B, TEXT("place_slot")))
		{
			Out.PlaceSlot = static_cast<int32>(Slot.GetValue());
		}
		Out.MomentRef = RteStr(B, TEXT("moment_ref"));
		Out.Provider = RteStr(B, TEXT("provider"));
		Out.Variant = RteStr(B, TEXT("variant"));
		Out.DisabledReason = RteStr(B, TEXT("disabled_reason"));
		// Doc 95 C3: a paired beat's resolved tie / clip / problems, verbatim (TheatreBlockingPair::AuthoredOf reads it).
		const TSharedPtr<FJsonObject>* PairField = nullptr;
		if (B->TryGetObjectField(TEXT("pair"), PairField) && PairField && PairField->IsValid())
		{
			Out.PairJson = *PairField;
		}
	}

	void RteParseMark(const TSharedPtr<FJsonObject>& M, FTheatreRouteMarkView& Out)
	{
		Out.Name = RteStr(M, TEXT("name"));
		if (const TOptional<double> Index = RteNum(M, TEXT("index")))
		{
			Out.Index = static_cast<int32>(Index.GetValue());
		}
		Out.Kind = RteStr(M, TEXT("kind"));
		Out.bHasLocation = RteReadVec(M->TryGetField(TEXT("location")), Out.Location);
		Out.Gait = RteStr(M, TEXT("gait"));
		Out.TravelSeconds = RteNum(M, TEXT("travel_seconds"));
		Out.StartSeconds = RteNum(M, TEXT("start_seconds")); // doc 103: START only
		Out.LegPath = RteStr(M, TEXT("leg_path"));
		Out.EndBehavior = RteStr(M, TEXT("end_behavior"));
		Out.HoldSeconds = RteNum(M, TEXT("hold_seconds"));
		Out.PlaceRef = RteStr(M, TEXT("place_ref"));
		// Doc 93 K7: prop / camera fields (rt.mark_view; absent on older views = unauthored).
		Out.Ease = RteStr(M, TEXT("ease"));
		Out.Orient = RteStr(M, TEXT("orient"));
		{
			FVector FaceOffset; // [yaw, pitch, roll] degrees; absent / null on older views = no offset
			if (RteReadVec(M->TryGetField(TEXT("face_offset")), FaceOffset))
			{
				Out.FaceOffsetDeg = FaceOffset;
			}
		}
		Out.HeightMode = RteStr(M, TEXT("height_mode"));
		const TSharedPtr<FJsonObject>* AimField = nullptr;
		if (M->TryGetObjectField(TEXT("aim"), AimField) && AimField && AimField->IsValid())
		{
			const TSharedPtr<FJsonObject>& Aim = *AimField;
			Out.AimMode = RteStr(Aim, TEXT("mode"));
			Out.AimTarget = RteStr(Aim, TEXT("target"));
			Out.AimJoint = RteStr(Aim, TEXT("joint"));
			FVector V;
			if (RteReadVec(Aim->TryGetField(TEXT("point")), V))
			{
				Out.AimPoint = V;
			}
			if (RteReadVec(Aim->TryGetField(TEXT("direction")), V))
			{
				Out.AimDirection = V;
			}
			Out.AimYawDegrees = RteNum(Aim, TEXT("yaw_degrees"));
			Out.AimPitchDegrees = RteNum(Aim, TEXT("pitch_degrees"));
		}
		const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
		if (M->TryGetArrayField(TEXT("events"), Events) && Events)
		{
			Out.NumEvents = Events->Num();
			for (const TSharedPtr<FJsonValue>& EV : *Events)
			{
				if (const TSharedPtr<FJsonObject> E = RteAsObject(EV))
				{
					FTheatreRouteEventView Event;
					Event.Name = RteStr(E, TEXT("name"));
					Event.Kind = RteStr(E, TEXT("kind"));
					Event.ObstaclePath = RteStr(E, TEXT("obstacle_path"));
					Event.Provider = RteStr(E, TEXT("provider"));
					Event.Variant = RteStr(E, TEXT("variant"));
					bool bPinned = false;
					Event.bPinned = E->TryGetBoolField(TEXT("pinned"), bPinned) && bPinned;
					FVector Pin;
					if (RteReadVec(E->TryGetField(TEXT("cross_point")), Pin))
					{
						Event.CrossPoint = Pin;
					}
					if (RteReadVec(E->TryGetField(TEXT("cross_direction")), Pin))
					{
						Event.CrossDirection = Pin;
					}
					Out.Events.Add(MoveTemp(Event));
				}
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
		if (M->TryGetArrayField(TEXT("beats"), Beats) && Beats)
		{
			for (const TSharedPtr<FJsonValue>& BV : *Beats)
			{
				if (const TSharedPtr<FJsonObject> B = RteAsObject(BV))
				{
					FTheatreRouteBeatView Beat;
					RteParseBeat(B, Beat);
					Out.Beats.Add(MoveTemp(Beat));
				}
			}
		}
		// Doc 94: "Arrive with" (JSON null = none). get_route_take adds the resolved leader + problems; an edit's view has the three
		// stored fields only (the resolved names are carried over by RteCarrySyncAuthored).
		const TSharedPtr<FJsonObject>* SyncField = nullptr;
		if (M->TryGetObjectField(TEXT("sync"), SyncField) && SyncField && SyncField->IsValid())
		{
			const TSharedPtr<FJsonObject>& S = *SyncField;
			Out.Sync.bSet = true;
			Out.Sync.LeaderTakeId = RteStr(S, TEXT("leader_take_id"));
			Out.Sync.LeaderMark = RteStr(S, TEXT("leader_mark"));
			Out.Sync.OffsetSeconds = RteNum(S, TEXT("offset_seconds")).Get(0.0);
			Out.Sync.LeaderCharacter = RteStr(S, TEXT("leader_character"));
			Out.Sync.LeaderTakePath = RteStr(S, TEXT("leader_take_path"));
			const TArray<TSharedPtr<FJsonValue>>* Problems = nullptr;
			if (S->TryGetArrayField(TEXT("problems"), Problems) && Problems)
			{
				for (const TSharedPtr<FJsonValue>& PV : *Problems)
				{
					const TSharedPtr<FJsonObject> P = RteAsObject(PV);
					const FString Detail = RteStr(P, TEXT("detail"));
					Out.Sync.Problems.Add(Detail.IsEmpty() ? RteStr(P, TEXT("code")) : Detail);
				}
			}
		}
		Out.DepartDelaySeconds = RteNum(M, TEXT("depart_delay_seconds")); // doc 129: only when stored (absent / null = unset)
		const TArray<TSharedPtr<FJsonValue>>* Followers = nullptr;
		if (M->TryGetArrayField(TEXT("followed_by"), Followers) && Followers)
		{
			for (const TSharedPtr<FJsonValue>& FV : *Followers)
			{
				if (const TSharedPtr<FJsonObject> F = RteAsObject(FV))
				{
					FTheatreRouteFollowerView Follower;
					Follower.Character = RteStr(F, TEXT("character"));
					Follower.TakePath = RteStr(F, TEXT("take_path"));
					Follower.DisplayName = RteStr(F, TEXT("display_name"));
					Follower.FollowerMark = RteStr(F, TEXT("follower_mark"));
					Out.FollowedBy.Add(MoveTemp(Follower));
				}
			}
		}
	}

	/** Doc 94: an edit's returned view carries a sync's three stored fields only and no followed_by. Keep the resolved half (leader
	 *  name / take path / problems, the leader-side notes) from the previous view while it still describes the same link; the next
	 *  get_route_take (the projection refresh after every edit) replaces it. */
	void RteCarrySyncAuthored(const FTheatreRouteTakeView& Old, FTheatreRouteTakeView& New)
	{
		if (New.bSyncResolved || !Old.bValid || Old.TakePath != New.TakePath)
		{
			return;
		}
		for (FTheatreRouteMarkView& Mark : New.Marks)
		{
			const FTheatreRouteMarkView* OldMark = Old.FindMark(Mark.Name);
			if (!OldMark)
			{
				continue;
			}
			Mark.FollowedBy = OldMark->FollowedBy;
			if (Mark.Sync.bSet && OldMark->Sync.bSet && OldMark->Sync.LeaderTakeId == Mark.Sync.LeaderTakeId)
			{
				Mark.Sync.LeaderCharacter = OldMark->Sync.LeaderCharacter;
				Mark.Sync.LeaderTakePath = OldMark->Sync.LeaderTakePath;
				if (OldMark->Sync.LeaderMark == Mark.Sync.LeaderMark)
				{
					Mark.Sync.Problems = OldMark->Sync.Problems;
				}
			}
		}
	}

	FString RteLeafName(const FString& PrimPath)
	{
		FString Leaf;
		return PrimPath.Split(TEXT("/"), nullptr, &Leaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? Leaf : PrimPath;
	}

	/** Who the view's take follows (a prop's leader, a camera's vehicle); empty = it does not follow. */
	FString RteFollowedName(const FTheatreRouteTakeView& V)
	{
		if (!V.bValid)
		{
			return FString();
		}
		if (V.Body == TEXT("prop") && V.Follows.Num() > 0)
		{
			return V.Follows[0].LeaderName.IsEmpty() ? RteLeafName(V.Follows[0].Leader) : V.Follows[0].LeaderName;
		}
		if (V.Body == TEXT("camera") && V.CameraFollow.bSet)
		{
			return V.CameraFollow.Vehicle.IsEmpty() ? FString(TEXT("its vehicle")) : RteLeafName(V.CameraFollow.Vehicle);
		}
		return FString();
	}

	/** Doc 102: an atomic other than the follow ones returns no `follow`. Its fields change only through the follow atomics (which
	 *  report it), so carry them; the vehicle IS the START's aim target, so it is read from the new view (empty when the START no longer
	 *  aims at a prim). The next get_route_take replaces it. */
	void RteCarryCameraFollow(const FTheatreRouteTakeView& Old, FTheatreRouteTakeView& New)
	{
		if (New.bCameraFollowReported || !Old.bValid || Old.TakePath != New.TakePath || !Old.CameraFollow.bSet)
		{
			return;
		}
		New.CameraFollow = Old.CameraFollow;
		const FTheatreRouteMarkView* Start = New.Marks.Num() > 0 ? &New.Marks[0] : nullptr;
		New.CameraFollow.Vehicle = (Start && Start->AimMode == TEXT("target") && Start->AimTarget.StartsWith(TEXT("/"))) ? Start->AimTarget : FString();
	}

	/** 2026-11-19: an edit's view has no `arms` and no problems: keep the previous Arms and the problems of items that still exist,
	 *  unchanged in kind, until the refresh read replaces them. */
	void RteCarryArms(const FTheatreRouteTakeView& Old, FTheatreRouteTakeView& New)
	{
		if (New.bArmsReported || !Old.bValid || Old.TakePath != New.TakePath)
		{
			return;
		}
		New.Arms = Old.Arms;
		New.bArmsReported = Old.bArmsReported;
		for (FTheatreRouteUpperItemView& Item : New.Upper)
		{
			if (const FTheatreRouteUpperItemView* Prev = Old.Upper.FindByPredicate([&Item](const FTheatreRouteUpperItemView& I) { return I.Name == Item.Name; }))
			{
				Item.Problems = Prev->Problems;
				Item.bProblemsAmberOnly = Prev->bProblemsAmberOnly;
			}
		}
	}

	/** get_route_take / every route atomic's return value (rt.take_view). */
	bool RteParseTakeView(const TSharedPtr<FJsonObject>& Root, FTheatreRouteTakeView& Out)
	{
		Out = FTheatreRouteTakeView();
		if (!Root.IsValid())
		{
			return false;
		}
		Out.TakePath = RteStr(Root, TEXT("take_path"));
		Out.DisplayName = RteStr(Root, TEXT("display_name"));
		Out.PrimPath = RteStr(Root, TEXT("prim_path"));
		Out.Body = RteStr(Root, TEXT("body"));
	Out.InvalidReason = RteStr(Root, TEXT("invalid_reason")); // JSON null reads as empty
		Out.NextSerial = static_cast<int32>(RteNum(Root, TEXT("next_serial")).Get(0.0));
		Out.bSyncResolved = Root->HasField(TEXT("followed_by")); // doc 94: only get_route_take resolves the links
		// Doc 99 H6: a prop take's hold (rt.take_view `holds`, every route atomic returns it - no carry-over needed).
		const TArray<TSharedPtr<FJsonValue>>* Holds = nullptr;
		if (Root->TryGetArrayField(TEXT("holds"), Holds) && Holds)
		{
			for (const TSharedPtr<FJsonValue>& HV : *Holds)
			{
				const TSharedPtr<FJsonObject> H = RteAsObject(HV);
				if (!H.IsValid())
				{
					continue;
				}
				FTheatreRouteHoldView Hold;
				Hold.Name = RteStr(H, TEXT("name"));
				Hold.Holder = RteStr(H, TEXT("holder"));
				Hold.HolderName = RteStr(H, TEXT("holder_name"));
				Hold.Joint = RteStr(H, TEXT("joint"));
				H->TryGetBoolField(TEXT("grip_is_identity"), Hold.bGripIsIdentity);
				Hold.Weapon = RteStr(H, TEXT("weapon"));
				Hold.WeaponFromProp = RteStr(H, TEXT("weapon_from_prop"));
				Hold.WeaponResolved = RteStr(H, TEXT("weapon_resolved"));
				const TSharedPtr<FJsonObject>* GripField = nullptr;
				if (H->TryGetObjectField(TEXT("grip"), GripField) && GripField && GripField->IsValid())
				{
					FVector V;
					if (RteReadVec((*GripField)->TryGetField(TEXT("location")), V))
					{
						Hold.GripLocation = V;
					}
					RteReadVec((*GripField)->TryGetField(TEXT("forward")), Hold.GripForward);
					RteReadVec((*GripField)->TryGetField(TEXT("right")), Hold.GripRight);
					RteReadVec((*GripField)->TryGetField(TEXT("up")), Hold.GripUp);
				}
				const TArray<TSharedPtr<FJsonValue>>* Problems = nullptr;
				if (H->TryGetArrayField(TEXT("problems"), Problems) && Problems)
				{
					for (const TSharedPtr<FJsonValue>& PV : *Problems)
					{
						const TSharedPtr<FJsonObject> P = RteAsObject(PV);
						const FString Detail = P.IsValid() ? RteStr(P, TEXT("detail")) : FString();
						if (!Detail.IsEmpty())
						{
							Hold.Problems.Add(Detail);
						}
					}
				}
				Out.Holds.Add(MoveTemp(Hold));
			}
		}
		// Doc 101: a prop take's convoy follow (rt.take_view `follows`, every route atomic returns it - no carry-over needed).
		const TArray<TSharedPtr<FJsonValue>>* Follows = nullptr;
		if (Root->TryGetArrayField(TEXT("follows"), Follows) && Follows)
		{
			for (const TSharedPtr<FJsonValue>& FV : *Follows)
			{
				const TSharedPtr<FJsonObject> F = RteAsObject(FV);
				if (!F.IsValid())
				{
					continue;
				}
				FTheatreRoutePropFollowView Follow;
				Follow.Name = RteStr(F, TEXT("name"));
				Follow.Leader = RteStr(F, TEXT("leader"));
				Follow.LeaderName = RteStr(F, TEXT("leader_name"));
				Follow.Mode = RteStr(F, TEXT("mode"));
				Follow.SpacingCm = RteNum(F, TEXT("spacing_cm"));       // JSON null reads as unset
				Follow.DelaySeconds = RteNum(F, TEXT("delay_seconds"));
				Follow.LateralCm = RteNum(F, TEXT("lateral_cm")).Get(0.0);
				const TArray<TSharedPtr<FJsonValue>>* Problems = nullptr;
				if (F->TryGetArrayField(TEXT("problems"), Problems) && Problems)
				{
					for (const TSharedPtr<FJsonValue>& PV : *Problems)
					{
						const TSharedPtr<FJsonObject> P = RteAsObject(PV);
						const FString Detail = P.IsValid() ? RteStr(P, TEXT("detail")) : FString();
						if (!Detail.IsEmpty())
						{
							Follow.Problems.Add(Detail);
						}
					}
				}
				Out.Follows.Add(MoveTemp(Follow));
			}
		}
		// Doc 108: a character take's upper-body items (rt.take_view `upper`, every route atomic returns it).
		const TArray<TSharedPtr<FJsonValue>>* UpperItems = nullptr;
		if (Root->TryGetArrayField(TEXT("upper"), UpperItems) && UpperItems)
		{
			for (const TSharedPtr<FJsonValue>& UV : *UpperItems)
			{
				const TSharedPtr<FJsonObject> U = RteAsObject(UV);
				if (!U.IsValid())
				{
					continue;
				}
				FTheatreRouteUpperItemView Item;
				Item.Name = RteStr(U, TEXT("name"));
				Item.Kind = RteStr(U, TEXT("kind"));
				Item.AnchorMark = RteStr(U, TEXT("anchor_mark"));
				Item.Anchor = RteStr(U, TEXT("anchor"));
				Item.OffsetSeconds = RteNum(U, TEXT("offset_seconds")).Get(0.0);
				Item.DurationSeconds = RteNum(U, TEXT("duration_seconds")); // null = unset
				Item.Stance = RteStr(U, TEXT("stance"));
				Item.AimTarget = RteStr(U, TEXT("aim_target"));
				Item.Clip = RteStr(U, TEXT("clip"));
				U->TryGetBoolField(TEXT("loop"), Item.bLoop);
				Item.Gesture = RteStr(U, TEXT("gesture"));
				Item.Hand = RteStr(U, TEXT("hand"));
				Out.Upper.Add(MoveTemp(Item));
			}
		}
		// 2026-11-19: get_route_take's `arms` + the UPPER_* rows of its take-level `problems` (keyed by `item`). Edits' views carry
		// neither: ApplyTakeView carries them over (RteCarryArms) until the refresh read.
		const TSharedPtr<FJsonObject>* ArmsField = nullptr;
		if (Root->TryGetObjectField(TEXT("arms"), ArmsField) && ArmsField && ArmsField->IsValid())
		{
			const TSharedPtr<FJsonObject>& A = *ArmsField;
			Out.bArmsReported = true;
			Out.Arms.Weapon = RteStr(A, TEXT("weapon"));
			Out.Arms.Prop = RteStr(A, TEXT("prop"));
			Out.Arms.Hand = RteStr(A, TEXT("hand"));
			const auto ReadStrings = [&A](const TCHAR* Field, TArray<FString>& OutList)
			{
				const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
				if (A->TryGetArrayField(Field, List) && List)
				{
					for (const TSharedPtr<FJsonValue>& SV : *List)
					{
						FString S;
						if (SV.IsValid() && SV->TryGetString(S) && !S.IsEmpty())
						{
							OutList.Add(S);
						}
					}
				}
			};
			ReadStrings(TEXT("in_hand"), Out.Arms.InHand);
			ReadStrings(TEXT("stances"), Out.Arms.Stances);
			ReadStrings(TEXT("actions"), Out.Arms.Actions);
			const TArray<TSharedPtr<FJsonValue>>* TakeProblems = nullptr;
			if (Root->TryGetArrayField(TEXT("problems"), TakeProblems) && TakeProblems)
			{
				for (const TSharedPtr<FJsonValue>& PV : *TakeProblems)
				{
					const TSharedPtr<FJsonObject> P = RteAsObject(PV);
					const FString ItemName = P.IsValid() ? RteStr(P, TEXT("item")) : FString();
					if (ItemName.IsEmpty())
					{
						continue;
					}
					if (FTheatreRouteUpperItemView* Item = Out.Upper.FindByPredicate([&ItemName](const FTheatreRouteUpperItemView& I) { return I.Name == ItemName; }))
					{
						const FString Detail = RteStr(P, TEXT("detail"));
						Item->Problems.Add(Detail.IsEmpty() ? RteStr(P, TEXT("code")) : Detail);
						Item->bProblemsAmberOnly &= RteStr(P, TEXT("severity")) == TEXT("amber");
					}
				}
			}
		}
		// Doc 102: a camera take's follow - get_route_take and the follow atomics carry `follow` (null = none); other atomics do not
		// (ApplyTakeView carries it over then).
		Out.bCameraFollowReported = Root->HasField(TEXT("follow"));
		const TSharedPtr<FJsonObject>* CamFollowField = nullptr;
		if (Root->TryGetObjectField(TEXT("follow"), CamFollowField) && CamFollowField && CamFollowField->IsValid())
		{
			const TSharedPtr<FJsonObject>& CF = *CamFollowField;
			const auto ReadFru = [](const TSharedPtr<FJsonObject>& Obj, FVector& OutVec)
			{
				// {"forward", "right", "up"} cm -> X / Y / Z (the vehicle frame's own axes, never world)
				OutVec = FVector(RteNum(Obj, TEXT("forward")).Get(0.0), RteNum(Obj, TEXT("right")).Get(0.0), RteNum(Obj, TEXT("up")).Get(0.0));
			};
			Out.CameraFollow.bSet = true;
			Out.CameraFollow.Vehicle = RteStr(CF, TEXT("vehicle"));
			const TSharedPtr<FJsonObject>* OffsetField = nullptr;
			if (CF->TryGetObjectField(TEXT("offset"), OffsetField) && OffsetField && OffsetField->IsValid())
			{
				ReadFru(*OffsetField, Out.CameraFollow.Offset);
			}
			const TSharedPtr<FJsonObject>* AimField = nullptr;
			if (CF->TryGetObjectField(TEXT("aim_offset"), AimField) && AimField && AimField->IsValid())
			{
				ReadFru(*AimField, Out.CameraFollow.AimOffset);
			}
			Out.CameraFollow.LagSeconds = RteNum(CF, TEXT("lag_seconds")).Get(0.0);
			Out.CameraFollow.Frame = RteStr(CF, TEXT("frame"));
		}
		// 2026-11-04: rt.take_view carries a camera's `clearance_cm` and a prop's `bank` on every route atomic's return (no carry-over).
		Out.CameraClearanceCm = RteNum(Root, TEXT("clearance_cm")); // absent / null = unset (not a camera take)
		const TSharedPtr<FJsonObject>* BankField = nullptr;
		if (Root->TryGetObjectField(TEXT("bank"), BankField) && BankField && BankField->IsValid())
		{
			Out.BankStrength = RteNum(*BankField, TEXT("strength")).Get(0.0);
			Out.BankMaxDeg = RteNum(*BankField, TEXT("max_deg")).Get(45.0);
		}
		// Doc 129: the take's stored looseness (absent = none).
		const TSharedPtr<FJsonObject>* LooseField = nullptr;
		if (Root->TryGetObjectField(TEXT("loose"), LooseField) && LooseField && LooseField->IsValid())
		{
			Out.Loose.bSet = true;
			Out.Loose.PacePercent = RteNum(*LooseField, TEXT("pace_percent"));
			Out.Loose.CapSeconds = RteNum(*LooseField, TEXT("cap_seconds")).Get(0.0);
			const TSharedPtr<FJsonObject>* DelaysField = nullptr;
			if ((*LooseField)->TryGetObjectField(TEXT("depart_delays"), DelaysField) && DelaysField && DelaysField->IsValid())
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*DelaysField)->Values)
				{
					double Seconds = 0.0;
					if (Pair.Value.IsValid() && Pair.Value->TryGetNumber(Seconds))
					{
						Out.Loose.DepartDelays.Add(Pair.Key, Seconds);
					}
				}
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
		if (Out.TakePath.IsEmpty() || !Root->TryGetArrayField(TEXT("marks"), Marks) || !Marks)
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& MV : *Marks)
		{
			if (const TSharedPtr<FJsonObject> M = RteAsObject(MV))
			{
				FTheatreRouteMarkView Mark;
				RteParseMark(M, Mark);
				Out.Marks.Add(MoveTemp(Mark));
			}
		}
		Out.bValid = true;
		return true;
	}

	/** marks[].traversal of the solve preview (TheatreRouteTraversal::MarkTraversalToJson). JSON null reads as empty / unset. */
	void RteParseTraversalPreview(const TSharedPtr<FJsonObject>& Traversal, FTheatreRouteTraversalPreview& Out)
	{
		Out = FTheatreRouteTraversalPreview();
		if (!Traversal.IsValid())
		{
			return;
		}
		Out.bPresent = true;
		Out.Source = RteStr(Traversal, TEXT("source"));
		Out.Kind = RteStr(Traversal, TEXT("kind"));
		Out.ClassName = RteStr(Traversal, TEXT("class"));
		Out.ObstaclePath = RteStr(Traversal, TEXT("obstacle_path"));
		Out.RiseCm = RteNum(Traversal, TEXT("rise_cm"));
		Traversal->TryGetBoolField(TEXT("used"), Out.bUsed);
		Out.IgnoredCode = RteStr(Traversal, TEXT("code"));
		Out.IgnoredReason = RteStr(Traversal, TEXT("reason"));
		const TSharedPtr<FJsonObject>* DetectionField = nullptr;
		if (Traversal->TryGetObjectField(TEXT("detection"), DetectionField) && DetectionField && DetectionField->IsValid())
		{
			const TSharedPtr<FJsonObject>& Detection = *DetectionField;
			Detection->TryGetBoolField(TEXT("needed"), Out.bDetectedClimb);
			const TArray<TSharedPtr<FJsonValue>>* Warnings = nullptr;
			if (Detection->TryGetArrayField(TEXT("warnings"), Warnings) && Warnings)
			{
				for (const TSharedPtr<FJsonValue>& W : *Warnings)
				{
					Out.Warnings.Add(W->AsString());
				}
			}
		}
		const TSharedPtr<FJsonObject>* SuggestionField = nullptr;
		if (Traversal->TryGetObjectField(TEXT("suggestion"), SuggestionField) && SuggestionField && SuggestionField->IsValid())
		{
			Out.bSuggested = true;
			Out.SuggestionObstaclePath = RteStr(*SuggestionField, TEXT("obstacle_path"));
			Out.SuggestionDetourCm = RteNum(*SuggestionField, TEXT("detour_cm"));
		}
		// Doc 91: the jump / drop on the leg into this mark (TheatreRouteTraversal JumpToJson).
		const TSharedPtr<FJsonObject>* JumpField = nullptr;
		if (Traversal->TryGetObjectField(TEXT("jump"), JumpField) && JumpField && JumpField->IsValid())
		{
			const TSharedPtr<FJsonObject>& Jump = *JumpField;
			Out.bJump = true;
			Out.JumpClass = RteStr(Jump, TEXT("class"));
			Out.JumpGapCm = RteNum(Jump, TEXT("gap_cm"));
			Out.JumpDropCm = RteNum(Jump, TEXT("drop_cm"));
			Out.JumpApexCm = RteNum(Jump, TEXT("apex_cm"));
			FVector V;
			if (RteReadVec(Jump->TryGetField(TEXT("take_off")), V))
			{
				Out.JumpTakeOff = V;
			}
			if (RteReadVec(Jump->TryGetField(TEXT("landing")), V))
			{
				Out.JumpLanding = V;
			}
			const TArray<TSharedPtr<FJsonValue>>* Arc = nullptr;
			if (Jump->TryGetArrayField(TEXT("arc"), Arc) && Arc)
			{
				for (const TSharedPtr<FJsonValue>& P : *Arc)
				{
					if (RteReadVec(P, V))
					{
						Out.JumpArc.Add(V);
					}
				}
			}
			// Doc 94 S7: a jump whose landing IS the mark's arrival (landing_past_mark_cm is along the jump; the off-mark distance needs
			// the authored mark's location, so the merge fills LandingOffMarkCm).
			Jump->TryGetBoolField(TEXT("landing_is_arrival"), Out.bLandingIsArrival);
			Out.LandingPastMarkCm = RteNum(Jump, TEXT("landing_past_mark_cm"));
			const TArray<TSharedPtr<FJsonValue>>* JumpWarnings = nullptr;
			if (Jump->TryGetArrayField(TEXT("warnings"), JumpWarnings) && JumpWarnings)
			{
				for (const TSharedPtr<FJsonValue>& W : *JumpWarnings)
				{
					Out.JumpWarnings.Add(W->AsString());
				}
			}
		}
		Traversal->TryGetBoolField(TEXT("straight_on_top"), Out.bStraightOnTop);
		// Doc 94 S7: a used mantle / climb's arrival (marks[].traversal.arrival; JSON null when it is not one).
		const TSharedPtr<FJsonObject>* ArrivalField = nullptr;
		if (Traversal->TryGetObjectField(TEXT("arrival"), ArrivalField) && ArrivalField && ArrivalField->IsValid())
		{
			(*ArrivalField)->TryGetBoolField(TEXT("at_landing"), Out.bLandingIsArrival);
			Out.LandingPastMarkCm = RteNum(*ArrivalField, TEXT("landing_past_mark_cm"));
			Out.LandingOffMarkCm = RteNum(*ArrivalField, TEXT("landing_off_mark_cm"));
		}
	}

	/** Everything the tray draws from the traversal previews, as one string: a preview that changes it asks for a rebuild (the card's
	 *  pill and lines are built, not bound), one that does not leaves the tab alone. */
	FString RteTraversalSignature(const FTheatreRouteTakeView& V)
	{
		FString Sig;
		for (const FTheatreRouteMarkView& M : V.Marks)
		{
			const FTheatreRouteTraversalPreview& T = M.Traversal;
			const int32 RiseCm = T.RiseCm.IsSet() ? FMath::RoundToInt(T.RiseCm.GetValue()) : -1;
			const int32 DetourCm = T.SuggestionDetourCm.IsSet() ? FMath::RoundToInt(T.SuggestionDetourCm.GetValue()) : -1;
			Sig += FString::Printf(TEXT("%s|%d|%s|%s|%s|%s|%d|%s|%s|%d|%d|%s|%d|%s|%d"), *M.Name, T.bPresent ? 1 : 0, *T.Source, *T.Kind, *T.ClassName,
				*T.ObstaclePath, T.bUsed ? 1 : 0, *T.IgnoredCode, *T.IgnoredReason, T.bDetectedClimb ? 1 : 0, RiseCm,
				*FString::Join(T.Warnings, TEXT(";")), T.bSuggested ? 1 : 0, *T.SuggestionObstaclePath, DetourCm);
			// Doc 91: what the "Leave by" pill and its lines show.
			Sig += FString::Printf(TEXT("|%d|%s|%d|%d|%d|%s|%d|%s\n"), T.bJump ? 1 : 0, *T.JumpClass,
				T.JumpGapCm.IsSet() ? FMath::RoundToInt32(T.JumpGapCm.GetValue()) : -1, T.JumpDropCm.IsSet() ? FMath::RoundToInt32(T.JumpDropCm.GetValue()) : -1,
				T.JumpApexCm.IsSet() ? FMath::RoundToInt32(T.JumpApexCm.GetValue()) : -1, *FString::Join(T.JumpWarnings, TEXT(";")), T.bStraightOnTop ? 1 : 0,
				*T.LandingNote); // doc 94 S7: the amber "lands N m past" line is built into the card
			// Doc 94 S4: the "Arrive with" status line (whether the tray builds or binds it, a changed status asks for a rebuild).
			Sig += FString::Printf(TEXT("|%s|%s\n"), *M.Sync.Status, *M.Sync.Message);
		}
		return Sig;
	}

	/** Doc 94: the preview half of a mark's "Arrive with" (FTheatreRouteSyncView's fields below "preview"). */
	void RteCopySyncPreview(const FTheatreRouteSyncView& From, FTheatreRouteSyncView& To)
	{
		To.bHasPreview = From.bHasPreview;
		To.Status = From.Status;
		To.RetimeStatus = From.RetimeStatus;
		To.Message = From.Message;
		To.TargetSeconds = From.TargetSeconds;
		To.Basis = From.Basis;
		To.LateSeconds = From.LateSeconds;
		To.EarlySeconds = From.EarlySeconds;
		To.bLoose = From.bLoose;
		To.LooseNaturalSeconds = From.LooseNaturalSeconds;
		To.LooseAllowanceSeconds = From.LooseAllowanceSeconds;
		To.bLooseCapped = From.bLooseCapped;
		To.LooseCapSeconds = From.LooseCapSeconds;
	}

	void RteClearSyncPreview(FTheatreRouteSyncView& Sync)
	{
		RteCopySyncPreview(FTheatreRouteSyncView(), Sync);
	}

	/** Doc 94: the solve preview's marks[].sync (TheatreRouteSyncPreview::OutcomeToJson). JSON null reads as empty / unset. */
	void RteParseSyncPreview(const TSharedPtr<FJsonObject>& S, FTheatreRouteSyncView& Out)
	{
		RteClearSyncPreview(Out);
		if (!S.IsValid())
		{
			return;
		}
		Out.bHasPreview = true;
		Out.Status = RteStr(S, TEXT("status"));
		Out.RetimeStatus = RteStr(S, TEXT("retime_status"));
		Out.Message = RteStr(S, TEXT("message"));
		Out.TargetSeconds = RteNum(S, TEXT("target_seconds"));
		Out.Basis = RteStr(S, TEXT("basis"));
		Out.LateSeconds = RteNum(S, TEXT("late_seconds")).Get(0.0);
		Out.EarlySeconds = RteNum(S, TEXT("early_seconds")).Get(0.0);
		// Doc 129: loose_* only on a loosened follower; read defensively (absent / null = not loose).
		Out.LooseNaturalSeconds = RteNum(S, TEXT("loose_natural_seconds"));
		Out.LooseAllowanceSeconds = RteNum(S, TEXT("loose_allowance_seconds"));
		Out.LooseCapSeconds = RteNum(S, TEXT("loose_cap_seconds"));
		S->TryGetBoolField(TEXT("loose_capped"), Out.bLooseCapped);
		Out.bLoose = Out.LooseNaturalSeconds.IsSet() || Out.LooseAllowanceSeconds.IsSet() || Out.LooseCapSeconds.IsSet() || Out.bLooseCapped;
		// The preview names the leader too (useful when the view came from an edit and carried nothing resolved).
		if (Out.LeaderCharacter.IsEmpty())
		{
			Out.LeaderCharacter = RteStr(S, TEXT("leader_character"));
		}
		if (Out.LeaderTakePath.IsEmpty())
		{
			Out.LeaderTakePath = RteStr(S, TEXT("leader_take_path"));
		}
	}

	/** A fresh view has no prediction; carry the old one over BY NAME (marked stale) so the tab does not blank between an edit
	 *  and the debounced re-solve. */
	void RteCarryPreview(const FTheatreRouteTakeView& Old, FTheatreRouteTakeView& New)
	{
		if (!Old.bValid || Old.TakePath != New.TakePath || !Old.bHasPreview)
		{
			return;
		}
		New.bHasPreview = Old.bHasPreview;
		New.bPreviewOk = Old.bPreviewOk;
		New.PreviewMessage = Old.PreviewMessage;
		New.PredictedTotalSeconds = Old.PredictedTotalSeconds;
		New.Polyline = Old.Polyline;
		New.KinematicNotes = Old.KinematicNotes;
		New.bPreviewStale = true;
		for (FTheatreRouteMarkView& Mark : New.Marks)
		{
			const FTheatreRouteMarkView* OldMark = Old.FindMark(Mark.Name);
			if (!OldMark)
			{
				continue;
			}
			Mark.ArriveSeconds = OldMark->ArriveSeconds;
			Mark.LeaveSeconds = OldMark->LeaveSeconds;
			Mark.ArriveCaveats = OldMark->ArriveCaveats;
			Mark.LegResolvedGait = OldMark->LegResolvedGait;
			Mark.bLegGaitCarried = OldMark->bLegGaitCarried;
			Mark.LegSeconds = OldMark->LegSeconds;
			Mark.LegSource = OldMark->LegSource;
			Mark.bLegInfeasible = OldMark->bLegInfeasible;
			Mark.Traversal = OldMark->Traversal;
			Mark.Traversal.bSuggested = false; // an edit may have just accepted it: never offered again from a stale preview
			// Doc 100 G5: the terrain under a ground mark is only known where it was probed - carried while the mark has not moved
			// sideways (a height-only change never moves a ground mark's ring), else dropped until the re-preview lands.
			if (OldMark->bHasLocation && Mark.bHasLocation && FVector::Dist2D(OldMark->Location, Mark.Location) <= 0.01)
			{
				Mark.PreviewGroundZ = OldMark->PreviewGroundZ;
			}
			if (Mark.Sync.bSet && OldMark->Sync.bSet && OldMark->Sync.bHasPreview)
			{
				RteCopySyncPreview(OldMark->Sync, Mark.Sync); // doc 94: the status line stays (stale) until the re-solve
			}
			for (FTheatreRouteBeatView& Beat : Mark.Beats)
			{
				const FTheatreRouteBeatView* OldBeat = OldMark->Beats.FindByPredicate([&Beat](const FTheatreRouteBeatView& B) { return B.Name == Beat.Name; });
				if (OldBeat)
				{
					Beat.Status = OldBeat->Status;
					Beat.StatusReason = OldBeat->StatusReason;
					Beat.OffsetSeconds = OldBeat->OffsetSeconds;
					Beat.PreviewDurationSeconds = OldBeat->PreviewDurationSeconds;
					Beat.bPreviewAfterGetUp = OldBeat->bPreviewAfterGetUp;
					Beat.PreviewApproxOffsetSeconds = OldBeat->PreviewApproxOffsetSeconds;
					Beat.PreviewPairJson = OldBeat->PreviewPairJson;
				}
			}
		}
	}

	void RteClearPreview(FTheatreRouteTakeView& V)
	{
		V.bHasPreview = false;
		V.bPreviewOk = false;
		V.bPreviewStale = false;
		V.PredictedTotalSeconds = 0.0;
		V.Polyline.Reset();
		V.KinematicNotes.Reset();
		for (FTheatreRouteMarkView& Mark : V.Marks)
		{
			Mark.ArriveSeconds.Reset();
			Mark.LeaveSeconds.Reset();
			Mark.ArriveCaveats.Reset();
			Mark.LegResolvedGait.Reset();
			Mark.bLegGaitCarried = false;
			Mark.LegSeconds.Reset();
			Mark.LegSource.Reset();
			Mark.bLegInfeasible = false;
			Mark.Traversal = FTheatreRouteTraversalPreview();
			Mark.PreviewGroundZ.Reset();
			RteClearSyncPreview(Mark.Sync);
			for (FTheatreRouteBeatView& Beat : Mark.Beats)
			{
				Beat.Status.Reset();
				Beat.StatusReason.Reset();
				Beat.OffsetSeconds.Reset();
				Beat.PreviewDurationSeconds.Reset();
				Beat.bPreviewAfterGetUp = false;
				Beat.PreviewApproxOffsetSeconds.Reset();
				Beat.PreviewPairJson.Reset();
			}
		}
	}

	FString RteLastSegment(const FString& Path)
	{
		FString Head, Tail;
		return Path.Split(TEXT("/"), &Head, &Tail, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? Tail : Path;
	}

	int32 RteCountBeats(const FTheatreRouteTakeView& V)
	{
		int32 N = 0;
		for (const FTheatreRouteMarkView& M : V.Marks)
		{
			N += M.Beats.Num();
		}
		return N;
	}

	// ---------------------------------------------------------------------------------------------------------
	// traversal marks: the crossing's inputs from the view + the stage (doc 89 lead ruling 2026-10-13, storage option 1)
	// ---------------------------------------------------------------------------------------------------------

	/** Not a TheatreRouteCrossing code: the tray could not run the crossing at all (Reason says why). */
	const TCHAR* const RteCodeNotEvaluated = TheatreRouteTraversal::Codes::NotEvaluated;

	// Doc 89a X4: the agent radius, the obstacle box and the stage ground are TheatreRouteTraversal's - ONE reader shared by this tray,
	// the solve preview and the Route bake. These names stay as the tray's local spelling of the shared functions.
	double RteAgentRadiusCm()
	{
		return TheatreRouteTraversal::ReadAgentRadiusCm();
	}

	/**
	 * The obstacle's oriented box from what the stage generated for it NOW: the union of the bounds of every primitive under the
	 * prim's generated component, measured in that component's own rotation (unit scale; the scale lands in the half extents). The
	 * crossing itself refuses a tilted box. Refused when the stage folded the prim into a parent (its bounds would include siblings).
	 */
	bool RteObstacleBox(const AUsdStageActor& StageActor, const FString& ObstaclePath, TheatreRouteCrossing::FObstacleBox& OutBox, FString& OutError)
	{
		return TheatreRouteTraversal::ReadObstacleBox(StageActor, ObstaclePath, OutBox, OutError);
	}

	/** The stage ground under a point: TheatreGround::TraceStageGround (the single "stage ground" definition), straight down through
	 *  the obstacle's whole height and well below it. Complex traces, static + dynamic objects - the baker's own parameters. */
	TheatreRouteCrossing::FGroundQuery RteGroundQuery(UWorld* World, double FromZ, double ToZ)
	{
		return TheatreRouteTraversal::MakeStageGroundQuery(World, FromZ, ToZ);
	}

	// ---- the obstacle pick: ground / building scale, and the auto-find (fix 1, 2026-10-13) --------------------------------------
	// The lead's run (TheatreEditor.log 2026-10-13 10:26:14): the pick click landed on a canal ground slab, and "Pass by: hurdle over
	// canal_block__s6_1" was written for a mark standing ON TOP of /world/sc_02/prp/dirtester_1 -> INVALID MARK_NOT_OVER_OBSTACLE.

	/** TWO-WAY DEFAULT. An obstacle whose SMALLER horizontal side is longer than this is ground / building scale: no vault or mantle
	 *  crosses 10 m of it. The smaller side, NOT "any side" (the brief's example): a long garden wall (20 m x 30 cm) is the canonical
	 *  vault obstacle and must stay pickable; a slab or a building is long both ways. */
	constexpr double RteMaxObstacleFootprintCm = 1000.0;
	/** TWO-WAY DEFAULT. An obstacle whose top is no more than this above the stage ground in front of it is the ground itself (a slab
	 *  tiled level with its neighbours; 5 cm absorbs tiling seams, far below any traversal clip's height). */
	constexpr double RteMinObstacleRiseCm = 5.0;
	/** Auto-find, down probe: from this far above the mark (a Pass by / Arrive by mark stands ON the obstacle's top) ... */
	constexpr double RteFindUpCm = 50.0;
	/** ... to this far below it. */
	constexpr double RteFindDownCm = 300.0;
	/** Auto-find, horizontal probe (a mark authored beside the face instead of on the top): at this height over the mark, along each
	 *  leg through the mark, this far either side of it. */
	constexpr double RteFindProbeHeightCm = 50.0;
	constexpr double RteFindProbeHalfLengthCm = 100.0;

	enum class ERteObstacleScale : uint8 { Obstacle, GroundScale, Unmeasured };

	/** The scale rule (UTheatreRouteEditService::CheckObstacleScale). Toward = where "in front of it" is (the previous mark); unset =
	 *  the rise is not judged, only the footprint. */
	ERteObstacleScale RteObstacleScale(const AUsdStageActor& StageActor, const FString& ObstaclePath, const TOptional<FVector>& Toward, FString& OutWhy)
	{
		OutWhy.Reset();
		TheatreRouteCrossing::FObstacleBox Box;
		if (!RteObstacleBox(StageActor, ObstaclePath, Box, OutWhy))
		{
			return ERteObstacleScale::Unmeasured;
		}
		const FString Name = RteLastSegment(ObstaclePath);
		const FVector H = Box.HalfExtentCm;
		const double SmallerSideCm = 2.0 * FMath::Min(H.X, H.Y);
		if (SmallerSideCm > RteMaxObstacleFootprintCm)
		{
			OutWhy = FString::Printf(TEXT("%s is ground/building scale, not an obstacle (%.0f x %.0f cm across - more than %.0f m both ways) - click the obstacle itself"),
				*Name, 2.0 * H.X, 2.0 * H.Y, RteMaxObstacleFootprintCm / 100.0);
			return ERteObstacleScale::GroundScale;
		}
		UWorld* World = StageActor.GetWorld();
		if (!Toward.IsSet() || !World)
		{
			return ERteObstacleScale::Obstacle;
		}
		// "In front of it": just outside the box footprint on the side facing Toward (one agent radius past the face), in the box's
		// own frame so a rotated box is measured square-on.
		const FVector Centre = Box.BoxToWorld.GetLocation();
		const FVector DirWorld = FVector(Toward->X - Centre.X, Toward->Y - Centre.Y, 0.0).GetSafeNormal();
		if (DirWorld.IsNearlyZero())
		{
			return ERteObstacleScale::Obstacle;
		}
		const FVector DirLocal = Box.BoxToWorld.GetRotation().UnrotateVector(DirWorld);
		double ToFace = TNumericLimits<double>::Max();
		if (FMath::Abs(DirLocal.X) > UE_KINDA_SMALL_NUMBER) { ToFace = FMath::Min(ToFace, H.X / FMath::Abs(DirLocal.X)); }
		if (FMath::Abs(DirLocal.Y) > UE_KINDA_SMALL_NUMBER) { ToFace = FMath::Min(ToFace, H.Y / FMath::Abs(DirLocal.Y)); }
		if (ToFace == TNumericLimits<double>::Max())
		{
			return ERteObstacleScale::Obstacle;
		}
		const FVector InFront = Centre + DirWorld * (ToFace + RteAgentRadiusCm());
		const double TopZ = Centre.Z + H.Z;
		const double LowZ = FMath::Min(Centre.Z - H.Z, Toward->Z);
		const TOptional<double> GroundZ = RteGroundQuery(World, TopZ + 200.0, LowZ - 1000.0)(InFront);
		if (GroundZ.IsSet() && TopZ - GroundZ.GetValue() <= RteMinObstacleRiseCm)
		{
			OutWhy = FString::Printf(TEXT("%s is ground/building scale, not an obstacle (its top is %+.1f cm over the ground in front of it) - click the obstacle itself"),
				*Name, TopZ - GroundZ.GetValue());
			return ERteObstacleScale::GroundScale;
		}
		return ERteObstacleScale::Obstacle;
	}

	/** The most specific stage prim a hit component was generated from, walking up its attach chain; empty if none. */
	FString RteHitPrimPath(const AUsdStageActor& StageActor, const UPrimitiveComponent* Hit)
	{
		for (const USceneComponent* C = Hit; C; C = C->GetAttachParent())
		{
			const FString Path = StageActor.GetSourcePrimPath(C);
			if (!Path.IsEmpty())
			{
				return Path;
			}
			if (C == StageActor.GetRootComponent())
			{
				break;
			}
		}
		return FString();
	}

	/** The crossing's input for a traversal of Kind over ObstaclePath at View.Marks[MarkIndex]. False + OutWhyNot when it cannot be
	 *  formed (START, a missing location, an unknown kind, no stage, no obstacle bounds). No stored pin is set here. */
	bool RteCrossingInput(const FTheatreRouteTakeView& View, int32 MarkIndex, const FString& Kind, const FString& ObstaclePath,
		const AUsdStageActor* StageActor, TheatreRouteCrossing::FCrossingInput& OutIn, FString& OutWhyNot)
	{
		if (!View.Marks.IsValidIndex(MarkIndex) || MarkIndex == 0)
		{
			OutWhyNot = TEXT("the START mark has no leg into it, so nothing is passed or climbed on the way to it");
			return false;
		}
		const FTheatreRouteMarkView& Mark = View.Marks[MarkIndex];
		const FTheatreRouteMarkView& Prev = View.Marks[MarkIndex - 1];
		if (!Mark.bHasLocation || !Prev.bHasLocation)
		{
			OutWhyNot = FString::Printf(TEXT("%s or the mark before it has no location"), *Mark.Name);
			return false;
		}
		TOptional<FVector> Next;
		if (View.Marks.IsValidIndex(MarkIndex + 1) && View.Marks[MarkIndex + 1].bHasLocation)
		{
			Next = View.Marks[MarkIndex + 1].Location;
		}
		// The shared input (doc 89a X4): the same obstacle box, ground query and agent radius the preview and the bake use.
		return TheatreRouteTraversal::MakeCrossingInput(StageActor, Prev.Location, Mark.Location, Next, Kind, ObstaclePath, OutIn, OutWhyNot);
	}

	/** Rule 4 ran (the height is known) for every code from NOT_AN_OBSTACLE on; rules 1-3 and rule 4's NO_GROUND come first. */
	bool RteHeightKnown(const TheatreRouteCrossing::FCrossingGeometry& G)
	{
		return TheatreRouteTraversal::HeightKnown(G);
	}

	/** The gait the traversal clip is chosen for: the leg's authored walk / run, else the preview's resolved gait for "auto", else
	 *  walk. (Only consulted once beat_clips.json lists traversal clips; the list's own "any" rows are the selection's fallback.) */
	FString RteTraversalGait(const FTheatreRouteMarkView& Mark)
	{
		if (Mark.Gait == TEXT("walk") || Mark.Gait == TEXT("run"))
		{
			return Mark.Gait;
		}
		if (!Mark.LegResolvedGait.IsEmpty())
		{
			return Mark.LegResolvedGait;
		}
		return TEXT("walk");
	}

	/** UTheatreRouteEditService::ComputeTraversalPin's rule (see the header) on ANY view - the current one, or the view an edit is
	 *  about to produce (a drag's new location, a deleted mark), so a re-pin can travel in the same edit. */
	bool RteComputePin(const FTheatreRouteTakeView& View, const FString& MarkName, const FString& Kind, const FString& ObstaclePath,
		const AUsdStageActor* StageActor, FVector& OutPoint, FVector& OutDirection, FTheatreRouteTraversalCheck& OutCheck, FString& OutError)
	{
		namespace RC = TheatreRouteCrossing;
		OutCheck = FTheatreRouteTraversalCheck();
		OutCheck.Code = RteCodeNotEvaluated;
		OutError.Reset();
		const int32 MarkIndex = View.Marks.IndexOfByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
		if (MarkIndex <= 0)
		{
			OutError = MarkIndex == 0 ? FString(TEXT("the START mark has no leg into it; a traversal goes on a later mark"))
				: FString::Printf(TEXT("mark %s is not in the selected take"), *MarkName);
			return false;
		}
		const FTheatreRouteMarkView& Mark = View.Marks[MarkIndex];
		const FTheatreRouteMarkView& Prev = View.Marks[MarkIndex - 1];
		if (!Mark.bHasLocation || !Prev.bHasLocation)
		{
			OutError = FString::Printf(TEXT("%s or the mark before it has no location"), *MarkName);
			return false;
		}
		const FVector Approach(Mark.Location.X - Prev.Location.X, Mark.Location.Y - Prev.Location.Y, 0.0);
		if (Approach.Size() < 1.0)
		{
			OutError = FString::Printf(TEXT("%s and the mark before it are in the same place - there is no approach to pass or climb from"), *MarkName);
			return false;
		}
		// The fallback pin (used only when the crossing cannot name the entered face yet): the mark itself and the straight approach.
		// It is never trusted silently - TheatreRouteCrossing compares a stored pin with what the marks give and reads a mismatch as
		// PIN_STALE, so this placeholder is INVALID until the marks are fixed and the option is chosen again.
		OutPoint = Mark.Location;
		OutDirection = Approach.GetSafeNormal();

		RC::FCrossingInput In;
		FString WhyNot;
		if (!RteCrossingInput(View, MarkIndex, Kind, ObstaclePath, StageActor, In, WhyNot))
		{
			OutCheck.Reason = WhyNot;
			return true;
		}
		const RC::FCrossingGeometry G = RC::ResolveCrossingGeometry(In);
		OutCheck.bEvaluated = true;
		OutCheck.Code = G.Code;
		OutCheck.Reason = G.Reason;
		OutCheck.bGeometryValid = G.bValid;
		if (!G.PinDirection.IsNearlyZero())
		{
			// Rules 1-3 passed: exactly the two values the crossing says to store.
			OutPoint = G.PinPoint;
			OutDirection = G.PinDirection;
		}
		return true;
	}

	// ---------------------------------------------------------------------------------------------------------
	// console: drive the SAME write path without the tray (also the way to provoke a refusal the tray cannot author)
	// ---------------------------------------------------------------------------------------------------------

	void RteManualEditCommand(const TArray<FString>& Args)
	{
		UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
		if (!Service || Args.Num() < 2)
		{
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("usage: Theatre.Route.ManualEdit <animlib.cmd> <{'json':'kwargs, single quotes ok'}>  (take_path defaults to the tray's selected take)"));
			return;
		}
		FString Json = FString::Join(TArray<FString>(Args.GetData() + 1, Args.Num() - 1), TEXT(" "));
		Json.ReplaceInline(TEXT("'"), TEXT("\""));
		TSharedPtr<FJsonObject> Kwargs;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Kwargs) || !Kwargs.IsValid())
		{
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("Theatre.Route.ManualEdit: the kwargs are not a JSON object: %s"), *Json);
			return;
		}
		Service->SubmitEdit(Args[0], Kwargs.ToSharedRef(), FText::FromString(FString::Printf(TEXT("console %s"), *Args[0])));
	}

	FAutoConsoleCommand GRouteManualEditCmd(
		TEXT("Theatre.Route.ManualEdit"),
		TEXT("Run one manual Route edit through the choreoGRAPH tray's own path (applies now, one undo step, refusals shown). ")
		TEXT("Usage: Theatre.Route.ManualEdit <animlib.cmd> <{'mark_name':'m002','hold_seconds':2}> ; take_path defaults to the selected take."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RteManualEditCommand));

	// Doc 100 G5: the prop tab's Follow ground toggle and a placement click, from the console (unattended checks).
	FAutoConsoleCommand GRouteFollowGroundCmd(
		TEXT("Theatre.Route.FollowGround"),
		TEXT("The choreoGRAPH prop tab's Follow ground toggle on the tray's selected take: Theatre.Route.FollowGround <1|0> (one undo step)."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
			if (!Service || Args.Num() != 1 || (Args[0] != TEXT("0") && Args[0] != TEXT("1")))
			{
				UE_LOG(LogTheatreRouteEdit, Warning, TEXT("usage: Theatre.Route.FollowGround <1|0> (choreoGRAPH open, a prop tab selected)"));
				return;
			}
			Service->SubmitFollowGround(Args[0] == TEXT("1"));
		}));

	FAutoConsoleCommand GRoutePlaceMarkCmd(
		TEXT("Theatre.Route.PlaceMark"),
		TEXT("One Add Marks click at a world point (UE cm), on the tray's selected take: Theatre.Route.PlaceMark <x> <y> <z>. The mark drops to the stage ground under it, as a click does."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
			if (!Service || Args.Num() != 3 || !Args[0].IsNumeric() || !Args[1].IsNumeric() || !Args[2].IsNumeric())
			{
				UE_LOG(LogTheatreRouteEdit, Warning, TEXT("usage: Theatre.Route.PlaceMark <x> <y> <z> (UE cm; choreoGRAPH open, a tab selected)"));
				return;
			}
			Service->PlaceMarkAt(FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2])));
		}));

	FAutoConsoleCommand GRouteReloadViewCmd(
		TEXT("Theatre.Route.ReloadView"),
		TEXT("Re-read the choreoGRAPH tray's selected Route take from USD (one get_route_take) and re-run its preview."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>&)
		{
			if (UTheatreRouteEditService* Service = UTheatreRouteEditService::Get())
			{
				Service->RequestReload();
			}
		}));
}

// =========================================================================================================
// Click-to-place marks (GenAnim's "Add Marks"; lead 2026-10-23: "click the add marks button and go on placing them")
// =========================================================================================================

namespace
{
	/** TWO-WAY DEFAULT. The stage-ground trace under a placement click starts this far ABOVE the point the view ray hit. The hit is
	 *  already ON the clicked surface, so this only has to clear float noise; kept small so the trace never starts above a low
	 *  overhang (a table top over the clicked floor) and lands the mark on the overhang instead. */
	constexpr double RtePlaceProbeUpCm = 10.0;
	/** TWO-WAY DEFAULT. ... and ends this far below it: the 10 m the traversal probes look down (TheatreRouteTraversal). A click on
	 *  a character / a ghost (never stage ground) falls through to the ground under it; a click on the sky (the deprojection's
	 *  default distance) finds nothing within it and is refused rather than placing a mark in mid-air. */
	constexpr double RtePlaceProbeDownCm = 1000.0;
	/** Doc 93 K7: how far below a prop / camera mark its own ground is searched (a camera mark can sit well above the floor). 1 km = "any
	 *  height a shot holds", not a tuning value. */
	constexpr double RteKinematicGroundProbeCm = 100000.0;

	/**
	 * Consumes viewport clicks while choreoGRAPH's Add Marks is armed and turns each into a mark: GenAnim's FTheatreGenAnimPlacementInput
	 * (TheatreGenAnimEditorSubsystem.cpp) with the route service in place of the GenAnim subsystem - the same left-button-only, over-the-
	 * 3D-view-only test and the same deprojection (both shared, Input/TheatreViewportClick.h), the same Esc. Registered with
	 * UTheatreInputSubsystem like GenAnim's, so it runs BEFORE Slate routing: a click on the tray or a card never places.
	 */
	class FRteMarkPlacementInput : public IInputProcessor
	{
	public:
		explicit FRteMarkPlacementInput(UTheatreRouteEditService* InService)
			: Service(InService)
		{
		}

		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
		virtual const TCHAR* GetDebugName() const override { return TEXT("FRteMarkPlacementInput"); }

		virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			UTheatreRouteEditService* S = Service.Get();
			if (!S || !S->IsMarkPlacementArmed() || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return false;
			}
			if (!TheatreViewportClick::IsCursorOverViewport(MouseEvent.GetScreenSpacePosition()))
			{
				return false;
			}
			FVector WorldHit;
			if (!TheatreViewportClick::ResolveWorldLocation(MouseEvent.GetScreenSpacePosition(), WorldHit))
			{
				return false;
			}
			S->PlaceMarkAt(WorldHit);
			return true;
		}

		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			UTheatreRouteEditService* S = Service.Get();
			if (!S || !S->IsMarkPlacementArmed() || InKeyEvent.GetKey() != EKeys::Escape)
			{
				return false;
			}
			// Esc while typing (a mark name, a time, a point...) belongs to the text field - it cancels the edit there - not to placing.
			if (IsTextEntryFocused(SlateApp))
			{
				return false;
			}
			// Consumed: this Esc stops placing and must not also reach the Blocking mode's Esc (which would leave choreoGRAPH).
			S->SetMarkPlacementArmed(false);
			return true;
		}

	private:
		/** The keyboard focus is in a text field (the inner SEditableText / SMultiLineEditableText a text box forwards its focus to, or
		 *  the box itself). By widget type name: no Slate widget headers needed for a type check. */
		static bool IsTextEntryFocused(FSlateApplication& SlateApp)
		{
			const TSharedPtr<SWidget> Focused = SlateApp.GetKeyboardFocusedWidget();
			if (!Focused.IsValid())
			{
				return false;
			}
			static const FName EditableText(TEXT("SEditableText"));
			static const FName MultiLineEditableText(TEXT("SMultiLineEditableText"));
			static const FName EditableTextBox(TEXT("SEditableTextBox"));
			static const FName MultiLineEditableTextBox(TEXT("SMultiLineEditableTextBox"));
			const FName Type = Focused->GetType();
			return Type == EditableText || Type == MultiLineEditableText || Type == EditableTextBox || Type == MultiLineEditableTextBox;
		}

		TWeakObjectPtr<UTheatreRouteEditService> Service;
	};
}

void UTheatreRouteEditService::SetMarkPlacementArmed(bool bArmed)
{
	if (bArmed && (Observers.Num() == 0 || !View.bValid || (View.Body != TEXT("character") && !IsKinematicView())))
	{
		bArmed = false; // nothing to place into (the tray only offers the button on a readable character take)
		bViewDirty = true; // the toggle that asked flipped itself on: the rebuild shows it off again
	}
	else if (bArmed && !RteFollowedName(View).IsEmpty())
	{
		// Doc 101 / 102: a follower is wherever its leader / vehicle puts it for the whole shot (FOLLOW_WITH_MARKS); the tray greys the
		// toggle with the same sentence.
		bArmed = false;
		bViewDirty = true;
		ReportInputError(TheatreRoutePropTray::FollowBlocksMarksReason(View.Body, RteFollowedName(View)));
	}
	if (bArmed == bMarkPlacementArmed)
	{
		return;
	}
	bMarkPlacementArmed = bArmed;
	bViewDirty = true; // the tray's toggle and its "click to place" line follow
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: mark placement %s"), bArmed ? TEXT("ARMED (click in the viewport to place, Esc stops)") : TEXT("disarmed"));

	UTheatreInputSubsystem* InputSubsystem = GEditor ? GEditor->GetEditorSubsystem<UTheatreInputSubsystem>() : nullptr;
	if (!InputSubsystem)
	{
		return;
	}
	if (bMarkPlacementArmed)
	{
		if (!PlacementInput.IsValid())
		{
			PlacementInput = MakeShared<FRteMarkPlacementInput>(this);
		}
		InputSubsystem->RegisterInputProcessor(PlacementInput);
	}
	else if (PlacementInput.IsValid())
	{
		InputSubsystem->UnregisterInputProcessor(PlacementInput);
	}
}

void UTheatreRouteEditService::PlaceMarkAt(const FVector& WorldHitUE)
{
	if (!View.bValid || (View.Body != TEXT("character") && !IsKinematicView()))
	{
		ReportInputError(TEXT("Not placed: no Route take is selected."));
		return;
	}
	if (!RteFollowedName(View).IsEmpty())
	{
		ReportInputError(FString::Printf(TEXT("Not placed: %s"), *TheatreRoutePropTray::FollowBlocksMarksReason(View.Body, RteFollowedName(View))));
		return;
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	// THE stage-ground trace of the traversal checks (RteGroundQuery -> TheatreRouteTraversal::MakeStageGroundQuery ->
	// TheatreGround::TraceStageGround), straight down through the clicked point: the mark stands on what a character would stand on.
	const TOptional<FVector> Ground = World ? DropToStageGround(World, WorldHitUE) : TOptional<FVector>();
	if (!Ground.IsSet())
	{
		UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: placement click at (%.1f, %.1f, %.1f): no stage ground under it, nothing placed"),
			WorldHitUE.X, WorldHitUE.Y, WorldHitUE.Z);
		ReportInputError(TEXT("Not placed: there is no stage ground under that point. Click the ground, or the top of an obstacle."));
		RtePostNotification(LOCTEXT("PlaceNoGround", "Not placed: no stage ground under that point."), true, 4.f);
		return;
	}
	FVector At = Ground.GetValue();
	// Doc 93 K7: a prop / camera mark keeps the LAST mark's height above its own ground (a camera at eye height stays at eye height;
	// a prop on the floor stays on the floor). No height is invented: the START mark's comes from where the prim stands. The ground
	// under the last mark is searched however high it is (down to RteKinematicGroundProbeCm below it).
	if (IsKinematicView())
	{
		const FTheatreRouteMarkView* Last = nullptr;
		for (const FTheatreRouteMarkView& M : View.Marks)
		{
			Last = M.bHasLocation ? &M : Last;
		}
		if (Last && World)
		{
			const TOptional<double> LastGround = RteGroundQuery(World, Last->Location.Z + RtePlaceProbeUpCm, Last->Location.Z - RteKinematicGroundProbeCm)(Last->Location);
			if (LastGround.IsSet())
			{
				At.Z += Last->Location.Z - LastGround.GetValue();
			}
		}
	}
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: mark PLACED by click at (%.1f, %.1f, %.1f) (view ray hit z %.1f)"), At.X, At.Y, At.Z, WorldHitUE.Z);

	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetArrayField(TEXT("location"), TArray<TSharedPtr<FJsonValue>>{
		MakeShared<FJsonValueNumber>(At.X), MakeShared<FJsonValueNumber>(At.Y), MakeShared<FJsonValueNumber>(At.Z) });

	// Doc 100 G5: on a prop take that follows the ground, the new mark follows it too - in the SAME edit (one Ctrl+Z), named from
	// the take's serial counter (add_route_mark names it m%03d of next_serial). Without it every click would make the take mixed
	// ("the leg from a ground mark to a free mark is not baked") until the toggle was pressed again.
	TArray<FString> HeightModes;
	for (const FTheatreRouteMarkView& M : View.Marks)
	{
		HeightModes.Add(M.HeightMode);
	}
	if (TheatreRoutePropTray::NewMarkFollowsGround(View.Body, HeightModes) && View.NextSerial >= 1)
	{
		if (IsBusy())
		{
			// The new mark's name comes from View.NextSerial, which the edit still in flight is about to move: placing now could
			// set the height of the wrong mark and leave the new one free (a mixed take). Refused, never guessed.
			ReportInputError(TEXT("Not placed: the previous edit is still being applied. Click again."));
			RtePostNotification(LOCTEXT("PlaceBusy", "Not placed: the previous edit is still being applied. Click again."), true, 4.f);
			return;
		}
		const TSharedRef<FJsonObject> FollowKw = MakeShared<FJsonObject>();
		FollowKw->SetStringField(TEXT("mark_name"), FString::Printf(TEXT("m%03d"), View.NextSerial));
		FollowKw->SetStringField(TEXT("height_mode"), TEXT("ground"));
		TArray<FTheatreRouteEditStep> Steps;
		FTheatreRouteEditStep& AddStep = Steps.AddDefaulted_GetRef();
		AddStep.Cmd = TEXT("animlib.add_route_mark");
		AddStep.Kwargs = Kwargs;
		FTheatreRouteEditStep& Follow = Steps.AddDefaulted_GetRef();
		Follow.Cmd = TEXT("animlib.set_route_mark");
		Follow.Kwargs = FollowKw;
		SubmitSteps(Steps, LOCTEXT("PlaceGroundMarkLabel", "Place mark (follows the ground)"));
		return;
	}
	// SubmitEdit refuses (message + toast) while a bake / Play / Record batch holds the edit lock, and gives this ONE undo step.
	SubmitEdit(TEXT("animlib.add_route_mark"), Kwargs, LOCTEXT("PlaceMarkLabel", "Place mark"));
}

bool UTheatreRouteEditService::SubmitFollowGround(bool bOn)
{
	if (!View.bValid || View.Body != TEXT("prop"))
	{
		ReportInputError(TEXT("Follow ground: the selected take is not a prop take."));
		return false;
	}
	TArray<TPair<FString, FString>> Marks;
	for (const FTheatreRouteMarkView& M : View.Marks)
	{
		Marks.Emplace(M.Name, M.HeightMode);
	}
	TArray<FTheatreRouteEditStep> Steps;
	for (const TheatreRoutePropTray::FHeightWrite& W : TheatreRoutePropTray::FollowGroundWrites(Marks, bOn))
	{
		const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
		Kw->SetStringField(TEXT("mark_name"), W.MarkName);
		if (W.bGround)
		{
			Kw->SetStringField(TEXT("height_mode"), TEXT("ground"));
		}
		else
		{
			// Back to the unauthored default (free): never write 'free' - one spelling per meaning, one input hash.
			Kw->SetArrayField(TEXT("clear"), TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueString>(TEXT("height_mode")) });
		}
		FTheatreRouteEditStep& Step = Steps.AddDefaulted_GetRef();
		Step.Cmd = TEXT("animlib.set_route_mark");
		Step.Kwargs = Kw;
	}
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: Follow ground %s on %s: %d mark(s) to write"), bOn ? TEXT("ON") : TEXT("OFF"), *SelectedTakePath, Steps.Num());
	if (Steps.Num() > 0)
	{
		SubmitSteps(Steps, bOn ? LOCTEXT("FollowGroundOnLabel", "Follow ground") : LOCTEXT("FollowGroundOffLabel", "Stop following the ground"));
	}
	return true;
}

// =========================================================================================================
// Follows (doc 101 prop convoy, doc 102 follow camera): the tray's Follows pills and the console twins
// =========================================================================================================

namespace
{
	TSharedRef<FJsonObject> RteTakeKwargs(const FString& TakePath)
	{
		const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
		if (!TakePath.IsEmpty())
		{
			Kw->SetStringField(TEXT("take_path"), TakePath); // else SubmitSteps fills the selected take
		}
		return Kw;
	}
}

void UTheatreRouteEditService::SubmitPropFollow(const FString& TakePath, const FString& Leader, TOptional<double> SpacingCm, TOptional<double> DelaySeconds,
	TOptional<double> LateralCm, const FText& Label)
{
	if (SpacingCm.IsSet() && DelaySeconds.IsSet())
	{
		ReportInputError(TEXT("Follows: give a spacing OR a delay, not both."));
		return;
	}
	const TSharedRef<FJsonObject> Kw = RteTakeKwargs(TakePath);
	Kw->SetStringField(TEXT("leader"), Leader);
	const bool bSelected = TakePath.IsEmpty() || TakePath == SelectedTakePath;
	if (!SpacingCm.IsSet() && !DelaySeconds.IsSet() && bSelected && View.bValid && View.Follows.Num() == 0)
	{
		SpacingCm = TheatreRoutePropTray::GDefaultFollowSpacingCm; // a NEW follow needs a gap; set_route_follow keeps the current one otherwise
	}
	if (SpacingCm.IsSet())
	{
		Kw->SetNumberField(TEXT("spacing_cm"), SpacingCm.GetValue());
	}
	if (DelaySeconds.IsSet())
	{
		Kw->SetNumberField(TEXT("delay_seconds"), DelaySeconds.GetValue());
	}
	if (LateralCm.IsSet())
	{
		Kw->SetNumberField(TEXT("lateral_cm"), LateralCm.GetValue());
	}
	SubmitEdit(TEXT("animlib.set_route_follow"), Kw, Label);
}

void UTheatreRouteEditService::SubmitRemovePropFollow(const FString& TakePath, const FText& Label)
{
	SubmitEdit(TEXT("animlib.remove_route_follow"), RteTakeKwargs(TakePath), Label);
}

void UTheatreRouteEditService::SubmitCameraFollow(const FString& TakePath, const FString& Vehicle, TOptional<double> LagSeconds, TOptional<bool> bPitchRoll,
	const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = RteTakeKwargs(TakePath);
	Kw->SetStringField(TEXT("vehicle"), Vehicle);
	// No offset: set_route_camera_follow keeps the stored one (a new follow starts at its DEFAULT_OFFSET). The other fields REPLACE on
	// every set, so the ones not being changed are sent as they are - known only for the tray's own take.
	const bool bSelected = TakePath.IsEmpty() || TakePath == SelectedTakePath;
	const FTheatreRouteCameraFollowView* Current = (bSelected && View.bValid && View.CameraFollow.bSet) ? &View.CameraFollow : nullptr;
	if (!LagSeconds.IsSet() && Current)
	{
		LagSeconds = Current->LagSeconds;
	}
	if (!bPitchRoll.IsSet() && Current)
	{
		bPitchRoll = Current->Frame == TEXT("full");
	}
	if (LagSeconds.IsSet())
	{
		Kw->SetNumberField(TEXT("lag_seconds"), LagSeconds.GetValue());
	}
	if (bPitchRoll.IsSet())
	{
		Kw->SetBoolField(TEXT("follow_pitch_roll"), bPitchRoll.GetValue());
	}
	if (Current && !Current->AimOffset.IsZero())
	{
		const TSharedRef<FJsonObject> Aim = MakeShared<FJsonObject>();
		Aim->SetNumberField(TEXT("forward"), Current->AimOffset.X);
		Aim->SetNumberField(TEXT("right"), Current->AimOffset.Y);
		Aim->SetNumberField(TEXT("up"), Current->AimOffset.Z);
		Kw->SetObjectField(TEXT("aim_offset"), Aim);
	}
	SubmitEdit(TEXT("animlib.set_route_camera_follow"), Kw, Label);
}

void UTheatreRouteEditService::SubmitClearCameraFollow(const FString& TakePath, const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = RteTakeKwargs(TakePath);
	Kw->SetBoolField(TEXT("clear"), true);
	SubmitEdit(TEXT("animlib.set_route_camera_follow"), Kw, Label);
}

bool UTheatreRouteEditService::SubmitCaptureCameraFollowOffset(const FString& TakePath, const FString& Vehicle, const FText& Label)
{
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	const AUsdStageActor* StageActor = ResolveContext(Shot, StagePath, ShotId) && Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	if (!StageActor)
	{
		ReportInputError(TEXT("Not captured: the shot's stage is not loaded in the viewport."));
		return false;
	}
	const TSharedRef<FJsonObject> Kw = RteTakeKwargs(TakePath);
	// The time the viewport shows (Capture grip's rule): the camera is read where it is drawn, the vehicle from its recording there.
	Kw->SetNumberField(TEXT("frame"), StageActor->GetTime());
	if (!Vehicle.IsEmpty())
	{
		Kw->SetStringField(TEXT("vehicle"), Vehicle);
	}
	SubmitEdit(TEXT("animlib.capture_route_camera_follow_offset"), Kw, Label);
	return true;
}

void UTheatreRouteEditService::SubmitCameraClearance(const FString& TakePath, double ClearanceCm, const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = RteTakeKwargs(TakePath);
	Kw->SetNumberField(TEXT("clearance_cm"), ClearanceCm); // set_route_camera_clearance refuses < 0, > 5000, not finite
	SubmitEdit(TEXT("animlib.set_route_camera_clearance"), Kw, Label);
}

void UTheatreRouteEditService::SubmitPropBank(const FString& TakePath, double Strength, const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = RteTakeKwargs(TakePath);
	Kw->SetNumberField(TEXT("strength"), Strength); // no max_deg: set_route_bank keeps the authored limit (45 when none)
	SubmitEdit(TEXT("animlib.set_route_bank"), Kw, Label);
}

void UTheatreRouteEditService::SubmitPropFaceOffset(const FString& TakePath, const FString& MarkName, const FVector& YawPitchRollDeg, const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = RteTakeKwargs(TakePath);
	Kw->SetStringField(TEXT("mark_name"), MarkName);
	// all zero = clear (set_route_mark never stores [0, 0, 0])
	Kw->SetArrayField(TEXT("face_offset"), TArray<TSharedPtr<FJsonValue>>{
		MakeShared<FJsonValueNumber>(YawPitchRollDeg.X), MakeShared<FJsonValueNumber>(YawPitchRollDeg.Y), MakeShared<FJsonValueNumber>(YawPitchRollDeg.Z) });
	SubmitEdit(TEXT("animlib.set_route_mark"), Kw, Label);
}

TOptional<FVector> UTheatreRouteEditService::DropToStageGround(UWorld* World, const FVector& WorldPointUE, TOptional<double> ProbeUpCm)
{
	if (!World)
	{
		return TOptional<FVector>();
	}
	const double Up = ProbeUpCm.Get(RtePlaceProbeUpCm);
	const TOptional<double> GroundZ = RteGroundQuery(World, WorldPointUE.Z + Up, WorldPointUE.Z - RtePlaceProbeDownCm)(WorldPointUE);
	return GroundZ.IsSet() ? TOptional<FVector>(FVector(WorldPointUE.X, WorldPointUE.Y, GroundZ.GetValue())) : TOptional<FVector>();
}

bool UTheatreRouteEditService::ParseTakeView(const TSharedPtr<FJsonObject>& Root, FTheatreRouteTakeView& Out)
{
	return RteParseTakeView(Root, Out);
}

void UTheatreRouteEditService::SetHandlesSuppressed(bool bSuppressed, const TArray<FString>& OwnedPrims)
{
	const TArray<FString> NewOwned = bSuppressed ? OwnedPrims : TArray<FString>();
	if (bSuppressed == bHandlesSuppressed && NewOwned == HandlesOwnedPrims)
	{
		return;
	}
	bHandlesSuppressed = bSuppressed;
	HandlesOwnedPrims = NewOwned;
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: mark handles %s"), bSuppressed
		? *FString::Printf(TEXT("drawn by the group for %d character(s) selected together; any other take keeps its own"), HandlesOwnedPrims.Num())
		: TEXT("back on"));
	SyncHandles(FString()); // destroys them when the shown take is a group member, respawns them otherwise
}

// =========================================================================================================
// Service: lifecycle + observing
// =========================================================================================================

UTheatreRouteEditService* UTheatreRouteEditService::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreRouteEditService>() : nullptr;
}

void UTheatreRouteEditService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Doc 94 S7: a clearance change redraws the alert lines and rebuilds the tab (the rows are built into the cards).
	if (UTheatreRouteClearanceService* Clearance = Collection.InitializeDependency<UTheatreRouteClearanceService>())
	{
		Clearance->OnChanged.AddWeakLambda(this, [this]()
		{
			bViewDirty = true;
			DrawLines();
		});
	}
}

void UTheatreRouteEditService::Deinitialize()
{
	if (UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
	{
		Clearance->OnChanged.RemoveAll(this);
	}
	SetMarkPlacementArmed(false);
	PlacementInput.Reset();
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	DestroyHandles();
	if (AActor* Holder = LineHolder.Get())
	{
		Holder->Destroy();
	}
	if (UTheatreShots* Shot = BoundShot.Get())
	{
		Shot->OnRouteTakesChanged.Remove(RouteTakesChangedHandle);
	}
	RouteTakesChangedHandle.Reset();
	OnViewChanged.Clear();
	OnPreviewChanged.Clear();
	Super::Deinitialize();
}

bool UTheatreRouteEditService::ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const
{
	return RteResolveCurrentShot(OutShot, OutStagePath, OutShotId);
}

void UTheatreRouteEditService::BeginObserving(const FString& PrimPath)
{
	Observers.Add(PrimPath);
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UTheatreRouteEditService::TickWork), 0.f);
	}
	ObservedChanged();
}

void UTheatreRouteEditService::EndObserving(const FString& PrimPath)
{
	const int32 At = Observers.FindLast(PrimPath);
	if (At != INDEX_NONE)
	{
		Observers.RemoveAt(At);
	}
	ObservedChanged();
}

void UTheatreRouteEditService::ObservedChanged()
{
	const FString NewPrim = Observers.Num() > 0 ? Observers.Last() : FString();
	if (NewPrim == ObservedPrim && (NewPrim.IsEmpty() || BoundShot.IsValid()))
	{
		return;
	}
	ObservedPrim = NewPrim;
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		LastSeenShot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	}
	// Another character's tab, the tray gone, or a shot change (TickWork routes it here): placing stops - it never carries over.
	SetMarkPlacementArmed(false);
	SelectedMark.Reset();
	bSelectHandlePending = false;
	LastRefusal.Reset();
	bPreviewPending = false;
	ClearView();

	if (UTheatreShots* Old = BoundShot.Get())
	{
		Old->OnRouteTakesChanged.Remove(RouteTakesChangedHandle);
	}
	RouteTakesChangedHandle.Reset();
	BoundShot.Reset();

	if (ObservedPrim.IsEmpty())
	{
		// The observing session ended (the tray is gone): the next one re-reads the kind registry, so an edit to
		// direction_kinds.json shows up on the next choreoGRAPH entry without an editor restart.
		bEventKindsLoaded = false;
		bEventKindsQueued = false;
		EventKinds.Reset();
		EventKindsError.Reset();
		DestroyHandles();
		DrawLines();
		if (TickHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
			TickHandle.Reset();
		}
		return;
	}

	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (ResolveContext(Shot, StagePath, ShotId))
	{
		BoundShot = Shot;
		TWeakObjectPtr<UTheatreRouteEditService> WeakThis(this);
		RouteTakesChangedHandle = Shot->OnRouteTakesChanged.AddLambda([WeakThis]()
		{
			if (UTheatreRouteEditService* Self = WeakThis.Get())
			{
				Self->HandleProjectionChanged();
			}
		});
		ChooseTakeForObservedPrim();
	}
	if (!bEventKindsLoaded)
	{
		bEventKindsQueued = true;
	}
	bViewDirty = true;
}

namespace TheatreRouteChoice
{
	FString Pick(const TArray<FCandidate>& Takes, const FString* Remembered)
	{
		if (Remembered)
		{
			for (const FCandidate& T : Takes)
			{
				if (T.TakePath == *Remembered)
				{
					return *Remembered;
				}
			}
		}
		// Prefer the take that is the prim's active one, then the newest readable take never recorded, then any readable take, then
		// whatever exists (a hard state shows its reason).
		for (const FCandidate& T : Takes)
		{
			if (T.bActive && !T.bHard)
			{
				return T.TakePath;
			}
		}
		{
			// Newest unrecorded (header). Strictly greater: ties and unreported orders (INDEX_NONE) keep the list order. A summary without
			// `recorded` / `authored_order` reads every take unrecorded with no order: the first readable take, the old fallback.
			const FCandidate* Newest = nullptr;
			for (const FCandidate& T : Takes)
			{
				if (!T.bHard && T.bUnrecorded && (!Newest || T.AuthoredOrder > Newest->AuthoredOrder))
				{
					Newest = &T;
				}
			}
			if (Newest)
			{
				return Newest->TakePath;
			}
		}
		for (const FCandidate& T : Takes)
		{
			if (!T.bHard)
			{
				return T.TakePath;
			}
		}
		return Takes.Num() > 0 ? Takes[0].TakePath : FString();
	}

	FString ResolvePinned(TMap<FString, FString>& Pins, const FString& Prim, const TArray<FCandidate>& Takes)
	{
		const FString Chosen = Pick(Takes, Pins.Find(Prim));
		if (!Chosen.IsEmpty())
		{
			Pins.Add(Prim, Chosen);
		}
		return Chosen;
	}

	FString ResolveChoice(const TMap<FString, FString>& UserPicks, const TMap<FString, FString>& PreviewPins, const FString& Prim,
		const TArray<FCandidate>& Takes, TFunctionRef<bool(const FString& TakePath)> HasShownPreview)
	{
		if (const FString* Pin = PreviewPins.Find(Prim))
		{
			const bool bExists = Takes.ContainsByPredicate([Pin](const FCandidate& T) { return T.TakePath == *Pin; });
			if (bExists && HasShownPreview(*Pin))
			{
				return *Pin;
			}
		}
		return Pick(Takes, UserPicks.Find(Prim));
	}
}

/** The projection's takes of a prim as choice candidates (the one rule the tray, the bar's rows, Play and Record share). */
static TArray<TheatreRouteChoice::FCandidate> RouteChoiceCandidates(const TArray<UTheatreRouteTake*>& Takes)
{
	TArray<TheatreRouteChoice::FCandidate> Out;
	for (const UTheatreRouteTake* T : Takes)
	{
		TheatreRouteChoice::FCandidate C;
		C.TakePath = T->GetTakePath();
		C.bActive = T->IsActiveDerived();
		C.bHard = T->IsHardState();
		C.bUnrecorded = !T->HasBakeRecordSummary();
		C.AuthoredOrder = T->GetAuthoredOrder();
		Out.Add(MoveTemp(C));
	}
	return Out;
}

FString UTheatreRouteEditService::GetChosenTakeForPrim(const UTheatreShots* Shot, const FString& PrimPath) const
{
	if (!Shot || PrimPath.IsEmpty())
	{
		return FString();
	}
	const UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	return TheatreRouteChoice::ResolveChoice(SelectedTakeByPrim, PreviewPinByPrim, PrimPath, RouteChoiceCandidates(Shot->GetRouteTakesForPrim(PrimPath)),
		[Baker](const FString& TakePath) { return Baker && Baker->HasRoutePreview(TakePath); });
}

void UTheatreRouteEditService::PinTakeForPreview(const FString& PrimPath, const FString& TakePath)
{
	if (!PrimPath.IsEmpty() && !TakePath.IsEmpty())
	{
		PreviewPinByPrim.Add(PrimPath, TakePath);
	}
}

void UTheatreRouteEditService::ChooseTakeForObservedPrim()
{
	UTheatreShots* Shot = BoundShot.Get();
	const TArray<UTheatreRouteTake*> Takes = Shot ? Shot->GetRouteTakesForPrim(ObservedPrim) : TArray<UTheatreRouteTake*>();

	// Doc 92: pinned like every other prim's choice (the tray pinned its observed prim already, below - same map, same rule).
	const FString Chosen = TheatreRouteChoice::Pick(RouteChoiceCandidates(Takes), SelectedTakeByPrim.Find(ObservedPrim));

	TakeChoicesSig = FString();
	for (const UTheatreRouteTake* T : Takes)
	{
		TakeChoicesSig += T->GetTakePath() + TEXT("=") + T->GetStateString() + TEXT(";");
	}

	if (Chosen != SelectedTakePath)
	{
		SelectedTakePath = Chosen;
		SelectedMark.Reset();
		ClearView();
	}
	if (!SelectedTakePath.IsEmpty())
	{
		SelectedTakeByPrim.Add(ObservedPrim, SelectedTakePath);
		if (!View.bValid)
		{
			bReloadQueued = true;
		}
	}
	else
	{
		DestroyHandles();
		DrawLines();
	}
}

TArray<FTheatreRouteTakeChoice> UTheatreRouteEditService::GetTakeChoices() const
{
	TArray<FTheatreRouteTakeChoice> Out;
	const UTheatreShots* Shot = BoundShot.Get();
	if (!Shot)
	{
		return Out;
	}
	for (const UTheatreRouteTake* T : Shot->GetRouteTakesForPrim(ObservedPrim))
	{
		FTheatreRouteTakeChoice Choice;
		Choice.TakePath = T->GetTakePath();
		Choice.Label = T->GetDisplayName().IsEmpty() ? RteLastSegment(T->GetTakePath()) : T->GetDisplayName();
		Choice.State = T->GetBadgeText(); // the state string, or BAKE CODE CHANGED / SOLVER CHANGED for an out-of-date bake
		Choice.bCharacter = T->GetBody() == ETheatreRouteBody::Character;
		Choice.bReadableInvalid = T->IsReadableInvalid();
		Choice.Reason = T->GetReason();
		Out.Add(MoveTemp(Choice));
	}
	return Out;
}

void UTheatreRouteEditService::SelectTake(const FString& TakePath)
{
	if (TakePath == SelectedTakePath || ObservedPrim.IsEmpty())
	{
		return;
	}
	SelectedTakePath = TakePath;
	SelectedTakeByPrim.Add(ObservedPrim, TakePath);
	SelectedMark.Reset();
	LastRefusal.Reset();
	ClearView();
	bReloadQueued = true;
	bViewDirty = true;
}

void UTheatreRouteEditService::SelectMark(const FString& MarkName, bool bSelectHandle)
{
	SetSelectedMarkInternal(MarkName);
	if (bSelectHandle)
	{
		// Even when the mark was already selected: a second click on its card re-selects a handle the user clicked away from.
		SelectHandleInViewport(MarkName);
	}
}

void UTheatreRouteEditService::SetSelectedMarkInternal(const FString& MarkName)
{
	if (MarkName == SelectedMark)
	{
		return;
	}
	SelectedMark = MarkName;
	DrawLines();
	bViewDirty = true;
}

void UTheatreRouteEditService::SelectHandleInViewport(const FString& MarkName)
{
	bSelectHandlePending = false;
	if (!GEditor)
	{
		return;
	}
	if (MarkName.IsEmpty())
	{
		// Nothing picked: drop OUR handles from the selection, leave anything else the user selected alone.
		for (const FHandle& H : Handles)
		{
			if (ATheatreGhostActor* A = H.Actor.Get(); A && A->IsSelected())
			{
				GEditor->SelectActor(A, /*bInSelected=*/false, /*bNotify=*/true);
			}
		}
		return;
	}
	const FHandle* H = Handles.FindByPredicate([&MarkName](const FHandle& X) { return X.MarkName == MarkName; });
	ATheatreGhostActor* A = H ? H->Actor.Get() : nullptr;
	if (!A)
	{
		// Not spawned yet (or no handle can be made for this prim - SyncHandles logs why): SyncHandles selects it once it exists.
		bSelectHandlePending = true;
		return;
	}
	// GenAnim's SelectMark (UTheatreGenAnimEditorSubsystem::SelectMark): the handle alone becomes the selection. Outside any transaction,
	// so no undo step. PollSelection then sees the change, finds the mark already selected, and only (re)sets the gizmo.
	GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true, /*bWarnAboutTooManyActors=*/false);
	GEditor->SelectActor(A, /*bInSelected=*/true, /*bNotify=*/true);
	SetMoveGizmo();
	UE_LOG(LogTheatreRouteEdit, Verbose, TEXT("route edit: handle of %s selected in the viewport"), *MarkName);
}

void UTheatreRouteEditService::SetMoveGizmo()
{
	// choreoGRAPH runs only in the Theatre shell (FTheatreBlockingMode::GetEnterBlockedReason), whose gizmo lives on the launcher's
	// viewport client: the bus is the only way to it. Same call as the toolbar's Move button / the W key.
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (ViewportService && ViewportService->GetGizmoMode() != static_cast<int32>(ETheatreGizmoMode::Translate))
	{
		ViewportService->SetGizmoMode(static_cast<int32>(ETheatreGizmoMode::Translate));
	}
}

void UTheatreRouteEditService::ClearRefusal()
{
	if (!LastRefusal.IsEmpty())
	{
		LastRefusal.Reset();
		bViewDirty = true;
	}
}

void UTheatreRouteEditService::ReportInputError(const FString& Message)
{
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: input not applied: %s"), *Message);
	SetRefusal(Message);
}

void UTheatreRouteEditService::SetRefusal(const FString& Message)
{
	LastRefusal = Message;
	bViewDirty = true;
}

void UTheatreRouteEditService::ClearView()
{
	// The view goes (another take selected, the prim or shot changed): marks are never placed into whatever comes next.
	SetMarkPlacementArmed(false);
	View = FTheatreRouteTakeView();
	DestroyHandles();
	DrawLines();
}

void UTheatreRouteEditService::RequestReload()
{
	if (ObservedPrim.IsEmpty())
	{
		return;
	}
	if (BoundShot.IsValid())
	{
		ChooseTakeForObservedPrim();
	}
	if (!SelectedTakePath.IsEmpty())
	{
		bReloadQueued = true;
	}
}

void UTheatreRouteEditService::HandleProjectionChanged()
{
	UTheatreShots* Shot = BoundShot.Get();
	if (!Shot || ObservedPrim.IsEmpty())
	{
		return;
	}
	// Take list / states changed (a take created or removed, a state flipped): refresh the selector, keep the view.
	FString Sig;
	const TArray<UTheatreRouteTake*> Takes = Shot->GetRouteTakesForPrim(ObservedPrim);
	for (const UTheatreRouteTake* T : Takes)
	{
		Sig += T->GetTakePath() + TEXT("=") + T->GetStateString() + TEXT(";");
	}
	if (Sig != TakeChoicesSig)
	{
		const FString Before = SelectedTakePath;
		ChooseTakeForObservedPrim();
		bViewDirty = true;
		if (Before != SelectedTakePath)
		{
			return; // a different take is selected now: its reload is queued
		}
	}
	if (NumInFlight > 0 || SelectedTakePath.IsEmpty())
	{
		return; // our own write: the view already came back with it
	}
	// Someone ELSE changed the take (the agent over /exec, the console, a proposal Accept): its input hash moved. Re-read once.
	for (const UTheatreRouteTake* T : Takes)
	{
		if (T->GetTakePath() == SelectedTakePath && !ViewInputHash.IsEmpty() && T->GetInputHash() != ViewInputHash)
		{
			UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: %s changed outside the tray (input hash moved); re-reading"), *SelectedTakePath);
			bReloadQueued = true;
			break;
		}
	}
}

void UTheatreRouteEditService::RecordBaselineHash()
{
	ViewInputHash.Reset();
	const UTheatreShots* Shot = BoundShot.Get();
	if (!Shot)
	{
		return;
	}
	for (const UTheatreRouteTake* T : Shot->GetRouteTakesForPrim(ObservedPrim))
	{
		if (T->GetTakePath() == SelectedTakePath)
		{
			ViewInputHash = T->GetInputHash();
			return;
		}
	}
}

// =========================================================================================================
// Reading
// =========================================================================================================

bool UTheatreRouteEditService::ApplyTakeView(const TSharedPtr<FJsonObject>& Root)
{
	FTheatreRouteTakeView NewView;
	if (!RteParseTakeView(Root, NewView))
	{
		return false;
	}
	if (View.bValid)
	{
		RteCarrySyncAuthored(View, NewView);
		RteCarryCameraFollow(View, NewView);
		RteCarryPreview(View, NewView);
		RteCarryArms(View, NewView);
	}

	// Keep the selected mark by name; if it is gone (deleted) take its neighbour.
	int32 OldIndex = 0;
	if (const FTheatreRouteMarkView* Prev = View.FindMark(SelectedMark))
	{
		OldIndex = Prev->Index;
	}
	View = MoveTemp(NewView);
	if (!View.FindMark(SelectedMark))
	{
		SelectedMark = View.Marks.Num() > 0 ? View.Marks[FMath::Clamp(OldIndex, 0, View.Marks.Num() - 1)].Name : FString();
	}
	bViewDirty = true;
	return true;
}

void UTheatreRouteEditService::ReloadNow()
{
	if (SelectedTakePath.IsEmpty())
	{
		ClearView();
		bViewDirty = true;
		return;
	}
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (!ResolveContext(Shot, StagePath, ShotId))
	{
		return;
	}

	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("stage_path"), StagePath);
	Kwargs->SetStringField(TEXT("shot"), ShotId);
	Kwargs->SetStringField(TEXT("take_path"), SelectedTakePath);
	TheatreRouteSit::AddProbedKwarg(*Kwargs, StagePath, ShotId); // sitOn S1: the projection's seat heights (nothing on a shot without sits)

	check(GUndo == nullptr && !GIsTransacting);
	const double T0 = FPlatformTime::Seconds();
	TSharedPtr<FJsonValue> Result;
	FString PyError;
	const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError);
	const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;

	if (!bOk || !ApplyTakeView(RteAsObject(Result)))
	{
		// A hard-state take (ORPHANED, SHADOWED, ...) is refused by the reader on purpose: say why, never show a stale view.
		const FString Message = bOk ? FString(TEXT("the take did not read back")) : RteExtractRefusal(PyError);
		UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit: cannot read %s: %s"), *SelectedTakePath, *Message);
		SetMarkPlacementArmed(false);
		View = FTheatreRouteTakeView();
		DestroyHandles();
		DrawLines();
		SetRefusal(FString::Printf(TEXT("Cannot read this take: %s"), *Message));
		return;
	}
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: read %s: %d mark(s), %d beat(s) (%.0f ms)"),
		*View.TakePath, View.Marks.Num(), RteCountBeats(View), Ms);
	RecordBaselineHash();
	SyncHandles(FString());
	DrawLines();
	SchedulePreview();
}

void UTheatreRouteEditService::LoadEventKindsNow()
{
	check(GUndo == nullptr && !GIsTransacting);
	TSharedPtr<FJsonValue> Result;
	FString PyError;
	const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.list_direction_kinds"), MakeShared<FJsonObject>(), Result, PyError);
	EventKinds.Reset();
	EventKindsError.Reset();
	bEventKindsLoaded = true; // loaded or failed: either way the menu says so; no retry loop

	const TSharedPtr<FJsonObject> Root = bOk ? RteAsObject(Result) : nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("events"), Rows) || !Rows)
	{
		EventKindsError = bOk ? FString(TEXT("the kind registry returned no events section")) : RteExtractRefusal(PyError);
		UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit: cannot read the leg-event kinds: %s"), *EventKindsError);
		return;
	}
	for (const TSharedPtr<FJsonValue>& RV : *Rows)
	{
		const TSharedPtr<FJsonObject> R = RteAsObject(RV);
		if (!R.IsValid())
		{
			continue;
		}
		FTheatreRouteEventKind Kind;
		Kind.Kind = RteStr(R, TEXT("kind"));
		if (Kind.Kind.IsEmpty())
		{
			continue;
		}
		bool bFlag = false;
		Kind.bAvailable = !R->TryGetBoolField(TEXT("available"), bFlag) || bFlag;
		Kind.DisabledReason = RteStr(R, TEXT("disabled_reason"));
		bFlag = false;
		Kind.bBakeable = R->TryGetBoolField(TEXT("bakeable"), bFlag) && bFlag;
		Kind.BakeNote = RteStr(R, TEXT("bake_note"));
		EventKinds.Add(MoveTemp(Kind));
	}
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: %d leg-event kind(s) from the registry"), EventKinds.Num());
}

bool UTheatreRouteEditService::IsPrimOnStage(const FString& PrimPath) const
{
	if (!PrimPath.StartsWith(TEXT("/")))
	{
		return false;
	}
	const UTheatreShots* Shot = BoundShot.Get();
	const AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	if (!StageActor)
	{
		return false;
	}
	const UE::FUsdStage& Stage = StageActor->GetUsdStage();
	if (!Stage)
	{
		return false;
	}
	const UE::FUsdPrim Prim = Stage.GetPrimAtPath(UE::FSdfPath(*PrimPath));
	return Prim.IsValid() && Prim.IsActive();
}

FTheatreRouteTraversalCheck UTheatreRouteEditService::CheckTraversal(const FString& MarkName) const
{
	namespace RC = TheatreRouteCrossing;
	FTheatreRouteTraversalCheck Out;
	Out.Code = RteCodeNotEvaluated;
	const int32 MarkIndex = View.Marks.IndexOfByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	if (MarkIndex == INDEX_NONE || View.Marks[MarkIndex].Events.Num() != 1)
	{
		Out.Reason = TEXT("this mark has no single traversal to check");
		return Out;
	}
	const FTheatreRouteMarkView& Mark = View.Marks[MarkIndex];
	const FTheatreRouteEventView& Event = Mark.Events[0];

	if (Event.Kind == TEXT("jump"))
	{
		// Doc 91: a jump has no obstacle and no crossing - the solve preview plans and judges it (marks[].traversal.jump); its verdict
		// is the card's "Leave by" line, not this check's.
		Out.Reason = Mark.Traversal.bJump && !Mark.Traversal.bUsed && !Mark.Traversal.IgnoredReason.IsEmpty()
			? Mark.Traversal.IgnoredReason : FString(TEXT("a jump is judged by the solve preview"));
		Out.ClassName = Mark.Traversal.JumpClass;
		return Out;
	}

	if (!Event.bPinned || !Event.CrossPoint.IsSet() || !Event.CrossDirection.IsSet())
	{
		// Written by the earlier "+ Event" menu: its crossing was left to a planner that never existed. Not judged here - judging it
		// would compare against a pin that was never written.
		Out.Reason = TEXT("not pinned (written by the earlier + Event menu): choose the option again to re-pick and pin it");
		return Out;
	}

	const UTheatreShots* Shot = BoundShot.Get();
	const AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	RC::FCrossingInput In;
	FString WhyNot;
	if (!RteCrossingInput(View, MarkIndex, Event.Kind, Event.ObstaclePath, StageActor, In, WhyNot))
	{
		Out.Reason = WhyNot;
		return Out;
	}
	In.StoredPinPoint = Event.CrossPoint;
	In.StoredPinDirection = Event.CrossDirection;

	// Doc 89a X4: the ONE resolver the preview and the bake run (geometry -> clip by gait -> facts -> take-off / landing).
	const TheatreRouteTraversal::FResolvedTraversal R = TheatreRouteTraversal::ResolveTraversal(In, Event.Variant, RteTraversalGait(Mark),
		TheatreRouteTraversal::ContinuesFromTop(In.Next.IsSet(), Mark.Beats.Num()));
	const RC::FCrossingGeometry& G = R.Geometry;
	Out.bEvaluated = true;
	if (RteHeightKnown(G))
	{
		Out.HeightCm = G.HeightCm;
		if (G.Code != RC::Codes::NotAnObstacle)
		{
			Out.ClassName = RC::TraversalClassName(G.Class);
		}
	}
	// Size bands are guidelines (lead 2026-10-13): warnings, shown even when a later rule fails.
	Out.Warnings = R.Warnings;
	Out.bGeometryValid = R.bGeometryValid;
	Out.bValid = R.bValid;
	Out.Code = R.bValid ? FString() : R.Code;
	Out.Reason = R.bValid ? FString() : R.Reason;
	return Out;
}

bool UTheatreRouteEditService::ComputeTraversalPin(const FString& MarkName, const FString& Kind, const FString& ObstaclePath, FVector& OutPoint,
	FVector& OutDirection, FTheatreRouteTraversalCheck& OutCheck, FString& OutError) const
{
	const UTheatreShots* Shot = BoundShot.Get();
	return RteComputePin(View, MarkName, Kind, ObstaclePath, Shot ? Shot->GetUsdStageActor().Get() : nullptr, OutPoint, OutDirection, OutCheck, OutError);
}

bool UTheatreRouteEditService::CheckObstacleScale(const FString& MarkName, const FString& ObstaclePath, FString& OutWhyNot) const
{
	OutWhyNot.Reset();
	const UTheatreShots* Shot = BoundShot.Get();
	const AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	if (!StageActor)
	{
		return true; // nothing to measure against; the crossing check says "no stage is open"
	}
	TOptional<FVector> Toward;
	const int32 MarkIndex = View.Marks.IndexOfByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	if (MarkIndex > 0 && View.Marks[MarkIndex - 1].bHasLocation)
	{
		Toward = View.Marks[MarkIndex - 1].Location;
	}
	FString Why;
	const ERteObstacleScale Scale = RteObstacleScale(*StageActor, ObstaclePath, Toward, Why);
	if (Scale == ERteObstacleScale::GroundScale)
	{
		OutWhyNot = Why;
		UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: obstacle pick for %s REFUSED %s: %s"), *MarkName, *ObstaclePath, *Why);
		return false;
	}
	return true;
}

bool UTheatreRouteEditService::FindObstacleAtMark(const FString& MarkName, const TFunctionRef<FString(const FString&)>& ResolveObstacle,
	FString& OutObstaclePath, FString& OutHow, TArray<FString>& OutRejected) const
{
	OutObstaclePath.Reset();
	OutHow.Reset();
	OutRejected.Reset();
	const UTheatreShots* Shot = BoundShot.Get();
	const AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	UWorld* World = StageActor ? StageActor->GetWorld() : nullptr;
	const int32 MarkIndex = View.Marks.IndexOfByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	if (!World || MarkIndex == INDEX_NONE || !View.Marks[MarkIndex].bHasLocation)
	{
		UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: obstacle auto-find for %s not run (%s)"), *MarkName,
			!World ? TEXT("no stage world") : TEXT("the mark has no location"));
		return false;
	}
	const FVector Mark = View.Marks[MarkIndex].Location;
	TOptional<FVector> Toward;
	if (MarkIndex > 0 && View.Marks[MarkIndex - 1].bHasLocation)
	{
		Toward = View.Marks[MarkIndex - 1].Location;
	}

	// The probes, in the order they are trusted: straight down first (the mark is ON the obstacle), then along each leg.
	struct FProbe { FVector Start; FVector End; FString Name; };
	TArray<FProbe> Probes;
	Probes.Add({ Mark + FVector(0.0, 0.0, RteFindUpCm), Mark - FVector(0.0, 0.0, RteFindDownCm),
		FString::Printf(TEXT("the down trace from %.0f cm above the mark"), RteFindUpCm) });
	auto AddLegProbe = [&](const FVector& Other, const TCHAR* Which)
	{
		const FVector Dir = FVector(Mark.X - Other.X, Mark.Y - Other.Y, 0.0).GetSafeNormal();
		if (!Dir.IsNearlyZero())
		{
			const FVector At = Mark + FVector(0.0, 0.0, RteFindProbeHeightCm);
			Probes.Add({ At - Dir * RteFindProbeHalfLengthCm, At + Dir * RteFindProbeHalfLengthCm,
				FString::Printf(TEXT("the %s-leg probe %.0f cm over the mark"), Which, RteFindProbeHeightCm) });
		}
	};
	if (Toward.IsSet())
	{
		AddLegProbe(Toward.GetValue(), TEXT("incoming"));
	}
	if (View.Marks.IsValidIndex(MarkIndex + 1) && View.Marks[MarkIndex + 1].bHasLocation)
	{
		AddLegProbe(View.Marks[MarkIndex + 1].Location, TEXT("outgoing"));
	}

	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);
	ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(TheatreRouteObstacleFind), /*bTraceComplex*/ true);
	TSet<FString> Seen;
	for (const FProbe& Probe : Probes)
	{
		TArray<FHitResult> Hits;
		World->LineTraceMultiByObjectType(Hits, Probe.Start, Probe.End, ObjectParams, QueryParams);
		for (const FHitResult& Hit : Hits)
		{
			// The single "stage ground" definition: stage prims only - never a character, a ghost or an editor helper.
			if (!Hit.bBlockingHit || !TheatreGround::IsStageGround(Hit))
			{
				continue;
			}
			const FString Obstacle = ResolveObstacle(RteHitPrimPath(*StageActor, Hit.GetComponent()));
			if (Obstacle.IsEmpty() || Seen.Contains(Obstacle))
			{
				continue;
			}
			Seen.Add(Obstacle);
			FString Why;
			const ERteObstacleScale Scale = RteObstacleScale(*StageActor, Obstacle, Toward, Why);
			if (Scale != ERteObstacleScale::Obstacle)
			{
				OutRejected.Add(FString::Printf(TEXT("%s: %s"), *Obstacle, Scale == ERteObstacleScale::Unmeasured ? *FString::Printf(TEXT("bounds not measurable (%s)"), *Why) : *Why));
				continue;
			}
			OutObstaclePath = Obstacle;
			OutHow = FString::Printf(TEXT("found by %s (hit %s at Z %.1f, %.1f cm from the mark)"), *Probe.Name, *GetNameSafe(Hit.GetComponent()),
				Hit.ImpactPoint.Z, FVector::Dist(Hit.ImpactPoint, Mark));
			UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: obstacle auto-find for %s at %s -> %s, %s%s%s"), *MarkName, *Mark.ToString(), *Obstacle, *OutHow,
				OutRejected.Num() ? TEXT("; passed over: ") : TEXT(""), *FString::Join(OutRejected, TEXT("; ")));
			return true;
		}
	}
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: obstacle auto-find for %s at %s found nothing that qualifies (%d probe(s))%s%s - falling back to the click pick"),
		*MarkName, *Mark.ToString(), Probes.Num(), OutRejected.Num() ? TEXT("; refused: ") : TEXT(""), *FString::Join(OutRejected, TEXT("; ")));
	return false;
}

void UTheatreRouteEditService::AppendRepinSteps(const FTheatreRouteTakeView& After, const TArray<FString>& MarkNames, TArray<FTheatreRouteEditStep>& InOutSteps) const
{
	const UTheatreShots* Shot = BoundShot.Get();
	// Empty TakePath = today's behaviour: SubmitSteps fills the selected take.
	AppendRepinStepsForView(Shot ? Shot->GetUsdStageActor().Get() : nullptr, After, MarkNames, FString(), InOutSteps);
}

void UTheatreRouteEditService::AppendRepinStepsForView(const AUsdStageActor* StageActor, const FTheatreRouteTakeView& After,
	const TArray<FString>& MarkNames, const FString& TakePath, TArray<FTheatreRouteEditStep>& InOutSteps)
{
	for (const FString& MarkName : MarkNames)
	{
		const FTheatreRouteMarkView* Mark = After.FindMark(MarkName);
		if (!Mark || Mark->Events.Num() != 1)
		{
			continue;
		}
		const FTheatreRouteEventView& Event = Mark->Events[0];
		if (!Event.bPinned || !Event.CrossPoint.IsSet() || !Event.CrossDirection.IsSet())
		{
			continue; // legacy unpinned: read-only until the director re-picks it; never silently converted by a drag
		}
		FVector Point = FVector::ZeroVector;
		FVector Direction = FVector::ZeroVector;
		FTheatreRouteTraversalCheck Check;
		FString Error;
		if (!RteComputePin(After, MarkName, Event.Kind, Event.ObstaclePath, StageActor, Point, Direction, Check, Error))
		{
			// No pin can be formed (e.g. the two marks now coincide): the stored one stays and the card reads it PIN_STALE.
			UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: traversal %s of %s not re-pinned: %s"), *Event.Name, *MarkName, *Error);
			continue;
		}
		if (FVector::Dist(Point, *Event.CrossPoint) < 0.01 && (Direction - *Event.CrossDirection).Size() < 1e-6)
		{
			continue; // already current
		}
		const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
		Kw->SetStringField(TEXT("mark_name"), MarkName);
		Kw->SetStringField(TEXT("event_name"), Event.Name);
		Kw->SetArrayField(TEXT("cross_point"), TArray<TSharedPtr<FJsonValue>>{
			MakeShared<FJsonValueNumber>(Point.X), MakeShared<FJsonValueNumber>(Point.Y), MakeShared<FJsonValueNumber>(Point.Z) });
		Kw->SetArrayField(TEXT("cross_direction"), TArray<TSharedPtr<FJsonValue>>{
			MakeShared<FJsonValueNumber>(Direction.X), MakeShared<FJsonValueNumber>(Direction.Y), MakeShared<FJsonValueNumber>(0.0) });
		if (!TakePath.IsEmpty())
		{
			Kw->SetStringField(TEXT("take_path"), TakePath);
		}
		FTheatreRouteEditStep Step;
		Step.Cmd = TEXT("animlib.set_route_event");
		Step.Kwargs = Kw;
		InOutSteps.Add(MoveTemp(Step));
		UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: re-pinning traversal %s of %s in the same edit (%s)"), *Event.Name, *MarkName,
			Check.bEvaluated ? (Check.Code.IsEmpty() ? TEXT("crossing ok") : *Check.Code) : TEXT("crossing not evaluated"));
	}
}

void UTheatreRouteEditService::HandleRestored(const FString& ShotKeyAtRecord)
{
	// The undo step's closure already refreshed the projection. A restore returns no take view: ONE get_route_take.
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (!ResolveContext(Shot, StagePath, ShotId) || RteShotKey(StagePath, ShotId) != ShotKeyAtRecord || ObservedPrim.IsEmpty())
	{
		return;
	}
	if (UTheatreBlockingProposalService* Proposal = UTheatreBlockingProposalService::Get())
	{
		if (Proposal->GetView().bValid)
		{
			bProposalMayBeRefused = true;
		}
	}
	ChooseTakeForObservedPrim();
	bReloadQueued = false;
	ReloadNow();
	bViewDirty = true;
}

void UTheatreRouteEditService::SchedulePreview()
{
	if (CVarRoutePreview.GetValueOnGameThread() == 0)
	{
		View.PreviewMessage = TEXT("Path prediction is switched off (Theatre.Blocking.RoutePreview 0).");
		return;
	}
	if (!View.bValid)
	{
		return;
	}
	if (View.Body != TEXT("character") && !IsKinematicView())
	{
		View.PreviewMessage = TEXT("Path prediction is for character, prop and camera takes.");
		return;
	}
	// A one-mark STANDING take IS previewed - the solve preview's own rule (TheatreRouteTiming::IsStandingTakeBeats, 2026-11-11: no beats,
	// only in-place beats, or the doc 95 standing victim; it answers with standing_take true). Every other one-mark take still has nothing
	// to predict. Tray round 2: before, the tray asked for a second mark the preview never needed.
	TArray<TheatreRouteTiming::FStandingBeat> StandingBeats;
	for (const FTheatreRouteBeatView& B : View.Marks.Num() == 1 ? View.Marks[0].Beats : TArray<FTheatreRouteBeatView>())
	{
		StandingBeats.Add({ B.Kind, !B.Target.IsEmpty() });
	}
	// Characters only (code review 2026-11-11): a one-mark prop / camera take has no kinematic preview - it still asks for a second mark.
	const bool bStandingTake = View.Body == TEXT("character") && View.Marks.Num() == 1 && TheatreRouteTiming::IsStandingTakeBeats(StandingBeats);
	if (View.Marks.Num() < 2 && !bStandingTake)
	{
		View.PreviewMessage = TEXT("Add a second mark to see a predicted path.");
		RteClearPreview(View);
		return;
	}
	bPreviewPending = true;
	PreviewDueTime = FPlatformTime::Seconds() + FMath::Max(0.f, CVarRoutePreviewDebounce.GetValueOnGameThread());
}

void UTheatreRouteEditService::RunPreview()
{
	if (!View.bValid || SelectedTakePath.IsEmpty())
	{
		return;
	}
	const FString TakePath = SelectedTakePath;
	TWeakObjectPtr<UTheatreRouteEditService> WeakThis(this);
	++NumInFlight;
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, TakePath](bool /*bWasDeferred*/)
	{
		UTheatreRouteEditService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		--Self->NumInFlight;
		if (!Self->View.bValid || Self->SelectedTakePath != TakePath || Self->Observers.Num() == 0)
		{
			return; // superseded while queued
		}
		UTheatreShots* Shot = nullptr;
		FString StagePath, ShotId;
		if (!Self->ResolveContext(Shot, StagePath, ShotId))
		{
			return;
		}
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		// Doc 93 K7: a prop / camera take is previewed by the kinematic evaluator (exactly what its Record writes).
		const bool bKinematic = Self->IsKinematicView();

		check(GUndo == nullptr && !GIsTransacting);
		const double T0 = FPlatformTime::Seconds();
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(bKinematic ? TEXT("querylib.preview_route_kinematic") : TEXT("querylib.preview_route_take_solve"),
			Kwargs, Result, PyError);
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;

		const TSharedPtr<FJsonObject> Root = bOk ? RteAsObject(Result) : nullptr;
		if (!Root.IsValid())
		{
			const FString Message = RteExtractRefusal(PyError);
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit: preview of %s failed (%.0f ms): %s"), *TakePath, Ms, *Message);
			const FString OldTraversals = RteTraversalSignature(Self->View);
			RteClearPreview(Self->View);
			Self->bViewDirty |= OldTraversals != RteTraversalSignature(Self->View);
			Self->View.PreviewMessage = FString::Printf(TEXT("Path prediction unavailable: %s"), *Message);
			Self->DrawLines();
			Self->OnPreviewChanged.Broadcast();
			return;
		}
		// The traversal pill and lines are built, not bound: when what they say changed, the tab rebuilds (next tick, like any view change).
		const FString OldTraversals = RteTraversalSignature(Self->View);
		if (bKinematic)
		{
			Self->MergeKinematicPreview(Root);
		}
		else
		{
			Self->MergePreview(Root);
		}
		Self->bViewDirty |= OldTraversals != RteTraversalSignature(Self->View);
		// Not ok: say why (the card's own line), never a bare "solve failed" - a prop / camera take is not solved at all.
		const FString Outcome = Self->View.bPreviewOk ? FString(TEXT("ok"))
			: FString::Printf(TEXT("%s - %s"), bKinematic ? TEXT("won't record") : TEXT("solve failed"),
				Self->View.PreviewMessage.IsEmpty() ? TEXT("no reason given") : *Self->View.PreviewMessage);
		UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: preview of %s: %s, %.1f s total, %d mark(s) (%.0f ms)"),
			*TakePath, *Outcome, Self->View.PredictedTotalSeconds, Self->View.Marks.Num(), Ms);
		Self->DrawLines();
		Self->OnPreviewChanged.Broadcast();
	});
}

void UTheatreRouteEditService::MergePreview(const TSharedPtr<FJsonObject>& Root)
{
	MergeSolvePreview(Root, View);
}

void UTheatreRouteEditService::ClearSolvePreview(FTheatreRouteTakeView& V)
{
	RteClearPreview(V);
}

void UTheatreRouteEditService::CarrySolvePreview(const FTheatreRouteTakeView& Old, FTheatreRouteTakeView& New)
{
	RteCarryPreview(Old, New);
}

void UTheatreRouteEditService::MergeSolvePreview(const TSharedPtr<FJsonObject>& Root, FTheatreRouteTakeView& Target)
{
	// The tray's merge, unchanged, now over any take view (Target, not View: a static must not shadow the member).
	if (!Root.IsValid())
	{
		RteClearPreview(Target);
		return;
	}
	RteClearPreview(Target);
	Target.bHasPreview = true;
	Root->TryGetBoolField(TEXT("ok"), Target.bPreviewOk);
	if (!Target.bPreviewOk)
	{
		Target.PreviewMessage = FString::Printf(TEXT("Path prediction failed (%s): %s"), *RteStr(Root, TEXT("failed_stage")), *RteStr(Root, TEXT("message")));
		return;
	}
	Target.PreviewMessage.Reset();
	Target.PredictedTotalSeconds = RteNum(Root, TEXT("predicted_total_seconds")).Get(0.0);

	const TArray<TSharedPtr<FJsonValue>>* Poly = nullptr;
	if (Root->TryGetArrayField(TEXT("driven_polyline"), Poly) && Poly)
	{
		for (const TSharedPtr<FJsonValue>& V : *Poly)
		{
			FVector Pt;
			if (RteReadVec(V, Pt))
			{
				Target.Polyline.Add(Pt);
			}
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Marks = nullptr;
	if (Root->TryGetArrayField(TEXT("marks"), Marks) && Marks)
	{
		for (const TSharedPtr<FJsonValue>& MV : *Marks)
		{
			const TSharedPtr<FJsonObject> M = RteAsObject(MV);
			if (!M.IsValid())
			{
				continue;
			}
			const FString Name = RteStr(M, TEXT("name"));
			FTheatreRouteMarkView* Mark = Target.Marks.FindByPredicate([&Name](const FTheatreRouteMarkView& X) { return X.Name == Name; });
			if (!Mark)
			{
				continue;
			}
			Mark->ArriveSeconds = RteNum(M, TEXT("predicted_arrive_seconds"));
			Mark->LeaveSeconds = RteNum(M, TEXT("predicted_leave_seconds"));
			const TSharedPtr<FJsonObject>* TraversalField = nullptr;
			if (M->TryGetObjectField(TEXT("traversal"), TraversalField) && TraversalField)
			{
				RteParseTraversalPreview(*TraversalField, Mark->Traversal);
				// Doc 94 S7: a STOP / GOAL carried far past by its traversal says so on its card, before any bake.
				FTheatreRouteTraversalPreview& T = Mark->Traversal;
				if (T.bJump && T.JumpLanding.IsSet() && Mark->bHasLocation)
				{
					T.LandingOffMarkCm = FVector::Dist2D(T.JumpLanding.GetValue(), Mark->Location);
				}
				TheatreRouteLandingNote::FInput Landing;
				Landing.MarkName = Mark->Name;
				Landing.MarkKind = Mark->Kind;
				Landing.bUsed = T.bUsed;
				Landing.bLandingIsArrival = T.bLandingIsArrival;
				Landing.OffMarkCm = T.LandingOffMarkCm;
				Landing.PastMarkCm = T.LandingPastMarkCm;
				T.LandingNote = TheatreRouteLandingNote::Describe(Landing);
			}
			const TSharedPtr<FJsonObject>* SyncField = nullptr;
			if (Mark->Sync.bSet && M->TryGetObjectField(TEXT("sync"), SyncField) && SyncField)
			{
				RteParseSyncPreview(*SyncField, Mark->Sync); // doc 94 S4: the "Arrive with" status line
			}
			const TArray<TSharedPtr<FJsonValue>>* Caveats = nullptr;
			if (M->TryGetArrayField(TEXT("arrive_caveats"), Caveats) && Caveats)
			{
				for (const TSharedPtr<FJsonValue>& C : *Caveats)
				{
					Mark->ArriveCaveats.Add(C->AsString());
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
			if (M->TryGetArrayField(TEXT("beats"), Beats) && Beats)
			{
				for (const TSharedPtr<FJsonValue>& BV : *Beats)
				{
					const TSharedPtr<FJsonObject> B = RteAsObject(BV);
					if (!B.IsValid())
					{
						continue;
					}
					const FString BeatName = RteStr(B, TEXT("name"));
					FTheatreRouteBeatView* Beat = Mark->Beats.FindByPredicate([&BeatName](const FTheatreRouteBeatView& X) { return X.Name == BeatName; });
					if (!Beat)
					{
						continue;
					}
					Beat->Status = RteStr(B, TEXT("status"));
					Beat->StatusReason = RteStr(B, TEXT("reason"));
					// Another agent is adding these two to the preview. SHOWN when present, HIDDEN when absent: never guessed.
					Beat->OffsetSeconds = RteNum(B, TEXT("offset_seconds"));
					Beat->PreviewDurationSeconds = RteNum(B, TEXT("duration_seconds"));
					// Doc 95 "As built (beats after a get-up)", additive: absent = false / unset.
					Beat->bPreviewAfterGetUp = false;
					B->TryGetBoolField(TEXT("after_get_up"), Beat->bPreviewAfterGetUp);
					Beat->PreviewApproxOffsetSeconds = RteNum(B, TEXT("approx_offset_seconds"));
					// Doc 95 C3: the paired beat's preview block (TheatreBlockingPair::PreviewOf reads it); absent = none, never guessed.
					Beat->PreviewPairJson.Reset();
					const TSharedPtr<FJsonObject>* PairField = nullptr;
					if (B->TryGetObjectField(TEXT("pair"), PairField) && PairField && PairField->IsValid())
					{
						Beat->PreviewPairJson = *PairField;
					}
				}
			}
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Legs = nullptr;
	if (Root->TryGetArrayField(TEXT("legs"), Legs) && Legs)
	{
		for (const TSharedPtr<FJsonValue>& LV : *Legs)
		{
			const TSharedPtr<FJsonObject> L = RteAsObject(LV);
			if (!L.IsValid())
			{
				continue;
			}
			// to_mark is a mark name (or, tolerated, its index).
			FTheatreRouteMarkView* Mark = nullptr;
			FString ToName;
			if (L->TryGetStringField(TEXT("to_mark"), ToName))
			{
				Mark = Target.Marks.FindByPredicate([&ToName](const FTheatreRouteMarkView& X) { return X.Name == ToName; });
			}
			else if (const TOptional<double> ToIndex = RteNum(L, TEXT("to_mark")))
			{
				const int32 I = static_cast<int32>(ToIndex.GetValue());
				Mark = Target.Marks.IsValidIndex(I) ? &Target.Marks[I] : nullptr;
			}
			if (!Mark)
			{
				continue;
			}
			Mark->LegResolvedGait = RteStr(L, TEXT("gait"));
			Mark->bLegGaitCarried = false;
			L->TryGetBoolField(TEXT("gait_carried"), Mark->bLegGaitCarried);
			Mark->LegSeconds = RteNum(L, TEXT("travel_seconds"));
			Mark->LegSource = RteStr(L, TEXT("travel_source"));
			L->TryGetBoolField(TEXT("infeasible"), Mark->bLegInfeasible);
		}
	}
}

void UTheatreRouteEditService::MergeKinematicPreview(const TSharedPtr<FJsonObject>& Root)
{
	RteClearPreview(View);
	for (FTheatreRouteMarkView& M : View.Marks)
	{
		M.PreviewForward.Reset();
	}
	View.bHasPreview = true;
	Root->TryGetBoolField(TEXT("bakeable"), View.bPreviewOk);
	if (!View.bPreviewOk)
	{
		// Not bakeable: the reason is the card's "won't record" line (the same sentence Record would refuse with).
		View.PreviewMessage = FString::Printf(TEXT("Won't record: %s"), *RteStr(Root, TEXT("reason")));
		return;
	}
	View.PreviewMessage.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Poly = nullptr;
	if (Root->TryGetArrayField(TEXT("polyline"), Poly) && Poly)
	{
		for (const TSharedPtr<FJsonValue>& V : *Poly)
		{
			FVector Pt;
			if (RteReadVec(V, Pt))
			{
				View.Polyline.Add(Pt);
			}
		}
	}
	// Doc 100 G5: a Follow ground take's preview says where each mark sits on the terrain (`ground.marks[].ground_z`, the prop's
	// origin, UE cm); a free take reports `ground: null`. Read defensively: absent / null = not known, never guessed.
	const TSharedPtr<FJsonObject>* GroundField = nullptr;
	if (Root->TryGetObjectField(TEXT("ground"), GroundField) && GroundField && GroundField->IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* GroundMarks = nullptr;
		if ((*GroundField)->TryGetArrayField(TEXT("marks"), GroundMarks) && GroundMarks)
		{
			for (const TSharedPtr<FJsonValue>& GV : *GroundMarks)
			{
				const TSharedPtr<FJsonObject> G = RteAsObject(GV);
				const FString Name = G.IsValid() ? RteStr(G, TEXT("mark")) : FString();
				if (FTheatreRouteMarkView* Mark = View.Marks.FindByPredicate([&Name](const FTheatreRouteMarkView& X) { return X.Name == Name; }))
				{
					Mark->PreviewGroundZ = RteNum(G, TEXT("ground_z"));
				}
			}
		}
	}
	// 2026-11-04: what ground clearance (camera) and bank into turns (prop) did - the card's amber lines. The sentences are Python's;
	// only the first letter is raised. Absent / null = nothing to say (a take without the feature, an older theatre_py).
	{
		const auto AddNote = [this](const FString& Prefix, const FString& Text)
		{
			if (!Text.IsEmpty())
			{
				View.KinematicNotes.Add(Prefix.IsEmpty() ? Text.Left(1).ToUpper() + Text.Mid(1) : Prefix + Text);
			}
		};
		const TSharedPtr<FJsonObject>* ClearanceField = nullptr;
		if (Root->TryGetObjectField(TEXT("clearance"), ClearanceField) && ClearanceField && ClearanceField->IsValid())
		{
			AddNote(FString(), RteStr(*ClearanceField, TEXT("summary")));
			AddNote(TEXT("Ground clearance not checked: "), RteStr(*ClearanceField, TEXT("skipped")));
		}
		const TSharedPtr<FJsonObject>* BankField = nullptr;
		if (Root->TryGetObjectField(TEXT("bank"), BankField) && BankField && BankField->IsValid())
		{
			AddNote(TEXT("Bank: "), RteStr(*BankField, TEXT("summary")));
		}
	}
	// frames / forward run over every frame of the shot from its first (frame_step 1): a mark's forward is the sample nearest its
	// arrival, index = arrive seconds * fps. No fps reported = no forwards (never a guessed rate).
	const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Forward = nullptr;
	Root->TryGetArrayField(TEXT("frames"), Frames);
	Root->TryGetArrayField(TEXT("forward"), Forward);
	const TOptional<double> FrameRate = RteNum(Root, TEXT("fps"));
	const TArray<TSharedPtr<FJsonValue>>* Schedule = nullptr;
	if (Root->TryGetArrayField(TEXT("schedule"), Schedule) && Schedule)
	{
		for (const TSharedPtr<FJsonValue>& SV : *Schedule)
		{
			const TSharedPtr<FJsonObject> Row = RteAsObject(SV);
			if (!Row.IsValid())
			{
				continue;
			}
			const FString Name = RteStr(Row, TEXT("mark"));
			FTheatreRouteMarkView* Mark = View.Marks.FindByPredicate([&Name](const FTheatreRouteMarkView& X) { return X.Name == Name; });
			if (!Mark)
			{
				continue;
			}
			Mark->ArriveSeconds = RteNum(Row, TEXT("arrive_seconds"));
			Mark->LeaveSeconds = RteNum(Row, TEXT("leave_seconds"));
			View.PredictedTotalSeconds = FMath::Max(View.PredictedTotalSeconds, Mark->ArriveSeconds.Get(0.0));
			if (Frames && Forward && FrameRate.IsSet() && Mark->ArriveSeconds.IsSet() && Forward->Num() == Frames->Num() && Frames->Num() > 0)
			{
				const int32 Index = FMath::Clamp(FMath::RoundToInt(Mark->ArriveSeconds.GetValue() * FrameRate.GetValue()), 0, Frames->Num() - 1);
				FVector F;
				if (RteReadVec((*Forward)[Index], F))
				{
					Mark->PreviewForward = F;
				}
			}
		}
	}
}

// =========================================================================================================
// Writing: ONE apply_manual_route_edit call, ONE FCommandChange
// =========================================================================================================

void UTheatreRouteEditService::SubmitEdit(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label)
{
	FTheatreRouteEditStep Step;
	Step.Cmd = Cmd;
	Step.Kwargs = Kwargs;
	SubmitSteps({ Step }, Label);
}

void UTheatreRouteEditService::SubmitSteps(const TArray<FTheatreRouteEditStep>& Steps, const FText& Label)
{
	if (Steps.Num() == 0)
	{
		return;
	}
	FString LockedWhy;
	if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
	{
		// Refused at submission, never queued (the GenAnim rule): the editor is on fake time.
		SetRefusal(FString::Printf(TEXT("Cannot edit now: %s"), *LockedWhy));
		RtePostNotification(FText::Format(LOCTEXT("EditLocked", "Cannot edit now: {0}"), FText::FromString(LockedWhy)), true);
		return;
	}
	UTheatreShots* SubmitShot = nullptr;
	FString SubmitStagePath, SubmitShotId;
	if (!ResolveContext(SubmitShot, SubmitStagePath, SubmitShotId))
	{
		SetRefusal(TEXT("Cannot edit: no shot is open."));
		return;
	}
	for (const FTheatreRouteEditStep& Step : Steps)
	{
		if (!Step.Kwargs.IsValid())
		{
			SetRefusal(FString::Printf(TEXT("internal: the edit step %s has no arguments; nothing was written."), *Step.Cmd));
			return;
		}
		// doc 94 s16 point 5: the row-sync atomic has no take_path parameter; an injected one is a TypeError that refuses the whole batch.
		// Doc 129: apply_route_loosen (take_paths + leader_take_path) has none either.
		if (!Step.Kwargs->HasField(TEXT("take_path")) && Step.Cmd != TEXT("animlib.create_route_take")
			&& Step.Cmd != TEXT("animlib.apply_route_row_sync") && Step.Cmd != TEXT("animlib.apply_route_loosen"))
		{
			if (SelectedTakePath.IsEmpty())
			{
				SetRefusal(TEXT("Cannot edit: no Route take is selected."));
				return;
			}
			Step.Kwargs->SetStringField(TEXT("take_path"), SelectedTakePath);
		}
	}
	// A multi-take batch (a group row) returns the LAST step's result, which need not be the tray's take: re-read the tray's take when any
	// step wrote it and the returned view is another take's (else the tab would keep showing the take as it was before the edit).
	const bool bTouchesSelected = Steps.ContainsByPredicate([this](const FTheatreRouteEditStep& S)
	{
		if (!S.Kwargs.IsValid())
		{
			return false;
		}
		FString TakePath;
		if ((S.Kwargs->TryGetStringField(TEXT("take_path"), TakePath) && TakePath == SelectedTakePath)
			|| (S.Kwargs->TryGetStringField(TEXT("leader_take_path"), TakePath) && TakePath == SelectedTakePath))
		{
			return true;
		}
		// Doc 129: apply_route_loosen names its members in take_paths; apply_route_row_sync names its followers in rows[].followers[].take_path
		// (the leader above). A group press writes the selected take through either, with no take_path of its own.
		const TArray<TSharedPtr<FJsonValue>>* TakePaths = nullptr;
		if (S.Kwargs->TryGetArrayField(TEXT("take_paths"), TakePaths) && TakePaths)
		{
			for (const TSharedPtr<FJsonValue>& V : *TakePaths)
			{
				if (V.IsValid() && V->TryGetString(TakePath) && TakePath == SelectedTakePath)
				{
					return true;
				}
			}
		}
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (S.Kwargs->TryGetArrayField(TEXT("rows"), Rows) && Rows)
		{
			for (const TSharedPtr<FJsonValue>& RowValue : *Rows)
			{
				const TSharedPtr<FJsonObject> Row = RteAsObject(RowValue);
				const TArray<TSharedPtr<FJsonValue>>* Followers = nullptr;
				if (!Row.IsValid() || !Row->TryGetArrayField(TEXT("followers"), Followers) || !Followers)
				{
					continue;
				}
				for (const TSharedPtr<FJsonValue>& FollowerValue : *Followers)
				{
					const TSharedPtr<FJsonObject> Follower = RteAsObject(FollowerValue);
					if (Follower.IsValid() && Follower->TryGetStringField(TEXT("take_path"), TakePath) && TakePath == SelectedTakePath)
					{
						return true;
					}
				}
			}
		}
		return false;
	});
	// The response's cmd / result are the LAST step's (apply_manual_route_edit); the log names every step.
	const FString Cmd = Steps.Last().Cmd;
	FString CmdLog;
	for (const FTheatreRouteEditStep& Step : Steps)
	{
		CmdLog += (CmdLog.IsEmpty() ? TEXT("") : TEXT(" + ")) + Step.Cmd;
	}

	const FString Key = RteShotKey(SubmitStagePath, SubmitShotId);
	const FString LabelString = Label.ToString();
	LastRefusal.Reset();
	++NumInFlight;
	bViewDirty = true;

	TWeakObjectPtr<UTheatreRouteEditService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, Steps, Cmd, CmdLog, LabelString, Key, bTouchesSelected](bool bWasDeferred)
	{
		UTheatreRouteEditService* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		struct FDone
		{
			UTheatreRouteEditService* S;
			~FDone() { --S->NumInFlight; S->bViewDirty = true; }
		} Done{ Self };

		UTheatreShots* Shot = nullptr;
		FString StagePath, ShotId;
		if (!Self->ResolveContext(Shot, StagePath, ShotId) || RteShotKey(StagePath, ShotId) != Key)
		{
			Self->SetRefusal(TEXT("The shot changed while this edit waited; it was not applied."));
			return;
		}

		const TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("stage_path"), StagePath);
		Payload->SetStringField(TEXT("shot"), ShotId);
		if (Steps.Num() == 1)
		{
			// One atomic: the original cmd / kwargs wire shape, unchanged.
			Payload->SetStringField(TEXT("cmd"), Cmd);
			Payload->SetObjectField(TEXT("kwargs"), Steps[0].Kwargs);
		}
		else
		{
			// Several: ONE capture, all-or-nothing, ONE layers diff -> ONE undo step below.
			TArray<TSharedPtr<FJsonValue>> StepValues;
			for (const FTheatreRouteEditStep& Step : Steps)
			{
				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("cmd"), Step.Cmd);
				Entry->SetObjectField(TEXT("kwargs"), Step.Kwargs);
				StepValues.Add(MakeShared<FJsonValueObject>(Entry));
			}
			Payload->SetArrayField(TEXT("steps"), StepValues);
		}

		check(GUndo == nullptr && !GIsTransacting);
		const double T0 = FPlatformTime::Seconds();
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("animlib.apply_manual_route_edit"), Payload, Result, PyError);
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;

		const TSharedPtr<FJsonObject> Root = bOk ? RteAsObject(Result) : nullptr;
		if (!Root.IsValid())
		{
			// REFUSED (or failed): the atomic raised, apply_manual_route_edit rolled the layers back exactly, nothing changed.
			// The message is Python's own - shown inline in the tab and as a toast, never swallowed.
			const FString Message = bOk ? FString(TEXT("the edit returned no result")) : RteExtractRefusal(PyError);
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit REFUSED: %s '%s' (%.0f ms): %s"), *CmdLog, *LabelString, Ms, *Message);
			Self->SetRefusal(Message);
			RtePostNotification(FText::Format(LOCTEXT("EditRefused", "Route edit refused: {0}"), FText::FromString(Message)), true);
			// A refused handle drag snaps back to where USD says the mark is.
			Self->SyncHandles(FString());
			return;
		}

		// ---- the undo step: every changed file's before/after block, recorded AFTER the write (doc 55 PF6) ----
		TUniquePtr<FTheatreRouteEditChange> Change = MakeUnique<FTheatreRouteEditChange>();
		Change->StagePath = StagePath;
		Change->ShotId = ShotId;
		Change->Label = LabelString;
		const TArray<TSharedPtr<FJsonValue>>* LayerValues = nullptr;
		if (Root->TryGetArrayField(TEXT("layers"), LayerValues) && LayerValues)
		{
			for (const TSharedPtr<FJsonValue>& LV : *LayerValues)
			{
				const TSharedPtr<FJsonObject> L = RteAsObject(LV);
				if (!L.IsValid())
				{
					continue;
				}
				FRteLayerSnapshot Snap;
				Snap.Path = RteStr(L, TEXT("path"));
				Snap.Kind = RteStr(L, TEXT("kind"));
				Snap.Order = static_cast<int32>(RteNum(L, TEXT("order")).Get(0.0));
				Snap.BeforeText = RteStr(L, TEXT("before_text"));
				Snap.AfterText = RteStr(L, TEXT("after_text"));
				Snap.BeforeKey = RteStr(L, TEXT("before_key"));
				Snap.AfterKey = RteStr(L, TEXT("after_key"));
				Change->Layers.Add(MoveTemp(Snap));
			}
		}
		Change->Generation = RteGetUndoGeneration(Key);

		const int32 NumLayers = Change->Layers.Num();
		bool bUndoable = false;
		if (NumLayers > 0)
		{
			FScopedTransaction Transaction(FText::Format(LOCTEXT("EditTransaction", "Route edit: {0}"), FText::FromString(LabelString)));
			if (GUndo)
			{
				GUndo->StoreUndo(Self, MoveTemp(Change));
				bUndoable = true;
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* Unsaved = nullptr;
		if (Root->TryGetArrayField(TEXT("unsaved"), Unsaved) && Unsaved && Unsaved->Num() > 0)
		{
			FString Detail;
			for (const TSharedPtr<FJsonValue>& U : *Unsaved)
			{
				const TSharedPtr<FJsonObject> UO = RteAsObject(U);
				Detail += FString::Printf(TEXT("%s: %s\n"), *RteStr(UO, TEXT("path")), *RteStr(UO, TEXT("error")));
			}
			UE_LOG(LogTheatreRouteEdit, Error, TEXT("route edit '%s': %d file(s) could not be saved: %s"), *LabelString, Unsaved->Num(), *Detail);
			RtePostNotification(FText::Format(LOCTEXT("EditPartialSave", "Route edit applied in memory, but a file could not be saved:\n{0}"), FText::FromString(Detail)), true, 12.f);
		}

		// ---- the view: the atomic returned the updated take (no extra read). A create switches the tab to the new take. ----
		const TSharedPtr<FJsonObject> TakeJson = RteAsObject(Root->TryGetField(TEXT("result")));
		const FString ReturnedTake = RteStr(TakeJson, TEXT("take_path"));
		if (Cmd == TEXT("animlib.create_route_take") && !ReturnedTake.IsEmpty())
		{
			Self->SetMarkPlacementArmed(false); // the tab switches to the new take: placing never carries over to it
			Self->SelectedTakePath = ReturnedTake;
			Self->SelectedTakeByPrim.Add(Self->ObservedPrim, ReturnedTake);
			Self->SelectedMark.Reset();
			Self->View = FTheatreRouteTakeView();
		}
		bool bViewApplied = false;
		if (!ReturnedTake.IsEmpty() && ReturnedTake == Self->SelectedTakePath)
		{
			bViewApplied = Self->ApplyTakeView(TakeJson);
		}

		UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: %s '%s' ok in %.0f ms%s: %d file(s) changed, undo step %s"),
			*CmdLog, *LabelString, Ms, bWasDeferred ? TEXT(" (deferred behind an open transaction)") : TEXT(""), NumLayers, bUndoable ? TEXT("recorded") : TEXT("NOT recorded"));
		if (!bUndoable && NumLayers > 0)
		{
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit '%s' applied but is not undoable (no transaction is available)"), *LabelString);
		}

		// ---- mandated: refresh the Route projection (its notice-driven twin is now skipped; see TheatreRouteTake.cpp) ----
		TheatreRoute::RefreshProjection(Shot);
		Self->HandleProjectionChanged();   // selector signature only; NumInFlight > 0 so no re-read
		Self->RecordBaselineHash();

		if (NumLayers > 0)
		{
			if (UTheatreBlockingProposalService* Proposal = UTheatreBlockingProposalService::Get())
			{
				if (Proposal->GetView().bValid)
				{
					Self->bProposalMayBeRefused = true;
				}
			}
		}

		if (bViewApplied)
		{
			Self->SchedulePreview();
		}
		else if (Self->SelectedTakePath == ReturnedTake || Cmd == TEXT("animlib.create_route_take") || bTouchesSelected)
		{
			Self->bReloadQueued = true; // the returned view did not parse: fall back to ONE read
		}
		Self->SyncHandles(FString());
		Self->DrawLines();
	});
}

// =========================================================================================================
// Tick: queued reload, handle drag END, selection, debounced preview
// =========================================================================================================

bool UTheatreRouteEditService::TickWork(float /*DeltaTime*/)
{
	if (Observers.Num() == 0)
	{
		TickHandle.Reset();
		return false;
	}

	// The shot changed under the tab: rebind to the new one (a pointer compare; no Python, no path work per frame).
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* CurrentShot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (CurrentShot != LastSeenShot.Get())
		{
			ObservedPrim.Reset(); // force ObservedChanged to rebuild its binding
			SelectedTakePath.Reset();
			ObservedChanged();
		}
	}

	if (bProposalMayBeRefused)
	{
		const UTheatreBlockingProposalService* Proposal = UTheatreBlockingProposalService::Get();
		if (!Proposal || !Proposal->GetView().bValid)
		{
			bProposalMayBeRefused = false;
			bViewDirty = true;
		}
	}

	if (bEventKindsQueued && NumInFlight == 0)
	{
		bEventKindsQueued = false;
		++NumInFlight;
		TWeakObjectPtr<UTheatreRouteEditService> WeakThis(this);
		TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis](bool /*bWasDeferred*/)
		{
			if (UTheatreRouteEditService* Self = WeakThis.Get())
			{
				--Self->NumInFlight;
				Self->LoadEventKindsNow();
				Self->bViewDirty = true;
			}
		});
	}

	if (bReloadQueued && NumInFlight == 0)
	{
		bReloadQueued = false;
		++NumInFlight;
		TWeakObjectPtr<UTheatreRouteEditService> WeakThis(this);
		TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis](bool /*bWasDeferred*/)
		{
			if (UTheatreRouteEditService* Self = WeakThis.Get())
			{
				--Self->NumInFlight;
				Self->ReloadNow();
				Self->bViewDirty = true;
			}
		});
	}

	PollSelection();

	// Hand edits: a handle the user dragged commits on drag END only (every commit is a write + a re-read). "End" = the handle is
	// off its mark, no mouse button is down and no transaction is open (the gizmo drag holds one) - BA3b's polling, because
	// OnEndObjectMovement is unverified in Theatre.exe.
	if (Handles.Num() > 0 && NumInFlight == 0 && !RteIsMouseDown() && GUndo == nullptr && !GIsTransacting)
	{
		struct FDrag { FString MarkName; FVector Location; };
		TArray<FDrag> Drags;
		for (const FHandle& H : Handles)
		{
			ATheatreGhostActor* A = H.Actor.Get();
			if (A && !H.bCommitInFlight && !A->GetActorLocation().Equals(H.Expected, 0.5))
			{
				// A derived mark (SetMarkLock): refused - the handle goes back to the mark and the reason is shown; nothing is written.
				const FString Lock = GetMarkLockReason(View.TakePath, H.MarkName);
				if (!Lock.IsEmpty())
				{
					UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: handle drag of %s refused (locked): %s"), *H.MarkName, *Lock);
					A->SetActorLocation(H.Expected);
					RtePostNotification(FText::FromString(Lock), /*bFailure*/ true, 6.f);
					continue;
				}
				Drags.Add({ H.MarkName, A->GetActorLocation() });
			}
		}
		for (const FDrag& D : Drags)
		{
			CommitHandleDrag(D.MarkName, D.Location);
		}
	}

	// Debounced preview.
	if (bPreviewPending && !RteIsMouseDown() && NumInFlight == 0 && FPlatformTime::Seconds() >= PreviewDueTime)
	{
		bPreviewPending = false;
		RunPreview();
	}

	if (bViewDirty)
	{
		bViewDirty = false;
		OnViewChanged.Broadcast();
	}
	return true;
}

// =========================================================================================================
// Handles (real-mark ghosts) + lines
// =========================================================================================================

void UTheatreRouteEditService::SetMarkLock(const FString& TakePath, const FString& MarkName, const FString& Reason)
{
	if (TakePath.IsEmpty() || MarkName.IsEmpty())
	{
		return;
	}
	const FString Key = TakePath + TEXT("|") + MarkName;
	if (Reason.IsEmpty())
	{
		MarkLocks.Remove(Key);
	}
	else
	{
		MarkLocks.Add(Key, Reason);
	}
}

void UTheatreRouteEditService::ClearMarkLocks(const FString& TakePath)
{
	const FString Prefix = TakePath + TEXT("|");
	for (auto It = MarkLocks.CreateIterator(); It; ++It)
	{
		if (It.Key().StartsWith(Prefix))
		{
			It.RemoveCurrent();
		}
	}
}

FString UTheatreRouteEditService::GetMarkLockReason(const FString& TakePath, const FString& MarkName) const
{
	const FString* Found = MarkLocks.Find(TakePath + TEXT("|") + MarkName);
	return Found ? *Found : FString();
}

FString UTheatreRouteEditService::FindHandleMark(const AActor* Actor) const
{
	if (Actor)
	{
		for (const FHandle& H : Handles)
		{
			if (H.Actor.Get() == Actor)
			{
				return H.MarkName;
			}
		}
	}
	return FString();
}

void UTheatreRouteEditService::DestroyHandles()
{
	for (FHandle& H : Handles)
	{
		if (ATheatreGhostActor* A = H.Actor.Get())
		{
			// The selected mark's handle was the editor selection: its replacement (SyncHandles, after a re-read) is selected again.
			if (A->IsSelected() && H.MarkName == SelectedMark && !SelectedMark.IsEmpty())
			{
				bSelectHandlePending = true;
			}
			A->Destroy();
		}
	}
	Handles.Reset();
}

void UTheatreRouteEditService::SyncHandles(const FString& ForceMark)
{
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (Observers.Num() == 0 || !View.bValid || !GEditor || CVarRouteHandles.GetValueOnGameThread() == 0
		|| (View.Body != TEXT("character") && !IsKinematicView()) || !ResolveContext(Shot, StagePath, ShotId)
		|| (bHandlesSuppressed && HandlesOwnedPrims.Contains(View.PrimPath)))
	{
		DestroyHandles();
		return;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	AUsdStageActor* StageActor = Shot->GetUsdStageActor().Get();
	if (!World)
	{
		return;
	}

	// Drop handles whose mark is gone.
	for (int32 Index = Handles.Num() - 1; Index >= 0; --Index)
	{
		const FTheatreRouteMarkView* Mark = View.FindMark(Handles[Index].MarkName);
		if (!Mark || !Mark->bHasLocation || !Handles[Index].Actor.IsValid())
		{
			if (ATheatreGhostActor* A = Handles[Index].Actor.Get())
			{
				A->Destroy();
			}
			Handles.RemoveAt(Index);
		}
	}

	for (const FTheatreRouteMarkView& Mark : View.Marks)
	{
		if (!Mark.bHasLocation)
		{
			continue;
		}
		if (FHandle* Existing = Handles.FindByPredicate([&Mark](const FHandle& H) { return H.MarkName == Mark.Name; }))
		{
			if (Existing->bCommitInFlight)
			{
				continue;
			}
			ATheatreGhostActor* A = Existing->Actor.Get();
			// Move it to where USD says the mark is, unless the user has a drag the commit has not picked up yet.
			const bool bUntouched = A && A->GetActorLocation().Equals(Existing->Expected, 0.5);
			if (A && (bUntouched || ForceMark == TEXT("*") || ForceMark == Mark.Name))
			{
				A->SetActorLocation(Mark.Location);
				Existing->Expected = Mark.Location;
			}
			continue;
		}

		// The prim's generated component, or the nearest ancestor that has one.
		USceneComponent* Slot = nullptr;
		FString Prim = View.PrimPath;
		for (int32 Up = 0; StageActor && !Slot && !Prim.IsEmpty() && Up < 4; ++Up)
		{
			Slot = StageActor->GetGeneratedComponent(Prim);
			Prim = Prim.Left(FMath::Max(0, Prim.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd)));
		}
		if (!Slot)
		{
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit: no handle for %s on %s: the stage has no generated component for the prim (the mark is drawn as a marker only and cannot be dragged)"),
				*Mark.Name, *View.PrimPath);
			continue;
		}

		FActorSpawnParameters SpawnParams;
		// Assignment, not |=: the default RF_Transactional is dropped, exactly as GenAnim's mark handles do (doc 55 PF5: "a
		// transactional handle would give Ctrl+Z a 'Move Actor' step that moves the handle without the mark"). Here that step would
		// sit UNDER the route edit's, so a drag would cost two Ctrl+Z, and a Ctrl+Y of it would move the ghost off its mark for the
		// drag-end poll to commit as a NEW move. Reasoned from PF5, not yet observed in choreoGRAPH: the lead's build confirms it.
		SpawnParams.ObjectFlags = RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ATheatreGhostActor* Ghost = World->SpawnActor<ATheatreGhostActor>(ATheatreGhostActor::StaticClass(),
			FTransform(Slot->GetComponentQuat(), Mark.Location), SpawnParams);
		if (!Ghost)
		{
			continue;
		}
		FTheatreGhostStyle Style;
		Style.Colour = RteColourHandle;
		Style.bSelectable = true; // the whole point: the user drags it
		if (!Ghost->BuildFromComponentTree(Slot, Style))
		{
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit: no handle for %s on %s: nothing renderable under the prim's component"), *Mark.Name, *View.PrimPath);
			Ghost->Destroy();
			continue;
		}
#if WITH_EDITOR
		Ghost->SetActorLabel(FString::Printf(TEXT("Route handle %s (%s)"), *Mark.Name, *RteLastSegment(View.PrimPath)));
#endif
		FHandle H;
		H.Actor = Ghost;
		H.MarkName = Mark.Name;
		H.Expected = Mark.Location;
		Handles.Add(MoveTemp(H));
	}

	// A card was picked before its handle existed, or the selected handle was respawned: select it now.
	if (bSelectHandlePending)
	{
		if (SelectedMark.IsEmpty())
		{
			bSelectHandlePending = false;
		}
		else if (Handles.ContainsByPredicate([this](const FHandle& X) { return X.MarkName == SelectedMark && X.Actor.IsValid(); }))
		{
			SelectHandleInViewport(SelectedMark);
		}
	}
}

void UTheatreRouteEditService::PollSelection()
{
	if (Handles.Num() == 0 || !GEditor)
	{
		return;
	}
	USelection* Selected = GEditor->GetSelectedActors();
	if (!Selected)
	{
		return;
	}
	FString Sig;
	FString PickedMark;
	for (FSelectionIterator It(*Selected); It; ++It)
	{
		if (const ATheatreGhostActor* Ghost = Cast<ATheatreGhostActor>(*It))
		{
			for (const FHandle& H : Handles)
			{
				if (H.Actor.Get() == Ghost)
				{
					Sig += H.MarkName + TEXT(";");
					PickedMark = H.MarkName;
				}
			}
		}
	}
	// React to the selection CHANGING (a click on a handle), not to its steady state: a mark picked in the tray must not be
	// flipped back to a handle that merely stays selected.
	if (Sig != LastSelectionSig)
	{
		LastSelectionSig = Sig;
		if (!PickedMark.IsEmpty())
		{
			// The viewport picked it: the card follows (no editor selection change - the user's click already made it), and the gizmo
			// becomes Move so the handle is ready to drag even if the user was in Select / Rotate / Scale.
			bSelectHandlePending = false;
			SetSelectedMarkInternal(PickedMark);
			SetMoveGizmo();
		}
	}
}

void UTheatreRouteEditService::CommitHandleDrag(const FString& MarkName, const FVector& NewLocation)
{
	FHandle* H = Handles.FindByPredicate([&MarkName](const FHandle& X) { return X.MarkName == MarkName; });
	if (!H)
	{
		return;
	}
	H->bCommitInFlight = true;
	H->Expected = NewLocation;

	TArray<TSharedPtr<FJsonValue>> Location;
	Location.Add(MakeShared<FJsonValueNumber>(NewLocation.X));
	Location.Add(MakeShared<FJsonValueNumber>(NewLocation.Y));
	Location.Add(MakeShared<FJsonValueNumber>(NewLocation.Z));
	const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
	Kwargs->SetStringField(TEXT("mark_name"), MarkName);
	Kwargs->SetArrayField(TEXT("location"), Location);

	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: handle drag END %s -> (%.1f, %.1f, %.1f)"), *MarkName, NewLocation.X, NewLocation.Y, NewLocation.Z);
	TArray<FTheatreRouteEditStep> Steps;
	{
		FTheatreRouteEditStep Move;
		Move.Cmd = TEXT("animlib.set_route_mark");
		Move.Kwargs = Kwargs;
		Steps.Add(MoveTemp(Move));
	}
	// A traversal pin depends on its obstacle mark and the mark before it only: re-pin this mark's own traversal and the next
	// mark's, against the view as it will be after the move, in the SAME edit (one Ctrl+Z restores the mark and the pins).
	const int32 MarkIndex = View.Marks.IndexOfByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	if (MarkIndex != INDEX_NONE)
	{
		FTheatreRouteTakeView After = View;
		After.Marks[MarkIndex].Location = NewLocation;
		After.Marks[MarkIndex].bHasLocation = true;
		TArray<FString> Affected = { MarkName };
		if (After.Marks.IsValidIndex(MarkIndex + 1))
		{
			Affected.Add(After.Marks[MarkIndex + 1].Name);
		}
		AppendRepinSteps(After, Affected, Steps);
	}
	SubmitSteps(Steps, Steps.Num() > 1
		? FText::Format(LOCTEXT("MoveMarkRepin", "Move mark {0} (re-pin {1} traversal(s))"), FText::FromString(MarkName), FText::AsNumber(Steps.Num() - 1))
		: FText::Format(LOCTEXT("MoveMark", "Move mark {0}"), FText::FromString(MarkName)));

	// SubmitEdit normally ran synchronously; if it was queued behind an open transaction it runs later. Either way this closure
	// is FIFO behind it: drop the in-flight flag and put the handle where USD says the mark is - the dragged spot on success,
	// the old spot when the edit was refused (the snap-back).
	TWeakObjectPtr<UTheatreRouteEditService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, MarkName](bool /*bWasDeferred*/)
	{
		if (UTheatreRouteEditService* Self = WeakThis.Get())
		{
			if (FHandle* Late = Self->Handles.FindByPredicate([&MarkName](const FHandle& X) { return X.MarkName == MarkName; }))
			{
				Late->bCommitInFlight = false;
			}
			Self->SyncHandles(MarkName);
		}
	});
}

void UTheatreRouteEditService::SubmitRemoveMark(const FString& MarkName, const FText& Label)
{
	TArray<FTheatreRouteEditStep> Steps;
	{
		FTheatreRouteEditStep Remove;
		Remove.Cmd = TEXT("animlib.remove_route_mark");
		Remove.Kwargs = MakeShared<FJsonObject>();
		Remove.Kwargs->SetStringField(TEXT("mark_name"), MarkName);
		Steps.Add(MoveTemp(Remove));
	}
	// The mark after the deleted one gets a new previous mark: its traversal pin is re-derived in the same edit.
	const int32 MarkIndex = View.Marks.IndexOfByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	if (MarkIndex != INDEX_NONE && View.Marks.IsValidIndex(MarkIndex + 1))
	{
		FTheatreRouteTakeView After = View;
		const FString NextName = After.Marks[MarkIndex + 1].Name;
		After.Marks.RemoveAt(MarkIndex);
		AppendRepinSteps(After, { NextName }, Steps);
	}
	SubmitSteps(Steps, Label);
}

void UTheatreRouteEditService::SubmitSuggestedTraversal(const FString& MarkName, const FString& Kind)
{
	// Doc 89 "DETECT AND SUGGEST". The crossing needs a mark ON the obstacle, and the suggestion's two marks are both off it, so
	// accepting adds that mark. Chosen reading (not in the ruling's words): the new mark sits at the MIDPOINT of where the straight
	// leg crosses the footprint, at the obstacle's top - on the line, so the approach and the exit are collinear, and the vault is
	// centred on the obstacle the way a director dropping the mark there would have it. Never a click-order or a different leg.
	const int32 MarkIndex = View.Marks.IndexOfByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	if (!View.bValid || MarkIndex <= 0)
	{
		ReportInputError(FString::Printf(TEXT("Not written: %s is not a mark with a leg into it in the selected take."), *MarkName));
		return;
	}
	const FTheatreRouteMarkView& To = View.Marks[MarkIndex];
	const FTheatreRouteMarkView& From = View.Marks[MarkIndex - 1];
	if (Kind != TEXT("vault") && Kind != TEXT("hurdle"))
	{
		ReportInputError(FString::Printf(TEXT("Not written: '%s' is not something a leg is passed over with (vault or hurdle)."), *Kind));
		return;
	}
	if (!To.Traversal.bSuggested || To.Traversal.SuggestionObstaclePath.IsEmpty())
	{
		ReportInputError(FString::Printf(TEXT("Not written: the preview no longer offers a vault on the leg into %s."), *MarkName));
		return;
	}
	if (!To.bHasLocation || !From.bHasLocation)
	{
		ReportInputError(FString::Printf(TEXT("Not written: %s or the mark before it has no location."), *MarkName));
		return;
	}
	if (View.NextSerial < 1)
	{
		ReportInputError(TEXT("Not written: the take view does not report its serial counter, so the new mark cannot be named."));
		return;
	}
	const UTheatreShots* Shot = BoundShot.Get();
	const AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	if (!StageActor)
	{
		ReportInputError(TEXT("Not written: no stage is open to measure the obstacle on."));
		return;
	}
	const FString ObstaclePath = To.Traversal.SuggestionObstaclePath;
	const FString NewName = FString::Printf(TEXT("m%03d"), View.NextSerial);
	// 2026-10-14: the new mark and its pin come from TheatreRouteTraversal::ComputeSuggestedPassAccept - the SAME function the preview's
	// agent-facing "suggestion.accept" is computed with, so this Accept and the choreoGRAPH agent's can never disagree. (The midpoint rule
	// and RteComputePin's pin, moved there verbatim.)
	TheatreRouteTraversal::FSuggestedPassAccept Accept;
	FString Why;
	switch (TheatreRouteTraversal::ComputeSuggestedPassAccept(StageActor, From.Location, To.Location, Kind, ObstaclePath, Accept, Why))
	{
	case TheatreRouteTraversal::ESuggestedPassRefusal::ObstacleUnreadable:
		ReportInputError(FString::Printf(TEXT("Not written: %s cannot be measured: %s"), *RteLastSegment(ObstaclePath), *Why));
		return;
	case TheatreRouteTraversal::ESuggestedPassRefusal::NoCrossing:
		ReportInputError(FString::Printf(TEXT("Not written: the straight line from %s to %s no longer crosses %s."), *From.Name, *MarkName, *RteLastSegment(ObstaclePath)));
		return;
	case TheatreRouteTraversal::ESuggestedPassRefusal::SamePlace:
		ReportInputError(FString::Printf(TEXT("Not written: %s and the mark before it are in the same place - there is no approach to pass or climb from"), *NewName));
		return;
	default:
		break;
	}
	const FVector At = Accept.MarkLocation;
	const FVector Point = Accept.CrossPoint;
	const FVector Direction = Accept.CrossDirection;
	FTheatreRouteTraversalCheck Check;
	Check.bEvaluated = Accept.bEvaluated;
	Check.bGeometryValid = Accept.bGeometryValid;
	Check.Code = Accept.bEvaluated ? Accept.Code : FString(RteCodeNotEvaluated);
	Check.Reason = Accept.Reason;

	// The take as it will be after the add (the new mark's previous mark is From, its next is To): the re-pin of To reads it.
	FTheatreRouteTakeView After = View;
	{
		FTheatreRouteMarkView Inserted;
		Inserted.Name = NewName;
		Inserted.Kind = TEXT("PASS");
		Inserted.bHasLocation = true;
		Inserted.Location = At;
		After.Marks.Insert(MoveTemp(Inserted), MarkIndex);
		for (int32 I = 0; I < After.Marks.Num(); ++I)
		{
			After.Marks[I].Index = I;
		}
	}

	const auto Vec3 = [](const FVector& V, double Z)
	{
		return TArray<TSharedPtr<FJsonValue>>{ MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(Z) };
	};
	TArray<FTheatreRouteEditStep> Steps;
	{
		FTheatreRouteEditStep Add;
		Add.Cmd = TEXT("animlib.add_route_mark");
		Add.Kwargs = MakeShared<FJsonObject>();
		Add.Kwargs->SetArrayField(TEXT("location"), Vec3(At, At.Z));
		Steps.Add(MoveTemp(Add));
	}
	{
		// add_route_mark appends; the mark belongs between From and To.
		TArray<TSharedPtr<FJsonValue>> Order;
		for (const FTheatreRouteMarkView& M : After.Marks)
		{
			Order.Add(MakeShared<FJsonValueString>(M.Name));
		}
		FTheatreRouteEditStep Reorder;
		Reorder.Cmd = TEXT("animlib.reorder_route_marks");
		Reorder.Kwargs = MakeShared<FJsonObject>();
		Reorder.Kwargs->SetArrayField(TEXT("mark_order"), Order);
		Steps.Add(MoveTemp(Reorder));
	}
	{
		FTheatreRouteEditStep Event;
		Event.Cmd = TEXT("animlib.add_route_event");
		Event.Kwargs = MakeShared<FJsonObject>();
		Event.Kwargs->SetStringField(TEXT("mark_name"), NewName);
		Event.Kwargs->SetStringField(TEXT("kind"), Kind);
		Event.Kwargs->SetStringField(TEXT("obstacle_path"), ObstaclePath);
		Event.Kwargs->SetArrayField(TEXT("cross_point"), Vec3(Point, Point.Z));
		Event.Kwargs->SetArrayField(TEXT("cross_direction"), Vec3(Direction, 0.0));
		Steps.Add(MoveTemp(Event));
	}
	// The mark after the new one has a new previous mark: its own pinned traversal (if any) is re-pinned in the same edit.
	AppendRepinSteps(After, { MarkName }, Steps);
	UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: accept %s over %s on the leg %s -> %s: new mark %s at (%.1f, %.1f, %.1f), geometry %s %s %s"), *Kind, *ObstaclePath,
		*From.Name, *MarkName, *NewName, At.X, At.Y, At.Z, Check.bGeometryValid ? TEXT("valid") : TEXT("INVALID"), *Check.Code, *Check.Reason);
	SubmitSteps(Steps, FText::Format(LOCTEXT("AcceptTraversal", "Pass by: {0} over {1} (mark added)"), FText::FromString(Kind), FText::FromString(RteLastSegment(ObstaclePath))));
}

void UTheatreRouteEditService::DrawLines()
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	ULineBatchComponent* Batch = Lines.Get();
	if (!Batch)
	{
		if (!World || Observers.Num() == 0 || !View.bValid)
		{
			return; // nothing to draw and nothing to clear
		}
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		AActor* Holder = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
		if (!Holder)
		{
			return;
		}
		// NOT FlushPersistentDebugLines: that is world-wide and would erase every other debug line (BA3b's rule).
		Batch = NewObject<ULineBatchComponent>(Holder);
		Batch->bCalculateAccurateBounds = false; // a giant bounds: never culled while the user orbits
		Holder->SetRootComponent(Batch);
		Batch->RegisterComponent();
#if WITH_EDITOR
		Holder->SetActorLabel(TEXT("Route edit path"));
#endif
		LineHolder = Holder;
		Lines = Batch;
	}

	Batch->Flush();
	if (Observers.Num() > 0 && View.bValid)
	{
		const FVector Lift(0.0, 0.0, 6.0);
		auto Emit = [Batch, Lift](const FVector& A, const FVector& B, const FLinearColor& Colour, float Thickness)
		{
			Batch->DrawLine(A + Lift, B + Lift, Colour, SDPG_Foreground, Thickness, 0.f);
		};
		if (View.bHasPreview && View.bPreviewOk && View.Polyline.Num() >= 2)
		{
			// GenAnim's trajectory look: a fresh path is the solid violet line; a stale one (the take changed since the solve) is the
			// ghost style - the same violet, dimmed and dashed.
			const bool bStale = View.bPreviewStale;
			auto DrawPathRun = [&Emit, bStale](const TArray<FVector>& Run)
			{
				if (bStale)
				{
					TheatreMarkStyle::EmitDashedPolyline(Run, TheatreMarkStyle::GhostDashColour(TheatreMarkStyle::GhostEntryColour()), Emit);
				}
				else
				{
					TheatreMarkStyle::EmitSolidPolyline(Run, TheatreMarkStyle::SolidColour, Emit);
				}
			};
			// Doc 91: a planned jump / drop is drawn as its ARC instead of the straight take-off -> landing segment of the path; amber
			// when it carries a warning (e.g. "a 320 cm drop - a heavy landing"), red when it is INVALID (planned, but not used).
			auto IsJumpChord = [this](const FVector& A, const FVector& B)
			{
				for (const FTheatreRouteMarkView& M : View.Marks)
				{
					const FTheatreRouteTraversalPreview& T = M.Traversal;
					if (T.bJump && T.JumpTakeOff.IsSet() && T.JumpLanding.IsSet()
						&& FVector::Dist2D(A, T.JumpTakeOff.GetValue()) < 2.0 && FVector::Dist2D(B, T.JumpLanding.GetValue()) < 2.0)
					{
						return true;
					}
				}
				return false;
			};
			// The path minus the jump chords, as runs of consecutive segments (a dashed path keeps its dash phase along a run).
			TArray<FVector> Run;
			for (int32 I = 1; I < View.Polyline.Num(); ++I)
			{
				if (IsJumpChord(View.Polyline[I - 1], View.Polyline[I]))
				{
					DrawPathRun(Run);
					Run.Reset();
					continue;
				}
				if (Run.Num() == 0)
				{
					Run.Add(View.Polyline[I - 1]);
				}
				Run.Add(View.Polyline[I]);
			}
			DrawPathRun(Run);
			for (const FTheatreRouteMarkView& M : View.Marks)
			{
				const FTheatreRouteTraversalPreview& T = M.Traversal;
				if (!T.bJump || T.JumpArc.Num() < 2)
				{
					continue;
				}
				// INVALID (planned, not used) = the alert red, dashed like a template: it is shown but not driven. A warning = amber,
				// solid. Otherwise the arc follows the path's own fresh / stale treatment, in the lighter violet.
				if (!T.bUsed)
				{
					TheatreMarkStyle::EmitDashedPolyline(T.JumpArc, TheatreMarkStyle::AlertColour, Emit);
				}
				else if (T.JumpWarnings.Num() > 0)
				{
					TheatreMarkStyle::EmitSolidPolyline(T.JumpArc, TheatreMarkStyle::WarningColour, Emit);
				}
				else if (bStale)
				{
					TheatreMarkStyle::EmitDashedPolyline(T.JumpArc, TheatreMarkStyle::GhostDashColour(TheatreMarkStyle::MarkPassColour.CopyWithNewOpacity(TheatreMarkStyle::GhostEntryOpacity)), Emit);
				}
				else
				{
					TheatreMarkStyle::EmitSolidPolyline(T.JumpArc, RteColourJump, Emit);
				}
			}
		}
		else
		{
			// No solved path (yet, or the solve failed): straight chords between the marks, in GenAnim's templated (grey, dashed) look.
			TArray<FVector> Chords;
			for (const FTheatreRouteMarkView& Mark : View.Marks)
			{
				if (Mark.bHasLocation)
				{
					Chords.Add(Mark.Location);
				}
			}
			TheatreMarkStyle::EmitDashedPolyline(Chords, TheatreMarkStyle::TemplatedColour, Emit);
		}
		for (const FTheatreRouteMarkView& Mark : View.Marks)
		{
			if (!Mark.bHasLocation)
			{
				continue;
			}
			// GenAnim's mark: a ground ring in the kind's colour, a white outline ring when selected. GOAL_PASS (a goal that is also a
			// pass-through) reads as a GOAL, the colour of the mark it ends the route as.
			const FLinearColor KindColour = Mark.Kind == TEXT("START") ? TheatreMarkStyle::MarkStartColour
				: Mark.Kind == TEXT("PASS") ? TheatreMarkStyle::MarkPassColour
				: (Mark.Kind == TEXT("STOP") || Mark.Kind == TEXT("GOAL") || Mark.Kind == TEXT("GOAL_PASS")) ? TheatreMarkStyle::MarkStopGoalColour
				: TheatreMarkStyle::MarkUnknownColour;
			// Doc 100 G5: a Follow ground prop mark's ring sits on the terrain the preview found under it (its stored Z is ignored by
			// the bake), joined to the stored point - where its handle is - by a thin dashed drop line.
			const bool bGroundRing = View.Body == TEXT("prop") && Mark.PreviewGroundZ.IsSet();
			const FVector RingAt = TheatreMarkStyle::GroundRingLocation(Mark.Location, bGroundRing ? Mark.PreviewGroundZ : TOptional<double>());
			if (bGroundRing)
			{
				TheatreMarkStyle::EmitGroundDropLine(Mark.Location, RingAt, KindColour, Emit);
			}
			TheatreMarkStyle::EmitMarkDisc(RingAt, KindColour, Mark.Name == SelectedMark, TheatreMarkStyle::MarkDiscRadiusCm, Emit);
			// Doc 93 K7: a camera mark shows where it looks on arrival (the kinematic preview's forward), in the mark's own colour.
			if (View.Body == TEXT("camera") && Mark.PreviewForward.IsSet())
			{
				TheatreMarkStyle::EmitCameraGlyph(Mark.Location, Mark.PreviewForward.GetValue(), KindColour, Emit);
			}
		}
		// Doc 94 S7: a close approach of two characters, as an alert line between their two closest points (GenAnim's proximity colour).
		if (const UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
		{
			for (const FTheatreRouteClearanceAlert& Alert : Clearance->GetAlerts())
			{
				Emit(Alert.LocationA, Alert.LocationB, TheatreMarkStyle::ProximityColour, TheatreMarkStyle::ProximityLineThickness);
			}
		}
	}
	Batch->MarkRenderStateDirty(); // the batcher is only auto-updated for the WORLD's own line batchers
}

#undef LOCTEXT_NAMESPACE
