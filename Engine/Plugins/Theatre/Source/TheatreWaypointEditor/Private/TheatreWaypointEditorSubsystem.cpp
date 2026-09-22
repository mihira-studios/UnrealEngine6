// Copyright Mihira Visual Labs Pvt Ltd

#include "TheatreWaypointEditorSubsystem.h"

#include "Editor.h"
#include "ITheatreViewportService.h"
#include "TheatreWaypointHandle.h"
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

namespace
{
	/** Clears the top-right gutter plus the Set/Shot mode switch already mounted there. */
	constexpr float PanelTopPadding = 64.f;
	constexpr float PanelSidePadding = 12.f;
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

		FVector WorldLocation;
		if (!ResolveWorldLocation(MouseEvent.GetScreenSpacePosition(), WorldLocation))
		{
			return false;
		}

		WaypointEditor->PlaceWaypointAt(WorldLocation);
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

	/** Deproject a screen position onto the scene. False when the point is not over a viewport. */
	static bool ResolveWorldLocation(const FVector2D& ScreenPosition, FVector& OutLocation)
	{
		// Standalone shell: the launcher owns the viewport and exposes deprojection over the bus.
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			return ViewportService->GetDropWorldLocation(ScreenPosition, OutLocation);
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

	ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(
		this, &UTheatreWaypointEditorSubsystem::HandleObjectPropertyChanged);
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
	Handle->CommitLocation(true);
}

void UTheatreWaypointEditorSubsystem::Deinitialize()
{
	EndEditing();

	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->OnSectionSelectionChanged.Remove(SelectionChangedHandle);
	}

	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);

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
	// view's memory against each take's sections.
	for (const FStructView& Selected : Timeline->GetSelectedSections())
	{
		for (UTheatreTakeBase* Take : Shot->ActorTakes)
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

	WaypointsChangedHandle = Take->OnWaypointsChanged.AddUObject(
		this, &UTheatreWaypointEditorSubsystem::HandleWaypointsChanged);

	RebuildHandles();
	RefreshPreview();
	MountPanel();

	OnEditTargetChanged.Broadcast();
}

void UTheatreWaypointEditorSubsystem::EndEditing()
{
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
	}
	WaypointsChangedHandle.Reset();

	const bool bWasEditing = ActiveTake.IsValid();
	ActiveTake = nullptr;
	ActiveSectionIndex = INDEX_NONE;

	if (bWasEditing)
	{
		OnEditTargetChanged.Broadcast();
	}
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
	Knots.Reserve(Waypoints->Num());
	for (const FTheatreWaypoint& Waypoint : *Waypoints)
	{
		Knots.Add(Waypoint.Location);
	}

	const FTheatreWaypointCurve* Curve = Take->GetCurve(ActiveSectionIndex);
	PathComponent->SetPath(Curve ? Curve->GetPolyline() : TArray<FVector>(), Knots);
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
		Handle->SetActorLabel(FString::Printf(TEXT("Waypoint %d"), i + 1));
#endif
		Handles.Add(Handle);
	}
}

void UTheatreWaypointEditorSubsystem::DestroyHandles()
{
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

	bPlacementArmed = bArmed;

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
		Take->AddWaypoint(ActiveSectionIndex, WorldLocation);
	}
}

void UTheatreWaypointEditorSubsystem::RemoveWaypointAt(int32 WaypointIndex)
{
	if (UTheatreWaypointTake* Take = ActiveTake.Get())
	{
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

	// Fills the viewport and is SelfHitTestInvisible so only the card itself takes the mouse; the
	// top padding clears the mode switch already occupying the top-right corner.
	PanelOverlay = SNew(SBox)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Cursor(EMouseCursor::Default)
		.Padding(FMargin(0.f, PanelTopPadding, PanelSidePadding, 0.f))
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
