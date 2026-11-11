// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"

/** One row of an STheatreMenuCard: icon + label, and what clicking it does. */
struct FTheatreMenuEntry
{
	/** FTheatreAppStyle brush name, e.g. "Theatre.Icons.Delete". */
	FName Icon;
	FText Label;
	FText ToolTip;
	FSimpleDelegate OnClicked;
	bool bEnabled = true;
};

/**
 * Pop-up menu content in the Theatre look: a rounded card holding icon + label rows that highlight as a pill on
 * hover. Same visual language as the viewport toolbar's Light and Settings menus.
 *
 * Content only - the host opens it, typically from an SMenuAnchor with ShowMenuBackground(false) and
 * Method(EPopupMethod::UseCurrentWindow) so no engine menu background paints around the card. OnEntryClicked fires
 * when an enabled row is clicked, BEFORE that row's own action, so the host can close the menu first.
 */
class THEATRESLATESTYLE_API STheatreMenuCard : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreMenuCard)
		: _Width(150.f)
		{
		}
		SLATE_ARGUMENT(TArray<FTheatreMenuEntry>, Entries)
		/** Card content width in Slate units. */
		SLATE_ARGUMENT(float, Width)
		SLATE_EVENT(FSimpleDelegate, OnEntryClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<SWidget> MakeRow(const FTheatreMenuEntry& Entry);

	FButtonStyle RowStyle;
	FSimpleDelegate OnEntryClicked;
};
