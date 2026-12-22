// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STheatreMocapTrimBar.h"

#include "Widgets/TheatreMocapUi.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"

void STheatreMocapTrimBar::Construct(const FArguments& InArgs)
{
	RangeStart = InArgs._RangeStart;
	RangeEnd = InArgs._RangeEnd;
	InTime = InArgs._InTime;
	OutTime = InArgs._OutTime;
	Playhead = InArgs._Playhead;
	bShowHandles = InArgs._bShowHandles;
	MinLength = InArgs._MinLength;
	OnInChanged = InArgs._OnInChanged;
	OnOutChanged = InArgs._OnOutChanged;
	OnScrub = InArgs._OnScrub;
}

double STheatreMocapTrimBar::XToTime(const FGeometry& Geometry, float LocalX) const
{
	const double Start = RangeStart.Get();
	const double End = FMath::Max(RangeEnd.Get(), Start + 0.001);
	const float Width = FMath::Max(Geometry.GetLocalSize().X, 1.f);
	return FMath::Clamp(Start + (End - Start) * (LocalX / Width), Start, End);
}

float STheatreMocapTrimBar::TimeToX(const FGeometry& Geometry, double Seconds) const
{
	const double Start = RangeStart.Get();
	const double End = FMath::Max(RangeEnd.Get(), Start + 0.001);
	return static_cast<float>((Seconds - Start) / (End - Start)) * Geometry.GetLocalSize().X;
}

STheatreMocapTrimBar::EDrag STheatreMocapTrimBar::HitTest(const FGeometry& Geometry, float LocalX) const
{
	if (bShowHandles)
	{
		const float InX = TimeToX(Geometry, InTime.Get());
		const float OutX = TimeToX(Geometry, OutTime.Get());
		if (FMath::Abs(LocalX - (InX + HandleWidth * 0.5f)) <= HandleWidth)
		{
			return EDrag::In;
		}
		if (FMath::Abs(LocalX - (OutX - HandleWidth * 0.5f)) <= HandleWidth)
		{
			return EDrag::Out;
		}
	}
	return EDrag::Scrub;
}

void STheatreMocapTrimBar::ApplyDrag(const FGeometry& Geometry, float LocalX)
{
	const double T = XToTime(Geometry, LocalX);
	switch (Drag)
	{
	case EDrag::In:
		OnInChanged.ExecuteIfBound(FMath::Min(T, OutTime.Get() - MinLength));
		break;
	case EDrag::Out:
		OnOutChanged.ExecuteIfBound(FMath::Max(T, InTime.Get() + MinLength));
		break;
	case EDrag::Scrub:
		OnScrub.ExecuteIfBound(T);
		break;
	default:
		break;
	}
}

FReply STheatreMocapTrimBar::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	const float X = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X;
	Drag = HitTest(MyGeometry, X);
	ApplyDrag(MyGeometry, X);
	return FReply::Handled().CaptureMouse(SharedThis(this));
}

FReply STheatreMocapTrimBar::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (Drag == EDrag::None || !HasMouseCapture())
	{
		return FReply::Unhandled();
	}
	ApplyDrag(MyGeometry, MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X);
	return FReply::Handled();
}

FReply STheatreMocapTrimBar::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (Drag == EDrag::None)
	{
		return FReply::Unhandled();
	}
	Drag = EDrag::None;
	return FReply::Handled().ReleaseMouseCapture();
}

FCursorReply STheatreMocapTrimBar::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	const EDrag Hover = Drag != EDrag::None ? Drag : HitTest(MyGeometry, MyGeometry.AbsoluteToLocal(CursorEvent.GetScreenSpacePosition()).X);
	return FCursorReply::Cursor(Hover == EDrag::In || Hover == EDrag::Out ? EMouseCursor::ResizeLeftRight : EMouseCursor::Default);
}

int32 STheatreMocapTrimBar::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace TheatreMocapUi;

	const FVector2D Size = AllottedGeometry.GetLocalSize();
	const float W = Size.X;
	const FSlateBrush* White = FAppStyle::GetBrush("WhiteBrush");
	auto Box = [&](float X, float Y, float BW, float BH, const FLinearColor& Color, int32 Layer, const FSlateBrush* Brush = nullptr)
	{
		if (BW <= 0.f || BH <= 0.f)
		{
			return;
		}
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(FVector2f(BW, BH), FSlateLayoutTransform(FVector2f(X, Y))),
			Brush ? Brush : White, ESlateDrawEffect::None, Color);
	};

	// The strip: 12 frames' worth of alternating tiles, as a filmstrip.
	// A plain fill: the rounded brush drawn with a white tint showed through the gaps between tiles as white lines.
	Box(0.f, 0.f, W, StripHeight, Field(), LayerId);
	const int32 Tiles = 12;
	const float TileW = (W - (Tiles - 1) * 2.f) / Tiles;
	for (int32 Index = 0; Index < Tiles; ++Index)
	{
		Box(Index * (TileW + 2.f), 0.f, TileW, StripHeight, Index % 2 ? Hex(TEXT("#2A2C3D")) : Hex(TEXT("#262838")), LayerId + 1);
	}

	const float InX = TimeToX(AllottedGeometry, InTime.Get());
	const float OutX = TimeToX(AllottedGeometry, OutTime.Get());
	if (bShowHandles)
	{
		const FLinearColor Dim = Ground() * FLinearColor(1, 1, 1, 0.72f);
		Box(0.f, 0.f, InX, StripHeight, Dim, LayerId + 2);
		Box(OutX, 0.f, W - OutX, StripHeight, Dim, LayerId + 2);
		Box(InX, 0.f, OutX - InX, 2.f, Accent(), LayerId + 3);
		Box(InX, StripHeight - 2.f, OutX - InX, 2.f, Accent(), LayerId + 3);
		Box(InX, 0.f, HandleWidth, StripHeight, Accent(), LayerId + 3);
		Box(OutX - HandleWidth, 0.f, HandleWidth, StripHeight, Accent(), LayerId + 3);
		Box(InX + 4.f, StripHeight * 0.5f - 9.f, 2.f, 18.f, Hex(TEXT("#E9E1FF")), LayerId + 4);
		Box(OutX - 6.f, StripHeight * 0.5f - 9.f, 2.f, 18.f, Hex(TEXT("#E9E1FF")), LayerId + 4);
	}
	else
	{
		// Review: the part already played is tinted.
		const float PlayX = TimeToX(AllottedGeometry, Playhead.Get());
		Box(0.f, 4.f, PlayX, StripHeight - 8.f, AccentSoft(), LayerId + 2);
	}
	const float PlayX = FMath::Clamp(TimeToX(AllottedGeometry, Playhead.Get()), 0.f, W - 2.f);
	Box(PlayX, 0.f, 2.f, StripHeight, Text(), LayerId + 5);

	// Second ticks under the strip: 0, 1/4, 1/2, 3/4, end.
	const FSlateFontInfo TickFont = Mono(8);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const double Start = RangeStart.Get();
	const double End = RangeEnd.Get();
	for (int32 Index = 0; Index <= 4; ++Index)
	{
		const double T = Start + (End - Start) * Index / 4.0;
		const FString Label = End - Start < 10.0 ? FString::Printf(TEXT("%.1f s"), T) : FString::Printf(TEXT("%.0f s"), T);
		const float LabelW = Measure->Measure(Label, TickFont).X;
		const float X = Index == 0 ? 0.f : Index == 4 ? W - LabelW : W * Index / 4.f - LabelW * 0.5f;
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 6,
			AllottedGeometry.ToPaintGeometry(FVector2f(LabelW, 14.f), FSlateLayoutTransform(FVector2f(X, StripHeight + 4.f))),
			Label, TickFont, ESlateDrawEffect::None, Faint());
	}
	return LayerId + 7;
}
