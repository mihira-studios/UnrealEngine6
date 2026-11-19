// Copyright Mihira Visual Labs Pvt Ltd.

#include "Statics/TheatreSceneDataLibrary.h"

#include "Usd/TheatreSceneDataSave.h"

FString UTheatreSceneDataLibrary::ReloadShotSceneData(const FString& ShotName, bool& bOutReloaded)
{
	return TheatreSceneData::ReloadShotByName(ShotName, bOutReloaded);
}
