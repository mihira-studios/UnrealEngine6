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

		/** Sequence folders (normalised, trailing slash) locked read-only this session. Never cleared: the lock holds
		 *  for the whole session even if the file's stamp is later edited. */
		TSet<FString>& ReadOnlySequenceDirs()
		{
			static TSet<FString> Dirs;
			return Dirs;
		}

		/** Why a sequence locked by LockReadOnly is read-only (keyed like ReadOnlySequenceDirs). Absent = newer format. */
		TMap<FString, FString>& ReadOnlyReasons()
		{
			static TMap<FString, FString> Reasons;
			return Reasons;
		}

		/** The sequence folder a master layer lives in (D for D/master/D_master.usda), normalised, trailing slash. */
		FString SequenceDirOfMaster(const FString& MasterPath)
		{
			FString Out = NormalisePath(FPaths::GetPath(FPaths::GetPath(MasterPath)));
			while (Out.EndsWith(TEXT("/")))
			{
				Out.LeftChopInline(1);
			}
			return Out.IsEmpty() ? Out : Out + TEXT("/");
		}

		/** SequenceDir is SequenceDirOfMaster's output (normalised, trailing slash). */
		bool IsUnderSequenceDir(const FString& SequenceDir, const FString& Path)
		{
			return !SequenceDir.IsEmpty() && !Path.IsEmpty() && NormalisePath(Path).StartsWith(SequenceDir);
		}

#if USE_USD_SDK
		/** Stop every layer of the stage's sequence from being saved, by anyone (Theatre's save paths, the USD Stage
		 *  editor's Save, Python's Layer.Save): the layer stack plus every used layer (clips, payloads) inside the
		 *  sequence folder. Returns how many layers were newly locked. Idempotent. */
		int32 LockSequenceLayers(const AUsdStageActor& StageActor, const FString& SequenceDir)
		{
			FScopedUsdAllocs UsdAllocs;
			UE::FUsdStage Stage = StageActor.GetUsdStage();
			if (!Stage)
			{
				return 0;
			}
			const pxr::UsdStageRefPtr PxrStage{Stage};
			int32 Locked = 0;
			const auto Lock = [&Locked](const pxr::SdfLayerHandle& Layer)
			{
				if (Layer && !Layer->IsAnonymous() && Layer->PermissionToSave())
				{
					Layer->SetPermissionToSave(false);
					++Locked;
				}
			};
			for (const pxr::SdfLayerHandle& Layer : PxrStage->GetLayerStack(/*includeSessionLayers*/ false))
			{
				Lock(Layer);
			}
			for (const pxr::SdfLayerHandle& Layer : PxrStage->GetUsedLayers())
			{
				if (Layer && IsUnderSequenceDir(SequenceDir, UTF8_TO_TCHAR(Layer->GetRealPath().c_str())))
				{
					Lock(Layer);
				}
			}
			return Locked;
		}
#endif	  // USE_USD_SDK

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

	EFormatRelation ClassifyFormat(int32 Found, int32 Current)
	{
		if (Found == INDEX_NONE)
		{
			return EFormatRelation::Unknown;
		}
		return Found < Current ? EFormatRelation::Older : Found > Current ? EFormatRelation::Newer : EFormatRelation::Current;
	}

	bool IsPathInSequenceOfMaster(const FString& MasterPath, const FString& Path)
	{
		return IsUnderSequenceDir(SequenceDirOfMaster(MasterPath), Path);
	}

	bool IsPathInReadOnlySequence(const FString& Path)
	{
		if (Path.IsEmpty())
		{
			return false;
		}
		const FString Normalised = NormalisePath(Path);
		for (const FString& Dir : ReadOnlySequenceDirs())
		{
			if (Normalised.StartsWith(Dir))
			{
				return true;
			}
		}
		return false;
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

	bool IsStageReadOnly(const AUsdStageActor* StageActor)
	{
		if (!StageActor)
		{
			return false;
		}
		FString MasterPath;
		const int32 Found = ReadSceneFormat(*StageActor, &MasterPath);
		return ClassifyFormat(Found, CurrentVersion) == EFormatRelation::Newer || IsPathInReadOnlySequence(MasterPath);
	}

	bool RefuseSaveIfReadOnly(const TCHAR* What)
	{
		const AUsdStageActor* StageActor = FindStageActor();
		if (!IsStageReadOnly(StageActor))
		{
			return false;
		}
		FString MasterPath;
		const int32 Found = ReadSceneFormat(*StageActor, &MasterPath);
		const FString* Why = ReadOnlyReasons().Find(SequenceDirOfMaster(MasterPath));
		if (Why && ClassifyFormat(Found, CurrentVersion) != EFormatRelation::Newer)
		{
			UE_LOG(LogTheatreSceneFormat, Warning, TEXT("REFUSED: %s - this scene is open READ-ONLY (%s); nothing is saved."), What, **Why);
			return true;
		}
		UE_LOG(LogTheatreSceneFormat, Warning, TEXT("REFUSED: %s - this scene was made with a newer Theatre and is open READ-ONLY; nothing is saved. Update Theatre to edit it."), What);
		return true;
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
		if (!StageActor || IsEngineExitRequested() || TheatreRenderChild::IsRenderChild())
		{
			return;
		}
		FString MasterPath;
		const int32 Found = ReadSceneFormat(*StageActor, &MasterPath);
		const EFormatRelation Relation = ClassifyFormat(Found, CurrentVersion);
		if (Relation != EFormatRelation::Newer && !MasterPath.IsEmpty() && IsPathInReadOnlySequence(MasterPath))
		{
			// Locked by LockReadOnly this session: lock the layers added since, and never offer an upgrade (it writes).
#if USE_USD_SDK
			LockSequenceLayers(*StageActor, SequenceDirOfMaster(MasterPath));
#endif	  // USE_USD_SDK
			return;
		}
		if (Relation == EFormatRelation::Newer)
		{
			// Locked on EVERY call, notified once: a layer added to the stack after the first call (a shot entered, a
			// clip layer) is locked by the next OnStageChanged. Lock first, independent of Slate being up.
			const FString SequenceDir = SequenceDirOfMaster(MasterPath);
			ReadOnlySequenceDirs().Add(SequenceDir);
#if USE_USD_SDK
			const int32 NumLocked = LockSequenceLayers(*StageActor, SequenceDir);
			if (NumLocked > 0)
			{
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("%s is scene format %d (this build reads up to %d): READ-ONLY, %d layer(s) locked against saving."),
					*MasterPath, Found, CurrentVersion, NumLocked);
			}
#endif	  // USE_USD_SDK
			const FString NewerKey = NormalisePath(MasterPath);
			if (FSlateApplication::IsInitialized() && !OfferedMasters().Contains(NewerKey))
			{
				OfferedMasters().Add(NewerKey);
				Post(FText::Format(
					LOCTEXT("Newer", "This scene was made with a newer Theatre (format {0}, this build reads up to {1}). It is open READ-ONLY; nothing you change will be saved. Update Theatre to edit it."),
					FText::AsNumber(Found), FText::AsNumber(CurrentVersion)), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			}
			return;
		}
		if (Relation != EFormatRelation::Older || !FSlateApplication::IsInitialized())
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

	void LockReadOnly(AUsdStageActor& StageActor, const FText& Why)
	{
		FString MasterPath;
		ReadSceneFormat(StageActor, &MasterPath);
		if (MasterPath.IsEmpty())
		{
			return;
		}
		const FString SequenceDir = SequenceDirOfMaster(MasterPath);
		ReadOnlySequenceDirs().Add(SequenceDir);
		ReadOnlyReasons().Add(SequenceDir, Why.ToString());
		int32 NumLocked = 0;
#if USE_USD_SDK
		NumLocked = LockSequenceLayers(StageActor, SequenceDir);
#endif	  // USE_USD_SDK
		UE_LOG(LogTheatreSceneFormat, Warning, TEXT("%s: READ-ONLY for this session (%s), %d layer(s) locked against saving."),
			*MasterPath, *Why.ToString(), NumLocked);
		const FString Key = NormalisePath(MasterPath);
		if (FSlateApplication::IsInitialized() && !OfferedMasters().Contains(Key))
		{
			OfferedMasters().Add(Key);
			Post(FText::Format(LOCTEXT("LockedReadOnly", "This scene is open READ-ONLY: {0} Nothing you change will be saved."), Why),
				SNotificationItem::CS_Fail, /*bPersistent*/ true);
		}
	}

	bool RunUpgrade(const FString& StagePath)
	{
		if (IsPathInReadOnlySequence(StagePath))
		{
			UE_LOG(LogTheatreSceneFormat, Warning, TEXT("REFUSED: scene upgrade of %s - made with a newer Theatre, open READ-ONLY. Update Theatre."), *StagePath);
			Post(LOCTEXT("UpgradeNewer", "This scene was made with a newer Theatre and cannot be upgraded by this build. Update Theatre."), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return false;
		}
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
