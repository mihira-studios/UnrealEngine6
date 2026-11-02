// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraTimelineScrubLane.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Systems/TheatreTimeline.h"
#include "Widgets/TheatreTimelineBarPaint.h"

namespace
{
	constexpr int32 MinPixelsPerDisplayTick = 12;
	// In frame units (not seconds, unlike STimeSlider's near-identical constant) -- the console
	// ruler works purely in FFrameNumber space, so the smallest spacing step is "1 frame".
	constexpr float MinDisplayTickSpacing = 1.f;
	constexpr int32 Divider = 6;

	/** Same odd/even power-of-ten progression STimeSlider::GetNextSpacing uses, adapted to integer
	 *  frame spacings (1, 5, 10, 50, 100, 500, 1000, ...) instead of fractional seconds. */
	float GetNextSpacing(uint32 CurrentStep)
	{
		if (CurrentStep & 0x01)
		{
			return FMath::Pow(10.f, 0.5f * static_cast<float>(CurrentStep - 1) + 1.f);
		}
		return 0.5f * FMath::Pow(10.f, 0.5f * static_cast<float>(CurrentStep) + 1.f);
	}

	float DetermineOptimalSpacing(float PixelsPerFrame, int32 MinTickPx, float MinSpacing)
	{
		if (PixelsPerFrame <= 0.f)
		{
			return MinSpacing;
		}
		uint32 Step = 0;
		float Spacing = MinSpacing;
		while (Spacing * PixelsPerFrame < static_cast<float>(MinTickPx))
		{
			Spacing = MinSpacing * GetNextSpacing(Step);
			++Step;
		}
		return Spacing;
	}

	struct FPlayheadGlowPass
	{
		float Thickness;
		float Opacity;
	};

	const FPlayheadGlowPass PlayheadGlowPasses[] = {
		{ 13.0f, 0.08f },
		{ 10.0f, 0.12f },
		{  7.0f, 0.18f },
		{  4.5f, 0.26f },
		{  2.5f, 0.38f },
	};
}

void SCameraTimelineScrubLane::Construct(const FArguments& InArgs)
{
	PrePostRoll = InArgs._PrePostRoll;
	Clipping = EWidgetClipping::ClipToBounds;
}

FVector2D SCameraTimelineScrubLane::ComputeDesiredSize(float) const
{
	return FVector2D(100.f, 24.f);
}

UTheatreTimeline* SCameraTimelineScrubLane::GetTimeline()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
}

int32 SCameraTimelineScrubLane::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	UTheatreTimeline* TSS = GetTimeline();
	if (!TSS)
	{
		return LayerId;
	}

	const ESlateDrawEffect DrawEffects = bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	const FVector2D Size = AllottedGeometry.GetLocalSize();

	const TRange<FFrameNumber> ViewRange = TSS->GetViewRange();
	const FFrameNumber ViewMin = ViewRange.GetLowerBoundValue();
	const FFrameNumber ViewMax = ViewRange.GetUpperBoundValue();
	const float ViewSpanFrames = static_cast<float>((ViewMax - ViewMin).Value);
	if (ViewSpanFrames <= 0.f || Size.X <= 0.f)
	{
		return LayerId;
	}
	const float PixelsPerFrame = static_cast<float>(Size.X) / ViewSpanFrames;

	auto FrameToX = [ViewMin, PixelsPerFrame](FFrameNumber Frame) -> float
	{
		return static_cast<float>((Frame - ViewMin).Value) * PixelsPerFrame;
	};

	// Pre/post-roll hatch (Blocking only; no-op while PrePostRoll is unset). Under everything else.
	TheatreTimelineBarPaint::PaintPrePostRollHatch(OutDrawElements, AllottedGeometry, LayerId, DrawEffects,
		PrePostRoll.Get(TOptional<TRange<FFrameNumber>>()), ViewMin, PixelsPerFrame, TSS->GetStartFrame(), TSS->GetEndFrame());

	// Playback start/end markers -- plain coloured lines through the ruler's full height, tinted
	// with the same tokens the real ruler's brushes use (Theatre.Colours.PlaybackStart/End); the
	// Sequencer-borrowed wedge brush STimeSlider uses isn't worth pulling that engine style in for.
	{
		const float StartX = FrameToX(TSS->GetStartFrame());
		const float EndX = FrameToX(TSS->GetEndFrame());
		const TArray<FVector2f> RangeLine = { FVector2f(0.f, 0.f), FVector2f(0.f, static_cast<float>(Size.Y)) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2f(1.f, static_cast<float>(Size.Y)), FSlateLayoutTransform(FVector2f(StartX, 0.f))),
			RangeLine, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlaybackStart"), false, 2.f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2f(1.f, static_cast<float>(Size.Y)), FSlateLayoutTransform(FVector2f(EndX, 0.f))),
			RangeLine, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlaybackEnd"), false, 2.f);
	}

	// Ticks + 4-digit frame labels.
	const float Spacing = DetermineOptimalSpacing(PixelsPerFrame, MinPixelsPerDisplayTick, MinDisplayTickSpacing);
	const int32 HalfDivider = FMath::Max(1, Divider / 2);
	int32 OffsetNum = FMath::FloorToInt32(static_cast<float>(ViewMin.Value) / Spacing);
	const FSlateFontInfo SmallFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small");
	const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

	int32 GuardCount = 0;
	FFrameNumber TickFrame(static_cast<int32>(OffsetNum * Spacing));
	while (TickFrame < ViewMax && GuardCount++ < 4096)
	{
		const float X = FrameToX(TickFrame);
		const uint32 AbsOffset = FMath::Abs(OffsetNum);

		if (AbsOffset % Divider == 0)
		{
			const TArray<FVector2f> Points = { FVector2f(0.f, 0.f), FVector2f(0.f, static_cast<float>(Size.Y)) };
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
				AllottedGeometry.ToPaintGeometry(FVector2f(1.f, static_cast<float>(Size.Y)), FSlateLayoutTransform(FVector2f(X, 0.f))),
				Points, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.RulerTick"), false);

			const FString FrameString = FString::Printf(TEXT("%04d"), TickFrame.Value);
			const FVector2f TextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(FrameString, SmallFont));
			FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
				AllottedGeometry.ToPaintGeometry(FVector2D(TextSize), FSlateLayoutTransform(FVector2f(X + 5.f, (static_cast<float>(Size.Y) - TextSize.Y) * 0.5f))),
				FrameString, SmallFont, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"));
		}
		else
		{
			const float MinorHeight = AbsOffset % HalfDivider == 0 ? 7.f : 4.f;
			const TArray<FVector2f> Points = { FVector2f(0.f, 0.f), FVector2f(0.f, MinorHeight) };
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1,
				AllottedGeometry.ToPaintGeometry(FVector2f(1.f, MinorHeight), FSlateLayoutTransform(FVector2f(X, (static_cast<float>(Size.Y) - MinorHeight) * 0.5f))),
				Points, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.RulerTickMinor"), false);
		}

		++OffsetNum;
		TickFrame = FFrameNumber(static_cast<int32>(OffsetNum * Spacing));
	}

	// Playhead -- widening/fading halo passes under a crisp core line, then a readout chip, the same
	// look STimeSlider::DrawPlayhead builds (duplicated here rather than made reusable across the
	// module boundary).
	const float PlayheadX = FrameToX(TSS->GetCurrentFrame());
	const FLinearColor GlowColour = FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlayheadGlow");
	const TArray<FVector2f> PlayheadPoints = { FVector2f(0.f, 0.f), FVector2f(0.f, static_cast<float>(Size.Y)) };
	const int32 PlayheadLayer = LayerId + 3;
	const FPaintGeometry PlayheadGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(1.f, 1.f), FSlateLayoutTransform(FVector2f(PlayheadX, 0.f)));
	for (const FPlayheadGlowPass& Pass : PlayheadGlowPasses)
	{
		FSlateDrawElement::MakeLines(OutDrawElements, PlayheadLayer, PlayheadGeometry, PlayheadPoints, DrawEffects,
			GlowColour.CopyWithNewOpacity(Pass.Opacity), true, Pass.Thickness);
	}
	FSlateDrawElement::MakeLines(OutDrawElements, PlayheadLayer, PlayheadGeometry, PlayheadPoints, DrawEffects,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.Playhead"), false, 1.f);

	const FString PlayheadString = FString::Printf(TEXT("%04d"), TSS->GetCurrentFrame().Value);
	const FSlateFontInfo ChipFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label");
	const FVector2f ChipTextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(PlayheadString, ChipFont));
	const FVector2f ChipPadding(10.f, 3.f);
	const FVector2f ChipSize(ChipTextSize.X + 2.f * ChipPadding.X, FMath::Min(static_cast<float>(Size.Y), ChipTextSize.Y + 2.f * ChipPadding.Y));
	const float ChipX = FMath::Clamp(PlayheadX - ChipSize.X * 0.5f, 0.f, FMath::Max(0.f, static_cast<float>(Size.X) - ChipSize.X));

	FSlateDrawElement::MakeBox(OutDrawElements, PlayheadLayer + 1,
		AllottedGeometry.ToPaintGeometry(FVector2D(ChipSize), FSlateLayoutTransform(FVector2f(ChipX, 0.f))),
		FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.PlayheadChip"), DrawEffects,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlayheadChip"));
	FSlateDrawElement::MakeText(OutDrawElements, PlayheadLayer + 2,
		AllottedGeometry.ToPaintGeometry(FVector2D(ChipTextSize), FSlateLayoutTransform(FVector2f(ChipX + ChipPadding.X, (ChipSize.Y - ChipTextSize.Y) * 0.5f))),
		PlayheadString, ChipFont, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.Playhead"));

	return PlayheadLayer + 2;
}

void SCameraTimelineScrubLane::ScrubToLocalX(const FGeometry& MyGeometry, float LocalX, bool bIsScrubbing) const
{
	UTheatreTimeline* TSS = GetTimeline();
	if (!TSS)
	{
		return;
	}

	const TRange<FFrameNumber> ViewRange = TSS->GetViewRange();
	const FFrameNumber ViewMin = ViewRange.GetLowerBoundValue();
	const FFrameNumber ViewMax = ViewRange.GetUpperBoundValue();
	const float ViewSpanFrames = static_cast<float>((ViewMax - ViewMin).Value);
	const float Width = MyGeometry.GetLocalSize().X;
	if (ViewSpanFrames <= 0.f || Width <= 0.f)
	{
		return;
	}

	const float Alpha = FMath::Clamp(LocalX / Width, 0.f, 1.f);
	int32 NewFrameValue = ViewMin.Value + FMath::RoundToInt(Alpha * ViewSpanFrames);
	// Clamped to the playback range, same as STimeSlider::GetTimeAtCursorPosition -- the ruler's
	// visible span (ViewRange) is deliberately wider than what's scrubbable.
	NewFrameValue = FMath::Clamp(NewFrameValue, TSS->GetStartFrame().Value, TSS->GetEndFrame().Value);
	TSS->SetCurrentTime(FFrameNumber(NewFrameValue));
}

bool SCameraTimelineScrubLane::IsOutsideShotWhileRollShown(const FGeometry& MyGeometry, float LocalX) const
{
	if (!PrePostRoll.Get(TOptional<TRange<FFrameNumber>>()).IsSet())
	{
		return false;
	}
	const UTheatreTimeline* TSS = GetTimeline();
	if (!TSS)
	{
		return false;
	}
	const TRange<FFrameNumber> ViewRange = TSS->GetViewRange();
	const FFrameNumber ViewMin = ViewRange.GetLowerBoundValue();
	const float ViewSpanFrames = static_cast<float>((ViewRange.GetUpperBoundValue() - ViewMin).Value);
	const float Width = MyGeometry.GetLocalSize().X;
	if (ViewSpanFrames <= 0.f || Width <= 0.f)
	{
		return false;
	}
	// Same cursor-to-frame mapping as ScrubToLocalX, minus the clamp to the playback range.
	const int32 RawFrame = ViewMin.Value + FMath::RoundToInt(FMath::Clamp(LocalX / Width, 0.f, 1.f) * ViewSpanFrames);
	return RawFrame < TSS->GetStartFrame().Value || RawFrame > TSS->GetEndFrame().Value;
}

FReply SCameraTimelineScrubLane::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		// Pre/post-roll is display-only: a press in the hatch (or any frame outside the shot) is
		// swallowed -- no capture, no drag, playhead unmoved. A drag that started inside the shot and
		// wanders out is still clamped by ScrubToLocalX, as today.
		if (IsOutsideShotWhileRollShown(MyGeometry, MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X))
		{
			return FReply::Handled();
		}
		bDragging = true;
		ScrubToLocalX(MyGeometry, MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X, /*bIsScrubbing*/ true);
		// See SCameraScrubStrip::OnMouseButtonDown's comment -- without this, Slate's own mouse-down
		// throttling would suppress the viewport's realtime rendering while scrubbing, so dragging
		// the playhead wouldn't visibly move anything until release.
		return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
	}
	return FReply::Unhandled();
}

FReply SCameraTimelineScrubLane::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragging && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDragging = false;
		ScrubToLocalX(MyGeometry, MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X, /*bIsScrubbing*/ false);
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SCameraTimelineScrubLane::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDragging && HasMouseCapture())
	{
		ScrubToLocalX(MyGeometry, MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X, /*bIsScrubbing*/ true);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}
