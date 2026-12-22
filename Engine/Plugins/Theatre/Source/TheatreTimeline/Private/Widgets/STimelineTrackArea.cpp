// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 21/01/2026

#include "Widgets/STimelineTrackArea.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "Widgets/STakeRow.h"
#include "Widgets/STimeSlider.h"
#include "Widgets/STrackAreaWidget.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/LayoutUtils.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"

STimelineTrackArea::STimelineTrackArea()
	: Children(this)
{
}

void STimelineTrackArea::Construct(FArguments Args)
{
	Clipping = EWidgetClipping::ClipToBoundsAlways;
}

void STimelineTrackArea::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	//Track area holds all the track lanes. Arrange them vertically based on the positions of the corresponding rows on the outliner
	for (int32 ChildIndex = 0; ChildIndex < Children.Num(); ++ChildIndex)
	{
		const FTrackAreaSlot& CurChild = Children[ChildIndex];

		const EVisibility ChildVisibility = CurChild.GetWidget()->GetVisibility();
		if (!ArrangedChildren.Accepts(ChildVisibility))
		{
			continue;
		}

		TSharedPtr<STakeRow> PinnedTrackLane = CurChild.TakeLane.Pin();
		if (!PinnedTrackLane.IsValid())
		{
			continue;
		}
		
		const float PhysicalPosition = AllottedGeometry.AbsoluteToLocal(FVector2D(0, PinnedTrackLane->GetVerticalPosition())).Y;
		const FMargin Padding(0, PhysicalPosition, 0, 0);

		AlignmentArrangeResult XResult = AlignChild<Orient_Horizontal>(AllottedGeometry.GetLocalSize().X, CurChild, Padding, 1.0f, false);
		AlignmentArrangeResult YResult = AlignChild<Orient_Vertical>(AllottedGeometry.GetLocalSize().Y, CurChild, Padding, 1.0f, false);

		ArrangedChildren.AddWidget(ChildVisibility,
			AllottedGeometry.MakeChild(
				CurChild.GetWidget(),
				FVector2D(XResult.Offset,YResult.Offset),
				FVector2D(XResult.Size, YResult.Size)
			)
		);
	}
}

FVector2D STimelineTrackArea::ComputeDesiredSize(float) const
{
	return FVector2D(100,100);
}

int32 STimelineTrackArea::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	//Extend playback start and end markers in the time slider into the track area
	TArray<FVector2D> LinePoints;
	LinePoints.SetNum(2);
	LinePoints[0] = FVector2D(0.0f, 0.0f);
	LinePoints[1] = FVector2D(0.0f, AllottedGeometry.Size.Y);
	
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	STimeSlider::FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), AllottedGeometry.GetLocalSize());
	float StartPixel = RangeToScreen.InputToLocalX(TSS->GetStartFrame()), EndPixel = RangeToScreen.InputToLocalX(TSS->GetEndFrame());
	
	FSlateDrawElement::MakeLines(
		OutDrawElements,
		LayerId + 1,
		AllottedGeometry.ToPaintGeometry(FVector2f(1.0f, 1.0f), FSlateLayoutTransform(FVector2f(StartPixel, 0.0f))),
		LinePoints,
		ESlateDrawEffect::None,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlaybackStart"),
		false
	);

	// draw new position vertical
	FSlateDrawElement::MakeLines(
		OutDrawElements,
		LayerId + 1,
		AllottedGeometry.ToPaintGeometry(FVector2f(1.0f, 1.0f), FSlateLayoutTransform(FVector2f(EndPixel, 0.0f))),
		LinePoints,
		ESlateDrawEffect::None,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlaybackEnd"),
		false
	);

	const int32 LaneLayer = SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

	//Continue the time slider's playhead down through the lanes, glow and all. Painted after the
	//lanes so it reads on top of the section bars rather than behind them.
	STimeSlider::DrawPlayhead(
		OutDrawElements,
		LaneLayer + 1,
		AllottedGeometry,
		RangeToScreen.InputToLocalX(TSS->GetCurrentFrame()),
		0.0f,
		AllottedGeometry.GetLocalSize().Y,
		ESlateDrawEffect::None);

	return LaneLayer + 1;
}

FReply STimelineTrackArea::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
    //Set properties used by panning
	DistanceDragged = 0;
	
	if ( MouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ) && TSS )
	{
		//When clicked on the empty regions of the track area, clear all section selections
		TSS->SetSelectedShot(nullptr);
		TSS->ClearSectionSelection();
	}
	if ( MouseEvent.IsMouseButtonDown( EKeys::RightMouseButton ) )
	{
		//TODO :: Track area context menu
		return FReply::Handled().CaptureMouse(AsShared());
	}
	
	return SPanel::OnMouseButtonDown(MyGeometry, MouseEvent);
}

FReply STimelineTrackArea::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && HasMouseCapture())
	{
		if (!bPanning)
		{
			// A click, not a pan: offer it to the section under the cursor first
			for (int32 ChildIndex = Children.Num() - 1; ChildIndex >= 0; --ChildIndex)
			{
				const TSharedPtr<STakeRow> Lane = Children[ChildIndex].TakeLane.Pin();
				const TSharedPtr<STrackAreaWidget> Section = Lane.IsValid() ? Lane->FindSectionAt(MouseEvent.GetScreenSpacePosition()) : nullptr;
				if (Section.IsValid() && Section->OpenContextMenu(MouseEvent.GetScreenSpacePosition()))
				{
					return FReply::Handled().ReleaseMouseCapture();
				}
			}

			// return unhandled in case our parent wants to use our right mouse button to open a context menu
			return FReply::Unhandled().ReleaseMouseCapture();
		}
		
		bPanning = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	
	return FReply::Unhandled();
}

FReply STimelineTrackArea::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
	if ( HasMouseCapture() && TSS )
	{
		if (MouseEvent.IsMouseButtonDown(EKeys::RightMouseButton))
		{
			if (!bPanning)
			{
				//We are not panning yet. Check if we are panning and set panning mode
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
				//Update panning status
				SoftwareCursorPosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetLastScreenSpacePosition());

				FFrameNumberRange LocalViewRange = TSS->GetViewRange();
				FFrameNumber LocalViewRangeMin = LocalViewRange.GetLowerBoundValue();
				FFrameNumber LocalViewRangeMax = LocalViewRange.GetUpperBoundValue();

				STimeSlider::FScrubRangeToScreen ScaleInfo( LocalViewRange, MyGeometry.GetLocalSize() );
				FVector2f ScreenDelta = MouseEvent.GetCursorDelta();
				FVector2f InputDelta;
				InputDelta.X = ScreenDelta.X/ScaleInfo.PixelsPerInput;

				const TRange<FFrameNumber> NewViewRange = TRange<FFrameNumber>(LocalViewRangeMin - FFrameNumber(static_cast<int>(InputDelta.X)), LocalViewRangeMax - FFrameNumber(static_cast<int>(InputDelta.X)));
				
				TSS->SetViewRange(NewViewRange);
			}
		}
		
		return FReply::Handled();
	}
	
	return FReply::Unhandled();
}

FReply STimelineTrackArea::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	FReply ReturnValue = FReply::Unhandled();
	
	//Use mouse wheel when ctrl is down to zoom in and out
	if (MouseEvent.GetModifierKeys().IsControlDown())
	{
		if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
		{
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
					TSS->SetViewRange( TRange<FFrameNumber>( NewViewOutputMin, NewViewOutputMax ) );
				}
			}

			ReturnValue = FReply::Handled();
		}
	}
	else
	{
		OnScrolled.Broadcast(MouseEvent);
	}

	return ReturnValue;
}

void STimelineTrackArea::AddLane(TSharedPtr<STakeRow> InLane)
{
	Children.AddSlot(FTrackAreaSlot::FSlotArguments(MakeUnique<FTrackAreaSlot>(InLane)));
}

void STimelineTrackArea::RemoveLane(const TSharedPtr<STakeRow>& InLane)
{
	Children.Remove(InLane.ToSharedRef());
}

STimelineTrackArea::FTrackAreaSlot::FTrackAreaSlot(const TSharedPtr<STakeRow>& InSlotContent)
	: TAlignmentWidgetSlotMixin<FTrackAreaSlot>(HAlign_Fill, VAlign_Top)
{
	TakeLane = InSlotContent;

	this->AttachWidget(
		InSlotContent.ToSharedRef()
	);
}
