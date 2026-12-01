// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreThumbnailCache.h"

#include "TheatreAssetLibraryLog.h"

#include "Async/Async.h"
#include "Engine/Texture2D.h"
#include "Hash/CityHash.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapperModule.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/QueuedThreadPool.h"
#include "Modules/ModuleManager.h"

namespace TheatreThumbnailCacheImpl
{
	/**
	 * FImageUtils::LoadImage's own body (read the file, DecompressImage), without naming LoadImage: windows.h
	 * #defines LoadImage -> LoadImageW, and in a unity build whether that macro is live when ImageUtils.h is parsed
	 * and when this file calls it depends on which files share the unit. That broke the link once (LNK2019,
	 * 2026-11-27) and the #undef fix broke the compile once the grouping changed (C2039, 2026-11-28).
	 */
	bool ReadImageFile(const TCHAR* Filename, FImage& OutImage)
	{
		TArray64<uint8> Buffer;
		if (!FFileHelper::LoadFileToArray(Buffer, Filename, FILEREAD_Silent))
		{
			return false;
		}
		return FImageUtils::DecompressImage(Buffer.GetData(), Buffer.Num(), OutImage);
	}

	constexpr float StatsWindowSeconds = 2.f;

	/** Disk-cache file for one source version. Empty when there is no disk cache. */
	FString DiskCachePathFor(const FString& DiskCacheDir, const FString& SourcePath, int64 FileSize, const FDateTime& ModTime, int32 MaxDimension)
	{
		if (DiskCacheDir.IsEmpty())
		{
			return FString();
		}

		// Normalized + lower-cased: T:/x and t:\x are the same file on Windows and must share one cache file.
		FString Normalized = SourcePath;
		FPaths::NormalizeFilename(Normalized);
		Normalized.ToLowerInline();

		const FString KeyText = FString::Printf(TEXT("%s|%lld|%lld|%d"), *Normalized, FileSize, ModTime.GetTicks(), MaxDimension);
		const FTCHARToUTF8 Utf8(*KeyText);
		const uint64 Hash = CityHash64(Utf8.Get(), static_cast<uint32>(Utf8.Length()));
		return DiskCacheDir / FString::Printf(TEXT("%016llx.png"), Hash);
	}
}

TSharedRef<FTheatreThumbnailCache, ESPMode::ThreadSafe> FTheatreThumbnailCache::Create(const FSettings& InSettings)
{
	check(IsInGameThread());

	// FImageUtils::DecompressImage refuses to LOAD the ImageWrapper module off the game thread; make sure it is loaded
	// here, before any worker needs it. (The engine normally has it loaded already - this just removes the bet.)
	FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));

	if (!InSettings.DiskCacheDir.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*InSettings.DiskCacheDir, true);
	}

	TSharedRef<FTheatreThumbnailCache, ESPMode::ThreadSafe> Cache = MakeShared<FTheatreThumbnailCache, ESPMode::ThreadSafe>(InSettings, FLauncher());

	TWeakPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> Weak = Cache;
	Cache->StatsTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([Weak](float DeltaTime)
		{
			const TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> Pinned = Weak.Pin();
			return Pinned.IsValid() && Pinned->LogStats(DeltaTime);
		}),
		TheatreThumbnailCacheImpl::StatsWindowSeconds);

	return Cache;
}

TSharedRef<FTheatreThumbnailCache, ESPMode::ThreadSafe> FTheatreThumbnailCache::CreateWithLauncher(const FSettings& InSettings, FLauncher InLauncher)
{
	check(InLauncher);
	return MakeShared<FTheatreThumbnailCache, ESPMode::ThreadSafe>(InSettings, MoveTemp(InLauncher));
}

FTheatreThumbnailCache::FTheatreThumbnailCache(const FSettings& InSettings, FLauncher InLauncher)
	: Settings(InSettings)
	, Launcher(MoveTemp(InLauncher))
{
	Settings.MaxInFlight = FMath::Max(1, Settings.MaxInFlight);
	Settings.MaxTextures = FMath::Max(1, Settings.MaxTextures);
	Settings.MaxDimension = FMath::Max(8, Settings.MaxDimension);
}

FTheatreThumbnailCache::~FTheatreThumbnailCache()
{
	if (StatsTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(StatsTickerHandle);
	}
}

UTexture2D* FTheatreThumbnailCache::Request(const FString& Path)
{
	check(IsInGameThread());

	if (Path.IsEmpty())
	{
		return nullptr;
	}

	if (FEntry* Entry = Entries.Find(Path))
	{
		if (Entry->State == EState::Ready)
		{
			Entry->LastUse = ++UseClock;
			return Entry->Texture;
		}
		if (Entry->State != EState::Unknown)
		{
			return nullptr;	// Queued / Loading / Missing: nothing to start
		}
	}

	FEntry& Entry = Entries.FindOrAdd(Path);
	Entry.State = EState::Queued;
	Entry.Texture = nullptr;
	Queue.Add(Path);
	Pump();
	return nullptr;
}

FTheatreThumbnailCache::EState FTheatreThumbnailCache::GetState(const FString& Path) const
{
	if (Path.IsEmpty())
	{
		return EState::Missing;
	}
	const FEntry* Entry = Entries.Find(Path);
	return Entry ? Entry->State : EState::Unknown;
}

void FTheatreThumbnailCache::CancelQueued()
{
	check(IsInGameThread());
	for (const FString& Path : Queue)
	{
		Entries.Remove(Path);
	}
	Queue.Reset();
}

void FTheatreThumbnailCache::Invalidate()
{
	check(IsInGameThread());
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		if (It->Value.State == EState::Ready || It->Value.State == EState::Missing)
		{
			It.RemoveCurrent();
		}
	}
	ReadyCount = 0;
}

void FTheatreThumbnailCache::Pump()
{
	while (InFlight < Settings.MaxInFlight && Queue.Num() > 0)
	{
		const FString Path = Queue[0];
		Queue.RemoveAt(0, EAllowShrinking::No);

		FEntry* Entry = Entries.Find(Path);
		if (!Entry || Entry->State != EState::Queued)
		{
			continue;	// defensive: a queue entry always has a Queued entry
		}

		Entry->State = EState::Loading;
		++InFlight;

		if (Launcher)
		{
			Launcher(Path);
		}
		else
		{
			LaunchOnWorker(Path);
		}
	}
}

void FTheatreThumbnailCache::LaunchOnWorker(const FString& Path)
{
	TWeakPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> Weak = AsShared();
	const int32 MaxDimension = Settings.MaxDimension;
	const FString DiskCacheDir = Settings.DiskCacheDir;

	auto Work = [Weak, Path, MaxDimension, DiskCacheDir]()
	{
		FDecodeResult Result = LoadAndDownscale(Path, MaxDimension, DiskCacheDir);
		AsyncTask(ENamedThreads::GameThread, [Weak, Path, Result = MoveTemp(Result)]() mutable
		{
			// Dropped when the subsystem (and with it the cache) went away while this was on a worker.
			if (const TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> Cache = Weak.Pin())
			{
				Cache->CompleteLoad(Path, MoveTemp(Result));
			}
		});
	};

	// The blocking-I/O pool, not the general task pool: the read is from T:, a network drive that can stall for
	// seconds, and the general pool's workers also run the editor's own tasks. Bounded by MaxInFlight either way.
	if (GIOThreadPool)
	{
		AsyncPool(*GIOThreadPool, MoveTemp(Work));
	}
	else
	{
		Async(EAsyncExecution::ThreadPool, MoveTemp(Work));
	}
}

FTheatreThumbnailCache::FDecodeResult FTheatreThumbnailCache::LoadAndDownscale(const FString& Path, int32 MaxDimension, const FString& DiskCacheDir)
{
	const double Start = FPlatformTime::Seconds();
	FDecodeResult Result = LoadAndDownscaleUntimed(Path, MaxDimension, DiskCacheDir);
	Result.WorkerMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	return Result;
}

FTheatreThumbnailCache::FDecodeResult FTheatreThumbnailCache::LoadAndDownscaleUntimed(const FString& Path, int32 MaxDimension, const FString& DiskCacheDir)
{
	FDecodeResult Result;

	IFileManager& FileManager = IFileManager::Get();
	const FFileStatData Stat = FileManager.GetStatData(*Path);
	if (!Stat.bIsValid || Stat.bIsDirectory)
	{
		Result.Error = TEXT("no such file");
		return Result;
	}

	const FString DiskPath = TheatreThumbnailCacheImpl::DiskCachePathFor(DiskCacheDir, Path, Stat.FileSize, Stat.ModificationTime, MaxDimension);

	if (!DiskPath.IsEmpty())
	{
		FImage Cached;
		if (TheatreThumbnailCacheImpl::ReadImageFile(*DiskPath, Cached) && Cached.SizeX > 0 && Cached.SizeY > 0)
		{
			Cached.CopyTo(Result.Image, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
			Result.bOk = true;
			Result.bFromDiskCache = true;
			return Result;
		}
		// Absent or unreadable (half-written by a crashed session): fall through and regenerate it.
	}

	FImage Source;
	if (!TheatreThumbnailCacheImpl::ReadImageFile(*Path, Source) || Source.SizeX <= 0 || Source.SizeY <= 0)
	{
		Result.Error = TEXT("not a decodable image");
		return Result;
	}

	const FIntPoint Size = FitWithin(Source.SizeX, Source.SizeY, MaxDimension);
	if (Size.X == Source.SizeX && Size.Y == Source.SizeY)
	{
		Source.CopyTo(Result.Image, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	}
	else
	{
		FImageCore::ResizeImageAllocDest(Source, Result.Image, Size.X, Size.Y, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	}
	Result.bOk = true;

	if (!DiskPath.IsEmpty())
	{
		// Write-then-rename so a second editor (or a crash mid-write) never leaves a torn file under the final name.
		// Ends in .png on purpose: SaveImageByExtension picks the encoder from the extension.
		const FString TempPath = FString::Printf(TEXT("%s.%s.tmp.png"), *FPaths::GetBaseFilename(DiskPath, /*bRemovePath*/ false), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		if (FImageUtils::SaveImageByExtension(*TempPath, Result.Image))
		{
			if (!FileManager.Move(*DiskPath, *TempPath, /*Replace*/ true, /*EvenIfReadOnly*/ true, /*Attributes*/ false, /*bDoNotRetryOrError*/ true))
			{
				FileManager.Delete(*TempPath, false, true, true);
			}
		}
		// A failed disk-cache write is not an error: the thumbnail is still shown, it is just regenerated next session.
	}

	return Result;
}

FIntPoint FTheatreThumbnailCache::FitWithin(int32 SizeX, int32 SizeY, int32 MaxDimension)
{
	SizeX = FMath::Max(1, SizeX);
	SizeY = FMath::Max(1, SizeY);
	MaxDimension = FMath::Max(1, MaxDimension);

	const int32 Longest = FMath::Max(SizeX, SizeY);
	if (Longest <= MaxDimension)
	{
		return FIntPoint(SizeX, SizeY);
	}

	const double Scale = static_cast<double>(MaxDimension) / static_cast<double>(Longest);
	return FIntPoint(
		FMath::Clamp(FMath::RoundToInt(SizeX * Scale), 1, MaxDimension),
		FMath::Clamp(FMath::RoundToInt(SizeY * Scale), 1, MaxDimension));
}

void FTheatreThumbnailCache::CompleteLoad(const FString& Path, FDecodeResult&& Result)
{
	check(IsInGameThread());

	InFlight = FMath::Max(0, InFlight - 1);

	FEntry* Entry = Entries.Find(Path);
	if (!Entry || Entry->State != EState::Loading)
	{
		// Loading entries are never removed (CancelQueued / Invalidate / eviction skip them), so this is purely
		// defensive. Keep the slot accounting right and move on.
		Pump();
		return;
	}

	UTexture2D* Texture = nullptr;
	if (Result.bOk)
	{
		const double TextureStart = FPlatformTime::Seconds();
		Texture = FImageUtils::CreateTexture2DFromImage(Result.Image);
		WindowTextureMs += (FPlatformTime::Seconds() - TextureStart) * 1000.0;
	}

	WindowWorkerMs += Result.WorkerMs;

	if (Texture)
	{
		Entry->State = EState::Ready;
		Entry->Texture = Texture;
		Entry->LastUse = ++UseClock;
		++ReadyCount;
		++WindowDecoded;
		WindowDiskHits += Result.bFromDiskCache ? 1 : 0;
		EvictOverCap(Path);
	}
	else
	{
		Entry->State = EState::Missing;
		Entry->Texture = nullptr;
		++WindowMissing;
		UE_LOG(LogTheatreAssetLibrary, Verbose, TEXT("Thumbnail missing '%s': %s"), *Path,
			Result.Error.IsEmpty() ? TEXT("texture creation failed") : *Result.Error);
	}

	// Entry may be gone after eviction of OTHER entries (TMap removal can relocate) - do not touch it below.
	ThumbnailLoaded.Broadcast(Path, Texture);
	Pump();
}

void FTheatreThumbnailCache::EvictOverCap(const FString& Keep)
{
	while (ReadyCount > Settings.MaxTextures)
	{
		const FString* Oldest = nullptr;
		uint64 OldestUse = MAX_uint64;
		for (const TPair<FString, FEntry>& Pair : Entries)
		{
			if (Pair.Value.State == EState::Ready && Pair.Value.LastUse < OldestUse && Pair.Key != Keep)
			{
				Oldest = &Pair.Key;
				OldestUse = Pair.Value.LastUse;
			}
		}
		if (!Oldest)
		{
			return;
		}
		// The texture is now unreferenced BY THE CACHE; a tile that still shows it keeps it alive (see header).
		const FString Victim = *Oldest;
		Entries.Remove(Victim);
		--ReadyCount;
	}
}

bool FTheatreThumbnailCache::LogStats(float /*DeltaTime*/)
{
	if (WindowDecoded > 0 || WindowMissing > 0)
	{
		UE_LOG(LogTheatreAssetLibrary, Log,
			TEXT("Thumbnails (last %.0f s): %d decoded (%d from disk cache), %d missing; worker %.1f ms total, texture creation %.1f ms total (game thread); %d ready, %d loading, %d queued"),
			TheatreThumbnailCacheImpl::StatsWindowSeconds, WindowDecoded, WindowDiskHits, WindowMissing,
			WindowWorkerMs, WindowTextureMs, ReadyCount, InFlight, Queue.Num());
	}
	WindowDecoded = 0;
	WindowDiskHits = 0;
	WindowMissing = 0;
	WindowWorkerMs = 0.0;
	WindowTextureMs = 0.0;
	return true;
}

void FTheatreThumbnailCache::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TPair<FString, FEntry>& Pair : Entries)
	{
		if (Pair.Value.Texture)
		{
			Collector.AddReferencedObject(Pair.Value.Texture);
		}
	}
}

FString FTheatreThumbnailCache::GetReferencerName() const
{
	return TEXT("FTheatreThumbnailCache");
}
