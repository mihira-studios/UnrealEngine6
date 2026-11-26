// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "ImageCore.h"
#include "UObject/GCObject.h"

class UTexture2D;

/**
 * Asset library thumbnails, streamed: a tile asks for its PNG when it is GENERATED (visible), the file is read,
 * decoded and downscaled on a worker, and the texture is created on the game thread and handed to the tile.
 * Nothing here runs on a category switch or a search re-filter - those only re-filter rows in memory.
 *
 * States per source path: Queued -> Loading -> Ready | Missing. Missing (no file, undecodable) is remembered so
 * a scroll does not retry it; Invalidate() (the shelf's refresh button) forgets Ready + Missing.
 *
 * OWNERSHIP (GC): the cache is an FGCObject - its Ready textures are referenced through AddReferencedObjects,
 * never AddToRoot. An LRU cap (MaxTextures, least-recently REQUESTED first) bounds memory. A texture evicted
 * while a tile still shows it stays alive because the TILE pins what it shows (TStrongObjectPtr in the shelf's
 * streaming tile), so eviction can never pull a texture out from under a visible brush.
 *
 * THREADING: workers get copies of a path and the settings plus a weak pointer to this cache - no UObject, no
 * `this`. Their result is marshalled to the game thread (AsyncTask) and dropped if the cache is gone. All public
 * methods are game-thread only.
 *
 * Disk cache (optional): the downscaled PNG is kept under DiskCacheDir/<hash>.png, the hash over the source's
 * normalized path + size + mtime + MaxDimension, so a changed source or a changed size knob re-generates. It
 * turns a T: full-size read into a local small read on every later session; the T: stat remains.
 */
class FTheatreThumbnailCache final : public FGCObject, public TSharedFromThis<FTheatreThumbnailCache, ESPMode::ThreadSafe>
{
public:
	enum class EState : uint8
	{
		Unknown,	// never requested, cancelled while queued, invalidated, or evicted
		Queued,
		Loading,
		Ready,
		Missing,
	};

	struct FSettings
	{
		int32 MaxInFlight = 4;
		int32 MaxTextures = 512;
		/** Longest side of a decoded thumbnail, px. The card draws its icon at 48 Slate units, so 128 covers 2x DPI with margin. */
		int32 MaxDimension = 128;
		/** Empty = no disk cache. */
		FString DiskCacheDir;
	};

	/** What a worker hands back to the game thread. */
	struct FDecodeResult
	{
		bool bOk = false;
		bool bFromDiskCache = false;
		/** BGRA8 sRGB, already downscaled. */
		FImage Image;
		double WorkerMs = 0.0;
		FString Error;
	};

	/** Starts the load of one path. Production: a worker. Tests: record the path and call CompleteLoad by hand. */
	using FLauncher = TFunction<void(const FString& /*Path*/)>;

	/** Fired on the game thread when a load finishes: the texture, or null when the thumbnail is Missing. */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnThumbnailLoaded, const FString& /*Path*/, UTexture2D* /*TextureOrNull*/);

	/** Production cache: worker launcher + the 2 s timing log. Game thread. */
	static TSharedRef<FTheatreThumbnailCache, ESPMode::ThreadSafe> Create(const FSettings& InSettings);

	/** Test cache: no workers, no log ticker; InLauncher receives each path the pump starts. */
	static TSharedRef<FTheatreThumbnailCache, ESPMode::ThreadSafe> CreateWithLauncher(const FSettings& InSettings, FLauncher InLauncher);

	/** Use Create / CreateWithLauncher (TSharedFromThis needs a shared-pointer owner before the first request). */
	FTheatreThumbnailCache(const FSettings& InSettings, FLauncher InLauncher);
	virtual ~FTheatreThumbnailCache() override;

	/**
	 * The Ready texture for Path (and marks it most recently used), else null - and, when Path is not known yet,
	 * queues its load. An empty Path is treated as Missing and never queued.
	 */
	UTexture2D* Request(const FString& Path);

	EState GetState(const FString& Path) const;

	/** Drop every Queued (not yet started) request, so a new view's tiles go first. Loading ones finish. */
	void CancelQueued();

	/** Forget Ready and Missing entries (a manual refresh). Queued / Loading are kept and complete normally. */
	void Invalidate();

	FOnThumbnailLoaded& OnThumbnailLoaded() { return ThumbnailLoaded; }

	int32 NumReady() const { return ReadyCount; }
	int32 NumInFlight() const { return InFlight; }
	int32 NumQueued() const { return Queue.Num(); }

	/**
	 * Game thread: a load finished. Creates the texture, applies the LRU cap, fires OnThumbnailLoaded and starts
	 * the next queued load. Public only so the test launcher can drive it.
	 */
	void CompleteLoad(const FString& Path, FDecodeResult&& Result);

	/** Worker body: stat, disk cache, decode, downscale. Static and UObject-free on purpose. */
	static FDecodeResult LoadAndDownscale(const FString& Path, int32 MaxDimension, const FString& DiskCacheDir);

	/** Longest side fitted to MaxDimension, aspect kept, never upscaled, never below 1 px. Pure. */
	static FIntPoint FitWithin(int32 SizeX, int32 SizeY, int32 MaxDimension);

	// FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;

private:
	struct FEntry
	{
		EState State = EState::Unknown;
		TObjectPtr<UTexture2D> Texture = nullptr;
		/** Monotonic request counter value (UseClock), not wall time - eviction order is deterministic. */
		uint64 LastUse = 0;
	};

	static FDecodeResult LoadAndDownscaleUntimed(const FString& Path, int32 MaxDimension, const FString& DiskCacheDir);

	void Pump();
	void LaunchOnWorker(const FString& Path);
	void EvictOverCap(const FString& Keep);
	bool LogStats(float DeltaTime);

	FSettings Settings;
	FLauncher Launcher;

	TMap<FString, FEntry> Entries;
	TArray<FString> Queue;
	int32 InFlight = 0;
	int32 ReadyCount = 0;
	uint64 UseClock = 0;

	FOnThumbnailLoaded ThumbnailLoaded;

	// --- 2 s timing window (LogTheatreAssetLibrary).
	FTSTicker::FDelegateHandle StatsTickerHandle;
	int32 WindowDecoded = 0;
	int32 WindowDiskHits = 0;
	int32 WindowMissing = 0;
	double WindowWorkerMs = 0.0;
	double WindowTextureMs = 0.0;
};
