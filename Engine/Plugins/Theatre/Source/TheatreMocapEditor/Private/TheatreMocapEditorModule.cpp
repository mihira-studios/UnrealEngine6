// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMocapLauncher.h"

#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "ITheatreMocapLauncher.h"
#include "Modules/ModuleManager.h"
#include "TheatreRenderChild.h"
#include "Widgets/STheatreMocapReview.h"
#include "Widgets/STheatreMocapVideoStep.h"
#include "Widgets/TheatreMocapUi.h"

class FTheatreMocapEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// A render child never starts a solve (and must not offer to).
		if (TheatreRenderChild::IsRenderChild())
		{
			return;
		}
		Launcher = MakeUnique<FTheatreMocapLauncher>();
		// Solve data a finished solve left behind (Theatre closed during Review, a crash, the pre-release solver copy).
		FTheatreMocapJob::CleanUpFinishedSolves();
		IModularFeatures::Get().RegisterModularFeature(ITheatreMocapLauncher::GetModularFeatureName(), Launcher.Get());

		// Console twins, for tests without the dialogs.
		SolveCommand = MakeUnique<FAutoConsoleCommand>(
			TEXT("Theatre.Mocap.Solve"),
			TEXT("Theatre.Mocap.Solve <video> [people 1|2] [in seconds] [out seconds]: solve a video into a Mocap take for the open shot."),
			FConsoleCommandWithArgsDelegate::CreateLambda([this](const TArray<FString>& Args)
			{
				if (Args.IsEmpty() || !Launcher)
				{
					UE_LOG(LogTemp, Error, TEXT("Theatre.Mocap.Solve <video> [people 1|2] [in seconds] [out seconds]"));
					return;
				}
				const int32 People = Args.IsValidIndex(1) ? FCString::Atoi(*Args[1]) : 1;
				const double In = Args.IsValidIndex(2) ? FCString::Atod(*Args[2]) : -1.0;
				const double Out = Args.IsValidIndex(3) ? FCString::Atod(*Args[3]) : -1.0;
				Launcher->SolveForCurrentShot(Args[0].TrimQuotes(), People, In, Out);
			}));
		auto ReviewTwin = [this](const TCHAR* Name, const TCHAR* Help, TFunction<void(STheatreMocapReview&, const TArray<FString>&)> Fn)
		{
			ReviewCommands.Add(MakeUnique<FAutoConsoleCommand>(Name, Help, FConsoleCommandWithArgsDelegate::CreateLambda([this, Fn, Name](const TArray<FString>& Args)
			{
				TSharedPtr<STheatreMocapReview> Review = Launcher ? Launcher->GetOpenReview() : nullptr;
				if (!Review)
				{
					UE_LOG(LogTemp, Warning, TEXT("%s: Review is not open."), Name);
					return;
				}
				Fn(*Review, Args);
			})));
		};
		ReviewTwin(TEXT("Theatre.Mocap.Review.Play"), TEXT("Plays Review's footage (and so the timeline and the preview)."),
			[](STheatreMocapReview& R, const TArray<FString>&) { R.TwinPlay(); });
		ReviewTwin(TEXT("Theatre.Mocap.Review.Target"), TEXT("Theatre.Mocap.Review.Target <p1|p2> <character name|none>: as picking it in the dropdown."),
			[](STheatreMocapReview& R, const TArray<FString>& Args)
			{
				if (Args.Num() != 2 || !R.TwinSetTarget(Args[0], Args[1]))
				{
					UE_LOG(LogTemp, Warning, TEXT("Theatre.Mocap.Review.Target: usage <p1|p2> <Manny character name|none>."));
				}
			});
		ReviewTwin(TEXT("Theatre.Mocap.Review.Orbit"), TEXT("Theatre.Mocap.Review.Orbit <degrees>: turns Review's Theatre view (Perspective) around the previewed character(s)."),
			[](STheatreMocapReview& R, const TArray<FString>& Args) { R.TwinOrbit(Args.IsEmpty() ? 10.f : FCString::Atof(*Args[0])); });
		ReviewTwin(TEXT("Theatre.Mocap.Review.Name"), TEXT("Theatre.Mocap.Review.Name <text>: the export name after mocap_."),
			[](STheatreMocapReview& R, const TArray<FString>& Args) { if (!Args.IsEmpty()) { R.TwinSetExportName(Args[0]); } });
		ReviewTwin(TEXT("Theatre.Mocap.Review.Apply"), TEXT("Presses Review's Apply."),
			[](STheatreMocapReview& R, const TArray<FString>&) { R.TwinApply(); });
		ReviewTwin(TEXT("Theatre.Mocap.Review.Export"), TEXT("Presses Review's Export (writes the copy into the shot, closes Review)."),
			[](STheatreMocapReview& R, const TArray<FString>&) { R.TwinExport(); });

		ReviewCommands.Add(MakeUnique<FAutoConsoleCommand>(TEXT("Theatre.Mocap.Video.Solve"),
			TEXT("Presses Solve in the open Video step (the checks, the cards, then the solve)."),
			FConsoleCommandDelegate::CreateLambda([this]()
			{
				TSharedPtr<STheatreMocapVideoStep> Step = Launcher ? Launcher->GetOpenVideoStep() : nullptr;
				if (Step)
				{
					Step->TwinSolve();
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("Theatre.Mocap.Video.Solve: the Video step is not open."));
				}
			})));
		ReviewCommands.Add(MakeUnique<FAutoConsoleCommand>(TEXT("Theatre.Mocap.Card.Press"),
			TEXT("Theatre.Mocap.Card.Press <button label>: presses that button on the card on screen (e.g. Solve, Back)."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				const FString Label = FString::Join(Args, TEXT(" "));
				if (!FTheatreMocapPanelHost::Get().PressTopCardButton(Label))
				{
					UE_LOG(LogTemp, Warning, TEXT("Theatre.Mocap.Card.Press: no card on screen with a '%s' button."), *Label);
				}
			})));

		OpenCommand = MakeUnique<FAutoConsoleCommand>(
			TEXT("Theatre.Mocap.Open"),
			TEXT("Theatre.Mocap.Open <video> [people 1|2] [in seconds] [out seconds]: opens the Video step for the open shot with these filled in."),
			FConsoleCommandWithArgsDelegate::CreateLambda([this](const TArray<FString>& Args)
			{
				if (Args.IsEmpty() || !Launcher)
				{
					UE_LOG(LogTemp, Error, TEXT("Theatre.Mocap.Open <video> [people 1|2] [in seconds] [out seconds]"));
					return;
				}
				Launcher->OpenWithVideo(Args[0].TrimQuotes(), Args.IsValidIndex(1) ? FCString::Atoi(*Args[1]) : 1,
					Args.IsValidIndex(2) ? FCString::Atod(*Args[2]) : -1.0, Args.IsValidIndex(3) ? FCString::Atod(*Args[3]) : -1.0);
			}));
		CancelCommand = MakeUnique<FAutoConsoleCommand>(
			TEXT("Theatre.Mocap.Cancel"),
			TEXT("Stops the running mocap solve. Nothing is written."),
			FConsoleCommandDelegate::CreateLambda([this]()
			{
				if (Launcher)
				{
					Launcher->CancelRunning();
				}
			}));
		ReviewCommand = MakeUnique<FAutoConsoleCommand>(
			TEXT("Theatre.Mocap.Review"),
			TEXT("Theatre.Mocap.Review <take folder>: reopens Review for a Mocap take (.../takes/mocap/mocap_v001) of the open shot."),
			FConsoleCommandWithArgsDelegate::CreateLambda([this](const TArray<FString>& Args)
			{
				if (Launcher && !Args.IsEmpty())
				{
					Launcher->OpenReviewFromFolder(FString::Join(Args, TEXT(" ")));
				}
			}));
	}

	virtual void ShutdownModule() override
	{
		SolveCommand.Reset();
		CancelCommand.Reset();
		ReviewCommand.Reset();
		OpenCommand.Reset();
		ReviewCommands.Reset();
		if (Launcher)
		{
			IModularFeatures::Get().UnregisterModularFeature(ITheatreMocapLauncher::GetModularFeatureName(), Launcher.Get());
			Launcher.Reset();
		}
	}

private:
	TUniquePtr<FTheatreMocapLauncher> Launcher;
	TUniquePtr<FAutoConsoleCommand> SolveCommand;
	TUniquePtr<FAutoConsoleCommand> CancelCommand;
	TUniquePtr<FAutoConsoleCommand> ReviewCommand;
	TUniquePtr<FAutoConsoleCommand> OpenCommand;
	TArray<TUniquePtr<FAutoConsoleCommand>> ReviewCommands;
};

IMPLEMENT_MODULE(FTheatreMocapEditorModule, TheatreMocapEditor)
