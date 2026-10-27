// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SToolTip.h"

/**
 * One label/value line of a STheatreDetailTooltip. Text only - callers format their own domain data before handing
 * it over, so the style module never learns a consumer's data model.
 */
struct FTheatreTooltipRow
{
	FText Label;
	FText Value;
};

/**
 * Theatre's hover tooltip: a heading shown in full, a text paragraph, then label/value rows in an aligned grid, on the
 * floating-card surface (Theatre.Toast.Background) instead of the engine's ToolTip.Background. Every part is optional;
 * with nothing to show it stays hidden.
 *
 * Use it wherever a widget has a tooltip: .ToolTip(STheatreDetailTooltip::MakeText(...)) for a sentence, or
 * SNew(STheatreDetailTooltip) with a heading and rows for details.
 */
class THEATRESLATESTYLE_API STheatreDetailTooltip : public SToolTip
{
public:
	SLATE_BEGIN_ARGS(STheatreDetailTooltip) {}
		/** Shown in full above the rows; empty shows no heading. */
		SLATE_ARGUMENT(FText, Heading)
		/** A paragraph under the heading; may change while shown (e.g. the reason an action is unavailable). */
		SLATE_ATTRIBUTE(FText, Text)
		SLATE_ARGUMENT(TArray<FTheatreTooltipRow>, Rows)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** A tooltip holding only Text, ready for a widget's ToolTip argument. */
	static TSharedPtr<IToolTip> MakeText(const TAttribute<FText>& Text);

	virtual bool IsEmpty() const override;

private:
	bool bHasHeadingOrRows = false;
	TAttribute<FText> TextAttribute;
};
