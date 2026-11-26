// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreSceneDataLoad.h"

#include "Usd/TheatreSceneData.h"
#include "Usd/TheatreSceneDataSave.h"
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
			FString SidecarPath;
			bool bPreview = false;
			/** What the save half needs (TheatreSceneDataLoad.h). */
			FSceneDataSession Session;
		};

		FString MakeKey(const FString& DirKey, const FString& SidecarPath, const FString& MasterPath, bool bPreview)
		{
			return FString::Printf(TEXT("%s|%s|%s|%d"), *DirKey, *IFileManager::Get().GetTimeStamp(*SidecarPath).ToString(),
				*IFileManager::Get().GetTimeStamp(*MasterPath).ToString(), bPreview ? 1 : 0);
		}

		/** Sequence dirs (PathKey) whose older data was imported this session (NoteOlderDataImported). */
		TSet<FString>& ImportedDirs()
		{
			static TSet<FString> Dirs;
			return Dirs;
		}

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

		/** This machine's uasset waypoint take for a registry record: the same file (PathKey), else the same prim and name. */
		const UTheatreWaypointTake* FindCarriedWaypoint(const UTheatreShots& OldShot, const FTheatreSceneDataTake& Record)
		{
			const UTheatreWaypointTake* ByName = nullptr;
			for (const TArray<TObjectPtr<UTheatreTakeBase>>* List : {&OldShot.ActorTakes, &OldShot.CameraTakes})
			{
				for (const UTheatreTakeBase* Take : *List)
				{
					const UTheatreWaypointTake* Waypoint = Cast<UTheatreWaypointTake>(Take);
					if (!Waypoint)
					{
						continue;
					}
					if (!Record.File.IsEmpty() && !Waypoint->GetTakeFilePath().IsEmpty() && PathKey(Waypoint->GetTakeFilePath()) == PathKey(Record.File))
					{
						return Waypoint;
					}
					if (!ByName && Waypoint->GetParentPrimPath() == Record.Prim
						&& TakeNameFromStored(Waypoint->GetTakeName().ToString()) == TakeNameFromStored(Record.Name))
					{
						ByName = Waypoint;
					}
				}
			}
			return ByName;
		}

		FShotSnapshot SnapshotOf(const UTheatreShots& Shot)
		{
			FShotSnapshot Out;
			Out.Name = Shot.ShotName.ToString();	 // the stamp is read by the caller (DifferencesToReport)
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
					Snap.Name = TakeNameFromStored(Take->GetTakeName().ToString());	 // FName None -> "" as on the USD side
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

	namespace
	{
		/** A build for the upgrade's uasset refresh (4.0.1, BuildSceneForUassetRefresh): what it reports. */
		struct FRefreshBuild
		{
			FString Revision;
			TArray<FDifference> UassetOnly;
			FString Error;
		};

		/**
		 * LoadSceneFromUsd's body. ForRefresh null = the timeline's load, exactly as before. ForRefresh set = a throwaway
		 * build of the same scene objects for BuildSceneForUassetRefresh: no notice, no hold, no read-only lock, the
		 * timeline's cache (FLoaded, NotFromUsdKeys) untouched; every reason not to build goes to ForRefresh->Error.
		 */
		UTheatreScene* BuildScene(AUsdStageActor& StageActor, const FString& SeqName, UTheatreScene* CurrentScene,
			bool bMayRebuild, TFunctionRef<FString()> DefaultActiveCamera, FRefreshBuild* ForRefresh)
		{
			const bool bForRefresh = ForRefresh != nullptr;
			const auto RefreshFails = [ForRefresh](const FString& Why) -> UTheatreScene*
			{
				if (ForRefresh)
				{
					ForRefresh->Error = Why;
				}
				return nullptr;
			};
			FString MasterPath;
			const int32 SequenceFormat = TheatreSceneFormat::ReadSceneFormat(StageActor, &MasterPath);
			if (MasterPath.IsEmpty())
			{
				return RefreshFails(TEXT("the open stage shows no sequence master"));
			}
			FString SequenceDir = FPaths::GetPath(FPaths::GetPath(MasterPath));
			FPaths::NormalizeFilename(SequenceDir);
			const FString SequenceName = FPaths::GetCleanFilename(SequenceDir);
			const FString SidecarPath = SequenceDir / (SequenceName + TEXT("_theatre.usda"));
			// Doc 112 3.1 row 2 (slice C2 save half): at format 3 a missing sidecar is NOT the uasset path - the timeline is built
			// from derivation and discovery and "Rebuild scene data" is offered. Only when format 3 is this session's format.
			const bool bSidecarMissing = !IFileManager::Get().FileExists(*SidecarPath);
			if (bSidecarMissing && bForRefresh)
			{
				return RefreshFails(FString::Printf(TEXT("%s is missing"), *SidecarPath));
			}
			if (bSidecarMissing && !BuildsWithoutSidecar(SequenceFormat, TheatreSceneFormat::ActiveVersion()))
			{
				return nullptr;	 // no scene data: the uasset path, unchanged (every format-2 scene)
			}

			const bool bPreview = CVarPreviewFormat3.GetValueOnGameThread() != 0;
			const FString DirKey = PathKey(SequenceDir);
			const FString Key = MakeKey(DirKey, SidecarPath, MasterPath, bPreview);
			if (!bForRefresh && NotFromUsdKeys().Contains(Key))
			{
				return nullptr;
			}
			if (!SequenceName.Equals(SeqName, ESearchCase::IgnoreCase))
			{
				if (bForRefresh)
				{
					return RefreshFails(FString::Printf(TEXT("this session's sequence (MVL_SCOPE) is %s, not %s"), *SeqName, *SequenceName));
				}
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
				if (bForRefresh)
				{
					return RefreshFails(FString::Printf(TEXT("could not read %s (%s)"), *SidecarPath, Error.IsEmpty() ? TEXT("no result") : *Error));
				}
				UE_LOG(LogTheatreSceneData, Error, TEXT("%s: could not read the scene data (%s). The timeline comes from this machine's uassets."),
					*SidecarPath, Error.IsEmpty() ? TEXT("no result") : *Error);
				Post(FText::Format(LOCTEXT("ReadFailed", "This scene's USD scene data could not be read; the timeline shows this machine's older Theatre data instead.\n{0}"),
					FText::FromString(Error)), SNotificationItem::CS_Fail, /*bPersistent*/ true);
				NotFromUsdKeys().Add(Key);
				return nullptr;
			}

			const bool bBuildWithoutSidecar = bSidecarMissing && !Data.UsesSidecar()
				&& Data.Problems.ContainsByPredicate([](const FProblem& Problem) { return Problem.Code == TEXT("SIDECAR_MISSING"); });
			if (!Data.UsesSidecar() && bForRefresh)
			{
				return RefreshFails(FString::Printf(TEXT("%s is not read at this scene format"), *SidecarPath));
			}
			if (!Data.UsesSidecar() && !bBuildWithoutSidecar)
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
			// (A refresh build logs nothing of this: the timeline's own load reports it.)
			for (const FProblem& Problem : Data.Problems)
			{
				if (!bForRefresh)
				{
					LogProblem(SidecarPath, Problem);
				}
			}
			TArray<FProblem> Notes;
			const TArray<FShotModel> Models = BuildShotModels(Data, Notes);
			for (const FProblem& Note : Notes)
			{
				if (!bForRefresh)
				{
					LogProblem(SidecarPath, Note);
				}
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

			int32 NumTakes = 0, NumUnregistered = 0, NumFound = 0, NumCarried = 0, NumDiskAnim = 0, NumWaypointCarried = 0;
			TArray<FString> UnreadWaypointTakes;
			TArray<TObjectPtr<UTheatreShots>> NewShots;
			for (const FShotModel& Model : Models)
			{
				// This machine's uasset shot of the same name (compared below; its anim and waypoint takes are carried).
				const TObjectPtr<UTheatreShots>* OldShot = OldScene
					? OldScene->GetShots().FindByPredicate([&Model](const TObjectPtr<UTheatreShots>& S) { return S && S->ShotName.ToString() == Model.Name; })
					: nullptr;
				UTheatreShots* Shot = NewObject<UTheatreShots>(Outer,
					MakeUniqueObjectName(Outer, UTheatreShots::StaticClass(), FName(*(SeqName + TEXT("_") + Model.Name))), RF_Transactional);
				Shot->ShotName = FName(*Model.Name);
				Shot->ShotStartFrame = FFrameNumber(Model.ShotStartFrame);
				Shot->SetFrameCount(Model.FrameCount);	 // after ShotStartFrame: it sets EndFrame from it
				Shot->ShotPrims = Model.ShotPrims;
				Shot->ActiveCamera = Model.ActiveCamera.IsEmpty() ? DefaultCamera.Get(FString()) : Model.ActiveCamera;
				Shot->FoundOnDiskTakes = Model.FoundOnDisk;
				NumFound += Model.FoundOnDisk.Num();
				// The save half's base (TheatreSceneDataSave): the registry ids this shot holds now.
				for (const FTheatreSceneDataTake& Record : Model.Takes)
				{
					if (Record.bRegistered && Record.Id.IsValid())
					{
						Shot->SceneDataBaseTakeIds.Add(UuidText(Record.Id));
					}
				}

				for (const FTheatreSceneDataTake& Record : Model.Takes)
				{
					UClass* TakeClass = TakeClassFor(Record.Type);
					if (!TakeClass)
					{
						continue;
					}
					// The list follows the prim (doc 112: CameraTakes for a camera prim, whatever the take type); camera and
					// VCam takes only exist on cameras, so they stay there even when the prim is missing from the stage.
					const bool bCameraList = UTheatreStatics::IsCameraPrim(Record.Prim, &StageActor)
						|| Record.Type == ETheatreSceneDataTakeType::Camera || Record.Type == ETheatreSceneDataTakeType::VCam;
					// A waypoint take's path lives only in this machine's uasset (doc 115 section 17: never exported). Carry that
					// take (same file, else same prim + name) with the registry's identity, so it shows its path and the uasset
					// refresh after a save can never drop it (slice C2 save half, agent decision).
					const UTheatreWaypointTake* OldWaypoint = Record.Type == ETheatreSceneDataTakeType::Waypoint && OldShot
						? FindCarriedWaypoint(**OldShot, Record) : nullptr;
					UTheatreTakeBase* Take = nullptr;
					if (OldWaypoint)
					{
						Take = DuplicateObject<UTheatreWaypointTake>(OldWaypoint, Shot, MakeUniqueObjectName(Shot, UTheatreWaypointTake::StaticClass(), OldWaypoint->GetFName()));
						Take->ApplySceneDataIdentity(Record, Shot, bCameraList);
						++NumWaypointCarried;
					}
					else
					{
						Take = NewObject<UTheatreTakeBase>(Shot, TakeClass, MakeUniqueObjectName(Shot, TakeClass), RF_Transactional);
						Take->ApplySceneDataRecord(Record, Shot, bCameraList, FrameRate);
					}
					(bCameraList ? Shot->CameraTakes : Shot->ActorTakes).Add(Take);
					++NumTakes;
					NumUnregistered += Record.bRegistered ? 0 : 1;
					if (!Record.WaypointPayload.IsEmpty() && !OldWaypoint)
					{
						UnreadWaypointTakes.Add(FString::Printf(TEXT("%s/%s"), *Model.Name, *Record.Name));
						UE_LOG(LogTheatreSceneData, Warning, TEXT("[%s] waypoint take '%s' on %s: its waypoint path is stored in USD (payload version %d) but this build does not read it yet; the take plays its recording and shows no path."),
							*Model.Name, *Record.Name, *Record.Prim, Record.WaypointPayloadVersion);
					}
				}

				// Anim takes are not in the registry (doc 115 section 12): carry this machine's, unchanged...
				TArray<FString> CarriedAnimFiles;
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

			// Doc 112 section 3.4, per package: the differences in packages that warn (stamp-less ones; DifferencesToReport).
			const auto ReportedDifferences = [&]()
			{
				TArray<FShotSnapshot> Snapshots;
				TMap<FString, FString> ShotStamps;
				for (const UTheatreShots* OldShot : OldScene->GetShots())
				{
					if (OldShot)
					{
						Snapshots.Add(SnapshotOf(*OldShot));
						ShotStamps.Add(OldShot->ShotName.ToString(), OldShot->SourceSceneDataRevision);
					}
				}
				return DifferencesToReport(DiffShots(Models, Snapshots), OldScene->GetSourceSceneDataRevision(), ShotStamps, Data.SidecarRevision);
			};

			if (bForRefresh)
			{
				// 4.0.1, the upgrade's uasset refresh: report what the uasset holds that USD lacks (the caller then leaves the
				// uassets as they are); never a notice, a hold, a lock or the timeline's cache.
				if (OldScene)
				{
					for (const FDifference& Difference : ReportedDifferences())
					{
						if (Difference.bUassetOnly)
						{
							ForRefresh->UassetOnly.Add(Difference);
						}
					}
				}
				if (!MayBuiltSceneBeSaved(TheatreSceneFormat::ActiveVersion(), Data.bWritable))
				{
					return RefreshFails(TEXT("this Theatre setup does not save scene format 3"));
				}
				ForRefresh->Revision = Data.SidecarRevision;
				UE_LOG(LogTheatreSceneData, Log, TEXT("Built from %s (revision %s) for the uasset refresh: %d shot(s), %d take(s), %d anim take(s) and %d waypoint take(s) carried from %s."),
					*SidecarPath, *Data.SidecarRevision, Models.Num(), NumTakes, NumCarried, NumWaypointCarried, OldScene ? *AssetPackage : TEXT("(no uasset)"));
				return Scene;
			}

			// Doc 112 section 3.4, per package (slice C2 save half): a uasset stamped by a format-3 save - this revision or
			// another one - is never compared (AC7); a stamp-less one was written by an older Theatre and is compared. Its
			// differences hold the uasset refresh (never overwritten) until the user imports it.
			bool bHoldUassetRefresh = false;
			if (OldScene && !bBuildWithoutSidecar)
			{
				const TArray<FDifference> Differences = ReportedDifferences();
				if (Differences.Num() > 0)
				{
					TArray<FString> Shots;
					for (const FDifference& Difference : Differences)
					{
						UE_LOG(LogTheatreSceneData, Warning, TEXT("DIFFERS %s"), *Difference.ToString());
						Shots.AddUnique(Difference.Shot);
					}
					const bool bImported = ImportedDirs().Contains(DirKey);
					bHoldUassetRefresh = !bImported;
					UE_LOG(LogTheatreSceneData, Warning, TEXT("%d difference(s) between %s and this machine's older-Theatre uassets (%s): USD is shown, the uassets are untouched%s."),
						Differences.Num(), *FPaths::GetCleanFilename(SidecarPath), *AssetPackage,
						bImported ? TEXT("; imported this session, so the next save refreshes them from USD") : TEXT(" and are not refreshed by saves until imported"));
					if (!bImported)
					{
						FNoticeButton Import;
						Import.Label = LOCTEXT("Import", "Import from older Theatre");
						Import.Tooltip = LOCTEXT("ImportTip", "Add what this machine's older Theatre data has and USD lacks (takes, props, the active camera where none is stored). Nothing in USD is changed or removed. Backed up first.");
						const FString ImportMaster = MasterPath;
						Import.OnClicked = FSimpleDelegate::CreateLambda([ImportMaster]() { ImportOlderTheatreData(ImportMaster); });
						Post(FText::Format(LOCTEXT("Differs", "This scene's timeline comes from its USD scene data. This machine's older Theatre data differs in {0} place(s) (shots: {1}). USD is shown; nothing was changed or lost, and saves do not overwrite the older data until you import it.\nDetails: Output Log, LogTheatreSceneData."),
							FText::AsNumber(Differences.Num()), FText::FromString(JoinLimited(Shots, 6))),
							SNotificationItem::CS_Fail, /*bPersistent*/ true, {Import});
					}
				}
			}

			if (bBuildWithoutSidecar)
			{
				UE_LOG(LogTheatreSceneData, Error, TEXT("%s is scene format %d but %s is MISSING: the timeline is built from USD alone (derived shots, sublayered takes) and is not saved until the scene data is rebuilt."),
					*FPaths::GetCleanFilename(MasterPath), SequenceFormat, *FPaths::GetCleanFilename(SidecarPath));
				FNoticeButton Rebuild;
				Rebuild.Label = LOCTEXT("Rebuild", "Rebuild scene data");
				Rebuild.Tooltip = LOCTEXT("RebuildTip", "Build this scene's timeline data file from USD and this machine's older Theatre data. Shots with no older data are built from USD alone only after a second confirmation.");
				const FString RebuildMaster = MasterPath;
				Rebuild.OnClicked = FSimpleDelegate::CreateLambda([RebuildMaster]() { ImportOlderTheatreData(RebuildMaster); });
				Post(FText::Format(LOCTEXT("SidecarMissing", "This scene's timeline data file ({0}) is missing. The timeline is shown from USD alone and changes to it are not saved until the data is rebuilt."),
					FText::FromString(FPaths::GetCleanFilename(SidecarPath))), SNotificationItem::CS_Fail, /*bPersistent*/ true, {Rebuild});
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

			// Saving (slice C2 save half) needs format 3 as this session's format AND a theatre_py that writes it. Otherwise the
			// read half's guard stands: an edit must never land in the uasset only and be reverted on the next load.
			const bool bMaySave = MayBuiltSceneBeSaved(TheatreSceneFormat::ActiveVersion(), Data.bWritable);
			if (!bMaySave && !TheatreSceneFormat::IsStageReadOnly(&StageActor))
			{
				TheatreSceneFormat::LockReadOnly(StageActor,
					LOCTEXT("ReadOnlyNoSave", "its timeline comes from USD scene data (scene format 3), which this Theatre setup does not save (its Python writes an older format)."));
			}

			UE_LOG(LogTheatreSceneData, Log, TEXT("Timeline built from %s (revision %s, source %s, scene format %s%s): %d shot(s), %d take(s) (%d sublayered but not registered), %d anim take(s) carried from %s, %d DCC anim take(s) shown read-only from disk, %d waypoint take(s) carried, %d found on disk. %s."),
				*SidecarPath, *Data.SidecarRevision, *Data.SidecarSource,
				Data.SceneFormat.IsSet() ? *FString::FromInt(Data.SceneFormat.GetValue()) : TEXT("unknown"), bPreview ? TEXT(", preview") : TEXT(""),
				Models.Num(), NumTakes, NumUnregistered, NumCarried, OldScene ? *AssetPackage : TEXT("(no uasset)"), NumDiskAnim, NumWaypointCarried, NumFound,
				!bMaySave ? TEXT("READ-ONLY") : bBuildWithoutSidecar ? TEXT("NOT SAVED until rebuilt") : bHoldUassetRefresh ? TEXT("saves to USD; uasset refresh held") : TEXT("saves to USD"));

			Cache.Scene = Scene;
			Cache.SequenceDirKey = DirKey;
			Cache.Key = Key;
			Cache.SidecarPath = SidecarPath;
			Cache.bPreview = bPreview;
			Cache.Session = FSceneDataSession();
			Cache.Session.Scene = Scene;
			Cache.Session.MasterPath = MasterPath;
			Cache.Session.SequenceDir = SequenceDir;
			Cache.Session.SequenceName = SequenceName;
			Cache.Session.SidecarRevision = Data.SidecarRevision;
			Cache.Session.bSidecarMissing = bBuildWithoutSidecar;
			Cache.Session.bSaveAllowed = bMaySave && !bBuildWithoutSidecar;
			Cache.Session.SaveRefusedWhy = !bMaySave
				? LOCTEXT("RefusedReadOnly", "this scene's timeline is stored in USD (scene format 3) and this Theatre setup does not save it.")
				: LOCTEXT("RefusedMissing", "this scene's timeline data file is missing; use \"Rebuild scene data\" (Theatre.SceneData.Import) first.");
			Cache.Session.bUassetRefreshHeld = bHoldUassetRefresh;
			return Scene;
		}
	}

	UTheatreScene* LoadSceneFromUsd(AUsdStageActor& StageActor, const FString& SeqName, UTheatreScene* CurrentScene,
		bool bMayRebuild, TFunctionRef<FString()> DefaultActiveCamera)
	{
		return BuildScene(StageActor, SeqName, CurrentScene, bMayRebuild, DefaultActiveCamera, /*ForRefresh*/ nullptr);
	}

	UTheatreScene* BuildSceneForUassetRefresh(AUsdStageActor& StageActor, const FString& SeqName, TFunctionRef<FString()> DefaultActiveCamera,
		FString& OutRevision, TArray<FDifference>& OutUassetOnly, FString& OutError)
	{
		FRefreshBuild Build;
		UTheatreScene* Scene = BuildScene(StageActor, SeqName, /*CurrentScene*/ nullptr, /*bMayRebuild*/ true, DefaultActiveCamera, &Build);
		OutRevision = Build.Revision;
		OutUassetOnly = MoveTemp(Build.UassetOnly);
		OutError = Scene ? FString() : (Build.Error.IsEmpty() ? FString(TEXT("not built")) : Build.Error);
		return Scene;
	}

	FSceneDataSession* FindSceneDataSession(const UTheatreScene* Scene)
	{
		FLoaded& Cache = Loaded();
		return Scene && Cache.Scene.Get() == Scene && Cache.Session.Scene.Get() == Scene ? &Cache.Session : nullptr;
	}

	FSceneDataSession* FindSceneDataSessionForShot(const UTheatreShots* Shot)
	{
		FLoaded& Cache = Loaded();
		const UTheatreScene* Scene = Cache.Scene.Get();
		if (!Shot || !Scene || Cache.Session.Scene.Get() != Scene)
		{
			return nullptr;
		}
		return Scene->GetShots().ContainsByPredicate([Shot](const TObjectPtr<UTheatreShots>& S) { return S.Get() == Shot; }) ? &Cache.Session : nullptr;
	}

	void NoteSidecarWritten(const FString& Revision)
	{
		FLoaded& Cache = Loaded();
		Cache.Session.SidecarRevision = Revision;
		if (!Cache.SidecarPath.IsEmpty())
		{
			Cache.Key = MakeKey(Cache.SequenceDirKey, Cache.SidecarPath, Cache.Session.MasterPath, Cache.bPreview);
		}
	}

	void ForgetLoadedScene()
	{
		Loaded().Key.Reset();	 // the next load with no shot open rebuilds; object identity is kept until then
	}

	void NoteOlderDataImported(const FString& SequenceDir)
	{
		ImportedDirs().Add(PathKey(SequenceDir));
	}
}

#undef LOCTEXT_NAMESPACE
