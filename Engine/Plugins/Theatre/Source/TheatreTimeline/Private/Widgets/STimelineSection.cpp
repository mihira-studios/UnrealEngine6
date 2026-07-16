// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 21/01/2026

#include "Widgets/STimelineSection.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreSection.h"
#include "Editor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

void STimelineSection::Construct(const FArguments& Args, FStructView InSection)
{
	Section = InSection;
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"))
		.BorderBackgroundColor(this, &STimelineSection::GetBackgroundColour)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Section.IsValid() ? Section.GetPtr<FTheatreSectionBase>()->Name.ToString() : TEXT("Invalid section")))
		]
	];
}

FFrameNumber STimelineSection::GetStartFrame() const
{
	return Section.IsValid() ? Section.GetPtr<FTheatreSectionBase>()->StartFrame : FFrameNumber();
}

FFrameNumber STimelineSection::GetEndFrame() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return Section.IsValid() && TSS ? Section.GetPtr<FTheatreSectionBase>()->StartFrame + FMath::FloorToInt(Section.GetPtr<FTheatreSectionBase>()->SectionLength * TSS->GetTargetFrameRate()) : FFrameNumber();
}

void STimelineSection::SetStartFrame(FFrameNumber StartFrame) const
{
	//Set start frame and calculate end frame
	if (Section.IsValid())
	{
		UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		FTheatreSectionBase& S = Section.Get<FTheatreSectionBase>();
		S.StartFrame = StartFrame;
		S.EndFrame = StartFrame + FMath::FloorToInt(S.SectionLength + TSS->GetTargetFrameRate());		
	}
}

FReply STimelineSection::OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	
	//If left mouse button is clicked on this widget, select it
	if ( InMouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ) && TSS )
	{
		TSS->OnSectionSelected(Section);
	}
	
	return STrackAreaWidget::OnPreviewMouseButtonDown(InMyGeometry, InMouseEvent);
}

FSlateColor STimelineSection::GetBackgroundColour() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (TSS && TSS->GetSelectedSections().Contains(Section))
	{
		//If selected, return selection highlight colour
		return FLinearColor::White;
	}
	
	if (Section.IsValid())
	{
		if (FTheatreSectionBase* SectionBase = Section.GetPtr<FTheatreSectionBase>())
		{
			return SectionBase->GetSectionColour();
		}
	}
	return FSlateColor(FColor::Emerald);
}
