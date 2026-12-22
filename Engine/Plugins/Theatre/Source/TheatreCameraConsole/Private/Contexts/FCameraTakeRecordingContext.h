// Copyright Mihira Visual Labs Pvt Ltd.

// Static take-mode recording overlay (Doc 20 §1/§3). Pushed by the console's Record button
// (SCameraConsoleViewfinder::OnRecordClicked) the instant a take is armed; pops itself the frame
// recording transitions from active to inactive (see Tick()).
//
// REWRITTEN (per explicit user request: "when I hit record ... my camera movement with the
// controller should be recorded into that take") to drive the actor with the EXACT SAME per-shot-
// type wiring FCameraLiveOperationContext uses (State->SelectedShotType -- Free/Dolly In-Out/Zolly,
// see CameraShotTypeBindings.h), instead of the old FTakeControlArbitration lock-based mapping
// (bFocusDistanceUnlocked/bFocalLengthUnlocked/bTargetDesignated/bAimLockEnabled), which predates
// the Shot Type feature and was never connected to it -- it silently repurposed LB/RB into a
// Pedestal-drive convenience regardless of what the operator's chosen shot type says those buttons
// do live. FTakeControlArbitration.h is no longer included or constructed from here; nothing else in
// the shipped build still calls into it. This is the literal fulfilment of this file's own long-
// standing intent ("same stick feel before and during a take", Doc 20 §4.2) that the old system
// never actually delivered.
//
// Duplicates (never shares) FCameraLiveOperationContext's ChannelAccum/bLBHeld/bRBHeld/rate-constant
// shape, matching this class's own established convention (its FocalRateMmPerSec/RollRateDegPerSec
// were already independently duplicated, not shared, before this rewrite).
// State->MovementSpeedMultiplier/RotationSpeedMultiplier/LockedBindings ARE shared (they live on
// FCameraConsoleState, not on either context) so a dial or lock set live carries over into the
// recording exactly.

#pragma once

#include "CoreMinimal.h"
#include "TheatreCameraContextStack.h"
#include "CameraConsoleState.h"

class UCineCameraComponent;

class FCameraTakeRecordingContext : public ITheatreCameraInputContext
{
public:
	FCameraTakeRecordingContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState);

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("FCameraTakeRecordingContext"); }

private:
	UCineCameraComponent* GetCineCameraComponent() const;
	/** Mirrors FCameraLiveOperationContext::GetChannelValue exactly (same duplicate-not-share
	 *  convention) -- joystick dead zone must apply the same during a recording as live. */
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

	/** Same fixed per-shot-type mapping as FCameraLiveOperationContext::ApplyMovementAndRotation --
	 *  L-stick/triggers identical across every shot type (no Truck lock, per explicit user
	 *  direction); R-stick disabled entirely for Zolly; LB/RB drive Roll (Free), nothing (Dolly
	 *  In/Out), or are read by ApplyOptics for zoom (Zolly). Manual per-binding locks
	 *  (State->LockedBindings) apply here too. */
	void ApplyMotion(float DeltaTime);
	/** Mirrors FCameraLiveOperationContext::ApplyLookLockOffset exactly (same duplicate-not-share
	 *  convention as everything else in this class) -- "same stick feel before and during a take"
	 *  must include the Look Lock offset staying live during a recording too. */
	void ApplyLookLockOffset();
	/** Mirrors FCameraLiveOperationContext::ApplyFocusLockDistance exactly (same duplicate-not-share
	 *  convention) -- the aperture/DOF-blur fix must apply during a recording too, not just live;
	 *  same for State->bSmoothFocus's rack-instead-of-snap easing on a target switch. */
	void ApplyFocusLockDistance(float DeltaTime);
	/** Mirrors the self-heal block inside FCameraLiveOperationContext::ApplyFocusNearFar exactly
	 *  (same duplicate-not-share convention) -- Manual-mode focus distance needs the same
	 *  protection against an external USD-resync stomp during a recording as it does live. */
	void ApplyManualFocusSelfHeal();
	/** Mirrors FCameraLiveOperationContext::ApplyCameraShake exactly (same duplicate-not-share
	 *  convention) -- shake stays active during a recording too, same reasoning as
	 *  ApplyLookLockOffset above. */
	void ApplyCameraShake(float DeltaTime);

	/** Mirrors FCameraLiveOperationContext::ClampToAxisLimits exactly (same duplicate-not-share
	 *  convention as everything else in this class) -- anchored to THIS take's own BaseLocation/
	 *  BaseRotation (captured in the constructor, i.e. wherever the camera was the instant recording
	 *  armed), not whatever the live-operation context's anchor was. Each take gets its own travel
	 *  range from its own start mark, which is the more useful shape for a repeatable move. */
	void ClampToAxisLimits(FRotator& Rot, FVector& NewLocation) const;

	// Per-channel raw analog accumulator, zeroed at the end of every Tick() -- mirrors, never shares,
	// FCameraLiveOperationContext's ChannelAccum[6] of the same shape (indexed by EPhysicalChannel).
	float ChannelAccum[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };

	// Axis-limit anchor, captured once in the constructor -- see ClampToAxisLimits above.
	FVector BaseLocation = FVector::ZeroVector;
	FRotator BaseRotation = FRotator::ZeroRotator;

	// Mirrors FCameraLiveOperationContext::ShakeTimeAccumulator exactly.
	float ShakeTimeAccumulator = 0.f;

	// LB/RB held -- same per-shot-type interpretation as FCameraLiveOperationContext's bLBHeld/
	// bRBHeld (Roll for Free, unused for Dolly In/Out, zoom for Zolly).
	bool bLBHeld = false;
	bool bRBHeld = false;

	// Edge-trigger latch for auto-pop (Doc 20 §5's "MUST be edge-triggered, not a level check").
	// Starts false to match UTheatreCameraTake::bIsRecording()==false at arm-time -- a level check
	// here would pop this context on its very first Tick(), before any recording ever starts.
	bool bWasRecording = false;
	/** Edge-detects a countdown that ends without recording (cancel) -- see Tick. */
	bool bWasCountingDown = false;
};
