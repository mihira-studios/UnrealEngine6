// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// SPIKE-INTERNAL. A hooked, single-run entry into the RecordPathSpike machinery in
// TheatreGenAnimBakeSpike.cpp (world-ticked proxy, FApp fixed step, corner rounding, goal approach,
// settle detection), for callers that need the per-step pose rather than the A/B determinism report
// (the doc 53 Phase B read-back spike). Theatre.GenAnim.RecordPathSpike / RecordSpike / .Abort keep
// their exact CLI and behaviour: every hook below defaults to "absent", and the A/B path never sets one.
// =====================================================================================

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

class ATheatreCharacterProxy;

namespace TheatreGenAnimBakeSpike
{
	struct FHookedPathRecordParams
	{
		/** [0] = start feet, then each authored point. Interior points are pass-through corners, rounded as RecordPathSpike rounds them. */
		TArray<FVector> Authored;
		/** Same length as Authored; [i] = cruise cm/s on the leg INTO point i ([0] ignored). */
		TArray<float> LegSpeeds;
		float Hz = 72.0f;
		/** World frames to record (the post-tick sampler fires once per frame, step 0 = after the first world tick). */
		int32 NumSteps = 0;
		/** Unset = face the first leg (RecordPathSpike behaviour). Set = actor spawn yaw in degrees. */
		TOptional<float> SpawnYawDeg;
		double TimeoutSeconds = 120.0;
		FString CsvPrefix = TEXT("hookedpathrecord");

		/** Right after the proxy is spawned and configured, before its first world tick. */
		TFunction<void(ATheatreCharacterProxy* /*Actor*/)> OnSpawned;
		/** Once per world frame, from FWorldDelegates::OnWorldPostActorTick, after the recorder's own sampling. */
		TFunction<void(ATheatreCharacterProxy* /*Actor*/, int32 /*Step*/)> OnSample;
		/** Once, after the fixed step is restored and the proxy destroyed. bOk = the run completed; OffDtFrames MUST be 0 for a fixed-step recording. */
		TFunction<void(bool /*bOk*/, int32 /*OffDtFrames*/, int32 /*FramesRecorded*/)> OnComplete;
	};

	/** False (and logs) if a record spike is already running or the editor world is missing. On true, OnComplete is guaranteed to fire once. */
	bool StartHookedPathRecord(FHookedPathRecordParams&& Params);

	bool IsRecordActive();
}
