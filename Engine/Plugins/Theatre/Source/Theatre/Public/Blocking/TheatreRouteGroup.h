// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreRouteGroupService - choreoGRAPH's "several characters directed together" (doc 94 section 15, slice 4: read + build a row).
//
// Lead rulings 2026-10-24 (doc 94 section 13): a side-by-side ROW of marks, one per selected character, across the direction of travel,
// spacing a setting (default 100 cm); the leader is picked in the tray; "move together while selected" - NO lasting group / link (the
// only stored tie is "Arrive with" on each follower's mark); sync every row mark or only stops / goal is "the director's choice".
//
// This service (new files on purpose - doc 94 15.9 R1: the route edit service is single-take and owned by another track):
//   - READS one take per selected member - the take the tray shows for it (UTheatreRouteEditService::GetChosenTakeForPrim, ONE take per
//     cast member, as Play / Record) - with querylib.get_route_take, re-read when that take's projected input hash moves (an outside
//     edit, an undo / redo of a row) and after each of its own writes;
//   - "+ Row": armed, a dotted preview row follows the cursor over the viewport (one disc per member, dropped to the stage ground: grey =
//     fine, amber = the mark lands on top of something and will climb, red = no ground there); a click builds the row;
//   - BUILDS a row as ONE manual edit: an animlib.add_route_mark per member take (explicit take_path each) + a final
//     animlib.apply_route_row_sync with the current sync choice, sent through UTheatreRouteEditService::SubmitSteps - one capture, one
//     all-or-nothing write over every member's route file, ONE Ctrl+Z (the multi-take undo the edit service already records).
// Never writes outside SubmitSteps; never a group / moment / island in the data (both stay solo takes and bake as such).
//
// The step list is computed by TheatreRouteGroup::PlanRow (pure, tested as Theatre.Route.Row.BuildSteps.*); the service only feeds it
// the world (ground traces, the viewport camera) and the takes it read. The selection itself is the editor's UI state
// (FTheatreBlockingShellState in TheatreEditor), pushed in with SetGroup. Game thread only.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"

#include "Blocking/TheatreRouteEdit.h"
#include "Blocking/TheatreRouteRow.h"

#include "TheatreRouteGroup.generated.h"

class AActor;
class IInputProcessor;
class ULineBatchComponent;
class UTheatreShots;

namespace TheatreRouteGroup
{
	/** Doc 129 (declared below with the Loosen planner). */
	enum class ELoosenAction : uint8;
}

/** The pure half of building a row: members' takes in, slot positions and the ONE batch of steps out. No world, no UObject, no Python. */
namespace TheatreRouteGroup
{
	/** Doc 89 (lead): a mark on top of an obstacle at least this far above the walk in climbs automatically ("below that it is a step").
	 *  Used ONLY for the preview disc's amber hint (the slot is higher than the member's current last mark by at least this); nothing is
	 *  refused or written from it. */
	inline constexpr double GClimbHintRiseCm = 45.0;

	/** One selected character as the row builder needs it. */
	struct FRowMember
	{
		/** Refusal sentences ("Manny2"); the prim's last segment. */
		FString DisplayName;
		/** The take the tray shows for the character; empty = it has no Route take. */
		FString TakePath;
		/** Non-empty = the take could not be read (get_route_take's refusal, verbatim). */
		FString ReadError;
		/** character | prop | camera (get_route_take "body"). Rows are characters only in v1 (doc 94 15.5). */
		FString Body;
		/** get_route_take "next_serial": the new mark will be m%03d of it. 0 = not reported. */
		int32 NextSerial = 0;
		/** Its marks in route order (index 0 = START), as the row rules read them. */
		TArray<TheatreRouteRow::FRowMarkInput> Marks;
		/** Where it stands now for "+ Row": its last mark WITH a location. Unset = none. */
		TOptional<FVector> Anchor;
	};

	struct FRowPlanInput
	{
		/** In the selection's order (the order ticked). */
		TArray<FRowMember> Members;
		int32 LeaderIndex = INDEX_NONE;
		TheatreRouteRow::ESyncPolicy Policy = TheatreRouteRow::ESyncPolicy::EveryMark;
		/** The click (the row's centre): where the view ray met the scene. */
		FVector Click = FVector::ZeroVector;
		double SpacingCm = TheatreRouteRow::GDefaultSpacingCm;
		/** The last row built's across axis, for a degenerate click (TheatreRouteRow::FRowLayoutInput::PreviousRight). */
		TOptional<FVector> PreviousRight;
		FVector CameraRight = FVector::ZeroVector;
	};

	/** One member's slot of the planned row. */
	struct FRowSlot
	{
		/** The layout's slot (Z = the click's) before the ground drop. */
		FVector Planned = FVector::ZeroVector;
		/** Dropped to the stage ground; unset = no ground there (the whole row is refused). */
		TOptional<FVector> Grounded;
		/** Preview hint only: the slot is GClimbHintRiseCm or more above the member's anchor (the mark will be on top of something). */
		bool bClimbs = false;
	};

	struct FRowPlan
	{
		/** The steps are ready to submit. False = RefusedReason, and Steps / NewMarkNames are empty (never a partial row). */
		bool bOk = false;
		/** One message naming who and why, every problem at once ("Row not placed: Manny2 has no stage ground under its spot; ..."). */
		FString RefusedReason;
		/** The layout as computed (filled whenever there were anchors to lay out, even when refused - the preview draws it). */
		TheatreRouteRow::FRowLayout Layout;
		/** Parallel to the members. Filled whenever Layout is. */
		TArray<FRowSlot> Slots;
		/** Parallel to the members: each new mark's predicted name (m%03d of NextSerial). Filled only when bOk. */
		TArray<FString> NewMarkNames;
		/**
		 * The ONE batch, in order: animlib.add_route_mark per member (the leader first, then the others in selection order; each with an
		 * explicit take_path and location), then animlib.apply_route_row_sync (leader_take_path, rows, policy - and deliberately NO
		 * take_path: the atomic has no such parameter, doc 94 section 16 point 5).
		 */
		TArray<FTheatreRouteEditStep> Steps;
	};

	/** "m%03d" of a serial (stagelib/_route_paths.serial_name); empty for a serial < 1. */
	THEATRE_API FString PredictMarkName(int32 NextSerial);

	/**
	 * Lay the row out (TheatreRouteRow::LayoutRow over the members' anchors), drop each slot with GroundZAt (the caller's stage-ground
	 * trace; unset = no ground), then build the batch. Refused as a WHOLE (doc 94 15.3 point 4) - fewer than two members; a bad leader
	 * index; any member with no Route take, an unreadable one, not a character, no anchor, no usable serial; two members on one take; any
	 * slot with no ground.
	 *
	 * The final apply_route_row_sync carries the NEW row (leader's new mark <- each follower's new mark, offset 0) and, under "stops" only,
	 * the row the edit changes the kind of (doc 94 15.6: "adding row k re-evaluates row k-1"): every follower whose CURRENT last mark
	 * arrives with one of the leader's marks is re-applied against that same leader mark - appending turns that GOAL into a pass-through
	 * mark, which "stops" must now clear (a hold / beat keeps it a STOP and keeps the sync; a non-zero offset is kept by the atomic).
	 * MY call: under "every" that row is not re-sent (no kind change can alter an "every" answer, and re-sending would re-set a sync the
	 * director cleared on purpose with the per-mark pill); and only links the follower already has to the LEADER are re-applied, so a
	 * link to some other character is never re-pointed by a row build.
	 */
	THEATRE_API FRowPlan PlanRow(const FRowPlanInput& Input, TFunctionRef<TOptional<double>(const FVector& Slot)> GroundZAt);

	/** A route edit service take view as a row member (marks -> FRowMarkInput, the anchor, serial, body). */
	THEATRE_API FRowMember MemberFromView(const FTheatreRouteTakeView& View, const FString& DisplayName);
}

/** What the editor pushes in (FTheatreBlockingShellState's group fields). */
struct THEATRE_API FTheatreRouteGroupSelection
{
	/** Slot prims, in the order ticked. */
	TArray<FString> Members;
	FString Leader;
	TheatreRouteRow::ESyncPolicy Policy = TheatreRouteRow::ESyncPolicy::EveryMark;
	double SpacingCm = TheatreRouteRow::GDefaultSpacingCm;

	bool operator==(const FTheatreRouteGroupSelection& Other) const
	{
		return Members == Other.Members && Leader == Other.Leader && Policy == Other.Policy && SpacingCm == Other.SpacingCm;
	}
	bool operator!=(const FTheatreRouteGroupSelection& Other) const { return !(*this == Other); }
};

/** One selected member as the service holds it. */
struct THEATRE_API FTheatreRouteGroupMember
{
	FString PrimPath;
	FString DisplayName;
	/** The tray's take for the prim; empty = none. */
	FString TakePath;
	/** The last successful read (bValid false until one landed). */
	FTheatreRouteTakeView View;
	/** The last read's refusal; empty = it read. */
	FString ReadError;
	/** UTheatreRouteTake::GetInputHash of TakePath when View was read: a different hash = re-read. */
	FString ReadInputHash;

	// ---- doc 94 17d: the member's solve preview (querylib.preview_route_take_solve, merged into View's preview fields) ----
	/** A preview is due or running for this member: its View's preview fields (arrive times, "Arrive with" status) are stale or absent -
	 *  the Cast view shows "predicting...". */
	bool bPreviewPending = false;
	/** TheatreRouteGroup::PreviewInputKey when the merged preview was solved (empty = never previewed). */
	FString PreviewKey;
	/** TheatreRouteGroup::PreviewSignature of the merged preview: when it changes, every member that waits for this one re-previews. */
	FString PreviewSignature;
};

UCLASS()
class THEATRE_API UTheatreRouteGroupService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreRouteGroupService* Get();

	/** Members, reads, arming or the refusal changed (slice 5's Cast view rebuilds from this). Broadcast from the tick. */
	FSimpleMulticastDelegate OnChanged;

	// ---- selection (pushed by the editor; UI state, never written) ----
	/** The editor's group fields. One member or none = not group mode (reads stop, + Row disarms, the edit service's handles return). */
	void SetGroup(const FTheatreRouteGroupSelection& Selection);
	/** Leaving choreoGRAPH: forget everything. */
	void ClearGroup();
	const FTheatreRouteGroupSelection& GetSelection() const { return Selection; }
	/** Two or more members: the group tools apply. */
	bool IsGroupMode() const { return Selection.Members.Num() >= 2; }
	const TArray<FTheatreRouteGroupMember>& GetMembers() const { return Members; }

	// ---- doc 98 G1: the graph's whole-cast reads ----
	/**
	 * The prims the graph shows (the whole cast, any body), in lane order. Each is read and previewed exactly like a selected member (the
	 * same queue, leaders first); only the SELECTION gets handles, rows and the group tools. Empty = not observing. A selected member keeps
	 * its read when it stops being selected and is still observed (and the other way round): nothing is re-read for a selection change.
	 */
	void SetObserved(const TArray<FString>& Prims);
	const TArray<FString>& GetObservedPrims() const { return ObservedPrims; }
	/** Prim's last read, whether it is selected or only observed; null = neither. */
	const FTheatreRouteGroupMember* FindRead(const FString& Prim) const;
	/** Reading anything: group mode, or observing. */
	bool IsActive() const { return IsGroupMode() || ObservedPrims.Num() > 0; }

	// ---- + Row ----
	/**
	 * Arm / disarm "+ Row" click-to-place: armed, a dotted preview row follows the cursor and every left click over the 3D view (not over
	 * UI) builds ONE row there (BuildRowAt). Stays armed after a click (doc 94 15.3 point 3); Esc (consumed), group mode ending, the shot
	 * changing, a Blocking viewport pick or the tray's own Add Marks being armed disarm it. Arming disarms the tray's Add Marks (one click
	 * tool at a time). Arming needs group mode; it is never refused for the edit lock - each click is refused there instead.
	 */
	void SetRowPlacementArmed(bool bArmed);
	bool IsRowPlacementArmed() const { return bRowPlacementArmed; }

	/**
	 * Build ONE row centred on WorldHitUE (TheatreViewportClick::ResolveWorldLocation's point): PlanRow over the members' current reads,
	 * each slot dropped to the stage ground (UTheatreRouteEditService::DropToStageGround, probing from GRowSlotProbeUpCm above the click so
	 * a slot beside the click can land on a box top), then ONE SubmitSteps. Refused as a whole, with one message naming who and why, while
	 * a read or the previous write is still landing (names would be predicted from stale serials), or by PlanRow.
	 */
	void BuildRowAt(const FVector& WorldHitUE);

	/** The last refusal (a whole-row refusal, or the write's own refusal relayed from the edit service). Empty = none. */
	const FString& GetLastRefusal() const { return LastRefusal; }

	/** Re-read every member's take (console / tests). */
	void RequestReadAll();

	// ---- rows and row edits (doc 94 15.7; slices 6 and 7) ----
	// CONTRACT (main agent, 2026-10-25): the Cast view (TheatreEditor) calls exactly these; the group service implements them. Change a
	// signature only together with its caller. RowIndex indexes GetMembership().Rows; member indices are GetMembers()' order.
	// Every edit is ONE SubmitSteps batch (one Ctrl+Z) ending with apply_route_row_sync when rows change; a refusal is GetLastRefusal()
	// (whole row, never partial) and nothing is written.

	/** Rows among the selected members: TheatreRouteRow::ComputeMembership over the current reads, recomputed after every read. */
	const TheatreRouteRow::FRowMembership& GetMembership() const { return Membership; }
	/** remove_route_mark per member's mark in the row + re-pins of each member's next mark + row sync re-applied. */
	void DeleteRow(int32 RowIndex);
	/** Re-space the row across the current travel direction at the selection's spacing, centred on its centroid, each re-dropped. */
	void ReLayRow(int32 RowIndex);
	/** The gait of the leg INTO every member's row mark ("auto" | "walk" | "run" | "sprint", as set_route_mark takes it - theatre_py
	 *  _route_take.GAITS; there is no "jog"). */
	void SetRowGait(int32 RowIndex, const FString& Gait);
	/** The LEADER's leg only (doc 94 15.11 Q1); unset = clear. Followers keep pace through "Arrive with". */
	void SetRowTravelSeconds(int32 RowIndex, TOptional<double> Seconds);
	/** add_route_beat on every member's row mark (same kind / duration); bElasticOnFollowers makes the followers' beats elastic. */
	void AddRowBeat(int32 RowIndex, const FString& Kind, double DurationSeconds, bool bElasticOnFollowers);
	/** Per member whose leg into the row mark carries a vault suggestion over the same obstacle: its pass mark (one batch); misses listed. */
	void AcceptRowVault(int32 RowIndex);
	/** False + why when the selection's links are not a star to one leader (TheatreRouteRow::ReLeader refuses). */
	bool CanChangeLeader(const FString& NewLeaderPrim, FString& OutWhyNot) const;
	/** Re-point every row's syncs to NewLeaderPrim's marks (exact offsets). Writes only; the editor pushes the new leader with SetGroup. */
	void ChangeLeader(const FString& NewLeaderPrim);

	// ---- doc 129 "Loosen a group" (the Cast view's Loosen / more / less / clear and their console twins) ----
	/** False + why when a press would be refused right now (not together, reads or a write still landing). No side effects: the Cast
	 *  view greys its buttons with it (the reason in the tooltip). The planner's own refusals (a member unreadable, not a character) are
	 *  only found by LoosenGroup. */
	bool CanLoosen(FString& OutWhyNot) const;
	/**
	 * ONE press = ONE SubmitSteps batch (one Ctrl+Z) via TheatreRouteGroup::PlanLoosen, leader = the selection's leader. A plain Loosen
	 * also sends the row sync with policy "stops" over every row - the CALLER (the editor) then switches its shell SyncPolicy to stops
	 * (this service never owns that state). True = submitted; false = refused whole (GetLastRefusal + a toast say why). Logs one
	 * `LOOSEN` line per press either way. "more" with nothing stored on any member is planned as a plain Loosen (python's fallback);
	 * OutEffectiveAction (when given, and the press was submitted) reports what was planned so the caller switches the sync accordingly.
	 */
	bool LoosenGroup(TheatreRouteGroup::ELoosenAction Action, TheatreRouteGroup::ELoosenAction* OutEffectiveAction = nullptr);

	// ---- slices 6-8 additions (NOT part of the Cast view contract above) ----
	/** The last row edit's note - not a refusal: members a row vault left walking around, a ragged row moved alone, a link left broken on
	 *  a character outside the selection. Empty = none. Cleared by the next edit. */
	const FString& GetLastNote() const { return LastNote; }
	/** Move row RowIndex by (DeltaXCm, DeltaYCm) - exactly what a drag of its leader's (else its first member's) handle by that much
	 *  commits (Theatre.Route.Row.Move). */
	void MoveRow(int32 RowIndex, double DeltaXCm, double DeltaYCm);

	/** Ties (lead 2026-10-25, TheatreEditor's viewport focus): Actor is one of this service's row handles -> the member prim and mark it
	 *  stands for. False for anything else. */
	bool FindHandleOwner(const AActor* Actor, FString& OutPrim, FString& OutMark) const;

	/**
	 * Takedown setup (TheatreEditor: the automatic Re-place after a tie / a side change, Play / Record's re-place of stale contact marks,
	 * Theatre.Blocking.Pair.Replace): ONE querylib.get_route_take + ONE querylib.preview_route_take_solve of TakePath on the current shot
	 * - the same entry points the tray and the group previews use - merged (UTheatreRouteEditService::MergeSolvePreview) into OutView.
	 * Synchronous, game thread, NOT inside a transaction (false + OutError when one is open: run it from RunOutsideTransaction). False +
	 * OutError when the take does not read; a failed PREVIEW still returns true with the view read and its PreviewMessage set. ~0.6 s.
	 */
	static bool ReadAndPreviewTake(const FString& TakePath, FTheatreRouteTakeView& OutView, FString& OutError);

	// ---- doc 94 17d: per-member solve previews (predicted arrive + late / early in the Cast view's cells) ----
	/** Re-preview every member now (after the debounce), whatever its key (console: Theatre.Route.Row.Preview). */
	void RequestPreviewAll();

	// ---- called by the placement input (internal) ----
	void NoteCursor(const FVector2D& ScreenPosition);

private:
	bool ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const;
	void ApplyGroupMode();
	void BindShot(UTheatreShots* Shot);
	void HandleProjectionChanged();
	/** Refresh each member's take path from the tray's choice; queue a read for any whose take or input hash moved. */
	void RefreshMemberTakes();
	void ReadQueuedNow();
	bool TickWork(float DeltaTime);

	/** PlanRow's input from the current reads; false (+ OutWhy) when not in group mode / no shot. */
	bool MakePlanInput(const FVector& Click, TheatreRouteGroup::FRowPlanInput& OutInput, FString& OutWhy) const;
	TheatreRouteGroup::FRowPlan Plan(const FVector& Click) const;
	void UpdatePreview();
	void DrawPreview();
	void ClearPreview();
	void SetRefusal(const FString& Message);

	FTheatreRouteGroupSelection Selection;
	/** The selection's reads in group mode (empty otherwise): what every row / handle / group tool indexes. */
	TArray<FTheatreRouteGroupMember> Members;
	/** Doc 98 G1: SetObserved's prims, and the reads of those NOT in Members (one read per prim across both arrays). */
	TArray<FString> ObservedPrims;
	TArray<FTheatreRouteGroupMember> Observed;
	FTheatreRouteGroupMember* FindReadMutable(const FString& Prim);
	/** Every read: Members, then Observed. */
	void ForEachRead(TFunctionRef<void(FTheatreRouteGroupMember&)> Fn);
	/** Every read prim: the observed in their order, then selected members not observed. */
	TArray<FString> ReadPrims() const;
	/** Re-split the reads after the selection or the observed set changed, keeping each prim's read; unread prims get an empty entry. */
	void RebalanceReads();
	/** GetMembership()'s value (slice 6 recomputes it after every read). */
	TheatreRouteRow::FRowMembership Membership;
	/** Member prims whose take must be (re-)read on the next tick. */
	TSet<FString> ReadQueue;
	bool bReadInFlight = false;
	/** Our row batch was submitted to the edit service and has not landed yet (IsBusy): re-read every member when it has. */
	bool bAwaitingWrite = false;

	FString LastRefusal;
	bool bDirty = false;

	TWeakObjectPtr<UTheatreShots> BoundShot;
	FDelegateHandle RouteTakesChangedHandle;
	FTSTicker::FDelegateHandle TickHandle;

	/** The across axis of the last row built (a degenerate click lays the next row along it). Forgotten on a shot / selection change. */
	TOptional<FVector> LastRowRight;

	bool bRowPlacementArmed = false;
	TSharedPtr<IInputProcessor> PlacementInput;
	TOptional<FVector2D> CursorScreen;
	bool bCursorMoved = false;
	/** The plan the preview draws (recomputed when the cursor or a read moved). */
	TOptional<TheatreRouteGroup::FRowPlan> PreviewPlan;

	TWeakObjectPtr<AActor> LineHolder;
	TWeakObjectPtr<ULineBatchComponent> Lines;

	// ---- slice 6: the members' mark handles (seam S-C: while this is group mode the edit service draws none) ----
	struct FGroupHandle
	{
		/** An ATheatreGhostActor (transient, non-transactional, selectable - the edit service's own handle recipe). */
		TWeakObjectPtr<AActor> Actor;
		FString PrimPath;
		FString MarkName;
		/** Where USD has the mark: a handle off it with no button down and no open transaction is a finished drag. */
		FVector Expected = FVector::ZeroVector;
	};
	/** One handle per mark with a location of every member read (coloured per member). bSnapAll = every handle back to its mark (after a
	 *  write landed or was refused); otherwise only handles the user is not holding off their mark move. */
	void SyncHandles(bool bSnapAll);
	void DestroyHandles();
	/** The drag-end poll: EVERY handle off its mark in one pass -> ONE CommitMoves (one batch, one Ctrl+Z). */
	void PollHandles();
	/** (member index, mark name, new location) per moved handle -> TheatreRouteGroup::PlanRowMove -> ONE SubmitSteps. */
	void CommitMoves(const TArray<TTuple<int32, FString, FVector>>& Moved);
	/** Membership = TheatreRouteRow::ComputeMembership over the current reads (after every read and every member change). */
	void RecomputeMembership();
	/** Group mode, nothing read / written in flight; else the refusal is set (+ toast) and false. */
	bool CanEditNow(const TCHAR* What);
	void RefuseEdit(const FString& Message);
	/** ONE SubmitSteps of a planned edit; Notes become GetLastNote() (+ a toast). */
	void SubmitPlanned(const TArray<FTheatreRouteEditStep>& Steps, const FString& Label, const TArray<FString>& Notes);

	TArray<FGroupHandle> Handles;
	/** A row edit was submitted: when the re-read after it lands, every handle snaps to its mark (moved, or back on a refusal). */
	bool bSnapHandlesOnRead = false;
	/** The group handles in the editor selection last tick ("prim|mark;"): a change selects the Move gizmo. */
	FString HandleSelectionSig;
	/** Ragged-row notes already shown for this selection ("the tray says once", doc 94 15.4 rule 2). */
	TSet<FString> RaggedNotesShown;
	FString LastNote;

	// ---- doc 94 17d: per-member previews ----
	/** Members whose key moved (or never previewed) are marked pending and a round is due after the debounce
	 *  (Theatre.Blocking.RoutePreviewDebounceSeconds, the tray's). Called after every read, member / take change and projection refresh. */
	void SchedulePreviews();
	/** The current preview key of member M (TheatreRouteGroup::PreviewInputKey over the projection). */
	FString PreviewKeyOf(const FTheatreRouteGroupMember& M) const;
	/** member prim -> the member prims its take waits for (UTheatreRouteTake::GetDependsOnPrims, members only). */
	TMap<FString, TArray<FString>> MemberLeadersOf() const;
	/** One step of the round: the next queued member that needs it is previewed (ONE Python call per tick, so editing is never held up
	 *  for the whole group). Logs the round's one line when the queue empties. */
	void TickPreviews();
	void RunMemberPreview(const FString& PrimPath, const FString& Key);
	/** End the round and log its one line; bSuperseded = an edit / read landed mid-round and it is re-planned. */
	void FinishPreviewRound(bool bSuperseded = false);

	bool bPreviewDue = false;
	double PreviewDueTime = 0.0;
	bool bPreviewInFlight = false;
	/** The round's members, leaders first (TheatreRouteButtons::OrderCast). Empty = no round running. */
	TArray<FString> PreviewQueue;
	/** Members to re-preview even with an unchanged key: a leader's preview changed (or RequestPreviewAll). Consumed when previewed. */
	TSet<FString> PreviewForced;
	struct FPreviewRoundStats
	{
		bool bActive = false;
		double StartSeconds = 0.0;
		double PythonMs = 0.0;
		int32 UpToDate = 0;
		int32 LeaderPreviews = 0;
		int32 LeaderCacheHits = 0;
		TArray<FString> Entries;
	};
	FPreviewRoundStats Round;
};

// =====================================================================================
// Slices 6-8 (doc 94 15.7 / 15.9): the PURE step builders of the row edits. Same rules as PlanRow: no world, no UObject, no Python - the
// service feeds the members' last reads (get_route_take views: kinds, syncs, events, followed_by), the membership, a ground function
// (seam S-A) and the re-pin (seam S-B); tested as Theatre.Route.Row.DragSteps / .EditSteps / .VaultAcceptPartial.
// Every plan is ONE batch (one SubmitSteps, one Ctrl+Z) with an explicit take_path on every step except apply_route_row_sync (it has
// none, doc 94 section 16 point 5), and is refused as a WHOLE with one message naming who and why (never a partial edit).
// ROW SYNC RULE (MY call, PlanRow's, kept for every edit): an EXISTING row is re-sent to apply_route_row_sync only under "stops" (under
// "every" no kind change can alter the answer, and re-sending would re-set a sync the director cleared with the per-mark pill); a NEW row
// (the vault's pass marks) is sent under both. A re-sent row carries only followers whose mark is unsynced or already arrives with that
// very leader mark - a link to anyone else is never re-pointed by a row edit.
// =====================================================================================
namespace TheatreRouteGroup
{
	/** One selected member as the row edits read it. */
	struct FRowEditMember
	{
		/** Messages ("Manny2"). */
		FString DisplayName;
		/** The member's last get_route_take read; bValid false = not read (it has no marks in any row). */
		FTheatreRouteTakeView View;
	};

	struct FRowEditInput
	{
		/** GetMembers()' order (the membership's member indices). */
		TArray<FRowEditMember> Members;
		int32 LeaderIndex = INDEX_NONE;
		TheatreRouteRow::ESyncPolicy Policy = TheatreRouteRow::ESyncPolicy::EveryMark;
		/** TheatreRouteRow::ComputeMembership(MembershipInputs(Members)). */
		TheatreRouteRow::FRowMembership Membership;
		double SpacingCm = TheatreRouteRow::GDefaultSpacingCm;
		/** Re-lay's degenerate fallbacks (TheatreRouteRow::FRowLayoutInput). */
		TOptional<FVector> PreviousRight;
		FVector CameraRight = FVector::ZeroVector;
	};

	struct FRowEditPlan
	{
		/** False = RefusedReason; Steps empty. True with no Steps = nothing to change (Notes say so). */
		bool bOk = false;
		FString RefusedReason;
		/** Not refusals - one line each (who a vault leaves walking around, a link left broken outside the selection, ...). */
		TArray<FString> Notes;
		/** Ragged ordinal rows (doc 94 15.4 rule 2): a mark moved alone because its pass-through marks are no longer a row. Shown ONCE per
		 *  selection by the service (the text is the key). */
		TArray<FString> RaggedNotes;
		TArray<FTheatreRouteEditStep> Steps;
		/** The undo step's name. */
		FString Label;
	};

	/** The stage ground under (Point.X, Point.Y), probing from above Point.Z (the service: DropToStageGround from GRowSlotProbeUpCm above
	 *  the point). Unset = no ground there. */
	using FGroundZFn = TFunctionRef<TOptional<double>(const FVector& Point)>;
	/** Seam S-B: append set_route_event re-pins, against After, for MarkNames - with After.TakePath written into each step. */
	using FRepinFn = TFunctionRef<void(const FTheatreRouteTakeView& After, const TArray<FString>& MarkNames, TArray<FTheatreRouteEditStep>& InOutSteps)>;

	/** ComputeMembership's input from the reads (an unread member contributes no marks). */
	THEATRE_API TArray<TheatreRouteRow::FRowMemberInput> MembershipInputs(const TArray<FRowEditMember>& Members);

	/** Member MemberIndex's handle colour (a fixed palette, cycled; the edit service's handle alpha). */
	THEATRE_API FLinearColor MemberColour(int32 MemberIndex);

	/** One handle the user moved. */
	struct FMovedMark
	{
		int32 MemberIndex = INDEX_NONE;
		FString MarkName;
		FVector NewLocation = FVector::ZeroVector;
	};

	/**
	 * Slice 6, the drag commit. A moved mark that belongs to a row moves the WHOLE row (its selected members' marks) by the same 3D
	 * offset; each moved mark is then re-dropped with GroundZAt from (old + offset). A mark in no row moves alone (a ragged ordinal row adds
	 * a RaggedNote). Several moved handles in one pass = one plan (rows de-duplicated; the first moved handle of a row sets its offset).
	 * Steps: set_route_mark (location) per moved mark, then per member the re-pins of each moved mark and the mark after it, then the row
	 * sync (re-sent rows, see the rule above). Refused as a whole when any moved mark has no ground.
	 */
	THEATRE_API FRowEditPlan PlanRowMove(const FRowEditInput& In, const TArray<FMovedMark>& Moved, FGroundZFn GroundZAt, FRepinFn Repin);

	/** remove_route_mark per member (followers first, the leader last), re-pins of each member's next mark, then the row sync of the rows
	 *  holding each member's PREVIOUS mark (its kind may now be GOAL). Notes every follower outside the deleted marks whose link breaks. */
	THEATRE_API FRowEditPlan PlanDeleteRow(const FRowEditInput& In, int32 RowIndex, FRepinFn Repin);

	/** Re-space the row: travel direction = centroid of the members' PREVIOUS marks -> centroid of the row marks (LayoutRow's degenerate
	 *  fallbacks), ordered left to right by where the row marks stand NOW, SpacingCm apart, centred on the row's centroid, each re-dropped.
	 *  set_route_mark per member + re-pins (mark and next) + row sync. */
	THEATRE_API FRowEditPlan PlanReLayRow(const FRowEditInput& In, int32 RowIndex, FGroundZFn GroundZAt, FRepinFn Repin);

	/** set_route_mark gait per member's row mark. Gait must be one of auto | walk | run | sprint (set_route_mark's GAITS). */
	THEATRE_API FRowEditPlan PlanRowGait(const FRowEditInput& In, int32 RowIndex, const FString& Gait);

	/** The LEADER's row mark only: travel_seconds (> 0), or clear = ["travel_seconds"] when unset. Refused when the leader has no mark in
	 *  the row. Notes a follower whose own leg carries an authored time (it is never re-timed, doc 94 5.2.2). */
	THEATRE_API FRowEditPlan PlanRowTravel(const FRowEditInput& In, int32 RowIndex, TOptional<double> Seconds);

	/** add_route_beat per member (leader first): kind, duration_seconds when > 0 (else unauthored = the clip's natural length), elastic on
	 *  the followers when asked; then the row sync (a beat makes a PASS a STOP). */
	THEATRE_API FRowEditPlan PlanRowBeat(const FRowEditInput& In, int32 RowIndex, const FString& Kind, double DurationSeconds, bool bElasticOnFollowers);

	/** TheatreRouteRow::ReLeader over the reads -> set_route_mark_sync per edit (a clear sends no leader and no offset). Refused when any
	 *  member is unread or ReLeader refuses; OK with no steps when there is nothing to re-point.
	 *  Doc 94 17d: the row travel time is the LEADER's leg only (PlanRowTravel), so in the same batch, for every re-pointed row (the old
	 *  leader's mark L that now arrives with the new leader's mark B), an authored travel_seconds on L moves to B (set_route_mark on B,
	 *  then clear on L) - else the old leader, now a follower, keeps a time that is never re-timed and the new leader leads with none.
	 *  B's own earlier time is replaced (noted). Marks in no re-pointed row are never touched. */
	THEATRE_API FRowEditPlan PlanChangeLeader(const FRowEditInput& In, int32 NewLeaderIndex);

	// ---- doc 94 17d: the per-member preview bookkeeping (pure; Theatre.Route.Row.PreviewKeys) ----

	/** One take as a preview key sees it (the projection's UTheatreRouteTake). */
	struct FPreviewKeyTake
	{
		FString TakePath;
		FString InputHash;
		FString State;
		bool bActive = false;
	};
	/** What a member's preview answers to: its own take (input hash, state, active) and every take it waits for, transitively (a leader's
	 *  edit, recording or activation moves the follower's prediction while the follower's own input hash stays put - doc 94 section 16:
	 *  the hash carries the leader's RECORDED arrival only). Leaders are sorted by path, so their order never moves the key. */
	THEATRE_API FString PreviewInputKey(const FPreviewKeyTake& Own, const TArray<FPreviewKeyTake>& Leaders);
	/** The numbers followers re-time against: ok + every mark's predicted arrive (0.1 ms) + each sync's status / target. */
	THEATRE_API FString PreviewSignature(const FTheatreRouteTakeView& View);
	/** Every member that waits for Prim, directly or through other members (LeadersOf: member -> the members it waits for). Sorted. */
	THEATRE_API TArray<FString> MembersWaitingFor(const FString& Prim, const TMap<FString, TArray<FString>>& LeadersOf);

	/** Slice 8: what TheatreRouteTraversal::ComputeSuggestedPassAccept said for one member's leg (the service translates). */
	enum class EVaultLine : uint8
	{
		Crosses,
		/** The straight leg no longer crosses the obstacle. */
		Misses,
		/** The obstacle cannot be measured (OutWhy). */
		Unreadable,
		/** The leg's two marks are in the same place. */
		SamePlace,
	};
	struct FVaultGeometry
	{
		FVector MarkLocation = FVector::ZeroVector;
		FVector CrossPoint = FVector::ZeroVector;
		FVector CrossDirection = FVector::ZeroVector;
	};
	using FVaultAcceptFn = TFunctionRef<EVaultLine(const FVector& From, const FVector& To, const FString& ObstaclePath, FVaultGeometry& Out, FString& OutWhy)>;

	/** The solve preview's (querylib.preview_route_take_solve) vault suggestion on the leg INTO MarkName: marks[name].traversal.suggestion
	 *  .obstacle_path. Empty = none (no such mark, no suggestion, JSON null). */
	THEATRE_API FString ReadSuggestionObstacle(const TSharedPtr<FJsonObject>& PreviewRoot, const FString& MarkName);

	/**
	 * Slice 8, row vault accept. The obstacle = the one suggested on the most members' legs into their row marks (ties: the leader's, then
	 * member order). Per member whose leg carries a suggestion over THAT obstacle and whose straight line Accept says crosses it: the tray's
	 * own Accept (add_route_mark at the geometry's mark, reorder_route_marks before the row mark, add_route_event "vault" pinned, re-pin of
	 * the row mark). Everyone else keeps walking around and is named in Notes ("Manny3's line misses wall_02 - walks around"). Then, when
	 * the leader vaults, the new pass marks are a NEW row (sent under both policies). Refused only when nobody can vault.
	 */
	THEATRE_API FRowEditPlan PlanRowVault(const FRowEditInput& In, int32 RowIndex, const TArray<FString>& SuggestedObstacleByMember,
		FVaultAcceptFn Accept, FRepinFn Repin);
}

// =====================================================================================
// Doc 129 "Loosen a group" - the EDITOR half. The lead's rulings (2026-11-23): the director presses Loosen / more / less / clear on the
// characters selected together; the LEADER is the clock and is never written by "loosen"; the python atomic animlib.apply_route_loosen
// writes every member all-or-nothing, and a plain Loosen also switches the row sync to "stops" (ratified: "stops" is NOT reverted by
// clear). Each press is ONE SubmitSteps batch = one Ctrl+Z.
//   loosen : [animlib.apply_route_loosen(action="loosen"), animlib.apply_route_row_sync(policy="stops", every row of the membership)]
//   more / less / clear : [animlib.apply_route_loosen(action=...)]
// apply_route_loosen has NO take_path parameter (like apply_route_row_sync): the step carries take_paths + leader_take_path + action, and
// UTheatreRouteEditService::SubmitSteps leaves it alone. Pure: no world, no UObject, no Python. Tested as Theatre.Route.Row.LoosenSteps.*.
// =====================================================================================
namespace TheatreRouteGroup
{
	enum class ELoosenAction : uint8
	{
		Loosen,
		More,
		Less,
		Clear,
	};

	/** The wire word apply_route_loosen takes: "loosen" | "more" | "less" | "clear". */
	THEATRE_API const TCHAR* LexToString(ELoosenAction Action);
	/** Case-insensitive; "" is NOT accepted here (the console maps a bare Loosen to ELoosenAction::Loosen itself). */
	THEATRE_API bool TryParseLoosenAction(const FString& Word, ELoosenAction& OutAction);

	struct FLoosenInput
	{
		/** The members' reads, leader, membership (RgsEditInput's shape). Edit.Policy is ignored: a Loosen always sends "stops". */
		FRowEditInput Edit;
		/** Parallel to Edit.Members (may be shorter): the member's get_route_take refusal; empty = it read. */
		TArray<FString> ReadErrors;
		/** Two or more characters selected together (UTheatreRouteGroupService::IsGroupMode). */
		bool bGroupMode = true;
	};

	struct FLoosenPlan
	{
		/** False = RefusedReason and no Steps (the whole press is refused, never partial). */
		bool bOk = false;
		FString RefusedReason;
		/** Not refusals (e.g. "no row to tie, so no sync step was sent"). */
		TArray<FString> Notes;
		TArray<FTheatreRouteEditStep> Steps;
		/** The undo step's name. */
		FString Label;
		/** What was actually planned: the requested action, except More with nothing stored on any member = Loosen (python's fallback). */
		ELoosenAction EffectiveAction = ELoosenAction::Loosen;
		/** True when More was planned as a plain Loosen (two steps; the caller must also switch the shell's sync to "stops"). */
		bool bMoreFellBackToLoosen = false;
	};

	/**
	 * ONE batch for one press. Refused as a whole when not in group mode (fewer than two members), no leader, or any member has no Route
	 * take / could not be read / is not read yet / is not a character - one sentence naming everyone. The first step's take_paths lists
	 * EVERY member (the leader first, then member order: more / less / clear include the leader's own stored values; "loosen" never
	 * writes it - python's rule) and leader_take_path names the clock. Loosen then appends apply_route_row_sync (leader_take_path, rows =
	 * every row of the membership re-applied via the shared row-edit rule, policy "stops"), nothing when no row has a follower.
	 */
	THEATRE_API FLoosenPlan PlanLoosen(const FLoosenInput& In, ELoosenAction Action);

	// ---- text (pure, tested): the lane chips, the header's one summary line, Row.Dump ----

	/** "pace -3 %" (sign always shown, trailing .0 dropped); empty when the take stores no pace. */
	THEATRE_API FString LoosePaceChip(const FTheatreRouteLooseView& Loose);
	/** "leaves +0.25 s": the START mark's stored delay (marks[0]); empty when none. */
	THEATRE_API FString LooseStartDelayChip(const FTheatreRouteTakeView& View);
	/** Every stored delay, START first as "leaves +0.30 s", the rest "leaves +0.30 s at m004" in mark-name order. */
	THEATRE_API TArray<FString> LooseDelayParts(const FTheatreRouteTakeView& View);
	/**
	 * The header's one line. Leader carries values: "Manny3 leads and is loosened (leaves +0.30 s, pace -4 %): the group moves with it."
	 * Else "Loose: 3 of 4 - leader Manny1 is the clock" (non-leader members carrying a pace or a delay, of ALL members).
	 */
	THEATRE_API FString LooseSummaryLine(const TArray<FRowEditMember>& Members, int32 LeaderIndex);
	/** Row.Dump's per-member text: "loose: pace -3 %, leaves +0.25 s, cap 0.80 s" or "loose: none". */
	THEATRE_API FString LooseDumpText(const FTheatreRouteTakeView& View);
}
