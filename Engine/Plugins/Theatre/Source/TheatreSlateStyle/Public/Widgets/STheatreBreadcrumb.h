// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Input/Reply.h"
#include "Framework/SlateDelegates.h"

/**
 * Back button + current-segment label, used in STheatreHeader's LeftExtra slot for
 * Timeline Shot View (scene -> shot navigation). Built as its own atom because the
 * shot->take breadcrumb is expected to grow to more segments later.
 *
 * CurrentLabel renders as a filled accent pill with an optional leading icon.
 */
class THEATRESLATESTYLE_API STheatreBreadcrumb : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBreadcrumb)
		: _CurrentLabel(FText::GetEmpty())
		, _CurrentIcon(nullptr)
		, _BackLabel(FText::GetEmpty())
		{
		}
		SLATE_ATTRIBUTE(FText, CurrentLabel)
		SLATE_ARGUMENT(const FSlateBrush*, CurrentIcon)
		/** Text shown beside the back chevron (e.g. the parent view's name). Empty -> chevron only. */
		SLATE_ARGUMENT(FText, BackLabel)
		SLATE_EVENT(FOnClicked, OnBackClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};