// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraLiveOperationContext.h"

#include "TheatreCameraConsoleModule.h"
#include "Widgets/SCameraHudOverlay.h"

#include "CameraConsoleCameraAccess.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "ITheatreViewportService.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreCameraTake.h"

namespace
{
	// Optical-channel rate. Not specified by any design doc (Pan/Tilt/Roll intentionally have no
	// rate -- they add the raw per-frame analog value directly to rotation, matching the old
	// CameraInput.X/Y shape verbatim). New judgment call (recorded in .crew/RUN-STATE-taskB.md):
	// two-way door, wrong-feel is immediately visible/retunable via the HUD and the stick itself,
	// not silently-wrong data, so no over-engineering-guard halt applies.
	constexpr float RollRateDegPerSec = 45.f;          // matches the old DPad-roll rate (LayoutB)

	// New console wiring only: Pan/Tilt get the SAME kind of DeltaTime + rate scaling Dolly/Truck/
	// Pedestal already had (via State->MovementSpeedMultiplier) and Roll already had
	// (RollRateDegPerSec) -- the old wiring's raw per-frame stick-value addition (no DeltaTime, no
	// rate) is frame-rate-dependent and reads as "rushed"/twitchy next to the smoothly-scaled
	// translation axes; this base rate is then multiplied by State->RotationSpeedMultiplier (D-Pad
	// Up/Down) the same way translation is scaled by State->MovementSpeedMultiplier (D-Pad
	// Left/Right).
	constexpr float PanTiltRateDegPerSec = 60.f;

	// Base speed MovementSpeedMultiplier scales against -- per explicit user request, the multiplier
	// itself is capped at 5x (CameraConsoleState.h), so this is the effective speed at 1x.
	constexpr float MovementSpeedBaseCmPerSec = 200.f;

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

}

FCameraLiveOperationContext::FCameraLiveOperationContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState)
	: ITheatreCameraInputContext(InActor, InState)
{
	State->CameraActor = InActor;
	HudOverlay = FTheatreCameraConsoleModule::Get().GetOrCreateHudOverlay();

	// Axis-limit anchor (see ClampToAxisLimits) -- wherever the camera already is the moment
	// operation starts, not some other origin.
	if (Actor.IsValid())
	{
		BaseLocation = Actor->GetActorLocation();
		BaseRotation = Actor->GetActorRotation();
	}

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
// Tick
// ============================================================

void FCameraLiveOperationContext::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
	if (Actor.IsValid())
	{
		ApplyLookLockOffset();
		ApplyMovementAndRotation(DeltaTime);
		ApplyFocusNearFar(DeltaTime);

		// Per explicit user request: FStop otherwise has no visible effect (see
		// SyncDepthOfFieldPreviewVolume's own comment for why), and an optional near/far DOF-range
		// debug visualization. Both need the live aperture/focus values every frame, same as the
		// Apply* calls above.
		if (UCineCameraComponent* CineCamera = GetCineCameraComponent())
		{
			SyncDepthOfFieldPreviewVolume(CineCamera);
			if (State->bDebugAperturePlaneEnabled)
			{
				DrawDepthOfFieldRangeDebugPlanes(CineCamera);
			}
		}
	}

	for (float& Value : ChannelAccum)
	{
		Value = 0.f;
	}
}

void FCameraLiveOperationContext::ApplyLookLockOffset()
{
	if (!State->bLookLocked || !State->TrackingTargetActor.IsValid())
	{
		return;
	}
	ACineCameraActor* CineActor = Cast<ACineCameraActor>(Actor.Get());
	if (!CineActor)
	{
		return;
	}

	// Same bbox-centre-plus-operator-offset math as SCameraSheetFocus::RecomputeLookAtOffset --
	// duplicated (not shared) since that widget-side method doesn't tick and this does; see this
	// method's own header comment for why recomputing here, every frame, is the correct fix rather
	// than trusting the UI's one-shot write alone.
	AActor* Target = State->TrackingTargetActor.Get();
	FVector Origin, BoxExtent;
	Target->GetActorBounds(/*bOnlyCollidingComponents*/ false, Origin, BoxExtent);
	const FVector BBoxCentreLocal = Target->GetActorTransform().InverseTransformPosition(Origin);
	const FVector OperatorOffsetLocal(0.f, State->LookLockOffsetRightCm, State->LookLockOffsetUpCm);
	CineActor->LookatTrackingSettings.RelativeOffset = BBoxCentreLocal + OperatorOffsetLocal;
	CineActor->LookatTrackingSettings.bDrawDebugLookAtTrackingPosition = State->bDebugLookAtPointEnabled;
}

bool FCameraLiveOperationContext::IsConsoleWiringActive() const
{
	return FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen();
}

void FCameraLiveOperationContext::ApplyMovementAndRotation(float DeltaTime)
{
	const bool bConsoleWiring = IsConsoleWiringActive();

	// FIXED wiring, unconditional -- the console's own "Free" preset while it's open, or a
	// hardcoded "Free" while it's closed (see the class comment up top for why the old dynamic
	// rebind system that used to run in the closed case is gone, not just bypassed). L-stick
	// (Dolly/Truck) and LT/RT (Pedestal) are the same for every shot type -- per explicit user
	// direction, NONE of the three presets lock Truck any more. R-stick (Pan/Tilt) gets the same
	// DeltaTime + rate scaling translation already had (State->RotationSpeedMultiplier, D-Pad Up/Down),
	// instead of the old raw per-frame addition, which read as "rushed" next to the smoothly-scaled
	// translation axes -- except in Zolly, where the operator asked for R-stick disabled entirely.
	const FName ShotType = bConsoleWiring ? State->SelectedShotType : FName(TEXT("Free"));

	float PanValue, TiltValue, RollValue, DollyValue, TruckValue, PedestalValue;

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
		const float RotRate = PanTiltRateDegPerSec * State->RotationSpeedMultiplier * DeltaTime;
		PanValue = GetChannelValue(EPhysicalChannel::RS_X) * RotRate;
		TiltValue = GetChannelValue(EPhysicalChannel::RS_Y) * RotRate;
	}

	// Roll: Free Operate only, via LB (left) / RB (right) held -- replaces their old gear-step/
	// hold-toggle role, and the design mockup's now-removed "R-Stick Click" binding. Disabled
	// (no effect) for Dolly In/Out and Zolly, where LB/RB do other things (see ApplyOpticalChannels).
	RollValue = (ShotType == TEXT("Free")) ? ((bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f)) : 0.f;

	// Manual per-binding locks (Shot sheet's lock icons, State->LockedBindings) only apply during a
	// REAL console session -- outside it there is no shot/sheet behind this camera to have authored
	// any locks in the first place, so State->LockedBindings is whatever was left over from a past
	// session on this actor and must not be consulted here.
	if (bConsoleWiring)
	{
		if (State->LockedBindings.Contains(TEXT("LStickY"))) { DollyValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("LStickX"))) { TruckValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("RStickY"))) { TiltValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("RStickX"))) { PanValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("LTRT"))) { PedestalValue = 0.f; }
		if (State->LockedBindings.Contains(TEXT("LBRB"))) { RollValue = 0.f; }
	}

	// Per explicit user request: while Look Lock is on, ACineCameraActor::Tick's own native
	// LookatTrackingSettings recomputation already overwrites Pan/Tilt every frame regardless of
	// anything below -- manual R-Stick/LB-RB input on those SAME axes was already a dead no-op, just
	// a silent one. This makes it explicit. Zolly instead hands L-Stick UP/DOWN a genuinely different
	// job (the dolly-zoom block near the end of this function) rather than losing input entirely.
	// Driven by bLookLocked ALONE -- not by which target is selected, nor by Focus Lock -- matching
	// OverrideTrackingOnTouchIfNeeded's own existing bLookLocked-only gate right below.
	const bool bLookLockOverride = State->bLookLocked;
	if (bLookLockOverride && ShotType != TEXT("Zolly"))
	{
		PanValue = 0.f;
		TiltValue = 0.f;
		RollValue = 0.f;
	}
	// Per explicit user request ("Zolly is perfectly made when in tracking, use the same when
	// manual"): Zolly's dolly-zoom coupling is now this shot's PERMANENT identity, not conditional on
	// Look Lock -- Truck is "not used for this shot" unconditionally; LB/RB's normal Zolly zoom is
	// zeroed the same way in ApplyOpticalChannels. The FOCAL side (below, after the move commits)
	// still branches on whether a locked target is available, since that's what decides which
	// distance reference the equation uses -- but the "which axes are live" rebinding itself no
	// longer does.
	const bool bZolly = (ShotType == TEXT("Zolly"));
	if (bZolly)
	{
		TruckValue = 0.f;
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

	// Pan/Tilt/Roll -> rotation delta, exactly the old CameraInput.X/Y/Z shape: raw per-frame analog
	// value added directly, no DeltaTime scaling (verbatim, including whatever frame-rate dependency
	// that implies). Computed into a local Rot first (not applied to the actor yet) so
	// ClampToAxisLimits below can clamp the INTENDED result before anything actually moves.
	FRotator Rot = Actor->GetActorRotation();
	Rot.Yaw += PanValue;
	Rot.Pitch += TiltValue;
	Rot.Roll += RollValue * RollRateDegPerSec * DeltaTime;

	const float Speed = MovementSpeedBaseCmPerSec * State->MovementSpeedMultiplier; // translation-only, per Doc 14 §2 item 3

	const FVector OldActorLocation = Actor->GetActorLocation(); // captured for the dolly-zoom distance ratio below
	FVector NewLocation = OldActorLocation;
	if (bHorizontalMovement)
	{
		const FRotator YawOnly(0.f, Rot.Yaw, 0.f); // this frame's new yaw, matching the pre-clamp behavior AddActorWorldOffset/AddActorLocalOffset had (rotation is set before position is touched)
		const FVector Forward = YawOnly.RotateVector(FVector::ForwardVector);
		const FVector Right = YawOnly.RotateVector(FVector::RightVector);
		NewLocation += (Forward * DollyValue + Right * TruckValue) * DeltaTime * Speed;
	}
	else
	{
		NewLocation += Rot.RotateVector(FVector(DollyValue, TruckValue, 0.f)) * DeltaTime * Speed;
	}

	if (FMath::Abs(PedestalValue) > KINDA_SMALL_NUMBER)
	{
		NewLocation += FVector(0.f, 0.f, PedestalValue) * DeltaTime * Speed;
	}

	ClampToAxisLimits(Rot, NewLocation);

	Actor->SetActorRotation(Rot);
	Actor->SetActorLocation(NewLocation);

	// Zolly dolly-zoom (per explicit user request, confirmed formula: FocalLength held proportional
	// to Distance): NewFocal = OldFocal * (NewDistance / OldDistance) -- the classic Hitchcock/
	// "vertigo" effect, keeping the subject's screen size constant while the background perspective
	// shifts as the dolly move above changes distance. Computed AFTER the actor's actual (clamped)
	// position is committed. Always active for Zolly now (per explicit user request, "use the same
	// when manual") -- with a locked target, Distance is measured against the SAME bbox-centre-plus-
	// operator-offset point Look Lock is aiming at (ACineCameraActor::GetLookatLocation() itself is
	// protected, so this is that same BaseTransform.TransformPosition(RelativeOffset) inlined via the
	// struct's own public fields); with no target, there is no world point to reference, so this
	// falls back to the camera's OWN Manual Focus Distance as the assumed subject distance -- the
	// same number the operator already dialled in via the Lens pill's Focus control -- and keeps it
	// updated as the dolly moves, matching how a real dolly-zoom rig's operator would reason about it.
	if (bZolly)
	{
		if (UCineCameraComponent* CineCamera = GetCineCameraComponent())
		{
			float OldDistance = 0.f, NewDistance = 0.f;
			bool bHaveDistance = false;

			if (State->bLookLocked && State->TrackingTargetActor.IsValid())
			{
				if (ACineCameraActor* CineActor = Cast<ACineCameraActor>(Actor.Get()))
				{
					const FVector LookAtWorldPoint = State->TrackingTargetActor->GetActorTransform().TransformPosition(CineActor->LookatTrackingSettings.RelativeOffset);
					OldDistance = FVector::Dist(OldActorLocation, LookAtWorldPoint);
					NewDistance = FVector::Dist(NewLocation, LookAtWorldPoint);
					bHaveDistance = true;
				}
			}

			if (!bHaveDistance)
			{
				OldDistance = CineCamera->FocusSettings.ManualFocusDistance;
				const float DollyDistanceMovedCm = DollyValue * DeltaTime * Speed; // + = moved forward, i.e. closer
				NewDistance = FMath::Max(OldDistance - DollyDistanceMovedCm, 1.f);
				CineCamera->FocusSettings.ManualFocusDistance = NewDistance;
			}

			if (OldDistance > KINDA_SMALL_NUMBER)
			{
				const float MinFocal = CineCamera->LensSettings.MinFocalLength > 0.f ? CineCamera->LensSettings.MinFocalLength : 4.f;
				const float MaxFocal = CineCamera->LensSettings.MaxFocalLength > 0.f ? CineCamera->LensSettings.MaxFocalLength : 1000.f;
				const float NewFocal = FMath::Clamp(CineCamera->CurrentFocalLength * (NewDistance / OldDistance), MinFocal, MaxFocal);
				CineCamera->SetCurrentFocalLength(NewFocal);
			}
		}
	}
}

void FCameraLiveOperationContext::ClampToAxisLimits(FRotator& Rot, FVector& NewLocation) const
{
	if (const FConsoleAxisLimit* PanLimit = State->AxisLimits.Find(ELogicalParam::Pan); PanLimit && PanLimit->bEnabled)
	{
		const float Delta = FMath::Clamp(FMath::FindDeltaAngleDegrees(BaseRotation.Yaw, Rot.Yaw), PanLimit->Min, PanLimit->Max);
		Rot.Yaw = BaseRotation.Yaw + Delta;
	}
	if (const FConsoleAxisLimit* TiltLimit = State->AxisLimits.Find(ELogicalParam::Tilt); TiltLimit && TiltLimit->bEnabled)
	{
		const float Delta = FMath::Clamp(FMath::FindDeltaAngleDegrees(BaseRotation.Pitch, Rot.Pitch), TiltLimit->Min, TiltLimit->Max);
		Rot.Pitch = BaseRotation.Pitch + Delta;
	}
	if (const FConsoleAxisLimit* RollLimit = State->AxisLimits.Find(ELogicalParam::Roll); RollLimit && RollLimit->bEnabled)
	{
		const float Delta = FMath::Clamp(FMath::FindDeltaAngleDegrees(BaseRotation.Roll, Rot.Roll), RollLimit->Min, RollLimit->Max);
		Rot.Roll = BaseRotation.Roll + Delta;
	}

	const FConsoleAxisLimit* DollyLimit = State->AxisLimits.Find(ELogicalParam::Dolly);
	const FConsoleAxisLimit* TruckLimit = State->AxisLimits.Find(ELogicalParam::Truck);
	const FConsoleAxisLimit* PedestalLimit = State->AxisLimits.Find(ELogicalParam::Pedestal);
	const bool bDollyOn = DollyLimit && DollyLimit->bEnabled;
	const bool bTruckOn = TruckLimit && TruckLimit->bEnabled;
	const bool bPedestalOn = PedestalLimit && PedestalLimit->bEnabled;
	if (bDollyOn || bTruckOn || bPedestalOn)
	{
		// {BaseForward, BaseRight, WorldUp} is an orthonormal basis (BaseForward/Right are the
		// horizontal-only vectors of BaseRotation's yaw), so decomposing the displacement onto it
		// and reconstructing afterward is EXACT, not an approximation -- true regardless of how
		// much panning happened between BaseLocation and here (Dolly/Truck's own direction rotates
		// with the CURRENT yaw every frame; the anchor basis does not).
		const FRotator BaseYawOnly(0.f, BaseRotation.Yaw, 0.f);
		const FVector BaseForward = BaseYawOnly.RotateVector(FVector::ForwardVector);
		const FVector BaseRight = BaseYawOnly.RotateVector(FVector::RightVector);

		const FVector Displacement = NewLocation - BaseLocation;
		float DollyComp = FVector::DotProduct(Displacement, BaseForward);
		float TruckComp = FVector::DotProduct(Displacement, BaseRight);
		float PedestalComp = Displacement.Z;

		if (bDollyOn) { DollyComp = FMath::Clamp(DollyComp, DollyLimit->Min * 100.f, DollyLimit->Max * 100.f); }
		if (bTruckOn) { TruckComp = FMath::Clamp(TruckComp, TruckLimit->Min * 100.f, TruckLimit->Max * 100.f); }
		if (bPedestalOn) { PedestalComp = FMath::Clamp(PedestalComp, PedestalLimit->Min * 100.f, PedestalLimit->Max * 100.f); }

		NewLocation = BaseLocation + BaseForward * DollyComp + BaseRight * TruckComp + FVector(0.f, 0.f, PedestalComp);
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
		FocusDebugTimer = 2.f;
	}
	else if (FocusDebugTimer > 0.f)
	{
		FocusDebugTimer = FMath::Max(0.f, FocusDebugTimer - DeltaTime);
	}

	// Per explicit user request: Advanced Settings' persistent toggle wins outright; otherwise
	// visible only while actively touched (gamepad X/Y) or within the 2s post-touch decay window,
	// same as before. Computed explicitly every tick (not incrementally) so turning the toggle off
	// hides the plane immediately rather than waiting for a touch+timeout cycle to run its course.
	// The plane itself is a stock engine mesh that already tracks ManualFocusDistance live -- moves
	// with the Lens pill's Focus dial (or these X/Y buttons) automatically, no extra work needed.
	CineCamera->FocusSettings.bDrawDebugFocusPlane = State->bDebugFocusPlaneEnabled || bFocusNear || bFocusFar || FocusDebugTimer > 0.f;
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

	// LB/RB: unconditionally held buttons whose EFFECT is entirely per-shot-type (Free = Roll,
	// Dolly In/Out = disabled, Zolly = zoom -- see ApplyMovementAndRotation/ApplyOpticalChannels).
	// Gamepad_Special_Right (the old gear-chord modifier) and the old channel hold-toggle role are
	// both gone -- see the class comment up top.
	if (Key == EKeys::Gamepad_LeftShoulder && !InKeyEvent.IsRepeat())
	{
		bLBHeld = true;
		return true;
	}
	if (Key == EKeys::Gamepad_RightShoulder && !InKeyEvent.IsRepeat())
	{
		bRBHeld = true;
		return true;
	}

	// DPad: Up/Down step the rotation-speed dial (R-stick rate), Left/Right step the movement gear
	// (Dolly/Truck/Pedestal rate) -- unconditional, same as LB/RB above, EXCEPT the rotation dial:
	// per explicit user request, it's a no-op (still consumed, not falling through) for Free/Dolly
	// In-Out while Look Lock is on, matching the Shot sheet's own "overridden by tracking" note on
	// this same row -- the rate it would change no longer affects anything (R-Stick is zeroed in
	// ApplyMovementAndRotation). Zolly is exempt: its R-Stick is unconditionally disabled by the
	// PRESET regardless of tracking, so the dial was already moot there either way.
	if (!InKeyEvent.IsRepeat())
	{
		const bool bRotationDialOverridden = State->bLookLocked && (!IsConsoleWiringActive() || State->SelectedShotType != TEXT("Zolly"));
		if (Key == EKeys::Gamepad_DPad_Up) { if (!bRotationDialOverridden) { StepRotationSpeed(1); } return true; }
		if (Key == EKeys::Gamepad_DPad_Down) { if (!bRotationDialOverridden) { StepRotationSpeed(-1); } return true; }
		if (Key == EKeys::Gamepad_DPad_Right) { StepMovementSpeed(1); return true; }
		if (Key == EKeys::Gamepad_DPad_Left) { StepMovementSpeed(-1); return true; }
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
