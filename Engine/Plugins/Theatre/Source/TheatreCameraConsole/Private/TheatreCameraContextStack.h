// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// ITheatreCameraInputContext / FTheatreCameraContextStack — Doc 14 §1.1-1.2. The stack is a thin
// ordering/lifecycle wrapper over UTheatreInputSubsystem::Register/UnregisterInputProcessor
// (FTheatreInputListener's fan-out loop itself is untouched — see TheatreInputSubsystem.cpp,
// "for (auto InputProcessor : InputProcessors) { if (Handle...()) return true; }"). Index 0 in the
// local Contexts array is the top of the stack: the highest priority, and the one registered FIRST
// with the listener (InputProcessors is filled by AddUnique-at-end, so registering top-first makes
// it InputProcessors[0], which the fan-out loop checks first and therefore gives first refusal).

#include "CoreMinimal.h"
#include "Input/TheatreInputSubsystem.h"

struct FCameraConsoleState;

/**
 * Base for every pushable camera input context (root live-operation context, menu-nav overlay,
 * target-pick overlay). Thin additive shape over ITheatreSelectedActorInputHandler — OnActivated/
 * OnDeactivated let a context do setup/teardown (e.g. mount/unmount the HUD) exactly when it
 * becomes/stops being the one on top.
 */
class ITheatreCameraInputContext : public ITheatreSelectedActorInputHandler
{
public:
	ITheatreCameraInputContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState)
		: ITheatreSelectedActorInputHandler(InActor)
		, State(InState)
	{
	}

	/** Called when pushed on top / when the context below it becomes top again after a pop. */
	virtual void OnActivated() {}
	virtual void OnDeactivated() {}

protected:
	TSharedRef<FCameraConsoleState> State;
};

/**
 * Ordered stack of camera input contexts for ONE selected camera. Owned by the root
 * FCameraLiveOperationContext so the console panel can push/pop transient overlay contexts
 * (menu-nav, target-pick) on top of it via the owning module.
 */
class FTheatreCameraContextStack
{
public:
	/** Push a new top-of-stack context. Deactivates the current top (if any), registers everything
	 *  in the new stack order, then activates the new top. */
	void Push(TSharedRef<ITheatreCameraInputContext> Ctx);

	/** Pop the current top-of-stack context (no-op if empty or if only the root remains — callers
	 *  should not pop the root; the root is removed only by Reset/destruction). Unregisters the
	 *  popped context, re-registers what remains, then activates the new top (if any). */
	void Pop();

	/** Clear the whole stack and install Root as the sole, resident entry (camera-select path). */
	void Reset(TSharedRef<ITheatreCameraInputContext> Root);

	/** The current top of stack, or null if empty. */
	TSharedPtr<ITheatreCameraInputContext> Top() const;

	/** Unregister everything and empty the stack (called from the root context's destructor). */
	void Clear();

private:
	/** Unregisters every context in Contexts from the input subsystem, then re-registers them in
	 *  Contexts order (index 0 first) so InputProcessors' fan-out order always matches the stack. */
	void ReregisterAll();

	// Index 0 = top = highest priority = registered first with the listener.
	TArray<TSharedRef<ITheatreCameraInputContext>> Contexts;
};
