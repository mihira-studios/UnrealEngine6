// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Animation/AnimInstance.h"
#include "Data/FoleyDataBank.h"
#include "TheatreStageSettings.generated.h"

/**
 * 
 */
UCLASS(Config=Theatre, DefaultConfig, DisplayName = "Theatre Stage Settings")
class THEATRE_API UTheatreStageSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:

	static const UTheatreStageSettings& Get()
	{
		return *UTheatreStageSettings::StaticClass()->GetDefaultObject<UTheatreStageSettings>();
	}
	
	virtual FName GetCategoryName() const override final { return TEXT("Theatre"); }
	
	UPROPERTY(EditAnywhere, Config, Category = Preview)
	FDirectoryPath RootPath;

	// Root of the on-disk UE-content packages tree for shows (NOT the USD publish tree in
	// RootPath). The standalone Theatre shell repoints its /Game mount to
	// <PackagesRoot>/<MVL_PROJECT>/Content so the plugin's hardcoded /Game/sequences/... paths
	// resolve to a show's real sequence/shot data assets. See B1 in TheatreEditorRun.cpp.
	// NOTE: the launcher reads this value via the "Theatre" config hierarchy, not
	// GetDefault<UTheatreStageSettings>(), because TheatreEditorLauncher must not link the
	// Theatre plugin module (see TheatreEditorLauncher.Build.cs). This UPROPERTY is the schema
	// + editor-UI + config source of truth.
	UPROPERTY(EditAnywhere, Config, Category = Preview)
	FDirectoryPath PackagesRoot;

	UPROPERTY(EditAnywhere, Config, Category = Simulation)
	TSubclassOf<UAnimInstance> SimulationAnimBlueprintClass;
	
	UPROPERTY(EditAnywhere, Config, Category = Audio)
	TSoftObjectPtr<UFoleyDataBank> DefaultFoleyDataBank;
	
};
