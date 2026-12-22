// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ITheatreViewportService.h" // ETheatreDockEdge, FTheatreDockPanelDesc
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SOverlay;

/**
 * REUSABLE EDGE-DOCKED CHIP FRAMEWORK.
 *
 * Wraps a center widget (the viewport) and docks strips of "chips" to any of the four window
 * edges. Each USED edge reserves one thin strip; the strips live OUTSIDE the interior, and the
 * viewport + every panel live INSIDE it. Because a panel can only ever expand into the interior,
 * a panel - even maximized - can never cover a chip strip. That collision-proofing is structural,
 * not policy: it falls out of the layout nesting. The edge strips are transparent, so the chips
 * read as floating directly on the viewport at the edges.
 *
 * Chip kinds:
 *  - TOGGLE (AddPanel)      - bound to a panel; opens/closes it; shows open/closed state.
 *  - ACTION (AddActionChip) - fires a delegate.
 *  - MODE   (AddModeChip)   - a chip whose active state is bound to an external predicate, so a
 *                             mutually-exclusive group (e.g. W/E/R) reflects external state and
 *                             stays in sync when that state changes by another route (a keypress).
 *
 * Chip BUTTONS are built by the plugin's chip factory (ITheatreChipFactory) so they match the
 * studio STheatreIconButton; if the factory is not present (e.g. before the plugin loads, or
 * outside Theatre.exe) a built-in fallback button is used. Widgets are built lazily on each layout
 * rebuild, so chips registered before the factory exists pick it up on the next rebuild.
 *
 * Adding a chip is a few lines: pass a descriptor / label+delegate to the matching Add*. Any edge
 * is supported - the placement is data (ChipEdge), nothing here is edge-specific.
 */
class STheatreChipDock : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreChipDock) {}
		/** The center content the dock wraps (the viewport). */
		SLATE_ARGUMENT(TSharedPtr<SWidget>, Viewport)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// --- Registration API --------------------------------------------------------

	/** Register a toggle chip + its dockable panel. Idempotent per Id. */
	void AddPanel(const FTheatreDockPanelDesc& Desc, const TSharedRef<SWidget>& PanelContent);

	/** Remove a panel + its chip. */
	void RemovePanel(FName Id);

	/** Force a panel open/closed. */
	void SetPanelOpen(FName Id, bool bOpen);

	/** Whether a panel is currently open. */
	bool IsPanelOpen(FName Id) const;

	/**
	 * How far an OPEN panel extends inward from its docking edge (its inset off that edge plus its
	 * rendered thickness). 0 when closed, unknown, or self-sizing (PanelSize 0). This is the single
	 * launcher-side answer to "where does this panel's inner edge sit", so plugin chrome that must
	 * clear a panel does not have to mirror ChipGutter/FloatPadding/DrawerFlushGain.
	 */
	float GetPanelEdgeExtent(FName Id) const;

	/**
	 * How deeply dock chrome currently occupies Edge, whatever that chrome happens to be: the open
	 * panel docked there if any, otherwise the visible chip strip (e.g. a collapsed drawer tab). 0 if
	 * the edge is empty.
	 *
	 * This is the query for anything that must sit ABOVE the bottom edge without caring which panel is
	 * registered - the camera PIP has to clear the Asset Library in Set Design and the Timeline in Shot
	 * Design, and neither it nor the dock should hard-code that mapping. Prefer this over
	 * GetPanelEdgeExtent unless you specifically need one named panel.
	 */
	float GetEdgeChromeExtent(ETheatreDockEdge Edge) const;

	/** The dock's standard chrome gap (FloatPadding) - the spacing unit it separates floats by. */
	float GetChromeGap() const;

	/**
	 * Mount a widget ABOVE everything the dock hosts - the viewport, every panel, and the edge strips.
	 * Pass a null widget to clear it.
	 *
	 * Intended for a blocking dialog (the slow-task progress card). It is added as the LAST root-overlay
	 * slot, so it is both drawn on top and - being hit-test visible - swallows mouse input to the whole
	 * UI. That input blocking is the point: it replaces the modal window a dialog would otherwise need,
	 * and without it the user could click a chip or the mode switch while the game thread is blocked
	 * mid-load and re-enter work that is already running.
	 */
	void SetBlockingOverlay(const TSharedPtr<SWidget>& InWidget);

	/** Whatever is currently mounted via SetBlockingOverlay, or null if nothing is. Lets a caller that
	 *  is about to take over the slot (e.g. the slow-task progress scrim) snapshot and later restore
	 *  whoever it displaced, instead of unconditionally clearing to null and evicting them for good -
	 *  see FTheatreFeedbackContext for the collision this was added to fix. */
	TSharedPtr<SWidget> GetBlockingOverlay() const { return BlockingOverlay; }

	/**
	 * Add/remove a widget in the ABSOLUTE topmost layer -- above even the blocking overlay. Unlike
	 * SetBlockingOverlay this is a plain multi-child container (an SOverlay), not a single slot: any
	 * number of callers can each add their own widget (e.g. STheatreToast, which needs to stay
	 * visible over the Camera Console's full-viewport blocking overlay). The host itself is built
	 * once and is SelfHitTestInvisible when empty, so it never swallows clicks meant for whatever is
	 * mounted below it.
	 */
	void AddTopmostOverlay(const TSharedRef<SWidget>& InWidget);
	void RemoveTopmostOverlay(const TSharedRef<SWidget>& InWidget);

	/** "Maximize"/restore a displacing panel (a larger slice) - used to prove collision-proofing. */
	void SetPanelExpanded(FName Id, bool bExpanded);

	/** Change a registered panel's PanelSize and re-lay the dock. */
	void SetPanelSize(FName Id, float PanelSize);
	bool IsPanelExpanded(FName Id) const;

	/** Register an action chip that fires OnClicked. */
	void AddActionChip(FName Id, ETheatreDockEdge ChipEdge, int32 ChipOrder, const FText& Label,
		const FSlateBrush* Icon, FSimpleDelegate OnClicked, float Width = 120.f, float Height = 34.f);

	/**
	 * Register a mode chip. OnActivated fires on click (set the external state); IsActive is polled
	 * to reflect that state, so pressing e.g. W updates the highlight without the chip firing.
	 */
	void AddModeChip(FName Id, ETheatreDockEdge ChipEdge, int32 ChipOrder, const FText& Label, const FSlateBrush* Icon,
		TAttribute<bool> IsActive, FSimpleDelegate OnActivated, float Width = 44.f, float Height = 34.f);

	/**
	 * Whether any registered panel declares Key as its FTheatreDockPanelDesc::ToggleKey. Lets the
	 * viewport DEFER those keys instead of letting SEditorViewport's command list swallow them, without
	 * either side hard-coding which keys or which panels are involved.
	 */
	bool ClaimsKey(const FKey& Key) const;

	/**
	 * Register a global shortcut handled by this dock's OnKeyDown. Idempotent per Id (re-registering
	 * replaces). See ITheatreViewportService::RegisterGlobalShortcut for why plugin shortcuts live here
	 * rather than on an individual panel's command list.
	 */
	void RegisterGlobalShortcut(FName Id, const FKey& Key, bool bCtrl, bool bShift, bool bAlt, FSimpleDelegate OnPressed);

	//~ Begin SWidget interface
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	//~ End SWidget interface

private:
	enum class EChipKind : uint8 { Toggle, Action, Mode };

	// A chip is stored as DATA (not a prebuilt widget) so its button can be (re)built by the plugin
	// chip factory on each layout rebuild - which is how chips registered before the factory exists
	// get upgraded to the studio button once it appears.
	struct FChipRecord
	{
		FName Id;
		EChipKind Kind = EChipKind::Action;
		ETheatreDockEdge ChipEdge = ETheatreDockEdge::Bottom;
		int32 Order = 0;
		FText Label;
		const FSlateBrush* Icon = nullptr;
		TAttribute<bool> IsActive; // toggle: panel-open; mode: external predicate; action: unbound
		FSimpleDelegate OnClicked;
		float Width = 120.f;
		float Height = 34.f;

		// --- Drawer presentation (mirrors FTheatreDockPanelDesc; see that struct for semantics) ---
		bool bDrawer = false;        // render as an edge-flush drawer tab, centered on its strip
		FText CollapsedHint;         // tab text when bDrawer (falls back to Label if empty)
		bool bHideWhenOpen = false;  // drop the chip from its strip while the panel is open
	};

	struct FPanelRecord
	{
		FTheatreDockPanelDesc Desc;
		TSharedPtr<SWidget> Content;
		bool bOpen = false;
		bool bExpanded = false; // "maximized" (a bigger displace slice); proves collision-proofing
	};

	FChipRecord* FindChip(FName Id);
	FPanelRecord* FindPanel(FName Id);

	void RebuildLayout();
	TSharedRef<SWidget> BuildStrip(ETheatreDockEdge Edge);
	TSharedRef<SWidget> BuildChipWidget(const FChipRecord& Chip);
	TSharedRef<SWidget> BuildInterior();
	TSharedRef<SWidget> WrapPanelForDisplay(const FPanelRecord& Panel);

	/** Whether this chip renders right now. False for a bHideWhenOpen toggle whose panel is open. */
	bool IsChipVisible(const FChipRecord& Chip) const;

	/**
	 * Rendered extent of a panel measured inward from its docking edge (inset + thickness). The single
	 * definition shared by GetPanelEdgeExtent, GetEdgeChromeExtent and the reserve math, so those can
	 * never disagree about where a panel's inner edge is. Caller must have verified the panel is open,
	 * has content, and has a non-zero PanelSize.
	 */
	float PanelExtent(const FPanelRecord& Panel) const;

	/**
	 * Whether Edge has any chip REGISTERED. Deliberately ignores IsChipVisible, so the cross-panel
	 * reserve/occupancy math (EdgeReserve / EdgeOccupancy, and the ChipGutter insets in
	 * BuildInterior) stays CONSTANT while a bHideWhenOpen chip is transiently hidden. Without this
	 * split, opening a drawer would silently re-flow the perpendicular Outliner column.
	 */
	bool EdgeHasChips(ETheatreDockEdge Edge) const;

	/** Whether Edge has any chip that actually renders. Gates whether the strip is built at all. */
	bool EdgeHasVisibleChips(ETheatreDockEdge Edge) const;

	static bool IsVerticalStrip(ETheatreDockEdge Edge) { return Edge == ETheatreDockEdge::Left || Edge == ETheatreDockEdge::Right; }

	/** A plugin-registered global shortcut; matched in OnKeyDown during bubble routing. */
	struct FGlobalShortcut
	{
		FName Id;
		FKey Key;
		bool bCtrl = false;
		bool bShift = false;
		bool bAlt = false;
		FSimpleDelegate OnPressed;
	};
	TArray<FGlobalShortcut> GlobalShortcuts;

	TArray<FChipRecord> Chips;
	TArray<FPanelRecord> Panels;

	TSharedPtr<SWidget> Viewport;
	TSharedPtr<SBox> RootHost; // holds the (re)built layout so we can swap it in place
	/** Topmost blocking overlay, if any. Held so RebuildLayout can re-add it - see SetBlockingOverlay. */
	TSharedPtr<SWidget> BlockingOverlay;

	/** Persistent, always-on-top multi-child host - see AddTopmostOverlay. Built lazily on first use
	 *  and re-added as the LAST slot of Root on every RebuildLayout (after BlockingOverlay), same as
	 *  BlockingOverlay itself has to be. */
	TSharedPtr<SOverlay> TopmostOverlayHost;

	FSlateBrush TransparentStripBrush; // fully transparent edge strip (chips float on the viewport)
	FSlateBrush PanelStripBrush;       // opaque rounded strip card for wrapped displacing panels

	// Per-edge strip cards for an open DRAWER panel: rounded only on the two corners facing into the
	// interior, so the panel's far side reads as cut off by the window edge it is flush against.
	// Indexed by ETheatreDockEdge (Top, Bottom, Left, Right). Members, not locals: SBorder holds the
	// brush by pointer, so these must outlive the widgets that reference them.
	FSlateBrush DrawerPanelBrushes[4];
};
