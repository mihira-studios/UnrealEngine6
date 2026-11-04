// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 21/01/2026

#include "Widgets/STakeRow.h"

#include "Blocking/TheatreGenAnimEdit.h"
#include "FTheatreAppStyle.h"
#include "Misc/MessageDialog.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreOutlineRow.h"
#include "Widgets/STimelineGenAnimSection.h"
#include "Widgets/STimelineRouteSection.h"
#include "Widgets/STimelineSection.h"
#include "Widgets/STimelineTrackArea.h"
#include "Widgets/STimeSlider.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "TimelineObjects/TheatreScene.h"
#include "Widgets/STimelineShotSection.h"
#include "Widgets/SNewShotDialog.h"
#include "Widgets/SRenameShotDialog.h"
#include "Widgets/STheatreConfirmDialog.h"
#include "Widgets/STheatreDetailTooltip.h"
#include "Editor.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreTakeRow, Log, All);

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

	//Bars sit inset from the lane's top and bottom so consecutive rows read as separate pills.
	//Floored at half the row so a short lane keeps a usable bar instead of collapsing.
	const float VerticalInset = FTheatreAppStyle::Get().GetFloat("Theatre.Timeline.SectionVerticalInset");
	const float SectionHeight = FMath::Max(Size.Y * 0.5f, Size.Y - 2.f * VerticalInset);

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
			FArrangedWidget ArrangedWidget(Widget, AllottedGeometry.MakeChild(FVector2D(EndPixel - StartPixel, SectionHeight), FSlateLayoutTransform(1, FVector2D(StartPixel, (AllottedGeometry.GetLocalSize().Y - SectionHeight) / 2.f))));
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
		AllottedGeometry.ToPaintGeometry(AllottedGeometry.Size, FSlateLayoutTransform(FVector2f(0.f, 0.f))),
		FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"),
		ESlateDrawEffect::None,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.TrackLane")
	);
	
	bWasRecentlyDrawn = true;
	
	const int32 SectionLayer = SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS)
	{
		return SectionLayer;
	}
	const STimeSlider::FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), AllottedGeometry.GetLocalSize());

	//Shades, ghosts and halos go over the sections: adjacent bars touch, so anything under a bar is covered by its
	//neighbour, and a bar clips its own painting to its bounds. Shades sit a layer below the outlines drawn on them
	const int32 ShadeLayer = SectionLayer + 1;
	const int32 OverlayLayer = SectionLayer + 2;
	FArrangedChildren ArrangedSections(EVisibility::Visible);
	ArrangeChildren(AllottedGeometry, ArrangedSections);
	for (int32 Index = 0; Index < ArrangedSections.Num(); ++Index)
	{
		const FArrangedWidget& Arranged = ArrangedSections[Index];
		const TSharedRef<STrackAreaWidget> Section = StaticCastSharedRef<STrackAreaWidget>(Arranged.Widget);
		const FVector2f BarPosition = FVector2f(AllottedGeometry.AbsoluteToLocal(Arranged.Geometry.GetAbsolutePosition()));
		const FVector2f BarSize = FVector2f(Arranged.Geometry.GetLocalSize());

		if (const TOptional<TRange<FFrameNumber>> Pending = Section->GetPendingRange())
		{
			const float PendingStart = FMath::Max(RangeToScreen.InputToLocalX(Pending->GetLowerBoundValue()), BarPosition.X);
			const float PendingEnd = FMath::Min(RangeToScreen.InputToLocalX(Pending->GetUpperBoundValue()), BarPosition.X + BarSize.X);
			if (PendingEnd > PendingStart)
			{
				FSlateDrawElement::MakeBox(
					OutDrawElements,
					ShadeLayer,
					AllottedGeometry.ToPaintGeometry(FVector2f(PendingEnd - PendingStart, BarSize.Y), FSlateLayoutTransform(FVector2f(PendingStart, BarPosition.Y))),
					FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.Section.Pending"),
					ESlateDrawEffect::None,
					FTheatreAppStyle::Get().GetColor("Theatre.Colours.SectionPending")
				);
			}
		}

		if (const TOptional<TRange<FFrameNumber>> Ghost = Section->GetGhostRange())
		{
			const float GhostStart = RangeToScreen.InputToLocalX(Ghost->GetLowerBoundValue());
			const float GhostEnd = RangeToScreen.InputToLocalX(Ghost->GetUpperBoundValue());
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				OverlayLayer,
				AllottedGeometry.ToPaintGeometry(FVector2f(GhostEnd - GhostStart, BarSize.Y), FSlateLayoutTransform(FVector2f(GhostStart, BarPosition.Y))),
				FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.Section.Ghost"),
				ESlateDrawEffect::None,
				FLinearColor::Transparent
			);
		}

		if (Section->ShowsHalo())
		{
			//Each ring is centred on the bar's edge: grown by half its band so the band straddles it
			const int32 HaloPasses = (int32)FTheatreAppStyle::Get().GetFloat("Theatre.Timeline.Section.HaloPasses");
			for (int32 Pass = 0; Pass < HaloPasses; ++Pass)
			{
				const FSlateBrush* Ring = FTheatreAppStyle::Get().GetBrush(*FString::Printf(TEXT("Theatre.Timeline.Section.Halo%d"), Pass));
				const float Grow = Ring->OutlineSettings.Width * 0.5f;
				FSlateDrawElement::MakeBox(
					OutDrawElements,
					OverlayLayer,
					AllottedGeometry.ToPaintGeometry(BarSize + FVector2f(2.f * Grow), FSlateLayoutTransform(BarPosition - FVector2f(Grow))),
					Ring,
					ESlateDrawEffect::None,
					FLinearColor::Transparent
				);
			}
		}
	}

	if (!InsertionMarker.IsSet())
	{
		return OverlayLayer;
	}

	//Drop line over the sections, full lane height
	const float MarkerX = RangeToScreen.InputToLocalX(InsertionMarker.GetValue());
	TArray<FVector2D> LinePoints;
	LinePoints.Add(FVector2D(0.f, 0.f));
	LinePoints.Add(FVector2D(0.f, AllottedGeometry.GetLocalSize().Y));
	FSlateDrawElement::MakeLines(
		OutDrawElements,
		OverlayLayer + 1,
		AllottedGeometry.ToPaintGeometry(FVector2f(1.f, 1.f), FSlateLayoutTransform(FVector2f(MarkerX, 0.f))),
		LinePoints,
		ESlateDrawEffect::None,
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"),
		true,
		2.f
	);
	return OverlayLayer + 1;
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

TSharedPtr<STrackAreaWidget> STakeRow::FindSectionAt(const FVector2D& ScreenPosition) const
{
	//Last arranged is drawn on top, so search back to front
	for (int32 WidgetIndex = Children.Num() - 1; WidgetIndex >= 0; --WidgetIndex)
	{
		const TSharedRef<STrackAreaWidget>& Widget = Children[WidgetIndex].Widget;
		if (Widget->GetVisibility().IsHitTestVisible() && Widget->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return Widget;
		}
	}
	return nullptr;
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

	// doc 55 5.3: a GenAnim row gets its own label ("<display or GenAnimTake>") and hides Add Section
	// (a GenAnim take has no growable Sections array to add to -- BarSection is a fixed member, doc
	// 55 PF2). The generic label/behavior is unchanged for every other take type.
	UTheatreGenAnimTake* GenAnimTake = Cast<UTheatreGenAnimTake>(Take);
	// Route takes get the GenAnim row's treatment (their own label, no Add Section) and, being Blocking-owned (Q16: switch-only
	// outside Blocking), no Delete either - the generic delete would hand a projection to UTheatreShots::RemoveTake.
	UTheatreRouteTake* RouteTake = Cast<UTheatreRouteTake>(Take);
	FString RouteLeaf;
	if (RouteTake && RouteTake->GetDisplayName().IsEmpty())
	{
		RouteTake->GetTakePath().Split(TEXT("/"), nullptr, &RouteLeaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	}
	const FText RowLabel = GenAnimTake
		? FText::FromString(GenAnimTake->GetDisplayName().IsEmpty() ? TEXT("GenAnimTake") : GenAnimTake->GetDisplayName())
		: RouteTake
			? FText::FromString(!RouteTake->GetDisplayName().IsEmpty() ? RouteTake->GetDisplayName() : (RouteLeaf.IsEmpty() ? FString(TEXT("RouteTake")) : RouteLeaf))
			: FText::FromString("Take");

	ChildSlot
	[
		SNew(SBox)
		.Padding(FMargin(20.f, 0.f, 0.f, 0.f))
		[
			SNew(STheatreOutlineRow)
			.Icon(Take ? Take->GetIcon() : nullptr)
			.IconColor(Take ? Take->GetIconColor() : FSlateColor())
			.Label(RowLabel)
			.Trailing()
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STheatreIconButton) // Delete button
					.bFlat(true)
					.Width(24.f)
					.Height(24.f)
					.IconSize(16.f)
					.CornerRadius(6.f)
					.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Delete"))
					.Visibility(RouteTake ? EVisibility::Collapsed : EVisibility::Visible)
					.OnClicked(this, &SOutlinerTakeRow::DeleteTake)
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STheatreIconButton) // Add Section button
					.Visibility(Take && (GenAnimTake || !Take->AllowsManualSections()) ? EVisibility::Collapsed : EVisibility::Visible)
					.bFlat(true)
					.Width(24.f)
					.Height(24.f)
					.IconSize(16.f)
					.CornerRadius(6.f)
					.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
					.OnClicked(this, &SOutlinerTakeRow::AddSection)
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STheatreIconButton) // Active take button (icon is state-driven)
					.bFlat(true)
					.Width(24.f)
					.Height(24.f)
					.IconSize(16.f)
					.CornerRadius(6.f)
					.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					.Icon(this, &SOutlinerTakeRow::GetActiveIcon)
					.OnClicked(this, &SOutlinerTakeRow::ActivateTake)
				]
			]
		]
	];

	TakeRow = SNew(STakeRow, SharedThis(this))
		.Visibility_Lambda([this]()
		{
			return GetVisibility();
		});

	TrackArea->AddLane(TakeRow);

	if (GenAnimTake)
	{
		// doc 55 PF2/5.3: ONE STimelineGenAnimSection -- not the generic STimelineSection path below,
		// which cannot paint state hatching or a live BAKING progress fill.
		TakeRow->AddSection(SNew(STimelineGenAnimSection, GenAnimTake));
	}
	else if (RouteTake)
	{
		// ONE STimelineRouteSection - recorded range, or the dashed shot-long placeholder for a take never recorded.
		TakeRow->AddSection(SNew(STimelineRouteSection, RouteTake));
	}
	else
	{
		// Add sections if they already exist
		Take->ForEachSection(
			[this, Take](const FTheatreSectionBase& Section)
			{
				TakeRow->AddSection(SNew(STimelineSection, FStructView(Section.StaticStruct(), (uint8*)&Section))
					.Icon(Take->GetIcon())
					.IconColor(Take->GetIconColor()));
			});
	}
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
	// doc 55 5.3: a GenAnim take NEVER reaches UTheatreShots::RemoveTake (D16(14)/OD1 -- that path
	// serialises into the shot .uasset and force-saves it). Routed through Edit::DeleteTake with a
	// confirm dialog instead, verbatim per doc 55's own table cell.
	if (UTheatreGenAnimTake* GenAnimTake = Cast<UTheatreGenAnimTake>(WeakTake.Get()))
	{
		UTheatreShots* ParentShot = GenAnimTake->GetParentShot();
		if (!ParentShot)
		{
			return FReply::Handled();
		}

		const FString TakeLabel = GenAnimTake->GetDisplayName().IsEmpty() ? GenAnimTake->GetSlotName() : GenAnimTake->GetDisplayName();
		const FText Message = FText::Format(
			NSLOCTEXT("STakeRow", "DeleteGenAnimTakeConfirm",
				"Delete GenAnimTake '{0}'? Its marks are deleted; bake caches stay on disk; if it is the active take its animation is unloaded and the layout is saved. This cannot be undone."),
			FText::FromString(TakeLabel));
		if (FMessageDialog::Open(EAppMsgType::YesNo, Message) != EAppReturnType::Yes)
		{
			return FReply::Handled();
		}

		const FString TakePath = GenAnimTake->GetTakePath();
		FSimpleDelegate OnDeletedCopy = OnTakeDeleted;
		TheatreGenAnim::Edit::DeleteTake(ParentShot, TakePath,
			FOnTheatreGenAnimEditDone::CreateLambda([OnDeletedCopy, TakePath](const FTheatreGenAnimEditResult& Result)
			{
				// OnTakeDeleted only fires on success (doc 55 5.3): a refused delete must not make the
				// row's owning list think the take is gone when USD still has it.
				if (Result.bOk)
				{
					OnDeletedCopy.ExecuteIfBound();
				}
				else
				{
					UE_LOG(LogTheatreTakeRow, Error, TEXT("DeleteTake: %s: %s"), *TakePath, *Result.Error);
				}
			}));
		return FReply::Handled();
	}

	// A Route take is Blocking-owned (the button is collapsed): never UTheatreShots::RemoveTake on a projection.
	if (Cast<UTheatreRouteTake>(WeakTake.Get()))
	{
		return FReply::Handled();
	}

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
	// doc 55 5.3: a GenAnim take NEVER reaches UTheatreShots::ActivateTakeForPrim (D16(14)/OD1 -- that
	// path is a warning no-op on a GenAnimTake anyway and force-saves the shot). Routed through the
	// dedicated TheatreGenAnim::ActivateTake instead; clicking an already-active take is a no-op.
	if (UTheatreGenAnimTake* GenAnimTake = Cast<UTheatreGenAnimTake>(WeakTake.Get()))
	{
		if (GenAnimTake->IsTakeActive())
		{
			return FReply::Handled();
		}
		if (UTheatreShots* ParentShot = GenAnimTake->GetParentShot())
		{
			FString Error;
			if (!TheatreGenAnim::ActivateTake(ParentShot, GenAnimTake->GetTakePath(), Error))
			{
				UE_LOG(LogTheatreTakeRow, Error, TEXT("ActivateTake: %s"), *Error);
			}
		}
		return FReply::Handled();
	}

	// A Route take, as a GenAnim one: its own activation (TheatreRoute::ActivateTake - refuses while a bake runs, needs a recorded
	// FRESH / SOLVER_DRIFT take), never UTheatreShots::ActivateTakeForPrim. Clicking the active take is a no-op.
	if (UTheatreRouteTake* RouteTake = Cast<UTheatreRouteTake>(WeakTake.Get()))
	{
		if (RouteTake->IsTakeActive())
		{
			return FReply::Handled();
		}
		if (UTheatreShots* ParentShot = RouteTake->GetParentShot())
		{
			FString Error;
			if (!TheatreRoute::ActivateTake(ParentShot, RouteTake->GetTakePath(), Error))
			{
				UE_LOG(LogTheatreTakeRow, Error, TEXT("ActivateTake: %s"), *Error);
			}
		}
		return FReply::Handled();
	}

	if (WeakTake->IsValidLowLevel() && WeakTake->GetParentShot())
	{
		WeakTake->GetParentShot()->ActivateTakeForPrim(WeakTake.Get(), WeakTake->GetParentPrimPath());
	}
	return FReply::Handled();
}

FReply SOutlinerTakeRow::AddSection() const
{
	// doc 55 5.3: GenAnim -> return Handled, nothing (the button is collapsed anyway; this guard
	// covers any other path that could still reach GetSectionMutable(AddSection()) == GetSectionMutable(INDEX_NONE)).
	if (Cast<UTheatreGenAnimTake>(WeakTake.Get()) || Cast<UTheatreRouteTake>(WeakTake.Get()))
	{
		return FReply::Handled();
	}

	if (WeakTake.IsValid())
	{
		// A take can refuse the add (a waypoint take while inactive); there is then no section to show.
		const int32 SectionIndex = WeakTake->AddSection();
		if (SectionIndex == INDEX_NONE)
		{
			return FReply::Handled();
		}

		TakeRow->AddSection(SNew(STimelineSection, WeakTake->GetSectionMutable(SectionIndex))
			.Icon(WeakTake->GetIcon())
			.IconColor(WeakTake->GetIconColor()));
	}

	return FReply::Handled();
}

SOutlinerShotsRow::~SOutlinerShotsRow()
{
	if (UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		TSS->OnSceneDraftChanged.Remove(SceneDraftChangedHandle);
	}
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
		SceneDraftChangedHandle = TSS->OnSceneDraftChanged.AddSP(this, &SOutlinerShotsRow::RefreshRow);
	}

	// A NULL SCENE IS A SUPPORTED STATE HERE, AND IT WAS NOT.
	//
	// LoadScene() above legitimately fails - launch without the MVL context and it bails at
	// TheatreTimeline.cpp:434 with "Context hasn't been set properly. Please launch via mvlShell."
	// WeakScene is then null, and the dereference below took the ENTIRE EDITOR down with an access
	// violation reading 0x48, ~30s into startup, from inside a widget constructor. Observed
	// 2026-09-22. A timeline panel that cannot name its scene should render saying so; it must not
	// be able to kill the process that owns it.
	const FText SceneLabel = WeakScene.IsValid()
		? FText::FromString(WeakScene->GetSceneName().ToString())
		: NSLOCTEXT("Theatre", "NoSceneLoaded", "(no scene loaded)");

	ChildSlot
	[
		SNew(SBox)
		.Padding(FMargin(20.f, 0.f, 0.f, 0.f))
		[
			SNew(STheatreOutlineRow)
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Scene"))
			.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
			.Label(SceneLabel)
			.Subline_Lambda([this]()
			{
				// The scene as drafted: what the row shows right now.
				int32 ShotCount = 0;
				int32 FrameCount = 0;
				if (WeakScene.IsValid())
				{
					for (const UTheatreShots* Shot : WeakScene->GetShots())
					{
						if (Shot)
						{
							++ShotCount;
							FrameCount += Shot->GetFrameCount();
						}
					}
				}
				return FText::Format(NSLOCTEXT("TheatreTimeline", "SceneRowSubline", "{0} {0}|plural(one=shot,other=shots) \u00B7 {1} {1}|plural(one=frame,other=frames)"),
					ShotCount, FrameCount);
			})
			.MinHeight(FTheatreAppStyle::Get().GetFloat("Theatre.Timeline.SceneShotRowHeight"))
			.Trailing()
			[
				SNew(STheatreIconButton) // Add Shots Button
				.bFlat(true)
				.Width(24.f)
				.Height(24.f)
				.IconSize(16.f)
				.CornerRadius(6.f)
				.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
				.ToolTip(STheatreDetailTooltip::MakeText(NSLOCTEXT("TheatreTimeline", "AddShotToolTip", "Add a shot to the end of the sequence.")))
				.OnClicked(this, &SOutlinerShotsRow::AddShot)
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
	TakeRow->SetInsertionMarker({});
	DrawnShots.Reset();
	
	// Same guard, same reason - RefreshRow runs from Construct and again on every scene change,
	// so it reaches a null WeakScene by exactly the route Construct does.
	if (!WeakScene.IsValid())
	{
		return;
	}

	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		// The scene layout the playlist uses; a block covers its shot's frames up to the end of the last one, so
		// neighbouring blocks touch.
		TSS->RecomputeShotStartFrame();
		TArray<TObjectPtr<UTheatreShots>> Shots = WeakScene->GetShots();
		for (int32 ShotIndex = 0; ShotIndex < Shots.Num(); ++ShotIndex)
		{
			TObjectPtr<UTheatreShots> Shot = Shots[ShotIndex];
			const int32 StartFr = Shot->StartFrame.Value;
			const int32 EndFr = StartFr + Shot->GetFrameCount();
			TakeRow->AddSection(SNew(STimelineShotSection, Shot)
				.Start(StartFr)
				.End(EndFr)
				.bCanMoveEarlier(ShotIndex > 0)
				.bCanMoveLater(ShotIndex < Shots.Num() - 1)
				.OnDragged(this, &SOutlinerShotsRow::OnShotDragged)
				.OnDragCancelled(this, &SOutlinerShotsRow::OnShotDragCancelled)
				.OnMoveRequested(this, &SOutlinerShotsRow::OnShotMoveRequested)
				.OnDeleteRequested(this, &SOutlinerShotsRow::OnShotDeleteRequested)
				.OnDuplicateRequested(this, &SOutlinerShotsRow::OnShotDuplicateRequested)
				.OnRenameRequested(this, &SOutlinerShotsRow::OnShotRenameRequested)
				.OnSplitRequested(this, &SOutlinerShotsRow::OnShotSplitRequested)
				.OnResized(this, &SOutlinerShotsRow::OnShotResized));
			DrawnShots.Add({Shot, StartFr, EndFr});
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

	// An added shot redraws the row through OnSceneDraftChanged.
	return FReply::Handled();
}

void SOutlinerShotsRow::OnShotDragged(UTheatreShots* Shot, FFrameNumber CentreFrame, bool bDropped)
{
	FFrameNumber MarkerFrame;
	const int32 DropIndex = GetDropIndex(Shot, CentreFrame, MarkerFrame);
	if (!bDropped)
	{
		TakeRow->SetInsertionMarker(MarkerFrame);
		return;
	}

	TakeRow->SetInsertionMarker({});
	MoveShotTo(Shot, DropIndex);
}

void SOutlinerShotsRow::OnShotDragCancelled(UTheatreShots* Shot)
{
	TakeRow->SetInsertionMarker({});
}

void SOutlinerShotsRow::OnShotMoveRequested(UTheatreShots* Shot, int32 Delta)
{
	if (!WeakScene.IsValid() || !Shot)
	{
		return;
	}
	const int32 Index = WeakScene->GetShots().IndexOfByKey(Shot);
	if (Index != INDEX_NONE)
	{
		MoveShotTo(Shot, Index + Delta);
	}
}

int32 SOutlinerShotsRow::GetDropIndex(const UTheatreShots* Shot, FFrameNumber CentreFrame, FFrameNumber& OutMarkerFrame) const
{
	//Every other shot whose middle the dragged centre has passed ends up before it
	int32 DropIndex = 0;
	bool bAnyOther = false;
	for (const FDrawnShot& Other : DrawnShots)
	{
		if (Other.Shot.Get() == Shot)
		{
			continue;
		}
		if (!bAnyOther)
		{
			OutMarkerFrame = Other.Start;
			bAnyOther = true;
		}
		if (CentreFrame > Other.Start + (Other.End - Other.Start) / 2)
		{
			++DropIndex;
			OutMarkerFrame = Other.End;
		}
	}
	return DropIndex;
}

void SOutlinerShotsRow::MoveShotTo(UTheatreShots* Shot, int32 NewIndex)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !WeakScene.IsValid() || !Shot)
	{
		return;
	}
	if (WeakScene->GetShots().IndexOfByKey(Shot) == NewIndex)
	{
		RefreshRow();
		return;
	}

	FText Error;
	if (!TSS->DraftMoveShot(Shot, NewIndex, &Error))
	{
		UE_LOG(LogTheatreTakeRow, Error, TEXT("Move %s failed: %s"), *Shot->ShotName.ToString(), *Error.ToString());
		ShowFailureToast(FText::Format(NSLOCTEXT("TheatreTimeline", "MoveShotFailed", "Couldn't move {0}: {1}"),
			FText::FromName(Shot->ShotName), Error));
	}

	RefreshRow();
}

void SOutlinerShotsRow::OnShotDeleteRequested(UTheatreShots* Shot)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !Shot)
	{
		return;
	}

	const FText ShotLabel = FText::FromName(Shot->ShotName);
	const bool bConfirmed = STheatreConfirmDialog::Ask(
		NSLOCTEXT("TheatreTimeline", "DeleteShotWindowTitle", "Delete Shot"),
		FText::Format(NSLOCTEXT("TheatreTimeline", "DeleteShotConfirmTitle", "Delete shot {0}?"), ShotLabel),
		NSLOCTEXT("TheatreTimeline", "DeleteShotConfirmMessage", "It leaves the sequence now and the gap closes. Its USD files stay on disk as they are. When you apply your scene edits its Unreal asset is deleted, and its takes and sections with it. Until then, Discard brings it back."),
		NSLOCTEXT("TheatreTimeline", "DeleteShotConfirmButton", "Delete"),
		/*bDestructive*/ true);
	if (!bConfirmed)
	{
		return;
	}

	FText Error;
	if (!TSS->DraftDeleteShot(Shot, &Error))
	{
		UE_LOG(LogTheatreTakeRow, Error, TEXT("Delete %s: %s"), *ShotLabel.ToString(), *Error.ToString());
		ShowFailureToast(FText::Format(NSLOCTEXT("TheatreTimeline", "DeleteShotFailed", "Delete {0}: {1}"), ShotLabel, Error));
	}

	RefreshRow();
}

void SOutlinerShotsRow::OnShotDuplicateRequested(UTheatreShots* Shot)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !Shot)
	{
		return;
	}

	FText Error;
	if (!TSS->DraftDuplicateShot(Shot, &Error))
	{
		UE_LOG(LogTheatreTakeRow, Error, TEXT("Duplicate %s: %s"), *Shot->ShotName.ToString(), *Error.ToString());
		ShowFailureToast(FText::Format(NSLOCTEXT("TheatreTimeline", "DuplicateShotFailed", "Couldn't duplicate {0}: {1}"),
			FText::FromName(Shot->ShotName), Error));
	}

	RefreshRow();
}

void SOutlinerShotsRow::OnShotRenameRequested(UTheatreShots* Shot)
{
	if (!Shot)
	{
		return;
	}

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(NSLOCTEXT("TheatreTimeline", "RenameShotWindowTitle", "Rename Shot"))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		.IsTopmostWindow(true);
	Window->SetContent(SNew(SRenameShotDialog, Shot).ParentWindow(Window));
	// A rename redraws the row through OnSceneDraftChanged.
	FSlateApplication::Get().AddModalWindow(Window, nullptr, false);
}

void SOutlinerShotsRow::OnShotSplitRequested(UTheatreShots* Shot)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !Shot)
	{
		return;
	}

	// The playhead is a scene frame; the cut is the same frame in the shot's own frames.
	const FFrameNumber CutFrame = Shot->ShotStartFrame + (TSS->GetCurrentFrame() - Shot->StartFrame);
	FText Error;
	if (!TSS->DraftSplitShot(Shot, CutFrame, &Error))
	{
		UE_LOG(LogTheatreTakeRow, Error, TEXT("Split %s at %d: %s"), *Shot->ShotName.ToString(), CutFrame.Value, *Error.ToString());
		ShowFailureToast(FText::Format(NSLOCTEXT("TheatreTimeline", "SplitShotFailed", "Couldn't split {0}: {1}"),
			FText::FromName(Shot->ShotName), Error));
	}

	RefreshRow();
}

void SOutlinerShotsRow::OnShotResized(UTheatreShots* Shot, int32 NewFrameCount)
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!TSS || !Shot)
	{
		return;
	}

	FText Error;
	if (!TSS->DraftResizeShot(Shot, NewFrameCount, &Error))
	{
		UE_LOG(LogTheatreTakeRow, Error, TEXT("Resize %s to %d frames: %s"), *Shot->ShotName.ToString(), NewFrameCount, *Error.ToString());
		ShowFailureToast(FText::Format(NSLOCTEXT("TheatreTimeline", "ResizeShotFailed", "Couldn't resize {0}: {1}"),
			FText::FromName(Shot->ShotName), Error));
	}

	RefreshRow();
}

void SOutlinerShotsRow::ShowFailureToast(const FText& Message) const
{
	FNotificationInfo Info(Message);
	Info.ExpireDuration = 8.f;
	Info.bUseSuccessFailIcons = true;
	if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
	{
		Item->SetCompletionState(SNotificationItem::CS_Fail);
	}
}
