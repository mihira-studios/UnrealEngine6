// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/STheatreDropDownPill.h"

class SBox;
class SMenuAnchor;
class SScrollBox;
class FJsonObject;

/**
 * The Blocking tray's actor tab for one cast character: the MANUAL Route editor (doc 66 9A.3, build plan C5 / D2; the lead's
 * ruling 2026-10-12: manual edits apply immediately, Ctrl+Z / Ctrl+Y).
 *
 *   marks row   - one horizontally scrolling row of fixed-width MARK CARDS (name, kind, predicted arrive time, Delete top-right,
 *                 + Beat and the traversal control under the name, the traversal's verdict, then the beats as compact cards
 *                 stacked inside the card);
 *   traversal   - the lead's rulings (doc 89, 2026-10-13): walking around is the DEFAULT and nothing is stored for it; the
 *                 solve preview DETECTS and the card SHOWS. A mark ON TOP of an obstacle gets a mantle / climb automatically
 *                 (nothing stored): "Arrive by: climb (auto, ~N cm onto X)", with an override menu. A vault in the way of a leg is
 *                 SUGGESTED on the card of the mark the leg goes into ("vault available: X in the way (walk-around +N m)") and
 *                 stored only when accepted. A stored traversal is an override and reads "(set)"; "back to auto" removes it. The
 *                 stored shape is the lead's AUTHORING CHANGE: a traversal is a MARK ON THE OBSTACLE ("Pass by: vault / hurdle" on
 *                 a pass-through mark, "Arrive by: climb / mantle" on a mark on top; one kind, `mantle`: the obstacle's height
 *                 picks mantle or climb, 150 cm) - ONE leg event on the leg into the mark, always pinned (TheatreRouteCrossing's
 *                 pin), ONE add/set_route_event. The obstacle is clicked in the viewport (FTheatreBlockingMode::ArmPrimPick) when the
 *                 mark has none yet. The card shows the crossing's verdict in plain words, why a traversal could not be used (red),
 *                 whether the bake can play it, and a missing obstacle. An unpinned event (the earlier "+ Event" menu) is shown
 *                 read-only until the option is chosen again ("re-pick to pin");
 *   leg pills   - between marks: gait (auto / walk / run) and travel time (natural / authored seconds), edited inline;
 *   beat cards  - inside their mark card: drag to reorder, edit length / key value, delete; provider, variant, elastic and
 *                 until-shot-end live in a collapsed "Advanced" section; each shows its start and length inside the mark's stay
 *                 and its preview status when the solve preview reports them;
 *   no take yet - a "Create Route take" button.
 *
 * It reads UTheatreRouteEditService (a projection) and writes ONLY through its SubmitEdit; it never touches USD or Python. A
 * refusal's message is shown inline, verbatim, until the next edit. Structure is rebuilt on the service's OnViewChanged
 * (deferred to its tick, never from inside a widget callback); preview-derived text (arrive times, beat offsets) is bound
 * through lambdas, so a preview arriving mid-typing never tears a text box down.
 */
class STheatreBlockingActorTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingActorTab) {}
		/** The cast character's slot prim, e.g. /world/sc_02/chr/paler_1. */
		SLATE_ARGUMENT(FString, PrimPath)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreBlockingActorTab() override;

private:
	/** One menu row: the shared drop-down pill's item (label, tooltip, enabled, checked, action). */
	using FMenuItem = FTheatreDropDownPillItem;

	void Rebuild();
	/** Next-tick rebuild for local UI state changes made inside a widget callback (never destroy a widget under its own click). */
	void RequestRebuild();

	TSharedRef<SWidget> MakeToolbar(const FTheatreRouteTakeView& V, const TArray<FTheatreRouteTakeChoice>& Choices);
	TSharedRef<SWidget> MakeMessages();
	TSharedRef<SWidget> MakeNoTake(const TArray<FTheatreRouteTakeChoice>& Choices);
	TSharedRef<SWidget> MakeMarksRow(const FTheatreRouteTakeView& V);
	TSharedRef<SWidget> MakeMarkCard(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, bool bSelected);
	TSharedRef<SWidget> MakeLegPill(const FTheatreRouteMarkView& Mark);
	/** The card's scrolling part: the traversal's verdict (if the mark has a traversal), then the beats. Scrolls on its own once it
	 *  holds more than one item (BeatStackItems). */
	TSharedRef<SWidget> MakeBeatStack(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Traversal);
	static int32 BeatStackItems(const FTheatreRouteMarkView& Mark);
	/** The Pass by / Arrive by menu pill of a non-START mark: the stored traversal ("(set)"), the automatic climb ("auto"), or walk.
	 *  Check = UTheatreRouteEditService::CheckTraversal, run once per card. */
	TSharedRef<SWidget> MakeTraversalPill(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Check);
	/** What sits directly under the card's buttons, outside the scrolling stack so it is never buried: why the traversal could not be
	 *  used (red), guideline warnings (amber), and a vault suggestion with its Accept buttons (neutral). Null: nothing to say. */
	TSharedPtr<SWidget> MakeTraversalNotes(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Check);
	/** The traversal's verdict, the beat stack's first item (crossing validity, bake note, missing obstacle, unpinned). Null widget: none. */
	TSharedRef<SWidget> MakeTraversalStatus(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Check);
	TSharedRef<SWidget> MakeBeatRow(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat);
	TSharedRef<SWidget> MakeBeatKeyValue(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat);
	TSharedRef<SWidget> MakeBeatAdvanced(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat);
	TSharedRef<SWidget> MakeDraftForm(const FTheatreRouteMarkView& Mark);

	// ---- prop / camera takes (doc 93 K7): the same marks row, card selection and Add Marks, with their own pills ----
	/** A prop / camera mark card: name, kind, exact arrive time, Delete; hold; orient + end (props); the aim (cameras). */
	TSharedRef<SWidget> MakeKinematicCard(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, bool bSelected);
	/** Between two prop / camera cards: the leg's travel time (required to record) and ease. */
	TSharedRef<SWidget> MakeKinematicLegPill(const FTheatreRouteMarkView& Mark);
	/** set_route_mark of one string field; empty Value clears it. */
	void SetMarkString(const FString& MarkName, const TCHAR* Field, const FString& Value, const FText& Label);
	void SetHold(const FString& MarkName, const FString& Text);
	/** "x, y, z" (UE cm) -> a 'point' aim. */
	void SetAimPoint(const FString& MarkName, const FString& Text);
	/** A 'direction' aim = the camera's forward as it is in the viewport now (pilot or move it first). */
	void AimAsCameraLooks(const FString& MarkName);
	/** Click a character / prop in the viewport -> a 'target' aim. */
	void PickAimTarget(const FString& MarkName);
	/** Remove the mark's aim (it holds the earlier mark's). */
	void ClearAim(const FString& MarkName);

	// ---- small widget factories ----
	TSharedRef<SWidget> MakePill(const FText& Label, const FText& Tooltip, TFunction<void()> OnClicked, bool bEnabled = true, bool bOn = false, bool bLarge = false, bool bDestructive = false);
	TSharedRef<SWidget> MakeMenuPill(const FText& Label, const FText& Tooltip, TArray<FMenuItem> Items, bool bEnabled = true, bool bLarge = false, bool bPrimary = false);
	TSharedRef<SWidget> MakeTextField(const FString& Value, const FText& Hint, float Width, TFunction<void(const FString&)> OnCommit, TAttribute<FText> HintOverride = TAttribute<FText>());
	TSharedRef<SWidget> MakeLabeled(const FText& Label, TSharedRef<SWidget> Field);

	// ---- edits (each is ONE service SubmitEdit = one atomic = one undo step) ----
	void Submit(const TCHAR* Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label) const;
	// Marks are ADDED by clicking in the viewport (the toolbar's Add Marks toggle -> UTheatreRouteEditService::SetMarkPlacementArmed).
	void DeleteMark(const FString& MarkName);
	void SetGait(const FString& MarkName, const FString& Gait);
	void SetTravel(const FString& MarkName, const FString& Text);
	void SetEndBehavior(const FString& MarkName, const FString& Behavior);
	void AddBeat(const FString& MarkName, const FString& Kind);
	void DeleteBeat(const FString& MarkName, const FString& BeatName);
	void ReorderBeat(const FString& MarkName, const FString& DraggedBeat, const FString& TargetBeat, bool bAfter);
	/** Pass by / Arrive by: Kind (vault | hurdle | mantle) over the mark's known obstacle (when it is still on the stage and not
	 *  ground / building scale); else - none known - the obstacle found under the mark without a click
	 *  (UTheatreRouteEditService::FindObstacleAtMark); else, or with bPickObstacle ("Pick another obstacle..."), one clicked in the
	 *  viewport (ground / building-scale clicks refused, picking stays armed). Writes ONE add_route_event / set_route_event with the
	 *  crossing's pin. */
	void SetTraversal(const FString& MarkName, const FString& Kind, bool bPickObstacle);
	/** "back to auto": ONE remove_route_event of the mark's stored traversal. */
	void RemoveTraversal(const FString& MarkName, const FString& EventName);
	/** Compute the pin and submit. How = how the obstacle was found (logged). Static: the viewport pick may land after this tab is gone. */
	static void WriteTraversal(const FString& TakePath, const FString& MarkName, const FString& Kind, const FString& ObstaclePath, const FString& How);
	void CommitBeatDuration(const FString& MarkName, const FString& BeatName, const FString& Text);
	void ToggleBeatFlag(const FString& MarkName, const FString& BeatName, const TCHAR* Field, bool bNewValue);
	void CommitBeatText(const FString& MarkName, const FString& BeatName, const TCHAR* Field, const FString& Text);
	void CommitTurn(const FString& MarkName, const FTheatreRouteBeatView& Beat, int32 Mode, const FString& Text);
	void CommitDraft(const FString& MarkName);

	static const FTheatreRouteBeatView* FindBeat(const FString& MarkName, const FString& BeatName);
	static const FTheatreRouteEventKind* FindEventKind(const FString& Kind);
	static FText Secs(double Value);

	FString PrimPath;
	TSharedPtr<SBox> Host;
	TSharedPtr<SScrollBox> MarksScroll;
	FDelegateHandle ViewChangedHandle;
	bool bObserving = false;
	bool bRebuildQueued = false;
	float SavedMarksOffset = 0.f;

	/** sitOn / lookAt need fields a bare "add" cannot supply: a draft form collects them, then ONE add_route_beat. */
	FString DraftMark;
	FString DraftKind;
	FString DraftTarget;
	FString DraftPlaceRef;
	FString DraftSlot;

	/** Turn beats: 0 = degrees, 1 = face direction, 2 = target. Local until a value is committed ("MARK/BEAT" -> mode). */
	TMap<FString, int32> TurnModeUI;

	/** Beat cards whose "Advanced" section is expanded ("MARK/BEAT"). Local UI state; survives rebuilds. */
	TSet<FString> AdvancedOpen;

	/** Each mark card's vertical beat scroll, and its offset across a rebuild (keyed by mark name). */
	TMap<FString, TWeakPtr<SScrollBox>> BeatScrolls;
	TMap<FString, float> SavedBeatOffsets;

	FSlateBrush PillBrush;
	FSlateBrush PillOnBrush;
	FSlateBrush CardBrush;
	FSlateBrush CardSelectedBrush;
	FSlateBrush RowBrush;
	FButtonStyle FlatStyle;
};
