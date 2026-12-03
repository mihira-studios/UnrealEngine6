// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreTransientAssetCache.h"

#include "UObject/Package.h"
#include "USDAssetCache3.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreAssetCache, Log, All);

UUsdAssetCache3* TheatreTransientAssetCache::Create()
{
	UPackage* Transient = GetTransientPackage();
	const FName Name = MakeUniqueObjectName(Transient, UUsdAssetCache3::StaticClass(), TEXT("TheatreTransientUsdAssetCache"));
	// No RF_Transactional: undo must never resurrect or swap the cache.
	return NewObject<UUsdAssetCache3>(Transient, Name, RF_Transient);
}

bool TheatreTransientAssetCache::IsTransient(const UUsdAssetCache3* Cache)
{
	return Cache && Cache->GetOutermost() == GetTransientPackage();
}

bool TheatreTransientAssetCache::Apply(AUsdStageActor& StageActor)
{
	UUsdAssetCache3* Current = StageActor.AssetCache;
	if (IsTransient(Current))
	{
		return true;
	}
	if (Current && StageActor.GetUsdStage())
	{
		UE_LOG(LogTheatreAssetCache, Warning,
			TEXT("%s already has a stage loaded with the persistent asset cache %s; left as is (its generated assets stay /Game packages)."),
			*StageActor.GetName(), *Current->GetPathName());
		return false;
	}
	UUsdAssetCache3* Cache = Create();
	StageActor.SetUsdAssetCache(Cache);
	UE_LOG(LogTheatreAssetCache, Log, TEXT("%s: transient USD asset cache %s (was %s)."), *StageActor.GetName(), *Cache->GetPathName(),
		Current ? *Current->GetPathName() : TEXT("none"));
	return StageActor.AssetCache == Cache;
}
