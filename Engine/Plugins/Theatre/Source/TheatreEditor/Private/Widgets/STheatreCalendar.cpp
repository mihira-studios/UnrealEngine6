// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreCalendar.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreCalendar"

namespace
{
	const TCHAR* MonthNames[] = {TEXT("January"), TEXT("February"), TEXT("March"), TEXT("April"), TEXT("May"), TEXT("June"),
		TEXT("July"), TEXT("August"), TEXT("September"), TEXT("October"), TEXT("November"), TEXT("December")};
	const TCHAR* WeekdayNames[] = {TEXT("Mo"), TEXT("Tu"), TEXT("We"), TEXT("Th"), TEXT("Fr"), TEXT("Sa"), TEXT("Su")};
}

void STheatreCalendar::Construct(const FArguments& InArgs)
{
	Selected = InArgs._Date;
	ShownYear = Selected.GetYear();
	ShownMonth = Selected.GetMonth();
	OnDatePicked = InArgs._OnDatePicked;

	const ISlateStyle& Style = FTheatreAppStyle::Get();
	DayStyle = FTheatreAppStyle::MakeFlatButtonStyle(Style.GetColor("Theatre.Colours.ButtonDefault"), FTheatreAppStyle::InputCornerRadius);
	SelectedDayStyle = FTheatreAppStyle::MakeRoundedButtonStyle(Style.GetColor("Theatre.Colours.Accent"), FTheatreAppStyle::InputCornerRadius);
	NavStyle = DayStyle;

	const FSlateFontInfo Font = Style.GetFontStyle("Theatre.Font.Body");
	const FSlateColor Primary(Style.GetColor("Theatre.Colours.TextPrimary"));
	const FSlateColor Secondary(Style.GetColor("Theatre.Colours.TextSecondary"));

	auto NavButton = [this, Font, Secondary](const TCHAR* Label, FText ToolTip, int32 Months) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ButtonStyle(&NavStyle)
			.ContentPadding(FMargin(6.f, 2.f))
			.IsFocusable(false)
			.ToolTipText(ToolTip)
			.OnClicked_Lambda([this, Months]()
			{
				Shift(Months);
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Font(Font)
				.ColorAndOpacity(Secondary)
			];
	};

	TSharedRef<SUniformGridPanel> Weekdays = SNew(SUniformGridPanel).MinDesiredSlotWidth(30.f);
	for (int32 Column = 0; Column < UE_ARRAY_COUNT(WeekdayNames); ++Column)
	{
		Weekdays->AddSlot(Column, 0)
			.HAlign(HAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(WeekdayNames[Column]))
				.Font(Font)
				.ColorAndOpacity(Secondary)
			];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("Theatre.Toast.Background"))
		.Padding(FMargin(8.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[NavButton(TEXT("<<"), LOCTEXT("PreviousYear", "Previous year"), -12)]
				+ SHorizontalBox::Slot().AutoWidth()[NavButton(TEXT("<"), LOCTEXT("PreviousMonth", "Previous month"), -1)]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &STheatreCalendar::GetHeading)
					.Font(Font)
					.ColorAndOpacity(Primary)
				]
				+ SHorizontalBox::Slot().AutoWidth()[NavButton(TEXT(">"), LOCTEXT("NextMonth", "Next month"), 1)]
				+ SHorizontalBox::Slot().AutoWidth()[NavButton(TEXT(">>"), LOCTEXT("NextYear", "Next year"), 12)]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(0.f, 6.f, 0.f, 2.f))
			[
				Weekdays
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SAssignNew(DaysGrid, SUniformGridPanel)
				.MinDesiredSlotWidth(30.f)
				.SlotPadding(FMargin(1.f))
			]
		]
	];

	RebuildDays();
}

void STheatreCalendar::Shift(int32 Months)
{
	const int32 Index = FMath::Clamp(ShownYear * 12 + (ShownMonth - 1) + Months, 12, 9999 * 12 + 11);
	ShownYear = Index / 12;
	ShownMonth = Index % 12 + 1;
	RebuildDays();
}

void STheatreCalendar::RebuildDays()
{
	DaysGrid->ClearChildren();

	const ISlateStyle& Style = FTheatreAppStyle::Get();
	const FSlateFontInfo Font = Style.GetFontStyle("Theatre.Font.Body");
	const FSlateColor Primary(Style.GetColor("Theatre.Colours.TextPrimary"));

	const int32 FirstColumn = int32(FDateTime(ShownYear, ShownMonth, 1).GetDayOfWeek());	   // Monday = 0
	const int32 Days = FDateTime::DaysInMonth(ShownYear, ShownMonth);
	for (int32 Day = 1; Day <= Days; ++Day)
	{
		const int32 Cell = FirstColumn + Day - 1;
		const bool bSelected = Selected.GetYear() == ShownYear && Selected.GetMonth() == ShownMonth && Selected.GetDay() == Day;
		DaysGrid->AddSlot(Cell % 7, Cell / 7)
			[
				SNew(SButton)
				.ButtonStyle(bSelected ? &SelectedDayStyle : &DayStyle)
				.HAlign(HAlign_Center)
				.ContentPadding(FMargin(4.f, 3.f))
				.IsFocusable(false)
				.OnClicked_Lambda([this, Day]()
				{
					Selected = FDateTime(ShownYear, ShownMonth, Day);
					RebuildDays();
					OnDatePicked.ExecuteIfBound(Selected);
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::FromInt(Day)))
					.Font(Font)
					.ColorAndOpacity(Primary)
				]
			];
	}
}

FText STheatreCalendar::GetHeading() const
{
	return FText::FromString(FString::Printf(TEXT("%s %d"), MonthNames[ShownMonth - 1], ShownYear));
}

#undef LOCTEXT_NAMESPACE
