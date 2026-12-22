// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreConfirmDialog.h"

#include "FTheatreAppStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace TheatreConfirmDialogStyles
{
	constexpr float PanelPadding = 28.f;
	constexpr float ContentWidth = 404.f;
	constexpr float ButtonHeight = 34.f;
	constexpr float ButtonRadius = 6.f;
	constexpr float CancelWidth = 90.f;
	constexpr float ConfirmWidth = 120.f;
	/** Both action buttons, when there are two: room for labels like "Discard and Close". */
	constexpr float ChoiceWidth = 140.f;
	constexpr float ButtonGap = 8.f;
}

void STheatreConfirmDialog::Construct(const FArguments& InArgs)
{
	ParentWindow = InArgs._ParentWindow;

	const FLinearColor ConfirmColor = FTheatreAppStyle::Get().GetColor(
		InArgs._bDestructive ? "Theatre.Colours.Destructive" : "Theatre.Colours.Accent");
	const bool bHasSecondary = !InArgs._SecondaryLabel.IsEmpty();
	const float ActionWidth = bHasSecondary ? TheatreConfirmDialogStyles::ChoiceWidth : TheatreConfirmDialogStyles::ConfirmWidth;
	TSharedRef<SWidget> SecondaryButton = SNullWidget::NullWidget;
	if (bHasSecondary)
	{
		SecondaryButton = SNew(STheatreIconButton)
			.Width(ActionWidth)
			.Height(TheatreConfirmDialogStyles::ButtonHeight)
			.Label(InArgs._SecondaryLabel)
			.CornerRadius(TheatreConfirmDialogStyles::ButtonRadius)
			.DefaultBtnColor(FTheatreAppStyle::Get().GetColor(
				InArgs._bSecondaryDestructive ? "Theatre.Colours.Destructive" : "Theatre.Colours.ButtonDefault"))
			.OnClicked_Lambda([this]()
			{
				Close(ETheatreConfirmChoice::Secondary);
				return FReply::Handled();
			});
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.Padding(TheatreConfirmDialogStyles::PanelPadding)
		[
			SNew(SBox)
			.WidthOverride(TheatreConfirmDialogStyles::ContentWidth)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 14.f)
				[
					SNew(STextBlock)
					.Text(InArgs._Title)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
				]
				+SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 28.f)
				[
					SNew(STextBlock)
					.Text(InArgs._Message)
					.AutoWrapText(true)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				]
				+SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot().FillWidth(1.f)
					+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, TheatreConfirmDialogStyles::ButtonGap, 0.f)
					[
						SNew(STheatreIconButton)
						.Width(TheatreConfirmDialogStyles::CancelWidth)
						.Height(TheatreConfirmDialogStyles::ButtonHeight)
						.Label(NSLOCTEXT("TheatreConfirmDialog", "Cancel", "Cancel"))
						.CornerRadius(TheatreConfirmDialogStyles::ButtonRadius)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
						.OnClicked_Lambda([this]()
						{
							Close(ETheatreConfirmChoice::Cancel);
							return FReply::Handled();
						})
					]
					+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, bHasSecondary ? TheatreConfirmDialogStyles::ButtonGap : 0.f, 0.f)
					[
						SecondaryButton
					]
					+SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STheatreIconButton)
						.Width(ActionWidth)
						.Height(TheatreConfirmDialogStyles::ButtonHeight)
						.Label(InArgs._ConfirmLabel)
						.CornerRadius(TheatreConfirmDialogStyles::ButtonRadius)
						.DefaultBtnColor(ConfirmColor)
						.OnClicked_Lambda([this]()
						{
							Close(ETheatreConfirmChoice::Confirm);
							return FReply::Handled();
						})
					]
				]
			]
		]
	];
}

FReply STheatreConfirmDialog::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		Close(ETheatreConfirmChoice::Cancel);
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void STheatreConfirmDialog::Close(ETheatreConfirmChoice InChoice)
{
	Choice = InChoice;
	if (const TSharedPtr<SWindow> Window = ParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
}

bool STheatreConfirmDialog::Ask(const FText& WindowTitle, const FText& Title, const FText& Message, const FText& ConfirmLabel, bool bDestructive)
{
	return AskChoice(WindowTitle, Title, Message, ConfirmLabel, bDestructive, FText::GetEmpty(), false) == ETheatreConfirmChoice::Confirm;
}

ETheatreConfirmChoice STheatreConfirmDialog::AskChoice(const FText& WindowTitle, const FText& Title, const FText& Message, const FText& ConfirmLabel,
	bool bDestructive, const FText& SecondaryLabel, bool bSecondaryDestructive)
{
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(WindowTitle)
		.SizingRule(ESizingRule::Autosized)
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		.IsTopmostWindow(true);

	const TSharedRef<STheatreConfirmDialog> Dialog = SNew(STheatreConfirmDialog)
		.ParentWindow(Window)
		.Title(Title)
		.Message(Message)
		.ConfirmLabel(ConfirmLabel)
		.bDestructive(bDestructive)
		.SecondaryLabel(SecondaryLabel)
		.bSecondaryDestructive(bSecondaryDestructive);

	Window->SetContent(Dialog);
	Window->SetWidgetToFocusOnActivate(Dialog);

	// Same modal setup as the Add Shot dialog; blocks until the window is destroyed.
	FSlateApplication::Get().AddModalWindow(Window, nullptr, false);
	return Dialog->GetChoice();
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
