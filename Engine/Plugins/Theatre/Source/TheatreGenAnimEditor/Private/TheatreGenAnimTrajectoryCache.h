// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class UTheatreGenAnimTake;

/** One take's sampled root trajectory (doc 55 S3.1 querylib.get_gen_anim_root_trajectory, UE cm/degrees). */
struct FTheatreGenAnimTrajectorySample
{
	bool bValid = false;
	FString Error;
	TArray<int32> Frames;
	TArray<FVector> LocationsUE;
	TArray<float> YawDegrees;
	TArray<FVector> Forward;
	FString CachePath;

	/** Interpolation-free lookup used by D10 proximity (doc 55 PF11): outside the sampled range,
	 *  holds the first/last sample rather than extrapolating. Empty trajectory -> false. */
	bool SampleAtFrame(int32 Frame, FVector& OutLocation) const;
};

/**
 * Per-take cache of get_gen_anim_root_trajectory, keyed by (take GUID, GetBakeCachePath()) so a
 * take is refetched only when its bake cache actually changes (doc 55 S9) - not on every card
 * paint, not on every OnGenAnimTakesChanged that leaves the cache path unchanged.
 *
 * CallPython is Private to the Theatre module and not exported (doc 55's escape hatch, S2
 * "Consumes"): this goes through the public UTheatreStatics::TheatreExecutePythonCmdJson instead,
 * with its own copy of the repr()-unescape step TheatreGenAnimDispatch.cpp's CallPython performs
 * (see the .cpp - comment there names the source file this is copy-adapted from).
 */
class FTheatreGenAnimTrajectoryCache
{
public:
	/** Fetch (or return the cached) trajectory for Take. Never null; check bValid/Error on failure. */
	const FTheatreGenAnimTrajectorySample& Get(UTheatreGenAnimTake* Take);

	/** Drop every cached entry (shot unload / stage change). */
	void Reset();

private:
	struct FEntry
	{
		FString CachePathAtFetch;
		FTheatreGenAnimTrajectorySample Sample;
	};

	static bool FetchFromPython(UTheatreGenAnimTake* Take, FTheatreGenAnimTrajectorySample& OutSample, FString& OutError);

	TMap<FGuid, FEntry> CacheByGuid;
};
