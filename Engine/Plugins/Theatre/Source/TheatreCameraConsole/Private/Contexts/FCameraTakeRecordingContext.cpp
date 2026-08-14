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
	// Mirrors FCameraLiveOperationContext's own private GearSpeeds table (Doc 14 §4.3) -- duplicated
	// here (not shared) since that table is a private static constexpr member of a different class.
	// Judgment call, recorded in .crew/RUN-STATE-camera-console-take-mode.md: reading State->GearIndex
	// keeps take-mode's stick feel identical to the live rig's, per Doc 20 §4.2's explicit "same stick
	// feel before and during a take" intent. Two-way door -- wrong feel is immediately
	// visible/retunable at the physical-gamepad checkpoint, not silently-wrong data.
	constexpr int32 NumGears = 5;
	constexpr float GearSpeeds[NumGears] = { 0.25f, 1.f, 3.f, 8.f, 20.f };

	// Optical/roll rates -- also duplicated from FCameraLiveOperationContext.cpp's own anonymous
	// namespace, same values, same "not specified by any design doc, wrong-feel is
	// immediately-visible/retunable, no over-engineering-guard halt applies" reasoning that file's own
	// comment already states for this class of constant.
	constexpr float FocalRateMmPerSec = 25.f;
	constexpr float FocusDistanceRateCmPerSec = 50.f;
	constexpr float RollRateDegPerSec = 45.f;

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

FCameraTakeRecordingContext::FCameraTakeRecordingContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState, const FTakeControlLockState& InLockState)
	: ITheatreCameraInputContext(InActor, InState)
	, LockState(InLockState)
{
}

UCineCameraComponent* FCameraTakeRecordingContext::GetCineCameraComponent() const
{
	return Actor.IsValid() ? Actor->GetComponentByClass<UCineCameraComponent>() : nullptr;
}

float FCameraTakeRecordingContext::GetActionValue(const FTakeControlMapping& Mapping, ETakeChannelAction Action) const
{
	// LB/RB are deliberately excluded -- they are digital buttons with no analog value to accumulate
	// (ApplyPedestalDrive applies them directly from bLBHeld/bRBHeld every Tick() instead); the
	// arbitration algorithm never reassigns them away from Pedestal for any lock state, so they never
	// need to participate here.
	float Sum = 0.f;
	if (Mapping.LS_X == Action) Sum += ChannelAccum[static_cast<uint8>(EPhysicalChannel::LS_X)];
	if (Mapping.LS_Y == Action) Sum += ChannelAccum[static_cast<uint8>(EPhysicalChannel::LS_Y)];
	if (Mapping.RS_X == Action) Sum += ChannelAccum[static_cast<uint8>(EPhysicalChannel::RS_X)];
	if (Mapping.RS_Y == Action) Sum += ChannelAccum[static_cast<uint8>(EPhysicalChannel::RS_Y)];
	if (Mapping.LT == Action) Sum += ChannelAccum[static_cast<uint8>(EPhysicalChannel::LT)];
	if (Mapping.RT == Action) Sum += ChannelAccum[static_cast<uint8>(EPhysicalChannel::RT)];
	return Sum;
}

void FCameraTakeRecordingContext::ApplyMotion(const FTakeControlMapping& Mapping, float DeltaTime)
{
	const float DollyValue = GetActionValue(Mapping, ETakeChannelAction::Dolly);
	const float TruckValue = GetActionValue(Mapping, ETakeChannelAction::Truck);
	const float PitchValue = GetActionValue(Mapping, ETakeChannelAction::Pitch);
	const float YawValue = GetActionValue(Mapping, ETakeChannelAction::Yaw);
	const float RollValue = GetActionValue(Mapping, ETakeChannelAction::Roll);

	const float Speed = CameraTakeRecordingContext::GearSpeeds[FMath::Clamp(State->GearIndex, 0, CameraTakeRecordingContext::NumGears - 1)] * 100.f;
	Actor->AddActorLocalOffset(FVector(DollyValue, TruckValue, 0.f) * DeltaTime * Speed);

	// Pitch/Yaw: raw per-frame analog value added directly, no DeltaTime scaling -- deliberately
	// matching FCameraLiveOperationContext::ApplyMovementAndRotation's Pan/Tilt treatment verbatim
	// (Doc 20 §4.2: "same stick feel before and during a take"). Roll keeps its own rate*DeltaTime
	// treatment, also matching the live rig's Roll exactly. Unconditional, like the root -- when a
	// rotation drive is Held/AimLocked, no channel ever resolves to Pitch/Yaw/Roll (see
	// FTakeControlArbitration's algorithm), so these are always zero in that case and this is a
	// harmless no-op write, not a special case to guard.
	FRotator Rot = Actor->GetActorRotation();
	Rot.Pitch += PitchValue;
	Rot.Yaw += YawValue;
	Rot.Roll += RollValue * CameraTakeRecordingContext::RollRateDegPerSec * DeltaTime;
	Actor->SetActorRotation(Rot);
}

void FCameraTakeRecordingContext::ApplyOptics(const FTakeControlMapping& Mapping, float DeltaTime)
{
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera)
	{
		return;
	}

	// True -> Tracking this frame; False -> Manual. Set unconditionally every frame -- no
	// ECameraFocusMethod::Disabled state is used anywhere in this codebase (Doc 20 §5 / the existing
	// "touch it, you own it" precedent in FCameraLiveOperationContext.cpp).
	CineCamera->FocusSettings.FocusMethod = Mapping.bAutofocusActive ? ECameraFocusMethod::Tracking : ECameraFocusMethod::Manual;

	if (Mapping.bAutofocusActive)
	{
		// Mirror the already-resolved tracking target from the prior Pick-Target flow -- read, don't
		// rewrite, LookatTrackingSettings itself (Doc 20 §0.4/§5).
		if (ACineCameraActor* CineCameraActor = Cast<ACineCameraActor>(Actor.Get()))
		{
			CineCamera->FocusSettings.TrackingFocusSettings.ActorToTrack = CineCameraActor->LookatTrackingSettings.ActorToTrack;
			CineCamera->FocusSettings.TrackingFocusSettings.RelativeOffset = CineCameraActor->LookatTrackingSettings.RelativeOffset;
		}
		// FocusDistance/FocalLength are never mapped to a channel while autofocus is active
		// (bAutofocusActive is true only when NumFocusActive==0) -- nothing else to apply this frame.
		return;
	}

	// Manual: only write a channel's value if the resolved mapping actually dedicates a channel to it
	// this configuration -- otherwise hold-last-value (never write), per Doc 20 §5.
	const bool bFocusDistanceMapped = Mapping.RS_Y == ETakeChannelAction::FocusDistance;
	const bool bFocalLengthMapped = Mapping.RS_Y == ETakeChannelAction::FocalLength
		|| Mapping.LT == ETakeChannelAction::FocalLength
		|| Mapping.RT == ETakeChannelAction::FocalLength;

	if (bFocusDistanceMapped)
	{
		const float FocusDistanceValue = GetActionValue(Mapping, ETakeChannelAction::FocusDistance);
		CineCamera->FocusSettings.ManualFocusDistance = FMath::Max(0.f,
			CineCamera->FocusSettings.ManualFocusDistance + FocusDistanceValue * CameraTakeRecordingContext::FocusDistanceRateCmPerSec * DeltaTime);
	}

	if (bFocalLengthMapped)
	{
		const float FocalLengthValue = GetActionValue(Mapping, ETakeChannelAction::FocalLength);
		const float MinFocal = CineCamera->LensSettings.MinFocalLength > 0.f ? CineCamera->LensSettings.MinFocalLength : 4.f;
		const float MaxFocal = CineCamera->LensSettings.MaxFocalLength > 0.f ? CineCamera->LensSettings.MaxFocalLength : 1000.f;
		const float NewFocal = FMath::Clamp(CineCamera->CurrentFocalLength + FocalLengthValue * CameraTakeRecordingContext::FocalRateMmPerSec * DeltaTime, MinFocal, MaxFocal);
		CineCamera->SetCurrentFocalLength(NewFocal);
	}
}

void FCameraTakeRecordingContext::ApplyPedestalDrive(float DeltaTime)
{
	// Continuous while held, mirroring FCameraLiveOperationContext::GetPedestalValue()'s
	// RT-increases/LT-decreases complementary-pair convention (RB here plays RT's role, LB plays
	// LT's): if both are held simultaneously they cancel rather than double up or fight.
	const float PedestalDrive = (bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f);
	if (FMath::Abs(PedestalDrive) <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	if (!Actor.IsValid())
	{
		return;
	}

	// Same Speed resolution as ApplyMotion() -- reuses GearSpeeds/State->GearIndex, no separate rate
	// constant.
	const float Speed = CameraTakeRecordingContext::GearSpeeds[FMath::Clamp(State->GearIndex, 0, CameraTakeRecordingContext::NumGears - 1)] * 100.f;
	Actor->AddActorWorldOffset(FVector(0.f, 0.f, PedestalDrive) * DeltaTime * Speed);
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
		const FTakeControlMapping Mapping = ResolveTakeControlMapping(LockState);
		ApplyMotion(Mapping, DeltaTime);
		ApplyOptics(Mapping, DeltaTime);
		ApplyPedestalDrive(DeltaTime);
	}

	for (float& Value : ChannelAccum)
	{
		Value = 0.f;
	}
}

bool FCameraTakeRecordingContext::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();

	// LB/RB: digital Pedestal-equivalent drive, continuous while held -- see header comment on
	// ApplyPedestalDrive. RB = increase/up, LB = decrease/down, mirroring the live rig's existing
	// RT-increases/LT-decreases Pedestal convention (Doc 20 §4.1). Release is handled in
	// HandleKeyUpEvent below.
	if (Key == EKeys::Gamepad_LeftShoulder) { bLBHeld = true; return true; }
	if (Key == EKeys::Gamepad_RightShoulder) { bRBHeld = true; return true; }

	// Claimed-and-swallowed no-ops (Doc 20 §1 claim table): would otherwise silently mutate the
	// root's persistent toggle/assignment state while the take is armed, only to surface confusingly
	// once the take ends and the root becomes authoritative again.
	if (Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down
		|| Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right
		|| Key == EKeys::Gamepad_FaceButton_Left || Key == EKeys::Gamepad_FaceButton_Top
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

	// LB/RB release -- clears the hold-drive started in HandleKeyDownEvent above. Mirrors
	// FCameraLiveOperationContext::HandleKeyUpEvent's bFocusNear/bFocusFar release handling exactly.
	if (Key == EKeys::Gamepad_LeftShoulder) { bLBHeld = false; return true; }
	if (Key == EKeys::Gamepad_RightShoulder) { bRBHeld = false; return true; }

	// No other key claimed by HandleKeyDownEvent needs release-side handling (see the header's
	// comment on this override) -- everything else falls through to the base class default.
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
