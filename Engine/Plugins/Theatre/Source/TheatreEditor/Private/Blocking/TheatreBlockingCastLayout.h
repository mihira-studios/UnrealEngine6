// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// TheatreBlockingCast - the PURE half of choreoGRAPH's Cast view (doc 94 15.2 / 15.10 slice 5) and of the mark card's "Arrive with"
// pill (doc 94 4.4 / slice S5). No widgets, no services, no Python: plain inputs in, columns / sentences out, so the rules are
// automation-tested (Theatre.Blocking.Cast.ColumnLayout, Theatre.Route.Edit.SyncPillText).
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Blocking/TheatreRouteRow.h"

namespace TheatreBlockingCast
{
	enum class EColumnKind : uint8
	{
		/** Every member's START (index 0): never a row (SYNC_ON_START), always the first column. Not selectable for row tools. */
		Start,
		/** One row of TheatreRouteRow::ComputeMembership: the row tools apply to it. */
		Row,
		/** A mark in no row: its own column, blank for everyone else (doc 94 15.2). */
		Single,
	};

	struct FCastColumn
	{
		EColumnKind Kind = EColumnKind::Single;
		/** Row: the membership row index (what the group service's row edits take). Single: the row this mark belongs to when it was
		 *  pulled out of it because rows cross (bOutOfOrder), else INDEX_NONE. */
		int32 RowIndex = INDEX_NONE;
		/** Parallel to the members: the member's mark index shown in this column, INDEX_NONE = a blank cell. */
		TArray<int32> MarkIndexByMember;
		/** The member order and the row order disagree (the rows cross): this cell was laid out apart from the rest of its row. */
		bool bOutOfOrder = false;
	};

	/**
	 * The Cast view's columns over the selected members (MY rule, doc 94 15.10 slice 5 left the order open):
	 *  - column 0 is START (every member with marks);
	 *  - then a k-way merge along every member's route order, so each member's marks always read left to right in route order:
	 *    a mark in no row is placed as soon as it is the member's next mark (so it lands right after the column of its predecessor and
	 *    before the next row); a row is placed once it is the next mark of EVERY member present in it; among several marks ready at
	 *    once, the leader's goes first, then the others in member order;
	 *  - when the rows cross (no member's next mark can be placed without breaking another member's order), the first member in that
	 *    priority order has its next mark laid out on its own (bOutOfOrder); the rest of that row is placed when its members reach it.
	 * Every mark of every member appears in exactly one column. MarkCounts[m] = member m's mark count including START (0 = its take did
	 * not read: blank everywhere). LeaderIndex INDEX_NONE = member order only. Membership rows index the same members.
	 */
	TArray<FCastColumn> ComputeColumns(const TArray<int32>& MarkCounts, const TheatreRouteRow::FRowMembership& Membership, int32 LeaderIndex);

	// ---- "Arrive with" words (doc 94 4.4; the UI never says "leader" or "group") ----

	/** "1.5" / "0.25": seconds as the pill prints them (up to two decimals, no trailing zeros). */
	FString FormatSeconds(double Seconds);

	/** The pill's label: "Arrive with: (on its own)", "Arrive with Manny1 at m004", "Arrive 0.5 s after Manny1 at m004",
	 *  "Arrive 0.3 s before Manny1 at m004". A sync whose leader name is not known yet reads the leader mark only ("... with m004"). */
	FString SyncPillLabel(const FTheatreRouteSyncView& Sync);

	enum class ESyncTone : uint8
	{
		/** Nothing to say, or a quiet neutral line. */
		Neutral,
		/** Amber: late / early beyond a frame, or following a take that is not the one playing. */
		Warning,
		/** Red: a validity problem (SYNC_*), the leader number could not be found, or the link is broken. */
		Problem,
	};

	struct FSyncStatusLine
	{
		FString Text;
		ESyncTone Tone = ESyncTone::Neutral;
	};

	/**
	 * The status line under the pill, from the stored problems and the solve preview's sync block (TheatreRouteSyncPreview::OutcomeToJson
	 * via FTheatreRouteSyncView): a stored problem wins (red); else the preview's own sentence ("keeps up with Manny1: arrives 3.20 s",
	 * "0.40 s late at m005 even at a sprint", ...) toned by its status (met = neutral; late / early / not_playing = amber; refused / broken
	 * = red), with a fallback sentence when the preview carried none; no preview yet = "predicting..." (neutral). Empty for no sync.
	 */
	FSyncStatusLine SyncStatusLine(const FTheatreRouteSyncView& Sync);

	/** "predicted from Manny1's recording" / "predicted from Manny1's plan (not recorded yet)"; empty without a basis. */
	FString SyncBasisLine(const FTheatreRouteSyncView& Sync);

	/** The leader-side note on a mark others arrive with: "Manny2 arrives with this mark", "Manny2 and Manny3 arrive with this mark",
	 *  "Manny2, Manny3 and Manny4 arrive with this mark". Empty for none. Names = FollowedBy's Character (else its DisplayName). */
	FString FollowedByNote(const TArray<FTheatreRouteFollowerView>& FollowedBy);

	/** The Cast view cell's badge: "with Manny1" (+ " +0.5 s" / " -0.3 s"), amber "0.4 s late" / "0.4 s early", red "broken" for a stored
	 *  problem; empty for no sync. */
	FSyncStatusLine SyncCellBadge(const FTheatreRouteSyncView& Sync);

	/** Parse the picker's offset: seconds >= 0 (blank = 0). False for anything else (the field shows the refusal). bBefore negates. */
	bool ParseOffsetSeconds(const FString& Text, bool bBefore, double& OutSeconds);

	// ---- short card wording (lead 2026-10-25: "i feel our messages there are too verbose") - the full sentence goes to the tooltip ----

	/**
	 * The card's one-line form of a sentence: the text up to its first clause break (". ", ": ", " - ", "; ", " (") when that is at least
	 * a few characters in, then cut at a word boundary to MaxChars with "..." (never mid-word unless one word is longer than MaxChars).
	 * Already short = unchanged. Pure (Theatre.Blocking.Tray.Layout).
	 */
	FString Shorten(const FString& Sentence, int32 MaxChars = 40);

	/** The short form of the "Arrive with" status line: "with Manny1" (met), "late 0.4 s", "early 0.3 s", "Manny1 not playing", "refused",
	 *  "broken", "predicting..."; a stored problem = "problem: <shortened>". Tone as SyncStatusLine. The full sentence is SyncStatusLine. */
	FSyncStatusLine ShortSyncStatus(const FTheatreRouteSyncView& Sync);

	/** The leader-side note, short: "leads Manny2" / "leads Manny2, Manny3" (FollowedByNote is the tooltip). Empty for none. */
	FString ShortFollowedByNote(const TArray<FTheatreRouteFollowerView>& FollowedBy);

	// ---- clamping card widgets (lead 2026-10-25: "sometimes i see the drop down box exceeding the card's drawing area") ----

	/** The widest any pill / drop-down button may draw inside a mark card (the card's 320 px less its borders and padding). */
	inline constexpr float GCardContentWidth = 296.f;

	/**
	 * Text elided with "..." so Measure(result) <= MaxWidth (Measure = the font's pixel width of a string; the tray passes Slate's font
	 * measure). Fits already = unchanged; nothing fits = "...". Binary search over the prefix length. Pure given Measure.
	 */
	FString ElideToWidth(const FString& Text, float MaxWidth, TFunctionRef<float(const FString&)> Measure);
}
