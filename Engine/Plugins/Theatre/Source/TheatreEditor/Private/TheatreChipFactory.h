// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "ITheatreChipFactory.h"
#include "Styling/SlateBrush.h"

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

private:
	FSlateBrush ActiveBrush;   // accent rounded backing shown when the chip is active
	FSlateBrush InactiveBrush; // transparent rounded backing otherwise
};
