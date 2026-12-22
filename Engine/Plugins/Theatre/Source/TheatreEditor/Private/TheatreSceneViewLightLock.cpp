// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreSceneViewLightLock.h"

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
	STheatreToast::Show(FText::FromString(TEXT("Scene view is view-only: nothing can be selected or moved here. Enter a shot, or use Set Design.")), 6.f);
}

void FTheatreSceneViewLightLock::OnSceneViewChanged(bool bInSceneView)
{
	if (bInSceneView)
	{
		// A light selected inside the shot stays selected across the exit; drop it without the notice (nothing was
		// attempted yet).
		StripSelection(/*bNotify*/ false);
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
			StripSelection(/*bNotify*/ true);
		}
		return false;
	}));
}

void FTheatreSceneViewLightLock::StripSelection(bool bNotify)
{
	using namespace TheatreSceneViewLightLockImpl;
	if (!GEditor || bStripping)
	{
		return;
	}

	// Scene view is view-only (lead 2026-11-05: users were moving props there, and the write-back lands in master):
	// EVERYTHING is dropped from the selection, which keeps the gizmo and Details off it. (Was lights only.)
	TArray<UObject*> Components;
	TArray<UObject*> Actors;
	if (USelection* Selected = GEditor->GetSelectedComponents())
	{
		for (FSelectionIterator It(*Selected); It; ++It)
		{
			Components.Add(*It);
		}
	}
	if (USelection* Selected = GEditor->GetSelectedActors())
	{
		for (FSelectionIterator It(*Selected); It; ++It)
		{
			Actors.Add(*It);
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
