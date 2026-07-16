// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

/**
 * A single "chip": a small rounded pill button used on the chip-dock edge strips.
 *
 * Three roles, one widget:
 *  - TOGGLE chip  - bound to a panel; IsActive reflects whether the panel is open.
 *  - ACTION chip  - fires OnClicked; IsActive left unbound (always inactive).
 *  - MODE  chip   - part of a mutually-exclusive radio group; IsActive is bound to an external
 *                   predicate (e.g. "is the viewport in Translate mode?"), so it stays in sync
 *                   even when the state changes by another route (a W/E/R key press).
 *
 * Aesthetic matches the Theatre rounded overlay chrome: an opaque rounded card that lifts to the
 * accent colour when active and brightens on hover. Brushes are built locally (SlateCore only) so
 * the launcher needs no link to the plugin's style module; the palette mirrors FTheatreAppStyle.
 */
class STheatreChip : public SCompoundWidget
{
public:
	DECLARE_DELEGATE(FOnChipClicked);

	SLATE_BEGIN_ARGS(STheatreChip)
		: _Icon(nullptr)
		, _MinWidth(0.f)
	{}
		/** Chip label (may be empty for icon-only chips like W/E/R if desired; we keep text). */
		SLATE_ATTRIBUTE(FText, Label)
		/** Optional icon brush drawn left of the label. */
		SLATE_ARGUMENT(const FSlateBrush*, Icon)
		/** Polled each paint: true renders the accent (active) look. Drives mode/toggle sync. */
		SLATE_ATTRIBUTE(bool, IsActive)
		/** Fired on left-click. */
		SLATE_EVENT(FOnChipClicked, OnClicked)
		/** Optional fixed minimum width (e.g. equal-width W/E/R chips). */
		SLATE_ARGUMENT(float, MinWidth)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	//~ Begin SWidget interface
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	//~ End SWidget interface

private:
	const FSlateBrush* GetBackgroundBrush() const;
	FSlateColor GetForegroundColor() const;

	TAttribute<bool> IsActive;
	FOnChipClicked OnClicked;

	/** Pressed latch so a press-then-release-off-the-chip does not fire. */
	bool bPressed = false;

	// Rounded-card brushes (built once in Construct).
	FSlateBrush NormalBrush;
	FSlateBrush HoverBrush;
	FSlateBrush ActiveBrush;
	FSlateBrush ActiveHoverBrush;
};
