// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// Manual Route editor, C++ service half (Blocking mode actor tab; doc 66 section 9A.3 / 9A.4, build plan C5 / C6 / D2).
//
// The lead's ruling (2026-10-12): "i do need a manual way of adding and tweaking these beats and stacks". Manual edits
// APPLY IMMEDIATELY - written straight to the take's route file, no proposal, no Accept - with normal Ctrl+Z / Ctrl+Y.
//
// This service is the PROJECTION + write path the Slate actor tab (TheatreEditor: STheatreBlockingActorTab) reads:
//   - the selected character's Route take as data (querylib.get_route_take, or the view an edit returns), merged with the
//     BA1 solve prediction (querylib.preview_route_take_solve: arrive times, per-beat status / offset / length);
//   - REAL-mark handles in the viewport (ATheatreGhostActor copies of the character, draggable) and the predicted path
//     line (ULineBatchComponent), exactly BA3b's technique (TheatreBlockingProposal.cpp);
//   - every edit: ONE call to animlib.apply_manual_route_edit (a thin wrapper that runs the existing animlib atomic with
//     save=True and returns the before/after BLOCK snapshots of the files it changed), ONE FCommandChange, restored through
//     animlib.restore_blocking_layers - the BA3 mechanism (Accept -> Ctrl+Z -> Ctrl+Y), verbatim.
//   - traversal marks (doc 89 lead ruling 2026-10-13): CheckTraversal / ComputeTraversalPin run TheatreRouteCrossing for the
//     tray's "Pass by" / "Arrive by" control against the obstacle's live bounds and the stage ground.
//     RE-PIN: a pin depends only on the obstacle mark O and the mark BEFORE it, P. A handle drag of a mark (or deleting one)
//     therefore re-pins at most two events - the moved mark's own and the next mark's - and sends the move + the re-pins as ONE
//     apply_manual_route_edit `steps` batch: one write, all-or-nothing, ONE undo step (one Ctrl+Z restores mark and pin).
//
// Every Python call made from this file goes through TheatreGenAnim::Edit::RunOutsideTransaction (doc 55 F-1/F-2).
// USD stays the source of truth: nothing here is held that the route file does not hold.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"

#include "TheatreRouteEdit.generated.h"

class ATheatreGhostActor;
class IInputProcessor;
class AActor;
class AUsdStageActor;
class FJsonObject;
class FJsonValue;
class UTheatreShots;
class ULineBatchComponent;
class UWorld;

/** One beat of a mark. Authored fields come from get_route_take / an edit's returned view; the preview fields are merged in
 *  from querylib.preview_route_take_solve and are ABSENT until it has run (and after an edit, until it re-runs). UE conventions. */
struct THEATRE_API FTheatreRouteBeatView
{
	FString Name;
	FString Kind;
	TOptional<double> DurationSeconds;
	bool bElastic = false;
	bool bUntilShotEnd = false;
	/** Doc 103: a turn that starts turning while the character arrives (first beat of a mark after START). */
	bool bOnArrival = false;
	/** 2026-11-11: a fall set to already down (lying on the ground at the shot's first frame; a lone START's only beat). */
	bool bAlreadyDown = false;
	TOptional<double> TurnDegrees;
	TOptional<FVector> FaceDirection;
	FString Target;
	FString PlaceRef;
	TOptional<int32> PlaceSlot;
	FString MomentRef;
	FString Provider;
	FString Variant;
	/** Non-empty = the planner will not bake this kind yet (lookAt until spike S4). */
	FString DisabledReason;
	/** Doc 95: the take view's "pair" for a paired beat (tie, catalogue clip, problems), verbatim; null = not paired. */
	TSharedPtr<FJsonObject> PairJson;

	// ---- preview (marks[].beats[] of the solve preview) ----
	/** modeled | partial | ignored. Empty = no preview has covered this beat. */
	FString Status;
	/** The preview's reason text for a partial / ignored beat, e.g. "duration unknown until baked". */
	FString StatusReason;
	/** Seconds from the mark's arrival to this beat's start, and its length. Set only when the preview reports them. */
	TOptional<double> OffsetSeconds;
	TOptional<double> PreviewDurationSeconds;
	/** Doc 95 "As built (beats after a get-up)": the beat plays after the victim's get-up (its start is a bake fact: OffsetSeconds unset),
	 *  and the preview's display-only "about" start (approx_offset_seconds; unset = unknown). */
	bool bPreviewAfterGetUp = false;
	TOptional<double> PreviewApproxOffsetSeconds;
	/** Doc 95: the solve preview's marks[].beats[].pair (role, derived attacker pose, hit times, status), verbatim; null = none. */
	TSharedPtr<FJsonObject> PreviewPairJson;
};

/** One leg event (vault / hurdle / mantle) on the leg INTO a mark (the route schema stores it on the destination mark). Authored
 *  fields only, from the take view's marks[].events[].
 *  Lead ruling 2026-10-13 (doc 89, AUTHORING CHANGE, storage option 1): a traversal is a MARK ON THE OBSTACLE - "Pass by: vault /
 *  hurdle" on a pass-through mark, "Arrive by: mantle" (a tall mantle is a climb) on a mark on top - stored as this event on the
 *  leg into that mark, ALWAYS pinned (cross_point = the mark's location, cross_direction = TheatreRouteCrossing's square-on
 *  direction). An unpinned event was written by the earlier "+ Event" menu; the tray shows it read-only ("re-pick to pin"). */
struct THEATRE_API FTheatreRouteEventView
{
	FString Name;
	FString Kind;
	FString ObstaclePath;
	FString Provider;
	FString Variant;
	/** cross_point + cross_direction are stored (UE world cm / UE horizontal direction). */
	bool bPinned = false;
	TOptional<FVector> CrossPoint;
	TOptional<FVector> CrossDirection;
};

/** What TheatreRouteCrossing says about a mark's traversal right now (the tray card's verdict; never stored). */
struct THEATRE_API FTheatreRouteTraversalCheck
{
	/** The crossing ran (an event with a known kind, an obstacle on the stage, a previous mark). False = Reason says why not. */
	bool bEvaluated = false;
	/** Rules 1-6 all passed with a playable clip. */
	bool bValid = false;
	/** TheatreRouteCrossing::Codes::*, or the tray's own CLIP / NOT_EVALUATED. Empty when valid. */
	FString Code;
	/** One plain sentence (the crossing's own). */
	FString Reason;
	/** What actually plays: vault | hurdle | mantle | climb; empty until the height is known. */
	FString ClassName;
	/** Set once rule 4 ran. */
	TOptional<double> HeightCm;
	/** The geometry rules (1-5) passed; Reason may still be a clip refusal. */
	bool bGeometryValid = false;
	/** Guideline breaches (lead 2026-10-13: obstacle sizes are "a guideline and not a rule") and other things worth knowing - plain
	 *  sentences from the crossing (FCrossingResult::Warnings) and the clip choice; shown in amber, never a refusal. */
	TArray<FString> Warnings;
};

/** One mark's slice of the solve preview's marks[].traversal (doc 89, lead rulings 2026-10-13 "DETECT AND SUGGEST" / "CLIMB IS AUTOMATIC").
 *  Absent (bPresent false) until the preview has run, and after a preview that failed. A suggestion is NOT carried across an edit (it
 *  would offer an already-accepted vault again); the rest is carried, marked stale, like the arrive times. */
struct THEATRE_API FTheatreRouteTraversalPreview
{
	bool bPresent = false;
	/** auto (the detector's climb / mantle, nothing stored) | stored (the leg event) | none. */
	FString Source;
	/** The event kind (vault | hurdle | mantle) and what plays (vault | hurdle | mantle | climb, empty until the height is known). */
	FString Kind;
	FString ClassName;
	FString ObstaclePath;
	/** Surface minus the nearest walkable point (the detector's, whenever it found both). */
	TOptional<double> RiseCm;
	/** The planner plays it. When false (and Source is not none) IgnoredReason says why, in one plain sentence. */
	bool bUsed = false;
	FString IgnoredCode;
	FString IgnoredReason;
	/** The detector would play a mantle / climb at this mark by itself: a stored event here is an override of it ("back to auto"). */
	bool bDetectedClimb = false;
	/** The detector's guideline notes (e.g. a climb over 275 cm). */
	TArray<FString> Warnings;
	/** A vault is available on the leg INTO this mark (the straight line is blocked by a vault-sized obstacle; the take walks around
	 *  until it is accepted). */
	bool bSuggested = false;
	FString SuggestionObstaclePath;
	/** What walking around costs over the straight line, cm (unset = not known). */
	TOptional<double> SuggestionDetourCm;

	// ---- doc 91: a jump / drop on the leg INTO this mark (marks[].traversal.jump; Kind "jump") ----
	/** The leg into this mark is a jump (planned or INVALID): the card of the mark BEFORE shows "Leave by: jump / drop". */
	bool bJump = false;
	/** "jump" | "drop" once planned; empty when the jump could not be planned (IgnoredCode / IgnoredReason say why). */
	FString JumpClass;
	TOptional<double> JumpGapCm;
	TOptional<double> JumpDropCm;
	TOptional<double> JumpApexCm;
	/** The feet every 1/24 s from the take-off, then the landing (the viewport draws it instead of the straight segment). */
	TArray<FVector> JumpArc;
	TOptional<FVector> JumpTakeOff;
	TOptional<FVector> JumpLanding;
	/** The jump's amber lines ("this gap needs a run ..."). */
	TArray<FString> JumpWarnings;
	/** The leg into this mark is a straight walk on a small top with no navmesh left. */
	bool bStraightOnTop = false;

	// ---- doc 94 S7: where this mark is ARRIVED at when the traversal into it (jump / drop / mantle / climb) lands on or past it ----
	/** The used traversal's landing IS this mark's arrival (marks[].traversal.jump.landing_is_arrival / .arrival.at_landing). */
	bool bLandingIsArrival = false;
	/** 2D distance from that landing to the authored mark, cm; past-the-mark along the traversal, cm (negative = short). Unset = not reported. */
	TOptional<double> LandingOffMarkCm;
	TOptional<double> LandingPastMarkCm;
	/** The amber card line ("lands 2.5 m past m008 - ..."; TheatreRouteLandingNote::Describe) for a STOP / GOAL mark carried far past by
	 *  its traversal. Empty = nothing to say. Preview-driven: set by the merge of a solve preview, never read from the route file. */
	FString LandingNote;
};

/**
 * "Arrive with" on one mark (doc 94; S4 fills it, the tray's pill / status line is S5). Authored half: the take view's marks[].sync
 * (querylib.get_route_take resolves the leader; an edit's returned view carries only the three stored fields, so the resolved names
 * are carried over from the previous view while the leader take is the same). Preview half: the solve preview's marks[].sync
 * (TheatreRouteSyncPreview::OutcomeToJson), absent until it ran; carried across an edit marked stale with the rest of the preview.
 */
struct THEATRE_API FTheatreRouteSyncView
{
	/** The mark has an "Arrive with". Everything below is meaningless when false. */
	bool bSet = false;
	/** The leader prim's name (what the tray shows, e.g. "Manny1"), its named take, that take's mark spec name, the offset (+ = after). */
	FString LeaderCharacter;
	FString LeaderTakePath;
	FString LeaderTakeId;
	FString LeaderMark;
	double OffsetSeconds = 0.0;
	/** The sync's SYNC_* problems from get_route_take, as plain sentences (validity, doc 94 4.2). */
	TArray<FString> Problems;

	// ---- preview ----
	/** A solve preview has reported this mark's sync. */
	bool bHasPreview = false;
	/** met | late | early | refused | not_playing | broken. */
	FString Status;
	/** met | late | early of the re-time itself (kept under not_playing); empty when it was skipped. */
	FString RetimeStatus;
	/** The card's status line, one sentence ("keeps up with Manny1: arrives 3.20 s", "0.40 s late at m005 even at a sprint", ...). */
	FString Message;
	/** Leader arrival + offset, seconds from the shot's first frame; unset without a leader number. */
	TOptional<double> TargetSeconds;
	/** recorded | plan; empty without a leader number ("predicted from Manny1's recording" / "... plan (not recorded yet)"). */
	FString Basis;
	/** > 0 only for an amber shortfall over one frame. */
	double LateSeconds = 0.0;
	double EarlySeconds = 0.0;

	// ---- doc 129 "Loosen a group": the preview's loose_* fields (present only on a loosened follower; absent = not loose) ----
	/** The solve preview reported at least one loose_* field for this mark's sync. */
	bool bLoose = false;
	/** The follower's own natural arrival and the allowance the loose rule gave it, seconds (unset = not reported). */
	TOptional<double> LooseNaturalSeconds;
	TOptional<double> LooseAllowanceSeconds;
	/** The allowance was clamped to the cap (the card says "(loose, capped at 0.80 s)"). */
	bool bLooseCapped = false;
	TOptional<double> LooseCapSeconds;
};

/** On a LEADER's mark: one other take's mark that arrives with it (get_route_take marks[].followed_by) - "Manny2 arrives with this mark". */
struct THEATRE_API FTheatreRouteFollowerView
{
	FString Character;
	FString TakePath;
	FString DisplayName;
	FString FollowerMark;
};

/** One leg-event kind of the direction registry (querylib.list_direction_kinds "events"), for the tray's Pass by / Arrive by menu. */
struct THEATRE_API FTheatreRouteEventKind
{
	FString Kind;
	/** The registry allows authoring it. False = DisabledReason says why. */
	bool bAvailable = true;
	FString DisabledReason;
	/** The Route character bake can play it today. False = BakeNote says why; the event is still stored ("won't bake yet"). */
	bool bBakeable = false;
	FString BakeNote;
};

struct THEATRE_API FTheatreRouteMarkView
{
	FString Name;
	int32 Index = 0;
	/** START | PASS | STOP | GOAL | GOAL_PASS (derived by Python). */
	FString Kind;
	bool bHasLocation = false;
	FVector Location = FVector::ZeroVector;

	// Leg INTO this mark (none applies to START). Empty / unset = unauthored.
	FString Gait;
	TOptional<double> TravelSeconds;
	FString LegPath;
	FString EndBehavior;
	TOptional<double> HoldSeconds;
	FString PlaceRef;
	/** Doc 103, START of a character take only: the PRE-SHOT START (shot seconds START is left at, < 0). Unset = leaves at frame 1. */
	TOptional<double> StartSeconds;

	// ---- prop / camera fields (doc 93 K7; empty / unset = unauthored) ----
	/** none | easeIn | easeOut | easeInOut (the leg INTO this mark). */
	FString Ease;
	/** Props: faceTravel | fixed (the leg INTO this mark; unauthored = fixed). */
	FString Orient;
	/** Props, 2026-11-17: (yaw, pitch, roll) degrees on top of how it faces on the leg into this mark (X = yaw, Y = pitch,
	 *  Z = roll; + = turn right, nose up, right side down). Unset = no offset. */
	TOptional<FVector> FaceOffsetDeg;
	/** ground | free (prop / camera default free). */
	FString HeightMode;
	/** Cameras: point | target | direction; empty = the mark holds the aim keyed at an earlier mark. */
	FString AimMode;
	TOptional<FVector> AimPoint;
	FString AimTarget;
	FString AimJoint;
	/** UE unit forward of a 'direction' aim, with its yaw / pitch (degrees, UE convention) for the card. */
	TOptional<FVector> AimDirection;
	TOptional<double> AimYawDegrees;
	TOptional<double> AimPitchDegrees;
	/** Preview (querylib.preview_route_kinematic): the prop's / camera's forward at its arrival here. Unset until it ran. */
	TOptional<FVector> PreviewForward;
	/** Doc 100 G5, Follow ground: the preview's `ground.marks[].ground_z` - where the prop's origin sits on the terrain at this mark
	 *  (UE cm). The mark's stored Z is ignored on a ground mark, so its ring is drawn here. Unset = not a ground take / no preview. */
	TOptional<double> PreviewGroundZ;

	/** Doc 129 (get_route_take marks[].depart_delay_seconds, only when stored): START / STOP only - "leaves +x.xx s". Unset = none. */
	TOptional<double> DepartDelaySeconds;

	int32 NumEvents = 0;
	/** The leg INTO this mark's events, in order along the leg (NumEvents == Events.Num()). The tray authors at most ONE (the mark's
	 *  traversal); more than one can only come from the earlier "+ Event" menu or outside the tray. */
	TArray<FTheatreRouteEventView> Events;

	TArray<FTheatreRouteBeatView> Beats;

	/** Doc 94: this mark's "Arrive with" (authored + its preview status). */
	FTheatreRouteSyncView Sync;
	/** Doc 94: other takes' marks that arrive with THIS mark (the leader-side note). */
	TArray<FTheatreRouteFollowerView> FollowedBy;

	// ---- preview ----
	TOptional<double> ArriveSeconds;
	TOptional<double> LeaveSeconds;
	TArray<FString> ArriveCaveats;
	/** Preview's leg into this mark: resolved gait and travel seconds, and where the number came from. */
	FString LegResolvedGait;
	/** Route-baker/11: the leg is auto and kept the gait it arrived with over a PASS mark (LegResolvedGait is that carried gait) -
	 *  the card says "auto (carries <gait>)". */
	bool bLegGaitCarried = false;
	TOptional<double> LegSeconds;
	FString LegSource;
	bool bLegInfeasible = false;
	/** The detector's verdict for the leg into this mark: an automatic climb / mantle, a stored override, a vault suggestion. */
	FTheatreRouteTraversalPreview Traversal;
};

/** Doc 99 H6: a PROP take's hold (rt.take_view `holds[]`, `_route_holds.hold_view`): who carries the prop, at which joint, and
 *  the grip in the joint's UE bone basis (X forward, Y right, Z up). Never a matrix or a quaternion. */
struct THEATRE_API FTheatreRouteHoldView
{
	FString Name;
	/** The holder's prim path, and its leaf name. */
	FString Holder;
	FString HolderName;
	/** The joint's leaf name (unauthored reads hand_r). */
	FString Joint;
	/** Where the prop's pivot sits from the joint, UE cm in the bone basis. Unset = the holder does not resolve (no unit). */
	TOptional<FVector> GripLocation;
	/** Where the prop's own UE +X / +Y / +Z point, seen from the bone. */
	FVector GripForward = FVector::ForwardVector;
	FVector GripRight = FVector::RightVector;
	FVector GripUp = FVector::UpVector;
	bool bGripIsIdentity = true;
	/** 2026-11-10 Weapon pill: this hold's own choice (rifle | pistol | shotgun | none; empty = unset, the prop's tag decides), the
	 *  prop's own tag (empty = none), and what the bake uses (empty = not a weapon). */
	FString Weapon;
	FString WeaponFromProp;
	FString WeaponResolved;
	/** HOLD_* problems, their plain sentences. */
	TArray<FString> Problems;
};

/** Doc 101: a PROP take's convoy follow (rt.take_view `follows[]`, `_route_follows.follow_view`): the leader prop it drives behind for
 *  the whole shot, how far behind (spacing OR delay) and the sideways offset. UE terms. */
struct THEATRE_API FTheatreRoutePropFollowView
{
	FString Name;
	/** The leader PROP's prim path, and its leaf name. */
	FString Leader;
	FString LeaderName;
	/** "spacing" | "delay". */
	FString Mode;
	/** Set for Mode spacing: cm behind along the leader's path. */
	TOptional<double> SpacingCm;
	/** Set for Mode delay: seconds behind the leader on its path. */
	TOptional<double> DelaySeconds;
	/** + = right of the direction of travel, UE cm (0 = on the path). */
	double LateralCm = 0.0;
	/** FOLLOW_* problems against the stage (leader missing / not a prop / itself), their plain sentences. FOLLOW_WITH_MARKS is the
	 *  take's InvalidReason instead. */
	TArray<FString> Problems;
};

/** Doc 102: a CAMERA take's follow (get_route_take / set_route_camera_follow `follow`, `_route_camfollow.view`): the vehicle it rides
 *  with and where, in the vehicle's UE frame. Never a matrix or a quaternion. */
struct THEATRE_API FTheatreRouteCameraFollowView
{
	bool bSet = false;
	/** The vehicle's prim path (the START mark's aim target). */
	FString Vehicle;
	/** Where the camera sits: X = forward, Y = right, Z = up, cm in the vehicle's frame. */
	FVector Offset = FVector::ZeroVector;
	/** The point it looks at, same frame (zero = the vehicle's pivot). */
	FVector AimOffset = FVector::ZeroVector;
	double LagSeconds = 0.0;
	/** "yaw" (heading only, the default) | "full" (rides pitch and roll too). */
	FString Frame;
};

/** Doc 108: one upper-body item of a CHARACTER take (rt.take_view `upper[]`, `_route_upper.item_view`): a weapon stance, a weapon
 *  action or a hand gesture, timed from a mark. UE terms. */
struct THEATRE_API FTheatreRouteUpperItemView
{
	FString Name;
	/** "stance" | "action" | "gesture". */
	FString Kind;
	/** Empty = timed from the shot's first frame. */
	FString AnchorMark;
	/** "arrive" | "depart" (empty when AnchorMark is empty). */
	FString Anchor;
	double OffsetSeconds = 0.0;
	/** Unset = a stance runs to the next stance / the shot end; an action lasts its clip. */
	TOptional<double> DurationSeconds;
	FString Stance;
	/** A prim path or "point:x,y,z"; empty = straight ahead. */
	FString AimTarget;
	FString Clip;
	bool bLoop = false;
	FString Gesture;
	FString Hand;
	/** UPPER_* problems for this item (get_route_take `problems` with `item`), plain sentences; bAmber = only amber ones. */
	TArray<FString> Problems;
	bool bProblemsAmberOnly = true;
};

/** 2026-11-19: get_route_take `arms` (`_route_upper.arms_view`) - what a CHARACTER holds as a weapon and what it can play. */
struct THEATRE_API FTheatreRouteArmsView
{
	/** rifle | pistol | shotgun; empty = no weapon in a hand. */
	FString Weapon;
	FString Prop;
	/** "left" | "right". */
	FString Hand;
	/** Props held in a hand, weapon or not. */
	TArray<FString> InHand;
	TArray<FString> Stances;
	/** Action names the catalogue lists for Weapon (beat_clips.json upper.<weapon>). */
	TArray<FString> Actions;
};

/** Doc 129 "Loosen a group" (get_route_take top-level `loose`, ABSENT when the take carries none): the take's stored looseness. */
struct THEATRE_API FTheatreRouteLooseView
{
	/** The take reported a `loose` block. False = no pace, no delays. */
	bool bSet = false;
	/** Percent faster (+) / slower (-) than natural (theatre:route:loose:pacePercent; gait speeds x (1 + pace / 100)); unset = no pace stored. */
	TOptional<double> PacePercent;
	/** Mark spec name -> seconds the character leaves AFTER the group's clock (START / STOP marks only). */
	TMap<FString, double> DepartDelays;
	/** The most the loose rule will ever add to a follower, seconds (0 = not reported). */
	double CapSeconds = 0.0;

	bool HasValues() const { return bSet && (PacePercent.IsSet() || DepartDelays.Num() > 0); }
};

struct THEATRE_API FTheatreRouteTakeView
{
	bool bValid = false;
	FString TakePath;
	FString DisplayName;
	FString PrimPath;
	FString Body;
	TArray<FTheatreRouteMarkView> Marks;
	/** The take breaks an ordering / posture rule (theatre_py `invalid_reason`; lead 2026-10-13 "validity, not edit blocks"): the
	 *  edit that made it was accepted, the take is state INVALID and will not bake until fixed. Empty = no rule broken. */
	FString InvalidReason;
	/** Doc 99 H6: a prop take's hold (v1: at most one). Empty for every other take. */
	TArray<FTheatreRouteHoldView> Holds;
	/** Doc 101: a prop take's convoy follow (v1: at most one). Empty for every other take. */
	TArray<FTheatreRoutePropFollowView> Follows;
	/** Doc 108: a character take's upper-body items (every route atomic returns them). */
	TArray<FTheatreRouteUpperItemView> Upper;
	/** 2026-11-19: get_route_take only (bArmsReported); an edit's view carries the previous Arms and item problems over. */
	FTheatreRouteArmsView Arms;
	bool bArmsReported = false;
	/** Doc 102: a camera take's follow. Only get_route_take and the follow atomics report it (bCameraFollowReported); another atomic's
	 *  returned view carries it over from the previous view (ApplyTakeView). */
	FTheatreRouteCameraFollowView CameraFollow;
	bool bCameraFollowReported = false;
	/** 2026-11-04: a CAMERA take's ground clearance in force (rt.take_view `clearance_cm`, every route atomic returns it): cm kept above
	 *  the env ground, 50 when unauthored, 0 = off. Unset on any other body. */
	TOptional<double> CameraClearanceCm;
	/** 2026-11-04: a PROP take's "bank into turns" (rt.take_view `bank`): Strength 0 = off (1 = physical), BankMaxDeg = the lean limit. */
	double BankStrength = 0.0;
	double BankMaxDeg = 45.0;
	/** The take's serial counter (get_route_take "next_serial"): the next mark / beat / event is named from it (m%03d), so a batch can
	 *  refer to a mark it adds. 0 = not reported. */
	int32 NextSerial = 0;
	/** Doc 94: the view this was parsed from carried the resolved "Arrive with" (get_route_take). An edit's returned view does not:
	 *  the leader names and FollowedBy are then carried over from the previous view (RteCarrySyncAuthored). */
	bool bSyncResolved = false;
	/** Doc 129: the take's stored looseness (every route atomic's returned view carries it like clearance_cm; absent = none). */
	FTheatreRouteLooseView Loose;

	// ---- preview ----
	/** True while the merged prediction predates the last edit (it is re-run after the debounce). */
	bool bPreviewStale = false;
	bool bHasPreview = false;
	bool bPreviewOk = false;
	/** Why there is no prediction: a skipped body, < 2 marks, or the solve's failed_stage + message. */
	FString PreviewMessage;
	double PredictedTotalSeconds = 0.0;
	TArray<FVector> Polyline;
	/** 2026-11-04: a prop / camera preview's amber lines (querylib.preview_route_kinematic `clearance.summary` / `.skipped`,
	 *  `bank.summary`), e.g. "Kept 50 cm above the ground over 1040-1092 (max lift 84 cm)". Empty = nothing to say. */
	TArray<FString> KinematicNotes;

	const FTheatreRouteMarkView* FindMark(const FString& MarkName) const
	{
		return Marks.FindByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	}
};

/** One atomic of a multi-step manual edit (apply_manual_route_edit `steps`). */
struct THEATRE_API FTheatreRouteEditStep
{
	FString Cmd;
	TSharedPtr<FJsonObject> Kwargs;
};

/** One Route take of the observed prim, for the take selector. */
struct THEATRE_API FTheatreRouteTakeChoice
{
	FString TakePath;
	FString Label;
	FString State;
	bool bCharacter = false;
	/** State INVALID from a rule (readable, editable): Reason is the rule's plain sentence. */
	bool bReadableInvalid = false;
	FString Reason;
};

/**
 * Which Route take a prim's tray tab, bar row, Play and Record target (doc 92). Pure, so it is tested
 * (Theatre.Route.Buttons.ChoiceStableAcrossPreview).
 */
namespace TheatreRouteChoice
{
	/** One Route take of the prim, as the projection reads it. */
	struct FCandidate
	{
		FString TakePath;
		/** UTheatreRouteTake::IsActiveDerived - Python's is_active, read from the composed leaf. */
		bool bActive = false;
		bool bHard = false;
		/** The take has no bake record (UTheatreRouteTake::HasBakeRecordSummary false): never recorded. */
		bool bUnrecorded = false;
		/** UTheatreRouteTake::GetAuthoredOrder: larger = created later; INDEX_NONE = not reported. */
		int32 AuthoredOrder = INDEX_NONE;
	};

	/**
	 * Remembered while it still exists; else the active readable take; else the NEWEST readable unrecorded take (largest AuthoredOrder;
	 * ties and unreported orders keep the list order); else the first readable; else the first; else empty.
	 * The newest-unrecorded step - agreed by the lead 2026-10-25: "agree on newest unrecorded take wins, go". ActivateTake refuses a NEVER_BAKED take, so a
	 * character with two unrecorded takes has no active one and the old "first readable" fallback picked by take path (a random uuid) - a
	 * stray earlier take won over the one just made. "Newest" = the route file's authoring order (MY call: the only creation signal a
	 * take carries, see UTheatreRouteTake::GetAuthoredOrder). Mirrored by theatre_py querylib/list_blocking_cast.default_take.
	 */
	THEATRE_API FString Pick(const TArray<FCandidate>& Takes, const FString* Remembered);

	/**
	 * Pick, then PIN the answer in Pins[Prim] (nothing is pinned for an empty answer). Once pinned, only the pinned take vanishing or
	 * the user selecting another (the caller writing Pins) changes the choice. Why pin: a Play preview payloads the character from the
	 * session layer, so Python reads the RECORDED take as not active while the preview shows - without the pin the fallback would
	 * move to another take mid-session, and the rows, Play and Record would silently target a take the user never chose.
	 */
	THEATRE_API FString ResolvePinned(TMap<FString, FString>& Pins, const FString& Prim, const TArray<FCandidate>& Takes);

	/**
	 * Review fix 3 - THE CHOICE the tray, the bar's rows, Play and Record share, with NO side effect: a take PINNED for Prim (pinned
	 * when Play / Record starts) wins only while it still exists AND HasShownPreview(it) - a kept / shown preview, the one window in
	 * which Python reads the recorded take as not active; otherwise the tray's normal rule, Pick(Takes, UserPicks[Prim]) (the user's
	 * tray pick while it exists, else the active readable take, ...). So with no preview shown the choice follows an activation.
	 */
	THEATRE_API FString ResolveChoice(const TMap<FString, FString>& UserPicks, const TMap<FString, FString>& PreviewPins, const FString& Prim,
		const TArray<FCandidate>& Takes, TFunctionRef<bool(const FString& TakePath)> HasShownPreview);
}

/**
 * Owns the editor-side projection and the write path of the SELECTED character's Route take. Game thread only. Observing is
 * a stack keyed by prim: the actor tab of the Blocking tray begins observing its prim while it exists; handles and the path
 * line exist only while observed, and nothing is read from Python until a tab observes.
 */
UCLASS()
class THEATRE_API UTheatreRouteEditService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreRouteEditService* Get();

	/** The view's STRUCTURE changed (take selected / edited / reloaded, selection, refusal, busy): rebuild the tab. */
	FSimpleMulticastDelegate OnViewChanged;
	/** Only the preview-derived fields changed (arrive times, beat offsets): the tab's bound texts re-read; no rebuild. */
	FSimpleMulticastDelegate OnPreviewChanged;

	// ---- observing ----
	void BeginObserving(const FString& PrimPath);
	void EndObserving(const FString& PrimPath);
	/** The prim whose take the view shows (the most recent observer). Empty = nothing observed. */
	const FString& GetObservedPrim() const { return ObservedPrim; }

	// ---- read ----
	/** The shot's projected Route takes for the observed prim (TheatreRoute::RefreshProjection's holder). */
	TArray<FTheatreRouteTakeChoice> GetTakeChoices() const;
	const FString& GetSelectedTakePath() const { return SelectedTakePath; }
	void SelectTake(const FString& TakePath);
	/**
	 * The Route take the take selector shows (or would show) for ANY prim of Shot, observed or not (doc 92: one bar row and one
	 * Play take per cast member): the tray's last selection for the prim while it still exists, else its active readable take,
	 * else its first readable take, else its first take. Empty = the prim has no Route take. Reads the projection only; changes nothing
	 * (review fix 3: called per paint). A take pinned by PinTakeForPreview wins only while its preview is kept / shown
	 * (TheatreRouteChoice::ResolveChoice), so a Play preview never moves the choice and an activation without one is followed.
	 */
	FString GetChosenTakeForPrim(const UTheatreShots* Shot, const FString& PrimPath) const;
	/** Review fix 3: Play / Record is starting for TakePath, the take chosen for PrimPath - hold that choice while its preview is shown. */
	void PinTakeForPreview(const FString& PrimPath, const FString& TakePath);

	const FTheatreRouteTakeView& GetView() const { return View; }
	const FString& GetSelectedMark() const { return SelectedMark; }
	/**
	 * The tray picked a mark (its card). With bSelectHandle, the mark's handle (its character ghost) also becomes the editor
	 * selection with the MOVE gizmo, ready to drag - and is re-selected when the same card is clicked again after the selection
	 * moved elsewhere. A handle that does not exist yet (the edit that adds it is still landing) is selected when SyncHandles spawns
	 * it. The other direction (clicking a handle selects its card) is PollSelection's. bSelectHandle false = the card only (the
	 * tray passes false while a Blocking viewport pick is armed: an editor selection change would be read as the pick's click).
	 */
	void SelectMark(const FString& MarkName, bool bSelectHandle = true);

	// ---- click-to-place marks (GenAnim's "Add Marks", lead 2026-10-23) ----
	/**
	 * Arm / disarm click-to-place: armed, every left click over the 3D view (not over UI) adds ONE mark at the end of the selected
	 * take where the click lands on the stage ground (PlaceMarkAt). Stays armed until SetMarkPlacementArmed(false): Esc (consumed by
	 * the placement input itself), the tray's Add Marks button again, a Blocking viewport pick being armed, or the observed prim /
	 * selected take / shot changing. Arming needs a readable character take; arming is never refused for the edit lock - each click
	 * is refused there instead, like any other edit.
	 */
	void SetMarkPlacementArmed(bool bArmed);
	bool IsMarkPlacementArmed() const { return bMarkPlacementArmed; }
	/**
	 * One placement click. WorldHitUE = where the view ray met the scene (TheatreViewportClick::ResolveWorldLocation). The mark goes
	 * on the stage ground straight under that point - the same TheatreGround stage-ground trace the traversal checks use - so a
	 * click on a box top makes a mark ON the box (and the automatic climb rules apply) and a click on a character lands at its feet.
	 * ONE animlib.add_route_mark through SubmitEdit = ONE undo step; refused there while a bake / Play / Record holds the lock.
	 */
	void PlaceMarkAt(const FVector& WorldHitUE);

	/** The last edit's refusal / failure message (verbatim from Python, traceback stripped). Empty = none. Cleared by the next edit. */
	const FString& GetLastRefusal() const { return LastRefusal; }
	void ClearRefusal();
	/** Show a message the UI itself found (an unparsable number in a field) the way a Python refusal is shown. Nothing is written. */
	void ReportInputError(const FString& Message);
	/** An edit / restore / read is queued or running. */
	bool IsBusy() const { return NumInFlight > 0; }
	/** A manual edit landed while a Blocking agent proposal was open on this shot: it may now be refused at Accept. */
	bool ProposalMayBeRefused() const { return bProposalMayBeRefused; }

	/**
	 * The leg-event kinds of the direction registry, read at run time (querylib.list_direction_kinds) once per observing session
	 * - when a tab first observes after none did. Empty until read; see AreEventKindsLoaded / GetEventKindsError.
	 */
	const TArray<FTheatreRouteEventKind>& GetEventKinds() const { return EventKinds; }
	bool AreEventKindsLoaded() const { return bEventKindsLoaded; }
	/** Why the kinds could not be read (verbatim Python message). Empty = no failure. */
	const FString& GetEventKindsError() const { return EventKindsError; }

	/** The prim exists (and is active) on the current shot's stage. A cheap wrapper lookup; safe to call from a bound lambda. */
	bool IsPrimOnStage(const FString& PrimPath) const;

	// ---- traversal marks (Pass by / Arrive by; doc 89 lead ruling 2026-10-13) ----
	/**
	 * Run TheatreRouteCrossing for the single traversal event of MarkName as the view holds it (marks, stored pin), against the
	 * obstacle's CURRENT bounds on the stage and the stage ground, then the traversal clip choice (TheatreBeatClips) and, when a
	 * clip is chosen, the take-off / landing placement. Game thread; a few line traces + one clip-list read (+ a clip asset load
	 * once a clip is listed). Not cached: the obstacle can move without the route file changing.
	 */
	FTheatreRouteTraversalCheck CheckTraversal(const FString& MarkName) const;

	/**
	 * The pin to store for a traversal of Kind over ObstaclePath at MarkName, from the view's marks: OutPoint = the mark's location,
	 * OutDirection = the crossing's square-on direction INTO the obstacle. When the crossing fails before it can say which face the
	 * approach enters (rules 1-3), OutDirection = the horizontal approach direction (previous mark -> this mark) and OutCheck says
	 * why; the crossing then reads that pin as INVALID (PIN_STALE or the earlier rule) until the marks are fixed and the option is
	 * chosen again - never silently right. False (+ OutError) only when no pin can be formed at all (no previous mark, the two marks
	 * in the same place, no location).
	 */
	bool ComputeTraversalPin(const FString& MarkName, const FString& Kind, const FString& ObstaclePath, FVector& OutPoint,
		FVector& OutDirection, FTheatreRouteTraversalCheck& OutCheck, FString& OutError) const;

	/**
	 * False (+ OutWhyNot, a plain sentence naming the prim) when ObstaclePath is GROUND / BUILDING scale - not something a character
	 * vaults or climbs onto: its top is not above the stage ground in front of it (toward the mark before MarkName), or the SMALLER
	 * of its two horizontal sides is longer than a character could cross (constants in the .cpp: RteMinObstacleRiseCm,
	 * RteMaxObstacleFootprintCm). True when it is an obstacle, and also when its bounds cannot be measured at all (the crossing
	 * check reports that itself). Both the auto-find and the click pick refuse through this. Game thread; a few line traces.
	 */
	bool CheckObstacleScale(const FString& MarkName, const FString& ObstaclePath, FString& OutWhyNot) const;

	/**
	 * The obstacle MarkName stands on, found without a click (Pass by / Arrive by): stage-ground hits of a trace straight down from
	 * just above the mark, then of a short horizontal probe along the legs through the mark (knee height), nearest first; each hit's
	 * prim resolved by ResolveObstacle (the click pick's own rule - prop -> slot prim, environment -> the piece; empty = not an
	 * obstacle) and kept only if CheckObstacleScale passes with measurable bounds. True + OutObstaclePath + OutHow (which probe, what
	 * was hit) for the first that qualifies; OutRejected: "<prim>: <why>" for every resolved prim refused on the way. Logs the result.
	 */
	bool FindObstacleAtMark(const FString& MarkName, const TFunctionRef<FString(const FString& /*AnyPrimPath*/)>& ResolveObstacle,
		FString& OutObstaclePath, FString& OutHow, TArray<FString>& OutRejected) const;

	/**
	 * Accept the preview's vault suggestion for the leg INTO MarkName as Kind (vault | hurdle), ONE undo step. The crossing needs a mark
	 * ON the obstacle (TheatreRouteCrossing rule 2) and the suggestion's two marks are both off it, so the edit is one
	 * apply_manual_route_edit `steps` batch: add a pass-through mark on the obstacle (the midpoint of where the straight leg crosses its
	 * footprint, at its top), order it before MarkName, store the traversal on it pinned with ComputeTraversalPin's pair, and re-pin
	 * MarkName's own pinned traversal if it has one (its previous mark changed). Nothing is written without a suggestion in the view;
	 * a refusal is shown the way a Python refusal is.
	 */
	void SubmitSuggestedTraversal(const FString& MarkName, const FString& Kind);

	// ---- write: ONE animlib atomic, applied now, ONE undo step ----
	/**
	 * Run Cmd (one of the animlib route atomics, e.g. "animlib.set_route_mark") with Kwargs (its arguments minus stage_path /
	 * shot / save; take_path is filled with the selected take when absent). Returns immediately; the edit runs through the
	 * open-transaction gate. Refused while a bake runs. Label names the undo step.
	 */
	void SubmitEdit(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label);
	/** Several atomics as ONE edit (apply_manual_route_edit `steps`: one capture, all-or-nothing, ONE undo step). One step is sent
	 *  exactly as SubmitEdit always sent it (cmd / kwargs). take_path is filled per step when absent
	 *  - except animlib.apply_route_row_sync, which has no take_path parameter (doc 94 s16 point 5). */
	void SubmitSteps(const TArray<FTheatreRouteEditStep>& Steps, const FText& Label);
	/** Delete a mark and, in the same edit, re-pin the traversal of the mark after it (its previous mark changes). */
	void SubmitRemoveMark(const FString& MarkName, const FText& Label);
	/**
	 * Doc 100 G5, the prop tab's "Follow ground" toggle (and its console twin Theatre.Route.FollowGround): ONE edit (one Ctrl+Z) of
	 * set_route_mark per mark that is not already right - height_mode 'ground' on every mark (bOn), or cleared (back to the default,
	 * free) on every ground mark. TheatreRoutePropTray::FollowGroundWrites decides which. Nothing is sent when nothing changes. False
	 * (+ a refusal shown) when the selected take is not a prop take.
	 */
	bool SubmitFollowGround(bool bOn);

	// ---- Follows (doc 101 prop convoy, doc 102 follow camera): the tray's Follows pills and their console twins
	// (Theatre.Blocking.Follow.* / Theatre.Blocking.CamFollow.*) run these. Each is ONE edit, applied now, ONE Ctrl+Z; a refusal is shown
	// the way any Python refusal is. TakePath empty = the tray's selected take. ----
	/**
	 * animlib.set_route_follow: TakePath's prop follows Leader (the leader prop's prim path). Give at most one of SpacingCm / DelaySeconds;
	 * neither = keep the current gap, except a take that does not follow yet (the selected take's view says so) gets
	 * TheatreRoutePropTray::GDefaultFollowSpacingCm. LateralCm unset = keep (0 clears).
	 */
	void SubmitPropFollow(const FString& TakePath, const FString& Leader, TOptional<double> SpacingCm, TOptional<double> DelaySeconds,
		TOptional<double> LateralCm, const FText& Label);
	/** animlib.remove_route_follow: the prop no longer follows. */
	void SubmitRemovePropFollow(const FString& TakePath, const FText& Label);
	/**
	 * animlib.set_route_camera_follow: TakePath's camera follows Vehicle. The offset is never sent (Python keeps the stored one; a new
	 * follow starts 800 cm behind, 250 cm up - set it with Capture offset). LagSeconds / bPitchRoll unset = the current values when
	 * TakePath is the tray's take and it follows already, else the defaults (rigid, heading only). The aim offset is kept the same way
	 * (else the vehicle's pivot).
	 */
	void SubmitCameraFollow(const FString& TakePath, const FString& Vehicle, TOptional<double> LagSeconds, TOptional<bool> bPitchRoll,
		const FText& Label);
	/** set_route_camera_follow clear=True: the camera stops following (its START keeps aiming at the vehicle). */
	void SubmitClearCameraFollow(const FString& TakePath, const FText& Label);
	/**
	 * animlib.capture_route_camera_follow_offset at the time the viewport shows (the shot's stage actor): the offset becomes wherever
	 * the camera stands now, relative to the vehicle's RECORDING at that frame. Vehicle empty = the one it follows already. False (+ a
	 * message) when no stage is loaded.
	 */
	bool SubmitCaptureCameraFollowOffset(const FString& TakePath, const FString& Vehicle, const FText& Label);

	// ---- 2026-11-04: the camera tab's "Ground clearance" pill and the prop tab's "Bank into turns" toggle (console twins
	// Theatre.Blocking.CamClearance / Theatre.Blocking.Bank). ONE edit each, applied now, ONE Ctrl+Z. TakePath empty = the tray's take. ----
	/** animlib.set_route_camera_clearance: keep the camera ClearanceCm above the ground (0 = off; 50 = the default). */
	void SubmitCameraClearance(const FString& TakePath, double ClearanceCm, const FText& Label);
	/** animlib.set_route_bank: the prop leans into its turns at Strength (0 = off, 1 = physical); the lean limit is kept. */
	void SubmitPropBank(const FString& TakePath, double Strength, const FText& Label);
	/**
	 * 2026-11-17, the prop card's "offset" field (console twin Theatre.Blocking.FaceOffset): set_route_mark face_offset on MarkName =
	 * (yaw, pitch, roll) degrees layered on how the prop faces on the leg into that mark (all zero clears it). ONE edit, ONE Ctrl+Z.
	 * TakePath empty = the tray's take.
	 */
	void SubmitPropFaceOffset(const FString& TakePath, const FString& MarkName, const FVector& YawPitchRollDeg, const FText& Label);

	/** Re-read the selected take (one get_route_take) and schedule the path preview. */
	void RequestReload();

	// ---- seams for the group service (doc 94 15.9 R1: UTheatreRouteGroupService, slice 4; S-A / S-B / S-C) ----
	/** S-A: PlaceMarkAt's ground drop: the stage ground straight under WorldPointUE (the traversal checks' TheatreGround trace), probing
	 *  from ProbeUpCm above the point (unset = the placement click's own RtePlaceProbeUpCm) down to RtePlaceProbeDownCm below it. Unset =
	 *  no stage ground there. Game thread. */
	static TOptional<FVector> DropToStageGround(UWorld* World, const FVector& WorldPointUE, TOptional<double> ProbeUpCm = TOptional<double>());
	/** S-B: the drag re-pin as a function of ANY take view (the member AppendRepinSteps is this over the observed view): set_route_event
	 *  steps re-pinning, against After, the single pinned traversal of each named mark whose stored pin no longer matches. TakePath
	 *  non-empty = written into each step (a multi-take batch must never fall back to the tray's take). */
	static void AppendRepinStepsForView(const AUsdStageActor* StageActor, const FTheatreRouteTakeView& After, const TArray<FString>& MarkNames,
		const FString& TakePath, TArray<FTheatreRouteEditStep>& InOutSteps);
	/** S-C (doc 94 15.9 R2, one handle owner at a time): suppressed, this service draws no mark handles (the path line and discs stay).
	 *  The group service calls it with true in group mode (it draws the members' handles itself).
	 *  2026-11-24 (lead on a fresh sc_02 sh001: "i can't seem to move marks after placing them; the proxy meshes aren't displayed"): suppression
	 *  applies ONLY to the prims the group service draws handles for (OwnedPrims = the selected members). A tab outside the group (a
	 *  camera, a character not ticked) keeps its own ghosts - before, a remembered pair restored on Enter left every other take with no
	 *  draggable marks and no reason shown. */
	void SetHandlesSuppressed(bool bSuppressed, const TArray<FString>& OwnedPrims = TArray<FString>());
	bool AreHandlesSuppressed() const { return bHandlesSuppressed; }
	/** The take-view parser every reader shares (get_route_take, or a route atomic's return value). False = not a take view. */
	static bool ParseTakeView(const TSharedPtr<FJsonObject>& Root, FTheatreRouteTakeView& Out);
	/** Doc 94 section 17d (the group service's per-member previews): the solve-preview merge the tray uses, over ANY take view - a
	 *  querylib.preview_route_take_solve result into InOut's preview fields (arrive / leave, legs, traversals, beats, "Arrive with"
	 *  status). The member MergePreview is this over the observed view. */
	static void MergeSolvePreview(const TSharedPtr<FJsonObject>& Root, FTheatreRouteTakeView& InOut);
	/** Drop every preview-derived field of V (what a failed preview leaves). */
	static void ClearSolvePreview(FTheatreRouteTakeView& V);
	/** Carry Old's prediction onto a freshly read New of the same take, by mark name, marked stale (the tray's rule between an edit and
	 *  the re-solve; a vault suggestion is never carried). */
	static void CarrySolvePreview(const FTheatreRouteTakeView& Old, FTheatreRouteTakeView& New);

	// ---- derived marks (lead 2026-10-25, takedown setup: "getting the takedown location right ... i had to use multiple tries") ----
	/**
	 * Lock MarkName of TakePath: its viewport handle cannot be dragged off the mark - a drag snaps back and toasts Reason (a takedown's
	 * contact mark is DERIVED from the victim's takedown; "the victim's takedown decides where trailer_1 stands - change the side or move
	 * paler_1"). An empty Reason unlocks. UI state only: nothing is written, the route file is unchanged, and the tray / Re-place still
	 * move the mark through edits. The group service honours the same locks for its row handles.
	 */
	void SetMarkLock(const FString& TakePath, const FString& MarkName, const FString& Reason);
	/** Every lock of TakePath (the take's tab rebuilt its card set). */
	void ClearMarkLocks(const FString& TakePath);
	/** The lock's reason, or empty when MarkName of TakePath is not locked. */
	FString GetMarkLockReason(const FString& TakePath, const FString& MarkName) const;
	/** Actor is one of this service's mark handles -> its mark name (the observed take's); empty for anything else. */
	FString FindHandleMark(const AActor* Actor) const;

	// ---- called by the undo step (internal) ----
	void HandleRestored(const FString& ShotKeyAtRecord);

private:
	struct FHandle
	{
		TWeakObjectPtr<ATheatreGhostActor> Actor;
		FString MarkName;
		FVector Expected = FVector::ZeroVector;
		bool bCommitInFlight = false;
	};

	bool ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const;
	void ObservedChanged();
	void ChooseTakeForObservedPrim();

	/** Parse a take view (get_route_take, or an atomic's return) into View, carrying the old preview over by name. */
	bool ApplyTakeView(const TSharedPtr<FJsonObject>& Root);
	void ClearView();
	/** TheatreRoute::RefreshProjection finished (ours or anyone's): refresh the take selector, re-read if someone else edited. */
	void HandleProjectionChanged();
	/** Remember the projection's input hash of the selected take: a later DIFFERENT hash means an outside edit. */
	void RecordBaselineHash();
	void ReloadNow();
	void SchedulePreview();
	void RunPreview();
	void MergePreview(const TSharedPtr<FJsonObject>& Root);
	/** Doc 93 K7: a prop / camera take's preview (querylib.preview_route_kinematic): exact arrive / leave, the path, forwards. */
	void MergeKinematicPreview(const TSharedPtr<FJsonObject>& Root);
	/** The selected take is a prop / camera take (edited with its own pills, previewed kinematically). */
	bool IsKinematicView() const { return View.bValid && (View.Body == TEXT("prop") || View.Body == TEXT("camera")); }
	bool TickWork(float DeltaTime);

	/** Place a handle per mark of the view. ForceMark (a mark name) is moved to USD's location even if the user dragged it. */
	void SyncHandles(const FString& ForceMark);
	void DestroyHandles();
	void DrawLines();
	void PollSelection();
	/** SelectedMark changed (tray or viewport): redraw the selected ring, rebuild the tab. No editor selection change. */
	void SetSelectedMarkInternal(const FString& MarkName);
	/** Make MarkName's handle the editor selection with the move gizmo; pending when the handle is not spawned yet. Empty = deselect
	 *  our handles only. */
	void SelectHandleInViewport(const FString& MarkName);
	/** The viewport gizmo to Translate (a handle carries a location only; rotate / scale / "select" would leave it unmovable). */
	static void SetMoveGizmo();
	void CommitHandleDrag(const FString& MarkName, const FVector& NewLocation);
	/** set_route_event steps that re-pin, against the hypothetical view After, the single pinned traversal of each named mark whose
	 *  stored pin no longer matches. Marks without one, unpinned (legacy) or several events are left alone. */
	void AppendRepinSteps(const FTheatreRouteTakeView& After, const TArray<FString>& MarkNames, TArray<FTheatreRouteEditStep>& InOutSteps) const;

	void SetRefusal(const FString& Message);
	/** One querylib.list_direction_kinds; fills EventKinds. Runs from the tick through the open-transaction gate. */
	void LoadEventKindsNow();

	FString ObservedPrim;
	TArray<FString> Observers;
	TMap<FString, FString> SelectedTakeByPrim;
	/** Review fix 3: the take Play / Record started for, per prim - honoured only while that take's preview is kept / shown. */
	TMap<FString, FString> PreviewPinByPrim;
	FString SelectedTakePath;
	FString SelectedMark;
	FTheatreRouteTakeView View;
	FString LastRefusal;
	int32 NumInFlight = 0;
	bool bProposalMayBeRefused = false;
	bool bReloadQueued = false;
	/** The tab must rebuild (set by anything that changed the view's structure; broadcast from the tick, never mid-callback). */
	bool bViewDirty = false;
	/** "path=state;" of the observed prim's takes, to tell when the selector needs a rebuild. */
	FString TakeChoicesSig;
	/** UTheatreRouteTake::GetInputHash of the selected take when View was last in step with USD. */
	FString ViewInputHash;

	TWeakObjectPtr<UTheatreShots> BoundShot;
	/** The timeline's current shot the last time the tick looked (a pointer compare detects a shot change without Python). */
	TWeakObjectPtr<UTheatreShots> LastSeenShot;
	FDelegateHandle RouteTakesChangedHandle;

	TArray<FHandle> Handles;
	TWeakObjectPtr<AActor> LineHolder;
	TWeakObjectPtr<ULineBatchComponent> Lines;

	TArray<FTheatreRouteEventKind> EventKinds;
	bool bEventKindsLoaded = false;
	bool bEventKindsQueued = false;
	FString EventKindsError;

	FTSTicker::FDelegateHandle TickHandle;
	bool bPreviewPending = false;
	double PreviewDueTime = 0.0;
	FString LastSelectionSig;
	/** SelectedMark's handle should become the editor selection as soon as SyncHandles has it (see SelectHandleInViewport). */
	bool bSelectHandlePending = false;

	bool bMarkPlacementArmed = false;
	/** Registered with UTheatreInputSubsystem while placement is armed (TheatreRouteEdit.cpp: FRteMarkPlacementInput). */
	TSharedPtr<IInputProcessor> PlacementInput;
	/** S-C: the group service owns the handles (SetHandlesSuppressed). */
	bool bHandlesSuppressed = false;
	/** The prims whose handles the group service owns while suppressed (empty = none). */
	TArray<FString> HandlesOwnedPrims;
	/** SetMarkLock: "<take path>|<mark>" -> the reason a drag is refused. */
	TMap<FString, FString> MarkLocks;
};
