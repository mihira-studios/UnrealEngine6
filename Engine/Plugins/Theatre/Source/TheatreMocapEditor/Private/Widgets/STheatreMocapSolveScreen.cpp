// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STheatreMocapSolveScreen.h"

#include "TheatreMocapJob.h"
#include "TheatreMocapUtils.h"
#include "Widgets/TheatreMocapUi.h"

#include "Misc/Paths.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

using namespace TheatreMocapUi;

void STheatreMocapSolveScreen::Construct(const FArguments& InArgs)
{
	Job = InArgs._Job;
	TakeDisplayName = InArgs._TakeDisplayName;
	const FTheatreMocapJobSpec& Spec = Job->GetSpec();
	FTheatreMocapJob::GetStageWeights(Spec.People, Weights);

	FString Range;
	if (Spec.InSeconds >= 0.0 || Spec.OutSeconds >= 0.0)
	{
		Range = FString::Printf(TEXT(", %.1f–%s"), FMath::Max(Spec.InSeconds, 0.0),
			Spec.OutSeconds >= 0.0 ? *FString::Printf(TEXT("%.1f s"), Spec.OutSeconds) : TEXT("end"));
	}
	FString Subtitle = FString::Printf(TEXT("Shot %s · %s%s · %d performer%s"), *Spec.ShotName.ToString(),
		*FPaths::GetCleanFilename(Spec.VideoPath), *Range, Spec.People, Spec.People > 1 ? TEXT("s") : TEXT(""));
	if (Spec.InSeconds >= 0.0 && Spec.OutSeconds > Spec.InSeconds)
	{
		Subtitle += FString::Printf(TEXT(" · %d frames"), FMath::RoundToInt32((Spec.OutSeconds - Spec.InSeconds) * 24.0));
	}

	TSharedRef<SHorizontalBox> Stages = SNew(SHorizontalBox);
	const bool bTwo = Spec.People > 1;
	struct FStageText { int32 Index; const TCHAR* Name; FString Caption; };
	TArray<FStageText> Shown;
	Shown.Add({ 0, TEXT("Prepare"), TEXT("Save shot · trim video · start solver") });
	if (bTwo)
	{
		Shown.Add({ 1, TEXT("Track body"), TEXT("Find p1 and p2, paint the others out") });
	}
	Shown.Add({ 2, TEXT("Solve body"), TEXT("Fit Manny's 161 joints to the video") });
	Shown.Add({ 3, TEXT("Write take"), bTwo ? FString(TEXT("Manny · p1, p2 USD")) : FString(TEXT("Manny USD")) });
	// Display widths (canvas C2): 20 / 25 / 45 / 10 with tracking, else 20 / 70 / 10.
	const TArray<float> Widths = bTwo ? TArray<float>{ 20.f, 25.f, 45.f, 10.f } : TArray<float>{ 20.f, 70.f, 10.f };
	for (int32 Index = 0; Index < Shown.Num(); ++Index)
	{
		Stages->AddSlot().FillWidth(Widths[Index]).Padding(Index > 0 ? 4.f : 0.f, 0.f, 0.f, 0.f)
		[
			MakeStage(Shown[Index].Index, Shown[Index].Name, Shown[Index].Caption)
		];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Rounded(Dialog(), 0.f))
		.Padding(0.f)
		[
			SNew(SVerticalBox)
			// "Theatre is paused" strip
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder).BorderImage(Rounded(Hex(TEXT("#1D1A2E")), 0.f, Hex(TEXT("#5B4A9E")), 1.f)).Padding(FMargin(16.f, 10.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						MakeText(FText::FromString(TEXT("❚❚")), 11, AccentText(), true)
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						MakeText(FText::FromString(TEXT("Theatre is paused for a mocap solve.")), 11, Text(), true)
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						MakeText(FText::FromString(FString::Printf(TEXT("Shot %s is saved. Editing, playback, rendering and recording come back when it finishes."),
							*Spec.ShotName.ToString())), 10, Text2(), false, true)
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(24.f, 20.f, 24.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[MakeText(FText::FromString(FString::Printf(TEXT("Solving %s"), *TakeDisplayName)), 16, Text(), true)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f)[MakeText(FText::FromString(Subtitle), 10, Muted())]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[MakeStepPills(2)]
			]
			// Percent, detail, elapsed
			+ SVerticalBox::Slot().AutoHeight().Padding(24.f, 36.f, 24.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Bottom).Padding(0.f, 0.f, 14.f, 0.f)
				[
					SNew(STextBlock).Font(Font(26, true)).ColorAndOpacity(Text())
					.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%.0f%%"), Job->GetProgress().Percent)); })
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Bottom).Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock).Font(Font(11)).ColorAndOpacity(Text2())
					.Text_Lambda([this]()
					{
						static const TCHAR* Names[] = { TEXT("Preparing"), TEXT("Tracking body"), TEXT("Solving body"), TEXT("Writing take") };
						const FTheatreMocapProgress& P = Job->GetProgress();
						return FText::FromString(FString::Printf(TEXT("%s · %s"), Names[static_cast<int32>(P.Stage)], *P.Detail));
					})
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Bottom).Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted())
					.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("elapsed %s"), *TheatreMocap::FormatClock(Job->GetProgress().ElapsedSeconds))); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(24.f, 12.f, 24.f, 0.f)[Stages]
			// Stalled (C4 "solve has stalled")
			+ SVerticalBox::Slot().AutoHeight().Padding(24.f, 14.f, 24.f, 0.f)
			[
				SNew(SBorder)
				.BorderImage(Rounded(Hex(TEXT("#2A2212")), 6.f, Hex(TEXT("#6B4E16")), 1.f))
				.Padding(FMargin(12.f, 8.f))
				.Visibility_Lambda([this]() { return Job->GetProgress().bStalled ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					MakeText(FText::FromString(TEXT("No progress for 2 min. The computer is likely out of free memory and swapping to disk. Closing other apps may let it continue; or cancel.")),
						10, Warn(), false, true)
				]
			]
			+ SVerticalBox::Slot().FillHeight(1.f)[SNullWidget::NullWidget]
			// Footer
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(1.f)[SNew(SBorder).BorderImage(Rounded(Divider(), 0.f))]]
			+ SVerticalBox::Slot().AutoHeight().Padding(24.f, 12.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
				[
					MakeButton(FText::FromString(TEXT("Show log")), EButton::Normal, FOnClicked::CreateLambda([this]()
					{
						TheatreMocap::OpenPath(Job->GetToolLogPath());
						return FReply::Handled();
					}))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
				[
					MakeButton(FText::FromString(TEXT("Minimise Theatre")), EButton::Normal, FOnClicked::CreateLambda([]()
					{
						if (TSharedPtr<SWindow> Main = GetParentWindow())
						{
							Main->Minimize();
						}
						return FReply::Handled();
					}))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(8.f, 0.f)
				[
					MakeText(FText::FromString(TEXT("When it finishes, Theatre resumes by itself and opens Review.")), 10, Muted(), false, true)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					MakeButton(FText::FromString(TEXT("Cancel and unpause")), EButton::Destructive,
						FOnClicked::CreateSP(this, &STheatreMocapSolveScreen::OnCancelClicked))
				]
			]
		]
	];
}

TSharedRef<SWidget> STheatreMocapSolveScreen::MakeStage(int32 StageIndex, const FString& Name, const FString& Caption)
{
	auto State = [this, StageIndex]()
	{
		const int32 Current = static_cast<int32>(Job->GetProgress().Stage);
		return StageIndex < Current ? 2 : StageIndex == Current ? 1 : 0;   // 2 done, 1 now, 0 later
	};
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(10.f)
			[
				SNew(SProgressBar)
				.Percent_Lambda([this, StageIndex]() { const float Fill = StageFill(StageIndex); return Fill < 0.f ? TOptional<float>() : TOptional<float>(Fill); })
				.FillColorAndOpacity(Accent())
				.BackgroundImage(Rounded(Hex(TEXT("#2A2D3E")), 3.f))
				.FillImage(Rounded(FLinearColor::White, 3.f))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(STextBlock).Font(Font(11, true))
				.Text_Lambda([State]() { const int32 S = State(); return FText::FromString(S == 2 ? TEXT("✓") : S == 1 ? TEXT("●") : TEXT("○")); })
				.ColorAndOpacity_Lambda([State]() { const int32 S = State(); return FSlateColor(S == 2 ? Good() : S == 1 ? AccentText() : Faint()); })
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(STextBlock).Text(FText::FromString(Name))
				.Font_Lambda([State]() { return Font(11, State() == 1); })
				.ColorAndOpacity_Lambda([State]() { return FSlateColor(State() == 0 ? Faint() : Text()); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted())
				.Text_Lambda([this, StageIndex, State]()
				{
					const FTheatreMocapProgress& P = Job->GetProgress();
					const int32 S = State();
					if (S == 2 && P.StageSeconds[StageIndex] >= 0.0)
					{
						return FText::FromString(TheatreMocap::FormatClock(P.StageSeconds[StageIndex]));
					}
					return FText::GetEmpty();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f)
		[
			SNew(STextBlock).Text(FText::FromString(Caption)).Font(Font(9))
			.ColorAndOpacity_Lambda([State]() { return FSlateColor(State() == 1 ? Muted() : Faint()); })
		];
}

float STheatreMocapSolveScreen::StageFill(int32 StageIndex) const
{
	const FTheatreMocapProgress& P = Job->GetProgress();
	const int32 Current = static_cast<int32>(P.Stage);
	if (StageIndex < Current)
	{
		return 1.f;
	}
	if (StageIndex > Current)
	{
		return 0.f;
	}
	// The current stage: its share of the overall percent (Solve body moves with the solver's frames). A stage with
	// nothing measurable yet returns -1: the bar shows SProgressBar's sliding marquee (never a fill that grows and
	// shrinks, which reads as progress being lost), and the line above says what is happening.
	float Before = 0.f;
	for (int32 Index = 0; Index < StageIndex; ++Index)
	{
		Before += Weights[Index];
	}
	const float Own = Weights[StageIndex] > 0.f ? (P.Percent - Before) / Weights[StageIndex] : 0.f;
	if (Own > 0.01f)
	{
		return FMath::Clamp(Own, 0.f, 1.f);
	}
	return -1.f;
}

void STheatreMocapSolveScreen::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	Clock = InCurrentTime;
	if (Job && Job->IsRunning())
	{
		Job->Poll();
	}
}

FReply STheatreMocapSolveScreen::OnCancelClicked()
{
	if (!Job || !Job->IsRunning())
	{
		return FReply::Handled();
	}
	FTheatreMocapCard Card;
	Card.Kind = FTheatreMocapCard::EKind::Warning;
	Card.Title = TEXT("Cancel the solve and unpause Theatre?");
	Card.Body = FString::Printf(TEXT("%s of solving is lost. No take is written; every character keeps its current take. Theatre resumes at once."),
		*TheatreMocap::FormatDurationLong(Job->GetProgress().ElapsedSeconds));
	Card.Buttons = { { TEXT("Cancel solve"), EButton::Destructive }, { TEXT("Keep solving"), EButton::Primary } };
	TWeakPtr<FTheatreMocapJob> WeakJob = Job;
	Card.Show([WeakJob](int32 Choice)
	{
		TSharedPtr<FTheatreMocapJob> Pinned = WeakJob.Pin();
		if (Choice == 0 && Pinned && Pinned->IsRunning())
		{
			Pinned->Cancel();
		}
	});
	return FReply::Handled();
}
