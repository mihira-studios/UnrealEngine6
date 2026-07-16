// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 04/11/2025

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "TheatreAssetLibrarySettings.generated.h"


UCLASS(Config = Theatre, DefaultConfig, DisplayName = "Theatre Asset Library Settings")
class THEATREASSETLIBRARY_API UTheatreAssetLibrarySettings : public UDeveloperSettings
{
	GENERATED_BODY()
	
public:

	virtual FName GetCategoryName() const override final { return TEXT("Theatre"); }
	
	UPROPERTY(EditAnywhere, Config, Category = Preview)
	FDirectoryPath SourceFilesPath;

};
