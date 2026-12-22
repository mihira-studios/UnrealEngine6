// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// TheatreBlockingGraph - the PURE layout of choreoGRAPH's graph view (doc 98 G0; lead 2026-10-28: "all four start off as four nodes, who
// can transition to the next mark ... when we want them to act with someone ... a specialist node").
//
// One LANE per cast member (its tray take), one NODE per mark, one EDGE per leg, one BAND per tie (Together = an "Arrive with" leader mark
// and every follower mark that names it; Takedown = the victim's mark and the attacker's). x IS TIME (doc 98 section 1, MY call): a node's
// left edge sits at its predicted arrival, pushed right only as far as needed to keep a lane's nodes in route order and apart. Nothing
// here is stored and nothing is free-form: the layout is a function of the take views and the ties.
//
// No widgets, no services, no Python: lanes + ties in, rectangles out (Theatre.Blocking.Graph.*).
// =====================================================================================

#include "CoreMinimal.h"
#include "TheatreBlockingTies.h"

namespace TheatreBlockingGraph
{
	struct FMarkInput
	{
		FString Name;
		/** The solve preview's arrival, seconds from the shot's first frame. Unset = not predicted (yet): placed after its predecessor. */
		TOptional<double> ArriveSeconds;
	};

	struct FLaneInput
	{
		FString Prim;
		/** In route order, START first. Empty = the take did not read (an empty lane). */
		TArray<FMarkInput> Marks;
	};

	struct FLayoutParams
	{
		float PixelsPerSecond = 90.f;
		/** Lane header column; time 0 sits here. */
		float LeftMargin = 132.f;
		float RightMargin = 48.f;
		float NodeWidth = 112.f;
		float NodeHeight = 104.f;
		/** The least space between two nodes of one lane. */
		float MinNodeGap = 24.f;
		float LaneHeight = 168.f;
		float CollapsedLaneHeight = 28.f;
		float LaneGap = 12.f;
		/** A dot standing for a node on a collapsed lane. */
		float DotSize = 8.f;
		/** How far a band reaches past the nodes it holds. */
		float BandPad = 14.f;
		/** More lanes than this: only the focused lanes and the lanes tied to them stay open (doc 98 G5). */
		int32 MaxExpandedLanes = 6;
	};

	struct FLaneRect
	{
		FString Prim;
		float Top = 0.f;
		float Height = 0.f;
		bool bCollapsed = false;
	};

	struct FNodeRect
	{
		int32 Lane = INDEX_NONE;
		int32 Mark = INDEX_NONE;
		FVector2f TopLeft = FVector2f::ZeroVector;
		FVector2f Size = FVector2f::ZeroVector;
		/** Placed at its predicted arrival (false = no prediction, or pushed right past it to keep the lane in order). */
		bool bAtPrediction = false;

		FVector2f Centre() const { return TopLeft + Size * 0.5f; }
		float Right() const { return TopLeft.X + Size.X; }
	};

	/** The leg into Nodes[Lane][ToMark] from the node before it. */
	struct FEdge
	{
		int32 Lane = INDEX_NONE;
		int32 ToMark = INDEX_NONE;
		FVector2f From = FVector2f::ZeroVector;
		FVector2f To = FVector2f::ZeroVector;
	};

	/** One tie drawn as a band across the lanes it joins. */
	struct FTieBand
	{
		TheatreBlockingTies::ETieKind Kind = TheatreBlockingTies::ETieKind::ArriveWith;
		/** The side every member waits for: the "Arrive with" leader / the takedown victim. */
		FString LeaderPrim;
		FString LeaderMark;
		/** Indices into the input links. */
		TArray<int32> Links;
		/** Lanes the band holds, top to bottom (the leader's included). */
		TArray<int32> Lanes;
		FVector2f TopLeft = FVector2f::ZeroVector;
		FVector2f Size = FVector2f::ZeroVector;
	};

	struct FLayout
	{
		TArray<FLaneRect> Lanes;
		/** Per lane, per mark (parallel to the lane's Marks). */
		TArray<TArray<FNodeRect>> Nodes;
		TArray<FEdge> Edges;
		TArray<FTieBand> Bands;
		/** Links that name a lane or mark not in the input (a character outside the cast, a mark deleted since): not drawn. */
		TArray<int32> Unplaced;
		FVector2f Size = FVector2f::ZeroVector;

		const FNodeRect* FindNode(int32 Lane, int32 Mark) const
		{
			return Nodes.IsValidIndex(Lane) && Nodes[Lane].IsValidIndex(Mark) ? &Nodes[Lane][Mark] : nullptr;
		}
	};

	/** x of a time, in the layout's space. */
	inline float TimeToX(double Seconds, const FLayoutParams& Params)
	{
		return Params.LeftMargin + static_cast<float>(Seconds) * Params.PixelsPerSecond;
	}

	/**
	 * The lanes to keep open: every lane while there are at most MaxExpandedLanes; otherwise the Focused lanes and every lane tied to one of
	 * them (same tie group), and nothing else - with no focus, the first MaxExpandedLanes lanes.
	 */
	TSet<FString> ExpandedLanes(const TArray<FLaneInput>& Lanes, const TheatreBlockingTies::FTieGraph& Ties, const TArray<FString>& Focused,
		const FLayoutParams& Params);

	/**
	 * The layout. Lanes are laid out in the given order (the caller orders them - LaneOrder). Links: the tie links among the cast (both kinds);
	 * links with the same kind and the same leader prim + mark share ONE band ("Together" with several followers is one band).
	 */
	FLayout Compute(const TArray<FLaneInput>& Lanes, const TArray<TheatreBlockingTies::FTieLink>& Links, const TSet<FString>& Expanded,
		const FLayoutParams& Params = FLayoutParams());

	/** Lane order: each tie group together in its own member order (root leader first), groups in the tie graph's order, then the untied in
	 *  the given cast order. Prims not in Cast are left out. */
	TArray<FString> LaneOrder(const TArray<FString>& Cast, const TheatreBlockingTies::FTieGraph& Ties);

	/** The time ruler's step: the smallest of 1, 2, 5, 10, 20, 30, 60 s whose ticks are at least MinPixels apart. */
	double RulerStepSeconds(float PixelsPerSecond, float MinPixels = 60.f);
}
