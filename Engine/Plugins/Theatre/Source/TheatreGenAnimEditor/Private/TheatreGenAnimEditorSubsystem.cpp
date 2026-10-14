// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreGenAnimEditorSubsystem.h"

#include "Editor.h"
#include "Selection.h"
#include "ITheatreViewportService.h"
#include "TheatreGenAnimLog.h"
#include "TheatreGenAnimMarkHandle.h"
#include "TheatreGenAnimPathComponent.h"
#include "TheatreGenAnimProximity.h"
#include "TheatreGenAnimTrajectoryCache.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreMarkStyle.h"
#include "Input/TheatreInputSubsystem.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreGenAnimSettings.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STheatreGenAnimCard.h"
#include "Widgets/STheatreMediaPanel.h"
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
	/** Gutter between the card and the window's right edge (PF15). */
	constexpr float CardRightPadding = 12.f;
}

/**
 * Consumes viewport clicks while placement is armed and turns each into a mark (doc 55 S4.10).
 *
 * Copy-adapted from Source/TheatreWaypointEditor/Private/TheatreWaypointEditorSubsystem.cpp's
 * file-local FTheatreWaypointPlacementInput (PF1) - same IsCursorOverViewport / ResolveWorldLocation
 * shell-vs-stock-editor split, registered with UTheatreInputSubsystem for the same reason (the
 * camera console's context stack is built per selected CAMERA; a mark can be placed for any
 * character prim).
 */
class FTheatreGenAnimPlacementInput : public IInputProcessor
{
public:
	explicit FTheatreGenAnimPlacementInput(UTheatreGenAnimEditorSubsystem* InEditor)
		: Editor(InEditor)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
	virtual const TCHAR* GetDebugName() const override { return TEXT("FTheatreGenAnimPlacementInput"); }

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
	{
		UTheatreGenAnimEditorSubsystem* GenAnimEditor = Editor.Get();
		if (!GenAnimEditor || !GenAnimEditor->IsPlacementArmed())
		{
			return false;
		}
		if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return false;
		}

		// Checked before deprojection, not after: a click on the card or the transport controls is
		// still geometrically over the viewport and would deproject perfectly well.
		if (!IsCursorOverViewport(MouseEvent.GetScreenSpacePosition()))
		{
			return false;
		}

		FVector WorldLocation;
		if (!ResolveWorldLocation(MouseEvent.GetScreenSpacePosition(), WorldLocation))
		{
			return false;
		}

		GenAnimEditor->PlaceMarkAt(WorldLocation);
		return true;
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		UTheatreGenAnimEditorSubsystem* GenAnimEditor = Editor.Get();
		if (!GenAnimEditor || !GenAnimEditor->IsPlacementArmed())
		{
			return false;
		}

		if (InKeyEvent.GetKey() == EKeys::Escape)
		{
			GenAnimEditor->SetPlacementArmed(false);
			return true;
		}

		return false;
	}

private:
	/** Whether the cursor is over the 3D view itself rather than any UI on top of it - see
	 *  FTheatreWaypointPlacementInput::IsCursorOverViewport for why this must run PRE Slate routing. */
	static bool IsCursorOverViewport(const FVector2D& ScreenPosition)
	{
		FSlateApplication& SlateApp = FSlateApplication::Get();

		const FWidgetPath WidgetPath = SlateApp.LocateWindowUnderMouse(
			ScreenPosition, SlateApp.GetInteractiveTopLevelWindows());
		if (!WidgetPath.IsValid() || WidgetPath.Widgets.Num() == 0)
		{
			return false;
		}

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

	TWeakObjectPtr<UTheatreGenAnimEditorSubsystem> Editor;
};

// Both defaulted here rather than in the header: FTheatreGenAnimPlacementInput and
// FTheatreGenAnimTrajectoryCache are only complete at this point, and the TSharedPtr
// members' destructors need them (mirrors UTheatreWaypointEditorSubsystem).
UTheatreGenAnimEditorSubsystem::UTheatreGenAnimEditorSubsystem() = default;
UTheatreGenAnimEditorSubsystem::~UTheatreGenAnimEditorSubsystem() = default;

void UTheatreGenAnimEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Subsystem creation order is not guaranteed - declare both dependencies rather than relying on
	// them already existing.
	Collection.InitializeDependency<UTheatreTimeline>();
	Collection.InitializeDependency<UTheatreGenAnimBaker>();

	if (UTheatreTimeline* Timeline = GetTimeline())
	{
		SelectionChangedHandle = Timeline->OnSectionSelectionChanged.AddUObject(
			this, &UTheatreGenAnimEditorSubsystem::HandleSectionSelectionChanged);
		ShotLoadedHandle = Timeline->OnShotLoaded.AddUObject(
			this, &UTheatreGenAnimEditorSubsystem::HandleShotLoaded);
		ShotUnloadedHandle = Timeline->OnShotUnloaded.AddUObject(
			this, &UTheatreGenAnimEditorSubsystem::HandleShotUnloaded);
	}

	if (UTheatreGenAnimBaker* Baker = GetBaker())
	{
		BakeProgressHandle = Baker->OnBakeProgress.AddUObject(
			this, &UTheatreGenAnimEditorSubsystem::HandleBakeProgress);
		BakeFinishedHandle = Baker->OnBakeFinished.AddUObject(
			this, &UTheatreGenAnimEditorSubsystem::HandleBakeFinished);
	}

	ObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(
		this, &UTheatreGenAnimEditorSubsystem::HandleObjectPropertyChanged);

	MapChangeHandle = FEditorDelegates::MapChange.AddUObject(this, &UTheatreGenAnimEditorSubsystem::HandleMapChange);

	// Host-agnostic selection bus - fires in the stock editor and the standalone shell alike.
	EditorSelectionChangedHandle = USelection::SelectionChangedEvent.AddUObject(
		this, &UTheatreGenAnimEditorSubsystem::HandleEditorSelectionChanged);

	TrajectoryCache = MakeShared<FTheatreGenAnimTrajectoryCache>();
}

void UTheatreGenAnimEditorSubsystem::Deinitialize()
{
	bSuspendedUntilShotLoad = true; // nothing below may respawn the preview actor on the way out
	EndEditing(/*bRefresh=*/false);

	FEditorDelegates::MapChange.Remove(MapChangeHandle);

	if (UTheatreTimeline* Timeline = GetTimeline())
	{
		Timeline->OnSectionSelectionChanged.Remove(SelectionChangedHandle);
		Timeline->OnShotLoaded.Remove(ShotLoadedHandle);
		Timeline->OnShotUnloaded.Remove(ShotUnloadedHandle);
	}

	if (UTheatreGenAnimBaker* Baker = GetBaker())
	{
		Baker->OnBakeProgress.Remove(BakeProgressHandle);
		Baker->OnBakeFinished.Remove(BakeFinishedHandle);
	}

	if (UTheatreShots* Old = SubscribedShot.Get())
	{
		Old->OnGenAnimTakesChanged.Remove(GenAnimTakesChangedHandle);
	}
	SubscribedShot = nullptr;

	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(ObjectPropertyChangedHandle);
	USelection::SelectionChangedEvent.Remove(EditorSelectionChangedHandle);

	DestroyPreviewActor();

	Super::Deinitialize();
}

UWorld* UTheatreGenAnimEditorSubsystem::GetEditorWorld() const
{
	return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
}

UTheatreTimeline* UTheatreGenAnimEditorSubsystem::GetTimeline() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
}

UTheatreGenAnimBaker* UTheatreGenAnimEditorSubsystem::GetBaker() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
}

void UTheatreGenAnimEditorSubsystem::HandleSectionSelectionChanged()
{
	UTheatreTimeline* Timeline = GetTimeline();
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	if (!Timeline || !Shot)
	{
		EndEditing();
		return;
	}

	// PF18: the card opens only when the selection is ALL GenAnim sections (one or more) and shows
	// the LAST one; any other section type present closes the card outright.
	UTheatreGenAnimTake* LastResolved = nullptr;
	for (const FStructView& Selected : Timeline->GetSelectedSections())
	{
		if (!Selected.IsValid())
		{
			continue;
		}

		if (Selected.GetScriptStruct() != FTheatreGenAnimSection::StaticStruct())
		{
			EndEditing();
			return;
		}

		// PF4: pointer-match against each live take's &BarSection, then SectionId == TakeGuid. A
		// selected view matching no live take is ignored, never dereferenced (F-6).
		if (UTheatreGenAnimTake* Take = TheatreGenAnim::FindTakeBySectionView(Shot, Selected))
		{
			LastResolved = Take;
		}
	}

	if (LastResolved)
	{
		BeginEditing(LastResolved);
	}
	else
	{
		EndEditing();
	}
}

void UTheatreGenAnimEditorSubsystem::HandleShotLoaded(UTheatreShots* Shot)
{
	if (UTheatreGenAnimTake* Take = CardedTake.Get())
	{
		if (Take->GetParentShot() != Shot)
		{
			UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("[%s] Shot changed - ending the GenAnim card session"),
				*Take->GetTakePath());
			EndEditing();
		}
	}

	// Always unsubscribe first, even when re-loading the SAME shot - skipping the Remove for Old == Shot bound the
	// handler twice (and leaked the first handle).
	if (UTheatreShots* Old = SubscribedShot.Get())
	{
		Old->OnGenAnimTakesChanged.Remove(GenAnimTakesChangedHandle);
	}
	GenAnimTakesChangedHandle.Reset();

	// A shot is current in THIS world again - drawing resumes (see HandleMapChange).
	bSuspendedUntilShotLoad = false;

	SubscribedShot = Shot;
	if (Shot)
	{
		GenAnimTakesChangedHandle = Shot->OnGenAnimTakesChanged.AddUObject(
			this, &UTheatreGenAnimEditorSubsystem::HandleGenAnimTakesChanged);
	}

	if (TrajectoryCache)
	{
		// Keyed by take GUID; a new shot's takes get fresh GUIDs, so stale entries from the old shot
		// are harmless but pointless to keep.
		TrajectoryCache->Reset();
	}

	RefreshPathAndGhosts();
}

void UTheatreGenAnimEditorSubsystem::HandleShotUnloaded(UTheatreShots* Shot)
{
	UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("Shot '%s' unloaded - destroying GenAnim marks, paths and handles"),
		Shot ? *Shot->ShotName.ToString() : TEXT("?"));
	TearDownShotScope();
}

void UTheatreGenAnimEditorSubsystem::HandleMapChange(uint32 MapChangeFlags)
{
	// The timeline's CurrentShot survives a map change, but its takes' marks belong to the old world. Tear down
	// and stay dark until a shot is (re)loaded - otherwise the next refresh (bake progress, selection, takes
	// changed) would spawn a fresh preview actor into the NEW world drawing the old shot's paths.
	// MapRebuild alone (BSP/geometry rebuild in the same world) is not a world change - ignore it.
	if ((MapChangeFlags & (MapChangeEventFlags::NewMap | MapChangeEventFlags::WorldTornDown)) == 0)
	{
		return;
	}
	UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("Map changed - destroying GenAnim marks, paths and handles until a shot is loaded"));
	TearDownShotScope();
	bSuspendedUntilShotLoad = true;
}

void UTheatreGenAnimEditorSubsystem::TearDownShotScope()
{
	// Card, handles and placement first; no refresh - the preview actor is destroyed below anyway.
	EndEditing(/*bRefresh=*/false);

	if (UTheatreShots* Old = SubscribedShot.Get())
	{
		Old->OnGenAnimTakesChanged.Remove(GenAnimTakesChangedHandle);
	}
	GenAnimTakesChangedHandle.Reset();
	SubscribedShot = nullptr;

	if (TrajectoryCache)
	{
		TrajectoryCache->Reset();
	}

	// Destroyed, not cleared: RefreshPathAndGhosts only respawns it once a shot is current again, so
	// nothing GenAnim exists in the world outside a shot.
	DestroyPreviewActor();
}

void UTheatreGenAnimEditorSubsystem::HandleGenAnimTakesChanged()
{
	// A carded take that no longer resolves in the current shot's holder (deleted, or dropped by a
	// refresh) closes the card rather than going on editing something that no longer exists.
	if (UTheatreGenAnimTake* Take = CardedTake.Get())
	{
		UTheatreTimeline* Timeline = GetTimeline();
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		bool bStillPresent = false;
		if (Shot)
		{
			for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
			{
				if (Pair.Value == Take)
				{
					bStillPresent = true;
					break;
				}
			}
		}
		if (!bStillPresent)
		{
			EndEditing();
			return;
		}
	}

	RebuildHandlesIfOrderChanged();
	RefreshPathAndGhosts();
	OnCardStateChanged.Broadcast();
}

void UTheatreGenAnimEditorSubsystem::HandleBakeProgress(const FString& TakePath, float Fraction, const FText& Phase)
{
	// Draws the running bake's driven polyline (PF12) as it advances.
	RefreshPathAndGhosts();
	OnCardStateChanged.Broadcast();
}

void UTheatreGenAnimEditorSubsystem::HandleBakeFinished(const FString& TakePath, bool bSuccess, const FString& Error,
	const TArray<FString>& Warnings, const FString& CachePath, bool bActivated)
{
	RefreshPathAndGhosts();
	OnCardStateChanged.Broadcast();

	// doc 55 S4.6: "Bake & Play" / "Re-bake" both start a bake via StartBakeAndPlayWhenDone; on
	// OnBakeFinished(bSuccess && bActivated) for THAT take, the timeline snaps to shot start and
	// plays. Scoped to PendingAutoPlayTakePath so a console (Theatre.GenAnim.Bake) or agent (/exec)
	// bake of some OTHER take - or of this one, started from outside the card - never hijacks
	// playback the way an unconditional wire would.
	if (PendingAutoPlayTakePath.IsEmpty() || PendingAutoPlayTakePath != TakePath)
	{
		return;
	}
	PendingAutoPlayTakePath.Reset();

	if (!bSuccess || !bActivated)
	{
		return;
	}

	UTheatreTimeline* Timeline = GetTimeline();
	UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	UTheatreGenAnimTake* Take = Shot ? TheatreGenAnim::FindTakeByPath(Shot, TakePath) : nullptr;
	if (!Timeline || !Take)
	{
		return;
	}

	Timeline->SetCurrentTime(FFrameNumber(static_cast<int32>(Take->GetTakeShotStartFrame())));
	Timeline->Play();
}

void UTheatreGenAnimEditorSubsystem::HandleObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (!Object || Handles.Num() == 0)
	{
		return;
	}
	// A Details-panel spin / slider on a selected handle's Location broadcasts Interactive on every mouse-move;
	// only the finished value may commit (one SetMark, one undo step per edit - doc 55 PF5).
	if (Event.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	// The shell broadcasts for the moved COMPONENT; the stock editor can broadcast for either
	// (mirrors UTheatreWaypointEditorSubsystem::HandleObjectPropertyChanged).
	const USceneComponent* Component = Cast<USceneComponent>(Object);
	AActor* Owner = Component ? Component->GetOwner() : Cast<AActor>(Object);

	ATheatreGenAnimMarkHandle* Handle = Cast<ATheatreGenAnimMarkHandle>(Owner);
	if (!Handle || !Handles.Contains(Handle))
	{
		return;
	}

	// The shell only broadcasts on drag END, so this is always the finished edit (PF5: commit
	// exactly once).
	Handle->CommitLocation();
}

void UTheatreGenAnimEditorSubsystem::HandleEditorSelectionChanged(UObject* SelectionObject)
{
	if (Handles.Num() == 0)
	{
		return;
	}

	if (!Cast<USelection>(SelectionObject))
	{
		return;
	}

	ATheatreGenAnimMarkHandle* Single = nullptr;
	int32 SelectedCount = 0;
	for (ATheatreGenAnimMarkHandle* Handle : Handles)
	{
		if (IsValid(Handle) && Handle->IsSelected())
		{
			Single = Handle;
			++SelectedCount;
		}
	}

	const FString NewSelection = (SelectedCount == 1 && Single) ? Single->GetMarkName() : FString();
	if (NewSelection != SelectedMarkName)
	{
		SelectedMarkName = NewSelection;
		RefreshPathAndGhosts(); // the selected mark's ground disc gets a white outline
		OnCardStateChanged.Broadcast();
	}
}

void UTheatreGenAnimEditorSubsystem::SelectMark(const FString& MarkName)
{
	if (SelectedMarkName == MarkName)
	{
		return;
	}
	SelectedMarkName = MarkName;

	if (GEditor)
	{
		GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true, /*bWarnAboutTooManyActors=*/false);
		if (!MarkName.IsEmpty())
		{
			if (ATheatreGenAnimMarkHandle* Handle = FindHandleForMark(MarkName))
			{
				GEditor->SelectActor(Handle, true, /*bNotify=*/true);
			}
		}
	}

	RefreshPathAndGhosts();
	OnCardStateChanged.Broadcast();
}

void UTheatreGenAnimEditorSubsystem::DeleteSelectedMark()
{
	UTheatreGenAnimTake* Take = CardedTake.Get();
	UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
	if (!Take || !Shot || SelectedMarkName.IsEmpty())
	{
		return;
	}

	// Disabled for START (doc 55 S4.10) - guarded here too as defense in depth, in case a stale row
	// highlight outlives a reorder that moved START's name.
	for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
	{
		if (Mark.Name == SelectedMarkName && Mark.Kind == ETheatreGenAnimMarkKind::Start)
		{
			return;
		}
	}

	UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("[%s] Mark REMOVED: %s"), *Take->GetTakePath(), *SelectedMarkName);
	TheatreGenAnim::Edit::RemoveMark(Shot, Take->GetTakePath(), SelectedMarkName, MakeEditDone());
}

void UTheatreGenAnimEditorSubsystem::ReorderMarksTo(const TArray<FString>& NewOrder)
{
	UTheatreGenAnimTake* Take = CardedTake.Get();
	UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
	if (!Take || !Shot)
	{
		return;
	}

	TheatreGenAnim::Edit::ReorderMarks(Shot, Take->GetTakePath(), NewOrder, MakeEditDone());
}

void UTheatreGenAnimEditorSubsystem::PlaceMarkAt(const FVector& WorldLocationUE)
{
	UTheatreGenAnimTake* Take = CardedTake.Get();
	UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
	if (!Take || !Shot)
	{
		return;
	}

	UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("[%s] Mark PLACED at %s"),
		*Take->GetTakePath(), *WorldLocationUE.ToCompactString());

	TheatreGenAnim::Edit::AddMark(Shot, Take->GetTakePath(), WorldLocationUE, MakeEditDone());
}

FOnTheatreGenAnimEditDone UTheatreGenAnimEditorSubsystem::MakeEditDone()
{
	return FOnTheatreGenAnimEditDone::CreateUObject(this, &UTheatreGenAnimEditorSubsystem::ReportEditResult);
}

void UTheatreGenAnimEditorSubsystem::ReportEditResult(const FTheatreGenAnimEditResult& Result)
{
	const FString NewError = Result.bOk ? FString() : Result.Error;
	if (NewError != LastEditError)
	{
		LastEditError = NewError;
		OnCardStateChanged.Broadcast();
	}
}

void UTheatreGenAnimEditorSubsystem::SetPlacementArmed(bool bArmed)
{
	if (bPlacementArmed == bArmed)
	{
		return;
	}

	bPlacementArmed = bArmed;

	UE_LOG(LogTheatreGenAnimEditor, Verbose, TEXT("Mark placement %s"), bArmed ? TEXT("ARMED") : TEXT("disarmed"));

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
			PlacementInput = MakeShared<FTheatreGenAnimPlacementInput>(this);
		}
		InputSubsystem->RegisterInputProcessor(PlacementInput);
	}
	else if (PlacementInput.IsValid())
	{
		InputSubsystem->UnregisterInputProcessor(PlacementInput);
	}
}

bool UTheatreGenAnimEditorSubsystem::StartBakeAndPlayWhenDone(FString& OutError)
{
	UTheatreGenAnimTake* Take = CardedTake.Get();
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (!Take || !Baker)
	{
		OutError = TEXT("no carded take");
		return false;
	}

	FTheatreGenAnimBakeOptions Options;
	Options.bVerifyAfterActivate = false;
	if (!Baker->StartBake(Take->GetTakePath(), Options, OutError))
	{
		return false;
	}

	PendingAutoPlayTakePath = Take->GetTakePath();
	return true;
}

void UTheatreGenAnimEditorSubsystem::SetShowOtherTakes(bool bShow)
{
	if (bShowOtherTakes == bShow)
	{
		return;
	}
	bShowOtherTakes = bShow;
	RefreshPathAndGhosts();
	OnCardStateChanged.Broadcast();
}

void UTheatreGenAnimEditorSubsystem::BeginEditing(UTheatreGenAnimTake* Take)
{
	if (CardedTake.Get() == Take)
	{
		return;
	}

	EndEditing(/*bRefresh=*/false); // redrawn below once the new take is carded

	CardedTake = Take;
	bShowOtherTakes = UTheatreGenAnimSettings::Get().bShowOtherTakesByDefault;

	UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("[%s] CARD OPEN - %d mark(s)"),
		*Take->GetTakePath(), Take->GetMarks().Num());

	RebuildHandlesIfOrderChanged();
	MountCard();
	RefreshPathAndGhosts();

	OnCardStateChanged.Broadcast();
}

void UTheatreGenAnimEditorSubsystem::EndEditing(bool bRefresh)
{
	SetPlacementArmed(false);
	UnmountCard();
	DestroyHandles();
	SelectedMarkName.Reset();
	LastProximityWarnings.Reset();
	LastEditError.Reset();

	const bool bWasEditing = CardedTake.IsValid();
	if (bWasEditing)
	{
		UE_LOG(LogTheatreGenAnimEditor, Display, TEXT("[%s] CARD CLOSE"), *CardedTake->GetTakePath());
	}
	CardedTake = nullptr;

	// Card closed = every ACTIVE take drawn templated again (PF12), regardless of whether anything
	// was actually being edited a moment ago. Skipped when the caller redraws (BeginEditing) or tears the
	// drawing down entirely (shot exit / map change / Deinitialize).
	if (bRefresh)
	{
		RefreshPathAndGhosts();
	}

	if (bWasEditing)
	{
		OnCardStateChanged.Broadcast();
	}
}

void UTheatreGenAnimEditorSubsystem::MountCard()
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService || CardOverlay.IsValid())
	{
		return;
	}

	CardOverlay = SNew(SBox)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Cursor(EMouseCursor::Default)
		.Padding_Lambda([]() -> FMargin
		{
			// PF15 / doc 55 S4.9 - mirrors P/Source/TheatreEditor/Private/TheatreEditor.cpp:156-167
			// (the chip dock's own chrome-gap fallback) and :1225-1299 (the bottom-left media stack's
			// own bottom-offset math): Gap clears the dock's own float spacing; Bottom clears either
			// the open Timeline dock panel's extent, or - while it is collapsed to its drawer tab -
			// half the Media Panel's own height, so the card's bottom edge lines up with the Media
			// Panel's bottom edge either way. Read every layout pass, never cached: no service exposes
			// the Media Panel's geometry directly (PF15's justification), so if the launcher's stack
			// layout ever changes, this breaks VISIBLY (misaligned), not silently.
			float Gap = 16.f;
			float Bottom = STheatreMediaPanel::PanelHeight * 0.5f + Gap;
			if (ITheatreViewportService* VS = GetTheatreViewportService())
			{
				const float ChromeGap = VS->GetDockChromeGap();
				Gap = ChromeGap > 0.f ? ChromeGap : 16.f;
				Bottom = VS->IsDockPanelOpen(FName("TheatreTimeline"))
					? VS->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom) + Gap
					: STheatreMediaPanel::PanelHeight * 0.5f + Gap;
			}
			return FMargin(0.f, 0.f, CardRightPadding, Bottom);
		})
		[
			SNew(STheatreGenAnimCard)
		];

	ViewportService->AddViewportOverlay(CardOverlay.ToSharedRef());
}

void UTheatreGenAnimEditorSubsystem::UnmountCard()
{
	if (!CardOverlay.IsValid())
	{
		return;
	}

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->RemoveViewportOverlay(CardOverlay.ToSharedRef());
	}
	CardOverlay.Reset();
}

void UTheatreGenAnimEditorSubsystem::RebuildHandlesIfOrderChanged()
{
	UTheatreGenAnimTake* Take = CardedTake.Get();

	TArray<FString> CurrentOrder;
	if (Take)
	{
		for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
		{
			CurrentOrder.Add(Mark.Name);
		}
	}

	// Every handle must still be alive for the in-place path: a handle destroyed out from under us (map change,
	// anything that bypasses CanDeleteSelectedActor) would otherwise never be respawned until the order changed.
	const bool bAllHandlesAlive = !Handles.ContainsByPredicate(
		[](const TObjectPtr<ATheatreGenAnimMarkHandle>& Handle) { return !IsValid(Handle); });
	if (Take && CurrentOrder == LastHandleMarkOrder && Handles.Num() == CurrentOrder.Num() && bAllHandlesAlive)
	{
		// Same ordered name list: reposition in place from the projection rather than respawning
		// (doc 55 S9) - except a selected handle while the left mouse button is held, i.e. one that
		// may be mid-drag under the gizmo. F2 integration: W-UI skipped EVERY selected handle, which
		// meant Ctrl+Z after a drag (the dragged handle stays selected) restored the mark but left its
		// handle at the dragged spot - doc 55 S6.6 step 2 expects it back at the old spot.
		const bool bMouseHeld = FSlateApplication::IsInitialized()
			&& FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
		for (int32 i = 0; i < Handles.Num(); ++i)
		{
			ATheatreGenAnimMarkHandle* Handle = Handles[i];
			if (!IsValid(Handle) || (bMouseHeld && Handle->IsSelected()))
			{
				continue;
			}
			if (Take->GetMarks().IsValidIndex(i))
			{
				Handle->SyncToMarkLocation(Take->GetMarks()[i].Location);
			}
		}
		return;
	}

	DestroyHandles();

	UWorld* World = GetEditorWorld();
	if (!Take || !World)
	{
		LastHandleMarkOrder = CurrentOrder;
		return;
	}

	for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
	{
		FActorSpawnParameters SpawnParams;
		// PF5: assignment, not |=, so the default RF_Transactional is dropped - a transactional
		// handle would give Ctrl+Z a "Move Actor" step that moves the handle without the mark.
		SpawnParams.ObjectFlags = RF_Transient;
		SpawnParams.bHideFromSceneOutliner = true;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		ATheatreGenAnimMarkHandle* Handle = World->SpawnActor<ATheatreGenAnimMarkHandle>(
			ATheatreGenAnimMarkHandle::StaticClass(), FTransform(Mark.Location), SpawnParams);
		if (!Handle)
		{
			continue;
		}

		Handle->InitialiseHandle(Take, Mark.Name);
#if WITH_EDITOR
		Handle->SetActorLabel(FString::Printf(TEXT("GenAnim Mark %s"), *Mark.Name));
#endif
		Handles.Add(Handle);
	}

	LastHandleMarkOrder = CurrentOrder;
}

void UTheatreGenAnimEditorSubsystem::DestroyHandles()
{
	for (ATheatreGenAnimMarkHandle* Handle : Handles)
	{
		if (IsValid(Handle))
		{
			Handle->Destroy();
		}
	}
	Handles.Reset();
	LastHandleMarkOrder.Reset();
}

ATheatreGenAnimMarkHandle* UTheatreGenAnimEditorSubsystem::FindHandleForMark(const FString& MarkName) const
{
	for (ATheatreGenAnimMarkHandle* Handle : Handles)
	{
		if (IsValid(Handle) && Handle->GetMarkName() == MarkName)
		{
			return Handle;
		}
	}
	return nullptr;
}

void UTheatreGenAnimEditorSubsystem::EnsurePreviewActor()
{
	UWorld* World = GetEditorWorld();

	// F2 integration: IsValid + same-world, not a bare null test - the preview actor is transient in
	// the EDITOR world, so a map change destroys it (or leaves it in a world that is going away) while
	// this UPROPERTY can still hold the garbage-marked object.
	if (IsValid(PreviewActor) && PreviewActor->GetWorld() == World && IsValid(PathComponent))
	{
		return;
	}
	PreviewActor = nullptr;
	PathComponent = nullptr;

	if (!World)
	{
		return;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags = RF_Transient;
	SpawnParams.bHideFromSceneOutliner = true;
	PreviewActor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);

	if (PreviewActor)
	{
		PathComponent = NewObject<UTheatreGenAnimPathComponent>(PreviewActor);
		PreviewActor->SetRootComponent(PathComponent);
		PathComponent->RegisterComponent();
	}
}

void UTheatreGenAnimEditorSubsystem::DestroyPreviewActor()
{
	if (IsValid(PreviewActor))
	{
		PreviewActor->Destroy();
	}
	PreviewActor = nullptr;
	PathComponent = nullptr;
}

void UTheatreGenAnimEditorSubsystem::RefreshPathAndGhosts()
{
	UTheatreTimeline* Timeline = GetTimeline();
	UTheatreShots* Shot = (Timeline && !bSuspendedUntilShotLoad) ? Timeline->GetCurrentShot() : nullptr;
	if (!Shot)
	{
		if (IsValid(PathComponent))
		{
			PathComponent->ClearAll();
		}
		LastProximityWarnings.Reset();
		return;
	}

	EnsurePreviewActor();
	if (!PathComponent)
	{
		return;
	}

	if (!TrajectoryCache)
	{
		TrajectoryCache = MakeShared<FTheatreGenAnimTrajectoryCache>();
	}

	UTheatreGenAnimTake* Carded = CardedTake.Get();
	UTheatreGenAnimBaker* Baker = GetBaker();

	// The look's colours are shared with choreoGRAPH (TheatreMarkStyle.h); same values as before.
	const FLinearColor SolidColour = TheatreMarkStyle::SolidColour;
	const FLinearColor TemplatedColour = TheatreMarkStyle::TemplatedColour;

	auto BuildMarks = [this](UTheatreGenAnimTake* Take, bool bSelectable) -> TArray<FTheatreGenAnimPathMark>
	{
		TArray<FTheatreGenAnimPathMark> Marks;
		for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
		{
			FTheatreGenAnimPathMark Drawn;
			Drawn.Location = Mark.Location;
			Drawn.bSelected = bSelectable && (Mark.Name == SelectedMarkName);
			switch (Mark.Kind)
			{
			case ETheatreGenAnimMarkKind::Start: Drawn.Colour = TheatreMarkStyle::MarkStartColour; break;
			case ETheatreGenAnimMarkKind::Pass:  Drawn.Colour = TheatreMarkStyle::MarkPassColour; break;
			case ETheatreGenAnimMarkKind::Stop:
			case ETheatreGenAnimMarkKind::Goal:  Drawn.Colour = TheatreMarkStyle::MarkStopGoalColour; break;
			default:                             Drawn.Colour = TheatreMarkStyle::MarkUnknownColour; break;
			}
			Marks.Add(Drawn);
		}
		return Marks;
	};

	TArray<FTheatreGenAnimPathEntry> Entries;

	for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
	{
		UTheatreGenAnimTake* Take = Pair.Value;
		if (!IsValid(Take))
		{
			continue;
		}

		const bool bIsCarded = (Take == Carded);
		if (bIsCarded)
		{
			FTheatreGenAnimPathEntry Entry;
			Entry.Marks = BuildMarks(Take, /*bSelectable=*/true);
			Entry.LineColour = SolidColour;
			Entry.Style = ETheatreGenAnimPathStyle::MarksOnly;

			const bool bBakingThis = Baker && Baker->IsBaking() && Baker->GetActiveTakePath() == Take->GetTakePath();
			if (bBakingThis)
			{
				TArray<FVector> Driven;
				if (Baker->GetActiveDrivenPolyline(Driven) && Driven.Num() >= 2)
				{
					Entry.Polyline = Driven;
					Entry.Style = ETheatreGenAnimPathStyle::Solid;
				}
			}
			else
			{
				const ETheatreGenAnimTakeState State = Take->GetGenAnimState();
				if (State == ETheatreGenAnimTakeState::Fresh || State == ETheatreGenAnimTakeState::SolverDrift)
				{
					const FTheatreGenAnimTrajectorySample& Sample = TrajectoryCache->Get(Take);
					if (Sample.bValid)
					{
						Entry.Polyline = Sample.LocationsUE;
						Entry.Style = ETheatreGenAnimPathStyle::Solid;
					}
				}
				// STALE / NEVER_BAKED / MISSING_CACHE / etc: no path at all (D15/F-7) - Style stays
				// MarksOnly from the initialiser above.
			}
			Entries.Add(Entry);
		}
		else if (Take->IsTakeActive())
		{
			if (Carded && !bShowOtherTakes)
			{
				continue; // ghost toggle off while a card is open: other active takes are not drawn
			}

			FTheatreGenAnimPathEntry Entry;
			Entry.Style = Carded ? ETheatreGenAnimPathStyle::Ghost : ETheatreGenAnimPathStyle::Templated;
			Entry.LineColour = Carded ? SolidColour.CopyWithNewOpacity(0.5f) : TemplatedColour;
			// Templated/ghost marks are never selectable (D15).
			Entry.Marks = BuildMarks(Take, /*bSelectable=*/false);

			const FTheatreGenAnimTrajectorySample& Sample = TrajectoryCache->Get(Take);
			if (Sample.bValid)
			{
				Entry.Polyline = Sample.LocationsUE;
			}
			Entries.Add(Entry);
		}
	}

	PathComponent->SetEntries(Entries);

	// D10 proximity (PF11): only meaningful with a card open and something to compare the carded
	// take's own baked trajectory against.
	TArray<FTheatreGenAnimProximityLine> ProximityLines;
	LastProximityWarnings.Reset();

	if (Carded && Carded->HasBakeRecord())
	{
		// A COPY, not a reference: the Get(Other) calls below can add entries to the cache's TMap and
		// reallocate it (e.g. with "Show other takes" off, the loop above never fetched the others),
		// which would leave a reference into the old storage dangling (F2 integration fix).
		const FTheatreGenAnimTrajectorySample CardedSample = TrajectoryCache->Get(Carded);
		if (CardedSample.bValid)
		{
			const UTheatreGenAnimSettings& Settings = UTheatreGenAnimSettings::Get();
			const float ThresholdCm = Settings.GetEffectiveProximityWarnCm();
			const bool bDerivedThreshold = Settings.ProximityWarnCm < 0.f;

			for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
			{
				UTheatreGenAnimTake* Other = Pair.Value;
				// Same character = an alternative take of the carded one, never a proximity partner ("A and A: 0.0cm").
				if (!IsValid(Other) || Other == Carded || !Other->IsTakeActive()
					|| Other->GetParentPrimPath() == Carded->GetParentPrimPath())
				{
					continue;
				}

				const FTheatreGenAnimTrajectorySample& OtherSample = TrajectoryCache->Get(Other);
				if (!OtherSample.bValid)
				{
					continue;
				}

				const TArray<FTheatreGenAnimProximityWarning> Warnings = TheatreGenAnim::ComputeProximityWarnings(
					Carded->GetSlotName(), CardedSample, Other->GetSlotName(), OtherSample,
					ThresholdCm, bDerivedThreshold, Carded->GetTakeFps(), Carded->GetTakeShotStartFrame());

				for (const FTheatreGenAnimProximityWarning& Warning : Warnings)
				{
					FTheatreGenAnimProximityLine Line;
					Line.PointA = Warning.LocationA;
					Line.PointB = Warning.LocationB;
					ProximityLines.Add(Line);
					LastProximityWarnings.Add(Warning);
				}
			}
		}
	}

	PathComponent->SetProximityLines(ProximityLines);
}
