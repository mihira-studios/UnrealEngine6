// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class AUsdStageActor;
class UMaterial;
class UPrimitiveComponent;
class FTheatreMatteViewExtension;

/**
 * Matte View (ADR 65, build-plan phase 5): a viewport toggle that draws every slot as a flat ID colour,
 * a preview of which objects get a matte layer in the render, and in which colour.
 *
 * Every primitive under a chr/prp/env slot renders custom depth with a stencil value: the tag's palette
 * GlobalIndex (1..N), or 255 for an untagged slot. A post-process material (built in code, so there is
 * no asset to ship) maps stencil -> palette colour after tonemapping, so the swatch shows exactly as
 * authored: tagged = its colour, untagged slot = dim grey, everything else = black. Where non-slot
 * geometry is in front, the custom depth test hides the slot behind it.
 *
 * Applies to every view of the editor (the VCam streams the same viewport). Off by default and not
 * persisted. Game-thread only. Toggle: viewport toolbar, or the console `Theatre.MatteView [0|1]`.
 */
class FTheatreMatteView
{
public:
	static void Startup();
	static void Shutdown();

	static bool IsEnabled();
	static void SetEnabled(bool bEnable);
	static void Toggle() { SetEnabled(!IsEnabled()); }

private:
	FTheatreMatteView();
	~FTheatreMatteView();

	void Enable(bool bEnable);
	void RequestRefresh();
	bool TickRefresh(float DeltaTime);
	/** Stamp every slot primitive's stencil; restore those no longer under a slot. */
	void Refresh();
	void RestoreAll();
	void BindStageActors();
	void UnbindStageActors();
	UMaterial* GetOrCreateMaterial();

	bool bEnabled = false;
	TSharedPtr<FTheatreMatteViewExtension, ESPMode::ThreadSafe> ViewExtension;
	TStrongObjectPtr<UMaterial> Material;

	struct FOriginal
	{
		bool bRenderCustomDepth = false;
		int32 Stencil = 0;
	};
	/** Primitives this view has stamped, with what they had before, so turning it off puts them back. */
	TMap<TWeakObjectPtr<UPrimitiveComponent>, FOriginal> Stamped;

	struct FBoundStage
	{
		TWeakObjectPtr<AUsdStageActor> Stage;
		FDelegateHandle PrimChanged;
		FDelegateHandle StageChanged;
	};
	TArray<FBoundStage> BoundStages;

	FDelegateHandle TagsChangedHandle;
	FDelegateHandle ActorLoadedHandle;
	FTSTicker::FDelegateHandle PendingRefresh;

	static TUniquePtr<FTheatreMatteView> Instance;
	friend struct TDefaultDelete<FTheatreMatteView>;
};
