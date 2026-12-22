// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "TheatreGenAnimProximityTypes.h"

struct FTheatreGenAnimTrajectorySample;


namespace TheatreGenAnim
{
	/**
	 * D10 proximity (doc 55 PF11): compares two characters' trajectories frame-by-frame (aligned by
	 * ABSOLUTE frame number, holding each trajectory's first/last sample outside its own range) and
	 * emits ONE warning per contiguous run where the horizontal centre distance drops below
	 * ThresholdCm, at that run's minimum.
	 *
	 * bDerivedThreshold selects the message wording: true (ThresholdCm derived from
	 * 2 x Theatre.Nav.AgentRadiusCm, doc 55 PF11's default) says "capsules overlap by X cm"; false
	 * (an explicit ProximityWarnCm override) says "below the Y cm warning distance" - overlap has no
	 * defined meaning against an arbitrary override.
	 *
	 * Trajectory frames are ABSOLUTE stage frames (get_gen_anim_root_trajectory runs start_frame..
	 * end_frame of the bake record); ShotStartFrame converts the reported time to seconds from shot
	 * start, matching PF11's "at 2.40 s (frame 1058)" example (F2 integration fix).
	 */
	TArray<FTheatreGenAnimProximityWarning> ComputeProximityWarnings(
		const FString& SlotA, const FTheatreGenAnimTrajectorySample& TrajA,
		const FString& SlotB, const FTheatreGenAnimTrajectorySample& TrajB,
		float ThresholdCm, bool bDerivedThreshold, double Fps, double ShotStartFrame);
}
