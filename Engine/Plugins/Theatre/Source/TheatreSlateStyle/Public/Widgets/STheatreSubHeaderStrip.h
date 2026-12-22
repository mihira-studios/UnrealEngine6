// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Small label strip used below a panel's main header (Outliner; Timeline Scene/Shot views):
 * [TITLE label] ...fill... [optional trailing slot]. No background/border of its own -
 * callers that want a divider add their own SSeparator above/below it.
 */
class THEATRESLATESTYLE_API STheatreSubHeaderStrip : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreSubHeaderStrip)
		: _Title(FText::GetEmpty())
		, _VerticalPadding(8.f)
		{
		}
		SLATE_ATTRIBUTE(FText, Title)
		/** Defaults to a comfortable stand-alone strip. Callers sharing this row's height with
		 *  another widget should pass 0 if they don't want this strip setting the row height. */
		SLATE_ARGUMENT(float, VerticalPadding)
		SLATE_NAMED_SLOT(FArguments, Trailing)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
