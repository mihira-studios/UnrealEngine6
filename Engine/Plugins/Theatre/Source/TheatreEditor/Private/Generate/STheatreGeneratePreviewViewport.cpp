// Copyright Mihira Visual Labs Pvt Ltd.

#include "Generate/STheatreGeneratePreviewViewport.h"

#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include "PreviewScene.h"
#include "AdvancedPreviewScene.h"
#include "USDStageActor.h"
#include "TheatreTransientAssetCache.h"
#include "TheatreAssetLibrarySubsystem.h"
#include "Editor.h"

// TheatreAssetLibraryLog.h is private to that module; the viewport logs under its own category.
DEFINE_LOG_CATEGORY_STATIC(LogTheatreGeneratePreview, Log, All);
#include "UsdWrappers/UsdStage.h"

namespace TheatreGeneratePreview
{
	/** The scale figure (doc 135 s6: "scale figure 180 cm"): a 155 cm body under a 25 cm head. */
	constexpr double FigureBodyHeightCm = 155.0;
	constexpr double FigureHeadDiameterCm = 25.0;
	constexpr double FigureBodyWidthCm = 45.0;	  // shoulder width, along X
	constexpr double FigureBodyDepthCm = 30.0;	  // along Y
	/** Gap between the asset's +Y face and the figure's near side. */
	constexpr double FigureGapCm = 60.0;

	/** Engine basic shapes are 100 cm across, pivot at the centre. */
	constexpr double BasicShapeSizeCm = 100.0;
}

FTheatreGeneratePreviewClient::FTheatreGeneratePreviewClient(FPreviewScene& InPreviewScene, const TSharedRef<SEditorViewport>& InWidget)
	// No mode tools passed: the client makes its own FAssetEditorModeManager, whose selection sets are its own, so
	// nothing done in this viewport can touch the level editor's selection.
	: FEditorViewportClient(/*InModeTools*/ nullptr, &InPreviewScene, InWidget)
{
	SetRealtime(true);	// the agent's parts land while the version builds: draw them as they arrive
	EngineShowFlags.SetGrid(true);
	EngineShowFlags.SetSelectionOutline(false);
	// Lead 2026-11-26: the flicker was first answered with fixed exposure + no eye adaptation + no Lumen, which read "too
	// dull" once the scene became the mesh editor's (sky light, HDRI). Back to the mesh editor's own settings; only motion
	// blur stays off. If the flicker returns with the sky in place, it is not the empty-world exposure / GI it looked like.
	ApplyStableShowFlags();
	ViewFOV = 45.f;
	// A three-quarter view from the front left, so the figure (stood on the asset's +Y side) reads to its right.
	const FVector Eye(-320.f, -260.f, 210.f);
	const FVector Aim(0.f, 0.f, 60.f);
	SetViewLocation(Eye);
	SetViewRotation((Aim - Eye).Rotation());
}

FLinearColor FTheatreGeneratePreviewClient::GetBackgroundColor() const
{
	// The canvas's viewport ground (#121218 .. #22232f): no style token for a 3D clear colour.
	return FLinearColor(FColor(0x17, 0x18, 0x21));
}

void STheatreGeneratePreviewViewport::Construct(const FArguments& InArgs)
{
	// Non-transactional: nothing spawned or loaded in this world is recorded in the editor's undo buffer.
	// FAdvancedPreviewScene, as the Static Mesh Editor (lead 2026-11-26: "give it a skylight, similar to the mesh editor"):
	// the user's Preview Scene Settings profile (HDRI sky light, sky sphere, directional light, floor). Read only: nothing
	// here edits the profile (it is shared with every asset editor); any future toggle must pass bDirect = true.
	PreviewScene = MakeShared<FAdvancedPreviewScene>(FPreviewScene::ConstructionValues()
		.SetCreateDefaultLighting(true)
		.SetTransactional(false)
		.ShouldSimulatePhysics(false));

	SEditorViewport::Construct(SEditorViewport::FArguments());
	CreateFigure();
	PlaceFigure(FBox(ForceInit));
}

STheatreGeneratePreviewViewport::~STheatreGeneratePreviewViewport()
{
	// Point 4 of the header: a preview actor never unloads itself on unregister, so unload while the world still exists.
	ClearStage();
	if (AUsdStageActor* Manny = MannyActor.Get())
	{
		Manny->Reset();
	}
	if (Client.IsValid())
	{
		Client->Viewport = nullptr;
	}
}

TSharedRef<FEditorViewportClient> STheatreGeneratePreviewViewport::MakeEditorViewportClient()
{
	Client = MakeShared<FTheatreGeneratePreviewClient>(*PreviewScene, SharedThis(this));
	return Client.ToSharedRef();
}

AUsdStageActor* STheatreGeneratePreviewViewport::GetOrSpawnStageActor()
{
	if (AUsdStageActor* Existing = StageActor.Get())
	{
		return Existing;
	}
	UWorld* World = PreviewScene.IsValid() ? PreviewScene->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}

	AUsdStageActor* Spawned = SpawnPreviewStageActor();
	StageActor = Spawned;
	return Spawned;
}

AUsdStageActor* STheatreGeneratePreviewViewport::SpawnPreviewStageActor()
{
	UWorld* World = PreviewScene.IsValid() ? PreviewScene->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	// = AActor::bIsEditorPreviewActor (LevelActor.cpp sets it from this flag before the components register): the stage
	// actor then skips its PostRegisterAllComponents load AND the static OnActorLoaded broadcast. See the header, point 3.
	Params.bTemporaryEditorActor = true;
	Params.bHideFromSceneOutliner = true;
	AUsdStageActor* Actor = World->SpawnActor<AUsdStageActor>(Params);
	if (Actor)
	{
		// Before SetRootLayer: the preview's generated assets go to the transient package, never to /Game (see
		// TheatreTransientAssetCache.h).
		TheatreTransientAssetCache::Apply(*Actor);
	}
	return Actor;
}

namespace TheatreGeneratePreview
{
	/**
	 * A skeletal mesh's TRUE box (its LOD0 vertices, bind pose) placed by the component's transform. Neither of UE's
	 * stored bounds is tight: runtime Bounds come from the physics asset / bones plus extensions, and GetImportedBounds
	 * is sphere-like (the kit Manny read Z -90 .. 271, 361 cm, for a ~180 cm body; lead 2026-11-26). Falls back to the
	 * imported bounds when the editor-side model is not there.
	 */
	FBox SkinnedMeshBox(const USkeletalMeshComponent& Component, const USkeletalMesh& Mesh)
	{
		const FTransform& ToWorld = Component.GetComponentTransform();
		FBox Box(ForceInit);
#if WITH_EDITOR
		if (const FSkeletalMeshModel* Model = Mesh.GetImportedModel(); Model && Model->LODModels.Num() > 0)
		{
			for (const FSkelMeshSection& Section : Model->LODModels[0].Sections)
			{
				for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
				{
					Box += ToWorld.TransformPosition(FVector(Vertex.Position));
				}
			}
		}
#endif
		return Box.IsValid ? Box : Mesh.GetImportedBounds().GetBox().TransformBy(ToWorld);
	}
}

FBox STheatreGeneratePreviewViewport::ComputeActorBounds(const AUsdStageActor* Actor)
{
	FBox Box(ForceInit);
	USceneComponent* Root = Actor ? Actor->GetRootComponent() : nullptr;
	if (!Root)
	{
		return Box;
	}
	TArray<USceneComponent*> Children;
	Root->GetChildrenComponents(/*bIncludeAllDescendants*/ true, Children);
	for (const USceneComponent* Child : Children)
	{
		const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Child);
		if (!Primitive || !Primitive->IsRegistered() || !Primitive->IsVisible())
		{
			continue;
		}
		// Skinned: the vertices' box (TheatreGeneratePreview::SkinnedMeshBox); UE's stored bounds are loose for them.
		const USkeletalMeshComponent* Skinned = Cast<USkeletalMeshComponent>(Primitive);
		const USkeletalMesh* Mesh = Skinned ? Skinned->GetSkeletalMeshAsset() : nullptr;
		Box += Mesh ? TheatreGeneratePreview::SkinnedMeshBox(*Skinned, *Mesh) : Primitive->Bounds.GetBox();
	}
	return Box;
}

bool STheatreGeneratePreviewViewport::CreateMannyFigure()
{
	const UTheatreAssetLibrarySubsystem* Library = GEditor ? GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>() : nullptr;
	const FString KitDir = Library ? Library->GetBlockoutKitItemSourceDir(TEXT("manny")) : FString();
	const FString MannyLayer = KitDir.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(KitDir / TEXT("manny.usda"));
	if (MannyLayer.IsEmpty() || !FPaths::FileExists(MannyLayer))
	{
		UE_LOG(LogTheatreGeneratePreview, Warning, TEXT("Generate It: the blockout kit's manny.usda was not found (%s); using the plain 180 cm figure."),
			MannyLayer.IsEmpty() ? TEXT("no kit item 'manny'") : *MannyLayer);
		return false;
	}
	AUsdStageActor* Actor = SpawnPreviewStageActor();
	if (!Actor)
	{
		return false;
	}
	// Opened read-only as this actor's own root layer: the kit file is never authored (nothing here edits a layer).
	Actor->SetRootLayer(MannyLayer);
	const FBox Box = Actor->GetBaseUsdStage() ? ComputeActorBounds(Actor) : FBox(ForceInit);
	if (!Box.IsValid)
	{
		UE_LOG(LogTheatreGeneratePreview, Warning, TEXT("Generate It: %s opened with nothing visible; using the plain 180 cm figure."), *MannyLayer);
		Actor->Reset();
		Actor->Destroy();
		return false;
	}
	MannyActor = Actor;
	MannyLocalBox = Box;	// the actor is at the origin here; used for framing only, never for placing him
	UE_LOG(LogTheatreGeneratePreview, Log, TEXT("Generate It: scale figure = kit Manny, %.1f cm tall (vertices), Z %.1f .. %.1f (%s)."),
		Box.GetSize().Z, Box.Min.Z, Box.Max.Z, *MannyLayer);
	return true;
}

bool STheatreGeneratePreviewViewport::ShowLayer(const FString& LayerPath, bool bForceReload, FString& OutError)
{
	OutError.Reset();
	if (LayerPath.IsEmpty())
	{
		ClearStage();
		return true;
	}

	const FString FullPath = FPaths::ConvertRelativePathToFull(LayerPath);
	if (!FPaths::FileExists(FullPath))
	{
		ClearStage();
		OutError = FString::Printf(TEXT("The version's draft layer is not on disk: %s"), *FullPath);
		return false;
	}

	AUsdStageActor* Actor = GetOrSpawnStageActor();
	if (!Actor)
	{
		OutError = TEXT("The preview world could not host a USD stage actor.");
		return false;
	}

	if (!bForceReload && FPaths::IsSamePath(ShownLayer, FullPath) && Actor->GetBaseUsdStage())
	{
		return true;
	}

	// Close what was shown (no-op when nothing was), then open the draft as THIS actor's root layer. Never a sublayer of
	// anything: the user's open stage is a different actor in a different world (header, points 1-2).
	Actor->Reset();
	Actor->SetRootLayer(FullPath);
	if (!Actor->GetBaseUsdStage())
	{
		ShownLayer.Reset();
		OutError = FString::Printf(TEXT("The draft layer did not open as a USD stage (the Output Log has the USD error): %s"), *FullPath);
		return false;
	}

	ShownLayer = FullPath;
	Frame();
	return true;
}

void STheatreGeneratePreviewViewport::ClearStage()
{
	if (AUsdStageActor* Actor = StageActor.Get())
	{
		Actor->Reset();	   // unload (generated components / assets released) + close the stage
	}
	ShownLayer.Reset();
	PlaceFigure(FBox(ForceInit));
	if (Client.IsValid())
	{
		Client->Invalidate();
	}
}

void STheatreGeneratePreviewViewport::SetMode(ETheatreGeneratePreviewMode InMode)
{
	Mode = InMode;
	if (!Client.IsValid())
	{
		return;
	}
	switch (Mode)
	{
	case ETheatreGeneratePreviewMode::Lit:       Client->SetViewMode(VMI_Lit); break;
	case ETheatreGeneratePreviewMode::Unlit:     Client->SetViewMode(VMI_Unlit); break;
	case ETheatreGeneratePreviewMode::Wireframe: Client->SetViewMode(VMI_Wireframe); break;
	}
	Client->ApplyStableShowFlags();	// a view-mode switch re-applies the mode's show flags
	Client->Invalidate();
}

void STheatreGeneratePreviewViewport::SetFigureVisible(bool bVisible)
{
	bFigureVisible = bVisible;
	if (AUsdStageActor* Manny = MannyActor.Get())
	{
		if (USceneComponent* Root = Manny->GetRootComponent())
		{
			Root->SetVisibility(bVisible, /*bPropagateToChildren*/ true);
		}
	}
	if (UStaticMeshComponent* Body = FigureBody.Get())
	{
		Body->SetVisibility(bVisible);
	}
	if (UStaticMeshComponent* Head = FigureHead.Get())
	{
		Head->SetVisibility(bVisible);
	}
	if (Client.IsValid())
	{
		Client->Invalidate();
	}
}

FBox STheatreGeneratePreviewViewport::ComputeAssetBounds() const
{
	return ShownLayer.IsEmpty() ? FBox(ForceInit) : ComputeActorBounds(StageActor.Get());
}

void STheatreGeneratePreviewViewport::Frame()
{
	const FBox AssetBox = ComputeAssetBounds();
	PlaceFigure(AssetBox);

	FBox FrameBox = AssetBox;
	if (bFigureVisible && MannyActor.IsValid())
	{
		// A nominal 180 cm body at his feet, not his measured box (see PlaceFigure: that box is not trustworthy yet).
		const FVector Feet = MannyActor->GetActorLocation();
		FrameBox += FBox(Feet + FVector(-40.0, -30.0, 0.0), Feet + FVector(40.0, 30.0, 180.0));
	}
	else if (bFigureVisible)
	{
		for (const TWeakObjectPtr<UStaticMeshComponent>& Part : { FigureBody, FigureHead })
		{
			if (const UStaticMeshComponent* Component = Part.Get())
			{
				FrameBox += Component->Bounds.GetBox();
			}
		}
	}
	if (!FrameBox.IsValid)
	{
		FrameBox = FBox(FVector(-100.0, -100.0, 0.0), FVector(100.0, 100.0, 180.0));
	}
	if (Client.IsValid())
	{
		Client->FocusViewportOnBox(FrameBox, /*bInstant*/ true);
		Client->Invalidate();
	}
}

void STheatreGeneratePreviewViewport::CreateFigure()
{
	using namespace TheatreGeneratePreview;
	if (!PreviewScene.IsValid())
	{
		return;
	}
	if (CreateMannyFigure())
	{
		SetFigureVisible(bFigureVisible);
		return;
	}
	UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (!Cylinder || !Sphere)
	{
		return;	// engine content missing: no figure (the toggle then does nothing; nothing else depends on it)
	}

	UStaticMeshComponent* Body = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Body->SetStaticMesh(Cylinder);
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetCastShadow(true);
	PreviewScene->AddComponent(Body, FTransform(FQuat::Identity, FVector::ZeroVector,
		FVector(FigureBodyWidthCm, FigureBodyDepthCm, FigureBodyHeightCm) / BasicShapeSizeCm));

	UStaticMeshComponent* Head = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Head->SetStaticMesh(Sphere);
	Head->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Head->SetCastShadow(true);
	PreviewScene->AddComponent(Head, FTransform(FQuat::Identity, FVector::ZeroVector,
		FVector(FigureHeadDiameterCm / BasicShapeSizeCm)));

	FigureBody = Body;
	FigureHead = Head;
	SetFigureVisible(bFigureVisible);
}

void STheatreGeneratePreviewViewport::PlaceFigure(const FBox& AssetBox)
{
	using namespace TheatreGeneratePreview;
	// Feet on the asset's lowest point, beside its +Y face; at the origin when nothing is shown.
	FVector Feet = FVector::ZeroVector;
	if (AssetBox.IsValid)
	{
		Feet = FVector(AssetBox.GetCenter().X, AssetBox.Max.Y + FigureGapCm + FigureBodyDepthCm * 0.5, AssetBox.Min.Z);
	}
	if (AUsdStageActor* Manny = MannyActor.Get())
	{
		// Placed by his ORIGIN, never his measured box: a character's origin is at its feet, and the box read 361 cm for
		// a ~180 cm Manny (lead 2026-11-26), so a box-based lift floated him. Feet on the asset's lowest point, centred
		// FigureGapCm + half a body depth off the asset's +Y face; at the world origin when nothing is shown.
		const FVector MannyFeet = AssetBox.IsValid
			? FVector(AssetBox.GetCenter().X, AssetBox.Max.Y + FigureGapCm + FigureBodyDepthCm * 0.5, AssetBox.Min.Z)
			: FVector::ZeroVector;
		Manny->SetActorLocation(MannyFeet);
		return;
	}
	if (UStaticMeshComponent* Body = FigureBody.Get())
	{
		Body->SetWorldLocation(Feet + FVector(0.0, 0.0, FigureBodyHeightCm * 0.5));
	}
	if (UStaticMeshComponent* Head = FigureHead.Get())
	{
		Head->SetWorldLocation(Feet + FVector(0.0, 0.0, FigureBodyHeightCm + FigureHeadDiameterCm * 0.5));
	}
}
