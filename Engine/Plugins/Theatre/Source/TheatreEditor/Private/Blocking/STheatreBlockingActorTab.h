// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Blocking/TheatreRouteEdit.h"
#include "TheatreBlockingPairText.h"
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/STheatreDropDownPill.h"

class SBox;
class SMenuAnchor;
class SScrollBox;
class SWrapBox;
class SVerticalBox;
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

	// ---- "Arrive with" (doc 94 4.4, slice S5; character cards) ----
	/** Into the card's compact row (tray round 2): the small pill ("Arrive with Manny1 at m004" / "Arrive with..."), the preview's short
	 *  status ("late 0.4 s", the sentence + basis in its tooltip), and the leader-side note ("leads Manny2"). The pill opens the inline
	 *  picker (MakeSyncForm). */
	void AddSyncItems(const FTheatreRouteMarkView& Mark, const TSharedRef<SWrapBox>& Row);
	/** The picker: another cast character (loop-making ones left out, each with a line saying why), that character's marks, the offset
	 *  ("after" / "before", seconds), Set / Clear / Cancel. Set and Clear are ONE animlib.set_route_mark_sync each = one Ctrl+Z. */
	TSharedRef<SWidget> MakeSyncForm(const FTheatreRouteMarkView& Mark);
	void OpenSyncForm(const FTheatreRouteMarkView& Mark);
	void CloseSyncForm();
	/** Pick the character in the open picker; reads its take's marks (TheatreRouteTakeReader) when they are not read yet. */
	void ChooseSyncLeader(const FString& LeaderPrim);
	void SubmitSync(const FString& MarkName);
	void ClearSync(const FString& MarkName);
	/** Characters that already follow this one, directly or through others (the projection's dependencies): naming one would loop. */
	TSet<FString> FindPrimsFollowingThis() const;

	// ---- directed takedowns (doc 95 C3; the pure rules and words are TheatreBlockingPair) ----
	/** Inside a `paired` beat's card: the victim's takedown or the attacker's tie in plain words (preview-driven lines bound, so a preview
	 *  landing never rebuilds), the validity problems (red), "Not recordable yet", and the actions: Change takedown... (victim), Tie to
	 *  takedown... and Place attacker / Re-place (attacker). */
	TSharedRef<SWidget> MakePairBlock(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat);
	/** Doc 95 "As built (tray layout + takedown setup)": the amber "Re-place <attacker>" at the TOP of an attacker's contact-mark card while
	 *  the mark is more than 2 cm off the takedown's spot (bound; collapsed otherwise). Null for a mark with no attack beat. */
	TSharedPtr<SWidget> MakeContactBanner(const FTheatreRouteMarkView& Mark);
	/** "Attack from: front / behind / left / right" on a tied attacker's beat (the nearest side marked "*"): FTheatreBlockingTieService::
	 *  ChangeAttackSide = the VICTIM's beat rewritten (one Ctrl+Z), then the automatic Re-place. */
	TSharedRef<SWidget> MakeAttackSideRow(const FTheatreRouteMarkView& Mark, const TheatreBlockingPair::FAuthored& A);
	/** The "Takedown..." picker, inline under the card like the "Arrive with" picker: where the attacker comes from, then the catalogue's
	 *  standing takedowns for that side (label + strike). One add_route_beat (new) or set_route_beat (change) = one Ctrl+Z. */
	TSharedRef<SWidget> MakeTakedownForm(const FTheatreRouteMarkView& Mark);
	/** BeatName empty = a new takedown beat on MarkName; else change that victim beat. Direction = the side to start on (may be empty). */
	void OpenTakedownForm(const FString& MarkName, const FString& BeatName, const FString& Direction);
	void CloseTakedownForm();
	void SubmitTakedown(const FString& MarkName, const FString& BeatName, const FString& Direction, const FString& VariantId, const FString& Label);
	/** The "Tie to takedown..." picker: the victim takedown beats of the OTHER cast characters' chosen takes (characters that already wait
	 *  for this one are left out, each with a line: tying to one would loop). */
	TSharedRef<SWidget> MakeTieForm(const FTheatreRouteMarkView& Mark);
	/** BeatName empty = add an attacker beat on MarkName, then tie it (one batch = one Ctrl+Z); else re-tie that attacker beat. */
	void OpenTieForm(const FString& MarkName, const FString& BeatName);
	void CloseTieForm();
	void SubmitTie(const FString& MarkName, const FString& BeatName, const FString& LeaderTakePath, const FString& LeaderMark, const FString& LeaderBeat, const FString& Label);
	/** place_route_pair_attacker at the preview's derived spot: Re-place moves MarkName; Place adds a contact mark and removes BeatName
	 *  from its old mark in the same batch (one Ctrl+Z). */
	void SubmitPlace(const FString& MarkName, const FString& BeatName, const TheatreBlockingPair::FPlaceDecision& Decision);
	/** An edit's returned view carries a pair's stored fields only (no catalogue entry, partner names or problems), and the service does
	 *  not re-read after its own edits: ask for ONE get_route_take after any edit of a take that has (or now gets) a paired beat. */
	static void RequestPairReload();
	/** "b003 on m002" for the observed take's paired beat (the first), else empty. */
	static FString FindExistingPairedBeat(const FTheatreRouteTakeView& V);

	// ---- prop / camera takes (doc 93 K7): the same marks row, card selection and Add Marks, with their own pills ----
	/** A prop / camera mark card: name, kind, exact arrive time, Delete; hold; orient + end (props); the aim (cameras). */
	TSharedRef<SWidget> MakeKinematicCard(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, bool bSelected);
	/** Between two prop / camera cards: the leg's travel time (required to record) and ease. */
	TSharedRef<SWidget> MakeKinematicLegPill(const FTheatreRouteMarkView& Mark);
	/** set_route_mark of one string field; empty Value clears it. */
	void SetMarkString(const FString& MarkName, const TCHAR* Field, const FString& Value, const FText& Label);
	void SetHold(const FString& MarkName, const FString& Text);
	/** Props: "yaw, pitch, roll" (degrees) -> the leg's face offset; blank clears it. */
	void SetFaceOffset(const FString& MarkName, const FString& Text);
	/** "x, y, z" (UE cm) -> a 'point' aim. */
	void SetAimPoint(const FString& MarkName, const FString& Text);
	/** A 'direction' aim = the camera's forward as it is in the viewport now (pilot or move it first). */
	void AimAsCameraLooks(const FString& MarkName);
	/** Click a character / prop in the viewport -> a 'target' aim. */
	void PickAimTarget(const FString& MarkName);
	/** Remove the mark's aim (it holds the earlier mark's). */
	void ClearAim(const FString& MarkName);

	// ---- the prop take's own row, above its marks (doc 100 G5 Follow ground; doc 99 H6 Held by) ----
	/** A prop take: "Follow ground" (not on a held prop), "Held by ..." (cast characters / Not held), the joint, the grip line,
	 *  Capture grip, Copy grip from, Discard nudge. The pure rules and words are TheatreRoutePropTray. */
	TSharedRef<SWidget> MakePropTakeRow(const FTheatreRouteTakeView& V);
	/** A character take whose character holds props (the shot projection's held_by, chosen prop takes only): "Holds: rifle_1 (right
	 *  hand)". Always a widget: collapsed (and re-read per paint) while it holds nothing. */
	TSharedPtr<SWidget> MakeHoldsLine();
	/** 2026-11-19 Arms row (a character take): what the character holds as a weapon (any weapon: the stances and actions come from
	 *  get_route_take `arms`, i.e. beat_clips.json upper.<weapon>), "+ Stance" / "+ Action", and one row per upper-body item. Each
	 *  edit is ONE add / set / remove_route_upper_item = one Ctrl+Z. Before it, stances and actions could only be added by the agent. */
	TSharedRef<SWidget> MakeArmsRow(const FTheatreRouteTakeView& V);
	TSharedRef<SWidget> MakeUpperItemRow(const FTheatreRouteTakeView& V, const FTheatreRouteUpperItemView& Item);
	/** Kind "stance" (Value = carry | hip | ads) or "action" (Value = an action name), timed from the selected mark's arrival (the
	 *  shot start when START or nothing is selected). */
	void AddUpperItem(const FString& Kind, const FString& Value);
	/** set_route_upper_item ItemName with Kw's fields (an empty `clear` list is not sent). */
	void SetUpperItem(const FString& ItemName, const TSharedRef<FJsonObject>& Kw, const FText& Label);
	/** A seconds field: blank clears Field (back to its default), a number sets it, anything else is refused with a notice. */
	void CommitUpperSeconds(const FString& ItemName, const TCHAR* Field, const FString& Text, bool bMustBePositive);
	void RemoveUpperItem(const FString& ItemName);

	// ---- doc 129 "Loosen a group" (STheatreBlockingActorTabLoose.cpp): a character take's pace and START / STOP delays ----
	/** The take row's "Pace %" field (a character take). Blank / 0 / off removes it. One animlib.set_route_loose = one Ctrl+Z. */
	TSharedRef<SWidget> MakeLooseRow(const FTheatreRouteTakeView& V);
	/** Into a mark card's compact row: "leaves +x.xx s" on START and every STOP card (nothing on any other mark). */
	void AddLooseDelaySlot(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, const TSharedRef<SWrapBox>& Row);
	void CommitLoosePace(const FString& Text);
	void CommitLooseDelay(const FString& MarkName, const FString& Text);
	/** ONE edit (one Ctrl+Z): set_route_mark height_mode 'ground' on every mark (bOn), or clear it on every ground mark. */
	void SetFollowGround(bool bOn);
	/** set_route_hold: Holder (a cast character's prim) at Joint (empty = keep the hold's joint, hand_r for a new hold). */
	void SetHolder(const FString& Holder, const FString& Joint, const FText& Label);
	void RemoveHold();
	/** set_route_hold_weapon: rifle | pistol | shotgun | none; empty = the prop's own setting decides. */
	void SetHoldWeapon(const FString& Weapon);
	/** capture_route_hold_grip at the time the viewport shows (the stage actor's), one Ctrl+Z for the grip (the nudge is not undone). */
	void CaptureGrip();
	void DiscardNudge();
	void CopyGripFrom(const FString& FromTakePath, const FText& Label);

	// ---- Follows (doc 101 convoy on a prop take, doc 102 follow camera on a camera take) ----
	/** The prop row's Follows pill (cast props / Not following), its gap (spacing cm OR delay s) and sideways offset, and its FOLLOW_*
	 *  problems. Off on a held prop. Writes through UTheatreRouteEditService::SubmitPropFollow / SubmitRemovePropFollow. */
	void AddPropFollowSlots(const FTheatreRouteTakeView& V, const TSharedRef<SWrapBox>& Row, const TSharedRef<SVerticalBox>& Problems);
	/** A camera take's own row: Follows (cast props / Not following), Capture offset, lag, pitch / roll, Clear. Writes through
	 *  UTheatreRouteEditService::SubmitCameraFollow / SubmitClearCameraFollow / SubmitCaptureCameraFollowOffset. */
	TSharedRef<SWidget> MakeCameraTakeRow(const FTheatreRouteTakeView& V);
	/** 2026-11-04: a camera row's "Ground clearance" pill + cm field (UTheatreRouteEditService::SubmitCameraClearance). */
	void AddCameraClearanceSlots(const FTheatreRouteTakeView& V, const TSharedRef<SWrapBox>& Row);
	/** 2026-11-04: a prop row's "Bank into turns" toggle + strength field (UTheatreRouteEditService::SubmitPropBank). */
	void AddPropBankSlots(const FTheatreRouteTakeView& V, const TSharedRef<SWrapBox>& Row);
	/** 2026-11-04: the preview's amber lines under a prop / camera row (FTheatreRouteTakeView::KinematicNotes), bound live. */
	TSharedRef<SWidget> MakeKinematicNotes();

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
	/** Doc 95 "As built (get-up)": the victim's "after:" pill - set_route_beat pair_after = "staysDown" | "getsUp" (one Ctrl+Z). */
	void SetPairAfter(const FString& MarkName, const FString& BeatName, const FString& Value);
	void CommitTurn(const FString& MarkName, const FTheatreRouteBeatView& Beat, int32 Mode, const FString& Text);
	void CommitDraft(const FString& MarkName);
	/** 2026-11-11 "Pick the seat": arm the viewport pick; the clicked prim + where the click hit it -> ONE animlib.add_route_sit (a sit place
	 *  on that prim, or the one already within 30 cm there, + the sitOn beat on MarkName; one Ctrl+Z). Armed by + Beat > sitOn at once. */
	void PickSeat(const FString& MarkName);
	/** PickSeat's write. Static: the viewport pick may land after this tab is gone. */
	static void WriteSit(const FString& TakePath, const FString& MarkName, const FString& SeatPath);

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

	/** The "Arrive with" picker: open on SyncFormMark (empty = closed), the character / mark / offset chosen so far. Local UI state. */
	FString SyncFormMark;
	FString SyncFormLeaderPrim;
	FString SyncFormLeaderMark;
	FString SyncFormOffset;
	bool bSyncFormBefore = false;
	/** The picker's reads of other characters' takes (by take path), re-read each time the picker opens. */
	TMap<FString, FTheatreRouteTakeView> SyncLeaderViews;
	TMap<FString, FString> SyncLeaderErrors;
	TSet<FString> SyncLeaderReadsInFlight;

	/** The "Takedown..." picker: open on TakedownFormMark (empty = closed); TakedownFormBeat empty = a new beat; the side chosen so far.
	 *  The catalogue is re-read from disk each time the picker opens (the lead edits it by hand). Local UI state. */
	FString TakedownFormMark;
	FString TakedownFormBeat;
	FString TakedownFormDirection;
	TheatreBlockingPair::FCatalogue TakedownCatalogue;

	/** The "Tie to takedown..." picker: open on TieFormMark (empty = closed); TieFormBeat empty = add an attacker beat. Its reads of the
	 *  other characters' chosen takes (by take path), re-read each time it opens. */
	FString TieFormMark;
	FString TieFormBeat;
	TMap<FString, FTheatreRouteTakeView> TieViews;
	TMap<FString, FString> TieErrors;
	TSet<FString> TieReadsInFlight;

	/** The "Held by" row's "other joint" text field is open (the joint menu's "Other joint..."). Local UI state. */
	bool bHoldJointFieldOpen = false;

	/** The Follows gap field shows this mode ("spacing" | "delay") until a value is committed; empty = the stored mode. Local UI state
	 *  (switching the mode alone writes nothing: the new mode needs its own number). */
	FString FollowGapModeUI;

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
