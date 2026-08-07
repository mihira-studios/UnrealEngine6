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

class AActor;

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

	/** Default "Room" (index 1 of the unchanged 5-step GearSpeeds/GearNames table). */
	int32 GearIndex = 1;

	/** Mirror of ACineCameraActor::LookatTrackingSettings.bEnableLookAtTracking, kept here so the
	 *  HUD can read tracking state every frame without reaching into the actor. */
	bool bEnableLookAtTracking = false;

	/** e.g. the resolved prim name being tracked, or "Fixed Point" — feeds the HUD's
	 *  "TRACKING -> <name>" line. Empty when bEnableLookAtTracking is false. */
	FString TrackingTargetDescription;

	TWeakObjectPtr<AActor> CameraActor;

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
	}
};
