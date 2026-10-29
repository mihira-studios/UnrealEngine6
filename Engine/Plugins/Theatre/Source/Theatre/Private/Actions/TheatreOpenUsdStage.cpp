// Fill out your copyright notice in the Description page of Project Settings.


#include "Actions/TheatreOpenUsdStage.h"

#include "USDStageActor.h"
#include "Statics/TheatreStageRefreshLibrary.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "Internationalization/Regex.h"
#include "Modules/ModuleManager.h"
#include "UsdWrappers/SdfLayer.h"


bool FTheatreOpenUsdStage::Execute()
{
	if (UsdStagePath.IsEmpty() || !FPaths::FileExists(UsdStagePath))
	{
		UE_LOG(LogTemp, Error, TEXT("USD file not found"));
		return false;
	}

	if (!GEditor)
	{
		UE_LOG(LogTemp, Error, TEXT("GEditor is not available"));
	}

	UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
	if (!EditorWorld)
	{
		UE_LOG(LogTemp, Error, TEXT("Editor World is not available"));
		return false;
	}

	//AUsdStageActor* UsdStage = nullptr;
	for (TActorIterator<AUsdStageActor> It(EditorWorld); It; ++It)
	{
		UsdStageActor = *It;
		break;
	}

	if (!UsdStageActor)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags |= RF_Transactional;
		UsdStageActor = EditorWorld->SpawnActor<AUsdStageActor>(AUsdStageActor::StaticClass(), FTransform::Identity, SpawnParams);
		if (!UsdStageActor)
		{
			return false;
		}
		//UsdStageActor->SetRenderContext("mtlx");
		UsdStageActor->SetMaterialPurpose("full");
		// Render or proxy geometry, per the top bar's "Show proxies" toggle.
		UsdStageActor->SetPurposesToLoad(UTheatreStageRefreshLibrary::GetPreferredPurposesToLoad());
	}

	// A scene root saved while inside a shot keeps that shot's lay layer above master (enter_shot adds it in memory,
	// exit_shot takes it out), and the shot's edits then shadow every Set Design edit to master. Outside a shot the
	// scene root never sublayers a shot, so drop any before opening. In memory: the layer is held here so the stage
	// opens this same object.
	UE::FSdfLayer SceneRoot;
	if (UsdStagePath.EndsWith(TEXT("_scene.usda")))
	{
		SceneRoot = UE::FSdfLayer::FindOrOpen(*UsdStagePath);
		if (SceneRoot)
		{
			const FRegexPattern LaySublayer(TEXT("_lay_v\\d+\\.usda$"));	// not *_lay_vNNN_edits.usda
			TArray<FString> SubLayers = SceneRoot.GetSubLayerPaths();
			const int32 Removed = SubLayers.RemoveAll([&LaySublayer](const FString& Path)
			{
				FRegexMatcher Matcher(LaySublayer, Path);
				return Matcher.FindNext();
			});
			if (Removed > 0)
			{
				SceneRoot.SetSubLayerPaths(SubLayers);
				UE_LOG(LogTemp, Warning, TEXT("Theatre: dropped %d stale shot sublayer(s) from %s"), Removed, *UsdStagePath);
			}
		}
	}

	UsdStageActor->Modify();
	UsdStageActor->SetRootLayer(UsdStagePath);

	return true;
}
