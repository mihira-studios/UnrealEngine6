// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// The one genuinely new reusable widget the camera-console feature needs (Doc 16 §5.4, Doc 17
// §4.2) -- lives here, in TheatreSlateStyle's existing Widgets/ catalog, rather than local to
// TheatreCameraConsole, per the "extend the shared widget library, don't invent local chrome"
// constraint. Used 6x full-size by the HUD overlay's binding readout (one per physical channel,
// fixed LS_Y/LS_X/RS_Y/RS_X/LT/RT order) and once per bindable Lens param by the console panel
// (bCompact=true).
//
// Glyph is plain text (e.g. "LS ▲▼"), NOT an icon brush -- Doc 17 §4.2 found zero
// gamepad stick/trigger glyphs in the existing Theatre.Icons.* registration, so this widget adds
// no new icon art at all.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class THEATRESLATESTYLE_API STheatreHudBindingRow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreHudBindingRow)
		: _GlyphText(FText::GetEmpty())
		, _AssignedLabel(FText::GetEmpty())
		, _PlaceholderText(NSLOCTEXT("STheatreHudBindingRow", "Idle", "— idle —"))
		, _bHeld(false)
		, _bCompact(false)
		{
		}
		/** e.g. "LS ▲▼" -- plain text, not an icon brush, no new .svg/.png asset. */
		SLATE_ATTRIBUTE(FText, GlyphText)
		/** Empty -> renders PlaceholderText instead (the channel is currently vacant). */
		SLATE_ATTRIBUTE(FText, AssignedLabel)
		SLATE_ARGUMENT(FText, PlaceholderText)
		SLATE_ATTRIBUTE(bool, bHeld)
		/** Compact: sized for one console slider row (Doc 16 §5.4); drops the HUD's separate
		 *  "Held: ..." strip affordance since the console has no matching strip to align with
		 *  (Doc 17 §3's strip is HUD-only, non-compact). */
		SLATE_ARGUMENT(bool, bCompact)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
