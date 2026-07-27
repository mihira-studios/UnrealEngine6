// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 19/01/2026

#include "Widgets/STimelineOutliner.h"

#include "FTheatreAppStyle.h"
#include "USDClassesModule.h"
#include "USDStageModule.h"
#include "USDStageActor.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreAnimTake.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreWaypointTake.h"
#include "UsdWrappers/UsdPrim.h"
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
#include "TheatreStatics.h"
#include "Modules/ModuleManager.h"
#include "Widgets/STimelineTrackArea.h"

#define LOCTEXT_NAMESPACE "STimelineOutliner"

void STimelineOutliner::Construct(FArguments Args, const TSharedPtr<STimelineTrackArea>& InTrackArea)
{
	TrackArea = InTrackArea;
	
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	Shot = TSS ? TSS->GetCurrentShot() : nullptr;
	
	if (Shot.IsValid())
	{
		Shot->OnPrimAdded.AddRaw(this, &STimelineOutliner::OnPrimAdded);
		Shot->OnPrimRemoved.AddRaw(this, &STimelineOutliner::OnPrimRemoved);
		Shot->OnTakesMapUpdated.AddRaw(this, &STimelineOutliner::OnTakesMapUpdated);
	}
	
	BuildPrimList();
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

STimelineOutliner::~STimelineOutliner()
{
	if (Shot.IsValid())
	{
		Shot->OnPrimAdded.RemoveAll(this);
		Shot->OnPrimRemoved.RemoveAll(this);
		Shot->OnTakesMapUpdated.RemoveAll(this);
	}
}

TSharedRef<ITableRow> STimelineOutliner::OnGenerateRow(FName Prim, const TSharedRef<STableViewBase>& OwnerTable)
{
	//Generate Row for Prim. Each prim has a header row and nested take rows
	TSharedRef<STableRow<FName>> Row =
		SNew(STableRow<FName>, OwnerTable)
		.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))
		[
			SNew(SExpandableArea)
			.HeaderContent()
			[
				CreatePrimRowWidget(Prim.ToString())
			]
			.BodyContent()
			[
				CreateTakeRowWidgets(Prim.ToString())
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

	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	const UE::FUsdPrim UsdPrim = UsdStageActor.GetUsdStage().GetPrimAtPath(UE::FSdfPath(*Prim));
	
	if (!UsdPrim || !UsdPrim.IsActive() || !UsdPrim.IsDefined())
	{
		MenuBuilder.AddWidget(SNew(STextBlock).Text(FText::FromString("Invalid")), FText::FromString("Invalid"));
	}
	else if (UTheatreStatics::IsCameraPrim(Prim))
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
	if (Shot.Get())
	{
		Shot->SetActiveCameraActor(Prim);
	}
	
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
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	const UE::FUsdPrim UsdPrim = UsdStageActor.GetUsdStage().GetPrimAtPath(UE::FSdfPath(*Prim));

	if (!UsdPrim.IsValid())
	{
		return SNullWidget::NullWidget;
	}

	TSharedRef<SHorizontalBox> Trailing = SNew(SHorizontalBox);

	if (UsdPrim.IsA(TEXT("Camera")))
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
		.Label(FText::FromString(Prim))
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
	
	if (!Shot.IsValid())
	{
		return;
	}
	
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("UsdStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	const UE::FUsdStage Stage = UsdStageActor.GetUsdStage();
	
	// only prune when we have a stage to trust. if no stage is loaded, keep the paths as-is.
	const bool bCanValidate = static_cast<bool>(Stage);
	TArray<FString> InvalidPrims;
	
	for (const FString& Prim : Shot->ShotPrims)
	{
		if (bCanValidate && !Stage.GetPrimAtPath(UE::FSdfPath(*Prim)).IsValid())
		{
			// in case the prim is invalid, remove it
			continue;
		}
		
		if (PrimFilter == EPrimFiltersType::Camera && !UTheatreStatics::IsCameraPrim(Prim))
		{
			continue;
		}
		
		if (PrimFilter == EPrimFiltersType::Actor && UTheatreStatics::IsCameraPrim(Prim))
		{
			continue;
		}
		
		Prims.Add(FName(Prim));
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
