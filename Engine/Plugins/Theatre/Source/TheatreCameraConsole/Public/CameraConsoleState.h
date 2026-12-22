// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Per-selected-camera shared state blob. Owned by FTheatreCameraConsoleModule, keyed by the
// camera actor (TMap<TWeakObjectPtr<AActor>, TSharedRef<FCameraConsoleState>>), created/looked-up
// in ITheatreCameraHandlerFactory::CreateRootCameraContext. Every pushed
// ITheatreCameraInputContext (Doc 14 §1.1) holds a TSharedRef to the SAME instance for its camera,
// so hold-set / bindings / gear / tracking-mirror survive across context pushes and pops, and the
// HUD (SCameraHudOverlay) can read live state without reaching into whichever context happens to
// be on top of the stack right now.

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "Math/Color.h"

class AActor;

/** The 7 delivery-aspect presets offered by the Delivery Aspect sheet (Viewfinder redesign).
 *  Multiple may be selected at once; FCameraConsoleState::ActiveDeliveryAspectIndex tracks which
 *  selected entry is "active" (drawn amber-solid; the rest draw violet-dashed). */
enum class EDeliveryAspectPreset : uint8
{
	Aspect_16x9,   // TV / streaming
	Aspect_239x1,  // Anamorphic scope
	Aspect_185x1,  // Flat theatrical
	Aspect_17x9,   // DCI 4K
	Aspect_2x1,    // Univisium
	Aspect_4x3,    // Archive
	Aspect_1x1     // Social square
};

/** Manual vs. Tracking mode for the Focus sheet (Viewfinder redesign), matching the design's 2-tab
 *  segmented control exactly. Manual disables the Target list AND both locks (dimmed/non-
 *  interactive, per the design's "Target section dims to opacity .45 when Manual"); Tracking
 *  enables them. See SCameraSheetFocus. */
enum class EConsoleFocusMode : uint8
{
	Manual,
	Tracking
};

/** One axis' enable flag + clamp range for the Advanced Settings sheet's "Axis limits" section
 *  (Viewfinder redesign). Keyed by the EXISTING ELogicalParam enum below -- no new axis enum. */
struct FConsoleAxisLimit
{
	bool bEnabled = false;
	float Min = 0.f;
	float Max = 0.f;
};

/** The six physical continuous-input channels a gamepad exposes for camera control. */
enum class EPhysicalChannel : uint8
{
	LS_X,
	LS_Y,
	RS_X,
	RS_Y,
	LT,
	RT
};

/** Radial-style dead zone for a single gamepad stick axis already read in isolation (-1..1) --
 *  rescales what survives the threshold back out to +-1, so full deflection still reads as exactly
 *  +-1 instead of jumping straight from 0 to (1-DeadZone) the instant the stick clears the
 *  threshold. Shared here (not duplicated per context) since it's pure, stateless arithmetic, not
 *  per-context input-processing behavior -- the same category as calling FMath::FInterpTo
 *  directly, not the kind of logic FCameraLiveOperationContext/FCameraTakeRecordingContext's own
 *  "duplicate never share" convention is about. */
inline float ApplyStickDeadZone(float RawValue, float DeadZone)
{
	const float AbsValue = FMath::Abs(RawValue);
	if (AbsValue <= DeadZone)
	{
		return 0.f;
	}
	return FMath::Sign(RawValue) * (AbsValue - DeadZone) / (1.f - DeadZone);
}

/**
 * The ten logical camera-control parameters contending for the six physical channels above.
 * Declaration order here is NOT the priority order — see the fixed priority array documented at
 * the rebind algorithm (FCameraLiveOperationContext.cpp), which is:
 * Pan, Tilt, Dolly, Truck, Pedestal, Roll, Focus, Focal, SensorShiftH, SensorShiftV.
 */
enum class ELogicalParam : uint8
{
	Pan,
	Tilt,
	Dolly,
	Truck,
	Pedestal,
	Roll,
	Focus,
	Focal,
	SensorShiftH,
	SensorShiftV
};

/**
 * Shared, per-camera state. Read/written by whichever ITheatreCameraInputContext is currently on
 * top of the camera's FTheatreCameraContextStack, and read (never written) by the HUD overlay and
 * the console panel's channel-glyph rows.
 */
struct FCameraConsoleState
{
	/** <= 6 entries; a channel with no entry here is vacant (Doc 14 §4.5). */
	TMap<EPhysicalChannel, ELogicalParam> Assignment;

	/** Params currently held (frozen, not driven by any channel — see the rebind algorithm's
	 *  invariant: a held param has ZERO entries left in Assignment, always). */
	TSet<ELogicalParam> HeldParams;

	/** Movement speed (Dolly/Truck/Pedestal) multiplier against FCameraLiveOperationContext's fixed
	 *  500cm/s base -- per explicit user request, a capped-at-5x multiplier (like FocusSpeedMultiplier
	 *  below) rather than a raw value, clamped to [0.2, 5] and floored so it can never reach zero/
	 *  negative. D-Pad Left/Right steps it by +-0.25 (FCameraLiveOperationContext::
	 *  StepMovementSpeed). Shared here (not a private member of one context) specifically so
	 *  FCameraTakeRecordingContext reads/drives the SAME speed the operator already dialled in live,
	 *  instead of silently resetting to a default the instant a take starts recording ("same stick
	 *  feel before and during a take"). */
	float MovementSpeedMultiplier = 2.f;

	/** Rotation speed (Pan/Tilt) multiplier against the fixed 30deg/sec base rate -- per explicit
	 *  user request, replaces the old 5-step GearIndex/GearSpeeds scheme (whose fine-grained +-0.05
	 *  stepper clicks were getting silently swallowed by the snap-to-nearest-of-5 logic, which is
	 *  why the sheet's own +/- buttons looked disconnected) with a plain continuous multiplier,
	 *  same shape as MovementSpeedMultiplier/FocusSpeedMultiplier, capped at 5x. D-Pad Up/Down steps
	 *  it by +-0.25 (FCameraLiveOperationContext::StepRotationSpeed). Same sharing rationale as
	 *  MovementSpeedMultiplier above. */
	float RotationSpeedMultiplier = 0.5f;

	/** Per explicit user request: repurposes what was the Advanced Settings sheet's "Zoom speed"
	 *  slider (ZoomSpeedMultiplier) -- that field had gone fully orphaned once Zolly's dolly-zoom
	 *  became unconditional (its own readers, FCameraLiveOperationContext::ApplyOpticalChannels/
	 *  FCameraTakeRecordingContext::ApplyOptics, were removed entirely at that point), so there was
	 *  a dead slider sitting in the UI controlling nothing. Now scales the manual Focus rack's base
	 *  rate (ApplyFocusNearFar's X/Y near/far buttons) instead -- same continuous-multiplier shape as
	 *  MovementSpeedMultiplier/RotationSpeedMultiplier above, no D-Pad dial (X/Y are already spoken
	 *  for). */
	float FocusSpeedMultiplier = 1.f;

	/** Per explicit user request: "lazy" dampening of the RAW gamepad stick input itself, applied
	 *  UNCONDITIONALLY regardless of Manual/Tracking mode or shot type -- a global config.
	 *  bSmoothTranslation damps L-Stick/LT-RT (Dolly/Truck/Pedestal); bSmoothRotation damps R-Stick/
	 *  LB-RB (Pan/Tilt/Roll) -- see FCameraLiveOperationContext::ApplyMovementAndRotation's own
	 *  comment for the exact mechanism (FMath::FInterpTo on the RAW -1..1 stick reading, before
	 *  rate-scaling, so it behaves consistently across framerates). Both default off, matching
	 *  today's existing (instant, undamped) feel. Per explicit user report ("smoothing gets enabled
	 *  ... even when smooth translation and rotation not enabled"): bSmoothRotation ALSO now gates
	 *  Look Lock's own target-transition rotation ease (SCameraSheetFocus::ApplyLookLock) -- that used
	 *  to be a separate bSmoothTargetTransition flag, permanently true with no UI to disable it once
	 *  its own toggle was removed, which is exactly what was still easing rotation with this toggle
	 *  off. One "Smooth Rotation" concept now covers both. */
	/** Controller Dolly/Truck (L-stick): false (default, by request) = along the world ground plane,
	 *  in the camera's heading -- pushing forward never dives into the floor or climbs when the camera
	 *  is tilted; Pedestal (triggers) alone changes height. true = LOCAL: forward is exactly where the
	 *  camera points, tilt included. Shot sheet toggle "Local Movement" / gamepad Share button. */
	bool bLocalMovement = false;
	bool bSmoothTranslation = false;
	bool bSmoothRotation = false;

	/** Dampening sensitivity (FMath::FInterpTo's InterpSpeed) for bSmoothTranslation/bSmoothRotation
	 *  above, exposed as separate per-axis-group sliders (Shot Type sheet, below the Shake table) so
	 *  translation and rotation can be tuned to feel differently lazy. Higher = snappier/less lag,
	 *  lower = heavier/more lag; per explicit user request, both default to 2.f now. */
	float TranslationDampingSpeed = 2.f;
	float RotationDampingSpeed = 2.f;

	/** Per explicit user report ("recording while smoothing is on, then playing it back, is
	 *  completely jerking, not one smooth motion as it was recorded"): SHARED here -- unlike most of
	 *  this context's per-tick machinery, which the "duplicate, never share" convention keeps as
	 *  private members on each ITheatreCameraInputContext -- specifically so a hand-off between
	 *  FCameraLiveOperationContext and FCameraTakeRecordingContext (recording starting or stopping)
	 *  does not discard whatever value the OTHER context had already eased into. Before this fix,
	 *  each context had its own private accumulator defaulting to zero, so hitting Record while
	 *  already moving the stick made the newly-constructed recording context ramp up from a
	 *  standing start -- a real discontinuity baked directly into the recorded keyframes, not just a
	 *  live-feel glitch. Same shared-state fix shape as FollowOffset's own hand-off bug. */
	FVector SmoothedStickTranslation = FVector::ZeroVector;
	FVector SmoothedStickRotation = FVector::ZeroVector;

	/** Per explicit user request: while Focus Lock is on (Tracking mode), switching to a different
	 *  tracked target currently snaps ManualFocusDistance straight to the new target's distance --
	 *  visibly jarring since it's an instant jump, not a rack. When on, FCameraLiveOperationContext::
	 *  ApplyFocusLockDistance (and FCameraTakeRecordingContext's own mirror) eases toward the target's
	 *  distance via a critically damped spring rack (see FocusRackOffset below) instead of assigning it directly. Off (snap) is today's existing
	 *  behavior and stays the default. */
	bool bSmoothFocus = false;

	/** Dampening sensitivity for bSmoothFocus above (rack smoothing time = 6 / speed, so 2 -> ~3s; 0 = snap) -- per a later
	 *  explicit user request, given its own slider inline with the toggle, same shape as
	 *  TranslationDampingSpeed/RotationDampingSpeed above. Higher = snappier/less lag, lower =
	 *  heavier/more lag; per explicit user request, defaults to 2.f, matching those two fields. */
	float FocusDampingSpeed = 2.f;

	/** Smooth Focus's rack state, SHARED here for the same live<->recording hand-off reason as
	 *  SmoothedStickTranslation/Rotation above. Per explicit user request ("make it more smoother"):
	 *  the rack no longer FInterpTo's ManualFocusDistance itself (an exponential that lurches on the
	 *  first frame, then crawls, and lags a moving target forever). Instead, on a target switch the
	 *  gap between the last-output focus distance and the NEW target's distance is captured as
	 *  FocusRackOffset, which a critically damped DOUBLE spring (SpringMath::
	 *  CriticalDoubleSpringDamper -- S-curve: eases in from rest, eases out with no overshoot) decays
	 *  to zero; output = live target distance + offset, so a moving target is still tracked exactly
	 *  underneath the rack. Kept here rather than read back off the component so a USD resync (a
	 *  timeline scrub) clobbering ManualFocusDistance mid-rack can't restart it from zero.
	 *  bFocusRackPrimed is cleared whenever Focus Lock isn't driving focus, so re-engaging reseeds. */
	TWeakObjectPtr<AActor> FocusRackTarget;
	float FocusRackOffset = 0.f;
	float FocusRackOffsetVelocity = 0.f;
	float FocusRackIntermediate = 0.f;
	float FocusRackIntermediateVelocity = 0.f;
	float FocusRackLastOutput = 0.f;
	bool bFocusRackPrimed = false;

	/** Per explicit user request: joystick dead zone, exposed in the Advanced Settings sheet.
	 *  Radial fraction of a stick's -1..1 travel (from centre) that reads as exactly zero, rescaling
	 *  the remainder so the stick still reaches +-1 at full deflection instead of jumping straight
	 *  from 0 to (1-DeadZone) the instant it clears the threshold -- see
	 *  FCameraLiveOperationContext::GetChannelValue's own comment for the exact formula. Separate
	 *  values for left (Dolly/Truck) and right (Pan/Tilt) stick since worn/drifting sticks and
	 *  desired precision often differ between the two. 0.15 matches a typical stock gamepad's own
	 *  built-in deadzone, so this defaults to visually "no different" from today. LT/RT (triggers)
	 *  are deliberately excluded -- they rest at a natural, unambiguous zero with no centre-drift
	 *  to compensate for. */
	float LeftStickDeadZone = 0.15f;
	float RightStickDeadZone = 0.15f;

	/** Mirror of ACineCameraActor::LookatTrackingSettings.bEnableLookAtTracking, kept here so the
	 *  HUD can read tracking state every frame without reaching into the actor. */
	bool bEnableLookAtTracking = false;

	/** e.g. the resolved prim name being tracked, or "Fixed Point" — feeds the HUD's
	 *  "TRACKING -> <name>" line. Empty when bEnableLookAtTracking is false. */
	FString TrackingTargetDescription;

	/** The actual tracked actor (Viewfinder redesign's Focus sheet Target list) -- what Focus Lock/
	 *  Look Lock point the live camera's native tracking settings at (see SCameraSheetFocus's
	 *  ApplyFocusLock/ApplyLookLock). TrackingTargetPrimPath is this actor's stable USD identity,
	 *  re-resolved on every sheet (re)construction so a target regenerated by a stage resync (same
	 *  failure mode FTheatreCameraConsoleModule::GetStateKeyForActor's own comment documents for the
	 *  bound camera itself) doesn't silently strand the lock pointing at a dead actor. */
	TWeakObjectPtr<AActor> TrackingTargetActor;
	FString TrackingTargetPrimPath;

	TWeakObjectPtr<AActor> CameraActor;

	// ============================================================
	// Viewfinder redesign -- additive state for the new full-viewport Camera Console UI. Nothing
	// above this point is touched; existing readers (SCameraHudOverlay, the disabled
	// SCameraConsolePanel) continue to work unchanged.
	// ============================================================

	// --- Body & Sensor (promoted from panel-local so the Finder HUD / Body&Sensor chip can read
	// the current selection without re-deriving it from the live actor) ---
	FString SelectedBodyId;
	FString SelectedSensorModeName;

	// --- Delivery aspects ---
	// Per explicit user request: no USD-authored delivery-aspect data exists for a camera to fall
	// back to (this whole struct is plain in-memory UI state, never read from or written to USD --
	// see FTheatreCameraConsoleModule::GetOrCreateState, which always default-constructs a fresh
	// FCameraConsoleState with no stage lookup at all), so "if the data isn't found in USD" means
	// simply: what a never-touched camera starts with. Defaults to 2.39:1 Anamorphic scope
	// ("cinematic") selected and active, same shape as bLetterbox/bAspectRatioFill/bActionSafe/
	// bTitleSafe below all defaulting on for the same reason.
	TArray<EDeliveryAspectPreset> SelectedDeliveryAspects = { EDeliveryAspectPreset::Aspect_239x1 };
	int32 ActiveDeliveryAspectIndex = 0; // index into SelectedDeliveryAspects, last-tapped

	// --- Guides (independently stackable -- distinct from SCameraHudOverlay's own
	// ECameraGuideGridMode/bGuideSafeAreas/bGuideAspectMattes, which stay untouched legacy state) ---
	bool bGuideThirds = false;
	bool bGuidePhi = false;
	bool bGuideCentralCross = false;
	bool bGuideHorizonLevel = false;
	// Per explicit user request: Action Safe defaults on, same "nothing in USD to fall back to, so
	// this is what a fresh camera starts with" reasoning as SelectedDeliveryAspects/bAspectRatioFill
	// above/below. Title Safe defaults OFF instead, per a later explicit user request.
	bool bActionSafe = true;
	bool bTitleSafe = false;
	/** Mirrors (and, via the Letterbox button's OnToggled handler in SCameraConsoleControlStack,
	 *  drives) the bound camera's own UCameraComponent::bConstrainAspectRatio -- NOT a Slate-drawn
	 *  mask. bConstrainAspectRatio is what actually produces the black pillarbox/letterbox bars in
	 *  the viewport (it defaults true for a UCineCameraComponent); a separately-drawn Slate mask
	 *  would just paint black-on-already-black and never visibly toggle anything, which is exactly
	 *  the bug this field's design replaces. Deliberately a NEW, distinct flag from
	 *  SCameraHudOverlay's bGuideAspectMattes (a different, older feature: mattes outside the sensor
	 *  MODE's own aspect ratio, drawn in Slate) -- do not repurpose that field for this. */
	bool bLetterbox = false;
	bool bFinderHudEnabled = false;

	// --- Focus mode + locks (Viewfinder redesign). Locks drive the live camera's NATIVE per-frame
	// tracking (UCineCameraComponent::FocusSettings.TrackingFocusSettings / ACineCameraActor::
	// LookatTrackingSettings), not hand-rolled tick logic -- see SCameraSheetFocus. ---
	EConsoleFocusMode FocusMode = EConsoleFocusMode::Manual;
	bool bFocusLocked = false;
	bool bLookLocked = false;

	/** Per explicit user report ("with target and focus lock on, when i move the scrub in the
	 *  timeline ... the focus distance goes to zero"): UTheatreTimeline::Tick's scrub-driven
	 *  CurrentUsdStage->SetTime() re-evaluates the stage's own composed focusDistance opinion onto
	 *  the live UCineCameraComponent every time it fires -- and per CommitLensIntrinsicsToUsd's own
	 *  documented (still-unresolved) finding, something in the layer stack keeps a stronger
	 *  focusDistance=0 opinion that wins that re-evaluation. FCameraLiveOperationContext::
	 *  ApplyFocusLockDistance (and FCameraTakeRecordingContext's mirror) now UNCONDITIONALLY
	 *  re-asserts FocusMethod=Tracking and recomputes ManualFocusDistance every tick while Focus
	 *  Lock is on, self-healing against exactly that kind of external stomp -- gated on THIS flag,
	 *  not on live FocusMethod itself, so the existing "touch focus, own focus" precedent (X/Y
	 *  focus-distance buttons, ApplyFocusNearFar) still sticks: touching X/Y sets this true, and it
	 *  is only cleared by SCameraSheetFocus::ApplyFocusLock(true) -- i.e. Focus Lock being
	 *  (re)enabled, an explicit operator action -- never by a tick just running. */
	bool bFocusTouchOverride = false;

	/** Per explicit user report ("mode is manual -- start at 250, timeline scrub moves it"): the last
	 *  genuinely-positive UCineCameraComponent::FocusSettings.ManualFocusDistance seen while in Manual
	 *  mode (UE cm) -- FCameraLiveOperationContext::ApplyFocusNearFar (and FCameraTakeRecordingContext's
	 *  mirror) snaps straight back to this the instant the live value reads as exactly non-positive,
	 *  which only an external USD-resync stomp (a timeline scrub re-composing the layer stack's own
	 *  focusDistance opinion) can now produce. 0 means "never captured yet" -- that self-heal then
	 *  falls back to the 250m default FixUpDegenerateCameraFocusDistances itself uses. */
	float LastKnownGoodManualFocusDistanceCm = 0.f;

	/** Per explicit user request: a camera moved by the gamepad with no take recorded is never
	 *  written to USD -- it only lives on the live actor's transform for as long as
	 *  FCameraLiveOperationContext is resident for that camera. The instant this camera is
	 *  deselected (eye icon switched to another camera, or the console closed and a different
	 *  camera selected), that context is destroyed and AUsdStageActor's own resync snaps the actor
	 *  straight back to its authored USD default, silently erasing the manual move. Session-only,
	 *  in-memory cache of wherever the actor actually ended up, snapshotted in
	 *  FCameraLiveOperationContext's destructor and re-applied in its constructor the next time this
	 *  same camera (this same FCameraConsoleState, since GetOrCreateState is keyed per actor) becomes
	 *  active again -- deliberately NOT written to USD (per explicit user request: "no complex usd
	 *  saving or anything -- just remember till the session"), so it never survives past this editor
	 *  session and a real recorded take is still the only way to make a pose permanent.
	 *  bHasCachedManualPose false means "never captured yet" -- guards against stomping a fresh
	 *  camera's real USD-authored default with a zeroed cache on its very first selection. */
	bool bHasCachedManualPose = false;
	FVector CachedManualLocation = FVector::ZeroVector;
	FRotator CachedManualRotation = FRotator::ZeroRotator;

	/** Per explicit user request: an independent position-tracking layer, alongside Focus Lock/Look
	 *  Lock -- while on (and a target is selected), the camera keeps pace with the tracked target's
	 *  own movement by maintaining a world-space offset (camera minus target) captured the instant
	 *  Follow (re)acquires a valid anchor. Dolly/Truck/Pedestal are NOT taken over -- per an explicit
	 *  follow-up request ("we still might want to move ... while following ... it should be the
	 *  offset of that noted point"), the operator's stick still moves the camera exactly as it would
	 *  with Follow off, but that movement is folded INTO the maintained offset rather than applied as
	 *  a one-off world displacement, so reframing persists as the target keeps moving (see
	 *  FCameraLiveOperationContext::ApplyMovementAndRotation's Follow block for the exact mechanism).
	 *  Independent of Look Lock: Follow alone only affects translation, leaving Pan/Tilt/Roll/Zoom on
	 *  the operator's stick per the selected shot type (shake and stick smoothing are unaffected
	 *  either way); enabling Look Lock alongside it additionally hands rotation to native tracking
	 *  too, via its own existing, unrelated bLookLocked gate -- Follow does not touch rotation itself. */
	bool bFollowEnabled = false;

	/** Follow's own anchor state -- SHARED here (unlike most of this context's per-tick machinery,
	 *  which the "duplicate, never share" convention keeps as private members on each
	 *  ITheatreCameraInputContext) specifically so the Direction floating sheet (SCameraSheetDirection,
	 *  a UI-only, one-shot SetActorLocation editor with no context of its own) can fold its own
	 *  Dolly/Truck/Pedestal edits into the SAME offset the gamepad path maintains -- otherwise the
	 *  very next Tick's Follow recompute (NewLocation = target location + FollowOffset) would silently
	 *  snap straight back over whatever the Direction sheet had just set, since a private, per-context
	 *  FollowOffset would know nothing about that edit. See FCameraLiveOperationContext::
	 *  ApplyMovementAndRotation's Follow block and SCameraSheetDirection::OnLocationChanged for the
	 *  two writers. */
	FVector FollowOffset = FVector::ZeroVector;
	bool bFollowAnchorValid = false;
	TWeakObjectPtr<AActor> FollowAnchorTarget;

	/** Per explicit user request: nudges Look Lock's aim point off the tracked target's bounding-box
	 *  centre (the default it's aimed at otherwise) -- Right/Up in the TARGET's own local space, cm,
	 *  added on top of the bbox-centre offset SCameraSheetFocus::ApplyLookLock/RecomputeLookAtOffset
	 *  already computes (Forward/Backward was removed per explicit user request -- Up/Down and
	 *  Left/Right cover the common reframing cases). Reset to zero by Disable Tracking (per-target
	 *  framing choice, not a standing preference like bSmoothRotation above). Only meaningful
	 *  (and only shown) while bLookLocked is true and a target is selected. */
	float LookLockOffsetRightCm = 0.f;
	float LookLockOffsetUpCm = 0.f;

	/** Per explicit user request: dedicated, operator-adjustable easing speeds for Follow and Look
	 *  Lock, each surfaced as its own slider (SCameraSheetFocus) that only appears while its own
	 *  feature is enabled -- FMath::VInterpTo's/FMath::RInterpTo's InterpSpeed, same "higher =
	 *  snappier/less lag, lower = heavier/more lag" shape as TranslationDampingSpeed/
	 *  RotationDampingSpeed above, but independent of them: these ease the TARGET-TRACKING motion
	 *  itself (Follow's own catch-up to the target, Look Lock's own re-aim on a target change),
	 *  not the operator's raw stick input. FollowSmoothingSpeed replaces the reused
	 *  TranslationDampingSpeed the very first cut of Follow's jitter fix used; LookLockSmoothingSpeed
	 *  replaces the old fixed SmoothLookAtInterpSpeed constant (5.f) that used to be gated on
	 *  bSmoothRotation -- now user-tunable and gated on bLookLocked alone. */
	float FollowSmoothingSpeed = 2.f;
	float LookLockSmoothingSpeed = 5.f;

	/** Per explicit user request: while Look Lock is on, R-Stick's Pan/Tilt job is already a dead
	 *  no-op (native tracking owns rotation) -- repurposed here to nudge LookLockOffsetUpCm/RightCm
	 *  directly instead (Up/Down = R-Stick Y, Left/Right = R-Stick X), rather than just discarding
	 *  the input. An earlier cut of this gated it on bFocusLocked instead, which silently did
	 *  nothing when only Look Lock was on (per explicit user report, "R-Stick is getting Disabled");
	 *  now reuses the SAME bLookLockOverride condition that already zeroes Pan/Tilt/Roll (see
	 *  FCameraLiveOperationContext::ApplyMovementAndRotation), so "R-Stick is otherwise idle" and
	 *  "R-Stick drives the offset" are exactly the same condition, never out of sync. Damped by
	 *  Smooth TRANSLATION (bSmoothTranslation/TranslationDampingSpeed), not Smooth Rotation, per
	 *  explicit user request -- this drives a spatial offset, not a rotation -- so it needs its own
	 *  accumulator, independent of SmoothedStickRotation above (which may be damped by a different
	 *  speed/toggle). Lives on State, not a private per-context member, for the same reason
	 *  SmoothedStickTranslation/Rotation do: FCameraTakeRecordingContext must pick up mid-ease, not
	 *  restart from zero, if recording starts while the operator is mid-nudge. */
	FVector2D SmoothedTargetOffsetStick = FVector2D::ZeroVector;

	// --- Shot type (Viewfinder redesign decision: UI + state only, no gamepad rewiring yet).
	// See CameraShotTypeBindings.h's GetShotTypeDefinitions() for the Id set this must match. ---
	FName SelectedShotType = TEXT("Free");

	/** Manually locked bindings (via each row's lock icon in the Shot sheet's key-binding table),
	 *  keyed by FShotBindingRow::BindingId (e.g. "LStickY", "LBRB") -- FCameraLiveOperationContext
	 *  zeroes out a locked binding's contribution regardless of which shot type is selected. Persists
	 *  across shot-type switches for this camera (this state is per-camera, not per-shot-type) --
	 *  distinct from a row's static bDisabled (fixed by the preset, no icon, can't be unlocked). */
	TSet<FName> LockedBindings;

	// --- Advanced settings ---
	// Scale/Rotation were removed from the Advanced Settings sheet's Overlay Look section (per
	// user request) along with their fields here -- Opacity/Weight/Colour remain, and are wired
	// live into SCameraFinderFrame's guide drawing.
	TMap<ELogicalParam, FConsoleAxisLimit> AxisLimits;
	float OverlayLookOpacity = 62.f;   // percent, matches the design's default
	float OverlayLookWeight = 3.f;     // px, capped at 4 (SCameraSheetAdvanced's Line weight row)
	FLinearColor OverlayLookColor = FLinearColor(0.6f, 0.62f, 0.68f); // Bone white default

	/** Per explicit user request: same Opacity/Weight/Colour idea as OverlayLook* above, but for the
	 *  delivery-aspect outlines (SCameraFinderFrame) instead of the composition guides. */
	float AspectRatioOpacity = 100.f;  // percent
	float AspectRatioWeight = 3.f;     // px, capped at 4 (SCameraSheetAdvanced's Line weight row)
	FLinearColor AspectRatioColor = FLinearColor(0.68f, 0.42f, 1.f, 1.f); // vivid violet default

	/** Per explicit user request: translucent fill over the area OUTSIDE the active delivery-aspect
	 *  outline (SCameraFinderFrame), toggled by a button next to the Letterbox toggle
	 *  (SCameraConsoleControlStack). Deliberately Slate-drawn, not the real camera constraint
	 *  Letterbox drives (UCineCameraComponent::bConstrainAspectRatio) -- this previews what a
	 *  SELECTED delivery aspect would crop away without touching the actual render, and works even
	 *  when no delivery aspect matches the sensor's own aspect ratio. Defaults on -- same "nothing in
	 *  USD to fall back to" reasoning as SelectedDeliveryAspects/bActionSafe/bTitleSafe elsewhere in
	 *  this struct; unlike bLetterbox (which mirrors a real UCameraComponent property that itself
	 *  defaults true on a fresh camera), this flag has no live-camera equivalent to read that default
	 *  FROM, so it's simply given the same true default directly. */
	bool bAspectRatioFill = true;

	/** Per explicit user request ("make the aspect ratio outer film a tat bit more transparent ...
	 *  give a settings in advanced settings for the opacity"): percent, 0-100, replaces
	 *  SCameraFinderFrame's own previously-hardcoded 60% fill alpha. 45% default is a bit more
	 *  transparent than that old fixed value. */
	float AspectRatioFillOpacity = 45.f;

	/** Per explicit user request: Advanced Settings toggle that pins UCineCameraComponent::
	 *  FocusSettings.bDrawDebugFocusPlane persistently on, in place of the existing 2-second-after-
	 *  touch auto-hide (FCameraLiveOperationContext::ApplyFocusNearFar). The plane is a stock engine
	 *  mesh that already tracks FocusSettings.ManualFocusDistance live every tick, so it moves with
	 *  the Lens pill's Focus dial (or the gamepad's X/Y near/far buttons) automatically once this
	 *  keeps it visible -- no separate "move the plane" logic needed. */
	bool bDebugFocusPlaneEnabled = false;

	/** Per explicit user request: Advanced Settings toggle for a near/far depth-of-field range
	 *  debug visualization (CameraConsoleCameraAccess.h's DrawDepthOfFieldRangeDebugPlanes) -- there
	 *  is no stock engine equivalent to bDrawDebugFocusPlane for the aperture/DOF range, so this is
	 *  a custom immediate-mode draw, symmetric about Focus Distance and scaled by FStop via the
	 *  paraxial depth-of-field approximation, redrawn every tick while enabled. */
	bool bDebugAperturePlaneEnabled = false;

	/** Per explicit user request: selects which formula ComputeDepthOfFieldRangeMm (and therefore
	 *  DrawDepthOfFieldRangeDebugPlanes above) uses -- false is the SYMMETRIC paraxial
	 *  approximation this console originally used; true (now the default) is the TEXTBOOK
	 *  ASYMMETRIC hyperfocal-distance formula real lenses actually follow. Originally spec'd as a
	 *  keyboard-triggered hidden overlay, but every key tried (`~`, 'R', F10, Pause/Break) got
	 *  claimed by something above this plugin's own input handling before ever reaching it -- lives
	 *  as a compact icon toggle (Theatre.Icons.Forte) in the Advanced Settings sheet's own DEBUG
	 *  section instead (SCameraSheetAdvanced.cpp), inline with the other 3 debug toggles. */
	bool bUseAsymmetricHyperfocalFormula = true;

	/** Per explicit user request: Advanced Settings toggle for a debug visualization of Look Lock's
	 *  actual aim point (ACineCameraActor::LookatTrackingSettings.bDrawDebugLookAtTrackingPosition,
	 *  a stock engine solid-box draw at GetLookatLocation()) -- added specifically to give an
	 *  unambiguous, visible ground truth for whether the target-offset sliders are actually moving
	 *  the aim point, independent of whatever else might make a real change hard to perceive (camera
	 *  distance, target actor scale, interpolation easing). Applied every tick alongside the offset
	 *  itself (FCameraLiveOperationContext/FCameraTakeRecordingContext::ApplyLookLockOffset). */
	bool bDebugLookAtPointEnabled = false;

	/** Per explicit user request: an independent camera-shake layer (handheld, etc. --
	 *  CameraShakePresets.h) applied ON TOP of manual input/Look Lock/Zolly, never fighting any of
	 *  them -- see FCameraLiveOperationContext::ApplyCameraShake's own comment for why it's safe to
	 *  layer (sets the camera COMPONENT's local transform directly from Perlin noise each tick,
	 *  never adds to the ACTOR's world transform those other systems drive). */
	bool bCameraShakeEnabled = false;
	FName SelectedCameraShakePresetId = TEXT("HandheldSubtle");
	/** Percent, 0-200, uniformly scales the selected preset's per-axis amplitudes -- same shape as
	 *  MovementSpeedMultiplier/RotationSpeedMultiplier/FocusSpeedMultiplier above, just percent-scaled
	 *  for this UI instead of a bare multiplier. */
	float CameraShakeIntensity = 100.f;

	FCameraConsoleState()
	{
		// Default assignment (Doc 14 §4.3): 4 stick axes claim the 4 "camera feel" params the
		// operator already has today, LT/RT complementary-pair onto Pedestal (RT increases, LT
		// decreases — enforced by FCameraLiveOperationContext, not by this struct).
		Assignment.Add(EPhysicalChannel::LS_Y, ELogicalParam::Dolly);
		Assignment.Add(EPhysicalChannel::LS_X, ELogicalParam::Truck);
		Assignment.Add(EPhysicalChannel::RS_Y, ELogicalParam::Tilt);
		Assignment.Add(EPhysicalChannel::RS_X, ELogicalParam::Pan);
		Assignment.Add(EPhysicalChannel::LT, ELogicalParam::Pedestal);
		Assignment.Add(EPhysicalChannel::RT, ELogicalParam::Pedestal);

		// Advanced Settings' axis-limit defaults. Ranges match the design's DIRS/AXIS_LIMITS tables.
		// All six start OFF: the design spec had Pan/Tilt enabled by default, but that predates
		// these limits actually being enforced (they were UI + state only -- see ClampToAxisLimits'
		// comment) and now that a lock genuinely clamps movement, defaulting two of them "on" would
		// silently contradict this session's own "keep free operate by default" direction the
		// moment this ships. Still a one-line flip back if pre-locked Pan/Tilt is actually wanted.
		AxisLimits.Add(ELogicalParam::Pan, FConsoleAxisLimit{ false, -120.f, 120.f });
		AxisLimits.Add(ELogicalParam::Tilt, FConsoleAxisLimit{ false, -45.f, 45.f });
		AxisLimits.Add(ELogicalParam::Roll, FConsoleAxisLimit{ false, -12.f, 12.f });
		AxisLimits.Add(ELogicalParam::Dolly, FConsoleAxisLimit{ false, -12.f, 12.f });
		AxisLimits.Add(ELogicalParam::Truck, FConsoleAxisLimit{ false, -8.f, 8.f });
		AxisLimits.Add(ELogicalParam::Pedestal, FConsoleAxisLimit{ false, -2.5f, 2.5f });
	}
};
