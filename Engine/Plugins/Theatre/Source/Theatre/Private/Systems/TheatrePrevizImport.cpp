// Copyright Mihira Visual Labs Pvt Ltd.

// Import previz (design doc 120 slice B2): a DCC previz pack -> the open scene's shots, cameras, environment and props.
//
//   Theatre.Previz.List                 the packs in {RootPath}/{MVL_PROJECT}/interim_packs, newest first
//   Theatre.Previz.Import <pack folder> import one (a bare pack name is looked up in that folder)
//
// Order, each step refusing before the next starts:
//   1. Checks (nothing written): Shot Design open on a scene with NO shots, no open shot, no unapplied scene edits, scene
//      format 3; the pack's manifest readable, its frame rate = the timeline's, every shot name a valid, free shot name.
//   2. assetlib.publish_previz_pack: the environment (tiles + assembly) and props into {RootPath}/{proj}/publish/
//      (never overwrites; same content is reused).
//   3. The timeline's own Add Shot for every shot, in pack order and length, applied ONCE (the catalog shots' path).
//   4. stagelib.place_previz_pack: environment + props + cameras in master, one camera take per shot, the shot's active
//      camera; saves master.
// Not undoable (like creating shots from the catalog). Shots a later step could not finish stay, and the log says which.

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

	static FString PacksDir()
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

	static bool Import(const FString& PackArg, FString& OutReport)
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
				"(re-import is not built yet). Nothing was imported."), Scene->GetShots().Num()));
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
		int32 NumProps = 0, NumCams = 0, NumSkipped = 0;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlaceJson), Placed) && Placed.IsValid())
		{
			NumProps = Placed->GetArrayField(TEXT("props")).Num();
			NumCams = Placed->GetArrayField(TEXT("cameras")).Num();
			for (const TSharedPtr<FJsonValue>& V : Placed->GetArrayField(TEXT("skipped")))
			{
				const TSharedPtr<FJsonObject> O = V->AsObject();
				UE_LOG(LogTheatrePrevizImport, Display, TEXT("  not imported yet: %s - %s"), *O->GetStringField(TEXT("path")),
					*O->GetStringField(TEXT("reason")));
				++NumSkipped;
			}
		}
		OutReport = FString::Printf(TEXT("imported %d shots, %d cameras, %d props and the environment from %s; %d item(s) not imported "
			"yet (listed in the log)."), Shots.Num(), NumCams, NumProps, *FPaths::GetCleanFilename(PackDir), NumSkipped);
		return true;
	}
}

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
		FString Report;
		const bool bOk = Import(FString::Join(Args, TEXT(" ")), Report);
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("Theatre.Previz.Import: %s%s"), bOk ? TEXT("") : TEXT("REFUSED - "), *Report);
		Notify(FText::FromString((bOk ? TEXT("Import previz: ") : TEXT("Import previz refused: ")) + Report),
			bOk ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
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
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *FPaths::Combine(Dir, TEXT("*")), false, true);
		Names.RemoveAll([](const FString& N) { return N.StartsWith(TEXT(".")); });
		Names.Sort([](const FString& A, const FString& B) { return A > B; });  // <proj>_<scope>_<UTC>: newest first
		UE_LOG(LogTheatrePrevizImport, Display, TEXT("Theatre.Previz.List: %d pack(s) in %s"), Names.Num(), *Dir);
		for (const FString& N : Names)
		{
			UE_LOG(LogTheatrePrevizImport, Display, TEXT("  %s"), *N);
		}
	}));

#undef LOCTEXT_NAMESPACE
