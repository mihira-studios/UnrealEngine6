// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreSceneViewLightLock.h"

#include "Components/LightComponentBase.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "GameFramework/Actor.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStatics.h"
#include "Widgets/STheatreToast.h"

namespace TheatreSceneViewLightLockImpl
{
	FDelegateHandle SelectionChangedHandle;
	FDelegateHandle SelectObjectHandle;
	FTSTicker::FDelegateHandle PendingStrip;
	bool bStripping = false;
	bool bNoticeShown = false;

	bool IsLightActor(const AActor* Actor)
	{
		return Actor && Actor->FindComponentByClass<ULightComponentBase>() != nullptr;
	}

	bool IsLightComponent(const UObject* Object)
	{
		if (Cast<ULightComponentBase>(Object))
		{
			return true;
		}
		const UActorComponent* Component = Cast<UActorComponent>(Object);
		return Component && IsLightActor(Component->GetOwner());
	}
}

void FTheatreSceneViewLightLock::Startup()
{
	using namespace TheatreSceneViewLightLockImpl;
	if (!SelectionChangedHandle.IsValid())
	{
		SelectionChangedHandle = USelection::SelectionChangedEvent.AddStatic(&FTheatreSceneViewLightLock::OnSelectionChanged);
		SelectObjectHandle = USelection::SelectObjectEvent.AddStatic(&FTheatreSceneViewLightLock::OnSelectionChanged);
	}
}

void FTheatreSceneViewLightLock::Shutdown()
{
	using namespace TheatreSceneViewLightLockImpl;
	FTSTicker::GetCoreTicker().RemoveTicker(PendingStrip);
	PendingStrip.Reset();
	USelection::SelectionChangedEvent.Remove(SelectionChangedHandle);
	USelection::SelectObjectEvent.Remove(SelectObjectHandle);
	SelectionChangedHandle.Reset();
	SelectObjectHandle.Reset();
}

bool FTheatreSceneViewLightLock::IsSceneView()
{
	if (!UTheatreStatics::IsShotDesignMode() || !GEditor)
	{
		return false;
	}
	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return TSS && !TSS->GetCurrentShot();
}

bool FTheatreSceneViewLightLock::IsLightRigPathOrAncestor(const FString& PrimPath)
{
	TArray<FString> Parts;
	PrimPath.ParseIntoArray(Parts, TEXT("/"), /*InCullEmpty*/ true);
	if (Parts.Num() == 0 || Parts[0] != TEXT("world"))
	{
		return false;
	}
	// /world and /world/<scope> are ancestors of the rig; /world/<scope>/lightrig[/...] is the rig.
	return Parts.Num() <= 2 || Parts[2] == TEXT("lightrig");
}

void FTheatreSceneViewLightLock::NotifyBlocked()
{
	using namespace TheatreSceneViewLightLockImpl;
	if (bNoticeShown)
	{
		return;
	}
	bNoticeShown = true;
	STheatreToast::Show(FText::FromString(TEXT("Scene view: lights can't be edited here. Edit them in Set Design (all shots) or inside a shot.")), 6.f);
}

void FTheatreSceneViewLightLock::OnSceneViewChanged(bool bInSceneView)
{
	if (bInSceneView)
	{
		// A light selected inside the shot stays selected across the exit; drop it without the notice (nothing was
		// attempted yet).
		StripLightsFromSelection(/*bNotify*/ false);
	}
	else
	{
		TheatreSceneViewLightLockImpl::bNoticeShown = false;
	}
}

void FTheatreSceneViewLightLock::OnSelectionChanged(UObject* /*Object*/)
{
	using namespace TheatreSceneViewLightLockImpl;
	if (bStripping || PendingStrip.IsValid() || !IsSceneView())
	{
		return;
	}
	// Deferred one tick: deselecting from inside the selection broadcast would re-enter the Outliner's own handler
	// of the same event (and SelectObjectEvent fires mid-USelection::Select).
	PendingStrip = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		TheatreSceneViewLightLockImpl::PendingStrip.Reset();
		if (IsSceneView())
		{
			StripLightsFromSelection(/*bNotify*/ true);
		}
		return false;
	}));
}

void FTheatreSceneViewLightLock::StripLightsFromSelection(bool bNotify)
{
	using namespace TheatreSceneViewLightLockImpl;
	if (!GEditor || bStripping)
	{
		return;
	}

	TArray<UObject*> Components;
	TArray<UObject*> Actors;
	if (USelection* Selected = GEditor->GetSelectedComponents())
	{
		for (FSelectionIterator It(*Selected); It; ++It)
		{
			if (IsLightComponent(*It))
			{
				Components.Add(*It);
			}
		}
	}
	if (USelection* Selected = GEditor->GetSelectedActors())
	{
		for (FSelectionIterator It(*Selected); It; ++It)
		{
			if (IsLightActor(Cast<AActor>(*It)))
			{
				Actors.Add(*It);
			}
		}
	}
	if (Components.Num() == 0 && Actors.Num() == 0)
	{
		return;
	}

	TGuardValue<bool> Guard(bStripping, true);
	// Components first so the viewport -> Outliner prim mapping (which reads the selected components) unwinds cleanly,
	// then one NoteSelectionChange - the same order the Escape deselect path uses.
	if (USelection* Selected = GEditor->GetSelectedComponents())
	{
		for (UObject* Object : Components)
		{
			Selected->Deselect(Object);
		}
	}
	if (USelection* Selected = GEditor->GetSelectedActors())
	{
		for (UObject* Object : Actors)
		{
			Selected->Deselect(Object);
		}
	}
	GEditor->NoteSelectionChange();
	if (bNotify)
	{
		NotifyBlocked();
	}
}
