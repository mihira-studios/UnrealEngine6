// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "TheatreAssetDefinition.h"

/**
 * The Blockout Primitives Kit: a small set of plugin-local USD primitives (cube, sphere, plane, a
 * proxy character, ...) that the Asset Library shelf presents under its own synthetic category
 * alongside the catalog's real categories.
 *
 * PLAIN STRUCT, DELIBERATELY NOT A UObject. It owns no UObject and therefore needs no reflection:
 * the kit's thumbnail TEXTURES are owned by UTheatreAssetLibrarySubsystem::KitThumbnails (a
 * UPROPERTY), not by this struct. See the ownership note on that member - a provider that rooted
 * its own textures would have them unrooted underneath it by
 * STheatreAssetLibrary::ClearTextureResources().
 *
 * INDEPENDENCE IS THE POINT. The kit is merged into the shelf at the subsystem's two ACCESSORS
 * (GetAssetCategories / GetAssetsForCategory), never inside RebuildAssetLibrary(), because:
 *   (a) RebuildAssetLibrary early-returns above OnAssetsListUpdated.ExecuteIfBound() on any JSON
 *       parse failure, so one catalog outage would suppress the whole shelf;
 *   (b) assetlib/fetch_assets.py drops any asset whose file is missing from the T: network drive -
 *       a rebuild-merged kit row would have to survive a filter designed to delete exactly that
 *       kind of row;
 *   (c) the rebuild is one blocking synchronous Python call on the game thread, so the shelf's
 *       availability would inherit the network's latency.
 * Merging at the accessors makes the blockout shelf structurally independent of catalog and
 * network state: it must appear AND place with T: disconnected and the catalog service down.
 * No catalog DB row is ever written for a kit item.
 */
struct THEATREASSETLIBRARY_API FTheatreBlockoutKit
{
public:
	/**
	 * The synthetic shelf category the kit rows live under. Every row's FTheatreAsset::Category must
	 * equal this EXACTLY: STheatreAssetLibrary::MakeTileViewWidget early-returns an empty table row
	 * when Asset->Category != CurrentCategory, so a mismatch renders blank tiles, not an error.
	 */
	static const TCHAR* CategoryName() { return TEXT("dprims"); }

	/**
	 * Hand-built shelf rows, one per kit.json item. Lazily reads
	 * <Plugin>/Content/BlockoutKit/kit.json on the first call and caches the result.
	 *
	 * THE CACHE IS PER-INSTANCE, NOT PROCESS-WIDE. Every later call ON THIS FTheatreBlockoutKit is
	 * free; a freshly constructed one re-reads the file. In practice the shelf has exactly one
	 * long-lived instance (UTheatreAssetLibrarySubsystem::BlockoutKit), so the read happens once per
	 * editor session - but a temporary (e.g. FTheatreBlockoutKit().GetRows() in the tests) pays for
	 * its own disk read. That is fine at kit scale; it is called out so nobody plans around a
	 * global-cache guarantee this does not make.
	 *
	 * A missing or malformed kit.json yields an EMPTY kit and a log line - never a crash. The file
	 * is authored separately from this loader and may legitimately not exist yet in a given
	 * checkout (same posture as FCameraSensorDB::Load).
	 *
	 * AssetPreview is left null here. Thumbnails are loaded and owned by the subsystem; see
	 * GetItemThumbnailPath().
	 */
	const TArray<FTheatreAsset>& GetRows() const;

	/**
	 * Distinct kit item types, in first-seen order ("props", "characters"). These become the value
	 * list for the "dprims" key in UTheatreAssetLibrarySubsystem::GetAssetCategories(), which maps
	 * category -> the asset types that contribute to it.
	 *
	 * NOT LOAD-BEARING TODAY - DOCUMENTATION OF INTENT. Nothing reads that value list: the only
	 * caller of GetAssetCategories() (STheatreAssetLibrary::BuildCategoryMenu) takes GetKeys() and
	 * discards the values, and GetAssetsForCategory() resolves types from the raw catalog member,
	 * not from the merged map. The list is populated anyway so the kit's entry has the same SHAPE as
	 * every catalog entry - a "dprims" key with an empty value would be a lie about the kit rather
	 * than an unused truth. Keep it; just do not assume anything downstream depends on it.
	 */
	TArray<FString> GetTypeNames() const;

	/**
	 * Absolute directory containing the item's .usda, resolved from the item's kit-relative "usda"
	 * path. Passed across the dispatch boundary as the `kit_source_dir` kwarg; the Python side
	 * copies from it into the project.
	 *
	 * ItemName is the kit.json "name" field, which is carried on the shelf row's DisplayName (NOT
	 * its Name) - see the field-inversion note in TheatreBlockoutKit.cpp.
	 *
	 * Returns an empty string for an unknown item.
	 */
	FString GetItemSourceDir(const FString& ItemName) const;

	/** Absolute path to the item's thumbnail PNG, or empty if the item has no "thumbnail" entry. */
	FString GetItemThumbnailPath(const FString& ItemName) const;

	/** True when (Type, Category, ItemName) identifies a kit item. Category must be CategoryName(). */
	bool Contains(const FString& Type, const FString& Category, const FString& ItemName) const;

	/** Kit root: <Plugin>/Content/BlockoutKit. Empty when the plugin could not be resolved. */
	const FString& GetKitRoot() const;

	/** "kitVersion" from kit.json; empty when the kit failed to load. Diagnostics only. */
	const FString& GetKitVersion() const;

private:
	/** One parsed kit.json entry. Paths are stored ABSOLUTE (resolved against the kit root). */
	struct FItem
	{
		FString Name;
		FString Type;
		FString SourceDir;
		FString ThumbnailPath;
	};

	void EnsureLoaded() const;
	const FItem* FindItem(const FString& ItemName) const;

	// Mutable lazy cache: GetRows() and friends are logically const observers of an immutable
	// on-disk kit, so the one-time read hides behind const rather than forcing every caller
	// (including the subsystem's const accessors) to be non-const.
	mutable bool bLoaded = false;
	mutable FString KitRoot;
	mutable FString KitVersion;
	mutable TArray<FItem> Items;
	mutable TArray<FTheatreAsset> Rows;
};
