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

	/** Per explicit user request: non-empty means this row DIMS/DISABLES with this text as its
	 *  AxisTag whenever FCameraConsoleState::bLookLocked is true -- Look Lock's native per-frame
	 *  tracking is driving this axis instead, so manual input on it is a dead no-op (see
	 *  FCameraLiveOperationContext::ApplyMovementAndRotation), and the row must say so rather than
	 *  silently doing nothing. Live (SCameraSheetShot::BuildBindingTable reads bLookLocked via a
	 *  _Lambda, not baked in here), driven purely by the lock -- NOT by which target is selected or
	 *  by Focus Lock, both of which stay unaffected. Empty => this row is never affected by Look Lock. */
	FText LookLockOverrideNote;

	/** Per explicit user request: non-empty means this row's Action text becomes this while
	 *  bLookLocked is true, WITHOUT dimming/disabling the row -- e.g. Zolly's L-Stick UP/DOWN gains a
	 *  second job (the dolly-zoom equation) instead of losing its first. A row is either
	 *  disabled-with-a-note (LookLockOverrideNote) or given-a-different-job (this), never both. */
	FText LookLockOverrideAction;
};

/** Sets Rows[i].LookLockOverrideNote (and, if given, LookLockOverrideAction) on the row matching Id --
 *  by BindingId rather than a fragile array index, since GetShotTypeDefinitions' own row order isn't
 *  meant to be load-bearing for callers. No-op (silently) if Id isn't found -- callers pass literal
 *  BindingIds already used two lines above when authoring the same row, so a mismatch here is a typo
 *  worth catching in review, not something to assert over. */
inline void SetLookLockOverride(TArray<FShotBindingRow>& Rows, FName Id, const FText& Note, const FText& Action = FText())
{
	for (FShotBindingRow& Row : Rows)
	{
		if (Row.BindingId == Id)
		{
			Row.LookLockOverrideNote = Note;
			Row.LookLockOverrideAction = Action;
			return;
		}
	}
}

/** One selectable entry in the Shot sheet's 3-card list. */
struct FShotTypeDefinition
{
	FName Id;
	FText DisplayName;
	FText Description;

	/** Style-set key for this shot type's icon (e.g. "Theatre.Icons.Move") -- an FName, not a
	 *  brush pointer, so this data-only header (CoreMinimal.h alone) never has to include Slate/
	 *  FTheatreAppStyle; callers resolve it via FTheatreAppStyle::Get().GetBrush(IconStyleKey).
	 *  Per explicit user request: shown next to the DisplayName on each of the Shot sheet's 3 cards,
	 *  and in place of the DisplayName text entirely on the console's own "Shot" pill. */
	FName IconStyleKey;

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
			// Per explicit user request: a disabled row never writes anything next to the key --
			// "Not used for this shot" belongs ONLY on the right (SCameraSheetShot::BuildBindingTable),
			// never duplicated into the Action column too. Callers below no longer need to (and
			// shouldn't) pass that text as Action for a disabled row; this is the single point of
			// truth so it can't drift back.
			R.Action = bDisabled ? FText::GetEmpty() : Action;
			R.AxisTag = Axis;
			R.bDisabled = bDisabled;
			R.bChangedByPreset = bChanged;
			R.BindingId = BindingId;
			return R;
		};

		// Shared across every preset -- D-Pad Up/Down steps rotation speed (R-stick rate), D-Pad
		// Left/Right steps movement speed (the existing Dolly/Truck/Pedestal gear), regardless of
		// shot type or the old-wiring D-pad hold-toggle system they replace while the console is open.
		// Not lockable (NAME_None) -- utility dials, not camera axes.
		//
		// bRotationDialOverridden (per explicit user request): Free/Dolly In-Out pass true so the
		// D-Pad UP/DOWN row ALSO shows "overridden by tracking" under Look Lock -- rotation speed only
		// ever affected R-Stick's rate, which Look Lock already zeroes, so the dial itself is moot.
		// Zolly passes false: its R-Stick is unconditionally disabled by the PRESET regardless of
		// tracking, so the dial is already moot there with or without Look Lock -- no NEW note needed.
		auto SpeedRows = [&Row](bool bRotationDialOverridden) -> TArray<FShotBindingRow>
		{
			FShotBindingRow RotSpeedRow = Row(TEXT("D-Pad UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindRotSpeed", "Rotation speed +/-"), TEXT("R-Speed"), NAME_None, false, false);
			if (bRotationDialOverridden)
			{
				RotSpeedRow.LookLockOverrideNote = NSLOCTEXT("CameraShotTypeBindings", "OverrideTracking", "These are now overridden by tracking.");
			}
			return {
				RotSpeedRow,
				Row(TEXT("D-Pad LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindMoveSpeed", "Movement speed +/-"), TEXT("M-Speed"), NAME_None, false, false),
			};
		};

		TArray<FShotTypeDefinition> Out;

		FShotTypeDefinition Free;
		Free.Id = TEXT("Free");
		Free.DisplayName = NSLOCTEXT("CameraShotTypeBindings", "ShotFree", "Free Operate");
		Free.Description = NSLOCTEXT("CameraShotTypeBindings", "ShotFreeDesc", "All axes free -- nothing is driven for you.");
		Free.IconStyleKey = TEXT("Theatre.Icons.Move");
		Free.Bindings = {
			Row(TEXT("L-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindDolly", "Dolly forward / back"), TEXT("Y+/-"), TEXT("LStickY"), false, false),
			Row(TEXT("L-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindTruck", "Truck left / right"), TEXT("X+/-"), TEXT("LStickX"), false, false),
			Row(TEXT("R-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindTilt", "Tilt up / down"), TEXT("Rot X"), TEXT("RStickY"), false, false),
			Row(TEXT("R-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindPan", "Pan left / right"), TEXT("Rot Z"), TEXT("RStickX"), false, false),
			Row(TEXT("LB / RB"), NSLOCTEXT("CameraShotTypeBindings", "BindRoll", "Roll left / right"), TEXT("Rot Y"), TEXT("LBRB"), false, false),
			Row(TEXT("LT / RT"), NSLOCTEXT("CameraShotTypeBindings", "BindPedestal", "Pedestal down / up"), TEXT("Z+/-"), TEXT("LTRT"), false, false),
			Row(TEXT("A"), NSLOCTEXT("CameraShotTypeBindings", "BindRecord", "Start / stop record"), TEXT("REC"), NAME_None, false, false),
		};
		Free.Bindings.Append(SpeedRows(/*bRotationDialOverridden*/ true));
		{
			// Per explicit user request: R-Stick is no longer just disabled while Look Lock is on --
			// it's repurposed to nudge the Target Offset directly (FCameraLiveOperationContext::
			// ApplyMovementAndRotation's bLookLockOverride block), so its two rows get a NEW action
			// (LookLockOverrideAction) instead of the generic disable note; LB/RB (Roll) has no such
			// repurposing and keeps the plain disable note.
			const FText OverrideNote = NSLOCTEXT("CameraShotTypeBindings", "OverrideTracking", "These are now overridden by tracking.");
			const FText TargetOffsetUpDown = NSLOCTEXT("CameraShotTypeBindings", "OverrideTargetOffsetUpDown", "Target Offset: Up / Down");
			const FText TargetOffsetLeftRight = NSLOCTEXT("CameraShotTypeBindings", "OverrideTargetOffsetLeftRight", "Target Offset: Left / Right");
			SetLookLockOverride(Free.Bindings, TEXT("RStickY"), FText::GetEmpty(), TargetOffsetUpDown);
			SetLookLockOverride(Free.Bindings, TEXT("RStickX"), FText::GetEmpty(), TargetOffsetLeftRight);
			SetLookLockOverride(Free.Bindings, TEXT("LBRB"), OverrideNote);
		}
		Out.Add(Free);

		FShotTypeDefinition DollyInOut;
		DollyInOut.Id = TEXT("DollyInOut");
		DollyInOut.DisplayName = NSLOCTEXT("CameraShotTypeBindings", "ShotDolly", "Dolly In / Out");
		DollyInOut.Description = NSLOCTEXT("CameraShotTypeBindings", "ShotDollyDesc", "Same stick feel as Free Operate; LB/RB disabled.");
		DollyInOut.IconStyleKey = TEXT("Theatre.Icons.ShotDollyInOut");
		DollyInOut.Bindings = {
			Row(TEXT("L-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindDolly", "Dolly forward / back"), TEXT("Y+/-"), TEXT("LStickY"), false, false),
			Row(TEXT("L-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindTruck", "Truck left / right"), TEXT("X+/-"), TEXT("LStickX"), false, false),
			Row(TEXT("R-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindTilt", "Tilt up / down"), TEXT("Rot X"), TEXT("RStickY"), false, false),
			Row(TEXT("R-Stick LEFT/RIGHT"), NSLOCTEXT("CameraShotTypeBindings", "BindPan", "Pan left / right"), TEXT("Rot Z"), TEXT("RStickX"), false, false),
			Row(TEXT("LB / RB"), FText::GetEmpty(), TEXT(""), NAME_None, true, true),
			Row(TEXT("LT / RT"), NSLOCTEXT("CameraShotTypeBindings", "BindPedestal", "Pedestal down / up"), TEXT("Z+/-"), TEXT("LTRT"), false, false),
			Row(TEXT("A"), NSLOCTEXT("CameraShotTypeBindings", "BindRecord", "Start / stop record"), TEXT("REC"), NAME_None, false, false),
		};
		DollyInOut.Bindings.Append(SpeedRows(/*bRotationDialOverridden*/ true));
		{
			// Its own LB/RB row is ALREADY statically disabled by this preset (bDisabled=true, its own
			// "Not used for this shot" note) -- nothing to override there. Per explicit user request,
			// same Target Offset repurposing as Free Operate for the two rows this preset itself
			// leaves live (R-Stick Tilt/Pan) -- see Free's own comment above for the full rationale.
			const FText TargetOffsetUpDown = NSLOCTEXT("CameraShotTypeBindings", "OverrideTargetOffsetUpDown", "Target Offset: Up / Down");
			const FText TargetOffsetLeftRight = NSLOCTEXT("CameraShotTypeBindings", "OverrideTargetOffsetLeftRight", "Target Offset: Left / Right");
			SetLookLockOverride(DollyInOut.Bindings, TEXT("RStickY"), FText::GetEmpty(), TargetOffsetUpDown);
			SetLookLockOverride(DollyInOut.Bindings, TEXT("RStickX"), FText::GetEmpty(), TargetOffsetLeftRight);
		}
		Out.Add(DollyInOut);

		// Per explicit user request ("Zolly is perfectly made when in tracking, use the same when
		// manual"): the dolly-zoom coupling is now Zolly's PERMANENT identity, not something that
		// only turns on under tracking+Look Lock -- L-Stick UP/DOWN always drives Dolly AND focal
		// length together (FCameraLiveOperationContext::ApplyMovementAndRotation falls back to the
		// camera's own Manual Focus Distance as the reference when no tracked target is locked), and
		// Truck/LB-RB are always "not used for this shot", not conditionally. Baked into the base
		// preset here (bDisabled, like Dolly In/Out's own LB/RB above) rather than via
		// SetLookLockOverride, since there is no longer a lock-dependent "before/after" for these 3
		// rows to model.
		FShotTypeDefinition Zolly;
		Zolly.Id = TEXT("Zolly");
		Zolly.DisplayName = NSLOCTEXT("CameraShotTypeBindings", "ShotZolly", "Zolly");
		Zolly.Description = NSLOCTEXT("CameraShotTypeBindings", "ShotZollyDesc", "L-Stick UP/DOWN pushes and zooms together (dolly-zoom); Truck/LB-RB unused.");
		Zolly.IconStyleKey = TEXT("Theatre.Icons.ShotZolly");
		Zolly.Bindings = {
			Row(TEXT("L-Stick UP/DOWN"), NSLOCTEXT("CameraShotTypeBindings", "BindZollyDollyZoom", "Push + zoom together (dolly-zoom)"), TEXT("Y+/-"), TEXT("LStickY"), false, true),
			Row(TEXT("L-Stick LEFT/RIGHT"), FText::GetEmpty(), TEXT(""), NAME_None, true, true),
			Row(TEXT("R-Stick UP/DOWN"), FText::GetEmpty(), TEXT(""), NAME_None, true, true),
			Row(TEXT("R-Stick LEFT/RIGHT"), FText::GetEmpty(), TEXT(""), NAME_None, true, true),
			Row(TEXT("LB / RB"), FText::GetEmpty(), TEXT(""), NAME_None, true, true),
			Row(TEXT("LT / RT"), NSLOCTEXT("CameraShotTypeBindings", "BindPedestal", "Pedestal down / up"), TEXT("Z+/-"), TEXT("LTRT"), false, false),
			Row(TEXT("A"), NSLOCTEXT("CameraShotTypeBindings", "BindRecord", "Start / stop record"), TEXT("REC"), NAME_None, false, false),
		};
		Zolly.Bindings.Append(SpeedRows(/*bRotationDialOverridden*/ false));
		Out.Add(Zolly);

		return Out;
	}();
	return Defs;
}
