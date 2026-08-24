// Fill out your copyright notice in the Description page of Project Settings.


#include "Input/TheatreInputSubsystem.h"

#include "TheatreStatics.h"
#include "ITheatreViewportService.h"
#include "Input/ITheatreCameraHandlerFactory.h"
#include "CineCameraActor.h"
#include "LevelEditor.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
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

/**
 * True while keyboard focus sits in a text-entry widget, i.e. the user is typing.
 *
 * Slate offers no RTTI-free "is this an editable text widget" query, so this matches on the widget
 * TYPE NAME - the same approach the engine itself takes in FPendingWidgetFocus::MakeNoTextEdit
 * (Editor/SequencerWidgets/Private/WidgetFocusUtils.cpp). Testing the FOCUSED LEAF is enough:
 * SSearchBox, SEditableTextBox, SMultiLineEditableTextBox and SSpinBox all forward keyboard focus to
 * an inner SEditableText / SMultiLineEditableText, so every one of them lands on a type name
 * containing "EditableText".
 */
static bool IsTypingInTextField(const FSlateApplication& SlateApp)
{
	const TSharedPtr<SWidget> FocusedWidget = SlateApp.GetKeyboardFocusedWidget();
	return FocusedWidget.IsValid() && FocusedWidget->GetType().ToString().Contains(TEXT("EditableText"));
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
		ITheatreCameraHandlerFactory* Factory = GetTheatreCameraHandlerFactory();
		if (Factory)
		{
			SelectionInputProcessor = Factory->CreateRootCameraContext(SelectedCameraActor.Get());
		}
		else
		{
			SelectionInputProcessor = nullptr; // TheatreCameraConsole module not loaded — degrade gracefully, same shape as the existing "no gamepad attached" degradation elsewhere in this file
		}

		if (SelectionInputProcessor.IsValid())
		{
			RegisterInputProcessor(SelectionInputProcessor);
		}

		UE_CLOG(ShouldLogInputDiagnostics(), LogTheatreInput, Display,
			TEXT("[handler] camera input handler spawned for '%s' (factory available=%d)"),
			*Selection[0]->GetName(), Factory != nullptr ? 1 : 0);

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

	// --- Theatre's own bare-key shortcuts (C, [, ]) ------------------------------------------------
	// TWO GUARDS, both mandatory before any of them may fire:
	//
	// 1. NOT WHILE TYPING. This class is a Slate input PRE-processor (RegisterInputPreProcessor), so
	//    it sees every key BEFORE focus routing - a "c" typed into the Asset Library search box or the
	//    agent chat pill reached the pilot toggle as well as the text field. Widget-level shortcuts do
	//    not have this problem: bubble routing gives the focused field the key first, which is why the
	//    chip dock's panel keys ("3", "O") are safe by construction. A pre-processor sits above that
	//    routing, so it has to test focus itself.
	// 2. BARE KEY ONLY. Ctrl / Alt / Cmd chords belong to whatever command system owns them - without
	//    this, Ctrl+C toggled pilot mode along with the copy. Shift is deliberately still allowed.
	const bool bBareKey = !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsCommandDown();
	if (!bBareKey || IsTypingInTextField(SlateApp))
	{
		return false; // not ours - let it route normally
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