// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreSceneFormat.h"

#include "Blocking/TheatreGenAnimDispatch.h"
#include "TheatreRenderChild.h"
#include "Usd/TheatreSceneDataSave.h"
#include "Usd/TheatreUassetExport.h"

#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IPythonScriptPlugin.h"
#include "Misc/DateTime.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/Notifications/SNotificationList.h"

#include <atomic>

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
		TAutoConsoleVariable<int32> CVarSceneFormat3(
			TEXT("Theatre.SceneFormat.Format3"), 1,
			TEXT("Kill switch for scene format 3 (scene data in USD, slices C1 / C2). 1 (default) = allowed: this session uses the format theatre_py writes (querylib.get_scene_format_version), up to what this build can write. 0 = force format 2 whatever theatre_py writes (a format-3 scene then opens READ-ONLY as newer)."),
			ECVF_Default);

		/** theatre_py's answer, once per session: INDEX_NONE = not asked yet (or Python was not ready to answer). */
		std::atomic<int32> GPythonSceneFormat{INDEX_NONE};
		double GPythonAskedAt = -1.0;
	}

	int32 ResolveActiveVersion(bool bAllowed, int32 PythonFormat)
	{
		if (!bAllowed || PythonFormat == INDEX_NONE)
		{
			return 2;
		}
		// Floor 2 (agent decision, slice C2): every theatre_py in use writes 2 or 3; a lower answer must never make a
		// format-2 scene read as newer.
		return FMath::Clamp(PythonFormat, 2, CurrentVersion);
	}

	int32 ActiveVersion()
	{
		if (CVarSceneFormat3.GetValueOnAnyThread() == 0)
		{
			return ResolveActiveVersion(false, INDEX_NONE);
		}
		int32 Python = GPythonSceneFormat.load();
		if (Python == INDEX_NONE && IsInGameThread())
		{
			// Ask through the normal dispatch. Python not initialised yet: 2 for now, ask again later (at most every 5 s,
			// so an early caller cannot pin the whole session to 2). Python answered with an error (an older theatre_py
			// without the handler, a broken install): 2 for the session, logged once.
			const IPythonScriptPlugin* PythonPlugin = IPythonScriptPlugin::Get();
			const double Now = FPlatformTime::Seconds();
			if (PythonPlugin && PythonPlugin->IsPythonInitialized() && (GPythonAskedAt < 0.0 || Now - GPythonAskedAt > 5.0))
			{
				GPythonAskedAt = Now;
				TSharedPtr<FJsonValue> Result;
				FString Error;
				double Number = 0.0;
				if (TheatreGenAnim::CallPython(TEXT("querylib.get_scene_format_version"), MakeShared<FJsonObject>(), Result, Error)
					&& Result.IsValid() && Result->TryGetNumber(Number))
				{
					Python = FMath::RoundToInt32(Number);
					UE_LOG(LogTheatreSceneFormat, Log, TEXT("theatre_py writes scene format %d; this build writes up to %d: this session uses %d%s."),
						Python, CurrentVersion, ResolveActiveVersion(true, Python), ResolveActiveVersion(true, Python) >= 3 ? TEXT(" (scene data in USD)") : TEXT(""));
				}
				else
				{
					Python = 2;
					UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Could not ask theatre_py which scene format it writes (%s): this session uses scene format 2."),
						Error.IsEmpty() ? TEXT("no answer") : *Error);
				}
				GPythonSceneFormat.store(Python);
			}
		}
		return ResolveActiveVersion(true, Python);
	}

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
			// "usd-only" anywhere = the user's explicit second confirmation for shots with no Theatre timeline data on this
			// machine. Without it such an upgrade logs the shots and how to confirm, and writes nothing.
			EUsdOnlyConfirmation UsdOnly = EUsdOnlyConfirmation::Refuse;
			FString StagePath;
			for (const FString& Arg : Args)
			{
				if (Arg.Equals(TEXT("usd-only"), ESearchCase::IgnoreCase))
				{
					UsdOnly = EUsdOnlyConfirmation::Confirmed;
				}
				else if (StagePath.IsEmpty())
				{
					StagePath = Arg;
				}
				else
				{
					UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Usage: Theatre.Scene.Upgrade [stage path] [usd-only]   (unexpected '%s'; nothing run)"), *Arg);
					return;
				}
			}
			if (StagePath.IsEmpty())
			{
				if (const AUsdStageActor* Actor = FindStageActor())
				{
					StagePath = Actor->RootLayer.FilePath;
				}
			}
			if (StagePath.IsEmpty())
			{
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Usage: Theatre.Scene.Upgrade [stage path] [usd-only]   (no path and no open stage)"));
				return;
			}
			RunUpgrade(StagePath, UsdOnly);
		}

		FAutoConsoleCommand GSceneUpgradeCmd(
			TEXT("Theatre.Scene.Upgrade"),
			TEXT("Upgrade the open scene's sequence (or the sequence holding <stage path>) to the current Theatre scene format. ")
			TEXT("WRITES every layer it changes, after copying each to {seq}/.theatre_backup/<UTC time>/. Exports this machine's Theatre ")
			TEXT("timeline data (scene uasset) first. Shots with no such data are built from USD alone ONLY with the explicit flag usd-only; ")
			TEXT("without it they are listed and nothing is written. Usage: Theatre.Scene.Upgrade [stage path] [usd-only]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&UpgradeCommand));

		/** Why a sequence holding Path was locked by LockReadOnly; empty when it is not, or is read-only for its format. */
		FString ReadOnlyReasonFor(const FString& Path)
		{
			const FString Normalised = NormalisePath(Path);
			for (const TPair<FString, FString>& Pair : ReadOnlyReasons())
			{
				if (Normalised.StartsWith(Pair.Key))
				{
					return Pair.Value;
				}
			}
			return FString();
		}

		/** One log line per entry of a report list (objects as condensed JSON). */
		void LogReportList(const TSharedPtr<FJsonObject>& Report, const TCHAR* Key, bool bWarn)
		{
			const TArray<TSharedPtr<FJsonValue>>* Items = ArrayField(Report, Key);
			if (!Items)
			{
				return;
			}
			for (const TSharedPtr<FJsonValue>& Item : *Items)
			{
				FString Line;
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (Item.IsValid() && Item->TryGetObject(Obj) && Obj && Obj->IsValid())
				{
					const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
						TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line);
					FJsonSerializer::Serialize(*Obj, Writer);
				}
				else if (Item.IsValid())
				{
					Line = Item->AsString();
				}
				if (bWarn)
				{
					UE_LOG(LogTheatreSceneFormat, Warning, TEXT("  scene data %s: %s"), Key, *Line);
				}
				else
				{
					UE_LOG(LogTheatreSceneFormat, Log, TEXT("  scene data %s: %s"), Key, *Line);
				}
			}
		}

		int32 NumIn(const TSharedPtr<FJsonObject>& Report, const TCHAR* Key)
		{
			const TArray<TSharedPtr<FJsonValue>>* Items = ArrayField(Report, Key);
			return Items ? Items->Num() : 0;
		}

		/** The 1 -> 2 step's report (one transform convention): log every entry, one summary notice, and a persistent
		 *  warning naming the prims with animation it left alone. */
		void ReportTransformStep(const TSharedPtr<FJsonObject>& Report, int32 NewFormat, const FString& BackupDir)
		{
			const TArray<TSharedPtr<FJsonValue>>* Converted = ArrayField(Report, TEXT("converted"));
			const TArray<TSharedPtr<FJsonValue>>* Oriented = ArrayField(Report, TEXT("oriented"));
			const TArray<TSharedPtr<FJsonValue>>* Left = ArrayField(Report, TEXT("left_as_matrix"));
			const TArray<TSharedPtr<FJsonValue>>* Animated = ArrayField(Report, TEXT("animated"));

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
			UE_LOG(LogTheatreSceneFormat, Log, TEXT("Scene upgraded to format %d (transforms): %d converted, %d oriented, %d left as a matrix, %d animated, %d per-shot placements kept. Backup: %s"),
				NewFormat, NumConverted, NumOriented, NumLeft, AnimatedNames.Num(), Placements, *BackupDir);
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
		}

		/** The second confirmation (doc 112 5.3): Yes / No, default No - an unattended or dialog-less run never confirms. */
		bool AskUsdOnly(const FString& Message)
		{
			const FText Text = FText::Format(
				LOCTEXT("UsdOnlyAsk", "{0}\n\nUpgrade from USD alone now?\nYes: upgrade (every file it rewrites is backed up first).\nNo: nothing is written. Upgrade on the machine that has this scene's Theatre data instead."),
				FText::FromString(Message));
			return FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, Text,
				LOCTEXT("UsdOnlyTitle", "Upgrade scene: no Theatre timeline data on this machine")) == EAppReturnType::Yes;
		}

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

#if USE_USD_SDK
	namespace
	{
		/** A master layer's theatre:sceneFormat: LegacyVersion when absent, INDEX_NONE (logged) when not an int. */
		int32 StampOfMasterLayer(const pxr::SdfLayerHandle& Layer)
		{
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
			UE_LOG(LogTheatreSceneFormat, Warning, TEXT("%s: %s is not an int (%s)"),
				UTF8_TO_TCHAR(Layer->GetIdentifier().c_str()), UTF8_TO_TCHAR(StampKey), UTF8_TO_TCHAR(Value.GetTypeName().c_str()));
			return INDEX_NONE;
		}
	}
#endif	  // USE_USD_SDK

	int32 ReadSequenceFormat(const FString& PathInSequence, FString* OutMasterPath)
	{
		const FString SequenceDir = TheatreSceneData::FindSequenceDir(PathInSequence);
		if (SequenceDir.IsEmpty())
		{
			return INDEX_NONE;
		}
		const FString MasterPath = SequenceDir / TEXT("master") / (FPaths::GetCleanFilename(SequenceDir) + TEXT("_master.usda"));
		if (OutMasterPath)
		{
			*OutMasterPath = MasterPath;
		}
#if USE_USD_SDK
		FScopedUsdAllocs UsdAllocs;
		// FindOrOpen: the layer this process already holds (a stage's master, with any in-memory stamp) when open.
		const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::FindOrOpen(TCHAR_TO_UTF8(*MasterPath));
		if (!Layer)
		{
			return INDEX_NONE;
		}
		return StampOfMasterLayer(Layer);
#else
		return INDEX_NONE;
#endif	  // USE_USD_SDK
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
		return ClassifyFormat(Found, ActiveVersion()) == EFormatRelation::Newer || IsPathInReadOnlySequence(MasterPath);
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
		if (Why && ClassifyFormat(Found, ActiveVersion()) != EFormatRelation::Newer)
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
		// Slice C2 (lead 2026-11-19): the session's format comes from theatre_py. Until Python has answered, a format-3
		// scene must not be judged against the fallback 2 - that would lock it read-only ("newer") for the whole session.
		// Ask again a second later (Python initialises during startup), for up to a minute.
		const int32 Active = ActiveVersion();
		if (Found > Active && GPythonSceneFormat.load() == INDEX_NONE && CVarSceneFormat3.GetValueOnGameThread() != 0)
		{
			static int32 Retries = 0;
			if (Retries++ < 60)
			{
				TWeakObjectPtr<AUsdStageActor> Weak(StageActor);
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
				{
					OfferUpgradeIfOlder(Weak.Get());
					return false;
				}), 1.0f);
				return;
			}
			UE_LOG(LogTheatreSceneFormat, Warning, TEXT("theatre_py never answered which scene format it writes: %s (format %d) is judged against format 2."), *MasterPath, Found);
		}
		const EFormatRelation Relation = ClassifyFormat(Found, Active);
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
					*MasterPath, Found, ActiveVersion(), NumLocked);
			}
#endif	  // USE_USD_SDK
			const FString NewerKey = NormalisePath(MasterPath);
			if (FSlateApplication::IsInitialized() && !OfferedMasters().Contains(NewerKey))
			{
				OfferedMasters().Add(NewerKey);
				Post(FText::Format(
					LOCTEXT("Newer", "This scene was made with a newer Theatre (format {0}, this build reads up to {1}). It is open READ-ONLY; nothing you change will be saved. Update Theatre to edit it."),
					FText::AsNumber(Found), FText::AsNumber(ActiveVersion())), SNotificationItem::CS_Fail, /*bPersistent*/ true);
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
		UE_LOG(LogTheatreSceneFormat, Warning, TEXT("%s is scene format %d (current %d): offering the upgrade."), *MasterPath, Found, ActiveVersion());

		FNotificationInfo Info(FText::Format(
			LOCTEXT("Offer", "This scene was made with an older Theatre (scene format {0}; this Theatre writes {1}). Upgrade it?\nEvery file the upgrade rewrites is backed up first."),
			FText::AsNumber(Found), FText::AsNumber(ActiveVersion())));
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

	void RelockReadOnlyLayers(AUsdStageActor& StageActor)
	{
		FString MasterPath;
		ReadSceneFormat(StageActor, &MasterPath);
		if (MasterPath.IsEmpty() || !IsPathInReadOnlySequence(MasterPath))
		{
			return;
		}
#if USE_USD_SDK
		const int32 NumLocked = LockSequenceLayers(StageActor, SequenceDirOfMaster(MasterPath));
		if (NumLocked > 0)
		{
			UE_LOG(LogTheatreSceneFormat, Log, TEXT("%s is READ-ONLY: %d layer(s) composed since it was opened locked against saving."),
				*MasterPath, NumLocked);
		}
#endif	  // USE_USD_SDK
	}

#if WITH_DEV_AUTOMATION_TESTS
	void SetSequenceReadOnlyForTests(const FString& SequenceDir, bool bReadOnly)
	{
		FString Dir = NormalisePath(SequenceDir);
		while (Dir.EndsWith(TEXT("/")))
		{
			Dir.LeftChopInline(1);
		}
		if (Dir.IsEmpty())
		{
			return;
		}
		Dir += TEXT("/");	 // SequenceDirOfMaster's form
		if (bReadOnly)
		{
			ReadOnlySequenceDirs().Add(Dir);
		}
		else
		{
			ReadOnlySequenceDirs().Remove(Dir);
			ReadOnlyReasons().Remove(Dir);
		}
	}
#endif	  // WITH_DEV_AUTOMATION_TESTS

	FString ExtractUsdOnlyMessage(const FString& PythonError)
	{
		static const FString Token = TEXT("USD_ONLY_CONFIRMATION_REQUIRED");
		const int32 At = PythonError.Find(Token, ESearchCase::CaseSensitive);
		if (At == INDEX_NONE)
		{
			return FString();
		}
		FString Message = PythonError.RightChop(At + Token.Len());
		int32 LineEnd = INDEX_NONE;
		if (Message.FindChar(TEXT('\n'), LineEnd))
		{
			Message.LeftInline(LineEnd);
		}
		Message.TrimStartAndEndInline();
		Message.RemoveFromStart(TEXT(":"));
		Message.TrimStartAndEndInline();
		return Message.IsEmpty() ? FString(TEXT("Some of this scene's shots have no Theatre timeline data on this machine.")) : Message;
	}

	bool RunUpgrade(const FString& StagePath, EUsdOnlyConfirmation UsdOnly)
	{
		if (IsPathInReadOnlySequence(StagePath))
		{
			const FString Why = ReadOnlyReasonFor(StagePath);
			if (!Why.IsEmpty())
			{
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("REFUSED: scene upgrade of %s - open READ-ONLY this session (%s)."), *StagePath, *Why);
				Post(FText::Format(LOCTEXT("UpgradeLocked", "This scene is open READ-ONLY this session ({0}), so it is not upgraded."), FText::FromString(Why)),
					SNotificationItem::CS_Fail, /*bPersistent*/ true);
				return false;
			}
			UE_LOG(LogTheatreSceneFormat, Warning, TEXT("REFUSED: scene upgrade of %s - made with a newer Theatre, open READ-ONLY. Update Theatre."), *StagePath);
			Post(LOCTEXT("UpgradeNewer", "This scene was made with a newer Theatre and cannot be upgraded by this build. Update Theatre."), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return false;
		}

		// This machine's Theatre timeline data (the scene uasset) as theatre_uasset_export/1: the input of the 2 -> 3 step
		// (doc 112 5.1). Python reads it only for that step and copies it into the backup folder; a sequence with no
		// scene uasset here gets no file (Python then asks for the usd-only confirmation). A failed export stops the
		// upgrade: going on would build from USD alone data this machine does have.
		FString ExportFile;
		const FString SequenceDir = TheatreSceneData::FindSequenceDir(StagePath);
		if (!SequenceDir.IsEmpty() && ActiveVersion() >= 3)    // the export only feeds the 2 -> 3 step
		{
			const FString Candidate = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Theatre") / TEXT("SceneUpgrade") /
				FString::Printf(TEXT("%s_uasset_export_%s.json"), *FPaths::GetCleanFilename(SequenceDir), *FDateTime::UtcNow().ToString(TEXT("%Y%m%dT%H%M%SZ"))));
			FString ExportError;
			int32 NumShots = 0;
			switch (TheatreSceneData::ExportUassets(SequenceDir, Candidate, ExportError, &NumShots))
			{
			case TheatreSceneData::EUassetExportResult::Written:
				ExportFile = Candidate;
				UE_LOG(LogTheatreSceneFormat, Log, TEXT("Theatre timeline data of %s: %d shot(s) exported to %s"), *SequenceDir, NumShots, *ExportFile);
				break;
			case TheatreSceneData::EUassetExportResult::NoUasset:
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("No Theatre timeline data (scene uasset) for %s on this machine."), *SequenceDir);
				break;
			case TheatreSceneData::EUassetExportResult::Failed:
				UE_LOG(LogTheatreSceneFormat, Error, TEXT("Scene upgrade of %s not run: this machine's Theatre timeline data could not be exported: %s"), *StagePath, *ExportError);
				Post(FText::Format(LOCTEXT("ExportFailed", "The scene upgrade did not run: this machine's Theatre timeline data could not be read ({0}). Nothing was written."),
					FText::FromString(ExportError)), SNotificationItem::CS_Fail, /*bPersistent*/ true);
				return false;
			}
		}
		const auto DeleteExport = [&ExportFile]()
		{
			if (!ExportFile.IsEmpty())
			{
				IFileManager::Get().Delete(*ExportFile, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
			}
		};

		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		if (!ExportFile.IsEmpty())
		{
			Kwargs->SetStringField(TEXT("uasset_export_path"), ExportFile);
		}
		TSharedPtr<FJsonValue> Result;
		FString Error;
		bool bOk = TheatreGenAnim::CallPython(TEXT("stagelib.upgrade_scene_format"), Kwargs, Result, Error);
		if (!bOk)
		{
			// The second confirmation (doc 112 5.3): shots with no Theatre timeline data here would be built from USD alone.
			// Nothing was written; only the user's explicit yes re-runs it with usd_only_confirmed.
			const FString UsdOnlyMessage = ExtractUsdOnlyMessage(Error);
			if (!UsdOnlyMessage.IsEmpty())
			{
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Scene upgrade of %s needs a second confirmation: %s"), *StagePath, *UsdOnlyMessage);
				bool bConfirmed = false;
				switch (UsdOnly)
				{
				case EUsdOnlyConfirmation::Ask:
					bConfirmed = AskUsdOnly(UsdOnlyMessage);
					break;
				case EUsdOnlyConfirmation::Confirmed:
					bConfirmed = true;
					UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Confirmed on the command line (usd-only): upgrading from USD alone."));
					break;
				case EUsdOnlyConfirmation::Refuse:
					UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Nothing was written. To upgrade from USD alone anyway: Theatre.Scene.Upgrade %s usd-only"), *StagePath);
					break;
				}
				if (!bConfirmed)
				{
					DeleteExport();
					Post(LOCTEXT("UsdOnlyDeclined", "Scene upgrade not run: this machine has no Theatre timeline data for some shots (see the log). Nothing was written."),
						SNotificationItem::CS_Fail, /*bPersistent*/ false);
					return false;
				}
				Kwargs->SetBoolField(TEXT("usd_only_confirmed"), true);
				bOk = TheatreGenAnim::CallPython(TEXT("stagelib.upgrade_scene_format"), Kwargs, Result, Error);
			}
		}
		if (!bOk)
		{
			UE_LOG(LogTheatreSceneFormat, Error, TEXT("Scene upgrade of %s failed: %s"), *StagePath, *Error);
			if (!ExportFile.IsEmpty())
			{
				UE_LOG(LogTheatreSceneFormat, Error, TEXT("The Theatre timeline export it read is kept at %s"), *ExportFile);
			}
			Post(FText::Format(LOCTEXT("Failed", "The scene upgrade did not run: {0}\nNothing was saved unless the log says otherwise; the backup folder holds the originals."),
				FText::FromString(LastLine(Error))), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			return false;
		}
		DeleteExport();	   // the 2 -> 3 step kept its own copy in the backup folder (uasset_export.json)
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
			int32 PythonFormat = ActiveVersion();
			Report->TryGetNumberField(TEXT("scene_format"), PythonFormat);
			if (PythonFormat < ActiveVersion())
			{
				// theatre_py at THEATRE_PY_API writes an older format than this build: it reports a sequence at ITS version
				// as current. Say so instead of "already current" (the window between this build and c1_enable_format3.py).
				UE_LOG(LogTheatreSceneFormat, Warning, TEXT("Scene upgrade of %s: theatre_py (THEATRE_PY_API) writes scene format %d, this Theatre build writes %d. Nothing was upgraded. Install the theatre_py made for this build (format 3: .crew/scripts/c1_enable_format3.py)."),
					*StagePath, PythonFormat, ActiveVersion());
				Post(FText::Format(LOCTEXT("PythonBehind", "Not upgraded: this Theatre's Python (theatre_py) writes scene format {0}, but this build writes {1}. Install the theatre_py made for this build. Nothing was written."),
					FText::AsNumber(PythonFormat), FText::AsNumber(ActiveVersion())), SNotificationItem::CS_Fail, /*bPersistent*/ true);
				return false;
			}
			UE_LOG(LogTheatreSceneFormat, Log, TEXT("%s is already the current scene format."), *StagePath);
			Post(LOCTEXT("Already", "This scene is already in the current Theatre format."), SNotificationItem::CS_Success, false);
			return true;
		}

		// Which steps ran ("1->2", "2->3"); a report without the list predates format 3 and is the 1 -> 2 step alone.
		bool bRan1To2 = true;
		bool bRan2To3 = false;
		if (const TArray<TSharedPtr<FJsonValue>>* Steps = ArrayField(Report, TEXT("steps")))
		{
			bRan1To2 = Steps->ContainsByPredicate([](const TSharedPtr<FJsonValue>& V) { return V.IsValid() && V->AsString() == TEXT("1->2"); });
			bRan2To3 = Steps->ContainsByPredicate([](const TSharedPtr<FJsonValue>& V) { return V.IsValid() && V->AsString() == TEXT("2->3"); });
		}
		int32 NewFormat = ActiveVersion();
		Report->TryGetNumberField(TEXT("scene_format"), NewFormat);
		FString BackupDir;
		Report->TryGetStringField(TEXT("backup_dir"), BackupDir);

		if (bRan1To2)
		{
			ReportTransformStep(Report, NewFormat, BackupDir);
		}

		const TSharedPtr<FJsonObject>* SceneDataPtr = nullptr;
		if (bRan2To3 && Report->TryGetObjectField(TEXT("scene_data"), SceneDataPtr) && SceneDataPtr && SceneDataPtr->IsValid())
		{
			const TSharedPtr<FJsonObject>& SceneData = *SceneDataPtr;
			FString Source, Sidecar;
			SceneData->TryGetStringField(TEXT("source"), Source);
			SceneData->TryGetStringField(TEXT("sidecar"), Sidecar);
			for (const TCHAR* Key : {TEXT("shots"), TEXT("takes_registered"), TEXT("takes_kept"), TEXT("takes_found_on_disk"), TEXT("dismissed"),
					 TEXT("anim_takes_not_registered"), TEXT("waypoint_paths_not_exported"), TEXT("shots_not_in_scene"), TEXT("shots_from_usd_only"),
					 TEXT("sidecar_shots_kept")})
			{
				LogReportList(SceneData, Key, /*bWarn*/ false);
			}
			for (const TCHAR* Key : {TEXT("refused"), TEXT("missing_files"), TEXT("mismatches")})
			{
				LogReportList(SceneData, Key, /*bWarn*/ true);
			}
			const int32 NumRegistered = NumIn(SceneData, TEXT("takes_registered"));
			const int32 NumFound = NumIn(SceneData, TEXT("takes_found_on_disk"));
			const int32 NumRefused = NumIn(SceneData, TEXT("refused"));
			const int32 NumMissing = NumIn(SceneData, TEXT("missing_files"));
			const int32 NumUsdOnly = NumIn(SceneData, TEXT("shots_from_usd_only"));
			UE_LOG(LogTheatreSceneFormat, Log, TEXT("Scene data written to %s (source %s): %d take(s) registered, %d kept, %d found on disk, %d dismissed, %d anim take(s) left as they are, %d refused, %d missing file(s), %d mismatch(es), %d shot(s) from USD only. Backup: %s"),
				*Sidecar, *Source, NumRegistered, NumIn(SceneData, TEXT("takes_kept")), NumFound, NumIn(SceneData, TEXT("dismissed")),
				NumIn(SceneData, TEXT("anim_takes_not_registered")), NumRefused, NumMissing, NumIn(SceneData, TEXT("mismatches")), NumUsdOnly, *BackupDir);
			Post(FText::Format(
				LOCTEXT("SceneDataDone", "Scene upgraded to format {0}: its timeline data is now in USD ({1}, from {2}). {3} take(s) registered, {4} found on disk, {5} shot(s) from USD alone.\nEnter any shot and leave it (or restart Theatre) to work on the timeline from USD; until then timeline changes are not saved.\nBackup: {6}"),
				FText::AsNumber(NewFormat), FText::FromString(Sidecar), FText::FromString(Source), FText::AsNumber(NumRegistered),
				FText::AsNumber(NumFound), FText::AsNumber(NumUsdOnly), FText::FromString(BackupDir)),
				SNotificationItem::CS_Success, /*bPersistent*/ true);
			if (NumRefused + NumMissing > 0)
			{
				Post(FText::Format(
					LOCTEXT("SceneDataProblems", "Scene upgrade: {0} take(s) were not carried over and {1} take(s) point at a missing file. Details: Output Log, LogTheatreSceneFormat."),
					FText::AsNumber(NumRefused), FText::AsNumber(NumMissing)), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			}

			// Slice C2 save half: no lock. The open timeline was built from the uasset; TheatreSceneData::RefuseStaleUassetSave
			// refuses its saves (they would be replaced by USD on the next load), and the next scene load with no shot open
			// builds it from the sidecar, saving to USD from then on.

			// 4.0.1: stamp this machine's uassets from the new sidecar now (the save's own refresh), so the next load does
			// not report the takes the upgrade registered from layout / disk as "older Theatre data differs". Only when a
			// scene uasset was exported (ExportFile is still the path; DeleteExport removed the file only). Never fails the
			// upgrade: a skip or failure is logged and leaves the uassets unstamped, as 4.0.0 did. In-session caveat (the
			// timeline loads once when its widget is built): see TheatreSceneDataSave.h StampUassetsAfterUpgrade.
			if (!ExportFile.IsEmpty())
			{
				FString NotStampedWhy;
				TheatreSceneData::StampUassetsAfterUpgrade(StagePath, NotStampedWhy);
			}
		}
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
