// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreSceneDataLoad.h"

#include "Usd/TheatreSceneData.h"
#include "Usd/TheatreSceneFormat.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreWaypointTake.h"

#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "USDStageActor.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "TheatreSceneData"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSceneData, Log, All);

namespace TheatreSceneData
{
	namespace
	{
		TAutoConsoleVariable<int32> CVarPreviewFormat3(
			TEXT("Theatre.SceneData.PreviewFormat3"),
			0,
			TEXT("1 = read the scene-data sidecar of a sequence stamped scene format 3 although this build writes format 2 ")
			TEXT("(slice C2 read-path test, before the format bump). Such a scene is READ-ONLY either way. Takes effect on the next ")
			TEXT("scene load (entering Shot Design) while no shot is open."),
			ECVF_Default);

		/** The scene last built from a sidecar, and what it was built from. */
		struct FLoaded
		{
			TWeakObjectPtr<UTheatreScene> Scene;
			FString SequenceDirKey;
			/** SequenceDirKey + the sidecar's and master's timestamps + the preview setting. */
			FString Key;
		};

		FLoaded& Loaded()
		{
			static FLoaded Instance;
			return Instance;
		}

		/** Keys (see FLoaded::Key) whose sidecar was not used - unreadable, or not read at its format. The answer cannot
		 *  change until the sidecar, master or preview setting does, so Python is not asked (nor the user told) again. */
		TSet<FString>& NotFromUsdKeys()
		{
			static TSet<FString> Keys;
			return Keys;
		}

		struct FNoticeButton
		{
			FText Label;
			FText Tooltip;
			FSimpleDelegate OnClicked;
		};

		/** Persistent (until dismissed) or 12 s. Extra buttons come before Dismiss. */
		void Post(const FText& Message, SNotificationItem::ECompletionState State, bool bPersistent, TArray<FNoticeButton> Buttons = {})
		{
			if (IsEngineExitRequested() || !FSlateApplication::IsInitialized())
			{
				return;
			}
			FNotificationInfo Info(Message);
			Info.bUseSuccessFailIcons = true;
			Info.bUseLargeFont = false;
			if (!bPersistent)
			{
				Info.ExpireDuration = 12.f;
				if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
				{
					Item->SetCompletionState(State);
				}
				return;
			}
			Info.bFireAndForget = false;
			Info.ExpireDuration = 0.f;
			TSharedPtr<TWeakPtr<SNotificationItem>> WeakHolder = MakeShared<TWeakPtr<SNotificationItem>>();
			for (FNoticeButton& Button : Buttons)
			{
				Info.ButtonDetails.Add(FNotificationButtonInfo(Button.Label, Button.Tooltip, Button.OnClicked, State));
			}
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
		}

		/** The registry type of a uasset take; unset for take classes the registry does not hold (anim, GenAnim, Route). */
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

		UClass* TakeClassFor(ETheatreSceneDataTakeType Type)
		{
			switch (Type)
			{
			case ETheatreSceneDataTakeType::Camera:   return UTheatreCameraTake::StaticClass();
			case ETheatreSceneDataTakeType::VCam:     return UTheatreVCamTake::StaticClass();
			case ETheatreSceneDataTakeType::Waypoint: return UTheatreWaypointTake::StaticClass();
			case ETheatreSceneDataTakeType::Anim:     return nullptr;	 // never built from the registry (BuildShotModels)
			}
			return nullptr;
		}

		FShotSnapshot SnapshotOf(const UTheatreShots& Shot)
		{
			FShotSnapshot Out;
			Out.Name = Shot.ShotName.ToString();
			Out.ShotStartFrame = Shot.ShotStartFrame.Value;
			Out.FrameCount = Shot.GetFrameCount();
			Out.ShotPrims = Shot.ShotPrims;
			Out.ActiveCamera = Shot.ActiveCamera;
			for (const TArray<TObjectPtr<UTheatreTakeBase>>* List : {&Shot.ActorTakes, &Shot.CameraTakes})
			{
				for (const UTheatreTakeBase* Take : *List)
				{
					const TOptional<ETheatreSceneDataTakeType> Type = Take ? RegistryTypeOf(*Take) : TOptional<ETheatreSceneDataTakeType>();
					if (!Type.IsSet())
					{
						continue;
					}
					FTakeSnapshot& Snap = Out.Takes.AddDefaulted_GetRef();
					Snap.Type = Type.GetValue();
					Snap.Name = Take->GetTakeName().ToString();
					Snap.Prim = Take->GetParentPrimPath();
					Snap.File = Take->GetTakeFilePath();
					Snap.bActive = Take->IsTakeActive();
					Take->ForEachSection([&Snap](const FTheatreSectionBase& Section)
					{
						FTheatreSceneDataSection& Added = Snap.Sections.AddDefaulted_GetRef();
						Added.Id = Section.SectionId;
						Added.Name = Section.Name.IsNone() ? FString() : Section.Name.ToString();
						Added.StartFrame = Section.StartFrame.Value;
						Added.EndFrame = Section.EndFrame.Value;
					});
				}
			}
			return Out;
		}

		void LogProblem(const FString& SidecarPath, const FProblem& Problem)
		{
			const FString Where = Problem.Shot.IsEmpty() ? FString() : FString::Printf(TEXT("[%s] "), *Problem.Shot);
			const FString File = Problem.File.IsEmpty() ? FString() : FString::Printf(TEXT(" (%s)"), *Problem.File);
			UE_LOG(LogTheatreSceneData, Warning, TEXT("%s: %s %s%s%s"), *FPaths::GetCleanFilename(SidecarPath), *Problem.Code, *Where, *Problem.Message, *File);
		}

		FString JoinLimited(const TArray<FString>& Items, int32 Max)
		{
			FString Out = FString::Join(TArrayView<const FString>(Items.GetData(), FMath::Min(Items.Num(), Max)), TEXT(", "));
			if (Items.Num() > Max)
			{
				Out += FString::Printf(TEXT(" and %d more"), Items.Num() - Max);
			}
			return Out;
		}
	}

	UTheatreScene* LoadSceneFromUsd(AUsdStageActor& StageActor, const FString& SeqName, UTheatreScene* CurrentScene,
		bool bMayRebuild, TFunctionRef<FString()> DefaultActiveCamera)
	{
		FString MasterPath;
		TheatreSceneFormat::ReadSceneFormat(StageActor, &MasterPath);
		if (MasterPath.IsEmpty())
		{
			return nullptr;
		}
		FString SequenceDir = FPaths::GetPath(FPaths::GetPath(MasterPath));
		FPaths::NormalizeFilename(SequenceDir);
		const FString SequenceName = FPaths::GetCleanFilename(SequenceDir);
		const FString SidecarPath = SequenceDir / (SequenceName + TEXT("_theatre.usda"));
		if (!IFileManager::Get().FileExists(*SidecarPath))
		{
			return nullptr;	 // no scene data: the uasset path, unchanged (every format-2 scene today)
		}

		const bool bPreview = CVarPreviewFormat3.GetValueOnGameThread() != 0;
		const FString DirKey = PathKey(SequenceDir);
		const FString Key = FString::Printf(TEXT("%s|%s|%s|%d"), *DirKey, *IFileManager::Get().GetTimeStamp(*SidecarPath).ToString(),
			*IFileManager::Get().GetTimeStamp(*MasterPath).ToString(), bPreview ? 1 : 0);
		if (NotFromUsdKeys().Contains(Key))
		{
			return nullptr;
		}
		if (!SequenceName.Equals(SeqName, ESearchCase::IgnoreCase))
		{
			UE_LOG(LogTheatreSceneData, Warning, TEXT("%s has scene data, but this session's sequence (MVL_SCOPE) is %s: the timeline comes from %s's uassets as before."),
				*SequenceName, *SeqName, *SeqName);
			NotFromUsdKeys().Add(Key);
			return nullptr;
		}
		FLoaded& Cache = Loaded();
		if (CurrentScene && Cache.Scene.Get() == CurrentScene && Cache.SequenceDirKey == DirKey && (Cache.Key == Key || !bMayRebuild))
		{
			return CurrentScene;	 // keep object identity: CurrentShot and the timeline widgets point into it
		}
		if (CurrentScene && !bMayRebuild && Cache.Scene.Get() != CurrentScene)
		{
			// A shot (or a scene draft) is open on a scene not built from this sidecar: never swap the scene object under
			// it. The next load with no shot open builds from USD.
			UE_LOG(LogTheatreSceneData, Log, TEXT("%s: not switching the timeline to USD scene data while a shot or scene edit is open."), *SidecarPath);
			return nullptr;
		}

		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), MasterPath);
		if (bPreview)
		{
			Kwargs->SetBoolField(TEXT("preview_format_3"), true);
		}
		TSharedPtr<FJsonValue> Result;
		FString Error;
		FSceneData Data;
		const TSharedPtr<FJsonObject>* RootObj = nullptr;
		if (!TheatreGenAnim::CallPython(TEXT("querylib.get_scene_data"), Kwargs, Result, Error)
			|| !Result.IsValid() || !Result->TryGetObject(RootObj) || !RootObj || !RootObj->IsValid()
			|| !ParseSceneData(**RootObj, Data, Error))
		{
			UE_LOG(LogTheatreSceneData, Error, TEXT("%s: could not read the scene data (%s). The timeline comes from this machine's uassets."),
				*SidecarPath, Error.IsEmpty() ? TEXT("no result") : *Error);
			Post(FText::Format(LOCTEXT("ReadFailed", "This scene's USD scene data could not be read; the timeline shows this machine's older Theatre data instead.\n{0}"),
				FText::FromString(Error)), SNotificationItem::CS_Fail, /*bPersistent*/ true);
			NotFromUsdKeys().Add(Key);
			return nullptr;
		}

		if (!Data.UsesSidecar())
		{
			TArray<FString> Codes;
			for (const FProblem& Problem : Data.Problems)
			{
				Codes.Add(Problem.Code);
			}
			UE_LOG(LogTheatreSceneData, Log, TEXT("%s exists but is not read at scene format %s (%s): the timeline comes from this machine's uassets as before.%s"),
				*SidecarPath, Data.SceneFormat.IsSet() ? *FString::FromInt(Data.SceneFormat.GetValue()) : TEXT("unknown"),
				Codes.Num() > 0 ? *FString::Join(Codes, TEXT(", ")) : TEXT("no problem reported"),
				Data.SceneFormat.Get(0) == 3 && !bPreview ? TEXT(" Theatre.SceneData.PreviewFormat3 1 previews it read-only.") : TEXT(""));
			NotFromUsdKeys().Add(Key);
			return nullptr;
		}

		// --- built from USD from here on ------------------------------------------------------------------------------
		for (const FProblem& Problem : Data.Problems)
		{
			LogProblem(SidecarPath, Problem);
		}
		TArray<FProblem> Notes;
		const TArray<FShotModel> Models = BuildShotModels(Data, Notes);
		for (const FProblem& Note : Notes)
		{
			LogProblem(SidecarPath, Note);
		}

		// This machine's uasset: compared, never shown (USD wins), never saved. Its anim takes are carried (below).
		const FString AssetPackage = FString::Printf(TEXT("/Game/sequences/%s/%s_master"), *SeqName, *SeqName);
		const FString AssetObject = FString::Printf(TEXT("%s.%s_master"), *AssetPackage, *SeqName);
		const UTheatreScene* OldScene = FPackageName::IsValidLongPackageName(AssetPackage) && FPackageName::DoesPackageExist(AssetPackage)
			? LoadObject<UTheatreScene>(nullptr, *AssetObject)
			: nullptr;

		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const float FrameRate = Timeline && Timeline->GetTargetFrameRate() > 0.f ? Timeline->GetTargetFrameRate() : 24.f;

		// Before any object is created: CreateShot's default-camera rule reads the stage (and may run Python).
		TOptional<FString> DefaultCamera;
		if (Models.ContainsByPredicate([](const FShotModel& Model) { return Model.ActiveCamera.IsEmpty(); }))
		{
			DefaultCamera = DefaultActiveCamera();
		}

		UPackage* Outer = GetTransientPackage();
		const FString SceneLabel = SeqName + TEXT("_master");
		UTheatreScene* Scene = NewObject<UTheatreScene>(Outer, MakeUniqueObjectName(Outer, UTheatreScene::StaticClass(), FName(*SceneLabel)), RF_Transactional);
		Scene->SetSceneName(FName(*SceneLabel));

		int32 NumTakes = 0, NumUnregistered = 0, NumFound = 0, NumCarried = 0, NumDiskAnim = 0;
		TArray<FString> UnreadWaypointTakes;
		TArray<TObjectPtr<UTheatreShots>> NewShots;
		for (const FShotModel& Model : Models)
		{
			UTheatreShots* Shot = NewObject<UTheatreShots>(Outer,
				MakeUniqueObjectName(Outer, UTheatreShots::StaticClass(), FName(*(SeqName + TEXT("_") + Model.Name))), RF_Transactional);
			Shot->ShotName = FName(*Model.Name);
			Shot->ShotStartFrame = FFrameNumber(Model.ShotStartFrame);
			Shot->SetFrameCount(Model.FrameCount);	 // after ShotStartFrame: it sets EndFrame from it
			Shot->ShotPrims = Model.ShotPrims;
			Shot->ActiveCamera = Model.ActiveCamera.IsEmpty() ? DefaultCamera.Get(FString()) : Model.ActiveCamera;
			Shot->FoundOnDiskTakes = Model.FoundOnDisk;
			NumFound += Model.FoundOnDisk.Num();

			for (const FTheatreSceneDataTake& Record : Model.Takes)
			{
				UClass* TakeClass = TakeClassFor(Record.Type);
				if (!TakeClass)
				{
					continue;
				}
				UTheatreTakeBase* Take = NewObject<UTheatreTakeBase>(Shot, TakeClass, MakeUniqueObjectName(Shot, TakeClass), RF_Transactional);
				// The list follows the prim (doc 112: CameraTakes for a camera prim, whatever the take type); camera and
				// VCam takes only exist on cameras, so they stay there even when the prim is missing from the stage.
				const bool bCameraList = UTheatreStatics::IsCameraPrim(Record.Prim, &StageActor)
					|| Record.Type == ETheatreSceneDataTakeType::Camera || Record.Type == ETheatreSceneDataTakeType::VCam;
				Take->ApplySceneDataRecord(Record, Shot, bCameraList, FrameRate);
				(bCameraList ? Shot->CameraTakes : Shot->ActorTakes).Add(Take);
				++NumTakes;
				NumUnregistered += Record.bRegistered ? 0 : 1;
				if (!Record.WaypointPayload.IsEmpty())
				{
					UnreadWaypointTakes.Add(FString::Printf(TEXT("%s/%s"), *Model.Name, *Record.Name));
					UE_LOG(LogTheatreSceneData, Warning, TEXT("[%s] waypoint take '%s' on %s: its waypoint path is stored in USD (payload version %d) but this build does not read it yet; the take plays its recording and shows no path."),
						*Model.Name, *Record.Name, *Record.Prim, Record.WaypointPayloadVersion);
				}
			}

			// Anim takes are not in the registry (doc 115 section 12): carry this machine's, unchanged...
			TArray<FString> CarriedAnimFiles;
			const TObjectPtr<UTheatreShots>* OldShot = OldScene
				? OldScene->GetShots().FindByPredicate([&Model](const TObjectPtr<UTheatreShots>& S) { return S && S->ShotName.ToString() == Model.Name; })
				: nullptr;
			if (OldShot)
			{
				for (const TArray<TObjectPtr<UTheatreTakeBase>>* List : {&(*OldShot)->ActorTakes, &(*OldShot)->CameraTakes})
				{
					for (const UTheatreTakeBase* OldTake : *List)
					{
						const UTheatreAnimTake* Anim = Cast<UTheatreAnimTake>(OldTake);
						if (!Anim)
						{
							continue;
						}
						UTheatreAnimTake* Copy = DuplicateObject<UTheatreAnimTake>(Anim, Shot,
							MakeUniqueObjectName(Shot, UTheatreAnimTake::StaticClass(), Anim->GetFName()));
						Copy->SetParentShot(Shot);
						(Anim->GetIsCamera() ? Shot->CameraTakes : Shot->ActorTakes).Add(Copy);
						CarriedAnimFiles.Add(Anim->GetTakeUsdPath());
						++NumCarried;
					}
				}
			}
			// ...and show, READ-ONLY, the DCC anim takes on disk the uasset does not hold (lead ruling 2026-11-13, doc 115
			// section 15.4: a machine that downloaded the scene has no uasset). Reading only: nothing is registered, and
			// the take refuses every edit / activation (UTheatreAnimTake::InitFromDiskReadOnly).
			for (const FTheatreSceneDataAnimFile& DiskAnim : DccAnimTakesToShow(Model.DccAnimTakes, CarriedAnimFiles))
			{
				UTheatreAnimTake* Take = NewObject<UTheatreAnimTake>(Shot, MakeUniqueObjectName(Shot, UTheatreAnimTake::StaticClass()), RF_Transactional);
				const bool bCameraList = UTheatreStatics::IsCameraPrim(DiskAnim.Prim, &StageActor);
				Take->InitFromDiskReadOnly(DiskAnim, Shot, bCameraList);
				(bCameraList ? Shot->CameraTakes : Shot->ActorTakes).Add(Take);
				++NumDiskAnim;
				if (!DiskAnim.Frames.IsSet())
				{
					UE_LOG(LogTheatreSceneData, Warning, TEXT("[%s] DCC anim take %s has no time range in the file: its length shows as 0 frames."),
						*Model.Name, *DiskAnim.RelativeFile);
				}
			}
			NewShots.Add(Shot);
		}
		Scene->ReplaceShots(NewShots);

		// Doc 112 section 3.4. No uasset carries a revision stamp before the save half, so every existing one is compared.
		const EDivergence Divergence = ClassifyDivergence(OldScene != nullptr, TOptional<FString>(), Data.SidecarRevision);
		if (Divergence == EDivergence::Warn)
		{
			TArray<FShotSnapshot> Snapshots;
			for (const UTheatreShots* OldShot : OldScene->GetShots())
			{
				if (OldShot)
				{
					Snapshots.Add(SnapshotOf(*OldShot));
				}
			}
			const TArray<FDifference> Differences = DiffShots(Models, Snapshots);
			if (Differences.Num() > 0)
			{
				TArray<FString> Shots;
				for (const FDifference& Difference : Differences)
				{
					UE_LOG(LogTheatreSceneData, Warning, TEXT("DIFFERS %s"), *Difference.ToString());
					Shots.AddUnique(Difference.Shot);
				}
				UE_LOG(LogTheatreSceneData, Warning, TEXT("%d difference(s) between %s and this machine's uassets (%s): USD is shown, the uassets are untouched."),
					Differences.Num(), *FPaths::GetCleanFilename(SidecarPath), *AssetPackage);
				FNoticeButton Import;
				Import.Label = LOCTEXT("Import", "Import from older Theatre");
				Import.Tooltip = LOCTEXT("ImportTip", "Fill what USD lacks from this machine's older Theatre data. Not in this build yet.");
				Import.OnClicked = FSimpleDelegate::CreateLambda([]()
				{
					// TODO(C2 save half): run the fill-only merge (doc 112 sections 3.4 and 5.2) with this machine's uasset
					// export, write the sidecar, then rebuild the timeline. Explicit and additive only; never automatic.
					UE_LOG(LogTheatreSceneData, Warning, TEXT("Import from older Theatre: not in this build yet (slice C2 save half). Nothing was changed."));
					Post(LOCTEXT("ImportStub", "Import from older Theatre is not in this build yet: it comes with the scene-data save update. Nothing was changed."),
						SNotificationItem::CS_None, /*bPersistent*/ false);
				});
				Post(FText::Format(LOCTEXT("Differs", "This scene's timeline comes from its USD scene data. This machine's older Theatre data differs in {0} place(s) (shots: {1}). USD is shown; nothing was changed or lost.\nDetails: Output Log, LogTheatreSceneData."),
					FText::AsNumber(Differences.Num()), FText::FromString(JoinLimited(Shots, 6))),
					SNotificationItem::CS_Fail, /*bPersistent*/ true, {Import});
			}
		}

		TArray<FString> ProblemCodes;
		for (const FProblem& Problem : Data.Problems)
		{
			if (Problem.Code != TEXT("FORMAT_NEWER") && Problem.Code != TEXT("SIDECAR_PREVIEW"))
			{
				ProblemCodes.AddUnique(Problem.Code);
			}
		}
		for (const FProblem& Note : Notes)
		{
			ProblemCodes.AddUnique(Note.Code);
		}
		if (ProblemCodes.Num() > 0 || UnreadWaypointTakes.Num() > 0)
		{
			FString Summary = JoinLimited(ProblemCodes, 6);
			if (UnreadWaypointTakes.Num() > 0)
			{
				Summary += FString::Printf(TEXT("%swaypoint path not shown yet: %s"), Summary.IsEmpty() ? TEXT("") : TEXT("; "), *JoinLimited(UnreadWaypointTakes, 4));
			}
			Post(FText::Format(LOCTEXT("Problems", "This scene's USD scene data has things to check: {0}.\nDetails: Output Log, LogTheatreSceneData."),
				FText::FromString(Summary)), SNotificationItem::CS_Fail, /*bPersistent*/ true);
		}

		// This build cannot write scene data (the save half): a USD-built scene must never take edits that would land in
		// the uasset only and be reverted on the next load.
		if (!TheatreSceneFormat::IsStageReadOnly(&StageActor))
		{
			TheatreSceneFormat::LockReadOnly(StageActor,
				LOCTEXT("ReadOnlyNoSave", "its timeline comes from USD scene data, which this Theatre build cannot save yet."));
		}

		UE_LOG(LogTheatreSceneData, Log, TEXT("Timeline built from %s (revision %s, source %s, scene format %s%s): %d shot(s), %d take(s) (%d sublayered but not registered), %d anim take(s) carried from %s, %d DCC anim take(s) shown read-only from disk, %d found on disk. READ-ONLY."),
			*SidecarPath, *Data.SidecarRevision, *Data.SidecarSource,
			Data.SceneFormat.IsSet() ? *FString::FromInt(Data.SceneFormat.GetValue()) : TEXT("unknown"), bPreview ? TEXT(", preview") : TEXT(""),
			Models.Num(), NumTakes, NumUnregistered, NumCarried, OldScene ? *AssetPackage : TEXT("(no uasset)"), NumDiskAnim, NumFound);

		Cache.Scene = Scene;
		Cache.SequenceDirKey = DirKey;
		Cache.Key = Key;
		return Scene;
	}
}

#undef LOCTEXT_NAMESPACE
