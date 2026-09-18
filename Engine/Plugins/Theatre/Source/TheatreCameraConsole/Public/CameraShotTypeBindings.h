// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Data-only description of the Shot sheet's shot-type presets and the key-binding table shown
// under them (Viewfinder redesign, Delivery-Aspect/Body-Sensor/.../Shot sheet set).
//
// FCameraLiveOperationContext::ApplyMovementAndRotation/ApplyOpticalChannels/HandleKeyDownEvent DO
// rewire actual gamepad behaviour per FCameraConsoleState::SelectedShotType while the Camera
// Console is open, by reading SelectedShotType (and, for the lock icons below,
// FCameraConsoleState::LockedBindings) directly, NOT by consulting this table's individual
// FShotBindingRow entries -- this table remains purely the Shot sheet's own display data, hand-kept
// in sync with the real wiring rather than driving it.
//
// Two distinct "doesn't do anything" states, per explicit user direction:
//  - Locked: the operator has toggled this SPECIFIC binding off via its lock icon (see BindingId
//    below) -- persists across shot-type switches for the same camera (FCameraConsoleState is
//    per-camera), since the point of a manual lock is "don't read this input right now", not
//    "don't read it for this one preset". Only rows with a non-empty BindingId get a lock icon
//    (SCameraSheetShot::BuildBindingTable) -- Record and the two speed-dial rows are not axes and
//    are never lockable.
//  - Disabled (bDisabled): the input is simply not meant for this shot type at all (e.g. Zolly's
//    R-stick, or Dolly In/Out's LB/RB) -- no lock icon, fixed by the preset, rendered distinctly
//    from a manual lock.

#include "CoreMinimal.h"

/** One row of the "KEY BINDINGS · <shot>" table. */
struct FShotBindingRow
{
	FString InputName;  // e.g. "L-Stick UP/DOWN"
	FText Action;        // e.g. "Dolly forward / back"
	FString AxisTag;    // e.g. "Y+/-", overridden to "locked"/"disabled" when locked/bDisabled
	bool bDisabled = false;
	/** True if this row differs from Free Operate's own binding for the same input -- drives the
	 *  violet-tinted "changed by the preset" row style vs. the neutral row style. */
	bool bChangedByPreset = false;
	/** Stable key into FCameraConsoleState::LockedBindings for this row's lock icon; NAME_None for
	 *  rows that don't get one (Record, the two speed dials -- neither is a camera axis). Shared
	 *  across all three shot types for the same physical control, e.g. "LStickY" always means L-Stick
	 *  UP/DOWN regardless of which preset is showing, so a lock set on one preset is still in effect
	 *  after switching to another. */
	FName BindingId;
};

/** One selectable entry in the Shot sheet's 3-card list. */
struct FShotTypeDefinition
{
	FName Id;
	FText DisplayName;
	FText Description;

	/** Full binding table for this shot type -- base rows plus this type's overrides already
	 *  merged in, so the Shot sheet can just render Bindings verbatim per selected shot. */
	TArray<FShotBindingRow> Bindings;
};

/** Static registry mirroring the design's SHOTS array. Not a class -- there is exactly one fixed
 *  set of shot types today, so a free function returning a static local array is simplest. */
inline const TArray<FShotTypeDefinition>& GetShotTypeDefinitions()
{
	static const TArray<FShotTypeDefinition> Defs = []()
	{
		auto Row = [](const FString& Input, const FText& Action, const FString& Axis, FName BindingId, bool bDisabled, bool bChanged)
		{
			FShotBindingRow R;
			R.InputName = Input;
			R.Action = Action;
			R.AxisTag = bDisabled ? TEXT("disabled") : Axis;
			R.bDisabled = bDisabled;
			R.bChangedByPreset = bChanged;
			R.BindingId = BindingId;
			return R;
		};

		// Shared across every preset -- D-Pad Up/Down steps rotation speed (R-stick rate), D-Pad
		// Left/Right steps movement speed (the existing Dolly/Truck/Pedestal gear), regardless of
		// shot type or the old-wiring D-pad hold-toggle system they replace while the console is open.
		// Not lockable (NAME_None) -- utility dials, not camera axes.
		auto SpeedRows = [&Row]() -> TArray<FShotBindingRow>
		{
			return {
				Row(TEXT("D-Pad UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindRotSpeed", "Rotation speed +/-"), TEXT("R-Speed"), NAME_None, false, false),
				Row(TEXT("D-Pad LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindMoveSpeed", "Movement speed +/-"), TEXT("M-Speed"), NAME_None, false, false),
			};
		};

		TArray<FShotTypeDefinition> Out;

		FShotTypeDefinition Free;
		Free.Id = TEXT("Free");
		Free.DisplayName = NSLOCTEXT("CameraShotTypeBindings", "ShotFree", "Free Operate");
		Free.Description = NSLOCTEXT("CameraShotTypeBindings", "ShotFreeDesc", "All axes free -- nothing is driven for you.");
		Free.Bindings = {
			Row(TEXT("L-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindDolly", "Dolly forward / back"), TEXT("Y+/-"), TEXT("LStickY"), false, false),
			Row(TEXT("L-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindTruck", "Truck left / right"), TEXT("X+/-"), TEXT("LStickX"), false, false),
			Row(TEXT("R-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindTilt", "Tilt up / down"), TEXT("Rot X"), TEXT("RStickY"), false, false),
			Row(TEXT("R-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindPan", "Pan left / right"), TEXT("Rot Z"), TEXT("RStickX"), false, false),
			Row(TEXT("LB / RB"), NSLOCTEXT("CameraShotTypeBindings", "BindRoll", "Roll left / right"), TEXT("Rot Y"), TEXT("LBRB"), false, false),
			Row(TEXT("LT / RT"), NSLOCTEXT("CameraShotTypeBindings", "BindPedestal", "Pedestal down / up"), TEXT("Z+/-"), TEXT("LTRT"), false, false),
			Row(TEXT("A"), NSLOCTEXT("CameraShotTypeBindings", "BindRecord", "Start / stop record"), TEXT("REC"), NAME_None, false, false),
		};
		Free.Bindings.Append(SpeedRows());
		Out.Add(Free);

		FShotTypeDefinition DollyInOut;
		DollyInOut.Id = TEXT("DollyInOut");
		DollyInOut.DisplayName = NSLOCTEXT("CameraShotTypeBindings", "ShotDolly", "Dolly In / Out");
		DollyInOut.Description = NSLOCTEXT("CameraShotTypeBindings", "ShotDollyDesc", "Same stick feel as Free Operate; LB/RB disabled.");
		DollyInOut.Bindings = {
			Row(TEXT("L-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindDolly", "Dolly forward / back"), TEXT("Y+/-"), TEXT("LStickY"), false, false),
			Row(TEXT("L-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindTruck", "Truck left / right"), TEXT("X+/-"), TEXT("LStickX"), false, false),
			Row(TEXT("R-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindTilt", "Tilt up / down"), TEXT("Rot X"), TEXT("RStickY"), false, false),
			Row(TEXT("R-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindPan", "Pan left / right"), TEXT("Rot Z"), TEXT("RStickX"), false, false),
			Row(TEXT("LB / RB"), NSLOCTEXT("CameraShotTypeBindings", "BindDisabled", "Not used for this shot"), TEXT(""), NAME_None, true, true),
			Row(TEXT("LT / RT"), NSLOCTEXT("CameraShotTypeBindings", "BindPedestal", "Pedestal down / up"), TEXT("Z+/-"), TEXT("LTRT"), false, false),
			Row(TEXT("A"), NSLOCTEXT("CameraShotTypeBindings", "BindRecord", "Start / stop record"), TEXT("REC"), NAME_None, false, false),
		};
		DollyInOut.Bindings.Append(SpeedRows());
		Out.Add(DollyInOut);

		FShotTypeDefinition Zolly;
		Zolly.Id = TEXT("Zolly");
		Zolly.DisplayName = NSLOCTEXT("CameraShotTypeBindings", "ShotZolly", "Zolly");
		Zolly.Description = NSLOCTEXT("CameraShotTypeBindings", "ShotZollyDesc", "Dolly + Truck as usual, R-stick disabled, LB/RB zoom.");
		Zolly.Bindings = {
			Row(TEXT("L-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindDolly", "Dolly forward / back"), TEXT("Y+/-"), TEXT("LStickY"), false, false),
			Row(TEXT("L-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindTruck", "Truck left / right"), TEXT("X+/-"), TEXT("LStickX"), false, false),
			Row(TEXT("R-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindDisabled", "Not used for this shot"), TEXT(""), NAME_None, true, true),
			Row(TEXT("R-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindDisabled", "Not used for this shot"), TEXT(""), NAME_None, true, true),
			Row(TEXT("LB / RB"), NSLOCTEXT("CameraShotTypeBindings", "BindZollyZoom", "Zoom out / in"), TEXT("Focal"), TEXT("LBRB"), false, true),
			Row(TEXT("LT / RT"), NSLOCTEXT("CameraShotTypeBindings", "BindPedestal", "Pedestal down / up"), TEXT("Z+/-"), TEXT("LTRT"), false, false),
			Row(TEXT("A"), NSLOCTEXT("CameraShotTypeBindings", "BindRecord", "Start / stop record"), TEXT("REC"), NAME_None, false, false),
		};
		Zolly.Bindings.Append(SpeedRows());
		Out.Add(Zolly);

		return Out;
	}();
	return Defs;
}
