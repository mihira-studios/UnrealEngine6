// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Templates/UniquePtr.h"

/**
 * Per-SOURCE-layer monotonic change-epoch, machine-local and session-scoped.
 *
 * WHY (and why NOT mtime, and why NOT the outliner's ObjectsChanged fan-in):
 *  - The source memo key must stay stable while a piece of baked geometry is unchanged, and shift the
 *    instant its source layer's CONTENT changes. Disk mtime is unsafe (Windows CRT gives 1-second
 *    granularity — a sub-second republish would read as unchanged and serve a stale hit).
 *  - The epoch is bumped from pxr's SYNCHRONOUS, layer-level SdfNotice::LayersDidChangeSentPerLayer,
 *    which fires on genuine content changes (in-session authoring edits and reloads-with-diff) and, by
 *    design, NOT on a layer's initial load-from-file. That distinction is load-bearing: a heavy drop
 *    loads many payload layers, and if a "layer loaded" event bumped the epoch mid-drop the within-drop
 *    fan-out notices would each recompute a different key and never collapse. LayersDidChangeSentPerLayer
 *    gives exactly the invalidation semantics we need and none of the noise.
 *  - It is also emitted BEFORE the stage recomposes and spawns the re-parse, so the epoch is always
 *    current at parse time with no dependency on any deferred game-thread drain (the timing hazard that
 *    killed the batch-scoped attempt). We therefore register our OWN listener rather than borrowing the
 *    outliner store's deferred, stage-composed GetOnObjectsChanged (which also cannot see reloads and is
 *    not guaranteed to be attached).
 *
 * FAIL-SAFE: a layer never observed to change reads epoch 0 forever, so a record and a later hit that
 * both see 0 genuinely agree "unchanged since session start" (the listener is registered at module
 * startup, before any drop, and observes every layer). If a contributing source cannot resolve to a
 * stable, non-anonymous layer identity across drops, the translator refuses to build a key at all
 * (a real parse, never a stale hit) — that gate lives in the translator, not here.
 */
class FTheatreGeomSourceEpochTracker
{
public:
	static FTheatreGeomSourceEpochTracker& Get();

	/** Registers the SdfNotice listener. Game thread, called from module StartupModule. Idempotent. */
	void Startup();

	/** Revokes the SdfNotice listener. Game thread, called from module ShutdownModule. Idempotent. */
	void Shutdown();

	/** Current epoch for a resolved layer identifier; 0 means "never observed to change this session". */
	uint64 GetLayerEpoch(const FString& LayerIdentifier) const;

	/** Bumps a layer's epoch. Called from the notice handler (any thread) and directly by tests. */
	void BumpLayer(const FString& LayerIdentifier);

	/** Clears the epoch map. Tests only. */
	void Reset();

private:
	FTheatreGeomSourceEpochTracker() = default;
	~FTheatreGeomSourceEpochTracker();

	mutable FCriticalSection CriticalSection;
	TMap<FString, uint64> LayerEpoch;

	// pxr TfNotice listener + registration key, defined in the .cpp so this header stays pxr-free.
	struct FListenerImpl;
	TUniquePtr<FListenerImpl> Listener;
};
