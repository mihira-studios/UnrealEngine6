// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraConsoleSheetHost.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Sheets/SCameraSheetAdvanced.h"
#include "Widgets/Sheets/SCameraSheetBodySensor.h"
#include "Widgets/Sheets/SCameraSheetDeliveryAspect.h"
#include "Widgets/Sheets/SCameraSheetDirection.h"
#include "Widgets/Sheets/SCameraSheetFocus.h"
#include "Widgets/Sheets/SCameraSheetGuides.h"
#include "Widgets/Sheets/SCameraSheetShot.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraConsoleSheetHost"

void SCameraConsoleSheetHost::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
	DesiredWidth = InArgs._DesiredWidth;
	ChildSlot[ BuildContent() ];
}

TSharedRef<SWidget> SCameraConsoleSheetHost::BuildContent()
{
	return SNew(SBox)
		.Visibility_Lambda([this]() { return ActiveSheet == EConsoleSheet::None ? EVisibility::Collapsed : EVisibility::Visible; })
		.WidthOverride(DesiredWidth)
		[
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
			.Padding(FMargin(14.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 11.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(STextBlock)
						.Text_Lambda([this]() { return GetTitle(); })
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text_Lambda([this]() { return GetHint(); })
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
					]
					+ SHorizontalBox::Slot().FillWidth(1.f)
					[
						SNullWidget::NullWidget
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(24.f)
						.Height(24.f)
						// Per explicit user request: rounded rectangle, not the circle a radius equal to
						// half the button's own size (12) would draw here -- matches every other icon
						// button in the camera console.
						.CornerRadius(6.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
						.OnClicked(this, &SCameraConsoleSheetHost::OnCloseClicked)
					]
				]
				// AutoHeight, no scroll box -- per explicit user request, the sheet's height matches
				// its active sheet's own natural content height exactly (SWidgetSwitcher's desired
				// size already tracks only the currently-shown slot), so it never clips into a
				// scrollbar. Mounted in a VAlign_Bottom overlay slot (SCameraConsoleViewfinder), this
				// makes the whole sheet grow UPWARD from a fixed bottom edge as its content's height
				// changes -- a "drop up" effect, the bottom-anchored mirror of a dropdown.
				+ SVerticalBox::Slot().AutoHeight()
				[
					SAssignNew(Switcher, SWidgetSwitcher)
					.WidgetIndex_Lambda([this]() { return ActiveSheet == EConsoleSheet::None ? 0 : (int32)ActiveSheet - 1; })
					+ SWidgetSwitcher::Slot()[ SNew(SCameraSheetBodySensor, State.ToSharedRef()) ]
					+ SWidgetSwitcher::Slot()[ SNew(SCameraSheetDeliveryAspect, State.ToSharedRef()) ]
					+ SWidgetSwitcher::Slot()[ SNew(SCameraSheetGuides, State.ToSharedRef()) ]
					+ SWidgetSwitcher::Slot()[ SNew(SCameraSheetFocus, State.ToSharedRef()) ]
					+ SWidgetSwitcher::Slot()[ SNew(SCameraSheetDirection, State.ToSharedRef()) ]
					+ SWidgetSwitcher::Slot()[ SNew(SCameraSheetShot, State.ToSharedRef()) ]
					+ SWidgetSwitcher::Slot()[ SNew(SCameraSheetAdvanced, State.ToSharedRef()) ]
				]
			]
		];
}

FReply SCameraConsoleSheetHost::OnCloseClicked()
{
	CloseSheet();
	return FReply::Handled();
}

void SCameraConsoleSheetHost::ToggleSheet(EConsoleSheet Sheet)
{
	ActiveSheet = (ActiveSheet == Sheet) ? EConsoleSheet::None : Sheet;
}

void SCameraConsoleSheetHost::CloseSheet()
{
	ActiveSheet = EConsoleSheet::None;
}

void SCameraConsoleSheetHost::SetState(TSharedRef<FCameraConsoleState> InState)
{
	State = InState;
	ActiveSheet = EConsoleSheet::None;
	ChildSlot[ BuildContent() ];
}

FText SCameraConsoleSheetHost::GetTitle() const
{
	switch (ActiveSheet)
	{
	case EConsoleSheet::BodySensor:     return LOCTEXT("TitleBodySensor", "BODY & SENSOR");
	case EConsoleSheet::DeliveryAspect: return LOCTEXT("TitleDeliveryAspect", "DELIVERY ASPECT");
	case EConsoleSheet::Guides:         return LOCTEXT("TitleGuides", "GUIDES");
	// Per explicit user request: matches the control stack's own "Mode" chip (SCameraConsoleControlStack
	// -- GetModeChipText, "Mode: M"/"Mode: T") that opens this sheet, rather than the old "FOCUS" title,
	// which underclaimed what's actually in here (Manual/Tracking mode, Focus Lock AND Look Lock, the
	// target offset sliders).
	case EConsoleSheet::Focus:          return LOCTEXT("TitleFocus", "MODE");
	case EConsoleSheet::Direction:      return LOCTEXT("TitleDirection", "CAMERA DIRECTION");
	case EConsoleSheet::Shot:           return LOCTEXT("TitleShot", "CONTROLLER SETTINGS");
	case EConsoleSheet::Advanced:       return LOCTEXT("TitleAdvanced", "ADVANCED SETTINGS");
	default:                            return FText::GetEmpty();
	}
}

FText SCameraConsoleSheetHost::GetHint() const
{
	switch (ActiveSheet)
	{
	case EConsoleSheet::BodySensor:     return LOCTEXT("HintBodySensor", "pick a body, then its mode");
	case EConsoleSheet::DeliveryAspect: return LOCTEXT("HintDeliveryAspect", "select any number, or none");
	case EConsoleSheet::Guides:         return LOCTEXT("HintGuides", "stack any number");
	case EConsoleSheet::Focus:          return LOCTEXT("HintFocus", "manual or tracking, locks & offset");
	case EConsoleSheet::Direction:      return LOCTEXT("HintDirection", "drag a value or step it");
	case EConsoleSheet::Shot:           return LOCTEXT("HintShot", "rewires the sticks (later)");
	case EConsoleSheet::Advanced:       return LOCTEXT("HintAdvanced", "axis limits · overlay look");
	default:                            return FText::GetEmpty();
	}
}

#undef LOCTEXT_NAMESPACE
