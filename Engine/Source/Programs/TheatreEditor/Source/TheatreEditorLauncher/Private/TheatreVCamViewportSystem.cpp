// Copyright Mihira Visual Labs Pvt Ltd

#include "TheatreVCamViewportSystem.h"

#include "STheatreViewport.h"
#include "TheatreViewportClient.h"

#include "EditorViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/SceneViewport.h"

#include "Components/ActorComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreVCam, Display, All);

FTheatreVCamViewportSystem::FTheatreVCamViewportSystem(const TSharedRef<STheatreViewport>& InViewport)
	: Viewport(InViewport)
{
}

void FTheatreVCamViewportSystem::Register()
{
	IModularFeatures::Get().RegisterModularFeature(
		UE::VCamCore::IVCamViewportSystem::GetModularFeatureName(), this);
}

void FTheatreVCamViewportSystem::Unregister()
{
	IModularFeatures::Get().UnregisterModularFeature(
		UE::VCamCore::IVCamViewportSystem::GetModularFeatureName(), this);
}

FTheatreViewportClient* FTheatreVCamViewportSystem::GetTheatreClient() const
{
	const TSharedPtr<STheatreViewport> Pinned = Viewport.Pin();
	return Pinned.IsValid() ? Pinned->GetTheatreViewportClient().Get() : nullptr;
}

// --- IViewportLocker ------------------------------------------------------------------------------
//
// VCam's "actor lock" is our camera pilot: FTheatreViewportClient reimplements pilot (SetPilotActor /
// ClearPilotActor) because SetActorLock lives on FLevelEditorViewportClient, which this shell does not
// derive from. Mapping lock -> pilot is what lets VCam drive the view from the VCam actor.

TWeakObjectPtr<AActor> FTheatreVCamViewportSystem::GetActorLock(EVCamTargetViewportID ViewportID) const
{
	FTheatreViewportClient* Client = GetTheatreClient();
	return Client ? Client->GetPilotActor() : nullptr;
}

TWeakObjectPtr<AActor> FTheatreVCamViewportSystem::GetCinematicActorLock(EVCamTargetViewportID ViewportID) const
{
	return nullptr;
}

bool FTheatreVCamViewportSystem::IsViewportLocked(EVCamTargetViewportID ViewportID) const
{
	FTheatreViewportClient* Client = GetTheatreClient();
	return Client && Client->GetPilotActor() != nullptr;
}

void FTheatreVCamViewportSystem::SetActorLock(EVCamTargetViewportID ViewportID, const UE::VCamCore::FActorLockContext& LockInfo)
{
	if (FTheatreViewportClient* Client = GetTheatreClient())
	{
		if (LockInfo.ShouldLock())
		{
			Client->SetPilotActor(LockInfo.GetLockActor());
		}
		else
		{
			Client->ClearPilotActor();
		}
	}
}

// --- IViewportResolutionChanger -------------------------------------------------------------------

void FTheatreVCamViewportSystem::ApplyOverrideResolutionForViewport(EVCamTargetViewportID ViewportID, uint32 NewViewportSizeX, uint32 NewViewportSizeY)
{
	if (const TSharedPtr<FSceneViewport> SceneViewport = GetSceneViewport(ViewportID))
	{
		SceneViewport->SetFixedViewportSize(NewViewportSizeX, NewViewportSizeY);
	}
}

void FTheatreVCamViewportSystem::RestoreOverrideResolutionForViewport(EVCamTargetViewportID ViewportID)
{
	if (const TSharedPtr<FSceneViewport> SceneViewport = GetSceneViewport(ViewportID))
	{
		// (0,0) is FSceneViewport's documented "no override, resize with the widget" value.
		SceneViewport->SetFixedViewportSize(0, 0);
	}
}

// --- IViewportGetter ------------------------------------------------------------------------------

TSharedPtr<FSceneViewport> FTheatreVCamViewportSystem::GetSceneViewport(EVCamTargetViewportID ViewportID) const
{
	const TSharedPtr<STheatreViewport> Pinned = Viewport.Pin();
	return Pinned.IsValid() ? Pinned->GetSceneViewport() : nullptr;
}

TWeakPtr<SWindow> FTheatreVCamViewportSystem::GetInputWindow(EVCamTargetViewportID ViewportID) const
{
	const TSharedPtr<STheatreViewport> Pinned = Viewport.Pin();
	if (!Pinned.IsValid() || !FSlateApplication::IsInitialized())
	{
		return nullptr;
	}
	return FSlateApplication::Get().FindWidgetWindow(Pinned.ToSharedRef());
}

FEditorViewportClient* FTheatreVCamViewportSystem::GetEditorViewportClient(EVCamTargetViewportID ViewportID) const
{
	return GetTheatreClient();
}

// --- Diagnostics ----------------------------------------------------------------------------------
//
// UVCamComponent silently refuses to initialize when UE::VCamCore::CanInitVCamObject() rejects it, and the
// only symptom is "SetActive: Owning VCamComponent is not enabled or initialized". That predicate is an AND
// of several unrelated clauses, so this reports each one separately instead of guessing which failed.
// Mirrors VCamCore/Private/Util/BlueprintUtils.cpp - keep in sync if Epic changes the gate.
//
// Deliberately typed as UActorComponent and matched by class NAME: the launcher has VCamCore on its include
// path but does not link it (see TheatreEditorLauncher.Build.cs), so UVCamComponent::StaticClass() is not
// available here. Every clause the gate actually turns on - object flags, outer flags, and world identity -
// is reachable through the base type.

static FAutoConsoleCommand GTheatreDiagnoseVCam(
	TEXT("Theatre.VCam.Diagnose"),
	TEXT("Logs, for every VCamComponent in memory, each clause of VCam's CanInitVCamObject() gate."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		constexpr EObjectFlags ForbiddenFlags = RF_ClassDefaultObject | RF_ArchetypeObject | RF_Transient;

		int32 Count = 0;
		for (TObjectIterator<UActorComponent> It; It; ++It)
		{
			UActorComponent* Component = *It;
			if (!Component || !Component->GetClass()->GetName().Contains(TEXT("VCamComponent")))
			{
				continue;
			}
			++Count;

			UWorld* OwnerWorld = Component->GetWorld();
			UObject* Outer = Component->GetOuter();

			const bool bComponentFlagsOk = !Component->HasAnyFlags(ForbiddenFlags);
			const bool bOuterFlagsOk = Outer && !Outer->HasAnyFlags(ForbiddenFlags);
			const bool bWorldMatchesGWorld = GWorld == OwnerWorld;
			const bool bGWorldContainsLevel = GWorld && OwnerWorld && OwnerWorld->PersistentLevel
				&& GWorld->ContainsLevel(OwnerWorld->PersistentLevel);
			const bool bIsGameWorld = OwnerWorld && OwnerWorld->IsGameWorld();
			const bool bIsInValidWorld = OwnerWorld && (!GWorld || bWorldMatchesGWorld || bGWorldContainsLevel || bIsGameWorld);

			UE_LOG(LogTheatreVCam, Display, TEXT("[diagnose] --- %s ---"), *Component->GetPathName());
			UE_LOG(LogTheatreVCam, Display, TEXT("[diagnose]   componentFlagsOk=%d (flags=0x%08X)  outerFlagsOk=%d (outer='%s' flags=0x%08X)"),
				bComponentFlagsOk ? 1 : 0, static_cast<uint32>(Component->GetFlags()),
				bOuterFlagsOk ? 1 : 0, Outer ? *Outer->GetName() : TEXT("<null>"),
				Outer ? static_cast<uint32>(Outer->GetFlags()) : 0u);
			UE_LOG(LogTheatreVCam, Display, TEXT("[diagnose]   ownerWorld='%s'  GWorld='%s'  equal=%d  containsLevel=%d  isGameWorld=%d  -> validWorld=%d"),
				OwnerWorld ? *OwnerWorld->GetPathName() : TEXT("<null>"),
				GWorld ? *GWorld->GetPathName() : TEXT("<null>"),
				bWorldMatchesGWorld ? 1 : 0, bGWorldContainsLevel ? 1 : 0, bIsGameWorld ? 1 : 0, bIsInValidWorld ? 1 : 0);
			UE_LOG(LogTheatreVCam, Display, TEXT("[diagnose]   cookerLoading=%d  runningCommandlet=%d  ==> canInit=%d"),
				GIsCookerLoadingPackage ? 1 : 0, IsRunningCommandlet() ? 1 : 0,
				(bComponentFlagsOk && bOuterFlagsOk && !GIsCookerLoadingPackage && bIsInValidWorld && !IsRunningCommandlet()) ? 1 : 0);
		}

		UE_LOG(LogTheatreVCam, Display, TEXT("[diagnose] %d VCamComponent(s) examined."), Count);
	}));
