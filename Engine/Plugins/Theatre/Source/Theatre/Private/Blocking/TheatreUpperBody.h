// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreUpperBody - the upper-body track of a Route CHARACTER take, in C++ (doc 108 stream C; the Python side is theatre_py
// animlib/_route_upper.py, doc 108a). PURE except LoadUpperCatalogue / UpperClipsHash (they read Content/Direction/beat_clips.json).
//
// WHAT IT DOES. Turns the take's upper-body items (get_route_take's `upper`, defaults already filled in by Python) into, for ANY sim
// second T: the hand goals / alphas / finger curls the Control Rig CR_Theatre_UpperBody reads (pins FROZEN in doc 108 section 2), the
// rifle aim offset's yaw / pitch / alpha, and the upper-body layer weight - Evaluate(Track, T, Frame). No state is carried between calls:
// the same (track, T, frame) gives the same pose bit for bit, so the bake is repeatable and a preview at T equals the bake at T.
// The montages the track plays (stance poses, actions) are a CUE LIST built once (BuildCues): play montage M at second S.
//
// TIMING (mirrors _route_upper.resolve_times exactly): start = anchor + offset; anchor = 0 (shot start) or the anchor mark's ARRIVE /
// DEPART; [start, end] is the item's whole influence and the blends run INSIDE it; spans that only touch do not overlap; a stance with
// no duration ends at the next stance start strictly after it, else at the take end; an action with no duration lasts its clip.
// The BAKE resolves with the PLAN's mark times (the solve the preview also shows), not the simulated arrival - a pure function of the
// plan, so the preview's item times and the bake's are one number (main agent's choice, two-way door; doc 108b).
//
// VALIDITY (mirrors _route_upper.timed_problems): UPPER_OVERLAP, UPPER_HAND_BUSY (a gesture during a stance), UPPER_ACTION_NO_STANCE
// refuse the bake; UPPER_IN_TRAVERSAL and UPPER_CLAMPED are amber (take warnings). The static rules (anchor missing, target missing, no
// weapon held, gesture on the hand a prop is held in, an action the weapon has no clip for) are Python's and arrive as `bakeable`
// False; the bake re-checks the last one (UPPER_ACTION_NOT_FOR_WEAPON) when it resolves the clips.
//
// WEAPONS (lead 2026-11-06, "build for all three weapon types"): rifle | pistol | shotgun, from the HELD PROP (`theatre:hold:weapon`,
// get_route_take's `upper_weapon`), never from the item. The clips are per weapon (beat_clips.json upper.<weapon>.<action> and
// upper.<weapon>.stance.<pose>); the aim offset is chosen by index (AimOffsetIndex: Lyra ships rifle hip / ADS / crouch and pistol ADS
// only - the shotgun uses the rifle's, the pistol's hip uses its ADS).
//
// COORDINATES. Every input string is UE: `point:x,y,z` = UE WORLD cm, `self:x,y,z` = the character frame (origin the feet, +X the actor's
// facing, +Y right, +Z up), UE cm. Hand goals are in the SIM SkeletalMeshComponent's space (= Control Rig global space), cm, as the
// frozen contract says - NOT actor space.
// =====================================================================================

#include "CoreMinimal.h"

class FJsonValue;

namespace TheatreBeatClips
{
	struct FClipList;
}

namespace TheatreUpperBody
{
	/** The ABP slot the stance poses and upper-body actions play in (doc 108 section 5 step 1). It MUST be in its own slot GROUP, not
	 *  DefaultGroup: Montage_Play stops every montage of the new montage's group, and every look-around / perform / traversal montage
	 *  plays in DefaultSlot - a shared group would stop the rifle stance at each of them (the bake refuses a shared group). */
	FName UpperBodySlotName();

	/** The ABP slot ADDITIVE upper-body actions (fire) play in, chained right after UpperBodySlotName()'s slot node (2026-11-10). Not the
	 *  stance's slot: UE weighs every montage of one slot together, additive ones included (FAnimInstanceProxy::GetSlotWeight) - a stance
	 *  at 1 plus a fire at 1 sum to 2, so the stance was renormalised to 0.5 and the locomotion arms came back at 0.5 for the whole burst
	 *  (measured: hand gap 33.6 cm stance-only -> ~60 cm during fire). Its own slot = its own sum. Any group except DefaultSlot's. */
	FName UpperBodyAdditiveSlotName();

	inline constexpr double GDefaultBlendSeconds = 0.25;
	/** Doc 108 s2 traversal rule (main agent's default, lead to confirm): the whole section blends to 0 over this before a traversal's
	 *  take-off and back over this after its hand-back. */
	inline constexpr double GTraversalBlendSeconds = 0.15;
	inline constexpr int32 GNumFingers = 10;
	inline constexpr double GSpanEpsilon = 1e-9;

	// ---- TUNABLES (main agent's starting values - two-way doors, tuned on the lead's first look; doc 108b lists them) ---------------
	/** A goal moved by the reach envelope by more than this reads UPPER_CLAMPED. */
	inline constexpr double GClampReportCm = 0.5;
	/** The torso capsule's radius around the pelvis -> neck_01 segment: a hand goal never goes inside it. */
	inline constexpr double GTorsoRadiusCm = 18.0;
	/** Max reach = (upper arm + forearm length) x this - a hair short of a locked elbow. */
	inline constexpr double GReachFraction = 0.98;
	/** `point` at a prim: the hand goes this far from the shoulder along the line to the target. */
	inline constexpr double GPointReachCm = 55.0;
	/** `wave`: a side-to-side sweep of the hand. */
	inline constexpr double GWaveAmplitudeCm = 12.0;
	inline constexpr double GWaveHz = 1.5;
	/** The rifle aim offset's yaw / pitch are clamped to this (the Lyra AO's range). */
	inline constexpr double GAimLimitDeg = 90.0;
	/** A stance pose interrupted by an action is made this much longer than its segment (the action's montage stops it). */
	inline constexpr double GStanceResumeMarginSeconds = 1.0;

	// ---- codes (the same strings as theatre_py _route_upper) ---------------------------------------------------------------------
	inline constexpr const TCHAR* GCodeOverlap = TEXT("UPPER_OVERLAP");
	inline constexpr const TCHAR* GCodeHandBusy = TEXT("UPPER_HAND_BUSY");
	inline constexpr const TCHAR* GCodeActionNoStance = TEXT("UPPER_ACTION_NO_STANCE");
	inline constexpr const TCHAR* GCodeInTraversal = TEXT("UPPER_IN_TRAVERSAL");
	inline constexpr const TCHAR* GCodeClamped = TEXT("UPPER_CLAMPED");
	inline constexpr const TCHAR* GCodeActionNotForWeapon = TEXT("UPPER_ACTION_NOT_FOR_WEAPON");

	/** rifle | pistol | shotgun. */
	bool IsWeaponName(const FString& Name);

	/** The ABP's Blend Poses by Int over the aim offsets (doc 108 s5): 0 = none (GASP's own aim offset), 1 rifle hip, 2 rifle ADS, 3 rifle
	 *  crouch, 4 pistol ADS. A stance picks: hip -> rifle / shotgun 1, pistol 4; ads -> rifle / shotgun 2, pistol 4; carry -> 0. Index 3
	 *  (crouch) is reserved: no crouch posture is driven yet. */
	enum class EAimOffset : uint8
	{
		None = 0,
		RifleHip = 1,
		RifleAds = 2,
		RifleCrouch = 3,
		PistolAds = 4,
	};
	EAimOffset AimOffsetFor(const FString& Weapon, const FString& Stance);

	enum class EKind : uint8
	{
		Stance,
		Action,
		Gesture,
	};

	enum class EHand : uint8
	{
		None,
		Left,
		Right,
		Both,
	};

	inline bool UsesHand(EHand Hand, int32 Side) { return Hand == EHand::Both || (Side == 0 ? Hand == EHand::Left : Hand == EHand::Right); }

	/** One item, as get_route_take's `upper[]` view gives it (defaults applied). */
	struct FItem
	{
		FString Name;
		EKind Kind = EKind::Gesture;
		/** Empty = timed from the shot start. */
		FString AnchorMark;
		bool bDepart = false;
		double OffsetSeconds = 0.0;
		TOptional<double> DurationSeconds;
		FString Stance;      // carry | hip | ads
		FString AimTarget;   // prim path | point:x,y,z (UE world cm) | empty = straight ahead
		FString Clip;        // object path | beat_clips.json `upper` name
		bool bLoop = false;
		FString Gesture;     // fist | raise | point | wave | palm | pose
		EHand Hand = EHand::None;
		FString Target;      // prim path | self:x,y,z (character frame, UE cm) | empty
		/** Empty, or exactly GNumFingers curls 0..1 (thumb..pinky, left then right) - the `pose` gesture's override. */
		TArray<double> Fingers;
		double BlendInSeconds = GDefaultBlendSeconds;
		double BlendOutSeconds = GDefaultBlendSeconds;
	};

	/** get_route_take's `upper` array -> items. False + OutError (naming the item) for a malformed row - never a partial list. */
	bool ParseItemsJson(const TArray<TSharedPtr<FJsonValue>>& Values, TArray<FItem>& OutItems, FString& OutError);

	/** "<Prefix>x,y,z" -> the three numbers (finite). False for anything else. */
	bool ParseXyz(const FString& Value, const TCHAR* Prefix, FVector& Out);

	// ---- timing ---------------------------------------------------------------------------------------------------------------------

	struct FMarkTime
	{
		TOptional<double> Arrive;
		TOptional<double> Leave;
	};

	/** One item's resolved span, seconds from the shot's first frame. EndRule: duration | next_stance | take_end | clip | unresolved. */
	struct FSpan
	{
		FString Name;
		int32 Item = INDEX_NONE;
		TOptional<double> Start;
		TOptional<double> End;
		FString EndRule;
	};

	/** _route_upper.resolve_times, plus what Python cannot know: an action with no duration lasts ActionClipSeconds[its name] (its
	 *  clip's play time) when given. Order = Items' order. */
	TArray<FSpan> ResolveSpans(const TArray<FItem>& Items, const TMap<FString, FMarkTime>& MarkTimes, TOptional<double> TakeEndSeconds,
		const TMap<FString, double>& ActionClipSeconds);

	struct FWindow
	{
		double Start = 0.0;
		double End = 0.0;
	};

	struct FProblem
	{
		FString Code;
		FString Item;
		FString Detail;
		bool bAmber = false;
	};

	/** _route_upper.timed_problems, verbatim rules (pairs by name order; the later name carries an overlap). Traversals = the take-off /
	 *  hand-back windows of the traversals the take USES. */
	TArray<FProblem> TimedProblems(const TArray<FItem>& Items, const TArray<FSpan>& Spans, const TArray<FWindow>& Traversals);

	// ---- weights (pure) -------------------------------------------------------------------------------------------------------------

	/** 0 outside [Start, End]; ramps 0 -> 1 over the first BlendIn and 1 -> 0 over the last BlendOut (each clamped to the span); linear. */
	double SpanWeight(double T, double Start, double End, double BlendInSeconds, double BlendOutSeconds);

	/** 1 away from every traversal; 0 inside [take-off, hand-back]; linear ramps of GTraversalBlendSeconds before / after. Min over windows. */
	double TraversalFactor(double T, const TArray<FWindow>& Windows);

	// ---- gestures + the reach envelope (pure) ---------------------------------------------------------------------------------------

	struct FGesturePreset
	{
		/** The hand moves to RightHandSelfCm (the character frame; the left hand mirrors Y) - false = fingers only (fist / pose with no
		 *  target). */
		bool bMovesHand = false;
		FVector RightHandSelfCm = FVector::ZeroVector;
		/** Thumb .. pinky, 0 open (input pose) .. 1 max curl. */
		float Curls[5] = { 0.f, 0.f, 0.f, 0.f, 0.f };
		bool bWave = false;
		/** With a prim target: the hand goes GPointReachCm from the shoulder toward it (else to the target itself). */
		bool bPoints = false;
	};

	/** False for an unknown gesture name. */
	bool FindGesturePreset(const FString& Gesture, FGesturePreset& Out);

	struct FArmReach
	{
		FVector ShoulderCs = FVector::ZeroVector;
		double MaxReachCm = 0.0;
		FVector TorsoBottomCs = FVector::ZeroVector;
		FVector TorsoTopCs = FVector::ZeroVector;
		double TorsoRadiusCm = GTorsoRadiusCm;
	};

	/** Pushes WantedCs out of the torso capsule, then into the sphere of MaxReachCm around the shoulder. OutMovedCm = how far it moved. */
	FVector ClampToEnvelope(const FVector& WantedCs, const FArmReach& Reach, double& OutMovedCm);

	// ---- the clip catalogue: beat_clips.json's `upper` section, per weapon ----------------------------------------------------------

	struct FUpperEntry
	{
		TArray<FString> Clips;
		/** The catalogue's `additive` flag (informational: the asset's own flag decides how it plays; a mismatch is a take warning). */
		TOptional<bool> bAdditive;
	};

	struct FWeaponClips
	{
		/** fire | reload | dryFire | equip | toss | melee | ... -> its clips (the first is the default). */
		TMap<FString, FUpperEntry> Actions;
		/** hip | ads | crouch -> the idle / override pose that loops while that stance is on (carry has none: motion matching's arms). */
		TMap<FString, FUpperEntry> Stances;
	};

	/** `upper`: {<weapon>: {<action>: {"clips": [object paths], "additive"?: bool}, ..., "stance": {<pose>: {"clips": [...]}}}}.
	 *  Weapons: rifle | pistol | shotgun. Keys starting with '_' are notes at every level, never read. */
	struct FCatalogue
	{
		FString Path;
		TMap<FString, FWeaponClips> Weapons;
	};

	/** The whole file's text -> its `upper` section (absent = an empty catalogue). False + OutError for a malformed section, never partial. */
	bool ParseUpperCatalogue(const FString& Json, const FString& PathForMessages, FCatalogue& Out, FString& OutError);

	/** Reads + parses TheatreBeatClips::ClipListPath(). */
	bool LoadUpperCatalogue(FCatalogue& Out, FString& OutError);

	/** An action's `clip`: '/...' = that object path (any weapon); else the FIRST clip of upper.<Weapon>.<ClipOrName>. False + why;
	 *  bOutNotForWeapon = the name is simply not listed for that weapon (UPPER_ACTION_NOT_FOR_WEAPON). */
	bool SelectUpperClip(const FCatalogue& Catalogue, const FString& Weapon, const FString& ClipOrName, FString& OutPath, FString& OutHow,
		FString& OutWhyNot, bool& bOutNotForWeapon);

	/** The stance's pose clip: the first clip of upper.<Weapon>.stance.<Stance>; empty = none listed (the arms stay motion matching's). */
	FString StancePoseClip(const FCatalogue& Catalogue, const FString& Weapon, const FString& Stance);

	/** The catalogue's `additive` flag for upper.<Weapon>.<Action> (unset = not said / not listed). */
	TOptional<bool> CatalogueAdditive(const FCatalogue& Catalogue, const FString& Weapon, const FString& Action);

	// ---- the fingerprint's clip references (";upperclips=") --------------------------------------------------------------------------

	struct FPerformRef
	{
		FString Mark;
		FString Beat;
		FString Variant;
	};

	/** What a take's upper-body / perform clips are chosen FROM - read off get_route_take's view (no asset is loaded). */
	struct FClipRefs
	{
		TArray<FItem> Items;
		TArray<FPerformRef> Performs;
		/** The held weapon (get_route_take's upper_weapon; empty = none). */
		FString Weapon;

		/** The take carries the ";upper=" fingerprint part (doc 108: upper items or a perform beat). */
		bool HasAny() const { return Items.Num() > 0 || Performs.Num() > 0; }
	};

	/** UpperValues = the view's `upper` (null on a non-character take); MarkValues = its `marks`; WeaponValues = its `upper_weapon`
	 *  (null when absent). */
	bool CollectClipRefs(const TArray<TSharedPtr<FJsonValue>>* UpperValues, const TArray<TSharedPtr<FJsonValue>>& MarkValues,
		const TArray<TSharedPtr<FJsonValue>>* WeaponValues, FClipRefs& Out, FString& OutError);

	/** The resolved clip list, one line per stance / action (by item name) then per perform (mark order): selection only, no asset.
	 *  A null list = it could not be read ("unreadable" lines). Pure. */
	FString CanonicalUpperClips(const FClipRefs& Refs, const FCatalogue* Upper, const TheatreBeatClips::FClipList* Beats);

	/** md5 of CanonicalUpperClips against the CURRENT beat_clips.json (read from disk, as the bake's resolver reads it). */
	FString UpperClipsHash(const FClipRefs& Refs);

	// ---- the weapon (doc 99 holds + doc 108's weapon type) --------------------------------------------------------------------------

	struct FWeapon
	{
		bool bHeld = false;
		/** rifle | pistol | shotgun. */
		FString Weapon;
		/** The hand the weapon is held in (its hold's joint): Right = hand_r, Left = hand_l. The SUPPORT hand is the other one. */
		EHand WeaponHand = EHand::Right;
		/** The support hand's point in the weapon hand's BONE frame, cm (= grip applied to the prop's foregrip). Unset = the prop has no
		 *  `theatre:hold:foregrip`: the support hand is not placed (the stance clip's own hand plays) and the take says so. */
		TOptional<FVector> SupportPointInHandCm;
		/** 2026-11-11: the support hand's ORIENTATION in the weapon hand's bone frame (= grip rotation x the hand's orientation on the
		 *  prop, `theatre:hold:foregripForward / foregripUp`, a kit gun's from Lyra's clip). Unset = the wrist stays straight on its
		 *  forearm (the old rule, HandRefLocal). */
		TOptional<FQuat> SupportRotInHand;
		FString Prop;
	};

	/** get_route_take's `upper_weapon` rows: [{prop, joint, weapon, grip: {location, forward, right, up}, foregrip: [x, y, z] | null}] -
	 *  grip = the prop in the joint's UE bone frame (doc 99 hold_view), foregrip = UE cm in the PROP's own UE frame. The first row in
	 *  hand_r / hand_l whose weapon is rifle / pistol / shotgun is the weapon. */
	bool ParseWeaponJson(const TArray<TSharedPtr<FJsonValue>>& Rows, FWeapon& Out, FString& OutError);

	/** The Python hold code's bone basis (animlib._route_holds._joint_to_bone) -> UE's actual bone frame: (x, y, z) -> (x, -z, y), a
	 *  90 deg turn about the bone's X (measured 2026-11-11, both hands, 0.0 deg). Applied to a hold's grip before C++ uses it. */
	FVector PyBoneVectorToUe(const FVector& V);
	FTransform PyBoneBasisToUe(const FTransform& InPy);

	// ---- the track and its evaluation (pure) ---------------------------------------------------------------------------------------

	struct FTrackItem
	{
		FItem Item;
		double Start = 0.0;
		double End = 0.0;
		/** The aim / gesture target resolved to UE WORLD cm (a prim's centre at bake start, or point:); bAim / bTarget false = none. */
		bool bAimWorld = false;
		FVector AimWorld = FVector::ZeroVector;
		bool bTargetWorld = false;
		FVector TargetWorld = FVector::ZeroVector;
		/** `self:x,y,z` (character frame). */
		bool bTargetSelf = false;
		FVector TargetSelf = FVector::ZeroVector;
	};

	struct FTrack
	{
		TArray<FTrackItem> Items;
		TArray<FWindow> Traversals;
		FWeapon Weapon;
		/** The hand bones' REF-POSE local rotations (relative to lowerarm_l / lowerarm_r): a gesture's goal keeps the wrist straight. */
		FQuat HandRefLocal[2] = { FQuat::Identity, FQuat::Identity };
	};

	/** 2026-11-20 (lead: the gun hold blended out to the plain walk / idle on the shot's first and last frames). A STANCE's open edges are
	 *  HELD, not blended, at the recording's edges - bake only; the resolved span (the preview's and Python's numbers) is unchanged:
	 *  - from the shot start (no anchor mark, resolved start <= 0): already held when the recording begins - start = RecordStartSeconds
	 *    (the pre-roll's first second, < 0), blend-in 0;
	 *  - to the take end (EndRule take_end): still held when the recording stops - end = RecordEndSeconds, blend-out 0.
	 *  A stance with an offset after the shot start, an explicit duration or a later stance keeps its blends. Anything else: untouched. */
	void HoldOpenStanceEdges(FTrackItem& TI, const FSpan& Span, double RecordStartSeconds, double RecordEndSeconds);

	/** Index 0 = left, 1 = right. Component space of the SIM mesh (the pose the rig ran on last tick). */
	struct FBoneSample
	{
		FTransform UpperArm[2];
		FTransform LowerArm[2];
		FTransform Hand[2];
		FTransform Pelvis;
		FTransform Neck;
		FTransform Chest;
	};

	struct FFrameInput
	{
		/** The SIM SkeletalMeshComponent's component-to-world. */
		FTransform MeshToWorld;
		/** The character frame: feet (world) and the actor's yaw. */
		FVector FeetWorld = FVector::ZeroVector;
		double ActorYawDeg = 0.0;
		bool bHasBones = false;
		FBoneSample Bones;
		/** The weapon hand's bone in WORLD on the mesh the prop follows (the captured / visible mesh). */
		bool bHasWeaponHand = false;
		FTransform WeaponHandWorld;
		/** 2026-11-11: the SUPPORT hand's visible-minus-sim offset (WORLD cm) on this step. The rig solves on the SIM mesh and the
		 *  visible mesh is retargeted from it with other arm proportions, so a sim hand placed on the foregrip shows ~13 cm off
		 *  (measured, rifle hip). The support goal is moved by minus this, so the VISIBLE hand lands on the foregrip. */
		bool bHasSupportRetargetDelta = false;
		FVector SupportVisibleMinusSimWorld = FVector::ZeroVector;
	};

	struct FClampNote
	{
		int32 Item = INDEX_NONE;
		double MovedCm = 0.0;
	};

	/** What the rig + aim offset read at one instant (doc 108 section 2's frozen pins, in their order). */
	struct FPose
	{
		FTransform HandGoal[2];
		float HandAlpha[2] = { 0.f, 0.f };
		/** EXACTLY GNumFingers: [L thumb .. L pinky, R thumb .. R pinky]. */
		TArray<float> Curls;
		float AimYawDeg = 0.f;
		float AimPitchDeg = 0.f;
		float AimAlpha = 0.f;
		/** EAimOffset of the stance that aims (0 when none does). */
		int32 AimOffsetIndex = 0;
		/** The upper-body section's weight (the layered blend's / the slot's): the traversal factor. */
		float LayerWeight = 0.f;
		TArray<FClampNote> Clamps;

		FPose() { Curls.Init(0.f, GNumFingers); }
	};

	/** THE driver: pure. Same (Track, T, In) -> bit-identical pose. */
	FPose Evaluate(const FTrack& Track, double T, const FFrameInput& In);

	// ---- montage cues (pure) ---------------------------------------------------------------------------------------------------------

	struct FClipInfo
	{
		FString Path;
		double Seconds = 0.0;
		bool bAdditive = false;
	};

	/** Play ClipPath (repeated to LengthSeconds) in UpperBodySlotName() at StartSeconds. bStopGroup: a non-additive action stops the slot
	 *  group's montages (the stance pose, cross-faded over its blend-in); stance poses and additive actions never stop anything. */
	struct FCue
	{
		int32 Item = INDEX_NONE;
		FString ClipPath;
		double StartSeconds = 0.0;
		double LengthSeconds = 0.0;
		double ClipSeconds = 0.0;
		double BlendInSeconds = GDefaultBlendSeconds;
		double BlendOutSeconds = GDefaultBlendSeconds;
		bool bStopGroup = false;
		bool bAdditive = false;
		FString What;
	};

	/** Clips: by item index - a stance's pose clip, an action's clip (items without an entry play no montage). Sorted by start, then item. */
	TArray<FCue> BuildCues(const FTrack& Track, const TMap<int32, FClipInfo>& Clips);
}
