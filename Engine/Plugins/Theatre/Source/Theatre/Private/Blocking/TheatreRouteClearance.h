// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteClearance - the close-approach rule for Route takes (doc 94 section 7, slice S7; lead 2026-10-23).
//
// PURE (no world, no Python): given the root paths of the character takes that PLAY in the shot, which pairs came closer than the
// warning distance, when, and where. It restates TheatreGenAnimProximity's episode logic (TheatreGenAnimEditor/Private/
// TheatreGenAnimProximity.cpp: one warning per close stretch, at its closest frame, 2D centre distance) for Route takes; the GenAnim
// card is left alone so nothing GenAnim moves.
//
// The rules (lead):
//  - distance = 2D centre to centre; a stretch of consecutive frames strictly below the threshold is ONE episode, reported at its
//    closest frame (the earliest of equal closest frames);
//  - the SHOT range only: the first to the last frame of the shot - the pre / post-roll a bake stores is not on screen;
//  - characters only (the caller builds tracks for characters only);
//  - a track is never paired with itself, nor with another take of the SAME character (two alternates never play together);
//  - threshold <= 0 switches the check off (UTheatreGenAnimSettings::RouteClearanceWarnCm).
//
// Where the tracks come from is the caller's: UTheatreRouteClearanceService reads kept Play results from the baker and recorded
// takes from querylib.get_route_trajectory. This file also holds the wording and the "which leg was it on" lookup the cards use.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRouteClearance
{
	/** Lead 2026-10-23: capsules touching = 2 x the 34 cm agent radius (UTheatreGenAnimSettings::AgentRadiusCm), centre to centre. */
	inline constexpr double GDefaultWarnCm = 68.0;

	/** One character take's root path: a point per stage frame, FirstFrame onward (contiguous, UE cm, world). */
	struct FTrack
	{
		/** The character's slot prim (/world/{scope}/chr/{slot}): what "the same character" means. */
		FString CharacterPath;
		FString TakePath;
		int32 FirstFrame = 0;
		TArray<FVector> Locations;

		bool IsEmpty() const { return Locations.Num() == 0; }
		int32 LastFrame() const { return FirstFrame + Locations.Num() - 1; }
		bool Contains(int32 Frame) const { return Frame >= FirstFrame && Frame <= LastFrame(); }
		/** The point at Frame; only valid when Contains(Frame). */
		const FVector& At(int32 Frame) const { return Locations[Frame - FirstFrame]; }
	};

	struct FSettings
	{
		/** Centre-to-centre distance below which two characters are "too close"; <= 0 = off. */
		double ThresholdCm = GDefaultWarnCm;
		/** The shot's first and last frame (inclusive): the only frames looked at. */
		int32 ShotStartFrame = 0;
		int32 ShotEndFrame = 0;
		double Fps = 24.0;
	};

	/** One close stretch of one pair. */
	struct FEpisode
	{
		FString PrimA;
		FString PrimB;
		FString TakeA;
		FString TakeB;
		/** The closest 2D centre distance of the stretch, cm. */
		double ClosestCm = 0.0;
		/** The stretch's closest frame, and its seconds from the shot's first frame. */
		int32 Frame = 0;
		double TimeSeconds = 0.0;
		/** Both characters at that frame (UE cm, world). */
		FVector LocationA = FVector::ZeroVector;
		FVector LocationB = FVector::ZeroVector;
		/** The first and last frame of the stretch. */
		int32 FirstFrame = 0;
		int32 LastFrame = 0;
	};

	/**
	 * Every close stretch of every pair of Tracks, in time order (ties: pair order). Pairs are tracks i < j of different characters;
	 * an empty track, a threshold <= 0, a non-positive fps or an empty shot range give none. A frame that is not inside BOTH tracks
	 * is not looked at (nothing is held or invented past a take's stored range).
	 */
	TArray<FEpisode> ComputeEpisodes(const TArray<FTrack>& Tracks, const FSettings& Settings);

	/** One mark of a take with the preview's times (seconds from the shot's first frame); unset = the preview did not say. */
	struct FMarkTime
	{
		FString Name;
		TOptional<double> ArriveSeconds;
		TOptional<double> LeaveSeconds;
	};

	/** Which leg a moment falls on. From == To: standing on that mark. From < To: on the leg between them. INDEX_NONE both: unknown. */
	struct FMarkSpan
	{
		int32 From = INDEX_NONE;
		int32 To = INDEX_NONE;

		bool IsKnown() const { return From != INDEX_NONE; }
		bool IsAtMark() const { return From != INDEX_NONE && From == To; }
	};

	/**
	 * Where the character was at TimeSeconds, from its marks' predicted times (marks in route order). The START mark (index 0) counts as
	 * arrived from the beginning. The last mark it has arrived at, then: still inside its stay (<= its leave; a mark with no leave time
	 * is left at once) = AT that mark; past it and before the next mark's arrival = ON the leg to the next mark; after the last mark =
	 * AT it. Unknown (INDEX_NONE) when the preview gave no time that decides it. PURE.
	 */
	FMarkSpan ResolveMarkSpan(const TArray<FMarkTime>& Marks, double TimeSeconds);

	/** The warning, from one character's side: "comes within 52 cm of Manny2 at 3.4 s (m004 -> m005)". Span unknown: no bracket;
	 *  Span at a mark: "(at m005)". The distance is rounded UP, so "within N cm" is always true and never reads as the threshold unless
	 *  it is below it. */
	FString DescribeForCharacter(const FEpisode& Episode, const FString& OtherName, const FMarkSpan& Span, const TArray<FMarkTime>& Marks);

	/** The same close stretch, said once for the batch summary: "Manny1 and Manny2 come within 52 cm at 3.4 s". */
	FString DescribePair(const FEpisode& Episode, const FString& NameA, const FString& NameB);
}
