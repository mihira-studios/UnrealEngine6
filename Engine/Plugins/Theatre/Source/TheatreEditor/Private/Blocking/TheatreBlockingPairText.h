// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// TheatreBlockingPair - the PURE half of choreoGRAPH's directed takedowns in the tray (doc 95 slice C3: the "Takedown..." picker, "Tie
// to takedown...", "Place attacker" / "Re-place", the card lines and the Cast view badge). No widgets, no services, no Python: JSON /
// plain inputs in, sentences / decisions out, so the rules are automation-tested (Theatre.Route.Edit.PairCardText).
//
// Two sources, both parsed DEFENSIVELY (absent / null / wrong type = not known, never guessed):
//   - get_route_take's beat "pair" (theatre_py animlib/_route_pairs.row merged over _route_take.pair_view): role, the victim's intent,
//     the attacker's tie, and - only from get_route_take, not from an edit's returned view - leader / followed_by / clip / problems.
//   - the solve preview's beat "pair" (doc 95 C2/C3 contract, built by the C++ preview): role, clip_id, label, strike,
//     contact_seconds_real, hits_real [{strike, seconds}], partner_take_path / _mark / _beat, derived_attacker {location, yaw_deg} | null,
//     status ok | amber | refused, message.
// =====================================================================================

#include "CoreMinimal.h"
#include "TheatreBlockingCastLayout.h"

class FJsonObject;

namespace TheatreBlockingPair
{
	/** One blow of a takedown clip. */
	struct FHit
	{
		FString Strike;
		double Seconds = 0.0;
	};

	// ---- the catalogue (Content/Direction/beat_clips.json "pairs") - for the picker, BEFORE any beat exists ----

	struct FCatalogueEntry
	{
		FString Id;
		FString Label;
		FString Strike;
		FString Direction;
		FString Entry;
		/** Attacker-CLIP seconds, as the catalogue stores them (not shot time). */
		TArray<FHit> Hits;
	};

	struct FCatalogue
	{
		/** "pairs"."takedown" in file order (the first entry for a direction / entry is the default). */
		TArray<FCatalogueEntry> Takedowns;
		/** Non-empty = something could not be read (whole file, or named entries that were skipped). Shown on the picker. */
		FString Problem;
	};

	/**
	 * Parse beat_clips.json's text. LENIENT (MY call): an entry missing id / label / direction / entry is skipped and named in Problem;
	 * Python's stricter validator (_pair_catalogue) stays the judge - a picked entry it rejects reads PAIR_NO_CLIP on the card, with its
	 * reason. PathForMessages names the file in Problem.
	 */
	FCatalogue ParseCatalogue(const FString& JsonText, const FString& PathForMessages);

	/** The catalogue's takedowns for (Direction, Entry), file order. */
	TArray<FCatalogueEntry> EntriesFor(const FCatalogue& Catalogue, const FString& Direction, const FString& Entry);

	// ---- the beat's pair, as get_route_take gives it ----

	struct FProblem
	{
		FString Code;
		/** The plain sentence theatre_py wrote (empty = use ProblemFallback). */
		FString Detail;
	};

	struct FPartner
	{
		/** The prim's name ("Manny1"); empty when not known. */
		FString Character;
		FString TakePath;
		/** The prim path (get_route_take's followed_by / leader prim_path); empty when not known. Doc 95 "As built (beats after a get-up)":
		 *  what a turn after the get-up faces (its target). */
		FString PrimPath;
		FString Mark;
		FString Beat;
	};

	struct FAuthored
	{
		/** The beat carries a pair object (a `paired` beat). Everything below is meaningless when false. */
		bool bPaired = false;
		/** get_route_take resolved it (it has "problems"); an edit's returned view carries the stored fields only. */
		bool bResolved = false;
		/** victim | attacker. */
		FString Role;
		/** The takedown: the victim's own intent; on an attacker, its victim's (resolved "takedown"; empty while the tie does not resolve). */
		FString Kind;
		FString Direction;
		FString Entry;
		FString Variant;
		/** Doc 95 "As built (get-up)": the victim's pairAfter - "getsUp", else "staysDown" (the default; absent / null reads as it). On an
		 *  attacker: its victim's, from the resolved "takedown" (read only, for its tooltip). */
		FString After = TEXT("staysDown");
		/** Attacker: the stored tie (empty = untied). */
		FString LeaderTakeId;
		FString LeaderMark;
		FString LeaderBeat;
		/** Attacker, resolved: the victim take (TakePath / Character empty when that take is gone). */
		FPartner Leader;
		/** Victim, resolved: the attackers tied to it. */
		TArray<FPartner> FollowedBy;
		/** The catalogue entry (victim: its own; attacker: its victim's). */
		bool bHasClip = false;
		FString ClipId;
		FString ClipLabel;
		FString ClipStrike;
		/** The entry's victimEnds ("ragdoll", "standing", ...); empty when not known. The get-up choice applies only to "ragdoll". */
		FString ClipVictimEnds;
		/** Attacker-CLIP seconds (not shot time). */
		TArray<FHit> ClipHits;
		TArray<FProblem> Problems;

		bool IsVictim() const { return bPaired && Role == TEXT("victim"); }
		bool IsAttacker() const { return bPaired && Role == TEXT("attacker"); }
		bool IsTied() const { return IsAttacker() && !LeaderTakeId.IsEmpty() && !LeaderMark.IsEmpty() && !LeaderBeat.IsEmpty(); }
		bool GetsUp() const { return After.Equals(TEXT("getsUp"), ESearchCase::CaseSensitive); }  // FString == ignores case
	};

	FAuthored ParseAuthored(const TSharedPtr<FJsonObject>& Pair);

	// ---- the beat's pair, as the solve preview gives it ----

	struct FPreview
	{
		/** The preview reported a pair object for this beat. False = "predicting..." / nothing to show. */
		bool bPresent = false;
		FString Role;
		FString ClipId;
		FString Label;
		FString Strike;
		/**
		 * hits_real[].seconds read as SECONDS FROM THE SHOT'S FIRST FRAME (real time, after the montage rate). Interpretation (MY call,
		 * not stated by the contract): the brief's own example "hit 3.86 s, 4.73 s" is the "back" entry's 1.03 / 2.08 clip-seconds at
		 * rate 1.2 (0.86 / 1.73 s) from a clip starting at 3.00 s - i.e. shot time, not clip-relative. contact_seconds_real is NOT read:
		 * its base (shot or clip) is not pinned, and nothing here needs it.
		 */
		TArray<FHit> HitsReal;
		/** Partner from the preview (Character empty: the caller resolves the take path to a name). */
		FPartner Partner;
		/** derived_attacker: the spot (UE world cm) and facing the takedown needs the attacker at. Unset = not predicted yet. */
		TOptional<FVector> DerivedLocation;
		TOptional<double> DerivedYawDeg;
		/** ok | amber | refused; empty = not reported. */
		FString Status;
		FString Message;
		/** Attacker only: seconds standing at the mark before the clip starts (the contract's wait_seconds); unset = not reported. */
		TOptional<double> WaitSeconds;
		/** Attacker only (doc 95 "As built (no wait at contact)"): the delay put BEFORE departure at its previous stop; unset = absent / null. */
		TOptional<double> DepartureDelaySeconds;
		/** Attacker only: the mark it leaves later (departure_mark); empty = none / not reported. */
		FString DepartureMark;
		/** Attacker only: true = the delay is stood in that mark's elastic idle ("waits N s longer in its idle"), false = it sets off later
		 *  ("leaves N s later"). departure_elastic; false when absent. */
		bool bDepartureElastic = false;
	};

	FPreview ParsePreview(const TSharedPtr<FJsonObject>& Pair);

	/**
	 * THE ONE PLACE the tray reads a beat view's pair JSON: FTheatreRouteBeatView::PairJson (get_route_take / an edit's view) and
	 * ::PreviewPairJson (the solve preview). Those two fields are a Theatre-module change this slice NEEDS and does not own
	 * (TheatreRouteEdit.h / .cpp: RteParseBeat, MergeSolvePreview, RteCarryPreview, RteClearPreview) - see doc 95 "As built (C3)".
	 */
	FAuthored AuthoredOf(const FTheatreRouteBeatView& Beat);
	FPreview PreviewOf(const FTheatreRouteBeatView& Beat);

	// ---- words ----

	/** "from the front" / "from behind" / "from the left" / "from the right"; unknown = "from <word>"; empty = empty. */
	FString DirectionPhrase(const FString& Direction);

	/** "hit 3.86 s, 4.73 s" (two decimals); empty for no hits. */
	FString FormatHits(const TArray<FHit>& HitsReal);

	/** The picker row's second line: the strike text ("punch, knee"), else the blows' strikes joined. */
	FString PickerSecondLine(const FCatalogueEntry& Entry);

	/** The sentence for a code when theatre_py sent no detail. */
	FString ProblemFallback(const FString& Code);

	/** The takedown is stored and checked but Record cannot play it yet: the PAIR_NOT_BAKED_YET problem is present (theatre_py drops it in
	 *  the same change that makes `paired` bakeable, so this follows _route_bakeable without a hard-coded flag). */
	bool IsNotRecordableYet(const FAuthored& A);
	FString NotRecordableLine();

	/** One line of a card. Tone: Neutral (secondary text), Warning (amber), Problem (red). bStrong = the card's title line. */
	struct FLine
	{
		FString Text;
		TheatreBlockingCast::ESyncTone Tone = TheatreBlockingCast::ESyncTone::Neutral;
		bool bStrong = false;
		/** The full sentence behind a short card line (Short*Lines); empty = Text says it all. */
		FString Tooltip;
	};

	/**
	 * A victim's beat card: "Takedown from behind: Rear punch and knee", "punch, knee - hit 3.86 s, 4.73 s", "Manny2 attacks from behind"
	 * (or who may attack: none yet / more than one), then the preview's message when it has one. bPredicting = a preview is due or
	 * running (hit times say "predicting...").
	 */
	TArray<FLine> VictimCardLines(const FAuthored& A, const FPreview& P, bool bPredicting);

	/**
	 * An attacker's beat card: "attacks Manny1 from behind - arrives 3.21 s", the clip and its hit times, then the preview's status
	 * sentence (amber / red by status) or "predicting...". PartnerNameFromPreview = the preview partner take's character (used when the
	 * authored leader name is not known). ArriveSeconds = this mark's predicted arrival.
	 */
	TArray<FLine> AttackerCardLines(const FAuthored& A, const FPreview& P, const TOptional<double>& ArriveSeconds, const FString& PartnerNameFromPreview, bool bPredicting);

	/** The validity problems in plain words (red), PAIR_NOT_BAKED_YET left out (that is the "Not recordable yet" line). */
	TArray<FLine> ProblemLines(const FAuthored& A);

	// ---- the CARD's short lines (lead 2026-10-25: "i feel our messages there are too verbose"): a few words each, the full sentence in
	//      FLine::Tooltip. VictimCardLines / AttackerCardLines stay the long forms (the Cast view cell's tooltip, the tooltips here). ----

	/** "takedown: Rear punch and knee" (strong), "from behind - by Manny2" / "from behind - no attacker yet" (amber), "hits 3.86, 4.73 s"
	 *  / "hits: predicting...", then a short preview status when it is not ok. */
	TArray<FLine> ShortVictimLines(const FAuthored& A, const FPreview& P, bool bPredicting);
	/** "attacks Manny1 from behind" (strong), "takedown: Rear punch and knee", "arrive 3.2 s, leaves 0.1 s later" (or "waits 0.1 s longer in
	 *  its idle"; "stands 0.4 s at contact" for the last-resort stand), then a short status: "late 0.4 s" / "mark off the spot - Re-place" /
	 *  ... (red / amber, ShortPreviewStatus), "predicting..." while one is due. Untied: "attack: not tied yet". */
	TArray<FLine> ShortAttackerLines(const FAuthored& A, const FPreview& P, const TOptional<double>& ArriveSeconds, const FString& PartnerNameFromPreview, bool bPredicting);
	/** A validity problem in a few words ("mark off the spot", "tie broken", "not the last beat", ...), red; Tooltip = the full sentence. */
	FLine ShortProblemLine(const FProblem& Problem);
	/** ShortProblemLine of each problem (PAIR_NOT_BAKED_YET left out, duplicates dropped). */
	TArray<FLine> ShortProblemLines(const FAuthored& A);

	// ---- the victim's "after:" pill (doc 95 "As built (get-up)", lead 2026-10-26: "go ahead, stays down as default.") ----

	/** One of the two pills: its short label, its tooltip, whether it is the current choice, whether it can be picked, and the pairAfter
	 *  token it writes (set_route_beat pair_after). */
	struct FAfterPill
	{
		FString Label;
		FString Tooltip;
		FString Value;
		bool bOn = false;
		bool bEnabled = true;
	};

	struct FAfterRow
	{
		/** False = no row (not a victim's takedown). */
		bool bShow = false;
		/** "after:" */
		FString Caption;
		FString CaptionTooltip;
		TArray<FAfterPill> Pills;
	};

	/**
	 * The victim's 2-way "after: stays down / gets up" row. Shown on every victim takedown. "gets up" is greyed (with the reason) when the
	 * resolved catalogue entry does not end in a ragdoll - unless it is already chosen (then it stays clickable so it can be switched back
	 * off, and PAIR_AFTER_NOT_RAGDOLL says why on the card). Victim name = the card's character, for the sentences.
	 */
	FAfterRow AfterRow(const FAuthored& A, const FString& VictimName);

	/** The seconds in the preview's late sentence ("trailer_1 gets there 0.36 s after paler_1's takedown starts. ..."); unset when the message
	 *  is not that sentence. The preview carries no late number of its own (TheatreRouteSolvePreview, not this module's), so the words are
	 *  the contract here - pinned by the PairCardText test. */
	TOptional<double> ParseLateSeconds(const FString& Message);

	/** The departure in plain words: "leaves 0.1 s later" / "waits 0.1 s longer in its idle"; empty below 0.05 s or unset. bLong adds the
	 *  mark ("leaves m001 0.13 s later") with two decimals, for the tooltip. */
	FString DepartureWords(const FPreview& P, bool bLong);

	// ---- the card HEADLINE (tray round 2, lead 2026-10-25: "i never get a scroll bar, and i can't literally go down in the card"): one line
	//      in the card's FIXED header - the arrive time and the worst thing about this mark - so a late / off-the-spot takedown is never below
	//      the fold. The full sentences are its tooltip. ----

	struct FHeadlineInput
	{
		TOptional<double> ArriveSeconds;
		/** The preview predates the last edit: times read "~". */
		bool bPreviewStale = false;
		/** A preview is due or running: pair statuses are not shown (they would describe the marks before the edit). */
		bool bPredicting = false;
		/** "Arrive with" on this mark: ShortSyncStatus / SyncStatusLine (+ the basis line). bSyncSet false = none. */
		bool bSyncSet = false;
		TheatreBlockingCast::FSyncStatusLine SyncShort;
		FString SyncLong;
		/** The leader side: ShortFollowedByNote / FollowedByNote; empty = nobody arrives with this mark. */
		FString FollowedShort;
		FString FollowedLong;
		/** The mark's paired beat, if any (Pair.bPaired false = none). Preview = the beat's preview pair (empty while predicting / stale). */
		FAuthored Pair;
		FPreview PairPreview;
		/** The paired beat's start inside the mark's stay (the preview's beat offset); with ArriveSeconds it gives the takedown's start. */
		TOptional<double> PairOffsetSeconds;
		/** The partner's name from the preview take path (the caller resolves it); used when the authored leader name is not known. */
		FString PartnerName;
		/** Other amber sentences said on this card (a close approach, ...): candidates for the worst status. */
		TArray<FString> Warnings;
	};

	struct FHeadline
	{
		/** "arrive 3.5s · late 0.4 s" / "arrive 0.0s · takedown at 4.0s" / "arrive 3.5s · with Manny1" / "arrive -". */
		FString Text;
		TheatreBlockingCast::ESyncTone Tone = TheatreBlockingCast::ESyncTone::Neutral;
		/** Every full sentence behind it, one per line. */
		FString Tooltip;
	};

	/**
	 * The headline: the arrive time, then the WORST status (red: a takedown problem, a refused / late takedown, a broken "Arrive with"; amber:
	 * standing at contact, an amber takedown, late / early "Arrive with", a warning), else the most useful neutral fact (the takedown's start
	 * on a victim, the takedown on an attacker, "with Manny1", "leads Bro_1"). Ties of tone go in that order. Pure.
	 */
	FHeadline CardHeadline(const FHeadlineInput& In);

	/** The short status a headline / card shows for a preview pair (empty for ok / absent): "late 0.4 s" (red), "mark off the spot -
	 *  Re-place" (red), "stands 0.4 s at contact" (amber), else the preview's sentence shortened. Tooltip = the sentence. */
	FLine ShortPreviewStatus(const FPreview& P);

	// ---- the attack side (lead 2026-10-25: "when i tried to place trailer 1 to the right of the paler, and tried to ask for a right side
	//      attack, it simply refused") ----

	/** The contact mark is this far (horizontal cm) from the takedown's spot before it reads stale (TheatreFightMath's 2 cm). */
	inline constexpr double GContactStaleCm = 2.0;

	/** The sides, in the order the card offers them: front, back, left, right (animlib/_route_take.py PAIR_DIRECTIONS). */
	const TArray<FString>& Sides();
	/** "front" / "behind" / "left" / "right" (a pill's word); unknown = itself. */
	FString SideWord(const FString& Side);
	/** Where Side is relative to the victim's facing, degrees, UE yaw convention (+ = toward its right): front 0, right 90, back 180,
	 *  left -90. Unknown = 0. */
	double SideAngleDeg(const FString& Side);
	/** The victim's facing (UE yaw degrees) implied by the takedown's derived attacker spot for the side it is set to: the spot lies at
	 *  SideAngleDeg(CurrentSide) from the facing. Unset when the spot is on top of the victim (< 1 cm) or the side is unknown. */
	TOptional<double> VictimFacingFromDerived(const FVector& VictimLocation, const FVector& DerivedAttacker, const FString& CurrentSide);
	/** The side nearest to Attacker, seen from the victim facing VictimFacingDeg: the smallest angle to front / right / back / left; exact
	 *  ties go front, right, left, back. Empty when Attacker is on top of the victim (< 1 cm). */
	FString NearestSide(const FVector& VictimLocation, double VictimFacingDeg, const FVector& Attacker);
	/** Horizontal cm between the preview's derived spot and MarkLocation; unset without a spot. */
	TOptional<double> ContactOffCm(const FPreview& P, const FVector& MarkLocation);
	/** The first standing catalogue entry for Side (the default takedown for that side), or null. */
	const FCatalogueEntry* DefaultEntryFor(const FCatalogue& Catalogue, const FString& Side);
	/** beat_clips.json from the Theatre plugin's Content/Direction (the C++ clip resolver's own path rule), parsed (ParseCatalogue). A missing
	 *  plugin / unreadable file is the catalogue's Problem. Reads the disk every call (the lead edits the file by hand). */
	FCatalogue LoadCatalogue();

	/** The Cast view cell badge: "takedown by Manny2" / "takedown (no attacker yet)" on a victim, "takedown of Manny1" / "takedown (not
	 *  tied)" on an attacker. Red for a validity problem or a refused preview, amber for an amber preview. Empty for no pair. */
	TheatreBlockingCast::FSyncStatusLine CellBadge(const FAuthored& A, const FPreview& P, const FString& PartnerNameFromPreview);

	// ---- decisions ----

	/** "Place attacker" / "Re-place" on an attacker's beat card. */
	struct FPlaceDecision
	{
		/** Show the button at all (an attacker beat). */
		bool bShow = false;
		bool bEnabled = false;
		/** true = Re-place: move MarkName (the take's last mark, holding this beat as its last beat) onto the spot. false = Place: a new
		 *  contact mark at the spot, this beat removed from its mark in the same edit (one Ctrl+Z). */
		bool bReplace = false;
		FString Label;
		/** Why it is disabled, or what it will do. */
		FString Reason;
		/** The victim take / mark / beat place_route_pair_attacker needs. */
		FString LeaderTakePath;
		FString LeaderMark;
		FString LeaderBeat;
		FVector Location = FVector::ZeroVector;
	};

	/**
	 * bLastBeatOfLastMark: this beat is the last beat of the take's last mark. bMarkIsStart / bMarkAtPlace: its mark is the START / is
	 * placed at a place (no location of its own). Re-place only when the beat is the last of the last mark, that mark is not START and
	 * has its own location (place_route_pair_attacker's own rules); otherwise Place. Disabled ("waiting for the takedown's prediction")
	 * while there is no derived spot, while bPreviewStale (the prediction predates the last edit), and while the preview's partner is not
	 * the stored tie (a prediction for an earlier tie must never place this one).
	 */
	FPlaceDecision DecidePlace(const FAuthored& A, const FPreview& P, bool bLastBeatOfLastMark, bool bMarkIsStart, bool bMarkAtPlace, bool bPreviewStale);

	/** Why "Takedown..." / "Attack..." cannot be added to this mark (empty = it can): not the last mark, or the take already has a paired
	 *  beat (ExistingWhere = "b003 on m002"). */
	FString AddPairedBlockedReason(bool bIsLastMark, const FString& LastMarkName, const FString& ExistingWhere);

	// ---- "Tie to takedown..." ----

	/** One other cast character's chosen take, as the picker read it. */
	struct FTieSource
	{
		FString Prim;
		FString Character;
		FString TakePath;
		/** Each victim beat of that take: (mark, beat, pair JSON from get_route_take). */
		struct FBeat
		{
			FString Mark;
			FString Beat;
			TSharedPtr<FJsonObject> Pair;
		};
		TArray<FBeat> Beats;
		/** That character already waits for this one (directly or through others): tying to it would make a loop. */
		bool bFollowsThis = false;
	};

	struct FTieCandidate
	{
		FString Character;
		FString TakePath;
		FString Mark;
		FString Beat;
		/** "Manny1: Rear punch and knee, from behind (m002 / b003)". */
		FString Label;
		bool bEnabled = true;
		/** Disabled: why ("Manny3 already attacks here - one attacker per takedown"). */
		FString Why;
		/** Already this beat's tie. */
		bool bCurrent = false;
	};

	/**
	 * The victim takedown beats this character may tie to. ThisTakePath = the attacker's take (a victim already followed by THIS take
	 * stays enabled: re-tying is fine). CurrentTie* = the attacker beat's stored tie (marks the current one). OutLeftOut = one line per
	 * character left out because it would loop.
	 */
	TArray<FTieCandidate> BuildTieCandidates(const TArray<FTieSource>& Sources, const FString& ThisTakePath, const FString& Self,
		const FString& CurrentTieTakePath, const FString& CurrentTieMark, const FString& CurrentTieBeat, TArray<FString>& OutLeftOut);
}
