// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 19/01/2026

#include "Widgets/STimelineOutliner.h"

#include "Camera/CameraActor.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreCameraConsoleModule.h"
#include "TheatreStatics.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreWaypointTake.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmBinding.h"
#include "Widgets/STakeRow.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreOutlineRow.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Commands/UIAction.h"
#include "Textures/SlateIcon.h"
#include "Editor.h"
#include "Modules/ModuleManager.h"
#include "Widgets/STimelineTrackArea.h"

#define LOCTEXT_NAMESPACE "STimelineOutliner"

void STimelineOutliner::Construct(FArguments Args, const TSharedPtr<STimelineTrackArea>& InTrackArea)
{
	TrackArea = InTrackArea;

	// Polls FTheatreCameraConsoleModule for the console-filter row (see ConsoleFilterPrimPath's own
	// comment) -- there's no open/close CHANGE delegate on it, same reasoning as that module's own
	// WatchForConsoleClose ticker.
	SetCanTick(true);

	// Flat-list VM consumer (ADR-06 §C): bind directly to the shared store, no tree binder.
	Store = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();
	Binding = Store->CreateBinding(TEXT("TimelineOutliner"));
	StoreBatchHandle = Binding->OnBatch().AddSP(SharedThis(this), &STimelineOutliner::HandleStoreBatch);

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	Shot = TSS ? TSS->GetCurrentShot() : nullptr;
	
	if (Shot.IsValid())
	{
		Shot->OnPrimAdded.AddRaw(this, &STimelineOutliner::OnPrimAdded);
		Shot->OnPrimRemoved.AddRaw(this, &STimelineOutliner::OnPrimRemoved);
		Shot->OnTakesMapUpdated.AddRaw(this, &STimelineOutliner::OnTakesMapUpdated);
	}
	
	BuildPrimList();
	EnforceActiveCameraVisibility();
	Prim_List = SNew(SListView<FName>)
		.ListItemsSource(&Prims)
		.SelectionMode(ESelectionMode::Multi)
		.OnGenerateRow(this, &STimelineOutliner::OnGenerateRow)
		.AllowOverscroll(EAllowOverscroll::Yes)
		;
	
	ChildSlot
	[
		SAssignNew(ScrollBox, SScrollBox)
		+SScrollBox::Slot()
		[
			Prim_List.ToSharedRef()
		]
	];
	
	if (TrackArea)
	{
		TrackArea->OnScrolled.AddSP(this, &STimelineOutliner::OnTrackAreaScrolled);
	}
}

void STimelineOutliner::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	const FString CurrentConsolePrim = FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen()
		? FTheatreCameraConsoleModule::Get().GetOpenConsoleCameraPrimPath()
		: FString();

	if (CurrentConsolePrim != ConsoleFilterPrimPath)
	{
		ConsoleFilterPrimPath = CurrentConsolePrim;
		BuildPrimList();
		if (Prim_List.IsValid())
		{
			Prim_List->RequestListRefresh();
		}
	}
}

STimelineOutliner::~STimelineOutliner()
{
	if (Shot.IsValid())
	{
		Shot->OnPrimAdded.RemoveAll(this);
		Shot->OnPrimRemoved.RemoveAll(this);
		Shot->OnTakesMapUpdated.RemoveAll(this);
	}

	if (Binding.IsValid())
	{
		Binding->OnBatch().Remove(StoreBatchHandle);
	}
}

TSharedRef<ITableRow> STimelineOutliner::OnGenerateRow(FName Prim, const TSharedRef<STableViewBase>& OwnerTable)
{
	const FString PrimStr = Prim.ToString();

	// While the Camera Console is open and bound to THIS prim, the row is plain (no inline
	// SExpandableArea, no click-to-open-anything of its own) -- picking/deleting a take for this
	// camera now happens via STheatreTimeline's own header "Take" breadcrumb dropdown instead
	// (STheatreTimeline::MakeTakesSheetContent, which calls this class's own CreateTakeRowWidgets).
	if (!ConsoleFilterPrimPath.IsEmpty() && ConsoleFilterPrimPath == PrimStr)
	{
		return SNew(STableRow<FName>, OwnerTable)
			.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))
			[
				CreatePrimRowWidget(PrimStr)
			];
	}

	//Generate Row for Prim. Each prim has a header row and nested take rows
	TSharedRef<STableRow<FName>> Row =
		SNew(STableRow<FName>, OwnerTable)
		.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))
		[
			SNew(SExpandableArea)
			.HeaderContent()
			[
				CreatePrimRowWidget(PrimStr)
			]
			.BodyContent()
			[
				CreateTakeRowWidgets(PrimStr)
			]
		]
		;

	return Row;
}

TSharedRef<ITableRow> STimelineOutliner::OnGenerateTakeRow(TObjectPtr<UTheatreTakeBase> Take, const TSharedRef<STableViewBase>& OwnerTable)
{
	FString Prim = Take->GetParentPrimPath();
	
	TSharedRef<STableRow<TObjectPtr<UTheatreTakeBase>>> Row =
		SNew(STableRow<TObjectPtr<UTheatreTakeBase>>, OwnerTable)
		.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))
		[
			SNew(SOutlinerTakeRow, Take, TrackArea)
			.OnTakeDeleted(FSimpleDelegate::CreateLambda([Prim, this]()
			{
				//When take is deleted, rebuild the take list for the prim
				if (TSharedPtr<SListView<TObjectPtr<UTheatreTakeBase>>>* List = Take_Lists.Find(FName(Prim)))
				{
					List->Get()->RequestListRefresh();
				}
			}))
		]
		;
	
	return Row;
}

FReply STimelineOutliner::OnAddTake(FString Prim)
{
	FSlateApplication& SlateApp = FSlateApplication::Get();
	FWidgetPath WidgetsUnderCursor = SlateApp.LocateWindowUnderMouse(SlateApp.GetCursorPos(), SlateApp.GetInteractiveTopLevelWindows());
	
	//Open take types popup with relevant types for the prim. User can choose the type of take from the popup
	
	FMenuBuilder MenuBuilder(true, NULL);

	MenuBuilder.BeginSection("Takes", LOCTEXT("NewTake", "New Take:"));

	// Prim liveness + camera classification both come from the VM store now (ADR-06 §C): a held
	// FNodeId that still resolves via FindNode is "valid + defined"; bIsCamera replaces the
	// per-row UTheatreStatics::IsCameraPrim stage read.
	const TheatreVm::FNodeId* Id = Store.IsValid() ? ResolvedPrimIds.Find(FName(Prim)) : nullptr;
	const TheatreVm::FNodeSnapshot* Snapshot = Id ? Store->FindNode(*Id) : nullptr;

	if (!Snapshot)
	{
		MenuBuilder.AddWidget(SNew(STextBlock).Text(FText::FromString("Invalid")), FText::FromString("Invalid"));
	}
	else if (Snapshot->bIsCamera)
	{
		// Add an absolutely normal Camera Take where we can control the 
		// Camera via a game controller like a Xbox or PS controller
		MenuBuilder.AddMenuEntry(
		LOCTEXT("CreateCameraTake", "Controller"),
		LOCTEXT("CreateCameraTakeToolTip", "Creates a Camera Controller take."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([Prim, this]()
				{
					CreateTakeOfType(Prim, UTheatreCameraTake::StaticClass(), true);
				}
			), FCanExecuteAction())
		);
		
		// Add a camera take where we can control the camera via a VCam
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateVCamTake", "VCam"),
			LOCTEXT("CreateVCamTakeToolTip", "Creates a VCam take."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Prim, this]()
					{
						CreateTakeOfType(Prim, UTheatreVCamTake::StaticClass(), true);
					}
				), FCanExecuteAction())
		);
		
		// Add an animation take where we can apply a usd animation from an external source
		// onto our camera.
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateAnimationTake", "Animation"),
			LOCTEXT("CreateAnimationTakeToolTip", "Creates a camera animation take."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Prim, this]()
					{
						CreateTakeOfType(Prim, UTheatreAnimTake::StaticClass(), true);
					}
				), FCanExecuteAction())
		);
	}
	else
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateWaypointTake", "Waypoint"),
			LOCTEXT("CreateWaypointTakeToolTip", "Create a waypoint take."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Prim, this]()
					{
						CreateTakeOfType(Prim, UTheatreWaypointTake::StaticClass());
					}
				), FCanExecuteAction())
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateAnimationTake", "Animation"),
			LOCTEXT("CreateAnimationTakeToolTip", "Creates an animation take."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Prim, this]()
					{
						CreateTakeOfType(Prim, UTheatreAnimTake::StaticClass());
					}
				), FCanExecuteAction())
		);
	}

	MenuBuilder.EndSection();

	TSharedRef< SWidget > PanelWidget = WidgetsUnderCursor.GetDeepestWindow();
	// Show dialog to choose take type
	FSlateApplication::Get().PushMenu(
		PanelWidget,
		FWidgetPath(),
		MenuBuilder.MakeWidget(),
		SlateApp.GetCursorPos(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
	);
	
	return FReply::Handled();
}

void STimelineOutliner::CreateTakeOfType(FString Prim, TSubclassOf<UTheatreTakeBase> TakeType, bool bIsCamera/*= false*/)
{
	Shot->AddTakeForPrim(Prim, TakeType, bIsCamera);
	if (TSharedPtr<SListView<TObjectPtr<UTheatreTakeBase>>>* List = Take_Lists.Find(FName(Prim)))
	{
		List->Get()->RequestListRefresh();
	}
}

FReply STimelineOutliner::MakeCameraActive(FString Prim) const
{
	if (UTheatreShots* CurrentShot = Shot.Get())
	{
		CurrentShot->SetActiveCameraActor(Prim);

		// Per explicit user request: making a camera the shot's active one should also point the
		// editor viewport through it, not just flip an internal bookkeeping field with no visible
		// effect. Only pilots if the state actually changed to Prim -- SetActiveCameraActor silently
		// no-ops for a camera prim with no takes yet (a separate, known issue), and re-piloting the
		// SAME already-active camera on every click would be a pointless re-snap. Deliberately does
		// NOT force Game View (unlike the Camera Console's own pilot lock) -- just repoints the view.
		if (CurrentShot->GetActiveCamera() == Prim)
		{
			// Per explicit user request: tie real scene visibility to "active camera" -- the outliner's
			// eye icon for this camera and for every OTHER camera in the shot updates automatically as
			// a result, since both it and this method read/write the SAME store snapshot.
			EnforceActiveCameraVisibility();

			if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
			{
				if (AActor* CameraActor = CurrentShot->GetActiveCameraActor())
				{
					ViewportService->SetPilotActor(CameraActor);

					// Per explicit user request: this switch should also kill any active stock
					// "camera preview" PIP -- redundant with the pilot lock above (a camera being
					// piloted is already excluded from that preview), but forced explicitly anyway
					// so nothing lingers regardless of engine-internal exclusion behavior.
					UTheatreStatics::SetCameraPreviewEnabled(false);
				}
			}
		}
	}

	return FReply::Handled();
}

void STimelineOutliner::EnforceActiveCameraVisibility() const
{
	UTheatreShots* CurrentShot = Shot.Get();
	if (!CurrentShot || !Store.IsValid())
	{
		return;
	}

	const FString& ActiveCameraPrim = CurrentShot->GetActiveCamera();
	if (ActiveCameraPrim.IsEmpty())
	{
		return; // nothing chosen yet for this shot -- leave whatever visibility state already exists
	}

	for (const FString& PrimPath : CurrentShot->ShotPrims)
	{
		if (!UTheatreStatics::IsCameraPrim(PrimPath, CurrentShot->GetUsdStageActor()))
		{
			continue; // only cameras participate in this invariant -- characters/props/etc. untouched
		}

		if (const TheatreVm::FNodeId* NodeId = ResolvedPrimIds.Find(FName(PrimPath)))
		{
			Store->SetVisibility(*NodeId, PrimPath == ActiveCameraPrim);
		}
	}
}

FReply STimelineOutliner::OnOpenCameraConsole(FString Prim) const
{
	// BUG FIX: recording from inside the console requires UTheatreTimeline::GetCurrentShot() to be
	// non-null (FTheatreCameraConsoleModule::StartOrStopRecording checks it), but CurrentShot is only
	// ever set by the normal "load a shot" flow (UTheatreTimeline::OnShotLoad) -- opening the console
	// from a camera row here never went through that, so GetCurrentShot() could still be null (or
	// stale, pointing at a DIFFERENT shot) even though this outliner is plainly showing the shot the
	// camera belongs to. Set it explicitly, from the same Shot this row already has a reference to,
	// so recording (and anything else gated on GetCurrentShot()) works no matter how the console was
	// reached.
	if (UTheatreShots* CurrentShot = Shot.Get())
	{
		if (UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
		{
			TSS->SetCurrentShot(CurrentShot);
		}
	}

	// Path string only, straight through to the one public entry point - this row never reaches
	// into camera-console internals or touches USD directly (CLAUDE.md's outliner rule).
	FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(Prim);
	return FReply::Handled();
}

const FSlateBrush* STimelineOutliner::GetActiveIcon(FString Prim) const
{
	if (Shot.Get())
	{
		if (Shot->GetActiveCamera() == Prim)
		{
			return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Visible");
		}
	}
	
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Invisible");
}

TSharedRef<SWidget> STimelineOutliner::CreatePrimRowWidget(const FString& Prim)
{
	// Liveness + display name + camera classification are all store reads now (ADR-06 §C).
	// Snapshot->Name (leaf name) replaces the raw path string as the row label - it tracks live
	// through a rename because we re-read FindNode(Id) here on every regeneration, and rows are
	// regenerated whenever HandleStoreBatch calls RequestListRefresh() off a relevant batch.
	const TheatreVm::FNodeId* Id = Store.IsValid() ? ResolvedPrimIds.Find(FName(Prim)) : nullptr;
	const TheatreVm::FNodeSnapshot* Snapshot = Id ? Store->FindNode(*Id) : nullptr;

	if (!Snapshot)
	{
		return SNullWidget::NullWidget;
	}

	TSharedRef<SHorizontalBox> Trailing = SNew(SHorizontalBox);

	// Visibility toggle + "Open Camera Console" both drop off THIS camera's row while its console
	// is the one currently open (ConsoleFilterPrimPath == Prim): you're already looking through
	// that camera and already inside its console, so both buttons would be redundant -- only Add
	// Take (below) still makes sense. Every other camera's row still gets both as normal, but
	// BuildPrimList() has already hidden every row except this one for the duration anyway.
	const bool bIsConsoleFilteredRow = !ConsoleFilterPrimPath.IsEmpty() && ConsoleFilterPrimPath == Prim;

	if (Snapshot->bIsCamera && !bIsConsoleFilteredRow)
	{
		Trailing->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STheatreIconButton)
			.bFlat(true)
			.Width(24.f)
			.Height(24.f)
			.IconSize(16.f)
			.CornerRadius(6.f)
			.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
			.Icon(this, &STimelineOutliner::GetActiveIcon, Prim)
			.OnClicked(this, &STimelineOutliner::MakeCameraActive, Prim)
		]
		;

		Trailing->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STheatreIconButton)
			.bFlat(true)
			.Width(24.f)
			.Height(24.f)
			.IconSize(16.f)
			.CornerRadius(6.f)
			.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Camera"))
			.ToolTipText(LOCTEXT("OpenCameraConsole", "Open Camera Console"))
			.OnClicked(this, &STimelineOutliner::OnOpenCameraConsole, Prim)
		]
		;
	}

	//Add take button
	Trailing->AddSlot()
	.AutoWidth()
	.VAlign(VAlign_Center)
		[
			SNew(STheatreIconButton)
			.bFlat(true)
			.Width(24.f)
			.Height(24.f)
			.IconSize(16.f)
			.CornerRadius(6.f)
			.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Take"))
			.OnClicked(this, &STimelineOutliner::OnAddTake, Prim)
		]
		;

	return SNew(STheatreOutlineRow)
		.Label(FText::FromString(Snapshot->Name.ToString()))
		.Trailing()
		[
			Trailing
		];
}

TSharedRef<SWidget> STimelineOutliner::CreateTakeRowWidgets(const FString& Prim)
{	
	if (Shot.Get())
	{
		auto RetVal = SNew(SListView<TObjectPtr<UTheatreTakeBase>>)
			.ListItemsSource(Shot->FindTakesForPrim(Prim))
			.SelectionMode(ESelectionMode::Multi)
			.OnGenerateRow(this, &STimelineOutliner::OnGenerateTakeRow)
			.AllowOverscroll(EAllowOverscroll::No)
			;
		
		Take_Lists.Add(FName(Prim), RetVal);
		return RetVal;
	}
		
	return SNullWidget::NullWidget;
}

void STimelineOutliner::BuildPrimList()
{
	Prims.Empty();

	if (!Shot.IsValid() || !Store.IsValid())
	{
		return;
	}

	// The row set's source of truth is Shot->ShotPrims (external to the tree - ADR-06 §C), but
	// liveness/camera classification/display name are store reads. Resolve each path to a
	// TheatreVm::FNodeId exactly ONCE, the first time we see it, and hold the ID from then on:
	// IDs survive renames/moves where paths don't (ADR-03), so re-resolving by a since-renamed
	// path would silently orphan the row instead of following it.
	TSet<FName> CurrentPaths;
	CurrentPaths.Reserve(Shot->ShotPrims.Num());
	for (const FString& PrimPath : Shot->ShotPrims)
	{
		const FName PathName(PrimPath);
		CurrentPaths.Add(PathName);
		if (!ResolvedPrimIds.Contains(PathName))
		{
			const TheatreVm::FNodeId NewId = Store->ResolveByPath(PrimPath);
			if (NewId != TheatreVm::InvalidNodeId)
			{
				ResolvedPrimIds.Add(PathName, NewId);
			}
			// else: not resolvable yet (stage not attached / prim not yet materialized) - retried
			// on the next BuildPrimList() call since it's still absent from ResolvedPrimIds.
		}
	}

	// Drop cached IDs for prims the shot no longer tracks (Shot's own OnPrimRemoved already
	// cleans up Take_Lists; this keeps ResolvedPrimIds from growing unboundedly stale).
	for (auto It = ResolvedPrimIds.CreateIterator(); It; ++It)
	{
		if (!CurrentPaths.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}

	for (const FString& PrimPath : Shot->ShotPrims)
	{
		const FName PathName(PrimPath);
		const TheatreVm::FNodeId* Id = ResolvedPrimIds.Find(PathName);
		if (!Id)
		{
			continue;
		}

		const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(*Id);
		if (!Snapshot)
		{
			// Dead: the prim (or an ancestor subtree containing it) was removed from the stage
			// since we last resolved it - drop the row, mirroring the old GetPrimAtPath miss.
			continue;
		}

		if (PrimFilter == EPrimFiltersType::Camera && !Snapshot->bIsCamera)
		{
			continue;
		}

		if (PrimFilter == EPrimFiltersType::Actor && Snapshot->bIsCamera)
		{
			continue;
		}

		// Camera Console open: only ITS camera's row stays -- see ConsoleFilterPrimPath's comment.
		// Takes priority over PrimFilter (Actor/Camera) above, same as it takes priority visually:
		// the console is a modal-ish, single-camera-focused state.
		if (!ConsoleFilterPrimPath.IsEmpty() && PrimPath != ConsoleFilterPrimPath)
		{
			continue;
		}

		Prims.Add(PathName);
	}
}

void STimelineOutliner::HandleStoreBatch(const TheatreVm::FBatch& Batch)
{
	bool bRelevant = false;
	bool bStoreReset = false;
	for (const TheatreVm::FChange& Change : Batch.Changes)
	{
		// NodeAdded is relevant too (step-7 review F4): structural ops are notice-confirmed,
		// so a freshly defined prim can already sit in Shot->ShotPrims (OnPrimAdded fired,
		// ResolveByPath missed pre-drain) when its confirming NodeAdded batch lands — ignoring
		// it would starve the resolve-retry until some unrelated event.
		if (Change.Type == TheatreVm::EChangeType::NodeAdded
			|| Change.Type == TheatreVm::EChangeType::NodeRenamed
			|| Change.Type == TheatreVm::EChangeType::NodeMoved
			|| Change.Type == TheatreVm::EChangeType::NodeRemoved
			|| Change.Type == TheatreVm::EChangeType::StoreReset)
		{
			bRelevant = true;
			bStoreReset |= (Change.Type == TheatreVm::EChangeType::StoreReset);
		}
	}

	if (!bRelevant)
	{
		return;
	}

	// On StoreReset, VALIDATE the cache instead of clearing it (step-7 review F3, which
	// overturned the earlier Empty() here): a StoreReset is either a same-stage reconcile
	// (ADR-04/R8: matched IDs — including renamed prims' — survive) or a stage swap (all old
	// IDs dead). Dropping only entries whose ID no longer resolves handles both: swap ⇒ all
	// dropped ⇒ full re-resolve (identical to Empty()); same-stage ⇒ surviving IDs are KEPT,
	// which is what preserves a renamed ShotPrim's row — its ShotPrims path string is the OLD
	// path forever, so a forced re-resolve by that path would miss and the row would silently
	// vanish permanently. Empty() is strictly dominated by this.
	if (bStoreReset)
	{
		for (auto It = ResolvedPrimIds.CreateIterator(); It; ++It)
		{
			if (Store.IsValid() && !Store->FindNode(It.Value()))
			{
				It.RemoveCurrent();
			}
		}
	}

	BuildPrimList();
	if (Prim_List.IsValid())
	{
		Prim_List->RequestListRefresh();
	}
}

void STimelineOutliner::SetFilter(EPrimFiltersType InPrimFilter)
{
	if (InPrimFilter == PrimFilter)
	{
		PrimFilter = EPrimFiltersType::None;
	}
	else
	{
		PrimFilter = InPrimFilter;
	}
	
	BuildPrimList();
	Prim_List->RequestListRefresh();
}

void STimelineOutliner::OnPrimAdded(FName Prim)
{
	BuildPrimList();
	Prim_List->RequestListRefresh();
}

void STimelineOutliner::OnPrimRemoved(FName Prim)
{
	Take_Lists.Remove(Prim);
}

void STimelineOutliner::OnTrackAreaScrolled(const FPointerEvent& PointerEvent) const
{
	ScrollBox->OnMouseWheel(ScrollBox->GetCachedGeometry(), PointerEvent);
}

void STimelineOutliner::OnTakesMapUpdated()
{
	for (auto& Pair : Take_Lists)
	{
		if (Pair.Value.IsValid())
			Pair.Value->RebuildList();
	}
}

#undef LOCTEXT_NAMESPACE
