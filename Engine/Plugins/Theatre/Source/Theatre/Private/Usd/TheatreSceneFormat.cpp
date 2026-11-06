// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreSceneFormat.h"

#include "Blocking/TheatreGenAnimDispatch.h"
#include "TheatreRenderChild.h"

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
#include "Misc/Paths.h"
#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/Notifications/SNotificationList.h"

#if USE_USD_SDK
#include "USDMemory.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/stringUtils.h"
#include "pxr/base/vt/dictionary.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

#define LOCTEXT_NAMESPACE "TheatreSceneFormat"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSceneFormat, Log, All);

namespace TheatreSceneFormat
{
	namespace
	{
#if USE_USD_SDK
		// Must match theatre_py utils/scene_format.SCENE_FORMAT_KEY.
		constexpr const char* StampKey = "theatre:sceneFormat";
#endif	  // USE_USD_SDK

		/** Masters already offered this session (normalised paths). */
		TSet<FString>& OfferedMasters()
		{
			static TSet<FString> Offered;
			return Offered;
		}

		FString NormalisePath(const FString& Path)
		{
			FString Out = FPaths::ConvertRelativePathToFull(Path);
			FPaths::NormalizeFilename(Out);
			return Out.ToLower();
		}

		/** Dismissable notification. bPersistent = stays until dismissed (a condition the user must act on). */
		void Post(const FText& Message, SNotificationItem::ECompletionState State, bool bPersistent)
		{
			if (IsEngineExitRequested() || !FSlateApplication::IsInitialized())
			{
				return;
			}
			FNotificationInfo Info(Message);
			Info.bUseSuccessFailIcons = true;
			Info.bUseLargeFont = false;
			if (bPersistent)
			{
				Info.bFireAndForget = false;
				Info.ExpireDuration = 0.f;
				TSharedPtr<TWeakPtr<SNotificationItem>> WeakHolder = MakeShared<TWeakPtr<SNotificationItem>>();
				Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("Dismiss", "Dismiss"), FText::GetEmpty(),
					FSimpleDelegate::CreateLambda([WeakHolder]()
					{
						if (TSharedPtr<SNotificationItem> Item = WeakHolder->Pin())
						{
							Item->SetCompletionState(SNotificationItem::CS_None);
							Item->ExpireAndFadeout();
						}
					}), State));
				if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
				{
					*WeakHolder = Item;
					Item->SetCompletionState(State);
				}
				return;
			}
			Info.ExpireDuration = 12.f;
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(State);
			}
		}

		const TArray<TSharedPtr<FJsonValue>>* ArrayField(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Name)
		{
			const TArray<TSharedPtr<FJsonValue>>* Out = nullptr;
			return Obj->TryGetArrayField(Name, Out) ? Out : nullptr;
		}

		FString StringOf(const TSharedPtr<FJsonValue>& Value, const TCHAR* Field)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			FString Out;
			if (Value.IsValid() && Value->TryGetObject(Obj) && Obj && (*Obj)->TryGetStringField(Field, Out))
			{
				return Out;
			}
			return Value.IsValid() ? Value->AsString() : FString();
		}

		FString JoinStrings(const TSharedPtr<FJsonValue>& Value, const TCHAR* Field)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			TArray<FString> Parts;
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			if (Value.IsValid() && Value->TryGetObject(Obj) && Obj && (*Obj)->TryGetArrayField(Field, Items))
			{
				for (const TSharedPtr<FJsonValue>& Item : *Items)
				{
					Parts.Add(Item->AsString());
				}
			}
			return Parts.Num() > 0 ? FString::Join(Parts, TEXT(", ")) : FString(TEXT("-"));
		}

		/** The last non-empty line of a Python traceback: the exception's own message. */
		FString LastLine(const FString& Text)
		{
			TArray<FString> Lines;
			Text.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
			return Lines.Num() > 0 ? Lines.Last().TrimStartAndEnd() : Text;
		}

		AUsdStageActor* FindStageActor()
		{
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!World)
			{
				return nullptr;
			}
			TActorIterator<AUsdStageActor> It(World);
			return It ? *It : nullptr;
		}

		void UpgradeCommand(const TArray<FString>& Args)
		{
			FString StagePath = Args.Num() > 0 ? Args[0] : FString();
			if (StagePath.IsEmpty())
			{
				if (const AUsdStageActor* Actor = FindStageActor())
				{
					StagePath = Actor->RootLayer.FilePath;
				}
			}
			if (StagePath.IsEmpty())
			{
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Usage: Theatre.Scene.Upgrade [stage path]   (no path and no open stage)"));
				return;
			}
			RunUpgrade(StagePath);
		}

		FAutoConsoleCommand GSceneUpgradeCmd(
			TEXT("Theatre.Scene.Upgrade"),
			TEXT("Upgrade the open scene's sequence (or the sequence holding <stage path>) to the current Theatre scene format. ")
			TEXT("WRITES every layer it changes, after copying each to {seq}/.theatre_backup/<UTC time>/. Usage: Theatre.Scene.Upgrade [stage path]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&UpgradeCommand));

		// --- the open hook (Startup) -------------------------------------------------------------------------------

		FDelegateHandle GActorLoadedHandle;
		TMap<TWeakObjectPtr<AUsdStageActor>, FDelegateHandle> GStageChangedHandles;
		TSet<TWeakObjectPtr<AUsdStageActor>> GPendingOffers;
		FTSTicker::FDelegateHandle GOfferTicker;

		bool IsEditorWorldActor(const AUsdStageActor* StageActor)
		{
			const UWorld* World = IsValid(StageActor) ? StageActor->GetWorld() : nullptr;
			return World && World->WorldType == EWorldType::Editor;
		}

		/** Offer on the next tick: OnStageChanged fires mid-SetRootLayer (close, open, load each broadcast) and before
		 *  FTheatreOpenUsdStage's in-memory sublayer guards run; one deferred offer per actor sees the settled stack. */
		void ScheduleOffer(AUsdStageActor* StageActor)
		{
			if (!IsEditorWorldActor(StageActor) || TheatreRenderChild::IsRenderChild())
			{
				return;
			}
			GPendingOffers.Add(StageActor);
			if (GOfferTicker.IsValid())
			{
				return;
			}
			GOfferTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				GOfferTicker.Reset();
				const TSet<TWeakObjectPtr<AUsdStageActor>> Pending = MoveTemp(GPendingOffers);
				GPendingOffers.Reset();
				for (const TWeakObjectPtr<AUsdStageActor>& Weak : Pending)
				{
					if (AUsdStageActor* Actor = Weak.Get(); IsEditorWorldActor(Actor))
					{
						OfferUpgradeIfOlder(Actor);
					}
				}
				return false;
			}));
		}

		void BindStageActor(AUsdStageActor* StageActor)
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
			GStageChangedHandles.Add(Weak, StageActor->OnStageChanged.AddLambda([Weak]() { ScheduleOffer(Weak.Get()); }));
			ScheduleOffer(StageActor);	  // a stage already open when bound (module start-up, re-bind)
		}
	}

	int32 FindSequenceMasterIndex(TConstArrayView<FString> LayerRealPaths)
	{
		for (int32 Index = 0; Index < LayerRealPaths.Num(); ++Index)
		{
			FString Path = LayerRealPaths[Index];
			FPaths::NormalizeFilename(Path);
			while (Path.EndsWith(TEXT("/")))
			{
				Path.LeftChopInline(1);
			}
			if (Path.IsEmpty())
			{
				continue;	 // anonymous / in-memory layer: no real path
			}
			const FString MasterDir = FPaths::GetPath(Path);
			const FString SequenceDir = FPaths::GetPath(MasterDir);
			const FString SequenceName = FPaths::GetCleanFilename(SequenceDir);
			if (SequenceName.IsEmpty() || !FPaths::GetCleanFilename(MasterDir).Equals(TEXT("master"), ESearchCase::IgnoreCase))
			{
				continue;
			}
			// Case-insensitive like the Windows file system theatre_py's is_file() check runs on.
			if (FPaths::GetCleanFilename(Path).Equals(SequenceName + TEXT("_master.usda"), ESearchCase::IgnoreCase))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	int32 ReadSceneFormat(const AUsdStageActor& StageActor, FString* OutMasterPath)
	{
#if USE_USD_SDK
		FScopedUsdAllocs UsdAllocs;
		UE::FUsdStage Stage = StageActor.GetUsdStage();	   // the wrapper converts to pxr only from a non-const reference
		if (!Stage)
		{
			return INDEX_NONE;
		}
		const pxr::UsdStageRefPtr PxrStage{Stage};
		const pxr::SdfLayerHandleVector Layers = PxrStage->GetLayerStack(/*includeSessionLayers*/ false);
		TArray<FString> RealPaths;
		RealPaths.Reserve(static_cast<int32>(Layers.size()));
		for (const pxr::SdfLayerHandle& Layer : Layers)
		{
			RealPaths.Add(Layer ? FString(UTF8_TO_TCHAR(Layer->GetRealPath().c_str())) : FString());
		}
		const int32 MasterIndex = FindSequenceMasterIndex(RealPaths);
		if (MasterIndex == INDEX_NONE)
		{
			return INDEX_NONE;
		}
		const pxr::SdfLayerHandle& Layer = Layers[MasterIndex];
		if (OutMasterPath)
		{
			*OutMasterPath = RealPaths[MasterIndex];
		}
		const pxr::VtDictionary Data = Layer->GetCustomLayerData();
		const auto It = Data.find(StampKey);
		if (It == Data.end())
		{
			return LegacyVersion;
		}
		const pxr::VtValue& Value = It->second;
		if (Value.IsHolding<int>())
		{
			return Value.UncheckedGet<int>();
		}
		if (Value.IsHolding<int64_t>())
		{
			return static_cast<int32>(Value.UncheckedGet<int64_t>());
		}
		UE_LOG(LogTheatreSceneFormat, Warning, TEXT("%s: %s is not an int (%s); not offering an upgrade"),
			UTF8_TO_TCHAR(Layer->GetIdentifier().c_str()), UTF8_TO_TCHAR(StampKey), UTF8_TO_TCHAR(Value.GetTypeName().c_str()));
#endif	  // USE_USD_SDK
		return INDEX_NONE;
	}

	void Startup()
	{
		GActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddStatic(&BindStageActor);
		// Stage actors that registered before this module loaded (PostEngineInit): bind them too.
		if (UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
		{
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				BindStageActor(*It);
			}
		}
	}

	void Shutdown()
	{
		AUsdStageActor::OnActorLoaded.Remove(GActorLoadedHandle);
		GActorLoadedHandle.Reset();
		// Late in engine exit the UObject array may already be gone: never resolve the weak pointers then (the actors die with it).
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
		if (GOfferTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GOfferTicker);
			GOfferTicker.Reset();
		}
		GPendingOffers.Reset();
	}

	void OfferUpgradeIfOlder(AUsdStageActor* StageActor)
	{
		if (!StageActor || IsEngineExitRequested() || !FSlateApplication::IsInitialized() || TheatreRenderChild::IsRenderChild())
		{
			return;
		}
		FString MasterPath;
		const int32 Found = ReadSceneFormat(*StageActor, &MasterPath);
		if (Found == INDEX_NONE || Found >= CurrentVersion)
		{
			return;
		}
		const FString Key = NormalisePath(MasterPath);
		if (OfferedMasters().Contains(Key))
		{
			return;
		}
		OfferedMasters().Add(Key);

		// The master path addresses the sequence whatever the root is (scene root, shot root); upgrade_scene_format
		// walks up from it.
		const FString StagePath = MasterPath;
		UE_LOG(LogTheatreSceneFormat, Warning, TEXT("%s is scene format %d (current %d): offering the upgrade."), *MasterPath, Found, CurrentVersion);

		FNotificationInfo Info(FText::Format(
			LOCTEXT("Offer", "This scene was made with an older Theatre (scene format {0}; this Theatre writes {1}). Upgrade it?\nEvery file the upgrade rewrites is backed up first."),
			FText::AsNumber(Found), FText::AsNumber(CurrentVersion)));
		Info.bFireAndForget = false;
		Info.ExpireDuration = 0.f;
		Info.bUseSuccessFailIcons = true;
		Info.bUseLargeFont = false;
		TSharedPtr<TWeakPtr<SNotificationItem>> WeakHolder = MakeShared<TWeakPtr<SNotificationItem>>();
		auto Close = [WeakHolder]()
		{
			if (TSharedPtr<SNotificationItem> Item = WeakHolder->Pin())
			{
				Item->SetCompletionState(SNotificationItem::CS_None);
				Item->ExpireAndFadeout();
			}
		};
		Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("Upgrade", "Upgrade"),
			LOCTEXT("UpgradeTip", "Upgrade this sequence's files now. Each file it rewrites is copied to .theatre_backup first."),
			FSimpleDelegate::CreateLambda([Close, StagePath]()
			{
				Close();
				RunUpgrade(StagePath);
			}), SNotificationItem::CS_Pending));
		Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("NotNow", "Not now"),
			LOCTEXT("NotNowTip", "Keep working on the older format. Theatre.Scene.Upgrade upgrades it later."),
			FSimpleDelegate::CreateLambda([Close]() { Close(); }), SNotificationItem::CS_Pending));
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			*WeakHolder = Item;
			Item->SetCompletionState(SNotificationItem::CS_Pending);
		}
	}

	bool RunUpgrade(const FString& StagePath)
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		TSharedPtr<FJsonValue> Result;
		FString Error;
		if (!TheatreGenAnim::CallPython(TEXT("stagelib.upgrade_scene_format"), Kwargs, Result, Error))
		{
			UE_LOG(LogTheatreSceneFormat, Error, TEXT("Scene upgrade of %s failed: %s"), *StagePath, *Error);
			Post(FText::Format(LOCTEXT("Failed", "The scene upgrade did not run: {0}\nNothing was saved unless the log says otherwise; the backup folder holds the originals."),
				FText::FromString(LastLine(Error))), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return false;
		}
		const TSharedPtr<FJsonObject>* ObjPtr = nullptr;
		if (!Result.IsValid() || !Result->TryGetObject(ObjPtr) || !ObjPtr)
		{
			UE_LOG(LogTheatreSceneFormat, Error, TEXT("Scene upgrade of %s returned no report"), *StagePath);
			return false;
		}
		const TSharedPtr<FJsonObject> Report = *ObjPtr;

		bool bAlready = false;
		Report->TryGetBoolField(TEXT("already"), bAlready);
		if (bAlready)
		{
			UE_LOG(LogTheatreSceneFormat, Log, TEXT("%s is already the current scene format."), *StagePath);
			Post(LOCTEXT("Already", "This scene is already in the current Theatre format."), SNotificationItem::CS_Success, false);
			return true;
		}

		const TArray<TSharedPtr<FJsonValue>>* Converted = ArrayField(Report, TEXT("converted"));
		const TArray<TSharedPtr<FJsonValue>>* Oriented = ArrayField(Report, TEXT("oriented"));
		const TArray<TSharedPtr<FJsonValue>>* Left = ArrayField(Report, TEXT("left_as_matrix"));
		const TArray<TSharedPtr<FJsonValue>>* Animated = ArrayField(Report, TEXT("animated"));
		FString BackupDir;
		Report->TryGetStringField(TEXT("backup_dir"), BackupDir);

		if (Converted)
		{
			for (const TSharedPtr<FJsonValue>& Entry : *Converted)
			{
				UE_LOG(LogTheatreSceneFormat, Log, TEXT("  converted %s in %s"), *StringOf(Entry, TEXT("prim")), *StringOf(Entry, TEXT("layer")));
			}
		}
		if (Oriented)
		{
			for (const TSharedPtr<FJsonValue>& Entry : *Oriented)
			{
				UE_LOG(LogTheatreSceneFormat, Log, TEXT("  default orient on %s"), *Entry->AsString());
			}
		}
		if (Left)
		{
			for (const TSharedPtr<FJsonValue>& Entry : *Left)
			{
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("  left as a matrix: %s in %s - %s"),
					*StringOf(Entry, TEXT("prim")), *StringOf(Entry, TEXT("layer")), *StringOf(Entry, TEXT("why")));
			}
		}

		// "Has animation" = a take or the shot's own layers animate it; a per-shot placement keyed into the scene clips
		// is not animation (lead: warn "if and only if they have animation") - it is logged, never put in the warning.
		TArray<FString> AnimatedNames;
		int32 Placements = 0;
		if (Animated)
		{
			for (const TSharedPtr<FJsonValue>& Entry : *Animated)
			{
				const FString Prim = StringOf(Entry, TEXT("prim"));
				const FString Kind = StringOf(Entry, TEXT("kind"));
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("  left as it is (%s): %s - shots %s; takes %s"),
					*Kind, *Prim, *JoinStrings(Entry, TEXT("shots")), *JoinStrings(Entry, TEXT("takes")));
				if (Kind == TEXT("clip_placement"))
				{
					++Placements;
				}
				else
				{
					AnimatedNames.Add(FPaths::GetCleanFilename(Prim));
				}
			}
		}

		const int32 NumConverted = Converted ? Converted->Num() : 0;
		const int32 NumOriented = Oriented ? Oriented->Num() : 0;
		const int32 NumLeft = Left ? Left->Num() : 0;
		UE_LOG(LogTheatreSceneFormat, Log, TEXT("Scene upgraded to format %d: %d converted, %d oriented, %d left as a matrix, %d animated, %d per-shot placements kept. Backup: %s"),
			CurrentVersion, NumConverted, NumOriented, NumLeft, AnimatedNames.Num(), Placements, *BackupDir);
		Post(FText::Format(
			LOCTEXT("Done", "Scene upgraded: {0} transform(s) converted to translate / orient / scale, {1} prim(s) given a default orient, {2} kept as they were (see the log).\nBackup: {3}"),
			FText::AsNumber(NumConverted), FText::AsNumber(NumOriented), FText::AsNumber(NumLeft + Placements + AnimatedNames.Num()),
			FText::FromString(BackupDir)), SNotificationItem::CS_Success, /*bPersistent*/ false);

		if (AnimatedNames.Num() > 0)
		{
			constexpr int32 MaxNamed = 12;
			FString Names = FString::Join(TArrayView<const FString>(AnimatedNames.GetData(), FMath::Min(AnimatedNames.Num(), MaxNamed)), TEXT(", "));
			if (AnimatedNames.Num() > MaxNamed)
			{
				Names += FString::Printf(TEXT(" and %d more (see the log)"), AnimatedNames.Num() - MaxNamed);
			}
			Post(FText::Format(
				LOCTEXT("Animated", "These prims have animation and were left as they are: {0}.\nThey play correctly until then; re-record their takes (choreoGRAPH Record) to upgrade them."),
				FText::FromString(Names)), SNotificationItem::CS_Fail, /*bPersistent*/ true);
		}
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
