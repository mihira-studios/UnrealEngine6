// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SEditableTextBox;
struct FTheatreRouteMarkView;
struct FTheatreRouteTakeView;
namespace TheatreBlockingCast { struct FCastColumn; }

/**
 * choreoGRAPH's Cast view (doc 94 15.2 / 15.3, 15.10 slice 5): the tray's first tab (it replaced the Scene placeholder). One LANE per
 * cast character; COLUMNS are ROWS (TheatreRouteRow::ComputeMembership via UTheatreRouteGroupService::GetMembership) - a mark in no
 * row gets a column of its own, blank for the others (column order: TheatreBlockingCast::ComputeColumns).
 *
 *   selection  - a checkbox on each lane header; Ctrl-click a lane name toggles it, Shift-click adds every lane from the last one
 *                clicked; a plain click on a name opens that character's own tab (the per-character editor, unchanged) and never
 *                changes the selection (MY call: a stray click must not drop a four-character selection). Shift-click in the viewport
 *                toggles too (FTheatreBlockingMode, slice 9).
 *   header     - only with two or more ticked: "Together: Manny1 (leader), Manny2", the leader drop-down (re-points the existing rows'
 *                "Arrive with" through UTheatreRouteGroupService::ChangeLeader; greyed with the reason when the links are not a star),
 *                "Sync: every mark | stops and goal", "Spacing <n> cm", "+ Row", "Moves together while selected", and the service's
 *                last refusal / note.
 *   row tools  - for the selected column (click its header): Delete row, Re-lay row, gait, travel time (the leader's leg only), + Beat
 *                (with "elastic on followers"), Accept vault. Each is ONE group-service edit = one Ctrl+Z.
 *   cells      - kind, gait, predicted arrive and the "Arrive with" badge ("with Manny1" / amber "0.4 s late" / "0.3 s early") from the
 *                group service's per-member solve previews (doc 94 17d; leaders first), "predicting..." while one is due or running.
 *                A mark holding a takedown (doc 95 C3) shows "takedown by Manny2" / "takedown of Manny1" on the badge line instead
 *                (TheatreBlockingPair::CellBadge), its card lines in the tooltip.
 *
 * Never says "group" (doc 94 15.2: a group is an island). Reads FTheatreBlockingMode (selection) and UTheatreRouteGroupService (marks,
 * rows); writes selection through the mode's setters and edits only through the group service's row-edit contract. Never touches USD or
 * Python. Rebuilt (next tick) on the mode's OnStateChanged and the service's OnChanged; a rebuild waits while one of its text fields
 * has keyboard focus, so typing is never torn down.
 */
class STheatreBlockingCastView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingCastView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreBlockingCastView() override;

private:
	void RequestRebuild();
	void Rebuild();
	bool IsTyping() const;

	/** Ties (lead 2026-10-25; tray round 2): ONE wrapping line - "CAST", the "TIES (n)" collapse toggle, one chip per tie
	 *  (TheatreBlockingTies::TieChips: "scaler_1 → Bro_1, paler_1 · with", the set's colour swatch, a warning glyph for a tie naming another
	 *  take, the sentence in the tooltip), clickable (FTheatreBlockingMode::ApplyTieRow); then "untied: n" / "reading..." / "ties unknown: n"
	 *  as small words with their sentences in tooltips. */
	TSharedRef<SWidget> MakeTiesList();
	TSharedRef<SWidget> MakeTogetherHeader();
	TSharedRef<SWidget> MakeRowTools(int32 RowIndex, int32 RowNumber);
	/** Doc 129 "Loosen a group": Loosen / more / less / clear, the "Show all" toggle and the one summary line (a row of the Together header). */
	TSharedRef<SWidget> MakeLoosenBar();
	TSharedRef<SWidget> MakeGrid(const TArray<FString>& Lanes);
	TSharedRef<SWidget> MakeLaneHeader(const FString& Prim);
	TSharedRef<SWidget> MakeColumnHeader(const TheatreBlockingCast::FCastColumn& Column, int32 RowNumber);
	/** bPredicting: the member's preview is due or running (FTheatreRouteGroupMember::bPreviewPending) - the cell says "predicting..." and
	 *  shows the stored "Arrive with" only, never a stale late / early number. */
	TSharedRef<SWidget> MakeCell(const FTheatreRouteTakeView& View, int32 MarkIndex, bool bInSelectedColumn, bool bPredicting);

	TSharedRef<SWidget> MakePill(const FText& Label, const FText& Tooltip, TFunction<void()> OnClicked, bool bEnabled = true, bool bOn = false, bool bDestructive = false);
	TSharedRef<SWidget> MakeTextField(const FString& Value, const FText& Hint, float Width, TFunction<void(const FString&)> OnCommit, TSharedPtr<SEditableTextBox>& OutBox);
	TSharedRef<SWidget> MakeLine(const FString& Text, const TCHAR* ColourToken, bool bWrap = true);

	void HandleLaneClicked(const FString& Prim);
	void SetLaneTicked(const FString& Prim, bool bTicked);
	void CommitSpacing(const FString& Text);
	void CommitRowTravel(int32 RowIndex, const FString& Text);

	/** The row the selected column shows now (SelectedColumnKey resolved against the current membership), or INDEX_NONE. */
	int32 ResolveSelectedRow() const;
	/** Remember RowIndex's column by one of its marks ("<take path>|<mark>"), so it survives the row indices moving after an edit. */
	void SelectRow(int32 RowIndex);

	/** The cast characters (lanes): ordered by ties - each set of tied characters together (root leader first, leaders before followers),
	 *  in the Ties list's order - then the untied in cast order. Props / cameras are not lanes: rows are characters only (doc 94 15.5). */
	static TArray<FString> GetLanes();
	/** Doc 129: with two or more together and "Show all" off, ONLY the characters together (the leader first, then the order ticked);
	 *  otherwise GetLanes() (the whole cast). */
	static TArray<FString> GetVisibleLanes();
	/** The edit service's merged preview for TakePath's MarkName when that take is the one it observes (else null). The fallback when the
	 *  group service has no preview of its own for the member (preview switched off, or not a character take). */
	static const FTheatreRouteMarkView* FindPreviewMark(const FString& TakePath, const FString& MarkName);

	TSharedPtr<SBox> Host;
	bool bRebuildQueued = false;
	FTSTicker::FDelegateHandle RebuildTickHandle;

	/** The last lane clicked / ticked: Shift-click adds the lanes between it and the clicked one. */
	FString AnchorLane;
	FString SelectedColumnKey;
	/** "+ Beat" for a row: make the followers' beats elastic (the director's "wait here", doc 94 15.7). Off by default (MY call). */
	bool bElasticOnFollowers = false;
	/** A field this view found unparsable (spacing, travel time). Shown until the next rebuild after a good edit. */
	FString LocalError;

	TSharedPtr<SEditableTextBox> SpacingBox;
	TSharedPtr<SEditableTextBox> TravelBox;

	FSlateBrush PillBrush;
	FSlateBrush PillOnBrush;
	FSlateBrush CellBrush;
	FSlateBrush CellSelectedBrush;
	FSlateBrush HeaderBrush;
	/** White, rounded: tinted per tie colour (SBorder::BorderBackgroundColor) for the swatches and lane stripes. */
	FSlateBrush SwatchBrush;
	/** The focused character's lane header outline. */
	FSlateBrush LaneFocusBrush;
	FButtonStyle FlatStyle;
};
