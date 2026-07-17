// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Icon + Title + optional Subtitle cluster, shared by every STheatreHeader consumer.
 * Subtitle is attribute-driven so it can be a live count/context string; omitting it
 * collapses both the subtitle and its separator dot.
 */
class THEATRESLATESTYLE_API STheatreHeaderTitle : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreHeaderTitle)
		: _Icon(nullptr)
		, _Title(FText::GetEmpty())
		, _Subtitle(FText::GetEmpty())
		{
		}
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		SLATE_ARGUMENT(FText, Title)
		SLATE_ATTRIBUTE(FText, Subtitle)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	EVisibility GetSubtitleVisibility() const;

	TAttribute<FText> SubtitleAttribute;
};