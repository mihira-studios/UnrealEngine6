// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STheatreMocapVideoStep.h"

#include "TheatreMocapUtils.h"
#include "Widgets/STheatreMocapTrimBar.h"
#include "Widgets/STheatreMocapVideoView.h"
#include "Widgets/TheatreMocapUi.h"

#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

using namespace TheatreMocapUi;

namespace
{
	constexpr double ShotFps = 24.0;

	FString Seconds(double S) { return FString::Printf(TEXT("%.1f s"), S); }

	double ParseSeconds(const FText& Text, double Fallback)
	{
		FString S = Text.ToString().TrimStartAndEnd();
		S.RemoveFromEnd(TEXT("s"));
		S.TrimEndInline();
		return S.IsNumeric() ? FCString::Atod(*S) : Fallback;
	}
}

void STheatreMocapVideoStep::Construct(const FArguments& InArgs)
{
	Spec = InArgs._Spec;
	ShotEndFrame = InArgs._ShotEndFrame;
	OnSolve = InArgs._OnSolve;
	OnCancel = InArgs._OnCancel;
	NextTakeName = TheatreMocap::PredictNextTakeName(Spec.LayoutLayerPath);
	In = FMath::Max(Spec.InSeconds, 0.0);
	Out = Spec.OutSeconds;
	bRangeReady = false;

	const int32 ShotFrames = ShotEndFrame - Spec.ShotStartFrame + 1;
	const FString Subtitle = FString::Printf(TEXT("Shot %s · %d–%d · 24 fps · body only · characters picked in Review"),
		*Spec.ShotName.ToString(), Spec.ShotStartFrame, ShotEndFrame);

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Rounded(Panel(), 0.f))
		.Padding(0.f)
		[
			SNew(SVerticalBox)
			// Header
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder).BorderImage(Rounded(Panel(), 0.f)).Padding(FMargin(20.f, 12.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()[MakeText(FText::FromString(TEXT("New mocap take")), 15, Text(), true)]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)[MakeText(FText::FromString(Subtitle), 10, Muted())]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[MakeStepPills(1)]
				]
			]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(1.f)[SNew(SBorder).BorderImage(Rounded(Field(), 0.f))]]
			// Body
			+ SVerticalBox::Slot().FillHeight(1.f).Padding(20.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[MakeLeftColumn()]
				+ SHorizontalBox::Slot().FillWidth(1.f).Padding(24.f, 0.f, 0.f, 0.f)[MakeRightColumn()]
			]
			+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(1.f)[SNew(SBorder).BorderImage(Rounded(Field(), 0.f))]]
			// Footer
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder).BorderImage(Rounded(Panel(), 0.f)).Padding(FMargin(20.f, 14.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						MakeText(TAttribute<FText>::CreateLambda([this]()
						{
							return FText::FromString(Spec.People > 1
								? TEXT("Theatre saves the shot and pauses while it solves. p1 and p2 solve one after the other. Cancel any time.")
								: TEXT("Theatre saves the shot and pauses while it solves. Cancel any time."));
						}), 10, Muted(), false, true)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(10.f, 0.f, 0.f, 0.f)
					[
						MakeButton(FText::FromString(TEXT("Cancel")), EButton::Normal, FOnClicked::CreateLambda([this]()
						{
							OnCancel.ExecuteIfBound();
							return FReply::Handled();
						}), true, 36.f)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(10.f, 0.f, 0.f, 0.f)
					[
						MakeButton(FText::FromString(TEXT("Solve")), EButton::Primary,
							FOnClicked::CreateSP(this, &STheatreMocapVideoStep::OnSolveClicked),
							TAttribute<bool>::CreateSP(this, &STheatreMocapVideoStep::CanSolve), 36.f)
					]
				]
			]
		]
	];

	if (!Spec.VideoPath.IsEmpty())
	{
		Video->Open(Spec.VideoPath);
	}
}

TSharedRef<SWidget> STheatreMocapVideoStep::MakeTransportButton(const FString& Glyph, const FString& Tip, TFunction<void()> Action, float Width)
{
	return SNew(SBox).WidthOverride(Width).HeightOverride(30.f)
		[
			SNew(SButton)
			.ButtonColorAndOpacity(ButtonBg())
			.ToolTipText(FText::FromString(Tip))
			.HAlign(HAlign_Center).VAlign(VAlign_Center)
			.ContentPadding(0.f)
			.OnClicked_Lambda([Action]() { Action(); return FReply::Handled(); })
			.IsEnabled_Lambda([this]() { return Video && Video->IsReady(); })
			[
				SNew(STextBlock).Text(FText::FromString(Glyph)).Font(Font(10)).ColorAndOpacity(Text2())
			]
		];
}

TSharedRef<SWidget> STheatreMocapVideoStep::MakeLeftColumn()
{
	auto Field_ = [this](TSharedPtr<SEditableTextBox>& Box, const FString& Label, bool bIn)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)[MakeText(FText::FromString(Label), 11, Muted())]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(72.f).HeightOverride(28.f)
				[
					SAssignNew(Box, SEditableTextBox)
					.Font(Mono(10))
					.Text_Lambda([this, bIn]() { return FText::FromString(Seconds(bIn ? In : Out)); })
					.OnTextCommitted_Lambda([this, bIn](const FText& NewText, ETextCommit::Type)
					{
						if (bIn)
						{
							SetIn(ParseSeconds(NewText, In));
						}
						else
						{
							SetOut(ParseSeconds(NewText, Out));
						}
					})
				]
			];
	};

	return SNew(SBox)
		.WidthOverride(700.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).WidthOverride(700.f).HeightOverride(380.f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()[SAssignNew(Video, STheatreMocapVideoView)]
					+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(10.f)
					[
						SNew(SBorder).BorderImage(Rounded(Panel() * FLinearColor(1, 1, 1, 0.85f), 4.f)).Padding(FMargin(8.f, 3.f))
						.Visibility_Lambda([this]() { return Video && Video->IsReady() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
						[
							SNew(STextBlock).Font(Mono(9)).ColorAndOpacity(Text2())
							.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%.1f s / %.1f s"), Video->GetTime(), Video->GetDuration())); })
						]
					]
					+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(10.f)
					[
						SNew(SBorder).BorderImage(Rounded(AccentSoft() * FLinearColor(1, 1, 1, 0.9f), 4.f)).Padding(FMargin(8.f, 3.f))
						.Visibility_Lambda([this]()
						{
							const double T = Video ? Video->GetTime() : 0.0;
							return Video && Video->IsReady() && T >= In - 0.01 && T <= Out + 0.01 ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
						})
						[
							SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Hex(TEXT("#D6C8FF"))).Text(FText::FromString(TEXT("Inside the selected part")))
						]
					]
					+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(10.f)
					[
						SNew(SBorder).BorderImage(Rounded(Panel() * FLinearColor(1, 1, 1, 0.85f), 4.f)).Padding(FMargin(8.f, 3.f))
						[
							SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted())
							.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%s · preview of the part being trimmed"), *FPaths::GetCleanFilename(Spec.VideoPath))); })
						]
					]
				]
			]
			// Transport
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[MakeTransportButton(TEXT("[◀"), TEXT("Go to the in point"), [this]() { Video->Pause(); Video->Seek(In); })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[MakeTransportButton(TEXT("◀|"), TEXT("Previous frame"), [this]() { StepFrames(-1); })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
				[
					MakeTransportButton(TEXT("▶ ❚❚"), TEXT("Play / pause the selected part"), [this]()
					{
						if (Video->IsPlaying())
						{
							Video->Pause();
							return;
						}
						const double T = Video->GetTime();
						if (T < In || T >= Out - 0.02)
						{
							Video->Seek(In);
						}
						Video->Play();
					}, 48.f)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[MakeTransportButton(TEXT("|▶"), TEXT("Next frame"), [this]() { StepFrames(1); })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[MakeTransportButton(TEXT("▶]"), TEXT("Go to the out point"), [this]() { Video->Pause(); Video->Seek(Out); })]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]() { return bLoop ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bLoop = State == ECheckBoxState::Checked; })
					[
						MakeText(FText::FromString(TEXT("Loop the selected part")), 11, Text2())
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.f)[SNullWidget::NullWidget]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f)
				[
					MakeButton(FText::FromString(TEXT("Set in here")), EButton::Normal, FOnClicked::CreateLambda([this]() { SetIn(Video->GetTime()); return FReply::Handled(); }),
						TAttribute<bool>::CreateLambda([this]() { return Video->IsReady(); }), 30.f)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f)
				[
					MakeButton(FText::FromString(TEXT("Set out here")), EButton::Normal, FOnClicked::CreateLambda([this]() { SetOut(Video->GetTime()); return FReply::Handled(); }),
						TAttribute<bool>::CreateLambda([this]() { return Video->IsReady(); }), 30.f)
				]
			]
			// In / out strip
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)
			[
				SNew(STheatreMocapTrimBar)
				.RangeStart(0.0)
				.RangeEnd_Lambda([this]() { return Video && Video->IsReady() ? Video->GetDuration() : 1.0; })
				.InTime_Lambda([this]() { return In; })
				.OutTime_Lambda([this]() { return Out; })
				.Playhead_Lambda([this]() { return Video ? Video->GetTime() : 0.0; })
				.OnInChanged_Lambda([this](double T) { SetIn(T); Video->Pause(); Video->Seek(In); })
				.OnOutChanged_Lambda([this](double T) { SetOut(T); Video->Pause(); Video->Seek(Out); })
				.OnScrub_Lambda([this](double T) { Video->Pause(); Video->Seek(T); })
			]
			// In / out fields
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 10.f, 0.f)[Field_(InBox, TEXT("In"), true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 10.f, 0.f)[Field_(OutBox, TEXT("Out"), false)]
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(SBorder).BorderImage(Rounded(AccentSoft(), 6.f)).Padding(FMargin(10.f, 6.f))
					[
						SNew(STextBlock).Font(Font(11)).ColorAndOpacity(Text()).Text(this, &STheatreMocapVideoStep::SelectedText)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(10.f, 0.f, 0.f, 0.f)
				[
					MakeButton(FText::FromString(TEXT("Fit to shot")), EButton::Normal, FOnClicked::CreateLambda([this]()
					{
						const double ShotSeconds = (ShotEndFrame - Spec.ShotStartFrame + 1) / ShotFps;
						SetOut(FMath::Min(In + ShotSeconds, Video->GetDuration()));
						return FReply::Handled();
					}), TAttribute<bool>::CreateLambda([this]() { return Video->IsReady(); }), 28.f)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
			[
				MakeText(TAttribute<FText>::CreateLambda([this]()
				{
					return FText::FromString(FString::Printf(TEXT("Only the selected part is solved. Longer than the shot is fine: the take runs past %d and the timeline shows where."), ShotEndFrame));
				}), 10, Muted(), false, true)
			]
		];
}

TSharedRef<SWidget> STheatreMocapVideoStep::MakeRightColumn()
{
	auto PeopleButton = [this](int32 Count, const FString& Label)
	{
		return SNew(SBox).HeightOverride(30.f)
			[
				SNew(SButton)
				.ButtonColorAndOpacity_Lambda([this, Count]() { return Spec.People == Count ? FSlateColor(Accent()) : FSlateColor(ButtonBg()); })
				.HAlign(HAlign_Center).VAlign(VAlign_Center)
				.OnClicked_Lambda([this, Count]() { Spec.People = Count; return FReply::Handled(); })
				[
					SNew(STextBlock).Text(FText::FromString(Label)).Font(Font(11, true))
					.ColorAndOpacity_Lambda([this, Count]() { return FSlateColor(Spec.People == Count ? FLinearColor::White : Text2()); })
				]
			];
	};

	auto Fact = [](const FString& Key, TAttribute<FText> Value)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(96.f)[MakeText(FText::FromString(Key), 11, Muted())]]
			+ SHorizontalBox::Slot().FillWidth(1.f)[MakeText(Value, 11, Text())];
	};

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[MakeSectionLabel(TEXT("VIDEO"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SBorder).BorderImage(Rounded(Field(), 6.f)).Padding(FMargin(12.f, 10.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeText(TAttribute<FText>::CreateLambda([this]() { return FText::FromString(FPaths::GetCleanFilename(Spec.VideoPath)); }), 12, Text(), true)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
					[
						SNew(STextBlock).Font(Mono(9)).ColorAndOpacity(Muted()).AutoWrapText(true)
						.Text_Lambda([this]() { return FText::FromString(FPaths::GetPath(Spec.VideoPath).Replace(TEXT("/"), TEXT("\\")) + TEXT("\\")); })
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.f, 0.f, 0.f, 0.f)
				[
					MakeButton(FText::FromString(TEXT("Change...")), EButton::Normal, FOnClicked::CreateLambda([this]() { ChooseVideo(); return FReply::Handled(); }), true, 28.f)
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(2.f, 8.f, 0.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				Fact(TEXT("Size"), TAttribute<FText>::CreateLambda([this]()
				{
					const FIntPoint D = Video ? Video->GetDimensions() : FIntPoint::ZeroValue;
					return FText::FromString(D.X > 0 ? FString::Printf(TEXT("%d × %d"), D.X, D.Y) : FString(TEXT("—")));
				}))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				Fact(TEXT("Frame rate"), TAttribute<FText>::CreateLambda([this]()
				{
					const double Fps = Video ? Video->GetFrameRate() : 0.0;
					if (Fps <= 0.0)
					{
						return FText::FromString(TEXT("—"));
					}
					return FText::FromString(FMath::IsNearlyEqual(Fps, ShotFps, 0.01)
						? FString(TEXT("24 fps, as the shot"))
						: FString::Printf(TEXT("%s fps → resampled to 24"), *FString::SanitizeFloat(FMath::RoundToDouble(Fps * 100.0) / 100.0)));
				}))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				Fact(TEXT("Length"), TAttribute<FText>::CreateLambda([this]()
				{
					return FText::FromString(Video && Video->IsReady() ? Seconds(Video->GetDuration()) : FString(TEXT("—")));
				}))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 18.f, 0.f, 0.f)[MakeSectionLabel(TEXT("PERFORMERS"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)[PeopleButton(1, TEXT("One person"))]
			+ SHorizontalBox::Slot().FillWidth(1.f)[PeopleButton(2, TEXT("Two people"))]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			MakeText(TAttribute<FText>::CreateLambda([this]()
			{
				return FText::FromString(Spec.People > 1
					? TEXT("Both are found on the shared tracking server first; everyone else is painted out of each one's video.")
					: TEXT("The video as it is: no tracking server."));
			}), 10, Muted(), false, true)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 18.f, 0.f, 0.f)[MakeSectionLabel(TEXT("WRITES"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SBorder).BorderImage(Rounded(Field(), 6.f)).Padding(FMargin(12.f, 10.f))
			[
				SNew(STextBlock).Font(Mono(9)).ColorAndOpacity(Text2()).AutoWrapText(true)
				.Text(this, &STheatreMocapVideoStep::WritesText)
			]
		];
}

void STheatreMocapVideoStep::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (!Video || !Video->IsReady())
	{
		return;
	}
	if (!bRangeReady)
	{
		bRangeReady = true;
		const double Duration = Video->GetDuration();
		In = FMath::Clamp(In, 0.0, Duration);
		Out = Out > In ? FMath::Min(Out, Duration) : Duration;
		Video->Seek(In);
	}
	if (Video->IsPlaying() && Video->GetTime() >= Out)
	{
		if (bLoop)
		{
			Video->Seek(In);
		}
		else
		{
			Video->Pause();
			Video->Seek(Out);
		}
	}
}

bool STheatreMocapVideoStep::ChooseVideo()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		return false;
	}
	void* ParentHandle = nullptr;
	if (const TSharedPtr<SWindow> Parent = FSlateApplication::Get().FindWidgetWindow(AsShared()); Parent && Parent->GetNativeWindow())
	{
		ParentHandle = Parent->GetNativeWindow()->GetOSWindowHandle();
	}
	TArray<FString> Files;
	const FString StartDir = Spec.VideoPath.IsEmpty() ? FString() : FPaths::GetPath(Spec.VideoPath);
	if (!DesktopPlatform->OpenFileDialog(ParentHandle, TEXT("Video of the performers"), StartDir, FString(),
		TEXT("Video (*.mp4, *.mov)|*.mp4;*.mov"), EFileDialogFlags::None, Files) || Files.IsEmpty())
	{
		return false;
	}
	Spec.VideoPath = FPaths::ConvertRelativePathToFull(Files[0]);
	In = 0.0;
	Out = -1.0;
	bRangeReady = false;
	Video->Open(Spec.VideoPath);
	return true;
}

double STheatreMocapVideoStep::FrameStep() const
{
	const double Fps = Video ? Video->GetFrameRate() : 0.0;
	return Fps > 0.0 ? 1.0 / Fps : 1.0 / 30.0;
}

void STheatreMocapVideoStep::StepFrames(int32 Frames)
{
	Video->Pause();
	Video->Seek(Video->GetTime() + Frames * FrameStep());
}

void STheatreMocapVideoStep::SetIn(double Value)
{
	In = FMath::Clamp(Value, 0.0, FMath::Max(Out - 0.2, 0.0));
}

void STheatreMocapVideoStep::SetOut(double Value)
{
	const double Duration = Video && Video->IsReady() ? Video->GetDuration() : Value;
	Out = FMath::Clamp(Value, In + 0.2, Duration);
}

int32 STheatreMocapVideoStep::SelectedShotFrames() const
{
	return FMath::Max(0, FMath::RoundToInt32((Out - In) * ShotFps));
}

FText STheatreMocapVideoStep::SelectedText() const
{
	if (!Video || !Video->IsReady())
	{
		return FText::FromString(TEXT("Waiting for the video..."));
	}
	const int32 Frames = SelectedShotFrames();
	return FText::FromString(FString::Printf(TEXT("Selected %.1f s → %d frames on the shot, %d–%d"),
		Out - In, Frames, Spec.ShotStartFrame, Spec.ShotStartFrame + Frames - 1));
}

FText STheatreMocapVideoStep::WritesText() const
{
	const FString Prefix = FString::Printf(TEXT("%s_%s"), *TheatreMocap::FilePrefixFromLayout(Spec.LayoutLayerPath), *NextTakeName);
	FString Lines = FString::Printf(TEXT(".../%s/takes/mocap/%s/\n"), *Spec.ShotName.ToString(), *NextTakeName);
	Lines += FString::Printf(TEXT("%s_p1.usda\n"), *Prefix);
	if (Spec.People > 1)
	{
		Lines += FString::Printf(TEXT("%s_p2.usda\n"), *Prefix);
	}
	Lines += FString::Printf(TEXT("source/%s · report.json"), *FPaths::GetCleanFilename(Spec.VideoPath));
	return FText::FromString(Lines);
}

bool STheatreMocapVideoStep::CanSolve() const
{
	return Video && Video->IsReady() && bRangeReady && Out - In >= 0.5;
}

FReply STheatreMocapVideoStep::OnSolveClicked()
{
	if (!CanSolve())
	{
		return FReply::Handled();
	}
	Video->Pause();
	FTheatreMocapJobSpec Out_ = Spec;
	// The whole video selected = no trim; the tool then reads the file as it is.
	const double Duration = Video->GetDuration();
	Out_.InSeconds = In <= 0.0005 ? -1.0 : In;
	Out_.OutSeconds = Out >= Duration - 0.0005 ? -1.0 : Out;
	OnSolve.ExecuteIfBound(Out_);
	return FReply::Handled();
}
