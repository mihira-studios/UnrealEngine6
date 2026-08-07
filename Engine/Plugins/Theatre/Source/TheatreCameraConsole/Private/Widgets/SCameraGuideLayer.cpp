// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraGuideLayer.h"

#include "FTheatreAppStyle.h"
#include "Rendering/DrawElements.h"

namespace
{
	// Golden ratio line positions (Doc 17 §2): 1/phi and 1-1/phi instead of thirds' 1/3, 2/3.
	constexpr float GoldenRatioLine = 0.6180339887f;

	void DrawVerticalLine(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		float NormalizedX, const FLinearColor& Color)
	{
		const FVector2D Size = Geometry.GetLocalSize();
		const TArray<FVector2D> Points = { FVector2D(Size.X * NormalizedX, 0.f), FVector2D(Size.X * NormalizedX, Size.Y) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, 1.f);
	}

	void DrawHorizontalLine(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		float NormalizedY, const FLinearColor& Color)
	{
		const FVector2D Size = Geometry.GetLocalSize();
		const TArray<FVector2D> Points = { FVector2D(0.f, Size.Y * NormalizedY), FVector2D(Size.X, Size.Y * NormalizedY) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, 1.f);
	}

	void DrawOutlineRect(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		float InsetFraction, const FLinearColor& Color)
	{
		const FVector2D Size = Geometry.GetLocalSize();
		const FVector2D Min(Size.X * InsetFraction, Size.Y * InsetFraction);
		const FVector2D Max(Size.X * (1.f - InsetFraction), Size.Y * (1.f - InsetFraction));
		const TArray<FVector2D> Points = {
			FVector2D(Min.X, Min.Y), FVector2D(Max.X, Min.Y), FVector2D(Max.X, Max.Y), FVector2D(Min.X, Max.Y), FVector2D(Min.X, Min.Y)
		};
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Color, true, 1.f);
	}
}

void SCameraGuideLayer::Construct(const FArguments& InArgs)
{
	GridMode = InArgs._GridMode;
	bSafeAreas = InArgs._bSafeAreas;
	bAspectMattes = InArgs._bAspectMattes;
	AspectMatteRatio = InArgs._AspectMatteRatio;
	BottomReserve = InArgs._BottomReserve;

	SetCanTick(false);
}

int32 SCameraGuideLayer::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	// Thirds/golden-ratio/safe-areas are pure Theatre-drawn UI with no external element to
	// match -- Theatre.Colours.TextSecondary, alpha reduced locally rather than a new registered
	// token (Doc 17 §4.3, matching the existing PlaybackGuideAlpha local-constexpr idiom).
	const FLinearColor LineColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary").CopyWithNewOpacity(0.35f);

	const ECameraGuideGridMode Mode = GridMode.Get(ECameraGuideGridMode::None);
	if (Mode == ECameraGuideGridMode::Thirds)
	{
		DrawVerticalLine(OutDrawElements, LayerId, AllottedGeometry, 1.f / 3.f, LineColor);
		DrawVerticalLine(OutDrawElements, LayerId, AllottedGeometry, 2.f / 3.f, LineColor);
		DrawHorizontalLine(OutDrawElements, LayerId, AllottedGeometry, 1.f / 3.f, LineColor);
		DrawHorizontalLine(OutDrawElements, LayerId, AllottedGeometry, 2.f / 3.f, LineColor);
	}
	else if (Mode == ECameraGuideGridMode::Golden)
	{
		DrawVerticalLine(OutDrawElements, LayerId, AllottedGeometry, 1.f - GoldenRatioLine, LineColor);
		DrawVerticalLine(OutDrawElements, LayerId, AllottedGeometry, GoldenRatioLine, LineColor);
		DrawHorizontalLine(OutDrawElements, LayerId, AllottedGeometry, 1.f - GoldenRatioLine, LineColor);
		DrawHorizontalLine(OutDrawElements, LayerId, AllottedGeometry, GoldenRatioLine, LineColor);
	}

	if (bSafeAreas.Get(false))
	{
		DrawOutlineRect(OutDrawElements, LayerId, AllottedGeometry, 0.05f, LineColor);  // action-safe ~95%
		DrawOutlineRect(OutDrawElements, LayerId, AllottedGeometry, 0.10f, LineColor);  // title-safe ~90%
	}

	if (bAspectMattes.Get(false))
	{
		const float TargetRatio = FMath::Max(AspectMatteRatio.Get(1.78f), KINDA_SMALL_NUMBER);
		const FVector2D Size = AllottedGeometry.GetLocalSize();

		// Reserve is 0 outside camera-mode-with-Timeline-open (SCameraHudOverlay only binds a nonzero
		// value in that case), which makes UsableHeight == Size.Y and the whole block below reduce
		// byte-for-byte to the old symmetric-letterbox math -- this is a generalization, not a
		// camera-mode special case bolted on top.
		const float Reserve = FMath::Clamp(BottomReserve.Get(0.f), 0.f, Size.Y);
		const float UsableHeight = Size.Y - Reserve;
		const float UsableRatio = UsableHeight > 0.f ? Size.X / UsableHeight : TargetRatio;

		float ImageWidth, ImageHeight, ImageY;
		if (UsableRatio > TargetRatio)
		{
			// Usable area is WIDER than the target -- fits by height, fills it exactly (no letterbox
			// within the usable zone itself; any bar below is pure Reserve).
			ImageHeight = UsableHeight;
			ImageWidth = UsableHeight * TargetRatio;
			ImageY = 0.f;
		}
		else
		{
			// Usable area is TALLER/narrower than the target -- fits by width, centered WITHIN the
			// usable zone (not the full Size.Y), so any letterbox space this branch itself needs is
			// still shared top/bottom like before, and only the Reserve band is bottom-only.
			ImageWidth = Size.X;
			ImageHeight = Size.X / TargetRatio;
			ImageY = FMath::Max(0.f, (UsableHeight - ImageHeight) * 0.5f);
		}
		const float ImageX = FMath::Max(0.f, (Size.X - ImageWidth) * 0.5f);
		const float TopBarHeight = ImageY;
		const float BottomBarHeight = FMath::Max(0.f, Size.Y - (ImageY + ImageHeight));
		const float LeftBarWidth = ImageX;
		const float RightBarWidth = FMath::Max(0.f, Size.X - (ImageX + ImageWidth));

		// Deliberately NOT a Theatre.Colours.* token (Doc 17 §4.3) -- the native
		// bConstrainAspectRatio letterbox mechanism this guide previews carries no Theatre styling
		// (pure engine chrome, opaque black), so matching it means not branding the guide.
		const FLinearColor MatteColor = FLinearColor::Black.CopyWithNewOpacity(0.85f);
		const FSlateBrush* MatteBrush = FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background");

		if (TopBarHeight > 0.f)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(FVector2D(Size.X, TopBarHeight), FSlateLayoutTransform(FVector2D(0.f, 0.f))),
				MatteBrush, ESlateDrawEffect::None, MatteColor);
		}
		if (BottomBarHeight > 0.f)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(FVector2D(Size.X, BottomBarHeight), FSlateLayoutTransform(FVector2D(0.f, Size.Y - BottomBarHeight))),
				MatteBrush, ESlateDrawEffect::None, MatteColor);
		}
		if (LeftBarWidth > 0.f)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(FVector2D(LeftBarWidth, Size.Y), FSlateLayoutTransform(FVector2D(0.f, 0.f))),
				MatteBrush, ESlateDrawEffect::None, MatteColor);
		}
		if (RightBarWidth > 0.f)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(FVector2D(RightBarWidth, Size.Y), FSlateLayoutTransform(FVector2D(Size.X - RightBarWidth, 0.f))),
				MatteBrush, ESlateDrawEffect::None, MatteColor);
		}
	}

	return LayerId;
}
