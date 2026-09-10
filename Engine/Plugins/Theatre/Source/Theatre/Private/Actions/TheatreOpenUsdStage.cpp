// Fill out your copyright notice in the Description page of Project Settings.


#include "Actions/TheatreOpenUsdStage.h"

#include "USDStageActor.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "Modules/ModuleManager.h"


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
		UsdStageActor->SetPurposesToLoad(1);
	}

	UsdStageActor->Modify();
	UsdStageActor->SetRootLayer(UsdStagePath);

	return true;
}
