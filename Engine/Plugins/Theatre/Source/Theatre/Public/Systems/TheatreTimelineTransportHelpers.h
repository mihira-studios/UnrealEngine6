// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Shared transport-strip formatting logic (Viewfinder redesign, Phase 4): play/pause icon choice
// and timecode/FPS text. Used by BOTH STheatreMediaPanel (TheatreTimeline module) and
// SCameraConsoleTimelineBar (TheatreCameraConsole module) so the two never format a timecode or
// pick a play/pause icon differently.
//
// Lives in the Theatre module -- the one module BOTH already depend on -- rather than either
// widget module owning it: TheatreCameraConsole must never depend on TheatreTimeline (see that
// module's own Build.cs comment about the reverse dependency STimelineOutliner needs), so this
// logic can't live there; and TheatreTimeline shouldn't have to depend on TheatreCameraConsole
// just to reuse three formatting functions. Plain free functions, not a UBlueprintFunctionLibrary
// UCLASS -- this is internal Slate-widget plumbing, not Blueprint-facing API.

#include "CoreMinimal.h"

class UTheatreTimeline;
struct FSlateBrush;

namespace TheatreTimelineTransportHelpers
{
	/** "Theatre.Icons.Pause" while Timeline is playing, else "Theatre.Icons.Play". Timeline may be
	 *  null (no editor subsystem available yet) -- returns the Play icon in that case. */
	THEATRE_API const FSlateBrush* GetPlayPauseIcon(const UTheatreTimeline* Timeline);

	/** HH:MM:SS:FF timecode for CurrentFrame at FrameRate frames/sec. */
	THEATRE_API FText FormatTimecode(int32 CurrentFrame, float FrameRate);

	/** e.g. "24fps". */
	THEATRE_API FText FormatFPS(float FrameRate);
}
