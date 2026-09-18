// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraLiveOperationContext.h"

#include "TheatreCameraConsoleModule.h"
#include "Widgets/SCameraHudOverlay.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "ITheatreViewportService.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreCameraTake.h"

namespace
{
	// Optical-channel rates. Not specified by any design doc (Pan/Tilt/Roll intentionally have no
	// rate -- they add the raw per-frame analog value directly to rotation, matching the old
	// CameraInput.X/Y shape verbatim). These three ARE new judgment calls (recorded in
	// .crew/RUN-STATE-taskB.md): two-way door, wrong-feel is immediately visible/retunable via the
	// HUD and the stick itself, not silently-wrong data, so no over-engineering-guard halt applies.
	constexpr float FocalRateMmPerSec = 25.f;
	constexpr float FocusChannelRateCmPerSec = 50.f;   // matches the existing digital near/far rate
	constexpr float SensorShiftRateMmPerSec = 5.f;
	constexpr float RollRateDegPerSec = 45.f;          // matches the old DPad-roll rate (LayoutB)

	// New console wiring only: Pan/Tilt get the SAME kind of DeltaTime + rate scaling Dolly/Truck/
	// Pedestal already had (via GetSpeedMultiplier) and Roll already had (RollRateDegPerSec) -- the
	// old wiring's raw per-frame stick-value addition (no DeltaTime, no rate) is frame-rate-dependent
	// and reads as "rushed"/twitchy next to the smoothly-scaled translation axes; this base rate is
	// then multiplied by GetRotationSpeedMultiplier() (D-Pad Up/Down) the same way translation is by
	// GetSpeedMultiplier() (D-Pad Left/Right / the old gear system).
	constexpr float PanTiltRateDegPerSec = 60.f;

	EPhysicalChannel* ChannelForAnalogKey(const FKey& Key)
	{
		static EPhysicalChannel LS_X = EPhysicalChannel::LS_X;
		static EPhysicalChannel LS_Y = EPhysicalChannel::LS_Y;
		static EPhysicalChannel RS_X = EPhysicalChannel::RS_X;
		static EPhysicalChannel RS_Y = EPhysicalChannel::RS_Y;
		static EPhysicalChannel LT = EPhysicalChannel::LT;
		static EPhysicalChannel RT = EPhysicalChannel::RT;

		if (Key == EKeys::Gamepad_LeftX) return &LS_X;
		if (Key == EKeys::Gamepad_LeftY) return &LS_Y;
		if (Key == EKeys::Gamepad_RightX) return &RS_X;
		if (Key == EKeys::Gamepad_RightY) return &RS_Y;
		if (Key == EKeys::Gamepad_LeftTriggerAxis) return &LT;
		if (Key == EKeys::Gamepad_RightTriggerAxis) return &RT;
		return nullptr;
	}

	// Fixed hold-toggle button -> physical-channel table (Doc 14 §4.2), my call, recorded.
	// LB/RB are deliberately NOT handled here -- they are the gear-chord/LS_X/LS_Y hold-toggle
	// shared keys and are routed explicitly in HandleKeyDownEvent so the Special_Right chord check
	// can run first; this helper only covers the four unambiguous DPad hold-toggles.
	TOptional<EPhysicalChannel> HoldToggleChannelForKey(const FKey& Key)
	{
		if (Key == EKeys::Gamepad_DPad_Left) return EPhysicalChannel::RS_X;
		if (Key == EKeys::Gamepad_DPad_Up) return EPhysicalChannel::RS_Y;
		if (Key == EKeys::Gamepad_DPad_Right) return EPhysicalChannel::LT;
		if (Key == EKeys::Gamepad_DPad_Down) return EPhysicalChannel::RT;
		return TOptional<EPhysicalChannel>();
	}
}

FCameraLiveOperationContext::FCameraLiveOperationContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState)
	: ITheatreCameraInputContext(InActor, InState)
{
	State->CameraActor = InActor;
	HudOverlay = FTheatreCameraConsoleModule::Get().GetOrCreateHudOverlay();

	// The root context is never itself Push()ed onto a FTheatreCameraContextStack (it OWNS one, for
	// the transient overlays on top of it) -- nothing external calls OnActivated/OnDeactivated on
	// it the way FTheatreCameraContextStack::Push/Pop does for those overlays. It mounts the HUD on
	// construction and unmounts on destruction instead, matching "resident from camera selection to
	// deselection" (Doc 17 §1.1) directly. Calling the override here (not a base-class call during
	// base construction) is safe: FCameraLiveOperationContext::OnActivated is fully defined by this
	// point in its own constructor body.
	OnActivated();
}

FCameraLiveOperationContext::~FCameraLiveOperationContext()
{
	// Any transient overlay contexts (menu-nav / target-pick) still on top must be torn down with
	// this root -- ContextStack::Clear() unregisters everything it holds.
	ContextStack.Clear();

	OnDeactivated();

	if (FocusDebugTimer > 0.f && Actor.IsValid())
	{
		if (UCineCameraComponent* CineCamera = GetCineCameraComponent())
		{
			CineCamera->FocusSettings.bDrawDebugFocusPlane = false;
		}
	}
}

void FCameraLiveOperationContext::OnActivated()
{
	if (HudOverlay.IsValid())
	{
		HudOverlay->SetState(State);

		// While the Camera Console's full-viewport overlay is open, its own frame layer
		// (SCameraFinderFrame) fully replaces this legacy HUD's guides/tracking-line drawing for
		// whichever camera the console is pointed at -- mounting both would double-draw. The console
		// also explicitly removes this overlay once, in OpenConsoleForCamera, for the common case
		// where the camera was already selected (HUD already mounted) before the console opened; this
		// guard covers the other direction (selection changes while the console is already open).
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService();
			ViewportService && !FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen())
		{
			ViewportService->AddViewportOverlay(HudOverlay.ToSharedRef());
		}
	}
}

void FCameraLiveOperationContext::OnDeactivated()
{
	if (HudOverlay.IsValid())
	{
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			ViewportService->RemoveViewportOverlay(HudOverlay.ToSharedRef());
		}
	}
}

UCineCameraComponent* FCameraLiveOperationContext::GetCineCameraComponent() const
{
	return Actor.IsValid() ? Actor->GetComponentByClass<UCineCameraComponent>() : nullptr;
}

// ============================================================
// Rebind algorithm (task-prompt-corrected version of Doc 14 §4.5)
// ============================================================

const TArray<ELogicalParam>& FCameraLiveOperationContext::GetPriorityOrder()
{
	static const TArray<ELogicalParam> Order = {
		ELogicalParam::Pan, ELogicalParam::Tilt, ELogicalParam::Dolly, ELogicalParam::Truck,
		ELogicalParam::Pedestal, ELogicalParam::Roll, ELogicalParam::Focus, ELogicalParam::Focal,
		ELogicalParam::SensorShiftH, ELogicalParam::SensorShiftV
	};
	return Order;
}

TOptional<ELogicalParam> FCameraLiveOperationContext::FindHighestPriorityEligibleParam() const
{
	for (ELogicalParam Param : GetPriorityOrder())
	{
		if (State->HeldParams.Contains(Param))
		{
			continue;
		}
		bool bAlreadyAssigned = false;
		for (const auto& Pair : State->Assignment)
		{
			if (Pair.Value == Param)
			{
				bAlreadyAssigned = true;
				break;
			}
		}
		if (!bAlreadyAssigned)
		{
			return Param;
		}
	}
	return TOptional<ELogicalParam>();
}

void FCameraLiveOperationContext::OnHoldToggleOn(EPhysicalChannel Channel)
{
	const ELogicalParam* ParamPtr = State->Assignment.Find(Channel);
	if (!ParamPtr)
	{
		// Channel was already vacant (e.g. its param is already Held via a partner channel's
		// earlier toggle) -- no-op, and nothing recorded for the matching OFF event.
		return;
	}

	const ELogicalParam Param = *ParamPtr;
	State->HeldParams.Add(Param);
	HeldParamByToggleChannel.Add(Channel, Param);

	// CORRECTION (task-prompt, supersedes Doc 14 §4.5's literal text): vacate EVERY channel
	// currently mapped to Param, not just the toggled Channel -- matters for the default
	// LT/RT-both-Pedestal pairing, where toggling only one of the two paired triggers must not
	// leave the OTHER trigger still silently driving the now-supposedly-held param.
	TArray<EPhysicalChannel> VacatedChannels;
	VacatedChannels.Add(Channel); // stable order: the just-toggled channel first
	for (const auto& Pair : State->Assignment)
	{
		if (Pair.Value == Param && Pair.Key != Channel)
		{
			VacatedChannels.Add(Pair.Key);
		}
	}

	for (EPhysicalChannel VacChannel : VacatedChannels)
	{
		State->Assignment.Remove(VacChannel);
	}

	for (EPhysicalChannel VacChannel : VacatedChannels)
	{
		if (TOptional<ELogicalParam> Candidate = FindHighestPriorityEligibleParam())
		{
			State->Assignment.Add(VacChannel, Candidate.GetValue());
		}
		// else: VacChannel stays vacant -- every remaining eligible param already has a channel,
		// or none remain. Correct, not a bug (Doc 14 §4.5).
	}
}

void FCameraLiveOperationContext::OnHoldToggleOff(EPhysicalChannel Channel)
{
	// Use what THIS button's press actually held (recorded at ON-time), NOT Assignment.Find(Channel)
	// -- Channel may have been reassigned to something else entirely since the ON event.
	const ELogicalParam* HeldParamPtr = HeldParamByToggleChannel.Find(Channel);
	if (!HeldParamPtr)
	{
		return; // this button's ON press was itself a no-op; nothing to release.
	}

	State->HeldParams.Remove(*HeldParamPtr);
	HeldParamByToggleChannel.Remove(Channel);

	// Deliberately NO reassignment here -- Param re-enters the eligible pool and only claims a
	// channel the next time some OTHER hold-toggle-ON event needs a candidate.
}

// ============================================================
// Per-frame value routing
// ============================================================

float FCameraLiveOperationContext::GetParamValue(ELogicalParam Param) const
{
	float Sum = 0.f;
	for (const auto& Pair : State->Assignment)
	{
		if (Pair.Value == Param)
		{
			Sum += GetChannelValue(Pair.Key);
		}
	}
	return Sum;
}

float FCameraLiveOperationContext::GetPedestalValue() const
{
	// Pedestal is the only param the rebind algorithm can ever leave on two channels at once (the
	// initial LT/RT default pairing) -- Doc 14 §4.4. If both triggers still map to Pedestal, treat
	// them as a signed complementary pair (RT increases, LT decreases). If only one does, it's the
	// disclosed degraded mode: increase-only, regardless of which trigger it is.
	const ELogicalParam* LtParam = State->Assignment.Find(EPhysicalChannel::LT);
	const ELogicalParam* RtParam = State->Assignment.Find(EPhysicalChannel::RT);
	const bool bLtIsPedestal = LtParam && *LtParam == ELogicalParam::Pedestal;
	const bool bRtIsPedestal = RtParam && *RtParam == ELogicalParam::Pedestal;

	if (bLtIsPedestal && bRtIsPedestal)
	{
		return GetChannelValue(EPhysicalChannel::RT) - GetChannelValue(EPhysicalChannel::LT);
	}
	if (bRtIsPedestal)
	{
		return FMath::Abs(GetChannelValue(EPhysicalChannel::RT));
	}
	if (bLtIsPedestal)
	{
		return FMath::Abs(GetChannelValue(EPhysicalChannel::LT));
	}
	// Pedestal currently occupies neither trigger (assigned to a stick axis instead, however
	// unlikely) -- fall back to the generic sum, which is exactly one channel's signed value.
	return GetParamValue(ELogicalParam::Pedestal);
}

// ============================================================
// Tick
// ============================================================

void FCameraLiveOperationContext::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
	if (Actor.IsValid())
	{
		ApplyMovementAndRotation(DeltaTime);
		ApplyOpticalChannels(DeltaTime);
		ApplyFocusNearFar(DeltaTime);
	}

	for (float& Value : ChannelAccum)
	{
		Value = 0.f;
	}
}

bool FCameraLiveOperationContext::IsConsoleWiringActive() const
{
	return FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen();
}

void FCameraLiveOperationContext::ApplyMovementAndRotation(float DeltaTime)
{
	const bool bConsoleWiring = IsConsoleWiringActive();

	float PanValue, TiltValue, RollValue, DollyValue, TruckValue, PedestalValue;

	if (bConsoleWiring)
	{
		// New, FIXED wiring while the console is open (per explicit user request: the old dynamic
		// Assignment/hold-toggle rebind system -- D-pad and LB/RB channel reassignment, the
		// Special_Right gear-chord -- is bypassed entirely here, not just overridden after the fact,
		// so a stick always drives the same thing regardless of whatever hold-toggle state was left
		// over from outside the console). L-stick (Dolly/Truck) and LT/RT (Pedestal) are the same for
		// every shot type -- per explicit user direction, NONE of the three presets lock Truck any
		// more. R-stick (Pan/Tilt) gets the same DeltaTime + rate scaling translation already had
		// (GetRotationSpeedMultiplier, D-Pad Up/Down), instead of the old raw per-frame addition,
		// which read as "rushed" next to the smoothly-scaled translation axes -- except in Zolly,
		// where the operator asked for R-stick disabled entirely.
		const FName ShotType = State->SelectedShotType;

		DollyValue = GetChannelValue(EPhysicalChannel::LS_Y);
		TruckValue = GetChannelValue(EPhysicalChannel::LS_X);
		PedestalValue = GetChannelValue(EPhysicalChannel::RT) - GetChannelValue(EPhysicalChannel::LT);

		if (ShotType == TEXT("Zolly"))
		{
			PanValue = 0.f;
			TiltValue = 0.f;
		}
		else
		{
			const float RotRate = PanTiltRateDegPerSec * GetRotationSpeedMultiplier() * DeltaTime;
			PanValue = GetChannelValue(EPhysicalChannel::RS_X) * RotRate;
			TiltValue = GetChannelValue(EPhysicalChannel::RS_Y) * RotRate;
		}

		// Roll: Free Operate only, via LB (left) / RB (right) held -- replaces their old gear-step/
		// hold-toggle role, and the design mockup's now-removed "R-Stick Click" binding. Disabled
		// (no effect) for Dolly In/Out and Zolly, where LB/RB do other things (see ApplyOpticalChannels).
		RollValue = (ShotType == TEXT("Free")) ? ((bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f)) : 0.f;

		// Manual per-binding locks (Shot sheet's lock icons, State->LockedBindings) apply ON TOP of
		// the shot type -- the operator can freeze any enabled axis regardless of preset. Keyed the
		// same as FShotBindingRow::BindingId in CameraShotTypeBindings.h.
		if (State->LockedBindings.Contains(TEXT("LStickY"))) { DollyValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("LStickX"))) { TruckValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("RStickY"))) { TiltValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("RStickX"))) { PanValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("LTRT"))) { PedestalValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("LBRB"))) { RollValue = 0.f; }
	}
	else
	{
		// Old wiring -- unchanged, for plain scene-camera operation (console closed).
		PanValue = GetParamValue(ELogicalParam::Pan);
		TiltValue = GetParamValue(ELogicalParam::Tilt);
		RollValue = GetParamValue(ELogicalParam::Roll);
		DollyValue = GetParamValue(ELogicalParam::Dolly);
		TruckValue = GetParamValue(ELogicalParam::Truck);
		PedestalValue = GetPedestalValue();
	}

	OverrideTrackingOnTouchIfNeeded(PanValue, TiltValue, RollValue);

	// Axis lock (R3 toggle, unchanged): snap Pan/Tilt to whichever is dominant this frame.
	if (bAxisLocked && (FMath::Abs(PanValue) > KINDA_SMALL_NUMBER || FMath::Abs(TiltValue) > KINDA_SMALL_NUMBER))
	{
		if (FMath::Abs(PanValue) >= FMath::Abs(TiltValue))
		{
			TiltValue = 0.f;
		}
		else
		{
			PanValue = 0.f;
		}
	}

	// Pan/Tilt/Roll -> SetActorRotation delta, exactly the old CameraInput.X/Y/Z shape: raw
	// per-frame analog value added directly, no DeltaTime scaling (verbatim, including whatever
	// frame-rate dependency that implies).
	FRotator Rot = Actor->GetActorRotation();
	Rot.Yaw += PanValue;
	Rot.Pitch += TiltValue;
	Rot.Roll += RollValue * RollRateDegPerSec * DeltaTime;
	Actor->SetActorRotation(Rot);

	const float Speed = GetSpeedMultiplier() * 100.f; // translation-only, per Doc 14 §2 item 3

	if (bHorizontalMovement)
	{
		const FRotator YawOnly(0.f, Actor->GetActorRotation().Yaw, 0.f);
		const FVector Forward = YawOnly.RotateVector(FVector::ForwardVector);
		const FVector Right = YawOnly.RotateVector(FVector::RightVector);
		Actor->AddActorWorldOffset((Forward * DollyValue + Right * TruckValue) * DeltaTime * Speed);
	}
	else
	{
		Actor->AddActorLocalOffset(FVector(DollyValue, TruckValue, 0) * DeltaTime * Speed);
	}

	if (FMath::Abs(PedestalValue) > KINDA_SMALL_NUMBER)
	{
		Actor->AddActorWorldOffset(FVector(0, 0, PedestalValue) * DeltaTime * Speed);
	}
}

void FCameraLiveOperationContext::OverrideTrackingOnTouchIfNeeded(float PanValue, float TiltValue, float RollValue)
{
	// Doc 15 §2: the instant any nonzero analog value lands on a channel currently driving
	// Pan/Tilt/Roll, disable live look-at tracking (and, if focus-tracking was engaged, hand focus
	// back to Manual) -- mirrors the existing "touch focus, own focus" precedent.
	//
	// BUG FIX: that precedent assumed tracking was always a passive, un-anchored default the operator
	// hadn't deliberately chosen -- it did not account for the Focus sheet's explicit Focus
	// Lock/Look Lock toggles (State->bFocusLocked/bLookLocked, set by
	// SCameraSheetFocus::ApplyFocusLock/ApplyLookLock). With BOTH locks on, the operator has
	// deliberately chosen "keep tracking the target WHILE I also pan/tilt/roll the camera" -- e.g.
	// tracking focus and framing on a subject while nudging composition with the stick. Unconditionally
	// clearing tracking on the very next R-stick/LB-RB touch (i.e. any input but the L-stick, since
	// those are the only two console-wiring inputs that ever reach Pan/Tilt/Roll -- see
	// ApplyMovementAndRotation) silently undid the lock the instant it was used for its own purpose.
	// Each lock now only protects its own half: Look Lock keeps the look-at rotation alive through a
	// touch, Focus Lock keeps focus-tracking alive through one, independently of each other.
	const bool bTouched = FMath::Abs(PanValue) > KINDA_SMALL_NUMBER
		|| FMath::Abs(TiltValue) > KINDA_SMALL_NUMBER
		|| FMath::Abs(RollValue) > KINDA_SMALL_NUMBER;

	if (!bTouched || !State->bEnableLookAtTracking)
	{
		return;
	}

	if (!State->bLookLocked)
	{
		if (ACineCameraActor* CineCameraActor = Cast<ACineCameraActor>(Actor.Get()))
		{
			CineCameraActor->LookatTrackingSettings.bEnableLookAtTracking = false;
		}
		State->bEnableLookAtTracking = false;
		State->TrackingTargetDescription.Empty();
	}

	if (!State->bFocusLocked)
	{
		if (UCineCameraComponent* CineCamera = GetCineCameraComponent())
		{
			if (CineCamera->FocusSettings.FocusMethod == ECameraFocusMethod::Tracking)
			{
				CineCamera->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
			}
		}
	}
}

void FCameraLiveOperationContext::ApplyOpticalChannels(float DeltaTime)
{
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera)
	{
		return;
	}

	const bool bConsoleWiring = IsConsoleWiringActive();

	float FocalValue;
	if (bConsoleWiring)
	{
		const FName ShotType = State->SelectedShotType;
		if (ShotType == TEXT("Zolly"))
		{
			// Standard-speed direct zoom via LB (out) / RB (in) -- no automatic dolly coupling; the
			// operator drives zoom and dolly independently, same rate as Free Operate's zoom used to be.
			// Manual lock (Shot sheet's "LBRB" lock icon) suppresses this the same as it suppresses
			// Free Operate's Roll for the same physical control -- see ApplyMovementAndRotation.
			FocalValue = State->LockedBindings.Contains(TEXT("LBRB")) ? 0.f : (bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f);
		}
		else
		{
			// Free Operate: LB/RB now drive Roll instead (see ApplyMovementAndRotation) -- no zoom.
			// Dolly In/Out: LB/RB disabled entirely -- no zoom.
			FocalValue = 0.f;
		}
	}
	else
	{
		// Old wiring -- unchanged, for plain scene-camera operation (console closed).
		FocalValue = GetParamValue(ELogicalParam::Focal);
	}

	if (FMath::Abs(FocalValue) > KINDA_SMALL_NUMBER)
	{
		const float MinFocal = CineCamera->LensSettings.MinFocalLength > 0.f ? CineCamera->LensSettings.MinFocalLength : 4.f;
		const float MaxFocal = CineCamera->LensSettings.MaxFocalLength > 0.f ? CineCamera->LensSettings.MaxFocalLength : 1000.f;
		const float NewFocal = FMath::Clamp(CineCamera->CurrentFocalLength + FocalValue * FocalRateMmPerSec * State->ZoomSpeedMultiplier * DeltaTime, MinFocal, MaxFocal);
		CineCamera->SetCurrentFocalLength(NewFocal);
	}

	// Focus (stick-driven), SensorShiftH/V: old-wiring-only. The new console wiring claims all 6
	// physical channels for movement/zoom, leaving none spare for these -- Focus stays reachable via
	// the always-on X/Y near/far buttons (ApplyFocusNearFar) regardless of console state.
	const float FocusValue = bConsoleWiring ? 0.f : GetParamValue(ELogicalParam::Focus);
	if (FMath::Abs(FocusValue) > KINDA_SMALL_NUMBER)
	{
		CineCamera->FocusSettings.FocusMethod = ECameraFocusMethod::Manual; // touch it, you own it
		CineCamera->FocusSettings.ManualFocusDistance = FMath::Max(0.f,
			CineCamera->FocusSettings.ManualFocusDistance + FocusValue * FocusChannelRateCmPerSec * DeltaTime);
		CineCamera->FocusSettings.bDrawDebugFocusPlane = true;
		FocusDebugTimer = 2.f;
	}

	const float SensorHValue = bConsoleWiring ? 0.f : GetParamValue(ELogicalParam::SensorShiftH);
	if (FMath::Abs(SensorHValue) > KINDA_SMALL_NUMBER)
	{
		CineCamera->Filmback.SensorHorizontalOffset += SensorHValue * SensorShiftRateMmPerSec * DeltaTime;
	}

	const float SensorVValue = bConsoleWiring ? 0.f : GetParamValue(ELogicalParam::SensorShiftV);
	if (FMath::Abs(SensorVValue) > KINDA_SMALL_NUMBER)
	{
		CineCamera->Filmback.SensorVerticalOffset += SensorVValue * SensorShiftRateMmPerSec * DeltaTime;
	}
}

void FCameraLiveOperationContext::ApplyFocusNearFar(float DeltaTime)
{
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera)
	{
		return;
	}

	if (bFocusNear || bFocusFar)
	{
		CineCamera->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
		const float FocusDelta = (bFocusFar ? 1.f : -1.f) * 50.f * DeltaTime;
		CineCamera->FocusSettings.ManualFocusDistance = FMath::Max(0.f, CineCamera->FocusSettings.ManualFocusDistance + FocusDelta);
		CineCamera->FocusSettings.bDrawDebugFocusPlane = true;
		FocusDebugTimer = 2.f;
	}
	else if (FocusDebugTimer > 0.f)
	{
		FocusDebugTimer -= DeltaTime;
		if (FocusDebugTimer <= 0.f)
		{
			CineCamera->FocusSettings.bDrawDebugFocusPlane = false;
			FocusDebugTimer = 0.f;
		}
	}
}

void FCameraLiveOperationContext::StepGear(int32 Delta)
{
	State->GearIndex = FMath::Clamp(State->GearIndex + Delta, 0, NumGears - 1);
}

// ============================================================
// Input events
// ============================================================

bool FCameraLiveOperationContext::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	// Doc 20 §0.3/§3: give the top-of-stack overlay (FCameraMenuNavContext, FCameraTargetPickContext,
	// FCameraTakeRecordingContext) first refusal before this root's own body runs. Previously this
	// root was unconditionally InputProcessors[0] and claimed every one of these keys itself,
	// regardless of any overlay pushed on top of ContextStack -- see Doc 20 §0.1/§0.2 for the
	// (pre-existing, shipped) dead-gamepad-code consequence this also repairs. When ContextStack.Top()
	// is null (no overlay -- the common case) this is a no-op and the body below is byte-for-byte
	// unchanged from before.
	if (TSharedPtr<ITheatreCameraInputContext> Overlay = ContextStack.Top())
	{
		if (Overlay->HandleKeyDownEvent(SlateApp, InKeyEvent))
		{
			return true;
		}
	}

	const FKey Key = InKeyEvent.GetKey();

	// Focus near/far (X/Y) -- unchanged, verbatim.
	if (Key == EKeys::Gamepad_FaceButton_Left) { bFocusNear = true; return true; }
	if (Key == EKeys::Gamepad_FaceButton_Top) { bFocusFar = true; return true; }

	// Recentre pitch/roll to 0 on L3 click -- unchanged, verbatim.
	if (Key == EKeys::Gamepad_LeftThumbstick && !InKeyEvent.IsRepeat())
	{
		if (Actor.IsValid())
		{
			FRotator Rot = Actor->GetActorRotation();
			Rot.Pitch = 0.f;
			Rot.Roll = 0.f;
			Actor->SetActorRotation(Rot);
		}
		return true;
	}

	// Axis-lock toggle (R3) -- unchanged, verbatim.
	if (Key == EKeys::Gamepad_RightThumbstick && !InKeyEvent.IsRepeat())
	{
		bAxisLocked = !bAxisLocked;
		return true;
	}

	// Horizontal-movement-lock toggle (Share) -- unchanged, verbatim.
	if (Key == EKeys::Gamepad_Special_Left && !InKeyEvent.IsRepeat())
	{
		bHorizontalMovement = !bHorizontalMovement;
		return true;
	}

	// Special_Right: no longer SwitchLayout (deleted, Task A) -- now purely the gear-chord modifier
	// hold. Tracked so LB/RB below know whether to gear-step or hold-toggle.
	if (Key == EKeys::Gamepad_Special_Right)
	{
		bSpecialRightDown = true;
		return true;
	}

	// LB/RB: while the console is open, these are held buttons whose EFFECT is entirely per-shot-type
	// (Free = Roll, Dolly In/Out = disabled, Zolly = zoom -- see ApplyMovementAndRotation/
	// ApplyOpticalChannels); their old gear-step/hold-toggle role is bypassed entirely along with the
	// rest of that system. Outside the console, unchanged: gear-step when Special_Right is held,
	// hold-toggle otherwise (Doc 14 §2.2/§4.2).
	if (Key == EKeys::Gamepad_LeftShoulder && !InKeyEvent.IsRepeat())
	{
		if (IsConsoleWiringActive())
		{
			bLBHeld = true;
		}
		else if (bSpecialRightDown)
		{
			StepGear(-1);
		}
		else
		{
			const EPhysicalChannel Channel = EPhysicalChannel::LS_X;
			const uint8 Idx = static_cast<uint8>(Channel);
			bToggleOn[Idx] = !bToggleOn[Idx];
			bToggleOn[Idx] ? OnHoldToggleOn(Channel) : OnHoldToggleOff(Channel);
		}
		return true;
	}
	if (Key == EKeys::Gamepad_RightShoulder && !InKeyEvent.IsRepeat())
	{
		if (IsConsoleWiringActive())
		{
			bRBHeld = true;
		}
		else if (bSpecialRightDown)
		{
			StepGear(1);
		}
		else
		{
			const EPhysicalChannel Channel = EPhysicalChannel::LS_Y;
			const uint8 Idx = static_cast<uint8>(Channel);
			bToggleOn[Idx] = !bToggleOn[Idx];
			bToggleOn[Idx] ? OnHoldToggleOn(Channel) : OnHoldToggleOff(Channel);
		}
		return true;
	}

	// DPad: two entirely different jobs depending on wiring. Console open -- Up/Down step the NEW
	// rotation-speed dial (R-stick rate), Left/Right step the existing movement gear (Dolly/Truck/
	// Pedestal rate, same StepGear the old LB/RB-plus-Special_Right chord used) -- both per explicit
	// user request, replacing the D-pad's old channel-hold-toggle role while the console is open
	// (that system has no spare channel to reassign in the new fixed mapping anyway). Console closed
	// -- unchanged old-wiring hold-toggles (Doc 14 §4.2).
	if (IsConsoleWiringActive())
	{
		if (!InKeyEvent.IsRepeat())
		{
			if (Key == EKeys::Gamepad_DPad_Up) { StepRotationGear(1); return true; }
			if (Key == EKeys::Gamepad_DPad_Down) { StepRotationGear(-1); return true; }
			if (Key == EKeys::Gamepad_DPad_Right) { StepGear(1); return true; }
			if (Key == EKeys::Gamepad_DPad_Left) { StepGear(-1); return true; }
		}
	}
	else if (TOptional<EPhysicalChannel> Channel = HoldToggleChannelForKey(Key))
	{
		if (!InKeyEvent.IsRepeat())
		{
			const uint8 Idx = static_cast<uint8>(Channel.GetValue());
			bToggleOn[Idx] = !bToggleOn[Idx];
			bToggleOn[Idx] ? OnHoldToggleOn(Channel.GetValue()) : OnHoldToggleOff(Channel.GetValue());
		}
		return true;
	}

	// Record start/stop (A) -- delegates to FTheatreCameraConsoleModule::StartOrStopRecording, the
	// ONE shared implementation the console's own UI Record button now also calls (previously this
	// logic lived inline here ONLY, so clicking that button silently armed an overlay without ever
	// actually starting anything -- per explicit user request, either trigger must work on its own).
	if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		FTheatreCameraConsoleModule::Get().StartOrStopRecording(Actor.Get());
		return true;
	}
	else if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		if (UTheatreCameraTake::bIsRecording())
		{
			UTheatreCameraTake::StopRecording(false);
		}
		else if (UTheatreCameraTake::bIsCountingDown())
		{
			UTheatreCameraTake::CancelCountdown();
		}
		return true;
	}

	return false;
}

bool FCameraLiveOperationContext::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	// Doc 20 §0.3/§3: same overlay-first-refusal delegation as HandleKeyDownEvent above.
	if (TSharedPtr<ITheatreCameraInputContext> Overlay = ContextStack.Top())
	{
		if (Overlay->HandleKeyUpEvent(SlateApp, InKeyEvent))
		{
			return true;
		}
	}

	const FKey Key = InKeyEvent.GetKey();

	if (Key == EKeys::Gamepad_FaceButton_Left) { bFocusNear = false; return true; }
	if (Key == EKeys::Gamepad_FaceButton_Top) { bFocusFar = false; return true; }
	if (Key == EKeys::Gamepad_Special_Right) { bSpecialRightDown = false; return true; }

	// LB/RB release: only meaningful (bLBHeld/bRBHeld) while the console's new wiring is active, but
	// unconditionally safe to clear -- these bools are never read outside that wiring.
	if (Key == EKeys::Gamepad_LeftShoulder) { bLBHeld = false; return true; }
	if (Key == EKeys::Gamepad_RightShoulder) { bRBHeld = false; return true; }

	return false;
}

bool FCameraLiveOperationContext::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent)
{
	// Doc 20 §0.3/§3: same overlay-first-refusal delegation as HandleKeyDownEvent above.
	if (TSharedPtr<ITheatreCameraInputContext> Overlay = ContextStack.Top())
	{
		if (Overlay->HandleAnalogInputEvent(SlateApp, InAnalogInputEvent))
		{
			return true;
		}
	}

	if (EPhysicalChannel* Channel = ChannelForAnalogKey(InAnalogInputEvent.GetKey()))
	{
		ChannelAccum[static_cast<uint8>(*Channel)] += InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	return false;
}
