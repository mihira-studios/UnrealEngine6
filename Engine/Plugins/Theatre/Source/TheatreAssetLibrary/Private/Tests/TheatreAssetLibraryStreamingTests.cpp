// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAssetListing.h"
#include "TheatreThumbnailCache.h"

#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * The pure parts of the cache-first asset library: listing / poll parsing + change detection, and the
 * thumbnail cache's state machine and LRU. No Python, no network, no T:, no worker threads - the cache under test
 * gets a launcher that only records which paths it would load, and the test delivers results by hand.
 */
namespace TheatreAssetLibraryStreamingTestsImpl
{
	const TCHAR* ListingWithThumbnail = TEXT(
		"[{\"AssetTypeName\": \"props\", \"Categories\": [{\"Category\": \"hero\", \"Assets\": ["
		"{\"DisplayName\": \"prp001\", \"Name\": \"Crate\", \"Type\": \"props\", \"Category\": \"hero\", "
		"\"Tags\": [], \"Bounds\": {\"X\": 25, \"Y\": 25, \"Z\": 25}, \"ThumbnailPath\": \"T:/proj/publish/props/hero/prp001/prp001.png\"}"
		"]}]}]");

	/** Same content, different formatting (what a re-dump with other separators would produce). */
	const TCHAR* ListingWithThumbnailReformatted = TEXT(
		"[ { \"AssetTypeName\":\"props\",\n \"Categories\":[ { \"Category\":\"hero\", \"Assets\":[ "
		"{ \"DisplayName\":\"prp001\", \"Name\":\"Crate\", \"Type\":\"props\", \"Category\":\"hero\", "
		"\"Tags\":[ ], \"Bounds\":{ \"X\":25, \"Y\":25, \"Z\":25 }, \"ThumbnailPath\":\"T:/proj/publish/props/hero/prp001/prp001.png\" }"
		" ] } ] } ]");

	/** One value changed (the label). */
	const TCHAR* ListingRenamed = TEXT(
		"[{\"AssetTypeName\": \"props\", \"Categories\": [{\"Category\": \"hero\", \"Assets\": ["
		"{\"DisplayName\": \"prp001\", \"Name\": \"Big Crate\", \"Type\": \"props\", \"Category\": \"hero\", "
		"\"Tags\": [], \"Bounds\": {\"X\": 25, \"Y\": 25, \"Z\": 25}, \"ThumbnailPath\": \"T:/proj/publish/props/hero/prp001/prp001.png\"}"
		"]}]}]");

	/** An older theatre_py's record: no ThumbnailPath. */
	const TCHAR* ListingWithoutThumbnail = TEXT(
		"[{\"AssetTypeName\": \"props\", \"Categories\": [{\"Category\": \"hero\", \"Assets\": ["
		"{\"DisplayName\": \"prp001\", \"Name\": \"Crate\", \"Type\": \"props\", \"Category\": \"hero\"}"
		"]}]}]");

	FImage MakeImage(int32 Size = 4)
	{
		FImage Image(Size, Size, 1, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		FMemory::Memset(Image.RawData.GetData(), 0x80, Image.RawData.Num());
		return Image;
	}

	FTheatreThumbnailCache::FDecodeResult MakeOk()
	{
		FTheatreThumbnailCache::FDecodeResult Result;
		Result.bOk = true;
		Result.Image = MakeImage();
		return Result;
	}

	FTheatreThumbnailCache::FDecodeResult MakeMissing()
	{
		FTheatreThumbnailCache::FDecodeResult Result;
		Result.Error = TEXT("no such file");
		return Result;
	}

	/** A cache whose "workers" are an array of started paths. */
	struct FRecordingCache
	{
		TSharedPtr<TArray<FString>> Started = MakeShared<TArray<FString>>();
		TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> Cache;

		explicit FRecordingCache(int32 MaxInFlight, int32 MaxTextures)
		{
			FTheatreThumbnailCache::FSettings Settings;
			Settings.MaxInFlight = MaxInFlight;
			Settings.MaxTextures = MaxTextures;
			TSharedPtr<TArray<FString>> Log = Started;
			Cache = FTheatreThumbnailCache::CreateWithLauncher(Settings, [Log](const FString& Path) { Log->Add(Path); });
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreAssetListingParseTest,
	"Theatre.AssetLibrary.Streaming.ListingParseAndChangeDetection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreAssetListingParseTest::RunTest(const FString&)
{
	using namespace TheatreAssetLibraryStreamingTestsImpl;

	TArray<FTheatreAssetType> Types;
	uint64 Hash = 0;
	FString Error;

	TestTrue(TEXT("A cached listing parses"), TheatreAssetListing::ParseListingText(ListingWithThumbnail, Types, Hash, Error));
	if (TestEqual(TEXT("One type"), Types.Num(), 1) && TestEqual(TEXT("One category"), Types[0].Categories.Num(), 1)
		&& TestEqual(TEXT("One asset"), Types[0].Categories[0].Assets.Num(), 1))
	{
		const FTheatreAsset& Asset = Types[0].Categories[0].Assets[0];
		TestEqual(TEXT("ThumbnailPath is filled by FJsonObjectConverter (UPROPERTY)"),
			Asset.ThumbnailPath, FString(TEXT("T:/proj/publish/props/hero/prp001/prp001.png")));
		TestEqual(TEXT("DisplayName"), Asset.DisplayName, FString(TEXT("prp001")));
		TestNull(TEXT("AssetPreview is never filled from JSON"), Asset.AssetPreview);
	}

	TArray<FTheatreAssetType> Reformatted;
	uint64 ReformattedHash = 0;
	TestTrue(TEXT("Reformatted listing parses"), TheatreAssetListing::ParseListingText(ListingWithThumbnailReformatted, Reformatted, ReformattedHash, Error));
	TestEqual(TEXT("Formatting alone does not read as a change (no flicker)"), ReformattedHash, Hash);

	TArray<FTheatreAssetType> Renamed;
	uint64 RenamedHash = 0;
	TestTrue(TEXT("Renamed listing parses"), TheatreAssetListing::ParseListingText(ListingRenamed, Renamed, RenamedHash, Error));
	TestNotEqual(TEXT("A changed value reads as a change"), RenamedHash, Hash);

	TArray<FTheatreAssetType> Legacy;
	uint64 LegacyHash = 0;
	TestTrue(TEXT("An older theatre_py's record (no ThumbnailPath) parses"), TheatreAssetListing::ParseListingText(ListingWithoutThumbnail, Legacy, LegacyHash, Error));
	if (Legacy.Num() == 1 && Legacy[0].Categories.Num() == 1 && Legacy[0].Categories[0].Assets.Num() == 1)
	{
		TestTrue(TEXT("Absent ThumbnailPath stays empty (the GetAssetPath fallback applies)"), Legacy[0].Categories[0].Assets[0].ThumbnailPath.IsEmpty());
	}

	TArray<FTheatreAssetType> Empty;
	uint64 EmptyHash = 0;
	TestTrue(TEXT("[] (no cache yet) parses"), TheatreAssetListing::ParseListingText(TEXT("[]"), Empty, EmptyHash, Error));
	TestEqual(TEXT("[] has no types"), Empty.Num(), 0);

	TArray<FTheatreAssetType> Bad;
	uint64 BadHash = 0;
	TestFalse(TEXT("An object is not a listing"), TheatreAssetListing::ParseListingText(TEXT("{\"a\": 1}"), Bad, BadHash, Error));
	TestFalse(TEXT("Garbage is not a listing"), TheatreAssetListing::ParseListingText(TEXT("not json"), Bad, BadHash, Error));
	TestFalse(TEXT("A failure carries a message"), Error.IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreAssetListingPollParseTest,
	"Theatre.AssetLibrary.Streaming.PollParse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreAssetListingPollParseTest::RunTest(const FString&)
{
	using namespace TheatreAssetLibraryStreamingTestsImpl;
	using TheatreAssetListing::EFetchState;

	TheatreAssetListing::FPollResult Poll;
	FString Error;

	TestTrue(TEXT("running parses"), TheatreAssetListing::ParsePollText(
		TEXT("{\"state\": \"running\", \"listing\": null, \"error\": null, \"seconds\": 1.25}"), Poll, Error));
	TestTrue(TEXT("state = running"), Poll.State == EFetchState::Running);
	TestEqual(TEXT("seconds"), Poll.Seconds, 1.25);

	const FString Done = FString::Printf(TEXT("{\"state\": \"done\", \"listing\": %s, \"error\": null, \"seconds\": 3.5}"), ListingWithThumbnail);
	TestTrue(TEXT("done parses"), TheatreAssetListing::ParsePollText(Done, Poll, Error));
	TestTrue(TEXT("state = done"), Poll.State == EFetchState::Done);
	TestEqual(TEXT("done carries the listing"), Poll.Listing.Num(), 1);

	// The poll's listing and the cache text are the same data in two envelopes: they must hash the same, or
	// every startup would rebuild the shelf for nothing.
	TArray<FTheatreAssetType> FromCache;
	uint64 CacheHash = 0;
	TheatreAssetListing::ParseListingText(ListingWithThumbnail, FromCache, CacheHash, Error);
	TArray<FTheatreAssetType> FromPoll;
	uint64 PollHash = 0;
	TestTrue(TEXT("done listing converts"), TheatreAssetListing::ConvertListing(Poll.Listing, FromPoll, PollHash, Error));
	TestEqual(TEXT("Same listing via cache and via poll hashes the same"), PollHash, CacheHash);

	TestFalse(TEXT("done without a listing is rejected"), TheatreAssetListing::ParsePollText(
		TEXT("{\"state\": \"done\", \"listing\": null, \"error\": null, \"seconds\": 1}"), Poll, Error));

	TestTrue(TEXT("error parses"), TheatreAssetListing::ParsePollText(
		TEXT("{\"state\": \"error\", \"listing\": null, \"error\": \"warehouse 503\", \"seconds\": 0.4}"), Poll, Error));
	TestTrue(TEXT("state = error"), Poll.State == EFetchState::Error);
	TestEqual(TEXT("error message"), Poll.Error, FString(TEXT("warehouse 503")));

	TestTrue(TEXT("error with a null message parses"), TheatreAssetListing::ParsePollText(
		TEXT("{\"state\": \"error\", \"listing\": null, \"error\": null, \"seconds\": 0}"), Poll, Error));
	TestFalse(TEXT("a null error message still says something"), Poll.Error.IsEmpty());

	TestTrue(TEXT("idle parses"), TheatreAssetListing::ParsePollText(TEXT("{\"state\": \"idle\", \"seconds\": 0}"), Poll, Error));
	TestTrue(TEXT("state = idle"), Poll.State == EFetchState::Idle);

	TestFalse(TEXT("unknown state is rejected"), TheatreAssetListing::ParsePollText(TEXT("{\"state\": \"paused\"}"), Poll, Error));
	TestFalse(TEXT("missing state is rejected"), TheatreAssetListing::ParsePollText(TEXT("{\"seconds\": 1}"), Poll, Error));
	TestFalse(TEXT("garbage is rejected"), TheatreAssetListing::ParsePollText(TEXT("Traceback (most recent call last)"), Poll, Error));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreThumbnailCacheStateMachineTest,
	"Theatre.AssetLibrary.Streaming.ThumbnailCacheStateMachine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreThumbnailCacheStateMachineTest::RunTest(const FString&)
{
	using namespace TheatreAssetLibraryStreamingTestsImpl;
	using EState = FTheatreThumbnailCache::EState;

	FRecordingCache Fixture(/*MaxInFlight*/ 2, /*MaxTextures*/ 16);
	FTheatreThumbnailCache& Cache = *Fixture.Cache;

	TArray<TPair<FString, bool>> Loaded;
	Cache.OnThumbnailLoaded().AddLambda([&Loaded](const FString& Path, UTexture2D* Texture) { Loaded.Add({ Path, Texture != nullptr }); });

	TestNull(TEXT("An empty path is never queued"), Cache.Request(FString()));
	TestTrue(TEXT("An empty path reads Missing"), Cache.GetState(FString()) == EState::Missing);

	TestNull(TEXT("A first request returns nothing yet"), Cache.Request(TEXT("A")));
	Cache.Request(TEXT("B"));
	Cache.Request(TEXT("C"));
	Cache.Request(TEXT("D"));

	TestEqual(TEXT("Concurrency is bounded: only MaxInFlight started"), Fixture.Started->Num(), 2);
	TestTrue(TEXT("A loading"), Cache.GetState(TEXT("A")) == EState::Loading);
	TestTrue(TEXT("B loading"), Cache.GetState(TEXT("B")) == EState::Loading);
	TestTrue(TEXT("C queued"), Cache.GetState(TEXT("C")) == EState::Queued);
	TestEqual(TEXT("Two queued"), Cache.NumQueued(), 2);

	Cache.Request(TEXT("A"));
	TestEqual(TEXT("A repeat request while loading starts nothing"), Fixture.Started->Num(), 2);

	Cache.CompleteLoad(TEXT("A"), MakeOk());
	TestTrue(TEXT("A ready"), Cache.GetState(TEXT("A")) == EState::Ready);
	TestNotNull(TEXT("A ready request returns the texture"), Cache.Request(TEXT("A")));
	TestEqual(TEXT("A finished load starts the next queued one"), Fixture.Started->Num(), 3);
	TestEqual(TEXT("FIFO: C is next"), (*Fixture.Started)[2], FString(TEXT("C")));

	Cache.CompleteLoad(TEXT("B"), MakeMissing());
	TestTrue(TEXT("B missing"), Cache.GetState(TEXT("B")) == EState::Missing);
	TestNull(TEXT("A missing request returns nothing"), Cache.Request(TEXT("B")));
	TestEqual(TEXT("A missing thumbnail is not retried on re-request"),
		Fixture.Started->FilterByPredicate([](const FString& P) { return P == TEXT("B"); }).Num(), 1);

	if (TestEqual(TEXT("Two load events"), Loaded.Num(), 2))
	{
		TestTrue(TEXT("A event carries a texture"), Loaded[0].Key == TEXT("A") && Loaded[0].Value);
		TestTrue(TEXT("B event carries null (missing)"), Loaded[1].Key == TEXT("B") && !Loaded[1].Value);
	}

	// D is still queued (C took the freed slot after A, D after B).
	TestEqual(TEXT("D started after B finished"), Fixture.Started->Num(), 4);

	Cache.Request(TEXT("E"));
	TestTrue(TEXT("E queued behind C and D"), Cache.GetState(TEXT("E")) == EState::Queued);
	Cache.CancelQueued();
	TestTrue(TEXT("A cancelled request is forgotten"), Cache.GetState(TEXT("E")) == EState::Unknown);
	TestTrue(TEXT("Cancel leaves loading ones alone"), Cache.GetState(TEXT("C")) == EState::Loading);

	Cache.Invalidate();
	TestTrue(TEXT("Invalidate forgets Ready"), Cache.GetState(TEXT("A")) == EState::Unknown);
	TestTrue(TEXT("Invalidate forgets Missing"), Cache.GetState(TEXT("B")) == EState::Unknown);
	TestTrue(TEXT("Invalidate keeps Loading"), Cache.GetState(TEXT("C")) == EState::Loading);
	TestEqual(TEXT("Invalidate zeroes the ready count"), Cache.NumReady(), 0);

	Cache.CompleteLoad(TEXT("C"), MakeOk());
	TestTrue(TEXT("A load in flight across Invalidate still lands"), Cache.GetState(TEXT("C")) == EState::Ready);
	TestEqual(TEXT("Ready count counts it"), Cache.NumReady(), 1);

	// A completion for a path the cache does not know is ignored but still frees its slot.
	const int32 InFlightBefore = Cache.NumInFlight();
	Cache.CompleteLoad(TEXT("never-requested"), MakeOk());
	TestEqual(TEXT("An unknown completion frees a slot"), Cache.NumInFlight(), FMath::Max(0, InFlightBefore - 1));
	TestTrue(TEXT("An unknown completion creates no entry"), Cache.GetState(TEXT("never-requested")) == EState::Unknown);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreThumbnailCacheLruTest,
	"Theatre.AssetLibrary.Streaming.ThumbnailCacheLru",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreThumbnailCacheLruTest::RunTest(const FString&)
{
	using namespace TheatreAssetLibraryStreamingTestsImpl;
	using EState = FTheatreThumbnailCache::EState;

	FRecordingCache Fixture(/*MaxInFlight*/ 1, /*MaxTextures*/ 2);
	FTheatreThumbnailCache& Cache = *Fixture.Cache;

	auto Load = [&Cache](const TCHAR* Path)
	{
		Cache.Request(Path);
		Cache.CompleteLoad(Path, MakeOk());
	};

	Load(TEXT("A"));
	Load(TEXT("B"));
	TestEqual(TEXT("Two ready at the cap"), Cache.NumReady(), 2);

	UTexture2D* TextureA = Cache.Request(TEXT("A"));	// A is now the most recently used
	TestNotNull(TEXT("A ready"), TextureA);

	Load(TEXT("C"));
	TestEqual(TEXT("The cap holds"), Cache.NumReady(), 2);
	TestTrue(TEXT("Least recently requested (B) evicted"), Cache.GetState(TEXT("B")) == EState::Unknown);
	TestTrue(TEXT("Recently requested A kept"), Cache.GetState(TEXT("A")) == EState::Ready);
	TestTrue(TEXT("Newest C kept"), Cache.GetState(TEXT("C")) == EState::Ready);
	TestEqual(TEXT("A is the same texture object"), Cache.Request(TEXT("A")), TextureA);

	Cache.Request(TEXT("B"));
	TestTrue(TEXT("An evicted thumbnail reloads on request"), Cache.GetState(TEXT("B")) == EState::Loading);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreThumbnailFitTest,
	"Theatre.AssetLibrary.Streaming.ThumbnailFitWithin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FTheatreThumbnailFitTest::RunTest(const FString&)
{
	TestEqual(TEXT("Small stays as is (never upscaled)"), FTheatreThumbnailCache::FitWithin(64, 32, 128), FIntPoint(64, 32));
	TestEqual(TEXT("Square downscales to the cap"), FTheatreThumbnailCache::FitWithin(1024, 1024, 128), FIntPoint(128, 128));
	TestEqual(TEXT("Wide keeps aspect"), FTheatreThumbnailCache::FitWithin(2048, 1024, 128), FIntPoint(128, 64));
	TestEqual(TEXT("Tall keeps aspect"), FTheatreThumbnailCache::FitWithin(1000, 4000, 128), FIntPoint(32, 128));
	TestEqual(TEXT("A sliver never goes below 1 px"), FTheatreThumbnailCache::FitWithin(10000, 1, 128), FIntPoint(128, 1));
	TestEqual(TEXT("Exactly at the cap stays"), FTheatreThumbnailCache::FitWithin(128, 100, 128), FIntPoint(128, 100));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
