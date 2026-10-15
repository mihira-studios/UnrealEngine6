// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/SRenameShotDialog.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreRenameShotDialog"

namespace
{
	constexpr float DialogContentWidth = 360.f;
}

void SRenameShotDialog::Construct(const FArguments& InArgs, UTheatreShots* InShot)
{
	ParentWindow = InArgs._ParentWindow;
	WeakShot = InShot;
	NewName = InShot ? InShot->ShotName.ToString() : FString();

	NameStyle = FTheatreAppStyle::MakeRoundedInputStyle(
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"), 6.f, FMargin(10.f, 8.f));

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.Padding(28.f)
		[
			// A fixed width: in an auto-sized window a wrapping text block otherwise asks for its whole sentence on one line.
			SNew(SBox)
			.WidthOverride(DialogContentWidth)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 20.f)
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("Heading", "Rename {0}"), FText::FromString(NewName)))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("NameLabel", "New Name"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
				[
					SNew(SBox)
					.HeightOverride(36.f)
					[
						SAssignNew(NameTextBox, SEditableTextBox)
						.Style(&NameStyle)
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
						.Text_Lambda([this]() { return FText::FromString(NewName); })
						.OnTextChanged_Lambda([this](const FText& Text) { NewName = Text.ToString(); })
						.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type Commit)
						{
							NewName = Text.ToString();
							if (Commit == ETextCommit::OnEnter && GetProblem().IsEmpty())
							{
								OnRenameClicked();
							}
						})
						.SelectAllTextWhenFocused(true)
					]
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 18.f)
				[
					SNew(STextBlock)
					.Text(this, &SRenameShotDialog::GetProblem)
					.AutoWrapText(true)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Destructive")))
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 24.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Body", "When you apply your scene edits, its folder, its shot-named files and its asset take the new name. Other shots that use files inside its folder will not find them under the new name."))
					.AutoWrapText(true)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				]
				+SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot().FillWidth(1.f)
					+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(STheatreIconButton)
						.Width(90.f)
						.Height(34.f)
						.Label(LOCTEXT("Cancel", "Cancel"))
						.CornerRadius(6.f)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
						.OnClicked_Lambda([this]()
						{
							RequestClose();
							return FReply::Handled();
						})
					]
					+SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STheatreIconButton)
						.Width(120.f)
						.Height(34.f)
						.Label(LOCTEXT("Rename", "Rename"))
						.CornerRadius(6.f)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
						.IsEnabled_Lambda([this]() { return GetProblem().IsEmpty(); })
						.OnClicked(this, &SRenameShotDialog::OnRenameClicked)
					]
				]
			]
		]
	];

	if (NameTextBox.IsValid())
	{
		FSlateApplication::Get().SetKeyboardFocus(NameTextBox, EFocusCause::SetDirectly);
	}
}

FText SRenameShotDialog::GetProblem() const
{
	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	FText Reason;
	if (TSS && !TSS->CanRenameShot(WeakShot.Get(), NewName, &Reason))
	{
		return Reason;
	}
	return FText::GetEmpty();
}

FReply SRenameShotDialog::OnRenameClicked()
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	FText Error;
	if (TSS && WeakShot.IsValid() && !TSS->DraftRenameShot(WeakShot.Get(), NewName, &Error))
	{
		FNotificationInfo Info(FText::Format(LOCTEXT("RenameFailed", "Couldn't rename {0}: {1}"), FText::FromName(WeakShot->ShotName), Error));
		Info.ExpireDuration = 8.f;
		Info.bUseSuccessFailIcons = true;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(SNotificationItem::CS_Fail);
		}
	}
	RequestClose();
	return FReply::Handled();
}

void SRenameShotDialog::RequestClose()
{
	if (TSharedPtr<SWindow> Window = ParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
}

#undef LOCTEXT_NAMESPACE
