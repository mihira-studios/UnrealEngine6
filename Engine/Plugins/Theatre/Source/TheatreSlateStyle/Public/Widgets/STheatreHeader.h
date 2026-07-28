// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateColor.h"
#include "Widgets/SCompoundWidget.h"
#include "Input/Reply.h"

/**
 * Shared panel-header chrome: SBorder (background + bottom divider + fixed height)
 * wrapping a 3-region SHorizontalBox (Left title cluster / Center / Right + Hide).
 * Used by all four header consumers: Outliner, Asset Library, Timeline Scene View,
 * Timeline Shot View. See Docs/UI_System_Decisions.md §2.
 */
class THEATRESLATESTYLE_API STheatreHeader : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreHeader)
		: _Icon(nullptr)
		, _Title(FText::GetEmpty())
		, _Subtitle(FText::GetEmpty())
		, _IconColor(FSlateColor(FLinearColor::White))
		{
		}
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		SLATE_ARGUMENT(FText, Title)
		SLATE_ATTRIBUTE(FText, Subtitle)
		SLATE_ARGUMENT(FSlateColor, IconColor)
		SLATE_NAMED_SLOT(FArguments, LeftExtra)
		SLATE_NAMED_SLOT(FArguments, CenterContent)
		SLATE_NAMED_SLOT(FArguments, RightContent)
		SLATE_EVENT(FOnClicked, OnHideClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};