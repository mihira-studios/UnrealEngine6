// Copyright Mihira Visual Labs Pvt Ltd

#include "TheatreWaypointEditorSubsystem.h"

#include "Editor.h"
#include "Selection.h"
#include "ITheatreViewportService.h"
#include "TheatreWaypointGhost.h"
#include "TheatreWaypointHandle.h"
#include "TheatreWaypointLog.h"
#include "Animation/TheatreWaypointCurve.h"
#include "TheatreWaypointPathComponent.h"
#include "Input/TheatreInputSubsystem.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreWaypointTake.h"
#include "Widgets/STheatreWaypointPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"

#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "LevelEditor.h"
#include "SLevelViewport.h"
#include "SceneView.h"
#include "Slate/SceneViewport.h"
#include "Editor/ObjectPositioning.h"
#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"

namespace
{
	/** Gutter between the card and the window edge it hugs. */
	constexpr float PanelSidePadding = 12.f;

	/** How close, as an angle from the camera, a click must pass to the path to land on it - about
	 *  a dozen pixels at a typical field of view, at any distance. */
	const float PathPickAngle = FMath::DegreesToRadians(0.6f);

	/** A path click this close to a waypoint is a click on that waypoint - the handle's radius. */
	constexpr float PathPickEndClearanceCm = 15.f;
}

/**
 * Consumes viewport clicks while placement is armed and turns each into a waypoint.
 *
 * Registered with UTheatreInputSubsystem rather than pushed onto the camera console's context
 * stack: that stack is built per selected CAMERA, and waypoints are placed for any xform prim. It
 * unregisters the moment placement is disarmed, so selection and gizmo input are untouched at
 * every other time.
 */
class FTheatreWaypointPlacementInput : public IInputProcessor
{
public:
	explicit FTheatreWaypointPlacementInput(UTheatreWaypointEditorSubsystem* InEditor)
		: Editor(InEditor)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
	virtual const TCHAR* GetDebugName() const override { return TEXT("FTheatreWaypointPlacementInput"); }

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		UTheatreWaypointEditorSubsystem* WaypointEditor = Editor.Get();
		if (!WaypointEditor || !WaypointEditor->IsPlacementArmed())
		{
			return false;
		}
		if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return false;
		}

		// Checked before deprojection, not after: a click on the waypoint panel or the transport
		// controls is still geometrically over the viewport and would deproject perfectly well.
		if (!IsCursorOverViewport(MouseEvent.GetScreenSpacePosition()))
		{
			return false;
		}

		FVector WorldLocation, RayOrigin, RayDirection;
		if (!ResolveWorldLocation(MouseEvent.GetScreenSpacePosition(), WorldLocation, RayOrigin, RayDirection))
		{
			return false;
		}

		WaypointEditor->PlaceWaypointFromClick(WorldLocation, RayOrigin, RayDirection);
		return true;
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		UTheatreWaypointEditorSubsystem* WaypointEditor = Editor.Get();
		if (!WaypointEditor || !WaypointEditor->IsPlacementArmed())
		{
			return false;
		}

		if (InKeyEvent.GetKey() == EKeys::Escape)
		{
			WaypointEditor->SetPlacementArmed(false);
			return true;
		}

		return false;
	}

private:
	/**
	 * Whether the cursor is over the 3D view itself rather than any UI on top of it.
	 *
	 * This runs as a PRE-processor, ahead of Slate's own routing, so a consumed click never reaches
	 * the widget under it. In the standalone shell every panel and chip is mounted INSIDE the
	 * viewport widget, so "over the viewport" is true for the panel and the transport controls too -
	 * geometry alone cannot tell them apart. The widget actually hit can.
	 */
	static bool IsCursorOverViewport(const FVector2D& ScreenPosition)
	{
		FSlateApplication& SlateApp = FSlateApplication::Get();

		const FWidgetPath WidgetPath = SlateApp.LocateWindowUnderMouse(
			ScreenPosition, SlateApp.GetInteractiveTopLevelWindows());
		if (!WidgetPath.IsValid() || WidgetPath.Widgets.Num() == 0)
		{
			return false;
		}

		// The deepest hit-test-visible widget is the 3D view only when nothing is layered over it;
		// a button, a panel surface or a chip would be the leaf instead.
		static const FName ViewportWidgetType(TEXT("SViewport"));
		return WidgetPath.Widgets.Last().Widget->GetType() == ViewportWidgetType;
	}

	/** Deproject a screen position onto the scene, along with the view ray through it. False when
	 *  the point is not over a viewport. */
	static bool ResolveWorldLocation(const FVector2D& ScreenPosition, FVector& OutLocation,
		FVector& OutRayOrigin, FVector& OutRayDirection)
	{
		// Standalone shell: the launcher owns the viewport and exposes deprojection over the bus.
		// The deprojected point always lies on the view ray (a default distance along it when the
		// trace hits nothing), so the ray runs from the view location through it.
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			FRotator ViewRotation;
			if (!ViewportService->GetDropWorldLocation(ScreenPosition, OutLocation)
				|| !ViewportService->GetViewTransform(OutRayOrigin, ViewRotation))
			{
				return false;
			}

			OutRayDirection = (OutLocation - OutRayOrigin).GetSafeNormal();
			return true;
		}

		// Stock editor: no bus, so go through the level viewport directly.
		// GetFirstActiveLevelViewport returns null in the shell, which is why this is the fallback.
		FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		TSharedPtr<SLevelViewport> LevelViewport = LevelEditorModule
			? LevelEditorModule->GetFirstActiveLevelViewport()
			: nullptr;
		if (!LevelViewport.IsValid())
		{
			return false;
		}

		FIntPoint ViewportOrigin, ViewportSize;
		LevelViewport->GetLevelViewportClient().GetViewportDimensions(ViewportOrigin, ViewportSize);

		const FGeometry& Geometry = LevelViewport->GetCachedGeometry();
		FIntPoint LocalMousePos = FVector2f(
			Geometry.AbsoluteToLocal(ScreenPosition) * Geometry.Scale).IntPoint();
		LocalMousePos -= ViewportOrigin;

		FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
			LevelViewport->GetActiveViewport(),
			LevelViewport->GetViewportClient()->GetScene(),
			LevelViewport->GetViewportClient()->EngineShowFlags)
			.SetRealtimeUpdate(LevelViewport->GetViewportClient()->IsRealtime()));

		FSceneView* View = LevelViewport->GetViewportClient()->CalcSceneView(&ViewFamily);
		if (!View)
		{
			return false;
		}

		const FViewportCursorLocation Cursor(View, LevelViewport->GetViewportClient().Get(),
			LocalMousePos.X, LocalMousePos.Y);

		const UE::Positioning::FObjectPositioningTraceResult TraceResult =
			UE::Positioning::TraceWorldForPositionWithDefault(Cursor, *View, nullptr);

		OutLocation = TraceResult.Location;
		OutRayOrigin = Cursor.GetOrigin();
		OutRayDirection = Cursor.GetDirection();
		return true;
	}

	TWeakObjectPtr<UTheatreWaypointEditorSubsystem> Editor;
};

// Both defaulted here rather than in the header: FTheatreWaypointPlacementInput is only complete
// at this point, and the TSharedPtr member's destructor needs it.
UTheatreWaypointEditorSubsystem::UTheatreWaypointEditorSubsystem() = default;
UTheatreWaypointEditorSubsystem::~UTheatreWaypointEditorSubsystem() = default;

void UTheatreWaypointEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Subsystem creation order is not guaranteed, and this subscribes to the timeline during its own
	// Initialize - declare the dependency rather than relying on the timeline already existing.
	Collection.InitializeDependency<UTheatreTimeline>();

	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		SelectionChangedHandle = Timeline->OnSectionSelectionChanged.AddUObject(
			this, &UTheatreWaypointEditorSubsystem::HandleSectionSelectionChanged);
	}

	// Loading a different shot leaves this pointed at a take belonging to the one just left.
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		ShotLoadedHandle = Timeline->OnShotLoaded.AddUObject(
			this, &UTheatreWaypointEditorSubsystem::HandleShotLoaded);
		// Exiting to scene view / set design never fires OnShotLoaded, so handles would outlive the shot.
		ShotUnloadedHandle = Timeline->OnShotUnloaded.AddUObject(
			this, &UTheatreWaypointEditorSubsystem::HandleShotUnloaded);
	}

	ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(
		this, &UTheatreWaypointEditorSubsystem::HandleObjectPropertyChanged);

	// Host-agnostic selection bus - fires in the stock editor and the standalone shell alike,
	// unlike FLevelEditorModule::OnActorSelectionChanged.
	EditorSelectionChangedHandle = USelection::SelectionChangedEvent.AddUObject(
		this, &UTheatreWaypointEditorSubsystem::HandleEditorSelectionChanged);
}

void UTheatreWaypointEditorSubsystem::HandleEditorSelectionChanged(UObject* SelectionObject)
{
	if (Handles.Num() == 0)
	{
		DestroyGhost();
		RefreshTangentPreview();
		return;
	}

	// The event is shared by the actor, component and object selection sets; only the actor set
	// can change which handle is selected.
	if (!Cast<USelection>(SelectionObject))
	{
		return;
	}

	// Exactly one handle, or nothing: ghosting several at once is the clutter this deliberately
	// avoids, and ghosting "the first of many" would be arbitrary.
	if (ATheatreWaypointHandle* Single = FindSingleSelectedHandle())
	{
		ShowGhostFor(Single);
	}
	else
	{
		DestroyGhost();
	}

	RefreshTangentPreview();
}

bool UTheatreWaypointEditorSubsystem::IsWaypointSelected(int32 WaypointIndex) const
{
	for (const ATheatreWaypointHandle* Handle : Handles)
	{
		if (IsValid(Handle) && Handle->GetWaypointIndex() == WaypointIndex)
		{
			return Handle->IsSelected();
		}
	}
	return false;
}

ATheatreWaypointHandle* UTheatreWaypointEditorSubsystem::FindSingleSelectedHandle() const
{
	ATheatreWaypointHandle* Single = nullptr;
	int32 SelectedHandles = 0;
	for (ATheatreWaypointHandle* Handle : Handles)
	{
		if (IsValid(Handle) && Handle->IsSelected())
		{
			Single = Handle;
			++SelectedHandles;
		}
	}
	return SelectedHandles == 1 ? Single : nullptr;
}

void UTheatreWaypointEditorSubsystem::RefreshTangentPreview()
{
	if (!PathComponent)
	{
		return;
	}

	// Independent of the ghost: a prim with no mesh to mirror still gets its tangent shown.
	UTheatreWaypointTake* Take = ActiveTake.Get();
	const ATheatreWaypointHandle* Handle = FindSingleSelectedHandle();
	const TArray<FTheatreWaypoint>* Waypoints = Take ? Take->GetWaypoints(ActiveSectionIndex) : nullptr;
	const FTheatreWaypointCurve* Curve = Take ? Take->GetCurve(ActiveSectionIndex) : nullptr;
	if (!Handle || !Waypoints || !Curve || !Waypoints->IsValidIndex(Handle->GetWaypointIndex()))
	{
		PathComponent->ClearTangent();
		return;
	}

	// The same time the ghost is posed at - the moment the prim departs this waypoint - so the arrow
	// and the ghost describe one instant. Zero on a path with no direction yet.
	const int32 WaypointIndex = Handle->GetWaypointIndex();
	const FVector Direction = Curve->EvaluateDirection(Curve->GetWaypointTime(WaypointIndex));
	if (Direction.IsNearlyZero())
	{
		PathComponent->ClearTangent();
		return;
	}

	PathComponent->SetTangent((*Waypoints)[WaypointIndex].Location, Direction);
}

void UTheatreWaypointEditorSubsystem::ShowGhostFor(ATheatreWaypointHandle* Handle)
{
	DestroyGhost();

	UTheatreWaypointTake* Take = ActiveTake.Get();
	UWorld* World = GetEditorWorld();
	if (!Handle || !Take || !World)
	{
		return;
	}

	// The ghost mirrors whatever the take actually drives, so a collapsed-prim resolution shows the
	// same object playback would move rather than a different one.
	AActor* Source = Take->ResolveTargetActor();
	if (!Source)
	{
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags |= RF_Transient;
	SpawnParams.bHideFromSceneOutliner = true;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	Ghost = World->SpawnActor<ATheatreWaypointGhost>(
		ATheatreWaypointGhost::StaticClass(), FTransform::Identity, SpawnParams);
	if (!Ghost)
	{
		return;
	}

	if (!Ghost->BuildFrom(Source))
	{
		// Nothing renderable on the driven prim - an empty actor would just sit in the level.
		UE_LOG(LogTheatreWaypoint, Verbose, TEXT("Ghost skipped - '%s' has no mesh to mirror"),
			*Source->GetName());
		DestroyGhost();
		return;
	}

	UE_LOG(LogTheatreWaypoint, Verbose, TEXT("Ghost shown on waypoint %d, mirroring '%s'"),
		Handle->GetWaypointIndex(), *Source->GetName());

	Ghost->AttachToActor(Handle, FAttachmentTransformRules::KeepRelativeTransform);

	UpdateGhostPose();
}

void UTheatreWaypointEditorSubsystem::UpdateGhostPose()
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	if (!IsValid(Ghost) || !Take)
	{
		return;
	}

	// The handle the ghost rides is the one it is attached to - no second copy of that pointer to
	// fall out of step with the attachment.
	const ATheatreWaypointHandle* Handle = Cast<ATheatreWaypointHandle>(Ghost->GetAttachParentActor());
	if (!Handle)
	{
		return;
	}

	AActor* Source = Take->ResolveTargetActor();
	if (!Source)
	{
		return;
	}

	// Position comes from the handle by attachment. Rotation is what this waypoint will actually be
	// played at when the section faces the prim along the path - offset included, resolved by the
	// take so the preview cannot drift from what the capture records. Falls back to the prim's live
	// orientation when the section does not drive rotation at all.
	FRotator PathRotation;
	if (!Take->SampleRotationAtWaypoint(ActiveSectionIndex, Handle->GetWaypointIndex(), PathRotation))
	{
		PathRotation = Source->GetActorRotation();
	}

	Ghost->SetGhostPose(PathRotation, Source->GetActorScale3D());
}

void UTheatreWaypointEditorSubsystem::DestroyGhost()
{
	if (IsValid(Ghost))
	{
		Ghost->Destroy();
	}
	Ghost = nullptr;
}

void UTheatreWaypointEditorSubsystem::HandleShotLoaded(UTheatreShots* Shot)
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	if (Take && Take->GetParentShot() != Shot)
	{
		UE_LOG(LogTheatreWaypoint, Display,
			TEXT("[%s] Shot changed - ending the waypoint editing session"), *Take->GetLogLabel());

		EndEditing();
	}
}

void UTheatreWaypointEditorSubsystem::HandleShotUnloaded(UTheatreShots* Shot)
{
	EndEditing();
}

void UTheatreWaypointEditorSubsystem::HandleObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (!Object || Handles.Num() == 0)
	{
		return;
	}

	// The shell broadcasts for the moved COMPONENT; the stock editor can broadcast for either.
	const USceneComponent* Component = Cast<USceneComponent>(Object);
	AActor* Owner = Component ? Component->GetOwner() : Cast<AActor>(Object);

	ATheatreWaypointHandle* Handle = Cast<ATheatreWaypointHandle>(Owner);
	if (!Handle || !Handles.Contains(Handle))
	{
		return;
	}

	// The shell only broadcasts on drag END, so this is always the finished edit.
	Handle->CommitTransform(true);
}

void UTheatreWaypointEditorSubsystem::Deinitialize()
{
	EndEditing();

	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->OnSectionSelectionChanged.Remove(SelectionChangedHandle);
		Timeline->OnShotLoaded.Remove(ShotLoadedHandle);
		Timeline->OnShotUnloaded.Remove(ShotUnloadedHandle);
	}

	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
	USelection::SelectionChangedEvent.Remove(EditorSelectionChangedHandle);

	Super::Deinitialize();
}

UWorld* UTheatreWaypointEditorSubsystem::GetEditorWorld() const
{
	return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
}

void UTheatreWaypointEditorSubsystem::HandleSectionSelectionChanged()
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	if (!Timeline || !Shot)
	{
		EndEditing();
		return;
	}

	// A selected section carries no back-pointer to its take, so resolve the owner by matching the
	// view's memory against each take's sections. A camera's waypoint take is filed under
	// CameraTakes, not ActorTakes, so both lists are searched.
	for (const FStructView& Selected : Timeline->GetSelectedSections())
	{
		for (const TArray<TObjectPtr<UTheatreTakeBase>>* TakeList : { &Shot->ActorTakes, &Shot->CameraTakes })
		{
			for (UTheatreTakeBase* Take : *TakeList)
			{
				UTheatreWaypointTake* WaypointTake = Cast<UTheatreWaypointTake>(Take);
				if (!WaypointTake)
				{
					continue;
				}

				const int32 SectionIndex = WaypointTake->GetSectionIndex(Selected);
				if (SectionIndex != INDEX_NONE)
				{
					BeginEditing(WaypointTake, SectionIndex);
					return;
				}
			}
		}
	}

	EndEditing();
}

void UTheatreWaypointEditorSubsystem::BeginEditing(UTheatreWaypointTake* Take, int32 SectionIndex)
{
	if (ActiveTake.Get() == Take && ActiveSectionIndex == SectionIndex)
	{
		return;
	}

	EndEditing();

	ActiveTake = Take;
	ActiveSectionIndex = SectionIndex;

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] EDIT BEGIN - section %d, %d waypoint(s) | %s, needsRecapture=%s"),
		*Take->GetLogLabel(), SectionIndex,
		Take->GetWaypoints(SectionIndex) ? Take->GetWaypoints(SectionIndex)->Num() : 0,
		Take->IsTakeActive() ? TEXT("ACTIVE - editable") : TEXT("INACTIVE - preview only, edits refused"),
		Take->NeedsRecapture() ? TEXT("yes") : TEXT("no"));

	// Deleting a take leaves this subsystem holding a take that is no longer in the shot: ActiveTake
	// is a weak pointer and the object is only unreferenced, not destroyed, so the panel and handles
	// would otherwise stay up and keep editing something that no longer exists.
	TakeRemovedHandle = Take->OnTakeRemoved.AddUObject(
		this, &UTheatreWaypointEditorSubsystem::EndEditing);

	WaypointsChangedHandle = Take->OnWaypointsChanged.AddUObject(
		this, &UTheatreWaypointEditorSubsystem::HandleWaypointsChanged);

	ActiveStateChangedHandle = Take->OnActiveStateChanged.AddUObject(
		this, &UTheatreWaypointEditorSubsystem::HandleActiveStateChanged);

	SetPreviewTake(Take->IsTakeActive() ? nullptr : Take);

	RebuildHandles();
	RefreshPreview();
	MountPanel();

	OnEditTargetChanged.Broadcast();
}

void UTheatreWaypointEditorSubsystem::EndEditing()
{
	// Authoring only marks the shot dirty, so this is where the session's waypoint edits are
	// actually written - once, instead of once per placement and per drag.
	if (UTheatreWaypointTake* Take = ActiveTake.Get())
	{
		UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] EDIT END - writing the shot, needsRecapture=%s"),
			*Take->GetLogLabel(), Take->NeedsRecapture() ? TEXT("yes") : TEXT("no"));

		Take->SaveWaypoints();
	}

	SetPreviewTake(nullptr);

	SetPlacementArmed(false);
	UnmountPanel();
	DestroyHandles();

	if (PathComponent)
	{
		PathComponent->ClearPath();
	}
	if (PreviewActor)
	{
		PreviewActor->Destroy();
		PreviewActor = nullptr;
		PathComponent = nullptr;
	}

	if (UTheatreWaypointTake* Take = ActiveTake.Get())
	{
		Take->OnWaypointsChanged.Remove(WaypointsChangedHandle);
		Take->OnTakeRemoved.Remove(TakeRemovedHandle);
		Take->OnActiveStateChanged.Remove(ActiveStateChangedHandle);
	}
	WaypointsChangedHandle.Reset();
	TakeRemovedHandle.Reset();
	ActiveStateChangedHandle.Reset();

	const bool bWasEditing = ActiveTake.IsValid();
	ActiveTake = nullptr;
	ActiveSectionIndex = INDEX_NONE;

	if (bWasEditing)
	{
		OnEditTargetChanged.Broadcast();
	}
}

void UTheatreWaypointEditorSubsystem::HandleActiveStateChanged()
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	if (!Take)
	{
		return;
	}

	UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Edited take is now %s"), *Take->GetLogLabel(),
		Take->IsTakeActive() ? TEXT("ACTIVE - editable") : TEXT("INACTIVE - preview only, edits refused"));

	if (!Take->IsEditable())
	{
		SetPlacementArmed(false);
	}

	SetPreviewTake(Take->IsTakeActive() ? nullptr : Take);
	OnEditTargetChanged.Broadcast();
}

void UTheatreWaypointEditorSubsystem::SetPreviewTake(UTheatreWaypointTake* Take)
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!Timeline || Timeline->GetPreviewTake() == Take)
	{
		return;
	}

	UTheatreWaypointTake* Previous = Cast<UTheatreWaypointTake>(Timeline->GetPreviewTake());
	Timeline->SetPreviewTake(Take);

	// The ending preview left its pose on the prim; hand the prim back to what USD composes.
	if (Previous)
	{
		Previous->RestoreComposedPose();
	}

	// Next tick rather than now: an activation switch that led here is still re-composing the layout
	// layer, and the stage re-applies its prims when that lands.
	TWeakObjectPtr<UTheatreTimeline> WeakTimeline(Timeline);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakTimeline](float) -> bool
	{
		if (UTheatreTimeline* PendingTimeline = WeakTimeline.Get())
		{
			PendingTimeline->ReevaluateCurrentFrame();
		}
		return false;
	}));
}

void UTheatreWaypointEditorSubsystem::HandleWaypointsChanged()
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	const TArray<FTheatreWaypoint>* Waypoints = Take ? Take->GetWaypoints(ActiveSectionIndex) : nullptr;
	if (!Waypoints)
	{
		return;
	}

	// A drag fires this every mouse-move with the count unchanged. Respawning handles there would
	// destroy the actor currently under the gizmo, so only a count change rebuilds them.
	if (Waypoints->Num() != Handles.Num())
	{
		RebuildHandles();
		OnEditTargetChanged.Broadcast();
	}

	RefreshPreview();
	ShowHandleDirections();

	// The path shape, the Face Path toggle and the rotation offset all reach here, and all three
	// change where the ghost should point.
	UpdateGhostPose();
	RefreshTangentPreview();
}

void UTheatreWaypointEditorSubsystem::RefreshPreview()
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	const TArray<FTheatreWaypoint>* Waypoints = Take ? Take->GetWaypoints(ActiveSectionIndex) : nullptr;
	if (!Take || !Waypoints)
	{
		return;
	}

	UWorld* World = GetEditorWorld();
	if (!World)
	{
		return;
	}

	if (!PreviewActor)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		PreviewActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);

		if (PreviewActor)
		{
			PathComponent = NewObject<UTheatreWaypointPathComponent>(PreviewActor);
			PreviewActor->SetRootComponent(PathComponent);
			PathComponent->RegisterComponent();
		}
	}

	if (!PathComponent)
	{
		return;
	}

	TArray<FVector> Knots;
	TArray<bool> BridgeKnots;
	Knots.Reserve(Waypoints->Num());
	BridgeKnots.Reserve(Waypoints->Num());
	for (const FTheatreWaypoint& Waypoint : *Waypoints)
	{
		Knots.Add(Waypoint.Location);
		BridgeKnots.Add(Waypoint.bBridgePoint);
	}

	const FTheatreWaypointCurve* Curve = Take->GetCurve(ActiveSectionIndex);
	PathComponent->SetPath(Curve ? Curve->GetPolyline() : TArray<FVector>(), Knots, BridgeKnots);
}

void UTheatreWaypointEditorSubsystem::RebuildHandles()
{
	DestroyHandles();

	UTheatreWaypointTake* Take = ActiveTake.Get();
	const TArray<FTheatreWaypoint>* Waypoints = Take ? Take->GetWaypoints(ActiveSectionIndex) : nullptr;
	UWorld* World = GetEditorWorld();
	if (!Take || !Waypoints || !World)
	{
		return;
	}

	for (int32 i = 0; i < Waypoints->Num(); ++i)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		ATheatreWaypointHandle* Handle = World->SpawnActor<ATheatreWaypointHandle>(
			ATheatreWaypointHandle::StaticClass(), FTransform((*Waypoints)[i].Location), SpawnParams);
		if (!Handle)
		{
			continue;
		}

		Handle->InitialiseHandle(Take, ActiveSectionIndex, i);
#if WITH_EDITOR
		Handle->SetActorLabel((*Waypoints)[i].bBridgePoint ? FString(TEXT("Bridge Point")) : FString::Printf(TEXT("Waypoint %d"), i + 1));
#endif
		Handles.Add(Handle);
	}

	ShowHandleDirections();
}

void UTheatreWaypointEditorSubsystem::ShowHandleDirections()
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	const TArray<FTheatreWaypoint>* Waypoints = Take ? Take->GetWaypoints(ActiveSectionIndex) : nullptr;
	const FTheatreWaypointCurve* Curve = Take ? Take->GetCurve(ActiveSectionIndex) : nullptr;
	if (!Waypoints || !Curve)
	{
		return;
	}

	// A handle faces the way the path runs through it, so the rotate gizmo starts from the current
	// direction and a turn only has to adjust it. A custom direction shows as authored; an
	// automatic one as the curve's tangent there.
	for (ATheatreWaypointHandle* Handle : Handles)
	{
		const int32 Index = IsValid(Handle) ? Handle->GetWaypointIndex() : INDEX_NONE;
		if (!Waypoints->IsValidIndex(Index))
		{
			continue;
		}

		const FTheatreWaypoint& Waypoint = (*Waypoints)[Index];
		const FVector Direction = Curve->EvaluateDirection(Curve->GetWaypointTime(Index));
		Handle->ShowDirection(Waypoint.bCustomDirection
			? Waypoint.Direction
			: (Direction.IsNearlyZero() ? FRotator::ZeroRotator : Direction.Rotation()));
	}
}

int32 UTheatreWaypointEditorSubsystem::GetSelectedWaypointIndex() const
{
	const ATheatreWaypointHandle* Handle = FindSingleSelectedHandle();
	return Handle ? Handle->GetWaypointIndex() : INDEX_NONE;
}

void UTheatreWaypointEditorSubsystem::ResetSelectedWaypointDirection()
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	const int32 Index = GetSelectedWaypointIndex();
	if (Take && Index != INDEX_NONE)
	{
		Take->ClearWaypointDirection(ActiveSectionIndex, Index);
	}
}

void UTheatreWaypointEditorSubsystem::DestroyHandles()
{
	DestroyGhost();

	for (ATheatreWaypointHandle* Handle : Handles)
	{
		if (IsValid(Handle))
		{
			Handle->Destroy();
		}
	}
	Handles.Reset();
}

void UTheatreWaypointEditorSubsystem::SetPlacementArmed(bool bArmed)
{
	if (bPlacementArmed == bArmed)
	{
		return;
	}

	// Placing a waypoint is an edit, and an inactive take refuses edits.
	const UTheatreWaypointTake* Take = ActiveTake.Get();
	if (bArmed && (!Take || !Take->IsEditable()))
	{
		return;
	}

	bPlacementArmed = bArmed;

	UE_LOG(LogTheatreWaypoint, Verbose, TEXT("Placement %s"), bArmed ? TEXT("ARMED") : TEXT("disarmed"));

	UTheatreInputSubsystem* InputSubsystem = GEditor
		? GEditor->GetEditorSubsystem<UTheatreInputSubsystem>()
		: nullptr;
	if (!InputSubsystem)
	{
		return;
	}

	if (bPlacementArmed)
	{
		if (!PlacementInput.IsValid())
		{
			PlacementInput = MakeShared<FTheatreWaypointPlacementInput>(this);
		}
		InputSubsystem->RegisterInputProcessor(PlacementInput);
	}
	else if (PlacementInput.IsValid())
	{
		InputSubsystem->UnregisterInputProcessor(PlacementInput);
	}
}

void UTheatreWaypointEditorSubsystem::PlaceWaypointAt(const FVector& WorldLocation)
{
	if (UTheatreWaypointTake* Take = ActiveTake.Get())
	{
		const int32 Index = Take->AddWaypoint(ActiveSectionIndex, WorldLocation);
		if (Index != INDEX_NONE)
		{
			UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Waypoint PLACED at index %d, %s"),
				*Take->GetLogLabel(), Index, *WorldLocation.ToCompactString());
		}
	}
}

void UTheatreWaypointEditorSubsystem::PlaceWaypointFromClick(const FVector& HitLocation, const FVector& RayOrigin, const FVector& RayDirection)
{
	UTheatreWaypointTake* Take = ActiveTake.Get();
	const FTheatreWaypointCurve* Curve = Take ? Take->GetCurve(ActiveSectionIndex) : nullptr;
	const TArray<FTheatreWaypoint>* Waypoints = Take ? Take->GetWaypoints(ActiveSectionIndex) : nullptr;

	int32 Leg = INDEX_NONE;
	float LegAlpha = 0.f;
	FVector OnPath;
	if (Curve && Waypoints
		&& Curve->FindNearestToRay(RayOrigin, RayDirection, PathPickAngle, Leg, LegAlpha, OnPath)
		&& Waypoints->IsValidIndex(Leg + 1))
	{
		// On top of a waypoint the click belongs to that waypoint's handle, not the leg; splitting
		// there would stack a second waypoint on the first.
		const bool bOnEnd = FVector::Dist(OnPath, (*Waypoints)[Leg].Location) < PathPickEndClearanceCm
			|| FVector::Dist(OnPath, (*Waypoints)[Leg + 1].Location) < PathPickEndClearanceCm;
		if (!bOnEnd)
		{
			const int32 Index = Take->SplitLeg(ActiveSectionIndex, Leg, OnPath, LegAlpha);
			if (Index != INDEX_NONE)
			{
				UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Waypoint INSERTED at index %d, splitting leg %d-%d at %.0f%%, %s"),
					*Take->GetLogLabel(), Index, Leg + 1, Leg + 2, LegAlpha * 100.f, *OnPath.ToCompactString());
			}
			return;
		}
	}

	PlaceWaypointAt(HitLocation);
}

void UTheatreWaypointEditorSubsystem::RemoveWaypointAt(int32 WaypointIndex)
{
	if (UTheatreWaypointTake* Take = ActiveTake.Get())
	{
		if (Take->IsEditable())
		{
			UE_LOG(LogTheatreWaypoint, Display, TEXT("[%s] Waypoint REMOVED at index %d"),
				*Take->GetLogLabel(), WaypointIndex);
		}

		Take->RemoveWaypoint(ActiveSectionIndex, WaypointIndex);
	}
}

void UTheatreWaypointEditorSubsystem::MountPanel()
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService || PanelOverlay.IsValid())
	{
		return;
	}

	// Fills the viewport and is SelfHitTestInvisible so only the card itself takes the mouse.
	PanelOverlay = SNew(SBox)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Cursor(EMouseCursor::Default)
		.Padding_Lambda([]()
		{
			// Rides one chrome gap above whatever the bottom edge currently holds - the Timeline in
			// Shot Design, the Asset Library in Set Design, or a collapsed drawer tab - so the card
			// clears it without this module encoding which panel is down there. Read every layout
			// pass, never cached: the extent changes as that panel opens and closes.
			float BottomClearance = PanelSidePadding;
			if (const ITheatreViewportService* ViewportService = GetTheatreViewportService())
			{
				BottomClearance = ViewportService->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom)
					+ ViewportService->GetDockChromeGap();
			}

			return FMargin(0.f, 0.f, PanelSidePadding, BottomClearance);
		})
		[
			SNew(STheatreWaypointPanel)
		];

	ViewportService->AddViewportOverlay(PanelOverlay.ToSharedRef());
}

void UTheatreWaypointEditorSubsystem::UnmountPanel()
{
	if (!PanelOverlay.IsValid())
	{
		return;
	}

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->RemoveViewportOverlay(PanelOverlay.ToSharedRef());
	}
	PanelOverlay.Reset();
}
