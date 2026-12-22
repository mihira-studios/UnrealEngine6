// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"
#include "TheatreAssetDefinition.generated.h"

class UTexture2D;


struct FTheatreAssetDefinition : public TSharedFromThis<FTheatreAssetDefinition>
{
	FTheatreAssetDefinition() {}
	FTheatreAssetDefinition(FFilePath FilePath, FText Name, FText InCategory) : DisplayName(Name), Category(InCategory), SourceFile(FilePath) {}

	FString UID;

	FText DisplayName;

	FText Category;						//TODO:: Switch with FName and hold a list of Name to Category text pairs

	TArray<FName> Tags;

	FName Type;

	TSoftObjectPtr<UObject> Asset;

	FVector Bounds = FVector(100.f);

	UTexture2D* AssetPreviewThumbnail = nullptr;

	FFilePath SourceFile;
	
};

struct FTheatreAssetDefinitionHolder : public TSharedFromThis<FTheatreAssetDefinitionHolder>
{
	TArray<TSharedPtr<FTheatreAssetDefinition>> Assets;
};


USTRUCT()
struct FTheatreAsset
{
	GENERATED_BODY()

	UPROPERTY()
	FString DisplayName;

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FVector Bounds = FVector(100.0f);

	UPROPERTY()
	TArray<FString> Tags;

	UPROPERTY()
	FString Type;

	UPROPERTY()
	FString Category;

	/**
	 * Absolute path of the catalog thumbnail PNG, as theatre_py's listing computes it
	 * (<dir of the asset's layer>/<DisplayName>.png). Empty from an older theatre_py that does not send
	 * it - UTheatreAssetLibrarySubsystem::ResolveThumbnailPath then derives the same path through
	 * GetAssetPath, once per asset. Empty on blockout kit rows, which carry their own texture.
	 */
	UPROPERTY()
	FString ThumbnailPath;

	/**
	 * Where the asset's layer was found, as theatre_py's listing reports it: "published" (on T:), "local" (only in
	 * this machine's project tree, UTheatreStageSettings::RootPath) or "missing" (catalogued, on neither - shown
	 * greyed out with "Generate It" instead of a drag). Empty from an older theatre_py, which dropped everything
	 * not on T: itself, so empty reads as published. Empty on blockout kit rows (always placeable).
	 */
	UPROPERTY()
	FString Availability;

	bool IsMissingOnDisk() const { return Availability == TEXT("missing"); }
	bool IsLocalOnly() const { return Availability == TEXT("local"); }

	FFilePath SourceFile;

	TSoftObjectPtr<UObject> Asset;

	UTexture2D* AssetPreview = nullptr;
};


USTRUCT()
struct FTheatreAssetCategory
{
	GENERATED_BODY()

	UPROPERTY()
	FString Category;

	UPROPERTY()
	TArray<FTheatreAsset> Assets;
};


USTRUCT()
struct FTheatreAssetType
{
	GENERATED_BODY()

	UPROPERTY()
	FString AssetTypeName;

	UPROPERTY()
	TArray<FTheatreAssetCategory> Categories;

	FTheatreAssetCategory GetCategory(const FString& CategoryName) const
	{
		for (const FTheatreAssetCategory& Cat : Categories)
		{
			if (Cat.Category == CategoryName)
				return Cat;
		}

		return FTheatreAssetCategory();
	}
};
