// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraConsoleTakeClipLane.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "Widgets/TheatreTimelineBarPaint.h"

void SCameraConsoleTakeClipLane::Construct(const FArguments& InArgs)
{
	Take = InArgs._Take;
	Decorations = InArgs._Decorations;
	PrePostRoll = InArgs._PrePostRoll;
	Clipping = EWidgetClipping::ClipToBounds;
}

FVector2D SCameraConsoleTakeClipLane::ComputeDesiredSize(float) const
{
	return FVector2D(100.f, 24.f);
}

UTheatreTimeline* SCameraConsoleTakeClipLane::GetTimeline()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
}

int32 SCameraConsoleTakeClipLane::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	UTheatreTimeline* TSS = GetTimeline();
	if (!TSS)
	{
		return LayerId;
	}

	const TRange<FFrameNumber> ViewRange = TSS->GetViewRange();
	const FFrameNumber ViewMin = ViewRange.GetLowerBoundValue();
	const FFrameNumber ViewMax = ViewRange.GetUpperBoundValue();
	const float ViewSpanFrames = static_cast<float>((ViewMax - ViewMin).Value);
	const FVector2D Size = AllottedGeometry.GetLocalSize();
	if (ViewSpanFrames <= 0.f || Size.X <= 0.f)
	{
		return LayerId;
	}

	const float PixelsPerFrame = static_cast<float>(Size.X) / ViewSpanFrames;
	const ESlateDrawEffect DrawEffects = bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	int32 MaxLayer = LayerId;

	// Pre/post-roll hatch (Blocking only; no-op while PrePostRoll is unset). Emitted first so a clip
	// that overlaps the roll draws over it.
	TheatreTimelineBarPaint::PaintPrePostRollHatch(OutDrawElements, AllottedGeometry, LayerId, DrawEffects,
		PrePostRoll.Get(TOptional<TRange<FFrameNumber>>()), ViewMin, PixelsPerFrame, TSS->GetStartFrame(), TSS->GetEndFrame());

	UTheatreTakeBase* TakeObj = Take.Get(TWeakObjectPtr<UTheatreTakeBase>()).Get();

	// Span the union of every section this take has -- a take usually has exactly one, but nothing
	// here assumes that.
	bool bFoundSection = false;
	FFrameNumber ClipStart, ClipEnd;
	FName ClipName;
	if (TakeObj)
	{
		TakeObj->ForEachSection([&bFoundSection, &ClipStart, &ClipEnd, &ClipName](const FTheatreSectionBase& Section)
		{
			if (!bFoundSection)
			{
				ClipStart = Section.StartFrame;
				ClipEnd = Section.EndFrame;
				ClipName = Section.Name;
				bFoundSection = true;
			}
			else
			{
				ClipStart = FFrameNumber(FMath::Min(ClipStart.Value, Section.StartFrame.Value));
				ClipEnd = FFrameNumber(FMath::Max(ClipEnd.Value, Section.EndFrame.Value));
			}
		});
	}

	// No take / no sections yet (a just-added, not-yet-recorded take): no clip bar. Decorations below
	// still paint.
	if (TakeObj && bFoundSection && ClipEnd > ClipStart)
	{
		const float StartX = static_cast<float>((ClipStart - ViewMin).Value) * PixelsPerFrame;
		const float EndX = static_cast<float>((ClipEnd - ViewMin).Value) * PixelsPerFrame;
		const float ClipWidth = FMath::Max(EndX - StartX, 2.f);

		FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2D(ClipWidth, Size.Y), FSlateLayoutTransform(FVector2D(StartX, 0.f))),
			FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"), DrawEffects,
			FTheatreAppStyle::Get().GetColor("Theatre.Colours.SectionFill"));

		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1,
			AllottedGeometry.ToPaintGeometry(FVector2D(ClipWidth, Size.Y), FSlateLayoutTransform(FVector2D(StartX, 0.f))),
			FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.Section.Rim"), DrawEffects);

		constexpr float IconSize = 14.f;
		constexpr float HorizontalPadding = 8.f;
		constexpr float IconLabelGap = 6.f;
		float TextX = StartX + HorizontalPadding;

		if (const FSlateBrush* Icon = TakeObj->GetIcon())
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2,
				AllottedGeometry.ToPaintGeometry(FVector2D(IconSize, IconSize), FSlateLayoutTransform(FVector2D(TextX, (Size.Y - IconSize) * 0.5f))),
				Icon, DrawEffects, TakeObj->GetIconColor().GetSpecifiedColor());
			TextX += IconSize + IconLabelGap;
		}

		const FString Label = ClipName.IsNone() ? TEXT("Take") : ClipName.ToString();
		const FSlateFontInfo BodyFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body");
		const float MaxTextWidth = FMath::Max(StartX + ClipWidth - TextX, 0.f);
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(FVector2D(MaxTextWidth, Size.Y), FSlateLayoutTransform(FVector2D(TextX, Size.Y * 0.5f - 6.f))),
			Label, BodyFont, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));

		MaxLayer = LayerId + 2;
	}

	// Moment / beat / wait spans (Blocking only; nothing is read or drawn while Decorations is unset).
	if (Decorations.IsSet())
	{
		const TArray<FTheatreTimelineBarDecoration> DecorationList = Decorations.Get(TArray<FTheatreTimelineBarDecoration>());
		constexpr float ThinBarHeight = 3.f;
		constexpr float BeatInsetTop = 6.f;
		constexpr float BeatInsetBottom = 4.f;
		const int32 DecorationLayer = LayerId + 3;
		const FSlateFontInfo SmallFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small");
		const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();

		for (const FTheatreTimelineBarDecoration& Decoration : DecorationList)
		{
			if (!Decoration.FrameRange.HasLowerBound() || !Decoration.FrameRange.HasUpperBound())
			{
				continue;
			}
			const float SpanStartX = static_cast<float>((Decoration.FrameRange.GetLowerBoundValue() - ViewMin).Value) * PixelsPerFrame;
			const float SpanEndX = static_cast<float>((Decoration.FrameRange.GetUpperBoundValue() - ViewMin).Value) * PixelsPerFrame;
			if (SpanEndX < SpanStartX || SpanEndX < 0.f || SpanStartX > static_cast<float>(Size.X))
			{
				continue;
			}
			const float SpanWidth = FMath::Max(SpanEndX - SpanStartX, 2.f);

			FName DefaultToken(TEXT("Theatre.Colours.Accent"));
			if (Decoration.Kind == ETheatreTimelineBarDecorationKind::Beat)
			{
				DefaultToken = FName(TEXT("Theatre.Colours.TakeAnim"));
			}
			else if (Decoration.Kind == ETheatreTimelineBarDecorationKind::Wait)
			{
				DefaultToken = FName(TEXT("Theatre.Colours.TextMuted"));
			}
			FLinearColor Colour = FTheatreAppStyle::Get().GetColor(Decoration.ColourToken.IsNone() ? DefaultToken : Decoration.ColourToken);
			if (Decoration.bStale)
			{
				Colour.A *= 0.4f;
			}

			if (Decoration.Kind == ETheatreTimelineBarDecorationKind::Beat)
			{
				const float BeatHeight = FMath::Max(static_cast<float>(Size.Y) - BeatInsetTop - BeatInsetBottom, 2.f);
				FSlateDrawElement::MakeBox(OutDrawElements, DecorationLayer,
					AllottedGeometry.ToPaintGeometry(FVector2D(SpanWidth, BeatHeight), FSlateLayoutTransform(FVector2D(SpanStartX, BeatInsetTop))),
					FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"), DrawEffects, Colour);

				if (!Decoration.Label.IsEmpty())
				{
					const FString BeatLabel = Decoration.Label.ToString();
					const FVector2f TextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(BeatLabel, SmallFont));
					// Only when it fits with a little padding -- a clipped label reads as noise.
					if (TextSize.X + 8.f <= SpanWidth)
					{
						FSlateDrawElement::MakeText(OutDrawElements, DecorationLayer + 1,
							AllottedGeometry.ToPaintGeometry(FVector2D(TextSize), FSlateLayoutTransform(FVector2f(SpanStartX + 4.f, BeatInsetTop + (BeatHeight - TextSize.Y) * 0.5f))),
							BeatLabel, SmallFont, DrawEffects, FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));
					}
				}
			}
			else
			{
				// Moment hugs the top edge, Wait the bottom edge.
				const float BarY = Decoration.Kind == ETheatreTimelineBarDecorationKind::Moment ? 0.f : static_cast<float>(Size.Y) - ThinBarHeight;
				FSlateDrawElement::MakeBox(OutDrawElements, DecorationLayer,
					AllottedGeometry.ToPaintGeometry(FVector2D(SpanWidth, ThinBarHeight), FSlateLayoutTransform(FVector2D(SpanStartX, BarY))),
					FAppStyle::GetBrush("WhiteBrush"), DrawEffects, Colour);
			}
			MaxLayer = FMath::Max(MaxLayer, DecorationLayer + 1);
		}
	}

	return MaxLayer;
}
