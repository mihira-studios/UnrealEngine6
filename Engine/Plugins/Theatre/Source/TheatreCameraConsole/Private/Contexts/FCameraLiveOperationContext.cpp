// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraLiveOperationContext.h"

#include "TheatreCameraConsoleModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SCameraHudOverlay.h"

#include "CameraConsoleCameraAccess.h"
#include "CameraShakePresets.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "ITheatreViewportService.h"
#include "Math/SpringMath.h"
#include "TheatreStatics.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"

namespace
{
	// Optical-channel rate. Not specified by any design doc (Pan/Tilt/Roll intentionally have no
	// rate -- they add the raw per-frame analog value directly to rotation, matching the old
	// CameraInput.X/Y shape verbatim). New judgment call (recorded in .crew/RUN-STATE-taskB.md):
	// two-way door, wrong-feel is immediately visible/retunable via the HUD and the stick itself,
	// not silently-wrong data, so no over-engineering-guard halt applies.
	// Per explicit user request: same base rate as Pan/Tilt (PanTiltRateDegPerSec) now -- was 45,
	// independently of that constant, before this change.
	constexpr float RollRateDegPerSec = 30.f;

	// New console wiring only: Pan/Tilt get the SAME kind of DeltaTime + rate scaling Dolly/Truck/
	// Pedestal already had (via State->MovementSpeedMultiplier) and Roll already had
	// (RollRateDegPerSec) -- the old wiring's raw per-frame stick-value addition (no DeltaTime, no
	// rate) is frame-rate-dependent and reads as "rushed"/twitchy next to the smoothly-scaled
	// translation axes; this base rate is then multiplied by State->RotationSpeedMultiplier (D-Pad
	// Up/Down) the same way translation is scaled by State->MovementSpeedMultiplier (D-Pad
	// Left/Right). Per explicit user request, 30 deg/s at 1x (was 60).
	constexpr float PanTiltRateDegPerSec = 30.f;

	// Base speed MovementSpeedMultiplier scales against -- per explicit user request, the multiplier
	// itself is capped at 5x (CameraConsoleState.h), so this is the effective speed at 1x. Per
	// explicit user request, 500 cm/s at 1x (was 200).
	constexpr float MovementSpeedBaseCmPerSec = 500.f;

	// Per explicit user request: while Look Lock is on, R-Stick nudges State->LookLockOffsetUpCm/
	// RightCm directly instead of Pan/Tilt -- same rate shape as MovementSpeedBaseCmPerSec above,
	// and clamped to the exact +-5000m range SCameraSheetFocus's own offset sliders use (kept in
	// sync manually -- that constant lives in that .cpp's own anonymous namespace, not reachable
	// from here).
	constexpr float TargetOffsetRateCmPerSec = 500.f;
	constexpr float TargetOffsetRangeCm = 5000.f * 100.f;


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

	// Per explicit user request: restore wherever the gamepad last left this camera THIS SESSION,
	// before AUsdStageActor's own resync (triggered by the deselect this construction follows) gets
	// a chance to snap it back to its authored USD default -- see State->bHasCachedManualPose's own
	// comment (CameraConsoleState.h) for the full mechanism. Must run before the axis-limit anchor
	// capture just below, so a restored pose (not the stale default) becomes ClampToAxisLimits'
	// origin too.
	if (Actor.IsValid() && State->bHasCachedManualPose)
	{
		Actor->SetActorLocation(State->CachedManualLocation);
		Actor->SetActorRotation(State->CachedManualRotation);
	}

	// Axis-limit anchor (see ClampToAxisLimits) -- wherever the camera already is the moment
	// operation starts, not some other origin.
	if (Actor.IsValid())
	{
		BaseLocation = Actor->GetActorLocation();
		BaseRotation = Actor->GetActorRotation();
	}

	// Per explicit user report ("target is forgotten" after closing and reopening the console on
	// the SAME camera, even though the Focus sheet's own buttons/labels still show it as locked):
	// FTheatreCameraConsoleModule::OpenConsoleForCamera deselects then reselects the camera on
	// EVERY open (even re-opening on a camera that was already selected/piloted), which destroys
	// the previous FCameraLiveOperationContext and constructs this fresh one -- but nothing here
	// re-applied State->bFocusLocked/bLookLocked to the live actor's native tracking settings, so
	// they sat at a fresh instance's off/Manual default while State (and therefore the console's
	// own UI, which reads it directly) still said "locked". SCameraSheetFocus::Construct() already
	// has this exact re-resolve-the-target-then-reapply-the-locks logic, but that sheet widget is
	// built ONCE and reused via SCameraConsoleSheetHost's switcher -- Construct() never runs again
	// on a later console open, so it can't be relied on here. Duplicated (not shared) rather than
	// reaching into that widget's own private ApplyFocusLock/ApplyLookLock, matching this
	// codebase's existing duplicate-not-share convention between unrelated classes.
	if (Actor.IsValid() && !State->TrackingTargetPrimPath.IsEmpty())
	{
		if (AActor* Resolved = ResolveActorForPrimPathInWorld(Actor->GetWorld(), State->TrackingTargetPrimPath))
		{
			State->TrackingTargetActor = Resolved;
		}
	}
	if (State->TrackingTargetActor.IsValid())
	{
		// Not while bFocusTouchOverride is set -- reopening the console must not undo a deliberate
		// "touch focus, own focus" hand-back the operator already made (see that flag's own
		// comment, CameraConsoleState.h). ApplyFocusLockDistance's own per-tick re-assert respects
		// the same gate.
		if (State->bFocusLocked && !State->bFocusTouchOverride)
		{
			if (UCineCameraComponent* CineCamera = GetCineCameraComponent())
			{
				// Hold current focus; ApplyFocusLockDistance racks from here (see DriveTrackingFocusAtDistance).
				DriveTrackingFocusAtDistance(CineCamera, CineCamera->FocusSettings.ManualFocusDistance);
			}
		}
		if (State->bLookLocked)
		{
			if (ACineCameraActor* CineActor = Cast<ACineCameraActor>(Actor.Get()))
			{
				CineActor->LookatTrackingSettings.bEnableLookAtTracking = true;
				CineActor->LookatTrackingSettings.ActorToTrack = State->TrackingTargetActor.Get();
			}
		}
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
	// Per explicit user request: snapshot wherever the gamepad left this camera before this context
	// (and with it, the only thing holding that pose against USD every frame) goes away -- the
	// constructor above re-applies this the next time this same camera is selected. See
	// State->bHasCachedManualPose's own comment (CameraConsoleState.h) for why this is necessary at
	// all. Nothing below this point touches the actor's transform, so capturing first vs. last makes
	// no difference; done here for visibility, right next to what it exists to undo.
	if (Actor.IsValid())
	{
		State->CachedManualLocation = Actor->GetActorLocation();
		State->CachedManualRotation = Actor->GetActorRotation();
		State->bHasCachedManualPose = true;
	}

	// A move released inside the write-back idle window must reach USD NOW: the deselect that destroys this
	// context triggers a stage resync that regenerates the actor, and the pending entry would die with it.
	if (FModuleManager::Get().IsModuleLoaded(TEXT("TheatreCameraConsole")))
	{
		FTheatreCameraConsoleModule::Get().FlushPendingCameraWriteBacks();
	}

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
	// Per explicit user request: FTheatreInputListener::Tick ticks EVERY registered processor, not just
	// the top one -- so while FCameraTakeRecordingContext is on top, this root ALSO ran its full
	// per-frame camera pass right before it (Follow's VInterpTo, the Smooth Focus rack spring, shake,
	// axis-limit clamp), double-stepping all of it: recorded Follow came out tighter than rehearsed and
	// the focus rack ran at twice its set speed. The recording context mirrors every one of these
	// Apply* calls itself, so stand down entirely while it owns the camera. Other overlays (menu-nav,
	// target-pick) don't drive the camera, so the root keeps ticking under those exactly as before.
	// REVERT NOTE: if recording misbehaves, removing this early-out restores the previous behavior.
	const TSharedPtr<ITheatreCameraInputContext> Overlay = ContextStack.Top();
	const bool bRecordingContextOwnsCamera = Overlay.IsValid()
		&& FCString::Strcmp(Overlay->GetDebugName(), TEXT("FCameraTakeRecordingContext")) == 0;

	if (Actor.IsValid() && !bRecordingContextOwnsCamera)
	{
		ApplyLookLockOffset();
		ApplyMovementAndRotation(DeltaTime);
		ApplyFocusLockDistance(DeltaTime);
		ApplyFocusNearFar(DeltaTime);
		// Last, so it's visibly "on top" of everything else -- though order doesn't actually matter
		// here (see this method's own header comment): it never reads back what it wrote last frame.
		ApplyCameraShake(DeltaTime);

		// Per explicit user request: FStop otherwise has no visible effect (see
		// SyncDepthOfFieldPreviewVolume's own comment for why), and an optional near/far DOF-range
		// debug visualization. Both need the live aperture/focus values every frame, same as the
		// Apply* calls above.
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

	// Per explicit user request: re-asserted every tick (not just once from SCameraSheetFocus::
	// ApplyLookLock) so dragging the new "Look Lock smoothing" slider while Look Lock is already
	// engaged takes effect immediately, instead of only on the next re-lock/console reopen.
	CineActor->LookatTrackingSettings.LookAtTrackingInterpSpeed = State->LookLockSmoothingSpeed;
}

void FCameraLiveOperationContext::ApplyFocusLockDistance(float DeltaTime)
{
	// Per explicit user report ("with target and focus lock on, when i move the scrub in the
	// timeline ... the focus distance goes to zero"): scrubbing calls UTheatreTimeline::Tick's
	// CurrentUsdStage->SetTime(), which re-evaluates the stage's own composed focusDistance opinion
	// onto the live component -- and something in the layer stack keeps a stronger focusDistance=0
	// opinion that wins (CommitLensIntrinsicsToUsd's own documented, still-unresolved finding).
	// Previously this function bailed out unless FocusMethod was ALREADY Tracking -- exactly the
	// property an external resync can (and does) reset out from under it. Now gated on
	// State->bFocusTouchOverride instead (see its own comment) and UNCONDITIONALLY re-asserts
	// Tracking below, so it self-heals every tick regardless of what a resync just did, while the
	// "touch focus, own focus" precedent (ApplyFocusNearFar) still sticks via that flag.
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!State->bFocusLocked || !State->TrackingTargetActor.IsValid() || State->bFocusTouchOverride || !CineCamera)
	{
		// Focus Lock isn't driving focus -- re-engaging must reseed the rack from wherever focus is then.
		State->bFocusRackPrimed = false;
		return;
	}

	AActor* Target = State->TrackingTargetActor.Get();
	FVector Origin, BoxExtent;
	Target->GetActorBounds(/*bOnlyCollidingComponents*/ false, Origin, BoxExtent);

	// Per explicit user report ("focus distance is wrong... debug plane doesn't appear at the
	// target... target appears blur"): UCineCameraComponent::GetDesiredFocusDistance -- what the
	// ENGINE's own debug focus plane calls, in-editor, completely independently of the
	// ManualFocusDistance this function writes -- computes its OWN focus point as
	// TrackedActor->GetActorTransform().TransformPosition(TrackingFocusSettings.RelativeOffset),
	// which this function never set, so it defaulted to the target's raw PIVOT (often at its feet
	// for a character) instead of its bounding-box centre. It then measures DEPTH along the
	// camera's forward axis (FMath::PointDistToLine), not straight-line distance. Both mismatches
	// -- wrong point AND wrong distance metric -- meant ManualFocusDistance (what actually drives
	// the DOF blur via SyncDepthOfFieldPreviewVolume) never agreed with what the engine's own debug
	// visualization showed. Fixed both here, mirroring RecomputeLookAtOffset's own bbox-centre
	// local-space offset exactly, and the engine's own axis-projected-depth formula exactly, so
	// this function's computed distance is now the SAME value the native path would compute.
	// (The engine no longer tracks the actor itself at all -- see DriveTrackingFocusAtDistance below.)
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

	// Per explicit user request: switching to a different tracked target while Focus Lock is on used
	// to snap ManualFocusDistance straight to the new target's distance -- visibly jarring. While
	// State->bSmoothFocus is on, rack instead. See FocusRackOffset's own comment (CameraConsoleState.h)
	// for why this springs an OFFSET from the live target distance rather than the distance itself.
	if (!State->bFocusRackPrimed)
	{
		// (Re)engaging: seed from the component's current focus so re-locking racks from there too.
		// A non-positive value is the USD-resync "focusDistance=0" artifact, not a real focus -- skip it.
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
		// Target switch (or first engaged tick): re-express the offset against the NEW target so the
		// output stays continuous. Shifting both spring stages by the same delta keeps a mid-rack
		// retarget's in-flight velocity, rather than restarting from rest.
		const float OffsetDelta = (State->FocusRackLastOutput - TargetDistance) - State->FocusRackOffset;
		State->FocusRackOffset += OffsetDelta;
		State->FocusRackIntermediate += OffsetDelta;
		State->FocusRackTarget = Target;
	}

	// FocusDampingSpeed keeps its slider meaning (higher = snappier, 0 = snap). Per explicit user
	// request ("much more smoother ... more slow and gradual"), smoothing time = 6 / speed: 2 -> ~3s rack.
	const float SmoothingTime = State->bSmoothFocus && State->FocusDampingSpeed > 0.f ? 6.f / State->FocusDampingSpeed : 0.f;
	SpringMath::CriticalDoubleSpringDamper(State->FocusRackOffset, State->FocusRackOffsetVelocity,
		State->FocusRackIntermediate, State->FocusRackIntermediateVelocity, 0.f, SmoothingTime, DeltaTime);

	State->FocusRackLastOutput = FMath::Max(0.f, TargetDistance + State->FocusRackOffset);
	// Hands the ENGINE's own Tracking solve (what actually renders the DOF) the racked distance too,
	// not the target actor -- otherwise it re-measures to the new target and snaps regardless.
	DriveTrackingFocusAtDistance(CineCamera, State->FocusRackLastOutput);
}

void FCameraLiveOperationContext::ApplyCameraShake(float DeltaTime)
{
	UCineCameraComponent* CineCamera = GetCineCameraComponent();
	if (!CineCamera)
	{
		return;
	}

	if (!State->bCameraShakeEnabled)
	{
		// Idempotent zero -- cheap to call every frame while disabled, and guarantees no offset is
		// ever left stuck on the camera from the last time shake was on.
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

	// Distinct phase constants per axis so all 6 don't move in lockstep -- FMath::PerlinNoise1D
	// itself has no notion of "phase", it's just sampled at 6 different, arbitrarily-offset points
	// along the same steadily-incrementing time input.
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

bool FCameraLiveOperationContext::IsConsoleWiringActive() const
{
	return FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen();
}

bool FCameraLiveOperationContext::IsCameraTakeCurrentlyPlayingBack() const
{
	// We ARE the one driving this actor right now (via the recording overlay pushed on top of
	// this same root context) -- never suppress Follow for the actor actively being captured.
	if (UTheatreCameraTake::bIsRecording())
	{
		return false;
	}

	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!Timeline || Timeline->GetCurrentPlaybackState() != ETheatrePlaybackState::Playing)
	{
		return false;
	}

	UTheatreShots* Shot = Timeline->GetCurrentShot();
	if (!Shot || !Actor.IsValid())
	{
		return false;
	}

	IUsdStageModule* UsdStageModule = FModuleManager::GetModulePtr<IUsdStageModule>(TEXT("USDStage"));
	if (!UsdStageModule)
	{
		return false;
	}
	AUsdStageActor& UsdStageActor = UsdStageModule->GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	const FString CamPrim = UsdStageActor.GetSourcePrimPath(Actor.Get());
	if (CamPrim.IsEmpty())
	{
		return false;
	}

	UTheatreTakeBase* ActiveTake = Shot->GetActiveTakeForPrim(CamPrim);
	return ActiveTake && !ActiveTake->GetTakeFilePath().IsEmpty();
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

	float RawDolly = GetChannelValue(EPhysicalChannel::LS_Y);
	float RawTruck = GetChannelValue(EPhysicalChannel::LS_X);
	float RawPedestal = GetChannelValue(EPhysicalChannel::RT) - GetChannelValue(EPhysicalChannel::LT);
	float RawPanStick = GetChannelValue(EPhysicalChannel::RS_X);
	float RawTiltStick = GetChannelValue(EPhysicalChannel::RS_Y);
	float RawRollStick = (bRBHeld ? 1.f : 0.f) - (bLBHeld ? 1.f : 0.f);

	// Per explicit user request ("lazy dampening movement of the controller regardless you are in
	// track or manual - its a global config"): eases the RAW -1..1 stick reading itself, BEFORE any
	// rate-scaling below, via FMath::FInterpTo -- damping an already-DeltaTime-scaled per-frame
	// delta instead would behave inconsistently across framerates. Deliberately independent of
	// Manual/Tracking mode and shot type: State->bSmoothTranslation/bSmoothRotation are the ONLY
	// gates (bSmoothRotation also gates Look Lock's own target-transition rotation ease -- see
	// SCameraSheetFocus::ApplyLookLock). While a toggle is off, its accumulator is kept in sync with the raw input rather than
	// left stale, so turning it on doesn't snap from wherever it last was. Damping sensitivity is a
	// per-axis-group slider now (State->TranslationDampingSpeed/RotationDampingSpeed, Shot Type
	// sheet), not a shared fixed constant. The accumulator itself lives on State, not a private
	// member here (per explicit user report: recording while smoothing is on plays back jerky) --
	// FCameraTakeRecordingContext reads/writes the SAME accumulator, so starting/stopping a
	// recording mid-move doesn't reset it to zero and bake a ramp-up glitch into the take.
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

	float PanValue, TiltValue, RollValue, DollyValue, TruckValue, PedestalValue;

	DollyValue = RawDolly;
	TruckValue = RawTruck;
	PedestalValue = RawPedestal;

	if (ShotType == TEXT("Zolly"))
	{
		PanValue = 0.f;
		TiltValue = 0.f;
	}
	else
	{
		const float RotRate = PanTiltRateDegPerSec * State->RotationSpeedMultiplier * DeltaTime;
		PanValue = RawPanStick * RotRate;
		TiltValue = RawTiltStick * RotRate;
	}

	// Roll: Free Operate only, via LB (left) / RB (right) held -- replaces their old gear-step/
	// hold-toggle role, and the design mockup's now-removed "R-Stick Click" binding. Disabled
	// (no effect) for Dolly In/Out (LB/RB unused there) and Zolly (LB/RB unused there too now --
	// see the Zolly dolly-zoom block near the end of this function).
	RollValue = (ShotType == TEXT("Free")) ? RawRollStick : 0.f;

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

	// Per explicit user request: Follow (an independent position-tracking layer alongside the two
	// locks -- CameraConsoleState.h's bFollowEnabled comment) keeps the camera at the SAME relative
	// offset from the tracked target as the target itself moves. Dolly/Truck/Pedestal stay fully live
	// while it's on, though -- per explicit user follow-up ("we still might want to move ... while
	// following ... it should be the offset of that noted point"), pushing/trucking/pedestalling
	// reframes that noted offset itself instead of being locked out. See the NewLocation override
	// further down (after ClampToAxisLimits) for the actual mechanism -- this flag is only computed
	// here for that block, and for the Zolly dolly-zoom block below, to use.
	// Per explicit user report ("recording with Follow enabled plays back jittery"): also false
	// while a real recorded take is actively playing back on this camera -- see
	// IsCameraTakeCurrentlyPlayingBack's own comment for the full rationale (Follow's live
	// re-computation and the recorded curve are two genuinely different trajectories, unlike Look
	// Lock's, so fighting for the same transform every tick shows up as jitter).
	const bool bFollowActive = State->bFollowEnabled && State->TrackingTargetActor.IsValid() && !IsCameraTakeCurrentlyPlayingBack();

	// Per explicit user request: while Look Lock is on, ACineCameraActor::Tick's own native
	// LookatTrackingSettings recomputation already overwrites Pan/Tilt every frame regardless of
	// anything below -- manual R-Stick input on those SAME axes was already a dead no-op, just a
	// silent one. Per a later explicit user report ("R-Stick is getting Disabled [when Look Lock is
	// enabled]... enable it only when look lock is enabled else keep it as it is"): rather than just
	// discarding that now-idle R-Stick input, it's repurposed here to nudge the Target Offset
	// directly -- Up/Down (R-Stick Y) -> LookLockOffsetUpCm, Left/Right (R-Stick X) ->
	// LookLockOffsetRightCm (SCameraSheetFocus's own TARGET OFFSET sliders read/write the SAME two
	// fields, so a stick nudge and a slider drag are interchangeable). LB/RB (Roll) has no such
	// repurposing and stays simply zeroed. Zolly instead hands L-Stick UP/DOWN a genuinely different
	// job (the dolly-zoom block near the end of this function) rather than losing input entirely, so
	// this whole block (Roll-zero AND the R-Stick repurposing) is skipped for it, same as before.
	// Driven by bLookLocked ALONE -- not by which target is selected, nor by Focus Lock -- matching
	// OverrideTrackingOnTouchIfNeeded's own existing bLookLocked-only gate right below.
	const bool bLookLockOverride = State->bLookLocked;
	if (bLookLockOverride && ShotType != TEXT("Zolly"))
	{
		PanValue = 0.f;
		TiltValue = 0.f;
		RollValue = 0.f;

		// Read fresh via GetChannelValue (not the RawPanStick/RawTiltStick above, which may already
		// carry bSmoothRotation's OWN easing) and damped instead by Smooth TRANSLATION per explicit
		// user request -- this drives a spatial offset, not a rotation, so it uses
		// TranslationDampingSpeed and its own accumulator (State->SmoothedTargetOffsetStick), fully
		// independent of the rotation-smoothing pipeline.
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
			State->LookLockOffsetRightCm + RawOffsetX * TargetOffsetRateCmPerSec * DeltaTime,
			-TargetOffsetRangeCm, TargetOffsetRangeCm);
		State->LookLockOffsetUpCm = FMath::Clamp(
			State->LookLockOffsetUpCm + RawOffsetY * TargetOffsetRateCmPerSec * DeltaTime,
			-TargetOffsetRangeCm, TargetOffsetRangeCm);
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
	const FRotator OldActorRotation = Rot; // for the USD write-back's "did this tick actually move it" test
	Rot.Yaw += PanValue;
	Rot.Pitch += TiltValue;
	Rot.Roll += RollValue * RollRateDegPerSec * DeltaTime;

	const float Speed = MovementSpeedBaseCmPerSec * State->MovementSpeedMultiplier; // translation-only, per Doc 14 §2 item 3

	const FVector OldActorLocation = Actor->GetActorLocation(); // captured for the dolly-zoom distance ratio below
	FVector NewLocation = OldActorLocation;
	if (!State->bLocalMovement) // default: world ground plane, camera heading (see FCameraConsoleState::bLocalMovement)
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

	// Follow (per explicit user request, refined after a follow-up: "we still might want to move ...
	// while following ... it should be the offset of that noted point"): keeps the camera at
	// State->FollowOffset (camera minus target, world-space) away from the tracked target's CURRENT
	// location, rather than a fixed world position -- but Dolly/Truck/Pedestal are NOT zeroed for
	// this (see above), so this tick's stick-driven displacement (NewLocation minus OldActorLocation,
	// from the movement math above) is folded INTO FollowOffset instead of being discarded. Net
	// effect: the operator can still push in/truck/pedestal to reframe exactly as if Follow were off,
	// while the target's own movement is folded in on top rather than instead of that input. The
	// anchor is (re)captured -- not folded into -- the very first tick it becomes valid (Follow just
	// turned on, or the target changed while already on), so enabling Follow mid-session preserves
	// whatever framing the operator already had rather than jumping. Runs BEFORE the Zolly dolly-zoom
	// block below on purpose: with a locked target (bHaveDistance there), that block measures
	// OldActorLocation vs NewLocation, so it needs to see Follow's own final position for this tick to
	// correctly react to whatever distance change Follow's own tracking (plus any operator reframing)
	// produces. The offset itself lives on State, not a private member here (per explicit user
	// report: "Dolly/Truck/Pedestal in direction floating sheet doesn't work when following is
	// enabled") -- SCameraSheetDirection::OnLocationChanged is a second writer into the SAME offset,
	// so a Direction-sheet edit doesn't get silently overwritten by this Tick's own recompute.
	if (bFollowActive)
	{
		// Per diagnosis (logged live values showed TargetLocation frozen at (0,0,0) every tick,
		// exactly matching the "camera never moves" report): GetActorLocation() reads the target's
		// ROOT actor transform, which for a USD-driven character stays fixed wherever it was spawned
		// -- the actual animated motion lives on the skeletal mesh component, not the actor root.
		// Look Lock never had this problem because ApplyLookLockOffset (above) already measures the
		// target via GetActorBounds()'s world-space Origin instead of GetActorLocation() -- Follow
		// now does the same, so it tracks the same live position Look Lock does.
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
			// Per explicit user report ("play appears jittery" with Follow on): the target's
			// GetActorBounds() position only actually changes once per FIXED-STEP USD frame
			// (UTheatreTimeline::Tick's SetTime() calls), not once per render tick -- snapping
			// NewLocation straight to it every render tick meant the camera sat still, then jumped,
			// in lockstep with the stage's own lower update rate. Look Lock never showed this because
			// native ACineCameraActor::Tick already eases its rotation via RInterpTo; this eases the
			// translation the same way, toward State->FollowSmoothingSpeed -- its own dedicated,
			// operator-adjustable slider (SCameraSheetFocus, visible only while Follow is on) --
			// unconditional (not gated on State->bSmoothTranslation), since this isn't the operator's
			// stick-feel preference, it's smoothing out the target data's own update cadence.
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
	// This runs every tick, stick or not - only a real change is a move to write back to USD.
	if (!NewLocation.Equals(OldActorLocation, 0.01) || !Actor->GetActorRotation().Equals(OldActorRotation, 0.001f))
	{
		FTheatreCameraConsoleModule::Get().NotifyCameraMovedByConsole(Actor.Get());
	}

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
			else if (bFollowActive)
			{
				// Per explicit user request: Follow gives Zolly a real target-relative distance to
				// react to even without Look Lock also being on -- measured to the target's live
				// bounding-box origin (same fix/reasoning as the Follow block above), not
				// GetActorLocation(), which stays frozen at spawn for a USD-driven character.
				FVector BoundsOrigin, BoundsExtent;
				State->TrackingTargetActor->GetActorBounds(/*bOnlyCollidingComponents*/ false, BoundsOrigin, BoundsExtent);
				OldDistance = FVector::Dist(OldActorLocation, BoundsOrigin);
				NewDistance = FVector::Dist(NewLocation, BoundsOrigin);
				bHaveDistance = true;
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
		// "Touch focus, own focus": tells ApplyFocusLockDistance to stand down, even though it now
		// unconditionally re-asserts Tracking every tick otherwise (see that function's own comment
		// on State->bFocusTouchOverride). Only cleared by SCameraSheetFocus::ApplyFocusLock(true).
		State->bFocusTouchOverride = true;
		// Per explicit user request: 25 cm/s base rate at 1x (was a flat, unscaled 50), now scaled
		// by State->FocusSpeedMultiplier -- the repurposed former "Zoom speed" slider (Advanced
		// Settings), which had gone fully orphaned once Zolly's dolly-zoom became unconditional.
		const float FocusDelta = (bFocusFar ? 1.f : -1.f) * 25.f * State->FocusSpeedMultiplier * DeltaTime;
		// Floors at 1cm, not 0 -- see the self-heal block below, which treats an EXACT 0 as
		// unambiguous proof of an external stomp (never something this rack could itself produce).
		CineCamera->FocusSettings.ManualFocusDistance = FMath::Max(1.f, CineCamera->FocusSettings.ManualFocusDistance + FocusDelta);
		FocusDebugTimer = 2.f;
	}
	else if (FocusDebugTimer > 0.f)
	{
		FocusDebugTimer = FMath::Max(0.f, FocusDebugTimer - DeltaTime);
	}

	// Per explicit user report ("mode is manual -- start at 250, timeline scrub moves it [to
	// zero]"): the SAME root cause ApplyFocusLockDistance already self-heals against for Tracking
	// mode (scrubbing calls UTheatreTimeline::Tick's CurrentUsdStage->SetTime(), which re-composes
	// the layer stack's own focusDistance opinion onto the live component every time it fires) hits
	// Manual mode too -- it just had no equivalent protection at all. Remember the last genuinely-
	// positive value seen (the operator's own Lens-pill dial, or FixUpDegenerateCameraFocusDistances'
	// own 250m/remembered default already having been applied), and snap straight back to it the
	// instant the live value reads as exactly non-positive -- only an external stomp can produce
	// that now that the X/Y rack above floors at 1cm, never 0.
	if (CineCamera->FocusSettings.FocusMethod == ECameraFocusMethod::Manual)
	{
		if (CineCamera->FocusSettings.ManualFocusDistance > 0.f)
		{
			State->LastKnownGoodManualFocusDistanceCm = CineCamera->FocusSettings.ManualFocusDistance;
		}
		else
		{
			CineCamera->FocusSettings.ManualFocusDistance = State->LastKnownGoodManualFocusDistanceCm > 0.f
				? State->LastKnownGoodManualFocusDistanceCm
				: 250.f * 100.f; // 250m fallback, matches FixUpDegenerateCameraFocusDistances' own default
		}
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
			FTheatreCameraConsoleModule::Get().NotifyCameraMovedByConsole(Actor.Get());
		}
		return true;
	}

	// Axis-lock toggle (R3) -- unchanged, verbatim.
	if (Key == EKeys::Gamepad_RightThumbstick && !InKeyEvent.IsRepeat())
	{
		bAxisLocked = !bAxisLocked;
		return true;
	}

	// Share: toggles Local Movement (State->bLocalMovement, also on the Shot sheet) -- default off,
	// i.e. Dolly/Truck on the world ground plane.
	if (Key == EKeys::Gamepad_Special_Left && !InKeyEvent.IsRepeat())
	{
		State->bLocalMovement = !State->bLocalMovement;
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
		// B on a VCam take: discard the recording, or cancel its countdown.
		else if (UTheatreVCamTake::IsRecording())
		{
			UTheatreVCamTake::StopActiveRecording(false);
		}
		else if (UTheatreVCamTake::IsCountingDown())
		{
			UTheatreVCamTake::CancelCountdown();
		}
		// VCam session up but idle: end it -- removes the VCam, stops the phone stream, gives the viewport back.
		else if (UTheatreVCamTake::IsSessionActive())
		{
			UTheatreVCamTake::EndSession(TEXT("gamepad B while idle"));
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
