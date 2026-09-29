// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Blocking/TheatreGenAnimEdit.h"

class SVerticalBox;
class UTheatreGenAnimEditorSubsystem;
class UTheatreGenAnimTake;
class STheatreIconToggleButton;
class STheatreIconButton;

/**
 * Floating GenAnimTake card, mounted bottom-right over the viewport while a GenAnim timeline
 * section is selected (doc 55 S4, PF1/PF18). Reads all of its state from
 * UTheatreGenAnimEditorSubsystem rather than holding any of its own - a mark placed by clicking in
 * the viewport, one dragged by its handle, and one edited from a row all land in the same place.
 *
 * Row widgets are only torn down and rebuilt when the ordered mark-NAME list changes (mirrors the
 * handle-rebuild rule in doc 55 S9) or the carded take itself switches; individual field values are
 * read live every paint via bound attributes/lambdas (matches STheatreWaypointPanel's row pattern),
 * so a Python-driven refresh that leaves the mark set unchanged never drops in-progress keyboard
 * focus out from under the artist.
 */
class STheatreGenAnimCard : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreGenAnimCard) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreGenAnimCard() override;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	UTheatreGenAnimEditorSubsystem* GetEditor() const;
	UTheatreGenAnimTake* GetTake() const;
	class UTheatreGenAnimBaker* GetBaker() const;
	/** OnDone for a card write: a refusal lands in the footer (via the editor subsystem), not only the log. */
	FOnTheatreGenAnimEditDone EditDone() const;
	bool IsThisTakeBaking() const;

	/** Rebuilds the row widget SET only if the carded take, its ordered mark-name list, or the
	 *  selected mark changed since the last build (field values, including the Auto-gait label, are
	 *  attribute-bound and never need a rebuild - F2 removed GetCurrentInputHash from the signature
	 *  because it dropped keyboard focus after every Tab-commit). Called from Tick,
	 *  mirroring STheatreWaypointPanel's poll pattern; skipped entirely while a native Slate
	 *  drag-drop is in progress so a live mark-reorder drag is never yanked out from under itself. */
	FString ComputeStructuralSignature() const;
	void RebuildIfSignatureChanged();
	void RebuildRows();

	/** Called by a row's drag-drop grip on drop: computes the new full mark order and issues ONE
	 *  Edit::ReorderMarks (doc 55 S4.10). */
	void HandleReorderDrop(FString SourceMarkName, FString TargetMarkName, bool bInsertAfter);

	TSharedRef<SWidget> BuildHeaderRow();
	TSharedRef<SWidget> BuildToolRow();
	TSharedRef<SWidget> BuildGridHeader();
	TSharedRef<SWidget> BuildMarkRow(const FString& MarkName);
	TSharedRef<SWidget> BuildFooter();
	TSharedRef<SWidget> BuildProgressBlock();
	TSharedRef<SWidget> BuildPrimaryButtonRow();

	FText GetTitleSubtitleText() const;
	FText GetStateBadgeText() const;
	FSlateColor GetStateBadgeColor() const;
	FSlateColor GetStateBadgeTextColor() const;
	TSharedRef<SWidget> BuildSecondaryChips();
	EVisibility GetSecondaryChipsVisibility() const;

	FText GetDisplayNameText() const;
	void OnDisplayNameCommitted(const FText& NewText, ETextCommit::Type CommitType);

	FText GetSummaryText() const;
	FText GetWarningsText() const;
	bool HasWarnings() const;

	EVisibility GetToolRowVisibility() const;
	EVisibility GetProgressVisibility() const;
	bool IsGridLocked() const;

	FText GetProgressText() const;
	TOptional<float> GetProgressFraction() const;

	FText GetPrimaryButtonText() const;
	bool IsPrimaryButtonEnabled() const;
	FReply OnPrimaryButtonClicked();
	bool ShouldShowRebakeButton() const;
	FReply OnRebakeClicked();

	FReply OnCloseClicked();
	void OnAddMarksToggled(bool bToggled);
	FReply OnDeleteMarkClicked();
	bool IsDeleteMarkEnabled() const;

	void OnShowOtherTakesToggled(ECheckBoxState NewState);
	ECheckBoxState GetShowOtherTakesState() const;

	TSharedPtr<SVerticalBox> RowContainer;
	TSharedPtr<STheatreIconToggleButton> AddMarksButton;

	/** Empty while no take is carded. Cached purely to detect a structural change that warrants a
	 *  full row rebuild - see ComputeStructuralSignature. */
	FString LastBuiltSignature;

	/** The last refused StartBake/ActivateTake from this card's buttons, shown first in the footer
	 *  (doc 55 S4.6: "refusal -> footer error"); cleared by the next action that succeeds. */
	FString LastActionError;
};
