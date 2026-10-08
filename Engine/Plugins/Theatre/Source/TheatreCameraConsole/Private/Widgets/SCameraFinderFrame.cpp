// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraFinderFrame.h"

#include "CameraFinderGeometry.h"
#include "FTheatreAppStyle.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"

namespace
{
	constexpr float PhiLineFraction = 0.236f; // and its mirror, 1-0.236 = 0.764 (design's Phi Grid)
	constexpr float CentralCrossRadius = 13.f; // 26px circle per the design spec
	constexpr float HorizonWingWidthFraction = 0.26f;
	constexpr float HorizonWingInsetFraction = 0.12f;
	constexpr float SensorFrameBorderThickness = 5.f;
	constexpr float SensorFrameTickLength = 16.f;
	constexpr float SensorFrameTickThickness = 2.f;
	constexpr float GuideLineThickness = 4.0f;
	constexpr float SafeAreaThickness = 1.8f;
	constexpr float SafeAreaDashLength = 6.f;
	constexpr float SafeAreaGapLength = 5.f;

	void DrawLine(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness = 1.f)
	{
		const TArray<FVector2D> Points = { A, B };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, Thickness);
	}

	void DrawBoxOutline(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FBox2D& Box, const FLinearColor& Color, float Thickness = 1.f)
	{
		const TArray<FVector2D> Points = {
			FVector2D(Box.Min.X, Box.Min.Y), FVector2D(Box.Max.X, Box.Min.Y),
			FVector2D(Box.Max.X, Box.Max.Y), FVector2D(Box.Min.X, Box.Max.Y),
			FVector2D(Box.Min.X, Box.Min.Y)
		};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, Thickness);
	}

	// Solid translucent fill -- used only by the Aspect Ratio Fill preview (OnPaint below), nothing
	// else in this file draws a filled area. Degenerate (zero/negative-size) boxes are skipped
	// rather than asserting, since the bar rects OnPaint computes are often legitimately empty
	// (e.g. no horizontal bars at all when the active aspect matches the sensor's own width).
	void DrawFilledBox(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FBox2D& Box, const FLinearColor& Color)
	{
		const FVector2D Size = Box.GetSize();
		if (Size.X <= 0.f || Size.Y <= 0.f)
		{
			return;
		}
		FSlateDrawElement::MakeBox(
			OutDrawElements, LayerId,
			Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Box.Min)),
			FAppStyle::Get().GetBrush("WhiteBrush"),
			ESlateDrawEffect::None,
			Color);
	}

	// Slate's MakeLines has no native dash pattern -- "dashed" here means drawing a series of short
	// disconnected segments with gaps along each edge instead of one continuous line.
	void DrawDashedLine(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness, float DashLength, float GapLength)
	{
		const FVector2D Delta = B - A;
		const float TotalLength = Delta.Size();
		if (TotalLength <= 0.f)
		{
			return;
		}
		const FVector2D Direction = Delta / TotalLength;
		const float Period = DashLength + GapLength;

		for (float Distance = 0.f; Distance < TotalLength; Distance += Period)
		{
			const float SegmentEnd = FMath::Min(Distance + DashLength, TotalLength);
			DrawLine(OutDrawElements, LayerId, Geometry, A + Direction * Distance, A + Direction * SegmentEnd, Color, Thickness);
		}
	}

	void DrawDashedBoxOutline(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FBox2D& Box, const FLinearColor& Color, float Thickness, float DashLength, float GapLength)
	{
		DrawDashedLine(OutDrawElements, LayerId, Geometry, FVector2D(Box.Min.X, Box.Min.Y), FVector2D(Box.Max.X, Box.Min.Y), Color, Thickness, DashLength, GapLength);
		DrawDashedLine(OutDrawElements, LayerId, Geometry, FVector2D(Box.Max.X, Box.Min.Y), FVector2D(Box.Max.X, Box.Max.Y), Color, Thickness, DashLength, GapLength);
		DrawDashedLine(OutDrawElements, LayerId, Geometry, FVector2D(Box.Max.X, Box.Max.Y), FVector2D(Box.Min.X, Box.Max.Y), Color, Thickness, DashLength, GapLength);
		DrawDashedLine(OutDrawElements, LayerId, Geometry, FVector2D(Box.Min.X, Box.Max.Y), FVector2D(Box.Min.X, Box.Min.Y), Color, Thickness, DashLength, GapLength);
	}

	void DrawCircle(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FVector2D& Center, float Radius, const FLinearColor& Color)
	{
		constexpr int32 NumSegments = 24;
		TArray<FVector2D> Points;
		Points.Reserve(NumSegments + 1);
		for (int32 i = 0; i <= NumSegments; ++i)
		{
			const float Angle = (2.f * PI) * (float(i) / float(NumSegments));
			Points.Add(Center + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
		}
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, 1.f);
	}

}

void SCameraFinderFrame::Construct(const FArguments& InArgs)
{
	SensorAspectRatio = InArgs._SensorAspectRatio;
	bGuideThirds = InArgs._bGuideThirds;
	bGuidePhi = InArgs._bGuidePhi;
	bGuideCentralCross = InArgs._bGuideCentralCross;
	bGuideHorizonLevel = InArgs._bGuideHorizonLevel;
	bActionSafe = InArgs._bActionSafe;
	bTitleSafe = InArgs._bTitleSafe;
	SelectedDeliveryAspects = InArgs._SelectedDeliveryAspects;
	ActiveDeliveryAspectIndex = InArgs._ActiveDeliveryAspectIndex;
	GuideOpacityPercent = InArgs._GuideOpacityPercent;
	GuideWeightPx = InArgs._GuideWeightPx;
	GuideColorOverride = InArgs._GuideColorOverride;
	AspectRatioOpacityPercent = InArgs._AspectRatioOpacityPercent;
	AspectRatioWeightPx = InArgs._AspectRatioWeightPx;
	AspectRatioColorOverride = InArgs._AspectRatioColorOverride;
	bAspectRatioFill = InArgs._bAspectRatioFill;
	AspectRatioFillOpacityPercent = InArgs._AspectRatioFillOpacityPercent;
	LineScale = FMath::Max(InArgs._LineScale, 0.1f);

	SetCanTick(false);
}

int32 SCameraFinderFrame::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const FVector2D LayerSize = AllottedGeometry.GetLocalSize();
	if (LayerSize.X <= 0.f || LayerSize.Y <= 0.f)
	{
		return LayerId;
	}

	const FBox2D FullBox(FVector2D::ZeroVector, LayerSize);
	const float Ratio = FMath::Max(SensorAspectRatio.Get(1.78f), KINDA_SMALL_NUMBER);
	const FBox2D SensorBox = CameraFinderGeometry::FitAspectBoxInside(FullBox, Ratio, 1.f);

	const FLinearColor FrameColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary").CopyWithNewOpacity(0.75f);
	const FLinearColor TickColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary").CopyWithNewOpacity(1.f);
	// Advanced Settings sheet's Opacity/Weight/Colour, live -- defaults (62%, 1px-equivalent, Bone
	// white) match the design spec's own defaults, and Get()'s fallback covers a caller that never
	// binds these attributes at all (falls back to the pre-Phase-3b look exactly).
	const FLinearColor GuideBaseColor = GuideColorOverride.Get(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));
	const float GuideOpacity = FMath::Clamp(GuideOpacityPercent.Get(62.f) / 100.f, 0.f, 1.f);
	const FLinearColor GuideColor = GuideBaseColor.CopyWithNewOpacity(GuideOpacity);
	const float ResolvedGuideThickness = GuideWeightPx.Get(GuideLineThickness) * LineScale;
	const float ResolvedSafeAreaThickness = SafeAreaThickness * LineScale;
	const FLinearColor ActionSafeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Destructive").CopyWithNewOpacity(0.9f);
	const FLinearColor TitleSafeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning").CopyWithNewOpacity(0.9f);

	// --- Sensor frame: border + 4 corner L-ticks ---------------------------------------------------
	DrawBoxOutline(OutDrawElements, LayerId, AllottedGeometry, SensorBox, FrameColor, SensorFrameBorderThickness);
	{
		TArray<TPair<FVector2D, FVector2D>> TickSegments;
		CameraFinderGeometry::AppendCornerTickLines(SensorBox, SensorFrameTickLength, TickSegments);
		for (const TPair<FVector2D, FVector2D>& Segment : TickSegments)
		{
			DrawLine(OutDrawElements, LayerId, AllottedGeometry, Segment.Key, Segment.Value, TickColor, SensorFrameTickThickness);
		}
	}

	// --- Guides (independently stackable, drawn INSIDE the sensor frame) --------------------------
	const FVector2D SensorSize = SensorBox.GetSize();

	if (bGuideThirds.Get(false))
	{
		for (const float Fraction : { 1.f / 3.f, 2.f / 3.f })
		{
			DrawLine(OutDrawElements, LayerId, AllottedGeometry,
				FVector2D(SensorBox.Min.X + SensorSize.X * Fraction, SensorBox.Min.Y),
				FVector2D(SensorBox.Min.X + SensorSize.X * Fraction, SensorBox.Max.Y), GuideColor, ResolvedGuideThickness);
			DrawLine(OutDrawElements, LayerId, AllottedGeometry,
				FVector2D(SensorBox.Min.X, SensorBox.Min.Y + SensorSize.Y * Fraction),
				FVector2D(SensorBox.Max.X, SensorBox.Min.Y + SensorSize.Y * Fraction), GuideColor, ResolvedGuideThickness);
		}
	}

	if (bGuidePhi.Get(false))
	{
		for (const float Fraction : { PhiLineFraction, 1.f - PhiLineFraction })
		{
			DrawLine(OutDrawElements, LayerId, AllottedGeometry,
				FVector2D(SensorBox.Min.X + SensorSize.X * Fraction, SensorBox.Min.Y),
				FVector2D(SensorBox.Min.X + SensorSize.X * Fraction, SensorBox.Max.Y), GuideColor, ResolvedGuideThickness);
			DrawLine(OutDrawElements, LayerId, AllottedGeometry,
				FVector2D(SensorBox.Min.X, SensorBox.Min.Y + SensorSize.Y * Fraction),
				FVector2D(SensorBox.Max.X, SensorBox.Min.Y + SensorSize.Y * Fraction), GuideColor, ResolvedGuideThickness);
		}
	}

	if (bGuideCentralCross.Get(false))
	{
		const FVector2D Center = SensorBox.GetCenter();
		DrawLine(OutDrawElements, LayerId, AllottedGeometry, FVector2D(Center.X, SensorBox.Min.Y), FVector2D(Center.X, SensorBox.Max.Y), GuideColor, ResolvedGuideThickness);
		DrawLine(OutDrawElements, LayerId, AllottedGeometry, FVector2D(SensorBox.Min.X, Center.Y), FVector2D(SensorBox.Max.X, Center.Y), GuideColor, ResolvedGuideThickness);
		DrawCircle(OutDrawElements, LayerId, AllottedGeometry, Center, CentralCrossRadius, GuideColor);
	}

	if (bGuideHorizonLevel.Get(false))
	{
		const float Y = SensorBox.Min.Y + SensorSize.Y * 0.5f;
		const float WingWidth = SensorSize.X * HorizonWingWidthFraction;
		const float LeftX = SensorBox.Min.X + SensorSize.X * HorizonWingInsetFraction;
		const float RightX = SensorBox.Max.X - SensorSize.X * HorizonWingInsetFraction;
		DrawLine(OutDrawElements, LayerId, AllottedGeometry, FVector2D(LeftX, Y), FVector2D(LeftX + WingWidth, Y), GuideColor, ResolvedGuideThickness);
		DrawLine(OutDrawElements, LayerId, AllottedGeometry, FVector2D(RightX - WingWidth, Y), FVector2D(RightX, Y), GuideColor, ResolvedGuideThickness);
	}

	// --- Safe areas (independent toggles, insets of the sensor frame) ------------------------------
	if (bActionSafe.Get(false))
	{
		DrawDashedBoxOutline(OutDrawElements, LayerId, AllottedGeometry, CameraFinderGeometry::ComputeInsetBox(SensorBox, 0.05f), ActionSafeColor, ResolvedSafeAreaThickness, SafeAreaDashLength, SafeAreaGapLength);
	}
	if (bTitleSafe.Get(false))
	{
		DrawDashedBoxOutline(OutDrawElements, LayerId, AllottedGeometry, CameraFinderGeometry::ComputeInsetBox(SensorBox, 0.10f), TitleSafeColor, ResolvedSafeAreaThickness, SafeAreaDashLength, SafeAreaGapLength);
	}

	// --- Delivery-aspect outlines (fit inside the sensor frame, not the full layer) -----------------
	{
		const TArray<EDeliveryAspectPreset> Aspects = SelectedDeliveryAspects.Get(TArray<EDeliveryAspectPreset>());
		const int32 ActiveIndex = ActiveDeliveryAspectIndex.Get(INDEX_NONE);
		// Active keeps its own fixed, bumped-brighter-than-design amber tint regardless of the
		// Advanced Settings colour below -- it's a functional "this is the one currently framing"
		// signal, not a look preference. Inactive's colour/opacity ARE the Advanced Settings sheet's
		// Aspect Ratio Outlines controls (Opacity/Weight/Colour), same idea as the guide controls
		// above but scoped to these outlines instead -- defaults (100%, 1px, vivid violet) match the
		// pre-Phase-3b hardcoded look exactly.
		const FLinearColor ActiveColor = FLinearColor(1.f, 0.62f, 0.1f, 1.f); // vivid amber/orange, full opacity
		const FLinearColor AspectBaseColor = AspectRatioColorOverride.Get(FLinearColor(0.68f, 0.42f, 1.f, 1.f));
		const float AspectOpacity = FMath::Clamp(AspectRatioOpacityPercent.Get(100.f) / 100.f, 0.f, 1.f);
		const FLinearColor InactiveColor = AspectBaseColor.CopyWithNewOpacity(AspectOpacity);
		const float ResolvedAspectThickness = AspectRatioWeightPx.Get(1.f);
		TOptional<FBox2D> ActiveAspectBox;
		for (int32 Index = 0; Index < Aspects.Num(); ++Index)
		{
			const float AspectRatio = CameraFinderGeometry::GetDeliveryAspectRatio(Aspects[Index]);
			const FBox2D AspectBox = CameraFinderGeometry::FitAspectBoxInside(SensorBox, AspectRatio, 1.f);
			const bool bActive = Index == ActiveIndex;
			DrawBoxOutline(OutDrawElements, LayerId, AllottedGeometry, AspectBox, bActive ? ActiveColor : InactiveColor, bActive ? ResolvedAspectThickness + 1.f : ResolvedAspectThickness);
			if (bActive)
			{
				ActiveAspectBox = AspectBox;
			}
		}

		// --- Aspect Ratio Fill (SCameraConsoleControlStack's toggle next to Letterbox) ---------------
		// Translucent PREVIEW mask over the area outside the active box, inside the sensor frame only
		// -- distinct from Letterbox, which crops the REAL render via the camera's own
		// bConstrainAspectRatio. Four candidate bars (top/bottom/left/right); DrawFilledBox silently
		// skips whichever pair is degenerate (zero size) for the axis the active box already fills.
		if (bAspectRatioFill.Get(false) && ActiveAspectBox.IsSet())
		{
			const FBox2D& ActiveBox = ActiveAspectBox.GetValue();
			// Per explicit user request: was a flat, hardcoded 0.6 alpha; now Advanced Settings'
			// own opacity slider (default 45%, a bit more transparent than the old fixed 60%).
			const float FillAlpha = FMath::Clamp(AspectRatioFillOpacityPercent.Get(45.f) / 100.f, 0.f, 1.f);
			const FLinearColor FillColor(0.f, 0.f, 0.f, FillAlpha);
			DrawFilledBox(OutDrawElements, LayerId, AllottedGeometry, FBox2D(SensorBox.Min, FVector2D(SensorBox.Max.X, ActiveBox.Min.Y)), FillColor); // top
			DrawFilledBox(OutDrawElements, LayerId, AllottedGeometry, FBox2D(FVector2D(SensorBox.Min.X, ActiveBox.Max.Y), SensorBox.Max), FillColor); // bottom
			DrawFilledBox(OutDrawElements, LayerId, AllottedGeometry, FBox2D(FVector2D(SensorBox.Min.X, ActiveBox.Min.Y), FVector2D(ActiveBox.Min.X, ActiveBox.Max.Y)), FillColor); // left
			DrawFilledBox(OutDrawElements, LayerId, AllottedGeometry, FBox2D(FVector2D(ActiveBox.Max.X, ActiveBox.Min.Y), FVector2D(SensorBox.Max.X, ActiveBox.Max.Y)), FillColor); // right
		}
	}

	// Letterbox is NOT drawn here -- see this file's header comment. It drives the bound camera's
	// real UCameraComponent::bConstrainAspectRatio (SCameraConsoleControlStack's Letterbox button),
	// which the piloted viewport already renders natively.

	return LayerId;
}
