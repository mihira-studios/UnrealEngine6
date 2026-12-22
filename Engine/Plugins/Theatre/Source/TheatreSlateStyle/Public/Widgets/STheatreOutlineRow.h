// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Shared in-row content for Outliner and both Timeline outline views (Scene/Shot):
 * [icon] [label] ...fill... [trailing slot]. Expand/collapse and indent are owned by
 * the hosting tree/list, not this widget. See Docs/UI_System_Decisions.md §5.
 */
class THEATRESLATESTYLE_API STheatreOutlineRow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreOutlineRow)
		: _Icon(nullptr)
		, _Label(FText::GetEmpty())
		{
		}
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		/** Left unset -> defaults to Theatre.Colours.TextSecondary in Construct. */
		SLATE_ATTRIBUTE(FSlateColor, IconColor)
		SLATE_ATTRIBUTE(FText, Label)
		/** Optional muted second line under the label (e.g. a count or length); unset shows the label alone. */
		SLATE_ATTRIBUTE(FText, Subline)
		/** Minimum row height; unset uses Theatre.Outliner.ListItemHeight. */
		SLATE_ARGUMENT(TOptional<float>, MinHeight)
		SLATE_NAMED_SLOT(FArguments, Trailing)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
