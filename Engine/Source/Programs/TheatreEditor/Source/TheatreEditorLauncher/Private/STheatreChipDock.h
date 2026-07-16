// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ITheatreViewportService.h" // ETheatreDockEdge, FTheatreDockPanelDesc
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class SBox;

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

	/** "Maximize"/restore a displacing panel (a larger slice) - used to prove collision-proofing. */
	void SetPanelExpanded(FName Id, bool bExpanded);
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

	static bool IsVerticalStrip(ETheatreDockEdge Edge) { return Edge == ETheatreDockEdge::Left || Edge == ETheatreDockEdge::Right; }

	TArray<FChipRecord> Chips;
	TArray<FPanelRecord> Panels;

	TSharedPtr<SWidget> Viewport;
	TSharedPtr<SBox> RootHost; // holds the (re)built layout so we can swap it in place

	FSlateBrush TransparentStripBrush; // fully transparent edge strip (chips float on the viewport)
	FSlateBrush PanelStripBrush;       // opaque rounded strip card for wrapped displacing panels
};
