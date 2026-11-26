// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 29/10/2025

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "Containers/Ticker.h"
#include "TheatreAssetDefinition.h"
#include "TheatreBlockoutKit.h"
#include "TheatreAssetLibrarySubsystem.generated.h"

DECLARE_MULTICAST_DELEGATE_OneParam(FAssetSelectionListChangedDelegate, TArray<TSharedPtr<struct FTheatreAssetDefinition>> /*Asset*/);

class FTheatreThumbnailCache;


UCLASS()
class THEATREASSETLIBRARY_API UTheatreAssetLibrarySubsystem : public UEditorSubsystem
{
	GENERATED_BODY()
	
public:
	
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/**
	 * Refresh the catalog listing. CACHE FIRST: installs theatre_py's last cached listing at once (no network,
	 * no T:), then starts a background fetch and polls it from an FTSTicker; the fresh listing replaces the shown
	 * one only if it differs (hash of its JSON), so an unchanged refresh rebuilds nothing.
	 *
	 * Falls back to the old synchronous fetch_assets when theatre_py lacks fetch_assets_cached / _begin (an older
	 * theatre_py: the dispatch raises "unknown command"). A call while a background fetch is running is ignored.
	 * Also forgets every loaded thumbnail, so the refresh button re-reads changed PNGs.
	 */
	void RebuildAssetLibrary();

	/** True while a background listing fetch is being polled. */
	bool IsCatalogRefreshInFlight() const { return FetchPollHandle.IsValid(); }

	/** The last refresh's failure, one line; empty after a successful refresh. Shown by the shelf as a notice. */
	const FString& GetLastCatalogRefreshError() const { return LastCatalogRefreshError; }

	/** True once any listing (cached or fetched) has been installed this session. */
	bool HasCatalogListing() const { return bHasInstalledListing; }

	/**
	 * Absolute thumbnail PNG path for a CATALOG row: Asset.ThumbnailPath when theatre_py sent it, else the path
	 * the shelf always derived (GetAssetPath's directory + DisplayName.png) - a Python call, made once per asset
	 * and memoized, and only when a tile for it is generated. Empty for a row with no DisplayName.
	 */
	FString ResolveThumbnailPath(const FTheatreAsset& Asset);

	/** Streams catalog thumbnails (see FTheatreThumbnailCache). Null before Initialize / after Deinitialize. */
	TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> GetThumbnailCache() const { return ThumbnailCache; }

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

	/** The pre-cache path, verbatim: synchronous fetch_assets on the game thread. Older theatre_py only. */
	void RebuildAssetLibrarySync();

	/** Cached listing + background fetch. False when theatre_py lacks the commands (caller falls back to sync). */
	bool TryBeginCachedRefresh();

	/** Replace ProjectAssetList, rebuild the indices from EMPTY, broadcast OnAssetsListUpdated. */
	void InstallListing(TArray<FTheatreAssetType>&& Types, uint64 Hash);

	/** FTSTicker callback: one fetch_assets_poll. Returns false (ticker removed) when the fetch is over. */
	bool PollCatalogFetch(float DeltaTime);

	/** End a background fetch with an error: keep the shown list, log, surface the notice. */
	void FailCatalogFetch(const FString& Error);

	void StopCatalogFetchPolling();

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

	/** Whether theatre_py has the cache-first listing commands. Learned on the first refresh, kept for the session. */
	enum class EAsyncListingSupport : uint8 { Unknown, Supported, Unsupported };
	EAsyncListingSupport AsyncListingSupport = EAsyncListingSupport::Unknown;

	FTSTicker::FDelegateHandle FetchPollHandle;
	double FetchBeganSeconds = 0.0;

	uint64 InstalledListingHash = 0;
	bool bHasInstalledListing = false;

	FString LastCatalogRefreshError;

	/** Category|Type|DisplayName -> derived thumbnail path, for rows from an older theatre_py (no ThumbnailPath). */
	TMap<FString, FString> LegacyThumbnailPaths;

	/** Owns the catalog thumbnail textures (FGCObject, never AddToRoot). Kit thumbnails stay in KitThumbnails. */
	TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> ThumbnailCache;
};
