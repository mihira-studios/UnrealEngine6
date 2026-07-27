// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreOutliner.h"

#include "TheatreUsdStageTreeView.h"
#include "UnrealUSDWrapper.h"
#include "USDClassesModule.h"
#include "USDConversionUtils.h"
#include "USDErrorUtils.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "ActorTreeItem.h"
#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/World.h"
#include "EngineAnalytics.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ISceneOutliner.h"
#include "ISceneOutlinerColumn.h"
#include "LevelSequence.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SceneOutlinerModule.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "FTheatreAppStyle.h"
#include "Widgets/STheatreHeader.h"
#include "Widgets/STheatreSubHeaderStrip.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "SlateOptMacros.h"
#include "Systems/TheatreTimeline.h"

#define LOCTEXT_NAMESPACE "TheatreOutliner"

#if USE_USD_SDK

namespace STheatreUsdStageConstants
{
	static const FMargin SectionPadding(1.f, 1.f, 1.f, 1.f);
}

namespace STheatreUsdStageImpl
{
	TSet<AActor*> SelectGeneratedComponentsAndActors(AUsdStageActor* InUsdStageActor, const TArray<FString>& PrimPaths)
	{
		if (!InUsdStageActor)
			return TSet<AActor*>();

		TSet<USceneComponent*> ComponentsToSelect;
		for (const FString& PrimPath : PrimPaths)
		{
			if (USceneComponent* GenComp = InUsdStageActor->GetGeneratedComponent(PrimPath))
			{
				ComponentsToSelect.Add(GenComp);
			}
		}

		TSet<AActor*> ActorsToSelect;
		for (TSet<USceneComponent*>::TIterator It(ComponentsToSelect); It; ++It)
		{
			if (AActor* Owner = (*It)->GetOwner())
			{
				// We always need the parent actor of the component to be selected
				ActorsToSelect.Add(Owner);

				// If we're going to select a root component, select the actor instead. This is useful
				// because if we later press "F" to focus on the prim, having the actor selected will use the entire
				// actor's bounding box and focus on something. If all we have selected is an empty scene component
				// however, the camera won't focus on anything
				if (*It == Owner->GetRootComponent())
				{
					It.RemoveCurrent();
				}
			}
		}

		// Don't deselect anything if we're not going to select anything
		if (ActorsToSelect.Num() == 0 && ComponentsToSelect.Num() == 0)
			return TSet<AActor*>();

		// Don't use GEditor->SelectNone() as that will affect every type of selection in the editor
		// including UI and brushes
		if (USelection* SelectedActors = GEditor->GetSelectedActors())
		{
			SelectedActors->DeselectAll(AActor::StaticClass());
		}
		if (USelection* SelectedComponents = GEditor->GetSelectedComponents())
		{
			SelectedComponents->DeselectAll(UActorComponent::StaticClass());
		}

		const bool bSelected = true;
		const bool bNotifySelectionChanged = true;
		for (AActor* Actor : ActorsToSelect)
		{
			GEditor->SelectActor(Actor, bSelected, bNotifySelectionChanged);
		}

		for (USceneComponent* Component : ComponentsToSelect)
		{
			GEditor->SelectComponent(Component, bSelected, bNotifySelectionChanged);
		}
		
		return ActorsToSelect;
	}
}

STheatreOutliner::~STheatreOutliner()
{
	// Actually unbind from GEditor: Reset() alone only clears our local copy of the handle and
	// leaves the lambda registered, so it would fire against freed memory on editor close.
	if (GEditor && OnEditorCloseHandle.IsValid())
	{
		GEditor->OnEditorClose().Remove(OnEditorCloseHandle);
	}
	OnEditorCloseHandle.Reset();

	AUsdStageActor::OnActorLoaded.Remove(OnActorLoadedHandle);
	USelection::SelectionChangedEvent.Remove(OnViewportSelectionChangedHandle);

	ClearStageActorDelegates();
}

void STheatreOutliner::Construct(const FArguments& InArgs)
{
	OnActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddSP(SharedThis(this), &STheatreOutliner::AttachToStageActor);
	OnViewportSelectionChangedHandle = USelection::SelectionChangedEvent.AddSP(SharedThis(this), &STheatreOutliner::OnViewportSelectionChanged);

	IUsdStageModule& UsdStageModule = FModuleManager::Get().LoadModuleChecked<IUsdStageModule>("UsdStage");
	// In the main USD plugin, the stage actor is stored on the UsdStageViewModel object.
	// However, we don't need to identically replicate the main plugin here, just what we need from it.
	UsdStageActor = UsdStageModule.FindUsdStageActor(IUsdClassesModule::GetCurrentWorld());

	bUpdatingViewportSelection = false;
	bUpdatingPrimSelection = false;

	UE::FUsdStage UsdStage;

	// Weak capture (belt-and-braces on top of the destructor's Remove()): if this broadcast ever
	// races or outlives our teardown, Pin() fails and we no-op instead of touching freed memory.
	OnEditorCloseHandle = GEditor->OnEditorClose().AddLambda(
		[WeakThis = TWeakPtr<STheatreOutliner>(SharedThis(this))]()
		{
			if (TSharedPtr<STheatreOutliner> PinnedThis = WeakThis.Pin())
			{
				PinnedThis->bEditorisShuttingDown = true;
				// Game-thread-only write: the stage-actor delegates no longer read this member
				// (they capture their own weak pointer to the tree view, see SetupStageActorDelegates),
				// so resetting it here cannot race a TBB-thread reader.
				PinnedThis->UsdStageTreeView.Reset();
			}
		}
	);

	if (UsdStageActor)
	{
		UsdStage = UsdStageActor->GetUsdStage();
	}

	TSharedPtr<SSplitter> VerticalSplitter;
	// clang-format off
	ChildSlot
	[
		SNew(SBorder)
		.Padding(0.0f)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f)
			[
				SNew(STheatreHeader)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Scene"))
				.Title(FText::FromString(TEXT("Scene")))
				.Subtitle_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%d objects"), GetPrimCount())); })
			]
			+SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(12.f, 0.f, 16.f, 0.f))
			[
				SNew(STheatreSubHeaderStrip)
				.Title(FText::FromString(TEXT("OUTLINER")))
				.Trailing()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SImage)
						.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.HelpCircle"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
						.DesiredSizeOverride(FVector2D(16.f, 16.f))
					]
					// Column headers for the rows' trailing controls - purely labels, not
					// interactive. Same fixed widths and order as the row controls themselves
					// (UE::TheatreOutlinerColumns, TheatreUsdStageTreeView.h): V (visibility),
					// an unlabeled spacer matching the count column, then P (payload).
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.WidthOverride(UE::TheatreOutlinerColumns::EyeColumnWidth)
						.HAlign(HAlign_Center)
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("V")))
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SBox)
						.WidthOverride(UE::TheatreOutlinerColumns::CountColumnWidth)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.WidthOverride(UE::TheatreOutlinerColumns::PayloadColumnWidth)
						.HAlign(HAlign_Center)
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("P")))
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
						]
					]
				]
			]
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.f)
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
			+SVerticalBox::Slot()
			.FillHeight(1.0f)
			.Padding(0.f)
			[
				SAssignNew(UsdStageTreeView, STheatreUsdStageTreeView)
				.OnPrimSelectionChanged(this, &STheatreOutliner::OnPrimSelectionChanged)
			]
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.f)
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
		]
	];
	// clang-format on

	SetupStageActorDelegates();

	// Pre-tick so that we setup/refresh our widgets before the slate renders on this frame
	FSlateApplication::Get().OnPreTick().AddSP(this, &STheatreOutliner::OnSlateTick);

	// We're opening the USD Stage for the first time and we already have a stage: Display it immediately
	if (UsdStage)
		RequestFullRefresh();
}

void STheatreOutliner::AttachToStageActor(AUsdStageActor* InUsdStageActor)
{
	if (UsdStageActor == InUsdStageActor)
		return;

	ClearStageActorDelegates();
	UsdStageActor = InUsdStageActor;
	SetupStageActorDelegates();

	if (InUsdStageActor)
	{
		UE::FUsdStage UsdStage = InUsdStageActor->GetUsdStage();
	}

	RequestFullRefresh();
}

AUsdStageActor* STheatreOutliner::GetStageActor() const
{
	return UsdStageActor;
}

TArray<UE::FUsdPrim> STheatreOutliner::GetSelectedPrims() const
{
	if (UsdStageTreeView)
	{
		return UsdStageTreeView->GetSelectedPrims();
	}

	return {};
}

void STheatreOutliner::SetSelectedPrims(const TArray<UE::FUsdPrim>& NewSelection) const
{
	if (UsdStageTreeView)
		UsdStageTreeView->SetSelectedPrims(NewSelection);
}

void STheatreOutliner::SetupStageActorDelegates()
{
	ClearStageActorDelegates();
	if (UsdStageActor)
	{
		// These delegates can fire from TBB worker threads while the game thread rebinds or tears
		// this widget down (see RefreshStateLock in TheatreUsdStageTreeView.h), and multicast
		// Remove() is not synchronized against an in-flight Broadcast(). So: never capture raw
		// 'this', and never read the UsdStageTreeView member (a non-atomic TSharedPtr the game
		// thread writes) from these callbacks. Capture a weak pointer taken now, on the game
		// thread, and pin it inside the callback — a racing/late fire then no-ops on Pin() failure
		// instead of dereferencing freed memory, and a successful pin keeps the tree view (and its
		// RefreshStateLock) alive for the duration of the write.
		TWeakPtr<STheatreUsdStageTreeView> TreeViewWeak = UsdStageTreeView;

		OnPrimChangedHandle = UsdStageActor->OnPrimChanged.AddLambda(
			[TreeViewWeak](const FString& PrimPath, bool bReSync)
			{
				if (TSharedPtr<STheatreUsdStageTreeView> PinnedTreeView = TreeViewWeak.Pin())
				{
					FScopeLock StageTreeViewLock{&PinnedTreeView->RefreshStateLock};
					PinnedTreeView->PrimsToRefresh.Emplace(PrimPath, bReSync);
				}
			}
		);

		// Fired on switching the currently opened stage
		OnStageChangedHandle = UsdStageActor->OnStageChanged.AddLambda(
			[TreeViewWeak]()
			{
				if (TSharedPtr<STheatreUsdStageTreeView> PinnedTreeView = TreeViewWeak.Pin())
				{
					FScopeLock StageTreeViewLock{&PinnedTreeView->RefreshStateLock};
					PinnedTreeView->PrimsToRefresh.Reset();
					// Request the full refresh inline rather than via RequestFullRefresh() so this
					// possibly-off-game-thread callback never touches outliner members
					// (UsdStageTreeView, SelectedPrimPath). Skipping the PrimPathToSelect seeding is
					// safe: OnSlateTick already falls back to SelectedPrimPath when it is empty.
					PinnedTreeView->bNeedsFullUpdate = true;
				}
			}
		);

		OnActorDestroyedHandle = UsdStageActor->OnActorDestroyed.AddLambda(
			[WeakThis = TWeakPtr<STheatreOutliner>(SharedThis(this))]()
			{
				// Actor destruction broadcasts on the game thread, but capture weakly anyway so a
				// broadcast pending during our own teardown cannot run against a destroyed widget.
				if (TSharedPtr<STheatreOutliner> PinnedThis = WeakThis.Pin())
				{
					PinnedThis->ClearStageActorDelegates();
					PinnedThis->UsdStageActor = nullptr;
					PinnedThis->RequestFullRefresh();
				}
			}
		);
	}
}

void STheatreOutliner::ClearStageActorDelegates()
{
	if (UsdStageActor)
	{
		UsdStageActor->OnStageChanged.Remove(OnStageChangedHandle);
		UsdStageActor->OnPrimChanged.Remove(OnPrimChangedHandle);
		UsdStageActor->OnActorDestroyed.Remove(OnActorDestroyedHandle);
	}
}

void STheatreOutliner::RequestFullRefresh()
{
	// Game-thread only: the off-thread stage-change callback inlines its own refresh request
	// (see SetupStageActorDelegates) precisely so that UsdStageTreeView and SelectedPrimPath
	// are never read from a worker thread here.
	if (UsdStageTreeView)
	{
		FScopeLock StageTreeViewLock{&UsdStageTreeView->RefreshStateLock};
		UsdStageTreeView->bNeedsFullUpdate = true;
		if (UsdStageTreeView->PrimPathToSelect.IsEmpty())
		{
			UsdStageTreeView->PrimPathToSelect = SelectedPrimPath;
		}
	}
}

void STheatreOutliner::OnSlateTick(float Time)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(STheatreOutliner::OnSlateTick);

	if (bEditorisShuttingDown)
		return;

	bool bStageTreeNeedsFullUpdate = false;
	FString PrimPathToSelect;
	TArray<TPair<FString, bool>> PrimsToRefresh;

	if (UsdStageTreeView)
	{
		FScopeLock StageTreeViewLock{&UsdStageTreeView->RefreshStateLock};
		Swap(bStageTreeNeedsFullUpdate, UsdStageTreeView->bNeedsFullUpdate);
		Swap(PrimPathToSelect, UsdStageTreeView->PrimPathToSelect);
		Swap(PrimsToRefresh, UsdStageTreeView->PrimsToRefresh);
	}

	if (bStageTreeNeedsFullUpdate || !PrimPathToSelect.IsEmpty() || PrimsToRefresh.Num() > 0)
	{
		// Don't bother refreshing individual prims if we'll do a full refresh anyway
		if (!bStageTreeNeedsFullUpdate)
		{
			TSet<FString> RefreshedPrims;
			TSet<FString> ResyncedPrims;

			// Note how we go from oldest to newest update here. so after the loop we'll end up with
			// LastResyncPrim pointing at what is should, and PrimPathToSelect pointing at the last updated prim path to select
			for (const TPair<FString, bool>& PrimAndResync : PrimsToRefresh)
			{
				const FString& PrimPath = PrimAndResync.Key;
				const bool bResync = PrimAndResync.Value;

				// Prevent from refreshing the same prim too many times on a single tick
				if (ResyncedPrims.Contains(PrimPath))
				{
					continue;
				}
				if (!bResync && RefreshedPrims.Contains(PrimPath))
				{
					continue;
				}
				if (bResync)
				{
					ResyncedPrims.Add(PrimPath);
				}
				else
				{
					RefreshedPrims.Add(PrimPath);
				}

				UsdStageTreeView->RefreshPrim(PrimPath, bResync);
				{
					// RefreshPrim may internally set UsdStageTreeView->bNeedsFullUpdate to true
					FScopeLock StageTreeViewLock{&UsdStageTreeView->RefreshStateLock};
					bStageTreeNeedsFullUpdate |= UsdStageTreeView->bNeedsFullUpdate;
					UsdStageTreeView->bNeedsFullUpdate = false;
				}
				
				// If we already have a PrimPathToSelect, we're going to already refresh the info panel already or end up
				// looking at another prim anyway, so don't bother refreshing the info widget due to a prim update
				if (PrimPathToSelect.IsEmpty())
				{
					const bool bViewingTheUpdatedPrim = SelectedPrimPath.Equals(PrimPath, ESearchCase::IgnoreCase);
					const bool bStageUpdated = PrimPath == TEXT("/");

					if (UsdStageActor && (bViewingTheUpdatedPrim || bStageUpdated))
					{
						PrimPathToSelect = PrimPath;
					}
				}
			}
		}

		if (bStageTreeNeedsFullUpdate)
		{
			UsdStageTreeView->Refresh(GetCurrentStage());
			CachedPrimCount = ComputePrimCount();
		}

		if (bStageTreeNeedsFullUpdate || !PrimPathToSelect.IsEmpty())
		{
			UsdStageTreeView->SetSelectedPrimPaths({PrimPathToSelect.IsEmpty() ? SelectedPrimPath : PrimPathToSelect});

			PrimPathToSelect = SelectedPrimPath;
		}

		// Refresh the actual slate widget if we changed any underlying data
		if (bStageTreeNeedsFullUpdate || PrimsToRefresh.Num() > 0)
		{
			UsdStageTreeView->RequestTreeRefresh();
		}
	}

	if (bStageTreeNeedsFullUpdate || !PrimPathToSelect.IsEmpty())
	{
		PrimPathToSelect.Empty();
	}
}

void STheatreOutliner::OnViewportSelectionChanged(UObject* NewSelection)
{
	// In case we are in the middle of updating the viewport selection from the outliner,
	// don't react to the state change again.
	if (bUpdatingViewportSelection)
		return;

	if (!UsdStageTreeView)
		return;

	USelection* Selection = Cast<USelection>(NewSelection);
	if (!Selection || !UsdStageActor)
		return;

	TGuardValue<bool> SelectionLoopGuard(bUpdatingPrimSelection, true);

	TArray<USceneComponent*> AllSelectedComponents;
	{
		TArray<AActor*> SelectedActors;
		Selection->GetSelectedObjects<AActor>(SelectedActors);

		/*for (AActor* SelectedActor : SelectedActors)
		{
			if (SelectedActor && SelectedActor->GetRootComponent())
			{
				UE_LOG(LogTemp, Warning, TEXT("%s"), *SelectedActor->GetAttachParentActor()->GetName());
				// In case we have another actor as our parent, which is not the USD stage actor,
				// use that as our basis for selection
				/*if (SelectedActor->GetAttachParentActor())
				{
					if (!Cast<AUsdStageActor>(SelectedActor->GetAttachParentActor()))
					{
						AActor* SelAct = SelectedActor->GetAttachParentActor();
						SelectedActor = SelAct;
					}
				}#1#
				AllSelectedComponents.Add(SelectedActor->GetRootComponent());
			}
		}*/

		// Push the components last as we'll show info for the last selected component,
		// and we must first select the actor before we can select its individual components
		TArray<USceneComponent*> SelectedComponents;
		Selection->GetSelectedObjects<USceneComponent>(SelectedComponents);

		AllSelectedComponents.Append(SelectedComponents);
	}

	if (AllSelectedComponents.Num() == 0)
	{
		// Nothing selected in the level -> clear selection in the outliner
		UsdStageTreeView->SetSelectedPrimPaths({});
		SelectedPrimPath.Reset();
		return;
	}

	// Find the exact stage actor that owns these components, if any
	AUsdStageActor* OwnerActor = nullptr;
	if (AllSelectedComponents.Num() > 0)
	{
		USceneComponent* AttachParent = AllSelectedComponents[AllSelectedComponents.Num() - 1]->GetAttachParent();
		while (AttachParent)
		{
			USceneComponent* NewAttachParent = AttachParent->GetAttachParent();
			if (!NewAttachParent)
				break;
			AttachParent = NewAttachParent;
		}

		if (AttachParent)
		{
			OwnerActor = Cast<AUsdStageActor>(AttachParent->GetOwner());
		}
	}

	// selected component is not something we spawned
	if (!OwnerActor)
	{
		// In case no USD prim is selected, clear outliner selection
		UsdStageTreeView->SetSelectedPrimPaths({});
		SelectedPrimPath.Reset();
		return;
	}

	TArray<FString> PrimPaths;
	for (USceneComponent* Component : AllSelectedComponents)
	{
		FString FoundPrimpath = OwnerActor->GetSourcePrimPath(Component);
		if (!FoundPrimpath.IsEmpty())
		{
			PrimPaths.Add(FoundPrimpath);
		}
	}

	if (OwnerActor && OwnerActor != UsdStageActor)
	{
		AttachToStageActor(OwnerActor);
	}

	if (PrimPaths.Num() > 0)
	{
		UsdStageTreeView->SetSelectedPrimPaths(PrimPaths);
	}
	else
	{
		UsdStageTreeView->SetSelectedPrimPaths({});
		SelectedPrimPath.Reset();
	}
}

void STheatreOutliner::OnPrimSelectionChanged(const TArray<FString>& PrimPath)
{
	if (bUpdatingPrimSelection)
		return;

	if (!UsdStageActor)
		return;

	UE::FUsdStage UsdStage = static_cast<const AUsdStageActor*>(UsdStageActor)->GetUsdStage();
	SelectedPrimPath = PrimPath.Num() == 1 ? PrimPath[0] : TEXT("");

	// We don't need to check for actors and components in case we're just selecting the stage root
	// Note: This is also a temp fix that prevents an ensure: When we're switching to a new stage,
	// AUsdStageActor::LoadUsdStage calls AUsdStageActor::OpenUsdStage, which triggers OnStageChanged
	// and gets us here. Ideally this wouldn't happen at the same time as AUsdStageActor::LoadUsdStage
	// because we need the InfoCache to be complete at this point. Strangely though, the SlowTask.EnterProgressFrame
	// within AUsdStageActor::LoadUsdStage triggers a full slate tick right there, that calls us before
	// LoadUsdStage is complete... in the future I think we can fix this by changing our delegates from
	// AsyncTask(ENamedThreads::GameThread) to finishing up on the next tick instead, but for now
	// this will do
	const bool bIsRootSelection = PrimPath.Num() == 1 && PrimPath[0] == TEXT("/");

	// Original code goes into UUsdStageEditorSettings; as we haven't implemented it (yet!)
	// we don't really need to touch this code.
	// For reference, check the SUSDStage.cpp
	//const UUsdStageEditorSettings* Settings = GetDefault<UUsdStageEditorSettings>();
	if (/*Settings && Settings->bSelectionSynced &&*/ GEditor && !bIsRootSelection)
	{
		CurrentlySelectedActors.Reset();
		TGuardValue<bool> SelectionLoopGuard(bUpdatingViewportSelection, true);
		CurrentlySelectedActors = STheatreUsdStageImpl::SelectGeneratedComponentsAndActors(UsdStageActor, PrimPath);
	}
	
	if (UTheatreTimeline* TL = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TL->PrimSelectionChanged.Broadcast(SelectedPrimPath);
	}
	
	// --- ADDED: notify any listeners (e.g. the Details Panel) that the
	//            actor selection has changed.  CurrentlySelectedActors is
	//            fully populated at this point.
	OnTheatreSelectionChanged.Broadcast(CurrentlySelectedActors);
}

int32 STheatreOutliner::ComputePrimCount() const
{
	UE::FUsdStageWeak Stage = GetCurrentStage();
	if (!Stage)
	{
		return 0;
	}

	// Standard Theatre stage hierarchy (see plugin CLAUDE.md): /world/{scope}/{category}/...
	// Only count immediate children of these 6 category folders — one per placed asset —
	// not every Xformable prim nested inside a payload (a character rig alone can have
	// dozens of joint transforms, which is why an unscoped recursive count read ~128).
	static const TArray<FString> CategoryFolderNames = {
		TEXT("chr"), TEXT("prp"), TEXT("fol"), TEXT("env"), TEXT("cameras"), TEXT("lightrig")
	};

	int32 Count = 0;
	for (const UE::FUsdPrim& WorldCandidate : Stage.GetPseudoRoot().GetChildren())
	{
		if (WorldCandidate.GetName().ToString() != TEXT("world"))
		{
			continue;
		}

		for (const UE::FUsdPrim& ScopePrim : WorldCandidate.GetChildren())
		{
			for (const UE::FUsdPrim& CategoryPrim : ScopePrim.GetChildren())
			{
				if (!CategoryFolderNames.Contains(CategoryPrim.GetName().ToString()))
				{
					continue;
				}

				for (const UE::FUsdPrim& Child : CategoryPrim.GetChildren())
				{
					if (Child.IsA(TEXT("Xformable")))
					{
						++Count;
					}
				}
			}
		}
	}

	return Count;
}

UE::FUsdStageWeak STheatreOutliner::GetCurrentStage() const
{
	if (UsdStageActor)
	{
		return UsdStageActor->GetUsdStage();
	}

	return UE::FUsdStageWeak{};
}

AUsdStageActor* STheatreOutliner::GetStageActorOrCDO() const
{
	ensure(UsdStageActor);
	return(UsdStageActor);
}

#endif

#undef LOCTEXT_NAMESPACE
