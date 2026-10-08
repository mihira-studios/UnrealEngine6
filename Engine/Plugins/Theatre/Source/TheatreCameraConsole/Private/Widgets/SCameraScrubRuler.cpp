// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraScrubRuler.h"

#include "Rendering/DrawElements.h"

namespace
{
	constexpr float TickSpacingPx = 14.f;
	constexpr int32 MajorTickEvery = 5;
	constexpr float MinorTickHeight = 8.f;
	constexpr float MajorTickHeight = 13.f;
	constexpr float CentreMarkerHeight = 16.f;
}

void SCameraScrubRuler::Construct(const FArguments& InArgs)
{
	ScrollOffsetPx = InArgs._ScrollOffsetPx;
}

int32 SCameraScrubRuler::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const FVector2D Size = AllottedGeometry.GetLocalSize();
	const float CentreX = Size.X * 0.5f;
	const float Bottom = Size.Y;

	// Ticks scroll opposite the drag direction (dragging right moves the "tape" left under the
	// fixed needle, same as a real ruler/measuring tape or a date-picker wheel), phase-shifted by
	// the raw drag accumulation modulo one tick's spacing so the pattern never visibly "jumps".
	const float Offset = FMath::Fmod(-ScrollOffsetPx.Get(0.f), TickSpacingPx);

	// Index 0 sits at CentreX + Offset; step outward from there so tick index (not raw pixel
	// position) determines major/minor, keeping the major-tick phase stable while dragging.
	const int32 NumTicksEachSide = FMath::CeilToInt((Size.X * 0.5f) / TickSpacingPx) + 1;
	for (int32 i = -NumTicksEachSide; i <= NumTicksEachSide; ++i)
	{
		const float X = CentreX + Offset + i * TickSpacingPx;
		if (X < 0.f || X > Size.X)
		{
			continue;
		}
		const bool bMajor = (i % MajorTickEvery) == 0;
		const float H = bMajor ? MajorTickHeight : MinorTickHeight;
		const FLinearColor Color = bMajor ? FLinearColor(1.f, 1.f, 1.f, 0.4f) : FLinearColor(1.f, 1.f, 1.f, 0.18f);

		const TArray<FVector2D> Points = { FVector2D(X, Bottom), FVector2D(X, Bottom - H) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, 1.f);
	}

	// Fixed centre needle -- always dead centre, marking the current committed value (the design's
	// violet accent, #a78bfa).
	const TArray<FVector2D> CentrePoints = { FVector2D(CentreX, Bottom - 2.f), FVector2D(CentreX, Bottom - 2.f - CentreMarkerHeight) };
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), CentrePoints, ESlateDrawEffect::None,
		FLinearColor(0.655f, 0.545f, 0.98f, 1.f), true, 2.f);

	return LayerId + 1;
}
