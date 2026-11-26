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
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IPythonScriptPlugin.h"
#include "Misc/Paths.h"
#include "TheatreStatics.h"
#include "TheatreAssetLibraryLog.h"
#include "TheatreAssetListing.h"
#include "TheatreThumbnailCache.h"

namespace TheatreAssetLibrarySubsystemImpl
{
	/** fetch_assets_poll cadence. Each poll is one Python dispatch (and one "[theatre_dispatch]" log line). */
	constexpr float FetchPollIntervalSeconds = 0.25f;

	/**
	 * Stop polling a fetch that has not finished after this long and report it. theatre_py's own HTTP timeouts
	 * total ~35 s, but the T: existence check per asset has none - a dropped SMB share can hang it far longer.
	 * The Python thread is not killed: the next refresh finds it still running and polls it again.
	 */
	constexpr double FetchWatchdogSeconds = 180.0;

	/** Longest notice text; Python can hand back a whole traceback. */
	constexpr int32 MaxNoticeChars = 200;

	TAutoConsoleVariable<int32> CVarThumbnailMaxTextures(
		TEXT("Theatre.AssetLibrary.Thumbnails.MaxTextures"), 512,
		TEXT("Asset library: thumbnail textures kept in memory (LRU). Read when the asset library subsystem starts."));
	TAutoConsoleVariable<int32> CVarThumbnailMaxDimension(
		TEXT("Theatre.AssetLibrary.Thumbnails.MaxDimension"), 128,
		TEXT("Asset library: longest side of a decoded thumbnail in px (the card draws it at 48 Slate units). Read at subsystem start."));
	TAutoConsoleVariable<int32> CVarThumbnailMaxInFlight(
		TEXT("Theatre.AssetLibrary.Thumbnails.MaxInFlight"), 4,
		TEXT("Asset library: thumbnail file reads + decodes running at once. Read at subsystem start."));
	TAutoConsoleVariable<bool> CVarThumbnailDiskCache(
		TEXT("Theatre.AssetLibrary.Thumbnails.DiskCache"), true,
		TEXT("Asset library: keep downscaled thumbnails under Saved/TheatreAssetLibrary/Thumbnails. Read at subsystem start."));

	/** First line, trimmed and capped: what fits a one-line notice. */
	FString OneLine(const FString& Text)
	{
		FString Line = Text;
		Line.TrimStartAndEndInline();
		int32 Newline = INDEX_NONE;
		if (Line.FindChar(TEXT('\n'), Newline))
		{
			Line.LeftInline(Newline);
			Line.TrimEndInline();
		}
		if (Line.Len() > MaxNoticeChars)
		{
			Line = Line.Left(MaxNoticeChars - 3) + TEXT("...");
		}
		return Line;
	}

	int32 CountAssets(const TArray<FTheatreAssetType>& Types)
	{
		int32 Count = 0;
		for (const FTheatreAssetType& Type : Types)
		{
			for (const FTheatreAssetCategory& Category : Type.Categories)
			{
				Count += Category.Assets.Num();
			}
		}
		return Count;
	}
}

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

	{
		using namespace TheatreAssetLibrarySubsystemImpl;
		FTheatreThumbnailCache::FSettings ThumbnailSettings;
		ThumbnailSettings.MaxTextures = CVarThumbnailMaxTextures.GetValueOnGameThread();
		ThumbnailSettings.MaxDimension = CVarThumbnailMaxDimension.GetValueOnGameThread();
		ThumbnailSettings.MaxInFlight = CVarThumbnailMaxInFlight.GetValueOnGameThread();
		if (CVarThumbnailDiskCache.GetValueOnGameThread())
		{
			ThumbnailSettings.DiskCacheDir = FPaths::ProjectSavedDir() / TEXT("TheatreAssetLibrary") / TEXT("Thumbnails");
		}
		ThumbnailCache = FTheatreThumbnailCache::Create(ThumbnailSettings);
	}

	RebuildAssetLibrary();
}

void UTheatreAssetLibrarySubsystem::Deinitialize()
{
	StopCatalogFetchPolling();

	// Workers in flight hold only a weak pointer: their results are dropped once this goes. Textures a
	// still-open shelf is showing stay alive through the tiles' own pins.
	ThumbnailCache.Reset();

	ProjectAssetList.Empty();

	Super::Deinitialize();
}

void UTheatreAssetLibrarySubsystem::RebuildAssetLibrary()
{
	if (IsCatalogRefreshInFlight())
	{
		UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Asset listing refresh already running; this request is folded into it."));
		return;
	}

	// A refresh is also how a user picks up a re-rendered thumbnail: forget what was loaded (tiles re-request).
	if (ThumbnailCache.IsValid())
	{
		ThumbnailCache->Invalidate();
	}
	LegacyThumbnailPaths.Empty();
	LastCatalogRefreshError.Reset();

	if (AsyncListingSupport != EAsyncListingSupport::Unsupported && TryBeginCachedRefresh())
	{
		return;
	}

	RebuildAssetLibrarySync();
}

namespace TheatreAssetLibrarySubsystemImpl
{
	/**
	 * {"local_root": <RootPath>} for the listing fetches: theatre_py also looks for each asset not on T: in the
	 * project's LOCAL tree, so it can tell "only on this machine" from "missing". Read through the same resolver the
	 * blockout drop uses (the setting is read in one place). Unset = no kwarg = T: only.
	 */
	TSharedRef<FJsonObject> ListingKwargs()
	{
		TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		const FString LocalRoot = UTheatreStatics::ResolveBlockoutRootPath(FTheatreBlockoutPlacement());
		if (!LocalRoot.IsEmpty())
		{
			Kwargs->SetStringField(TEXT("local_root"), LocalRoot);
		}
		return Kwargs;
	}
}

bool UTheatreAssetLibrarySubsystem::TryBeginCachedRefresh()
{
	using namespace TheatreAssetLibrarySubsystemImpl;

	const double Start = FPlatformTime::Seconds();

	// Python not up yet is NOT "older theatre_py": do not latch Unsupported for the session on it. The sync path
	// then fails exactly as it always did, and the next refresh tries the cache-first path again.
	if (!IPythonScriptPlugin::Get() || !IPythonScriptPlugin::Get()->IsPythonInitialized())
	{
		UE_LOG(LogTheatreAssetLibrary, Warning, TEXT("Python is not initialized yet; asset listing falls back to the synchronous path for this refresh."));
		return false;
	}

	FString CachedJson;
	FString Error;
	if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("fetch_assets_cached"), CachedJson, Error))
	{
		AsyncListingSupport = EAsyncListingSupport::Unsupported;
		UE_LOG(LogTheatreAssetLibrary, Warning,
			TEXT("theatre_py has no usable fetch_assets_cached (an older theatre_py?) - using the synchronous fetch_assets for this session. %s"),
			*OneLine(Error));
		return false;
	}

	TArray<FTheatreAssetType> CachedTypes;
	uint64 CachedHash = 0;
	FString ParseError;
	if (!TheatreAssetListing::ParseListingText(CachedJson, CachedTypes, CachedHash, ParseError))
	{
		UE_LOG(LogTheatreAssetLibrary, Warning, TEXT("Cached asset listing unreadable, ignoring it: %s"), *ParseError);
	}
	else if (CachedTypes.Num() == 0)
	{
		UE_LOG(LogTheatreAssetLibrary, Log, TEXT("No cached asset listing yet; the shelf fills when the background fetch lands."));
	}
	else if (bHasInstalledListing && CachedHash == InstalledListingHash)
	{
		UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Cached asset listing is what is already shown; nothing to rebuild."));
	}
	else
	{
		const int32 NumAssets = CountAssets(CachedTypes);
		InstallListing(MoveTemp(CachedTypes), CachedHash);
		UE_LOG(LogTheatreAssetLibrary, Log, TEXT("First paint from cache: %d assets installed in %.1f ms (cache read + parse + shelf rebuild)."),
			NumAssets, (FPlatformTime::Seconds() - Start) * 1000.0);
	}

	FString BeginAnswer;
	if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("fetch_assets_begin"), ListingKwargs(), BeginAnswer, Error))
	{
		// fetch_assets_cached exists but _begin does not (or raised): still get a FRESH listing, the old way.
		AsyncListingSupport = EAsyncListingSupport::Unsupported;
		UE_LOG(LogTheatreAssetLibrary, Warning,
			TEXT("theatre_py fetch_assets_begin failed - using the synchronous fetch_assets for this session. %s"), *OneLine(Error));
		return false;
	}

	AsyncListingSupport = EAsyncListingSupport::Supported;
	FetchBeganSeconds = FPlatformTime::Seconds();
	FetchPollHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UTheatreAssetLibrarySubsystem::PollCatalogFetch),
		FetchPollIntervalSeconds);

	UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Background asset listing fetch started (%s)."), *BeginAnswer);
	return true;
}

bool UTheatreAssetLibrarySubsystem::PollCatalogFetch(float /*DeltaTime*/)
{
	using namespace TheatreAssetLibrarySubsystemImpl;
	using TheatreAssetListing::EFetchState;

	const double WallSeconds = FPlatformTime::Seconds() - FetchBeganSeconds;

	FString PollJson;
	FString Error;
	if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("fetch_assets_poll"), PollJson, Error))
	{
		FailCatalogFetch(FString::Printf(TEXT("fetch_assets_poll raised: %s"), *OneLine(Error)));
		return false;
	}

	TheatreAssetListing::FPollResult Poll;
	if (!TheatreAssetListing::ParsePollText(PollJson, Poll, Error))
	{
		FailCatalogFetch(Error);
		return false;
	}

	switch (Poll.State)
	{
	case EFetchState::Running:
		if (WallSeconds > FetchWatchdogSeconds)
		{
			FailCatalogFetch(FString::Printf(TEXT("the catalog did not answer in %.0f s"), FetchWatchdogSeconds));
			return false;
		}
		return true;

	case EFetchState::Done:
	{
		TArray<FTheatreAssetType> Types;
		uint64 Hash = 0;
		if (!TheatreAssetListing::ConvertListing(Poll.Listing, Types, Hash, Error))
		{
			FailCatalogFetch(Error);
			return false;
		}

		StopCatalogFetchPolling();
		const int32 NumAssets = CountAssets(Types);
		const bool bChanged = !bHasInstalledListing || Hash != InstalledListingHash;
		UE_LOG(LogTheatreAssetLibrary, Log,
			TEXT("Background asset listing fetch done: %.2f s in Python, %.2f s wall; %d assets; %s."),
			Poll.Seconds, WallSeconds, NumAssets, bChanged ? TEXT("CHANGED - rebuilding the shelf") : TEXT("unchanged - nothing rebuilt"));
		if (bChanged)
		{
			InstallListing(MoveTemp(Types), Hash);
		}
		return false;
	}

	case EFetchState::Error:
		UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Background asset listing fetch failed after %.2f s in Python."), Poll.Seconds);
		FailCatalogFetch(Poll.Error);
		return false;

	case EFetchState::Idle:
	default:
		// Only this subsystem consumes the result, so idle after a begin means it was taken elsewhere (a manual
		// fetch_assets_poll from the console) or theatre_py was reloaded.
		FailCatalogFetch(TEXT("the background fetch ended without a result"));
		return false;
	}
}

void UTheatreAssetLibrarySubsystem::FailCatalogFetch(const FString& Error)
{
	StopCatalogFetchPolling();
	LastCatalogRefreshError = TheatreAssetLibrarySubsystemImpl::OneLine(Error);
	UE_LOG(LogTheatreAssetLibrary, Warning, TEXT("Asset listing refresh failed: %s (%s)."),
		*LastCatalogRefreshError, bHasInstalledListing ? TEXT("showing the cached list") : TEXT("no list to show"));
}

void UTheatreAssetLibrarySubsystem::StopCatalogFetchPolling()
{
	if (FetchPollHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(FetchPollHandle);
		FetchPollHandle.Reset();
	}
}

void UTheatreAssetLibrarySubsystem::InstallListing(TArray<FTheatreAssetType>&& Types, uint64 Hash)
{
	ProjectAssetList = MoveTemp(Types);
	InstalledListingHash = Hash;
	bHasInstalledListing = true;

	// From EMPTY, unlike the sync path: a fresh listing replaces the cached one, so a category that vanished
	// must not linger as a chip with no assets.
	AssetTypes.Empty();
	AssetCategories.Empty();
	RebuildDerivedCatalogIndices();

	OnAssetsListUpdated.ExecuteIfBound();
}

FString UTheatreAssetLibrarySubsystem::ResolveThumbnailPath(const FTheatreAsset& Asset)
{
	if (!Asset.ThumbnailPath.IsEmpty())
	{
		return Asset.ThumbnailPath;
	}
	if (Asset.DisplayName.IsEmpty())
	{
		return FString();
	}

	// Older theatre_py: derive it exactly as the shelf always did (GetAssetPath's directory + <DisplayName>.png),
	// but once per asset per refresh rather than for every tile on every category switch.
	const FString Key = FString::Printf(TEXT("%s|%s|%s"), *Asset.Category, *Asset.Type, *Asset.DisplayName);
	if (const FString* Known = LegacyThumbnailPaths.Find(Key))
	{
		return *Known;
	}

	const FString USDAssetPath = UTheatreStatics::GetAssetPath(Asset.Category, Asset.Type, Asset.DisplayName);
	FString DirectoryPath, Temp;
	USDAssetPath.Split("/", &DirectoryPath, &Temp, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
	const FString ThumbnailPath = USDAssetPath.IsEmpty() ? FString() : DirectoryPath / Asset.DisplayName + TEXT(".png");

	LegacyThumbnailPaths.Add(Key, ThumbnailPath);
	return ThumbnailPath;
}

void UTheatreAssetLibrarySubsystem::RebuildAssetLibrarySync()
{
	// --- Fill the project categories array from the catalog.
	// --- There is no global asset list: global assets have been dropped as a concept.
	const double Start = FPlatformTime::Seconds();
	FString AssetDetails;
	FString FetchError;
	if (!UTheatreStatics::TheatreExecutePythonCmdString(TEXT("fetch_assets"), TheatreAssetLibrarySubsystemImpl::ListingKwargs(), AssetDetails, FetchError))
	{
		// Before: GetAssetDetails() returned "" on a raise, and the shelf showed the JSON parser choking on that
		// empty string ("Unable to parse. json=[]") instead of WHY the fetch failed.
		LastCatalogRefreshError = TheatreAssetLibrarySubsystemImpl::OneLine(FString::Printf(TEXT("fetch_assets failed: %s"), *FetchError));
		UE_LOG(LogTheatreAssetLibrary, Warning, TEXT("Synchronous asset listing failed: %s"), *LastCatalogRefreshError);
		return;
	}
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
		LastCatalogRefreshError = TheatreAssetLibrarySubsystemImpl::OneLine(FailReason.ToString());
		return;
	}

	bHasInstalledListing = true;
	RebuildDerivedCatalogIndices();

	UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Synchronous asset listing (fetch_assets, older theatre_py): %d assets in %.2f s on the game thread."),
		TheatreAssetLibrarySubsystemImpl::CountAssets(ProjectAssetList), FPlatformTime::Seconds() - Start);

	OnAssetsListUpdated.ExecuteIfBound();
}

void UTheatreAssetLibrarySubsystem::RebuildDerivedCatalogIndices()
{
	// NOTE: AssetTypes and AssetCategories are not Empty()'d HERE. The cache-first path
	// (InstallListing) and the test seam empty them first; the synchronous fallback
	// (RebuildAssetLibrarySync, older theatre_py only) still does not, so there a refresh that
	// returns a smaller catalog leaves stale keys behind - its behaviour is kept verbatim.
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
