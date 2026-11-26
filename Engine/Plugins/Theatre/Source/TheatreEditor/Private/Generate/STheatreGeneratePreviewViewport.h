// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "EditorViewportClient.h"
#include "SEditorViewport.h"

class AUsdStageActor;
class FPreviewScene;
class FAdvancedPreviewScene;
class UStaticMeshComponent;

/** The Generate It viewport's view modes (doc 135 s6: Lit / Unlit / Wireframe). */
enum class ETheatreGeneratePreviewMode : uint8
{
	Lit,
	Unlit,
	Wireframe,
};

/** Camera only: no selection, no gizmo, nothing a click could edit. */
class FTheatreGeneratePreviewClient : public FEditorViewportClient
{
public:
	FTheatreGeneratePreviewClient(FPreviewScene& InPreviewScene, const TSharedRef<SEditorViewport>& InWidget);

	virtual void ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY) override {}
	virtual FLinearColor GetBackgroundColor() const override;

	/** No motion blur (an orbiting preview smears). Exposure and Lumen stay as the mesh editor has them. */
	void ApplyStableShowFlags()
	{
		EngineShowFlags.SetMotionBlur(false);
	}
};

/**
 * The Generate It window's viewport: ONE version's draft layer, in its OWN preview world.
 *
 * ISOLATION FROM THE USER'S OPEN STAGE (doc 135 s6: "must never open, modify or sublayer the user's open stage"). Every
 * point below is load-bearing; read them before changing how the actor is spawned or loaded.
 *  1. Own world. An FPreviewScene builds an EWorldType::EditorPreview world (non-transactional here, so nothing in it
 *     enters the undo buffer). The level editor's world, its stage actor and its stage are never looked up, let alone
 *     touched. Theatre's "every editor stage actor" hooks (TheatreSceneFormat, TheatreSync, TheatrePrevizPins) all
 *     filter on EWorldType::Editor.
 *  2. Own stage. The AUsdStageActor opens the draft layer as its ROOT layer: a different root layer = a different
 *     UsdStage (the stage cache keys on it). Nothing is sublayered into anything, nothing is authored: the actor's
 *     edit target is the draft and this widget never edits. Layers the draft references (kit dprim crates) may be the
 *     same Sdf layer objects the user's stage uses - read-only sharing; nothing here writes a layer.
 *  3. No OnActorLoaded. Spawned with bTemporaryEditorActor (= AActor::bIsEditorPreviewActor), so
 *     AUsdStageActor::PostRegisterAllComponents returns BEFORE it broadcasts the static AUsdStageActor::OnActorLoaded.
 *     That event is how Theatre's outliner VM store (TheatreUsdOutlinerViewModels), the outliner, the layer-stack
 *     view, the matte view, the level environment, the scene-camera guard and FTheatreModule attach to "the" stage
 *     actor: several of them do NOT filter by world, so without this the outliner would re-bind to the draft. The
 *     stage is then loaded explicitly with SetRootLayer, which does not broadcast it (only PostRegisterAllComponents
 *     and a Concert path do).
 *  4. The flip side of 3: a preview actor does not unload on unregister, so this widget unloads and closes the stage
 *     itself (ClearStage, and in the destructor) before the world goes.
 */
class STheatreGeneratePreviewViewport : public SEditorViewport
{
public:
	SLATE_BEGIN_ARGS(STheatreGeneratePreviewViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreGeneratePreviewViewport() override;

	/**
	 * Show LayerPath (an absolute .usda path). Same layer already shown = no-op unless bForceReload. False with
	 * OutError when the file is missing or the stage did not open; the view is then empty.
	 */
	bool ShowLayer(const FString& LayerPath, bool bForceReload, FString& OutError);

	/** Unload and close the shown stage (releases its layers, e.g. before the work area is deleted). */
	void ClearStage();

	/** The layer currently shown; empty when none. */
	const FString& GetShownLayer() const { return ShownLayer; }

	void SetMode(ETheatreGeneratePreviewMode InMode);
	ETheatreGeneratePreviewMode GetMode() const { return Mode; }

	/** The scale figure (doc 135 s6), stood beside the asset: the blockout kit's Manny (lead 2026-11-26: "get the manny
	 *  from our dprims in there"), or the 180 cm cylinder + sphere when the kit's Manny cannot be loaded. */
	void SetFigureVisible(bool bVisible);
	bool IsFigureVisible() const { return bFigureVisible; }

	/** Fit the asset (and the figure, when shown) in view. Also re-stands the figure beside the asset. */
	void Frame();

	/** World bounds of everything the stage generated; invalid (IsValid == 0) when nothing is shown. */
	FBox ComputeAssetBounds() const;

protected:
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;

private:
	AUsdStageActor* GetOrSpawnStageActor();
	/** A preview-only stage actor (same isolation flags as the draft's), unattached to any layer yet. */
	AUsdStageActor* SpawnPreviewStageActor();
	/** Loads the kit's manny.usda into its OWN stage actor (never the draft's, so the asset's bounds stay the asset's). */
	bool CreateMannyFigure();
	static FBox ComputeActorBounds(const AUsdStageActor* Actor);
	void CreateFigure();
	void PlaceFigure(const FBox& AssetBox);

	TSharedPtr<FAdvancedPreviewScene> PreviewScene;
	TSharedPtr<FTheatreGeneratePreviewClient> Client;
	TWeakObjectPtr<AUsdStageActor> StageActor;
	/** The scale figure: a 155 cm body + a 25 cm head = 180 cm. Kept alive by the preview scene (AddComponent). */
	TWeakObjectPtr<UStaticMeshComponent> FigureBody;
	TWeakObjectPtr<UStaticMeshComponent> FigureHead;
	/** The kit Manny, when it loaded (then FigureBody / FigureHead are never made). */
	TWeakObjectPtr<AUsdStageActor> MannyActor;
	/** Manny's bounds with the actor at the origin, measured once after loading: places his feet and near side. */
	FBox MannyLocalBox = FBox(ForceInit);
	FString ShownLayer;
	ETheatreGeneratePreviewMode Mode = ETheatreGeneratePreviewMode::Lit;
	bool bFigureVisible = true;
};
