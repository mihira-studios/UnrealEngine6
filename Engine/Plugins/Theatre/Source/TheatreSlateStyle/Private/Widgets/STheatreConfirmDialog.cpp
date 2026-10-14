// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreConfirmDialog.h"

#include "FTheatreAppStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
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
}

void STheatreConfirmDialog::Construct(const FArguments& InArgs)
{
	ParentWindow = InArgs._ParentWindow;

	const FLinearColor ConfirmColor = FTheatreAppStyle::Get().GetColor(
		InArgs._bDestructive ? "Theatre.Colours.Destructive" : "Theatre.Colours.Accent");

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
					+SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(STheatreIconButton)
						.Width(TheatreConfirmDialogStyles::CancelWidth)
						.Height(TheatreConfirmDialogStyles::ButtonHeight)
						.Label(NSLOCTEXT("TheatreConfirmDialog", "Cancel", "Cancel"))
						.CornerRadius(TheatreConfirmDialogStyles::ButtonRadius)
						.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
						.OnClicked_Lambda([this]()
						{
							Close(false);
							return FReply::Handled();
						})
					]
					+SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STheatreIconButton)
						.Width(TheatreConfirmDialogStyles::ConfirmWidth)
						.Height(TheatreConfirmDialogStyles::ButtonHeight)
						.Label(InArgs._ConfirmLabel)
						.CornerRadius(TheatreConfirmDialogStyles::ButtonRadius)
						.DefaultBtnColor(ConfirmColor)
						.OnClicked_Lambda([this]()
						{
							Close(true);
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
		Close(false);
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void STheatreConfirmDialog::Close(bool bInConfirmed)
{
	bConfirmed = bInConfirmed;
	if (const TSharedPtr<SWindow> Window = ParentWindow.Pin())
	{
		Window->RequestDestroyWindow();
	}
}

bool STheatreConfirmDialog::Ask(const FText& WindowTitle, const FText& Title, const FText& Message, const FText& ConfirmLabel, bool bDestructive)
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
		.bDestructive(bDestructive);

	Window->SetContent(Dialog);
	Window->SetWidgetToFocusOnActivate(Dialog);

	// Same modal setup as the Add Shot dialog; blocks until the window is destroyed.
	FSlateApplication::Get().AddModalWindow(Window, nullptr, false);
	return Dialog->WasConfirmed();
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
