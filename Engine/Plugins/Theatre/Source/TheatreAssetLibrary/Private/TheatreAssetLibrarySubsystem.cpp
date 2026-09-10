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
#include "Engine/Texture2D.h"
#include "TheatreStatics.h"

void UTheatreAssetLibrarySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	
	//On settings changed we want to automatically refresh asset library
	UTheatreAssetLibrarySettings* Settings = UTheatreAssetLibrarySettings::StaticClass()->GetDefaultObject<UTheatreAssetLibrarySettings>();
	Settings->OnSettingChanged().AddUObject(this, &UTheatreAssetLibrarySubsystem::OnSettingsChanged);
	
	FallbackThumbnailTexture = FImageUtils::ImportFileAsTexture2D(Settings->SourceFilesPath.Path / "FallbackThumbnail.png");

	// Before RebuildAssetLibrary, and independent of it: the kit is plugin-local content, so it must
	// be available even when the rebuild below fails outright (bad JSON, catalog down, T: absent).
	LoadBlockoutKitThumbnails();

	RebuildAssetLibrary();
}

void UTheatreAssetLibrarySubsystem::Deinitialize()
{
	ProjectAssetList.Empty();
}

void UTheatreAssetLibrarySubsystem::RebuildAssetLibrary()
{
	// --- Fill the project categories array from the catalog.
	// --- There is no global asset list: global assets have been dropped as a concept.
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

	RebuildDerivedCatalogIndices();

	OnAssetsListUpdated.ExecuteIfBound();
}

void UTheatreAssetLibrarySubsystem::RebuildDerivedCatalogIndices()
{
	// NOTE (pre-existing, deliberately left alone): AssetTypes and AssetCategories are never
	// Empty()'d here, so a refresh that returns a smaller catalog leaves stale keys behind. Real
	// bug, but out of scope for the blockout-kit work - behaviour is preserved verbatim from the
	// code this was extracted out of.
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
}

TMap<FString, TArray<FString>> UTheatreAssetLibrarySubsystem::GetAssetCategories() const
{
	TMap<FString, TArray<FString>> Merged = AssetCategories;

	// The kit key is added unconditionally, even when the catalog map is empty because
	// RebuildAssetLibrary bailed on a parse failure. That is the whole point of merging here.
	const TArray<FString> KitTypes = BlockoutKit.GetTypeNames();
	if (KitTypes.Num() > 0)
	{
		// Union rather than assign, on the vanishing chance the catalog ever ships a real category
		// literally named "dprims" - the kit's types are added to it, not over it.
		//
		// THE KEY IS WHAT MATTERS; THE VALUE LIST IS DOCUMENTATION OF INTENT, NOT A DEPENDENCY. The
		// sole caller (STheatreAssetLibrary::BuildCategoryMenu) does GetAssetCategories().GetKeys()
		// and drops the values, and GetAssetsForCategory() resolves types from the raw
		// AssetCategories member rather than from this merged map. The types are still filled in so
		// the kit's entry has the same shape as a catalog entry - do not build on it as if something
		// downstream consumed it.
		TArray<FString>& Types = Merged.FindOrAdd(FTheatreBlockoutKit::CategoryName());
		for (const FString& KitType : KitTypes)
		{
			Types.AddUnique(KitType);
		}
	}

	return Merged;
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

	// Append (not replace) the synthetic kit rows. Reads no catalog state, so this holds with the
	// catalog service unreachable and T: unmounted.
	if (AssetCategory == FTheatreBlockoutKit::CategoryName())
	{
		for (const FTheatreAsset& KitRow : BlockoutKit.GetRows())
		{
			FTheatreAsset Row = KitRow;

			// Patch in the subsystem-owned thumbnail. The kit struct deliberately never holds a
			// UTexture2D - see the KitThumbnails ownership note in the header.
			if (const TObjectPtr<UTexture2D>* Thumbnail = KitThumbnails.Find(Row.DisplayName))
			{
				Row.AssetPreview = *Thumbnail;
			}
			else
			{
				Row.AssetPreview = FallbackThumbnailTexture;
			}

			Assets.Add(MoveTemp(Row));
		}
	}

	return Assets;
}

bool UTheatreAssetLibrarySubsystem::IsBlockoutKitAsset(const FString& Type, const FString& Category, const FString& ItemName) const
{
	return BlockoutKit.Contains(Type, Category, ItemName);
}

FString UTheatreAssetLibrarySubsystem::GetBlockoutKitItemSourceDir(const FString& ItemName) const
{
	return BlockoutKit.GetItemSourceDir(ItemName);
}

void UTheatreAssetLibrarySubsystem::LoadBlockoutKitThumbnails()
{
	KitThumbnails.Reset();

	for (const FTheatreAsset& Row : BlockoutKit.GetRows())
	{
		// Row.DisplayName is the kit item NAME (the identifier), not the human label - see the
		// field-inversion note in TheatreBlockoutKit.cpp.
		const FString ThumbnailPath = BlockoutKit.GetItemThumbnailPath(Row.DisplayName);
		if (ThumbnailPath.IsEmpty())
		{
			continue;
		}

		// Plain PNG through the same loader the catalog thumbnails use. No .uasset, no import step.
		if (UTexture2D* Texture = FImageUtils::ImportFileAsTexture2D(ThumbnailPath))
		{
			// NO AddToRoot(). The UPROPERTY map below IS the ownership - see its header comment.
			KitThumbnails.Add(Row.DisplayName, Texture);
		}
		else
		{
			// Not fatal: GetAssetsForCategory falls back to FallbackThumbnailTexture.
			UE_LOG(LogTemp, Warning, TEXT("BlockoutKit: failed to load thumbnail '%s' for item '%s'."),
				*ThumbnailPath, *Row.DisplayName);
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UTheatreAssetLibrarySubsystem::SetCatalogForTesting(const TArray<FTheatreAssetType>& InProjectAssets)
{
	ProjectAssetList = InProjectAssets;
	AssetTypes.Empty();
	AssetCategories.Empty();
	RebuildDerivedCatalogIndices();
}
#endif

void UTheatreAssetLibrarySubsystem::OnSettingsChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == "SourceFilesPath")
	{
		RebuildAssetLibrary();
	}
}
