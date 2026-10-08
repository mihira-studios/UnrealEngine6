// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraConsoleTakeClipLane.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Rendering/DrawElements.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreTakeBase.h"

void SCameraConsoleTakeClipLane::Construct(const FArguments& InArgs)
{
	Take = InArgs._Take;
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
	UTheatreTakeBase* TakeObj = Take.Get(TWeakObjectPtr<UTheatreTakeBase>()).Get();
	if (!TSS || !TakeObj)
	{
		return LayerId;
	}

	// Span the union of every section this take has -- a take usually has exactly one, but nothing
	// here assumes that.
	bool bFoundSection = false;
	FFrameNumber ClipStart, ClipEnd;
	FName ClipName;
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

	if (!bFoundSection || ClipEnd <= ClipStart)
	{
		// No sections yet (a just-added, not-yet-recorded take) -- nothing to draw.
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
	const float StartX = static_cast<float>((ClipStart - ViewMin).Value) * PixelsPerFrame;
	const float EndX = static_cast<float>((ClipEnd - ViewMin).Value) * PixelsPerFrame;
	const float ClipWidth = FMath::Max(EndX - StartX, 2.f);
	const ESlateDrawEffect DrawEffects = bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;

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

	return LayerId + 2;
}
