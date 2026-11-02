// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

/** One row of an STheatreDropDownPill menu. */
struct FTheatreDropDownPillItem
{
	FText Label;
	FText Tooltip;
	bool bEnabled = true;
	/** Drawn with a leading "* " (the current choice). */
	bool bChecked = false;
	/** Runs after the menu closes. */
	TFunction<void()> Action;
};

/**
 * A pill-shaped button that opens a menu of actions: the label, then the "Theatre.Icons.ChevronDown" icon on the right, tinted like
 * the label. The pill look is the choreoGRAPH tray's (a rounded ButtonDefault pill, Accent when Primary, small / large padding and
 * font). The popup is the tray's recipe: drawn in the current window, no menu-stack panel, the "Theatre.Toast.Background" card.
 *
 * Not STheatreDropDown: that is a fixed-size string-selection input (single / multi select, a stored selection). This is an
 * action menu (each row runs its own action; the caller owns any "selected" state and passes it as bChecked). The chevron sits
 * in the same place as STheatreDropDown's (right-hand slot, after a 4 px gap) so the two read as one family.
 *
 * The tooltip is the widget's own ToolTipText (the common Slate argument).
 */
class THEATRESLATESTYLE_API STheatreDropDownPill : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreDropDownPill)
		: _Label(FText::GetEmpty())
		, _bEnabled(true)
		, _bLarge(false)
		, _bPrimary(false)
		, _CornerRadius(11.f)
		, _Placement(MenuPlacement_ComboBox)
		, _MenuMinWidth(170.f)
		{
		}
		SLATE_ARGUMENT(FText, Label)
		SLATE_ARGUMENT(TArray<FTheatreDropDownPillItem>, Items)
		/** False = muted label + chevron, the button does not open. */
		SLATE_ARGUMENT(bool, bEnabled)
		/** Large: 14 x 5 padding, Theatre.Font.Label. Small: 10 x 3, Theatre.Font.Small. */
		SLATE_ARGUMENT(bool, bLarge)
		/** The Accent pill (a primary action), else ButtonDefault. */
		SLATE_ARGUMENT(bool, bPrimary)
		SLATE_ARGUMENT(float, CornerRadius)
		/** Where the menu opens (the tray passes MenuPlacement_AboveAnchor: it sits at the bottom of the screen). */
		SLATE_ARGUMENT(EMenuPlacement, Placement)
		SLATE_ARGUMENT(float, MenuMinWidth)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * The chevron every Theatre drop-down uses: "Theatre.Icons.ChevronDown" at Size x Size, tinted Colour, rotated AngleDegrees about
	 * its centre (a render transform: 0 = down, -90 = right, for a collapsed disclosure; no extra icon asset). Small pills use 10,
	 * large 12.
	 */
	static TSharedRef<SWidget> MakeChevron(const FSlateColor& Colour, float Size, float AngleDegrees = 0.f);

	/** The chevron size that matches a pill's font (10 small, 12 large). */
	static float ChevronSizeFor(bool bLarge) { return bLarge ? 12.f : 10.f; }

private:
	TSharedRef<SWidget> MakeMenuContent();
	FReply HandleClicked();

	TArray<FTheatreDropDownPillItem> Items;
	float MenuMinWidth = 170.f;
	FSlateBrush PillBrush;
	FButtonStyle FlatStyle;
	TSharedPtr<SMenuAnchor> MenuAnchor;
};
