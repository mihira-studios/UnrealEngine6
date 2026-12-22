// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "ITheatreChipFactory.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"

/**
 * Plugin-side implementation of the chip factory bus (see ITheatreChipFactory). Builds each chip
 * button from the studio STheatreIconButton so styling matches, and wraps it in an accent backing
 * driven by the launcher-supplied polled IsActive attribute (so mode chips stay in sync with the
 * viewport widget mode even when it changes via a keypress). Registered as a modular feature by
 * FTheatreEditorModule for the whole session.
 */
class FTheatreChipFactory : public ITheatreChipFactory
{
public:
	FTheatreChipFactory();

	virtual TSharedRef<SWidget> MakeChip(
		const FText& Label,
		const FSlateBrush* Icon,
		const TAttribute<bool>& IsActive,
		const FSimpleDelegate& OnClicked,
		float Width,
		float Height) const override;

	virtual TSharedRef<SWidget> MakeDrawerTab(
		const FText& Hint,
		const FSlateBrush* Icon,
		const FSimpleDelegate& OnClicked,
		float Width,
		float Height,
		uint8 Edge) const override;

private:
	FSlateBrush ActiveBrush;   // accent rounded backing shown when the chip is active
	FSlateBrush InactiveBrush; // transparent rounded backing otherwise

	// Drawer-tab button styles, one per window edge. Every state brush (normal/hovered/pressed) is
	// rounded only on the two corners facing INTO the interior, so the tab reads as cut off by that
	// edge in ALL states - the reason this cannot reuse STheatreIconButton's uniform CornerRadius,
	// whose hover fill would round the flush corners back on. Built once in the ctor and indexed by
	// ETheatreDockEdge (Top, Bottom, Left, Right); SButton holds the style by POINTER, so these must
	// outlive every tab widget and therefore cannot be locals.
	FButtonStyle DrawerStyles[4];
};
