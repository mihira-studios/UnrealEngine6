// Copyright Mihira Visual Labs Pvt Ltd.

// Pure lock-arbitration logic for the camera console's static take-mode control scheme (Doc 20 §5).
// Deliberately isolated from Slate/FKey/IInputProcessor/engine-input types: this header includes
// CoreMinimal.h ONLY, so qa-engineer can unit-test ResolveTakeControlMapping without hardware or an
// editor instance. Do NOT add InputCoreTypes.h or any Slate header here -- that would defeat the
// whole point of this pure/impure split (the impure shim is FCameraTakeRecordingContext).

#pragma once
#include "CoreMinimal.h"

enum class ETakeRotationAxis : uint8
{
	Pitch,
	Yaw,
	Roll
};

enum class ETakeChannelAction : uint8
{
	Idle,
	Dolly,
	Truck,
	Pitch,
	Yaw,
	Pedestal,
	Roll,
	FocusDistance,
	FocalLength
};

enum class ERotationDrive : uint8
{
	Manual,
	Held,
	AimLocked
};

/** Pure input snapshot, taken once at arm-time (Add-Take flow), immutable for the take's duration. */
struct FTakeControlLockState
{
	bool bFocusDistanceUnlocked = false;
	bool bFocalLengthUnlocked = false;
	bool bAimLockEnabled = false;   // only meaningful if bTargetDesignated is also true
	bool bTargetDesignated = false; // mirrors FCameraConsoleState::bEnableLookAtTracking at arm-time

	/** Operator's single reclaimed-axis pick. Consulted only when exactly one focus param is
	 *  active and aim-lock is off; ignored (moot) otherwise. */
	TOptional<ETakeRotationAxis> ReclaimedRotationAxis;
};

/** Pure output. */
struct FTakeControlMapping
{
	ETakeChannelAction LS_X = ETakeChannelAction::Truck;
	ETakeChannelAction LS_Y = ETakeChannelAction::Dolly;
	ETakeChannelAction RS_X = ETakeChannelAction::Yaw;
	ETakeChannelAction RS_Y = ETakeChannelAction::Pitch;
	ETakeChannelAction LB = ETakeChannelAction::Pedestal;
	ETakeChannelAction RB = ETakeChannelAction::Pedestal;
	ETakeChannelAction LT = ETakeChannelAction::Roll;
	ETakeChannelAction RT = ETakeChannelAction::Roll;

	ERotationDrive PitchDrive = ERotationDrive::Manual;
	ERotationDrive YawDrive = ERotationDrive::Manual;
	ERotationDrive RollDrive = ERotationDrive::Manual;

	/** True -> FocusSettings.FocusMethod = Tracking this frame. False -> Manual; if additionally
	 *  neither RS_Y nor LT/RT resolves to FocusDistance/FocalLength, hold-last-value (never write
	 *  ManualFocusDistance) -- matches the existing FocusMethod::Manual-never-Disabled precedent
	 *  already used throughout FCameraLiveOperationContext.cpp ("touch it, you own it"). */
	bool bAutofocusActive = false;
};

/** Resolves the static per-take channel->action mapping from a lock snapshot. Pure function, no
 *  side effects, safe to call every frame. See Doc 20 §5 for the algorithm this implements verbatim. */
FTakeControlMapping ResolveTakeControlMapping(const FTakeControlLockState& Locks);
