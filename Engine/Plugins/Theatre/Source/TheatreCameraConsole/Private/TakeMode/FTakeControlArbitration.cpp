// Copyright Mihira Visual Labs Pvt Ltd.

#include "TakeMode/FTakeControlArbitration.h"

namespace
{
	ETakeChannelAction ActionForAxis(ETakeRotationAxis Axis)
	{
		switch (Axis)
		{
		case ETakeRotationAxis::Pitch: return ETakeChannelAction::Pitch;
		case ETakeRotationAxis::Yaw:   return ETakeChannelAction::Yaw;
		case ETakeRotationAxis::Roll:  return ETakeChannelAction::Roll;
		default:                       return ETakeChannelAction::Idle;
		}
	}

	// Sets exactly the one rotation drive matching Axis back to Manual -- the other two are left as
	// whatever the caller already set them to (Held, per the branch this is called from).
	void SetDriveManual(FTakeControlMapping& Mapping, ETakeRotationAxis Axis)
	{
		switch (Axis)
		{
		case ETakeRotationAxis::Pitch: Mapping.PitchDrive = ERotationDrive::Manual; break;
		case ETakeRotationAxis::Yaw:   Mapping.YawDrive = ERotationDrive::Manual; break;
		case ETakeRotationAxis::Roll:  Mapping.RollDrive = ERotationDrive::Manual; break;
		default: break;
		}
	}
}

FTakeControlMapping ResolveTakeControlMapping(const FTakeControlLockState& Locks)
{
	FTakeControlMapping Mapping; // defaults: see FTakeControlArbitration.h -- all rotation drives
	                             // Manual, bAutofocusActive false.

	const int32 NumFocusActive = (Locks.bFocusDistanceUnlocked ? 1 : 0) + (Locks.bFocalLengthUnlocked ? 1 : 0);

	// --- Rotation disposition ---
	if (Locks.bAimLockEnabled && Locks.bTargetDesignated)
	{
		Mapping.PitchDrive = ERotationDrive::AimLocked;
		Mapping.YawDrive = ERotationDrive::AimLocked;
		Mapping.RollDrive = ERotationDrive::AimLocked;
		Mapping.RS_X = ETakeChannelAction::Idle;
		Mapping.RS_Y = ETakeChannelAction::Idle;
		Mapping.LT = ETakeChannelAction::Idle; // may be overwritten by the optics claim below
		Mapping.RT = ETakeChannelAction::Idle;
	}
	else if (NumFocusActive >= 1)
	{
		// All three rotation axes freeze, unconditionally, the instant any one focus param is
		// unlocked.
		Mapping.PitchDrive = ERotationDrive::Held;
		Mapping.YawDrive = ERotationDrive::Held;
		Mapping.RollDrive = ERotationDrive::Held;
		Mapping.RS_X = ETakeChannelAction::Idle;
		Mapping.RS_Y = ETakeChannelAction::Idle;

		if (NumFocusActive == 1 && Locks.ReclaimedRotationAxis.IsSet())
		{
			const ETakeRotationAxis Axis = Locks.ReclaimedRotationAxis.GetValue();
			SetDriveManual(Mapping, Axis);
			// Triggers repurposed to the chosen axis.
			Mapping.LT = ActionForAxis(Axis);
			Mapping.RT = ActionForAxis(Axis);
		}
		else
		{
			// Default Roll-via-triggers suspended too; NumFocusActive==2 always overwrites this in
			// the optics claim below regardless.
			Mapping.LT = ETakeChannelAction::Idle;
			Mapping.RT = ETakeChannelAction::Idle;
		}
	}
	// else: NumFocusActive == 0 and aim-lock off -> rotation defaults stand untouched.

	// --- Optics claim (independent of, and evaluated AFTER, the rotation branch -- runs even under
	// AimLock; rotation is already fully spoken for there, so triggers are free either way). ---
	if (NumFocusActive == 1)
	{
		Mapping.RS_Y = Locks.bFocusDistanceUnlocked ? ETakeChannelAction::FocusDistance : ETakeChannelAction::FocalLength;
		Mapping.RS_X = ETakeChannelAction::Idle;
	}
	else if (NumFocusActive == 2)
	{
		// Priority: distance takes the stick.
		Mapping.RS_Y = ETakeChannelAction::FocusDistance;
		Mapping.RS_X = ETakeChannelAction::Idle;
		// Focal takes the triggers, unconditionally -- overwrites whatever the rotation branch set,
		// even under aim-lock. Named edge case (Doc 20 §5): the reclaim-one-rotation-axis-via-triggers
		// affordance becomes unreachable in this configuration. This is correct per the algorithm as
		// stated -- do not special-case it away.
		Mapping.LT = ETakeChannelAction::FocalLength;
		Mapping.RT = ETakeChannelAction::FocalLength;
	}

	Mapping.bAutofocusActive = (NumFocusActive == 0) && Locks.bTargetDesignated;

	return Mapping;
}
