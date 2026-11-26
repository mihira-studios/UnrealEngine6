// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreSceneDataSave.h"

#include "Usd/TheatreSceneDataLoad.h"
#include "Usd/TheatreSceneFormat.h"
#include "Usd/TheatreUassetExport.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreWaypointTake.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DateTime.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "USDStageActor.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "TheatreSceneDataSave"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSceneDataSave, Log, All);

namespace TheatreSceneData
{
	// =================================================================================================================
	// Pure rules
	// =================================================================================================================

	ESaveRoute ChooseSaveRoute(bool bShotBuiltFromSceneData, int32 SequenceFormat, int32 ActiveVersion)
	{
		if (bShotBuiltFromSceneData)
		{
			return ESaveRoute::SceneData;
		}
		// Doc 112 D9: at format 3 the next load comes from USD. A timeline still loaded from the uasset (the sequence was
		// upgraded in this session, or the read path fell back) must not save there: the edit would be silently replaced.
		if (SequenceFormat >= 3 && ActiveVersion >= 3)
		{
			return ESaveRoute::RefuseStaleUasset;
		}
		return ESaveRoute::Uasset;
	}

	bool MayBuiltSceneBeSaved(int32 ActiveVersion, bool bPythonWritable)
	{
		return ActiveVersion >= 3 && bPythonWritable;
	}

	bool BuildsWithoutSidecar(int32 SequenceFormat, int32 ActiveVersion)
	{
		return SequenceFormat >= 3 && ActiveVersion >= 3;
	}

	FString UuidText(const FGuid& Id)
	{
		return Id.ToString(EGuidFormats::DigitsWithHyphensLower);
	}

	TSharedRef<FJsonObject> EditorShotRecordToJson(const FEditorShotRecord& Record)
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("name"), Record.Name);
		TArray<TSharedPtr<FJsonValue>> Prims;
		for (const FString& Prim : Record.ShotPrims)
		{
			Prims.Add(MakeShared<FJsonValueString>(Prim));
		}
		Obj->SetArrayField(TEXT("shot_prims"), Prims);
		if (Record.ActiveCamera.IsEmpty())
		{
			Obj->SetField(TEXT("active_camera"), MakeShared<FJsonValueNull>());
		}
		else
		{
			Obj->SetStringField(TEXT("active_camera"), Record.ActiveCamera);
		}
		TArray<TSharedPtr<FJsonValue>> Takes;
		for (const FEditorTake& Take : Record.Takes)
		{
			TSharedRef<FJsonObject> T = MakeShared<FJsonObject>();
			if (Take.Id.IsValid())
			{
				T->SetStringField(TEXT("id"), UuidText(Take.Id));
			}
			else
			{
				T->SetField(TEXT("id"), MakeShared<FJsonValueNull>());
			}
			T->SetStringField(TEXT("type"), TakeTypeToken(Take.Type));
			T->SetStringField(TEXT("name"), Take.Name);
			T->SetStringField(TEXT("prim"), Take.Prim);
			if (Take.File.IsEmpty())
			{
				T->SetField(TEXT("file"), MakeShared<FJsonValueNull>());
			}
			else
			{
				T->SetStringField(TEXT("file"), Take.File);
			}
			TArray<TSharedPtr<FJsonValue>> Sections;
			for (const FTheatreSceneDataSection& Section : Take.Sections)
			{
				TSharedRef<FJsonObject> S = MakeShared<FJsonObject>();
				S->SetStringField(TEXT("id"), UuidText(Section.Id));
				S->SetStringField(TEXT("name"), Section.Name);
				S->SetNumberField(TEXT("start_frame"), Section.StartFrame);
				S->SetNumberField(TEXT("end_frame"), Section.EndFrame);
				Sections.Add(MakeShared<FJsonValueObject>(S));
			}
			T->SetArrayField(TEXT("sections"), Sections);
			if (Take.bSendAuthoredFiles)
			{
				TArray<TSharedPtr<FJsonValue>> Files;
				for (const FString& File : Take.AuthoredFiles)
				{
					Files.Add(MakeShared<FJsonValueString>(File));
				}
				T->SetArrayField(TEXT("authored_files"), Files);
			}
			Takes.Add(MakeShared<FJsonValueObject>(T));
		}
		Obj->SetArrayField(TEXT("takes"), Takes);
		return Obj;
	}

	int32 EnsureStorableSectionIds(TArray<FGuid>& Ids, TFunctionRef<FGuid()> NewId)
	{
		int32 Changed = 0;
		TSet<uint32> Prefixes;	 // theatre_py's sc_<first 8 hex digits> = the GUID's first 32 bits (A)
		for (FGuid& Id : Ids)
		{
			if (!Id.IsValid() || Prefixes.Contains(Id.A))
			{
				do
				{
					Id = NewId();
				}
				while (!Id.IsValid() || Prefixes.Contains(Id.A));
				++Changed;
			}
			Prefixes.Add(Id.A);
		}
		return Changed;
	}

	bool ParseSaveResult(const FJsonObject& Result, int32 NumTakesSent, FSaveResult& Out, FString& OutError)
	{
		Out = FSaveResult();
		if (!Result.TryGetStringField(TEXT("revision"), Out.Revision) || Out.Revision.IsEmpty())
		{
			OutError = TEXT("save_shot_data returned no revision");
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr;
		if (!Result.TryGetArrayField(TEXT("take_ids"), Ids) || !Ids || Ids->Num() != NumTakesSent)
		{
			OutError = FString::Printf(TEXT("save_shot_data returned %d take id(s) for %d take(s)"), Ids ? Ids->Num() : -1, NumTakesSent);
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Ids)
		{
			FGuid Id;
			if (Value.IsValid() && Value->Type == EJson::String && !FGuid::Parse(Value->AsString(), Id))
			{
				OutError = FString::Printf(TEXT("save_shot_data returned a take id that is not a UUID: %s"), *Value->AsString());
				return false;
			}
			Out.TakeIds.Add(Id);	 // invalid = refused
		}
		auto Strings = [&Result](const TCHAR* Field, TArray<FString>& OutList)
		{
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			if (Result.TryGetArrayField(Field, Items) && Items)
			{
				for (const TSharedPtr<FJsonValue>& Item : *Items)
				{
					if (Item.IsValid() && Item->Type == EJson::String)
					{
						OutList.Add(Item->AsString());
					}
				}
			}
		};
		Strings(TEXT("base_take_ids"), Out.BaseTakeIds);
		Strings(TEXT("kept_from_others"), Out.KeptFromOthers);
		Strings(TEXT("dismissed_added"), Out.DismissedAdded);
		const TArray<TSharedPtr<FJsonValue>>* Refused = nullptr;
		if (Result.TryGetArrayField(TEXT("refused"), Refused) && Refused)
		{
			for (const TSharedPtr<FJsonValue>& Item : *Refused)
			{
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (Item.IsValid() && Item->TryGetObject(Obj) && Obj && Obj->IsValid())
				{
					FString Name, Why;
					(*Obj)->TryGetStringField(TEXT("name"), Name);
					(*Obj)->TryGetStringField(TEXT("why"), Why);
					Out.Refused.Add(FString::Printf(TEXT("%s: %s"), Name.IsEmpty() ? TEXT("(unnamed take)") : *Name, *Why));
				}
			}
		}
		return true;
	}

	TArray<FDifference> DifferencesToReport(const TArray<FDifference>& All, const FString& SceneStamp, const TMap<FString, FString>& ShotStamps,
		const FString& SidecarRevision)
	{
		auto StampOf = [](const FString& Stamp) { return Stamp.IsEmpty() ? TOptional<FString>() : TOptional<FString>(Stamp); };
		TArray<FDifference> Out;
		for (const FDifference& Difference : All)
		{
			const FString* ShotStamp = ShotStamps.Find(Difference.Shot);
			const FString& Stamp = ShotStamp ? *ShotStamp : SceneStamp;	 // a shot only USD has: the scene package decides
			if (ClassifyDivergence(/*bUassetExists*/ true, StampOf(Stamp), SidecarRevision) == EDivergence::Warn)
			{
				Out.Add(Difference);
			}
		}
		return Out;
	}

	bool ShouldRefreshShotUasset(bool bIsSavedShot, bool bUassetExists, const FString& UassetStamp)
	{
		return bIsSavedShot || !bUassetExists || UassetStamp.IsEmpty();
	}

	FShotReloadPlan PlanShotReload(const TArray<FHeldTake>& Held, const TArray<FTheatreSceneDataTake>& Records)
	{
		FShotReloadPlan Plan;
		TArray<bool> Used;
		Used.Init(false, Held.Num());
		Plan.HeldForRecord.Init(INDEX_NONE, Records.Num());
		// Ids first, for every record, so a file match can never take a held take an id match needs.
		for (int32 R = 0; R < Records.Num(); ++R)
		{
			if (!Records[R].Id.IsValid())
			{
				continue;
			}
			for (int32 H = 0; H < Held.Num(); ++H)
			{
				if (!Used[H] && Held[H].Id.IsValid() && Held[H].Id == Records[R].Id && Held[H].Type == Records[R].Type)
				{
					Plan.HeldForRecord[R] = H;
					Used[H] = true;
					break;
				}
			}
		}
		for (int32 R = 0; R < Records.Num(); ++R)
		{
			if (Plan.HeldForRecord[R] != INDEX_NONE || Records[R].File.IsEmpty())
			{
				continue;
			}
			const FString Key = PathKey(Records[R].File);
			for (int32 H = 0; H < Held.Num(); ++H)
			{
				// A held take with an id the registry no longer lists is the same take only if it was never stored under
				// another id: an id that differs means a different registry entry for the same file.
				if (!Used[H] && Held[H].Type == Records[R].Type && !Held[H].File.IsEmpty() && PathKey(Held[H].File) == Key
					&& (!Held[H].Id.IsValid() || !Records[R].Id.IsValid() || Held[H].Id == Records[R].Id))
				{
					Plan.HeldForRecord[R] = H;
					Used[H] = true;
					break;
				}
			}
		}
		for (int32 H = 0; H < Held.Num(); ++H)
		{
			if (Used[H])
			{
				continue;
			}
			(!Held[H].Id.IsValid() && Held[H].File.IsEmpty() ? Plan.Kept : Plan.Dropped).Add(H);
		}
		return Plan;
	}

	FString SanitisedShotLeaf(const FString& Name)
	{
		FString Out = Name;
		for (TCHAR& Char : Out)
		{
			const bool bIdent = (Char >= TEXT('A') && Char <= TEXT('Z')) || (Char >= TEXT('a') && Char <= TEXT('z'))
				|| (Char >= TEXT('0') && Char <= TEXT('9')) || Char == TEXT('_');
			if (!bIdent)
			{
				Char = TEXT('_');
			}
		}
		if (Out.IsEmpty())
		{
			return TEXT("prim");
		}
		return Out[0] >= TEXT('0') && Out[0] <= TEXT('9') ? TEXT("_") + Out : Out;
	}

	FString FShotStep::ToString() const
	{
		switch (Kind)
		{
		case EShotStepKind::CreateShotFiles:  return FString::Printf(TEXT("create files %s (%d frames)"), *Shot, ToFrames);
		case EShotStepKind::CopyShotFiles:    return FString::Printf(TEXT("copy files %s -> %s"), *Other, *Shot);
		case EShotStepKind::CreateRecord:
			return CatalogShotId.IsEmpty() ? FString::Printf(TEXT("create record %s"), *Shot)
				: FString::Printf(TEXT("create record %s (catalog %s)"), *Shot, *CatalogShotId);
		case EShotStepKind::CopyRecord:       return FString::Printf(TEXT("copy record %s -> %s"), *Other, *Shot);
		case EShotStepKind::MoveRecord:       return FString::Printf(TEXT("move record %s -> %s"), *Other, *Shot);
		case EShotStepKind::ResizeShotFiles:  return FString::Printf(TEXT("resize %s %d -> %d"), *Shot, FromFrames, ToFrames);
		case EShotStepKind::RemoveRecord:     return FString::Printf(TEXT("remove record %s"), *Shot);
		case EShotStepKind::DeleteShotFolder: return FString::Printf(TEXT("delete folder %s"), *Shot);
		case EShotStepKind::DeleteShotUasset: return FString::Printf(TEXT("delete uasset %s"), *Shot);
		}
		return TEXT("?");
	}

	FShotStructurePlan PlanShotStructureApply(const TArray<FString>& SavedOrder, const TArray<FDraftShot>& Draft)
	{
		FShotStructurePlan Plan;
		auto Refuse = [&Plan](const FString& Why)
		{
			Plan = FShotStructurePlan();
			Plan.Refused = Why;
			return Plan;
		};

		TSet<FString> Names, RenamedSources, KeptSaved;
		for (const FDraftShot& Shot : Draft)
		{
			bool bAlready = false;
			Names.Add(Shot.Name, &bAlready);
			if (bAlready)
			{
				return Refuse(FString::Printf(TEXT("the shot name %s is used twice"), *Shot.Name));
			}
			switch (Shot.Kind)
			{
			case EDraftShotKind::Split:
				return Refuse(FString::Printf(TEXT("%s is a split; splitting is not available on scenes whose timeline is stored in USD (scene format 3)"), *Shot.Name));
			case EDraftShotKind::Copy:
			case EDraftShotKind::Rename:
				if (!SavedOrder.Contains(Shot.Source))
				{
					return Refuse(FString::Printf(TEXT("%s copies or renames %s, which is not a saved shot"), *Shot.Name, *Shot.Source));
				}
				if (Shot.Kind == EDraftShotKind::Rename)
				{
					bool bTwice = false;
					RenamedSources.Add(Shot.Source, &bTwice);
					if (bTwice)
					{
						return Refuse(FString::Printf(TEXT("%s is renamed twice"), *Shot.Source));
					}
				}
				break;
			case EDraftShotKind::Saved:
				if (!SavedOrder.Contains(Shot.Name))
				{
					return Refuse(FString::Printf(TEXT("%s is not a saved shot"), *Shot.Name));
				}
				KeptSaved.Add(Shot.Name);
				break;
			case EDraftShotKind::New:
				break;
			}
		}
		for (const FString& Source : RenamedSources)
		{
			if (KeptSaved.Contains(Source))
			{
				return Refuse(FString::Printf(TEXT("%s is renamed but also still in the scene under its old name"), *Source));
			}
		}

		auto Step = [](EShotStepKind Kind, const FDraftShot& Shot, const FString& Other = FString())
		{
			FShotStep Out;
			Out.Kind = Kind;
			Out.Shot = Shot.Name;
			Out.Other = Other;
			Out.ShotStartFrame = Shot.ShotStartFrame;
			Out.ActiveCamera = Shot.ActiveCamera;
			if (Kind == EShotStepKind::CreateRecord)
			{
				Out.CatalogShotId = Shot.CatalogShotId;	 // doc 136: only the new shot's own record carries it
			}
			return Out;
		};
		// 1. Files, in draft order.
		for (const FDraftShot& Shot : Draft)
		{
			if (Shot.Kind == EDraftShotKind::New)
			{
				FShotStep& Added = Plan.BeforeCommit.Add_GetRef(Step(EShotStepKind::CreateShotFiles, Shot));
				Added.ToFrames = Shot.FrameCount;
			}
			else if (Shot.Kind == EDraftShotKind::Copy || Shot.Kind == EDraftShotKind::Rename)
			{
				Plan.BeforeCommit.Add(Step(EShotStepKind::CopyShotFiles, Shot, Shot.Source));
			}
		}
		// 2. New and copied records (a copy reads its source's record, which a move in step 3 may remove).
		for (const FDraftShot& Shot : Draft)
		{
			if (Shot.Kind == EDraftShotKind::New)
			{
				Plan.BeforeCommit.Add(Step(EShotStepKind::CreateRecord, Shot));
			}
			else if (Shot.Kind == EDraftShotKind::Copy)
			{
				Plan.BeforeCommit.Add(Step(EShotStepKind::CopyRecord, Shot, Shot.Source));
			}
		}
		// 3. Moved records.
		for (const FDraftShot& Shot : Draft)
		{
			if (Shot.Kind == EDraftShotKind::Rename)
			{
				Plan.BeforeCommit.Add(Step(EShotStepKind::MoveRecord, Shot, Shot.Source));
			}
		}
		// 4. Lengths.
		for (const FDraftShot& Shot : Draft)
		{
			if (Shot.Kind != EDraftShotKind::New && Shot.FrameCount != Shot.SavedFrameCount)
			{
				FShotStep& Added = Plan.BeforeCommit.Add_GetRef(Step(EShotStepKind::ResizeShotFiles, Shot));
				Added.FromFrames = Shot.SavedFrameCount;
				Added.ToFrames = Shot.FrameCount;
			}
		}

		for (const FDraftShot& Shot : Draft)
		{
			Plan.Playlist.Add(Shot.Name);
		}

		bool bRemoved = false;
		for (const FString& Saved : SavedOrder)
		{
			if (KeptSaved.Contains(Saved) || RenamedSources.Contains(Saved))
			{
				continue;
			}
			FDraftShot Gone;
			Gone.Name = Saved;
			Plan.AfterCommit.Add(Step(EShotStepKind::RemoveRecord, Gone));
			Plan.AfterCommit.Add(Step(EShotStepKind::DeleteShotUasset, Gone));
			bRemoved = true;
		}
		for (const FDraftShot& Shot : Draft)
		{
			if (Shot.Kind == EDraftShotKind::Rename)
			{
				FDraftShot Old;
				Old.Name = Shot.Source;
				Plan.AfterCommit.Add(Step(EShotStepKind::DeleteShotFolder, Old));
				Plan.AfterCommit.Add(Step(EShotStepKind::DeleteShotUasset, Old));
				bRemoved = true;
			}
		}
		Plan.bRegenerateManifest = Plan.BeforeCommit.Num() > 0 || bRemoved;
		return Plan;
	}

	bool IsRepeatSave(const FString& Fingerprint, uint64 Frame, const FString& LastFingerprint, uint64 LastFrame)
	{
		return !LastFingerprint.IsEmpty() && Frame == LastFrame && Fingerprint.Equals(LastFingerprint, ESearchCase::CaseSensitive);
	}

	bool RefusesUassetShotTool(int32 SequenceFormat)
	{
		return SequenceFormat != INDEX_NONE && SequenceFormat >= 3;
	}

	FString UassetShotToolRefusal(const FString& Tool, const FString& SeqName)
	{
		return FString::Printf(TEXT("%s is not available on %s: this scene keeps its shots in %s_theatre.usda (scene format 3), and %s reads this machine's older shot data (uassets), so it could put a deleted or renamed shot back in the scene. Nothing was changed. A shot's clip is rebuilt when you leave the shot."),
			*Tool, *SeqName, *SeqName, *Tool);
	}

	bool MayStampUassetsAfterUpgrade(const TArray<FDifference>& UassetOnly)
	{
		return UassetOnly.Num() == 0;
	}

	TMap<FGuid, FGuid> ParseIdMap(const FJsonObject* Map)
	{
		TMap<FGuid, FGuid> Out;
		if (!Map)
		{
			return Out;
		}
		// auto: the key is UE::FSharedString in 5.8 (FString with UE_JSONOBJECT_LEGACY_STRING_KEYS); operator* is TCHAR* on both.
		for (const auto& Pair : Map->Values)
		{
			FGuid Old, New;
			if (Pair.Value.IsValid() && Pair.Value->Type == EJson::String && FGuid::Parse(*Pair.Key, Old) && FGuid::Parse(Pair.Value->AsString(), New))
			{
				Out.Add(Old, New);
			}
		}
		return Out;
	}

	// =================================================================================================================
	// UObject side
	// =================================================================================================================

	namespace
	{
		void Post(const FText& Message, SNotificationItem::ECompletionState State, float Seconds = 12.f)
		{
			if (IsEngineExitRequested() || !FSlateApplication::IsInitialized())
			{
				return;
			}
			FNotificationInfo Info(Message);
			Info.bUseSuccessFailIcons = true;
			Info.bUseLargeFont = false;
			Info.ExpireDuration = Seconds;
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(State);
			}
		}

		/** Once per key per session: a refusal repeated on every take click would bury the viewport in notices. */
		bool FirstTime(const FString& Key)
		{
			static TSet<FString> Seen;
			bool bAlready = false;
			Seen.Add(Key, &bAlready);
			return !bAlready;
		}

		AUsdStageActor* FindEditorStageActor()
		{
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!World)
			{
				return nullptr;
			}
			TActorIterator<AUsdStageActor> It(World);
			return It ? *It : nullptr;
		}

		FString ShotPackageName(const FString& Seq, const FString& Shot)
		{
			return FString::Printf(TEXT("/Game/sequences/%s/%s_%s"), *Seq, *Seq, *Shot);	 // CreateNewShotAsset's names
		}

		/** The uasset object PackageName.ObjectName: the loaded one, else loaded from disk; null when there is none. */
		template <class T>
		T* FindOrLoadAsset(const FString& PackageName, const FString& ObjectName)
		{
			const FString Path = PackageName + TEXT(".") + ObjectName;
			if (T* Found = FindObject<T>(nullptr, *Path))
			{
				return Found;
			}
			if (!FPackageName::IsValidLongPackageName(PackageName) || !FPackageName::DoesPackageExist(PackageName))
			{
				return nullptr;
			}
			return LoadObject<T>(nullptr, *Path, {}, LOAD_NoWarn | LOAD_Quiet);
		}

		bool SaveAssetPackage(UObject& Asset, bool bCreated, FString& OutError)
		{
			UPackage* Package = Asset.GetPackage();
			Package->MarkPackageDirty();
			if (bCreated)
			{
				FAssetRegistryModule::AssetCreated(&Asset);
			}
			const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), /*Tree*/ true);
			FSavePackageArgs Args;
			Args.TopLevelFlags = RF_Public | RF_Standalone;
			Args.Error = GError;
			Args.SaveFlags = SAVE_None;
			if (!UPackage::SavePackage(Package, &Asset, *File, Args))
			{
				OutError = FString::Printf(TEXT("could not save %s"), *File);
				return false;
			}
			return true;
		}

		/** Move Existing out of its package so a fresh copy can take its name (no redirector, no undo record). */
		void Retire(UObject& Existing)
		{
			Existing.ClearFlags(RF_Public | RF_Standalone);
			const FName Retired = MakeUniqueObjectName(GetTransientPackage(), Existing.GetClass(), FName(*(Existing.GetName() + TEXT("_Retired"))));
			Existing.Rename(*Retired.ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		}

		/**
		 * The uasset copy of Mem (doc 112 3.3 step 3): Mem duplicated into /Game/sequences/{seq}/{seq}_{shot} under the
		 * name the package had, the old object moved out of the way, stamped with Revision, saved. Takes shown read-only
		 * from disk (doc 115 15.4) and anything else duplicated with the shot but not on its take lists (the Transient
		 * GenAnim / Route projections) stay out of the package. Null + OutError on failure.
		 */
		UTheatreShots* WriteShotUasset(const UTheatreShots& Mem, const FString& Seq, const FString& Revision, FString& OutError)
		{
			const FString ShotName = Mem.ShotName.ToString();
			const FString PackageName = ShotPackageName(Seq, ShotName);
			const FString ObjectName = Seq + TEXT("_") + ShotName;
			if (!FPackageName::IsValidLongPackageName(PackageName))
			{
				OutError = FString::Printf(TEXT("%s is not a valid package name"), *PackageName);
				return nullptr;
			}
			UTheatreShots* Existing = FindOrLoadAsset<UTheatreShots>(PackageName, ObjectName);
			UPackage* Package = Existing ? Existing->GetPackage() : CreatePackage(*PackageName);
			if (!Package)
			{
				OutError = FString::Printf(TEXT("could not create %s"), *PackageName);
				return nullptr;
			}
			Package->FullyLoad();
			if (UObject* Clash = StaticFindObjectFast(UObject::StaticClass(), Package, FName(*ObjectName)))
			{
				Retire(*Clash);
			}

			TSet<FName> ReadOnly;
			for (const TArray<TObjectPtr<UTheatreTakeBase>>* List : {&Mem.ActorTakes, &Mem.CameraTakes})
			{
				for (const UTheatreTakeBase* Take : *List)
				{
					if (Take && Take->IsReadOnlyTake())
					{
						ReadOnly.Add(Take->GetFName());
					}
				}
			}
			UTheatreShots* Copy = DuplicateObject<UTheatreShots>(&Mem, Package, FName(*ObjectName));
			if (!Copy)
			{
				OutError = FString::Printf(TEXT("could not copy shot %s into %s"), *ShotName, *PackageName);
				return nullptr;
			}
			Copy->ClearFlags(RF_Transient);
			Copy->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
			TSet<UObject*> Keep;
			for (TArray<TObjectPtr<UTheatreTakeBase>>* List : {&Copy->ActorTakes, &Copy->CameraTakes})
			{
				List->RemoveAll([&ReadOnly](const TObjectPtr<UTheatreTakeBase>& Take) { return !Take || ReadOnly.Contains(Take->GetFName()); });
				for (UTheatreTakeBase* Take : *List)
				{
					Keep.Add(Take);
					TArray<UObject*> TakeInner;
					GetObjectsWithOuter(Take, TakeInner, EGetObjectsFlags::IncludeNestedObjects);
					Keep.Append(TakeInner);
				}
			}
			TArray<UObject*> Inner;
			GetObjectsWithOuter(Copy, Inner, EGetObjectsFlags::IncludeNestedObjects);
			for (UObject* Object : Inner)
			{
				if (Object && !Keep.Contains(Object))
				{
					Object->SetFlags(RF_Transient);	 // never saved into the package
				}
			}
			Copy->FoundOnDiskTakes.Reset();
			Copy->SceneDataBaseTakeIds.Reset();
			Copy->SourceSceneDataRevision = Revision;
			if (!SaveAssetPackage(*Copy, Existing == nullptr, OutError))
			{
				return nullptr;
			}
			return Copy;
		}

		/**
		 * Doc 112 3.3 step 3: refresh the downgrade uasset from the in-memory scene. Shots: every one in Saved, and every other one
		 * whose uasset is missing or stamp-less (ShouldRefreshShotUasset); the rest are only referenced. Then the scene
		 * uasset: its Shots list follows USD's, stamped. False + OutError at the first failure (USD is already saved).
		 */
		bool RefreshUassets(const UTheatreScene& MemScene, const TArray<const UTheatreShots*>& Saved, const FString& Seq, const FString& Revision,
			int32& OutWritten, FString& OutError)
		{
			OutWritten = 0;
			TArray<TObjectPtr<UTheatreShots>> UassetShots;
			for (const UTheatreShots* Mem : MemScene.GetShots())
			{
				if (!Mem)
				{
					continue;
				}
				const FString ShotName = Mem->ShotName.ToString();
				UTheatreShots* Existing = FindOrLoadAsset<UTheatreShots>(ShotPackageName(Seq, ShotName), Seq + TEXT("_") + ShotName);
				if (ShouldRefreshShotUasset(Saved.Contains(Mem), Existing != nullptr, Existing ? Existing->SourceSceneDataRevision : FString()))
				{
					Existing = WriteShotUasset(*Mem, Seq, Revision, OutError);
					if (!Existing)
					{
						return false;
					}
					++OutWritten;
				}
				UassetShots.Add(Existing);
			}

			const FString PackageName = FString::Printf(TEXT("/Game/sequences/%s/%s_master"), *Seq, *Seq);
			const FString ObjectName = Seq + TEXT("_master");
			UTheatreScene* Scene = FindOrLoadAsset<UTheatreScene>(PackageName, ObjectName);
			const bool bCreated = Scene == nullptr;
			if (!Scene)
			{
				UPackage* Package = FPackageName::IsValidLongPackageName(PackageName) ? CreatePackage(*PackageName) : nullptr;
				if (!Package)
				{
					OutError = FString::Printf(TEXT("could not create %s"), *PackageName);
					return false;
				}
				Package->FullyLoad();
				Scene = NewObject<UTheatreScene>(Package, UTheatreScene::StaticClass(), FName(*ObjectName), RF_Public | RF_Standalone | RF_Transactional);
			}
			Scene->SetSceneName(FName(*ObjectName));
			Scene->ReplaceShots(UassetShots);
			Scene->SetStartFrame(MemScene.GetStartFrame());
			Scene->SetEndFrame(MemScene.GetEndFrame());
			Scene->SetSourceSceneDataRevision(Revision);
			if (!SaveAssetPackage(*Scene, bCreated, OutError))
			{
				return false;
			}
			++OutWritten;
			return true;
		}

		/** The in-memory sections of Take as the registry stores them; ids made storable first (and kept on the take). */
		TArray<FTheatreSceneDataSection> SectionsOf(UTheatreTakeBase& Take)
		{
			TArray<FTheatreSectionBase*> Live;
			const int32 Num = Take.GetNumSections();
			for (int32 Index = 0; Index < Num; ++Index)
			{
				FStructView View = Take.GetSectionMutable(Index);
				const UScriptStruct* Struct = View.GetScriptStruct();
				if (Struct && View.GetMemory() && Struct->IsChildOf(FTheatreSectionBase::StaticStruct()))
				{
					Live.Add(reinterpret_cast<FTheatreSectionBase*>(View.GetMemory()));
				}
			}
			TArray<FGuid> Ids;
			for (const FTheatreSectionBase* Section : Live)
			{
				Ids.Add(Section->SectionId);
			}
			if (EnsureStorableSectionIds(Ids, []() { return FGuid::NewGuid(); }) > 0)
			{
				for (int32 Index = 0; Index < Live.Num(); ++Index)
				{
					Live[Index]->SectionId = Ids[Index];
				}
			}
			TArray<FTheatreSceneDataSection> Out;
			for (const FTheatreSectionBase* Section : Live)
			{
				FTheatreSceneDataSection& Added = Out.AddDefaulted_GetRef();
				Added.Id = Section->SectionId;
				Added.Name = Section->Name.IsNone() ? FString() : Section->Name.ToString();
				Added.StartFrame = Section->StartFrame.Value;
				Added.EndFrame = FMath::Max(Section->EndFrame.Value, Section->StartFrame.Value);	 // the writer refuses end < start
			}
			return Out;
		}

		FEditorShotRecord RecordOf(UTheatreShots& Shot, TArray<UTheatreTakeBase*>& OutSent, TArray<FString>& OutNotes)
		{
			FEditorShotRecord Record;
			Record.Name = Shot.ShotName.ToString();
			for (const FString& Prim : Shot.ShotPrims)
			{
				if (IsStorablePrimPath(Prim))
				{
					Record.ShotPrims.AddUnique(Prim);
				}
				else
				{
					OutNotes.Add(FString::Printf(TEXT("ShotPrims entry '%s' is not an absolute prim path: not stored"), *Prim));
				}
			}
			if (IsStorablePrimPath(Shot.ActiveCamera))
			{
				Record.ActiveCamera = Shot.ActiveCamera;
			}
			for (const TArray<TObjectPtr<UTheatreTakeBase>>* List : {&Shot.ActorTakes, &Shot.CameraTakes})
			{
				for (UTheatreTakeBase* Take : *List)
				{
					if (!Take || Take->IsReadOnlyTake())
					{
						continue;
					}
					const TOptional<ETheatreSceneDataTakeType> Type = RegistryTypeOf(*Take);
					if (!Type.IsSet())
					{
						continue;	 // anim takes are never registered (doc 115 section 12); GenAnim / Route are projections
					}
					FEditorTake& Sent = Record.Takes.AddDefaulted_GetRef();
					Sent.Id = Take->GetSceneDataTakeId();
					Sent.Type = Type.GetValue();
					// An unnamed take is sent as FName None's "None", deliberately (4.0.1 decision): 4.0.0's theatre_py refuses
					// an empty take name and 4.0.0 compares the stored text with FName::ToString. Readers treat "None" as
					// empty (TakeNameFromStored).
					Sent.Name = Take->GetTakeName().ToString();
					Sent.Prim = Take->GetParentPrimPath();
					Sent.File = Take->GetTakeFilePath();
					Sent.Sections = SectionsOf(*Take);
					if (const UTheatreWaypointTake* Waypoint = Cast<UTheatreWaypointTake>(Take))
					{
						Sent.bSendAuthoredFiles = true;
						Sent.AuthoredFiles = Waypoint->GetAuthoredTakePaths();
					}
					OutSent.Add(Take);
				}
			}
			return Record;
		}

		/** stagelib.save_shot_data's kwargs for Shot's Record. */
		TSharedRef<FJsonObject> SaveShotKwargs(const FSceneDataSession& Session, const UTheatreShots& Shot, const FEditorShotRecord& Record)
		{
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), Session.MasterPath);
			Kwargs->SetStringField(TEXT("shot"), Shot.ShotName.ToString());
			Kwargs->SetObjectField(TEXT("record"), EditorShotRecordToJson(Record));
			TArray<TSharedPtr<FJsonValue>> Base;
			for (const FString& Id : Shot.SceneDataBaseTakeIds)
			{
				Base.Add(MakeShared<FJsonValueString>(Id));
			}
			Kwargs->SetArrayField(TEXT("base_take_ids"), Base);
			return Kwargs;
		}

		/** The request as one string (condensed JSON): equal strings = the same save. */
		FString SaveFingerprint(const TSharedRef<FJsonObject>& Kwargs)
		{
			FString Out;
			FJsonSerializer::Serialize(Kwargs, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
			return Out;
		}

		/** The last save SaveShot completed (any shot: the fingerprint names the shot and the sequence). */
		struct FLastSave
		{
			FString Fingerprint;
			uint64 Frame = 0;
		};
		FLastSave& LastSave()
		{
			static FLastSave Instance;
			return Instance;
		}

		/** The editor's sequence when the stage shows a format-3 sequence (this session's format) whose timeline did not
		 *  come from scene data; empty otherwise. */
		FString StaleUassetSequence()
		{
			AUsdStageActor* Stage = FindEditorStageActor();
			if (!Stage)
			{
				return FString();
			}
			FString MasterPath;
			const int32 Format = TheatreSceneFormat::ReadSceneFormat(*Stage, &MasterPath);
			if (ChooseSaveRoute(false, Format, TheatreSceneFormat::ActiveVersion()) != ESaveRoute::RefuseStaleUasset)
			{
				return FString();
			}
			const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			if (Timeline && FindSceneDataSession(Timeline->GetScene()))
			{
				return FString();	 // the timeline is built from scene data; a uasset save here is some stray object's
			}
			return FPaths::GetPath(FPaths::GetPath(MasterPath));
		}
	}

	TOptional<ETheatreSceneDataTakeType> RegistryTypeOf(const UTheatreTakeBase& Take)
	{
		if (Take.IsA<UTheatreVCamTake>())
		{
			return ETheatreSceneDataTakeType::VCam;
		}
		if (Take.IsA<UTheatreCameraTake>())
		{
			return ETheatreSceneDataTakeType::Camera;
		}
		if (Take.IsA<UTheatreWaypointTake>())
		{
			return ETheatreSceneDataTakeType::Waypoint;
		}
		return TOptional<ETheatreSceneDataTakeType>();
	}

	bool IsSceneDataShot(const UTheatreShots* Shot)
	{
		return Shot && FindSceneDataSessionForShot(Shot) != nullptr;
	}

	bool SaveShot(UTheatreShots& Shot)
	{
		FSceneDataSession* Session = FindSceneDataSessionForShot(&Shot);
		if (!Session)
		{
			return false;
		}
		const FString ShotName = Shot.ShotName.ToString();
		if (TheatreSceneFormat::RefuseSaveIfReadOnly(TEXT("TheatreSceneData::SaveShot (scene data)")))
		{
			return false;
		}
		if (!Session->bSaveAllowed)
		{
			UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("REFUSED: saving shot %s - %s Nothing was written; the change stays in memory."),
				*ShotName, *Session->SaveRefusedWhy.ToString());
			if (FirstTime(TEXT("refused|") + Session->SequenceDir))
			{
				Post(FText::Format(LOCTEXT("SaveRefused", "Not saved: {0}\nThe change stays in memory only."), Session->SaveRefusedWhy), SNotificationItem::CS_Fail);
			}
			return false;
		}

		// 1. USD first.
		TArray<UTheatreTakeBase*> Sent;
		TArray<FString> Notes;
		const FEditorShotRecord Record = RecordOf(Shot, Sent, Notes);
		const TSharedRef<FJsonObject> Kwargs = SaveShotKwargs(*Session, Shot, Record);

		// 4.0.1: the 2026-11-19 beta run saw the first take click after an import save twice. The second caller was not
		// identified from the code (no import-specific SaveShot path exists), so the rule is general: a save whose request
		// is identical to the one this shot completed in the SAME frame changes nothing - same record, same base, the
		// sidecar and uassets already hold it - and is skipped. The log line names it, so a run shows where it came from.
		const FString Fingerprint = SaveFingerprint(Kwargs);
		FLastSave& Last = LastSave();
		if (IsRepeatSave(Fingerprint, GFrameCounter, Last.Fingerprint, Last.Frame))
		{
			UE_LOG(LogTheatreSceneDataSave, Log, TEXT("Shot %s: save SKIPPED - identical to the save made this frame (revision %s); nothing changed since."),
				*ShotName, *Session->SidecarRevision);
			return true;
		}
		for (const FString& Note : Notes)
		{
			UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("[%s] %s"), *ShotName, *Note);
		}

		TSharedPtr<FJsonValue> Result;
		FString Error;
		const TSharedPtr<FJsonObject>* ResultObj = nullptr;
		FSaveResult Saved;
		if (!TheatreGenAnim::CallPython(TEXT("stagelib.save_shot_data"), Kwargs, Result, Error)
			|| !Result.IsValid() || !Result->TryGetObject(ResultObj) || !ResultObj || !ResultObj->IsValid()
			|| !ParseSaveResult(**ResultObj, Sent.Num(), Saved, Error))
		{
			UE_LOG(LogTheatreSceneDataSave, Error, TEXT("Saving shot %s to its USD scene data FAILED: %s. Nothing was written; the change stays in memory."),
				*ShotName, Error.IsEmpty() ? TEXT("no result") : *Error);
			Post(FText::Format(LOCTEXT("SaveFailed", "Shot {0} could not be saved to its USD scene data; the change is in memory only.\n{1}"),
				FText::FromString(ShotName), FText::FromString(Error)), SNotificationItem::CS_Fail, 20.f);
			return false;
		}
		for (int32 Index = 0; Index < Sent.Num(); ++Index)
		{
			if (Saved.TakeIds[Index].IsValid())
			{
				Sent[Index]->SetSceneDataTakeId(Saved.TakeIds[Index]);
			}
		}
		Shot.SceneDataBaseTakeIds = Saved.BaseTakeIds;
		Session->SidecarRevision = Saved.Revision;
		NoteSidecarWritten(Saved.Revision);
		{
			// The request a repeat of this save would send now (ids and base as the save left them): IsRepeatSave's key.
			TArray<UTheatreTakeBase*> SentAfter;
			TArray<FString> NotesAfter;
			Last.Fingerprint = SaveFingerprint(SaveShotKwargs(*Session, Shot, RecordOf(Shot, SentAfter, NotesAfter)));
			Last.Frame = GFrameCounter;
		}
		UE_LOG(LogTheatreSceneDataSave, Log, TEXT("Shot %s saved to %s_theatre.usda (revision %s): %d take(s) sent, %d refused, %d kept from elsewhere, %d file(s) dismissed."),
			*ShotName, *Session->SequenceName, *Saved.Revision, Sent.Num(), Saved.Refused.Num(), Saved.KeptFromOthers.Num(), Saved.DismissedAdded.Num());
		for (const FString& Line : Saved.Refused)
		{
			UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("[%s] take NOT stored: %s"), *ShotName, *Line);
		}
		for (const FString& Id : Saved.KeptFromOthers)
		{
			UE_LOG(LogTheatreSceneDataSave, Log, TEXT("[%s] kept take %s, registered outside this timeline since it was loaded (it shows on the next scene load)."), *ShotName, *Id);
		}
		if (Saved.Refused.Num() > 0)
		{
			Post(FText::Format(LOCTEXT("TakesRefused", "Shot {0} saved, but {1} take(s) could not be stored in its USD scene data: {2}\nDetails: Output Log, LogTheatreSceneDataSave."),
				FText::FromString(ShotName), FText::AsNumber(Saved.Refused.Num()), FText::FromString(Saved.Refused[0])), SNotificationItem::CS_Fail, 20.f);
		}

		// 2. Then the downgrade uasset (doc 112 3.3 step 3, v1 only). A failure is a warning: USD is saved.
		const UTheatreScene* MemScene = Session->Scene.Get();
		if (Session->bUassetRefreshHeld)
		{
			UE_LOG(LogTheatreSceneDataSave, Log, TEXT("Shot %s: this machine's uasset is NOT refreshed - it holds older Theatre data USD lacks; run \"Import from older Theatre\" (Theatre.SceneData.Import) to bring it in first."), *ShotName);
			return true;
		}
		int32 Written = 0;
		FString RefreshError;
		if (!MemScene || !RefreshUassets(*MemScene, {&Shot}, Session->SequenceName, Saved.Revision, Written, RefreshError))
		{
			UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("Shot %s is saved to USD, but this machine's uasset copy for older Theatre builds was not refreshed: %s"),
				*ShotName, MemScene ? *RefreshError : TEXT("no scene"));
			if (FirstTime(TEXT("refresh|") + Session->SequenceDir))
			{
				Post(LOCTEXT("RefreshFailed", "Saved to USD. The copy for older Theatre builds (uasset) was not updated; details in the Output Log."), SNotificationItem::CS_None);
			}
			return true;
		}
		UE_LOG(LogTheatreSceneDataSave, Log, TEXT("Shot %s: %d uasset package(s) refreshed, stamped %s."), *ShotName, Written, *Saved.Revision);
		return true;
	}

	bool RefuseStaleUassetSave(const TCHAR* What)
	{
		const FString SequenceDir = StaleUassetSequence();
		if (SequenceDir.IsEmpty())
		{
			return false;
		}
		UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("REFUSED: %s - %s keeps its timeline in USD (scene format 3) but this timeline was loaded from the uasset; nothing is saved. Enter any shot and leave it (or restart Theatre) to load it from USD."),
			What, *FPaths::GetCleanFilename(SequenceDir));
		if (FirstTime(TEXT("stale|") + SequenceDir))
		{
			Post(LOCTEXT("Stale", "This scene keeps its timeline in USD now (scene format 3), but the timeline on screen was loaded before that: changes to it are not saved.\nEnter any shot and leave it (or restart Theatre) to load it from USD."),
				SNotificationItem::CS_Fail, 20.f);
		}
		return true;
	}

	bool RefuseShotStructureEdit(const UTheatreScene* Scene, FText* OutWhy)
	{
		FText Why;
		if (const FSceneDataSession* Session = FindSceneDataSession(Scene))
		{
			// Beta blocker 2 (2026-11-19): shot edits are written to USD (ApplySceneDraftToSceneData) - refused only when
			// this scene's data may not be saved at all, so a draft can never be built that Apply must refuse.
			if (!Session->bSaveAllowed)
			{
				Why = FText::Format(LOCTEXT("ShotEditNotSaved", "shots can't be changed: {0}"), Session->SaveRefusedWhy);
			}
			else if (TheatreSceneFormat::IsStageReadOnly(FindEditorStageActor()))
			{
				Why = LOCTEXT("ShotEditReadOnly", "shots can't be changed: this scene is open read-only.");
			}
			else
			{
				return false;
			}
		}
		else if (!StaleUassetSequence().IsEmpty())
		{
			Why = LOCTEXT("ShotEditStale", "this scene keeps its timeline in USD now (scene format 3), but the timeline on screen was loaded before that. Enter any shot and leave it (or restart Theatre).");
		}
		else
		{
			return false;
		}
		if (OutWhy)
		{
			*OutWhy = Why;
		}
		UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("REFUSED shot edit: %s"), *Why.ToString());
		return true;
	}

	bool RefuseShotSplit(const UTheatreScene* Scene, FText* OutWhy)
	{
		if (FindSceneDataSession(Scene))
		{
			const FText Why = LOCTEXT("ShotSplitSceneData", "splitting a shot is not available on scenes whose timeline is stored in USD (scene format 3).");
			if (OutWhy)
			{
				*OutWhy = Why;
			}
			UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("REFUSED shot split: %s"), *Why.ToString());
			return true;
		}
		return RefuseShotStructureEdit(Scene, OutWhy);
	}

	bool RefuseUassetShotTool(const TCHAR* Tool, const FString& PathInSequence, FString* OutWhy)
	{
		FString MasterPath;
		const int32 Format = TheatreSceneFormat::ReadSequenceFormat(PathInSequence, &MasterPath);
		if (!RefusesUassetShotTool(Format))
		{
			return false;	 // format 1 / 2 / unreadable: the tool runs exactly as before
		}
		const FString SeqName = FPaths::GetCleanFilename(FPaths::GetPath(FPaths::GetPath(MasterPath)));
		const FString Why = UassetShotToolRefusal(Tool, SeqName);
		UE_LOG(LogTheatreSceneDataSave, Error, TEXT("REFUSED: %s"), *Why);
		Post(FText::FromString(Why), SNotificationItem::CS_Fail, 20.f);
		if (OutWhy)
		{
			*OutWhy = Why;
		}
		return true;
	}

	// =================================================================================================================
	// Re-reading shots and shot structure edits at format 3 (beta blockers 1 and 2, 2026-11-19)
	// =================================================================================================================

	namespace
	{
		UClass* RegistryTakeClass(ETheatreSceneDataTakeType Type)
		{
			switch (Type)
			{
			case ETheatreSceneDataTakeType::Camera:   return UTheatreCameraTake::StaticClass();
			case ETheatreSceneDataTakeType::VCam:     return UTheatreVCamTake::StaticClass();
			case ETheatreSceneDataTakeType::Waypoint: return UTheatreWaypointTake::StaticClass();
			case ETheatreSceneDataTakeType::Anim:     return nullptr;	 // never in a shot model (BuildShotModels)
			}
			return nullptr;
		}

		bool IsCameraTakeBusy()
		{
			return UTheatreCameraTake::bIsRecording() || UTheatreCameraTake::bIsCountingDown()
				|| UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown();
		}

		/** Shot's in-memory state from Model (see ReloadShotsFromSceneData). Returns how many take objects were reused,
		 *  built and dropped, for the log. */
		FIntVector ApplyShotModel(UTheatreShots& Shot, const FShotModel& Model, AUsdStageActor* Stage, float FrameRate)
		{
			TArray<UTheatreTakeBase*> HeldObjects;
			TArray<bool> HeldWasCamera;
			TArray<FHeldTake> Held;
			TArray<TObjectPtr<UTheatreTakeBase>> NewActor, NewCamera;
			for (TArray<TObjectPtr<UTheatreTakeBase>>* List : {&Shot.ActorTakes, &Shot.CameraTakes})
			{
				const bool bCameraList = List == &Shot.CameraTakes;
				for (UTheatreTakeBase* Take : *List)
				{
					if (!Take)
					{
						continue;
					}
					const TOptional<ETheatreSceneDataTakeType> Type = RegistryTypeOf(*Take);
					if (!Type.IsSet() || Take->IsReadOnlyTake())
					{
						(bCameraList ? NewCamera : NewActor).Add(Take);	 // anim takes, DCC takes on disk: not the registry's
						continue;
					}
					HeldObjects.Add(Take);
					HeldWasCamera.Add(bCameraList);
					FHeldTake& Added = Held.AddDefaulted_GetRef();
					Added.Id = Take->GetSceneDataTakeId();
					Added.Type = Type.GetValue();
					Added.File = Take->GetTakeFilePath();
				}
			}

			const FShotReloadPlan Plan = PlanShotReload(Held, Model.Takes);
			int32 Reused = 0, Built = 0;
			for (int32 R = 0; R < Model.Takes.Num(); ++R)
			{
				const FTheatreSceneDataTake& Record = Model.Takes[R];
				UClass* TakeClass = RegistryTakeClass(Record.Type);
				if (!TakeClass)
				{
					continue;
				}
				// The list follows the prim, as the scene load decides it (TheatreSceneDataLoad).
				const bool bCameraList = UTheatreStatics::IsCameraPrim(Record.Prim, Stage)
					|| Record.Type == ETheatreSceneDataTakeType::Camera || Record.Type == ETheatreSceneDataTakeType::VCam;
				UTheatreTakeBase* Take = Plan.HeldForRecord[R] != INDEX_NONE ? HeldObjects[Plan.HeldForRecord[R]] : nullptr;
				if (Take && Record.Type == ETheatreSceneDataTakeType::Waypoint)
				{
					Take->ApplySceneDataIdentity(Record, &Shot, bCameraList);	 // its path lives in memory (doc 115 section 17)
					++Reused;
				}
				else if (Take)
				{
					Take->ApplySceneDataRecord(Record, &Shot, bCameraList, FrameRate);
					++Reused;
				}
				else
				{
					Take = NewObject<UTheatreTakeBase>(&Shot, TakeClass, MakeUniqueObjectName(&Shot, TakeClass), RF_Transactional);
					Take->ApplySceneDataRecord(Record, &Shot, bCameraList, FrameRate);
					++Built;
				}
				(bCameraList ? NewCamera : NewActor).Add(Take);
			}
			for (const int32 Index : Plan.Kept)
			{
				(HeldWasCamera[Index] ? NewCamera : NewActor).Add(HeldObjects[Index]);
			}
			for (const int32 Index : Plan.Dropped)
			{
				// Gone from USD already (Python deactivated / unregistered it): only the in-memory row goes. Never
				// OnRemovedFromShot, whose SetTakeActiveState(false) would edit lay.
				UE_LOG(LogTheatreSceneDataSave, Log, TEXT("[%s] take '%s' (%s) is no longer in the scene data: removed from the timeline."),
					*Shot.ShotName.ToString(), *HeldObjects[Index]->GetTakeName().ToString(), *HeldObjects[Index]->GetTakeFilePath());
			}
			Shot.ActorTakes = MoveTemp(NewActor);
			Shot.CameraTakes = MoveTemp(NewCamera);

			if (!Model.ActiveCamera.IsEmpty())
			{
				Shot.ActiveCamera = Model.ActiveCamera;	 // a shot that stores none keeps its own (CreateShot's rule ran on load)
			}
			Shot.FoundOnDiskTakes = Model.FoundOnDisk;
			Shot.SceneDataBaseTakeIds.Reset();
			for (const FTheatreSceneDataTake& Record : Model.Takes)
			{
				if (Record.bRegistered && Record.Id.IsValid())
				{
					Shot.SceneDataBaseTakeIds.Add(UuidText(Record.Id));
				}
			}
			if (Model.FrameCount != Shot.GetFrameCount())
			{
				UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("[%s] USD plays %d frame(s), the timeline had %d: now %d."),
					*Shot.ShotName.ToString(), Model.FrameCount, Shot.GetFrameCount(), Model.FrameCount);
				Shot.SetFrameCount(Model.FrameCount);
			}
			// Last: adds the stored prims the shot lacks (OnPrimAdded per prim, as AdoptCameraTake's AddPrimToShot), then
			// rebuilds the per-prim take lookup and broadcasts OnTakesMapUpdated - with nothing to add, just the rebuild.
			Shot.PopulateInitialPrims(Model.bShotPrimsStored ? Model.ShotPrims : TArray<FString>());
			return FIntVector(Reused, Built, Plan.Dropped.Num());
		}

		FString StringField(const FJsonObject& Obj, const TCHAR* Field)
		{
			FString Out;
			Obj.TryGetStringField(Field, Out);	 // null / missing = empty
			return Out;
		}

		/** CallPython(Cmd) whose result must be a JSON object. */
		bool CallForObject(const TCHAR* Cmd, const TSharedRef<FJsonObject>& Kwargs, TSharedPtr<FJsonObject>& OutObject, FString& OutError)
		{
			TSharedPtr<FJsonValue> Result;
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!TheatreGenAnim::CallPython(Cmd, Kwargs, Result, OutError))
			{
				return false;
			}
			if (!Result.IsValid() || !Result->TryGetObject(Obj) || !Obj || !Obj->IsValid())
			{
				OutError = FString::Printf(TEXT("%s returned no object"), Cmd);
				return false;
			}
			OutObject = *Obj;
			return true;
		}

		bool DeleteShotFolderFiles(const FString& SceneRootPath, const FString& Shot, FString& OutError)
		{
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
			Kwargs->SetStringField(TEXT("shot_name"), Shot);
			TSharedPtr<FJsonObject> Result;
			if (!CallForObject(TEXT("delete_shot_files"), Kwargs, Result, OutError))
			{
				return false;
			}
			const TArray<TSharedPtr<FJsonValue>>* LeftBehind = nullptr;
			if (Result->TryGetArrayField(TEXT("left_behind"), LeftBehind) && LeftBehind && LeftBehind->Num() > 0)
			{
				TArray<FString> Paths;
				for (const TSharedPtr<FJsonValue>& Path : *LeftBehind)
				{
					Paths.Add(Path.IsValid() ? Path->AsString() : FString());
				}
				OutError = FString::Printf(TEXT("these files of %s were not removed: %s"), *Shot, *FString::Join(Paths, TEXT(", ")));
				return false;
			}
			return true;
		}

		bool WriteShotClip(const FString& SceneRootPath, const FShotStep& Step, int32 Frames, FString& OutError)
		{
			const float ShotStart = static_cast<float>(Step.ShotStartFrame);
			return UTheatreStatics::UpdateShotClip(SceneRootPath, Step.Shot, ShotStart, ShotStart + Frames - 1, Step.ActiveCamera,
				/*bUpdatePlaylist*/ false, &OutError);
		}

		bool CallRecord(const TCHAR* Cmd, const FSceneDataSession& Session, TFunctionRef<void(FJsonObject&)> Fill, TSharedPtr<FJsonObject>& OutResult,
			FString& OutRevision, FString& OutError)
		{
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), Session.MasterPath);
			Fill(*Kwargs);
			if (!CallForObject(Cmd, Kwargs, OutResult, OutError))
			{
				return false;
			}
			OutRevision = StringField(*OutResult, TEXT("revision"));
			return true;
		}
	}

	bool RunShotStep(const FSceneDataSession& Session, const FString& SceneRootPath, const FShotStep& Step, FString& OutRevision,
		TMap<FGuid, FGuid>& OutTakeIds, TMap<FGuid, FGuid>& OutSectionIds, FString& OutError)
	{
		OutRevision.Reset();
		TSharedPtr<FJsonObject> Result;
		switch (Step.Kind)
		{
		case EShotStepKind::CreateShotFiles:
			if (!WriteShotClip(SceneRootPath, Step, Step.ToFrames, OutError))
			{
				FString Ignored;
				DeleteShotFolderFiles(SceneRootPath, Step.Shot, Ignored);	 // add_shot_clip can stop part way (as CreateNewShotAsset)
				return false;
			}
			return true;
		case EShotStepKind::CopyShotFiles:
		{
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("scene_root_path"), SceneRootPath);
			Kwargs->SetStringField(TEXT("src_shot"), Step.Other);
			Kwargs->SetStringField(TEXT("dst_shot"), Step.Shot);
			return CallForObject(TEXT("duplicate_shot_files"), Kwargs, Result, OutError);	 // it removes its own copy on failure
		}
		case EShotStepKind::CreateRecord:
			return CallRecord(TEXT("stagelib.create_shot_record"), Session, [&Step](FJsonObject& K)
			{
				K.SetStringField(TEXT("shot"), Step.Shot);
				if (IsStorablePrimPath(Step.ActiveCamera))
				{
					K.SetStringField(TEXT("active_camera"), Step.ActiveCamera);
				}
				// Doc 136: a shot created from the catalog stores its uuid (theatre:shot:catalogId). Never sent for a manual
				// Add Shot, so that call - and an older theatre_py without the kwarg - is exactly as before.
				if (!Step.CatalogShotId.IsEmpty())
				{
					K.SetStringField(TEXT("catalog_shot_id"), Step.CatalogShotId);
				}
			}, Result, OutRevision, OutError);
		case EShotStepKind::CopyRecord:
		{
			if (!CallRecord(TEXT("stagelib.copy_shot_record"), Session, [&Step](FJsonObject& K)
			{
				K.SetStringField(TEXT("src_shot"), Step.Other);
				K.SetStringField(TEXT("dst_shot"), Step.Shot);
			}, Result, OutRevision, OutError))
			{
				return false;
			}
			const TSharedPtr<FJsonObject>* Map = nullptr;
			OutTakeIds = Result->TryGetObjectField(TEXT("take_ids"), Map) && Map ? ParseIdMap(Map->Get()) : TMap<FGuid, FGuid>();
			Map = nullptr;
			OutSectionIds = Result->TryGetObjectField(TEXT("section_ids"), Map) && Map ? ParseIdMap(Map->Get()) : TMap<FGuid, FGuid>();
			return true;
		}
		case EShotStepKind::MoveRecord:
			return CallRecord(TEXT("stagelib.move_shot_record"), Session, [&Step](FJsonObject& K)
			{
				K.SetStringField(TEXT("old_shot"), Step.Other);
				K.SetStringField(TEXT("new_shot"), Step.Shot);
			}, Result, OutRevision, OutError);
		case EShotStepKind::ResizeShotFiles:
			if (!WriteShotClip(SceneRootPath, Step, Step.ToFrames, OutError))
			{
				// add_shot_clip can stop part way (time codes written, clip not): put the saved length back (as format 2).
				FString RestoreError;
				if (!WriteShotClip(SceneRootPath, Step, Step.FromFrames, RestoreError))
				{
					UE_LOG(LogTheatreSceneDataSave, Error, TEXT("[%s] restoring the saved length after a failed resize failed too: %s"), *Step.Shot, *RestoreError);
				}
				return false;
			}
			return true;
		case EShotStepKind::RemoveRecord:
			return CallRecord(TEXT("stagelib.remove_shot_record"), Session, [&Step](FJsonObject& K)
			{
				K.SetStringField(TEXT("shot"), Step.Shot);
			}, Result, OutRevision, OutError);
		case EShotStepKind::DeleteShotFolder:
			return DeleteShotFolderFiles(SceneRootPath, Step.Shot, OutError);
		case EShotStepKind::DeleteShotUasset:
			return DeleteShotUasset(Session, Step.Shot, OutError);
		}
		OutError = TEXT("unknown step");
		return false;
	}

	bool UndoShotStep(const FSceneDataSession& Session, const FString& SceneRootPath, const FShotStep& Step, FString& OutError)
	{
		TSharedPtr<FJsonObject> Result;
		FString Revision;
		bool bOk = true;
		switch (Step.Kind)
		{
		case EShotStepKind::CreateShotFiles:
		case EShotStepKind::CopyShotFiles:
			bOk = DeleteShotFolderFiles(SceneRootPath, Step.Shot, OutError);
			break;
		case EShotStepKind::CreateRecord:
		case EShotStepKind::CopyRecord:
			bOk = CallRecord(TEXT("stagelib.remove_shot_record"), Session, [&Step](FJsonObject& K)
			{
				K.SetStringField(TEXT("shot"), Step.Shot);
			}, Result, Revision, OutError);
			break;
		case EShotStepKind::MoveRecord:
			bOk = CallRecord(TEXT("stagelib.move_shot_record"), Session, [&Step](FJsonObject& K)
			{
				K.SetStringField(TEXT("old_shot"), Step.Shot);
				K.SetStringField(TEXT("new_shot"), Step.Other);
			}, Result, Revision, OutError);
			break;
		case EShotStepKind::ResizeShotFiles:
			bOk = WriteShotClip(SceneRootPath, Step, Step.FromFrames, OutError);
			break;
		case EShotStepKind::RemoveRecord:
		case EShotStepKind::DeleteShotFolder:
		case EShotStepKind::DeleteShotUasset:
			break;	 // after the commit point: never undone
		}
		if (!bOk)
		{
			UE_LOG(LogTheatreSceneDataSave, Error, TEXT("Undoing \"%s\" FAILED: %s"), *Step.ToString(), *OutError);
		}
		return bOk;
	}

	bool ReloadShotsFromSceneData(FSceneDataSession& Session, const TArray<UTheatreShots*>& Shots, FString& OutError)
	{
		if (IsCameraTakeBusy())
		{
			OutError = TEXT("a camera take is recording (or counting down)");
			return false;
		}
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), Session.MasterPath);
		TSharedPtr<FJsonObject> Root;
		FSceneData Data;
		if (!CallForObject(TEXT("querylib.get_scene_data"), Kwargs, Root, OutError) || !ParseSceneData(*Root, Data, OutError))
		{
			return false;
		}
		if (!Data.UsesSidecar())
		{
			OutError = FString::Printf(TEXT("%s's scene data is not read from its sidecar (registry source '%s')"), *Session.SequenceName, *Data.RegistrySource);
			return false;
		}
		TArray<FProblem> Notes;
		const TArray<FShotModel> Models = BuildShotModels(Data, Notes);
		TArray<const FShotModel*> ModelFor;
		TSet<FString> Names;
		for (const UTheatreShots* Shot : Shots)
		{
			const FString Name = Shot ? Shot->ShotName.ToString() : FString();
			const FShotModel* Model = Models.FindByPredicate([&Name](const FShotModel& M) { return M.Name == Name; });
			if (!Model)
			{
				OutError = FString::Printf(TEXT("shot '%s' is not in %s's scene data (not in the scene playlist?)"), *Name, *Session.SequenceName);
				return false;
			}
			ModelFor.Add(Model);
			Names.Add(Name);
		}
		for (const TArray<FProblem>* List : {&Data.Problems, &Notes})
		{
			for (const FProblem& Problem : *List)
			{
				if (Names.Contains(Problem.Shot))
				{
					UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("[%s] %s %s"), *Problem.Shot, *Problem.Code, *Problem.Message);
				}
			}
		}

		AUsdStageActor* Stage = FindEditorStageActor();
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const float FrameRate = Timeline && Timeline->GetTargetFrameRate() > 0.f ? Timeline->GetTargetFrameRate() : 24.f;
		for (int32 Index = 0; Index < Shots.Num(); ++Index)
		{
			const FIntVector Counts = ApplyShotModel(*Shots[Index], *ModelFor[Index], Stage, FrameRate);
			UE_LOG(LogTheatreSceneDataSave, Log, TEXT("[%s] re-read from %s_theatre.usda (revision %s): %d take(s) kept, %d added, %d removed."),
				*Shots[Index]->ShotName.ToString(), *Session.SequenceName, *Data.SidecarRevision, Counts.X, Counts.Y, Counts.Z);
		}
		NoteSidecarWritten(Data.SidecarRevision);	 // the session's revision; the timeline now holds what the sidecar does
		Session.SidecarRevision = Data.SidecarRevision;
		return true;
	}

	bool RefreshUassetsAfterChange(const FSceneDataSession& Session, const TArray<const UTheatreShots*>& Changed, const FString& Revision,
		FString& OutError)
	{
		if (Session.bUassetRefreshHeld)
		{
			UE_LOG(LogTheatreSceneDataSave, Log, TEXT("%s: this machine's uasset is NOT refreshed - it holds older Theatre data USD lacks (Theatre.SceneData.Import)."),
				*Session.SequenceName);
			return true;
		}
		const UTheatreScene* MemScene = Session.Scene.Get();
		if (!MemScene)
		{
			OutError = TEXT("no scene");
			return false;
		}
		int32 Written = 0;
		if (!RefreshUassets(*MemScene, Changed, Session.SequenceName, Revision, Written, OutError))
		{
			return false;
		}
		UE_LOG(LogTheatreSceneDataSave, Log, TEXT("%s: %d uasset package(s) refreshed, stamped %s."), *Session.SequenceName, Written, *Revision);
		return true;
	}

	bool StampUassetsAfterUpgrade(const FString& StagePath, FString& OutWhy)
	{
		const auto Skip = [&OutWhy, &StagePath](const FString& Why)
		{
			OutWhy = Why;
			UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("After the upgrade of %s: this machine's uassets are NOT stamped (%s). They behave as before 4.0.1: if \"older Theatre data differs\" shows on the next load, use \"Import from older Theatre\"."),
				*StagePath, *Why);
			return false;
		};
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (Timeline && (Timeline->GetCurrentShot() || Timeline->HasSceneDraft()))
		{
			// The refresh swaps the uasset scene's shot objects for refreshed copies: never under an open shot or draft.
			return Skip(TEXT("a shot or a scene edit is open on the timeline"));
		}
		AUsdStageActor* Stage = FindEditorStageActor();
		FString MasterPath;
		if (Stage)
		{
			TheatreSceneFormat::ReadSceneFormat(*Stage, &MasterPath);
		}
		const FString SequenceDir = FindSequenceDir(StagePath);
		if (!Stage || MasterPath.IsEmpty() || SequenceDir.IsEmpty() || PathKey(FindSequenceDir(MasterPath)) != PathKey(SequenceDir))
		{
			return Skip(TEXT("the open stage does not show this sequence"));
		}
		const FString SeqName = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
		FString Revision, Error;
		TArray<FDifference> UassetOnly;
		const UTheatreScene* MemScene = BuildSceneForUassetRefresh(*Stage, SeqName,
			[Timeline]() { return Timeline ? Timeline->GetDefaultActiveCamera() : FString(); }, Revision, UassetOnly, Error);
		if (!MemScene)
		{
			return Skip(FString::Printf(TEXT("the scene could not be built from its scene data: %s"), *Error));
		}
		if (!MayStampUassetsAfterUpgrade(UassetOnly))
		{
			for (const FDifference& Difference : UassetOnly)
			{
				UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("ONLY IN THIS MACHINE'S UASSET %s"), *Difference.ToString());
			}
			return Skip(FString::Printf(TEXT("they hold %d thing(s) the USD scene data lacks, listed above; refreshing would drop them from the uassets"), UassetOnly.Num()));
		}
		if (Revision.IsEmpty())
		{
			return Skip(TEXT("the scene data has no revision"));
		}
		// The save's own refresh (doc 112 3.3 step 3): every shot whose uasset is missing or stamp-less, then the scene.
		int32 Written = 0;
		if (!RefreshUassets(*MemScene, {}, SeqName, Revision, Written, Error))
		{
			return Skip(FString::Printf(TEXT("the refresh failed after %d package(s): %s"), Written, *Error));
		}
		UE_LOG(LogTheatreSceneDataSave, Log, TEXT("After the upgrade of %s: %d uasset package(s) refreshed from %s_theatre.usda, stamped %s."),
			*StagePath, Written, *SeqName, *Revision);
		return true;
	}

	bool DeleteShotUasset(const FSceneDataSession& Session, const FString& ShotName, FString& OutError)
	{
		if (Session.bUassetRefreshHeld)
		{
			UE_LOG(LogTheatreSceneDataSave, Log, TEXT("%s: the uasset of %s is kept - this machine's uassets hold older Theatre data USD lacks."),
				*Session.SequenceName, *ShotName);
			return true;
		}
		UTheatreShots* Existing = FindOrLoadAsset<UTheatreShots>(ShotPackageName(Session.SequenceName, ShotName), Session.SequenceName + TEXT("_") + ShotName);
		if (!Existing)
		{
			return true;
		}
		const FString AssetPath = Existing->GetPathName();
		// Forced, as at format 2: the shot left the scene (and the refreshed scene uasset), so a stale reference - the undo
		// history - is cleared rather than blocking the delete.
		if (ObjectTools::ForceDeleteObjects({Existing}, /*ShowConfirmation*/ false) == 0)
		{
			OutError = FString::Printf(TEXT("%s left the scene, but its asset %s could not be deleted"), *ShotName, *AssetPath);
			return false;
		}
		return true;
	}

	FString ReloadShotByName(const FString& ShotName, bool& bOutReloaded)
	{
		bOutReloaded = false;
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		FSceneDataSession* Session = Timeline ? FindSceneDataSession(Timeline->GetScene()) : nullptr;
		if (!Session)
		{
			return TEXT("refused: the timeline does not show a scene whose timeline is stored in USD (scene format 3); nothing to re-read");
		}
		if (Timeline->HasSceneDraft())
		{
			return TEXT("refused: the scene has unapplied shot edits; apply or discard them, then the shot is re-read when the scene loads");
		}
		if (IsCameraTakeBusy())
		{
			return TEXT("refused: a camera take is recording (or counting down); nothing changed");
		}
		UTheatreShots* Shot = nullptr;
		if (const UTheatreScene* Scene = Session->Scene.Get())
		{
			for (UTheatreShots* Candidate : Scene->GetShots())
			{
				if (Candidate && Candidate->ShotName.ToString() == ShotName)
				{
					Shot = Candidate;
					break;
				}
			}
		}
		if (!Shot)
		{
			return FString::Printf(TEXT("refused: shot '%s' is not part of the timeline's scene (%s); nothing changed"), *ShotName, *Session->SequenceName);
		}
		FString Error;
		if (!ReloadShotsFromSceneData(*Session, {Shot}, Error))
		{
			UE_LOG(LogTheatreSceneDataSave, Error, TEXT("Re-reading shot %s FAILED: %s. The timeline is unchanged."), *ShotName, *Error);
			return FString::Printf(TEXT("error: %s; the timeline is unchanged"), *Error);
		}
		FString Note;
		FString RefreshError;
		if (!RefreshUassetsAfterChange(*Session, {Shot}, Session->SidecarRevision, RefreshError))
		{
			UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("Shot %s re-read, but this machine's uasset copy for older Theatre builds was not refreshed: %s"), *ShotName, *RefreshError);
			Note = TEXT(" (the uasset copy for older Theatre builds was not refreshed; see the log)");
		}
		if (Timeline->GetCurrentShot() == Shot)
		{
			Timeline->ReevaluateCurrentFrame();
		}
		bOutReloaded = true;
		return FString::Printf(TEXT("shot %s re-read from its scene data (revision %s)%s"), *ShotName, *Session->SidecarRevision, *Note);
	}

	void CarrySceneDataIds(const UTheatreShots& Source, UTheatreShots& Copy, const TMap<FGuid, FGuid>* TakeIdMap, const TMap<FGuid, FGuid>* SectionIdMap)
	{
		const TArray<TObjectPtr<UTheatreTakeBase>>* SourceLists[] = {&Source.ActorTakes, &Source.CameraTakes};
		TArray<TObjectPtr<UTheatreTakeBase>>* CopyLists[] = {&Copy.ActorTakes, &Copy.CameraTakes};
		for (int32 L = 0; L < 2; ++L)
		{
			const TArray<TObjectPtr<UTheatreTakeBase>>& From = *SourceLists[L];
			TArray<TObjectPtr<UTheatreTakeBase>>& To = *CopyLists[L];
			if (From.Num() != To.Num())
			{
				UE_LOG(LogTheatreSceneDataSave, Warning, TEXT("[%s] take lists differ from %s's; ids are matched by file on the re-read instead."),
					*Copy.ShotName.ToString(), *Source.ShotName.ToString());
				continue;
			}
			for (int32 Index = 0; Index < To.Num(); ++Index)
			{
				const UTheatreTakeBase* SourceTake = From[Index];
				UTheatreTakeBase* CopyTake = To[Index];
				if (!SourceTake || !CopyTake || SourceTake->GetClass() != CopyTake->GetClass())
				{
					continue;
				}
				const FGuid Id = SourceTake->GetSceneDataTakeId();
				const FGuid* Mapped = TakeIdMap && Id.IsValid() ? TakeIdMap->Find(Id) : nullptr;
				CopyTake->SetSceneDataTakeId(TakeIdMap ? (Mapped ? *Mapped : FGuid()) : Id);
				if (!SectionIdMap)
				{
					continue;
				}
				const int32 NumSections = CopyTake->GetNumSections();
				for (int32 S = 0; S < NumSections; ++S)
				{
					FStructView View = CopyTake->GetSectionMutable(S);
					const UScriptStruct* Struct = View.GetScriptStruct();
					if (Struct && View.GetMemory() && Struct->IsChildOf(FTheatreSectionBase::StaticStruct()))
					{
						FTheatreSectionBase& Section = *reinterpret_cast<FTheatreSectionBase*>(View.GetMemory());
						if (const FGuid* NewSection = SectionIdMap->Find(Section.SectionId))
						{
							Section.SectionId = *NewSection;
						}
					}
				}
			}
		}
	}

	bool ImportOlderTheatreData(const FString& MasterPath)
	{
		if (MasterPath.IsEmpty())
		{
			UE_LOG(LogTheatreSceneDataSave, Error, TEXT("Import from older Theatre: no scene is open."));
			return false;
		}
		const FString SequenceDir = FindSequenceDir(MasterPath);
		if (SequenceDir.IsEmpty())
		{
			UE_LOG(LogTheatreSceneDataSave, Error, TEXT("Import from older Theatre: %s is not inside a Theatre sequence."), *MasterPath);
			return false;
		}
		const FString SeqName = FPaths::GetCleanFilename(SequenceDir);
		const FString ExportFile = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Theatre") / TEXT("SceneImport") /
			FString::Printf(TEXT("%s_uasset_export_%s.json"), *SeqName, *FDateTime::UtcNow().ToString(TEXT("%Y%m%dT%H%M%SZ"))));
		FString Error;
		const EUassetExportResult Exported = ExportUassets(SequenceDir, ExportFile, Error);
		if (Exported == EUassetExportResult::Failed)
		{
			UE_LOG(LogTheatreSceneDataSave, Error, TEXT("Import from older Theatre: this machine's Theatre data could not be exported (%s). Nothing was changed."), *Error);
			Post(FText::Format(LOCTEXT("ImportExportFailed", "This machine's older Theatre data could not be read; nothing was imported.\n{0}"), FText::FromString(Error)),
				SNotificationItem::CS_Fail, 20.f);
			return false;
		}

		auto Run = [&](bool bUsdOnlyConfirmed, TSharedPtr<FJsonValue>& OutResult, FString& OutError)
		{
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), MasterPath);
			if (Exported == EUassetExportResult::Written)
			{
				Kwargs->SetStringField(TEXT("uasset_export_path"), ExportFile);
			}
			Kwargs->SetBoolField(TEXT("usd_only_confirmed"), bUsdOnlyConfirmed);
			return TheatreGenAnim::CallPython(TEXT("stagelib.import_scene_data"), Kwargs, OutResult, OutError);
		};
		TSharedPtr<FJsonValue> Result;
		bool bOk = Run(false, Result, Error);
		if (!bOk)
		{
			const FString UsdOnly = TheatreSceneFormat::ExtractUsdOnlyMessage(Error);
			if (!UsdOnly.IsEmpty())
			{
				const FText Ask = FText::Format(
					LOCTEXT("RebuildUsdOnlyAsk", "{0}\n\nRebuild this scene's timeline data from USD alone now?\nYes: build it (nothing existing is overwritten).\nNo: nothing is written. Rebuild on the machine that has this scene's Theatre data instead."),
					FText::FromString(UsdOnly));
				if (FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, Ask, LOCTEXT("RebuildUsdOnlyTitle", "Rebuild scene data: no Theatre timeline data on this machine")) == EAppReturnType::Yes)
				{
					bOk = Run(true, Result, Error);
				}
				else
				{
					IFileManager::Get().Delete(*ExportFile, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
					UE_LOG(LogTheatreSceneDataSave, Log, TEXT("Rebuild scene data declined. Nothing was written."));
					return false;
				}
			}
		}
		IFileManager::Get().Delete(*ExportFile, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);	 // Python keeps a copy in the backup
		const TSharedPtr<FJsonObject>* Report = nullptr;
		if (!bOk || !Result.IsValid() || !Result->TryGetObject(Report) || !Report || !Report->IsValid())
		{
			UE_LOG(LogTheatreSceneDataSave, Error, TEXT("Import from older Theatre FAILED: %s"), Error.IsEmpty() ? TEXT("no result") : *Error);
			Post(FText::Format(LOCTEXT("ImportFailed", "Import from older Theatre failed; nothing was imported.\n{0}"), FText::FromString(Error)), SNotificationItem::CS_Fail, 20.f);
			return false;
		}
		FString Mode, BackupDir;
		(*Report)->TryGetStringField(TEXT("mode"), Mode);
		(*Report)->TryGetStringField(TEXT("backup_dir"), BackupDir);
		auto Count = [&Report](const TCHAR* Field)
		{
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			return (*Report)->TryGetArrayField(Field, Items) && Items ? Items->Num() : 0;
		};
		const int32 NumRegistered = Count(TEXT("takes_registered"));
		UE_LOG(LogTheatreSceneDataSave, Log, TEXT("%s of %s: %d take(s) registered, %d already there, %d found on disk, %d refused. Backup: %s"),
			*Mode, *SeqName, NumRegistered, Count(TEXT("takes_kept")), Count(TEXT("takes_found_on_disk")), Count(TEXT("refused")), *BackupDir);
		NoteOlderDataImported(SequenceDir);
		ForgetLoadedScene();
		Post(FText::Format(LOCTEXT("ImportDone", "{0}: {1} take(s) added to this scene's USD scene data (nothing existing was changed). The timeline shows them the next time the scene loads: enter any shot and leave it (or restart Theatre).\nBackup: {2}"),
			FText::FromString(Mode == TEXT("rebuild") ? TEXT("Scene data rebuilt") : TEXT("Imported from older Theatre")), FText::AsNumber(NumRegistered), FText::FromString(BackupDir)),
			SNotificationItem::CS_Success, 20.f);
		return true;
	}

	namespace
	{
		void ImportCommand(const TArray<FString>& Args)
		{
			AUsdStageActor* Stage = FindEditorStageActor();
			FString MasterPath;
			if (Stage)
			{
				TheatreSceneFormat::ReadSceneFormat(*Stage, &MasterPath);
			}
			ImportOlderTheatreData(MasterPath);
		}

		FAutoConsoleCommand GImportCommand(
			TEXT("Theatre.SceneData.Import"),
			TEXT("Import this machine's older Theatre timeline data (the scene uasset) into the open format-3 scene's USD scene data: fill-only, nothing existing is changed. With the sidecar missing it rebuilds it (shots with no older data only after a Yes / No confirmation)."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&ImportCommand));
	}
}

#undef LOCTEXT_NAMESPACE
