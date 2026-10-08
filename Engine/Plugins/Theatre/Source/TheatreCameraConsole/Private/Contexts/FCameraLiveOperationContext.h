// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// The unified, always-resident root camera input context. Replaces the deleted
// FCameraInputHandlerBase + FCameraInputHandler_LayoutB/_LayoutC (Task A). Ports their
// movement/rotation/recording/focus-near-far/axis-lock/horizontal-lock/recentre logic verbatim
// (Doc 19 §1.2), plus manual-override-on-touch for native look-at tracking (Doc 15 §2).
//
// Per explicit user request: the dynamic 10-logical-param / 6-physical-channel rebind system
// (Doc 14 §4) that used to drive plain scene-camera operation whenever the console was closed is
// REMOVED, not just bypassed -- it let a stray LB/RB press silently steal LS_X off Truck onto
// Roll, and because FCameraConsoleState is looked up and reused per actor
// (FTheatreCameraConsoleModule::GetOrCreateState), that reassignment then persisted across every
// future selection of that camera. The same FIXED, non-reassignable "Free" shot-type wiring the
// console already used for its own Free preset is now what drives the camera OUTSIDE the console
// too (IsConsoleWiringActive() false), unconditionally -- left stick is always dolly/truck, right
// stick always pan/tilt, no gesture can ever reassign it. Console-open behavior (any shot type,
// including a REAL Free) is untouched: this only replaces what used to run outside it.
// FCameraConsoleState::Assignment/HeldParams still exist and are still read (SCameraHudOverlay's
// display), just never mutated by this context any more -- they sit at their construction-time
// default, which already matches this fixed mapping exactly.

#include "CoreMinimal.h"
#include "TheatreCameraContextStack.h"
#include "CameraConsoleState.h"

class SCameraHudOverlay;
class UCineCameraComponent;

/**
 * Root camera input context — always resident from camera selection to deselection. Owns the
 * FTheatreCameraContextStack that the console panel pushes/pops transient overlay contexts onto
 * (FCameraMenuNavContext, FCameraTargetPickContext).
 */
class FCameraLiveOperationContext : public ITheatreCameraInputContext
{
public:
	FCameraLiveOperationContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState);
	virtual ~FCameraLiveOperationContext() override;

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("FCameraLiveOperationContext"); }

	// Mounts/unmounts the HUD overlay (Doc 17 §1.1) — present exactly while this root context is
	// the resident context for a selected camera, regardless of transient overlays on top of it.
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;

	/** The overlay-context stack this root owns; the console panel pushes/pops onto it via the
	 *  owning module (FTheatreCameraConsoleModule::PushOverlayContext/PopOverlayContext). */
	FTheatreCameraContextStack& GetContextStack() { return ContextStack; }

private:
	// --- Per-frame routing helpers ---
	/** Per explicit user request: joystick dead zone (Advanced Settings sheet, State->
	 *  LeftStickDeadZone/RightStickDeadZone) -- applied here, at the single read point every other
	 *  method in this class already goes through, rather than in HandleAnalogInputEvent, so it
	 *  covers every consumer uniformly regardless of how many raw events accumulated into
	 *  ChannelAccum this frame. LT/RT (triggers) pass through untouched -- see
	 *  CameraConsoleState.h's ApplyStickDeadZone comment for why. */
	float GetChannelValue(EPhysicalChannel Channel) const
	{
		const float Raw = ChannelAccum[static_cast<uint8>(Channel)];
		switch (Channel)
		{
		case EPhysicalChannel::LS_X:
		case EPhysicalChannel::LS_Y:
			return ApplyStickDeadZone(Raw, State->LeftStickDeadZone);
		case EPhysicalChannel::RS_X:
		case EPhysicalChannel::RS_Y:
			return ApplyStickDeadZone(Raw, State->RightStickDeadZone);
		default:
			return Raw;
		}
	}

	void ApplyMovementAndRotation(float DeltaTime);
	void ApplyFocusNearFar(float DeltaTime);

	/** Per explicit user request (offset sliders "not updating the look lock position"): recomputes
	 *  Cine->LookatTrackingSettings.RelativeOffset EVERY TICK from the tracked target's LIVE
	 *  bounding-box centre plus the 3 operator offset sliders (State->LookLockOffsetForward/Right/
	 *  UpCm), instead of relying solely on SCameraSheetFocus's one-shot write when a slider changes.
	 *  Two reasons this belongs here, not just there: it removes any dependency on exactly when a
	 *  Slate callback's write reaches the live actor relative to this Tick, and it keeps the aim
	 *  point correct as an ANIMATING target's bounding box changes shape frame to frame, not just
	 *  when the operator touches a slider. No-op if Look Lock is off or the target is invalid. */
	void ApplyLookLockOffset();

	/** Per explicit user request ("Aperture is not working when doing a focus lock on a character"):
	 *  the console's pilot mechanism never calls GetCameraView(), so
	 *  UCineCameraComponent::UpdateCameraLens() -- where the ENGINE would normally recompute focus
	 *  distance from FocusSettings.TrackingFocusSettings.ActorToTrack every frame -- never runs (the
	 *  same gap TheatreCameraTake.cpp's own FCameraCaptureWorker::SampleCamera comment documents for
	 *  CurrentFocusDistance). ApplyFocusLock correctly sets FocusMethod=Tracking, but nothing was
	 *  ever updating ManualFocusDistance to match it -- and ManualFocusDistance is exactly what
	 *  SyncDepthOfFieldPreviewVolume/the DOF blur/the Advanced Settings debug planes all read (the
	 *  one focus-distance field that DOES work correctly in Manual mode, since the Lens pill's Focus
	 *  dial writes it directly), so the aperture blur was computing off a stale, frozen distance for
	 *  as long as Focus Lock was on. This recomputes it every tick instead, measured to the target's
	 *  bounding-box CENTRE (not its pivot -- same reasoning as Look Lock's own aim point). Guarded on
	 *  FocusMethod still being Tracking (not just State->bFocusLocked) and called BEFORE
	 *  ApplyFocusNearFar, so a manual X/Y focus-distance touch this same frame still wins and
	 *  correctly falls back to Manual, matching the existing "touch focus, own focus" precedent.
	 *  Per a later explicit user request, takes DeltaTime now: while State->bSmoothFocus is on, a
	 *  switch to a different tracked target racks focus (a critically damped S-curve spring on the
	 *  offset from the new target's live distance -- see State->FocusRackOffset) instead of snapping. */
	void ApplyFocusLockDistance(float DeltaTime);

	/** Per explicit user request: an independent camera-shake layer (CameraShakePresets.h --
	 *  handheld, etc.). SETS (never adds to) the bound camera's UCineCameraComponent RELATIVE
	 *  transform every tick from FMath::PerlinNoise1D, rather than adding an offset to the ACTOR's
	 *  world transform ApplyMovementAndRotation/Look Lock/Zolly all drive -- the component's local
	 *  transform is untouched by every other system in this plugin, so this can never accumulate/
	 *  drift regardless of tick order, and never fights any of the other three systems. Zeroes the
	 *  component's relative transform (idempotently) when shake is disabled, rather than leaving a
	 *  stale offset stuck on the camera. */
	void ApplyCameraShake(float DeltaTime);

	/**
	 * Per explicit user request: State->AxisLimits (Advanced Settings sheet's per-axis lock icons +
	 * ranges) now actually clamps movement instead of being UI-only state. Anchored to BaseLocation/
	 * BaseRotation -- the actor's transform captured once, when this context activates (constructor)
	 * -- so an enabled axis limit means "how far this can travel/rotate FROM WHERE OPERATION STARTED
	 * this session", the same shape a physical dolly/pan-tilt rig with a fixed range has. Pan/Tilt/
	 * Roll clamp the rotation delta via FindDeltaAngleDegrees (wrap-safe). Dolly/Truck/Pedestal
	 * clamp by decomposing NewLocation's displacement from BaseLocation onto the BASE yaw's
	 * forward/right plus world-up -- an orthonormal basis, so the decompose+reclamp+recombine is
	 * exact regardless of how much panning happened along the way, not an approximation. Axis-limit
	 * ranges are authored in degrees (Pan/Tilt/Roll) or METRES (Dolly/Truck/Pedestal, hence the
	 * *100 -> cm here) to match the Advanced Settings sheet's own units.
	 */
	void ClampToAxisLimits(FRotator& Rot, FVector& NewLocation) const;

	/** True whenever the Camera Console is open at all (any shot type, including "Free"). Chooses
	 *  which ShotType the FIXED direct channel->param mapping (LS_Y=Dolly, LS_X=Truck, RS_Y=Tilt,
	 *  RS_X=Pan, LT/RT=Pedestal, LB/RB repurposed per shot type -- roll/disabled/zoom) reads: the
	 *  console's own State->SelectedShotType while it's open, or a hardcoded "Free" while it's
	 *  closed (see the class comment up top) -- the mapping itself is identical either way and
	 *  unconditional; this only picks which ShotType name feeds it. Each of
	 *  ApplyMovementAndRotation/ApplyOpticalChannels/HandleKeyDownEvent reads State->SelectedShotType
	 *  directly (not a shared helper) once console-open, since the per-type differences no longer
	 *  reduce to one shared "is it non-Free" boolean the way the earlier Truck-rail-lock/Focal-lock
	 *  design did. */
	bool IsConsoleWiringActive() const;

	/** Per explicit user report ("recording with Follow enabled plays back jittery, Look Lock
	 *  plays back fine"): true while a REAL recorded take is actively driving this camera's
	 *  transform via UTheatreTimeline's stage playback (Playing, not recording, and this camera has
	 *  an active take with a non-empty TakeFilePath) -- i.e. exactly when Follow's own live
	 *  re-computation would otherwise fight the baked/recorded curve for control of the same
	 *  transform every tick. Look Lock's native re-aim doesn't need this guard: it always converges
	 *  to the SAME live-target-derived rotation the recording itself was a sample of, so fighting is
	 *  a no-op. Follow's FollowOffset is anchored to wherever THIS review session (re)selected the
	 *  camera, which is generally a DIFFERENT anchor than the original recording used -- so its live
	 *  curve and the recorded curve are two genuinely different (if each individually smooth)
	 *  trajectories, and alternating between them frame to frame is what reads as jitter. */
	bool IsCameraTakeCurrentlyPlayingBack() const;

	// Manual-override-on-touch (Doc 15 §2): the instant a nonzero value lands on a channel
	// currently driving Pan/Tilt/Roll, disable live look-at tracking and hand control back to the
	// manual stick path -- mirrors the existing "touch focus, own focus" precedent verbatim.
	void OverrideTrackingOnTouchIfNeeded(float PanValue, float TiltValue, float RollValue);

	/** Movement speed dial (D-Pad Left/Right): +-0.25x per press, clamped to [0.2, 5] -- per explicit
	 *  user request, a capped-at-5x multiplier against the fixed 200cm/s base (see
	 *  CameraConsoleState.h's field comment). */
	void StepMovementSpeed(int32 Delta) const { State->MovementSpeedMultiplier = FMath::Clamp(State->MovementSpeedMultiplier + Delta * 0.25f, 0.2f, 5.f); }

	/** Rotation speed dial (D-Pad Up/Down): +-0.25x per press, clamped to [0.2, 5] -- same shape as
	 *  StepMovementSpeed above, against the fixed 60deg/sec Pan/Tilt base rate. */
	void StepRotationSpeed(int32 Delta) const { State->RotationSpeedMultiplier = FMath::Clamp(State->RotationSpeedMultiplier + Delta * 0.25f, 0.2f, 5.f); }

	UCineCameraComponent* GetCineCameraComponent() const;

	bool bAxisLocked = false;          // R3 toggle: Pan/Tilt snaps to dominant axis only
	bool bHorizontalMovement = false;  // Share toggle: Dolly/Truck locked to world XY plane
	bool bFocusNear = false;           // X held: decrease focus distance
	bool bFocusFar = false;            // Y held: increase focus distance
	float FocusDebugTimer = 0.f;       // counts down after focus buttons released to hide debug plane

	// LB/RB held. Interpretation is entirely per-shot-type (see ApplyMovementAndRotation for Roll,
	// ApplyOpticalChannels for zoom) -- Free: RB/LB = roll right/left; Dolly In/Out: unused
	// (disabled); Zolly: RB/LB = zoom in/out.
	bool bLBHeld = false;
	bool bRBHeld = false;

	// Per-channel raw analog accumulator, zeroed at the end of every Tick() (mirrors the old
	// MovementInput/CameraInput accumulate-then-zero shape, generalized to all 6 channels).
	float ChannelAccum[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };

	// Anchor for ClampToAxisLimits above -- captured once in the constructor, never updated, so the
	// operating range stays fixed to wherever the camera was at the start of this selection session
	// regardless of how far pan/dolly/etc. have since carried it.
	FVector BaseLocation = FVector::ZeroVector;
	FRotator BaseRotation = FRotator::ZeroRotator;

	// Steadily-incrementing input to FMath::PerlinNoise1D for ApplyCameraShake -- only advances while
	// shake is enabled; where it pauses/resumes doesn't matter since Perlin noise has no
	// discontinuity at any input value.
	float ShakeTimeAccumulator = 0.f;

	// HUD overlay -- module-owned singleton (Doc 17 §1.1's "created once and reused"); this context
	// just mounts/unmounts it and points it at its own State on activation.
	TSharedPtr<SCameraHudOverlay> HudOverlay;

	FTheatreCameraContextStack ContextStack;
};
