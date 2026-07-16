// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#include "Widgets/STimelineShotSection.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Editor.h"

void STimelineShotSection::Construct(FArguments Args, UTheatreShots* Shot)
{
	WeakShot = Shot;
	StartFrame = Args._Start;
	EndFrame = Args._End;
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"))
		.BorderBackgroundColor(this, &STimelineShotSection::GetBackgroundColour)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Shot ? Shot->ShotName.ToString() : TEXT("Invalid Shot")))
			.ColorAndOpacity(FColor::Black)
		]
	];
}

FReply STimelineShotSection::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
	//Open shot view with this shot
	if ( InMouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ) && TSS )
	{
		TSS->LoadShot(WeakShot.Get()->ShotName);
	}
		
	return STrackAreaWidget::OnMouseButtonDoubleClick(InMyGeometry, InMouseEvent);
}

FReply STimelineShotSection::OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
	//Select shot
	if ( InMouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ) && TSS )
	{
		TSS->SetSelectedShot(WeakShot.Get());
	}
	
	return STrackAreaWidget::OnPreviewMouseButtonDown(InMyGeometry, InMouseEvent);
}

FSlateColor STimelineShotSection::GetBackgroundColour() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (TSS && TSS->GetSelectedShot() == WeakShot.Get())
	{
		//If selected shot, return selection highlight colour
		return FColor::Silver;
	}
	
	return FColor::FromHex("#2AA5CD");
}
