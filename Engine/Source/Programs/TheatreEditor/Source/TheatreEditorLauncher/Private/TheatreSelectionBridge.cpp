// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreSelectionBridge.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "GameFramework/Actor.h"
#include "Kismet2/ComponentEditorUtils.h"
#include "Selection.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreSelection, Log, All);

void FTheatreSelectionBridge::Initialize()
{
	if (bInitialized || !GEditor)
	{
		return;
	}

	USelection* SelectedActors = GEditor->GetSelectedActors();
	USelection* SelectedComponents = GEditor->GetSelectedComponents();
	if (!SelectedActors || !SelectedComponents)
	{
		UE_LOG(LogTheatreSelection, Error, TEXT("[selection] GEditor selections unavailable; selection will not work."));
		return;
	}

	// A single element selection set shared by the actor + component selections, exactly as
	// SLevelEditor::Initialize binds it. Without this, SelectActor/SelectComponent are no-ops.
	// The set is a transient UObject kept alive via AddReferencedObjects for the session.
	SelectionSet = NewObject<UTypedElementSelectionSet>(GetTransientPackage(), NAME_None, RF_Transactional);

	SelectedActors->SetElementSelectionSet(SelectionSet);
	SelectedComponents->SetElementSelectionSet(SelectionSet);

	// Push selected state to render proxies whenever selection changes (the outline driver).
	SelectionChangedHandle = USelection::SelectionChangedEvent.AddRaw(this, &FTheatreSelectionBridge::OnSelectionChanged);

	bInitialized = true;

	UE_LOG(LogTheatreSelection, Display,
		TEXT("[selection] Bound element selection set to GEditor actor + component selections; proxy-push reconcile active. Selection is now live in the standalone shell."));
}

void FTheatreSelectionBridge::Shutdown()
{
	if (!bInitialized)
	{
		return;
	}

	if (SelectionChangedHandle.IsValid())
	{
		USelection::SelectionChangedEvent.Remove(SelectionChangedHandle);
		SelectionChangedHandle.Reset();
	}

	// Clear the outline state on anything still selected so no proxy is left in a selected
	// state after the bridge goes away.
	for (const TWeakObjectPtr<AActor>& WeakActor : PushedActors)
	{
		if (AActor* Actor = WeakActor.Get())
		{
			for (UActorComponent* Component : Actor->GetComponents())
			{
				if (USceneComponent* SceneComponent = Cast<USceneComponent>(Component))
				{
					FComponentEditorUtils::BindComponentSelectionOverride(SceneComponent, /*bBind*/ false);
				}
			}
		}
	}
	PushedActors.Reset();
	for (const TWeakObjectPtr<UPrimitiveComponent>& WeakPrimitive : SubtreePrims)
	{
		if (UPrimitiveComponent* Primitive = WeakPrimitive.Get())
		{
			Primitive->SelectionOverrideDelegate.Unbind();
			Primitive->PushSelectionToProxy();
		}
	}
	SubtreePrims.Reset();

	if (GEditor)
	{
		if (USelection* SelectedActors = GEditor->GetSelectedActors())
		{
			SelectedActors->SetElementSelectionSet(nullptr);
		}
		if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
		{
			SelectedComponents->SetElementSelectionSet(nullptr);
		}
	}

	SelectionSet = nullptr;
	bInitialized = false;
}

void FTheatreSelectionBridge::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(SelectionSet);
}

void FTheatreSelectionBridge::OnSelectionChanged(UObject* /*SelectionObject*/)
{
	if (!GEditor)
	{
		return;
	}

	// Current editor actor selection.
	TSet<TWeakObjectPtr<AActor>> CurrentActors;
	if (USelection* SelectedActors = GEditor->GetSelectedActors())
	{
		TArray<AActor*> Actors;
		SelectedActors->GetSelectedObjects<AActor>(Actors);
		for (AActor* Actor : Actors)
		{
			if (Actor)
			{
				CurrentActors.Add(Actor);
			}
		}
	}

	// The USD outliner can select a specific component whose OWNER actor is not itself in the
	// actor-selection set (e.g. selecting a sub-prim component). Make sure those owners are
	// reconciled too, so their proxies get the push.
	if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
	{
		TArray<UActorComponent*> Components;
		SelectedComponents->GetSelectedObjects<UActorComponent>(Components);
		for (UActorComponent* Component : Components)
		{
			if (Component && Component->GetOwner())
			{
				CurrentActors.Add(Component->GetOwner());
			}
		}
	}

	// Reconcile: push proxies for the UNION of (previously pushed) and (currently selected)
	// actors. PushSelectionToProxies reads the current ShouldRenderSelected/individual state,
	// so selected actors light up and just-deselected actors clear - both in one pass.
	int32 NumPushed = 0;
	TSet<TWeakObjectPtr<AActor>> ToReconcile = PushedActors;
	ToReconcile.Append(CurrentActors);

	for (const TWeakObjectPtr<AActor>& WeakActor : ToReconcile)
	{
		AActor* Actor = WeakActor.Get();
		if (!Actor)
		{
			continue;
		}

		const bool bIsSelectedNow = CurrentActors.Contains(WeakActor);

		// Bind (or unbind) the per-component selection override so a proxy can report
		// individual-component selection - exactly what FComponentEditorUtils does in the
		// LevelEditor's FActorElementLevelEditorSelectionCustomization::SelectActorElement.
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (USceneComponent* SceneComponent = Cast<USceneComponent>(Component))
			{
				FComponentEditorUtils::BindComponentSelectionOverride(SceneComponent, /*bBind*/ bIsSelectedNow);
			}
		}

		// Push the current selected state (recurses into child/attached actors' components).
		Actor->PushSelectionToProxies();
		++NumPushed;
	}

	PushedActors = MoveTemp(CurrentActors);

	// SUBTREE OUTLINE (2026-11-17). Selecting a prim outlines every mesh attached below it, including meshes owned by OTHER actors.
	// A viewport click on a character now selects its slot (hero_1) the way an outliner click does, but the skeletal mesh lives
	// on its own actor ('root', component 'root_0') attached under the asset root, so nothing above outlined it: its owner is not
	// selected and AActor::IsSelectionParentOfAttachedActors is false for USD-generated actors. (It only looked outlined before
	// because the click left root_0 itself in the component selection.) UE's own override (bound above) still serves the
	// selected actors' own components; this covers just the cross-actor descendants.
	TSet<TWeakObjectPtr<UPrimitiveComponent>> NewSubtree;
	{
		TArray<USceneComponent*> Roots;
		TSet<const AActor*> OwnersWithSelectedComponents;
		if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
		{
			TArray<UActorComponent*> Components;
			SelectedComponents->GetSelectedObjects<UActorComponent>(Components);
			for (UActorComponent* Component : Components)
			{
				if (USceneComponent* Scene = Cast<USceneComponent>(Component))
				{
					Roots.Add(Scene);
					OwnersWithSelectedComponents.Add(Scene->GetOwner());
				}
			}
		}
		for (const TWeakObjectPtr<AActor>& WeakActor : PushedActors)
		{
			// An actor counts as a whole only when none of its components is individually selected (SelectGeneratedComponentsAndActors
			// selects a prim's owner actor ALONGSIDE the prim's component; that must not outline the owner's whole hierarchy).
			const AActor* Actor = WeakActor.Get();
			if (Actor && Actor->IsSelected() && !OwnersWithSelectedComponents.Contains(Actor))
			{
				Roots.Add(Actor->GetRootComponent());
			}
		}
		for (USceneComponent* Root : Roots)
		{
			if (!Root)
			{
				continue;
			}
			TArray<USceneComponent*> Descendants;
			Root->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Descendants);
			for (USceneComponent* Descendant : Descendants)
			{
				UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Descendant);
				if (Primitive && !PushedActors.Contains(Primitive->GetOwner()))	// owners in PushedActors carry UE's override already
				{
					NewSubtree.Add(Primitive);
				}
			}
		}
	}
	for (const TWeakObjectPtr<UPrimitiveComponent>& WeakPrimitive : NewSubtree)
	{
		if (UPrimitiveComponent* Primitive = WeakPrimitive.Get())
		{
			Primitive->SelectionOverrideDelegate = UPrimitiveComponent::FSelectionOverride::CreateStatic(&FTheatreSelectionBridge::IsInSelectedSubtree);
			Primitive->PushSelectionToProxy();
		}
	}
	for (const TWeakObjectPtr<UPrimitiveComponent>& WeakPrimitive : SubtreePrims)
	{
		UPrimitiveComponent* Primitive = WeakPrimitive.Get();
		if (Primitive && !NewSubtree.Contains(WeakPrimitive))
		{
			if (!PushedActors.Contains(Primitive->GetOwner()))	// else UE's override was just bound on it above: leave it
			{
				Primitive->SelectionOverrideDelegate.Unbind();
			}
			Primitive->PushSelectionToProxy();
		}
	}
	SubtreePrims = MoveTemp(NewSubtree);

	UE_LOG(LogTheatreSelection, Verbose,
		TEXT("[selection] reconcile: %d actor(s) selected, pushed proxies for %d actor(s), %d attached descendant mesh(es) outlined."),
		PushedActors.Num(), NumPushed, SubtreePrims.Num());
}

bool FTheatreSelectionBridge::IsInSelectedSubtree(const UPrimitiveComponent* Primitive)
{
	if (!GEditor || !Primitive)
	{
		return false;
	}
	USelection* SelectedComponents = GEditor->GetSelectedComponents();
	TSet<const AActor*> OwnersWithSelectedComponents;
	if (SelectedComponents)
	{
		TArray<UActorComponent*> Components;
		SelectedComponents->GetSelectedObjects<UActorComponent>(Components);
		for (const UActorComponent* Component : Components)
		{
			OwnersWithSelectedComponents.Add(Component ? Component->GetOwner() : nullptr);
		}
	}
	for (const USceneComponent* Component = Primitive; Component; Component = Component->GetAttachParent())
	{
		if (SelectedComponents && SelectedComponents->IsSelected(Component))
		{
			return true;
		}
		const AActor* Owner = Component->GetOwner();
		if (Owner && Owner->GetRootComponent() == Component && Owner->IsSelected() && !OwnersWithSelectedComponents.Contains(Owner))
		{
			return true;
		}
	}
	return false;
}
