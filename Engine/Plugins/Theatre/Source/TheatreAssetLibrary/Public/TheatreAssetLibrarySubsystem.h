// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 29/10/2025

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TheatreAssetLibrarySubsystem.generated.h"


struct FTheatreAssetDefinitionHolder;
struct FTheatreAssetCategory;
struct FTheatreAssetType;
struct FTheatreAsset;

DECLARE_MULTICAST_DELEGATE_OneParam(FAssetSelectionListChangedDelegate, TArray<TSharedPtr<struct FTheatreAssetDefinition>> /*Asset*/);


UCLASS()
class THEATREASSETLIBRARY_API UTheatreAssetLibrarySubsystem : public UEditorSubsystem
{
	GENERATED_BODY()
	
public:
	
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void RebuildAssetLibrary();

	TArray<FTheatreAssetType> GetProjectAssets() const { return ProjectAssetList; }
	TArray<FTheatreAssetType> GetGlobalAssets() const { return GlobalAssetList; }

	TArray<FString> GetAssetTypes() const {return AssetTypes;};
	TMap<FString, TArray<FString>> GetAssetCategories() const {return AssetCategories;};
	TArray<FTheatreAsset> GetAssetsForCategory(const FString& AssetCategory) const;

	FSimpleDelegate& GetOnAssetsListUpdated() { return OnAssetsListUpdated; }

	UTexture2D* GetFallbackThumbnailTexture() const { return FallbackThumbnailTexture; }

protected:

	void OnSettingsChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);

protected:
	
	TArray<FTheatreAssetType> ProjectAssetList;
	TArray<FTheatreAssetType> GlobalAssetList;

	TMap<FString, TArray<FString>> AssetCategories;
	TArray<FString> AssetTypes;
	TArray<FTheatreAsset> CategoryAssetList;

	UPROPERTY()
	UTexture2D* FallbackThumbnailTexture = nullptr;

private:
	
	FSimpleDelegate OnAssetsListUpdated;	
};
