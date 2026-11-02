// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// SPIKE - the read-back spike's write / verify / restore path as callable entries, so another fixed-step harness
// (TheatreMontageSpike, doc 71 S1-P7) can record its OWN run and push it through the exact OW4 path:
//   Calibrate on a stage /chr/ slot -> WriteCache -> expected.csv -> lay backup -> AddAnimationToLayer (D8, SAVES the
//   lay) -> TheatreGenAnimBakeCommon::StartReadbackVerify -> Restore (D8 deactivation + byte-for-byte lay restore,
//   spike folder deleted).
// Same guards as Theatre.GenAnim.ReadbackSpike.Record, same state.json (so Theatre.GenAnim.ReadbackSpike.Restore
// still works after an editor restart), plus one more refusal: a slot whose lay Animation spec carries a GenAnim
// take payload (the recorded GenAnim baseline must never be deactivated by a spike).
// Throwaway with the spikes.
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreGenAnimBakeCommon.h"
#include "Templates/Function.h"

class USkeletalMesh;

namespace TheatreGenAnimReadbackSpike
{
	/**
	 * Validates and calibrates an externally driven recording on SlotPath (a /chr/ slot of the loaded shot). CachePath
	 * empty = <shot>/takes/<slot leaf>/genanim_readback_spike/<CacheStem>.usda. Nothing is written. False = refused
	 * (OutError says why; the full refusal is also logged in LogTheatreReadbackSpike).
	 */
	bool BeginExternalRecord(const FString& SlotPath, const FString& CachePath, const FString& CacheStem, FString& OutError);

	/** True between a successful BeginExternalRecord and Commit / Abandon. */
	bool IsExternalRecordPending();

	/** The stage frame cadence the recording must keep: one frame every N fixed steps (72 Hz / tcps). 0 if none pending. */
	int32 GetExternalStepsPerFrame();

	/**
	 * Writes the cache from Frames (one per stage frame, frame 0 = the first captured step), writes expected.csv,
	 * backs the lay up byte-for-byte, then ACTIVATES (AddAnimationToLayer saves the lay). Ends the pending record either
	 * way. On false nothing is active (OutError says why); on true the read-back is ACTIVE and RestoreActive must run.
	 */
	bool CommitExternalRecord(TArray<TheatreGenAnim::FSourceFrame>&& Frames, const USkeletalMesh* RecordedMesh, FString& OutError);

	/** Drops a pending record without writing anything. */
	void AbandonExternalRecord();

	enum class EVerifyStart : uint8
	{
		Started,
		/** The stage actor does not compose the cache yet (only returned when bLoud is false - poll again). */
		NotReady,
		Failed,
	};

	/**
	 * Starts TheatreGenAnimBakeCommon::StartReadbackVerify on the ACTIVE read-back (state.json + expected.csv). bLoud
	 * false = the precondition check is silent and a not-yet-composed cache returns NotReady. OnDone fires once, only
	 * when Started is returned.
	 */
	EVerifyStart TryStartActiveVerify(int32 FrameStep, bool bLoud, TFunction<void(const TheatreGenAnimBakeCommon::FReadbackVerifyResult&)> OnDone,
		FString& OutError);

	/** Theatre.GenAnim.ReadbackSpike.Restore as a call. True = the lay is byte-identical to its backup and the spike folder handled. */
	bool RestoreActive();

	/** True if state.json says a read-back is still ACTIVE (Restore has not run). */
	bool IsReadbackActive();
}
