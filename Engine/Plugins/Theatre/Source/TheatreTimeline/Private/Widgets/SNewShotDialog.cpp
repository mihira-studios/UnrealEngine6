// Fill out your copyright notice in the Description page of Project Settings.


#include "Widgets/SNewShotDialog.h"
#include "Systems/TheatreTimeline.h"
#include "Editor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreNumericBox.h"
#include "FTheatreAppStyle.h"

#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SNewShotDialog::Construct(const FArguments& InArgs)
{
	ParentWindow = InArgs._ParentWindow;
	DialogTitle = InArgs._Title;

	ShotName = InArgs._DefaultShotName;
	Duration = InArgs._DefaultDuration;

	ExistingShotNames = InArgs._ExistingShotNames;

	const FLinearColor LabelColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted");
	auto MakeLabel = [&](const FString& InText) -> TSharedRef<STextBlock>
		{
			return SNew(STextBlock)
				.Text(FText::FromString(InText))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(LabelColor));
		};

	// Rounded style for the Shot Name field, matching STheatreNumericBox.
	ShotNameStyle = FTheatreAppStyle::MakeRoundedInputStyle(
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"), 6.f, FMargin(10.f, 8.f));

	const FText HeadingText = DialogTitle.IsEmpty() ? FText::FromString(TEXT("Create New Shot")) : DialogTitle;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.Padding(28.f)
		[
			SNew(SBox)
			.MinDesiredWidth(460.f)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,20.f)
				[
					SNew(STextBlock)
					.Text(HeadingText)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,4.f)
				[ MakeLabel(TEXT("Shot Name")) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,6.f)
				[
					SNew(SBox)
					.WidthOverride(404.f)
					.HeightOverride(36.f)
					[
						SAssignNew(ShotNameTextBox, SEditableTextBox)
						.Style(&ShotNameStyle)
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
						.Text_Lambda([this]() {return FText::FromString(ShotName);})
						.OnTextChanged_Lambda([this](const FText& NewShotName)
						{
							ShotName = NewShotName.ToString();
						})
						.SelectAllTextWhenFocused(true)
					]
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,18.f)
				[
					// A fixed width: in an auto-sized window a wrapping text block otherwise asks for its whole sentence on one line.
					SNew(SBox)
					.WidthOverride(404.f)
					[
						SNew(STextBlock)
						.Text_Lambda([this]() { return GetNameProblem(); })
						.AutoWrapText(true)
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Destructive")))
						.Visibility_Lambda([this]()
							{
								return GetNameProblem().IsEmpty() ? EVisibility::Hidden : EVisibility::Visible;
							})
					]
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,18.f)
				[ SNew(SSeparator).Thickness(1.f) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,4.f)
				[ MakeLabel(TEXT("Duration (s)")) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,16.f)
				[
					SNew(STheatreNumericBox<float>)
					.Width(404.f)
					.Height(36.f)
					.CornerRadius(6.f)
					.AllowSpin(true)
					.Value_Lambda([this]() -> TOptional<float> { return Duration; })
					.OnValueChanged_Lambda([this](float Value)
					{
						Duration = Value;
					})
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,4.f)
				[ MakeLabel(TEXT("Start Frame")) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,16.f)
				[
					SNew(STheatreNumericBox<int32>)
					.Width(404.f)
					.Height(36.f)
					.CornerRadius(6.f)
					.AllowSpin(true)
					.IsEnabled(false)
					.Value_Lambda([this]() -> TOptional<int32> { return StartFrame; })
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,4.f)
				[ MakeLabel(TEXT("End Frame")) ]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f,0.f,0.f,30.f)
				[
					SNew(STheatreNumericBox<int32>)
					.Width(404.f)
					.Height(36.f)
					.CornerRadius(6.f)
					.AllowSpin(true)
					.Value_Lambda([this]() -> TOptional<int32> { return EndFrameValue(); })
					.OnValueChanged_Lambda([this](int32 NewEndFrame)
					{
						const int32 Frames = FMath::Max(0, NewEndFrame - StartFrame);
						Duration = Frames / FrameRate;
					})
				]
				+SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot().FillWidth(1.f)
					+SHorizontalBox::Slot().AutoWidth().Padding(0.f,0.f,8.f,0.f)
					[
						SNew(STheatreIconButton)
						.Width(90.f)
						.Height(34.f)
						.Label(FText::FromString(TEXT("Cancel")))
						.CornerRadius(6.f)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
						.OnClicked_Lambda([this] ()
						{
							bAccepted = false;
							RequestClose();
							return FReply::Handled();
						})
					]
					+SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STheatreIconButton)
						.Width(120.f)
						.Height(34.f)
						.Label(FText::FromString(TEXT("Create Shot")))
						.CornerRadius(6.f)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
						.IsEnabled_Lambda([this]()
						{
							return !ShotName.IsEmpty() && GetNameProblem().IsEmpty();
						})
						.OnClicked_Lambda([this]()
						{
							bAccepted = true;
							FText Error;
							UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
							if (Timeline)
							{
								if (!Timeline->DraftAddShot(FName(ShotName), Duration, &Error))
								{
									FNotificationInfo Info(FText::Format(NSLOCTEXT("TheatreTimeline", "AddShotFailed", "Couldn't add shot {0}: {1}"),
									   FText::FromString(ShotName), Error));
								   Info.ExpireDuration = 8.f;
								   Info.bUseSuccessFailIcons = true;
								   if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
								   {
									   Item->SetCompletionState(SNotificationItem::CS_Fail);
								   }
								}
								else
								{
									Timeline->ApplySceneDraft();
								}
							}
							RequestClose();
							return FReply::Handled();
						})
					]
				]
			]
		]
	];
}

FText SNewShotDialog::GetNameProblem() const
{
	if (ShotName.IsEmpty())
	{
		return FText::GetEmpty();
	}
	if (CheckedName.IsSet() && CheckedName.GetValue() == ShotName)
	{
		return CheckedProblem;
	}
	// A valid shot name, free of every shot, shot folder and shot asset, as DraftAddShot requires.
	const UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	CheckedName = ShotName;
	CheckedProblem = UTheatreTimeline::GetShotNameFormatProblem(ShotName);
	if (CheckedProblem.IsEmpty())
	{
		CheckedProblem = Timeline
			? Timeline->GetShotNameTakenReason(ShotName)
			: (ExistingShotNames.Contains(FName(ShotName)) ? FText::FromString(TEXT("A shot with this name already exists")) : FText::GetEmpty());
	}
	return CheckedProblem;
}

void SNewShotDialog::FocusFirstField()
{
	if (ShotNameTextBox.IsValid())
	{
		FSlateApplication::Get().SetKeyboardFocus(ShotNameTextBox, EFocusCause::SetDirectly);
	}
}

void SNewShotDialog::RequestClose()
{
	if (ParentWindow.IsValid())
	{
		ParentWindow.Pin()->RequestDestroyWindow();
	}
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
