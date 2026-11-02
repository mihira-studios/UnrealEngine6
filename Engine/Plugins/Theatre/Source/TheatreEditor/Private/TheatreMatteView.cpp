// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreMatteView.h"

#include "TheatreTagPalette.h"
#include "TheatreTagRegistry.h"

#include "Components/PrimitiveComponent.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreMatteView, Log, All);

TUniquePtr<FTheatreMatteView> FTheatreMatteView::Instance;

namespace TheatreMatteViewImpl
{
	/** Stencil for a slot that has no tag. Tagged slots use their palette GlobalIndex (1..N). */
	constexpr int32 UntaggedStencil = 255;

	/** A palette index that can be stamped and looked up: 1..254 (0 = no slot, 255 = untagged). */
	static bool IsStencilIndex(int32 Index)
	{
		return Index >= 1 && Index < UntaggedStencil;
	}

	FString Float3(const FLinearColor& Colour)
	{
		return FString::Printf(TEXT("float3(%.5f, %.5f, %.5f)"), Colour.R, Colour.G, Colour.B);
	}

	/** sRGB 0..1 as authored: the material runs after tonemapping, where scene colour is display-encoded. */
	FLinearColor Display(const FColor& SRGB)
	{
		return FLinearColor(SRGB.R / 255.f, SRGB.G / 255.f, SRGB.B / 255.f);
	}

	/** The custom-node body: stencil -> palette colour, with the palette baked in from the JSON. */
	FString BuildHlsl()
	{
		const FTheatreTagPalette& Palette = FTheatreTagPalette::Get();
		// The palette caps itself at MaxColours (1..254); still never trust an index into the table or the stencil.
		int32 MaxIndex = 0;
		for (const FTheatreTagColour& Colour : Palette.GetAll())
		{
			if (IsStencilIndex(Colour.GlobalIndex))
			{
				MaxIndex = FMath::Max(MaxIndex, Colour.GlobalIndex);
			}
		}

		TArray<FString> Table;
		Table.Init(Float3(FLinearColor::Black), MaxIndex + 1);
		for (const FTheatreTagColour& Colour : Palette.GetAll())
		{
			if (IsStencilIndex(Colour.GlobalIndex))
			{
				Table[Colour.GlobalIndex] = Float3(Display(Colour.SRGB));
			}
			else
			{
				UE_LOG(LogTheatreMatteView, Warning, TEXT("Colour %s has index %d, outside the stencil range; shown as untagged."), *Colour.Key, Colour.GlobalIndex);
			}
		}
		// Untagged: the palette grey at its opacity, over the black background.
		const FLinearColor Untagged = Display(Palette.GetUntaggedLinear().ToFColorSRGB()) * Palette.GetUntaggedOpacity();

		return FString::Printf(TEXT(
			"static const float3 Palette[%d] = { %s };\n"
			"float S = round(Stencil.r);\n"
			"// Stencil is written only where the slot's custom depth is drawn, which ignores other geometry;\n"
			"// a slot hidden behind non-slot geometry is masked by comparing against scene depth.\n"
			"if (S < 0.5 || CustomDepth.r > SceneDepth.r * 1.001 + 1.0) { return float3(0, 0, 0); }\n"
			"int I = (int)S;\n"
			"if (I < %d) { return Palette[I]; }\n"
			"return %s;\n"),
			Table.Num(), *FString::Join(Table, TEXT(", ")), Table.Num(), *Float3(Untagged));
	}
}

/** Adds the matte material to every post-processed view while Matte View is on (game thread). */
class FTheatreMatteViewExtension : public FSceneViewExtensionBase
{
public:
	FTheatreMatteViewExtension(const FAutoRegister& AutoRegister)
		: FSceneViewExtensionBase(AutoRegister)
	{
	}

	TWeakObjectPtr<UMaterial> Material;

	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override {}
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override {}
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override
	{
		// Same call the composition-graph capture makes from SetupView: final settings are already
		// resolved by now, and the renderer reads the blendable list later. Views without State
		// (thumbnails) are skipped by OverrideBlendableSettings itself.
		UMaterial* Resolved = Material.Get();
		if (Resolved && InViewFamily.EngineShowFlags.PostProcessing)
		{
			Resolved->OverrideBlendableSettings(InView, 1.f);
		}
	}

protected:
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override
	{
		return Material.IsValid();
	}
};

static FAutoConsoleCommand GTheatreMatteViewCommand(
	TEXT("Theatre.MatteView"),
	TEXT("Toggle Matte View (slots drawn in their colour-tag ID colour). Optional argument: 1 = on, 0 = off."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreMatteView::SetEnabled(Args.Num() > 0 ? FCString::Atoi(*Args[0]) != 0 : !FTheatreMatteView::IsEnabled());
	}));

void FTheatreMatteView::Startup()
{
	if (!Instance.IsValid() && GEditor)
	{
		Instance.Reset(new FTheatreMatteView());
	}
}

void FTheatreMatteView::Shutdown()
{
	Instance.Reset();
}

bool FTheatreMatteView::IsEnabled()
{
	return Instance.IsValid() && Instance->bEnabled;
}

void FTheatreMatteView::SetEnabled(bool bEnable)
{
	if (Instance.IsValid())
	{
		Instance->Enable(bEnable);
	}
}

FTheatreMatteView::FTheatreMatteView()
{
	ViewExtension = FSceneViewExtensions::NewExtension<FTheatreMatteViewExtension>();
}

FTheatreMatteView::~FTheatreMatteView()
{
	Enable(false);
	ViewExtension.Reset();
	Material.Reset();
}

void FTheatreMatteView::Enable(bool bEnable)
{
	if (bEnable == bEnabled)
	{
		return;
	}
	bEnabled = bEnable;

	if (bEnable)
	{
		// The stencil is only kept when custom depth runs in mode 3. Raising it re-registers every
		// component once (OnCustomDepthChanged), so it is done on first use, not at startup, and left
		// on afterwards rather than paying that hitch again on every toggle.
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.CustomDepth")))
		{
			if (CVar->GetInt() < 3)
			{
				CVar->Set(3, ECVF_SetByCode);
			}
		}

		if (FModuleManager::Get().IsModuleLoaded(TEXT("TheatreUsdOutlinerViewModels")))
		{
			TagsChangedHandle = FTheatreTagRegistry::Get().OnTagsChanged().AddRaw(this, &FTheatreMatteView::RequestRefresh);
		}
		ActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddLambda([this](AUsdStageActor*) { RequestRefresh(); });

		ViewExtension->Material = GetOrCreateMaterial();
		Refresh();
	}
	else
	{
		ViewExtension->Material.Reset();
		if (TagsChangedHandle.IsValid() && FModuleManager::Get().IsModuleLoaded(TEXT("TheatreUsdOutlinerViewModels")))
		{
			FTheatreTagRegistry::Get().OnTagsChanged().Remove(TagsChangedHandle);
		}
		TagsChangedHandle.Reset();
		AUsdStageActor::OnActorLoaded.Remove(ActorLoadedHandle);
		ActorLoadedHandle.Reset();
		if (PendingRefresh.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(PendingRefresh);
			PendingRefresh.Reset();
		}
		UnbindStageActors();
		RestoreAll();
	}
	UE_LOG(LogTheatreMatteView, Log, TEXT("Matte View %s (%d primitives stamped)."), bEnable ? TEXT("on") : TEXT("off"), Stamped.Num());
}

void FTheatreMatteView::RequestRefresh()
{
	// Coalesced to the next tick: tag changes arrive from inside a store broadcast, and a resync
	// reports one OnPrimChanged per prim.
	if (bEnabled && !PendingRefresh.IsValid())
	{
		PendingRefresh = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FTheatreMatteView::TickRefresh));
	}
}

bool FTheatreMatteView::TickRefresh(float /*DeltaTime*/)
{
	PendingRefresh.Reset();
	Refresh();
	return false;
}

void FTheatreMatteView::BindStageActors()
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World)
	{
		return;
	}
	BoundStages.RemoveAll([](const FBoundStage& Bound) { return !Bound.Stage.IsValid(); });
	for (TActorIterator<AUsdStageActor> It(World); It; ++It)
	{
		AUsdStageActor* Stage = *It;
		if (BoundStages.ContainsByPredicate([Stage](const FBoundStage& Bound) { return Bound.Stage.Get() == Stage; }))
		{
			continue;
		}
		// The stage actor rebuilds a prim's components on resync (payload load, asset swap) and
		// broadcasts OnPrimChanged after it has; the new components need stamping again.
		FBoundStage& Bound = BoundStages.AddDefaulted_GetRef();
		Bound.Stage = Stage;
		// Resyncs only: an info change (every gizmo-drag frame, every property edit) updates the existing
		// components in place and leaves their custom-depth stamp intact.
		Bound.PrimChanged = Stage->OnPrimChanged.AddLambda([this](const FString&, bool bResync)
		{
			if (bResync)
			{
				RequestRefresh();
			}
		});
		Bound.StageChanged = Stage->OnStageChanged.AddLambda([this]() { RequestRefresh(); });
	}
}

void FTheatreMatteView::UnbindStageActors()
{
	for (const FBoundStage& Bound : BoundStages)
	{
		if (AUsdStageActor* Stage = Bound.Stage.Get())
		{
			Stage->OnPrimChanged.Remove(Bound.PrimChanged);
			Stage->OnStageChanged.Remove(Bound.StageChanged);
		}
	}
	BoundStages.Reset();
}

void FTheatreMatteView::Refresh()
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!bEnabled || !World || !FModuleManager::Get().IsModuleLoaded(TEXT("TheatreUsdOutlinerViewModels")))
	{
		return;
	}
	BindStageActors();

	const FTheatreTagRegistry& Registry = FTheatreTagRegistry::Get();
	const FTheatreTagPalette& Palette = FTheatreTagPalette::Get();
	TSet<UPrimitiveComponent*> Current;
	int32 NumSlots = 0;

	for (TActorIterator<AUsdStageActor> It(World); It; ++It)
	{
		AUsdStageActor* Stage = *It;
		for (const FString& Slot : Registry.GetSlotPaths())
		{
			USceneComponent* SlotComponent = Stage->GetGeneratedComponent(Slot);
			if (!SlotComponent)
			{
				continue;	// unloaded payload, or not generated yet
			}
			++NumSlots;
			const FString* Key = Registry.GetTags().Find(Slot);
			const FTheatreTagColour* Colour = Key ? Palette.Find(*Key) : nullptr;
			const int32 Stencil = Colour && TheatreMatteViewImpl::IsStencilIndex(Colour->GlobalIndex)
				? Colour->GlobalIndex : TheatreMatteViewImpl::UntaggedStencil;

			TArray<USceneComponent*> Under;
			SlotComponent->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Under);
			Under.Add(SlotComponent);
			for (USceneComponent* Child : Under)
			{
				UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Child);
				if (!Primitive)
				{
					continue;
				}
				if (!Stamped.Contains(Primitive))
				{
					Stamped.Add(Primitive, FOriginal{Primitive->bRenderCustomDepth != 0, Primitive->CustomDepthStencilValue});
				}
				// Both setters are no-ops (no render-state update) when the value is unchanged.
				Primitive->SetRenderCustomDepth(true);
				Primitive->SetCustomDepthStencilValue(Stencil);
				Current.Add(Primitive);
			}
		}
	}

	// A primitive no longer under any slot (slot deleted, component moved) gets its own values back.
	for (auto StampedIt = Stamped.CreateIterator(); StampedIt; ++StampedIt)
	{
		UPrimitiveComponent* Primitive = StampedIt->Key.Get();
		if (!Primitive)
		{
			StampedIt.RemoveCurrent();	// regenerated by the stage actor; the new one is in Current
		}
		else if (!Current.Contains(Primitive))
		{
			Primitive->SetRenderCustomDepth(StampedIt->Value.bRenderCustomDepth);
			Primitive->SetCustomDepthStencilValue(StampedIt->Value.Stencil);
			StampedIt.RemoveCurrent();
		}
	}
	UE_LOG(LogTheatreMatteView, Verbose, TEXT("Refresh: %d slots, %d primitives stamped."), NumSlots, Stamped.Num());
}

void FTheatreMatteView::RestoreAll()
{
	for (const TPair<TWeakObjectPtr<UPrimitiveComponent>, FOriginal>& Pair : Stamped)
	{
		if (UPrimitiveComponent* Primitive = Pair.Key.Get())
		{
			Primitive->SetRenderCustomDepth(Pair.Value.bRenderCustomDepth);
			Primitive->SetCustomDepthStencilValue(Pair.Value.Stencil);
		}
	}
	Stamped.Reset();
}

UMaterial* FTheatreMatteView::GetOrCreateMaterial()
{
	if (Material.IsValid())
	{
		return Material.Get();
	}

	// Built in code rather than shipped as an asset: the palette is baked into the HLSL from the JSON,
	// so retuning a colour needs no content change. Compiles asynchronously; until it is ready the
	// renderer skips it and the view looks normal.
	UMaterial* NewMaterial = NewObject<UMaterial>(GetTransientPackage(), TEXT("TheatreMatteView"), RF_Transient);
	NewMaterial->MaterialDomain = MD_PostProcess;
	NewMaterial->BlendableLocation = BL_SceneColorAfterTonemapping;

	UMaterialExpressionCustom* Custom = NewObject<UMaterialExpressionCustom>(NewMaterial);
	Custom->Material = NewMaterial;
	Custom->Description = TEXT("Theatre matte");
	Custom->OutputType = CMOT_Float3;
	Custom->Code = TheatreMatteViewImpl::BuildHlsl();
	Custom->Inputs.Reset();
	NewMaterial->GetExpressionCollection().AddExpression(Custom);

	// Scene textures are wired in as real expressions, not read inside the HLSL, so the compiler
	// knows to bind them.
	const TPair<const TCHAR*, ESceneTextureId> Sources[] = {
		{TEXT("Stencil"), PPI_CustomStencil},
		{TEXT("CustomDepth"), PPI_CustomDepth},
		{TEXT("SceneDepth"), PPI_SceneDepth},
	};
	for (const TPair<const TCHAR*, ESceneTextureId>& Source : Sources)
	{
		UMaterialExpressionSceneTexture* Texture = NewObject<UMaterialExpressionSceneTexture>(NewMaterial);
		Texture->Material = NewMaterial;
		Texture->SceneTextureId = Source.Value;
		NewMaterial->GetExpressionCollection().AddExpression(Texture);

		FCustomInput& Input = Custom->Inputs.AddDefaulted_GetRef();
		Input.InputName = Source.Key;
		Input.Input.Connect(0, Texture);
	}

	NewMaterial->GetEditorOnlyData()->EmissiveColor.Connect(0, Custom);
	NewMaterial->PreEditChange(nullptr);
	NewMaterial->PostEditChange();

	Material.Reset(NewMaterial);
	return NewMaterial;
}
