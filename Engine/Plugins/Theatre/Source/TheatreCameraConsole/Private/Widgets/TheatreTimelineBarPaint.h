// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Shared pre/post-roll hatch paint for the timeline bar's ruler lane and clip lanes (doc 66 §9A.4).
// Inline free functions in a named namespace (not an anonymous one) so unity builds can't collide.

#include "CoreMinimal.h"
#include "FTheatreAppStyle.h"
#include "Misc/FrameNumber.h"
#include "Misc/Optional.h"
#include "Math/Range.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"

namespace TheatreTimelineBarPaint
{
	/** Dimmed fill + 45-degree stripes over [X0, X1] (lane-local px), full lane height. */
	inline void PaintHatchBand(FSlateWindowElementList& OutDrawElements, const FGeometry& AllottedGeometry, int32 LayerId,
		ESlateDrawEffect DrawEffects, float X0, float X1)
	{
		const FVector2f Size = FVector2f(AllottedGeometry.GetLocalSize());
		X0 = FMath::Max(X0, 0.f);
		X1 = FMath::Min(X1, Size.X);
		if (X1 - X0 < 1.f || Size.Y <= 0.f)
		{
			return;
		}

		FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2f(X1 - X0, Size.Y), FSlateLayoutTransform(FVector2f(X0, 0.f))),
			FAppStyle::GetBrush("WhiteBrush"), DrawEffects,
			FTheatreAppStyle::Get().GetColor("Theatre.Colours.PanelBackground").CopyWithNewOpacity(0.55f));

		constexpr float StripeSpacing = 8.f;
		const float H = Size.Y;
		const FLinearColor StripeColour = FTheatreAppStyle::Get().GetColor("Theatre.Colours.RulerTick").CopyWithNewOpacity(0.5f);
		const FPaintGeometry LaneGeometry = AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform());
		int32 Guard = 0;
		// Stripe "/" from (C, H) up to (C + H, 0); clipped to the band's X range by trimming Y.
		for (float C = X0 - H; C < X1 && Guard++ < 2048; C += StripeSpacing)
		{
			const float YLo = FMath::Max(0.f, C + H - X1);
			const float YHi = FMath::Min(H, C + H - X0);
			if (YHi - YLo < 0.5f)
			{
				continue;
			}
			const TArray<FVector2f> Points = { FVector2f(C + H - YLo, YLo), FVector2f(C + H - YHi, YHi) };
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId, LaneGeometry, Points, DrawEffects, StripeColour, true, 1.f);
		}
	}

	/** Hatches the parts of PrePostRoll that lie OUTSIDE the shot range [ShotStart, ShotEnd]. No-op when
	 *  PrePostRoll is unset/unbounded. */
	inline void PaintPrePostRollHatch(FSlateWindowElementList& OutDrawElements, const FGeometry& AllottedGeometry, int32 LayerId,
		ESlateDrawEffect DrawEffects, const TOptional<TRange<FFrameNumber>>& PrePostRoll,
		FFrameNumber ViewMin, float PixelsPerFrame, FFrameNumber ShotStart, FFrameNumber ShotEnd)
	{
		if (!PrePostRoll.IsSet() || !PrePostRoll->HasLowerBound() || !PrePostRoll->HasUpperBound())
		{
			return;
		}
		auto FrameToX = [ViewMin, PixelsPerFrame](FFrameNumber Frame) -> float
		{
			return static_cast<float>((Frame - ViewMin).Value) * PixelsPerFrame;
		};
		const FFrameNumber RollStart = PrePostRoll->GetLowerBoundValue();
		const FFrameNumber RollEnd = PrePostRoll->GetUpperBoundValue();
		if (RollStart < ShotStart)
		{
			PaintHatchBand(OutDrawElements, AllottedGeometry, LayerId, DrawEffects, FrameToX(RollStart), FrameToX(ShotStart));
		}
		if (RollEnd > ShotEnd)
		{
			PaintHatchBand(OutDrawElements, AllottedGeometry, LayerId, DrawEffects, FrameToX(ShotEnd), FrameToX(RollEnd));
		}
	}
}
