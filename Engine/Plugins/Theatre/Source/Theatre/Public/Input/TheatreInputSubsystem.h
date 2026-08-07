// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "Framework/Application/IInputProcessor.h"
#include "TheatreInputSubsystem.generated.h"

class AUsdStageActor;


/*
 *Input processor object that gets registered with the Slate application and sends input to the registered input listeners
 */
class FTheatreInputListener : public IInputProcessor
{
public:
	/*Begin IInputProcessor interface*/

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	
	/** Key down input */
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;

	/** Key up input */
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;

	/** Analog axis input */
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;

	/** Mouse movement input */
	virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;

	/** Mouse button press */
	virtual bool HandleMouseButtonDownEvent( FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;

	/** Mouse button release */
	virtual bool HandleMouseButtonUpEvent( FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;

	/** Mouse button double clicked. */
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;

	/** Mouse wheel input */
	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& InWheelEvent, const FPointerEvent* InGestureEvent) override;

	/** Called when a motion-driven device has new input */
	virtual bool HandleMotionDetectedEvent(FSlateApplication& SlateApp, const FMotionEvent& MotionEvent) override { return false; };
	
	virtual const TCHAR* GetDebugName() const override { return TEXT("TheatreInputSubsystem"); }
    	
    /*End IInputProcessor interface*/
	
	void RegisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor);
	void UnregisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor);
	
protected:
	
	//TODO:: Maybe change this to weak object ptr? We might be registering actors here
	TArray<TSharedPtr<IInputProcessor>> InputProcessors;
	
};


/*Base class for Handling input for an actor when it is selected in the viewport*/
class ITheatreSelectedActorInputHandler : public IInputProcessor
{
public:
	ITheatreSelectedActorInputHandler(AActor* SelectedActor) : Actor(SelectedActor) {}
	void SetActor(AActor* SelectedActor) { Actor = SelectedActor; }
protected:
	TWeakObjectPtr<AActor> Actor = nullptr;
};


/*
 *Input subsystem handles registering and unregistering input listeners and spawns input handlers for selected actors
 */
UCLASS()
class THEATRE_API UTheatreInputSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:

	UTheatreInputSubsystem();

	void RegisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor);
	void UnregisterInputProcessor(const TSharedPtr<IInputProcessor>& InputProcessor);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Cycles editor selection to the next (bForward=true) or previous (false) USD camera in the scene. */
	void CycleCamera(bool bForward);

	/** Cycles the piloted camera to the next or previous without leaving pilot mode. */
	void CyclePilotCamera(bool bForward);

	/** Toggles pilot mode on the selected camera (or first camera if none selected). */
	void ToggleCameraPilot();

	bool bIsPiloting = false;

protected:

	TSharedPtr<FTheatreInputListener> InputListener;

	//Called when actor is selected or unselected in the viewport so we can spawn input handlers to control selected objects
	void OnActorSelectionChanged(const TArray<UObject*>&, bool);

	// Adapter for USelection::SelectionChangedEvent, the host-agnostic selection bus. It fires in
	// both the full Level Editor and the standalone Theatre shell, whereas
	// FLevelEditorModule::OnActorSelectionChanged only broadcasts when the Level Editor UI is up.
	// The event is shared by the actor/component/object selection sets and carries the USelection
	// that changed, so we filter to the actor set before forwarding to OnActorSelectionChanged.
	void OnEditorSelectionChanged(UObject* SelectionObject);

	// A USD stage resync (e.g. activating/recording a take) destroys and recreates the camera's
	// generated actor, which drops editor selection and the viewport pilot lock. We listen to the
	// stage actor's OnPrimChanged and, when the camera we're tracking (or an ancestor) is resynced,
	// re-resolve the regenerated actor by prim path and restore selection (+ pilot).
	void OnUsdPrimChanged(const FString& PrimPath, bool bResync);

	// Bind OnUsdPrimChanged to the given stage actor, rebinding if it changed since last time.
	void EnsureBoundToStage(AUsdStageActor* StageActor);

	// Root camera input handler for the current selection, constructed via
	// ITheatreCameraHandlerFactory (TheatreCameraConsole module). Declared as the base IInputProcessor
	// type because nothing in this file calls actor-handler-specific methods (e.g. SetActor) on it -
	// only Register/UnregisterInputProcessor, which take IInputProcessor.
	TSharedPtr<IInputProcessor> SelectionInputProcessor = nullptr;
	TWeakObjectPtr<AActor> SelectedCameraActor;

	// Durable identity of the selected camera: a prim path survives the resync that destroys the
	// actor pointer above. Set when a camera is selected; intentionally NOT cleared on deselect
	// (the resync deselects before OnPrimChanged fires, so clearing there would defeat the restore).
	FString SelectedCameraPrim;

	// Stage actor whose OnPrimChanged we're currently bound to, and the binding handle.
	TWeakObjectPtr<AUsdStageActor> ObservedStageActor;
	FDelegateHandle PrimChangedHandle;

	// USelection::SelectionChangedEvent is static and outlives this subsystem, so Deinitialize
	// must remove the subscription explicitly.
	FDelegateHandle SelectionChangedHandle;
};
