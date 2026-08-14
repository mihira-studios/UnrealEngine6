// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraLiveOperationContext.h"

#include "TheatreCameraConsoleModule.h"
#include "Widgets/SCameraHudOverlay.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "ITheatreViewportService.h"
#include "TheatreStatics.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Editor.h"
#include "Modules/ModuleManager.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STheatreToast.h"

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
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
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

void FCameraLiveOperationContext::ApplyMovementAndRotation(float DeltaTime)
{
	float PanValue = GetParamValue(ELogicalParam::Pan);
	float TiltValue = GetParamValue(ELogicalParam::Tilt);
	float RollValue = GetParamValue(ELogicalParam::Roll);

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

	const float DollyValue = GetParamValue(ELogicalParam::Dolly);
	const float TruckValue = GetParamValue(ELogicalParam::Truck);
	const float PedestalValue = GetPedestalValue();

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
	// back to Manual) -- mirrors the existing "touch focus, own focus" precedent verbatim.
	const bool bTouched = FMath::Abs(PanValue) > KINDA_SMALL_NUMBER
		|| FMath::Abs(TiltValue) > KINDA_SMALL_NUMBER
		|| FMath::Abs(RollValue) > KINDA_SMALL_NUMBER;

	if (!bTouched || !State->bEnableLookAtTracking)
	{
		return;
	}

	if (ACineCameraActor* CineCameraActor = Cast<ACineCameraActor>(Actor.Get()))
	{
		CineCameraActor->LookatTrackingSettings.bEnableLookAtTracking = false;
	}
	if (UCineCameraComponent* CineCamera = GetCineCameraComponent())
	{
		if (CineCamera->FocusSettings.FocusMethod == ECameraFocusMethod::Tracking)
		{
			CineCamera->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
		}
	}
	State->bEnableLookAtTracking = false;
	State->TrackingTargetDescription.Empty();
}

void FCameraLiveOperationContext::ApplyOpticalChannels(float DeltaTime)
{
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera)
	{
		return;
	}

	const float FocalValue = GetParamValue(ELogicalParam::Focal);
	if (FMath::Abs(FocalValue) > KINDA_SMALL_NUMBER)
	{
		const float MinFocal = CineCamera->LensSettings.MinFocalLength > 0.f ? CineCamera->LensSettings.MinFocalLength : 4.f;
		const float MaxFocal = CineCamera->LensSettings.MaxFocalLength > 0.f ? CineCamera->LensSettings.MaxFocalLength : 1000.f;
		const float NewFocal = FMath::Clamp(CineCamera->CurrentFocalLength + FocalValue * FocalRateMmPerSec * DeltaTime, MinFocal, MaxFocal);
		CineCamera->SetCurrentFocalLength(NewFocal);
	}

	const float FocusValue = GetParamValue(ELogicalParam::Focus);
	if (FMath::Abs(FocusValue) > KINDA_SMALL_NUMBER)
	{
		CineCamera->FocusSettings.FocusMethod = ECameraFocusMethod::Manual; // touch it, you own it
		CineCamera->FocusSettings.ManualFocusDistance = FMath::Max(0.f,
			CineCamera->FocusSettings.ManualFocusDistance + FocusValue * FocusChannelRateCmPerSec * DeltaTime);
		CineCamera->FocusSettings.bDrawDebugFocusPlane = true;
		FocusDebugTimer = 2.f;
	}

	const float SensorHValue = GetParamValue(ELogicalParam::SensorShiftH);
	if (FMath::Abs(SensorHValue) > KINDA_SMALL_NUMBER)
	{
		CineCamera->Filmback.SensorHorizontalOffset += SensorHValue * SensorShiftRateMmPerSec * DeltaTime;
	}

	const float SensorVValue = GetParamValue(ELogicalParam::SensorShiftV);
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

	// LB/RB: gear-step when Special_Right is held, hold-toggle otherwise (Doc 14 §2.2/§4.2).
	if (Key == EKeys::Gamepad_LeftShoulder && !InKeyEvent.IsRepeat())
	{
		if (bSpecialRightDown)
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
		if (bSpecialRightDown)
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

	// DPad hold-toggles (Doc 14 §4.2) -- persistent toggle, not momentary.
	if (TOptional<EPhysicalChannel> Channel = HoldToggleChannelForKey(Key))
	{
		if (!InKeyEvent.IsRepeat())
		{
			const uint8 Idx = static_cast<uint8>(Channel.GetValue());
			bToggleOn[Idx] = !bToggleOn[Idx];
			bToggleOn[Idx] ? OnHoldToggleOn(Channel.GetValue()) : OnHoldToggleOff(Channel.GetValue());
		}
		return true;
	}

	// Record start / cancel-or-stop (A/B) -- guarded (Doc 20 §2.1): stale Actor and a failed
	// GetSourcePrimPath resolution now surface a toast instead of dereferencing a possibly-invalid
	// actor / feeding an empty prim path into Shot->AddPrimToShot. Every branch still returns true --
	// this key is always consumed, matching the pre-fix behavior exactly.
	if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		if (UTheatreCameraTake::bIsRecording())
		{
			UTheatreCameraTake::StopRecording(true);
		}
		else if (!Actor.IsValid())
		{
			STheatreToast::Show(FText::FromString(TEXT("No camera actor selected -- cannot start recording.")));
		}
		else if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
		{
			if (UTheatreShots* Shot = TSS->GetCurrentShot())
			{
				IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
				AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
				const FString CameraPrim = UsdStageActor.GetSourcePrimPath(Actor.Get());
				if (CameraPrim.IsEmpty())
				{
					STheatreToast::Show(FText::FromString(TEXT("Could not resolve this camera to a USD prim -- cannot start recording.")));
				}
				else
				{
					Shot->AddPrimToShot(CameraPrim);

					UTheatreCameraTake* CamTake = Cast<UTheatreCameraTake>(Shot->GetActiveTakeForPrim(CameraPrim));
					if (CamTake && !CamTake->IsTakeEmpty())
					{
						// A take with recorded sections already exists -- do not overwrite it.
						STheatreToast::Show(FText::FromString("A recorded take already exists for this camera."));
					}
					else
					{
						if (!CamTake)
						{
							Shot->AddTakeForPrim(CameraPrim, UTheatreCameraTake::StaticClass(), true);
							CamTake = Cast<UTheatreCameraTake>(Shot->GetActiveTakeForPrim(CameraPrim));
						}
						if (CamTake)
						{
							CamTake->AddSection();
						}
					}
				}
			}
		}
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
