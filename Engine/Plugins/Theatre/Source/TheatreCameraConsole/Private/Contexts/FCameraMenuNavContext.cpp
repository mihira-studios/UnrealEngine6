// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraMenuNavContext.h"

#include "CameraSensorDB.h"
#include "InputCoreTypes.h"
//#include "IInputProcessor.h"
#include "TheatreCameraConsoleModule.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"

// NOTE: CameraNode (TheatreVm::FNodeId) is no longer read in this file -- the Sensor/Mode commit now
// writes the live actor directly (see Confirm()) instead of dispatching through the VM store. Left on
// the constructor/member (TheatreCameraContextStack.h's ctor contract, used by
// SCameraConsolePanel::ToggleControllerBrowse) rather than removing it, since USD persistence still
// happens via Commit Pose reading the same actor fields back -- a future resync-driven re-read of this
// context's state would plausibly want it again.

FCameraMenuNavContext::FCameraMenuNavContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState,
	TheatreVm::FNodeId InCameraNode, const TArray<FCameraBodyEntry>* InCatalog)
	: ITheatreCameraInputContext(InActor, InState)
	, Catalog(InCatalog)
	, CameraNode(InCameraNode)
{
}

void FCameraMenuNavContext::MoveCursor(int32 Delta)
{
	if (!Catalog || Catalog->Num() == 0)
	{
		return;
	}

	if (Level == ECameraMenuNavLevel::Body)
	{
		BodyIndex = (BodyIndex + Delta + Catalog->Num()) % Catalog->Num();
	}
	else
	{
		const int32 NumModes = (*Catalog)[BodyIndex].Modes.Num();
		if (NumModes == 0)
		{
			return;
		}
		ModeIndex = (ModeIndex + Delta + NumModes) % NumModes;
	}

	OnCursorChanged.ExecuteIfBound();
}

void FCameraMenuNavContext::Confirm()
{
	if (!Catalog || !Catalog->IsValidIndex(BodyIndex))
	{
		return;
	}

	if (Level == ECameraMenuNavLevel::Body)
	{
		// Drill into this body's Sensor-Mode sub-level (Doc 16 §3.1) -- same context, not a new
		// context type.
		Level = ECameraMenuNavLevel::SensorMode;
		ModeIndex = 0;
		OnCursorChanged.ExecuteIfBound();
		return;
	}

	// Sensor/Mode leaf: CORRECTED (task-prompt, overrules Doc 16 §3.2's "corrected" reading, which was
	// itself the live bug this pass fixes) -- sets Filmback.SensorWidth/Height on the LIVE ACTOR, the
	// same shape as the mouse path (SCameraConsolePanel::CommitSensorMode), so the D-pad and mouse
	// pickers stay consistent. Committing to USD (horizontal_aperture_mm/vertical_aperture_mm) happens
	// later via Commit Pose's read-back of these same actor fields, not here.
	const FCameraModeEntry& Mode = (*Catalog)[BodyIndex].Modes[ModeIndex];
	if (ACineCameraActor* CineActor = Cast<ACineCameraActor>(Actor.Get()))
	{
		if (UCineCameraComponent* Cine = CineActor->GetCineCameraComponent())
		{
			Cine->Filmback.SensorWidth = Mode.GateWidthMm;
			Cine->Filmback.SensorHeight = Mode.GateHeightMm;
		}
	}

	OnClosed.ExecuteIfBound();
	FTheatreCameraConsoleModule::Get().PopOverlayContext(Actor.Get());
}

void FCameraMenuNavContext::Back()
{
	if (Level == ECameraMenuNavLevel::SensorMode)
	{
		Level = ECameraMenuNavLevel::Body;
		OnCursorChanged.ExecuteIfBound();
		return;
	}

	// Already at the top level -- pop the whole context (Doc 16 §3.1: "B backs out one level or
	// pops the context entirely if already at the top level").
	OnClosed.ExecuteIfBound();
	FTheatreCameraConsoleModule::Get().PopOverlayContext(Actor.Get());
}

bool FCameraMenuNavContext::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	const FKey Key = InKeyEvent.GetKey();

	if (Key == EKeys::Gamepad_DPad_Up && !InKeyEvent.IsRepeat()) { MoveCursor(-1); return true; }
	if (Key == EKeys::Gamepad_DPad_Down && !InKeyEvent.IsRepeat()) { MoveCursor(1); return true; }
	if (Key == EKeys::Gamepad_FaceButton_Bottom && !InKeyEvent.IsRepeat()) { Confirm(); return true; }
	if (Key == EKeys::Gamepad_FaceButton_Right && !InKeyEvent.IsRepeat()) { Back(); return true; }

	return false;
}

void FCameraMenuNavContext::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
}
