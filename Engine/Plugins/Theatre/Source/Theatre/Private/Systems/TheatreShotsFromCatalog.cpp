// Copyright Mihira Visual Labs Pvt Ltd.

#include "Systems/TheatreShotsFromCatalog.h"

#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "TheatreStatics.h"
#include "Usd/TheatreSceneDataLoad.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"
#include "CoreGlobals.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "USDStageActor.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreShotsFromCatalog, Log, All);

#define LOCTEXT_NAMESPACE "TheatreShotsFromCatalog"

namespace TheatreShotsFromCatalog
{
	// --- pure ----------------------------------------------------------------------------------------------------------

	double FPlan::TotalSeconds() const
	{
		int64 Frames = 0;
		for (const FPlannedShot& Shot : Shots)
		{
			Frames += Shot.Frames;
		}
		return Fps > 0.0 ? static_cast<double>(Frames) / Fps : 0.0;
	}

	bool ParsePlan(const FString& Json, FPlan& Out, FString& OutError)
	{
		Out = FPlan();
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			OutError = TEXT("the plan is not a JSON object");
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Shots = nullptr;
		if (!Root->TryGetArrayField(TEXT("shots"), Shots) || !Shots)
		{
			OutError = TEXT("the plan has no \"shots\" list");
			return false;
		}
		const TSharedPtr<FJsonObject>* Sequence = nullptr;
		if (Root->TryGetObjectField(TEXT("sequence"), Sequence) && Sequence && Sequence->IsValid())
		{
			(*Sequence)->TryGetStringField(TEXT("id"), Out.SequenceId);	 // null / missing = empty
			(*Sequence)->TryGetStringField(TEXT("location"), Out.Location);
		}
		double Fps = 0.0;
		if (Root->TryGetNumberField(TEXT("fps"), Fps) && Fps > 0.0)
		{
			Out.Fps = Fps;
		}

		TSet<FString> Names, Uuids;
		for (int32 Index = 0; Index < Shots->Num(); ++Index)
		{
			const TSharedPtr<FJsonObject>* ShotObj = nullptr;
			if (!(*Shots)[Index].IsValid() || !(*Shots)[Index]->TryGetObject(ShotObj) || !ShotObj || !ShotObj->IsValid())
			{
				OutError = FString::Printf(TEXT("shots[%d] is not an object"), Index);
				return false;
			}
			const FJsonObject& Obj = **ShotObj;
			FPlannedShot Shot;
			if (!Obj.TryGetStringField(TEXT("name"), Shot.Name) || Shot.Name.IsEmpty())
			{
				OutError = FString::Printf(TEXT("shots[%d] has no name"), Index);
				return false;
			}
			const FText NameProblem = UTheatreTimeline::GetShotNameFormatProblem(Shot.Name);
			if (!NameProblem.IsEmpty())
			{
				OutError = FString::Printf(TEXT("shots[%d] name \"%s\" is not a shot name (%s)"), Index, *Shot.Name, *NameProblem.ToString());
				return false;
			}
			// Shot folders are case-insensitive on Windows: two names differing only in case are one folder.
			bool bNameTwice = false;
			Names.Add(Shot.Name.ToLower(), &bNameTwice);
			if (bNameTwice)
			{
				OutError = FString::Printf(TEXT("the shot name %s is planned twice"), *Shot.Name);
				return false;
			}

			FString Uuid;
			FGuid Parsed;
			if (!Obj.TryGetStringField(TEXT("uuid"), Uuid) || !FGuid::ParseExact(Uuid, EGuidFormats::DigitsWithHyphens, Parsed))
			{
				OutError = FString::Printf(TEXT("%s has no catalog uuid (got \"%s\")"), *Shot.Name, *Uuid);
				return false;
			}
			Shot.Uuid = Uuid.ToLower();
			bool bUuidTwice = false;
			Uuids.Add(Shot.Uuid, &bUuidTwice);
			if (bUuidTwice)
			{
				OutError = FString::Printf(TEXT("the catalog shot %s is planned twice"), *Shot.Uuid);
				return false;
			}

			double Frames = 0.0;
			if (!Obj.TryGetNumberField(TEXT("frames"), Frames) || Frames != FMath::RoundToDouble(Frames) || Frames > MAX_int32)
			{
				OutError = FString::Printf(TEXT("%s has no whole number of frames"), *Shot.Name);
				return false;
			}
			Shot.Frames = static_cast<int32>(Frames);
			// Refused, never stretched: a shot needs 2 frames (DraftAddShot would silently make it 2).
			if (Shot.Frames < 2)
			{
				OutError = FString::Printf(TEXT("%s is planned %d frame(s) long; a shot needs at least 2"), *Shot.Name, Shot.Frames);
				return false;
			}
			Obj.TryGetNumberField(TEXT("seconds"), Shot.Seconds);
			Obj.TryGetStringField(TEXT("seconds_source"), Shot.SecondsSource);
			Out.Shots.Add(MoveTemp(Shot));
		}
		return true;
	}

	bool ParsePollText(const FString& Json, FPollResult& Out, FString& OutError)
	{
		Out = FPollResult();
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
		{
			OutError = TEXT("the poll answer is not a JSON object");
			return false;
		}
		FString State;
		if (!Root->TryGetStringField(TEXT("state"), State))
		{
			OutError = TEXT("the poll answer has no state");
			return false;
		}
		if (State == TEXT("idle")) { Out.State = EPollState::Idle; }
		else if (State == TEXT("running")) { Out.State = EPollState::Running; }
		else if (State == TEXT("done")) { Out.State = EPollState::Done; }
		else if (State == TEXT("error")) { Out.State = EPollState::Error; }
		else
		{
			OutError = FString::Printf(TEXT("the poll answer has an unknown state \"%s\""), *State);
			return false;
		}
		Root->TryGetNumberField(TEXT("seconds"), Out.Seconds);
		Root->TryGetStringField(TEXT("error"), Out.Error);	 // null / missing = empty
		if (Out.State == EPollState::Done)
		{
			const TSharedPtr<FJsonObject>* PlanObj = nullptr;
			if (!Root->TryGetObjectField(TEXT("plan"), PlanObj) || !PlanObj || !PlanObj->IsValid())
			{
				OutError = TEXT("the poll answer is done without a plan");
				return false;
			}
			// ParsePlan is the one reader of a plan (all its refusals apply): hand it the plan object as text.
			FString PlanJson;
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&PlanJson);
			if (!FJsonSerializer::Serialize(PlanObj->ToSharedRef(), Writer))
			{
				OutError = TEXT("the plan could not be re-read");
				return false;
			}
			if (!ParsePlan(PlanJson, Out.Plan, OutError))
			{
				return false;
			}
		}
		return true;
	}

	float DraftSecondsForFrames(int32 Frames, float Fps)
	{
		const float Rate = Fps > 0.f ? Fps : 24.f;
		return static_cast<float>(Frames - 1) / Rate;
	}

	int32 DraftFramesForSeconds(float Seconds, float Fps)
	{
		// UTheatreTimeline::DraftAddShot's own rule, word for word.
		return FMath::Max(2, FMath::RoundToInt(Seconds * Fps) + 1);
	}

	FText PromptText(const FPlan& Plan)
	{
		const double Seconds = Plan.TotalSeconds();
		FNumberFormattingOptions Options;
		Options.SetMaximumFractionalDigits(Seconds < 10.0 ? 1 : 0);
		Options.SetUseGrouping(false);
		return FText::Format(LOCTEXT("Prompt", "The script has {0} {0}|plural(one=shot,other=shots) for this scene (about {1} s). Create them?"),
			FText::AsNumber(Plan.Shots.Num()), FText::AsNumber(Seconds, &Options));
	}

	FString SceneKey(const FString& SceneRootPath)
	{
		FString Dir = FPaths::GetPath(SceneRootPath);
		FPaths::NormalizeFilename(Dir);
		FPaths::RemoveDuplicateSlashes(Dir);
		return Dir.ToLower();
	}

	// --- editor side ---------------------------------------------------------------------------------------------------

	namespace
	{
		TSet<FString>& OfferedScenes()
		{
			static TSet<FString> Offered;
			return Offered;
		}

		/** The last non-empty line of a Python error (the exception itself, not the traceback), at most 300 characters. */
		FString ShortError(const FString& Error)
		{
			TArray<FString> Lines;
			Error.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
			FString Last = Lines.Num() > 0 ? Lines.Last().TrimStartAndEnd() : Error.TrimStartAndEnd();
			return Last.Len() > 300 ? Last.Left(300) + TEXT("...") : Last;
		}

		void Notify(const FText& Message, SNotificationItem::ECompletionState State, float Seconds)
		{
			if (!FSlateApplication::IsInitialized())
			{
				return;
			}
			FNotificationInfo Info(Message);
			Info.ExpireDuration = Seconds;
			Info.bUseSuccessFailIcons = true;
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(State);
			}
		}

		/** The editor world's USD stage root layer (as FTheatreEditorModule::BuildModeSwitch finds it); empty if none. */
		FString CurrentSceneRootPath()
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

		UTheatreTimeline* GetTimeline()
		{
			return GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		}

		FString ShotRange(const FPlan& Plan)
		{
			if (Plan.Shots.Num() == 0)
			{
				return FString();
			}
			return Plan.Shots.Num() == 1 ? Plan.Shots[0].Name : Plan.Shots[0].Name + TEXT(" - ") + Plan.Shots.Last().Name;
		}

		/** Yes: the user's answer, re-checked against the editor as it is NOW (the prompt may have sat there a while). */
		void CreateAfterYes(const FString& SceneRootPath, const FPlan& Plan)
		{
			UTheatreTimeline* Timeline = GetTimeline();
			if (!Timeline || SceneKey(CurrentSceneRootPath()) != SceneKey(SceneRootPath))
			{
				Notify(LOCTEXT("SceneChanged", "Shots from the script: another scene is open now. Nothing was created."), SNotificationItem::CS_Fail, 8.f);
				return;
			}
			FString Error;
			const bool bCreated = CreateShots(*Timeline, Plan, Error);
			if (!bCreated)
			{
				Notify(FText::Format(LOCTEXT("CreateFailed", "Couldn't create the script's shots: {0} Nothing was created."), FText::FromString(Error)),
					SNotificationItem::CS_Fail, 10.f);
			}
			else if (!Error.IsEmpty())
			{
				Notify(FText::Format(LOCTEXT("CreatedWithProblems", "Created {0} shots ({1}), with problems: {2}"),
					FText::AsNumber(Plan.Shots.Num()), FText::FromString(ShotRange(Plan)), FText::FromString(Error)), SNotificationItem::CS_Fail, 15.f);
			}
			else
			{
				Notify(FText::Format(LOCTEXT("Created", "Created {0} shots from the script ({1})."), FText::AsNumber(Plan.Shots.Num()),
					FText::FromString(ShotRange(Plan))), SNotificationItem::CS_Success, 6.f);
			}
		}

		void Ask(const FString& SceneRootPath, const FPlan& Plan)
		{
			FNotificationInfo Info(PromptText(Plan));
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
			Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("Yes", "Yes"),
				LOCTEXT("YesTip", "Create the script's shots now, back to back, in the script's order."),
				FSimpleDelegate::CreateLambda([Close, SceneRootPath, Plan]()
				{
					Close();
					CreateAfterYes(SceneRootPath, Plan);
				}), SNotificationItem::CS_Pending));
			Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("NotNow", "Not now"),
				LOCTEXT("NotNowTip", "Create nothing. Theatre.Shots.CreateFromCatalog creates them later, while the scene has no shots."),
				FSimpleDelegate::CreateLambda([Close]() { Close(); }), SNotificationItem::CS_Pending));
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				*WeakHolder = Item;
				Item->SetCompletionState(SNotificationItem::CS_Pending);
			}
		}

		/** The background plan in flight: one at a time (theatre_py holds one). */
		struct FPendingOffer
		{
			FString SceneRootPath;
			double BeganSeconds = 0.0;
			FTSTicker::FDelegateHandle Handle;
		};

		FPendingOffer& Pending()
		{
			static FPendingOffer Instance;
			return Instance;
		}

		/** plan_shots_from_catalog_poll cadence: each poll is one Python dispatch (and one "[theatre_dispatch]" log line). */
		constexpr float PollIntervalSeconds = 0.25f;

		/** Give up polling after this long. theatre_py's own HTTP timeouts total ~35 s; its thread is not killed. */
		constexpr double WatchdogSeconds = 60.0;

		void StopPolling()
		{
			if (Pending().Handle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(Pending().Handle);
				Pending().Handle.Reset();
			}
		}

		/** The plan (or the failure) lands: show it only if the editor is still where the offer started. */
		void Deliver(const FString& SceneRootPath, const FPlan* Plan, const FString& Error)
		{
			UTheatreTimeline* Timeline = GetTimeline();
			const UTheatreScene* Scene = Timeline ? Timeline->GetScene() : nullptr;
			const bool bStillHere = Scene && FSlateApplication::IsInitialized() && UTheatreStatics::IsShotDesignMode()
				&& SceneKey(CurrentSceneRootPath()) == SceneKey(SceneRootPath) && Scene->GetShots().Num() == 0
				&& !Timeline->HasSceneDraft() && !Timeline->GetCurrentShot() && TheatreSceneData::FindSceneDataSession(Scene);
			if (!bStillHere)
			{
				UE_LOG(LogTheatreShotsFromCatalog, Log, TEXT("%s: the plan landed after the editor left Shot Design on this scene (or it gained shots / edits); nothing offered."), *SceneRootPath);
				return;
			}
			if (!Plan)
			{
				Notify(FText::Format(LOCTEXT("PlanFailed", "Couldn't read this scene's shots from the script: {0} Nothing was created."),
					FText::FromString(ShortError(Error))), SNotificationItem::CS_Fail, 10.f);
				return;
			}
			if (Plan->Shots.Num() == 0)
			{
				Notify(LOCTEXT("PlanEmpty", "The script has no shots for this scene yet. Nothing was created."), SNotificationItem::CS_None, 8.f);
				return;
			}
			Ask(SceneRootPath, *Plan);
		}

		/** FTSTicker callback: one plan_shots_from_catalog_poll. False (ticker removed) when the plan is over. */
		bool PollOffer(float /*DeltaTime*/)
		{
			const FString SceneRootPath = Pending().SceneRootPath;
			const double WallSeconds = FPlatformTime::Seconds() - Pending().BeganSeconds;
			auto Finish = [&SceneRootPath](const FPlan* Plan, const FString& Error)
			{
				StopPolling();
				Deliver(SceneRootPath, Plan, Error);
				return false;
			};
			if (!GEditor || IsEngineExitRequested())
			{
				StopPolling();
				return false;
			}

			FString PollJson, Error;
			if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("plan_shots_from_catalog_poll"), PollJson, Error))
			{
				UE_LOG(LogTheatreShotsFromCatalog, Error, TEXT("plan_shots_from_catalog_poll failed: %s"), *Error);
				return Finish(nullptr, Error);
			}
			FPollResult Poll;
			if (!ParsePollText(PollJson, Poll, Error))
			{
				UE_LOG(LogTheatreShotsFromCatalog, Error, TEXT("plan_shots_from_catalog_poll returned an unusable answer (%s): %s"), *Error, *PollJson);
				return Finish(nullptr, FString::Printf(TEXT("the plan could not be used (%s)."), *Error));
			}
			switch (Poll.State)
			{
			case EPollState::Running:
				if (WallSeconds > WatchdogSeconds)
				{
					UE_LOG(LogTheatreShotsFromCatalog, Warning, TEXT("The background shot plan has not finished in %.0f s; no longer waiting (Theatre.Shots.CreateFromCatalog tries again)."), WatchdogSeconds);
					return Finish(nullptr, FString::Printf(TEXT("the script did not answer in %.0f s."), WatchdogSeconds));
				}
				return true;
			case EPollState::Done:
				UE_LOG(LogTheatreShotsFromCatalog, Log, TEXT("Background plan for sequence %s (%s): %d shot(s) at %.3f fps, %.2f s; %.2f s in Python, %.2f s wall."),
					*Poll.Plan.SequenceId, *Poll.Plan.Location, Poll.Plan.Shots.Num(), Poll.Plan.Fps, Poll.Plan.TotalSeconds(), Poll.Seconds, WallSeconds);
				return Finish(&Poll.Plan, FString());
			case EPollState::Error:
				UE_LOG(LogTheatreShotsFromCatalog, Warning, TEXT("The background shot plan failed after %.2f s in Python: %s"), Poll.Seconds, *Poll.Error);
				return Finish(nullptr, Poll.Error);
			case EPollState::Idle:
			default:
				// Only this offer consumes the result, so idle after a begin means it was taken elsewhere (a manual
				// plan_shots_from_catalog_poll from the console) or theatre_py was reloaded.
				return Finish(nullptr, TEXT("the background plan ended without a result."));
			}
		}

		/** Start the plan off the game thread; older theatre_py without the pair: the blocking fetch, as before. */
		void BeginPlan(const FString& SceneRootPath)
		{
			TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
			Kwargs->SetStringField(TEXT("stage_path"), SceneRootPath);	 // read for its fps HERE (game thread), passed to the worker
			FString BeginAnswer, Error;
			if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("plan_shots_from_catalog_begin"), Kwargs, BeginAnswer, Error))
			{
				UE_LOG(LogTheatreShotsFromCatalog, Warning, TEXT("theatre_py plan_shots_from_catalog_begin failed - fetching the plan on the game thread this once. %s"), *ShortError(Error));
				FPlan Plan;
				const double Start = FPlatformTime::Seconds();
				const bool bFetched = FetchPlan(SceneRootPath, Plan, Error);
				UE_LOG(LogTheatreShotsFromCatalog, Log, TEXT("plan_shots_from_catalog took %.2f s (blocking)."), FPlatformTime::Seconds() - Start);
				Deliver(SceneRootPath, bFetched ? &Plan : nullptr, Error);
				return;
			}
			Pending().SceneRootPath = SceneRootPath;
			Pending().BeganSeconds = FPlatformTime::Seconds();
			Pending().Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&PollOffer), PollIntervalSeconds);
			UE_LOG(LogTheatreShotsFromCatalog, Log, TEXT("Background shot plan started (%s)."), *BeginAnswer);
		}

		void RunOffer(const FString& SceneRootPath)
		{
			UTheatreTimeline* Timeline = GetTimeline();
			const UTheatreScene* Scene = Timeline ? Timeline->GetScene() : nullptr;
			if (!UTheatreStatics::IsShotDesignMode() || !Scene || !FSlateApplication::IsInitialized())
			{
				return;
			}
			// Never when any shot exists (nor with a pending edit, nor inside a shot).
			if (Scene->GetShots().Num() > 0 || Timeline->HasSceneDraft() || Timeline->GetCurrentShot())
			{
				return;
			}
			// One plan in flight (theatre_py keeps one): not counted as this scene's offer, a later enter asks again.
			if (Pending().Handle.IsValid())
			{
				return;
			}
			const FString Key = SceneKey(SceneRootPath);
			if (OfferedScenes().Contains(Key))
			{
				return;
			}
			OfferedScenes().Add(Key);	 // any outcome counts: one ask (or one failure message) per scene per session

			if (!TheatreSceneData::FindSceneDataSession(Scene))
			{
				UE_LOG(LogTheatreShotsFromCatalog, Log, TEXT("%s: not a scene whose timeline is stored in USD (scene format 3); shots from the catalog are not offered."), *SceneRootPath);
				return;
			}
			BeginPlan(SceneRootPath);
		}
	}

	FString GetSequenceId()
	{
		return FPlatformMisc::GetEnvironmentVariable(SequenceIdVariable).TrimStartAndEnd();
	}

	bool FetchPlan(const FString& SceneRootPath, FPlan& Out, FString& OutError)
	{
		if (GetSequenceId().IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s is not set (Theatre was not launched on a sequence)."), SequenceIdVariable);
			return false;
		}
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		if (!SceneRootPath.IsEmpty())
		{
			Kwargs->SetStringField(TEXT("stage_path"), SceneRootPath);	 // frames at THIS stage's authored rate (else 24)
		}
		FString Json, Error;
		if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("plan_shots_from_catalog"), Kwargs, Json, Error))
		{
			UE_LOG(LogTheatreShotsFromCatalog, Error, TEXT("plan_shots_from_catalog failed: %s"), *Error);
			OutError = Error;
			return false;
		}
		if (!ParsePlan(Json, Out, Error))
		{
			UE_LOG(LogTheatreShotsFromCatalog, Error, TEXT("plan_shots_from_catalog returned an unusable plan (%s): %s"), *Error, *Json);
			OutError = FString::Printf(TEXT("the plan could not be used (%s)."), *Error);
			return false;
		}
		UE_LOG(LogTheatreShotsFromCatalog, Log, TEXT("Plan for sequence %s (%s): %d shot(s) at %.3f fps, %.2f s."), *Out.SequenceId, *Out.Location,
			Out.Shots.Num(), Out.Fps, Out.TotalSeconds());
		return true;
	}

	bool CreateShots(UTheatreTimeline& Timeline, const FPlan& Plan, FString& OutError)
	{
		OutError.Reset();
		auto Refuse = [&OutError](const FString& Why)
		{
			OutError = Why;
			UE_LOG(LogTheatreShotsFromCatalog, Warning, TEXT("Shots from the catalog refused: %s"), *Why);
			return false;
		};
		const UTheatreScene* Scene = Timeline.GetScene();
		if (!Scene)
		{
			return Refuse(TEXT("no scene is open."));
		}
		if (Timeline.GetCurrentShot())
		{
			return Refuse(TEXT("a shot is open; leave it first."));
		}
		if (Scene->GetShots().Num() > 0)
		{
			return Refuse(FString::Printf(TEXT("the scene already has %d shot(s); shots are created from the script only on a scene with none."),
				Scene->GetShots().Num()));
		}
		if (Timeline.HasSceneDraft())
		{
			return Refuse(TEXT("the scene has unapplied edits; apply or discard them first."));
		}
		if (!TheatreSceneData::FindSceneDataSession(Scene))
		{
			return Refuse(TEXT("this scene's timeline is not stored in USD (scene format 3), so the script's shot ids could not be kept."));
		}
		if (Plan.Shots.Num() == 0)
		{
			return Refuse(TEXT("the script has no shots for this scene."));
		}
		// Every name checked before anything is drafted (e.g. the folder of a deleted sh010 keeps its name taken).
		for (const FPlannedShot& Shot : Plan.Shots)
		{
			const FText Taken = Timeline.GetShotNameTakenReason(Shot.Name);
			if (!Taken.IsEmpty())
			{
				return Refuse(FString::Printf(TEXT("%s: %s"), *Shot.Name, *Taken.ToString()));
			}
		}

		// The timeline's own Add Shot, in plan order: each one appends to the draft, so they lie back to back. The default
		// camera is one lookup of the whole stage (a Python list_prims): asked ONCE here, not once per shot (the first live run
		// made 32 of them). Nothing in the loop changes the stage, so every shot gets the answer it would have found itself.
		const FString DefaultCamera = Timeline.GetDefaultActiveCamera();
		for (const FPlannedShot& Shot : Plan.Shots)
		{
			FText Error;
			if (!Timeline.DraftAddCatalogShot(FName(*Shot.Name), Shot.Frames, Shot.Uuid, &Error, &DefaultCamera))
			{
				Timeline.DiscardSceneDraft();
				return Refuse(FString::Printf(TEXT("%s could not be added (%s)."), *Shot.Name, *Error.ToString()));
			}
		}

		// ONE apply: at scene format 3 all or nothing up to the playlist (its one commit point).
		FText ApplyError;
		if (!Timeline.ApplySceneDraft(&ApplyError))
		{
			if (Timeline.HasSceneDraft())
			{
				// Not committed: Apply undid its own steps and kept the draft. It holds only these shots: drop them.
				Timeline.DiscardSceneDraft();
				return Refuse(ApplyError.ToString());
			}
			// Committed with problems after the playlist (e.g. the uasset copy for older builds): the shots exist.
			OutError = ApplyError.ToString();
			UE_LOG(LogTheatreShotsFromCatalog, Warning, TEXT("Created %d shot(s) from the catalog, with problems: %s"), Plan.Shots.Num(), *OutError);
			return true;
		}
		UE_LOG(LogTheatreShotsFromCatalog, Log, TEXT("Created %d shot(s) from the catalog: %s."), Plan.Shots.Num(), *ShotRange(Plan));
		return true;
	}

	void OfferOnShotDesignEnter(const FString& SceneRootPath)
	{
		if (GetSequenceId().IsEmpty() || SceneRootPath.IsEmpty())
		{
			return;
		}
		// Next tick: the timeline is docked and showing before the (blocking) warehouse request runs.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([SceneRootPath](float)
		{
			RunOffer(SceneRootPath);
			return false;
		}));
	}
}

static FAutoConsoleCommand GTheatreShotsCreateFromCatalogCmd(
	TEXT("Theatre.Shots.CreateFromCatalog"),
	TEXT("Create the open scene's shots from the script (warehouse catalog, MVL_SEQUENCE_ID) with no prompt - the same plan and the same create as the Shot Design offer. Refused when the scene has any shot."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		using namespace TheatreShotsFromCatalog;
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const FString SceneRootPath = CurrentSceneRootPath();
		if (!Timeline || !Timeline->GetScene() || SceneRootPath.IsEmpty())
		{
			UE_LOG(LogTheatreShotsFromCatalog, Warning, TEXT("Theatre.Shots.CreateFromCatalog: no scene is open (enter Shot Design first)."));
			return;
		}
		if (Timeline->GetScene()->GetShots().Num() > 0)
		{
			UE_LOG(LogTheatreShotsFromCatalog, Warning, TEXT("Theatre.Shots.CreateFromCatalog: refused - the scene already has %d shot(s)."),
				Timeline->GetScene()->GetShots().Num());
			return;
		}
		FPlan Plan;
		FString Error;
		if (!FetchPlan(SceneRootPath, Plan, Error))
		{
			UE_LOG(LogTheatreShotsFromCatalog, Error, TEXT("Theatre.Shots.CreateFromCatalog: FAILED - %s Nothing was created."), *ShortError(Error));
			return;
		}
		for (const FPlannedShot& Shot : Plan.Shots)
		{
			UE_LOG(LogTheatreShotsFromCatalog, Display, TEXT("  plan %s  %d frames  %.3f s (%s)  catalog %s"), *Shot.Name, Shot.Frames, Shot.Seconds,
				*Shot.SecondsSource, *Shot.Uuid);
		}
		UE_LOG(LogTheatreShotsFromCatalog, Display, TEXT("Theatre.Shots.CreateFromCatalog: %s"), *PromptText(Plan).ToString());
		const bool bCreated = CreateShots(*Timeline, Plan, Error);
		UE_LOG(LogTheatreShotsFromCatalog, Display, TEXT("Theatre.Shots.CreateFromCatalog: %s%s"),
			bCreated ? (Error.IsEmpty() ? TEXT("created") : TEXT("created, with problems: ")) : TEXT("FAILED - nothing was created: "), *Error);
	}));

#undef LOCTEXT_NAMESPACE
