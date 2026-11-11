// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreViewportClient.h"

#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "CineCameraActor.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "AssetEditorModeManager.h"
#include "EditorModeManager.h"
#include "InputBehaviorSet.h"
#include "InputRouter.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "HitProxies.h"
#include "SEditorViewport.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "Tools/DefaultEdMode.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "SceneView.h"
#include "UnrealWidgetFwd.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreViewport, Log, All);

#define LOCTEXT_NAMESPACE "TheatreViewportClient"

namespace
{
	/**
	 * Mode manager for the shell that reports the EDITOR's selection rather than the private
	 * standalone USelections FAssetEditorModeManager builds for itself in its constructor and which
	 * nothing here populates.
	 *
	 * The gizmo reads the selection through the MODE MANAGER, not through GEditor:
	 * FLegacyEdModeWidgetHelper::ShouldDrawWidget() walks GetSelectedActors()/GetSelectedComponents(),
	 * and FEditorModeTools::GetShowWidget() ANDs that in - which is in turn what
	 * UEditorTransformGizmoSource::CanInteract() gates on. With the stock asset-editor manager those
	 * sets are always empty here, so the gizmo can never decide it has anything to draw.
	 *
	 * Overriding the two accessors is how the Level Editor's mode tools already behaves - it hands back
	 * GEditor's selection objects directly. That also removes the need to keep a second, hand-synced
	 * copy of the selection in step from Tick.
	 */
	class FTheatreEditorModeManager : public FAssetEditorModeManager
	{
	public:
		virtual USelection* GetSelectedActors() const override
		{
			return GEditor ? GEditor->GetSelectedActors() : FAssetEditorModeManager::GetSelectedActors();
		}

		virtual USelection* GetSelectedComponents() const override
		{
			return GEditor ? GEditor->GetSelectedComponents() : FAssetEditorModeManager::GetSelectedComponents();
		}
	};

	/**
	 * One mode manager for the whole shell, shared by every viewport client (the main view and the
	 * camera PIP inset) - the same arrangement the Level Editor uses via GLevelEditorModeTools().
	 * Function-local static because FEditorViewportClient takes the manager by raw pointer and calls
	 * AsShared() on it, so the instance must outlive every client. Created on first use, which is after
	 * GEngineLoop.Init() (FEditorModeTools' constructor needs GEditor).
	 *
	 * The gizmo space starts as LOCAL every launch (lead 2026-11-05: "make the default mode as the local one ... more intuitive"). FEditorModeTools' constructor loads CoordSystem from
	 * the per-project editor ini (shared with any stock editor on the same project, and possibly Parent);
	 * the choice is meant to last for the session only, so that load is overridden once here. Living on
	 * this one shared instance is what keeps it across viewport rebuilds and the PIP.
	 */
	FEditorModeTools* GetTheatreModeTools()
	{
		static TSharedRef<FTheatreEditorModeManager> Instance = []()
		{
			TSharedRef<FTheatreEditorModeManager> New = MakeShared<FTheatreEditorModeManager>();
			New->SetCoordSystem(COORD_Local);
			return New;
		}();
		return &Instance.Get();
	}

	// Calls AUsdStageActor::GetGeneratedComponent(PrimPath) via reflection so this
	// launcher never links the USD plugin. Signature (from USDStageActor.h):
	//   USceneComponent* GetGeneratedComponent(const FString& PrimPath) const;
	USceneComponent* GetGeneratedComponentByReflection(AActor* StageActor, const FString& PrimPath)
	{
		if (!StageActor)
		{
			return nullptr;
		}

		UFunction* Function = StageActor->FindFunction(FName(TEXT("GetGeneratedComponent")));
		if (!Function)
		{
			return nullptr;
		}

		struct FGetGeneratedComponentParms
		{
			FString PrimPath;
			USceneComponent* ReturnValue = nullptr;
		};
		FGetGeneratedComponentParms Parms;
		Parms.PrimPath = PrimPath;
		StageActor->ProcessEvent(Function, &Parms);
		return Parms.ReturnValue;
	}
}

FTheatreViewportClient::FTheatreViewportClient(const TSharedRef<SEditorViewport>& InEditorViewportWidget)
	// Supply the shell's own mode manager rather than letting the base allocate a stock
	// FAssetEditorModeManager, whose private selection sets nothing populates - see
	// FTheatreEditorModeManager above.
	// InPreviewScene == nullptr -> GetWorld() resolves to the editor world (see header).
	: FEditorViewportClient(GetTheatreModeTools(), /*InPreviewScene*/ nullptr, InEditorViewportWidget)
{
	// Continuous redraw so the scene keeps rendering (Lumen needs several frames to
	// converge and the window is not driven by a game loop).
	SetRealtime(true);

	// Standard perspective lit view.
	SetViewMode(VMI_Lit);
	SetViewportType(LVT_Perspective);

	// A sensible default camera looking slightly down at the origin so the default
	// lit scene (floor / sky / lights) is visible on first paint.
	SetViewLocation(FVector(-600.0f, 0.0f, 350.0f));
	SetViewRotation(FRotator(-20.0f, 0.0f, 0.0f));

	// Editor show flags (lighting, GI, post) are already the default for
	// FEditorViewportClient (EngineShowFlags is initialized to ESFIM_Editor).
	//
	// The selection outline is on by default in the editor show-flag set (only the high-res
	// screenshot path disables it, see Engine/Private/ShowFlags.cpp). We set it explicitly here
	// so that select-on-click / outliner-driven selection always renders the highlight, and log
	// the resolved state once so the gap is verifiable from the log rather than only by eye.
	EngineShowFlags.SetSelection(true);
	EngineShowFlags.SetSelectionOutline(true);

	// The transform widget only draws when the ModeWidgets show flag is on (see
	// FWidget::Render gate). It is on in the editor default show-flag set, but set it
	// explicitly so the gizmo is guaranteed to be drawable in this standalone shell.
	EngineShowFlags.SetModeWidgets(true);

	UE_LOG(LogTheatreViewport, Display,
		TEXT("[viewport] Selection=%d SelectionOutline=%d ModeWidgets=%d HitProxies-available=yes (editor viewport client)"),
		EngineShowFlags.Selection ? 1 : 0,
		EngineShowFlags.SelectionOutline ? 1 : 0,
		EngineShowFlags.ModeWidgets ? 1 : 0);

	// --- Make the transform gizmo work in this standalone shell -------------------------
	//
	// ROOT CAUSE of "W then drag moves the camera, not the prim": the mode manager's default
	// mode (EM_Default) reports through FLevelEditorSelectModeWidgetHelper, whose
	// ShouldDrawWidget() returns GCurrentLevelEditingViewportClient->GetElementsToManipulate()
	// > 0. We never create a level-editor viewport, so that global is null -> ShouldDrawWidget
	// is false -> ModeTools->GetShowWidget() is false -> UEditorTransformGizmoSource::CanInteract()
	// is false -> no gizmo, and the drag falls through to the camera. EM_AssetDefault (the mode
	// asset editors use to show gizmos without a level editor) reports through
	// FAssetEdModeWidgetHelper, whose ShouldDrawWidget() needs no level-editor client. Switch the
	// default mode to it; the mode manager auto-activates the default mode on its first Tick.
	// Default to translate so a freshly selected prim shows a gizmo without the user pressing W.
	if (FEditorModeTools* MT = GetModeTools())
	{
		MT->SetDefaultMode(FAssetEdModes::EM_AssetDefault);
		MT->SetWidgetMode(UE::Widget::WM_Translate);
		UE_LOG(LogTheatreViewport, Display,
			TEXT("[gizmo] default mode set to EM_AssetDefault, widget mode = Translate (was EM_Default/FLevelEditorSelectModeWidgetHelper -> no widget without a level-editor client)"));
	}

	RegisterCtrlClickBehavior();
}

FTheatreViewportClient::~FTheatreViewportClient()
{
	UnregisterCtrlClickBehavior();
}

void FTheatreViewportClient::RegisterCtrlClickBehavior()
{
	FEditorModeTools* MT = GetModeTools();
	UModeManagerInteractiveToolsContext* Context = MT ? MT->GetInteractiveToolsContext() : nullptr;
	UInputRouter* Router = Context ? Context->InputRouter : nullptr;
	if (!Router)
	{
		UE_LOG(LogTheatreViewport, Warning,
			TEXT("[click-select] no ITF input router on the mode manager - ctrl+click will be eaten by the gizmo's indirect-drag behavior"));
		return;
	}

	CtrlClickBehavior.Reset(NewObject<UViewportClickBehavior>());
	CtrlClickBehavior->Initialize(this);

	// Ctrl is required to START so a plain LMB press is left entirely alone (it must keep falling
	// through to FEditorViewportClient's own tracking, which is what drives camera navigation and
	// the existing non-modified click-select here). It is NOT required to CONTINUE, so letting go
	// of ctrl before the mouse button does not abandon the click mid-gesture.
	//
	// Two bindings down at press time means binding complexity 2, which prices this behavior at
	// CLICK_PRIORITY - 2 steps = 94, against the gizmo's pending indirect drag at
	// DRAG_PRIORITY - 2 steps = 97 (lower value wins). That is the whole fix: 94 beats 97 on the
	// press, and the drag re-prices itself to DRAG_CONFIRMED_PRIORITY - 2 steps = 88 after 2px of
	// travel, at which point it outranks us and steals. Do not hand-set a priority here - these
	// numbers come out of the shared convention in FInputCapturePriority and must stay derived.
	using namespace UE::Editor::ViewportInteractions;
	CtrlClickBehavior->SetBindings({
		FButtonBinding(EKeys::LeftMouseButton),
		FButtonBinding(EKeys::LeftControl).RequiredToContinue(false)
	});

	// Required for the steal above: the router only re-runs arbitration mid-capture when the
	// behavior currently holding capture permits it (UInputRouter::HandleCapturedMouseInput).
	CtrlClickBehavior->SetAllowsCaptureStealing(true);

	CtrlClickBehaviorSet.Reset(NewObject<UInputBehaviorSet>());
	CtrlClickBehaviorSet->Add(CtrlClickBehavior.Get(), this, TEXT("TheatreCtrlClick"));

	CtrlClickBehaviorSource.Reset(NewObject<ULocalInputBehaviorSource>());
	CtrlClickBehaviorSource->GetInputBehaviorsFunc = [Set = CtrlClickBehaviorSet.Get()]() { return Set; };

	Router->RegisterSource(CtrlClickBehaviorSource.Get());

	UE_LOG(LogTheatreViewport, Display,
		TEXT("[click-select] ctrl+click behavior registered with the ITF input router (competes with the gizmo's indirect ctrl-drag)"));
}

void FTheatreViewportClient::UnregisterCtrlClickBehavior()
{
	if (CtrlClickBehaviorSource)
	{
		FEditorModeTools* MT = GetModeTools();
		UModeManagerInteractiveToolsContext* Context = MT ? MT->GetInteractiveToolsContext() : nullptr;
		if (UInputRouter* Router = Context ? Context->InputRouter : nullptr)
		{
			Router->DeregisterSource(CtrlClickBehaviorSource.Get());
		}
	}

	CtrlClickBehaviorSource.Reset();
	CtrlClickBehaviorSet.Reset();
	CtrlClickBehavior.Reset();
}

FInputRayHit FTheatreViewportClient::IsHitByClick(const FInputDeviceRay& InPressPos)
{
	static const FInputRayHit NoHit;
	static const FInputRayHit Hit(0.0);

	// The mode manager (and therefore the router) is shared with the camera PIP inset's client, so
	// both register a behavior. Only the one the input is actually going to may answer.
	if (FEditorModeTools* MT = GetModeTools())
	{
		FEditorViewportClient* Focused = MT->GetFocusedViewportClient();
		if (Focused && Focused != this)
		{
			return NoHit;
		}
	}

	return Hit;
}

void FTheatreViewportClient::OnStateUpdated(const FInputDeviceState& InInputDeviceState)
{
	auto Cache = [this](const FDeviceButtonState& ButtonState) -> bool
	{
		if (ButtonState.bDoubleClicked || ButtonState.bPressed || ButtonState.bReleased)
		{
			CtrlClickButton = ButtonState.Button;
			CtrlClickEvent = ButtonState.bDoubleClicked ? IE_DoubleClick
				: (ButtonState.bPressed ? IE_Pressed : IE_Released);
			return true;
		}
		return false;
	};

	Cache(InInputDeviceState.Mouse.Left) || Cache(InInputDeviceState.Mouse.Right) || Cache(InInputDeviceState.Mouse.Middle);
}

void FTheatreViewportClient::OnClickUp(const FInputDeviceRay& InClickPos)
{
	if (!Viewport)
	{
		return;
	}

	const int32 ClickX = static_cast<int32>(InClickPos.ScreenPosition.X);
	const int32 ClickY = static_cast<int32>(InClickPos.ScreenPosition.Y);

	TRefCountPtr<HHitProxy> HitProxy = Viewport->GetHitProxy(ClickX, ClickY);

	FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
		Viewport,
		GetScene(),
		EngineShowFlags)
		.SetRealtimeUpdate(IsRealtime()));

	if (FSceneView* View = CalcSceneView(&ViewFamily))
	{
		ProcessClick(*View, HitProxy.GetReference(), CtrlClickButton, CtrlClickEvent, ClickX, ClickY);
	}
}

void FTheatreViewportClient::ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY)
{
	// Only the left mouse button selects (mirrors the level editor). Right / middle clicks are
	// look/pan and are left to the base (which forwards them to the active mode).
	if (Key != EKeys::LeftMouseButton || !GEditor)
	{
		FEditorViewportClient::ProcessClick(View, HitProxy, Key, Event, HitX, HitY);
		return;
	}

	// Give the viewport Slate keyboard focus on click. In a viewport-only shell (window content
	// is the STheatreViewport, with the outliner as a hit-test-invisible overlay) the viewport
	// does not reliably acquire keyboard focus by default, so command-list keys (F to frame, gizmo
	// hotkeys) never route to SEditorViewport::OnKeyDown. Focusing here on click makes keyboard
	// input work exactly as it does in the level editor (click the viewport, then press keys).
	if (FSlateApplication::IsInitialized())
	{
		if (TSharedPtr<SEditorViewport> ViewportWidget = EditorViewportWidget.Pin())
		{
			const bool bFocused = FSlateApplication::Get().SetKeyboardFocus(ViewportWidget, EFocusCause::Mouse);
			UE_LOG(LogTheatreViewport, Verbose, TEXT("[click-select] SetKeyboardFocus(viewport) -> %d"), bFocused ? 1 : 0);
		}
	}

	// Resolve the hit actor + the specific primitive component under the cursor. USD-generated
	// geometry renders with HActor hit proxies in the editor hit-proxy pass (triggered by
	// FEditorViewportClient::ProcessClickInViewport -> Viewport->GetHitProxy).
	AActor* HitActor = nullptr;
	UPrimitiveComponent* HitComponent = nullptr;
	if (HitProxy && HitProxy->IsA(HActor::StaticGetType()))
	{
		const HActor* ActorProxy = static_cast<const HActor*>(HitProxy);
		HitActor = ActorProxy->Actor;
		HitComponent = const_cast<UPrimitiveComponent*>(ActorProxy->PrimComponent.Get());
	}

	// Ctrl toggles, Shift adds without ever removing - the same split
	// UE::Editor::ViewportSelectionUtilities::ClickActor uses. Either one means "do not replace the
	// existing selection".
	const bool bCtrl = IsCtrlPressed();
	const bool bShift = IsShiftPressed();
	const bool bAdditive = bCtrl || bShift;

	const FScopedTransaction Transaction(LOCTEXT("ClickSelect", "Clicking on Object"));

	if (!HitActor)
	{
		// Clicked empty space: clear selection unless an additive modifier is held (matches the
		// level editor). We drive GEditor's actor + component selections directly rather than
		// GEditor->SelectNone(), which would also clear unrelated selection sets (brushes/UI) -
		// same reasoning the Theatre plugin's outliner uses.
		if (!bAdditive)
		{
			if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
			{
				SelectedComponents->DeselectAll(UActorComponent::StaticClass());
			}
			if (USelection* SelectedActors = GEditor->GetSelectedActors())
			{
				SelectedActors->DeselectAll(AActor::StaticClass());
			}
			GEditor->NoteSelectionChange();
		}
		// Display, not Verbose: this branch is the one that silently changes nothing when a modifier
		// is held, so at Verbose a lost click and a deliberately kept selection were indistinguishable
		// in a default log.
		UE_LOG(LogTheatreViewport, Display, TEXT("[click-select] empty click (ctrl=%d shift=%d) -> %s"),
			bCtrl ? 1 : 0, bShift ? 1 : 0, bAdditive ? TEXT("kept selection") : TEXT("cleared selection"));
		return;
	}

	const bool bWasSelected = HitActor->IsSelected();

	// Non-additive click: replace the whole selection. Deselect components first, then actors,
	// so the plugin's viewport->outliner mapping (which reads the selected components) rebuilds
	// cleanly from the fresh selection below.
	if (!bAdditive)
	{
		if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
		{
			SelectedComponents->DeselectAll(UActorComponent::StaticClass());
		}
		if (USelection* SelectedActors = GEditor->GetSelectedActors())
		{
			SelectedActors->DeselectAll(AActor::StaticClass());
		}
	}

	// Ctrl toggles the clicked actor. Shift and a plain click always select it - Shift adds to the
	// selection but never removes from it, so a shift-click on an already-selected prim is a no-op
	// rather than a deselect.
	const bool bSelect = bCtrl ? !bWasSelected : true;

	// SelectActor must precede SelectComponent (a component can only be selected once its owning
	// actor is). We pass bNotify=false on BOTH and fire a SINGLE SelectionChangedEvent at the end
	// via NoteSelectionChange(). This is deliberate: notifying on each call would broadcast an
	// intermediate state (actor selected but its component not yet), and the plugin's outliner
	// handler treats "no selected components" as "clear the USD prim selection" and resets its
	// SelectedPrimPath - which a subsequent outliner tick then turns into a deselect, wiping the
	// selection a frame or two after the click. Batching to one notification lets the plugin see
	// only the final, consistent {actor + component} state, so the selection (and its outline)
	// persists. This mirrors how FLevelEditorViewportClient batches click selection.
	GEditor->SelectActor(HitActor, bSelect, /*bNotify*/ false);

	// Also select the exact primitive component hit. The plugin maps viewport selection back to
	// USD prims via the SELECTED COMPONENTS (OwnerActor->GetSourcePrimPath(Component)), so without
	// this the outliner cannot resolve which prim row to highlight on a viewport click.
	if (HitComponent)
	{
		GEditor->SelectComponent(HitComponent, bSelect, /*bNotify*/ false);
	}

	// Single notification with the final selection state -> USelection::SelectionChangedEvent,
	// which the plugin's STheatreOutliner listens on to highlight the matching tree row (the
	// viewport->outliner half of the sync). The plugin guards the return trip
	// (bUpdatingViewportSelection/bUpdatingPrimSelection), so there is no feedback loop.
	GEditor->NoteSelectionChange();

	UE_LOG(LogTheatreViewport, Display,
		TEXT("[click-select] %s actor '%s' (component '%s', ctrl=%d shift=%d) -> IsSelectedInEditor=%d selectedActorCount=%d"),
		bSelect ? TEXT("selected") : TEXT("deselected"),
		*HitActor->GetName(),
		HitComponent ? *HitComponent->GetName() : TEXT("<none>"),
		bCtrl ? 1 : 0,
		bShift ? 1 : 0,
		HitActor->IsSelected() ? 1 : 0,
		GEditor->GetSelectedActorCount());
}

void FTheatreViewportClient::RequestFocusOnPrim(AActor* InStageActor, const FString& InPrimPath)
{
	PendingFocusStageActor = InStageActor;
	PendingFocusPrimPath = InPrimPath;
	bHasPendingFocus = true;
	FocusPollFrames = 0;
}

namespace
{
	// The world-bounds box of an actor's whole component subtree. USD-generated actors are
	// typically Xform roots that carry no geometry on their OWN components: the meshes hang off
	// DESCENDANT scene components (often on separately-spawned child actors attached under the
	// root). So we must walk the root component's full attachment subtree - which crosses actor
	// boundaries - not just the actor's own components, or the box comes back empty and framing
	// does nothing. This mirrors STheatreViewport::OnFocusViewportToSelection and the prim-focus
	// poll in Tick().
	FBox ComputeActorWorldBounds(AActor* Actor)
	{
		FBox Box(ForceInit);
		if (!Actor)
		{
			return Box;
		}
		if (USceneComponent* Root = Actor->GetRootComponent())
		{
			TArray<USceneComponent*> Components;
			Components.Add(Root);
			Root->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Components);
			for (const USceneComponent* Component : Components)
			{
				if (const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Component))
				{
					Box += Primitive->Bounds.GetBox();
				}
			}
		}
		return Box;
	}
}

namespace
{
	/** See FTheatreViewportClient::SetCameraBodiesVisible. Set Design (the startup mode) shows them. */
	bool GTheatreCameraBodiesVisible = true;
	/** See FTheatreViewportClient::SetHelpersVisible. */
	bool GTheatreHelpersVisible = true;
}

void FTheatreViewportClient::SetCameraBodiesVisible(bool bVisible)
{
	GTheatreCameraBodiesVisible = bVisible;
}

void FTheatreViewportClient::SetHelpersVisible(bool bVisible)
{
	GTheatreHelpersVisible = bVisible;
}

bool FTheatreViewportClient::AreHelpersVisible()
{
	return GTheatreHelpersVisible;
}

void FTheatreViewportClient::Draw(FViewport* InViewport, FCanvas* Canvas)
{
	// Forced at draw time, not stored into EngineShowFlags: FEditorViewportClient::SetGameView swaps whole show-flag
	// sets in and out (EngineShowFlags <-> LastEngineShowFlags), so a value set once is lost on the next Game View
	// toggle - e.g. the Camera Console turning Game View off on exit while the view is still through a camera. Draw
	// also renders the hit proxies, so a hidden body cannot be clicked either.
	// Helpers off also hides the light icons (billboard sprites, which include the lights' direction arrows) and the
	// camera frustums. Each flag is restored only if it was on, so the stored set is untouched.
	const bool bHideCameras = EngineShowFlags.Cameras && (!GTheatreCameraBodiesVisible || !GTheatreHelpersVisible);
	const bool bHideSprites = EngineShowFlags.BillboardSprites && !GTheatreHelpersVisible;
	const bool bHideFrustums = EngineShowFlags.CameraFrustums && !GTheatreHelpersVisible;
	if (!bHideCameras && !bHideSprites && !bHideFrustums)
	{
		FEditorViewportClient::Draw(InViewport, Canvas);
		return;
	}
	if (bHideCameras) { EngineShowFlags.SetCameras(false); }
	if (bHideSprites) { EngineShowFlags.SetBillboardSprites(false); }
	if (bHideFrustums) { EngineShowFlags.SetCameraFrustums(false); }
	FEditorViewportClient::Draw(InViewport, Canvas);
	if (bHideCameras) { EngineShowFlags.SetCameras(true); }
	if (bHideSprites) { EngineShowFlags.SetBillboardSprites(true); }
	if (bHideFrustums) { EngineShowFlags.SetCameraFrustums(true); }
}

void FTheatreViewportClient::SetPilotActor(AActor* InActor)
{
	// A null target means "stop piloting", not "pilot nothing": route to the clean teardown so the
	// post-process override is dropped and the saved view restored, instead of latching a bogus pose.
	if (!InActor)
	{
		ClearPilotActor();
		return;
	}

	// Snapshot the pre-pilot free-cam pose ONCE, on first entry, so exit can restore it. Latched on
	// bHasSavedView: re-targeting to another camera while already piloting must NOT overwrite the
	// original view, or exiting would dump the user at the last camera's pose instead of the start.
	if (!bHasSavedView)
	{
		SavedViewLocation = GetViewLocation();
		SavedViewRotation = GetViewRotation();
		SavedViewFOV = ViewFOV;
		bHasSavedView = true;
	}

	PilotedActor = InActor;

	// Snap immediately so the view jumps to the camera on lock (0 delta = use current pose).
	DriveViewFromPilotedActor(0.0f);

	// Pilot state has settled - notify observers (the PIP controller) so a hotkey-driven pilot
	// change reconciles the inset the same way a selection change does.
	OnPilotActorChanged.Broadcast();
}

void FTheatreViewportClient::ClearPilotActor()
{
	EndPilot();
}

void FTheatreViewportClient::EndPilot()
{
	// bHasSavedView is the pilot-session latch (set in SetPilotActor before any other pilot state,
	// cleared only here). If false, nothing is piloting, so there is nothing to unwind and no state
	// changed - skip the redundant broadcast. Because the latch is set first, this early-out can
	// never short-circuit a real teardown (the stale-actor case in Tick still runs the full unwind).
	if (!bHasSavedView)
	{
		return;
	}

	// Stop routing through the controlling-actor override so the view returns to a plain free-cam with
	// no piloted camera's FOV/DoF/exposure lingering. CalcSceneView gates the camera's PostProcessSettings
	// on THIS flag independent of PilotedActor, so if the actor was destroyed we must still clear it here
	// or the dead camera's post-process sticks to the free-cam forever.
	bUseControllingActorViewInfo = false;

	// Restore the pre-pilot pose captured on entry.
	SetViewLocation(SavedViewLocation);
	SetViewRotation(SavedViewRotation);
	ViewFOV = SavedViewFOV;
	bHasSavedView = false;

	PilotedActor.Reset();

	// Broadcast LAST, after every field has settled, so observers re-mount for the still-selected
	// camera and never hold a stale suppression against a pilot that has ended.
	OnPilotActorChanged.Broadcast();
}

void FTheatreViewportClient::FrameActor(AActor* InActor)
{
	const FBox Box = ComputeActorWorldBounds(InActor);
	if (Box.IsValid && Box.GetSize().SizeSquared() > 1.0f)
	{
		FocusViewportOnBox(Box, /*bInstant*/ true);
	}
}

void FTheatreViewportClient::DriveViewFromPilotedActor(float DeltaSeconds)
{
	AActor* Actor = PilotedActor.Get();
	if (!Actor)
	{
		return;
	}

	// Use the actor's camera component so lens FOV is honoured (a CineCamera's FOV is derived
	// from its filmback + focal length, and GetCameraView bakes that into DesiredView.FOV).
	UCameraComponent* CameraComponent = Actor->FindComponentByClass<UCameraComponent>();
	if (CameraComponent)
	{
		// Per explicit user report ("camera shake has no effect when the target is locked"):
		// UCameraComponent::GetCameraView (CameraComponent.cpp:438-446), when its owner is an
		// ACineCameraActor with Look-At tracking active THIS frame, unconditionally calls
		// SetWorldRotation(LastLookatTrackingRotation) on this exact component -- a native-engine
		// side effect that resets the component's own RELATIVE rotation to identity, silently
		// discarding whatever local rotation offset was on it. Theatre's camera shake
		// (FCameraLiveOperationContext::ApplyCameraShake) sets exactly this relative rotation every
		// tick, entirely independent of Look Lock -- so every frame Look Lock's native tracking
		// fires, this one line erases shake's rotational contribution before it ever reaches
		// DesiredView. (Shake's LOCATION offset is unaffected -- SetWorldRotation only touches
		// rotation.) Snapshotting it here and recomposing it back on top below, in the SAME
		// relative-then-parent order USceneComponent itself uses, restores shake regardless of
		// Look Lock -- and is a no-op whenever this component's own relative rotation is genuinely
		// identity (shake off), so nothing changes for a camera that isn't shaking.
		const FQuat PreGetCameraViewRelativeRotation = CameraComponent->GetRelativeRotation().Quaternion();

		FMinimalViewInfo DesiredView;
		CameraComponent->GetCameraView(DeltaSeconds, DesiredView);

		if (const ACineCameraActor* CineCam = Cast<ACineCameraActor>(Actor))
		{
			if (CineCam->LookatTrackingSettings.LastLookatTrackingRotationFrame == GFrameNumber)
			{
				DesiredView.Rotation = (PreGetCameraViewRelativeRotation * DesiredView.Rotation.Quaternion()).Rotator();
			}
		}

		// Clamp the camera-derived FOV before it feeds the projection. DesiredView.FOV crosses in from
		// external component state (a CineCamera's filmback/focal-length math, or a mis-authored USD
		// camera); a degenerate value (0, negative, ~180) yields a singular/inverted projection matrix.
		const float ClampedFOV = FMath::Clamp(DesiredView.FOV, 1.0f, 170.0f);

		// Location/rotation come from THIS viewport's transform: CalcSceneView derives ViewOrigin from
		// the viewport's view location (EditorViewportClient.cpp:1099,1607) and only copies our value
		// back INTO ControllingActorViewInfo.Location (:1104) - there it is an output, not an input.
		SetViewLocation(DesiredView.Location);
		SetViewRotation(DesiredView.Rotation);
		ViewFOV = ClampedFOV;

		// Route the camera's post-process into the scene view via the engine-native controlling-actor
		// path (CalcSceneView -> OverridePostProcessSettings, EditorViewportClient.cpp:1623-1627). This
		// carries the CINE look: a CineCamera bakes sensor width + focal length + aperture into
		// DesiredView.PostProcessSettings (depth of field), and exposure carries iff the camera authored
		// it (an unauthored camera correctly inherits the scene's auto-exposure).
		bUseControllingActorViewInfo = true;
		ControllingActorViewInfo = DesiredView;

		// Under bUseControllingActorViewInfo the projection FOV is read from ControllingActorViewInfo.FOV
		// (EditorViewportClient.cpp:1087,1536), NOT ViewFOV - so the clamp must land here too, or a
		// degenerate camera FOV would still drive a singular projection.
		ControllingActorViewInfo.FOV = ClampedFOV;

		// bConstrainAspectRatio is left exactly as GetCameraView() set it above (carried through by
		// the ControllingActorViewInfo = DesiredView copy on line 387) - CalcSceneView (:1158) turns a
		// true value into safe-frame letterboxing. v1 used to force this to false here so every piloted
		// camera filled the viewport regardless of its own constraint flag; that blanket override is
		// gone, so a CineCamera's own bConstrainAspectRatio (true by default - see
		// UCineCameraComponent's constructor) now actually letterboxes the piloted view/PIP inset, same
		// as stock Editor camera-pilot behaviour.
	}
	else
	{
		// No camera component (e.g. locking a plain actor): follow its transform directly, and make sure
		// we are NOT still applying a previous camera's post-process override.
		bUseControllingActorViewInfo = false;
		SetViewLocation(Actor->GetActorLocation());
		SetViewRotation(Actor->GetActorRotation());
	}
}

void FTheatreViewportClient::Tick(float DeltaSeconds)
{
	FEditorViewportClient::Tick(DeltaSeconds);

	// Self-healing safeguard for an intermittent mouse-up loss: dragging a gizmo, releasing the
	// mouse, and the write-back not firing until some unrelated window interaction (e.g. moving
	// the window) forces it through. Confirmed via diagnostics that this is NOT a game-thread
	// stall - the release event itself goes missing, somewhere between the OS and Slate's
	// mouse-capture handling. Rather than chase that race further, detect the resulting state
	// mismatch every tick: still marked as dragging while NO mouse button is held means the end
	// event was lost, so finalize now instead of waiting for one that may never arrive.
	//
	// All three buttons must be tested, not just the left: the gizmo's indirect manipulation drags
	// on ctrl+RMB (Y) and ctrl+MMB (Z) as well, and testing only the left button would fire this on
	// the first frame of those drags - closing the transaction and writing the stage every frame.
	if (bIsManipulating && Viewport
		&& !Viewport->KeyState(EKeys::LeftMouseButton)
		&& !Viewport->KeyState(EKeys::RightMouseButton)
		&& !Viewport->KeyState(EKeys::MiddleMouseButton))
	{
		UE_LOG(LogTheatreViewport, Warning,
			TEXT("[gizmo] mouse-up appears to have been missed (no button held while still marked as manipulating) - force-finalizing drag"));
		EndGizmoManipulationAndWriteBack();
	}

	// Gate the gizmo on the selection. EM_AssetDefault's widget helper reports ShouldDrawWidget()
	// unconditionally (it is meant for single-asset editors), so without this the gizmo would hover
	// at the origin with nothing selected.
	{
		TArray<USceneComponent*> Targets;
		GatherTransformTargets(Targets);
		// UEditorTransformGizmoSource::GetVisible() tests ViewportClient->GetShowWidget() before
		// anything else, so the gizmo is invisible without this.
		ShowWidget(Targets.Num() > 0);

		if (FEditorModeTools* ModeToolsPtr = GetModeTools())
		{
			// The gizmo also gates on FEditorModeTools::GetShowWidget(), which ANDs in the active mode's
			// ShouldDrawWidget(). That only inspects selected COMPONENTS via
			// FSelectedEditableComponentIterator - which skips USD-generated components - and otherwise
			// falls back to this cached flag (LegacyEdModeWidgetHelpers.cpp:433-437). Nothing in the engine
			// refreshes the cache from selection events; the only other caller anywhere is FBlueprintEditor,
			// so a host using FAssetEditorModeManager has to maintain it itself. Without this line
			// GetShowWidget() stays false and no gizmo is ever drawn. Targets is exactly the right
			// predicate: GatherTransformTargets yields the scene components the gizmo would manipulate.
			ModeToolsPtr->SetSelectionHasSceneComponent(Targets.Num() > 0);

			// The ctor's SetWidgetMode(WM_Translate) is reset to WM_None when the default mode (re)activates
			// after construction; re-assert whenever there is something to manipulate but no mode. The W/E/R
			// chips still override freely.
			if (Targets.Num() > 0 && ModeToolsPtr->GetWidgetMode() == UE::Widget::WM_None)
			{
				ModeToolsPtr->SetWidgetMode(UE::Widget::WM_Translate);
			}
		}
	}

	// Pilot follow: keep the view glued to the piloted camera. If the camera died, run the full pilot
	// teardown (restore view + drop the post-process override + broadcast) rather than only resetting
	// the pointer, so a destroyed camera never strands the view or leaves its DoF stuck on the free-cam.
	if (PilotedActor.IsValid())
	{
		DriveViewFromPilotedActor(DeltaSeconds);
	}
	else if (bHasSavedView)
	{
		// Latch says a pilot is active but the actor is gone (destroyed, e.g. a USD stage recompose):
		// unwind exactly as a manual exit would.
		EndPilot();
	}

	if (!bHasPendingFocus)
	{
		return;
	}

	// Give up after ~10s at 60fps so a missing/failed prim never wedges the poll.
	if (++FocusPollFrames > 600)
	{
		bHasPendingFocus = false;
		return;
	}

	AActor* StageActor = PendingFocusStageActor.Get();
	if (!StageActor)
	{
		return;
	}

	// The stage generates a subtree of USceneComponents under the stage actor; the
	// prim path maps to the root component of that subtree.
	USceneComponent* RootComp = GetGeneratedComponentByReflection(StageActor, PendingFocusPrimPath);
	if (!RootComp)
	{
		// Not composed yet - keep polling.
		return;
	}

	// Union the world-space bounds of the prim's whole component subtree (the Xform
	// root itself usually has no geometry; the meshes are in descendant components).
	FBox FocusBox(ForceInit);
	TArray<USceneComponent*> Components;
	Components.Add(RootComp);
	RootComp->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Components);
	for (USceneComponent* Component : Components)
	{
		if (const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Component))
		{
			FocusBox += Primitive->Bounds.GetBox();
		}
	}

	// Wait until real geometry bounds exist before framing (mesh streaming may lag a
	// frame or two behind component creation).
	if (FocusBox.IsValid && FocusBox.GetSize().SizeSquared() > 1.0f)
	{
		FocusViewportOnBox(FocusBox, /*bInstant*/ true);
		bHasPendingFocus = false;
	}
}

void FTheatreViewportClient::GatherTransformTargets(TArray<USceneComponent*>& OutTargets) const
{
	OutTargets.Reset();
	if (!GEditor)
	{
		return;
	}

	// Prefer whole prims: move the root component of each selected actor. In the per-prim-actor
	// topology one actor == one USD prim, so moving the root moves the prim (and its descendant
	// meshes) together, which is the intuitive "move the selected prim".
	if (USelection* SelectedActors = GEditor->GetSelectedActors())
	{
		TArray<AActor*> Actors;
		SelectedActors->GetSelectedObjects<AActor>(Actors);
		for (AActor* Actor : Actors)
		{
			if (Actor)
			{
				if (USceneComponent* Root = Actor->GetRootComponent())
				{
					OutTargets.AddUnique(Root);
				}
			}
		}
	}

	if (OutTargets.Num() > 0)
	{
		return;
	}

	if (OutTargets.Num() == 0)
	{
		// Fallback: nothing but bare components selected (e.g. a component-only pick) - move those.
		if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
		{
			TArray<UActorComponent*> Comps;
			SelectedComponents->GetSelectedObjects<UActorComponent>(Comps);
			for (UActorComponent* Comp : Comps)
			{
				if (USceneComponent* Scene = Cast<USceneComponent>(Comp))
				{
					OutTargets.AddUnique(Scene);
				}
			}
		}
	}

	// Drop any target that is an attachment-descendant of another target: moving an ancestor
	// already carries its descendants along, so moving both would double-transform the child and
	// tear the hierarchy apart (this happens when a prim and its child prim are both selected).
	// This mirrors FLevelEditorViewportClient::GetElementsToManipulate's de-duplication.
	const TArray<USceneComponent*> AllTargets = OutTargets;
	OutTargets.RemoveAll([&AllTargets](USceneComponent* Candidate)
	{
		for (USceneComponent* Ancestor = Candidate ? Candidate->GetAttachParent() : nullptr; Ancestor; Ancestor = Ancestor->GetAttachParent())
		{
			if (AllTargets.Contains(Ancestor))
			{
				return true;
			}
		}
		return false;
	});
}

FVector FTheatreViewportClient::GetWidgetLocation() const
{
	// Place the gizmo on the selection (centroid of the target components' world locations),
	// not the mode manager's PivotLocation - which is never updated in this shell because the
	// per-object SelectObjectEvent that would move it is suppressed (SelectActor is called with
	// bNotify=false and only a single aggregate NoteSelectionChange is fired). The widget
	// renderer dispatches through this virtual for both drawing and hit-testing, so overriding
	// it is enough to draw the gizmo on the prim.
	TArray<USceneComponent*> Targets;
	GatherTransformTargets(Targets);
	if (Targets.Num() > 0)
	{
		FVector Sum = FVector::ZeroVector;
		for (const USceneComponent* Comp : Targets)
		{
			Sum += Comp->GetComponentLocation();
		}
		return Sum / static_cast<double>(Targets.Num());
	}

	return FEditorViewportClient::GetWidgetLocation();
}

FMatrix FTheatreViewportClient::GetWidgetCoordSystem() const
{
	// GetWidgetCoordSystemSpace() is the EFFECTIVE space (Local while scaling, whatever was chosen), which is
	// what the drawn axes must follow: InputWidgetDelta always applies scale along the component's own axes.
	if (GetWidgetCoordSystemSpace() != COORD_Local)
	{
		return FEditorViewportClient::GetWidgetCoordSystem();
	}

	TArray<USceneComponent*> Targets;
	GatherTransformTargets(Targets);
	if (Targets.Num() > 0 && Targets.Last())
	{
		// Rotation only: the gizmo's frame is orthonormal; the component's scale is not part of it.
		return FQuatRotationMatrix(Targets.Last()->GetComponentQuat());
	}
	return FMatrix::Identity;
}

void FTheatreViewportClient::SetWidgetCoordSystemSpace(ECoordSystem NewCoordSystem)
{
	FEditorViewportClient::SetWidgetCoordSystemSpace(NewCoordSystem == COORD_Local ? COORD_Local : COORD_World);
}

ECoordSystem FTheatreViewportClient::GetChosenCoordSpace() const
{
	// Raw value: FEditorModeTools::GetCoordSystem() without it reports Local in Scale mode.
	const FEditorModeTools* MT = GetModeTools();
	return (MT && MT->GetCoordSystem(/*bGetRawValue*/ true) == COORD_Local) ? COORD_Local : COORD_World;
}

void FTheatreViewportClient::BeginGizmoManipulation()
{
	if (!GEditor || bIsManipulating)
	{
		return;
	}
	GEditor->BeginTransaction(LOCTEXT("TheatreGizmoTransform", "Transform Prim"));
	bIsManipulating = true;
	bDragChangedLocation = false;
	bDragChangedRotation = false;
	bDragChangedScale = false;
	DraggedComponents.Reset();
	UE_LOG(LogTheatreViewport, Verbose, TEXT("[gizmo] manipulation started (widgetMode=%d)"), (int32)GetWidgetMode());
}

bool FTheatreViewportClient::BeginTransform(const FGizmoState& InState)
{
	TArray<USceneComponent*> Targets;
	GatherTransformTargets(Targets);
	if (Targets.Num() == 0)
	{
		return false;
	}

	BeginGizmoManipulation();
	return true;
}

bool FTheatreViewportClient::EndTransform(const FGizmoState& InState)
{
	if (!bIsManipulating)
	{
		return false;
	}

	EndGizmoManipulationAndWriteBack();
	return true;
}

bool FTheatreViewportClient::OnTransformCanceled(const FGizmoState& InState)
{
	// The gizmo's own transaction is rolled back by UEditorGizmoStateTarget::CancelUpdate; ours still
	// has to be closed. Write-back is harmless here - the components are back at their start values,
	// so the stage is told what it already had.
	return EndTransform(InState);
}

bool FTheatreViewportClient::InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale)
{
	// Give the active editor mode first crack (matches the level editor). The default mode does
	// not move actors, so this returns false and we apply the delta ourselves below.
	if (FEditorViewportClient::InputWidgetDelta(InViewport, CurrentAxis, Drag, Rot, Scale))
	{
		return true;
	}

	if (CurrentAxis == EAxisList::None || !GEditor)
	{
		return false;
	}

	TArray<USceneComponent*> Targets;
	GatherTransformTargets(Targets);
	if (Targets.Num() == 0)
	{
		return false;
	}

	const bool bTranslate = !Drag.IsNearlyZero();
	const bool bRotate = !Rot.IsNearlyZero();
	const bool bScale = !Scale.IsNearlyZero();
	if (!bTranslate && !bRotate && !bScale)
	{
		// Axis grabbed but no movement this frame - still "handled" so the camera stays put.
		return true;
	}

	// BeginTransform normally opens the transaction before the first delta arrives. Reaching here
	// with a live axis, a target and a non-zero delta is itself proof of a real drag, so open it
	// lazily if that did not happen (idempotent - guarded on !bIsManipulating).
	if (!bIsManipulating)
	{
		BeginGizmoManipulation();
	}

	// Rotate/scale happen about the gizmo pivot (the selection centroid) in world space.
	// This holds in Local gizmo space too: the ITF gizmo hands over Drag already rotated into world
	// (UEditorTRSGizmo: Delta = CurrentRotation * Delta) and Rot as a world-frame delta pre-multiplied
	// onto the current rotation (UEditorTransformGizmo::ApplyRotateDelta), so only Scale is per-axis -
	// and it is added to the component's own scale, i.e. along its local axes, in either space.
	const FVector Pivot = GetWidgetLocation();
	const FQuat DeltaRotation = Rot.Quaternion();

	for (USceneComponent* Comp : Targets)
	{
		if (!Comp)
		{
			continue;
		}

		Comp->Modify();

		const FVector OldLocation = Comp->GetComponentLocation();
		const FQuat OldRotation = Comp->GetComponentQuat();

		FVector NewLocation = OldLocation + Drag;
		if (bRotate)
		{
			// Orbit the component about the shared pivot so multi-select rotates as a group.
			NewLocation = Pivot + DeltaRotation.RotateVector(NewLocation - Pivot);
		}
		const FQuat NewRotation = bRotate ? (DeltaRotation * OldRotation) : OldRotation;

		Comp->SetWorldLocationAndRotation(NewLocation, NewRotation);

		if (bScale)
		{
			Comp->SetWorldScale3D(Comp->GetComponentScale() + Scale);
		}

		DraggedComponents.AddUnique(Comp);
	}

	bDragChangedLocation |= bTranslate || bRotate; // rotation about a pivot also moves location
	bDragChangedRotation |= bRotate;
	bDragChangedScale |= bScale;

	UE_LOG(LogTheatreViewport, Verbose,
		TEXT("[gizmo] InputWidgetDelta axis=%d drag=%s rot=%s scale=%s -> moved %d component(s)"),
		(int32)CurrentAxis, *Drag.ToString(), *Rot.ToString(), *Scale.ToString(), Targets.Num());

	return true;
}

void FTheatreViewportClient::EndGizmoManipulationAndWriteBack()
{
	if (!bIsManipulating)
	{
		return;
	}

	{
		// USD write-back: broadcast a transform property change for each moved component. The
		// stage actor (AUsdStageActor::OnObjectPropertyChanged, bound to
		// FCoreUObjectDelegates::OnObjectPropertyChanged) writes the new transform back to the
		// prim when it sees a RelativeLocation/RelativeRotation/RelativeScale3D change on a
		// component it generated. We do this once here (on drag end) rather than per frame to
		// avoid re-authoring the stage on every mouse delta.
		auto BroadcastChange = [](USceneComponent* Comp, FName PropertyName)
		{
			if (FProperty* Property = FindFProperty<FProperty>(USceneComponent::StaticClass(), PropertyName))
			{
				FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
				Comp->PostEditChangeProperty(Event);
				FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Comp, Event);
			}
		};

		int32 NumWritten = 0;
		for (const TWeakObjectPtr<USceneComponent>& WeakComp : DraggedComponents)
		{
			if (USceneComponent* Comp = WeakComp.Get())
			{
				if (bDragChangedLocation)
				{
					BroadcastChange(Comp, USceneComponent::GetRelativeLocationPropertyName());
				}
				if (bDragChangedRotation)
				{
					BroadcastChange(Comp, USceneComponent::GetRelativeRotationPropertyName());
				}
				if (bDragChangedScale)
				{
					BroadcastChange(Comp, USceneComponent::GetRelativeScale3DPropertyName());
				}
				++NumWritten;
			}
		}

		GEditor->EndTransaction();

		UE_LOG(LogTheatreViewport, Display,
			TEXT("[gizmo] drag stopped -> applied to %d component(s); USD write-back broadcast (loc=%d rot=%d scale=%d)"),
			NumWritten, bDragChangedLocation ? 1 : 0, bDragChangedRotation ? 1 : 0, bDragChangedScale ? 1 : 0);

		bIsManipulating = false;
		bDragChangedLocation = false;
		bDragChangedRotation = false;
		bDragChangedScale = false;
		DraggedComponents.Reset();
	}
}

FLinearColor FTheatreViewportClient::GetBackgroundColor() const
{
	// As FLevelEditorViewportClient::GetBackgroundColor.
	if (GEditor)
	{
		return IsPerspective() ? GEditor->C_WireBackground : GEditor->C_OrthoBackground;
	}
	return FLinearColor::Black;
}

UWorld* FTheatreViewportClient::GetWorld() const
{
	// Bind explicitly to the editor world context rather than relying on GWorld,
	// which can be transiently swapped (e.g. during PIE). This guarantees we always
	// render the EWorldType::Editor world.
	if (GEditor)
	{
		if (UWorld* EditorWorld = GEditor->GetEditorWorldContext().World())
		{
			return EditorWorld;
		}
	}

	return FEditorViewportClient::GetWorld();
}

#undef LOCTEXT_NAMESPACE
