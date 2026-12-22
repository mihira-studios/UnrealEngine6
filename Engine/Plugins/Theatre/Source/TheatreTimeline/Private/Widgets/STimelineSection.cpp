// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 21/01/2026

#include "Widgets/STimelineSection.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreSection.h"
#include "Editor.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	/** Gap between a section bar's leading icon and its label. */
	constexpr float SectionIconSpacing = 6.f;
	constexpr float SectionIconSize = 16.f;
}

void STimelineSection::Construct(const FArguments& Args, FStructView InSection)
{
	Section = InSection;
	Icon = Args._Icon;
	IconColor = Args._IconColor;

	// A short section is narrower than its own label, so the bar clips its content rather than
	// bleeding text over its neighbours.
	Clipping = EWidgetClipping::ClipToBounds;

	const float HorizontalPadding = FTheatreAppStyle::Get().GetFloat("Theatre.Timeline.SectionHorizontalPadding");
	const FSlateColor LabelColour(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));

	ChildSlot
	[
		SNew(SBorder)
		.Padding(0.f)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"))
		.BorderBackgroundColor(this, &STimelineSection::GetBackgroundColour)
		[
			// Rim drawn over the fill at the same corner radius; the brush swaps on selection.
			SNew(SBorder)
			.Padding(FMargin(HorizontalPadding, 0.f))
			.BorderImage(this, &STimelineSection::GetRimBrush)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, SectionIconSpacing, 0.f)
				[
					SNew(SImage)
					.Image(Icon)
					.DesiredSizeOverride(FVector2D(SectionIconSize, SectionIconSize))
					.ColorAndOpacity(IconColor)
					.Visibility(Icon ? EVisibility::Visible : EVisibility::Collapsed)
				]
				+SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Section.IsValid() ? Section.GetPtr<FTheatreSectionBase>()->Name.ToString() : TEXT("Invalid section")))
					//Same face as the outliner row label this bar sits beside
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(LabelColour)
				]
			]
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

bool STimelineSection::IsSelected() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return TSS && TSS->GetSelectedSections().Contains(Section);
}

FSlateColor STimelineSection::GetBackgroundColour() const
{
	return GetSectionFillColour(IsSelected());
}

const FSlateBrush* STimelineSection::GetRimBrush() const
{
	return GetSectionRimBrush(IsSelected());
}
