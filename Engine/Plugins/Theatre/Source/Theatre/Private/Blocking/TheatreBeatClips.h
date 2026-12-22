// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreBeatClips - which animation clip a Route montage beat plays, and the facts about that clip (doc 84 steps 2-4).
//
// ONE resolver, two callers: the solve preview (TheatreRouteSolvePreview) and the Route bake (UTheatreGenAnimBaker::StartRouteBake) both
// hand ResolveBeatClip to TheatreRouteTiming (FOptions::ResolveAnimClip), so the preview times exactly the clip the bake plays.
//
// THE CLIP LIST lives in ONE data file, Content/Direction/beat_clips.json (the lead's content call; see its "notes"):
//     {"schemaVersion": 1, "notes": "...", "beats": {"<beat kind>": {"clips": ["<object path>", ...]}}}
// SELECTION (lead decision 2026-10-13: chosen at bake time, recorded, the beat's `variant` overrides):
//     variant starting with '/'  -> that object path (need not be listed);
//     any other variant          -> the ONE listed clip of the beat's kind whose asset name equals it (case-insensitive), else refused;
//     no variant                 -> the FIRST listed clip of the kind (deterministic); a kind with no list -> nothing (refused).
//     A beat's `provider` is carried but not interpreted: no provider registry exists yet (direction_kinds.json providers are empty,
//     RULED 65-R5) - it is named in the source text, never silently honoured.
//
// CLIP FACTS (FClipFacts) are read off the montage that PLAYS: a montage asset as is; a sequence wrapped by
// UAnimMontage::CreateSlotAnimationAsDynamicMontage in DefaultSlot with the engine's own default blends (0.25 s / 0.25 s). The same
// function makes the montage for the facts and for the playback (LoadPlayable), so the timed length is the played length.
//
// IN-PLACE OVERLAY (lookAround): the driver holds the character still and the montage plays on top (doc 84 section 3). The clip's own
// root motion is NOT applied by anything (the proxy is an APawn with no root-motion consumer), so a clip whose root moves would play
// in place and look wrong with no error: such a clip is REFUSED (GOverlayMaxRootTranslationCm), and one whose montage would never blend
// out by itself (auto blend-out off) is refused too - it would hold the clip's last pose over the walk that follows. The ragdoll-only
// "disable auto blend-out" TODO (doc 84 section 12) does NOT apply here.
//
// Game thread (asset loads). Pure parts (ParseClipList, SelectClip) are unit-tested without assets (Theatre.Route.Clips.*).
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreRouteCrossing.h"
#include "UObject/StrongObjectPtr.h"

class UAnimMontage;

namespace TheatreRouteTiming
{
	struct FBeatInput;
	struct FBeatClip;
}
namespace TheatreRouteMontage
{
	struct FMontageFacts;
}

namespace TheatreBeatClips
{
	/** The montage slot every beat clip plays in: the GASP ABP's only slot (RUN-STATE SP-R). Doc 108 (stream C): the DEFAULT of
	 *  FPlayableOptions::Slot - the upper-body driver makes its montages in TheatreUpperBody::UpperBodySlotName() through the same
	 *  function (LoadPlayable / MakeSlotMontage with options). */
	FName SlotName();

	/** Doc 108 s3.1 (stream C): the beat kind that is timed and played exactly like lookAround (in place, one resolver) plus `loop`. */
	inline const TCHAR* PerformKind() { return TEXT("perform"); }

	/** A SEQUENCE plays as a dynamic montage with these blends - UAnimMontage::CreateSlotAnimationAsDynamicMontage's own defaults. */
	constexpr float GSequenceBlendInSeconds = 0.25f;
	constexpr float GSequenceBlendOutSeconds = 0.25f;

	/** Doc 84 section 4: an in-place overlay (lookAround) refuses a clip whose root moves more than this anywhere in the clip (3D, cm). */
	constexpr double GOverlayMaxRootTranslationCm = 2.0;

	/** The root track is sampled at the bake's step (1 / 72 s at 24 fps) for the facts. */
	constexpr double GRootSampleSeconds = 1.0 / 72.0;

	/** The facts about one playable clip (all seconds are PLAY time: montage time / rate scale). */
	struct FClipFacts
	{
		FString ObjectPath;          // the source asset's object path (what the record stores)
		FString AssetClass;          // AnimSequence | AnimMontage | ...
		FString SkeletonPath;
		bool bDynamicMontage = false; // a sequence wrapped in a dynamic montage
		double LengthSeconds = 0.0;  // the montage's play length (montage time)
		double RateScale = 1.0;
		double PlaySeconds = 0.0;    // LengthSeconds / |RateScale| - what a beat is timed with
		double BlendInSeconds = 0.0;
		double BlendOutSeconds = 0.0;
		bool bAutoBlendOut = true;
		double AutoBlendOutStartSeconds = 0.0; // when the montage's own blend-out begins (play time)
		bool bSourceRootMotionFlag = false;    // the source asset's bEnableRootMotion / HasRootMotion (informational)
		FVector RootNetTranslationCm = FVector::ZeroVector; // root track, start -> end
		double RootMaxTranslationCm = 0.0;     // the largest root offset from the start, anywhere in the clip
		double RootNetYawDeg = 0.0;
		double RootMaxYawDeg = 0.0;
		int32 NumSourceNotifies = 0;
		int32 NumRootSamples = 0;
		/** Doc 108 (stream C): the source asset is an ADDITIVE clip (UAnimSequenceBase::IsValidAdditive). A slot node plays an additive
		 *  montage additively on its source pose (FAnimInstanceProxy::SlotEvaluatePose, its additive pass). */
		bool bAdditive = false;
		/** The slot the montage that plays is in (a dynamic montage: the slot it was made for; a montage asset: its first slot track). */
		FName Slot;
		/** A dynamic montage made with FPlayableOptions::LoopCount != 1 (the clip repeated; PlaySeconds is the whole repeat). */
		double LoopCount = 1.0;
	};

	/** How LoadPlayable / MakeSlotMontage wrap a SEQUENCE (a montage asset is played as it is and refuses any non-default option). */
	struct FPlayableOptions
	{
		/** NAME_None = SlotName() (the beat clips' DefaultSlot). */
		FName Slot = NAME_None;
		double BlendInSeconds = 0.25;   // == GSequenceBlendInSeconds (the engine's own default)
		double BlendOutSeconds = 0.25;  // == GSequenceBlendOutSeconds
		/** > 0. 1 = once. Anything else = UAnimMontage::CreateSlotAnimationAsDynamicMontage_WithFractionalLoops (the last repeat cut). */
		double LoopCount = 1.0;
	};

	/** One line: every fact, for the logs. */
	FString DescribeFacts(const FClipFacts& Facts);

	// ---- the list (pure) -----------------------------------------------------------------------------------------------------

	struct FClipList
	{
		FString Path;
		/** md5 of the file's bytes (log identity only). */
		FString ContentMd5;
		TMap<FString, TArray<FString>> ClipsByKind;
	};

	/**
	 * The text BeatClipListHash (TheatreShotSimCommon.cpp, the Route fingerprint's "beat_clips.json=") hashes: every kind EXCEPT `perform`
	 * (sorted; each kind's clips in file order, '|'-joined, one "<kind>:<clips>" line per kind). Doc 108 main-agent ruling 2026-11-06:
	 * `beats.perform` and the `upper` section are covered by ";upperclips=" on the takes that use them, so adding them to the file flips
	 * no existing look-around take. Pure.
	 */
	FString CanonicalBeatClipListText(const FClipList& List);

	/** Content/Direction/beat_clips.json of the Theatre plugin. Empty if the plugin cannot be found. */
	FString ClipListPath();

	/** Parses the list. False + OutError (naming PathForMessages) for anything malformed: never a partial list.
	 *  Top-level keys: schemaVersion, notes, beats, events (ParseTraversalClips validates it), pairs (TheatreFightPairs), upper (doc 108:
	 *  TheatreUpperBody::ParseUpperCatalogue validates it) and any key starting with '_' (a note, never read - stream A's "_proposal").
	 *  Under beats.<kind> only "clips", except beats.perform, which may also carry "additiveClips" and "laterRootMotion" (stream A's
	 *  proposal: lists of object paths, informational - the asset's own additive flag is what plays; laterRootMotion clips are NOT in
	 *  "clips" and never play as a perform). beats.sitOn (2026-11-11) is the bench catalogue {into, idle, out}: only its shape is checked here,
	 *  TheatreRouteSit::ParseSitCatalogue validates it; it never enters ClipsByKind, so CanonicalBeatClipListText is unchanged by it. */
	bool ParseClipList(const FString& Json, const FString& PathForMessages, FClipList& Out, FString& OutError);

	/** Reads + parses ClipListPath(). */
	bool LoadClipList(FClipList& Out, FString& OutError);

	/** The selection rule (header). True + the object path and HOW; false + why not. Pure. */
	bool SelectClip(const FClipList& List, const FString& Kind, const FString& Variant, FString& OutObjectPath, FString& OutHow, FString& OutWhyNot);

	// ---- the asset (game thread) ---------------------------------------------------------------------------------------------

	/** Loads ObjectPath, makes the montage that plays it (the asset itself, or a dynamic montage in SlotName()) and reads its facts. */
	bool LoadPlayable(const FString& ObjectPath, TStrongObjectPtr<UAnimMontage>& OutMontage, FClipFacts& OutFacts, FString& OutError);

	/** Doc 108 (stream C): the same, with the slot / blends / repeat as a parameter (the ONE montage maker - the slot is no longer fixed).
	 *  A montage ASSET with a non-default slot or a LoopCount != 1 is refused (it carries its own slot and length). */
	bool LoadPlayable(const FString& ObjectPath, const FPlayableOptions& Options, TStrongObjectPtr<UAnimMontage>& OutMontage, FClipFacts& OutFacts,
		FString& OutError);

	/** The montage only (no facts, no root sampling): what LoadPlayable(Options) plays, for callers that already read the clip's facts once
	 *  and need several wrappings of it (the upper-body driver's cues). Same refusals as LoadPlayable(Options). */
	bool MakeSlotMontage(const FString& ObjectPath, const FPlayableOptions& Options, TStrongObjectPtr<UAnimMontage>& OutMontage, FString& OutError);

	/** True when Kind plays as the in-place overlay (lookAround; doc 108: perform). */
	bool IsOverlayKind(const FString& Kind);

	/** The overlay's playability rules (root still, auto blend-out on). False + one sentence. */
	bool CheckOverlayPlayable(const FClipFacts& Facts, FString& OutWhyNot);

	/** The clip must play on the simulation proxy's SIM mesh skeleton (UTheatreStageSettings::SimulationProxyClass CDO). False + why
	 *  only when both skeletons are known and incompatible; an unknown sim skeleton is not a refusal (Montage_Play still checks it). */
	bool CheckSkeleton(const UAnimMontage& Montage, FString& OutWhyNot);

	/** THE resolver (TheatreRouteTiming::FAnimClipResolver): list -> selection -> playable montage -> facts -> kind rules. */
	bool ResolveBeatClip(const TheatreRouteTiming::FBeatInput& Beat, TheatreRouteTiming::FBeatClip& OutClip, FString& OutWhyNot);

	/** The traversal planner's bone recipe (root motion extracted on the clip's own skeleton, then carried by the clip's root motion from
	 *  pos 0): Bones at montage time T in the clip's POS-0 ROOT FRAME, no mesh, no AnimInstance. Shared with the sit (TheatreRouteSit), so the
	 *  preview - which has no proxy - and the bake read the same numbers. False when a bone is missing. Game thread. */
	bool EvalBonesInStartFrame(const TheatreRouteMontage::FMontageFacts& M, float T, const TArray<FName>& Bones, FVector& OutRoot, TArray<FVector>& OutBones);

	// =========================================================================================================================
	// TRAVERSAL CLIPS (doc 89a, slice X2) - the leg-event clips (vault / hurdle / mantle / climb). Kept apart from the beat functions
	// above on purpose: same file, same facts reader (LoadPlayable), separate list section and selection rule. Called through
	// TheatreRouteTraversal::ResolveTraversal (the tray, the solve preview - X4 - and the bake - X5).
	//
	// LIST: an OPTIONAL top-level "events" section of the same beat_clips.json, keyed by traversal CLASS (not by authored kind: a
	// mantle obstacle above TheatreRouteCrossing::GMantleClimbSplitCm plays a "climb" clip - lead D4):
	//     "events": {"<vault|hurdle|mantle|climb>": {"clips": [
	//         {"path": "<object path>", "gait": "walk|run|stand|any", "minHeightCm": n, "maxHeightCm": n, "maxClearDepthCm": n?}, ...]}}
	// Every clip carries its OWN height band (no band is invented in code); maxClearDepthCm is optional (vault / hurdle: how deep an
	// obstacle the clip clears; absent = not checked, and the crossing says so).
	// BANDS ARE GUIDELINES (lead 2026-10-13: "these sizes should be a guideline and not a rule"): a band chooses the BEST clip, it never
	// refuses one. SELECTION: variant '/...' = that path (listed or not; unlisted = a warning: no guideline band to compare), else the ONE
	// listed clip of the class whose asset name matches (off its band = a warning). No variant: the FIRST listed clip of the leg's gait
	// whose band holds the height; else the first gait "any" clip whose band holds it; else the leg's-gait (then "any") clip whose band is
	// NEAREST the height, with a warning. Refused only when the class lists no clip for the gait or "any" ("no clip listed").
	// beat_clips.json ships NO "events" section yet (the content call: which clips, which gaits) - so today every traversal refuses
	// with "no clip listed" until it is added.
	// OUT-OF-DATE: BeatClipListHash (TheatreShotSimCommon.cpp) hashes only the "beats" section; the bake slice that plays traversal clips
	// needs its own hash of this section.
	// =========================================================================================================================

	struct FTraversalClipEntry
	{
		FString ObjectPath;
		/** walk | run | stand | any */
		FString Gait;
		double MinHeightCm = 0.0;
		double MaxHeightCm = 0.0;
		/** <= 0 = not given. */
		double MaxClearDepthCm = 0.0;
	};

	struct FTraversalClipList
	{
		FString Path;
		/** Keyed by traversal class name: vault | hurdle | mantle | climb. Empty when the file has no "events" section. */
		TMap<FString, TArray<FTraversalClipEntry>> ClipsByClass;
	};

	/** Parses ONLY the "events" section of a beat clip list file (absent = an empty list, not an error). False + OutError for anything
	 *  malformed - never a partial list. ParseClipList validates the rest of the file. */
	bool ParseTraversalClips(const FString& Json, const FString& PathForMessages, FTraversalClipList& Out, FString& OutError);

	/** Reads + parses the "events" section of ClipListPath(). */
	bool LoadTraversalClips(FTraversalClipList& Out, FString& OutError);

	/** The selection rule above. Pure. OutWarnings: guideline breaches (plain sentences, appended). */
	bool SelectTraversalClip(const FTraversalClipList& List, TheatreRouteCrossing::ETraversalClass Class, const FString& Gait, double HeightCm,
		const FString& Variant, FTraversalClipEntry& OutEntry, FString& OutHow, FString& OutWhyNot, TArray<FString>& OutWarnings);

	/** A motion-warping window of the clip, montage time. */
	struct FTraversalWarpWindow
	{
		FName Target;
		double StartSeconds = 0.0;
		double EndSeconds = 0.0;
	};

	/** What the crossing placement needs from the clip asset. Times are montage time. Positions are in the clip's POS-0 ROOT FRAME: the
	 *  bone's component-space pose on the clip's own skeleton (root motion extracted, i.e. relative to the moving root) composed with the
	 *  clip's root motion from pos 0 - the vault spike's "authored" recipe (TheatreMontageSpike.cpp LogVaultAttachAndAuthored, part E:
	 *  EvalOnSkeleton(bExtractRootMotion=true) then OfflineRm(0, T).TransformPosition). No mesh, so no -90 deg mesh yaw.
	 *  Warp windows, the walk-in direction, the hand-off and the stop are TheatreRouteMontage's (the montage player's own reads) - the
	 *  only rule added here is the vault / hurdle touchdown. */
	struct FTraversalFacts
	{
		FClipFacts Clip;
		TArray<FTraversalWarpWindow> Windows;
		/** End of the LAST FrontLedge window (the last moment the warp pins the clip to the front ledge); < 0 = the clip has none (refused). */
		double FrontLedgeEndSeconds = -1.0;
		/** The root at pos 0 (the origin of the frame), the 'attach' bone (GASP's ledge contact) at the FrontLedge window end, the root at
		 *  the stop - all in the pos-0 root frame. */
		FVector RootAtStartCs = FVector::ZeroVector;
		FVector AttachAtFrontLedgeEndCs = FVector::ZeroVector;
		FVector RootAtStopCs = FVector::ZeroVector;
		/** The clip's straight walk-in direction in the pos-0 root frame (TheatreRouteMontage::ComputeRootTrackFacts::ApproachDirLocal) -
		 *  the axis every distance is measured along. Zero = not read (MakeTraversalGeometry then uses the root's start -> stop travel). */
		FVector ApproachDirLocal = FVector::ZeroVector;
		/** The montage player's hand-off distance: the root's 2D travel from pos 0 to the FIRST warp window's end (FRootTrackFacts::
		 *  DispToWarpEndCm - the spike's PATH approach rule hands the root to the clip this far before the window-end root target). */
		double HandOffCm = 0.0;
		/** Where the clip hands back: montage time, which rule gave it. */
		double StopSeconds = 0.0;
		FString StopRule;
		/** TheatreRouteMontage::ModelTraversalStop: its stop (GASP's stopper window start when that comes before the montage's own auto
		 *  blend-out, else the auto blend-out start) and whether the stopper gave it. */
		double ModelStopSeconds = 0.0;
		bool bModelStopByStopper = false;
		/** Read with the bake's held movement intent (ReadTraversalFacts' bMovementInput, mantle / climb only). */
		bool bMovementInput = false;
		/** Vault / hurdle: the first time after the FrontLedge window end at which the root is back within GTouchdownToleranceCm of its
		 *  starting height; < 0 = never (refused for those classes). */
		double TouchdownSeconds = -1.0;
		/** Doc 89a X4, the solver's piece speeds (play-time cm/s, horizontal). The list and the montage facts carry no speeds, so both
		 *  are DERIVED from the clip's root-motion track:
		 *    entry = TheatreRouteMontage::FRootTrackFacts::WalkSpeedCmS - the montage player's own walk-in speed (the median root speed
		 *            over the clip's straight walk-in, the speed the spikes hand off at);
		 *    exit  = the median per-step horizontal root speed over the last GExitSpeedWindowSeconds (montage time) before StopSeconds
		 *            - the speed the root is moving at when the clip hands back.
		 *  Both multiplied by |RateScale| into play time (a clip played faster covers its distance in less play time). */
		double EntrySpeedCmS = 0.0;
		double ExitSpeedCmS = 0.0;
		/** 2026-11-11 (vault-then-drop): the root's velocity AT the hand-back (StopSeconds), play-time cm/s in the pos-0 root frame -
		 *  the root's travel over the last GRootSampleSeconds of montage time before StopSeconds, times |RateScale|. Horizontal AND
		 *  vertical: the seed of the fall a vault / hurdle over a lower far side hands to (TheatreRouteJump::PlanVaultDrop). Read for
		 *  every clip; nothing else uses it. */
		FVector HandBackVelocityCs = FVector::ZeroVector;
		/** 2026-10-14 (the sc_02 sh002 hurdle): the LAST BackLedge / BackFloor warp window that ends at or before StopSeconds (NAME_None =
		 *  none: the landing is measured from the front ledge, as before). The bake warps it (TheatreRouteMontage::BuildWarpTargets), so
		 *  the root leaves that window ON the real back ledge / back floor - MakeTraversalGeometry measures the landing from there. */
		FName BackWindowTarget = NAME_None;
		double BackWindowEndSeconds = -1.0;
		/** That window's warp point at its end, in the pos-0 root frame (provider Bone = that bone; None = the root itself). */
		FVector WarpPointAtBackEndCs = FVector::ZeroVector;
		/** False when the window has a back target but its warp point cannot be measured here (a Static provider, or a bone the clip's
		 *  skeleton lacks): the landing then falls back to the front-ledge measure and BackWindowNote says why (a planner warning). */
		bool bBackWindowModelled = false;
		FString BackWindowNote;
		/** TheatreRouteMontage::ReadBackFloorRule's distance past the back ledge (the bake's own number); 0 without a BackFloor window. */
		double BackFloorBeyondCm = 0.0;
	};

	/** Doc 89a X4, TWO-WAY DEFAULT: the window before the hand-back the exit speed is measured over (montage seconds; ~7 bake steps at
	 *  72 Hz - long enough that one noisy step cannot set it, short enough to be "the speed at the hand-back"). */
	constexpr double GExitSpeedWindowSeconds = 0.1;

	/** The skeleton bone GASP's traversal warps onto the ledge (the spike's GAttachBone). */
	FName TraversalAttachBone();

	/** A vault / hurdle has handed back only once its root is this close to its starting height - the vault spike plays on past the stop
	 *  notify while airborne (doc 77 P4; the same 2 cm as TheatreRouteMontage::GDescentGroundCm). */
	constexpr double GTouchdownToleranceCm = 2.0;

	/** Game thread: LoadPlayable + TheatreRouteMontage::ReadMontageFacts (warp windows) + ComputeRootTrackFacts (walk-in, hand-off) +
	 *  ModelTraversalStop (the stop) + the bone points. The stop: mantle / climb = ModelTraversalStop (the climb-top early-stop model,
	 *  PASSED 2026-10-12; since 2026-10-14 only a stopper window whose BlendOutCondition fires in the bake counts); vault / hurdle = the
	 *  touchdown when that stop or any stopper window comes before it, else that stop. False + OutError: no FrontLedge window, no
	 *  'attach' bone on the clip's skeleton, a vault / hurdle that never touches down, a stopper the model cannot predict - never a
	 *  guessed distance.
	 *  bMovementInput (mantle / climb only; ignored for vault / hurdle): the bake holds a movement intent through the clip because the
	 *  route goes on from the top (lead ruling 2026-10-14) - "With Movement Input" stopper windows then fire (ModelTraversalStop). */
	bool ReadTraversalFacts(const FString& ObjectPath, TheatreRouteCrossing::ETraversalClass Class, FTraversalFacts& OutFacts, FString& OutError,
		bool bMovementInput = false);

	/** Pure: the numbers TheatreRouteCrossing::PlaceTakeOffAndLanding needs, from the facts + the list entry, along the clip's walk-in
	 *  (ApproachDirLocal; when unset, the root's own horizontal travel start -> stop). */
	TheatreRouteCrossing::FTraversalClipGeometry MakeTraversalGeometry(const FTraversalFacts& Facts, const FTraversalClipEntry& Entry);
}
