// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SUniformGridPanel;

DECLARE_DELEGATE_OneParam(FOnTheatreDatePicked, const FDateTime&);

/**
 * A month calendar: year and month arrows over a Monday-first grid of days. Clicking a day picks it.
 *
 * Slate has no date picker of its own; the details panel's Date row opens this in its drop-down.
 */
class STheatreCalendar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreCalendar)
		: _Date(FDateTime::Now())
	{}
		/** The date shown selected; the calendar opens on its month. */
		SLATE_ARGUMENT(FDateTime, Date)
		SLATE_EVENT(FOnTheatreDatePicked, OnDatePicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FDateTime Selected;
	int32 ShownYear = 2026;
	int32 ShownMonth = 1;
	FOnTheatreDatePicked OnDatePicked;

	/** Held here: SButton keeps a pointer to its style, not a copy. */
	FButtonStyle DayStyle;
	FButtonStyle SelectedDayStyle;
	FButtonStyle NavStyle;

	TSharedPtr<SUniformGridPanel> DaysGrid;

	/** Moves the shown month by Months (12 for a year). */
	void Shift(int32 Months);
	void RebuildDays();
	FText GetHeading() const;
};
