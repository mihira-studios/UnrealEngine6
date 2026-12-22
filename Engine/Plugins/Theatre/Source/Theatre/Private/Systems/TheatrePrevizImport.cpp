// Copyright Mihira Visual Labs Pvt Ltd.

// Import previz (design doc 120 slice B2): a DCC previz pack -> the open scene's shots, cameras, environment and props.
//
//   Theatre.Previz.List                 the packs in {RootPath}/{MVL_PROJECT}/interim_packs, newest first
//   Theatre.Previz.Import <pack folder> import one (a bare pack name is looked up in that folder)
//   Theatre.Previz.ReimportAnim <pack>  a later export of the same scene: its ANIMATION as new takes (slice B4;
//                                       stagelib.import_previz_animation maps shots by their DCC frames). Slots the
//                                       stage lacks (vehicles skipped before B4, props added since) are placed (lead
//                                       2026-12-10); cameras, shots and existing placements are Theatre's and untouched
//
// Order, each step refusing before the next starts:
//   1. Checks (nothing written): Shot Design open on a scene with NO shots, no open shot, no unapplied scene edits, scene
//      format 3; the pack's manifest readable, its frame rate = the timeline's, every shot name a valid, free shot name.
//   2. assetlib.publish_previz_pack: the environment (tiles + assembly) and props into {RootPath}/{proj}/publish/
//      (never overwrites; same content is reused).
//   3. The timeline's own Add Shot for every shot, in pack order and length, applied ONCE (the catalog shots' path).
//   4. stagelib.place_previz_pack: environment + props + vehicles + cameras in master, one camera take per shot, the
//      shot's active camera, the slots' animation as takes (B4: moving props, vehicles' wheels / rotors); saves master.
// Not undoable (like creating shots from the catalog). Shots a later step could not finish stay, and the log says which.
//
// The timeline's Import Previz button (STheatreTimeline, scene view) lists the packs (ListPacks), asks, then calls
// RunAndNotify with the kind CanImportNow picked: a scene with no shots gets Import, one with shots ReimportAnimation.

#include "Systems/TheatrePrevizImport.h"
#include "Systems/TheatreShotsFromCatalog.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStageSettings.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "Usd/TheatreSceneDataLoad.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "USDStageActor.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "TheatrePrevizImport"

DEFINE_LOG_CATEGORY_STATIC(LogTheatrePrevizImport, Log, All);

namespace TheatrePrevizImport
{
	struct FPackShot
	{
		FString Name;
		int32 Frames = 0;
	};

	FString PacksDir()
	{
		const FString Root = GetDefault<UTheatreStageSettings>()->RootPath.Path;
		const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT"));
		return (Root.IsEmpty() || Proj.IsEmpty()) ? FString() : FPaths::Combine(Root, Proj, TEXT("interim_packs"));
	}

	static FString SceneRootPath()
	{
		if (!GEditor)
		{
			return FString();
		}
		for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
		{
			return It->RootLayer.FilePath;
		}
		return FString();
	}

	static FString LastLine(const FString& Error)
	{
		TArray<FString> Lines;
		Error.ParseIntoArrayLines(Lines, true);
		const FString Last = Lines.Num() ? Lines.Last().TrimStartAndEnd() : Error.TrimStartAndEnd();
		return Last.Len() > 400 ? Last.Left(400) + TEXT("...") : Last;
	}

	static void Notify(const FText& Message, SNotificationItem::ECompletionState State)
	{
		if (FSlateApplication::IsInitialized())
		{
			FNotificationInfo Info(Message);
			Info.ExpireDuration = State == SNotificationItem::CS_Fail ? 12.f : 8.f;
			Info.bUseLargeFont = false;
			if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(State);
			}
		}
	}

	/** Manifest -> shots + fps. False with OutError when the pack can't be read (the full validation is theatre_py's). */
	static bool ReadManifest(const FString& PackDir, TArray<FPackShot>& OutShots, double& OutFps, FString& OutError)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(PackDir, TEXT("manifest.json"))))
		{
			OutError = FString::Printf(TEXT("%s is not a previz pack (no manifest.json)."), *PackDir);
			return false;
		}
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			OutError = TEXT("manifest.json is not valid JSON.");
			return false;
		}
		const TSharedPtr<FJsonObject>* Time = nullptr;
		OutFps = (Root->TryGetObjectField(TEXT("time"), Time) && Time) ? (*Time)->GetNumberField(TEXT("fps")) : 0.0;
		const TArray<TSharedPtr<FJsonValue>>* Shots = nullptr;
		if (!Root->TryGetArrayField(TEXT("shots"), Shots) || !Shots || Shots->Num() == 0)
		{
			OutError = TEXT("the pack has no shots.");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& V : *Shots)
		{
			const TSharedPtr<FJsonObject> O = V->AsObject();
			if (!O.IsValid())
			{
				OutError = TEXT("a shot in manifest.json is not an object.");
				return false;
			}
			FPackShot S;
			S.Name = O->GetStringField(TEXT("name"));
			S.Frames = static_cast<int32>(O->GetNumberField(TEXT("end")) - O->GetNumberField(TEXT("start"))) + 1;
			OutShots.Add(S);
		}
		return true;
	}

	FPackInfo ReadPackInfo(const FString& InDir)
	{
		FPackInfo Info;
		Info.Dir = InDir;
		FPaths::NormalizeDirectoryName(Info.Dir);
		Info.Name = FPaths::GetCleanFilename(Info.Dir);
		FString Text;
		TSharedPtr<FJsonObject> Root;
		if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(Info.Dir, TEXT("manifest.json"))))
		{
			Info.Problem = TEXT("not a previz export (no manifest.json)");
			return Info;
		}
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			Info.Problem = TEXT("manifest.json is not valid JSON");
			return Info;
		}
		const TSharedPtr<FJsonObject>* Context = nullptr;
		if (Root->TryGetObjectField(TEXT("context"), Context) && Context)
		{
			(*Context)->TryGetStringField(TEXT("project"), Info.Project);
			(*Context)->TryGetStringField(TEXT("scope"), Info.Scope);
		}
		FString Created;
		if (Root->TryGetStringField(TEXT("created_utc"), Created))
		{
			FDateTime::ParseIso8601(*Created, Info.CreatedUtc);
		}
		const TSharedPtr<FJsonObject>* Time = nullptr;
		Info.Fps = (Root->TryGetObjectField(TEXT("time"), Time) && Time) ? (*Time)->GetNumberField(TEXT("fps")) : 0.0;
		const TArray<TSharedPtr<FJsonValue>>* Shots = nullptr;
		Info.NumShots = (Root->TryGetArrayField(TEXT("shots"), Shots) && Shots) ? Shots->Num() : 0;
		if (Info.NumShots == 0)
		{
			Info.Problem = TEXT("it has no shots");
		}
		return Info;
	}

	TArray<FPackInfo> ListPacks()
	{
		TArray<FPackInfo> Out;
		const FString Dir = PacksDir();
		if (Dir.IsEmpty())
		{
			return Out;
		}
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *FPaths::Combine(Dir, TEXT("*")), false, true);
		for (const FString& N : Names)
		{
			if (!N.StartsWith(TEXT(".")))
			{
				Out.Add(ReadPackInfo(FPaths::Combine(Dir, N)));
			}
		}
		// Newest first: the manifest's time, else the folder name (<proj>_<scope>_<UTC> sorts by time).
		Out.Sort([](const FPackInfo& A, const FPackInfo& B)
		{
			return A.CreatedUtc != B.CreatedUtc ? A.CreatedUtc > B.CreatedUtc : A.Name > B.Name;
		});
		return Out;
	}

	FString OpenSceneName()
	{
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreScene* Scene = Timeline ? Timeline->GetScene() : nullptr;
		return Scene ? Scene->GetSceneName().ToString() : FString();
	}

	bool CanImportNow(EImportKind& OutKind, FText& OutReason)
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreScene* Scene = Timeline ? Timeline->GetScene() : nullptr;
		if (!Scene || SceneRootPath().IsEmpty())
		{
			OutReason = LOCTEXT("NoScene", "Open a scene in Shot Design first.");
			return false;
		}
		if (Timeline->GetCurrentShot())
		{
			OutReason = LOCTEXT("ShotOpen", "Leave the shot first: previz comes into the whole scene.");
			return false;
		}
		if (Timeline->HasSceneDraft())
		{
			OutReason = LOCTEXT("Draft", "The scene has unapplied edits: apply or discard them first.");
			return false;
		}
		if (!TheatreSceneData::FindSceneDataSession(Scene))
		{
			OutReason = LOCTEXT("Format", "This scene is from an older Theatre: upgrade it first (it offers when the scene opens).");
			return false;
		}
		if (GetDefault<UTheatreStageSettings>()->RootPath.Path.IsEmpty())
		{
			OutReason = LOCTEXT("Root", "Project Settings > Theatre > Root Path is not set.");
			return false;
		}
		OutKind = Scene->GetShots().Num() == 0 ? EImportKind::Full : EImportKind::Animation;
		return true;
	}

	static int64 FolderBytes(const FString& Dir)
	{
		int64 Bytes = 0;
		IFileManager::Get().IterateDirectoryStatRecursively(*Dir, [&Bytes](const TCHAR*, const FFileStatData& Stat)
		{
			if (!Stat.bIsDirectory)
			{
				Bytes += Stat.FileSize;
			}
			return true;
		});
		return Bytes;
	}

	FPrunePlan PlanPrune(int32 KeepPerScene)
	{
		FPrunePlan Plan;
		TMap<FString, int32> Seen;	// scene -> exports already kept (ListPacks is newest first)
		for (const FPackInfo& P : ListPacks())
		{
			if (!P.Problem.IsEmpty() || P.CreatedUtc == FDateTime::MinValue())
			{
				continue;
			}
			int32& N = Seen.FindOrAdd(P.Project + TEXT("/") + P.Scope);
			if (++N > FMath::Max(KeepPerScene, 1))
			{
				Plan.Remove.Add(P);
				Plan.Bytes += FolderBytes(P.Dir);
			}
		}
		return Plan;
	}

	int32 Prune(const FPrunePlan& Plan, FString& OutReport)
	{
		const FString Root = PacksDir();
		int32 Done = 0;
		TArray<FString> Failed;
		for (const FPackInfo& P : Plan.Remove)
		{
			// Only ever a direct child of the exports folder (never a path from elsewhere).
			if (Root.IsEmpty() || !FPaths::IsSamePath(FPaths::GetPath(P.Dir), Root))
			{
				Failed.Add(P.Name + TEXT(" (not in the exports folder)"));
				continue;
			}
			if (IFileManager::Get().DeleteDirectory(*P.Dir, false, true))
			{
				++Done;
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("Deleted old previz export %s"), *P.Dir);
			}
			else
			{
				Failed.Add(P.Name);
			}
		}
		OutReport = FString::Printf(TEXT("deleted %d old export(s), %.1f GB freed%s%s"), Done, Plan.Bytes / 1073741824.0,
			Failed.Num() ? TEXT("; could not delete: ") : TEXT(""), *FString::Join(Failed, TEXT(", ")));
		return Done;
	}

	static FString ResolvePack(const FString& Arg)
	{
		FString P = Arg.TrimStartAndEnd().TrimQuotes();
		if (FPaths::IsRelative(P) && !PacksDir().IsEmpty())
		{
			P = FPaths::Combine(PacksDir(), P);
		}
		FPaths::NormalizeDirectoryName(P);
		return P;
	}

	bool Import(const FString& PackArg, FString& OutReport)
	{
		auto Refuse = [&OutReport](const FString& Why)
		{
			OutReport = Why;
			return false;
		};
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreScene* Scene = Timeline ? Timeline->GetScene() : nullptr;
		const FString StagePath = SceneRootPath();
		if (!Scene || StagePath.IsEmpty())
		{
			return Refuse(TEXT("no scene is open (enter Shot Design first). Nothing was imported."));
		}
		if (Timeline->GetCurrentShot())
		{
			return Refuse(TEXT("a shot is open; leave it first. Nothing was imported."));
		}
		if (Timeline->HasSceneDraft())
		{
			return Refuse(TEXT("the scene has unapplied edits; apply or discard them first. Nothing was imported."));
		}
		if (Scene->GetShots().Num() > 0)
		{
			return Refuse(FString::Printf(TEXT("the scene already has %d shot(s); Import previz builds a scene with none "
				"(for a later export's animation use Theatre.Previz.ReimportAnim). Nothing was imported."), Scene->GetShots().Num()));
		}
		if (!TheatreSceneData::FindSceneDataSession(Scene))
		{
			return Refuse(TEXT("this scene's timeline is not stored in USD (scene format 3); upgrade it first. Nothing was imported."));
		}
		const FString ProjRoot = GetDefault<UTheatreStageSettings>()->RootPath.Path;
		if (ProjRoot.IsEmpty())
		{
			return Refuse(TEXT("Project Settings > Theatre > Root Path is not set. Nothing was imported."));
		}

		const FString PackDir = ResolvePack(PackArg);
		TArray<FPackShot> Shots;
		double Fps = 0.0;
		FString Error;
		if (!ReadManifest(PackDir, Shots, Fps, Error))
		{
			return Refuse(Error + TEXT(" Nothing was imported."));
		}
		if (FMath::Abs(Fps - Timeline->GetTargetFrameRate()) > 1e-3)
		{
			return Refuse(FString::Printf(TEXT("the pack runs at %.3f fps, this scene at %.3f. Nothing was imported."), Fps,
				Timeline->GetTargetFrameRate()));
		}
		for (const FPackShot& S : Shots)
		{
			FText Problem = UTheatreTimeline::GetShotNameFormatProblem(S.Name);
			if (Problem.IsEmpty())
			{
				Problem = Timeline->GetShotNameTakenReason(S.Name);
			}
			if (!Problem.IsEmpty() || S.Frames < 2)
			{
				return Refuse(FString::Printf(TEXT("shot %s: %s Nothing was imported."), *S.Name,
					Problem.IsEmpty() ? TEXT("fewer than 2 frames.") : *Problem.ToString()));
			}
		}

		// 2. publish
		const TSharedRef<FJsonObject> PubArgs = MakeShared<FJsonObject>();
		PubArgs->SetStringField(TEXT("pack_dir"), PackDir);
		PubArgs->SetStringField(TEXT("proj_root"), ProjRoot);
		FString PubJson;
		if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("assetlib.publish_previz_pack"), PubArgs, PubJson, Error))
		{
			return Refuse(FString::Printf(TEXT("publishing failed: %s Nothing was imported."), *LastLine(Error)));
		}
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("Import previz: published %s"), *PubJson);

		// 3. shots, the timeline's own Add Shot, one apply
		const FString DefaultCamera = Timeline->GetDefaultActiveCamera();
		for (const FPackShot& S : Shots)
		{
			FText AddError;
			UTheatreShots* Shot = Timeline->DraftAddShot(FName(*S.Name),
				TheatreShotsFromCatalog::DraftSecondsForFrames(S.Frames, Timeline->GetTargetFrameRate()), &AddError, &DefaultCamera);
			if (!Shot || Shot->GetFrameCount() != S.Frames)
			{
				Timeline->DiscardSceneDraft();
				return Refuse(FString::Printf(TEXT("shot %s could not be added (%s). The assets are published; no shot was created."),
					*S.Name, Shot ? *FString::Printf(TEXT("%d frames, wanted %d"), Shot->GetFrameCount(), S.Frames) : *AddError.ToString()));
			}
		}
		FText ApplyError;
		if (!Timeline->ApplySceneDraft(&ApplyError))
		{
			if (Timeline->HasSceneDraft())
			{
				Timeline->DiscardSceneDraft();
				return Refuse(FString::Printf(TEXT("creating the shots failed: %s The assets are published; no shot was created."),
					*ApplyError.ToString()));
			}
			UE_LOG(LogTheatrePrevizImport, Warning, TEXT("Import previz: shots created with problems: %s"), *ApplyError.ToString());
		}

		// 4. place + camera takes
		const TSharedRef<FJsonObject> PlaceArgs = MakeShared<FJsonObject>();
		PlaceArgs->SetStringField(TEXT("stage_path"), StagePath);
		PlaceArgs->SetStringField(TEXT("pack_dir"), PackDir);
		PlaceArgs->SetStringField(TEXT("proj_root"), ProjRoot);
		FString PlaceJson;
		if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("stagelib.place_previz_pack"), PlaceArgs, PlaceJson, Error))
		{
			return Refuse(FString::Printf(TEXT("placing failed: %s The %d shots exist; run Theatre.Previz.Import again after fixing "
				"it to finish (already placed items are kept)."), *LastLine(Error), Shots.Num()));
		}
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("Import previz: placed %s"), *PlaceJson);

		TSharedPtr<FJsonObject> Placed;
		int32 NumProps = 0, NumCams = 0, NumSkipped = 0, NumAnim = 0;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlaceJson), Placed) && Placed.IsValid())
		{
			NumProps = Placed->GetArrayField(TEXT("props")).Num();
			NumCams = Placed->GetArrayField(TEXT("cameras")).Num();
			const TArray<TSharedPtr<FJsonValue>>* Anim = nullptr;
			NumAnim = (Placed->TryGetArrayField(TEXT("animation"), Anim) && Anim) ? Anim->Num() : 0;
			for (const TSharedPtr<FJsonValue>& V : Placed->GetArrayField(TEXT("skipped")))
			{
				const TSharedPtr<FJsonObject> O = V->AsObject();
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("  not imported yet: %s - %s"), *O->GetStringField(TEXT("path")),
					*O->GetStringField(TEXT("reason")));
				++NumSkipped;
			}
		}
		OutReport = FString::Printf(TEXT("imported %d shots, %d cameras, %d props (%d animation takes) and the environment from %s; "
			"%d item(s) not imported yet (listed in the log)."), Shots.Num(), NumCams, NumProps, NumAnim,
			*FPaths::GetCleanFilename(PackDir), NumSkipped);
		return true;
	}

	/** Re-import: the pack's animation as new takes in the already-imported scene (stagelib.import_previz_animation). */
	bool ListMissingSlots(const FString& PackArg, TArray<FString>& OutSlots, FString& OutError)
	{
		const FString StagePath = SceneRootPath();
		if (StagePath.IsEmpty())
		{
			OutError = TEXT("no scene is open");
			return false;
		}
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("stage_path"), StagePath);
		Args->SetStringField(TEXT("pack_dir"), ResolvePack(PackArg));
		FString Json;
		if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("stagelib.list_previz_missing_slots"), Args, Json, OutError))
		{
			OutError = LastLine(OutError);
			return false;
		}
		TSharedPtr<FJsonObject> R;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), R) || !R.IsValid())
		{
			OutError = TEXT("unreadable answer from list_previz_missing_slots");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& V : R->GetArrayField(TEXT("missing")))
		{
			OutSlots.Add(V->AsObject()->GetStringField(TEXT("slot")));
		}
		return true;
	}

	bool ReimportAnimation(const FString& PackArg, FString& OutReport, bool bMissingOnly)
	{
		auto Refuse = [&OutReport](const FString& Why)
		{
			OutReport = Why;
			return false;
		};
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreScene* Scene = Timeline ? Timeline->GetScene() : nullptr;
		const FString StagePath = SceneRootPath();
		if (!Scene || StagePath.IsEmpty())
		{
			return Refuse(TEXT("no scene is open (enter Shot Design first). Nothing was imported."));
		}
		if (Timeline->GetCurrentShot())
		{
			return Refuse(TEXT("a shot is open; leave it first. Nothing was imported."));
		}
		if (Timeline->HasSceneDraft())
		{
			return Refuse(TEXT("the scene has unapplied edits; apply or discard them first. Nothing was imported."));
		}
		if (!TheatreSceneData::FindSceneDataSession(Scene))
		{
			return Refuse(TEXT("this scene's timeline is not stored in USD (scene format 3); upgrade it first. Nothing was imported."));
		}
		const FString PackDir = ResolvePack(PackArg);
		TArray<FPackShot> Shots;
		double Fps = 0.0;
		FString Error;
		if (!ReadManifest(PackDir, Shots, Fps, Error))
		{
			return Refuse(Error + TEXT(" Nothing was imported."));
		}
		if (FMath::Abs(Fps - Timeline->GetTargetFrameRate()) > 1e-3)
		{
			return Refuse(FString::Printf(TEXT("the pack runs at %.3f fps, this scene at %.3f. Nothing was imported."), Fps,
				Timeline->GetTargetFrameRate()));
		}
		const FString ProjRoot = GetDefault<UTheatreStageSettings>()->RootPath.Path;
		if (ProjRoot.IsEmpty())
		{
			return Refuse(TEXT("Project Settings > Theatre > Root Path is not set. Nothing was imported."));
		}
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("stage_path"), StagePath);
		Args->SetStringField(TEXT("pack_dir"), PackDir);
		Args->SetStringField(TEXT("proj_root"), ProjRoot);
		Args->SetBoolField(TEXT("missing_only"), bMissingOnly);
		FString Json;
		if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("stagelib.import_previz_animation"), Args, Json, Error))
		{
			return Refuse(FString::Printf(TEXT("re-import failed: %s Takes already written stay (each is a new version)."),
				*LastLine(Error)));
		}
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("Re-import previz animation: %s"), *Json);
		TSharedPtr<FJsonObject> R;
		int32 NumTakes = 0, NumNotes = 0, NumPlaced = 0;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), R) && R.IsValid())
		{
			NumTakes = R->GetArrayField(TEXT("animation")).Num();
			for (const TSharedPtr<FJsonValue>& V : R->GetArrayField(TEXT("placed")))
			{
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("  placed %s (it was not on the stage)"), *V->AsString());
				++NumPlaced;
			}
			for (const TSharedPtr<FJsonValue>& V : R->GetArrayField(TEXT("not_placed")))
			{
				const TSharedPtr<FJsonObject> O = V->AsObject();
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("  %s not added: %s"), *O->GetStringField(TEXT("item")),
					*O->GetStringField(TEXT("reason")));
				++NumNotes;
			}
			for (const TSharedPtr<FJsonValue>& V : R->GetArrayField(TEXT("unmapped_shots")))
			{
				const TSharedPtr<FJsonObject> O = V->AsObject();
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("  shot %s not mapped: %s"), *O->GetStringField(TEXT("shot")),
					*O->GetStringField(TEXT("reason")));
				++NumNotes;
			}
			for (const TSharedPtr<FJsonValue>& V : R->GetArrayField(TEXT("short_shots")))
			{
				const TSharedPtr<FJsonObject> O = V->AsObject();
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("  shot %s is %d frame(s) longer than the pack's: the takes hold their last frame"),
					*O->GetStringField(TEXT("shot")), static_cast<int32>(O->GetNumberField(TEXT("frames_past_pack"))));
				++NumNotes;
			}
			for (const TSharedPtr<FJsonValue>& V : R->GetArrayField(TEXT("rig_changed")))
			{
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("  %s: its rig changed in the DCC; its joint takes were skipped"), *V->AsString());
				++NumNotes;
			}
		}
		OutReport = FString::Printf(TEXT("%d new animation take(s), %d slot(s) placed from %s; %d note(s) in the log."), NumTakes,
			NumPlaced, *FPaths::GetCleanFilename(PackDir), NumNotes);
		return true;
	}

	bool RunAndNotify(EImportKind Kind, const FString& PackArg, bool bMissingOnly)
	{
		const bool bFull = Kind == EImportKind::Full;
		FString Report;
		bool bOk = false;
		{
			// Blocking (Python publish + placement): a progress dialog instead of a frozen window. Not cancellable.
			FScopedSlowTask Task(1.f, bFull ? LOCTEXT("Importing", "Importing previz: publishing, creating shots, placing...")
				: LOCTEXT("Reimporting", "Bringing in the previz animation as new takes..."));
			Task.MakeDialog(false);
			Task.EnterProgressFrame(1.f);
			bOk = bFull ? Import(PackArg, Report) : ReimportAnimation(PackArg, Report, bMissingOnly);
		}
		const TCHAR* What = bFull ? TEXT("Import previz") : bMissingOnly ? TEXT("Previz: what the scene lacks") : TEXT("Previz animation");
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("%s: %s%s"), What, bOk ? TEXT("") : TEXT("REFUSED - "), *Report);
		Notify(FText::FromString(FString::Printf(TEXT("%s%s: %s"), What, bOk ? TEXT("") : TEXT(" refused"), *Report)),
			bOk ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		return bOk;
	}
}

static FAutoConsoleCommand GTheatrePrevizReimportAnimCmd(
	TEXT("Theatre.Previz.ReimportAnim"),
	TEXT("Theatre.Previz.ReimportAnim <pack folder or name> [missing] - (missing: only what the scene lacks) bring a later DCC export's animation into the already imported scene "
		 "as new takes (doc 120 B4), placing slots the stage lacks. Cameras, shots and existing placements are not touched. "
		 "Shot Design, no shot open."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		using namespace TheatrePrevizImport;
		if (Args.Num() == 0)
		{
			UE_LOG(LogTheatrePrevizImport, Warning, TEXT("Theatre.Previz.ReimportAnim: give the pack folder (Theatre.Previz.List shows them)."));
			return;
		}
		TArray<FString> Parts = Args;
		const bool bMissing = Parts.Remove(TEXT("missing")) > 0;
		RunAndNotify(EImportKind::Animation, FString::Join(Parts, TEXT(" ")), bMissing);
	}));

static FAutoConsoleCommand GTheatrePrevizImportCmd(
	TEXT("Theatre.Previz.Import"),
	TEXT("Theatre.Previz.Import <pack folder or name> - import a DCC previz pack (doc 120): publishes its environment and props, "
		 "creates its shots, places everything and imports each shot's camera. Shot Design, on a scene with no shots."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		using namespace TheatrePrevizImport;
		if (Args.Num() == 0)
		{
			UE_LOG(LogTheatrePrevizImport, Warning, TEXT("Theatre.Previz.Import: give the pack folder (Theatre.Previz.List shows them)."));
			return;
		}
		RunAndNotify(EImportKind::Full, FString::Join(Args, TEXT(" ")));
	}));

static FAutoConsoleCommand GTheatrePrevizPruneCmd(
	TEXT("Theatre.Previz.Prune"),
	TEXT("Theatre.Previz.Prune [keep N] [apply] - list (or with apply, delete) the previz exports beyond each scene's newest N "
		 "(default 2). Exports are regenerable from the .blend."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		using namespace TheatrePrevizImport;
		int32 Keep = 2;
		bool bApply = false;
		for (int32 i = 0; i < Args.Num(); ++i)
		{
			if (Args[i] == TEXT("apply"))
			{
				bApply = true;
			}
			else if (Args[i] == TEXT("keep") && i + 1 < Args.Num())
			{
				Keep = FCString::Atoi(*Args[++i]);
			}
		}
		const FPrunePlan Plan = PlanPrune(Keep);
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("Theatre.Previz.Prune: %d export(s) beyond each scene's newest %d, %.1f GB%s"),
			Plan.Remove.Num(), Keep, Plan.Bytes / 1073741824.0, bApply ? TEXT("") : TEXT(" (add 'apply' to delete)"));
		for (const FPackInfo& P : Plan.Remove)
		{
			UE_LOG(LogTheatrePrevizImport, Display, TEXT("  %s"), *P.Name);
		}
		if (bApply && Plan.Remove.Num())
		{
			FString Report;
			Prune(Plan, Report);
			UE_LOG(LogTheatrePrevizImport, Display, TEXT("Theatre.Previz.Prune: %s"), *Report);
		}
	}));

static FAutoConsoleCommand GTheatrePrevizListCmd(
	TEXT("Theatre.Previz.List"),
	TEXT("List the previz packs in {Root Path}/{project}/interim_packs, newest first."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const FString Dir = TheatrePrevizImport::PacksDir();
		if (Dir.IsEmpty())
		{
			UE_LOG(LogTheatrePrevizImport, Warning, TEXT("Theatre.Previz.List: Root Path or MVL_PROJECT is not set."));
			return;
		}
		const TArray<TheatrePrevizImport::FPackInfo> Packs = TheatrePrevizImport::ListPacks();
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("Theatre.Previz.List: %d pack(s) in %s"), Packs.Num(), *Dir);
		for (const TheatrePrevizImport::FPackInfo& P : Packs)
		{
			UE_LOG(LogTheatrePrevizImport, Display, TEXT("  %s  (%s, %d shots%s%s)"), *P.Name, *P.Scope, P.NumShots,
				P.Problem.IsEmpty() ? TEXT("") : TEXT("; "), *P.Problem);
		}
	}));

#undef LOCTEXT_NAMESPACE
