// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreSceneCameraSelectionGuard.h"

#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Selection.h"
#include "TheatreSceneCamera.h"
#include "USDStageActor.h"

namespace TheatreSceneCameraSelectionGuard
{
	namespace
	{
		FDelegateHandle Handle;
		// Deselecting re-fires SelectionChangedEvent synchronously; the nested pass must not re-enter.
		bool bGuarding = false;

		FDelegateHandle ActorLoadedHandle;

		struct FBoundStage
		{
			FDelegateHandle LoadedHandle;
			FDelegateHandle PrimHandle;
		};
		TMap<TWeakObjectPtr<AUsdStageActor>, FBoundStage> BoundStages;

		void SetUnselectable(UPrimitiveComponent* Prim)
		{
			// Only on change: this runs after every resync, and MarkRenderStateDirty recreates the proxy.
			if (Prim && Prim->bSelectable)
			{
				// The scene proxy copies bSelectable at creation (PrimitiveSceneProxyDesc.cpp:116), so the
				// proxy must be rebuilt; the hit-proxy pass then skips it (SceneHitProxyRendering.cpp:894).
				// Nothing else about rendering changes; the camera's own selection outline goes away.
				Prim->bSelectable = false;
				Prim->MarkRenderStateDirty();
			}
		}

		// Makes every primitive of the scene camera's generated actor non-pickable, at the source, so a
		// viewport click passes through instead of selecting-then-deselecting it.
		void MakeProtectedUnclickable(AUsdStageActor* StageActor)
		{
			if (!IsValid(StageActor))
			{
				return;
			}
			const FString Scope = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_SCOPE"));
			if (Scope.IsEmpty())
			{
				return;
			}
			// Same format as UTheatreTimeline::GetSceneCameraPrimPath (private there); the predicate below
			// re-verifies every hit, so a drift here fails safe (nothing flagged; deselect backstop applies).
			const TArray<FString> Paths = {
				FString::Printf(TEXT("/world/%s/cameras/cam_%s"), *Scope, *Scope),
				FString::Printf(TEXT("/world/%s/cameras"), *Scope),
			};
			for (const FString& Path : Paths)
			{
				USceneComponent* Comp = StageActor->GetGeneratedComponent(Path);
				// GetGeneratedComponent may hand back a COLLAPSED PARENT's component; re-verify against the
				// predicate so we never flag an unrelated prim's primitives.
				if (!Comp || !TheatreSceneCamera::IsProtectedPrimPath(StageActor->GetSourcePrimPath(Comp)))
				{
					continue;
				}
				SetUnselectable(Cast<UPrimitiveComponent>(Comp));
				AActor* Owner = Comp->GetOwner();
				// A plain Xform (the `cameras` scope) is owned by the stage actor itself: never touch that.
				if (Owner && Owner != StageActor)
				{
					TInlineComponentArray<UPrimitiveComponent*> Prims(Owner);
					for (UPrimitiveComponent* Prim : Prims)
					{
						SetUnselectable(Prim);
					}
				}
			}
		}

		void BindStageActor(AUsdStageActor* StageActor)
		{
			if (!IsValid(StageActor))
			{
				return;
			}
			for (auto It = BoundStages.CreateIterator(); It; ++It)
			{
				if (!It.Key().IsValid())
				{
					It.RemoveCurrent();
				}
			}
			if (BoundStages.Contains(StageActor))
			{
				return;
			}
			const TWeakObjectPtr<AUsdStageActor> Weak(StageActor);
			FBoundStage Bound;
			// Full (re)load: every generated actor, camera included, was just rebuilt (CompleteTasks runs
			// before OnStageLoaded). Prim resync: a sublayer insert / shot enter-exit regenerates the
			// subtree before OnPrimChanged is broadcast.
			Bound.LoadedHandle = StageActor->OnStageLoaded.AddLambda([Weak]()
			{
				MakeProtectedUnclickable(Weak.Get());
			});
			Bound.PrimHandle = StageActor->OnPrimChanged.AddLambda([Weak](const FString&, bool bResync)
			{
				if (bResync)
				{
					MakeProtectedUnclickable(Weak.Get());
				}
			});
			BoundStages.Add(Weak, Bound);
			// The stage may already be loaded (actor existed before we bound).
			MakeProtectedUnclickable(StageActor);
		}

		bool IsProtectedObject(const TArray<AUsdStageActor*>& StageActors, const UObject* Object)
		{
			for (const AUsdStageActor* StageActor : StageActors)
			{
				// Accepts an actor (decays to its root component) or a component.
				const FString PrimPath = StageActor->GetSourcePrimPath(Object);
				if (!PrimPath.IsEmpty())
				{
					return TheatreSceneCamera::IsProtectedPrimPath(PrimPath);
				}
			}
			return false;
		}

		void OnSelectionChanged(UObject* Changed)
		{
			if (bGuarding || !GEditor)
			{
				return;
			}

			USelection* SelectedActors = GEditor->GetSelectedActors();
			USelection* SelectedComponents = GEditor->GetSelectedComponents();
			// The event is global (asset selections etc. too); only react to the two we police.
			if (Changed && Changed != SelectedActors && Changed != SelectedComponents)
			{
				return;
			}

			UWorld* World = GEditor->GetEditorWorldContext().World();
			if (!World || !SelectedActors || !SelectedComponents)
			{
				return;
			}

			TArray<AUsdStageActor*> StageActors;
			for (TActorIterator<AUsdStageActor> It(World); It; ++It)
			{
				StageActors.Add(*It);
				// Idempotent catch-up for stage actors that predate Install().
				BindStageActor(*It);
			}
			if (StageActors.IsEmpty())
			{
				return;
			}

			TArray<AActor*> Actors;
			SelectedActors->GetSelectedObjects<AActor>(Actors);
			TArray<UActorComponent*> Components;
			SelectedComponents->GetSelectedObjects<UActorComponent>(Components);

			TArray<AActor*> ActorsToDrop;
			for (AActor* Actor : Actors)
			{
				if (Actor && IsProtectedObject(StageActors, Actor))
				{
					ActorsToDrop.Add(Actor);
				}
			}
			TArray<UActorComponent*> ComponentsToDrop;
			for (UActorComponent* Component : Components)
			{
				if (Component && IsProtectedObject(StageActors, Component))
				{
					ComponentsToDrop.Add(Component);
				}
			}
			if (ActorsToDrop.IsEmpty() && ComponentsToDrop.IsEmpty())
			{
				return;
			}

			{
				TGuardValue<bool> Guard(bGuarding, true);
				// Silent deselects, then ONE notification so listeners (outliner, details, gizmo) see a
				// single coherent state rather than an intermediate half-removed one.
				for (UActorComponent* Component : ComponentsToDrop)
				{
					GEditor->SelectComponent(Component, /*bSelected*/ false, /*bNotify*/ false);
				}
				for (AActor* Actor : ActorsToDrop)
				{
					GEditor->SelectActor(Actor, /*bSelected*/ false, /*bNotify*/ false);
				}
				GEditor->NoteSelectionChange();
			}
		}
	}

	void Install()
	{
		if (!Handle.IsValid())
		{
			Handle = USelection::SelectionChangedEvent.AddStatic(&OnSelectionChanged);
		}
		if (!ActorLoadedHandle.IsValid())
		{
			// Broadcast by every AUsdStageActor (scene-mode and shot stage actors, spawned now or later)
			// from PostRegisterAllComponents, BEFORE it loads its stage, so we are bound in time.
			ActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddStatic(&BindStageActor);
		}
	}

	void Uninstall()
	{
		if (Handle.IsValid())
		{
			USelection::SelectionChangedEvent.Remove(Handle);
			Handle.Reset();
		}
		if (ActorLoadedHandle.IsValid())
		{
			AUsdStageActor::OnActorLoaded.Remove(ActorLoadedHandle);
			ActorLoadedHandle.Reset();
		}
		for (const TPair<TWeakObjectPtr<AUsdStageActor>, FBoundStage>& Pair : BoundStages)
		{
			if (AUsdStageActor* StageActor = Pair.Key.Get())
			{
				StageActor->OnStageLoaded.Remove(Pair.Value.LoadedHandle);
				StageActor->OnPrimChanged.Remove(Pair.Value.PrimHandle);
			}
		}
		BoundStages.Empty();
	}
}
