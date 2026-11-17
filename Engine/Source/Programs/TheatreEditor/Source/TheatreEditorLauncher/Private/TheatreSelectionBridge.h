// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/GCObject.h"

class AActor;
class UObject;
class UPrimitiveComponent;
class UTypedElementSelectionSet;

/**
 * Makes editor selection actually WORK in the standalone Theatre shell.
 *
 * ROOT CAUSE this fixes (verified against UE 5.7.4 source)
 * -------------------------------------------------------
 * GEditor->SelectActor / SelectComponent (EditorSelectUtils.cpp) are no-ops unless the
 * global actor/component USelection objects have an ElementSelectionSet bound:
 *   void UUnrealEdEngine::SelectActor(...) { if (UTypedElementSelectionSet* S = Sel->GetElementSelectionSet()) { ... } }
 * The ONLY place that binds one onto GEditor->GetSelectedActors()/GetSelectedComponents()
 * is SLevelEditor::Initialize (SLevelEditor.cpp:310-332), which never runs in this shell
 * (we deliberately do not boot the Level Editor). UEditorEngine only binds a set onto the
 * *object* selection (EditorEngine.cpp:312), not actors/components. So in Theatre.exe:
 *   - SelectActor/SelectComponent do nothing (selection never registers),
 *   - AActor::IsSelectedInEditor() -> GActorSelection->IsSelected() is always false,
 *   - UPrimitiveComponent::ShouldRenderSelected() is false -> NO selection outline,
 *   - F-focus / the plugin outliner reconciliation see an empty selection.
 * Both reported symptoms (viewport click selects nothing that sticks; outliner pick shows
 * no viewport outline) are the same dead selection path.
 *
 * What this does
 * --------------
 * (1) Binds a UTypedElementSelectionSet onto GEditor->GetSelectedActors() and
 *     GetSelectedComponents() (mirrors SLevelEditor::Initialize, minus the LevelEditor).
 *     After this, SelectActor/SelectComponent/USelection::IsSelected all function, so the
 *     selection sticks and the plugin's USelection::SelectionChangedEvent reconciliation
 *     and F-focus start working.
 * (2) A bare selection set has none of the LevelEditor selection *customizations*, so
 *     nothing pushes the selected state to the render proxies (that is what SLevelEditor's
 *     FActorElementLevelEditorSelectionCustomization::SelectActorElement does via
 *     Actor->PushSelectionToProxies()). We reproduce that with a public-API listener on
 *     USelection::SelectionChangedEvent that, on every change, binds the per-component
 *     selection override and pushes the current selected state to the proxies of every
 *     actor that is (or just was) selected. That is what actually lights the orange
 *     selection outline in the viewport's scene view.
 *
 * All public UnrealEd/Engine API - no LevelEditor dependency, no engine-source edits. The
 * bound selection set is GC-rooted for the session (AddReferencedObjects) and unbound on
 * Shutdown so teardown does not dangle.
 */
class FTheatreSelectionBridge : public FGCObject
{
public:
	/** Bind the element selection set + start listening. Requires GEditor to exist. */
	void Initialize();

	/** Unbind, stop listening, and clear the selection so nothing dangles at teardown. */
	void Shutdown();

	//~ FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FTheatreSelectionBridge"); }

private:
	/** Reconcile render-proxy selection state whenever the editor selection changes. */
	void OnSelectionChanged(UObject* SelectionObject);

	/** The element selection set we bind onto GEditor's global actor + component selections. */
	TObjectPtr<UTypedElementSelectionSet> SelectionSet;

	/** Handle to the USelection::SelectionChangedEvent subscription. */
	FDelegateHandle SelectionChangedHandle;

	/** Actors whose proxies we pushed as "selected" last reconcile, so we can clear them. */
	TSet<TWeakObjectPtr<AActor>> PushedActors;

	/**
	 * Primitives attached BELOW a selected prim but owned by another actor (a character's skeletal mesh lives on its own actor,
	 * attached under the slot), carrying our subtree selection override. Kept so they are cleared on the next reconcile.
	 */
	TSet<TWeakObjectPtr<UPrimitiveComponent>> SubtreePrims;

	/** Selection override for SubtreePrims: true while the primitive, or any component it is attached under, is selected. */
	static bool IsInSelectedSubtree(const UPrimitiveComponent* Primitive);

	bool bInitialized = false;
};
