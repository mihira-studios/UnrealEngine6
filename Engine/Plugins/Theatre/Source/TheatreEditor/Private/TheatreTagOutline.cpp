// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreTagOutline.h"

#include "ITheatreViewportService.h"
#include "TheatreTagPalette.h"
#include "TheatreTagRegistry.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"

#include "Components/PrimitiveComponent.h"
#include "PrimitiveSceneProxy.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "HAL/IConsoleManager.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "USDPrimTwin.h"
#include "USDStageActor.h"
#include "EngineUtils.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreTagOutline, Log, All);

TUniquePtr<FTheatreTagOutline> FTheatreTagOutline::Instance;

// Diagnostic logging for the tag outline; off by default (Theatre.TagOutline.Debug 1 to enable).
static bool GTheatreTagOutlineDebug = false;
static FAutoConsoleVariableRef CVarTheatreTagOutlineDebug(
	TEXT("Theatre.TagOutline.Debug"), GTheatreTagOutlineDebug,
	TEXT("Log what the colour-tag selection outline finds on every refresh."));

/**
 * True only inside Theatre.exe. The launcher publishes its viewport service there and nowhere else, so inside the stock
 * UnrealEditor this stays false and the editor keeps its own selection colours and its own per-component selection flags.
 * Asked on every use, never cached at startup: this module can load before the launcher has published the service.
 */
static bool IsTheatreShell()
{
	return GetTheatreViewportService() != nullptr;
}

/** Writes the six spare outline colours and the purple base colour into every view (game thread). */
class FTheatreTagOutlineViewExtension : public FSceneViewExtensionBase
{
public:
	FTheatreTagOutlineViewExtension(const FAutoRegister& AutoRegister)
		: FSceneViewExtensionBase(AutoRegister)
	{
		const FLinearColor Base(FTheatreTagPalette::Get().GetUntaggedOutlineSRGB());
		BaseColour = Base;
		// Same derivation as UEditorStyleSettings::GetSubduedSelectionColor.
		FLinearColor Hsv = Base.LinearRGBToHSV();
		Hsv.G *= 0.55f;
		Hsv.B *= 0.8f;
		SubduedColour = Hsv.HSVToLinearRGB();
		for (FLinearColor& Colour : Spares)
		{
			Colour = BaseColour;
		}
	}

	/** Index 0..5 = outline colour index 2..7. */
	TStaticArray<FLinearColor, 6> Spares;

	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override {}
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override {}
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override
	{
		if (!IsTheatreShell())
		{
			return;	// stock UnrealEditor: Editor Preferences colours, untouched
		}
		InView.SelectionOutlineColor = BaseColour;
		InView.SubduedSelectionOutlineColor = SubduedColour;
		for (int32 Index = 0; Index < InView.AdditionalSelectionOutlineColors.Num() && Index < Spares.Num(); ++Index)
		{
			InView.AdditionalSelectionOutlineColors[Index] = Spares[Index];
		}
	}

private:
	FLinearColor BaseColour;
	FLinearColor SubduedColour;
};

namespace TheatreTagOutlineImpl
{
	using FComponentPrimPaths = TMap<const USceneComponent*, FString>;

	/**
	 * Component -> prim path for everything a stage generated, in ONE walk of its prim-twin tree.
	 * AUsdStageActor::GetSourcePrimPath searches the whole twin tree per call, so resolving a big
	 * selection through it (once per attach ancestor, per selected object) grew quadratically.
	 * The root twin is read through reflection because GetRootPrimTwin is not exported; if the
	 * property ever disappears the map is empty and FPrimResolver falls back to GetSourcePrimPath.
	 */
	static void BuildComponentPrimPaths(const AUsdStageActor& Stage, FComponentPrimPaths& Out)
	{
		static const FObjectProperty* RootTwinProperty =
			CastField<FObjectProperty>(AUsdStageActor::StaticClass()->FindPropertyByName(TEXT("RootUsdTwin")));
		UUsdPrimTwin* Root = RootTwinProperty ? Cast<UUsdPrimTwin>(RootTwinProperty->GetObjectPropertyValue_InContainer(&Stage)) : nullptr;
		if (!Root)
		{
			return;
		}
		const auto Add = [&Out](UUsdPrimTwin& Twin)
		{
			if (const USceneComponent* Component = Twin.SceneComponent.Get())
			{
				Out.Add(Component, Twin.PrimPath);
			}
		};
		Add(*Root);
		Root->Iterate(Add, /*bRecursive*/ true);
	}

	/** Per-refresh resolver over every stage actor in the object's world (not just the first). */
	struct FPrimResolver
	{
		struct FStage
		{
			AUsdStageActor* Actor = nullptr;
			FComponentPrimPaths Paths;
		};
		TMap<const UWorld*, TArray<FStage>> StagesByWorld;

		/** The prim path of a selected component or actor (nearest attach ancestor a stage knows), and its stage. */
		FString Resolve(const UObject* Object, AUsdStageActor*& OutStage)
		{
			OutStage = nullptr;
			const USceneComponent* Scene = Cast<USceneComponent>(Object);
			if (const AActor* Actor = Cast<AActor>(Object))
			{
				Scene = Actor->GetRootComponent();
			}
			const UWorld* World = Scene ? Scene->GetWorld() : nullptr;
			if (!World)
			{
				return FString();
			}
			TArray<FStage>* Stages = StagesByWorld.Find(World);
			if (!Stages)
			{
				Stages = &StagesByWorld.Add(World);
				for (TActorIterator<AUsdStageActor> It(const_cast<UWorld*>(World)); It; ++It)
				{
					FStage& Entry = Stages->AddDefaulted_GetRef();
					Entry.Actor = *It;
					BuildComponentPrimPaths(**It, Entry.Paths);
				}
			}
			for (FStage& Stage : *Stages)
			{
				for (const USceneComponent* It = Scene; It; It = It->GetAttachParent())
				{
					const FString* Path = Stage.Paths.Find(It);
					FString Fallback;
					if (!Path && Stage.Paths.IsEmpty())
					{
						Fallback = Stage.Actor->GetSourcePrimPath(It);
						Path = Fallback.IsEmpty() ? nullptr : &Fallback;
					}
					if (Path)
					{
						OutStage = Stage.Actor;
						return *Path;
					}
				}
			}
			return FString();
		}
	};
}

void FTheatreTagOutline::Startup()
{
	if (!Instance.IsValid() && GEditor)
	{
		Instance.Reset(new FTheatreTagOutline());
	}
}

void FTheatreTagOutline::Shutdown()
{
	Instance.Reset();
}

FTheatreTagOutline::FTheatreTagOutline()
{
	ViewExtension = FSceneViewExtensions::NewExtension<FTheatreTagOutlineViewExtension>();
	KeepAlive = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FTheatreTagOutline::TickKeepAlive), 0.25f);

	SelectionChangedHandle = USelection::SelectionChangedEvent.AddRaw(this, &FTheatreTagOutline::OnSelectionChanged);
	SelectObjectHandle = USelection::SelectObjectEvent.AddRaw(this, &FTheatreTagOutline::OnSelectionChanged);
	TagsChangedHandle = FTheatreTagRegistry::Get().OnTagsChanged().AddRaw(this, &FTheatreTagOutline::RequestRefresh);
	// The stage actor regenerates components on resync (asset swap, reload), which drops their index;
	// any structural batch re-stamps on the next tick, after the stage actor has rebuilt them.
	StoreBatchHandle = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm()->OnBatch().AddLambda(
		[this](const TheatreVm::FBatch& Batch)
		{
			for (const TheatreVm::FChange& Change : Batch.Changes)
			{
				if (Change.Type != TheatreVm::EChangeType::FieldsChanged)
				{
					RequestRefresh();
					return;
				}
			}
		});
}

FTheatreTagOutline::~FTheatreTagOutline()
{
	USelection::SelectionChangedEvent.Remove(SelectionChangedHandle);
	USelection::SelectObjectEvent.Remove(SelectObjectHandle);
	if (FModuleManager::Get().IsModuleLoaded(TEXT("TheatreUsdOutlinerViewModels")))
	{
		FTheatreUsdOutlinerViewModelsModule& VmModule = FTheatreUsdOutlinerViewModelsModule::Get();
		VmModule.GetTagRegistry().OnTagsChanged().Remove(TagsChangedHandle);
		VmModule.GetStageVm()->OnBatch().Remove(StoreBatchHandle);
	}
	if (PendingRefresh.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PendingRefresh);
	}
	FTSTicker::GetCoreTicker().RemoveTicker(KeepAlive);
	ResetApplied();
	ViewExtension.Reset();
}

void FTheatreTagOutline::OnSelectionChanged(UObject* /*Object*/)
{
	RequestRefresh();
}

void FTheatreTagOutline::RequestRefresh()
{
	// Coalesce: a single click fires several selection events, and tag changes arrive from inside a
	// store broadcast. One refresh on the next tick sees the settled state.
	if (!PendingRefresh.IsValid())
	{
		PendingRefresh = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FTheatreTagOutline::TickRefresh));
	}
}

bool FTheatreTagOutline::TickRefresh(float /*DeltaTime*/)
{
	PendingRefresh.Reset();
	Refresh();
	return false;
}

void FTheatreTagOutline::ResetApplied()
{
	for (const FAppliedPrimitive& Entry : Applied)
	{
		if (UPrimitiveComponent* Primitive = Entry.Primitive.Get())
		{
			// Proxy only. UPrimitiveComponent::SetSelectionOutlineColorIndex also sets the component's
			// bWantsEditorEffects and never clears it, and every later render-state rebuild (Matte View
			// stamping custom depth, for one) then draws the primitive as selected even when it is not.
			if (Primitive->SceneProxy)
			{
				Primitive->SceneProxy->SetSelectionOutlineColorIndex_GameThread(0);
			}
			Primitive->PushSelectionToProxy();	// back to the engine's own parent/individual state
		}
	}
	Applied.Reset();
}

void FTheatreTagOutline::Refresh()
{
	if (!GEditor || !ViewExtension.IsValid())
	{
		return;
	}

	ResetApplied();

	if (!IsTheatreShell())
	{
		return;	// stock UnrealEditor: the engine's own outline, nothing re-flagged
	}
	if (!bSpareColoursEnabled)
	{
		// The spare colours are ignored (all drawn in the selection colour) unless this is on. Set here, not at startup,
		// so the stock editor's value is never changed.
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Viewport.EnableSelectionOutlineColors")))
		{
			CVar->Set(1, ECVF_SetByCode);
		}
		bSpareColoursEnabled = true;
	}

	// Selected slots: every selected component inside a chr/prp/env slot of a stage actor. The
	// Outliner selects the slot's generated component; a viewport click selects a mesh inside it.
	TMap<FString, AUsdStageActor*> SelectedSlots;
	int32 NumSelected = 0;
	// Both selections count: the Outliner selects the slot's actor, a viewport click selects a
	// mesh component (whose owner is a prim actor inside the slot, e.g. the SkelRoot's).
	TheatreTagOutlineImpl::FPrimResolver Resolver;
	const auto Consider = [&SelectedSlots, &NumSelected, &Resolver](UObject* Object)
	{
		++NumSelected;
		if (!Object || Cast<AUsdStageActor>(Object))
		{
			return;
		}
		AUsdStageActor* Stage = nullptr;
		const FString PrimPath = Resolver.Resolve(Object, Stage);
		const FString Slot = FTheatreTagPalette::GetSlotPath(PrimPath);
		UE_CLOG(GTheatreTagOutlineDebug, LogTheatreTagOutline, Display, TEXT("  selected %s (%s): prim '%s' -> slot '%s'"),
			*Object->GetName(), *Object->GetClass()->GetName(), *PrimPath, *Slot);
		if (Stage && !Slot.IsEmpty())
		{
			SelectedSlots.Add(Slot, Stage);
		}
	};
	if (USelection* Components = GEditor->GetSelectedComponents())
	{
		for (FSelectionIterator It(*Components); It; ++It)
		{
			Consider(*It);
		}
	}
	if (USelection* Actors = GEditor->GetSelectedActors())
	{
		for (FSelectionIterator It(*Actors); It; ++It)
		{
			Consider(*It);
		}
	}
	UE_CLOG(GTheatreTagOutlineDebug, LogTheatreTagOutline, Display, TEXT("Refresh: %d selected, %d slots, %d registry tags."),
		NumSelected, SelectedSlots.Num(), FTheatreTagRegistry::Get().GetTags().Num());

	const FTheatreTagRegistry& Registry = FTheatreTagRegistry::Get();
	const FTheatreTagPalette& Palette = FTheatreTagPalette::Get();
	TArray<FString> SpareKeys;	// distinct tag keys, in slot order; position + 2 = outline index

	for (const TPair<FString, AUsdStageActor*>& Pair : SelectedSlots)
	{
		const FString Key = Registry.FindKeyForPrim(Pair.Key);
		const FTheatreTagColour* Colour = Key.IsEmpty() ? nullptr : Palette.Find(Key);
		UE_CLOG(GTheatreTagOutlineDebug, LogTheatreTagOutline, Display, TEXT("  slot %s: tag '%s'%s"), *Pair.Key, *Key, Colour ? TEXT("") : TEXT(" (untagged -> purple)"));
		if (!Colour)
		{
			continue;	// untagged: index 0, Theatre purple
		}
		int32 Spare = SpareKeys.IndexOfByKey(Key);
		if (Spare == INDEX_NONE)
		{
			if (SpareKeys.Num() >= 6)
			{
				UE_LOG(LogTheatreTagOutline, Verbose, TEXT("More than 6 tag colours selected; %s outlined in the default colour."), *Pair.Key);
				continue;
			}
			Spare = SpareKeys.Add(Key);
			ViewExtension->Spares[Spare] = Colour->Linear;
		}

		USceneComponent* SlotComponent = Pair.Value->GetGeneratedComponent(Pair.Key);
		if (!SlotComponent)
		{
			UE_CLOG(GTheatreTagOutlineDebug, LogTheatreTagOutline, Display, TEXT("  slot %s: no generated component"), *Pair.Key);
			continue;
		}
		// The whole slot is selected, so every primitive under it is outlined in its colour,
		// whatever the engine's own per-component selection flags say.
		TArray<USceneComponent*> Under;
		SlotComponent->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Under);
		Under.Add(SlotComponent);
		int32 NumPrimitives = 0;
		for (USceneComponent* Child : Under)
		{
			if (UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Child))
			{
				// Proxy only (see ResetApplied); ApplyParentSelection sends the index below and re-sends it 4x/s.
				Applied.Add({Primitive, static_cast<uint8>(Spare + 2)});
				++NumPrimitives;
				UE_CLOG(GTheatreTagOutlineDebug, LogTheatreTagOutline, Display, TEXT("    %s (%s): proxy %s, parentSel %d, indivSel %d -> index %d"),
					*Primitive->GetName(), *Primitive->GetClass()->GetName(), Primitive->SceneProxy ? TEXT("yes") : TEXT("NO"),
					Primitive->SceneProxy ? Primitive->SceneProxy->IsParentSelected() : -1,
					Primitive->SceneProxy ? Primitive->SceneProxy->IsIndividuallySelected() : -1, Spare + 2);
			}
		}
		UE_CLOG(GTheatreTagOutlineDebug && NumPrimitives == 0, LogTheatreTagOutline, Display, TEXT("  slot %s: no primitive components under %s"), *Pair.Key, *SlotComponent->GetName());
	}

	ApplyParentSelection();
}

void FTheatreTagOutline::ApplyParentSelection()
{
	// The outline pass reads a primitive's colour index ONLY when it is "parent selected"; an
	// individually selected primitive is always drawn in colour 0 (SceneHitProxyRendering.cpp,
	// GetEditorSelectionStencilValue). Theatre selects the slot's components individually, so a
	// tagged, selected primitive is re-flagged as parent-selected: same outline, but in its colour.
	//
	// The colour index is re-sent too: a NEW proxy starts at index 0 (FPrimitiveSceneProxy ctor) and does not copy the
	// component's SelectionOutlineColorIndex. Anything that rebuilds render state (Matte View's custom-depth stamping,
	// r.CustomDepth re-registering every component, a material change) would otherwise turn the outline purple.
	for (const FAppliedPrimitive& Entry : Applied)
	{
		UPrimitiveComponent* Primitive = Entry.Primitive.Get();
		if (Primitive && Primitive->SceneProxy)
		{
			Primitive->SceneProxy->SetSelectionOutlineColorIndex_GameThread(Entry.ColourIndex);
			Primitive->SceneProxy->SetSelection_GameThread(/*bInParentSelected*/ true, /*bInIndividuallySelected*/ false);
		}
	}
}

bool FTheatreTagOutline::TickKeepAlive(float /*DeltaTime*/)
{
	// The engine re-pushes its own selection state (selection events, render-state rebuilds), which
	// would put an outline back to colour 0. Cheap to repeat: a handful of proxies, a few times a second.
	if (!Applied.IsEmpty())
	{
		ApplyParentSelection();
	}
	return true;
}
