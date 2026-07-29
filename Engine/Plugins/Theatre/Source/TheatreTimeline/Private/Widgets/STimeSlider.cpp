// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#include "Widgets/STimeSlider.h"

#include "FTheatreAppStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Systems/TheatreTimeline.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "STimeSlider"

void STimeSlider::Construct( const FArguments& InArgs )
{
    AllowZoom = InArgs._AllowZoom;
    AllowPan = InArgs._AllowPan;
	CursorSize = InArgs._CursorSize;
	MirrorLabels = InArgs._MirrorLabels;
    OnScrubPositionChanged = InArgs._OnScrubPositionChanged;
    OnViewRangeChanged = InArgs._OnViewRangeChanged;
    OnPlaybackRangeChanged = InArgs._OnPlaybackRangeChanged;
	ClampRangeHighlightColor = InArgs._ClampRangeHighlightColor;
	ClampRangeHighlightSize = InArgs._ClampRangeHighlightSize;
	DesiredSize = InArgs._DesiredSize;
	
	DistanceDragged = 0.0f;
	MouseDragType = DragType::DRAG_NONE;
	bPanning = false;

	// set clipping on by default, since the OnPaint function is drawing outside the bounds
	Clipping = EWidgetClipping::ClipToBounds;

	PlayheadChip = FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.PlayheadChip");
	CursorBackground = FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background");
}

int32 STimeSlider::OnPaint( const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const
{
	int32 NewLayer = OnPaintTimeSlider( MirrorLabels.Get(), AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled );

	return FMath::Max( NewLayer, SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, NewLayer, InWidgetStyle, ShouldBeEnabled( bParentEnabled ) ) );
}

FVector2D STimeSlider::ComputeDesiredSize( float ) const
{
	return UE::Slate::FDeprecateVector2DResult(DesiredSize);
}

namespace ScrubConstants
{
	/** The minimum amount of pixels between each major ticks on the widget */
	const int32 MinPixelsPerDisplayTick = 12;

	/**The smallest number of units between between major tick marks */
	const float MinDisplayTickSpacing = 0.0008;
}

namespace
{
	/** Inset between the playhead readout's text and the edge of its chip. */
	const FVector2f PlayheadChipPadding(10.f, 3.f);

	/** One widening, fading stroke of the playhead's halo. Slate has no blur for arbitrary draws,
	 *  and its antialiased thick lines are solid inside a ~1px feathered edge rather than gradients,
	 *  so the falloff is built entirely by stacking these bands under the core line: each band
	 *  blends over the wider ones beneath it, so the accumulated opacity ramps up toward the centre.
	 *  Widen the set or raise the opacities to intensify the glow; the outermost band is the one
	 *  read as the halo, so it is the one to raise first. */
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

void STimeSlider::DrawPlayhead(
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FGeometry& AllottedGeometry,
	float LocalX,
	float TopY,
	float BottomY,
	ESlateDrawEffect DrawEffects)
{
	TArray<FVector2f> Points;
	Points.Add(FVector2f(0.f, TopY));
	Points.Add(FVector2f(0.f, BottomY));

	const FPaintGeometry LineGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(1.f, 1.f), FSlateLayoutTransform(FVector2f(LocalX, 0.f)));
	const FLinearColor GlowColour = FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlayheadGlow");

	for (const FPlayheadGlowPass& Pass : PlayheadGlowPasses)
	{
		FSlateDrawElement::MakeLines(
			OutDrawElements,
			LayerId,
			LineGeometry,
			Points,
			DrawEffects,
			GlowColour.CopyWithNewOpacity(Pass.Opacity),
			true,
			Pass.Thickness
			);
	}

	//Core line last so it stays crisp on top of its own halo
	FSlateDrawElement::MakeLines(
		OutDrawElements,
		LayerId,
		LineGeometry,
		Points,
		DrawEffects,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.Playhead"),
		false,
		1.f
		);
}

/**
 * Gets the the next spacing value in the series 
 * to determine a good spacing value
 * E.g, .001,.005,.010,.050,.100,.500,1.000,etc
 */
static float GetNextSpacing( uint32 CurrentStep )
{
	if(CurrentStep & 0x01) 
	{
		// Odd numbers
		return FMath::Pow( 10.f, 0.5f*static_cast<float>(CurrentStep - 1) + 1.f );
	}
	else 
	{
		// Even numbers
		return 0.5f * FMath::Pow( 10.f, 0.5f*static_cast<float>(CurrentStep) + 1.f );
	}
}

/**
* Determines the optimal spacing between tick marks in the slider for a given pixel density
* Increments until a minimum amount of slate units specified by MinTick is reached
*
* @param InPixelsPerInput	The density of pixels between each input
* @param MinTick			The minimum slate units per tick allowed
* @param MinTickSpacing	The minimum tick spacing in time units allowed
* @return the optimal spacing in time units
*/
static float DetermineOptimalSpacing(float InPixelsPerInput, uint32 InMinTick, float InMinTickSpacing)
{
	if (InPixelsPerInput <= 0.0f)
		return InMinTickSpacing;

	uint32 CurStep = 0;

	// Start with the smallest spacing
	float Spacing = InMinTickSpacing;
	float MinTick = static_cast<float>(InMinTick);

	while( Spacing * InPixelsPerInput < MinTick )
	{
		Spacing = InMinTickSpacing * GetNextSpacing( CurStep );
		CurStep++;
	}

	return Spacing;
}


void STimeSlider::DrawTicks( FSlateWindowElementList& OutDrawElements, const struct FScrubRangeToScreen& RangeToScreen, FDrawTickArgs& InArgs ) const
{
	const float Spacing = DetermineOptimalSpacing( RangeToScreen.PixelsPerInput, ScrubConstants::MinPixelsPerDisplayTick, ScrubConstants::MinDisplayTickSpacing );

	// Sub divisions
	const int32 Divider = 6;
	// For slightly larger halfway tick mark
	const int32 HalfDivider = FMath::Max(1, Divider / 2);
	// Find out where to start from
	int32 OffsetNum = FMath::FloorToInt32(RangeToScreen.ViewInput.GetLowerBoundValue().Value / Spacing);
	
	// Fixed token size, not a fraction of the row height: the ruler shares its row with the
	// sub-header strip, so a height-derived size made the labels grow with unrelated layout changes.
	FSlateFontInfo SmallLayoutFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small");

	TArray<FVector2f> LinePoints;
	LinePoints.AddUninitialized(2);

	FFrameNumber Seconds = 0;
	while( (Seconds = FFrameNumber(static_cast<int>(OffsetNum*Spacing))) < RangeToScreen.ViewInput.GetUpperBoundValue() )
	{
		// X position local to start of the widget area
		float XPos = RangeToScreen.InputToLocalX( Seconds );
		uint32 AbsOffsetNum = FMath::Abs(OffsetNum);

		if ( AbsOffsetNum % Divider == 0 )
		{
			//This is a major tick
			FVector2f Offset( XPos, 0);
			FVector2f TickSize( 1.0f, InArgs.AllottedGeometry.Size.Y);

			LinePoints[0] = FVector2f(1.0f,1.0f);
			LinePoints[1] = FVector2f(TickSize);

			// Draw each tick mark
			FSlateDrawElement::MakeLines(
				OutDrawElements,
				InArgs.StartLayer,
				InArgs.AllottedGeometry.ToPaintGeometry( TickSize, FSlateLayoutTransform(Offset) ),
				LinePoints,
				InArgs.DrawEffects,
				InArgs.TickColor,
				false
				);
			
			FString FrameString = Spacing == ScrubConstants::MinDisplayTickSpacing ? FString::Printf( TEXT("%04d"), Seconds.Value ) : FString::Printf( TEXT("%04d"), Seconds.Value );

			// *Space the text between the tick mark but slightly above* Space the text to the right and slightly above the bottom of the tick mark
			const TSharedRef< FSlateFontMeasure > FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			FVector2f TextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(FrameString, SmallLayoutFont));
			//FVector2f TextOffset( XPos-(TextSize.X*0.5f), InArgs.bMirrorLabels ? TextSize.Y :  FMath::Abs( InArgs.AllottedGeometry.GetLocalSize().Y - (InArgs.MajorTickHeight+TextSize.Y) ) );
			FVector2D TextOffset( XPos + 5.f, InArgs.bMirrorLabels ? TextSize.Y :  FMath::Abs( (InArgs.AllottedGeometry.Size.Y - TextSize.Y)/2 ));
			
			FSlateDrawElement::MakeText(
				OutDrawElements,
				InArgs.StartLayer+1, 
				InArgs.AllottedGeometry.ToPaintGeometry(/*TextSize*/ InArgs.AllottedGeometry.Size, FSlateLayoutTransform(TextOffset) ), 
				FrameString,
				SmallLayoutFont,
				InArgs.DrawEffects,
				InArgs.LabelColor
			);
		}
		else if( !InArgs.bOnlyDrawMajorTicks )
		{
			// Compute the size of each tick mark.  If we are half way between to visible values display a slightly larger tick mark
			const float MinorTickHeight = AbsOffsetNum % HalfDivider == 0 ? 7.0f : 4.0f;

			FVector2f Offset(XPos, InArgs.bMirrorLabels ? 0.0f : FMath::Abs( InArgs.AllottedGeometry.GetLocalSize().Y - MinorTickHeight ) );
			FVector2f TickSize(1.f, MinorTickHeight);

			LinePoints[0] = FVector2f(1.0f,1.0f);
			LinePoints[1] = FVector2f(TickSize);

			const bool bAntiAlias = false;
			// Draw each sub mark
			FSlateDrawElement::MakeLines(
				OutDrawElements,
				InArgs.StartLayer,
				InArgs.AllottedGeometry.ToPaintGeometry( TickSize, FSlateLayoutTransform(Offset) ),
				LinePoints,
				InArgs.DrawEffects,
				InArgs.MinorTickColor,
				bAntiAlias
			);
		}
		// Advance to next tick mark
		++OffsetNum;
	}
}

int32 STimeSlider::OnPaintTimeSlider( bool bMirrorLabels, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const
{
	const bool bEnabled = bParentEnabled;
	const ESlateDrawEffect DrawEffects = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS) return LayerId;
	
	TRange<FFrameNumber> LocalViewRange = TSS->GetViewRange();
	const FFrameNumber LocalViewRangeMin = LocalViewRange.GetLowerBoundValue();
	const FFrameNumber LocalViewRangeMax = LocalViewRange.GetUpperBoundValue();
	const FFrameNumber LocalSequenceLength = LocalViewRangeMax-LocalViewRangeMin;
	
	FVector2f Scale = FVector2f(1.0f,1.0f);
	if ( LocalSequenceLength.Value > 0.0)
	{
		FScrubRangeToScreen RangeToScreen( LocalViewRange, AllottedGeometry.GetLocalSize() );
		
		// Draw PlaybackRange 
		float LeftClamp =  RangeToScreen.InputToLocalX(TSS->GetStartFrame());
		float RightClamp =  RangeToScreen.InputToLocalX(TSS->GetEndFrame());

		constexpr float BrushWidth = 6.f;
		
		//Draw playback start brush
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId+1,
			AllottedGeometry.ToPaintGeometry(FVector2f(BrushWidth, AllottedGeometry.Size.Y), FSlateLayoutTransform(FVector2f(LeftClamp, 0.f))),
			bMirrorLabels ? FAppStyle::GetBrush("Sequencer.Timeline.PlayRange_Bottom_L") : FAppStyle::GetBrush("Sequencer.Timeline.PlayRange_Top_L"),
			ESlateDrawEffect::None,
			FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlaybackStart")
		);
		
		//Draw playback end brush
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId+1,
			AllottedGeometry.ToPaintGeometry(FVector2f(BrushWidth, AllottedGeometry.Size.Y), FSlateLayoutTransform(FVector2f(RightClamp - BrushWidth, 0.f))),
			bMirrorLabels ? FAppStyle::GetBrush("Sequencer.Timeline.PlayRange_Bottom_R") : FAppStyle::GetBrush("Sequencer.Timeline.PlayRange_Top_R"),
			ESlateDrawEffect::None,
			FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlaybackEnd")
		);

		//Draw ticks
		const float MajorTickHeight = 9.0f;
	
		FDrawTickArgs Args;
		Args.AllottedGeometry = AllottedGeometry;
		Args.bMirrorLabels = bMirrorLabels;
		Args.bOnlyDrawMajorTicks = false;
		Args.TickColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.RulerTick");
		Args.MinorTickColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.RulerTickMinor");
		Args.LabelColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary");
		Args.ClippingRect = MyCullingRect;
		Args.DrawEffects = DrawEffects;
		Args.StartLayer = LayerId;
		Args.TickOffset = bMirrorLabels ? 0.0f : FMath::Abs( AllottedGeometry.GetLocalSize().Y - MajorTickHeight );
		Args.MajorTickHeight = MajorTickHeight;

		DrawTicks( OutDrawElements, RangeToScreen, Args );

		const float XPos = RangeToScreen.InputToLocalX( TSS->GetCurrentFrame() );

		// Draw cursor
		const float CursorHalfSize = CursorSize.Get() * 0.5f;
		const int32 CursorLayer = LayerId + 2;
		const float CursorHalfLength = AllottedGeometry.GetLocalSize().X * CursorHalfSize;
		FPaintGeometry CursorGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(2 * CursorHalfLength, AllottedGeometry.GetLocalSize().Y), FSlateLayoutTransform(FVector2f(XPos - CursorHalfLength, 0)));

		FLinearColor CursorColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent");
		CursorColor.A = InWidgetStyle.GetColorAndOpacityTint().A * 0.15f;
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			CursorLayer,
			CursorGeometry,
			CursorBackground,
			DrawEffects,
			CursorColor
			);

		// Playhead: a readout pill sitting at the top of the band with a hairline dropping out of
		// its underside, the way the reference reads. Drawn above the ticks and their text.
		const int32 PlayheadLayer = LayerId + 3;
		const FLinearColor PlayheadColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Playhead");
		const float RowHeight = AllottedGeometry.GetLocalSize().Y;

		// Chip label reuses the ruler's own frame formatting rather than introducing a second
		// notion of time on the same row.
		const FString PlayheadString = FString::Printf(TEXT("%04d"), TSS->GetCurrentFrame().Value);
		const FSlateFontInfo ChipFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label");
		const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2f ChipTextSize = UE::Slate::CastToVector2f(FontMeasureService->Measure(PlayheadString, ChipFont));

		const FVector2f ChipSize(
			ChipTextSize.X + 2.f * PlayheadChipPadding.X,
			FMath::Min(RowHeight, ChipTextSize.Y + 2.f * PlayheadChipPadding.Y));
		// Kept inside the widget so the readout stays legible when the playhead sits at either edge.
		const float ChipX = FMath::Clamp(XPos - ChipSize.X * 0.5f, 0.f, FMath::Max(0.f, AllottedGeometry.GetLocalSize().X - ChipSize.X));
		const float ChipY = bMirrorLabels ? FMath::Max(0.f, RowHeight - ChipSize.Y) : 0.f;

		// Runs the band's full height and is then covered by the opaque chip drawn below, so the
		// line still emerges from the chip's underside with no stub above it. Drawn full height
		// rather than starting under the chip so the halo has room to fall off - over the ~10px
		// left beside the chip it would render as a blob instead of a glow.
		DrawPlayhead(OutDrawElements, PlayheadLayer, AllottedGeometry, XPos, 0.f, RowHeight, DrawEffects);

		// A layer above the line, not merely submitted after it: within one layer Slate batches
		// lines and boxes separately, so relative order there isn't guaranteed and the line could
		// surface over the chip.
		// Single draw: the tint is the pill's fill, its rim comes from the brush's outline settings.
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			PlayheadLayer + 1,
			AllottedGeometry.ToPaintGeometry(ChipSize, FSlateLayoutTransform(FVector2f(ChipX, ChipY))),
			PlayheadChip,
			DrawEffects,
			FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlayheadChip")
			);

		FSlateDrawElement::MakeText(
			OutDrawElements,
			PlayheadLayer + 2,
			AllottedGeometry.ToPaintGeometry(ChipTextSize, FSlateLayoutTransform(FVector2f(ChipX + PlayheadChipPadding.X, ChipY + (ChipSize.Y - ChipTextSize.Y) * 0.5f))),
			PlayheadString,
			ChipFont,
			DrawEffects,
			PlayheadColor
			);

		return PlayheadLayer + 2;
	}

	return LayerId;
}

FReply STimeSlider::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	bool bHandleLeftMouseButton = MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton;
	bool bHandleRightMouseButton = MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && AllowPan.Get();
	
	DistanceDragged = 0;

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if ( bHandleLeftMouseButton && TSS )
	{
		//Prepare for dragging
		MouseDragType = DragType::DRAG_NONE;
		MouseDownPlaybackRange = FFrameNumberRange(TSS->GetStartFrame(), TSS->GetEndFrame());
		MouseDownPosition[0] = MouseDownPosition[1] = MouseEvent.GetScreenSpacePosition();
		
		return FReply::Handled().CaptureMouse(AsShared()).PreventThrottling();
	}
	if ( bHandleRightMouseButton )
	{
		return FReply::Handled().CaptureMouse(AsShared());
	}

	return FReply::Unhandled();
}

FReply STimeSlider::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	bool bHandleLeftMouseButton = MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && HasMouseCapture();
	bool bHandleRightMouseButton = MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && HasMouseCapture() && AllowPan.Get();
	
	if ( bHandleRightMouseButton )
	{
		//End Panning
		if (!bPanning)
		{
			// return unhandled in case our parent wants to use our right mouse button to open a context menu
			return FReply::Unhandled().ReleaseMouseCapture();
		}
		
		bPanning = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	else if ( bHandleLeftMouseButton )
	{
		//End Drag
		if(MouseDragType == DragType::DRAG_NONE)
		{
			const FFrameNumber NewValue = GetTimeAtCursorPosition(MyGeometry, MouseEvent.GetScreenSpacePosition());
			CommitScrubPosition( NewValue, /*bIsScrubbing=*/false );
		}

		MouseDragType = DragType::DRAG_NONE;

		MouseDownPosition[0].Reset();
		MouseDownPosition[1].Reset();
		
		return FReply::Handled().ReleaseMouseCapture();

	}
	
	return FReply::Unhandled();
}

FFrameNumber STimeSlider::GetTimeAtCursorPosition(const FGeometry& MyGeometry, FVector2D ScreenSpacePosition) const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS) return 0;
	
	FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), MyGeometry.GetLocalSize());
	FVector2f CursorPos = MyGeometry.AbsoluteToLocal(ScreenSpacePosition);
	FFrameNumber NewValue = RangeToScreen.LocalXToInput(CursorPos.X);

	//Clamp to start and end frame
	FFrameNumber LocalClampMin = TSS->GetStartFrame();
	FFrameNumber LocalClampMax = TSS->GetEndFrame();

	if (NewValue < LocalClampMin)
	{
		NewValue = LocalClampMin;
	}

	if (NewValue > LocalClampMax)
	{
		NewValue = LocalClampMax;
	}

	return NewValue;
}

FReply STimeSlider::OnMouseMove( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
	if ( HasMouseCapture() && TSS )
	{
		if (MouseEvent.IsMouseButtonDown(EKeys::RightMouseButton))
		{
			if (!bPanning)
			{
				//Not yet panning. Determine if we are panning
				DistanceDragged += FMath::Abs( MouseEvent.GetCursorDelta().X );
				if ( DistanceDragged > FSlateApplication::Get().GetDragTriggerDistance() )
				{
					FReply::Handled().CaptureMouse(AsShared()).UseHighPrecisionMouseMovement(AsShared());
					SoftwareCursorPosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetLastScreenSpacePosition());
					bPanning = true;
				}
			}
			else
			{
				//Pan
				SoftwareCursorPosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetLastScreenSpacePosition());

				TRange<FFrameNumber> LocalViewRange = TSS->GetViewRange();
				FFrameNumber LocalViewRangeMin = LocalViewRange.GetLowerBoundValue();
				FFrameNumber LocalViewRangeMax = LocalViewRange.GetUpperBoundValue();

				FScrubRangeToScreen ScaleInfo( LocalViewRange, MyGeometry.GetLocalSize() );
				FVector2f ScreenDelta = MouseEvent.GetCursorDelta();
				FVector2f InputDelta;
				InputDelta.X = ScreenDelta.X/ScaleInfo.PixelsPerInput;

				const TRange<FFrameNumber> NewViewRange = TRange<FFrameNumber>(LocalViewRangeMin - FFrameNumber(static_cast<int>(InputDelta.X)), LocalViewRangeMax - FFrameNumber(static_cast<int>(InputDelta.X)));

				OnViewRangeChanged.ExecuteIfBound(NewViewRange);

				TSS->SetViewRange(NewViewRange);
			}
		}
		else if (MouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ))
		{
			DistanceDragged += FMath::Abs( MouseEvent.GetCursorDelta().X );
			if ( MouseDragType == DragType::DRAG_NONE )
			{
				//Not dragging yet. Determine if we are dragging
				if (DistanceDragged > 0.f)
				{
					FFrameNumber MouseDownFree = GetTimeAtCursorPosition(MyGeometry, MouseDownPosition[0].GetValue());

					FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), MyGeometry.GetLocalSize());
					
					const float      MouseDownPixel     = RangeToScreen.InputToLocalX(MouseDownFree);
					const bool       bHitScrubber       = GetHitTestScrubPixelMetrics(RangeToScreen).HandleRangePx.Contains(MouseDownPixel);

					TRange<FFrameNumber>   PlaybackRange(TSS->GetStartFrame(), TSS->GetEndFrame());

					bool bHandleMiddleMouseButton = MouseEvent.IsMouseButtonDown(EKeys::MiddleMouseButton);
					
					if (!bHitScrubber && HitTestRangeEnd(RangeToScreen, PlaybackRange, MouseDownPixel) && bHandleMiddleMouseButton == false)
					{
						// playback range end scrubber
						MouseDragType = DRAG_PLAYBACK_END;
					}
					else if (!bHitScrubber && HitTestRangeStart(RangeToScreen, PlaybackRange, MouseDownPixel) && bHandleMiddleMouseButton == false)
					{
						// playback range start scrubber
						MouseDragType = DRAG_PLAYBACK_START;
					}
					else
					{
						MouseDragType = DRAG_SCRUBBING_TIME;
					}
				}
			}
			else
			{
				//Drag
				FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), MyGeometry.GetLocalSize());
				
				FFrameNumber MouseTime = RangeToScreen.LocalXToInput(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X);
				FFrameNumber MouseDownTime = RangeToScreen.LocalXToInput(MyGeometry.AbsoluteToLocal( MouseDownPosition[0].GetValue()).X);
				FFrameNumber DiffFrame = MouseTime - MouseDownTime;
				
				if (MouseDragType == DRAG_PLAYBACK_START)
				{
					if (MouseEvent.IsShiftDown())
					{
						SetPlaybackRangeStart(MouseDownPlaybackRange.GetLowerBoundValue() + DiffFrame);
						SetPlaybackRangeEnd(MouseDownPlaybackRange.GetUpperBoundValue() + DiffFrame);
					}
					else
					{
						SetPlaybackRangeStart(MouseTime);
					}
				}
				// Set the end range time?
				else if(MouseDragType == DRAG_PLAYBACK_END)
				{
					if (MouseEvent.IsShiftDown())
					{
						SetPlaybackRangeStart(MouseDownPlaybackRange.GetLowerBoundValue() + DiffFrame);
						SetPlaybackRangeEnd(MouseDownPlaybackRange.GetUpperBoundValue() + DiffFrame);
					}
					else
					{		
						SetPlaybackRangeEnd(MouseTime);
					}
				}
				else if (MouseDragType == DRAG_SCRUBBING_TIME)
				{
					const FFrameNumber NewValue = GetTimeAtCursorPosition(MyGeometry, MouseEvent.GetScreenSpacePosition());
					CommitScrubPosition(NewValue, /*bIsScrubbing=*/true);
				}
			}
		}
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

void STimeSlider::CommitScrubPosition( FFrameNumber NewValue, bool bIsScrubbing ) const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS) return;
	
	// Manage the scrub position ourselves if its not bound to a delegate
	TSS->SetCurrentTime(NewValue);
	
	FFrameNumberRange LocalViewRange = TSS->GetViewRange();
	const FFrameNumber RangeSize = LocalViewRange.Size<FFrameNumber>();
	if (NewValue < LocalViewRange.GetLowerBoundValue())
	{
		SetTimeRange(NewValue, NewValue + RangeSize);
	}
	else if (NewValue > LocalViewRange.GetUpperBoundValue())
	{
		SetTimeRange(NewValue - RangeSize, NewValue);
	}

	OnScrubPositionChanged.ExecuteIfBound( NewValue, bIsScrubbing );
}

void STimeSlider::SetPlaybackRangeStart(FFrameNumber NewStart)
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->SetStartFrame(NewStart);
		OnPlaybackRangeChanged.ExecuteIfBound(FFrameNumberRange(NewStart, TSS->GetEndFrame()));
	}
}

void STimeSlider::SetPlaybackRangeEnd(FFrameNumber NewEnd)
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->SetEndFrame(NewEnd);
		OnPlaybackRangeChanged.ExecuteIfBound(FFrameNumberRange(TSS->GetStartFrame(), TRangeBound<FFrameNumber>::Exclusive(NewEnd)));
	}
}

bool STimeSlider::HitTestRangeStart(const FScrubRangeToScreen& RangeToScreen, const TRange<FFrameNumber>& Range, float HitPixel) const
{
	static float BrushSizeInStateUnits = 6.f, DragToleranceSlateUnits = 2.f, MouseTolerance = 2.f;
	const float  RangeStartPixel = RangeToScreen.InputToLocalX(Range.GetLowerBoundValue());

	// Hit test against the brush region to the right of the playback start position, +/- DragToleranceSlateUnits
	return HitPixel >= RangeStartPixel - MouseTolerance - DragToleranceSlateUnits &&
		HitPixel <= RangeStartPixel + MouseTolerance + BrushSizeInStateUnits + DragToleranceSlateUnits;
}

bool STimeSlider::HitTestRangeEnd(const FScrubRangeToScreen& RangeToScreen, const TRange<FFrameNumber>& Range, float HitPixel) const
{
	static float BrushSizeInStateUnits = 6.f, DragToleranceSlateUnits = 2.f, MouseTolerance = 2.f;
	const float  RangeEndPixel = RangeToScreen.InputToLocalX(Range.GetUpperBoundValue());

	// Hit test against the brush region to the left of the playback end position, +/- DragToleranceSlateUnits
	return HitPixel >= RangeEndPixel - MouseTolerance - BrushSizeInStateUnits - DragToleranceSlateUnits &&
		HitPixel <= RangeEndPixel + MouseTolerance + DragToleranceSlateUnits;
}

STimeSlider::FScrubberMetrics STimeSlider::GetHitTestScrubPixelMetrics(const FScrubRangeToScreen& RangeToScreen) const
{
	static const float DragToleranceSlateUnits = 2.f, MouseTolerance = 2.f;
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	FFrameNumber ScrubPosition = TSS? TSS->GetCurrentFrame() : FFrameNumber();
	return GetScrubPixelMetrics(ScrubPosition, RangeToScreen, DragToleranceSlateUnits + MouseTolerance);
}

STimeSlider::FScrubberMetrics STimeSlider::GetScrubPixelMetrics(FFrameNumber ScrubTime, const FScrubRangeToScreen& RangeToScreen, float DilationPixels) const
{
	FScrubberMetrics Metrics;

	static float MinScrubSize = 14.f;

	float FrameStartPixel = RangeToScreen.InputToLocalX(ScrubTime);
	float FrameEndPixel   = RangeToScreen.InputToLocalX(ScrubTime + 1) - 1;

	{
		float RoundedStartPixel = FMath::RoundToInt(FrameStartPixel);
		FrameEndPixel -= (FrameStartPixel - RoundedStartPixel);

		FrameStartPixel = RoundedStartPixel;
		FrameEndPixel   = FMath::Max(FrameEndPixel, FrameStartPixel + 1);
	}

	// Store off the pixel width of the frame
	Metrics.FrameExtentsPx = TRange<float>(FrameStartPixel - DilationPixels, FrameEndPixel + DilationPixels);

	// If too small to show the frame width, set that up
	if (FrameEndPixel - FrameStartPixel < MinScrubSize)
	{
		float ScrubPixel = RangeToScreen.InputToLocalX(ScrubTime);
		Metrics.HandleRangePx = TRange<float>(ScrubPixel - MinScrubSize*.5f - DilationPixels, ScrubPixel + MinScrubSize*.5f + DilationPixels);
	}
	else
	{
		Metrics.HandleRangePx = Metrics.FrameExtentsPx;
	}

	return Metrics;
}

void STimeSlider::SetTimeRange(FFrameNumber NewViewOutputMin, FFrameNumber NewViewOutputMax) const
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->SetViewRange(TRange<FFrameNumber>(NewViewOutputMin, NewViewOutputMax));
	}
	
	OnViewRangeChanged.ExecuteIfBound(TRange<FFrameNumber>(NewViewOutputMin, NewViewOutputMax));
}

void STimeSlider::SetClampRange(FFrameNumber MinValue, FFrameNumber MaxValue) const
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->SetStartFrame(MinValue);
		TSS->SetEndFrame(MaxValue);
	}
}

FReply STimeSlider::OnMouseWheel( const FGeometry& MyGeometry, const FPointerEvent& MouseEvent )
{
	FReply ReturnValue = FReply::Unhandled();

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
	if ( AllowZoom.Get() && TSS && MouseEvent.GetModifierKeys().IsControlDown())
	{
		//Calculate zoom
		const float ZoomDelta = -0.1f * MouseEvent.GetWheelDelta();

		float MouseFractionX = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X / MyGeometry.GetLocalSize().X;

		TRange<FFrameNumber> LocalViewRange = TSS->GetViewRange();
		FFrameNumber LocalViewRangeMax = LocalViewRange.GetUpperBoundValue();
		FFrameNumber LocalViewRangeMin = LocalViewRange.GetLowerBoundValue();
		const FFrameNumber OutputViewSize = LocalViewRangeMax - LocalViewRangeMin;
		const FFrameNumber OutputChange = OutputViewSize * ZoomDelta;

		FFrameNumber MinViewRangeSize(100);
		
		if (LocalViewRangeMax - LocalViewRangeMin + OutputChange >= MinViewRangeSize)
		{
			FFrameNumber NewViewOutputMin = LocalViewRangeMin - (OutputChange * MouseFractionX);
			FFrameNumber NewViewOutputMax = LocalViewRangeMax + (OutputChange * (1.0f - MouseFractionX));

			if (NewViewOutputMin < NewViewOutputMax)
			{
				OnViewRangeChanged.ExecuteIfBound(TRange<FFrameNumber>(NewViewOutputMin, NewViewOutputMax));
				TSS->SetViewRange( TRange<FFrameNumber>( NewViewOutputMin, NewViewOutputMax ) );
			}
		}

		ReturnValue = FReply::Handled();
	}

	return ReturnValue;
}

#undef LOCTEXT_NAMESPACE
