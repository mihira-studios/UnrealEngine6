// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMocapLauncher.h"

#include "TheatreMocapUtils.h"
#include "Widgets/STheatreMocapReview.h"
#include "Widgets/STheatreMocapSolveScreen.h"
#include "Widgets/STheatreMocapVideoStep.h"
#include "Widgets/TheatreMocapUi.h"

#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreShots.h"

#include "Editor.h"
#include "LevelEditorViewport.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "USDStageActor.h"
#include "Widgets/SWindow.h"

using namespace TheatreMocapUi;

namespace
{
	const FText PauseOwner = FText::FromString(TEXT("Solve Mocap"));
}

FTheatreMocapLauncher::~FTheatreMocapLauncher()
{
	if (DeferredHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DeferredHandle);
	}
	if (Job)
	{
		Job->OnFinished.Unbind();
	}
}

bool FTheatreMocapLauncher::CanSolve(FText& OutReason) const
{
	if ((Job && Job->IsRunning()) || bSolveFlowActive)
	{
		OutReason = FText::FromString(TEXT("A mocap solve is already running. One solve at a time."));
		return false;
	}
	return true;
}

UTheatreShots* FTheatreMocapLauncher::GetCurrentShot() const
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	return Timeline ? Timeline->GetCurrentShot() : nullptr;
}

void FTheatreMocapLauncher::DeferToNextTick(TFunction<void()> Work)
{
	// Out of the click handler that asked for it (the clicked panel is replaced by the work).
	if (DeferredHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DeferredHandle);
	}
	DeferredHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Work](float)
	{
		DeferredHandle.Reset();
		Work();
		return false;
	}));
}

FTheatreMocapJobSpec FTheatreMocapLauncher::MakeSpec(UTheatreShots& Shot) const
{
	FTheatreMocapJobSpec Spec;
	Spec.ShotName = Shot.ShotName;
	Spec.LayoutLayerPath = Shot.GetShotLayoutLayerPath();
	Spec.ShotStartFrame = Shot.ShotStartFrame.Value;
	Spec.ShotFps = 24.0;   // Theatre stages are 24 fps (stage convention)
	return Spec;
}

// ---- A2 Video -------------------------------------------------------------------------------------------------------

void FTheatreMocapLauncher::OpenSolveMocap(UTheatreShots& Shot)
{
	FText Reason;
	if (VideoToken != 0 && FTheatreMocapPanelHost::Get().Contains(VideoToken))
	{
		return;   // already open
	}
	if (!CanSolve(Reason))
	{
		return;
	}
	FTheatreMocapJobSpec Spec = MakeSpec(Shot);
	if (Spec.LayoutLayerPath.IsEmpty())
	{
		FTheatreMocapCard Card;
		Card.Title = TEXT("This shot has no layout layer");
		Card.Body = FString::Printf(TEXT("Shot %s has no lay layer to write the take beside."), *Shot.ShotName.ToString());
		Card.Buttons = { { TEXT("Close"), EButton::Primary } };
		Card.Show();
		return;
	}
	OpenVideoStep(Spec);
}

void FTheatreMocapLauncher::OpenVideoStep(const FTheatreMocapJobSpec& Spec)
{
	UTheatreShots* Shot = GetCurrentShot();
	if (!Shot || Shot->ShotName != Spec.ShotName)
	{
		return;
	}
	CloseVideoStep();
	CloseReview();
	TSharedPtr<STheatreMocapVideoStep> Step;
	SAssignNew(Step, STheatreMocapVideoStep)
		.Spec(Spec)
		.ShotEndFrame(Shot->GetEndFrame().Value)
		.OnCancel_Lambda([this]() { CloseVideoStep(); })
		.OnSolve_Lambda([this](const FTheatreMocapJobSpec& Chosen)
		{
			DeferToNextTick([this, Chosen]() { RunSolve(Chosen, /*bInteractive*/ true); });
		});
	VideoToken = FTheatreMocapPanelHost::Get().Push(Step.ToSharedRef(), /*bBlocking*/ true);
	VideoWidget = Step;

	// No video yet: straight to the file dialog; cancelling it closes the step.
	if (Spec.VideoPath.IsEmpty() && !Step->ChooseVideo())
	{
		CloseVideoStep();
	}
}

void FTheatreMocapLauncher::CloseVideoStep()
{
	if (VideoToken != 0)
	{
		FTheatreMocapPanelHost::Get().Remove(VideoToken);
		VideoToken = 0;
	}
}

void FTheatreMocapLauncher::OpenWithVideo(const FString& VideoPath, int32 People, double InSeconds, double OutSeconds)
{
	UTheatreShots* Shot = GetCurrentShot();
	if (!Shot)
	{
		UE_LOG(LogTheatreMocap, Error, TEXT("Theatre.Mocap.Open: no shot is open."));
		return;
	}
	FTheatreMocapJobSpec Spec = MakeSpec(*Shot);
	Spec.VideoPath = FPaths::ConvertRelativePathToFull(VideoPath);
	Spec.People = FMath::Clamp(People, 1, 2);
	Spec.InSeconds = InSeconds;
	Spec.OutSeconds = OutSeconds;
	OpenVideoStep(Spec);
}

// ---- Checks before the pause ------------------------------------------------------------------------------------------

void FTheatreMocapLauncher::RunPreflight(const FTheatreMocapJobSpec& Spec, bool bInteractive, TFunction<void()> OnPassed, TFunction<void()> OnBack)
{
	using namespace TheatreMocap;

	// 0. The mocap components (release 2026-12-03): named here, before the GPU card and the pause, not as a failed solve.
	{
		FMocapInstall Install;
		FString InstallError;
		if (!ResolveMocapInstall(Install, InstallError))
		{
			FTheatreMocapCard Card;
			Card.Title = TEXT("Mocap isn't installed on this computer");
			Card.Body = InstallError + TEXT(" The solve has not started and Theatre is not paused.");
			Card.Buttons = { { TEXT("Solve"), EButton::Primary, /*bEnabled*/ false }, { TEXT("Close"), EButton::Normal } };
			Card.Show([OnBack](int32) { OnBack(); });
			return;
		}
	}

	// 1. GPU: a hard stop below 12 GB (measured peak with Theatre open: 9.4-9.9 GB).
	const FGpuInfo Gpu = QueryGpu();
	if (!IsGpuBigEnough(Gpu))
	{
		FTheatreMocapCard Card;
		Card.Title = TEXT("Mocap solve won't work on this computer");
		Card.Body = TEXT("The solve needs a GPU with at least 12 GB of memory. The solve has not started and Theatre is not paused.");
		Card.Facts = {
			{ TEXT("GPU"), Gpu.bFound ? Gpu.Name : FString(TEXT("none found")) },
			{ TEXT("GPU memory"), FString::Printf(TEXT("%.0f GB"), Gpu.DedicatedGB) },
			{ TEXT("Needed"), TEXT("12 GB or more") },
			{ TEXT("Short by"), FString::Printf(TEXT("%.0f GB"), FMath::Max(MinGpuGB - Gpu.DedicatedGB, 0.0)) } };
		Card.Buttons = { { TEXT("Solve"), EButton::Primary, /*bEnabled*/ false }, { TEXT("Close"), EButton::Normal } };
		Card.Show([OnBack](int32) { OnBack(); });
		return;
	}
	if (!bInteractive)
	{
		OnPassed();
		return;
	}

	// 3. Free memory (commit: RAM + page file) - after the GPU warning.
	auto MemoryCheck = [OnPassed, OnBack]()
	{
		double LimitGB = 0.0;
		const double FreeGB = QueryFreeMemoryGB(&LimitGB);
		if (FreeGB >= FreeMemoryNeededGB)
		{
			OnPassed();
			return;
		}
		FTheatreMocapCard Card;
		Card.Kind = FTheatreMocapCard::EKind::Warning;
		Card.Title = TEXT("Not enough free memory to solve");
		Card.Body = FString::Printf(TEXT("A solve needs about %.0f GB. %.0f GB is free. Close other applications (another editor, Rider, a browser) or unload heavy sets. The solve has not started and Theatre is not paused."),
			FreeMemoryNeededGB, FreeGB);
		Card.Facts = {
			{ TEXT("Free now"), FString::Printf(TEXT("%.0f GB"), FreeGB) },
			{ TEXT("Needed by the solve"), FString::Printf(TEXT("%.0f GB"), FreeMemoryNeededGB) },
			{ TEXT("Short by"), FString::Printf(TEXT("%.0f GB"), FreeMemoryNeededGB - FreeGB) } };
		Card.Footnote = FString::Printf(TEXT("This computer's limit is %.0f GB (RAM + page file). \"Solve anyway\" can still finish, but Windows has to grow the page file and everything slows down."), LimitGB);
		Card.Buttons = { { TEXT("Solve anyway"), EButton::Normal }, { TEXT("Back"), EButton::Primary } };
		Card.Show([OnPassed, OnBack](int32 Choice) { Choice == 0 ? OnPassed() : OnBack(); });
	};

	// 2. Every time: what the GPU will hold.
	FTheatreMocapCard Card;
	Card.Kind = FTheatreMocapCard::EKind::Warning;
	Card.Title = TEXT("At least 10 GB of GPU memory will be used");
	Card.Body = TEXT("Keep other applications to a minimum while the solve runs. Close games, renderers, other Unreal editors and anything else that uses the GPU.");
	Card.Facts = {
		{ TEXT("GPU"), Gpu.Name },
		{ TEXT("GPU memory"), FString::Printf(TEXT("%.0f GB"), FMath::RoundToDouble(Gpu.DedicatedGB)) },
		{ TEXT("Used by Theatre and the solve"), TEXT("about 10 GB") },
		{ TEXT("Left for other apps"), FString::Printf(TEXT("about %.0f GB"), FMath::Max(FMath::RoundToDouble(Gpu.DedicatedGB) - GpuUsedBySolveGB, 0.0)) } };
	Card.Buttons = { { TEXT("Solve"), EButton::Primary }, { TEXT("Back"), EButton::Normal } };
	Card.Show([MemoryCheck, OnBack](int32 Choice) { Choice == 0 ? MemoryCheck() : OnBack(); });
}

bool FTheatreMocapLauncher::SaveShotBeforePause(const FTheatreMocapJobSpec& Spec)
{
	// The save protects the user's edits if Theatre crashes during the solve, so the pause never starts without one.
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UTheatreShots* Shot = GetCurrentShot();
	if (!Timeline || !Shot || Shot->ShotName != Spec.ShotName)
	{
		FTheatreMocapCard Card;
		Card.Title = FString::Printf(TEXT("Shot %s is no longer open"), *Spec.ShotName.ToString());
		Card.Body = TEXT("Open the shot again and solve from there. The solve has not started and Theatre is not paused.");
		Card.Buttons = { { TEXT("Close"), EButton::Primary } };
		Card.Show();
		return false;
	}
	Timeline->SaveScene();
	Shot->SaveShot();
	AUsdStageActor* Stage = Shot->GetUsdStageActor();
	if (Stage && UTheatreStatics::HasUnsavedStageChanges(Stage))
	{
		FTheatreMocapCard Card;
		Card.Title = FString::Printf(TEXT("Shot %s could not be saved"), *Spec.ShotName.ToString());
		Card.Body = TEXT("A layer of the shot is still unsaved after saving (it may be read-only, or locked by another program). The solve has not started and Theatre is not paused.");
		Card.Footnote = TEXT("The save protects your edits if Theatre crashes during the solve, so the pause never starts without one.");
		const FString Layout = Spec.LayoutLayerPath;
		Card.Buttons = { { TEXT("Show file"), EButton::Normal }, { TEXT("Back"), EButton::Primary } };
		Card.Show([Layout](int32 Choice)
		{
			if (Choice == 0)
			{
				FPlatformProcess::ExploreFolder(*FPaths::GetPath(Layout));
			}
		});
		return false;
	}
	return true;
}

// ---- C2 Solving -------------------------------------------------------------------------------------------------------

void FTheatreMocapLauncher::RunSolve(FTheatreMocapJobSpec Spec, bool bInteractive)
{
	FText Reason;
	if (!CanSolve(Reason))
	{
		return;
	}
	bSolveFlowActive = true;
	RunPreflight(Spec, bInteractive,
		[this, Spec]() { StartSolve(Spec); },
		[this]() { bSolveFlowActive = false; });   // back: A2 (if any) is still there for another go
}

void FTheatreMocapLauncher::StartSolve(const FTheatreMocapJobSpec& Spec)
{
	if (!SaveShotBeforePause(Spec))
	{
		bSolveFlowActive = false;
		return;
	}

	const FString TakeDisplay = TheatreMocap::DisplayTakeName(TheatreMocap::PredictNextTakeName(Spec.LayoutLayerPath));
	Job = MakeShared<FTheatreMocapJob>(Spec);
	FString Error;
	if (!Job->Start(Error))
	{
		Job.Reset();
		bSolveFlowActive = false;
		FTheatreMocapCard Card;
		Card.Title = TEXT("The solve could not start");
		Card.Body = Error + TEXT(" Theatre is not paused.");
		Card.Buttons = { { TEXT("Back to Video"), EButton::Primary }, { TEXT("Close"), EButton::Normal } };
		Card.Show([this, Spec](int32 Choice)
		{
			if (Choice == 0 && !(VideoToken != 0 && FTheatreMocapPanelHost::Get().Contains(VideoToken)))
			{
				OpenVideoStep(Spec);
			}
		});
		return;
	}

	CloseVideoStep();
	SolveToken = FTheatreMocapPanelHost::Get().Push(SNew(STheatreMocapSolveScreen).Job(Job).TakeDisplayName(TakeDisplay), /*bBlocking*/ true);
	PauseTheatre();
	Job->OnFinished.BindLambda([this, Spec](const FTheatreMocapResult& Result)
	{
		// Out of the job's tick (it is still on the stack); the panel swap and Review happen next tick.
		const FTheatreMocapResult Copy = Result;
		DeferToNextTick([this, Copy, Spec]() { OnSolveFinished(Copy, Spec); });
	});
}

void FTheatreMocapLauncher::OnSolveFinished(const FTheatreMocapResult& Result, FTheatreMocapJobSpec Spec)
{
	bSolveFlowActive = false;
	ResumeTheatre();
	if (SolveToken != 0)
	{
		FTheatreMocapPanelHost::Get().Remove(SolveToken);
		SolveToken = 0;
	}
	if (TSharedPtr<SWindow> Main = GetParentWindow())
	{
		Main->Restore();   // if Minimise Theatre was used
		Main->BringToFront();
	}

	switch (Result.State)
	{
	case ETheatreMocapJobState::Succeeded:
		OpenReview(Result, Spec, Job ? Job->GetProgress().ElapsedSeconds : -1.0);
		break;
	case ETheatreMocapJobState::Failed:
		HandleFailure(Result, Spec);
		break;
	default:
		UE_LOG(LogTheatreMocap, Display, TEXT("Mocap solve cancelled; Theatre resumed. Nothing was written."));
		break;
	}
}

void FTheatreMocapLauncher::PauseTheatre()
{
	if (bPaused || !GEditor)
	{
		return;
	}
	bPaused = true;
	if (UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		Timeline->Pause();
	}
	// The viewport stops redrawing and leaves the GPU to the solver; the blocking panel takes every click.
	for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
	{
		if (Client)
		{
			Client->AddRealtimeOverride(false, PauseOwner);
		}
	}
}

void FTheatreMocapLauncher::ResumeTheatre()
{
	if (!bPaused || !GEditor)
	{
		return;
	}
	bPaused = false;
	for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
	{
		if (Client)
		{
			Client->RemoveRealtimeOverride(PauseOwner, /*bCheckMissingOverride*/ false);
			Client->Invalidate();
		}
	}
}

void FTheatreMocapLauncher::HandleFailure(const FTheatreMocapResult& Result, const FTheatreMocapJobSpec& Spec)
{
	static const TCHAR* StageNames[] = { TEXT("Prepare"), TEXT("Track body"), TEXT("Solve body"), TEXT("Write take") };
	const FString TakeDisplay = TheatreMocap::DisplayTakeName(TheatreMocap::PredictNextTakeName(Spec.LayoutLayerPath));
	const FString Lower = Result.Error.ToLower();

	enum class EAction : uint8 { BackToVideo, TryAgain, Retry, ShowLog, Close };
	FTheatreMocapCard Card;
	TArray<EAction> Actions;

	if (Result.Stage == ETheatreMocapStage::TrackBody && (Lower.Contains(TEXT("outofmemory")) || Lower.Contains(TEXT("out of memory"))))
	{
		Card.Title = TEXT("The people tracker is busy");
		Card.Body = TEXT("The shared tracking server ran out of GPU memory because another job is using it. Nothing ran on this machine. Theatre has resumed.");
		Card.Footnote = TEXT("Only two-person solves use the server; one-person solves never do.");
		Card.Buttons = { { TEXT("Try again"), EButton::Primary }, { TEXT("Back to Video"), EButton::Normal }, { TEXT("Show log"), EButton::Normal } };
		Actions = { EAction::TryAgain, EAction::BackToVideo, EAction::ShowLog };
	}
	else if (Result.Stage == ETheatreMocapStage::TrackBody && (Lower.Contains(TEXT("401")) || Lower.Contains(TEXT("unauthor")) || Lower.Contains(TEXT("connect"))))
	{
		Card.Title = TEXT("The tracking server could not be reached");
		Card.Body = FString::Printf(TEXT("Two-person solves find the performers on the shared tracking server first, and it did not answer: %s. Theatre has resumed. Nothing was written."), *Result.Error);
		Card.Buttons = { { TEXT("Try again"), EButton::Primary }, { TEXT("Back to Video"), EButton::Normal }, { TEXT("Show log"), EButton::Normal } };
		Actions = { EAction::TryAgain, EAction::BackToVideo, EAction::ShowLog };
	}
	else if (Result.Stage == ETheatreMocapStage::WriteTake)
	{
		const bool bDiskFull = Lower.Contains(TEXT("no space")) || Lower.Contains(TEXT("errno 28")) || Lower.Contains(TEXT("disk full"));
		Card.Title = FString::Printf(TEXT("%s · shot %s · stopped at Write take"), *TakeDisplay, *Spec.ShotName.ToString());
		Card.Body = FString::Printf(TEXT("Prepare, Track body and Solve body finished. Write take failed: %s. The solve is kept, so Retry takes about a minute."),
			bDiskFull ? TEXT("disk full") : *Result.Error);
		Card.Footnote = TEXT("Nothing reaches a character until Apply in Review.");
		Card.Buttons = { { TEXT("Retry"), EButton::Primary }, { TEXT("Show log"), EButton::Normal }, { TEXT("Close"), EButton::Normal } };
		Actions = { EAction::Retry, EAction::ShowLog, EAction::Close };
	}
	else
	{
		Card.Title = FString::Printf(TEXT("%s stopped at %s"), *TakeDisplay, StageNames[static_cast<int32>(Result.Stage)]);
		Card.Body = FString::Printf(TEXT("%s. Theatre has resumed. Nothing was written."), *Result.Error);
		Card.Footnote = TEXT("Back to Video keeps the file and the in / out, so a tighter part is one change away.");
		Card.Buttons = { { TEXT("Back to Video"), EButton::Primary }, { TEXT("Show log"), EButton::Normal }, { TEXT("Close"), EButton::Normal } };
		Actions = { EAction::BackToVideo, EAction::ShowLog, EAction::Close };
	}

	const FString ToolLog = Result.ToolLog;
	Card.Show([this, Actions, Spec, ToolLog](int32 Choice)
	{
		if (!Actions.IsValidIndex(Choice))
		{
			return;
		}
		switch (Actions[Choice])
		{
		case EAction::BackToVideo:
			OpenVideoStep(Spec);
			break;
		case EAction::TryAgain:
			DeferToNextTick([this, Spec]() { RunSolve(Spec, /*bInteractive*/ true); });
			break;
		case EAction::Retry:
			if (Job)
			{
				// RetryWriteTake runs on this thread (the take writer is Python); its OnFinished lands here again.
				Job->OnFinished.BindLambda([this, Spec](const FTheatreMocapResult& Again)
				{
					const FTheatreMocapResult Copy = Again;
					DeferToNextTick([this, Copy, Spec]() { OnSolveFinished(Copy, Spec); });
				});
				Job->RetryWriteTake();
			}
			break;
		case EAction::ShowLog:
			TheatreMocap::OpenPath(ToolLog);
			break;
		default:
			break;
		}
	});
}

// ---- A5 Review --------------------------------------------------------------------------------------------------------

void FTheatreMocapLauncher::OpenReview(const FTheatreMocapResult& Result, const FTheatreMocapJobSpec& Spec, double SolveSeconds)
{
	CloseReview();
	UTheatreShots* Shot = GetCurrentShot();
	// Same place and size as every other panel (user: "do not move the windows around"); its own Theatre view shows
	// the preview Manny, so it can sit over the viewport like the rest.
	TSharedRef<STheatreMocapReview> Review = SNew(STheatreMocapReview)
		.Result(Result)
		.Spec(Spec)
		.Shot(Shot)
		.SolveSeconds(SolveSeconds)
		.OnCloseRequested_Lambda([this]() { DeferToNextTick([this]() { CloseReview(); }); });
	ReviewWidget = Review;
	ReviewJobDir = Result.JobDir;
	ReviewToken = FTheatreMocapPanelHost::Get().Push(Review, /*bBlocking*/ true);
}

void FTheatreMocapLauncher::CloseReview()
{
	if (ReviewToken != 0)
	{
		FTheatreMocapPanelHost::Get().Remove(ReviewToken);
		ReviewToken = 0;
	}
	// The solve is done once its Review closes (Export or Close): its out\ folder goes. The take never reads it.
	FTheatreMocapJob::DeleteJobOutput(ReviewJobDir);
	ReviewJobDir.Reset();
}

void FTheatreMocapLauncher::OpenReviewFromFolder(const FString& InTakeDir)
{
	const FString TakeDir = FPaths::ConvertRelativePathToFull(InTakeDir.TrimQuotes());
	FString Text;
	TSharedPtr<FJsonObject> Report;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(TakeDir, TEXT("report.json")))
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Report) || !Report)
	{
		UE_LOG(LogTheatreMocap, Error, TEXT("Theatre.Mocap.Review: no readable report.json in %s"), *TakeDir);
		return;
	}
	UTheatreShots* Shot = GetCurrentShot();
	if (!Shot)
	{
		UE_LOG(LogTheatreMocap, Error, TEXT("Theatre.Mocap.Review: open the take's shot first."));
		return;
	}
	FTheatreMocapResult Result;
	Result.State = ETheatreMocapJobState::Succeeded;
	Result.TakeDir = TakeDir;
	Result.TakeName = Report->GetStringField(TEXT("take"));
	const TSharedPtr<FJsonObject> Frames = Report->GetObjectField(TEXT("frames"));
	Result.FirstFrame = Frames ? static_cast<int32>(Frames->GetNumberField(TEXT("first"))) : Shot->ShotStartFrame.Value;
	Result.LastFrame = Frames ? static_cast<int32>(Frames->GetNumberField(TEXT("last"))) : Result.FirstFrame;
	FString JobDir;
	if (Report->TryGetStringField(TEXT("job_dir"), JobDir))
	{
		Result.JobDir = JobDir;
	}
	const TArray<TSharedPtr<FJsonValue>>* Performers = nullptr;
	if (Report->TryGetArrayField(TEXT("performers"), Performers))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Performers)
		{
			const TSharedPtr<FJsonObject> P = Value->AsObject();
			Result.Files.Add(P->GetStringField(TEXT("name")), FPaths::Combine(TakeDir, P->GetStringField(TEXT("file"))));
		}
	}
	FTheatreMocapJobSpec Spec = MakeSpec(*Shot);
	if (const TSharedPtr<FJsonObject> Source = Report->GetObjectField(TEXT("source")))
	{
		Spec.VideoPath = FPaths::Combine(TakeDir, Source->GetStringField(TEXT("copy")));
		double Seconds = -1.0;
		Spec.InSeconds = Source->TryGetNumberField(TEXT("in_seconds"), Seconds) ? Seconds : -1.0;
		Spec.OutSeconds = Source->TryGetNumberField(TEXT("out_seconds"), Seconds) ? Seconds : -1.0;
	}
	Spec.People = Result.Files.Num();
	OpenReview(Result, Spec, -1.0);
}

// ---- Console twins ----------------------------------------------------------------------------------------------------

void FTheatreMocapLauncher::SolveForCurrentShot(const FString& VideoPath, int32 People, double InSeconds, double OutSeconds)
{
	UTheatreShots* Shot = GetCurrentShot();
	if (!Shot)
	{
		UE_LOG(LogTheatreMocap, Error, TEXT("Theatre.Mocap.Solve: no shot is open."));
		return;
	}
	FTheatreMocapJobSpec Spec = MakeSpec(*Shot);
	Spec.VideoPath = FPaths::ConvertRelativePathToFull(VideoPath);
	Spec.People = People;
	Spec.InSeconds = InSeconds;
	Spec.OutSeconds = OutSeconds;
	DeferToNextTick([this, Spec]() { RunSolve(Spec, /*bInteractive*/ false); });
}

void FTheatreMocapLauncher::CancelRunning()
{
	if (Job && Job->IsRunning())
	{
		Job->Cancel();
	}
}
