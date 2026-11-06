// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SMenuAnchor;

/**
 * Floating top-centre viewport toolbar: save / settings / undo / redo / select / move / rotate / scale
 * / camera, as a single rounded pill (mockup: toolbar.png).
 *
 * ICON-ONLY BY DESIGN - no labels. Each button therefore carries its meaning entirely in its glyph, so
 * every icon must stay distinguishable at ToolbarIconSize; and because there is no text, every button
 * gets a TOOLTIP instead (an icon-only control with neither label nor tooltip is undiscoverable).
 *
 * The four gizmo buttons (select/move/rotate/scale) are a MUTUALLY-EXCLUSIVE group whose active state
 * is POLLED from the launcher's viewport client via ITheatreViewportService::GetGizmoMode rather than
 * tracked locally. That is what keeps the highlight correct when the mode is changed by another route -
 * the W/E/R keys, or the launcher's own W/E/R chips - exactly as the chip dock's mode chips do.
 */
class STheatreViewportToolbar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreViewportToolbar)
		{
		}
		/** Settings dropdown -> "Layers": toggles the floating USD layer-stack window. */
		SLATE_EVENT(FSimpleDelegate, OnToggleLayers)
		/** Settings dropdown -> "Log": toggles the floating output-log window. */
		SLATE_EVENT(FSimpleDelegate, OnToggleLog)
		/**
		 * Whether the stage has unsaved edits - drives the dot on the Save button. Supplied rather than
		 * computed here so the badge and the autosave scheduler read ONE answer: the scheduler already
		 * tests the layer a save would write, and a second opinion polled per paint could disagree with
		 * it (and would put a USD call in the paint path).
		 */
		SLATE_ATTRIBUTE(bool, IsStageDirty)
		/** Blocking button: enters the Blocking mode (doc 74 / build plan C4). Unbound = the button does nothing. */
		SLATE_EVENT(FSimpleDelegate, OnEnterBlocking)
		/** Whether the Blocking button is enabled (needs Shot Design with a shot open, and no Camera Console).
		 *  Supplied rather than computed here: the toolbar must not know the mode's entry rules. Unset = enabled. */
		SLATE_ATTRIBUTE(bool, CanEnterBlocking)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	/** One icon-only button in its INACTIVE look. Tooltip is mandatory (see the class comment). */
	TSharedRef<SWidget> MakeButton(const FName& IconName, const FText& Tooltip, FSimpleDelegate OnClicked);

	/**
	 * The Save button, which is MakeButton plus an unsaved-changes dot in its top-right corner.
	 *
	 * The dot is the only always-visible answer to "is my work on disk", which matters more here than
	 * in the stock editor: Theatre's saves are USD layer writes, and autosave can also land one without
	 * the user asking. A badge rather than a changed icon, so the button's glyph stays the one the user
	 * learned; the tooltip changes with it, because a small dot alone is easy to miss.
	 */
	TSharedRef<SWidget> MakeSaveButton(FSimpleDelegate OnClicked);

	/**
	 * A gizmo-group button. Builds BOTH looks up front and visibility-swaps them, because the accent
	 * must be painted by the button's OWN style: bFlat / DefaultBtnColor are construction-time
	 * arguments, so they cannot be driven from the polled state. Layering an accent SBorder behind a
	 * single shared button left the active icon invisible.
	 */
	TSharedRef<SWidget> MakeGizmoButton(const FName& IconName, const FText& Tooltip, int32 GizmoMode);

	/**
	 * World / Local gizmo space: one flat button whose icon shows the CHOSEN space (Unreal's own globe /
	 * local-axes icons) and toggles it, exactly as Ctrl+` does. Polled through the bus, so it follows the key.
	 */
	TSharedRef<SWidget> MakeCoordSpaceButton();

	/** The same two-variant accent button, for any on/off state (gizmo modes, Matte View). */
	TSharedRef<SWidget> MakeToggleButton(const FName& IconName, const FText& Tooltip, FSimpleDelegate OnClicked, TAttribute<bool> IsActive);

	/**
	 * The light-creation button: an icon-only trigger that drops a labelled list of the light types.
	 *
	 * A dropdown rather than five toolbar buttons because the toolbar is icon-only, and Theatre has
	 * distinct icons for only two of the five types - four unlabelled near-identical glyphs would be
	 * unreadable. Inside the list the labels carry the meaning, so one shared icon is fine.
	 */
	TSharedRef<SWidget> MakeLightMenuButton();

	/**
	 * The settings button: an icon-only trigger that drops the toolbar's settings list (Layers, Log).
	 *
	 * These two are debug/inspection surfaces that each open a floating window, so they belong behind
	 * one entry point rather than as their own always-visible controls.
	 */
	TSharedRef<SWidget> MakeSettingsMenuButton();

	/**
	 * One labelled row of a dropdown list: fixed-width icon gutter, then the label. Shared by the
	 * light and settings menus so every list in the toolbar reads the same.
	 *
	 * Built from SButton rather than STheatreIconButton because that atom centres its icon+label
	 * pair, which in a list leaves every row's icon at a different x depending on how long its label
	 * is.
	 */
	TSharedRef<SWidget> MakeMenuRow(const FName& IconName, const FText& Label, FSimpleDelegate OnClicked);

	/** The card a dropdown's rows sit in, including the clearance that floats it clear of the toolbar. */
	TSharedRef<SWidget> MakeMenuCard(const TSharedRef<SWidget>& Content, float Width) const;

	/** Thin separator between logical groups (file | history | gizmos | camera). */
	TSharedRef<SWidget> MakeSeparator() const;

	/** Held so a pick can close the list behind it. */
	TSharedPtr<SMenuAnchor> LightMenuAnchor;
	TSharedPtr<SMenuAnchor> SettingsMenuAnchor;

	/**
	 * Row look for the dropdown lists: transparent at rest, rounded highlight on hover.
	 *
	 * A member because SButton takes its style as a raw pointer, so it has to outlive the rows.
	 */
	FButtonStyle MenuRowStyle;

	/** Window toggles for the settings rows, supplied by whoever mounts the toolbar. */
	FSimpleDelegate OnToggleLayers;
	FSimpleDelegate OnToggleLog;

	/** Unsaved-changes state for the Save button's dot. */
	TAttribute<bool> IsStageDirty;

	/** Blocking-mode entry (see the SLATE_EVENT / SLATE_ATTRIBUTE above). */
	FSimpleDelegate OnEnterBlocking;
	TAttribute<bool> CanEnterBlocking;

	/** The dot itself. A member because SImage holds its brush by raw pointer. */
	FSlateBrush DirtyDotBrush;
};
