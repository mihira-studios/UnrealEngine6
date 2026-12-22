// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SEditorViewport.h"

class FEditorViewportClient;
class FTheatreViewportClient;
class STheatreChipDock;

/**
 * Slate viewport widget for Theatre. Subclasses SEditorViewport and provides an
 * FTheatreViewportClient bound to the editor world.
 */
class STheatreViewport : public SEditorViewport
{
public:
	SLATE_BEGIN_ARGS(STheatreViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The typed Theatre viewport client (valid after Construct). */
	TSharedPtr<FTheatreViewportClient> GetTheatreViewportClient() const { return ViewportClient; }

	/**
	 * Mount a Slate widget in the viewport's overlay, on top of the 3D view. SEditorViewport
	 * builds an SOverlay (ViewportOverlay) during Construct; unlike SLevelViewport it exposes
	 * no public overlay API, so we add/remove slots on that protected member directly. Used by
	 * the viewport-handle bus so the plugin can float panels (e.g. the outliner) over the view.
	 */
	void AddOverlayWidget(const TSharedRef<SWidget>& InWidget, int32 ZOrder = INDEX_NONE);
	void RemoveOverlayWidget(const TSharedRef<SWidget>& InWidget);

	/**
	 * Supply the chip dock as the authority on which bare keys are PANEL SHORTCUTS (its panels declare
	 * them via FTheatreDockPanelDesc::ToggleKey). OnKeyDown declines those keys so bubble routing
	 * carries them up to the dock, instead of SEditorViewport's command list getting first refusal and
	 * potentially swallowing a shortcut the UI advertises ("press 3", "Outliner (O)").
	 *
	 * Called by FTheatreMainWindow after the dock exists - the dock WRAPS this widget, so it cannot be
	 * a construction argument. Held weakly; with no source set, no keys are deferred.
	 */
	void SetKeyClaimSource(const TSharedPtr<STheatreChipDock>& InChipDock);

	/**
	 * Public entry point for "frame the current editor selection", i.e. exactly what F does.
	 *
	 * OnFocusViewportToSelection is a protected SEditorViewport override, so plugin code cannot call it.
	 * This thin wrapper exposes it for the viewport-service bus, which the Outliner uses to bind its own
	 * F - the Outliner is a chip-dock panel, a sibling of this widget, so its key events never reach this
	 * widget's command list. Sharing this one implementation keeps the two F routes identical.
	 */
	void FocusOnCurrentSelection() { OnFocusViewportToSelection(); }

	/**
	 * Ctrl+` (FEditorViewportCommands::CycleTransformGizmoCoordSystem, bound by SEditorViewport::BindCommands).
	 * The base cycles World -> Local -> Parent (-> Explicit) and reads the EFFECTIVE space, so from Scale mode
	 * it would step Local -> Parent. Theatre offers World and Local only: toggle the CHOSEN space between them.
	 */
	virtual void OnCycleCoordinateSystem() override;

protected:
	//~ Begin SEditorViewport interface
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	/**
	 * Handler for the "Frame Selected" command (default chord: F). SEditorViewport binds the
	 * command in BindCommands() but its base handler is a no-op; SLevelViewport/SAssetEditorViewport
	 * each provide their own. We provide ours here: union the world bounds of GEditor's selected
	 * actors and FocusViewportOnBox onto them. This is what makes F reframe the selection.
	 */
	virtual void OnFocusViewportToSelection() override;
	//~ End SEditorViewport interface

	//~ Begin SWidget interface
	/** Diagnostic: logs whether command-bound keys (e.g. F) reach the viewport command list,
	 *  then defers to the base command routing. */
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	/**
	 * Re-arm viewport keyboard shortcuts on hover. F / gizmo W-E-R (SEditorViewport command list)
	 * and P (our OnKeyDown) only route when this widget holds Slate keyboard focus, which today is
	 * only acquired on a left-click inside the viewport (FTheatreViewportClient::ProcessClick).
	 * Every UI interaction that lives OUTSIDE this widget - the bottom Timeline/Asset Library
	 * panels, the left Outliner card, the O/W/E/R and Assets/Timeline chips, the modal shot dialog -
	 * steals focus and never returns it, leaving the keys dead until the viewport is clicked again.
	 * Focusing on mouse-enter restores it as soon as the cursor crosses back into the viewport.
	 * (Controls that are CHILDREN of this widget - the top-right mode switch + Log/Layers overlay -
	 * are handled separately by making their buttons non-focusable, because moving between a child
	 * and the 3D area never leaves/re-enters this widget so OnMouseEnter would not re-fire for them.)
	 */
	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	//~ End SWidget interface

private:
	TSharedPtr<FTheatreViewportClient> ViewportClient;

	/** Consulted per key press to decide whether to defer to the dock. Never owned. */
	TWeakPtr<STheatreChipDock> KeyClaimSource;
};
