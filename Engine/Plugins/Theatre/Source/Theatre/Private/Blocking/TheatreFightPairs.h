// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreFightPairs - directed fights v1, slice C2 (doc 95 sections 1.2, 2.2, 4 + its "Lead answers 2026-10-24"): the PAIR
// CATALOGUE and the FACTS of one catalogued pair, read off the interaction asset (PSIA).
//
// THE CATALOGUE is the "pairs" section of Content/Direction/beat_clips.json (the lead's, 2026-10-25):
//     "pairs": {"takedown": [{"id", "label", "strike", "psia", "direction", "entry", "contactSeconds", "victimEnds",
//                             "attackerEnds", ["attacker"], ["victim"], ["offsetOverride"], ["notes"], ["hits"]}, ...]}
// ParsePairCatalogue MIRRORS theatre_py animlib/_pair_catalogue.py EXACTLY (same accept / reject, same order of checks): a missing
// "pairs" section is NoSection (not an error), ANY malformed entry makes the whole section unusable (skipping one would silently
// move "the first entry for (kind, direction, entry)", i.e. the default takedown), unknown keys are malformed, ids are unique
// across kinds, `hits` (optional) is a non-empty list of {strike, seconds} in clip order whose first hit IS contactSeconds.
// SelectPair mirrors _pair_catalogue.select: the victim's `variant` = a catalogue id; unset = the first entry for (kind, direction,
// entry); a variant whose entry disagrees with the beat's direction / entry is refused, never silently re-aimed.
//
// CLOCKS. contactSeconds and hits[].seconds are ATTACKER-CLIP seconds (the montage's own timeline; main agent's call recorded in
// doc 95 "As built (C1)"). The takedown montages are authored at RateScale 1.2, so REAL (played) seconds = clip seconds / |rate|.
// Every "...Real" number below is real seconds AFTER THE CLIP START.
//
// OUT OF DATE. BeatClipListHash (TheatreShotSimCommon.cpp) covers the "beats" section only and must stay that way (a pairs edit must
// never flip an unpaired take). PairCatalogueHash is the md5 of the PARSED pairs section, printed ONLY into paired takes'
// fingerprints (TheatreGenAnim::WithRoutePairsPart) - the beat_clips.json / sync= pattern.
//
// THE OFFSET is read with the engine's own reading, model "gasp" (role Origin, TheatreFight::EPairOffsetModel::Gasp) - the one the C0
// probe proved right on stand_B (attacker 91.4 cm behind, CHECKPOINT 2026-10-25). An entry's offsetOverride replaces it (doc 95 1.2).
//
// Pure parts (ParsePairCatalogue, SelectPair, CanonicalPairCatalogue) are tested without assets (Theatre.Fight.Catalogue.*);
// ReadPairFacts loads assets (game thread).
// =====================================================================================

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

#include "Blocking/TheatreBeatClips.h"
#include "Blocking/TheatreFightMath.h"
#include "Blocking/TheatreGenAnimSolveWorld.h"

class UAnimMontage;

namespace TheatreRouteTiming
{
	struct FBeatInput;
	struct FPairBeatClip;
	struct FBeatPlan;
	struct FMarkInput;
	struct FTakePlan;
}

namespace TheatreFightPairs
{
	// ---- the catalogue (pure) ------------------------------------------------------------------------------------------------

	enum class ECatalogueStatus : uint8
	{
		Ok,
		/** The file cannot be located / read. */
		NotFound,
		/** The file has no "pairs" section (not an error: "today, until the lead's catalogue lands"). */
		NoSection,
		Malformed,
	};
	const TCHAR* LexToString(ECatalogueStatus Status);

	struct FPairHit
	{
		FString Strike;
		/** ATTACKER-CLIP seconds (see the header), or real seconds after the clip start where a name says "Real". */
		double Seconds = 0.0;
	};

	struct FPairEntry
	{
		FString Kind;            // the "pairs" key, e.g. takedown
		FString Id;
		FString Label;
		FString Strike;
		FString Psia;            // object path
		FString Direction;       // front | back | left | right (where the ATTACKER comes from, relative to the victim's facing)
		FString Entry;           // stand | walk | run
		double ContactSeconds = 0.0; // ATTACKER-CLIP seconds
		FString VictimEnds;
		FString AttackerEnds;
		FString AttackerMontage; // optional override of the PSIA's Attacker role (object path), empty = none
		FString VictimMontage;   // optional override of the PSIA's Victim role
		bool bHasOffsetOverride = false;
		double OverrideXCm = 0.0;
		double OverrideYCm = 0.0;
		double OverrideYawDeg = 0.0;
		FString Notes;
		/** As written (ATTACKER-CLIP seconds); empty when the entry has no "hits". */
		TArray<FPairHit> Hits;

		/** Hits, else the one implied by strike + contactSeconds (= _pair_catalogue.entry_view's "hits"). */
		TArray<FPairHit> HitsOrContact() const;
	};

	struct FPairCatalogue
	{
		FString Path;
		ECatalogueStatus Status = ECatalogueStatus::NotFound;
		/** The plain sentence when Status != Ok. */
		FString Problem;
		/** Kind -> entries in file order. */
		TMap<FString, TArray<FPairEntry>> ByKind;
	};

	/** Parses the "pairs" section of a beat_clips.json text into Out (never a partial catalogue). True only when Status == Ok. */
	bool ParsePairCatalogue(const FString& Json, const FString& PathForMessages, FPairCatalogue& Out);

	/** Reads + parses TheatreBeatClips::ClipListPath(). True only when Status == Ok. */
	bool LoadPairCatalogue(FPairCatalogue& Out);

	/** _pair_catalogue.select. Variant empty = none. True + OutEntry; false + one sentence. */
	bool SelectPair(const FPairCatalogue& Catalogue, const FString& Kind, const FString& Direction, const FString& Entry, const FString& Variant,
		FPairEntry& OutEntry, FString& OutWhyNot);

	/** The text PairCatalogueHash hashes: kinds sorted, each kind's entries in file order with every field that changes what a bake
	 *  PLAYS (id, psia, direction, entry, contactSeconds, ends, montage overrides, offsetOverride, hit times). MY call: label / strike /
	 *  notes / hit strike NAMES are display only and never flip a take. Pure. */
	FString CanonicalPairCatalogue(const FPairCatalogue& Catalogue);

	/** md5 of CanonicalPairCatalogue of the file on disk now; "none" without a pairs section; "unreadable" when malformed / missing. */
	FString PairCatalogueHash();

	// ---- the facts of one entry (game thread) --------------------------------------------------------------------------------

	struct FPairFacts
	{
		FPairEntry Entry;
		/** The montages that PLAY (the PSIA's roles, or the entry's overrides), made by TheatreBeatClips::LoadPlayable. */
		TStrongObjectPtr<UAnimMontage> AttackerMontage;
		TStrongObjectPtr<UAnimMontage> VictimMontage;
		TheatreBeatClips::FClipFacts AttackerClip;
		TheatreBeatClips::FClipFacts VictimClip;
		/** The offset used (attacker in the victim's actor frame): the PSIA's (gasp model) unless the entry overrides it. */
		TheatreFight::FPairOffset Offset;
		/** "psia (gasp)" | "offsetOverride". */
		FString OffsetSource;
		/** The PSIA's own offset (always read, for the log when an override replaces it). */
		TheatreFight::FPairOffset PsiaOffset;
		/** |RateScale| of the attacker montage: contactSeconds / this = real seconds. */
		double AttackerRate = 1.0;
		/** Real seconds after the clip start. */
		double ContactRealSeconds = 0.0;
		TArray<FPairHit> HitsReal;
		/** The victim montage's ragdoll trigger (doc 95 C5): montage time and real time after the clip start; < 0 = none. */
		double RagdollTriggerClipSeconds = -1.0;
		double RagdollTriggerRealSeconds = -1.0;
		/** Non-fatal disagreements (the offset's direction vs the catalogue's, a tilted pair, victimEnds ragdoll with no trigger). */
		TArray<FString> Warnings;
	};

	/** Loads the PSIA + both role montages, reads the offset (gasp model, MeshToActor = the simulation proxy CDO's sim mesh) and the
	 *  ragdoll trigger. False + OutError: the PSIA or a role does not load, a role is not a single-slot root-motion montage, a clip is
	 *  not on the simulation skeleton, a scaled root, contactSeconds / a hit past the end of the attacker clip. */
	bool ReadPairFacts(const FPairEntry& Entry, FPairFacts& Out, FString& OutError);

	/** The catalogue entry + its facts for a paired beat (the VICTIM's intent: FBeatInput::PairKind / Direction / Entry / Variant). */
	bool ResolvePairForBeat(const TheatreRouteTiming::FBeatInput& Beat, FPairFacts& OutFacts, FString& OutWhyNot);

	/** THE pair resolver (TheatreRouteTiming::FPairClipResolver), shared by the preview and the bake: this role's montage + timing. */
	bool ResolvePairBeatClip(const TheatreRouteTiming::FBeatInput& Beat, TheatreRouteTiming::FPairBeatClip& OutClip, FString& OutWhyNot);

	// ---- the victim's choice after a ragdoll ending (doc 95 "As built (get-up)"; pure) ------------------------------------------------
	// Lead 2026-10-26: "go ahead, stays down as default." The VICTIM's beat carries pairAfter (theatre_py _route_take.A_BEAT_PAIR_AFTER):
	// absent / "staysDown" = the C5 ending (down to the end of the take); "getsUp" = the SP2 spike's get-up once the body is at rest.

	/** The catalogue's victimEnds that ends in the ragdoll (FRoutePairPlay::bRagdoll's rule) and the pairAfter that asks for the get-up. */
	inline constexpr const TCHAR* GVictimEndsRagdoll = TEXT("ragdoll");
	inline constexpr const TCHAR* GPairAfterGetsUp = TEXT("getsUp");

	enum class EVictimAfter : uint8
	{
		/** Down to the end of the take (or, without a ragdoll ending, the clip's own end) - every take without pairAfter getsUp. */
		StaysDown,
		/** The get-up after the ragdoll comes to rest. */
		GetsUp,
		/** getsUp on an entry that does not end in the ragdoll: nothing to get up from (theatre_py PAIR_AFTER_NOT_RAGDOLL; the bake refuses). */
		NotRagdoll,
	};

	/** EXACT, case-sensitive "getsUp" only (theatre_py refuses any other spelling at write time; a hand-edited oddity stays down). */
	bool IsGetsUp(const FString& PairAfter);
	EVictimAfter DecideVictimAfter(const FString& VictimEnds, const FString& PairAfter);

	/** True while a get-up is OWED: the take asked for it, the ragdoll started, and the get-up has neither ended nor been refused. The
	 *  Route run must not settle (end) then, so the post-roll records the whole get-up when the range allows. */
	bool GetUpHoldsSettle(bool bGetsUp, bool bRagdollStarted, bool bGetUpDone, bool bGetUpRefused);

	// ---- beats after the get-up (doc 95 "As built (beats after a get-up)") -------------------------------------------------------------

	/** True while the beats after a finished get-up are OWED: the take has some, the get-up ended (not refused), and they have not all
	 *  played yet. The Route run must not settle then (the turn stands still, so the settle test alone would end the run mid-turn). */
	bool AfterGetUpHoldsSettle(bool bHasAfterBeats, bool bGetUpDone, bool bGetUpRefused, bool bAfterBeatsDone);

	/** DISPLAY ONLY - the solve preview's "about" start of the beats after a get-up (approx_offset_seconds); never fed to a solve, a bake or
	 *  a hash. Seconds from the ragdoll trigger to standing: the measured rests (SP2 shove 1.58 s, the sh003 takedown 1.96 s after the
	 *  trigger) plus a get-up montage (~2 s), rounded - the doc's "standing roughly 3-5 s after the trigger". MY call (doc 95 "As built
	 *  (beats after a get-up)"); the real time is the bake's (GETUP END). */
	inline constexpr double GApproxTriggerToStoodSeconds = 4.0;

	/**
	 * Where the ATTACKER of a catalogued pair ENDS its takedown clip - its hand-back, the clip's own auto blend-out start (the attacker's
	 * bake drops the root motion there) - from the VICTIM's clip-start pose: TheatreFight::AttackerPoseFromVictim (the target the
	 * attacker's bake aims at) composed with the attacker montage's root motion up to that point (TheatreFight::ComposeRootMotion, the
	 * simulation proxy CDO's sim-mesh MeshToActor). Never reads the attacker's take: the attacker records AFTER the victim, so reading it
	 * would be a cycle. OutClipEndPos = the montage position used. Game thread. False + OutWhyNot without the montage / the proxy's mesh.
	 */
	bool AttackerEndPose(const FPairFacts& Facts, const TheatreFight::FContactPose& VictimClipStart, TheatreFight::FContactPose& OutEnd,
		float& OutClipEndPos, FString& OutWhyNot);

	// ---- the attacker's approach: ONE input builder for the preview AND the bake (doc 95 "As built (no wait at contact)"; pure) ------

	/** Per mark of the take, what TheatreFight::FindDepartureStop reads: START / STOP from the plan's RouteKind, elastic from the timing
	 *  marks (TheatreRouteTiming::MarkAbsorbsSlack), synced from SyncedMarks (the "Arrive with" marks' indices). */
	TArray<TheatreFight::FDepartureMarkInfo> DepartureMarksFromPlan(const TheatreRouteTiming::FTakePlan& Plan,
		const TArray<TheatreRouteTiming::FMarkInput>& TimingMarks, const TArray<int32>& SyncedMarks);

	/** The approach input for the attacker's paired beat B on mark I of one solve: the leg into I (length, start speed, solved time,
	 *  cruise, gait, authored time), the beat's start (arrival + offset) and turn, the floor row of the mark's authored gait, the victim's
	 *  clip start and the departure stop. */
	TheatreFight::FApproachInput MakeApproachInput(const TheatreGenAnimSolver::FSolveResult& Solved, const TheatreGenAnimSolver::FGaitTable& Gaits,
		const TArray<TheatreGenAnimSolver::FMarkInput>& SolverMarks, int32 I, const TheatreRouteTiming::FBeatPlan& B, double LeaderClipStartSec,
		const TheatreFight::FDepartureStop& Departure);

	/** Puts a plan's departure delay into the timing marks the next solve is fed: the stop's elastic idle absorbs it
	 *  (FMarkInput::ElasticSlackSeconds, doc 94's order) or it is stood after its beats (FMarkInput::DepartureHoldSeconds). False = no delay. */
	bool ApplyDepartureDelay(const TheatreFight::FApproachPlan& Approach, TArray<TheatreRouteTiming::FMarkInput>& InOutTimingMarks);

	/** One plain card / log sentence for the departure ("leaves START 0.18 s later" / "waits 0.18 s longer in its idle at m001"). */
	FString DescribeDeparture(const TheatreFight::FApproachPlan& Approach);

	// ---- arrive facing: the implicit approach point (doc 95 "As built (arrive facing + proposal victim)"; pure) ------------------------

	/**
	 * THE rule, shared by the preview and the bake: the takedown attacker's contact mark is walked into through an implicit approach point
	 * TheatreFight::ApproachDistanceCm(the straight from the mark before) behind it, opposite the derived yaw (FBeatInput::PairTargetYawDeg:
	 * the victim's plan in the preview, its RECORDING in the bake). True + Out (ToMarkIndex, ViaUE, the TheatreFight limits) for a take with
	 * an attacker paired beat that has a derived yaw on a mark after START. False + OutWhyNot: empty when the take has no attacker paired
	 * beat at all (nothing to say), else one sentence (on START, no derived yaw yet, no mark before). Never a mark: nothing is stored.
	 */
	bool MakeContactApproach(const TArray<TheatreRouteTiming::FMarkInput>& TimingMarks, const TArray<TheatreGenAnimSolver::FMarkInput>& SolverMarks,
		TheatreGenAnimSolveWorld::FLegApproach& Out, FString& OutWhyNot);

	/** One log / card sentence for what the solve did with Request (its outcome in Outcomes, matched by mark): "walks in through (x, y) - 100
	 *  cm behind the contact spot on its takedown facing, a 63 deg turn there" / "not used: <why>; it turns on the mark as before". */
	FString DescribeContactApproach(const TheatreGenAnimSolveWorld::FLegApproach& Request,
		const TArray<TheatreGenAnimSolveWorld::FLegApproachOutcome>& Outcomes, const FVector& ContactUE);

	/** The outcome for Request's mark, or nullptr (the solve never saw it - e.g. a standing take). */
	const TheatreGenAnimSolveWorld::FLegApproachOutcome* FindContactApproachOutcome(const TheatreGenAnimSolveWorld::FLegApproach& Request,
		const TArray<TheatreGenAnimSolveWorld::FLegApproachOutcome>& Outcomes);

	// ---- doc 95 "As built (walking victim settles; recorded re-place)": where the attacker's spot is derived from (pure) --------------

	/** A victim's takedown clip start as its bake recorded it (or a Play batch kept it): shot seconds + feet / yaw (UE cm / deg). */
	struct FVictimClipStart
	{
		bool bSet = false;
		double ClipStartSeconds = 0.0;
		TheatreFight::FContactPose Pose;
	};

	/** What the preview derives the attacker's spot (and the victim's clip start) from. */
	struct FDerivedBasis
	{
		/** True = the victim's RECORDED or KEPT clip-start pose - exactly what the attacker's bake aims at (AimAttackerFromRecording);
		 *  false = the victim's plan. */
		bool bRecorded = false;
		/** "kept" (a Play batch's kept simulation, still playing), "record" (its playing recording), "sync_basis", or "plan". */
		FString From;
		/** Set when bRecorded. */
		FVictimClipStart Clip;
		/** Plan only: why a recording that exists was not used (one clause); empty when there was none to use. */
		FString WhyPlan;
	};

	/**
	 * THE choice (the bake's AimAttackerFromRecording rule, mirrored): a kept Play simulation of the victim that still plays wins (a Play
	 * batch hands exactly those numbers to the attacker's bake as its sync basis); else the victim's playing recording when its source is
	 * set and it is not an out-of-date record (RecordedFrom "record" needs RecordedState "FRESH"; a "sync_basis" source is taken as is);
	 * else the plan. RecordedFrom / RecordedState are get_route_take's pair.leader.recorded_from / state.
	 */
	FDerivedBasis ChooseDerivedBasis(const FVictimClipStart& Kept, const FVictimClipStart& Recorded, const FString& RecordedFrom, const FString& RecordedState);

	/** "recorded" / "plan" - the preview's derived_basis. */
	const TCHAR* DerivedBasisName(const FDerivedBasis& Basis);

	/**
	 * The victim's PLANNED stand point at its takedown (the preview's plan basis): on the take's last mark (the takedown is always the last
	 * beat of the last mark, PAIR_NOT_LAST) the route's END - Solved.DrivenPoints.Last(), the point the bake's approach stop settles the
	 * character onto (SimStep's goal ramp, TickSettleToStop). It differs from the authored mark when the mark is off the walkable navmesh
	 * (the path query snaps the end onto the navmesh: sh004's m002, 20 cm). Its XY with the MARK's Z (the stale check is planar; the
	 * navmesh's height is a cell off the floor). Any other mark, or no route points: the mark.
	 */
	FVector VictimPlannedStandPoint(const FVector& MarkUE, const TArray<FVector>& DrivenPoints, bool bIsLastMark);
}
