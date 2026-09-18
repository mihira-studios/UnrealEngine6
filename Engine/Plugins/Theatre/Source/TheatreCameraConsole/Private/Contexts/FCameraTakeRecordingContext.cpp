// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraTakeRecordingContext.h"

#include "CameraConsoleState.h"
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
	constexpr int32 NumGears = 5;
	constexpr float GearSpeeds[NumGears] = { 0.25f, 1.f, 3.f, 8.f, 20.f };
	constexpr float FocalRateMmPerSec = 25.f;
	constexpr float RollRateDegPerSec = 45.f;
	constexpr float PanTiltRateDegPerSec = 60.f;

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

	float DollyValue = GetChannelValue(EPhysicalChannel::LS_Y);
	float TruckValue = GetChannelValue(EPhysicalChannel::LS_X);
	float PedestalValue = GetChannelValue(EPhysicalChannel::RT) - GetChannelValue(EPhysicalChannel::LT);

	float PanValue, TiltValue;
	if (ShotType == TEXT("Zolly"))
	{
		PanValue = 0.f;
		TiltValue = 0.f;
	}
	else
	{
		const float RotRate = CameraTakeRecordingContext::PanTiltRateDegPerSec
			* CameraTakeRecordingContext::GearSpeeds[FMath::Clamp(State->RotationGearIndex, 0, CameraTakeRecordingContext::NumGears - 1)]
			* DeltaTime;
		PanValue = GetChannelValue(EPhysicalChannel::RS_X) * RotRate;
		TiltValue = GetChannelValue(EPhysicalChannel::RS_Y) * RotRate;
	}

	// Roll: Free Operate only, via LB (left) / RB (right) held -- see ApplyOptics for Zolly's LB/RB
	// (zoom) and Dolly In/Out's (disabled).
	float RollValue = (ShotType == TEXT("Free")) ? ((bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f)) : 0.f;

	// Manual per-binding locks (Shot sheet's lock icons) apply during recording too -- "same stick
	// feel before and during a take" means a lock set live must still be a lock while rolling.
	if (State->LockedBindings.Contains(TEXT("LStickY"))) { DollyValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("LStickX"))) { TruckValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("RStickY"))) { TiltValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("RStickX"))) { PanValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("LTRT"))) { PedestalValue = 0.f; }
	if (State->LockedBindings.Contains(TEXT("LBRB"))) { RollValue = 0.f; }

	FRotator Rot = Actor->GetActorRotation();
	Rot.Yaw += PanValue;
	Rot.Pitch += TiltValue;
	Rot.Roll += RollValue * CameraTakeRecordingContext::RollRateDegPerSec * DeltaTime;
	Actor->SetActorRotation(Rot);

	const float Speed = CameraTakeRecordingContext::GearSpeeds[FMath::Clamp(State->GearIndex, 0, CameraTakeRecordingContext::NumGears - 1)] * 100.f;
	Actor->AddActorLocalOffset(FVector(DollyValue, TruckValue, 0.f) * DeltaTime * Speed);

	if (FMath::Abs(PedestalValue) > KINDA_SMALL_NUMBER)
	{
		Actor->AddActorWorldOffset(FVector(0.f, 0.f, PedestalValue) * DeltaTime * Speed);
	}
}

void FCameraTakeRecordingContext::ApplyOptics(float DeltaTime)
{
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera)
	{
		return;
	}

	// Exactly mirrors FCameraLiveOperationContext::ApplyOpticalChannels's console-wiring branch:
	// Free Operate's LB/RB drive Roll instead (ApplyMotion above) -- no zoom here. Dolly In/Out's
	// LB/RB are disabled entirely -- no zoom. Only Zolly zooms, at the standard rate, subject to the
	// same "LBRB" manual lock ApplyMotion checks for Roll.
	if (State->SelectedShotType != TEXT("Zolly"))
	{
		return;
	}

	const float FocalValue = State->LockedBindings.Contains(TEXT("LBRB")) ? 0.f : (bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f);
	if (FMath::Abs(FocalValue) > KINDA_SMALL_NUMBER)
	{
		const float MinFocal = CineCamera->LensSettings.MinFocalLength > 0.f ? CineCamera->LensSettings.MinFocalLength : 4.f;
		const float MaxFocal = CineCamera->LensSettings.MaxFocalLength > 0.f ? CineCamera->LensSettings.MaxFocalLength : 1000.f;
		const float NewFocal = FMath::Clamp(CineCamera->CurrentFocalLength + FocalValue * CameraTakeRecordingContext::FocalRateMmPerSec * State->ZoomSpeedMultiplier * DeltaTime, MinFocal, MaxFocal);
		CineCamera->SetCurrentFocalLength(NewFocal);
	}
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
		ApplyMotion(DeltaTime);
		ApplyOptics(DeltaTime);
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

	// D-Pad: same movement/rotation speed dials as FCameraLiveOperationContext (State->GearIndex/
	// RotationGearIndex are shared, not per-context, precisely so this take feels the same as
	// whatever speed was already dialled in live).
	if (!InKeyEvent.IsRepeat())
	{
		if (Key == EKeys::Gamepad_DPad_Up)
		{
			State->RotationGearIndex = FMath::Clamp(State->RotationGearIndex + 1, 0, CameraTakeRecordingContext::NumGears - 1);
			return true;
		}
		if (Key == EKeys::Gamepad_DPad_Down)
		{
			State->RotationGearIndex = FMath::Clamp(State->RotationGearIndex - 1, 0, CameraTakeRecordingContext::NumGears - 1);
			return true;
		}
		if (Key == EKeys::Gamepad_DPad_Right)
		{
			State->GearIndex = FMath::Clamp(State->GearIndex + 1, 0, CameraTakeRecordingContext::NumGears - 1);
			return true;
		}
		if (Key == EKeys::Gamepad_DPad_Left)
		{
			State->GearIndex = FMath::Clamp(State->GearIndex - 1, 0, CameraTakeRecordingContext::NumGears - 1);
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
