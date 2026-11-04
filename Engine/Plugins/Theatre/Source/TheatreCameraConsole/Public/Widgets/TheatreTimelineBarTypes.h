// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Plain-data types the shared timeline bar (SCameraConsoleTimelineBar) and its lanes consume
// (doc 66 §9A.4). Header-only, no widget dependencies, so SCameraConsoleTakeClipLane can take a
// decoration array without including the bar.

#include "CoreMinimal.h"
#include "Misc/FrameNumber.h"
#include "Math/Range.h"
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTheatreTakeBase;

namespace TheatreTimelineBar
{
	/** Rows visible at once in a multi-row TAKES section; the (cap+1)th row scrolls. */
	constexpr int32 MaxVisibleRows = 4;
}

/** Kind of a per-row decoration span (doc 66 §9A.4). Blocking-only. */
enum class ETheatreTimelineBarDecorationKind : uint8
{
	/** Thin bar along the TOP edge of the lane -- a moment's span. */
	Moment,
	/** Labelled segment filling the lower part of the lane -- one beat (arrive..leave). */
	Beat,
	/** Thin bar along the BOTTOM edge of the lane -- a wait / hold. */
	Wait
};

/** One span drawn over a row's lane. FrameRange is in the SAME frame space as the ruler (shot-local
 *  frames as UTheatreTimeline uses them); both bounds must be set, or the span is skipped. */
struct FTheatreTimelineBarDecoration
{
	TRange<FFrameNumber> FrameRange;
	ETheatreTimelineBarDecorationKind Kind = ETheatreTimelineBarDecorationKind::Moment;
	/** Drawn inside Beat segments only, clipped to the segment; ignored for Moment/Wait. */
	FText Label;
	/** FTheatreAppStyle colour token. NAME_None = per-kind default (Moment=Accent, Beat=TakeAnim,
	 *  Wait=TextMuted). A name that is not a registered token logs a style warning -- pass real ones. */
	FName ColourToken;
	/** Stale (e.g. unbaked/out-of-date) segment: drawn at reduced opacity. */
	bool bStale = false;
};

/** One row of the bar's TAKES section (doc 66 §9A.4). */
struct FTheatreTimelineBarRow
{
	FString PrimPath;
	/** The take whose clip the row's lane draws (doc 92 P1). Unset (default) = the bar looks it up itself with
	 *  UTheatreShots::GetActiveTakeForPrim(PrimPath) - today's camera row. Set = exactly this take, even when it is null
	 *  (the row has no take): that lookup cannot see Route takes (they live in UTheatreShots::RouteTakes, never in
	 *  ActorTakes / CameraTakes), and falling back to it would draw some OTHER take of the prim under a Route row. */
	TOptional<TWeakObjectPtr<UTheatreTakeBase>> Take;
	/** Empty = the bar derives "[prim name]/[active take name]" itself (today's camera-row label). */
	FText Label;
	TArray<FTheatreTimelineBarDecoration> Decorations;
	/** Highlights the row's label cell. Only honoured when the bar shows 2+ rows -- a single row
	 *  (today's Camera Console) is always drawn exactly as before. */
	bool bSelected = false;
};
