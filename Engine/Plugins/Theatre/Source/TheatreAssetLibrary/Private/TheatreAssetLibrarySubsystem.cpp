// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 29/10/2025


#include "TheatreAssetLibrarySubsystem.h"
#include "TheatreAssetDefinition.h"
#include "TheatreAssetLibrarySettings.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "JsonObjectConverter.h"

#include "ImageUtils.h"
#include "TheatreStatics.h"

void UTheatreAssetLibrarySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	
	//On settings changed we want to automatically refresh asset library
	UTheatreAssetLibrarySettings* Settings = UTheatreAssetLibrarySettings::StaticClass()->GetDefaultObject<UTheatreAssetLibrarySettings>();
	Settings->OnSettingChanged().AddUObject(this, &UTheatreAssetLibrarySubsystem::OnSettingsChanged);
	
	FallbackThumbnailTexture = FImageUtils::ImportFileAsTexture2D(Settings->SourceFilesPath.Path / "FallbackThumbnail.png");
	
	RebuildAssetLibrary();
}

void UTheatreAssetLibrarySubsystem::Deinitialize()
{
	ProjectAssetList.Empty();
	GlobalAssetList.Empty();
}

void UTheatreAssetLibrarySubsystem::RebuildAssetLibrary()
{
	// --- Try and fill the two project and global categories arrays
	// --- Skip global asset list for purposes of MVP -> right now, we don't have one.
	FString AssetDetails = UTheatreStatics::GetAssetDetails();
	AssetDetails.TrimStartAndEndInline();
	if (AssetDetails.Len() > 1)
	{
		TCHAR First = AssetDetails[0];
		TCHAR Last = AssetDetails[AssetDetails.Len() - 1];

		if ((First == '\'' && Last == '\'') || (First == '"' && Last == '"'))
		{
			AssetDetails = AssetDetails.Mid(1, AssetDetails.Len() - 2);
		}
	}
	
	FText FailReason;
	bool bOk = FJsonObjectConverter::JsonArrayStringToUStruct(AssetDetails, &ProjectAssetList, 0, 0, false, &FailReason);
	if (!bOk)
	{
		UE_LOG(LogTemp, Error, TEXT("Error occured in JSon string parsing: %s"), *FailReason.ToString());
		return;
	}

	for (const FTheatreAssetType& AssetType : ProjectAssetList)
	{
		AssetTypes.AddUnique(AssetType.AssetTypeName);
		for (const FTheatreAssetCategory& AssetCat : AssetType.Categories)
		{
			if (!AssetCategories.Contains(AssetCat.Category))
			{
				AssetCategories.Add(AssetCat.Category);
			}
			AssetCategories[AssetCat.Category].AddUnique(AssetType.AssetTypeName);
		}
	}
	
	OnAssetsListUpdated.ExecuteIfBound();
}

TArray<FTheatreAsset> UTheatreAssetLibrarySubsystem::GetAssetsForCategory(const FString& AssetCategory) const
{
	TArray<FTheatreAsset> Assets;
	const TArray<FString> ConnectedTypes = AssetCategories.FindRef(AssetCategory);

	for (const FString& Type : ConnectedTypes)
	{
		for (const FTheatreAssetType& AssetType : ProjectAssetList)
		{
			if (Type == AssetType.AssetTypeName)
			{
				for (const FTheatreAssetCategory& AssetCat : AssetType.Categories)
				{
					if (AssetCat.Category == AssetCategory)
						Assets.Append(AssetCat.Assets);
				}
			}
		}
	}

	return Assets;
}

void UTheatreAssetLibrarySubsystem::OnSettingsChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == "SourceFilesPath")
	{
		RebuildAssetLibrary();
	}
}
