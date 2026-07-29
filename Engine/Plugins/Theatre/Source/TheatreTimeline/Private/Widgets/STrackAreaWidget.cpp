// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#include "Widgets/STrackAreaWidget.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "Widgets/STimeSlider.h"
#include "Editor.h"


FFrameNumber STrackAreaWidget::GetSectionLength() const
{
	return GetEndFrame() - GetStartFrame();
}

FSlateColor STrackAreaWidget::GetSectionFillColour(bool bSelected)
{
	const FLinearColor Fill = FTheatreAppStyle::Get().GetColor("Theatre.Colours.SectionFill");

	//Same selection language as Theatre.TableRow: the surface shifts toward the accent
	return bSelected
		? FTheatreAppStyle::Blend(Fill, FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"), 0.35f)
		: Fill;
}

const FSlateBrush* STrackAreaWidget::GetSectionRimBrush(bool bSelected)
{
	return FTheatreAppStyle::Get().GetBrush(bSelected ? "Theatre.Timeline.Section.RimSelected" : "Theatre.Timeline.Section.Rim");
}

FReply STrackAreaWidget::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	DistanceDragged = 0;
	
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if ( MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && TSS )
	{
		//Prepare for drag
		bIsDraggingMouse = false;
		DragStartFrame = GetStartFrame();
		MouseDownPosition[0] = MouseDownPosition[1] = MouseEvent.GetScreenSpacePosition();
		
		return FReply::Handled().CaptureMouse(AsShared()).PreventThrottling();
	}
	
	return SCompoundWidget::OnMouseButtonDown(MyGeometry, MouseEvent);
}

FReply STrackAreaWidget::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if ( MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton )
	{
		//Cleanup drag data
		bIsDraggingMouse = false;

		MouseDownPosition[0] = FVector2D::ZeroVector;
		MouseDownPosition[1] = FVector2D::ZeroVector;
		
		return FReply::Handled().ReleaseMouseCapture();
	}
	
	return SCompoundWidget::OnMouseButtonUp(MyGeometry, MouseEvent);
}

FReply STrackAreaWidget::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
	/* Disabling drag feature. We might need the ability to drag sections around in the track area but disabling for now.
	if ( HasMouseCapture() && TSS )
	{
		if (MouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ))
		{
			DistanceDragged += FMath::Abs( MouseEvent.GetCursorDelta().X );
			if ( !bIsDraggingMouse )
			{
				//Not dragging yet. Check to see if we are dragging
				if (DistanceDragged > 0.f)
				{
					bIsDraggingMouse = true;
				}
			}
			else
			{
				//Perform drag
				const FGeometry& PanelGeometry = GetParentWidget()->GetCachedGeometry();
				STimeSlider::FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), PanelGeometry.GetLocalSize());
				
				FFrameNumber MouseTime = RangeToScreen.LocalXToInput(PanelGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()).X);
				FFrameNumber MouseDownTime = RangeToScreen.LocalXToInput(PanelGeometry.AbsoluteToLocal( MouseDownPosition[0]).X);
				FFrameNumber DiffFrame = MouseTime - MouseDownTime;

				SetStartFrame(DragStartFrame + DiffFrame);
			}
		}
		return FReply::Handled();
	}
	*/
	
	return SCompoundWidget::OnMouseMove(MyGeometry, MouseEvent);
}