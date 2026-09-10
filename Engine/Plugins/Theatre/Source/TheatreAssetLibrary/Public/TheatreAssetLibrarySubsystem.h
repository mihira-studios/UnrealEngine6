// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 29/10/2025

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TheatreAssetDefinition.h"
#include "TheatreBlockoutKit.h"
#include "TheatreAssetLibrarySubsystem.generated.h"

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

	TArray<FString> GetAssetTypes() const {return AssetTypes;};

	/**
	 * Category -> contributing asset types, for the shelf's category chips.
	 *
	 * Returns the CATALOG map merged with the Blockout Primitives Kit's synthetic
	 * FTheatreBlockoutKit::CategoryName() key. Moved out of the header (it used to be an inline
	 * one-liner) so the merge has somewhere to live; it already returned by value, so no caller
	 * changed.
	 *
	 * The merge happens HERE and in GetAssetsForCategory, deliberately NOT in
	 * RebuildAssetLibrary - see the header comment on FTheatreBlockoutKit for the three reasons.
	 * The short version: the shelf's blockout category must survive a catalog outage and a
	 * disconnected T: drive.
	 */
	TMap<FString, TArray<FString>> GetAssetCategories() const;

	TArray<FTheatreAsset> GetAssetsForCategory(const FString& AssetCategory) const;

	FSimpleDelegate& GetOnAssetsListUpdated() { return OnAssetsListUpdated; }

	UTexture2D* GetFallbackThumbnailTexture() const { return FallbackThumbnailTexture; }

	/**
	 * True when (Type, Category, ItemName) identifies a Blockout Kit item rather than a catalog
	 * asset. ItemName is the shelf row's DisplayName - see the field-inversion note in
	 * TheatreBlockoutKit.cpp. Used by the drop path to decide whether to send blockout kwargs.
	 */
	bool IsBlockoutKitAsset(const FString& Type, const FString& Category, const FString& ItemName) const;

	/** Absolute directory holding a kit item's .usda, or empty for a non-kit item. */
	FString GetBlockoutKitItemSourceDir(const FString& ItemName) const;

#if WITH_DEV_AUTOMATION_TESTS
	/**
	 * Test-only seam: install a catalog snapshot without going near Python, HTTP or the T: drive,
	 * so the kit-independence tests can assert against an EMPTY and a POPULATED catalog
	 * deterministically. Rebuilds the derived AssetTypes/AssetCategories exactly as
	 * RebuildAssetLibrary does after a successful parse.
	 */
	void SetCatalogForTesting(const TArray<FTheatreAssetType>& InProjectAssets);
#endif

protected:

	void OnSettingsChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);

	/** Loads the kit's thumbnail PNGs into KitThumbnails. Called once from Initialize(). */
	void LoadBlockoutKitThumbnails();

	/** Rebuilds AssetTypes/AssetCategories from ProjectAssetList. Shared by the rebuild and the test seam. */
	void RebuildDerivedCatalogIndices();

protected:

	// There is no GlobalAssetList counterpart: global assets were never populated (the list was only
	// ever emptied on Deinitialize) and have since been dropped as a concept. The header switch's
	// right-hand segment that used to select them now selects the Blockout Primitives kit.
	TArray<FTheatreAssetType> ProjectAssetList;

	TMap<FString, TArray<FString>> AssetCategories;
	TArray<FString> AssetTypes;
	TArray<FTheatreAsset> CategoryAssetList;

	/** Plugin-local blockout primitives. Reads its kit.json lazily, once. Owns no UObject. */
	FTheatreBlockoutKit BlockoutKit;

	UPROPERTY()
	UTexture2D* FallbackThumbnailTexture = nullptr;

	/**
	 * Kit item name -> its thumbnail texture. UPROPERTY-OWNED, NEVER AddToRoot()'d - this is the
	 * single ownership rule for kit thumbnails and it is not a style preference.
	 *
	 * STheatreAssetLibrary::ClearTextureResources() calls RemoveFromRoot() over every texture in
	 * CurrentAssets on each category switch and at panel teardown. On a never-rooted,
	 * UPROPERTY-held texture that is a harmless no-op set-removal. Had the provider rooted its own
	 * textures instead, the widget would unroot them underneath it and they would be collected
	 * while still on screen. Same discipline as FallbackThumbnailTexture above, which the widget
	 * already hands out and already "unroots" harmlessly.
	 *
	 * A TMap rather than the plain TArray it could be: the map is equally GC-visible (TObjectPtr
	 * values in a UPROPERTY container are traced) and doubles as the by-name lookup the accessor
	 * needs, so there is only one container to keep in sync instead of two.
	 */
	UPROPERTY()
	TMap<FString, TObjectPtr<UTexture2D>> KitThumbnails;

private:
	
	FSimpleDelegate OnAssetsListUpdated;	
};
