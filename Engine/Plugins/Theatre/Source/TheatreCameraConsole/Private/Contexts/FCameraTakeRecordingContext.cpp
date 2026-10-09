// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraTakeRecordingContext.h"

#include "CameraConsoleCameraAccess.h"
#include "CameraConsoleState.h"
#include "CameraShakePresets.h"
#include "TheatreCameraConsoleModule.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "InputCoreTypes.h"
#include "Math/SpringMath.h"
#include "TimelineObjects/TheatreCameraTake.h"

namespace CameraTakeRecordingContext
{
	// Duplicated (not shared) from FCameraLiveOperationContext.cpp's own anonymous namespace, same
	// values -- this class's own established convention (see its header comment): "wrong feel is
	// immediately visible/retunable at the physical-gamepad checkpoint, not silently-wrong data".
	// Per explicit user request: Roll now shares Pan/Tilt's own base rate (was 45, independently, for
	// Roll specifically), and both moved from 60 to 30 deg/s at 1x.
	constexpr float RollRateDegPerSec = 30.f;
	constexpr float PanTiltRateDegPerSec = 30.f;
	// Per explicit user request, 500 cm/s at 1x (was 200).
	constexpr float MovementSpeedBaseCmPerSec = 500.f; // MovementSpeedMultiplier scales against this

	// Duplicated (same reasoning) from FCameraLiveOperationContext.cpp's own anonymous namespace --
	// see that file's comment for the full rationale.
	constexpr float TargetOffsetRateCmPerSec = 500.f;
	constexpr float TargetOffsetRangeCm = 5000.f * 100.f;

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
	// RotationDampingSpeed, Shot Type sheet), not a shared fixed constant. The accumulator itself
	// lives on State, not a private member here (per explicit user report: recording while
	// smoothing is on plays back jerky) -- so starting/stopping a recording mid-move continues the
	// SAME eased value the live context had already converged to, instead of resetting to zero and
	// baking a ramp-up glitch into the very start of the take.
	if (State->bSmoothTranslation)
	{
		const float Speed = State->TranslationDampingSpeed;
		State->SmoothedStickTranslation.X = FMath::FInterpTo(State->SmoothedStickTranslation.X, RawDolly, DeltaTime, Speed);
		State->SmoothedStickTranslation.Y = FMath::FInterpTo(State->SmoothedStickTranslation.Y, RawTruck, DeltaTime, Speed);
		State->SmoothedStickTranslation.Z = FMath::FInterpTo(State->SmoothedStickTranslation.Z, RawPedestal, DeltaTime, Speed);
		RawDolly = State->SmoothedStickTranslation.X;
		RawTruck = State->SmoothedStickTranslation.Y;
		RawPedestal = State->SmoothedStickTranslation.Z;
	}
	else
	{
		State->SmoothedStickTranslation = FVector(RawDolly, RawTruck, RawPedestal);
	}
	if (State->bSmoothRotation)
	{
		const float Speed = State->RotationDampingSpeed;
		State->SmoothedStickRotation.X = FMath::FInterpTo(State->SmoothedStickRotation.X, RawPanStick, DeltaTime, Speed);
		State->SmoothedStickRotation.Y = FMath::FInterpTo(State->SmoothedStickRotation.Y, RawTiltStick, DeltaTime, Speed);
		State->SmoothedStickRotation.Z = FMath::FInterpTo(State->SmoothedStickRotation.Z, RawRollStick, DeltaTime, Speed);
		RawPanStick = State->SmoothedStickRotation.X;
		RawTiltStick = State->SmoothedStickRotation.Y;
		RawRollStick = State->SmoothedStickRotation.Z;
	}
	else
	{
		State->SmoothedStickRotation = FVector(RawPanStick, RawTiltStick, RawRollStick);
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

		// Mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own Target Offset R-Stick
		// repurposing exactly -- see that function's comment for the full rationale (fixed there
		// after an explicit user report that R-Stick was being disabled, not repurposed, since this
		// used to be gated on bFocusLocked instead of reusing this same bLookLockOverride condition).
		float RawOffsetX = GetChannelValue(EPhysicalChannel::RS_X);
		float RawOffsetY = GetChannelValue(EPhysicalChannel::RS_Y);
		if (State->bSmoothTranslation)
		{
			const float OffsetSmoothSpeed = State->TranslationDampingSpeed;
			State->SmoothedTargetOffsetStick.X = FMath::FInterpTo(State->SmoothedTargetOffsetStick.X, RawOffsetX, DeltaTime, OffsetSmoothSpeed);
			State->SmoothedTargetOffsetStick.Y = FMath::FInterpTo(State->SmoothedTargetOffsetStick.Y, RawOffsetY, DeltaTime, OffsetSmoothSpeed);
			RawOffsetX = State->SmoothedTargetOffsetStick.X;
			RawOffsetY = State->SmoothedTargetOffsetStick.Y;
		}
		else
		{
			State->SmoothedTargetOffsetStick = FVector2D(RawOffsetX, RawOffsetY);
		}

		State->LookLockOffsetRightCm = FMath::Clamp(
			State->LookLockOffsetRightCm + RawOffsetX * CameraTakeRecordingContext::TargetOffsetRateCmPerSec * DeltaTime,
			-CameraTakeRecordingContext::TargetOffsetRangeCm, CameraTakeRecordingContext::TargetOffsetRangeCm);
		State->LookLockOffsetUpCm = FMath::Clamp(
			State->LookLockOffsetUpCm + RawOffsetY * CameraTakeRecordingContext::TargetOffsetRateCmPerSec * DeltaTime,
			-CameraTakeRecordingContext::TargetOffsetRangeCm, CameraTakeRecordingContext::TargetOffsetRangeCm);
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
	// Same movement space as live operation (FCameraConsoleState::bLocalMovement), so a take records
	// exactly how the camera moved while rehearsing.
	if (State->bLocalMovement)
	{
		NewLocation += Rot.RotateVector(FVector(DollyValue, TruckValue, 0.f)) * DeltaTime * Speed;
	}
	else
	{
		const FRotator YawOnly(0.f, Rot.Yaw, 0.f);
		NewLocation += (YawOnly.RotateVector(FVector::ForwardVector) * DollyValue + YawOnly.RotateVector(FVector::RightVector) * TruckValue) * DeltaTime * Speed;
	}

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
		// Mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own fix exactly: measured
		// via GetActorBounds()'s world-space Origin, not GetActorLocation(), which stays frozen at
		// spawn for a USD-driven character whose animated motion lives on the skeletal mesh
		// component rather than the actor root (diagnosed live via logging -- TargetLocation read as
		// a constant (0,0,0) every tick, which is exactly what made Follow never move the camera).
		FVector BoundsOrigin, BoundsExtent;
		State->TrackingTargetActor->GetActorBounds(/*bOnlyCollidingComponents*/ false, BoundsOrigin, BoundsExtent);
		const FVector TargetLocation = BoundsOrigin;
		if (!State->bFollowAnchorValid || State->FollowAnchorTarget != State->TrackingTargetActor)
		{
			State->FollowOffset = OldActorLocation - TargetLocation;
			State->bFollowAnchorValid = true;
			State->FollowAnchorTarget = State->TrackingTargetActor;
		}
		else
		{
			State->FollowOffset += NewLocation - OldActorLocation;
			// Mirrors FCameraLiveOperationContext::ApplyMovementAndRotation's own jitter fix exactly
			// (eases toward the target instead of snapping, since the target's own position only
			// updates once per fixed-step USD frame) -- "same stick feel before and during a take"
			// must include this too, or a recorded take would jitter-step even though the operator
			// saw smooth motion while framing it live.
			const FVector DesiredFollowLocation = TargetLocation + State->FollowOffset;
			NewLocation = FMath::VInterpTo(OldActorLocation, DesiredFollowLocation, DeltaTime, State->FollowSmoothingSpeed);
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
				// Look-Lock branch exactly, including its GetActorBounds() fix -- see that function's
				// comment for the full rationale.
				FVector BoundsOrigin, BoundsExtent;
				State->TrackingTargetActor->GetActorBounds(/*bOnlyCollidingComponents*/ false, BoundsOrigin, BoundsExtent);
				OldDistance = FVector::Dist(OldActorLocation, BoundsOrigin);
				NewDistance = FVector::Dist(NewLocation, BoundsOrigin);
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

	// Mirrors FCameraLiveOperationContext::ApplyLookLockOffset's own live update exactly -- see that
	// function's comment for the full rationale.
	CineActor->LookatTrackingSettings.LookAtTrackingInterpSpeed = State->LookLockSmoothingSpeed;
}

void FCameraTakeRecordingContext::ApplyFocusLockDistance(float DeltaTime)
{
	// Exact mirror of FCameraLiveOperationContext::ApplyFocusLockDistance -- see that method's own
	// header comment for the full rationale, including why this is gated on State->bFocusTouchOverride
	// and unconditionally re-asserts Tracking below, rather than trusting live FocusMethod as its own
	// gate (an external USD resync -- e.g. a timeline scrub during a take -- can reset it).
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!State->bFocusLocked || !State->TrackingTargetActor.IsValid() || State->bFocusTouchOverride || !CineCamera)
	{
		State->bFocusRackPrimed = false;
		return;
	}

	AActor* Target = State->TrackingTargetActor.Get();
	FVector Origin, BoxExtent;
	Target->GetActorBounds(/*bOnlyCollidingComponents*/ false, Origin, BoxExtent);

	// Mirrors FCameraLiveOperationContext::ApplyFocusLockDistance's own fix exactly -- see that
	// function's comment for the full rationale (RelativeOffset + axis-projected-depth, matching
	// UCineCameraComponent::GetDesiredFocusDistance exactly instead of disagreeing with it).

	const FVector CameraLocation = Actor->GetActorLocation();
	const FVector CameraForward = Actor->GetActorForwardVector();
	const bool bTargetBehindCamera = FVector::DotProduct(CameraForward, Origin - CameraLocation) < 0.f;
	float TargetDistance;
	if (bTargetBehindCamera)
	{
		TargetDistance = 0.f;
	}
	else
	{
		FVector OutClosestPoint;
		FMath::PointDistToLine(Origin, CameraForward, CameraLocation, OutClosestPoint);
		TargetDistance = (OutClosestPoint - CameraLocation).Size();
	}

	// Smooth Focus rack -- exact mirror of FCameraLiveOperationContext::ApplyFocusLockDistance's own;
	// the rack state lives on the shared State so a Record/Stop hand-off mid-rack stays continuous.
	if (!State->bFocusRackPrimed)
	{
		const float CurrentDistance = CineCamera->FocusSettings.ManualFocusDistance;
		State->FocusRackLastOutput = CurrentDistance > 0.f ? CurrentDistance : TargetDistance;
		State->FocusRackOffset = State->FocusRackIntermediate = 0.f;
		State->FocusRackOffsetVelocity = State->FocusRackIntermediateVelocity = 0.f;
		State->FocusRackTarget = nullptr;
		State->bFocusRackPrimed = true;
	}
	// Target out of frame (or behind the camera): HOLD focus where it is instead of following it -- re-driven
	// each tick so the hold survives camera moves. Forgetting FocusRackTarget makes its return go through
	// the retarget path below: output continuous, then racks (Smooth Focus) / snaps back onto the target.
	if (!IsPointInCameraFrame(CineCamera, Origin))
	{
		State->FocusRackTarget = nullptr;
		DriveTrackingFocusAtDistance(CineCamera, State->FocusRackLastOutput);
		return;
	}
	if (State->FocusRackTarget.Get() != Target)
	{
		const float OffsetDelta = (State->FocusRackLastOutput - TargetDistance) - State->FocusRackOffset;
		State->FocusRackOffset += OffsetDelta;
		State->FocusRackIntermediate += OffsetDelta;
		State->FocusRackTarget = Target;
	}

	const float SmoothingTime = State->bSmoothFocus && State->FocusDampingSpeed > 0.f ? 6.f / State->FocusDampingSpeed : 0.f;
	SpringMath::CriticalDoubleSpringDamper(State->FocusRackOffset, State->FocusRackOffsetVelocity,
		State->FocusRackIntermediate, State->FocusRackIntermediateVelocity, 0.f, SmoothingTime, DeltaTime);

	State->FocusRackLastOutput = FMath::Max(0.f, TargetDistance + State->FocusRackOffset);
	DriveTrackingFocusAtDistance(CineCamera, State->FocusRackLastOutput);
}

void FCameraTakeRecordingContext::ApplyManualFocusSelfHeal()
{
	// Exact mirror of the self-heal block inside FCameraLiveOperationContext::ApplyFocusNearFar --
	// see that function's own comment for the full rationale. A standalone method here (not folded
	// into an existing per-tick function) since this context has no X/Y focus-rack touch input at
	// all to piggyback on.
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera || CineCamera->FocusSettings.FocusMethod != ECameraFocusMethod::Manual)
	{
		return;
	}
	if (CineCamera->FocusSettings.ManualFocusDistance > 0.f)
	{
		State->LastKnownGoodManualFocusDistanceCm = CineCamera->FocusSettings.ManualFocusDistance;
	}
	else
	{
		CineCamera->FocusSettings.ManualFocusDistance = State->LastKnownGoodManualFocusDistanceCm > 0.f
			? State->LastKnownGoodManualFocusDistanceCm
			: 250.f * 100.f;
	}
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
	const bool bNowCountingDown = UTheatreCameraTake::bIsCountingDown();
	// Also pop when an ARMED countdown ends without recording (cancelled, or StartRecording failed):
	// before, only a recording -> stopped edge popped, so a cancelled countdown left this context on the
	// stack swallowing X/Y/Start/Back/stick clicks until the next recording.
	const bool bCountdownAbandoned = bWasCountingDown && !bNowCountingDown && !bNowRecording;
	bWasCountingDown = bNowCountingDown;
	if ((bWasRecording && !bNowRecording) || bCountdownAbandoned)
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
		ApplyFocusLockDistance(DeltaTime);
		ApplyManualFocusSelfHeal();
		ApplyCameraShake(DeltaTime);

		// Same DOF forwarding + optional debug visualization as FCameraLiveOperationContext::Tick --
		// keeps working through a take, not just live operation (SyncDepthOfFieldPreviewVolume is
		// idempotent/shared, so both contexts calling it every frame is harmless).
		if (UCineCameraComponent* CineCamera = GetCineCameraComponent())
		{
			SyncDepthOfFieldPreviewVolume(CineCamera);
			if (State->bDebugAperturePlaneEnabled)
			{
				DrawDepthOfFieldRangeDebugPlanes(CineCamera, State->bUseAsymmetricHyperfocalFormula);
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
