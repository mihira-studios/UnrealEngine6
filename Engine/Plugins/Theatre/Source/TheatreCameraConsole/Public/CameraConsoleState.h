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

	/** Default "Room" (index 1 of the unchanged 5-step GearSpeeds/GearNames table). Movement speed
	 *  (Dolly/Truck/Pedestal) while the Camera Console's new fixed wiring is active -- D-Pad
	 *  Left/Right steps this (FCameraLiveOperationContext::StepGear). Shared here (not a private
	 *  member of one context) specifically so FCameraTakeRecordingContext reads/drives the SAME
	 *  speed the operator already dialled in live, instead of silently resetting to a default the
	 *  instant a take starts recording ("same stick feel before and during a take"). */
	int32 GearIndex = 1;

	/** Rotation speed (Pan/Tilt) counterpart to GearIndex above -- D-Pad Up/Down steps this
	 *  (FCameraLiveOperationContext::StepRotationGear). Same sharing rationale: recording must feel
	 *  identical to live operation, including whichever rotation-speed gear was last dialled in. */
	int32 RotationGearIndex = 1;

	/** Zoom speed (Zolly's LB/RB focal-length rate), exposed as a continuous multiplier in the
	 *  Advanced Settings sheet -- unlike GearIndex/RotationGearIndex above there is no D-Pad dial for
	 *  this (LB/RB are already spoken for), so it's a plain float rather than an index into
	 *  GearSpeeds. Shared for the same "same feel live and while recording" reason as the two gear
	 *  indices; read by both FCameraLiveOperationContext::ApplyOpticalChannels and
	 *  FCameraTakeRecordingContext::ApplyOptics. */
	float ZoomSpeedMultiplier = 1.f;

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
	TArray<EDeliveryAspectPreset> SelectedDeliveryAspects;
	int32 ActiveDeliveryAspectIndex = INDEX_NONE; // index into SelectedDeliveryAspects, last-tapped

	// --- Guides (independently stackable -- distinct from SCameraHudOverlay's own
	// ECameraGuideGridMode/bGuideSafeAreas/bGuideAspectMattes, which stay untouched legacy state) ---
	bool bGuideThirds = false;
	bool bGuidePhi = false;
	bool bGuideCentralCross = false;
	bool bGuideHorizonLevel = false;
	bool bActionSafe = false;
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
	float OverlayLookWeight = 1.f;     // px
	FLinearColor OverlayLookColor = FLinearColor(0.6f, 0.62f, 0.68f); // Bone white default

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

		// Advanced Settings' axis-limit defaults (Viewfinder redesign design spec): Pan/Tilt enabled
		// by default, the rest present but off. Ranges match the design's DIRS/AXIS_LIMITS tables.
		AxisLimits.Add(ELogicalParam::Pan, FConsoleAxisLimit{ true, -120.f, 120.f });
		AxisLimits.Add(ELogicalParam::Tilt, FConsoleAxisLimit{ true, -45.f, 45.f });
		AxisLimits.Add(ELogicalParam::Roll, FConsoleAxisLimit{ false, -12.f, 12.f });
		AxisLimits.Add(ELogicalParam::Dolly, FConsoleAxisLimit{ false, -12.f, 12.f });
		AxisLimits.Add(ELogicalParam::Truck, FConsoleAxisLimit{ false, -8.f, 8.f });
		AxisLimits.Add(ELogicalParam::Pedestal, FConsoleAxisLimit{ false, -2.5f, 2.5f });
	}
};
