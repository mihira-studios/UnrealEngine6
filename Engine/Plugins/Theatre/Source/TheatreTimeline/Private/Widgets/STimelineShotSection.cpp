// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#include "Widgets/STimelineShotSection.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Editor.h"

namespace
{
	/** Gap between the shot bar's leading icon and its label. */
	constexpr float ShotIconSpacing = 6.f;
	constexpr float ShotIconSize = 16.f;
}

void STimelineShotSection::Construct(FArguments Args, UTheatreShots* Shot)
{
	WeakShot = Shot;
	StartFrame = Args._Start;
	EndFrame = Args._End;

	// A short shot is narrower than its own label, so the bar clips its content rather than
	// bleeding text over its neighbours.
	Clipping = EWidgetClipping::ClipToBounds;

	const float HorizontalPadding = FTheatreAppStyle::Get().GetFloat("Theatre.Timeline.SectionHorizontalPadding");

	ChildSlot
	[
		SNew(SBorder)
		.Padding(0.f)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"))
		.BorderBackgroundColor(this, &STimelineShotSection::GetBackgroundColour)
		[
			// Rim drawn over the fill at the same corner radius; the brush swaps on selection.
			SNew(SBorder)
			.Padding(FMargin(HorizontalPadding, 0.f))
			.BorderImage(this, &STimelineShotSection::GetRimBrush)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, ShotIconSpacing, 0.f)
				[
					// Same glyph the shot breadcrumb uses for the current shot.
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Filmstrip"))
					.DesiredSizeOverride(FVector2D(ShotIconSize, ShotIconSize))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
				]
				+SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Shot ? Shot->ShotName.ToString() : TEXT("Invalid Shot")))
					//Same face as the outliner row label this bar sits beside
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				]
			]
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

bool STimelineShotSection::IsSelected() const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	return TSS && TSS->GetSelectedShot() == WeakShot.Get();
}

FSlateColor STimelineShotSection::GetBackgroundColour() const
{
	return GetSectionFillColour(IsSelected());
}

const FSlateBrush* STimelineShotSection::GetRimBrush() const
{
	return GetSectionRimBrush(IsSelected());
}
