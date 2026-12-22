// Copyright Epic Games, Inc. All Rights Reserved.

#include "STheatreViewport.h"

#include "STheatreChipDock.h"
#include "TheatreViewportClient.h"

#include "TheatreCameraUtils.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "Selection.h"
#include "Widgets/SOverlay.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreViewportWidget, Log, All);

void STheatreViewport::Construct(const FArguments& InArgs)
{
	// SEditorViewport::Construct builds the SViewport, calls MakeEditorViewportClient(),
	// wires up the FSceneViewport, and (because our client is realtime) registers the
	// active-tick timer that keeps the scene drawing.
	SEditorViewport::Construct(SEditorViewport::FArguments());
}

TSharedRef<FEditorViewportClient> STheatreViewport::MakeEditorViewportClient()
{
	ViewportClient = MakeShareable(new FTheatreViewportClient(SharedThis(this)));
	return ViewportClient.ToSharedRef();
}

void STheatreViewport::OnFocusViewportToSelection()
{
	if (!GEditor || !ViewportClient.IsValid())
	{
		return;
	}

	FBox FocusBox(ForceInit);
	int32 NumActors = 0;
	int32 NumComps = 0;

	// Union the WHOLE attachment subtree of each selected actor. USD-generated actors are typically
	// Xform roots with no geometry on the actor itself: the meshes hang off descendant scene
	// components, often on separately-spawned child actors attached under the root. So the shallow
	// AActor::GetComponentsBoundingBox() (own components only) returns an empty box and F would do
	// nothing. Walking the root component's full attachment subtree (which crosses actor boundaries)
	// is the same approach the viewport client uses for focus-on-prim, and it is proven to frame USD
	// content correctly.
	if (USelection* SelectedActors = GEditor->GetSelectedActors())
	{
		TArray<AActor*> Actors;
		SelectedActors->GetSelectedObjects<AActor>(Actors);
		for (AActor* Actor : Actors)
		{
			if (!Actor)
			{
				continue;
			}
			++NumActors;
			if (USceneComponent* Root = Actor->GetRootComponent())
			{
				TArray<USceneComponent*> SceneComps;
				SceneComps.Add(Root);
				Root->GetChildrenComponents(/*bIncludeAllDescendants*/ true, SceneComps);
				for (USceneComponent* Comp : SceneComps)
				{
					if (const UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Comp))
					{
						FocusBox += Prim->Bounds.GetBox();
					}
				}
			}
		}
	}

	// Also union any explicitly selected primitive components (a viewport click selects the exact
	// hit mesh component, which is the tightest thing to frame for a picked USD prim).
	if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
	{
		TArray<UActorComponent*> Comps;
		SelectedComponents->GetSelectedObjects<UActorComponent>(Comps);
		for (UActorComponent* Comp : Comps)
		{
			if (const UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Comp))
			{
				++NumComps;
				FocusBox += Prim->Bounds.GetBox();
			}
		}
	}

	UE_LOG(LogTheatreViewportWidget, Verbose,
		TEXT("[focus] OnFocusViewportToSelection: actors=%d comps=%d boxValid=%d size=%s"),
		NumActors, NumComps, FocusBox.IsValid ? 1 : 0, *FocusBox.GetSize().ToString());

	if (FocusBox.IsValid && FocusBox.GetSize().SizeSquared() > 1.0f)
	{
		ViewportClient->FocusViewportOnBox(FocusBox, /*bInstant*/ false);
		UE_LOG(LogTheatreViewportWidget, Display,
			TEXT("[focus] F -> framed selection (actors=%d comps=%d)."), NumActors, NumComps);
	}
}

FReply STheatreViewport::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	UE_LOG(LogTheatreViewportWidget, Verbose, TEXT("[keydown] SEditorViewport received key '%s'"),
		*InKeyEvent.GetKey().ToString());

	// P toggles read-only pilot on THIS viewport. With a camera selected -> look through it (transform +
	// FOV + DoF); press again -> exit and restore the prior view. No-op if nothing pilotable is selected,
	// so P never hijacks the view onto a random actor. Only the main viewport receives this: the PIP
	// inset is hit-test invisible and takes no key input.
	if (InKeyEvent.GetKey() == EKeys::P && ViewportClient.IsValid())
	{
		if (ViewportClient->GetPilotActor() != nullptr)
		{
			ViewportClient->ClearPilotActor();
		}
		else if (AActor* Camera = TheatreCameraUtils::ResolveMostRecentlySelectedCameraActor())
		{
			ViewportClient->SetPilotActor(Camera);
		}
		return FReply::Handled();
	}

	// Panel shortcuts (the bottom drawer's "3", the Outliner's "O", ...) are handled by the ancestor
	// STheatreChipDock, which owns the panels. Decline them HERE so bubble routing carries them up:
	// without this early-out SEditorViewport's command list gets first refusal, and any binding it
	// grows (bookmarks, view modes) would silently swallow a shortcut the UI is busy advertising.
	//
	// The dock is asked which keys those are rather than listing them here, so adding a panel shortcut
	// never requires a matching edit in this file.
	if (TSharedPtr<STheatreChipDock> Dock = KeyClaimSource.Pin())
	{
		const bool bBareKey = !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsCommandDown();
		if (bBareKey && Dock->ClaimsKey(InKeyEvent.GetKey()))
		{
			return FReply::Unhandled();
		}
	}

	return SEditorViewport::OnKeyDown(MyGeometry, InKeyEvent);
}

void STheatreViewport::OnCycleCoordinateSystem()
{
	if (ViewportClient.IsValid())
	{
		ViewportClient->SetWidgetCoordSystemSpace(
			ViewportClient->GetChosenCoordSpace() == COORD_Local ? COORD_World : COORD_Local);
		UE_LOG(LogTheatreViewportWidget, Display, TEXT("[gizmo] coordinate space -> %s"),
			ViewportClient->GetChosenCoordSpace() == COORD_Local ? TEXT("Local") : TEXT("World"));
	}
}

void STheatreViewport::SetKeyClaimSource(const TSharedPtr<STheatreChipDock>& InChipDock)
{
	KeyClaimSource = InChipDock;
}

void STheatreViewport::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	SEditorViewport::OnMouseEnter(MyGeometry, MouseEvent);

	// Re-arm the viewport's keyboard shortcuts (F / P / gizmo W-E-R) whenever the cursor enters the
	// viewport. Mirror the click-path focus target exactly: ProcessClick focuses the SEditorViewport
	// widget itself (EditorViewportWidget, which is THIS widget - see MakeEditorViewportClient passing
	// SharedThis(this)), and that is the widget whose OnKeyDown / command list handles the shortcuts.
	// EFocusCause::Mouse matches ProcessClick. This only fires on an enter TRANSITION (not per-frame),
	// so there is no focus thrash, and while a modal window (e.g. the shot dialog) is up Slate does not
	// route pointer input to this background widget, so it cannot steal focus from the modal.
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::Mouse);
	}
}

void STheatreViewport::AddOverlayWidget(const TSharedRef<SWidget>& InWidget, int32 ZOrder)
{
	if (ViewportOverlay.IsValid())
	{
		ViewportOverlay->AddSlot(ZOrder)
		[
			InWidget
		];
	}
}

void STheatreViewport::RemoveOverlayWidget(const TSharedRef<SWidget>& InWidget)
{
	if (ViewportOverlay.IsValid())
	{
		ViewportOverlay->RemoveSlot(InWidget);
	}
}
