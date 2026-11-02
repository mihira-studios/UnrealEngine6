// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteRow - the geometry and bookkeeping of a ROW: one mark per selected character, side by side across the direction of
// travel (doc 94 section 15, slice 2; lead 2026-10-24 rulings in doc 94 section 13).
//
// PURE: no world, no UObject, no Python. Input is plain structs (per member: take path, marks with name / location / kind / sync), so
// the group service (slice 4), the Cast view (slice 5) and the row edits (slice 7) share one answer and the rules are automation-tested
// (Theatre.Route.Row.*). Public (not Private like the other pure Blocking helpers) because the Cast view in TheatreEditor lays its
// columns out from ComputeMembership and greys the leader drop-down from ReLeader.
//
// Three pieces:
//   1. LAYOUT (15.5): travel direction = members' anchor centroid -> the click; across axis right = (-dir.Y, dir.X) in UE (Z-up, +X
//      forward, +Y right); members ordered left to right by where their anchors stand NOW; slot i at
//      centre + (i - (N-1)/2) x spacing x right. Degenerate (click within 10 cm of the centroid): the previous row's across axis, else
//      the camera's right vector.
//   2. MEMBERSHIP (15.4): rows are DERIVED, never stored - marks joined by "Arrive with" links, plus the ordinal rule for unsynced
//      (pass-through) marks between full rows, refused when the counts differ.
//   3. RE-LEADER (15.7): re-point a star of links from the old leader to a new one, offsets exact: off(C->B) = off(C->A) - off(B->A).
//      Refused for a chain or mixed leaders.
//
// Units: UE world cm, seconds. Nothing here is written; the callers turn answers into steps.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRouteRow
{
	// ---- constants (each: where it came from) -------------------------------------------------------------------------------------

	/** Lead 2026-10-24 (doc 94 section 13, ruling 1): "spacing a setting, default 100 cm between centres" (the main agent's number, above
	 *  the 68 cm clearance warning). */
	inline constexpr double GDefaultSpacingCm = 100.0;

	/** Doc 94 15.5 (MY design there): a click this close (2D) to the members' anchor centroid has no usable direction of travel. */
	inline constexpr double GDegenerateDirectionCm = 10.0;

	/** Which marks of a row the followers sync (lead 2026-10-24 ruling 4: "both 1 and 2; this is the director's choice"). UI state. */
	enum class ESyncPolicy : uint8
	{
		/** Every row mark arrives with the leader's (the default - the main agent's call, doc 94 section 13). */
		EveryMark,
		/** Only the follower's STOPs and its GOAL (pass-through marks run loosely). */
		StopsAndGoal,
	};

	/** "every" | "stops" - the policy strings animlib.apply_route_row_sync takes (doc 94 15.6). */
	THEATRE_API const TCHAR* LexToString(ESyncPolicy Policy);
	/** The inverse of LexToString. False (Out unchanged) for anything else. */
	THEATRE_API bool TryParseSyncPolicy(const FString& Text, ESyncPolicy& Out);

	// ---- 1. layout --------------------------------------------------------------------------------------------------------------

	/** The across (right) axis of a travel direction: (-Dir.Y, Dir.X, 0), unit. Zero when Dir has no horizontal length. */
	THEATRE_API FVector RightOf(const FVector& Direction);

	/** The travel direction whose RightOf is Right: (Right.Y, -Right.X, 0), unit. Zero when Right has no horizontal length. */
	THEATRE_API FVector DirectionFromRight(const FVector& Right);

	/** Where the direction of travel came from. */
	enum class EDirectionSource : uint8
	{
		/** Centroid of the anchors -> the click (the normal case). */
		Travel,
		/** Degenerate click: the previous row's across axis. */
		PreviousRow,
		/** Degenerate click, no previous row: the camera's right vector. */
		CameraRight,
		/** Degenerate click, no previous row, the camera's right vector has no horizontal length: world +Y as right (+X travel). */
		WorldDefault,
	};

	struct FRowLayoutInput
	{
		/** One per member, in member order: where each member stands now - its current last mark for + Row, its mark in the selected
		 *  column for an insert (15.5; the caller chooses). */
		TArray<FVector> AnchorLocations;
		/** The click: the row's centre. */
		FVector Click = FVector::ZeroVector;
		double SpacingCm = GDefaultSpacingCm;
		/** The previous row's across axis (unit or not; only its horizontal part is used). Unset = there is none. */
		TOptional<FVector> PreviousRight;
		/** The viewport camera's right vector (only its horizontal part is used). */
		FVector CameraRight = FVector::ZeroVector;
	};

	struct FRowLayout
	{
		EDirectionSource Source = EDirectionSource::Travel;
		/** The anchors' centroid (XY average; Z average). */
		FVector Centroid = FVector::ZeroVector;
		/** Unit, horizontal. Right = RightOf(Direction). */
		FVector Direction = FVector::ZeroVector;
		FVector Right = FVector::ZeroVector;
		/** Member indices, leftmost first (OrderLeftToRight of the anchors on Right). */
		TArray<int32> LeftToRight;
		/** Parallel to the input's AnchorLocations: each member's slot. Z = the click's Z - the caller drops each slot to the ground with
		 *  the placement trace, independently (15.5 "Ground"). */
		TArray<FVector> SlotOfMember;
	};

	/** Member indices ordered by each location's offset along Right (horizontal), smallest (leftmost) first. Equal offsets keep member
	 *  order (stable), so the answer never depends on sort internals. */
	THEATRE_API TArray<int32> OrderLeftToRight(const TArray<FVector>& Locations, const FVector& Right);

	/** Slot Index (0 = leftmost) of Count: Centre + (Index - (Count - 1) / 2) x SpacingCm x Right (Right's horizontal unit part). */
	THEATRE_API FVector SlotLocation(const FVector& Centre, const FVector& Right, int32 Index, int32 Count, double SpacingCm);

	/** The whole layout (15.5). No anchors = an empty layout (Source Travel, no slots). */
	THEATRE_API FRowLayout LayoutRow(const FRowLayoutInput& Input);

	// ---- input for membership and re-leader -------------------------------------------------------------------------------------

	/** One route mark as the row code needs it (from get_route_take's marks[]; a mark's sync from its marks[i].sync). */
	struct FRowMarkInput
	{
		/** The mark spec name ("m004"): stable and serial (doc 94 4.1). */
		FString Name;
		FVector Location = FVector::ZeroVector;
		/** START | PASS | STOP | GOAL | GOAL_PASS (derived by Python). Carried for the row edits; not read by the functions here. */
		FString Kind;
		/** "Arrive with" on this mark: the leader TAKE path and its mark name; empty leader take = no sync. */
		FString SyncLeaderTakePath;
		FString SyncLeaderMark;
		/** Follower arrival minus leader arrival; + = follower later. Unauthored = 0. */
		double SyncOffsetSeconds = 0.0;

		bool HasSync() const { return !SyncLeaderTakePath.IsEmpty(); }
	};

	/** One selected character: the take the tray shows for it, its marks in ROUTE ORDER (index 0 = START). */
	struct FRowMemberInput
	{
		FString TakePath;
		/** Refusal sentences only ("Manny2"); empty = the take path. */
		FString DisplayName;
		TArray<FRowMarkInput> Marks;
	};

	// ---- 2. membership ----------------------------------------------------------------------------------------------------------

	enum class ERowSource : uint8
	{
		/** Marks joined by "Arrive with" links (15.4 rule 1). */
		Synced,
		/** The k-th unsynced mark of every member between two full rows (15.4 rule 2). */
		Ordinal,
	};

	struct FRow
	{
		ERowSource Source = ERowSource::Synced;
		/** Parallel to the members: the member's mark index in this row, INDEX_NONE = no mark in it (partial selection, 15.4 rule 3). */
		TArray<int32> MarkIndexByMember;

		int32 NumMembersPresent() const;
	};

	/** Unsynced marks between two full rows whose counts differ: those marks are in no row (15.4 rule 2) and the tray says so once. */
	struct FOrdinalMismatch
	{
		/** 0 = between START and the first full row; k = after the k-th full row. */
		int32 IntervalIndex = 0;
		/** Parallel to the members: how many unsynced marks each has in the interval. */
		TArray<int32> UnsyncedCountByMember;
	};

	struct FRowMembership
	{
		/** Rows of at least two members' marks. Order: by the first present member's index, then its mark index (deterministic; the Cast
		 *  view's column order is slice 5's). */
		TArray<FRow> Rows;
		TArray<FOrdinalMismatch> Mismatches;
		/** The full rows (a mark of every member) are not in the same order on every member's route: no ordinal rows were derived. */
		bool bFullRowsCrossed = false;
		/** Linked marks that could not form a row: their links join two or more marks of ONE member (e.g. two of its marks arrive with
		 *  the same leader mark). Each: (member index, mark index). They drag alone. */
		TArray<TPair<int32, int32>> AmbiguousMarks;

		/** The row holding member MemberIndex's mark MarkIndex, or INDEX_NONE (its own column). */
		int32 FindRow(int32 MemberIndex, int32 MarkIndex) const;
	};

	/**
	 * Rows among the selected Members (15.4), derived from the marks alone:
	 *  1. SYNCED: marks connected by "Arrive with" links form one row - a follower's mark, the leader's mark it names, and every other
	 *     member mark naming that same leader mark. A leader take outside the selection still joins its followers' marks (rule 3: the row
	 *     is the selected members' marks only). Links through an UNSELECTED middle character are not followed (its marks are not given).
	 *  2. ORDINAL: between consecutive FULL rows (a mark of every member; START and the end bound the first / last interval) the k-th
	 *     unsynced mark of each member is in row k - only when every member has the same number of them there; otherwise a mismatch.
	 *     "Unsynced" = the mark carries no sync and no selected member's mark names it.
	 *  START (index 0) is never in a row: it cannot be synced (SYNC_ON_START) and bounds the first interval.
	 * Fewer than two members = no rows (one member is not a group).
	 */
	THEATRE_API FRowMembership ComputeMembership(const TArray<FRowMemberInput>& Members);

	// ---- 3. re-leader -----------------------------------------------------------------------------------------------------------

	/** One sync write the change of leader needs (set_route_mark_sync; empty LeaderTakePath = clear). */
	struct FSyncEdit
	{
		int32 MemberIndex = INDEX_NONE;
		int32 MarkIndex = INDEX_NONE;
		FString MarkName;
		FString LeaderTakePath;
		FString LeaderMark;
		double OffsetSeconds = 0.0;

		bool IsClear() const { return LeaderTakePath.IsEmpty(); }
	};

	struct FReLeaderResult
	{
		bool bOk = false;
		/** Refused only: one plain sentence (the tray greys the leader drop-down with it). */
		FString RefusedReason;
		/** The star's centre before the change; empty when the selection had no links among its members. */
		FString OldLeaderTakePath;
		/** Clears on the new leader first, then the old leader's marks, then the other followers'. Empty = nothing to change. */
		TArray<FSyncEdit> Edits;
	};

	/**
	 * Make Members[NewLeaderIndex] the leader of the selection's links (15.7 "Change leader"). The links among the members (syncs naming
	 * another member's take) must be a STAR to one old leader A, else refused ("these characters follow different leaders - change them
	 * per mark") - a chain (B -> A, C -> B) has two leaders and is refused the same way. Then, for every leader mark L of A that the new
	 * leader B arrives with:
	 *   - B's mark that arrives with L: cleared;
	 *   - A's mark L: arrives with B's mark, offset -off(B->A);
	 *   - every other member mark C arriving with L: arrives with B's mark, offset off(C->A) - off(B->A) (0 stays 0, never -0).
	 * Links to characters outside the selection are untouched. Also refused (whole change, nothing half-done): a link of a member to its own
	 * take; B arriving with one leader mark from two of its marks; a follower arriving with a leader mark B has no mark for; L missing from
	 * A's marks or being A's START; L already carrying a sync of its own (to a character outside the selection - re-pointing would overwrite
	 * it). No links, or B already the leader: OK with no edits.
	 */
	THEATRE_API FReLeaderResult ReLeader(const TArray<FRowMemberInput>& Members, int32 NewLeaderIndex);
}
