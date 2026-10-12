// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteEdit.h"

#include "Actors/TheatreGhostActor.h"
#include "Blocking/TheatreBlockingProposal.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "USDStageActor.h"

#include "Components/LineBatchComponent.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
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

	const FLinearColor RteColourPath(0.25f, 0.80f, 1.00f, 1.f);
	const FLinearColor RteColourPathStale(0.45f, 0.55f, 0.62f, 1.f);
	const FLinearColor RteColourChord(0.60f, 0.65f, 0.72f, 1.f);
	const FLinearColor RteColourMark(0.55f, 0.75f, 1.00f, 1.f);
	const FLinearColor RteColourMarkSelected(1.00f, 0.72f, 0.15f, 1.f);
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
		Out.LegPath = RteStr(M, TEXT("leg_path"));
		Out.EndBehavior = RteStr(M, TEXT("end_behavior"));
		Out.HoldSeconds = RteNum(M, TEXT("hold_seconds"));
		Out.PlaceRef = RteStr(M, TEXT("place_ref"));
		const TArray<TSharedPtr<FJsonValue>>* Events = nullptr;
		if (M->TryGetArrayField(TEXT("events"), Events) && Events)
		{
			Out.NumEvents = Events->Num();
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
			Mark.LegSeconds = OldMark->LegSeconds;
			Mark.LegSource = OldMark->LegSource;
			Mark.bLegInfeasible = OldMark->bLegInfeasible;
			for (FTheatreRouteBeatView& Beat : Mark.Beats)
			{
				const FTheatreRouteBeatView* OldBeat = OldMark->Beats.FindByPredicate([&Beat](const FTheatreRouteBeatView& B) { return B.Name == Beat.Name; });
				if (OldBeat)
				{
					Beat.Status = OldBeat->Status;
					Beat.StatusReason = OldBeat->StatusReason;
					Beat.OffsetSeconds = OldBeat->OffsetSeconds;
					Beat.PreviewDurationSeconds = OldBeat->PreviewDurationSeconds;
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
		for (FTheatreRouteMarkView& Mark : V.Marks)
		{
			Mark.ArriveSeconds.Reset();
			Mark.LeaveSeconds.Reset();
			Mark.ArriveCaveats.Reset();
			Mark.LegResolvedGait.Reset();
			Mark.LegSeconds.Reset();
			Mark.LegSource.Reset();
			Mark.bLegInfeasible = false;
			for (FTheatreRouteBeatView& Beat : Mark.Beats)
			{
				Beat.Status.Reset();
				Beat.StatusReason.Reset();
				Beat.OffsetSeconds.Reset();
				Beat.PreviewDurationSeconds.Reset();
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
// Service: lifecycle + observing
// =========================================================================================================

UTheatreRouteEditService* UTheatreRouteEditService::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreRouteEditService>() : nullptr;
}

void UTheatreRouteEditService::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UTheatreRouteEditService::Deinitialize()
{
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
	SelectedMark.Reset();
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
	bViewDirty = true;
}

void UTheatreRouteEditService::ChooseTakeForObservedPrim()
{
	UTheatreShots* Shot = BoundShot.Get();
	const TArray<UTheatreRouteTake*> Takes = Shot ? Shot->GetRouteTakesForPrim(ObservedPrim) : TArray<UTheatreRouteTake*>();

	FString Chosen;
	if (const FString* Remembered = SelectedTakeByPrim.Find(ObservedPrim))
	{
		for (const UTheatreRouteTake* T : Takes)
		{
			if (T->GetTakePath() == *Remembered)
			{
				Chosen = *Remembered;
				break;
			}
		}
	}
	if (Chosen.IsEmpty())
	{
		// Prefer the take that is the prim's active one, then any readable take, then whatever exists (a hard state shows its reason).
		for (const UTheatreRouteTake* T : Takes)
		{
			if (T->IsActiveDerived() && !T->IsHardState())
			{
				Chosen = T->GetTakePath();
				break;
			}
		}
		if (Chosen.IsEmpty())
		{
			for (const UTheatreRouteTake* T : Takes)
			{
				if (!T->IsHardState())
				{
					Chosen = T->GetTakePath();
					break;
				}
			}
		}
		if (Chosen.IsEmpty() && Takes.Num() > 0)
		{
			Chosen = Takes[0]->GetTakePath();
		}
	}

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
		Choice.State = T->GetStateString();
		Choice.bCharacter = T->GetBody() == ETheatreRouteBody::Character;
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

void UTheatreRouteEditService::SelectMark(const FString& MarkName)
{
	if (MarkName == SelectedMark)
	{
		return;
	}
	SelectedMark = MarkName;
	DrawLines();
	bViewDirty = true;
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
		RteCarryPreview(View, NewView);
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
	if (View.Body != TEXT("character"))
	{
		View.PreviewMessage = TEXT("Path prediction is for characters only.");
		return;
	}
	if (View.Marks.Num() < 2)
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

		check(GUndo == nullptr && !GIsTransacting);
		const double T0 = FPlatformTime::Seconds();
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		const bool bOk = TheatreGenAnim::CallPython(TEXT("querylib.preview_route_take_solve"), Kwargs, Result, PyError);
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;

		const TSharedPtr<FJsonObject> Root = bOk ? RteAsObject(Result) : nullptr;
		if (!Root.IsValid())
		{
			const FString Message = RteExtractRefusal(PyError);
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit: preview of %s failed (%.0f ms): %s"), *TakePath, Ms, *Message);
			RteClearPreview(Self->View);
			Self->View.PreviewMessage = FString::Printf(TEXT("Path prediction unavailable: %s"), *Message);
			Self->DrawLines();
			Self->OnPreviewChanged.Broadcast();
			return;
		}
		Self->MergePreview(Root);
		UE_LOG(LogTheatreRouteEdit, Log, TEXT("route edit: preview of %s: %s, %.1f s total, %d mark(s) (%.0f ms)"),
			*TakePath, Self->View.bPreviewOk ? TEXT("ok") : TEXT("solve failed"), Self->View.PredictedTotalSeconds, Self->View.Marks.Num(), Ms);
		Self->DrawLines();
		Self->OnPreviewChanged.Broadcast();
	});
}

void UTheatreRouteEditService::MergePreview(const TSharedPtr<FJsonObject>& Root)
{
	RteClearPreview(View);
	View.bHasPreview = true;
	Root->TryGetBoolField(TEXT("ok"), View.bPreviewOk);
	if (!View.bPreviewOk)
	{
		View.PreviewMessage = FString::Printf(TEXT("Path prediction failed (%s): %s"), *RteStr(Root, TEXT("failed_stage")), *RteStr(Root, TEXT("message")));
		return;
	}
	View.PreviewMessage.Reset();
	View.PredictedTotalSeconds = RteNum(Root, TEXT("predicted_total_seconds")).Get(0.0);

	const TArray<TSharedPtr<FJsonValue>>* Poly = nullptr;
	if (Root->TryGetArrayField(TEXT("driven_polyline"), Poly) && Poly)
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
			FTheatreRouteMarkView* Mark = View.Marks.FindByPredicate([&Name](const FTheatreRouteMarkView& X) { return X.Name == Name; });
			if (!Mark)
			{
				continue;
			}
			Mark->ArriveSeconds = RteNum(M, TEXT("predicted_arrive_seconds"));
			Mark->LeaveSeconds = RteNum(M, TEXT("predicted_leave_seconds"));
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
				Mark = View.Marks.FindByPredicate([&ToName](const FTheatreRouteMarkView& X) { return X.Name == ToName; });
			}
			else if (const TOptional<double> ToIndex = RteNum(L, TEXT("to_mark")))
			{
				const int32 I = static_cast<int32>(ToIndex.GetValue());
				Mark = View.Marks.IsValidIndex(I) ? &View.Marks[I] : nullptr;
			}
			if (!Mark)
			{
				continue;
			}
			Mark->LegResolvedGait = RteStr(L, TEXT("gait"));
			Mark->LegSeconds = RteNum(L, TEXT("travel_seconds"));
			Mark->LegSource = RteStr(L, TEXT("travel_source"));
			L->TryGetBoolField(TEXT("infeasible"), Mark->bLegInfeasible);
		}
	}
}

// =========================================================================================================
// Writing: ONE apply_manual_route_edit call, ONE FCommandChange
// =========================================================================================================

void UTheatreRouteEditService::SubmitEdit(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label)
{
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
	if (!Kwargs->HasField(TEXT("take_path")) && Cmd != TEXT("animlib.create_route_take"))
	{
		if (SelectedTakePath.IsEmpty())
		{
			SetRefusal(TEXT("Cannot edit: no Route take is selected."));
			return;
		}
		Kwargs->SetStringField(TEXT("take_path"), SelectedTakePath);
	}

	const FString Key = RteShotKey(SubmitStagePath, SubmitShotId);
	const FString LabelString = Label.ToString();
	LastRefusal.Reset();
	++NumInFlight;
	bViewDirty = true;

	TWeakObjectPtr<UTheatreRouteEditService> WeakThis(this);
	TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, Cmd, Kwargs, LabelString, Key](bool bWasDeferred)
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
		Payload->SetStringField(TEXT("cmd"), Cmd);
		Payload->SetObjectField(TEXT("kwargs"), Kwargs);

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
			UE_LOG(LogTheatreRouteEdit, Warning, TEXT("route edit REFUSED: %s '%s' (%.0f ms): %s"), *Cmd, *LabelString, Ms, *Message);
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
			*Cmd, *LabelString, Ms, bWasDeferred ? TEXT(" (deferred behind an open transaction)") : TEXT(""), NumLayers, bUndoable ? TEXT("recorded") : TEXT("NOT recorded"));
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
		else if (Self->SelectedTakePath == ReturnedTake || Cmd == TEXT("animlib.create_route_take"))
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
			const ATheatreGhostActor* A = H.Actor.Get();
			if (A && !H.bCommitInFlight && !A->GetActorLocation().Equals(H.Expected, 0.5))
			{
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

void UTheatreRouteEditService::DestroyHandles()
{
	for (FHandle& H : Handles)
	{
		if (ATheatreGhostActor* A = H.Actor.Get())
		{
			A->Destroy();
		}
	}
	Handles.Reset();
}

void UTheatreRouteEditService::SyncHandles(const FString& ForceMark)
{
	UTheatreShots* Shot = nullptr;
	FString StagePath, ShotId;
	if (Observers.Num() == 0 || !View.bValid || !GEditor || CVarRouteHandles.GetValueOnGameThread() == 0 || View.Body != TEXT("character")
		|| !ResolveContext(Shot, StagePath, ShotId))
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
		SpawnParams.ObjectFlags |= RF_Transient;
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
			SelectMark(PickedMark);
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
	SubmitEdit(TEXT("animlib.set_route_mark"), Kwargs,
		FText::Format(LOCTEXT("MoveMark", "Move mark {0}"), FText::FromString(MarkName)));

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
		if (View.bHasPreview && View.bPreviewOk && View.Polyline.Num() >= 2)
		{
			const FLinearColor Colour = View.bPreviewStale ? RteColourPathStale : RteColourPath;
			for (int32 I = 1; I < View.Polyline.Num(); ++I)
			{
				Batch->DrawLine(View.Polyline[I - 1] + Lift, View.Polyline[I] + Lift, Colour, SDPG_Foreground, 5.f, 0.f);
			}
		}
		else
		{
			// No solved path (yet, or the solve failed): straight chords between the marks, dim.
			const FVector* Prev = nullptr;
			for (const FTheatreRouteMarkView& Mark : View.Marks)
			{
				if (!Mark.bHasLocation)
				{
					continue;
				}
				if (Prev)
				{
					Batch->DrawLine(*Prev + Lift, Mark.Location + Lift, RteColourChord, SDPG_Foreground, 2.f, 0.f);
				}
				Prev = &Mark.Location;
			}
		}
		for (const FTheatreRouteMarkView& Mark : View.Marks)
		{
			if (!Mark.bHasLocation)
			{
				continue;
			}
			const bool bSel = Mark.Name == SelectedMark;
			Batch->DrawSphere(Mark.Location + Lift, bSel ? 24.f : 14.f, 8, bSel ? RteColourMarkSelected : RteColourMark, 0.f, SDPG_Foreground, bSel ? 4.f : 3.f);
		}
	}
	Batch->MarkRenderStateDirty(); // the batcher is only auto-updated for the WORLD's own line batchers
}

#undef LOCTEXT_NAMESPACE
