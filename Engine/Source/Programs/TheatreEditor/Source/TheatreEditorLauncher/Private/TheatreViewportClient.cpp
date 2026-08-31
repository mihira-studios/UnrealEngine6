// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreViewportClient.h"

#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorModeManager.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "HitProxies.h"
#include "SEditorViewport.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "Tools/DefaultEdMode.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "SceneView.h"
#include "UnrealWidget.h"
#include "UnrealWidgetFwd.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreViewport, Log, All);

#define LOCTEXT_NAMESPACE "TheatreViewportClient"

namespace
{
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
	// InModeTools == nullptr -> the base ctor allocates an FAssetEditorModeManager.
	// InPreviewScene == nullptr -> GetWorld() resolves to the editor world (see header).
	: FEditorViewportClient(/*InModeTools*/ nullptr, /*InPreviewScene*/ nullptr, InEditorViewportWidget)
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
	// mode (EM_Default) draws its widget through FLevelEditorSelectModeWidgetHelper, whose
	// ShouldDrawWidget() returns GCurrentLevelEditingViewportClient->GetElementsToManipulate()
	// > 0. We never create a level-editor viewport, so that global is null -> ShouldDrawWidget
	// is false -> ModeTools->GetShowWidget() is false -> the widget (and its HWidgetAxis hit
	// proxies) never draws -> a drag never latches a widget axis and falls through to the
	// camera. EM_AssetDefault (the mode asset editors use to show gizmos without a level
	// editor) draws through FAssetEdModeWidgetHelper, whose ShouldDrawWidget() is unconditional
	// and needs no level-editor client. Switch the default mode to it; the mode manager
	// auto-activates the default mode on its first Tick. Default to the translate gizmo so a
	// freshly selected prim shows a widget without the user first pressing W.
	if (FEditorModeTools* MT = GetModeTools())
	{
		MT->SetDefaultMode(FAssetEdModes::EM_AssetDefault);
		MT->SetWidgetMode(UE::Widget::WM_Translate);
		UE_LOG(LogTheatreViewport, Display,
			TEXT("[gizmo] default mode set to EM_AssetDefault, widget mode = Translate (was EM_Default/FLevelEditorSelectModeWidgetHelper -> no widget without a level-editor client)"));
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

	// A click that landed on the transform gizmo, not on geometry: find out what is UNDERNEATH the
	// gizmo and process the click against that instead. Ported from
	// FLevelEditorViewportClient::ProcessClick (LevelEditorViewport.cpp) - without it, ctrl+click
	// multi-select cannot work at all. Ctrl+LMB arms a widget axis by design
	// (FMouseDeltaTracker::DetermineCurrentAxis: "Ctrl + LEFT/RIGHT mouse button acts the same as
	// dragging the most appropriate widget handle"), and HWidgetAxis is registered at HPP_UI - the
	// highest hit-proxy priority - so with ctrl held the gizmo wins the hit test over the actor the
	// user is pointing at. The click then resolved to no actor and the branch below kept the
	// selection unchanged, which is exactly the reported "ctrl+click does nothing".
	//
	// Re-rendering the hit-proxy pass with ModeWidgets off is the engine's own remedy. The show flag
	// must be cleared on BOTH this client and the view family (the family's copy is what the pass
	// actually reads), and the widget's dragging state must be cleared too or it re-emits its proxy.
	// Both hit-proxy invalidations are required: the first discards the map containing the gizmo, the
	// second discards the gizmo-less map so any later hit test sees the normal scene again.
	//
	// The recursion terminates on the IsA check below: the re-read cannot be a widget axis, because
	// the pass that produced it had widgets disabled.
	if (Viewport && HitProxy && HitProxy->IsA(HWidgetAxis::StaticGetType()))
	{
		const bool bClientModeWidgets = EngineShowFlags.ModeWidgets;
		FSceneViewFamily* ViewFamily = const_cast<FSceneViewFamily*>(View.Family);
		const bool bFamilyModeWidgets = ViewFamily->EngineShowFlags.ModeWidgets;
		const bool bWasWidgetDragging = Widget && Widget->IsDragging();

		EngineShowFlags.SetModeWidgets(false);
		ViewFamily->EngineShowFlags.SetModeWidgets(false);
		if (Widget)
		{
			Widget->SetDragging(false);
		}

		Viewport->InvalidateHitProxy();
		HHitProxy* ProxyUnderGizmo = Viewport->GetHitProxy(HitX, HitY);

		const bool bRecurse = ProxyUnderGizmo && !ProxyUnderGizmo->IsA(HWidgetAxis::StaticGetType());
		if (bRecurse)
		{
			ProcessClick(View, ProxyUnderGizmo, Key, Event, HitX, HitY);
		}

		EngineShowFlags.SetModeWidgets(bClientModeWidgets);
		ViewFamily->EngineShowFlags.SetModeWidgets(bFamilyModeWidgets);
		if (Widget)
		{
			Widget->SetDragging(bWasWidgetDragging);
		}
		Viewport->InvalidateHitProxy();

		UE_LOG(LogTheatreViewport, Display,
			TEXT("[click-select] gizmo hit -> re-read without widgets: %s"),
			bRecurse ? TEXT("processed the proxy underneath") : TEXT("nothing underneath"));
		return;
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
		FMinimalViewInfo DesiredView;
		CameraComponent->GetCameraView(DeltaSeconds, DesiredView);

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
	// stall - the tracking-stop event itself is what goes missing, somewhere between the OS and
	// Slate's mouse-capture handling. Rather than chase that race further, detect the resulting
	// state mismatch directly every tick: if we still think a drag is in progress but the left
	// mouse button is not actually held anymore, the stop event was lost - finalize immediately
	// instead of waiting for an event that may never arrive.
	if (bIsManipulating && Viewport && !Viewport->KeyState(EKeys::LeftMouseButton))
	{
		UE_LOG(LogTheatreViewport, Warning,
			TEXT("[gizmo] mouse-up appears to have been missed (button no longer held while still marked as manipulating) - force-finalizing drag"));
		EndGizmoManipulationAndWriteBack();
	}

	// Gate the transform gizmo on the selection. EM_AssetDefault's widget helper reports
	// ShouldDrawWidget() unconditionally (it is meant for single-asset editors), so without
	// this the gizmo would hover at the origin with nothing selected. ShowWidget() drives the
	// client-side bShowWidget that gates both the visible draw and the hit-proxy pass, so this
	// also stops empty-space drags from grabbing a phantom gizmo.
	{
		TArray<USceneComponent*> Targets;
		GatherTransformTargets(Targets);
		ShowWidget(Targets.Num() > 0);

		// Mirror the editor selection into the mode manager's own selection sets, and keep a
		// widget mode asserted. Two facts make both mandatory (correcting the earlier comment
		// that EM_AssetDefault "reports ShouldDrawWidget() unconditionally" — it does not):
		//  1. EM_AssetDefault's FLegacyEdModeWidgetHelper::ShouldDrawWidget reads the MODE
		//     MANAGER's GetSelectedActors()/GetSelectedComponents() (LegacyEdModeWidgetHelpers
		//     .cpp:410-446). Our FAssetEditorModeManager owns private standalone USelections
		//     (AssetEditorModeManager.cpp:16-21) that nothing else populates — real asset
		//     editors feed them; this shell must do the same or GetShowWidget() stays false.
		//  2. The ctor's SetWidgetMode(WM_Translate) is reset to WM_None when the default
		//     mode (re)activates after construction; re-assert whenever there is something
		//     to manipulate but no mode. The W/E/R chips still override freely.
		if (FEditorModeTools* MirrorMT = GetModeTools())
		{
			USelection* MirrorActors = MirrorMT->GetSelectedActors();
			USelection* MirrorComps = MirrorMT->GetSelectedComponents();
			USelection* EdActors = GEditor ? GEditor->GetSelectedActors() : nullptr;
			USelection* EdComps = GEditor ? GEditor->GetSelectedComponents() : nullptr;
			if (MirrorActors && MirrorComps && EdActors && EdComps && MirrorActors != EdActors)
			{
				auto SelectionSig = [](USelection* Sel) -> uint64
				{
					uint64 Sig = static_cast<uint64>(Sel->Num()) << 32;
					for (int32 Index = 0; Index < Sel->Num(); ++Index)
					{
						Sig += GetTypeHash(Sel->GetSelectedObject(Index));
					}
					return Sig;
				};
				if (SelectionSig(EdActors) != SelectionSig(MirrorActors)
					|| SelectionSig(EdComps) != SelectionSig(MirrorComps))
				{
					// Batched + bNotify=false: the mirror must not rebroadcast selection
					// events (the plugin's outliner listens to the static USelection events
					// and would see a phantom change).
					MirrorActors->BeginBatchSelectOperation();
					MirrorComps->BeginBatchSelectOperation();
					MirrorActors->DeselectAll();
					MirrorComps->DeselectAll();
					for (int32 Index = 0; Index < EdActors->Num(); ++Index)
					{
						if (UObject* Obj = EdActors->GetSelectedObject(Index))
						{
							MirrorActors->Select(Obj);
						}
					}
					for (int32 Index = 0; Index < EdComps->Num(); ++Index)
					{
						if (UObject* Obj = EdComps->GetSelectedObject(Index))
						{
							MirrorComps->Select(Obj);
						}
					}
					MirrorComps->EndBatchSelectOperation(/*bNotify*/ false);
					MirrorActors->EndBatchSelectOperation(/*bNotify*/ false);
				}

				// The widget helper's actor-only branch reads a CACHED flag
				// (FEditorModeTools::SelectionHasSceneComponent, LegacyEdModeWidgetHelpers
				// .cpp:436) that is normally refreshed by selection EVENTS — which the batch
				// above deliberately suppresses. Set the cache directly from the authoritative
				// editor selection instead: without this, native actors (sky, fog, plain
				// StaticMeshActors — anything selected as an actor with no component
				// selection) never draw a gizmo.
				bool bHasSceneComponent = false;
				for (int32 Index = 0; Index < EdComps->Num() && !bHasSceneComponent; ++Index)
				{
					bHasSceneComponent = Cast<USceneComponent>(EdComps->GetSelectedObject(Index)) != nullptr;
				}
				for (int32 Index = 0; Index < EdActors->Num() && !bHasSceneComponent; ++Index)
				{
					const AActor* Actor = Cast<AActor>(EdActors->GetSelectedObject(Index));
					bHasSceneComponent = Actor && Actor->GetRootComponent();
				}
				MirrorMT->SetSelectionHasSceneComponent(bHasSceneComponent);
			}

			if (Targets.Num() > 0 && MirrorMT->GetWidgetMode() == UE::Widget::WM_None)
			{
				MirrorMT->SetWidgetMode(UE::Widget::WM_Translate);
			}
		}

		// TEMP [gizmo-diag] — REMOVE after the missing-gizmo hunt. Logs the full widget
		// draw-gate state whenever any component of it changes, so the log pinpoints which
		// condition is false at selection time.
		{
			FEditorModeTools* MT = GetModeTools();
			const bool bModeToolsShow = MT ? MT->GetShowWidget() : false;
			const bool bAssetDefaultActive = MT && MT->IsModeActive(FAssetEdModes::EM_AssetDefault);
			const int32 SelActors = GEditor ? GEditor->GetSelectedActorCount() : -1;
			const int32 SelComps = GEditor ? GEditor->GetSelectedComponentCount() : -1;
			static FString LastGizmoDiag;
			const FString Diag = FString::Printf(
				TEXT("targets=%d clientShowWidget=%d modeToolsShowWidget=%d assetDefaultActive=%d clientWidgetMode=%d modeToolsWidgetMode=%d selActors=%d selComps=%d"),
				Targets.Num(),
				bShowWidget ? 1 : 0,
				bModeToolsShow ? 1 : 0,
				bAssetDefaultActive ? 1 : 0,
				static_cast<int32>(GetWidgetMode()),
				MT ? static_cast<int32>(MT->GetWidgetMode()) : -1,
				SelActors, SelComps);
			if (!Diag.Equals(LastGizmoDiag))
			{
				LastGizmoDiag = Diag;
				UE_LOG(LogTheatreViewport, Display, TEXT("[gizmo-diag] %s"), *Diag);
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

void FTheatreViewportClient::TrackingStarted(const FInputEventState& InInputState, bool bIsDraggingWidget, bool bNudge)
{
	if (bIsDraggingWidget && GetWidgetMode() != UE::Widget::WM_None && !bIsManipulating)
	{
		TArray<USceneComponent*> Targets;
		GatherTransformTargets(Targets);
		if (Targets.Num() > 0)
		{
			BeginGizmoManipulation();
		}
	}

	FEditorViewportClient::TrackingStarted(InInputState, bIsDraggingWidget, bNudge);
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

	// Lazily open the transaction / reset per-drag state here rather than relying solely on
	// TrackingStarted's bIsDraggingWidget flag: that flag has proven unreliable (confirmed false
	// across repeated real widget-axis drags via [theatre-diag] logging), so BeginGizmoManipulation
	// was frequently never called and the drag-end USD write-back never armed. Reaching this point -
	// CurrentAxis != None, a valid target, and a non-zero delta - is itself a reliable signal that
	// this IS a real widget-axis drag (ordinary camera drags never get this far), so it is safe to
	// begin manipulation here. BeginGizmoManipulation() is idempotent (guarded on !bIsManipulating),
	// so this is harmless if TrackingStarted's gate also happened to fire correctly.
	if (!bIsManipulating)
	{
		BeginGizmoManipulation();
	}

	// Rotate/scale happen about the gizmo pivot (the selection centroid) in world space.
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

void FTheatreViewportClient::TrackingStopped()
{
	EndGizmoManipulationAndWriteBack();
	FEditorViewportClient::TrackingStopped();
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
