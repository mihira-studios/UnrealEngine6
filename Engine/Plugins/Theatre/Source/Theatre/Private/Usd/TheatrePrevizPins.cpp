// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatrePrevizPins.h"

#include "Blocking/TheatreGenAnimDispatch.h"
#include "TheatreRenderChild.h"
#include "Usd/TheatreSceneFormat.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "IPythonScriptPlugin.h"
#include "Misc/Change.h"
#include "Misc/ITransaction.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "USDStageActor.h"
#include "Widgets/Notifications/SNotificationList.h"

#if USE_USD_SDK
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/usd/sdf/layer.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

#define LOCTEXT_NAMESPACE "TheatrePrevizPins"

DEFINE_LOG_CATEGORY_STATIC(LogTheatrePrevizPins, Log, All);

namespace TheatrePrevizPins
{
	// --- pure helpers -------------------------------------------------------------------------------------------------

	FString OfferSessionKey(const FString& MasterPath, const FString& OfferKey)
	{
		FString Master = FPaths::ConvertRelativePathToFull(MasterPath);
		FPaths::NormalizeFilename(Master);
		return Master.ToLower() + TEXT("|") + OfferKey;
	}

	bool MarkFirstAsk(TSet<FString>& Asked, const FString& Key)
	{
		bool bAlready = false;
		Asked.Add(Key, &bAlready);
		return !bAlready;
	}

	EAlarmDisplay ClassifyAlarm(const FString& Severity)
	{
		if (Severity == TEXT("error"))
		{
			return EAlarmDisplay::Persistent;
		}
		return Severity == TEXT("warning") ? EAlarmDisplay::Toast : EAlarmDisplay::LogOnly;
	}

	FString OfferText(const FString& Message, bool bCanUpdate, const FString& BlockedReason)
	{
		if (bCanUpdate)
		{
			return Message;
		}
		return Message + TEXT("\n") + (BlockedReason.IsEmpty() ? FString(TEXT("This scene is open read-only.")) : BlockedReason);
	}

	namespace
	{
		TSet<FString>& CheckedMasters()
		{
			static TSet<FString> Set;
			return Set;
		}

		TSet<FString>& AskedOffers()
		{
			static TSet<FString> Set;
			return Set;
		}

		FString NormalisedMaster(const FString& MasterPath)
		{
			FString Out = FPaths::ConvertRelativePathToFull(MasterPath);
			FPaths::NormalizeFilename(Out);
			return Out.ToLower();
		}

		/** The raised message of a Python traceback (its last non-empty line). */
		FString LastLine(const FString& Text)
		{
			TArray<FString> Lines;
			Text.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
			return Lines.Num() > 0 ? Lines.Last().TrimStartAndEnd() : Text;
		}

		FString Str(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
		{
			FString Out;
			if (Obj.IsValid())
			{
				Obj->TryGetStringField(Field, Out);
			}
			return Out;
		}

		TSharedPtr<FJsonObject> AsObject(const TSharedPtr<FJsonValue>& Value)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			return Value.IsValid() && Value->TryGetObject(Obj) && Obj ? *Obj : nullptr;
		}

		TArray<TSharedPtr<FJsonValue>> Arr(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field)
		{
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			return Obj.IsValid() && Obj->TryGetArrayField(Field, Items) && Items ? *Items : TArray<TSharedPtr<FJsonValue>>();
		}

		struct FButton
		{
			FText Label;
			TFunction<void()> Action;
		};

		/** A notification. bPersistent = stays until a button is pressed. Buttons: (label, action) pairs; every button
		 *  closes it. With no buttons a persistent one gets "Dismiss". */
		void Notify(const FText& Message, SNotificationItem::ECompletionState State, bool bPersistent,
			const TArray<FButton>& Buttons = TArray<FButton>())
		{
			if (IsEngineExitRequested() || !FSlateApplication::IsInitialized())
			{
				return;
			}
			FNotificationInfo Info(Message);
			Info.bUseSuccessFailIcons = true;
			Info.bUseLargeFont = false;
			Info.bFireAndForget = !bPersistent;
			Info.ExpireDuration = bPersistent ? 0.f : 12.f;
			TSharedPtr<TWeakPtr<SNotificationItem>> WeakHolder = MakeShared<TWeakPtr<SNotificationItem>>();
			auto Close = [WeakHolder]()
			{
				if (TSharedPtr<SNotificationItem> Item = WeakHolder->Pin())
				{
					Item->SetCompletionState(SNotificationItem::CS_None);
					Item->ExpireAndFadeout();
				}
			};
			if (bPersistent)
			{
				TArray<FButton> All = Buttons;
				if (All.Num() == 0)
				{
					All.Add(FButton{ LOCTEXT("Dismiss", "Dismiss"), TFunction<void()>() });
				}
				for (const FButton& Button : All)
				{
					const TFunction<void()> Action = Button.Action;
					Info.ButtonDetails.Add(FNotificationButtonInfo(Button.Label, FText::GetEmpty(),
						FSimpleDelegate::CreateLambda([Close, Action]()
						{
							Close();
							if (Action)
							{
								Action();
							}
						}), State));
				}
			}
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				*WeakHolder = Item;
				Item->SetCompletionState(State);
			}
		}

		AUsdStageActor* FindStageActorForMaster(const FString& MasterPath)
		{
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!World)
			{
				return nullptr;
			}
			const FString Want = NormalisedMaster(MasterPath);
			AUsdStageActor* First = nullptr;
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				FString Master;
				TheatreSceneFormat::ReadSceneFormat(**It, &Master);
				if (!Master.IsEmpty() && NormalisedMaster(Master) == Want)
				{
					return *It;
				}
				First = First ? First : *It;
			}
			return First;
		}

#if USE_USD_SDK
		/** Master's text as the editor holds it in memory (unsaved work included). False when it is not open. */
		bool ExportLayer(const FString& Path, FString& OutText)
		{
			FScopedUsdAllocs UsdAllocs;
			pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::FindOrOpen(TCHAR_TO_UTF8(*Path));
			std::string Text;
			if (!Layer || !Layer->ExportToString(&Text))
			{
				return false;
			}
			OutText = UTF8_TO_TCHAR(Text.c_str());
			return true;
		}

		/** Replace the layer's content IF it currently holds Expected (so an undo never clobbers an edit made since by a
		 *  path this undo step does not know about). */
		bool RestoreLayer(const FString& Path, const FString& Expected, const FString& Target, FString& OutWhy)
		{
			FScopedUsdAllocs UsdAllocs;
			pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::Find(TCHAR_TO_UTF8(*Path));
			if (!Layer)
			{
				OutWhy = TEXT("master is no longer open");
				return false;
			}
			std::string Now;
			Layer->ExportToString(&Now);
			if (FString(UTF8_TO_TCHAR(Now.c_str())) != Expected)
			{
				OutWhy = TEXT("master changed since (an edit this step does not cover)");
				return false;
			}
			if (!Layer->ImportFromString(std::string(TCHAR_TO_UTF8(*Target))))
			{
				OutWhy = TEXT("master did not accept the restored text");
				return false;
			}
			return true;
		}
#endif	  // USE_USD_SDK

		/** ONE update = ONE undo step: master's text before and after (the route-edit / proposal-accept pattern, doc 55
		 *  PF6). Restores run on the next tick, never inside UTransBuffer::Undo (GIsTransacting). */
		class FPrevizPinChange : public FCommandChange
		{
		public:
			FString MasterPath;
			FString Label;
			FString Before;
			FString After;

			virtual void Apply(UObject*) override { Enqueue(/*bToAfter*/ true); }
			virtual void Revert(UObject*) override { Enqueue(/*bToAfter*/ false); }
			virtual FString ToString() const override { return TEXT("Previz update: ") + Label; }
			virtual SIZE_T GetSize() const override
			{
				return MasterPath.GetAllocatedSize() + Label.GetAllocatedSize() + Before.GetAllocatedSize() + After.GetAllocatedSize();
			}

		private:
			void Enqueue(bool bToAfter)
			{
				const FString Path = MasterPath;
				const FString Expected = bToAfter ? Before : After;
				const FString Target = bToAfter ? After : Before;
				const FString What = Label;
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Path, Expected, Target, What, bToAfter](float)
				{
#if USE_USD_SDK
					FString Why;
					if (!RestoreLayer(Path, Expected, Target, Why))
					{
						UE_LOG(LogTheatrePrevizPins, Warning, TEXT("previz %s of '%s' REFUSED: %s"), bToAfter ? TEXT("redo") : TEXT("undo"), *What, *Why);
						Notify(FText::Format(LOCTEXT("UndoRefused", "Previz {0} refused: {1}. Nothing was changed."),
							FText::FromString(bToAfter ? TEXT("redo") : TEXT("undo")), FText::FromString(Why)),
							SNotificationItem::CS_Fail, /*bPersistent*/ true);
						return false;
					}
					UE_LOG(LogTheatrePrevizPins, Log, TEXT("previz %s of '%s' applied to %s"), bToAfter ? TEXT("redo") : TEXT("undo"), *What, *Path);
#endif	  // USE_USD_SDK
					return false;
				}));
			}
		};

		void PostResultLog(const TSharedPtr<FJsonObject>& Result)
		{
			for (const TSharedPtr<FJsonValue>& Value : Arr(Result, TEXT("updated")))
			{
				const TSharedPtr<FJsonObject> Row = AsObject(Value);
				UE_LOG(LogTheatrePrevizPins, Log, TEXT("  %s: %s -> %s (size %s -> %s)"), *Str(Row, TEXT("prim")),
					*Str(Row, TEXT("from_label")), *Str(Result, TEXT("to_label")), *Str(Row, TEXT("old_size")), *Str(Row, TEXT("new_size")));
			}
		}
	}

	// --- the update (one undo step) -----------------------------------------------------------------------------------

	void ApplyUpdate(const FString& MasterPath, const FString& AssetType, const FString& AssetName, int32 ToVersion, const TArray<FString>& Prims)
	{
		if (GUndo != nullptr || GIsTransacting)
		{
			// Never call Python inside an open transaction: the stage actor's own transactor would record the edit too.
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([=](float)
			{
				ApplyUpdate(MasterPath, AssetType, AssetName, ToVersion, Prims);
				return false;
			}));
			return;
		}
		if (AUsdStageActor* Actor = FindStageActorForMaster(MasterPath); Actor && TheatreSceneFormat::IsStageReadOnly(Actor))
		{
			UE_LOG(LogTheatrePrevizPins, Warning, TEXT("previz update REFUSED: %s %s v%03d - this scene is open read-only. Nothing was changed."),
				*AssetType, *AssetName, ToVersion);
			Notify(LOCTEXT("ReadOnlyUpdate", "This scene is open read-only: the previz update was not applied."), SNotificationItem::CS_Fail, true);
			return;
		}
		FString Before;
#if USE_USD_SDK
		ExportLayer(MasterPath, Before);
#endif	  // USE_USD_SDK

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), MasterPath);
		Kwargs->SetStringField(TEXT("asset_type"), AssetType);
		Kwargs->SetStringField(TEXT("asset_name"), AssetName);
		Kwargs->SetNumberField(TEXT("to_version"), ToVersion);
		if (Prims.Num() > 0)
		{
			TArray<TSharedPtr<FJsonValue>> PrimValues;
			for (const FString& Prim : Prims)
			{
				PrimValues.Add(MakeShared<FJsonValueString>(Prim));
			}
			Kwargs->SetArrayField(TEXT("prim_paths"), PrimValues);
		}
		TSharedPtr<FJsonValue> ResultValue;
		FString Error;
		if (!TheatreGenAnim::CallPython(TEXT("stagelib.update_previz_pin"), Kwargs, ResultValue, Error))
		{
			UE_LOG(LogTheatrePrevizPins, Warning, TEXT("previz update REFUSED: %s"), *Error);
			Notify(FText::Format(LOCTEXT("UpdateRefused", "Previz update refused: {0}"), FText::FromString(LastLine(Error))),
				SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return;
		}
		const TSharedPtr<FJsonObject> Result = AsObject(ResultValue);
		if (!Result.IsValid())
		{
			// No report = we cannot tell what happened; never read that as "0 placements changed".
			UE_LOG(LogTheatrePrevizPins, Error, TEXT("previz update: %s %s v%03d returned no report; see the log (LogPython)."),
				*AssetType, *AssetName, ToVersion);
			Notify(LOCTEXT("UpdateNoResult", "Previz update returned no report; see the log."), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return;
		}
		const int32 NumUpdated = Arr(Result, TEXT("updated")).Num();
		const FString ToLabel = Str(Result, TEXT("to_label"));
		const FString Label = FString::Printf(TEXT("%s %s"), *AssetName, *ToLabel);
		if (NumUpdated == 0)
		{
			// Every placement asked about already pins ToLabel. stagelib.update_previz_pin returns before its backup
			// and before any write in that case (backup_dir is None), so there is nothing to undo either: no undo
			// step, no "backup" in the log, and a plain sentence instead of a success notice (lead 2026-11-24).
			const FString Message = FString::Printf(TEXT("previz update: no placement of %s %s needed %s (%d already use it); nothing was changed."),
				*AssetType, *AssetName, *ToLabel, Arr(Result, TEXT("unchanged")).Num());
			UE_LOG(LogTheatrePrevizPins, Display, TEXT("%s"), *Message);
			Notify(FText::FromString(Message), SNotificationItem::CS_None, /*bPersistent*/ false);
			return;
		}
		PostResultLog(Result);

		FString After;
		bool bUndoable = false;
#if USE_USD_SDK
		if (!Before.IsEmpty() && ExportLayer(MasterPath, After) && After != Before)
		{
			TUniquePtr<FPrevizPinChange> Change = MakeUnique<FPrevizPinChange>();
			Change->MasterPath = MasterPath;
			Change->Label = Label;
			Change->Before = Before;
			Change->After = After;
			AUsdStageActor* Actor = FindStageActorForMaster(MasterPath);
			FScopedTransaction Transaction(FText::Format(LOCTEXT("UpdateTransaction", "Previz update: {0}"), FText::FromString(Label)));
			if (GUndo && Actor)
			{
				GUndo->StoreUndo(Actor, MoveTemp(Change));
				bUndoable = true;
			}
		}
#endif	  // USE_USD_SDK
		UE_LOG(LogTheatrePrevizPins, Log, TEXT("previz update: %s, %d placement(s), undo step %s, backup %s"), *Label, NumUpdated,
			bUndoable ? TEXT("recorded") : TEXT("NOT recorded"), *Str(Result, TEXT("backup_dir")));
		Notify(FText::Format(LOCTEXT("UpdateDone", "{0}: {1} placement(s) updated in master (not saved yet).{2}\nBackup: {3}"),
			FText::FromString(Label), FText::AsNumber(NumUpdated),
			bUndoable ? LOCTEXT("UndoHint", " Ctrl+Z undoes it.") : LOCTEXT("NoUndoHint", " This step could NOT be recorded for undo; the backup holds master as it was."),
			FText::FromString(Str(Result, TEXT("backup_dir")))), bUndoable ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail, /*bPersistent*/ !bUndoable);
	}

	// --- the layout step (D3) ------------------------------------------------------------------------------------------

	void RunLayoutUpgrade(const FString& StagePath)
	{
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		TSharedPtr<FJsonValue> ResultValue;
		FString Error;
		if (!TheatreGenAnim::CallPython(TEXT("stagelib.upgrade_previz_layout"), Kwargs, ResultValue, Error))
		{
			UE_LOG(LogTheatrePrevizPins, Warning, TEXT("previz layout upgrade FAILED: %s"), *Error);
			Notify(FText::Format(LOCTEXT("LayoutFailed", "Previz layout upgrade failed: {0}"), FText::FromString(LastLine(Error))),
				SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return;
		}
		const TSharedPtr<FJsonObject> Result = AsObject(ResultValue);
		if (!Result.IsValid())
		{
			Notify(LOCTEXT("LayoutNoResult", "Previz layout upgrade returned no report; see the log."), SNotificationItem::CS_Fail, true);
			return;
		}
		bool bAlready = false;
		Result->TryGetBoolField(TEXT("already"), bAlready);
		if (bAlready)
		{
			Notify(LOCTEXT("LayoutAlready", "This scene's blockout placements are already on the current previz layout."), SNotificationItem::CS_Success, false);
			return;
		}
		TArray<FString> Refused;
		int32 Adopted = 0;
		for (const TCHAR* Key : { TEXT("assemblies"), TEXT("dprims") })
		{
			for (const TSharedPtr<FJsonValue>& Value : Arr(Result, Key))
			{
				const TSharedPtr<FJsonObject> Row = AsObject(Value);
				const FString Status = Str(Row, TEXT("status"));
				UE_LOG(LogTheatrePrevizPins, Log, TEXT("  %s %s: %s %s"), Key, *Str(Row, TEXT("asset_name")), *Status, *Str(Row, TEXT("reason")));
				if (Status == TEXT("refused"))
				{
					Refused.Add(Str(Row, TEXT("asset_name")) + TEXT(": ") + Str(Row, TEXT("reason")));
				}
				else if (Status == TEXT("adopted") || Status == TEXT("already"))
				{
					++Adopted;
				}
			}
		}
		for (const TSharedPtr<FJsonValue>& Value : Arr(Result, TEXT("outside_master")))
		{
			const TSharedPtr<FJsonObject> Row = AsObject(Value);
			UE_LOG(LogTheatrePrevizPins, Warning, TEXT("  legacy path outside master (not rewritten): %s in %s"), *Str(Row, TEXT("prim")), *Str(Row, TEXT("layer")));
		}
		const int32 NumRewritten = Arr(Result, TEXT("rewritten")).Num();
		Notify(FText::Format(LOCTEXT("LayoutDone", "Previz layout upgraded: {0} item(s) adopted, {1} placement path(s) rewritten in master. Nothing changes on screen.\nBackup: {2}"),
			FText::AsNumber(Adopted), FText::AsNumber(NumRewritten), FText::FromString(Str(Result, TEXT("backup_dir")))), SNotificationItem::CS_Success, false);
		if (Refused.Num() > 0)
		{
			Notify(FText::Format(LOCTEXT("LayoutRefused", "Left on the older previz layout (see the log):\n{0}"), FText::FromString(FString::Join(Refused, TEXT("\n")))),
				SNotificationItem::CS_Fail, /*bPersistent*/ true);
		}
		CheckSequence(StagePath, /*bForce*/ false);	  // adopted versions are now offered ("Same size")
	}

	// --- the check -----------------------------------------------------------------------------------------------------

	void CheckSequence(const FString& StagePath, bool bForce)
	{
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetBoolField(TEXT("force"), bForce);
		TSharedPtr<FJsonValue> ResultValue;
		FString Error;
		if (!TheatreGenAnim::CallPython(TEXT("querylib.check_previz_pins"), Kwargs, ResultValue, Error))
		{
			// A read that fails must not be silent either: the alarms it exists for would be lost.
			UE_LOG(LogTheatrePrevizPins, Warning, TEXT("previz check FAILED for %s: %s"), *StagePath, *Error);
			Notify(FText::Format(LOCTEXT("CheckFailed", "Could not check this scene's previz versions: {0}"), FText::FromString(LastLine(Error))),
				SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return;
		}
		const TSharedPtr<FJsonObject> Result = AsObject(ResultValue);
		bool bChecked = false;
		if (!Result.IsValid() || !Result->TryGetBoolField(TEXT("checked"), bChecked) || !bChecked)
		{
			UE_LOG(LogTheatrePrevizPins, Verbose, TEXT("previz check skipped for %s (versioned previz layout off)"), *StagePath);
			return;
		}
		const FString MasterPath = Str(Result, TEXT("master"));
		bool bCanUpdate = false;
		Result->TryGetBoolField(TEXT("can_update"), bCanUpdate);
		if (AUsdStageActor* Actor = FindStageActorForMaster(MasterPath); Actor && TheatreSceneFormat::IsStageReadOnly(Actor))
		{
			bCanUpdate = false;
		}
		FString Blocked = Str(Result, TEXT("update_blocked_reason"));
		if (!bCanUpdate && Blocked.IsEmpty())
		{
			Blocked = TEXT("This scene is open read-only: it cannot be updated here.");
		}

		// 1. alarms, before any prompt
		for (const TSharedPtr<FJsonValue>& Value : Arr(Result, TEXT("alarms")))
		{
			const TSharedPtr<FJsonObject> Alarm = AsObject(Value);
			const FString Message = Str(Alarm, TEXT("message"));
			switch (ClassifyAlarm(Str(Alarm, TEXT("severity"))))
			{
			case EAlarmDisplay::Persistent:
				UE_LOG(LogTheatrePrevizPins, Error, TEXT("PREVIZ %s: %s"), *Str(Alarm, TEXT("kind")), *Message);
				Notify(FText::FromString(Message), SNotificationItem::CS_Fail, /*bPersistent*/ true);
				break;
			case EAlarmDisplay::Toast:
				UE_LOG(LogTheatrePrevizPins, Warning, TEXT("previz %s: %s"), *Str(Alarm, TEXT("kind")), *Message);
				Notify(FText::FromString(Message), SNotificationItem::CS_Fail, /*bPersistent*/ false);
				break;
			default:
				UE_LOG(LogTheatrePrevizPins, Log, TEXT("previz %s: %s"), *Str(Alarm, TEXT("kind")), *Message);
				break;
			}
		}

		// 2. offers, once per asset version per session
		for (const TSharedPtr<FJsonValue>& Value : Arr(Result, TEXT("offers")))
		{
			const TSharedPtr<FJsonObject> Offer = AsObject(Value);
			const FString Key = OfferSessionKey(MasterPath, Str(Offer, TEXT("key")));
			UE_LOG(LogTheatrePrevizPins, Log, TEXT("previz offer: %s"), *Str(Offer, TEXT("message")));
			if (!bForce && !MarkFirstAsk(AskedOffers(), Key))
			{
				continue;
			}
			const FText Text = FText::FromString(OfferText(Str(Offer, TEXT("message")), bCanUpdate, Blocked));
			if (!bCanUpdate)
			{
				Notify(Text, SNotificationItem::CS_Pending, /*bPersistent*/ true);
				continue;
			}
			double ToVersion = 0.0;
			Offer->TryGetNumberField(TEXT("to_version"), ToVersion);
			const FString AssetType = Str(Offer, TEXT("asset_type"));
			const FString AssetName = Str(Offer, TEXT("asset_name"));
			const int32 To = FMath::RoundToInt32(ToVersion);
			TArray<FButton> Buttons;
			Buttons.Add(FButton{ LOCTEXT("UpdateAll", "Update all"),
				[MasterPath, AssetType, AssetName, To]() { ApplyUpdate(MasterPath, AssetType, AssetName, To, TArray<FString>()); } });
			Buttons.Add(FButton{ LOCTEXT("NotNow", "Not now"), TFunction<void()>() });
			Notify(Text, SNotificationItem::CS_Pending, /*bPersistent*/ true, Buttons);
		}

		// 3. legacy placements -> the layout step
		const TSharedPtr<FJsonObject>* LegacyPtr = nullptr;
		const TSharedPtr<FJsonObject> Legacy = Result->TryGetObjectField(TEXT("legacy"), LegacyPtr) && LegacyPtr ? *LegacyPtr : nullptr;
		bool bLegacy = false;
		if (Legacy.IsValid() && Legacy->TryGetBoolField(TEXT("upgrade_available"), bLegacy) && bLegacy)
		{
			const FString Key = OfferSessionKey(MasterPath, TEXT("layout-upgrade"));
			const FString Message = Str(Legacy, TEXT("message"));
			UE_LOG(LogTheatrePrevizPins, Warning, TEXT("previz legacy: %s"), *Message);
			if (bForce || MarkFirstAsk(AskedOffers(), Key))
			{
				if (!bCanUpdate)
				{
					Notify(FText::FromString(OfferText(Message, false, Blocked)), SNotificationItem::CS_Pending, true);
				}
				else
				{
					const FString Path = MasterPath;
					TArray<FButton> Buttons;
					Buttons.Add(FButton{ LOCTEXT("Upgrade", "Upgrade"), [Path]() { RunLayoutUpgrade(Path); } });
					Buttons.Add(FButton{ LOCTEXT("NotNowLegacy", "Not now"), TFunction<void()>() });
					Notify(FText::FromString(Message + TEXT("\nUpgrade them?")), SNotificationItem::CS_Pending, true, Buttons);
				}
			}
		}
	}

	// --- the open hook (TheatreSceneFormat::Startup's pattern, own state) ---------------------------------------------

	namespace
	{
		FDelegateHandle GActorLoadedHandle;
		TMap<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle> GStageChangedHandles;
		TSet<TWeakObjectPtr<AUsdStageActor>> GPending;
		FTSTicker::FDelegateHandle GTicker;

		bool IsEditorWorldActor(const AUsdStageActor* StageActor)
		{
			const UWorld* World = IsValid(StageActor) ? StageActor->GetWorld() : nullptr;
			return World && World->WorldType == EWorldType::Editor;
		}

		void CheckActor(AUsdStageActor* Actor, int32 Retry)
		{
			if (!IsEditorWorldActor(Actor) || IsEngineExitRequested())
			{
				return;
			}
			FString MasterPath;
			TheatreSceneFormat::ReadSceneFormat(*Actor, &MasterPath);
			if (MasterPath.IsEmpty() || CheckedMasters().Contains(NormalisedMaster(MasterPath)))
			{
				return;
			}
			const IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
			if (!Python || !Python->IsPythonInitialized())
			{
				if (Retry < 60)
				{
					TWeakObjectPtr<AUsdStageActor> Weak(Actor);
					FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Retry](float)
					{
						CheckActor(Weak.Get(), Retry + 1);
						return false;
					}), 1.0f);
				}
				return;
			}
			CheckedMasters().Add(NormalisedMaster(MasterPath));
			CheckSequence(MasterPath, /*bForce*/ false);
		}

		void Schedule(AUsdStageActor* StageActor)
		{
			if (!IsEditorWorldActor(StageActor) || TheatreRenderChild::IsRenderChild())
			{
				return;
			}
			GPending.Add(StageActor);
			if (GTicker.IsValid())
			{
				return;
			}
			GTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				GTicker.Reset();
				const TSet<TWeakObjectPtr<AUsdStageActor>> Pending = MoveTemp(GPending);
				GPending.Reset();
				for (const TWeakObjectPtr<AUsdStageActor>& Weak : Pending)
				{
					CheckActor(Weak.Get(), 0);
				}
				return false;
			}));
		}

		void Bind(AUsdStageActor* StageActor)
		{
			if (!IsEditorWorldActor(StageActor) || TheatreRenderChild::IsRenderChild())
			{
				return;
			}
			for (auto It = GStageChangedHandles.CreateIterator(); It; ++It)
			{
				if (!It.Key().IsValid())
				{
					It.RemoveCurrent();
				}
			}
			const TWeakObjectPtr<AUsdStageActor> Weak(StageActor);
			if (const FDelegateHandle* Existing = GStageChangedHandles.Find(Weak))
			{
				StageActor->OnStageChanged.Remove(*Existing);
			}
			GStageChangedHandles.Add(Weak, StageActor->OnStageChanged.AddLambda([Weak]() { Schedule(Weak.Get()); }));
			Schedule(StageActor);
		}

		FString OpenStageMaster()
		{
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!World)
			{
				return FString();
			}
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				FString Master;
				TheatreSceneFormat::ReadSceneFormat(**It, &Master);
				if (!Master.IsEmpty())
				{
					return Master;
				}
			}
			return FString();
		}

		void CheckCommand(const TArray<FString>& Args)
		{
			// The console always forces: it reads even while the versioned layout is off, and re-shows offers declined
			// this session. "force" is accepted for symmetry with the run sheets.
			FString Path;
			for (const FString& Arg : Args)
			{
				if (!Arg.Equals(TEXT("force"), ESearchCase::IgnoreCase))
				{
					Path = Arg;
				}
			}
			Path = Path.IsEmpty() ? OpenStageMaster() : Path;
			if (Path.IsEmpty())
			{
				UE_LOG(LogTheatrePrevizPins, Warning, TEXT("Usage: Theatre.Previz.Check [stage path] [force]   (no path and no open Theatre scene)"));
				return;
			}
			CheckSequence(Path, /*bForce*/ true);
		}

		void UpdateCommand(const TArray<FString>& Args)
		{
			if (Args.Num() < 3 || !Args[2].IsNumeric())
			{
				UE_LOG(LogTheatrePrevizPins, Warning, TEXT("Usage: Theatre.Previz.Update <asset_type> <asset_name> <version> [prim path ...]   (the open scene's master)"));
				return;
			}
			const FString Master = OpenStageMaster();
			if (Master.IsEmpty())
			{
				UE_LOG(LogTheatrePrevizPins, Warning, TEXT("Theatre.Previz.Update: no open Theatre scene"));
				return;
			}
			TArray<FString> Prims(Args.GetData() + 3, Args.Num() - 3);
			ApplyUpdate(Master, Args[0], Args[1], FCString::Atoi(*Args[2]), Prims);
		}

		void UpgradeCommand(const TArray<FString>& Args)
		{
			const FString Path = Args.Num() > 0 ? Args[0] : OpenStageMaster();
			if (Path.IsEmpty())
			{
				UE_LOG(LogTheatrePrevizPins, Warning, TEXT("Usage: Theatre.Previz.Upgrade [stage path]   (no path and no open Theatre scene)"));
				return;
			}
			RunLayoutUpgrade(Path);
		}

		FAutoConsoleCommand GCheckCmd(TEXT("Theatre.Previz.Check"),
			TEXT("Check the open scene's (or <stage path>'s) previz pins now: missing / incomplete pinned versions, available updates, legacy placements. ")
			TEXT("Read-only. 'force' reads even while theatre_py's versioned previz layout is off. Usage: Theatre.Previz.Check [stage path] [force]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&CheckCommand));
		FAutoConsoleCommand GUpdateCmd(TEXT("Theatre.Previz.Update"),
			TEXT("Move placements of a previz assembly in the open scene's master to <version> (all, or only the prims named). One undo step; master is not saved. ")
			TEXT("Usage: Theatre.Previz.Update <asset_type> <asset_name> <version> [prim path ...]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&UpdateCommand));
		FAutoConsoleCommand GUpgradeCmd(TEXT("Theatre.Previz.Upgrade"),
			TEXT("Run the previz layout step on the open scene (or <stage path>): adopt legacy previz trees as v001, re-home legacy dprims into their hashed directories. ")
			TEXT("WRITES master and new directories, after a backup to {seq}/.theatre_backup/. Usage: Theatre.Previz.Upgrade [stage path]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&UpgradeCommand));
	}

	void Startup()
	{
		GActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddStatic(&Bind);
		if (UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
		{
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				Bind(*It);
			}
		}
	}

	void Shutdown()
	{
		AUsdStageActor::OnActorLoaded.Remove(GActorLoadedHandle);
		GActorLoadedHandle.Reset();
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			for (const TPair<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle>& Pair : GStageChangedHandles)
			{
				if (AUsdStageActor* StageActor = Pair.Key.Get())
				{
					StageActor->OnStageChanged.Remove(Pair.Value);
				}
			}
		}
		GStageChangedHandles.Reset();
		if (GTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GTicker);
			GTicker.Reset();
		}
		GPending.Reset();
	}
}

#undef LOCTEXT_NAMESPACE
