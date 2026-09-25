// Copyright Mihira Visual Labs Pvt Ltd.

#include "Systems/TheatreTimelineTransportHelpers.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"

namespace TheatreTimelineTransportHelpers
{
	const FSlateBrush* GetPlayPauseIcon(const UTheatreTimeline* Timeline)
	{
		if (Timeline && Timeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		{
			return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Pause");
		}
		return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Play");
	}

	FText FormatTimecode(int32 CurrentFrame, float FrameRate)
	{
		const int32 WholeFrameRate = FMath::Max(1, FMath::RoundToInt(FrameRate));
		const float TotalSeconds = FrameRate > 0.f ? CurrentFrame / FrameRate : 0.f;

		const int32 Hours = FMath::FloorToInt(TotalSeconds / 3600.f);
		const int32 Minutes = FMath::FloorToInt(TotalSeconds / 60.f) % 60;
		const int32 Seconds = FMath::FloorToInt(TotalSeconds) % 60;
		const int32 Frames = CurrentFrame % WholeFrameRate;

		return FText::FromString(FString::Printf(TEXT("%02d:%02d:%02d:%02d"), Hours, Minutes, Seconds, Frames));
	}

	FText FormatFPS(float FrameRate)
	{
		return FText::FromString(FString::Printf(TEXT("%.0ffps"), FrameRate));
	}
}
