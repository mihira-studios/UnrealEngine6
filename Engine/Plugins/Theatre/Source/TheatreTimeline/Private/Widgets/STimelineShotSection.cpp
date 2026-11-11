// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 28/01/2026

#include "Widgets/STimelineShotSection.h"

#include "FTheatreAppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCanvas.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/STheatreDetailTooltip.h"
#include "Widgets/STheatreMenuCard.h"
#include "Widgets/STimeSlider.h"
#include "Widgets/Text/STextBlock.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/Paths.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "TheatreShotSection"

/** The shot menu's Split at Playhead entry. The split path itself (DraftSplitShot and the Apply step) is unchanged;
 *  only the entry is withheld until the feature is exposed. */
#define THEATRE_SHOT_SPLIT_UI 0

namespace
{
	/** Wide enough for the longest shot menu label beside its icon. */
	constexpr float ShotMenuWidth = 150.f;

	/** Width of the grab zone at the end of a shot block; a narrow block keeps the rest for moving. */
	constexpr float ShotEdgeGrabWidth = 6.f;

	/** Gap before each unapplied-edit pill on a shot bar. */
	constexpr float ShotBadgeSpacing = 4.f;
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
	OnRenameRequested = Args._OnRenameRequested;
	OnSplitRequested = Args._OnSplitRequested;
	OnResized = Args._OnResized;

	// A short shot is narrower than its own label, so the bar clips its content rather than
	// bleeding text over its neighbours.
	Clipping = EWidgetClipping::ClipToBounds;

	ShotToolTip = MakeShotToolTip();
	SetToolTip(TAttribute<TSharedPtr<IToolTip>>::CreateSP(this, &STimelineShotSection::GetShotToolTip));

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
				[
					SNew(STextBlock)
					.Text(FText::FromString(Shot ? Shot->ShotName.ToString() : TEXT("Invalid Shot")))
					//Same face as the outliner row label this bar sits beside
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				]
				+SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					MakeDraftBadges()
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

	//Open shot view with this shot; refused while the scene has unapplied edits
	FText Reason;
	if (InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton) && TSS && !TSS->CanLeaveCurrentShot(&Reason))
	{
		FNotificationInfo Info(Reason);
		Info.ExpireDuration = 5.f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}
	else if ( InMouseEvent.IsMouseButtonDown( EKeys::LeftMouseButton ) && TSS )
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

		//The viewport follows the dragged end like a scrub; the playhead stays where it is. The timeline lays the shot
		//out at the dragged length, so frames past its saved ones hold on its last real frame under the scene notice
		UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		if (TSS)
		{
			TSS->SetResizePreviewLength(WeakShot.Get(), GetResizedFrameCount());
		}
		const FFrameNumber Frame = GetEndFrame() - 1;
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
	if (PreviewedFrame.IsSet())
	{
		PreviewedFrame.Reset();
		if (UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>())
		{
			TSS->SetResizePreviewLength(WeakShot.Get(), {});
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
	// Destroyed mid-drag (the row rebuilt): the timeline must not keep previewing this shot's dragged length.
	if (PreviewedFrame.IsSet())
	{
		if (UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
		{
			TSS->SetResizePreviewLength(WeakShot.Get(), {});
			TSS->ClearFramePreview();
		}
	}
}

TSharedRef<SWidget> STimelineShotSection::MakeDraftBadges() const
{
	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const UTheatreShots* Shot = WeakShot.Get();
	if (!TSS || !Shot || !TSS->HasSceneDraft())
	{
		return SNullWidget::NullWidget;
	}

	TArray<FText> Labels;
	if (TSS->IsDraftNewShot(Shot))
	{
		Labels.Add(LOCTEXT("BadgeNew", "New"));
	}
	else if (TSS->IsDraftCopy(Shot))
	{
		Labels.Add(LOCTEXT("BadgeCopy", "Copy"));
	}
	else if (TSS->IsDraftSplit(Shot))
	{
		Labels.Add(LOCTEXT("BadgeSplit", "Split"));
		if (TSS->IsDraftMoved(Shot))
		{
			Labels.Add(LOCTEXT("BadgeMoved", "Moved"));
		}
	}
	else if (TSS->IsDraftRename(Shot))
	{
		Labels.Add(LOCTEXT("BadgeRenamed", "Renamed"));
	}
	else
	{
		const TOptional<int32> Saved = TSS->GetSavedFrameCount(Shot);
		if (Saved.IsSet() && Saved.GetValue() != Shot->GetFrameCount())
		{
			Labels.Add(LOCTEXT("BadgeResized", "Resized"));
		}
		if (TSS->IsDraftMoved(Shot))
		{
			Labels.Add(LOCTEXT("BadgeMoved", "Moved"));
		}
	}
	if (Labels.Num() == 0)
	{
		return SNullWidget::NullWidget;
	}

	const FLinearColor Accent = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent");
	TSharedRef<SHorizontalBox> Badges = SNew(SHorizontalBox);
	for (const FText& Label : Labels)
	{
		Badges->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(ShotBadgeSpacing, 0.f, 0.f, 0.f)
		[
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.Section.Badge"))
			.BorderBackgroundColor(Accent.CopyWithNewOpacity(0.25f))
			.Padding(FMargin(5.f, 0.f))
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(Accent))
			]
		];
	}
	return Badges;
}

TOptional<TRange<FFrameNumber>> STimelineShotSection::GetPendingRange() const
{
	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const UTheatreShots* Shot = WeakShot.Get();
	if (!TSS || !Shot || (!TSS->HasSceneDraft() && !bResizePress))
	{
		return {};
	}
	const FFrameNumber PlayableEnd = GetStartFrame() + TSS->GetPlayableFrameCount(Shot);
	if (PlayableEnd >= GetEndFrame())
	{
		return {};
	}
	return TRange<FFrameNumber>(PlayableEnd, GetEndFrame());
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

	FTheatreMenuEntry& Rename = Entries.AddDefaulted_GetRef();
	Rename.Icon = "Theatre.Icons.Edit";
	Rename.Label = LOCTEXT("RenameShot", "Rename Shot");
	Rename.ToolTip = LOCTEXT("RenameShotToolTip", "Give this shot a new name: its folder, files and asset are renamed when you apply the scene edits.");
	Rename.OnClicked = FSimpleDelegate::CreateLambda([this]()
	{
		OnRenameRequested.ExecuteIfBound(WeakShot.Get());
	});

#if THEATRE_SHOT_SPLIT_UI
	FTheatreMenuEntry& Split = Entries.AddDefaulted_GetRef();
	Split.Icon = "Theatre.Icons.Filmstrip";
	Split.Label = LOCTEXT("SplitShot", "Split at Playhead");
	{
		const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		const UTheatreShots* Shot = WeakShot.Get();
		FText Reason;
		Split.bEnabled = TSS && Shot && TSS->CanSplitShot(Shot, Shot->ShotStartFrame + (TSS->GetCurrentFrame() - Shot->StartFrame), &Reason);
		Split.ToolTip = Split.bEnabled
			? LOCTEXT("SplitShotToolTip", "Cut this shot in two at the playhead: the frames from the playhead on become a new shot right after it when you apply the scene edits.")
			: Reason;
	}
	Split.OnClicked = FSimpleDelegate::CreateLambda([this]()
	{
		OnSplitRequested.ExecuteIfBound(WeakShot.Get());
	});
#endif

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
	Delete.ToolTip = LOCTEXT("DeleteShotToolTip", "Remove this shot from the sequence. Its USD files stay on disk; its Unreal asset is deleted when you apply the scene edits.");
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

TSharedPtr<IToolTip> STimelineShotSection::MakeShotToolTip() const
{
	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const UTheatreShots* Shot = WeakShot.Get();
	if (!TSS || !Shot)
	{
		return nullptr;
	}

	// Every shot plays its first and last frame: N frames run from its start frame to start + N - 1.
	const int32 Frames = Shot->GetFrameCount();
	const int32 ShotStart = Shot->ShotStartFrame.Value;
	const int32 SceneStart = Shot->StartFrame.Value;
	const FNumberFormattingOptions& Whole = FNumberFormattingOptions::DefaultNoGrouping();
	FNumberFormattingOptions Seconds = FNumberFormattingOptions::DefaultNoGrouping();
	Seconds.SetMaximumFractionalDigits(2);
	auto FrameRange = [&Whole](int32 First, int32 Last)
	{
		return FText::Format(LOCTEXT("ShotToolTipRange", "{0} \u2013 {1}"), FText::AsNumber(First, &Whole), FText::AsNumber(Last, &Whole));
	};

	TArray<FTheatreTooltipRow> Rows;
	Rows.Add({LOCTEXT("ShotToolTipLengthLabel", "Length"),
		FText::Format(LOCTEXT("ShotToolTipLength", "{0} {0}|plural(one=frame,other=frames) ({1} s)"), Frames, FText::AsNumber(Shot->ShotDuration, &Seconds))});
	Rows.Add({LOCTEXT("ShotToolTipShotFramesLabel", "Shot frames"), FrameRange(ShotStart, ShotStart + Frames - 1)});
	Rows.Add({LOCTEXT("ShotToolTipSceneFramesLabel", "Scene frames"), FrameRange(SceneStart, SceneStart + Frames - 1)});
	if (!Shot->GetActiveCamera().IsEmpty())
	{
		Rows.Add({LOCTEXT("ShotToolTipCameraLabel", "Camera"), FText::FromString(FPaths::GetCleanFilename(Shot->GetActiveCamera()))});
	}
	const TOptional<int32> Saved = TSS->GetSavedFrameCount(Shot);
	if (Saved.IsSet() && Saved.GetValue() != Frames)
	{
		Rows.Add({LOCTEXT("ShotToolTipSavedLabel", "Saved length"),
			FText::Format(LOCTEXT("ShotToolTipSaved", "{0} {0}|plural(one=frame,other=frames) until you apply your scene edits"), Saved.GetValue())});
	}

	const TSharedRef<STheatreDetailTooltip> ToolTip = SNew(STheatreDetailTooltip)
		.Heading(FText::FromName(Shot->ShotName))
		.Rows(Rows);
	return ToolTip;
}

int32 STimelineShotSection::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 ContentLayer = STrackAreaWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

	const UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	const TSharedPtr<SWidget> Row = GetParentWidget();
	if (!TSS || !Row.IsValid())
	{
		return ContentLayer;
	}

	const ISlateStyle& Style = FTheatreAppStyle::Get();
	const float HoleWidth = Style.GetFloat("Theatre.Timeline.Reel.HoleWidth");
	const float HoleHeight = Style.GetFloat("Theatre.Timeline.Reel.HoleHeight");
	const float Pitch = Style.GetFloat("Theatre.Timeline.Reel.Pitch");
	const float EdgeInset = Style.GetFloat("Theatre.Timeline.Reel.EdgeInset");
	const FSlateBrush* HoleBrush = Style.GetBrush("Theatre.Timeline.Reel.Hole");
	const FLinearColor HoleColour = Style.GetColor("Theatre.Colours.ReelHole");
	// Holes stay clear of the bar's rounded corners.
	const float CornerRadius = Style.GetBrush("Theatre.Section.Background")->OutlineSettings.CornerRadii.X;

	const FVector2f Size = FVector2f(AllottedGeometry.GetLocalSize());
	if (Pitch <= 0.f || Size.Y < 2.f * (EdgeInset + HoleHeight))
	{
		return ContentLayer;
	}

	// The pitch is anchored to frame 0 in the row, not to this bar, so every shot shows the part of one long strip
	// that lies under it: neighbouring shots continue the same rhythm across a cut.
	const FGeometry& RowGeometry = Row->GetCachedGeometry();
	const STimeSlider::FScrubRangeToScreen RangeToScreen(TSS->GetViewRange(), RowGeometry.GetLocalSize());
	const FVector2D Anchor = RowGeometry.LocalToAbsolute(FVector2D(RangeToScreen.InputToLocalX(0), 0.f));
	const float AnchorX = static_cast<float>(AllottedGeometry.AbsoluteToLocal(Anchor).X);
	const float FirstX = AnchorX + FMath::CeilToFloat((CornerRadius - AnchorX) / Pitch) * Pitch;

	const int32 HoleLayer = ContentLayer + 1;
	for (float X = FirstX; X + HoleWidth <= Size.X - CornerRadius; X += Pitch)
	{
		for (const float Y : {EdgeInset, Size.Y - EdgeInset - HoleHeight})
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements,
				HoleLayer,
				AllottedGeometry.ToPaintGeometry(FVector2f(HoleWidth, HoleHeight), FSlateLayoutTransform(FVector2f(X, Y))),
				HoleBrush,
				ESlateDrawEffect::None,
				HoleColour);
		}
	}
	return HoleLayer;
}

TSharedPtr<IToolTip> STimelineShotSection::GetShotToolTip() const
{
	// Over an open context menu the menu's own entry tooltips apply.
	return ContextMenuAnchor.IsValid() && ContextMenuAnchor->IsOpen() ? nullptr : ShotToolTip;
}

#undef LOCTEXT_NAMESPACE
