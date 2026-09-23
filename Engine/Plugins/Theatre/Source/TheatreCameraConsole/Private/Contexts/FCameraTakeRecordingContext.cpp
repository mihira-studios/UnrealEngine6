// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraTakeRecordingContext.h"

#include "CameraConsoleCameraAccess.h"
#include "CameraConsoleState.h"
#include "CameraShakePresets.h"
#include "TheatreCameraConsoleModule.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "InputCoreTypes.h"
#include "TimelineObjects/TheatreCameraTake.h"

namespace CameraTakeRecordingContext
{
	// Duplicated (not shared) from FCameraLiveOperationContext.cpp's own anonymous namespace, same
	// values -- this class's own established convention (see its header comment): "wrong feel is
	// immediately visible/retunable at the physical-gamepad checkpoint, not silently-wrong data".
	constexpr float RollRateDegPerSec = 45.f;
	constexpr float PanTiltRateDegPerSec = 60.f;
	constexpr float MovementSpeedBaseCmPerSec = 200.f; // MovementSpeedMultiplier scales against this

	EPhysicalChannel* AnalogChannelForKey(const FKey& Key)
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

FCameraTakeRecordingContext::FCameraTakeRecordingContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState)
	: ITheatreCameraInputContext(InActor, InState)
{
	// Axis-limit anchor (see ClampToAxisLimits) -- wherever the camera is the instant this take's
	// recording arms, not carried over from whatever the live-operation context's own anchor was.
	if (Actor.IsValid())
	{
		BaseLocation = Actor->GetActorLocation();
		BaseRotation = Actor->GetActorRotation();
	}
}

UCineCameraComponent* FCameraTakeRecordingContext::GetCineCameraComponent() const
{
	return Actor.IsValid() ? Actor->GetComponentByClass<UCineCameraComponent>() : nullptr;
}

void FCameraTakeRecordingContext::ApplyMotion(float DeltaTime)
{
	// Exactly mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's console-wiring branch --
	// see that function's comments for the full rationale. Kept here as a duplicate on purpose (this
	// class's own convention), not shared, so a future change to one doesn't silently retune the
	// other without a deliberate edit to both.
	const FName ShotType = State->SelectedShotType;

	float RawDolly = GetChannelValue(EPhysicalChannel::LS_Y);
	float RawTruck = GetChannelValue(EPhysicalChannel::LS_X);
	float RawPedestal = GetChannelValue(EPhysicalChannel::RT) - GetChannelValue(EPhysicalChannel::LT);
	float RawPanStick = GetChannelValue(EPhysicalChannel::RS_X);
	float RawTiltStick = GetChannelValue(EPhysicalChannel::RS_Y);
	float RawRollStick = (bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f);

	// Mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own smoothing block exactly --
	// see that method's own comment for the full rationale. "Same stick feel before and during a
	// take" means the global smoothing config must apply here too, not just live. Damping
	// sensitivity is a per-axis-group slider now (State->TranslationDampingSpeed/
	// RotationDampingSpeed, Shot Type sheet), not a shared fixed constant.
	if (State->bSmoothTranslation)
	{
		const float Speed = State->TranslationDampingSpeed;
		SmoothedStickTranslation.X = FMath::FInterpTo(SmoothedStickTranslation.X, RawDolly, DeltaTime, Speed);
		SmoothedStickTranslation.Y = FMath::FInterpTo(SmoothedStickTranslation.Y, RawTruck, DeltaTime, Speed);
		SmoothedStickTranslation.Z = FMath::FInterpTo(SmoothedStickTranslation.Z, RawPedestal, DeltaTime, Speed);
		RawDolly = SmoothedStickTranslation.X;
		RawTruck = SmoothedStickTranslation.Y;
		RawPedestal = SmoothedStickTranslation.Z;
	}
	else
	{
		SmoothedStickTranslation = FVector(RawDolly, RawTruck, RawPedestal);
	}
	if (State->bSmoothRotation)
	{
		const float Speed = State->RotationDampingSpeed;
		SmoothedStickRotation.X = FMath::FInterpTo(SmoothedStickRotation.X, RawPanStick, DeltaTime, Speed);
		SmoothedStickRotation.Y = FMath::FInterpTo(SmoothedStickRotation.Y, RawTiltStick, DeltaTime, Speed);
		SmoothedStickRotation.Z = FMath::FInterpTo(SmoothedStickRotation.Z, RawRollStick, DeltaTime, Speed);
		RawPanStick = SmoothedStickRotation.X;
		RawTiltStick = SmoothedStickRotation.Y;
		RawRollStick = SmoothedStickRotation.Z;
	}
	else
	{
		SmoothedStickRotation = FVector(RawPanStick, RawTiltStick, RawRollStick);
	}

	float DollyValue = RawDolly;
	float TruckValue = RawTruck;
	float PedestalValue = RawPedestal;

	float PanValue, TiltValue;
	if (ShotType == TEXT("Zolly"))
	{
		PanValue = 0.f;
		TiltValue = 0.f;
	}
	else
	{
		const float RotRate = CameraTakeRecordingContext::PanTiltRateDegPerSec * State->RotationSpeedMultiplier * DeltaTime;
		PanValue = RawPanStick * RotRate;
		TiltValue = RawTiltStick * RotRate;
	}

	// Roll: Free Operate only, via LB (left) / RB (right) held -- unused for Dolly In/Out and Zolly
	// (Zolly's LB/RB is unused too now -- see the dolly-zoom block near the end of this function).
	float RollValue = (ShotType == TEXT("Free")) ? RawRollStick : 0.f;

	// Manual per-binding locks (Shot sheet's lock icons) apply during recording too -- "same stick
	// feel before and during a take" means a lock set live must still be a lock while rolling.
	if (State->LockedBindings.Contains(TEXT("LStickY"))) { DollyValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("LStickX"))) { TruckValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("RStickY"))) { TiltValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("RStickX"))) { PanValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("LTRT"))) { PedestalValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("LBRB"))) { RollValue = 0.f; }

	// Mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own Follow flag exactly (this
	// class's own "duplicate, never share" convention) -- "same stick feel before and during a take"
	// must include Follow's position-tracking too, or a recorded take would drift off whatever the
	// operator saw live while framing it. Dolly/Truck/Pedestal stay fully live (see the NewLocation
	// override below).
	const bool bFollowActive = State->bFollowEnabled && State->TrackingTargetActor.IsValid();

	// Per explicit user request: mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own
	// Look Lock override exactly (this class's own "duplicate, never share" convention) -- "same
	// stick feel before and during a take" must include what tracking overrides too, or a recorded
	// take would behave differently from what the operator saw live while framing it.
	const bool bLookLockOverride = State->bLookLocked;
	if (bLookLockOverride && ShotType != TEXT("Zolly"))
	{
		PanValue = 0.f;
		TiltValue = 0.f;
		RollValue = 0.f;
	}
	// Per explicit user request ("Zolly is perfectly made when in tracking, use the same when
	// manual"): unconditional now, mirroring FCameraLiveOperationContext::ApplyMovementAndRotation.
	const bool bZolly = (ShotType == TEXT("Zolly"));
	if (bZolly)
	{
		TruckValue = 0.f;
	}

	FRotator Rot = Actor->GetActorRotation();
	Rot.Yaw += PanValue;
	Rot.Pitch += TiltValue;
	Rot.Roll += RollValue * CameraTakeRecordingContext::RollRateDegPerSec * DeltaTime;

	const float Speed = CameraTakeRecordingContext::MovementSpeedBaseCmPerSec * State->MovementSpeedMultiplier;
	const FVector OldActorLocation = Actor->GetActorLocation();
	FVector NewLocation = OldActorLocation;
	NewLocation += Rot.RotateVector(FVector(DollyValue, TruckValue, 0.f)) * DeltaTime * Speed;

	if (FMath::Abs(PedestalValue) > KINDA_SMALL_NUMBER)
	{
		NewLocation += FVector(0.f, 0.f, PedestalValue) * DeltaTime * Speed;
	}

	ClampToAxisLimits(Rot, NewLocation);

	// Mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own Follow block exactly -- see
	// that function's comment for the full rationale, including why this must run before the Zolly
	// dolly-zoom block below.
	if (bFollowActive)
	{
		const FVector TargetLocation = State->TrackingTargetActor->GetActorLocation();
		if (!State->bFollowAnchorValid || State->FollowAnchorTarget != State->TrackingTargetActor)
		{
			State->FollowOffset = OldActorLocation - TargetLocation;
			State->bFollowAnchorValid = true;
			State->FollowAnchorTarget = State->TrackingTargetActor;
		}
		else
		{
			State->FollowOffset += NewLocation - OldActorLocation;
			NewLocation = TargetLocation + State->FollowOffset;
		}
	}
	else
	{
		State->bFollowAnchorValid = false;
	}

	Actor->SetActorRotation(Rot);
	Actor->SetActorLocation(NewLocation);

	// Zolly dolly-zoom -- mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own block
	// exactly (see there for the full rationale/formula, including the Manual Focus Distance
	// fallback when no locked target is available). Always active for Zolly now.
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
			else if (bFollowActive)
			{
				// Mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own Follow-without-
				// Look-Lock branch exactly -- see that function's comment for the full rationale.
				const FVector TargetLocation = State->TrackingTargetActor->GetActorLocation();
				OldDistance = FVector::Dist(OldActorLocation, TargetLocation);
				NewDistance = FVector::Dist(NewLocation, TargetLocation);
				bHaveDistance = true;
			}

			if (!bHaveDistance)
			{
				OldDistance = CineCamera->FocusSettings.ManualFocusDistance;
				const float DollyDistanceMovedCm = DollyValue * DeltaTime * Speed;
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

void FCameraTakeRecordingContext::ClampToAxisLimits(FRotator& Rot, FVector& NewLocation) const
{
	// Exact duplicate of FCameraLiveOperationContext::ClampToAxisLimits -- see that function's
	// comment for the full rationale (orthonormal-basis decompose/reclamp/recombine for Dolly/
	// Truck/Pedestal, wrap-safe FindDeltaAngleDegrees for Pan/Tilt/Roll). Anchored to THIS take's
	// own BaseLocation/BaseRotation, not the live context's.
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

void FCameraTakeRecordingContext::ApplyLookLockOffset()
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

	AActor* Target = State->TrackingTargetActor.Get();
	FVector Origin, BoxExtent;
	Target->GetActorBounds(/*bOnlyCollidingComponents*/ false, Origin, BoxExtent);
	const FVector BBoxCentreLocal = Target->GetActorTransform().InverseTransformPosition(Origin);
	const FVector OperatorOffsetLocal(0.f, State->LookLockOffsetRightCm, State->LookLockOffsetUpCm);
	CineActor->LookatTrackingSettings.RelativeOffset = BBoxCentreLocal + OperatorOffsetLocal;
	CineActor->LookatTrackingSettings.bDrawDebugLookAtTrackingPosition = State->bDebugLookAtPointEnabled;
}

void FCameraTakeRecordingContext::ApplyFocusLockDistance()
{
	// Exact mirror of FCameraLiveOperationContext::ApplyFocusLockDistance -- see that method's own
	// header comment for the full rationale.
	if (!State->bFocusLocked || !State->TrackingTargetActor.IsValid())
	{
		return;
	}
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera || CineCamera->FocusSettings.FocusMethod != ECameraFocusMethod::Tracking)
	{
		return;
	}

	AActor* Target = State->TrackingTargetActor.Get();
	FVector Origin, BoxExtent;
	Target->GetActorBounds(/*bOnlyCollidingComponents*/ false, Origin, BoxExtent);
	CineCamera->FocusSettings.ManualFocusDistance = FVector::Dist(Actor->GetActorLocation(), Origin);
}

void FCameraTakeRecordingContext::ApplyCameraShake(float DeltaTime)
{
	// Exact mirror of FCameraLiveOperationContext::ApplyCameraShake -- see that method's own header
	// comment for the full rationale (sets, never adds to, the camera COMPONENT's relative
	// transform, so it can never drift or fight the actor-level systems above).
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera)
	{
		return;
	}

	if (!State->bCameraShakeEnabled)
	{
		CineCamera->SetRelativeLocation(FVector::ZeroVector);
		CineCamera->SetRelativeRotation(FRotator::ZeroRotator);
		return;
	}

	const FCameraShakePresetDefinition* Preset = nullptr;
	for (const FCameraShakePresetDefinition& Candidate : GetCameraShakePresetDefinitions())
	{
		if (Candidate.Id == State->SelectedCameraShakePresetId)
		{
			Preset = &Candidate;
			break;
		}
	}
	if (!Preset)
	{
		return;
	}

	ShakeTimeAccumulator += DeltaTime;
	const float Intensity = State->CameraShakeIntensity / 100.f;

	const FRotator RotOffset(
		FMath::PerlinNoise1D(ShakeTimeAccumulator * Preset->PitchFrequencyHz + 11.3f) * Preset->PitchAmplitudeDeg * Intensity,
		FMath::PerlinNoise1D(ShakeTimeAccumulator * Preset->YawFrequencyHz + 47.9f) * Preset->YawAmplitudeDeg * Intensity,
		FMath::PerlinNoise1D(ShakeTimeAccumulator * Preset->RollFrequencyHz + 91.1f) * Preset->RollAmplitudeDeg * Intensity);
	const FVector LocOffset(
		FMath::PerlinNoise1D(ShakeTimeAccumulator * Preset->ForwardFrequencyHz + 3.7f) * Preset->ForwardAmplitudeCm * Intensity,
		FMath::PerlinNoise1D(ShakeTimeAccumulator * Preset->RightFrequencyHz + 61.3f) * Preset->RightAmplitudeCm * Intensity,
		FMath::PerlinNoise1D(ShakeTimeAccumulator * Preset->UpFrequencyHz + 29.1f) * Preset->UpAmplitudeCm * Intensity);

	CineCamera->SetRelativeRotation(RotOffset);
	CineCamera->SetRelativeLocation(LocOffset);
}

void FCameraTakeRecordingContext::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
	// Edge-triggered auto-pop (Doc 20 §5) -- MUST NOT be a level check. bIsRecording() is ALSO false
	// at arm-time, before the operator has pressed A to actually start recording; a level check here
	// would pop this context on its very first Tick(), immediately after being armed, before any
	// recording happens.
	const bool bNowRecording = UTheatreCameraTake::bIsRecording();
	if (bWasRecording && !bNowRecording)
	{
		// Transitioned true -> false: recording just stopped. Pop self. Mirrors
		// FCameraTargetPickContext::Close()'s own pop call exactly.
		FTheatreCameraConsoleModule::Get().PopOverlayContext(Actor.Get());
		return; // do not touch Actor or any member after popping -- this object may already be destroyed.
	}
	bWasRecording = bNowRecording;

	if (Actor.IsValid())
	{
		ApplyLookLockOffset();
		ApplyMotion(DeltaTime);
		ApplyFocusLockDistance();
		ApplyCameraShake(DeltaTime);

		// Same DOF forwarding + optional debug visualization as FCameraLiveOperationContext::Tick --
		// keeps working through a take, not just live operation (SyncDepthOfFieldPreviewVolume is
		// idempotent/shared, so both contexts calling it every frame is harmless).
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

bool FCameraTakeRecordingContext::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();

	// LB/RB: same per-shot-type held state FCameraLiveOperationContext tracks -- interpreted in
	// ApplyMotion (Roll, Free Operate) / ApplyOptics (zoom, Zolly); no effect at all for Dolly In/Out.
	// Release is handled in HandleKeyUpEvent below.
	if (Key == EKeys::Gamepad_LeftShoulder) { bLBHeld = true; return true; }
	if (Key == EKeys::Gamepad_RightShoulder) { bRBHeld = true; return true; }

	// D-Pad: same movement/rotation speed dials as FCameraLiveOperationContext (State->
	// MovementSpeedMultiplier/RotationSpeedMultiplier are shared, not per-context, precisely so this
	// take feels the same as whatever speed was already dialled in live).
	if (!InKeyEvent.IsRepeat())
	{
		// Per explicit user request: mirrors FCameraLiveOperationContext::HandleKeyDownEvent's own
		// rotation-dial exemption -- no-op (still consumed) for Free/Dolly In-Out while Look Lock is
		// on; Zolly is exempt (its R-Stick is unconditionally disabled by the preset either way).
		const bool bRotationDialOverridden = State->bLookLocked && State->SelectedShotType != TEXT("Zolly");
		if (Key == EKeys::Gamepad_DPad_Up)
		{
			if (!bRotationDialOverridden)
			{
				State->RotationSpeedMultiplier = FMath::Clamp(State->RotationSpeedMultiplier + 0.25f, 0.2f, 5.f);
			}
			return true;
		}
		if (Key == EKeys::Gamepad_DPad_Down)
		{
			if (!bRotationDialOverridden)
			{
				State->RotationSpeedMultiplier = FMath::Clamp(State->RotationSpeedMultiplier - 0.25f, 0.2f, 5.f);
			}
			return true;
		}
		if (Key == EKeys::Gamepad_DPad_Right)
		{
			State->MovementSpeedMultiplier = FMath::Clamp(State->MovementSpeedMultiplier + 0.25f, 0.2f, 5.f);
			return true;
		}
		if (Key == EKeys::Gamepad_DPad_Left)
		{
			State->MovementSpeedMultiplier = FMath::Clamp(State->MovementSpeedMultiplier - 0.25f, 0.2f, 5.f);
			return true;
		}
	}

	// Claimed-and-swallowed no-ops (Doc 20 §1 claim table): would otherwise silently mutate the
	// root's persistent toggle/assignment state while the take is armed, only to surface confusingly
	// once the take ends and the root becomes authoritative again.
	if (Key == EKeys::Gamepad_FaceButton_Left || Key == EKeys::Gamepad_FaceButton_Top
		|| Key == EKeys::Gamepad_Special_Right || Key == EKeys::Gamepad_Special_Left
		|| Key == EKeys::Gamepad_LeftThumbstick || Key == EKeys::Gamepad_RightThumbstick)
	{
		return true;
	}

	// FaceButton_Bottom (A) / FaceButton_Right (B): deliberately NOT claimed here -- falls through,
	// via the root's ContextStack.Top() delegation (Doc 20 §0.3/§3), to root's (bug-fixed, §2.1)
	// record start/stop trigger and its existing stop-without-commit/cancel-countdown logic.
	return false;
}

bool FCameraTakeRecordingContext::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();

	// LB/RB release -- clears the hold state started in HandleKeyDownEvent above. Mirrors
	// FCameraLiveOperationContext::HandleKeyUpEvent's own LB/RB release handling exactly.
	if (Key == EKeys::Gamepad_LeftShoulder) { bLBHeld = false; return true; }
	if (Key == EKeys::Gamepad_RightShoulder) { bRBHeld = false; return true; }

	// No other key claimed by HandleKeyDownEvent needs release-side handling -- everything else
	// falls through to the base class default.
	return false;
}

bool FCameraTakeRecordingContext::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent)
{
	if (EPhysicalChannel* Channel = CameraTakeRecordingContext::AnalogChannelForKey(InAnalogInputEvent.GetKey()))
	{
		ChannelAccum[static_cast<uint8>(*Channel)] += InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	return false;
}
