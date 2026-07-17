// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Input/Reply.h"

/**
 * Back button + current-segment label, used in STheatreHeader's LeftExtra slot for
 * Timeline Shot View (scene -> shot navigation). Built as its own atom because the
 * shot->take breadcrumb is expected to grow to more segments later.
 *
 * Deliberately non-inverted affordance (fixes the open item flagged in
 * Docs/UI_System_Decisions.md §2): the back button uses the standard interactive
 * STheatreIconButton styling (clearly clickable), while CurrentLabel is de-emphasized
 * plain text (Body font / TextSecondary) rather than looking like a selected button.
 */
class THEATRESLATESTYLE_API STheatreBreadcrumb : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBreadcrumb)
		: _CurrentLabel(FText::GetEmpty())
		{
		}
		SLATE_ATTRIBUTE(FText, CurrentLabel)
		SLATE_EVENT(FOnClicked, OnBackClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};