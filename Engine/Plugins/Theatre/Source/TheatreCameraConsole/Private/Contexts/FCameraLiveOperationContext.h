// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// The unified, always-resident root camera input context. Replaces the deleted
// FCameraInputHandlerBase + FCameraInputHandler_LayoutB/_LayoutC (Task A). Ports their
// movement/rotation/recording/focus-near-far/axis-lock/horizontal-lock/recentre logic verbatim
// (Doc 19 §1.2), and adds the dynamic 10-logical-param / 6-physical-channel rebind system
// (Doc 14 §4) plus manual-override-on-touch for native look-at tracking (Doc 15 §2).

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
	// --- Priority order for the rebind algorithm (Doc 14 §4.3), fixed, lowest index = claimed
	// first when a channel frees up. ---
	static const TArray<ELogicalParam>& GetPriorityOrder();

	// --- The rebind algorithm (task-prompt-corrected version of Doc 14 §4.5) ---
	// Rising edge (button pressed): try to hold whatever Channel currently drives, vacating EVERY
	// channel mapped to that param (not just Channel) -- the correction that matters for the
	// default LT/RT-both-Pedestal pairing.
	void OnHoldToggleOn(EPhysicalChannel Channel);
	// Falling edge (button released): un-hold whatever THIS button's press actually held, per
	// HeldParamByToggleChannel -- NOT whatever Channel is currently assigned to (it may have been
	// reassigned to something else entirely in the meantime).
	void OnHoldToggleOff(EPhysicalChannel Channel);

	// Highest-priority param not currently Held and not currently occupying any channel. Unset if
	// none remain.
	TOptional<ELogicalParam> FindHighestPriorityEligibleParam() const;

	// --- Per-frame routing helpers ---
	float GetChannelValue(EPhysicalChannel Channel) const { return ChannelAccum[static_cast<uint8>(Channel)]; }
	// Sum of raw analog across every channel currently assigned to Param this frame (0 if none /
	// held). Pedestal-only exception (complementary trigger pairing) is handled by the caller,
	// not here.
	float GetParamValue(ELogicalParam Param) const;
	float GetPedestalValue() const;

	void ApplyMovementAndRotation(float DeltaTime);
	void ApplyOpticalChannels(float DeltaTime);
	void ApplyFocusNearFar(float DeltaTime);

	/** True whenever the Camera Console is open at all (any shot type, including "Free"). Gates the
	 *  choice between the two ENTIRE wiring schemes: the old dynamic 10-param/6-channel rebind +
	 *  hold-toggle system (Assignment-driven, GetParamValue) used outside the console, vs. a simple,
	 *  FIXED direct channel->param mapping used while it's open (LS_Y=Dolly, LS_X=Truck, RS_Y=Tilt,
	 *  RS_X=Pan, LT/RT=Pedestal, LB/RB repurposed per shot type -- roll/disabled/zoom) -- per explicit
	 *  user request, the hold-toggle/gear-chord system felt "buggy" once gamepad input actually
	 *  started reaching the console (see FTheatreCameraConsoleModule::OpenConsoleForCamera's
	 *  selection fix), because reassigning which stick drives what is exactly the kind of surprise a
	 *  shot-type preset is supposed to prevent. Plain scene-camera operation (console closed) is
	 *  completely untouched. Each of ApplyMovementAndRotation/ApplyOpticalChannels/HandleKeyDownEvent
	 *  reads State->SelectedShotType directly (not a shared helper) once this gate is true, since the
	 *  per-type differences no longer reduce to one shared "is it non-Free" boolean the way the
	 *  earlier Truck-rail-lock/Focal-lock design did. */
	bool IsConsoleWiringActive() const;

	// Manual-override-on-touch (Doc 15 §2): the instant a nonzero value lands on a channel
	// currently driving Pan/Tilt/Roll, disable live look-at tracking and hand control back to the
	// manual stick path -- mirrors the existing "touch focus, own focus" precedent verbatim.
	void OverrideTrackingOnTouchIfNeeded(float PanValue, float TiltValue, float RollValue);

	float GetSpeedMultiplier() const { return GearSpeeds[FMath::Clamp(State->GearIndex, 0, NumGears - 1)]; }
	void StepGear(int32 Delta);

	/** Console-wiring-only rotation-speed dial (D-Pad Up/Down), independent of the movement gear
	 *  above (D-Pad Left/Right, reuses StepGear/State->GearIndex directly -- the same "how fast"
	 *  concept already existed for translation, so Pan/Tilt gets its own instance of it rather than a
	 *  differently-shaped mechanism). Reuses the SAME GearSpeeds table for consistency. Backed by
	 *  State->RotationGearIndex (shared, not a private member here) so FCameraTakeRecordingContext
	 *  reads/drives the identical dial -- "same stick feel before and during a take". */
	float GetRotationSpeedMultiplier() const { return GearSpeeds[FMath::Clamp(State->RotationGearIndex, 0, NumGears - 1)]; }
	void StepRotationGear(int32 Delta) { State->RotationGearIndex = FMath::Clamp(State->RotationGearIndex + Delta, 0, NumGears - 1); }

	UCineCameraComponent* GetCineCameraComponent() const;

	// --- Ported verbatim from FCameraInputHandlerBase / FCameraInputHandler_LayoutB ---
	static constexpr int32 NumGears = 5;
	static constexpr float GearSpeeds[NumGears] = { 0.25f, 1.f, 3.f, 8.f, 20.f };
	static constexpr const TCHAR* GearNames[NumGears] = { TEXT("Close-up"), TEXT("Room"), TEXT("Set"), TEXT("Wide"), TEXT("Open") };

	bool bAxisLocked = false;          // R3 toggle: Pan/Tilt snaps to dominant axis only
	bool bHorizontalMovement = false;  // Share toggle: Dolly/Truck locked to world XY plane
	bool bFocusNear = false;           // X held: decrease focus distance
	bool bFocusFar = false;            // Y held: increase focus distance
	float FocusDebugTimer = 0.f;       // counts down after focus buttons released to hide debug plane

	bool bSpecialRightDown = false;    // Gamepad_Special_Right currently held -- gear-chord modifier
										// (old-wiring only; unreachable while the console is open)

	// New console-wiring-only state: LB/RB held. Interpretation is entirely per-shot-type (see
	// ApplyMovementAndRotation for Roll, ApplyOpticalChannels for zoom) -- Free: RB/LB = roll
	// right/left; Dolly In/Out: unused (disabled); Zolly: RB/LB = zoom in/out. Harmless booleans
	// outside the console (never read there).
	bool bLBHeld = false;
	bool bRBHeld = false;

	// Per-channel raw analog accumulator, zeroed at the end of every Tick() (mirrors the old
	// MovementInput/CameraInput accumulate-then-zero shape, generalized to all 6 channels).
	float ChannelAccum[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };

	// Persistent hold-toggle state per physical channel (press-to-hold-on / press-again-to-release,
	// matching bAxisLocked's idiom -- NOT momentary).
	bool bToggleOn[6] = { false, false, false, false, false, false };

	// What OnHoldToggleOn(Channel) actually held, recorded at ON-time, so OnHoldToggleOff(Channel)
	// un-holds the correct param even if Channel has since been reassigned to something else.
	TMap<EPhysicalChannel, ELogicalParam> HeldParamByToggleChannel;

	// HUD overlay -- module-owned singleton (Doc 17 §1.1's "created once and reused"); this context
	// just mounts/unmounts it and points it at its own State on activation.
	TSharedPtr<SCameraHudOverlay> HudOverlay;

	FTheatreCameraContextStack ContextStack;
};
