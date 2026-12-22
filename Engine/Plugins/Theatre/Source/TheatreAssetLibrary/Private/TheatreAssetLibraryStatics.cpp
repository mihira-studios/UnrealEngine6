// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreAssetLibraryStatics.h"
#include <USDStageActor.h>
#include "IPythonScriptPlugin.h"
#include "Python.h"
#include "Interfaces/IPluginManager.h"
#include "TheatreAssetDefinition.h"
#include "TheatreStatics.h"
#include <USDClassesModule.h>

void UTheatreAssetLibraryStatics::AddUSDStage(const AUsdStageActor& BaseStage, const FTheatreAssetDefinition& Asset, const FTransform& SpawnTransform)
{
	UTheatreStatics::AddAssetToStage(&BaseStage, Asset.Type.ToString(), Asset.Category.ToString(), Asset.DisplayName.ToString(), SpawnTransform.GetLocation());
}
