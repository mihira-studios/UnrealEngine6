// Copyright Mihira Visual Labs Pvt Ltd.

// Static take-mode recording overlay (Doc 20 §1/§3). Thin Slate/input shim over the pure
// arbitration in FTakeControlArbitration.h -- this class owns its own 6-entry channel accumulator
// (mirroring, never sharing, FCameraLiveOperationContext's array of the same shape), the
// FTakeControlLockState snapshot it was constructed with, and the actual per-frame writes to the
// actor. Pushed by the console panel's Add-Take -> Controller flow; pops itself the frame recording
// transitions from active to inactive (see Tick()).

#pragma once

#include "CoreMinimal.h"
#include "TheatreCameraContextStack.h"
#include "TakeMode/FTakeControlArbitration.h"

class UCineCameraComponent;

class FCameraTakeRecordingContext : public ITheatreCameraInputContext
{
public:
	FCameraTakeRecordingContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState, const FTakeControlLockState& InLockState);

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("FCameraTakeRecordingContext"); }

	// CORRECTION (orchestrator-caught, recorded in .crew/RUN-STATE-camera-console-take-mode.md):
	// the original task brief asked for LB/RB to be "always return true (key down)" for a
	// Pedestal-equivalent drive while separately saying not to override HandleKeyUpEvent -- those two
	// instructions contradict each other, since a continuous held-drive needs a key-up to know when
	// to stop. HandleKeyUpEvent IS now overridden, for exactly LB/RB's release, mirroring
	// FCameraLiveOperationContext's bFocusNear/bFocusFar hold-while-down pattern (see its
	// HandleKeyDownEvent/HandleKeyUpEvent pair) rather than the one-shot step the prior pass used.
	// Every OTHER key claimed by HandleKeyDownEvent below is still either a persistent per-frame
	// analog read (LS_X/LS_Y/RS_X/RS_Y/LT/RT, via HandleAnalogInputEvent, not key up/down at all) or
	// an intentional no-op swallow with no release-side state to clear -- so this override only
	// needs to handle LB/RB; everything else correctly falls through to the base class default
	// (return false).

private:
	UCineCameraComponent* GetCineCameraComponent() const;

	/** Sum of this frame's raw analog accumulator across every physical channel the resolved Mapping
	 *  currently routes to Action (0 if none). */
	float GetActionValue(const FTakeControlMapping& Mapping, ETakeChannelAction Action) const;

	void ApplyMotion(const FTakeControlMapping& Mapping, float DeltaTime);
	void ApplyOptics(const FTakeControlMapping& Mapping, float DeltaTime);

	/** LB/RB digital Pedestal-equivalent drive (Doc 20 §5 claim table), continuous while held --
	 *  applied every Tick() from bLBHeld/bRBHeld, exactly like FCameraLiveOperationContext's
	 *  bFocusNear/bFocusFar. FTakeControlMapping never reassigns LB/RB away from Pedestal for any
	 *  lock state (the arbitration algorithm only ever touches LS_X/LS_Y/RS_X/RS_Y/LT/RT), so this
	 *  stays a direct world-Z write rather than routed through ChannelAccum -- LB/RB are digital
	 *  buttons with no analog value to accumulate. RB increases/up, LB decreases/down, mirroring the
	 *  live rig's existing RT-increases/LT-decreases Pedestal convention (cancel, not add, if both
	 *  are held). Resolves Speed exactly the way ApplyMotion() does (GearSpeeds via
	 *  State->GearIndex) -- no separate rate constant. */
	void ApplyPedestalDrive(float DeltaTime);

	// Per-channel raw analog accumulator, zeroed at the end of every Tick() -- mirrors, never shares,
	// FCameraLiveOperationContext's ChannelAccum[6] of the same shape (indexed by EPhysicalChannel).
	float ChannelAccum[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };

	// LB/RB hold state (Gamepad_LeftShoulder / Gamepad_RightShoulder), set/cleared by
	// HandleKeyDownEvent/HandleKeyUpEvent, consumed continuously by ApplyPedestalDrive() every Tick().
	bool bLBHeld = false;
	bool bRBHeld = false;

	// Immutable input snapshot taken at arm-time (Add-Take flow). Not live-editable once armed --
	// "locked-at-setup" is literal (Doc 20 §3).
	FTakeControlLockState LockState;

	// Edge-trigger latch for auto-pop (Doc 20 §5's "MUST be edge-triggered, not a level check").
	// Starts false to match UTheatreCameraTake::bIsRecording()==false at arm-time -- a level check
	// here would pop this context on its very first Tick(), before any recording ever starts.
	bool bWasRecording = false;
};
