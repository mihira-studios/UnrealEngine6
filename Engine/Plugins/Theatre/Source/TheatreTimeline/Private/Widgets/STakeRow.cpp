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
#include "Editor.h"

#include "Framework/Application/SlateApplication.h"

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
			.Label(SceneLabel)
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
	
	// Same guard, same reason - RefreshRow runs from Construct and again on every scene change,
	// so it reaches a null WeakScene by exactly the route Construct does.
	if (!WeakScene.IsValid())
	{
		return;
	}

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
