// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 19/01/2026

#include "Widgets/STimelineOutliner.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Camera/CameraActor.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreCameraConsoleModule.h"
#include "TheatreStatics.h"
#include "TheatreSceneCamera.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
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
#include "Misc/Paths.h"
#include "StructUtils/StructView.h"
#include "Widgets/STimelineTrackArea.h"

#define LOCTEXT_NAMESPACE "STimelineOutliner"

namespace
{
	/** An armed VCam holds the viewport pilot -- Pixel Streaming sends the phone the viewport, and VCam
	 *  lets go of a viewport another actor pilots. Taking it here (e.g. the Open Camera Console button,
	 *  which activates+pilots before opening the console) left the phone looking through the shot camera
	 *  while its motion drove the now-unseen VCam. Queue the camera for when the VCam finishes instead. */
	void PilotUnlessVCamArmed(ITheatreViewportService* ViewportService, AActor* CameraActor)
	{
		if (UTheatreVCamTake::IsSessionActive())
		{
			UTheatreVCamTake::SetPilotAfterSession(CameraActor);
			return;
		}
		ViewportService->SetPilotActor(CameraActor);
	}
}

DEFINE_LOG_CATEGORY_STATIC(LogTheatreTimelineOutliner, Log, All);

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
	StoreSelectionHandle = Store->OnSelectionChanged().AddSP(SharedThis(this), &STimelineOutliner::HandleStoreSelectionChanged);

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	Shot = TSS ? TSS->GetCurrentShot() : nullptr;
	
	if (Shot.IsValid())
	{
		Shot->OnPrimAdded.AddRaw(this, &STimelineOutliner::OnPrimAdded);
		Shot->OnPrimRemoved.AddRaw(this, &STimelineOutliner::OnPrimRemoved);
		Shot->OnTakesMapUpdated.AddRaw(this, &STimelineOutliner::OnTakesMapUpdated);
		Shot->OnGenAnimTakesChanged.AddRaw(this, &STimelineOutliner::OnGenAnimTakesChanged);
		Shot->OnRouteTakesChanged.AddRaw(this, &STimelineOutliner::OnRouteTakesChanged);
	}
	if (UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr)
	{
		RouteBatchFinishedHandle = Baker->OnRouteBatchFinished.AddSP(SharedThis(this), &STimelineOutliner::OnRouteBatchFinished);
	}

	BuildPrimList();
	RebuildMergedTakes();

	// Per explicit user request: whichever camera the shot already has recorded as its active one
	// (Shot->GetActiveCamera(), e.g. from a previous session/save) becomes "the current camera"
	// again the instant the shot loads -- full activation (visibility invariant + pilot + select),
	// not just the visibility half EnforceActiveCameraVisibility alone gives. STheatreTimeline::
	// OpenShot rebuilds this whole widget (a fresh Construct()) on every shot load, so this is the
	// one place that needs to run, no separate shot-loaded delegate binding required. No-ops if the
	// shot has no active camera set yet, same as EnforceActiveCameraVisibility already did.
	if (Shot.IsValid() && !Shot->GetActiveCamera().IsEmpty())
	{
		// Lead ruling 2026-10-23: entering a shot leaves the main viewport a free PERSPECTIVE view, not looking
		// through the shot camera (the user gets the whole scene; P looks through the selected camera on
		// demand). So activate (visibility + selection) WITHOUT piloting, and drop any pilot left over from the
		// previous shot -- ClearPilotActor restores the user's pre-pilot perspective pose. Not while the Camera
		// Console is open or a VCam session is armed: both own the pilot.
		ActivateCameraForShot(Shot.Get(), Shot->GetActiveCamera(), /*bPilot*/ false);
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			if (!UTheatreVCamTake::IsSessionActive() && !FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen())
			{
				ViewportService->ClearPilotActor();
			}
		}
	}
	Prim_List = SNew(SListView<FName>)
		.ListItemsSource(&Prims)
		.SelectionMode(ESelectionMode::Multi)
		.OnGenerateRow(this, &STimelineOutliner::OnGenerateRow)
		.OnSelectionChanged(this, &STimelineOutliner::OnPrimListSelectionChanged)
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
		Shot->OnGenAnimTakesChanged.RemoveAll(this);
		Shot->OnRouteTakesChanged.RemoveAll(this);
	}
	if (RouteBatchFinishedHandle.IsValid())
	{
		if (UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr)
		{
			Baker->OnRouteBatchFinished.Remove(RouteBatchFinishedHandle);
		}
	}

	if (Binding.IsValid())
	{
		Binding->OnBatch().Remove(StoreBatchHandle);
	}

	if (Store.IsValid())
	{
		Store->OnSelectionChanged().Remove(StoreSelectionHandle);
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
			// doc 55 5.3: a GenAnim delete routes through Edit::DeleteTake, whose OnDone can fire on a
			// LATER TICK (deferred while a transaction is open, PF6/F-2) rather than synchronously --
			// unlike the pre-Phase-F RemoveTake path, this delegate can now outlive the frame it was
			// created on, so it captures weakly rather than assuming `this` is still alive.
			.OnTakeDeleted(FSimpleDelegate::CreateSP(this, &STimelineOutliner::OnTakeRowDeleted, Prim))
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

		// Move the camera along authored waypoints. Filed as a camera take like the ones above, so
		// it lands in the shot's camera take list where camera prims are looked up.
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateCameraWaypointTake", "Waypoint"),
			LOCTEXT("CreateCameraWaypointTakeToolTip", "Create a camera waypoint take."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Prim, this]()
					{
						CreateTakeOfType(Prim, UTheatreWaypointTake::StaticClass(), true);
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

		// doc 55 5.1: GenAnimTakes are never created via CreateTakeOfType/AddTakeForPrim (D16(14) --
		// they never enter ActorTakes/CameraTakes) -- this is the ONE entry point that creates one,
		// routed through TheatreGenAnim::Edit::CreateTake so the create is refused/deferred exactly
		// like every other GenAnim edit (PF6/F-2).
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateGenAnimTake", "GenAnim (marks)"),
			LOCTEXT("CreateGenAnimTakeToolTip", "Creates a mark-driven procedural animation take for this character."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([Prim, this]()
					{
						UTheatreShots* CurrentShot = Shot.Get();
						if (!CurrentShot)
						{
							return;
						}
						TWeakPtr<STimelineOutliner> WeakThis = SharedThis(this);
						TheatreGenAnim::Edit::CreateTake(CurrentShot, Prim, FString(),
							FOnTheatreGenAnimEditDone::CreateLambda([WeakThis, Prim](const FTheatreGenAnimEditResult& Result)
							{
								TSharedPtr<STimelineOutliner> This = WeakThis.Pin();
								if (!This.IsValid())
								{
									return;
								}
								if (!Result.bOk)
								{
									// "log Error + toast if available" (doc 55 5.1) -- no Theatre-wide toast
									// helper is wired into this module today, so this is the log half only.
									UE_LOG(LogTheatreTimelineOutliner, Error, TEXT("GenAnim (marks) take create failed for %s: %s"), *Prim, *Result.Error);
									return;
								}
								UTheatreShots* ResolvedShot = This->Shot.Get();
								UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
								UTheatreGenAnimTake* NewTake = ResolvedShot ? TheatreGenAnim::FindTakeByPath(ResolvedShot, Result.TakePath) : nullptr;
								if (!TSS || !NewTake)
								{
									UE_LOG(LogTheatreTimelineOutliner, Error, TEXT("GenAnim (marks) take created (%s) but could not be resolved/opened"), *Result.TakePath);
									return;
								}
								// Opens the card (doc 55 4.1/PF18): select the new take's bar section.
								TSS->ClearSectionSelection();
								TSS->OnSectionSelected(FStructView(FTheatreGenAnimSection::StaticStruct(), reinterpret_cast<uint8*>(&NewTake->GetBarSectionMutable())));
							}));
					}
				), FCanExecuteAction())
		);
	}

	MenuBuilder.EndSection();

	// Slice C2 read half (doc 112 section 2.4): take files of this prim that are on disk but neither registered nor
	// sublayered. Only a shot built from the scene-data sidecar has any. Listed, never added automatically.
	if (UTheatreShots* MenuShot = Shot.Get())
	{
		bool bFoundSection = false;
		for (int32 FoundIndex = 0; FoundIndex < MenuShot->FoundOnDiskTakes.Num(); ++FoundIndex)
		{
			const FTheatreFoundTakeFile& Found = MenuShot->FoundOnDiskTakes[FoundIndex];
			if (Found.Prim != Prim)
			{
				continue;
			}
			if (!bFoundSection)
			{
				MenuBuilder.BeginSection("FoundOnDisk", LOCTEXT("FoundOnDisk", "Found on disk:"));
				bFoundSection = true;
			}
			const TCHAR* TypeLabel = TEXT("camera");
			switch (Found.Type)
			{
			case ETheatreSceneDataTakeType::Camera:   TypeLabel = TEXT("camera"); break;
			case ETheatreSceneDataTakeType::VCam:     TypeLabel = TEXT("vcam"); break;
			case ETheatreSceneDataTakeType::Anim:     TypeLabel = TEXT("anim"); break;
			case ETheatreSceneDataTakeType::Waypoint: TypeLabel = TEXT("waypoint"); break;
			}
			// Slice C2 save half: "Add to shot" registers the file in the scene data and activates it
			// (UTheatreShots::AddFoundOnDiskTake). Matched by file, not index, so a list changed since the menu opened
			// never adds the wrong file.
			const TWeakObjectPtr<UTheatreShots> WeakShot = MenuShot;
			const FString FoundFile = Found.File;
			MenuBuilder.AddMenuEntry(
				FText::Format(LOCTEXT("FoundOnDiskEntry", "{0} ({1}) - Add to shot"),
					FText::FromString(Found.Version.IsEmpty() ? FPaths::GetBaseFilename(Found.File) : Found.Version), FText::FromString(TypeLabel)),
				FText::Format(LOCTEXT("FoundOnDiskEntryToolTip", "{0}\nThis take file is on disk but is not one of this shot's takes. Add it to the shot (registered and made active; the file is not changed)."),
					FText::FromString(Found.RelativeFile)),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([WeakShot, FoundFile]()
				{
					if (UTheatreShots* Target = WeakShot.Get())
					{
						const int32 Index = Target->FoundOnDiskTakes.IndexOfByPredicate([&FoundFile](const FTheatreFoundTakeFile& F) { return F.File == FoundFile; });
						if (Index != INDEX_NONE)
						{
							Target->AddFoundOnDiskTake(Index);
						}
					}
				})));
		}
		if (bFoundSection)
		{
			MenuBuilder.EndSection();
		}
	}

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

	// Rebuild rather than refresh: the shot save inside AddTakeForPrim ticks Slate, so the new take's
	// row is generated before the take has added its own sections, and a refresh keeps that row.
	if (TSharedPtr<SListView<TObjectPtr<UTheatreTakeBase>>>* List = Take_Lists.Find(FName(Prim)))
	{
		List->Get()->RebuildList();
	}
}

void STimelineOutliner::ActivateCameraAndPilot(const FString& Prim) const
{
	ActivateCameraForShot(Shot.Get(), Prim);
}

FReply STimelineOutliner::MakeCameraActive(FString Prim) const
{
	ActivateCameraAndPilot(Prim);
	return FReply::Handled();
}

void STimelineOutliner::ActivateCameraForShot(UTheatreShots* CurrentShot, const FString& Prim, bool bPilot)
{
	// Pilots Prim and makes it the shot's active camera. Never the scene camera: scene mode alone looks through it.
	if (TheatreSceneCamera::RefuseProtectedPrimPath(Prim, TEXT("make the scene camera active")))
	{
		return;
	}

	if (!CurrentShot)
	{
		return;
	}

	CurrentShot->SetActiveCameraActor(Prim);

	// Per explicit user request: making a camera the shot's active one should also point the
	// editor viewport through it, not just flip an internal bookkeeping field with no visible
	// effect. Only pilots if the state actually changed to Prim -- SetActiveCameraActor silently
	// no-ops for a camera prim with no takes yet (a separate, known issue), and re-piloting the
	// SAME already-active camera on every click would be a pointless re-snap. Deliberately does
	// NOT force Game View (unlike the Camera Console's own pilot lock) -- just repoints the view.
	if (CurrentShot->GetActiveCamera() != Prim)
	{
		return;
	}

	// Per explicit user request: tie real scene visibility to "active camera" -- the outliner's
	// eye icon for this camera and for every OTHER camera in the shot updates automatically as
	// a result, since both it and this method read/write the SAME store snapshot. Resolves via
	// Store->ResolveByPath rather than an instance's cached ResolvedPrimIds -- this is a static
	// entry point with no STimelineOutliner instance behind it.
	const FString& ActiveCameraPrim = CurrentShot->GetActiveCamera();
	if (const TSharedPtr<FTheatreUsdStageVm> VmStore = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm())
	{
		TheatreVm::FNodeId ActiveCameraNodeId = TheatreVm::InvalidNodeId;

		for (const FString& PrimPath : CurrentShot->ShotPrims)
		{
			if (!UTheatreStatics::IsCameraPrim(PrimPath, CurrentShot->GetUsdStageActor()))
			{
				continue;
			}

			const TheatreVm::FNodeId NodeId = VmStore->ResolveByPath(PrimPath);
			if (NodeId == TheatreVm::InvalidNodeId)
			{
				continue;
			}

			VmStore->SetVisibility(NodeId, PrimPath == ActiveCameraPrim);
			if (PrimPath == ActiveCameraPrim)
			{
				ActiveCameraNodeId = NodeId;
			}
		}

		// Activating a camera also selects it and drops every other selected node (including
		// every other camera) -- a single-element SetSelection replaces the whole selection, so
		// this is the same "select this, deselect everything else" the general outliner's tree
		// and this panel's own Prim_List already give a plain row click. Guarded by "already the
		// sole selection" rather than letting SetSelection's own equality check catch it: when
		// this function was reached BECAUSE the user just selected this camera
		// (HandleStoreSelectionChanged, below), we are still inside that SetSelection's own
		// OnSelectionChanged broadcast, and the VM store hard-forbids (ensures + defers) a nested
		// SetSelection call from inside a broadcast (ADR-03). Selection is applied to Sync's
		// Selection array before the broadcast fires, so GetSelection() here already reflects it
		// in that case, and this check skips the call instead of tripping that guard.
		if (ActiveCameraNodeId != TheatreVm::InvalidNodeId)
		{
			const TArray<TheatreVm::FNodeId>& CurrentSelection = VmStore->GetSelection();
			const bool bAlreadySoleSelection = CurrentSelection.Num() == 1 && CurrentSelection[0] == ActiveCameraNodeId;
			if (!bAlreadySoleSelection)
			{
				VmStore->SetSelection(TArray<TheatreVm::FNodeId>{ActiveCameraNodeId}, ESelectionSource::Programmatic);
			}
		}
	}

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		if (AActor* CameraActor = CurrentShot->GetActiveCameraActor())
		{
			// Per explicit user report: switching cameras (Timeline or outliner -- both route
			// through this single shared entry point) could show a fresh 0 Focus Distance even on a
			// shot already "fixed up" at load. Cause: UTheatreShots::FixUpDegenerateCameraFocusDistances
			// only touches a camera whose UCineCameraComponent already exists at the moment it runs
			// (once, at shot load) -- if this stage generates camera components lazily, a camera
			// that wasn't active at load time may not have had a component yet, so the load-time
			// sweep silently skipped it (GetGeneratedComponent returned null) and it was never
			// defaulted; switching to it here generates its component for the first time, straight
			// off USD, bypassing the load-time fix entirely. Re-run the same sweep right here, now
			// that GetActiveCameraActor() above has already proven this camera's component exists,
			// instead of at the one moment shot load happened to run.
			CurrentShot->FixUpDegenerateCameraFocusDistances();

			if (bPilot)
			{
				PilotUnlessVCamArmed(ViewportService, CameraActor);
			}
			// No camera-preview PIP change here: PIPs are suppressed ONLY while the Camera Console is open, and
			// the console owns that (BeginConsolePilot / RestoreConsolePilot) - lead ruling 2026-09-28.
		}
	}
}

void STimelineOutliner::PilotCameraByPrimPath(const FString& Prim)
{
	if (TheatreSceneCamera::RefuseProtectedPrimPath(Prim, TEXT("look through the scene camera")))
	{
		return;
	}

	if (const TSharedPtr<FTheatreUsdStageVm> VmStore = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm())
	{
		const TheatreVm::FNodeId NodeId = VmStore->ResolveByPath(Prim);
		if (NodeId != TheatreVm::InvalidNodeId)
		{
			VmStore->SetVisibility(NodeId, true);
		}
	}

	// No UTheatreShots here to ask (that's the whole reason this function exists), so the actor
	// is resolved the same way UTheatreShots::GetActiveCameraActor() does when one IS loaded --
	// straight off the stage module, matching the pattern every other no-Shot camera resolution
	// in this plugin already uses (e.g. TheatreCameraTake.cpp).
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	USceneComponent* CameraComponent = UsdStageActor.GetGeneratedComponent(Prim);
	AActor* CameraActor = CameraComponent ? CameraComponent->GetOwner() : nullptr;
	if (!CameraActor)
	{
		return;
	}

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		PilotUnlessVCamArmed(ViewportService, CameraActor);
		// No PIP change: the Camera Console alone suppresses it, only while open (see ActivateCameraForShot above).
	}
}

void STimelineOutliner::HandleStoreSelectionChanged(const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource Source)
{
	// Shot Design only: in Set Design, selecting a camera anywhere (outliner tree or this list)
	// stays exactly what it already was -- gizmo/Details selection only, no pilot, no visibility
	// change. A single selected node that resolves to a camera prim already tracked by this shot
	// is treated exactly like clicking that camera's eye icon.
	if (!UTheatreStatics::IsShotDesignMode() || Ids.Num() != 1 || !Store.IsValid())
	{
		return;
	}

	// Programmatic selections (ActivateCameraForShot's own select, incl. the shot-load one) must not pilot:
	// shot load leaves the viewport free. Only a user / viewport pick looks through the camera.
	if (Source == ESelectionSource::Programmatic)
	{
		return;
	}

	const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(Ids[0]);
	if (!Snapshot || !Snapshot->bIsCamera)
	{
		return;
	}

	// Copied, not a reference into Snapshot: this is captured into a deferred callback below and
	// must outlive the broadcast that produced Snapshot.
	const FString PrimPath = Snapshot->Path;

	// Deferred to the next tick rather than called inline in both branches below: this handler
	// runs DURING the VM store's own OnSelectionChanged broadcast (bBroadcasting == true), and
	// both ActivateCameraForShot and PilotCameraByPrimPath need to call Store->SetVisibility (and
	// the former possibly Store->SetSelection too) -- both refuse to run inline and instead queue
	// themselves for after the broadcast when called mid-broadcast (ADR-03 reentrancy rule, logged
	// as an ensure each time). Calling either straight from here meant the visibility write landed
	// only AFTER SetPilotActor had already run against the still-stale (pre-write) visibility
	// state -- so the first click piloted a camera the scene still considered hidden and it
	// silently fell back to a default view, and only a second, separate click (after the queued
	// write had flushed) actually worked. One tick later bBroadcasting is false, so the whole
	// activation applies synchronously and in the right order.
	UTheatreShots* CurrentShot = Shot.Get();
	if (CurrentShot && CurrentShot->ShotPrims.Contains(PrimPath))
	{
		TWeakObjectPtr<UTheatreShots> WeakShot = Shot;
		if (GEditor)
		{
			GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateLambda(
				[WeakShot, PrimPath]()
				{
					if (UTheatreShots* ResolvedShot = WeakShot.Get())
					{
						ActivateCameraForShot(ResolvedShot, PrimPath);
					}
				}));
		}
		return;
	}

	// No shot loaded (or this camera isn't tracked by it yet): nothing to make it "the active
	// camera" OF and no sibling shot cameras to enforce the one-visible invariant against, so just
	// show what this camera sees, wherever the timeline scrub already has the stage's time set.
	if (!CurrentShot && GEditor)
	{
		GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateLambda(
			[PrimPath]()
			{
				PilotCameraByPrimPath(PrimPath);
			}));
	}
}

void STimelineOutliner::OnPrimListSelectionChanged(FName Prim, ESelectInfo::Type SelectType)
{
	// Pushes this list's own row clicks into the shared VM selection channel (ADR-06 §D), the
	// same channel the general outliner's tree already publishes to -- without this, selecting a
	// row here never reached the store, so it could never drive HandleStoreSelectionChanged above,
	// the general outliner's tree highlight, or the Details panel.
	if (!Store.IsValid() || !Prim_List.IsValid())
	{
		return;
	}

	const TArray<FName> SelectedPrims = Prim_List->GetSelectedItems();

	TArray<TheatreVm::FNodeId> Ids;
	Ids.Reserve(SelectedPrims.Num());
	for (const FName& SelectedPrim : SelectedPrims)
	{
		if (const TheatreVm::FNodeId* NodeId = ResolvedPrimIds.Find(SelectedPrim))
		{
			Ids.AddUnique(*NodeId);
		}
	}

	Store->SetSelection(Ids, ESelectionSource::User);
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
	if (TheatreSceneCamera::RefuseProtectedPrimPath(Prim, TEXT("open the Camera Console")))
	{
		return FReply::Handled();
	}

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

	// Per explicit user request: opening a camera's console is also a declaration that THIS is
	// the camera being worked on, so it gets the exact same activate/visibility/select/pilot
	// treatment as clicking its eye icon, before the console itself opens.
	ActivateCameraAndPilot(Prim);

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
			.Visibility(TheatreSceneCamera::IsProtectedPrimPath(Prim) ? EVisibility::Collapsed : EVisibility::Visible)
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
		// doc 55 PF2/F-10: the SListView's ListItemsSource is the address of the TArray a TSharedRef
		// in MergedTakes owns, NOT a raw pointer into UTheatreShots::ActorTakesMap/CameraTakesMap
		// (STimelineOutliner.cpp's own prior bug -- BuildTakesMap() can reallocate those maps, and
		// OnTakesMapUpdated only ever called RebuildList() on the SAME now-possibly-dangling pointer).
		// The TSharedRef's target does not move even if MergedTakes itself grows, so this address stays
		// good for the widget's whole life.
		// F2 integration: fill this prim's array NOW. A row (re)generated after a filter change or an
		// OnPrimAdded would otherwise get an empty take list until the next OnTakesMapUpdated/
		// OnGenAnimTakesChanged, because RebuildMergedTakes only runs on those and on Construct.
		FillMergedTakesForPrim(FName(Prim));
		const TSharedRef<TArray<TObjectPtr<UTheatreTakeBase>>>& MergedArray =
			MergedTakes.FindOrAdd(FName(Prim), MakeShared<TArray<TObjectPtr<UTheatreTakeBase>>>());

		auto RetVal = SNew(SListView<TObjectPtr<UTheatreTakeBase>>)
			.ListItemsSource(&MergedArray.Get())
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

	// doc 55 5.1: the row set is Shot->ShotPrims UNION the character paths of Shot->GenAnimTakes not
	// already in ShotPrims -- display only, never written back to ShotPrims (a GenAnimTake's character
	// is a real USD chr/ prim that may not have been added to this shot's tracked prim list yet; the
	// row exists so its "GenAnim (marks)" take is visible/deletable without requiring that step).
	TSet<FString> ShotPrimSet(Shot->ShotPrims);
	TArray<FString> ExtraGenAnimPaths;
	{
		TSet<FString> SeenExtra;
		for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
		{
			if (!Pair.Value)
			{
				continue;
			}
			const FString CharacterPath = Pair.Value->GetParentPrimPath();
			if (!CharacterPath.IsEmpty() && !ShotPrimSet.Contains(CharacterPath) && !SeenExtra.Contains(CharacterPath))
			{
				SeenExtra.Add(CharacterPath);
				ExtraGenAnimPaths.Add(CharacterPath);
			}
		}
		// Route takes, parity with GenAnim: the characters of Shot->RouteTakes join the same extra set (no duplicate with ShotPrims
		// or a GenAnim character). Character bodies only - the GenAnim rule; a prop / camera Route take is not a timeline row.
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			if (!Pair.Value || Pair.Value->GetBody() != ETheatreRouteBody::Character)
			{
				continue;
			}
			const FString CharacterPath = Pair.Value->GetRoutePrimPath();
			if (!CharacterPath.IsEmpty() && !ShotPrimSet.Contains(CharacterPath) && !SeenExtra.Contains(CharacterPath))
			{
				SeenExtra.Add(CharacterPath);
				ExtraGenAnimPaths.Add(CharacterPath);
			}
		}
	}

	// The row set's source of truth is Shot->ShotPrims (external to the tree - ADR-06 §C), but
	// liveness/camera classification/display name are store reads. Resolve each path to a
	// TheatreVm::FNodeId exactly ONCE, the first time we see it, and hold the ID from then on:
	// IDs survive renames/moves where paths don't (ADR-03), so re-resolving by a since-renamed
	// path would silently orphan the row instead of following it. The extra GenAnim-only paths are
	// resolved through the exact same cache -- they are real USD prims, just not (yet) ShotPrims.
	TSet<FName> CurrentPaths;
	CurrentPaths.Reserve(Shot->ShotPrims.Num() + ExtraGenAnimPaths.Num());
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
	for (const FString& PrimPath : ExtraGenAnimPaths)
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

	auto AppendRowIfEligible = [this](const FString& PrimPath)
	{
		const FName PathName(PrimPath);
		const TheatreVm::FNodeId* Id = ResolvedPrimIds.Find(PathName);
		if (!Id)
		{
			return;
		}

		const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(*Id);
		if (!Snapshot)
		{
			// Dead: the prim (or an ancestor subtree containing it) was removed from the stage
			// since we last resolved it - drop the row, mirroring the old GetPrimAtPath miss.
			return;
		}

		if (PrimFilter == EPrimFiltersType::Camera && !Snapshot->bIsCamera)
		{
			return;
		}

		if (PrimFilter == EPrimFiltersType::Actor && Snapshot->bIsCamera)
		{
			return;
		}

		// Camera Console open: only ITS camera's row stays -- see ConsoleFilterPrimPath's comment.
		// Takes priority over PrimFilter (Actor/Camera) above, same as it takes priority visually:
		// the console is a modal-ish, single-camera-focused state.
		if (!ConsoleFilterPrimPath.IsEmpty() && PrimPath != ConsoleFilterPrimPath)
		{
			return;
		}

		Prims.AddUnique(PathName);
	};

	for (const FString& PrimPath : Shot->ShotPrims)
	{
		AppendRowIfEligible(PrimPath);
	}
	for (const FString& PrimPath : ExtraGenAnimPaths)
	{
		AppendRowIfEligible(PrimPath);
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

void STimelineOutliner::OnTakeRowDeleted(FString Prim)
{
	//When take is deleted, rebuild the take list for the prim
	if (TSharedPtr<SListView<TObjectPtr<UTheatreTakeBase>>>* List = Take_Lists.Find(FName(Prim)))
	{
		List->Get()->RequestListRefresh();
	}
}

void STimelineOutliner::OnTakesMapUpdated()
{
	// doc 55 PF2/F-10: rebuild the merged arrays BEFORE refreshing any list -- BuildTakesMap() (which
	// broadcasts this) can reallocate ActorTakesMap/CameraTakesMap, so a stale MergedTakes entry would
	// otherwise show last-refresh's ActorTakes/CameraTakes content one frame longer than it should.
	RebuildMergedTakes();
	for (auto& Pair : Take_Lists)
	{
		if (Pair.Value.IsValid())
			Pair.Value->RebuildList();
	}
}

void STimelineOutliner::RebuildMergedTakes()
{
	if (!Shot.IsValid())
	{
		return;
	}

	for (const FName& PrimName : Prims)
	{
		FillMergedTakesForPrim(PrimName);
	}

	// F2 integration: prims no longer shown have their array EMPTIED, never removed. An SListView
	// created by CreateTakeRowWidgets holds a raw pointer to its prim's array (ListItemsSource), and
	// that list widget can outlive the prim leaving Prims (filter change, OnPrimRemoved) until its row
	// is regenerated - removing the TSharedRef here would free the array under a live widget.
	TSet<FName> CurrentPrims(Prims);
	for (TPair<FName, TSharedRef<TArray<TObjectPtr<UTheatreTakeBase>>>>& Pair : MergedTakes)
	{
		if (!CurrentPrims.Contains(Pair.Key))
		{
			Pair.Value->Reset();
		}
	}
}

void STimelineOutliner::FillMergedTakesForPrim(FName PrimName)
{
	if (!Shot.IsValid())
	{
		return;
	}

	{
		const FString PrimStr = PrimName.ToString();
		const TSharedRef<TArray<TObjectPtr<UTheatreTakeBase>>>& MergedArray =
			MergedTakes.FindOrAdd(PrimName, MakeShared<TArray<TObjectPtr<UTheatreTakeBase>>>());
		TArray<TObjectPtr<UTheatreTakeBase>>& Merged = MergedArray.Get();
		Merged.Reset();

		if (const TArray<TObjectPtr<UTheatreTakeBase>>* ExistingTakes = Shot->FindTakesForPrim(PrimStr))
		{
			Merged.Append(*ExistingTakes);
		}

		// doc 55 5.1: that prim's GenAnimTakes, sorted by display name then GUID (a stable tiebreak for
		// two takes sharing a display name, e.g. two takes both left at the "" default).
		TArray<TObjectPtr<UTheatreGenAnimTake>> GenAnimForPrim;
		for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
		{
			if (Pair.Value && Pair.Value->GetParentPrimPath() == PrimStr)
			{
				GenAnimForPrim.Add(Pair.Value);
			}
		}
		// TArray::Sort dereferences pointer element types (TDereferenceWrapper), so the predicate takes
		// the pointee by reference, not the TObjectPtr (F2 fix for the lead's first-build C2664).
		GenAnimForPrim.Sort([](const UTheatreGenAnimTake& A, const UTheatreGenAnimTake& B)
		{
			const int32 NameCompare = A.GetDisplayName().Compare(B.GetDisplayName(), ESearchCase::IgnoreCase);
			if (NameCompare != 0)
			{
				return NameCompare < 0;
			}
			return A.GetTakeGuid() < B.GetTakeGuid();
		});
		for (const TObjectPtr<UTheatreGenAnimTake>& GenTake : GenAnimForPrim)
		{
			Merged.Add(GenTake);
		}

		// Then that character's Route takes, in UTheatreShots::GetRouteTakesForPrim's order (display name, then take path).
		for (UTheatreRouteTake* RouteTake : Shot->GetRouteTakesForPrim(PrimStr))
		{
			if (RouteTake && RouteTake->GetBody() == ETheatreRouteBody::Character)
			{
				Merged.Add(RouteTake);
			}
		}
	}

}

void STimelineOutliner::OnGenAnimTakesChanged()
{
	RebuildMergedTakes();
	for (auto& Pair : Take_Lists)
	{
		if (Pair.Value.IsValid())
			Pair.Value->RebuildList();
	}

	// doc 55 PF4/5.1: a GenAnim-typed selection that no longer resolves to a live take (the take was
	// deleted, or GenAnimTakes was rebuilt from scratch and this GUID landed on a different UObject)
	// must not go on pointing the card/timeline at a stale FStructView -- clear the selection outright
	// rather than leave it dangling.
	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!TSS || !Shot.IsValid())
	{
		return;
	}
	for (const FStructView& Selected : TSS->GetSelectedSections())
	{
		if (Selected.GetScriptStruct() == FTheatreGenAnimSection::StaticStruct()
			&& !TheatreGenAnim::FindTakeBySectionView(Shot.Get(), Selected))
		{
			TSS->ClearSectionSelection();
			break;
		}
	}
}

void STimelineOutliner::OnRouteTakesChanged()
{
	// Unlike GenAnim's handler, the row set is rebuilt too: the Route projection lands after the shot load (and on every Route
	// edit), so a character that only has Route takes would otherwise get no row until some unrelated rebuild.
	BuildPrimList();
	if (Prim_List.IsValid())
	{
		Prim_List->RequestListRefresh();
	}
	RebuildMergedTakes();
	for (auto& Pair : Take_Lists)
	{
		if (Pair.Value.IsValid())
			Pair.Value->RebuildList();
	}

	// A Route-typed selection that no longer points into a live take's bar (the take is gone) must not stay selected.
	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!TSS || !Shot.IsValid())
	{
		return;
	}
	for (const FStructView& Selected : TSS->GetSelectedSections())
	{
		if (Selected.GetScriptStruct() != FTheatreRouteSection::StaticStruct())
		{
			continue;
		}
		bool bLive = false;
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			if (Pair.Value && Selected.GetMemory() == reinterpret_cast<const uint8*>(&Pair.Value->GetBarSection()))
			{
				bLive = true;
				break;
			}
		}
		if (!bLive)
		{
			TSS->ClearSectionSelection();
			break;
		}
	}
}

void STimelineOutliner::OnRouteBatchFinished(const FTheatreRouteBatchStatus& Finished)
{
	OnRouteTakesChanged();
}

#undef LOCTEXT_NAMESPACE
