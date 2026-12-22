// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreOutliner.h"

#include "TheatreUsdStageTreeView.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"
#include "UnrealUSDWrapper.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "Components/SkeletalMeshComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Modules/ModuleManager.h"
#include "Selection.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "Widgets/STheatreHeader.h"
#include "Widgets/STheatreSubHeaderStrip.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/STextBlock.h"
#include "SlateOptMacros.h"
#include "Systems/TheatreTimeline.h"

#define LOCTEXT_NAMESPACE "TheatreOutliner"

#if USE_USD_SDK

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

	if (Store.IsValid())
	{
		Store->OnBatch().Remove(StoreBatchHandle);
		Store->OnSelectionChanged().Remove(StoreSelectionHandle);
	}

	ClearStageActorDelegates();
}

void STheatreOutliner::Construct(const FArguments& InArgs)
{
	Store = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();

	OnActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddSP(SharedThis(this), &STheatreOutliner::AttachToStageActor);
	OnViewportSelectionChangedHandle = USelection::SelectionChangedEvent.AddSP(SharedThis(this), &STheatreOutliner::OnViewportSelectionChanged);
	StoreBatchHandle = Store->OnBatch().AddSP(SharedThis(this), &STheatreOutliner::HandleStoreBatch);
	StoreSelectionHandle = Store->OnSelectionChanged().AddSP(SharedThis(this), &STheatreOutliner::HandleStoreSelectionChanged);

	IUsdStageModule& UsdStageModule = FModuleManager::Get().LoadModuleChecked<IUsdStageModule>("UsdStage");
	// In the main USD plugin, the stage actor is stored on the UsdStageViewModel object.
	// However, we don't need to identically replicate the main plugin here, just what we need from it.
	UsdStageActor = UsdStageModule.FindUsdStageActor(IUsdClassesModule::GetCurrentWorld());

	// Weak capture (belt-and-braces on top of the destructor's Remove()): if this broadcast ever
	// races or outlives our teardown, Pin() fails and we no-op instead of touching freed memory.
	// Null-check GEditor before registering (symmetric with a normal shutdown): this widget can
	// be constructed while GEditor is not available, and dereferencing it here crashed.
	if (GEditor)
	{
		OnEditorCloseHandle = GEditor->OnEditorClose().AddLambda(
			[WeakThis = TWeakPtr<STheatreOutliner>(SharedThis(this))]()
			{
				if (TSharedPtr<STheatreOutliner> PinnedThis = WeakThis.Pin())
				{
					// Drop the tree view (and its FTheatreVmBinding) NOW, on the game thread,
					// ahead of general widget-destruction ordering during editor shutdown.
					PinnedThis->UsdStageTreeView.Reset();
				}
			}
		);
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
				// Collapses the whole Outliner dock panel (this card AND the Details panel below it,
				// which share one chip-dock panel). The header renders the Hide button only because
				// this delegate is bound - see STheatreHeader.
				.OnHideClicked(this, &STheatreOutliner::OnHideClicked)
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
					// The colour-tag chips lead the row; their column needs no label.
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SBox)
						.WidthOverride(UE::TheatreOutlinerColumns::TagColumnWidth)
					]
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

	CachedPrimCount = ComputePrimCount();
}

void STheatreOutliner::AttachToStageActor(AUsdStageActor* InUsdStageActor)
{
	if (UsdStageActor == InUsdStageActor)
		return;

	ClearStageActorDelegates();
	UsdStageActor = InUsdStageActor;
	SetupStageActorDelegates();

	// The VM module's own OnActorLoaded subscription (TheatreUsdOutlinerViewModels,
	// FTheatreUsdStageSync::Install, registered at module StartupModule — well before this
	// widget exists) runs first and has already resynced the store's tree for the new stage by
	// the time we get here, so a fresh read is safe (ADR-06 §A).
	CachedPrimCount = ComputePrimCount();
}

AUsdStageActor* STheatreOutliner::GetStageActor() const
{
	return UsdStageActor;
}

TArray<UE::FUsdPrim> STheatreOutliner::GetSelectedPrims() const
{
	TArray<UE::FUsdPrim> Prims;
	if (!UsdStageTreeView || !UsdStageActor)
	{
		return Prims;
	}

	UE::FUsdStage Stage = UsdStageActor->GetUsdStage();
	if (!Stage)
	{
		return Prims;
	}

	for (const FString& PrimPath : UsdStageTreeView->GetSelectedPrimPaths())
	{
		if (UE::FUsdPrim Prim = Stage.GetPrimAtPath(UE::FSdfPath(*PrimPath)))
		{
			Prims.Add(Prim);
		}
	}
	return Prims;
}

void STheatreOutliner::SetSelectedPrims(const TArray<UE::FUsdPrim>& NewSelection) const
{
	if (!UsdStageTreeView)
	{
		return;
	}

	TArray<FString> Paths;
	Paths.Reserve(NewSelection.Num());
	for (const UE::FUsdPrim& Prim : NewSelection)
	{
		Paths.Add(Prim.GetPrimPath().GetString());
	}
	UsdStageTreeView->SetSelectedPrimPaths(Paths);
}

FReply STheatreOutliner::OnHideClicked()
{
	// Re-query the bus every call and never cache it (see ITheatreViewportService): outside Theatre.exe
	// there is no chip dock and this degrades to a no-op. Id must stay in sync with the Outliner
	// descriptor in FTheatreEditorModule::TryMountOutlinerOverlay.
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetDockPanelOpen(FName(TEXT("TheatreOutliner")), false);
	}

	return FReply::Handled();
}

void STheatreOutliner::SetupStageActorDelegates()
{
	ClearStageActorDelegates();
	if (UsdStageActor)
	{
		OnActorDestroyedHandle = UsdStageActor->OnActorDestroyed.AddLambda(
			[WeakThis = TWeakPtr<STheatreOutliner>(SharedThis(this))]()
			{
				// Actor destruction broadcasts on the game thread, but capture weakly anyway so a
				// broadcast pending during our own teardown cannot run against a destroyed widget.
				if (TSharedPtr<STheatreOutliner> PinnedThis = WeakThis.Pin())
				{
					PinnedThis->ClearStageActorDelegates();
					PinnedThis->UsdStageActor = nullptr;
					PinnedThis->CachedPrimCount = PinnedThis->ComputePrimCount();
				}
			}
		);
	}
}

void STheatreOutliner::ClearStageActorDelegates()
{
	if (UsdStageActor)
	{
		UsdStageActor->OnActorDestroyed.Remove(OnActorDestroyedHandle);
	}
}

void STheatreOutliner::HandleStoreBatch(const TheatreVm::FBatch& Batch)
{
	bool bCountRelevant = false;
	for (const TheatreVm::FChange& Change : Batch.Changes)
	{
		if (Change.Type == TheatreVm::EChangeType::NodeAdded
			|| Change.Type == TheatreVm::EChangeType::NodeRemoved
			|| Change.Type == TheatreVm::EChangeType::NodeMoved
			|| Change.Type == TheatreVm::EChangeType::StoreReset)
		{
			bCountRelevant = true;
			break;
		}
	}

	if (bCountRelevant)
	{
		CachedPrimCount = ComputePrimCount();
	}
}

bool STheatreOutliner::RedirectSkeletalMeshActorSelection()
{
	// A viewport click on a character selects the WRONG ACTOR, and this redirects it to the right one.
	//
	// How AUsdStageActor builds a skinned asset: it creates the main generated actor for the asset prim
	// and then SPAWNS A SEPARATE SKELETAL-MESH ACTOR parented under it. Two actors, so the mesh can be
	// driven either by its own transform or by the parent prim's. Only the PARENT is bound to the USD
	// prim path; the child skeletal-mesh actor is not. So clicking the character selects the child, and
	// dragging the gizmo moves that child freely while the USD-bound parent stays where it was - the edit
	// never reaches USD, and the two drift apart.
	//
	// Fix: when the selection is a skeletal-mesh actor whose IMMEDIATE PARENT actor was generated from a
	// USD prim, select the parent and drop the child. Gated on the parent actually being USD-generated
	// (GetSourcePrimPath returns non-empty - it decays an actor to its root component, and the stage
	// actor binds actor and root component to the same prim), so a skeletal-mesh actor that is NOT part
	// of a USD asset is left completely alone.
	//
	// Returns true if it changed the editor selection. The SelectActor calls below re-fire
	// USelection::SelectionChangedEvent synchronously, re-entering this handler; that second pass finds
	// nothing left to redirect and proceeds normally with the corrected selection. bRedirectingSkeletalSelection
	// stops that from recursing further.
	if (bRedirectingSkeletalSelection || !GEditor || !UsdStageActor)
	{
		return false;
	}

	USelection* SelectedActors = GEditor->GetSelectedActors();
	if (!SelectedActors)
	{
		return false;
	}

	TArray<AActor*> Actors;
	SelectedActors->GetSelectedObjects<AActor>(Actors);

	// UP TO THE SLOT, BY PRIM PATH, SELECTED THE OUTLINER'S WAY (2026-11-17). The target is the OUTERMOST prim at or above the
	// asset root that CARRIES A PAYLOAD - the thing the artist placed (hero_1). One actor hop landed on the asset root - measured
	// on cor sc_05 sh001: "redirected to USD-generated parent 'manny_2' (prim '/world/sc_05/chr/hero_1/manny')" - so the gizmo moved
	// a prim inside the payload, its write-back put that prim's transform into the shot's edits, and the scene manifest carried it to
	// every other shot. Climbing ACTORS instead did not reach hero_1 either (same log after the build): the slot is not an actor of
	// its own. So walk the PRIM path, and select it with SelectGeneratedComponentsAndActors - the exact call an outliner click makes,
	// which never had this problem. No payload-carrying prim above (an unusual stage) keeps the one-hop parent prim.
	const UE::FUsdStage& Stage = UsdStageActor->GetUsdStage();
	TArray<FString> Paths;	// the whole corrected selection, as prim paths
	bool bRedirected = false;
	for (AActor* Actor : Actors)
	{
		if (!Actor)
		{
			continue;
		}

		// Detect a skeletal-mesh actor by whether it CARRIES one, NOT by its root component's type. The
		// spawned actor's root is a plain USceneComponent ('bhalla_0') with the skeletal component nested
		// beneath it, so a Cast<USkeletalMeshComponent>(GetRootComponent()) test never matches - verified
		// against a live click.
		TArray<USkeletalMeshComponent*> SkelComps;
		Actor->GetComponents<USkeletalMeshComponent>(SkelComps);
		AActor* ParentActor = SkelComps.Num() > 0 ? Actor->GetAttachParentActor() : nullptr;
		const FString ParentPath = ParentActor ? UsdStageActor->GetSourcePrimPath(ParentActor) : FString();
		if (ParentPath.IsEmpty())
		{
			// Not part of a USD skinned asset: kept as it is (a non-USD actor in a mixed Ctrl-click selection is dropped - the
			// outliner's selection call addresses prims only).
			const FString OwnPath = UsdStageActor->GetSourcePrimPath(Actor);
			if (!OwnPath.IsEmpty())
			{
				Paths.AddUnique(OwnPath);
			}
			continue;
		}

		FString SlotPath;
		if (Stage)
		{
			// The OUTERMOST payload-carrying prim, not the nearest: studio assets nest payloads (the dprims manny's asset root
			// payloads its look layer through the charType variant), so the nearest stopped on hero_1/manny again (2026-11-17 log:
			// "redirected to prim '/world/sc_05/chr/hero_1/manny' (the slot)"). The slot's payload is the outermost one.
			for (UE::FUsdPrim Prim = Stage.GetPrimAtPath(UE::FSdfPath(*ParentPath)); Prim && !Prim.IsPseudoRoot(); Prim = Prim.GetParent())
			{
				if (Prim.HasAuthoredPayloads())
				{
					SlotPath = Prim.GetPrimPath().GetString();	// keep climbing: a payload further up wins
				}
			}
		}
		const FString Target = SlotPath.IsEmpty() ? ParentPath : SlotPath;
		Paths.AddUnique(Target);
		bRedirected = true;
		UE_LOG(LogTemp, Display, TEXT("[selection] skeletal-mesh actor '%s' redirected to prim '%s'%s"),
			*Actor->GetName(), *Target, SlotPath.IsEmpty() ? TEXT(" (no payload-carrying prim above - one-hop parent)") : TEXT(" (the slot)"));
	}

	if (!bRedirected)
	{
		return false;
	}

	TGuardValue<bool> RecursionGuard(bRedirectingSkeletalSelection, true);
	STheatreUsdStageImpl::SelectGeneratedComponentsAndActors(UsdStageActor, Paths);
	return true;
}

void STheatreOutliner::OnViewportSelectionChanged(UObject* NewSelection)
{
	if (bIsPushingSelectionToViewport)
	{
		return;
	}

	// Correct a skinned-asset click BEFORE reading the selection: it rewrites the editor selection, which
	// both re-fires this handler with the corrected actors and moves the gizmo onto the USD-bound parent.
	if (RedirectSkeletalMeshActorSelection())
	{
		return;
	}

	if (!Store.IsValid() || !UsdStageActor)
	{
		return;
	}

	USelection* Selection = Cast<USelection>(NewSelection);
	if (!Selection)
	{
		return;
	}

	// Both selection sets matter. Selecting in the outliner puts the component in, a viewport click
	// puts the actor in, and either or both can be populated depending on the path. GetSourcePrimPath
	// accepts either, decaying an actor to its root component.
	TArray<USceneComponent*> AllSelectedComponents;
	Selection->GetSelectedObjects<USceneComponent>(AllSelectedComponents);

	TArray<const UObject*> SelectionObjects;
	for (USceneComponent* Component : AllSelectedComponents)
	{
		SelectionObjects.Add(Component);
	}

	if (USelection* ActorSelection = GEditor ? GEditor->GetSelectedActors() : nullptr)
	{
		TArray<AActor*> SelectedActors;
		ActorSelection->GetSelectedObjects<AActor>(SelectedActors);

		for (AActor* SelectedActor : SelectedActors)
		{
			SelectionObjects.Add(SelectedActor);
		}
	}

	if (SelectionObjects.Num() == 0)
	{
		// Nothing selected in the level -> clear selection in the outliner
		Store->SetSelection({}, ESelectionSource::ViewportSync);
		return;
	}

	// This walk only answers "which stage actor owns the selection", and it can only answer it for a
	// prim whose component lives inside the stage actor's own component hierarchy. A prim that was
	// given its own actor - every light, every camera - sits outside that hierarchy, so the walk
	// comes up empty for them. That is not a reason to treat the selection as nothing: the stage
	// actor already attached is the right thing to resolve against.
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

	if (!OwnerActor)
	{
		OwnerActor = UsdStageActor;
	}
	else if (OwnerActor != UsdStageActor)
	{
		AttachToStageActor(OwnerActor);
	}

	TArray<TheatreVm::FNodeId> Ids;
	for (const UObject* Object : SelectionObjects)
	{
		const FString FoundPrimPath = OwnerActor->GetSourcePrimPath(Object);
		if (!FoundPrimPath.IsEmpty())
		{
			const TheatreVm::FNodeId Id = Store->ResolveByPath(FoundPrimPath);
			if (Id != TheatreVm::InvalidNodeId)
			{
				Ids.AddUnique(Id);
			}
		}
	}

	Store->SetSelection(Ids, ESelectionSource::ViewportSync);
}

void STheatreOutliner::HandleStoreSelectionChanged(const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource Source)
{
	if (!Store.IsValid())
	{
		return;
	}

	TArray<FString> Paths;
	Paths.Reserve(Ids.Num());
	for (const TheatreVm::FNodeId Id : Ids)
	{
		if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(Id))
		{
			Paths.Add(Snapshot->Path);
		}
	}

	SelectedPrimPath = Paths.Num() == 1 ? Paths[0] : FString();

	// ADR-06 §D: ViewportSync is THIS panel's own outbound tag (OnViewportSelectionChanged,
	// above) — a notification carrying it is our own echo, so it is not pushed back into the
	// viewport. Every other source (User from the tree, Programmatic, StorePrune) is.
	if (Source != ESelectionSource::ViewportSync && UsdStageActor)
	{
		const bool bIsRootSelection = Paths.Num() == 1 && Paths[0] == TEXT("/");

		// Original code goes into UUsdStageEditorSettings; as we haven't implemented it (yet!)
		// we don't really need to touch this code.
		// For reference, check the SUSDStage.cpp
		//const UUsdStageEditorSettings* Settings = GetDefault<UUsdStageEditorSettings>();
		if (/*Settings && Settings->bSelectionSynced &&*/ GEditor && !bIsRootSelection)
		{
			// GEditor->SelectActor/SelectComponent synchronously re-fires
			// USelection::SelectionChangedEvent, reentering OnViewportSelectionChanged on the
			// SAME call stack — see bIsPushingSelectionToViewport's declaration for why this
			// guard (not VM provenance) is the correct fix for that hazard.
			TGuardValue<bool> SelectionLoopGuard(bIsPushingSelectionToViewport, true);
			CurrentlySelectedActors.Reset();
			CurrentlySelectedActors = STheatreUsdStageImpl::SelectGeneratedComponentsAndActors(UsdStageActor, Paths);
		}
	}

	if (GEditor)
	{
		if (UTheatreTimeline* TL = GEditor->GetEditorSubsystem<UTheatreTimeline>())
		{
			TL->PrimSelectionChanged.Broadcast(SelectedPrimPath);
		}
	}

	// --- notify any listeners (e.g. the Details Panel) that the actor selection has changed.
	//     CurrentlySelectedActors is fully populated at this point.
	OnTheatreSelectionChanged.Broadcast(CurrentlySelectedActors);
}

int32 STheatreOutliner::ComputePrimCount() const
{
	if (!Store.IsValid())
	{
		return 0;
	}

	// Standard Theatre stage hierarchy (see plugin CLAUDE.md): /world/{scope}/{category}/...
	// Only count immediate children of these 6 category folders — one per placed asset — not
	// every prim nested inside a payload (a character rig alone can have dozens of joint
	// transforms).
	//
	// KNOWN BEHAVIOR GAP (flagged in the migration step 6 report): the legacy pxr-native walk
	// additionally filtered to Child.IsA(TEXT("Xformable")) (UE::FUsdPrim's schema-inheritance
	// IsA). TheatreVm::FNodeSnapshot cannot express that — it stores the prim's own exact
	// TypeName only (ADR-03, frozen; no schema-ancestry bit). Rather than guess a hand-maintained
	// allow-list of Xformable-derived type names (silently wrong the day a new schema is added),
	// this count is the unfiltered immediate-child count of the six category folders instead — it
	// can overcount by any non-transform prim placed directly in one of them (expected to be
	// rare). Exact parity needs a new FNodeSnapshot bit; out of scope for this migration step.
	static const TArray<FName> CategoryFolderNames = {
		TEXT("chr"), TEXT("prp"), TEXT("fol"), TEXT("env"), TEXT("cameras"), TEXT("lightrig")
	};

	int32 Count = 0;
	TArray<TheatreVm::FNodeId> WorldCandidates;
	Store->GetChildren(Store->GetRoot(), WorldCandidates);
	for (const TheatreVm::FNodeId WorldId : WorldCandidates)
	{
		const TheatreVm::FNodeSnapshot* WorldSnapshot = Store->FindNode(WorldId);
		if (!WorldSnapshot || WorldSnapshot->Name != FName(TEXT("world")))
		{
			continue;
		}

		TArray<TheatreVm::FNodeId> ScopeIds;
		Store->GetChildren(WorldId, ScopeIds);
		for (const TheatreVm::FNodeId ScopeId : ScopeIds)
		{
			TArray<TheatreVm::FNodeId> CategoryIds;
			Store->GetChildren(ScopeId, CategoryIds);
			for (const TheatreVm::FNodeId CategoryId : CategoryIds)
			{
				const TheatreVm::FNodeSnapshot* CategorySnapshot = Store->FindNode(CategoryId);
				if (!CategorySnapshot || !CategoryFolderNames.Contains(CategorySnapshot->Name))
				{
					continue;
				}

				TArray<TheatreVm::FNodeId> AssetIds;
				Store->GetChildren(CategoryId, AssetIds);
				Count += AssetIds.Num();
			}
		}
	}

	return Count;
}

AUsdStageActor* STheatreOutliner::GetStageActorOrCDO() const
{
	ensure(UsdStageActor);
	return(UsdStageActor);
}

#endif

#undef LOCTEXT_NAMESPACE
