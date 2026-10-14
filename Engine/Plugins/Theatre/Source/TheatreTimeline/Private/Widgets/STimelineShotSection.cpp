// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#include "Widgets/STimelineShotSection.h"

#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCanvas.h"
#include "Widgets/SShotExtendNotice.h"
#include "Widgets/SOverlay.h"
#include "Widgets/STheatreMenuCard.h"
#include "Widgets/STimeSlider.h"
#include "Widgets/Text/STextBlock.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "TheatreShotSection"

namespace
{
	/** Gap between the shot bar's leading icon and its label. */
	constexpr float ShotIconSpacing = 6.f;
	constexpr float ShotIconSize = 16.f;

	/** Wide enough for the longest shot menu label beside its icon. */
	constexpr float ShotMenuWidth = 150.f;

	/** Width of the grab zone at the end of a shot block; a narrow block keeps the rest for moving. */
	constexpr float ShotEdgeGrabWidth = 6.f;
}

void STimelineShotSection::Construct(FArguments Args, UTheatreShots* Shot)
{
	WeakShot = Shot;
	StartFrame = Args._Start;
	EndFrame = Args._End;
	bCanMoveEarlier = Args._bCanMoveEarlier;
	bCanMoveLater = Args._bCanMoveLater;
	OnDragged = Args._OnDragged;
	OnDragCancelled = Args._OnDragCancelled;
	OnMoveRequested = Args._OnMoveRequested;
	OnDeleteRequested = Args._OnDeleteRequested;
	OnDuplicateRequested = Args._OnDuplicateRequested;
	OnResized = Args._OnResized;

	// A short shot is narrower than its own label, so the bar clips its content rather than
	// bleeding text over its neighbours.
	Clipping = EWidgetClipping::ClipToBounds;

	const float HorizontalPadding = FTheatreAppStyle::Get().GetFloat("Theatre.Timeline.SectionHorizontalPadding");

	ChildSlot
	[
		SNew(SOverlay)
		+SOverlay::Slot()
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
		]
		// Zero-size anchor parked where the right-click landed, so the context menu opens at the cursor.
		+SOverlay::Slot()
		[
			SNew(SCanvas)
			.Visibility(EVisibility::SelfHitTestInvisible)
			+SCanvas::Slot()
			.Position_Lambda([this]() { return ContextMenuPosition; })
			.Size(FVector2D::ZeroVector)
			[
				SAssignNew(ContextMenuAnchor, SMenuAnchor)
				.Placement(MenuPlacement_BelowAnchor)
				// No engine menu background around the rounded card, and no OS popup window painting behind it.
				.ShowMenuBackground(false)
				.Method(EPopupMethod::UseCurrentWindow)
				.OnGetMenuContent(this, &STimelineShotSection::MakeContextMenu)
				[
					SNew(SBox)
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
	//The open menu is hosted as a child of this block (UseCurrentWindow), so a click on a menu row tunnels through
	//here first; capturing it for a drag would swallow the click before the row sees it
	if (ContextMenuAnchor.IsValid() && ContextMenuAnchor->IsOpen())
	{
		return FReply::Unhandled();
	}

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();

	//Select shot
	if ( InMouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ) && TSS )
	{
		TSS->SetSelectedShot(WeakShot.Get());

		//Where a drag would be measured from, and whether it resizes or moves
		DragOffset = 0;
		ResizeOffset = 0;
		bResizePress = IsOverEndEdge(InMyGeometry, InMouseEvent.GetScreenSpacePosition());
		DragAnchorFrame = FrameUnderCursor(InMouseEvent.GetScreenSpacePosition()).Get(GetStartFrame());
	}

	return STrackAreaWidget::OnPreviewMouseButtonDown(InMyGeometry, InMouseEvent);
}

FReply STimelineShotSection::OnMouseMove(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (!HasMouseCapture() || !InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		bHoveringEndEdge = !HasMouseCapture() && IsOverEndEdge(InMyGeometry, InMouseEvent.GetScreenSpacePosition());
		return STrackAreaWidget::OnMouseMove(InMyGeometry, InMouseEvent);
	}
	bHoveringEndEdge = false;

	//A drag only starts past the trigger distance, so a click still just selects and a double-click still opens
	DistanceDragged += FMath::Abs(InMouseEvent.GetCursorDelta().X);
	if (!bIsDraggingMouse && DistanceDragged > FSlateApplication::Get().GetDragTriggerDistance())
	{
		bIsDraggingMouse = true;
	}

	if (bIsDraggingMouse && bResizePress)
	{
		if (const TOptional<FFrameNumber> CursorFrame = FrameUnderCursor(InMouseEvent.GetScreenSpacePosition()))
		{
			//A shot keeps at least two frames: the playlist needs its end after its start
			const int32 MaxShrink = (EndFrame - StartFrame).Value - 2;
			ResizeOffset = FMath::Max((CursorFrame.GetValue() - DragAnchorFrame).Value, -MaxShrink);
		}
		UpdateExtendNotice();

		//The viewport follows the dragged end like a scrub; the playhead stays where it is. Frames past the old end
		//aren't in the playlist until the resize is applied, so the preview holds on the shot's current last frame,
		//covered by the extend notice
		UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		const FFrameNumber Frame = FMath::Min(GetEndFrame(), EndFrame) - 1;
		if (TSS && (!PreviewedFrame.IsSet() || PreviewedFrame.GetValue() != Frame))
		{
			PreviewedFrame = Frame;
			TSS->PreviewFrame(Frame);
		}
	}
	else if (bIsDraggingMouse)
	{
		if (const TOptional<FFrameNumber> CursorFrame = FrameUnderCursor(InMouseEvent.GetScreenSpacePosition()))
		{
			DragOffset = CursorFrame.GetValue() - DragAnchorFrame;
		}
		OnDragged.ExecuteIfBound(WeakShot.Get(), GetCentreFrame(), false);
	}
	return FReply::Handled();
}

FReply STimelineShotSection::OnMouseButtonUp(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && bIsDraggingMouse && bResizePress)
	{
		const int32 NewFrameCount = GetResizedFrameCount();
		const bool bChanged = ResizeOffset != 0;
		EndDrag(false);
		const FReply Reply = STrackAreaWidget::OnMouseButtonUp(InMyGeometry, InMouseEvent);

		//Last: a resize rebuilds the row's sections, this one included
		if (bChanged)
		{
			OnResized.ExecuteIfBound(WeakShot.Get(), NewFrameCount);
		}
		return Reply;
	}

	if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && bIsDraggingMouse)
	{
		const FFrameNumber DropFrame = GetCentreFrame();
		EndDrag(false);
		const FReply Reply = STrackAreaWidget::OnMouseButtonUp(InMyGeometry, InMouseEvent);

		//Last: a drop may move the shot, and the row then rebuilds its sections, this one included
		OnDragged.ExecuteIfBound(WeakShot.Get(), DropFrame, true);
		return Reply;
	}

	return STrackAreaWidget::OnMouseButtonUp(InMyGeometry, InMouseEvent);
}

void STimelineShotSection::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	if (bIsDraggingMouse)
	{
		EndDrag(true);
	}
	STrackAreaWidget::OnMouseCaptureLost(CaptureLostEvent);
}

void STimelineShotSection::EndDrag(bool bCancelled)
{
	bIsDraggingMouse = false;
	DragOffset = 0;
	bResizePress = false;
	ResizeOffset = 0;
	RemoveExtendNotice();
	if (PreviewedFrame.IsSet())
	{
		PreviewedFrame.Reset();
		if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
		{
			TSS->ClearFramePreview();
		}
	}
	if (bCancelled)
	{
		OnDragCancelled.ExecuteIfBound(WeakShot.Get());
	}
}

STimelineShotSection::~STimelineShotSection()
{
	RemoveExtendNotice();
}

void STimelineShotSection::UpdateExtendNotice()
{
	const bool bExtending = ResizeOffset > 0;
	if (!ExtendNotice.IsValid())
	{
		ITheatreViewportService* Viewport = bExtending ? GetTheatreViewportService() : nullptr;
		if (!Viewport)
		{
			return;
		}
		ExtendNotice = SNew(SShotExtendNotice)
			.ShotName(FText::FromName(WeakShot.IsValid() ? WeakShot->ShotName : NAME_None))
			.AddedFrames_Lambda([this]() { return ResizeOffset.Value; });
		Viewport->AddViewportOverlay(ExtendNotice.ToSharedRef());
	}
	ExtendNotice->SetShown(bExtending);
}

void STimelineShotSection::RemoveExtendNotice()
{
	if (!ExtendNotice.IsValid())
	{
		return;
	}
	if (ITheatreViewportService* Viewport = GetTheatreViewportService())
	{
		Viewport->RemoveViewportOverlay(ExtendNotice.ToSharedRef());
	}
	ExtendNotice.Reset();
}

void STimelineShotSection::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	bHoveringEndEdge = false;
	STrackAreaWidget::OnMouseLeave(MouseEvent);
}

FCursorReply STimelineShotSection::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	const bool bResizing = HasMouseCapture() && bResizePress;
	const bool bOverEdge = !HasMouseCapture() && IsOverEndEdge(MyGeometry, CursorEvent.GetScreenSpacePosition());
	if (bResizing || bOverEdge)
	{
		return FCursorReply::Cursor(EMouseCursor::ResizeLeftRight);
	}
	return STrackAreaWidget::OnCursorQuery(MyGeometry, CursorEvent);
}

bool STimelineShotSection::ShowsHalo() const
{
	return HasMouseCapture() ? bResizePress : bHoveringEndEdge;
}

TOptional<TRange<FFrameNumber>> STimelineShotSection::GetGhostRange() const
{
	if (bIsDraggingMouse && bResizePress)
	{
		return TRange<FFrameNumber>(StartFrame, EndFrame);
	}
	return {};
}

bool STimelineShotSection::IsOverEndEdge(const FGeometry& MyGeometry, const FVector2D& ScreenPosition) const
{
	const float Width = MyGeometry.GetLocalSize().X;
	const float GrabWidth = FMath::Min(ShotEdgeGrabWidth, Width / 3.f);
	const FVector2D Local = MyGeometry.AbsoluteToLocal(ScreenPosition);
	return Local.X >= Width - GrabWidth && Local.X <= Width && Local.Y >= 0.f && Local.Y <= MyGeometry.GetLocalSize().Y;
}

int32 STimelineShotSection::GetResizedFrameCount() const
{
	return (EndFrame - StartFrame).Value + ResizeOffset.Value;
}

TOptional<FFrameNumber> STimelineShotSection::FrameUnderCursor(const FVector2D& ScreenPosition) const
{
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const TSharedPtr<SWidget> Row = GetParentWidget();
	if (!TSS || !Row.IsValid())
	{
		return {};
	}

	//Measured in the row, not in this block: the block itself moves under the cursor while dragged
	const FGeometry& RowGeometry = Row->GetCachedGeometry();
	const STimeSlider::FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), RowGeometry.GetLocalSize());
	return RangeToScreen.LocalXToInput(RowGeometry.AbsoluteToLocal(ScreenPosition).X);
}

FFrameNumber STimelineShotSection::GetCentreFrame() const
{
	return GetStartFrame() + (GetEndFrame() - GetStartFrame()) / 2;
}

bool STimelineShotSection::OpenContextMenu(const FVector2D& ScreenPosition)
{
	if (!WeakShot.IsValid() || !ContextMenuAnchor.IsValid())
	{
		return false;
	}

	//The menu acts on this shot, so show it as the selected one
	if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
	{
		TSS->SetSelectedShot(WeakShot.Get());
	}

	ContextMenuPosition = GetCachedGeometry().AbsoluteToLocal(ScreenPosition);
	ContextMenuAnchor->SetIsOpen(true);
	return true;
}

TSharedRef<SWidget> STimelineShotSection::MakeContextMenu()
{
	TArray<FTheatreMenuEntry> Entries;

	FTheatreMenuEntry& MoveEarlier = Entries.AddDefaulted_GetRef();
	MoveEarlier.Icon = "Theatre.Icons.Back";
	MoveEarlier.Label = LOCTEXT("MoveShotEarlier", "Move Earlier");
	MoveEarlier.ToolTip = LOCTEXT("MoveShotEarlierToolTip", "Swap this shot with the one before it.");
	MoveEarlier.bEnabled = bCanMoveEarlier;
	MoveEarlier.OnClicked = FSimpleDelegate::CreateLambda([this]()
	{
		OnMoveRequested.ExecuteIfBound(WeakShot.Get(), -1);
	});

	FTheatreMenuEntry& MoveLater = Entries.AddDefaulted_GetRef();
	MoveLater.Icon = "Theatre.Icons.Forward";
	MoveLater.Label = LOCTEXT("MoveShotLater", "Move Later");
	MoveLater.ToolTip = LOCTEXT("MoveShotLaterToolTip", "Swap this shot with the one after it.");
	MoveLater.bEnabled = bCanMoveLater;
	MoveLater.OnClicked = FSimpleDelegate::CreateLambda([this]()
	{
		OnMoveRequested.ExecuteIfBound(WeakShot.Get(), 1);
	});

	FTheatreMenuEntry& Duplicate = Entries.AddDefaulted_GetRef();
	Duplicate.Icon = "Theatre.Icons.Copy";
	Duplicate.Label = LOCTEXT("DuplicateShot", "Duplicate Shot");
	Duplicate.ToolTip = LOCTEXT("DuplicateShotToolTip", "Copy this shot, with everything in its folder, to a new shot right after it.");
	Duplicate.OnClicked = FSimpleDelegate::CreateLambda([this]()
	{
		OnDuplicateRequested.ExecuteIfBound(WeakShot.Get());
	});

	FTheatreMenuEntry& Delete = Entries.AddDefaulted_GetRef();
	Delete.Icon = "Theatre.Icons.Delete";
	Delete.Label = LOCTEXT("DeleteShot", "Delete Shot");
	Delete.ToolTip = LOCTEXT("DeleteShotToolTip", "Remove this shot from the sequence and delete its files and asset.");
	Delete.OnClicked = FSimpleDelegate::CreateLambda([this]()
	{
		OnDeleteRequested.ExecuteIfBound(WeakShot.Get());
	});

	return SNew(STheatreMenuCard)
		.Width(ShotMenuWidth)
		.Entries(Entries)
		.OnEntryClicked_Lambda([this]()
		{
			if (ContextMenuAnchor.IsValid())
			{
				ContextMenuAnchor->SetIsOpen(false);
			}
		});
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

#undef LOCTEXT_NAMESPACE
