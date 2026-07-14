// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 21/01/2026

#include "Widgets/STakeRow.h"

#include "FTheatreAppStyle.h"
#include "SSimpleButton.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STimelineSection.h"
#include "Widgets/STimelineTrackArea.h"
#include "Widgets/STimeSlider.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "TimelineObjects/TheatreScene.h"
#include "Widgets/STimelineShotSection.h"
#include "Widgets/SNewShotDialog.h"
#include "Editor.h"

#include "Framework/Application/SlateApplication.h"


STakeRow::STakeRow()
	:Children(this)
{
}

STakeRow::~STakeRow()
{
}

void STakeRow::Construct(FArguments Args, const TSharedPtr<SWidget>& InOutlinerRow)
{
	OutlinerRow = InOutlinerRow;
}

void STakeRow::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	FVector2D Size = ComputeDesiredSize(0.f);
	
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS) return;

	//Arrange all sections horizontally. The sections are arranged according to their start and end frames
	STimeSlider::FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), AllottedGeometry.GetLocalSize());
	for (int32 WidgetIndex = 0; WidgetIndex < Children.Num(); ++WidgetIndex)
	{
		const FSlot& Slot = Children[WidgetIndex];
		TSharedRef<STrackAreaWidget> Widget = Slot.Widget;

		EVisibility WidgetVisibility = Widget->GetVisibility();
		if (ArrangedChildren.Accepts(WidgetVisibility))
		{
			float StartPixel = RangeToScreen.InputToLocalX(Widget->GetStartFrame());
			float EndPixel = RangeToScreen.InputToLocalX(Widget->GetEndFrame());
			FArrangedWidget ArrangedWidget(Widget, AllottedGeometry.MakeChild(FVector2D(EndPixel - StartPixel, Size.Y), FSlateLayoutTransform(1, FVector2D(StartPixel, AllottedGeometry.GetLocalSize().Y/2))));
			ArrangedChildren.AddWidget(WidgetVisibility, ArrangedWidget);
		}
	}
}

FVector2D STakeRow::ComputeDesiredSize(float) const
{
	float Height = 0.f;
	
	//Use same height as the outliner row
	if (OutlinerRow.IsValid() && GFrameNumber - OutlinerRow.Pin()->Debug_GetLastPaintFrame() <= 1)
	{
		Height = OutlinerRow.Pin()->GetCachedGeometry().GetLocalSize().Y;
	}
	
	bWasRecentlyDrawn = false;

	return FVector2D(100.f, Height);
}

int32 STakeRow::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	//Draw a rounded box for row background
	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerId,
		AllottedGeometry.ToPaintGeometry(AllottedGeometry.Size, FSlateLayoutTransform(FVector2f(0, AllottedGeometry.Size.Y/2))),
		FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"),
		ESlateDrawEffect::None,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.TrackLane")
	);
	
	bWasRecentlyDrawn = true;
	
	return SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
}

float STakeRow::GetVerticalPosition() const
{
	//When scrolling, Y position should match the outliner
	return OutlinerRow.IsValid() ? OutlinerRow.Pin()->GetCachedGeometry().GetAbsolutePosition().Y : 0.f;
}

void STakeRow::AddSection(TSharedRef<STrackAreaWidget> Section)
{
	Children.AddSlot(FSlot::FSlotArguments(MakeUnique<FSlot>(Section)));
}

void STakeRow::RemoveSection(const TSharedRef<STrackAreaWidget>& Section)
{
	Children.Remove(Section);
}

void STakeRow::ClearAllSections()
{
	Children.Empty();
}

STakeRow::FSlot::FSlot(const TSharedPtr<STrackAreaWidget>& InWidget)
	: Widget(InWidget.ToSharedRef())
{
	this->AttachWidget(
		Widget
	);
}

STakeRow::FSlot::~FSlot()
{
}

void SOutlinerTakeRow::Construct(FArguments Args, UTheatreTakeBase* Take, TSharedPtr<STimelineTrackArea> TrackArea)
{
	WeakTake = Take;
	OnTakeDeleted = Args._OnTakeDeleted;
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.TakeOutliner.Background"))
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.Padding(20,0)
			.FillWidth(1.f)
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.Padding(2, 0)
				.AutoWidth()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(SImage)
					.Image(Take ? Take->GetIcon() : nullptr)
				]
				+SHorizontalBox::Slot()
				.Padding(2, 0)
				.AutoWidth()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString("Take"))
				]
				+SHorizontalBox::Slot()
				.Padding(2, 0)
				.AutoWidth()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(SSimpleButton) // Delete button
					.OnClicked(this, &SOutlinerTakeRow::DeleteTake)
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Delete"))
				]
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				SNew(SSimpleButton) // Add Section button
				.OnClicked(this, &SOutlinerTakeRow::AddSection)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				SNew(SSimpleButton) // Active take button
				.OnClicked(this, &SOutlinerTakeRow::ActivateTake)
				.Icon(this, &SOutlinerTakeRow::GetActiveIcon)
			]
		]
	];

	TakeRow = SNew(STakeRow, SharedThis(this))
		.Visibility_Lambda([this]()
		{
			return GetVisibility();
		});

	TrackArea->AddLane(TakeRow);
	
	// Add sections if they already exist
	Take->ForEachSection(
		[this](const FTheatreSectionBase& Section)
		{
			TakeRow->AddSection(SNew(STimelineSection, FStructView(Section.StaticStruct(), (uint8*)&Section)));
		});
}

SOutlinerTakeRow::~SOutlinerTakeRow()
{
	if (TakeRow && TakeRow->GetParentWidget())
	{
		//Remove the associated take row from its parent
		StaticCastSharedPtr<STimelineTrackArea>(TakeRow->GetParentWidget())->RemoveLane(TakeRow);
	}
	TakeRow = nullptr;
}

TSharedPtr<STakeRow> SOutlinerTakeRow::GetTakeRow()
{
	return TakeRow;
}

FReply SOutlinerTakeRow::DeleteTake()
{
	WeakTake->GetParentShot()->RemoveTake(WeakTake.Get());
	OnTakeDeleted.ExecuteIfBound();
	
	return FReply::Handled();
}

const FSlateBrush* SOutlinerTakeRow::GetActiveIcon() const
{
	if (WeakTake.Get())
	{
		if (WeakTake->IsTakeActive()) // TODO:: get is active from shot asset
		{
			return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Visible");
		}
	}
	
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Invisible");
}

FReply SOutlinerTakeRow::ActivateTake() const
{
	if (WeakTake->IsValidLowLevel() && WeakTake->GetParentShot())
	{
		WeakTake->GetParentShot()->ActivateTakeForPrim(WeakTake.Get(), WeakTake->GetParentPrimPath());
	}
	return FReply::Handled();
}

FReply SOutlinerTakeRow::AddSection() const
{
	if (WeakTake.IsValid())
	{
		TakeRow->AddSection(SNew(STimelineSection, WeakTake->GetSectionMutable(WeakTake->AddSection())));
	}
	
	return FReply::Handled();
}

SOutlinerShotsRow::~SOutlinerShotsRow()
{
	if (TakeRow && TakeRow->GetParentWidget())
	{
		StaticCastSharedPtr<STimelineTrackArea>(TakeRow->GetParentWidget())->RemoveLane(TakeRow);
	}
	TakeRow = nullptr;
}

void SOutlinerShotsRow::Construct(FArguments Args, TSharedPtr<STimelineTrackArea> TrackArea)
{
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		if (!TSS->GetScene())
			TSS->LoadScene();
		
		WeakScene = TSS->GetScene();
	}
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.TakeOutliner.Background"))
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.Padding(20,0)
			.FillWidth(1.f)
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.Padding(2, 0)
				.AutoWidth()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(WeakScene->GetSceneName().ToString()))
				]
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(EVerticalAlignment::VAlign_Center)
			[
				SNew(SSimpleButton) // Add Shots Button
				.OnClicked(this, &SOutlinerShotsRow::AddShot)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
			]
		]
	];

	TakeRow = SNew(STakeRow, SharedThis(this))
		.Visibility_Lambda([this]()
		{
			return GetVisibility();
		});

	TrackArea->AddLane(TakeRow);
	RefreshRow();
}

TSharedPtr<STakeRow> SOutlinerShotsRow::GetTakeRow()
{
	return TakeRow;
}

void SOutlinerShotsRow::RefreshRow()
{
	TakeRow->ClearAllSections();
	
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TArray<TObjectPtr<UTheatreShots>> Shots = WeakScene->GetShots();
		int32 PrevEndFrame = -1;
		for (TObjectPtr<UTheatreShots> Shot : Shots)
		{
			int32 StartFr = PrevEndFrame + 1;			
			int32 EndFr = StartFr + (int32)(24.0f * Shot->ShotDuration) - 1;
			TakeRow->AddSection(SNew(STimelineShotSection, Shot).Start(StartFr).End(EndFr));
			Shot->StartFrame = StartFr;
			PrevEndFrame = EndFr;
		}
	}
}

FReply SOutlinerShotsRow::AddShot()
{
	// Gather the existing shot names.
	TArray<FName> ExistingShotNames;
	if (WeakScene.IsValid())
	{
		for (UTheatreShots* Shot : WeakScene.Get()->GetShots())
		{
			if (Shot)
			{
				ExistingShotNames.Add(Shot->ShotName);
			}
		}
	}
	
	TSharedRef<SWindow> Window = SNew(SWindow)
									.Title(FText::FromString("Add Shot"))
									.SizingRule(ESizingRule::Autosized)
									.SupportsMinimize(false)
									.SupportsMaximize(false)
									.IsTopmostWindow(true);
	
	TSharedRef<SNewShotDialog> NewShotDialog = SNew(SNewShotDialog)
												.ParentWindow(Window)
												.Title(FText::FromString("Add New Shot"))
												.DefaultShotName("sh001")
												.DefaultDuration(5.0f)
												.ExistingShotNames(ExistingShotNames);
	
	Window->SetContent(NewShotDialog);
	
	// Show it (modal is typical for parameter dialogs in editor tools)
	FSlateApplication& SlateApp = FSlateApplication::Get();	
	SlateApp.AddModalWindow(Window, nullptr, false);
	
	RefreshRow();
	return FReply::Handled();
}
