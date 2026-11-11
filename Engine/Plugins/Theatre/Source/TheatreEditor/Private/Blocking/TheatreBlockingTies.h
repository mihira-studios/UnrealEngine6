// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// TheatreBlockingTies - the PURE half of choreoGRAPH's "which characters are tied together" (lead 2026-10-25: "i couldn't figure out which
// two mannys are animated together ... what if i pick up paler and scaler? we need to represent this better somehow").
//
// A TIE is a stored link between two characters' takes:
//   - "Arrive with": a follower mark's sync names a leader take + mark (doc 94 section 4);
//   - a takedown: an attacker's paired beat is tied to a victim's paired beat (doc 95 section 2.2; the victim leads).
// Tie groups are the connected components of those links among the cast's CHOSEN takes (one take per character, the one the tray shows).
// The UI never says "group" (doc 94 15.2: a group is an island): it says "ties" and "Together".
//
// No widgets, no services, no Python: links in, groups / colours / sentences out (Theatre.Blocking.Ties.*). The data comes from
// FTheatreBlockingTieService (take views read through the existing queries); the Cast view and the viewport tie lines read the result.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreBlockingTies
{
	enum class ETieKind : uint8
	{
		/** A follower mark arrives with a leader mark. */
		ArriveWith,
		/** An attacker's paired beat is tied to a victim's takedown (the victim leads). */
		Takedown,
	};

	/** One stored link. "Follower" = the side that stores it (the arrive-with follower / the attacker); "leader" = the side it names (the
	 *  arrive-with leader / the victim). */
	struct FTieLink
	{
		ETieKind Kind = ETieKind::ArriveWith;
		FString FollowerPrim;
		FString FollowerTake;
		FString FollowerMark;
		FString LeaderPrim;
		FString LeaderTake;
		FString LeaderMark;
		/** Takedown: the catalogue label ("Rear punch and knee"); empty when not known. */
		FString TakedownLabel;
		/** The named leader take is the one the tray shows for its character. False = the link names another take of it (shown, flagged). */
		bool bLeaderTakeIsChosen = true;
		/** Where the two marks are (UE world cm), for the viewport line. Unset = not read / no location (no line, the row still shows). */
		TOptional<FVector> FollowerLocation;
		TOptional<FVector> LeaderLocation;
	};

	struct FTieGroup
	{
		/** Root leader first, then leaders before their followers, ties in cast order (the lane order). */
		TArray<FString> Members;
		/** The member that follows nobody (with several: the one most others wait for, then cast order; a loop: the first in cast order). */
		FString RootLeader;
		/** Indices into FTieGraph::Links. */
		TArray<int32> Links;
		/** Palette index (AssignColours); INDEX_NONE until assigned. */
		int32 Colour = INDEX_NONE;
	};

	struct FTieGraph
	{
		TArray<FTieLink> Links;
		/** Ordered by their first member in cast order. */
		TArray<FTieGroup> Groups;
		/** Every prim of a link -> its group index. */
		TMap<FString, int32> GroupOf;
		/** Cast characters in no group, cast order. */
		TArray<FString> Untied;

		/** INDEX_NONE = untied (or unknown). */
		int32 GroupIndexOf(const FString& Prim) const
		{
			const int32* Found = GroupOf.Find(Prim);
			return Found ? *Found : INDEX_NONE;
		}
		bool GroupHasKind(int32 GroupIndex, ETieKind Kind) const;
	};

	/** A prim's display name (its last segment). */
	FString NameOf(const FString& Prim);

	/**
	 * Connected components over Links. CastCharacters (the cast's characters, in cast order) orders groups and members and lists the untied;
	 * a link prim outside the cast still joins its group (sorted after cast members, by name). Duplicate links are kept once.
	 */
	FTieGraph ComputeGraph(const TArray<FString>& CastCharacters, const TArray<FTieLink>& Links);

	// ---- colours: a small palette, stable while the same characters stay tied ----

	int32 PaletteSize();
	/** Palette entry Index (cycled), opaque. */
	FLinearColor PaletteColour(int32 Index);
	/**
	 * Give every group a palette index, keeping the colour its characters had before (InOutColourOf: prim -> index, from the last call): the
	 * root leader's old colour first, else the first member's that is still free, else the lowest free index (cycled past the palette).
	 * Rewrites InOutColourOf with the current members only.
	 */
	void AssignColours(FTieGraph& Graph, TMap<FString, int32>& InOutColourOf);

	// ---- words (never "group") ----

	/** "scaler_1 + Bro_1 + paler_1" (member order): the group's name in the log and tooltips. */
	FString GroupName(const FTieGraph& Graph, int32 GroupIndex);

	/**
	 * The Ties list row: "scaler_1 leads Bro_1, paler_1 - arrive with (2 marks each)", "trailer_1 attacks paler_1 - takedown (Rear punch
	 * and knee)"; a group with both kinds lists both, "; " between clauses. Counts differ: "(Bro_1 2 marks, paler_1 1 mark)". A link to a
	 * take the tray does not show adds " (names <leader>'s other take)".
	 */
	FString TiesRowText(const FTieGraph& Graph, int32 GroupIndex);

	/** The lane's header label: "leads Bro_1, paler_1" / "arrives with scaler_1" / "attacks paler_1" / "taken down by trailer_1", joined
	 *  with ", " for several roles. Empty = untied. */
	FString LaneLabel(const FTieGraph& Graph, const FString& Prim);

	/** "No ties: Bro_2, Manny3"; empty when every cast character is tied. */
	FString UntiedLine(const FTieGraph& Graph);

	/**
	 * What "Together" means for this selection (lead: "what if i pick up paler and scaler?"). Never empty for two or more selected:
	 *   - members not tied to the leader: "paler_1 and scaler_1 are not tied: + Row will tie them (scaler_1 leads)" (several: "paler_1,
	 *     Bro_1 are not tied to scaler_1: + Row will tie them (scaler_1 leads)");
	 *   - such a member tied elsewhere: "Bro_1 already arrives with Manny3";
	 *   - a member in a takedown: "paler_1 is already in trailer_1's takedown - rows can still be added" / "trailer_1 already attacks paler_1
	 *     - rows can still be added";
	 *   - everyone tied to the leader: "Already tied: <TiesRowText>".
	 */
	struct FTogetherLine
	{
		FString Text;
		/** The "not tied" sentence: shown amber (+ Row will create a tie). */
		bool bWarning = false;
	};
	TArray<FTogetherLine> TogetherNote(const FTieGraph& Graph, const TArray<FString>& Selected, const FString& Leader);

	// ---- short forms (tray round 2, lead 2026-10-25: "i feel our messages there are too verbose"): chips + one line, the sentences above
	//      become their tooltips ----

	/** One tie as a chip: "paler_1 → Bro_1 · with" (an "Arrive with" leader and its followers) / "trailer_1 → paler_1 · takedown". */
	struct FTieChip
	{
		ETieKind Kind = ETieKind::ArriveWith;
		FString Text;
		/** The TiesRowText clause it shortens, plus what the warning glyph means when bOtherTake. */
		FString Tooltip;
		/** The link names a take of the leader that the tray does not show (the old "(names X's other take)"): drawn as a warning glyph. */
		bool bOtherTake = false;
	};
	/** The group's chips, in TiesRowText's clause order (arrive-with leaders in member order, then the takedowns). */
	TArray<FTieChip> TieChips(const FTieGraph& Graph, int32 GroupIndex);

	/** The Together header's ONE note line (TogetherNote's lines are its tooltip): amber "+ Row will tie paler_1 to scaler_1" when someone is
	 *  not tied to the leader, else "already tied - rows can still be added" when a takedown is involved, else "already tied". Empty for
	 *  fewer than two selected. */
	struct FTogetherSummary
	{
		FString Text;
		FString Tooltip;
		bool bWarning = false;
	};
	FTogetherSummary TogetherSummary(const FTieGraph& Graph, const TArray<FString>& Selected, const FString& Leader);

	/** The Together header's row mismatch, short: "rows: marks don't line up" (Tooltip = the full sentence with the per-character counts,
	 *  "paler_1 0, trailer_1 1"). */
	FTogetherSummary RowMismatchLine(const TArray<FString>& NamesAndCounts);

	/** What clicking a Ties row does. */
	enum class ERowAction : uint8
	{
		/** Select exactly the group's members together, the root leader leading (the group has an "Arrive with"). */
		SelectTogether,
		/** A takedown pair only: focus OutFocus (the attacker - its tab holds the tie, the side and Re-place). */
		FocusPair,
	};
	ERowAction RowAction(const FTieGraph& Graph, int32 GroupIndex, FString& OutFocus);

	// ---- the cast on Enter (lead 2026-10-25: "when we open the choreoGRAPH, I would like all the items, which are already animated using
	//      this to be loaded into the graph") ----

	struct FCastSeedInput
	{
		/** The shot's remembered cast, in its order (already filtered: on the stage, not the scene camera). */
		TArray<FString> Persisted;
		/** The editor selection at Enter, as slot prims, in selection order (already filtered). */
		TArray<FString> Selection;
		/** Character prims with at least one Route take in the shot (any order; already filtered). */
		TArray<FString> WithTakes;
		/** Prop and camera prims with at least one Route take in the shot (any order; already filtered). Lead 2026-11-04: "can we at
		 *  least add all things choreographed into the graph by default? this includes cameras and props with choreograph waypoints".
		 *  They join after the characters with takes and never take the focus. */
		TArray<FString> KinematicWithTakes;
	};

	struct FCastSeed
	{
		/** Characters with takes first (remembered order, then the rest by name), then props / cameras with takes (same order rule), then
		 *  everything else (remembered order, then selection order). De-duplicated. */
		TArray<FString> Cast;
		/** Parallel to Cast: why it is there ("take, remembered, selected"). */
		TArray<FString> Why;
		/** The focused character: the first selected character, else the first character with a take, else empty. */
		FString Focus;
		bool bFocusFromSelection = false;
	};

	/** A character slot = a prim with a `/chr/` segment. */
	bool IsCharacterPrim(const FString& Prim);

	FCastSeed SeedCast(const FCastSeedInput& Input);
}
