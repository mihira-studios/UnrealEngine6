// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SHorizontalBox;
class SMenuAnchor;
class STheatreBlockingProposalPanel;

/**
 * The Blocking mode's tray (doc 74 B2/B3, 66 §9A.3), docked directly above the timeline bar: ExpandedHeight (340 px) expanded, a 44 px
 * header when collapsed.
 *
 * C4 owns the SHELL only:
 *   - the header: cast strip (Scene tab chip + one chip per cast member, which are one list, not two sources), the
 *     `+ Add` cast picker (the shot's prims + click-to-pick in the viewport), the chat button that opens the
 *     choreoGRAPH agent's own window (FTheatreBlockingChatWindow) and the collapse chevron;
 *   - the body host, which shows a clearly-labelled placeholder until C5 binds
 *     FTheatreBlockingMode::ActorTabBuilder (the actor tab: marks row, leg pills, Stop/Walk on pill, details panel);
 *   - the header-actions host, empty until C5 binds FTheatreBlockingMode::HeaderActionsBuilder (status, + Mark, Bake /
 *     Sim island).
 * The ISLAND bracket on the cast strip needs derived islands (65-R4), i.e. Route data, so it is not drawn here.
 *
 * Reads FTheatreBlockingMode's state; it never touches USD or Route-take data. The proposal strip above the body
 * (STheatreBlockingProposalPanel, BA3b) reads UTheatreBlockingProposalService, not USD either.
 */
class STheatreBlockingTray : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingTray) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// 2026-10-12: 292 -> 340, room for a multi-beat card's own scroller (the tray body no longer scrolls vertically).
	// 2026-10-13: briefly 400 for an in-tray chat line; back to 340 now the chat lives in its own window (opened from the
	// header's chat button, FTheatreBlockingChatWindow).
	static constexpr float ExpandedHeight = 340.f;
	static constexpr float CollapsedHeight = 44.f;

private:
	void HandleStateChanged();
	void RebuildChips();
	void RebuildBody();

	TSharedRef<SWidget> MakeChip(const FString& PrimPath /* empty = the Scene tab */, bool bSelected);
	TSharedRef<SWidget> MakeAddButton();
	TSharedRef<SWidget> MakeCastPickerContent();
	TSharedRef<SWidget> MakePickerRow(const FSlateBrush* Icon, const FText& Label, FSimpleDelegate OnClicked);
	TSharedRef<SWidget> MakePlaceholder(const FText& Title, const FText& Detail) const;

	static const FSlateBrush* GetRoleIcon(const FString& PrimPath);

	TSharedPtr<SHorizontalBox> ChipsBox;
	TSharedPtr<SBox> HeaderActionsHost;
	TSharedPtr<SBox> BodyHost;
	TSharedPtr<SMenuAnchor> AddAnchor;

	/** BA3b: the open proposal's change list + Accept / Reject, shown above the tab body. Collapses itself with no proposal. */
	TSharedPtr<STheatreBlockingProposalPanel> ProposalPanel;

	/** The tab the body (and header actions) were last built for; empty = Scene. */
	FString BuiltBodyTab;
	bool bBodyBuilt = false;

	/** Brushes / styles are held by raw pointer in Slate, so they are members. */
	FSlateBrush TrayBrush;
	FSlateBrush ChipBrush;
	FSlateBrush ChipSelectedBrush;
	FButtonStyle FlatStyle;
};
