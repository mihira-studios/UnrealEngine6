// Fill out your copyright notice in the Description page of Project Settings.


#include "Input/TheatreInputSubsystem.h"

#include "TheatreStatics.h"
#include "ITheatreViewportService.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "LevelEditor.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Camera/CameraComponent.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/SViewportStatusMessage.h"
#include "Widgets/STheatreToast.h"
#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "Editor.h"
#include "LevelEditorViewport.h"
#include "Selection.h"
#include "Containers/Ticker.h"

// Diagnostics for the gamepad->selection->camera-handler chain. This path fails SILENTLY - a bind
// can succeed against a bus that never broadcasts, and a registered pre-processor that is never fed
// looks identical to one that is - so each link can report itself on demand. Off by default; the
// tick/analog/key probes fire per input event.
DEFINE_LOG_CATEGORY_STATIC(LogTheatreInput, Display, All);

static TAutoConsoleVariable<int32> CVarLogInputDiagnostics(
	TEXT("Theatre.Input.LogDiagnostics"),
	0,
	TEXT("Log the gamepad->selection->camera-handler chain: 0=off (default), 1=on.\n")
	TEXT("Reports subsystem init, selection arriving from USelection, camera-handler spawn/reject\n")
	TEXT("(with the real class name), and throttled per-frame tick/analog/key probes.")
);

/** Read on the game thread and from Slate input callbacks, hence AnyThread. */
static bool ShouldLogInputDiagnostics()
{
	return CVarLogInputDiagnostics.GetValueOnAnyThread() != 0;
}

// Deselect and reselect the camera after changing this value.
static TAutoConsoleVariable<int32> CVarCameraLayout(
	TEXT("Theatre.CameraLayout"),
	1,
	TEXT("Camera controller layout: 1=SpeedGears (LB/RB gears, LT/RT crane), 2=TriggerThrottle (RT=faster, LT=slower, DPad crane).")
);

// ============================================================
// BASE HANDLER — shared LS/RS movement and recording logic
// ============================================================

class FCameraInputHandlerBase : public ITheatreSelectedActorInputHandler
{
public:
	FCameraInputHandlerBase(AActor* InActor, const FText& StatusText);
	virtual ~FCameraInputHandlerBase() override;

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;

protected:
	// Override to provide layout-specific per-frame input accumulation (runs before Apply in Tick)
	virtual void TickExtended(float DeltaTime) {}

	// Override to provide a speed multiplier applied to all movement and crane
	virtual float GetSpeedMultiplier() const { return 1.f; }

	FVector MovementInput = FVector::ZeroVector;  // X=strafe, Y=forward (from LS)
	FVector CameraInput   = FVector::ZeroVector;  // X=Yaw, Y=Pitch, Z=Roll (from RS + DPad roll)
	float   VerticalInput = 0.f;                  // crane up/down
	float   ZoomInput     = 0.f;                  // FOV delta (positive = wider)
	bool    bAxisLocked         = false;          // R3 toggle: RS snaps to dominant axis only
	bool    bHorizontalMovement = false;          // Share toggle: LS movement locked to world XY plane
	bool    bFocusNear          = false;          // X held: decrease focus distance
	bool    bFocusFar           = false;          // Y held: increase focus distance
	float   FocusDebugTimer     = 0.f;           // counts down after focus buttons released to hide debug plane

};

FCameraInputHandlerBase::FCameraInputHandlerBase(AActor* InActor, const FText& StatusText)
	: ITheatreSelectedActorInputHandler(InActor)
{
	SViewportStatusMessage::CreateStatusMessageWidget(this, StatusText);
}

FCameraInputHandlerBase::~FCameraInputHandlerBase()
{
	SViewportStatusMessage::RemoveStatusMessageWidget(this);
	SViewportStatusMessage::RemoveStatusMessageWidget(&bAxisLocked);
	SViewportStatusMessage::RemoveStatusMessageWidget(&bHorizontalMovement);

	if (FocusDebugTimer > 0.f && Actor.IsValid())
	{
		if (UCineCameraComponent* CineCamera = Actor->GetComponentByClass<UCineCameraComponent>())
		{
			CineCamera->FocusSettings.bDrawDebugFocusPlane = false;
		}
	}
}

void FCameraInputHandlerBase::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
	// Is the handler being ticked, is its actor still alive, and did any analog value land in the
	// accumulators? Throttled to 1/sec.
	if (ShouldLogInputDiagnostics())
	{
		static double LastTickLogTime = 0.0;
		const double Now = FPlatformTime::Seconds();
		if (Now - LastTickLogTime > 1.0)
		{
			LastTickLogTime = Now;
			UE_LOG(LogTheatreInput, Display,
				TEXT("[tick] actorValid=%d dt=%.4f move=(%.3f,%.3f,%.3f) cam=(%.3f,%.3f,%.3f)"),
				Actor.IsValid() ? 1 : 0, DeltaTime,
				MovementInput.X, MovementInput.Y, MovementInput.Z,
				CameraInput.X, CameraInput.Y, CameraInput.Z);
		}
	}

	if (Actor.IsValid())
	{
		// Let subclass accumulate held-key inputs before we apply everything
		TickExtended(DeltaTime);

		// Axis lock: snap RS to dominant axis so the director can pan or tilt cleanly
		if (bAxisLocked && (FMath::Abs(CameraInput.X) > KINDA_SMALL_NUMBER || FMath::Abs(CameraInput.Y) > KINDA_SMALL_NUMBER))
		{
			if (FMath::Abs(CameraInput.X) >= FMath::Abs(CameraInput.Y))
				CameraInput.Y = 0.f;
			else
				CameraInput.X = 0.f;
		}

		FRotator Rot = Actor->GetActorRotation();
		Rot.Yaw   += CameraInput.X;
		Rot.Pitch += CameraInput.Y;
		Rot.Roll  += CameraInput.Z;
		Actor->SetActorRotation(Rot);

		const float Speed = GetSpeedMultiplier() * 100.f;
		if (bHorizontalMovement)
		{
			const FRotator YawOnly(0.f, Actor->GetActorRotation().Yaw, 0.f);
			const FVector Forward = YawOnly.RotateVector(FVector::ForwardVector);
			const FVector Right   = YawOnly.RotateVector(FVector::RightVector);
			Actor->AddActorWorldOffset((Forward * MovementInput.Y + Right * MovementInput.X) * DeltaTime * Speed);
		}
		else
		{
			Actor->AddActorLocalOffset(FVector(MovementInput.Y, MovementInput.X, 0) * DeltaTime * Speed);
		}

		if (FMath::Abs(VerticalInput) > KINDA_SMALL_NUMBER)
		{
			Actor->AddActorWorldOffset(FVector(0, 0, VerticalInput) * DeltaTime * Speed);
		}

		if (FMath::Abs(ZoomInput) > KINDA_SMALL_NUMBER)
		{
			if (UCameraComponent* Camera = Actor->GetComponentByClass<UCameraComponent>())
			{
				Camera->SetFieldOfView(FMath::Clamp(Camera->FieldOfView + ZoomInput * DeltaTime * 10.f, 5.f, 170.f));
			}
		}

		if (UCineCameraComponent* CineCamera = Actor->GetComponentByClass<UCineCameraComponent>())
		{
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
	}

	MovementInput = FVector::ZeroVector;
	CameraInput   = FVector::ZeroVector;
	VerticalInput = 0.f;
	ZoomInput     = 0.f;
}

bool FCameraInputHandlerBase::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Left)  { bFocusNear = true; return true; } // X
	if (InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Top)   { bFocusFar  = true; return true; } // Y

	if (InKeyEvent.GetKey() == EKeys::Gamepad_LeftThumbstick && !InKeyEvent.IsRepeat())
	{
		if (Actor.IsValid())
		{
			FRotator Rot = Actor->GetActorRotation();
			Rot.Pitch = 0.f;
			Rot.Roll  = 0.f;
			Actor->SetActorRotation(Rot);
		}
		return true;
	}

	if (InKeyEvent.GetKey() == EKeys::Gamepad_RightThumbstick && !InKeyEvent.IsRepeat())
	{
		bAxisLocked = !bAxisLocked;
		if (bAxisLocked)
			SViewportStatusMessage::CreateStatusMessageWidget(&bAxisLocked, FText::FromString(TEXT("Axis Lock: ON")));
		else
			SViewportStatusMessage::RemoveStatusMessageWidget(&bAxisLocked);
		return true;
	}

	if (InKeyEvent.GetKey() == EKeys::Gamepad_Special_Left && !InKeyEvent.IsRepeat())
	{
		bHorizontalMovement = !bHorizontalMovement;
		if (bHorizontalMovement)
			SViewportStatusMessage::CreateStatusMessageWidget(&bHorizontalMovement, FText::FromString(TEXT("Horizontal Move: ON")));
		else
			SViewportStatusMessage::RemoveStatusMessageWidget(&bHorizontalMovement);
		return true;
	}

	if (InKeyEvent.GetKey() == EKeys::Gamepad_Special_Right && !InKeyEvent.IsRepeat())
	{
		// Defer the switch so we don't destroy 'this' while still inside the input event chain
		AsyncTask(ENamedThreads::GameThread, []()
		{
			if (UTheatreInputSubsystem* Sub = GEditor->GetEditorSubsystem<UTheatreInputSubsystem>())
			{
				Sub->SwitchLayout();
			}
		});
		return true;
	}

	if (InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Bottom)
	{
		UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		if (UTheatreCameraTake::bIsRecording())
		{
			UTheatreCameraTake::StopRecording(true);
		}
		else
		{
			if (TSS && TSS->GetCurrentShot())
			{
				UTheatreShots* Shot = TSS->GetCurrentShot();
				IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
				AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
				FString CameraPrim = UsdStageActor.GetSourcePrimPath(Actor.Get());

				Shot->AddPrimToShot(CameraPrim);

				UTheatreCameraTake* CamTake = Cast<UTheatreCameraTake>(Shot->GetActiveTakeForPrim(CameraPrim));
				if (CamTake && !CamTake->IsTakeEmpty())
				{
					// A take with recorded sections already exists — do not overwrite it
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
						CamTake->AddSection();
				}
			}
		}
		return true;
	}
	else if (InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Right)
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

bool FCameraInputHandlerBase::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Left)  { bFocusNear = false; return true; } // X
	if (InKeyEvent.GetKey() == EKeys::Gamepad_FaceButton_Top)   { bFocusFar  = false; return true; } // Y
	return false;
}

bool FCameraInputHandlerBase::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent)
{
	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_LeftY)
	{
		MovementInput.Y += InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_LeftX)
	{
		MovementInput.X += InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_RightY)
	{
		CameraInput.Y += InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_RightX)
	{
		CameraInput.X += InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	return false;
}


// ============================================================
// LAYOUT B — SPEED GEARS
// LT/RT: crane   LB/RB: shift gear   DPad U/D: zoom   DPad L/R: roll
// ============================================================

class FCameraInputHandler_LayoutB : public FCameraInputHandlerBase
{
public:
	explicit FCameraInputHandler_LayoutB(AActor* InActor);

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;

protected:
	virtual float GetSpeedMultiplier() const override { return GearSpeeds[CurrentGear]; }
	virtual void TickExtended(float DeltaTime) override;

private:
	static constexpr int32  NumGears = 5;
	static constexpr float  GearSpeeds[NumGears] = { 0.25f, 1.f, 3.f, 8.f, 20.f };
	static constexpr const TCHAR* GearNames[NumGears] = {
		TEXT("Close-up"), TEXT("Room"), TEXT("Set"), TEXT("Wide"), TEXT("Open")
	};

	int32 CurrentGear = 1; // default: Room

	bool bDPadUp    = false;
	bool bDPadDown  = false;
	bool bDPadLeft  = false;
	bool bDPadRight = false;

	void UpdateGearDisplay();
};

FCameraInputHandler_LayoutB::FCameraInputHandler_LayoutB(AActor* InActor)
	: FCameraInputHandlerBase(InActor, FText::FromString(
		TEXT("Layout B - Speed Gears\n LS: Move   RS: Pan/Tilt\n LT/RT: Crane   Gear: Room [2/5]\n DPad U/D: Zoom   DPad L/R: Roll\n LB: Gear-   RB: Gear+   L3: Level\n A: Record   B: Cancel")))
{
}

void FCameraInputHandler_LayoutB::TickExtended(float DeltaTime)
{
	if (bDPadLeft)  CameraInput.Z -= 45.f * DeltaTime;
	if (bDPadRight) CameraInput.Z += 45.f * DeltaTime;
	if (bDPadUp)    ZoomInput -= 1.f; // zoom in = tighter = FOV decrease
	if (bDPadDown)  ZoomInput += 1.f; // zoom out = wider  = FOV increase
}

bool FCameraInputHandler_LayoutB::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (FCameraInputHandlerBase::HandleKeyDownEvent(SlateApp, InKeyEvent)) return true;

	if (InKeyEvent.GetKey() == EKeys::Gamepad_LeftShoulder && !InKeyEvent.IsRepeat())
	{
		CurrentGear = FMath::Max(0, CurrentGear - 1);
		UpdateGearDisplay();
		return true;
	}
	if (InKeyEvent.GetKey() == EKeys::Gamepad_RightShoulder && !InKeyEvent.IsRepeat())
	{
		CurrentGear = FMath::Min(NumGears - 1, CurrentGear + 1);
		UpdateGearDisplay();
		return true;
	}
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Up)    { bDPadUp    = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Down)  { bDPadDown  = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Left)  { bDPadLeft  = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Right) { bDPadRight = true; return true; }

	return false;
}

bool FCameraInputHandler_LayoutB::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (FCameraInputHandlerBase::HandleKeyUpEvent(SlateApp, InKeyEvent)) return true;
	
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Up)    { bDPadUp    = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Down)  { bDPadDown  = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Left)  { bDPadLeft  = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Right) { bDPadRight = false; return true; }
	return false;
}

bool FCameraInputHandler_LayoutB::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent)
{
	if (FCameraInputHandlerBase::HandleAnalogInputEvent(SlateApp, InAnalogInputEvent)) return true;

	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_RightTriggerAxis)
	{
		VerticalInput += InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_LeftTriggerAxis)
	{
		VerticalInput -= InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	return false;
}

void FCameraInputHandler_LayoutB::UpdateGearDisplay()
{
	SViewportStatusMessage::SetMessageText(this,
		FText::FromString(FString::Printf(
			TEXT("Layout B - Speed Gears\n LS: Move   RS: Pan/Tilt\n LT/RT: Crane   Gear: %s [%d/5]\n DPad U/D: Zoom   DPad L/R: Roll\n LB: Gear-   RB: Gear+   L3: Level\n A: Record   B: Cancel"),
			GearNames[CurrentGear], CurrentGear + 1))
	);
}


// ============================================================
// LAYOUT C — TRIGGER THROTTLE
// RT: accelerate   LT: precision brake   LB/RB: zoom   DPad U/D: crane   DPad L/R: roll
// ============================================================

class FCameraInputHandler_LayoutC : public FCameraInputHandlerBase
{
public:
	explicit FCameraInputHandler_LayoutC(AActor* InActor);

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;

protected:
	virtual float GetSpeedMultiplier() const override;
	virtual void TickExtended(float DeltaTime) override;

private:
	// Persistent analog state — updated by events, not reset each frame
	float ThrottleValue = 0.f; // RT axis [0,1]: 0=default speed, 1=5x speed
	float BrakeValue    = 0.f; // LT axis [0,1]: 0=default speed, 1=0.1x speed

	bool bDPadUp    = false;
	bool bDPadDown  = false;
	bool bDPadLeft  = false;
	bool bDPadRight = false;
	bool bLB        = false;
	bool bRB        = false;
};

FCameraInputHandler_LayoutC::FCameraInputHandler_LayoutC(AActor* InActor)
	: FCameraInputHandlerBase(InActor, FText::FromString(
		TEXT("Layout C - Trigger Throttle\n LS: Move   RS: Pan/Tilt\n DPad U/D: Crane   DPad L/R: Roll\n LB: Zoom Out   RB: Zoom In\n RT: Faster   LT: Slower   L3: Level\n A: Record   B: Cancel")))
{
}

float FCameraInputHandler_LayoutC::GetSpeedMultiplier() const
{
	// RT adds up to 4x boost; LT slows to 0.1x. Both at max: RT wins.
	return FMath::Clamp(1.f + ThrottleValue * 4.f - BrakeValue * 0.9f, 0.1f, 5.f);
}

void FCameraInputHandler_LayoutC::TickExtended(float DeltaTime)
{
	if (bDPadUp)    VerticalInput += 1.f;
	if (bDPadDown)  VerticalInput -= 1.f;
	if (bDPadLeft)  CameraInput.Z -= 45.f * DeltaTime;
	if (bDPadRight) CameraInput.Z += 45.f * DeltaTime;
	if (bLB)        ZoomInput += 1.f; // LB = zoom out = wider  = FOV increase
	if (bRB)        ZoomInput -= 1.f; // RB = zoom in  = tighter = FOV decrease
}

bool FCameraInputHandler_LayoutC::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (FCameraInputHandlerBase::HandleKeyDownEvent(SlateApp, InKeyEvent)) return true;

	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Up)         { bDPadUp    = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Down)       { bDPadDown  = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Left)       { bDPadLeft  = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Right)      { bDPadRight = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_LeftShoulder)    { bLB        = true; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_RightShoulder)   { bRB        = true; return true; }

	return false;
}

bool FCameraInputHandler_LayoutC::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (FCameraInputHandlerBase::HandleKeyUpEvent(SlateApp, InKeyEvent)) return true;
	
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Up)        { bDPadUp    = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Down)      { bDPadDown  = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Left)      { bDPadLeft  = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_DPad_Right)     { bDPadRight = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_LeftShoulder)   { bLB        = false; return true; }
	if (InKeyEvent.GetKey() == EKeys::Gamepad_RightShoulder)  { bRB        = false; return true; }
	return false;
}

bool FCameraInputHandler_LayoutC::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent)
{
	if (FCameraInputHandlerBase::HandleAnalogInputEvent(SlateApp, InAnalogInputEvent)) return true;

	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_RightTriggerAxis)
	{
		ThrottleValue = InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	if (InAnalogInputEvent.GetKey() == EKeys::Gamepad_LeftTriggerAxis)
	{
		BrakeValue = InAnalogInputEvent.GetAnalogValue();
		return true;
	}
	return false;
}


// ============================================================
// UTheatreInputSubsystem
// ============================================================

void UTheatreInputSubsystem::RegisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor)
{
	InputListener->RegisterInputProcessor(InputProcessor);
}

void UTheatreInputSubsystem::UnregisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor)
{
	InputListener->UnregisterInputProcessor(InputProcessor);
}

UTheatreInputSubsystem::UTheatreInputSubsystem()
{
	InputListener = MakeShared<FTheatreInputListener>();
}

void UTheatreInputSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FSlateApplication::Get().RegisterInputPreProcessor(InputListener);

	// Listen on the engine-level selection set, NOT the Level Editor's bus. FLevelEditorModule is
	// a dependency of this module, so GetModulePtr("LevelEditor") is non-null and the old bind
	// below succeeded silently — but the standalone Theatre shell never boots the Level Editor UI,
	// so OnActorSelectionChanged() never broadcast there. The per-camera input handler was
	// therefore never spawned, analog events fanned into an empty processor array, and the gamepad
	// looked dead. USelection::SelectionChangedEvent fires in both hosts: FTheatreSelectionBridge
	// binds the shell's UTypedElementSelectionSet onto GEditor->GetSelectedActors(), which is what
	// makes SelectActor register there at all.
	SelectionChangedHandle = USelection::SelectionChangedEvent.AddUObject(
		this, &UTheatreInputSubsystem::OnEditorSelectionChanged);

	const TSharedPtr<GenericApplication> PlatformApp = FSlateApplication::Get().GetPlatformApplication();
	const bool bGamepadAttached = PlatformApp.IsValid() && PlatformApp->IsGamepadAttached();

	if (ShouldLogInputDiagnostics())
	{
		UE_LOG(LogTheatreInput, Display,
			TEXT("[init] pre-processor registered, bound to USelection::SelectionChangedEvent (handle valid=%d), gamepadAttached=%d"),
			SelectionChangedHandle.IsValid() ? 1 : 0, bGamepadAttached ? 1 : 0);
	}

	// NOT gated: this is a misconfiguration signal, not diagnostics. Gamepad support on Win64 comes
	// solely from the XInputDevice plugin's IInputDeviceModule; a Program target that is missing from
	// that plugin's SupportedPrograms/ProgramAllowList gets ZERO external input devices and every
	// controller feature dies silently with no other symptom. Cost is one line at startup.
	UE_CLOG(!bGamepadAttached, LogTheatreInput, Warning,
		TEXT("No gamepad detected at startup. If a controller IS connected, check that this target is listed in "
			 "XInputDevice.uplugin (SupportedPrograms + Modules[].ProgramAllowList) and in the target's EnablePlugins - "
			 "an engine upgrade can revert both. Run 'Theatre.Input.LogDiagnostics 1' for the full input chain."));
}

void UTheatreInputSubsystem::Deinitialize()
{
	// Static event — it outlives this subsystem, so an unbind here is mandatory, not hygiene.
	USelection::SelectionChangedEvent.Remove(SelectionChangedHandle);
	SelectionChangedHandle.Reset();

	if (AUsdStageActor* Stage = ObservedStageActor.Get())
	{
		Stage->OnPrimChanged.Remove(PrimChangedHandle);
	}
	PrimChangedHandle.Reset();
	ObservedStageActor = nullptr;

	FSlateApplication::Get().UnregisterInputPreProcessor(InputListener);

	Super::Deinitialize();
}

void UTheatreInputSubsystem::OnEditorSelectionChanged(UObject* SelectionObject)
{
	if (!GEditor)
	{
		return;
	}

	USelection* SelectedActors = GEditor->GetSelectedActors();
	if (!SelectedActors)
	{
		return;
	}

	// Accept EITHER the actor or the component selection set. UUnrealEdEngine::NoteSelectionChange()
	// broadcasts on GetSelectedComponents() whenever any component is selected and only falls back
	// to GetSelectedActors() when none is (EditorSelectUtils.cpp) — and Theatre's shell viewport
	// always selects the hit component alongside the actor, because the outliner maps viewport
	// selection back to USD prims via the SELECTED COMPONENTS. Filtering to the actor set alone
	// therefore drops every viewport click. Anything else (e.g. content-browser object selection)
	// is ignored: we only ever read the actor set below.
	const bool bIsActorSet = (SelectionObject == SelectedActors);
	const bool bIsComponentSet = (SelectionObject == GEditor->GetSelectedComponents());

	if (!bIsActorSet && !bIsComponentSet)
	{
		UE_CLOG(ShouldLogInputDiagnostics(), LogTheatreInput, Verbose,
			TEXT("[selection] ignored broadcast from '%s' (neither actor nor component set)"),
			SelectionObject ? *SelectionObject->GetName() : TEXT("<null>"));
		return;
	}

	TArray<UObject*> SelectedObjects;
	SelectedActors->GetSelectedObjects(AActor::StaticClass(), SelectedObjects);

	if (ShouldLogInputDiagnostics())
	{
		UE_LOG(LogTheatreInput, Display, TEXT("[selection] via %s set -> %d actor(s), first='%s' class='%s'"),
			bIsActorSet ? TEXT("actor") : TEXT("component"),
			SelectedObjects.Num(),
			SelectedObjects.Num() > 0 ? *SelectedObjects[0]->GetName() : TEXT("<none>"),
			SelectedObjects.Num() > 0 ? *SelectedObjects[0]->GetClass()->GetName() : TEXT("<none>"));
	}

	OnActorSelectionChanged(SelectedObjects, /*bForceRefresh*/ false);
}

void UTheatreInputSubsystem::OnActorSelectionChanged(const TArray<UObject*>& Selection, bool)
{
	UnregisterInputProcessor(SelectionInputProcessor);
	SelectionInputProcessor = nullptr;

	if (Selection.Num() != 1)
	{
		UE_CLOG(ShouldLogInputDiagnostics(), LogTheatreInput, Display,
			TEXT("[handler] no handler: expected exactly 1 selected actor, got %d"), Selection.Num());
		return;
	}

	if (!Selection[0]->IsA<ACineCameraActor>())
	{
		UE_CLOG(ShouldLogInputDiagnostics(), LogTheatreInput, Display,
			TEXT("[handler] no handler: '%s' is a '%s', not an ACineCameraActor"),
			*Selection[0]->GetName(), *Selection[0]->GetClass()->GetName());
	}

	if (Selection[0]->IsA<ACineCameraActor>())
	{
		SelectedCameraActor = Cast<AActor>(Selection[0]);
		const int32 Layout = CVarCameraLayout.GetValueOnGameThread();
		if (Layout == 2)
		{
			SelectionInputProcessor = MakeShared<FCameraInputHandler_LayoutC>(SelectedCameraActor.Get());
		}
		else
		{
			SelectionInputProcessor = MakeShared<FCameraInputHandler_LayoutB>(SelectedCameraActor.Get());
		}
		RegisterInputProcessor(SelectionInputProcessor);

		UE_CLOG(ShouldLogInputDiagnostics(), LogTheatreInput, Display,
			TEXT("[handler] camera input handler spawned for '%s' (layout %d)"),
			*Selection[0]->GetName(), Layout);

		// Remember the camera by prim path (this survives the resync that destroys the actor
		// pointer above) and make sure we're listening for resyncs on the current stage so we can
		// restore selection/pilot after one.
		IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
		AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
		SelectedCameraPrim = UsdStageActor.GetSourcePrimPath(SelectedCameraActor.Get());
		EnsureBoundToStage(&UsdStageActor);
	}
	else
	{
		SelectedCameraActor = nullptr;
		// NOTE: intentionally do NOT clear SelectedCameraPrim here. A stage resync deselects the
		// camera (firing this with an empty selection) *before* OnPrimChanged fires, so clearing it
		// now would defeat the restore. It's overwritten the next time a camera is selected.
	}
}


void UTheatreInputSubsystem::EnsureBoundToStage(AUsdStageActor* StageActor)
{
	if (!StageActor || ObservedStageActor.Get() == StageActor)
	{
		return; // already bound to this stage (or nothing to bind)
	}

	if (AUsdStageActor* Previous = ObservedStageActor.Get())
	{
		Previous->OnPrimChanged.Remove(PrimChangedHandle);
	}

	PrimChangedHandle = StageActor->OnPrimChanged.AddUObject(this, &UTheatreInputSubsystem::OnUsdPrimChanged);
	ObservedStageActor = StageActor;
}

void UTheatreInputSubsystem::OnUsdPrimChanged(const FString& /*PrimPath*/, bool bResync)
{
	// A resync deselects *every* USD-generated actor (the stage actor's DeselectActorsAndComponents
	// walks the whole prim-twin tree), not just the prim that changed. So operating on any prim's
	// take collaterally deselects the camera we're tracking — even when that camera itself wasn't
	// rebuilt (its actor survives, so its pilot lock does too). Restore it on any resync; info-only
	// changes don't deselect, so they're ignored.
	if (!bResync || SelectedCameraPrim.IsEmpty())
	{
		return;
	}

	// Defer one tick: if our camera *was* the thing rebuilt, its regenerated actor isn't resolvable
	// until the rebuild finishes. Re-resolve by prim path (covers both the rebuilt case and the
	// merely-deselected case) and restore selection (+ pilot if we were piloting).
	const FString CameraPrim = SelectedCameraPrim;
	TWeakObjectPtr<AUsdStageActor> WeakStage = ObservedStageActor;
	const bool bRestorePilot = bIsPiloting;

	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[CameraPrim, WeakStage, bRestorePilot](float) -> bool
		{
			AUsdStageActor* Stage = WeakStage.Get();
			if (!Stage || !GEditor)
			{
				return false;
			}

			USceneComponent* Comp = Stage->GetGeneratedComponent(CameraPrim);
			ACineCameraActor* Cam = Comp ? Cast<ACineCameraActor>(Comp->GetOwner()) : nullptr;
			if (!Cam)
			{
				return false; // not resolvable — degrade gracefully
			}

			GEditor->SelectNone(false, true);
			GEditor->SelectActor(Cam, true, true);

			if (bRestorePilot)
			{
				// PATH B: restore pilot on the rebuilt camera through the viewport-handle bus.
				if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
				{
					ViewportService->SetPilotActor(Cam);
				}
			}

			return false; // one-shot
		}));
}

void UTheatreInputSubsystem::SwitchLayout()
{
	if (!SelectedCameraActor.IsValid()) return;

	const int32 NewLayout = (CVarCameraLayout.GetValueOnGameThread() == 1) ? 2 : 1;
	CVarCameraLayout->Set(NewLayout, ECVF_SetByCode);

	UnregisterInputProcessor(SelectionInputProcessor);
	SelectionInputProcessor = nullptr;

	if (NewLayout == 2)
	{
		SelectionInputProcessor = MakeShared<FCameraInputHandler_LayoutC>(SelectedCameraActor.Get());
	}
	else
	{
		SelectionInputProcessor = MakeShared<FCameraInputHandler_LayoutB>(SelectedCameraActor.Get());
	}
	RegisterInputProcessor(SelectionInputProcessor);
}


void UTheatreInputSubsystem::CycleCamera(bool bForward)
{
	UTheatreStatics::CycleCamera(bForward);
}

void UTheatreInputSubsystem::CyclePilotCamera(bool bForward)
{
	UTheatreStatics::CyclePilotCamera(bForward);
}

void UTheatreInputSubsystem::ToggleCameraPilot()
{
	bIsPiloting = !bIsPiloting;
	if (bIsPiloting)
		UTheatreStatics::EnterCameraPilot();
	else
		UTheatreStatics::ExitCameraPilot();
}


// ============================================================
// FTheatreInputListener
// ============================================================

void FTheatreInputListener::RegisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor)
{
	InputProcessors.AddUnique(InputProcessor);
}

void FTheatreInputListener::UnregisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor)
{
	InputProcessors.Remove(InputProcessor);
}

void FTheatreInputListener::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
	for (auto InputProcessor : InputProcessors)
	{
		InputProcessor->Tick(DeltaTime, SlateApp, Cursor);
	}
}

bool FTheatreInputListener::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	// Partitions "no gamepad reaches Slate at all" from "analog specifically is being dropped":
	// gamepad BUTTONS arrive through this path, analog sticks through HandleAnalogInputEvent.
	// Throttled to 1/sec. Keyboard keys log here too — that only confirms the probe is live.
	if (ShouldLogInputDiagnostics())
	{
		static double LastKeyLogTime = 0.0;
		const double Now = FPlatformTime::Seconds();
		if (Now - LastKeyLogTime > 1.0)
		{
			LastKeyLogTime = Now;
			UE_LOG(LogTheatreInput, Display, TEXT("[key] key='%s' isGamepad=%d userIndex=%d deviceId=%d"),
				*InKeyEvent.GetKey().ToString(),
				InKeyEvent.GetKey().IsGamepadKey() ? 1 : 0,
				static_cast<int32>(InKeyEvent.GetUserIndex()),
				InKeyEvent.GetInputDeviceId().GetId());
		}
	}

	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleKeyDownEvent(SlateApp, InKeyEvent))
		{
			return true;
		}
	}

	// C = toggle pilot mode on/off
	if (InKeyEvent.GetKey() == EKeys::C && !InKeyEvent.IsRepeat())
	{
		AsyncTask(ENamedThreads::GameThread, []()
		{
			if (UTheatreInputSubsystem* Sub = GEditor->GetEditorSubsystem<UTheatreInputSubsystem>())
			{
				Sub->ToggleCameraPilot();
			}
		});
		return true;
	}

	// ] = cycle to next camera, [ = cycle to previous (selection or pilot depending on mode)
	if ((InKeyEvent.GetKey() == EKeys::RightBracket || InKeyEvent.GetKey() == EKeys::LeftBracket) && !InKeyEvent.IsRepeat())
	{
		const bool bForward = InKeyEvent.GetKey() == EKeys::RightBracket;
		AsyncTask(ENamedThreads::GameThread, [bForward]()
		{
			if (UTheatreInputSubsystem* Sub = GEditor->GetEditorSubsystem<UTheatreInputSubsystem>())
			{
				if (Sub->bIsPiloting)
					Sub->CyclePilotCamera(bForward);
				else
					Sub->CycleCamera(bForward);
			}
		});
		return true;
	}

	return false;
}

bool FTheatreInputListener::HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleKeyUpEvent(SlateApp, InKeyEvent))
		{
			return true;
		}
	}

	return false;
}

bool FTheatreInputListener::HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent)
{
	// Does Slate deliver gamepad analog to pre-processors in this host at all? Throttled to 1/sec
	// and gated on a real stick deflection so a resting controller doesn't flood the log.
	if (ShouldLogInputDiagnostics() && FMath::Abs(InAnalogInputEvent.GetAnalogValue()) > 0.1f)
	{
		static double LastAnalogLogTime = 0.0;
		const double Now = FPlatformTime::Seconds();
		if (Now - LastAnalogLogTime > 1.0)
		{
			LastAnalogLogTime = Now;
			UE_LOG(LogTheatreInput, Display, TEXT("[analog] key='%s' value=%.3f -> %d registered processor(s)"),
				*InAnalogInputEvent.GetKey().ToString(),
				InAnalogInputEvent.GetAnalogValue(),
				InputProcessors.Num());
		}
	}

	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleAnalogInputEvent(SlateApp, InAnalogInputEvent))
		{
			return true;
		}
	}

	return false;
}

bool FTheatreInputListener::HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleMouseMoveEvent(SlateApp, MouseEvent))
		{
			return true;
		}
	}

	return false;
}

bool FTheatreInputListener::HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleMouseButtonDownEvent(SlateApp, MouseEvent))
		{
			return true;
		}
	}

	return false;
}

bool FTheatreInputListener::HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleMouseButtonUpEvent(SlateApp, MouseEvent))
		{
			return true;
		}
	}

	return false;
}

bool FTheatreInputListener::HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleMouseButtonDoubleClickEvent(SlateApp, MouseEvent))
		{
			return true;
		}
	}

	return false;
}

bool FTheatreInputListener::HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& InWheelEvent,
	const FPointerEvent* InGestureEvent)
{
	for (auto InputProcessor : InputProcessors)
	{
		if (InputProcessor->HandleMouseWheelOrGestureEvent(SlateApp, InWheelEvent, InGestureEvent))
		{
			return true;
		}
	}

	return false;
}