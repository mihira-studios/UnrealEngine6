// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateColor.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Icon + Title + optional Subtitle cluster, shared by every STheatreHeader consumer.
 * Subtitle is attribute-driven so it can be a live count/context string; omitting it
 * collapses both the subtitle and its separator dot. IconColor tints the leading icon
 * (defaults to white so untinted callers render the icon's native monochrome fill).
 */
class THEATRESLATESTYLE_API STheatreHeaderTitle : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreHeaderTitle)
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
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	EVisibility GetSubtitleVisibility() const;

	TAttribute<FText> SubtitleAttribute;
};