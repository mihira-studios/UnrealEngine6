// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraConsoleTimelineBar.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"
#include "Systems/TheatreTimeline.h"
#include "Systems/TheatreTimelineTransportHelpers.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "TimelineObjects/TheatreSection.h"
#include "TimelineObjects/TheatreShots.h"
#include "TimelineObjects/TheatreTakeBase.h"
#include "Widgets/SCameraConsoleTakeClipLane.h"
#include "Widgets/SCameraTimelineScrubLane.h"
#include "Widgets/STheatreHeader.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreOutlineRow.h"
#include "Widgets/STheatreSubHeaderStrip.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraConsoleTimelineBar"

DEFINE_LOG_CATEGORY_STATIC(LogCameraConsoleTakeSheet, Log, All);

void SCameraConsoleTimelineBar::Construct(const FArguments& InArgs)
{
	OnRecordClicked = InArgs._OnRecordClicked;
	OnPlayClicked = InArgs._OnPlayClicked;
	bIsRecording = InArgs._bIsRecording;
	CrumbPrimPath = InArgs._CrumbPrimPath;
	Rows = InArgs._Rows;
	AddTakeClass = InArgs._AddTakeClass;
	bIsCamera = InArgs._bIsCamera;
	bTransportLocked = InArgs._bTransportLocked;
	PrePostRoll = InArgs._PrePostRoll;
	SaveEnabled = InArgs._SaveEnabled;
	StatusText = InArgs._StatusText;
	Progress = InArgs._Progress;
	const EVisibility TakeCrumbVisibility = InArgs._bShowTakeCrumb ? EVisibility::Visible : EVisibility::Collapsed;

	ChildSlot
	[
		SAssignNew(OuterBox, SBox)
		.HAlign(HAlign_Fill)
		[
			SNew(SBorder)
			// Same opaque near-black fill every other Theatre panel uses (STheatreHeader draws it
			// internally for its own row too) -- the real Shot Timeline panel this bar is matching
			// is a solid panel, not a translucent glass pill like the control-stack pills below it.
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
			.Padding(FMargin(0.f, 0.f, 0.f, 6.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STheatreHeader)
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Timeline"))
					.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
					.Title(FText::FromString(TEXT("Timeline")))
					.LeftExtra()
					[
						SNew(SHorizontalBox)
						// Transport cluster -- Rewind + Play/Pause + Stop + Record, matching the
						// reference header exactly, with Record inserted right after Stop (the same
						// action the control stack's old big Record button used to perform, now
						// removed from there).
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(0.f, 0.f, 12.f, 0.f)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.bFlat(true)
								.Width(24.f)
								.Height(24.f)
								.IconSize(13.f)
								.CornerRadius(8.f)
								.IsEnabled_Lambda([this]() { return CanInteractWithTransport(); })
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Rewind"))
								.OnClicked(this, &SCameraConsoleTimelineBar::OnRewindClicked)
							]
							+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.bFlat(true)
								.Width(24.f)
								.Height(24.f)
								.IconSize(13.f)
								.CornerRadius(8.f)
								.IsEnabled_Lambda([this]() { return CanInteractWithTransport(); })
								.Icon_Lambda([this]() { return GetPlayPauseIcon(); })
								.OnClicked(this, &SCameraConsoleTimelineBar::OnPlayPauseClicked)
							]
							+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
							[
								SNew(STheatreIconButton)
								.bFlat(true)
								.Width(24.f)
								.Height(24.f)
								.IconSize(12.f)
								.CornerRadius(8.f)
								.IsEnabled_Lambda([this]() { return CanInteractWithTransport(); })
								.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Stop"))
								.OnClicked(this, &SCameraConsoleTimelineBar::OnStopClicked)
							]
							+ SHorizontalBox::Slot().AutoWidth()
							[
								MakeRecordButton()
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							MakeShotPill()
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(6.f, 0.f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Visibility(TakeCrumbVisibility)
							.Text(FText::FromString(TEXT("/")))
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SBox)
							.Visibility(TakeCrumbVisibility)
							[
								MakeTakeBreadcrumbSegment()
							]
						]
					]
					.RightContent()
					[
						SNew(SHorizontalBox)
						// Doc 92 P3: the owner's status line + progress (Blocking: a Play / Record batch). Collapsed when unset/empty.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 6.f, 0.f)
						[
							SNew(STextBlock)
							.Visibility_Lambda([this]() { return StatusText.Get(FText::GetEmpty()).IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
							.Text_Lambda([this]() { return StatusText.Get(FText::GetEmpty()); })
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
							.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 8.f, 0.f)
						[
							SNew(SBox)
							.WidthOverride(90.f)
							.HeightOverride(6.f)
							.Visibility_Lambda([this]()
							{
								return (!StatusText.Get(FText::GetEmpty()).IsEmpty() && Progress.Get(TOptional<float>()).IsSet()) ? EVisibility::Visible : EVisibility::Collapsed;
							})
							[
								SNew(SProgressBar)
								.Percent_Lambda([this]() { return Progress.Get(TOptional<float>()); })
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 8.f, 0.f)
						[
							MakeTimecodeReadout()
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 8.f, 0.f)
						[
							// Same Save affordance the real STheatreTimeline header's RightContent
							// carries -- persists the whole scene, not just this camera's take.
							SNew(STheatreIconButton)
							.bFlat(true)
							.Width(24.f)
							.Height(24.f)
							.IconSize(14.f)
							.CornerRadius(6.f)
							.IsEnabled_Lambda([this]() { return SaveEnabled.Get(true); })
							.Icon(FAppStyle::GetBrush("Icons.Save"))
							.OnClicked(this, &SCameraConsoleTimelineBar::OnSaveClicked)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							// Local expand/collapse for THIS bar's own ruler/TAKES rows -- a bespoke
							// reactive toggle, NOT STheatreHeader's own built-in Hide (its
							// HideLabel/HideIcon are fixed at construction, so it could never flip to
							// "Show" once clicked -- see MakeHideShowToggle's header comment).
							MakeHideShowToggle()
						]
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.Visibility_Lambda([this]() { return GetExpandedContentVisibility(); })
					.IsEnabled_Lambda([this]() { return CanInteractWithTransport(); })
					[
						MakeTakesSection()
					]
				]
			]
		]
	];
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeShotPill()
{
	// Deliberately NOT STheatreBreadcrumb -- that widget always draws a leading back-chevron +
	// parent label, which the reference header doesn't have; this is just its "current pill" half.
	return SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Breadcrumb.CurrentPill"))
		.Padding(FMargin(10.f, 4.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SImage)
				.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Filmstrip"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				.DesiredSizeOverride(FVector2D(14.f, 14.f))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return GetShotNameText(); })
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			]
		];
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeTimecodeReadout()
{
	// Reuses the ruler's own playhead-chip brush/colour tokens -- same dark rounded pill, just
	// stationary in the header instead of riding the playhead.
	return SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.PlayheadChip"))
		.BorderBackgroundColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.PlayheadChip")))
		.Padding(FMargin(10.f, 4.f))
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return GetTimecodeText(); })
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
		];
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeHideShowToggle()
{
	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(FMargin(4.f, 4.f))
		.Cursor(EMouseCursor::Default)
		.OnClicked(this, &SCameraConsoleTimelineBar::OnToggleExpandedClicked)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage)
				.Image_Lambda([this]() { return GetExpandCollapseIcon(); })
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				.DesiredSizeOverride(FVector2D(12.f, 12.f))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return bExpanded ? LOCTEXT("HideLabel", "Hide") : LOCTEXT("ShowLabel", "Show"); })
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
			]
		];
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeTakeBreadcrumbSegment()
{
	return SAssignNew(TakeSheetAnchor, SMenuAnchor)
		// Floats centred ABOVE the breadcrumb and grows upward as more take rows are added, rather
		// than dropping down over the ruler/TAKES rows below the header.
		.Placement(MenuPlacement_CenteredAboveAnchor)
		.OnGetMenuContent(this, &SCameraConsoleTimelineBar::MakeTakeSheetContent)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.f)
			.Cursor(EMouseCursor::Default)
			.OnClicked(this, &SCameraConsoleTimelineBar::OnTakeBreadcrumbClicked)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(STextBlock)
					.Text_Lambda([this]() { return GetTakeBreadcrumbText(); })
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronDown"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
					.DesiredSizeOverride(FVector2D(10.f, 10.f))
				]
			]
		];
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeTakeSheetContent()
{
	UTheatreShots* Shot = GetShot();
	const FString Prim = CrumbPrimPath.Get(FString());
	// FindTakesForPrim, not GetTakesForCamera -- same lookup STimelineOutliner::CreateTakeRowWidgets
	// (the real, already-working take dropdown) uses, rather than a second, independently-written
	// path to the same data that could silently diverge from it.
	const TArray<TObjectPtr<UTheatreTakeBase>>* FoundTakes = Shot ? Shot->FindTakesForPrim(Prim) : nullptr;
	TArray<TObjectPtr<UTheatreTakeBase>> Takes = FoundTakes ? *FoundTakes : TArray<TObjectPtr<UTheatreTakeBase>>();
	// doc 75 C1 / doc 66 Q16: the prim's Route takes too (projected from USD into UTheatreShots::RouteTakes, never in
	// the takes maps), listed after the shot's own takes. Blocking-owned: switch-only here - no Delete (below).
	if (Shot)
	{
		for (UTheatreRouteTake* RouteTake : Shot->GetRouteTakesForPrim(Prim))
		{
			Takes.Add(RouteTake);
		}
	}

	TSharedRef<SVerticalBox> TakeRows = SNew(SVerticalBox);

	if (Takes.Num() == 0)
	{
		TakeRows->AddSlot()
		.AutoHeight()
		.Padding(10.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoTakesYet", "No takes yet -- use Add Take on the camera row below"))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		];
	}
	else
	{
		for (const TObjectPtr<UTheatreTakeBase>& TakeEntry : Takes)
		{
			UTheatreTakeBase* Take = TakeEntry.Get();
			if (!Take)
			{
				continue;
			}

			// Union of every section this take has, same as SCameraConsoleTakeClipLane -- a fresh,
			// not-yet-recorded take has none, so its range/duration line is blank rather than "0-0".
			bool bFoundSection = false;
			FFrameNumber RangeStart, RangeEnd;
			float DurationSeconds = 0.f;
			Take->ForEachSection([&bFoundSection, &RangeStart, &RangeEnd, &DurationSeconds](const FTheatreSectionBase& Section)
			{
				if (!bFoundSection)
				{
					RangeStart = Section.StartFrame;
					RangeEnd = Section.EndFrame;
					bFoundSection = true;
				}
				else
				{
					RangeStart = FFrameNumber(FMath::Min(RangeStart.Value, Section.StartFrame.Value));
					RangeEnd = FFrameNumber(FMath::Max(RangeEnd.Value, Section.EndFrame.Value));
				}
				DurationSeconds += Section.SectionLength;
			});

			const bool bIsActive = Take->IsTakeActive();
			const FName TakeName = Take->GetTakeName();
			const FText NameText = TakeName.IsNone() ? LOCTEXT("UnnamedTake", "Take") : FText::FromName(TakeName);
			const FText RangeText = bFoundSection
				? FText::FromString(FString::Printf(TEXT("%d–%d · %.1f s"), RangeStart.Value, RangeEnd.Value, DurationSeconds))
				: LOCTEXT("TakeNotRecordedYet", "not recorded yet");

			TakeRows->AddSlot()
			.AutoHeight()
			.Padding(0.f, 1.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "NoBorder")
				.ContentPadding(FMargin(10.f, 6.f))
				.HAlign(HAlign_Fill)
				.Cursor(EMouseCursor::Default)
				.OnClicked(this, &SCameraConsoleTimelineBar::OnTakeRowSelected, TWeakObjectPtr<UTheatreTakeBase>(Take))
				[
					SNew(SBorder)
					.BorderImage(FTheatreAppStyle::Get().GetBrush(bIsActive ? "Theatre.Overlay.Panel.Background" : "Theatre.Section.Background"))
					.BorderBackgroundColor(bIsActive
						? FSlateColor(FTheatreAppStyle::Blend(FTheatreAppStyle::Get().GetColor("Theatre.Colours.SectionFill"), FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"), 0.35f))
						: FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.SectionFill")))
					.Padding(FMargin(8.f, 6.f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 8.f, 0.f)
						[
							SNew(SImage)
							.Image(Take->GetIcon())
							.ColorAndOpacity(Take->GetIconColor())
							.DesiredSizeOverride(FVector2D(16.f, 16.f))
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						.VAlign(VAlign_Center)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(STextBlock)
								.Text(NameText)
								.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
								.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(STextBlock)
								.Text(RangeText)
								.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
								.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(6.f, 0.f, 0.f, 0.f)
						[
							// Q16 (RULED 2026-10-07): a Blocking-owned take (Route) is switch-only in Camera mode - no Delete.
							// Collapsed, not just disabled: deleting hand-authored Blocking work from here is not an option.
							SNew(SBox)
							.Visibility(Take->IsBlockingOwned() ? EVisibility::Collapsed : EVisibility::Visible)
							[
							SNew(STheatreIconButton) // Delete take -- nested inside the row's own
							// activate-on-click SButton above; Slate consumes the click on the inner
							// widget before it bubbles to the outer one, same pattern already relied on
							// elsewhere (e.g. SOutlinerTakeRow's own delete button sits inside its row).
							.bFlat(true)
							.Width(22.f)
							.Height(22.f)
							.IconSize(13.f)
							.CornerRadius(6.f)
							.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
							.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Delete"))
							.OnClicked(this, &SCameraConsoleTimelineBar::OnDeleteTakeClicked, TWeakObjectPtr<UTheatreTakeBase>(Take))
							]
						]
					]
				]
			];
		}
	}

	return SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Overlay.Panel.Background"))
		.Padding(FMargin(10.f))
		[
			SNew(SBox)
			.MinDesiredWidth(320.f)
			.MaxDesiredHeight(320.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.f, 0.f, 4.f, 8.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(FString::Printf(TEXT("TAKES · %s %s · %d take%s"),
							*GetShotNameText().ToString(), *GetCameraDisplayNameText().ToString(), Takes.Num(), Takes.Num() == 1 ? TEXT("") : TEXT("s"))))
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					]
					// Add Take: a Controller (gamepad) take or a VCam (phone) take -- see OnAddTakeClicked.
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(0.f)
						.Height(22.f)
						.IconSize(13.f)
						.CornerRadius(6.f)
						.ContentPadding(FMargin(6.f, 2.f))
						.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
						.Label(LOCTEXT("AddControllerTake", "Controller"))
						.OnClicked(this, &SCameraConsoleTimelineBar::OnAddTakeClicked, false)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.Width(0.f)
						.Height(22.f)
						.IconSize(13.f)
						.CornerRadius(6.f)
						.ContentPadding(FMargin(6.f, 2.f))
						.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent")))
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
						.Label(LOCTEXT("AddVCamTake", "VCam"))
						.OnClicked(this, &SCameraConsoleTimelineBar::OnAddTakeClicked, true)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						TakeRows
					]
				]
			]
		];
}

FReply SCameraConsoleTimelineBar::OnTakeBreadcrumbClicked()
{
	if (TakeSheetAnchor.IsValid())
	{
		TakeSheetAnchor->SetIsOpen(!TakeSheetAnchor->IsOpen());
	}
	return FReply::Handled();
}

FReply SCameraConsoleTimelineBar::OnTakeRowSelected(TWeakObjectPtr<UTheatreTakeBase> Take)
{
	// Close FIRST, activate second: UTheatreShots::ActivateTakeForPrim (via
	// UTheatreCameraTake::SetTakeActiveState) can dispatch into Python to (de)activate the take's USD
	// sublayer, which may resync the stage -- closing the popup before that runs means this widget
	// isn't left trying to update a menu anchor's state mid- or post-resync.
	if (TakeSheetAnchor.IsValid())
	{
		TakeSheetAnchor->SetIsOpen(false);
	}

	const FString Prim = CrumbPrimPath.Get(FString());
	if (UTheatreShots* Shot = GetShot())
	{
		if (UTheatreTakeBase* TakeObj = Take.Get())
		{
			if (TakeObj->IsBlockingOwned())
			{
				// Q16: switching TO a Route take is Route activation, which is slice C2. Until then do nothing at all -
				// in particular do NOT go through ActivateTakeForPrim, which would deactivate the camera's current take
				// and then have nothing to activate in its place.
				UE_LOG(LogCameraConsoleTakeSheet, Warning, TEXT("Take sheet: %s is a Route take (Blocking-owned); switching to it needs Route activation (slice C2) - nothing changed."),
					*TakeObj->GetTakeName().ToString());
				return FReply::Handled();
			}
			Shot->ActivateTakeForPrim(TakeObj, Prim);
		}
	}
	return FReply::Handled();
}

FReply SCameraConsoleTimelineBar::OnAddTakeClicked(bool bVCam)
{
	const FString Prim = CrumbPrimPath.Get(FString());
	if (UTheatreShots* Shot = GetShot())
	{
		if (!Prim.IsEmpty())
		{
			// The VCam button always makes a VCam (phone) take, as the Shot Timeline outliner's VCam entry does; it used
			// to fall through to AddTakeClass and make a Controller take (fixed 2026-11-13). The Controller button keeps
			// the injected class: default (AddTakeClass unset, bIsCamera true) = UTheatreCameraTake, a Controller take;
			// the viewfinder injects UTheatreCameraTake explicitly (doc 66 §9A.4); Blocking's bar hides the take sheet.
			const TSubclassOf<UTheatreTakeBase> TakeClass = bVCam
				? TSubclassOf<UTheatreTakeBase>(UTheatreVCamTake::StaticClass())
				: (AddTakeClass ? AddTakeClass : TSubclassOf<UTheatreTakeBase>(UTheatreCameraTake::StaticClass()));
			// A VCam take is always a camera take (CameraTakes), whatever bIsCamera this bar was built with.
			Shot->AddTakeForPrim(Prim, TakeClass, bVCam || bIsCamera);
		}
	}
	RefreshTakeSheet();
	return FReply::Handled();
}

FReply SCameraConsoleTimelineBar::OnDeleteTakeClicked(TWeakObjectPtr<UTheatreTakeBase> Take)
{
	if (UTheatreTakeBase* TakeObj = Take.Get())
	{
		// Q16 backstop (the button is collapsed for these): never delete a Blocking-owned take from Camera mode.
		if (TakeObj->IsBlockingOwned())
		{
			UE_LOG(LogCameraConsoleTakeSheet, Warning, TEXT("Take sheet: refused to delete %s - Route takes are deleted in Blocking only."), *TakeObj->GetTakeName().ToString());
			return FReply::Handled();
		}
		if (UTheatreShots* Shot = TakeObj->GetParentShot())
		{
			Shot->RemoveTake(TakeObj);
		}
	}
	RefreshTakeSheet();
	return FReply::Handled();
}

void SCameraConsoleTimelineBar::RefreshTakeSheet()
{
	// The dropdown is plain Slate rebuilt fresh by MakeTakeSheetContent every time the anchor opens
	// (no SListView binding to refresh in place) -- closing and immediately reopening forces exactly
	// that rebuild against the shot's now-changed take list, so Add/Delete show up without the
	// operator having to close and reopen the menu themselves.
	if (TakeSheetAnchor.IsValid() && TakeSheetAnchor->IsOpen())
	{
		TakeSheetAnchor->SetIsOpen(false);
		TakeSheetAnchor->SetIsOpen(true);
	}
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeTakesSection()
{
	RowsHost = SNew(SBox);
	RebuildRows();

	return SNew(SVerticalBox)
		// Label + ruler share one band, matching the real panel's "TAKES" sub-header strip beside
		// its numbered ruler.
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBorder)
			.Padding(0.f)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Timeline.RulerBand"))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(0.3f)
				[
					SNew(STheatreSubHeaderStrip)
					.Title(FText::FromString(TEXT("TAKES")))
					.VerticalPadding(0.f)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(0.7f)
				.VAlign(VAlign_Fill)
				[
					SNew(SBox)
					.HeightOverride(24.f)
					[
						SNew(SCameraTimelineScrubLane)
						.PrePostRoll(PrePostRoll)
					]
				]
			]
		]
		// Camera + Take, ONE compact row (per explicit user request) -- or, for Blocking, one row per
		// Rows entry. See MakeTakeRow / RebuildRows.
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			RowsHost.ToSharedRef()
		];
}

void SCameraConsoleTimelineBar::RebuildRows()
{
	const int32 RowCount = GetDesiredRowCount();
	BuiltRowCount = RowCount;

	if (RowCount <= 1)
	{
		// 0 or 1 rows: today's single row, no scroll box, no fixed height.
		RowsHost->SetContent(MakeTakeRow(0, /*bMultiRow*/ false));
		return;
	}

	TSharedRef<SVerticalBox> RowStack = SNew(SVerticalBox);
	for (int32 RowIndex = 0; RowIndex < RowCount; ++RowIndex)
	{
		RowStack->AddSlot()
		.AutoHeight()
		[
			MakeTakeRow(RowIndex, /*bMultiRow*/ true)
		];
	}

	// Exact cap: every multi-row is HeightOverride(RowHeight), so MaxVisibleRows rows fit and the
	// next one scrolls.
	const float RowHeight = FMath::Max(24.f, FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight"));
	RowsHost->SetContent(
		SNew(SBox)
		.MaxDesiredHeight(RowHeight * static_cast<float>(TheatreTimelineBar::MaxVisibleRows))
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				RowStack
			]
		]);
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeTakeRow(int32 RowIndex, bool bMultiRow)
{
	// Label cell: the "[name]/[take]" outline row. In a multi-row bar it sits in a border that tints
	// when the row is selected; a single row never gets the border (pixel parity with Camera).
	TSharedRef<SWidget> LabelCell = SNew(SBox)
		.Padding(FMargin(4.f, 0.f, 4.f, 0.f))
		[
			SNew(STheatreOutlineRow)
			.Label_Lambda([this, RowIndex]() { return GetRowLabelText(RowIndex); })
		];
	if (bMultiRow)
	{
		LabelCell = SNew(SBorder)
			.Padding(0.f)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"))
			.BorderBackgroundColor_Lambda([this, RowIndex]() -> FSlateColor
			{
				const TArray<FTheatreTimelineBarRow> RowList = Rows.Get(TArray<FTheatreTimelineBarRow>());
				const bool bRowSelected = RowList.IsValidIndex(RowIndex) && RowList[RowIndex].bSelected;
				return bRowSelected
					? FSlateColor(FTheatreAppStyle::Blend(FTheatreAppStyle::Get().GetColor("Theatre.Colours.SectionFill"), FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"), 0.35f))
					: FSlateColor(FLinearColor::Transparent);
			})
			[
				LabelCell
			];
	}

	TSharedRef<SWidget> RowContent = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(0.3f)
		[
			LabelCell
		]
		+ SHorizontalBox::Slot()
		.FillWidth(0.7f)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.HeightOverride(24.f)
			// Single row: clip lane only once there is an active take to draw (today). Multi-row: always
			// shown, so decorations and the roll hatch paint even for a prim with no take yet.
			.Visibility_Lambda([this, RowIndex, bMultiRow]()
			{
				return (bMultiRow || GetRowTake(RowIndex) || PrePostRoll.Get(TOptional<TRange<FFrameNumber>>()).IsSet())
					? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SCameraConsoleTakeClipLane)
				.Take_Lambda([this, RowIndex]() -> TWeakObjectPtr<UTheatreTakeBase> { return GetRowTake(RowIndex); })
				.Decorations_Lambda([this, RowIndex]() -> TArray<FTheatreTimelineBarDecoration>
				{
					const TArray<FTheatreTimelineBarRow> RowList = Rows.Get(TArray<FTheatreTimelineBarRow>());
					return RowList.IsValidIndex(RowIndex) ? RowList[RowIndex].Decorations : TArray<FTheatreTimelineBarDecoration>();
				})
				.PrePostRoll(PrePostRoll)
			]
		];

	if (!bMultiRow)
	{
		return RowContent;
	}
	return SNew(SBox)
		.HeightOverride(FMath::Max(24.f, FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight")))
		[
			RowContent
		];
}

void SCameraConsoleTimelineBar::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	// Rows is a live attribute; only a change in COUNT needs new widgets (the rest is read per paint).
	if (RowsHost.IsValid() && GetDesiredRowCount() != BuiltRowCount)
	{
		RebuildRows();
	}
}

int32 SCameraConsoleTimelineBar::GetDesiredRowCount() const
{
	return FMath::Max(1, Rows.Get(TArray<FTheatreTimelineBarRow>()).Num());
}

FString SCameraConsoleTimelineBar::GetRowPrimPath(int32 Index) const
{
	const TArray<FTheatreTimelineBarRow> RowList = Rows.Get(TArray<FTheatreTimelineBarRow>());
	return RowList.IsValidIndex(Index) ? RowList[Index].PrimPath : CrumbPrimPath.Get(FString());
}

UTheatreTakeBase* SCameraConsoleTimelineBar::GetActiveTakeForPrim(const FString& PrimPath) const
{
	UTheatreShots* Shot = GetShot();
	if (!Shot || PrimPath.IsEmpty())
	{
		return nullptr;
	}
	return Shot->GetActiveTakeForPrim(PrimPath).Get();
}

UTheatreTakeBase* SCameraConsoleTimelineBar::GetRowTake(int32 Index) const
{
	const TArray<FTheatreTimelineBarRow> RowList = Rows.Get(TArray<FTheatreTimelineBarRow>());
	if (RowList.IsValidIndex(Index) && RowList[Index].Take.IsSet())
	{
		return RowList[Index].Take.GetValue().Get();
	}
	return GetActiveTakeForPrim(GetRowPrimPath(Index));
}

FText SCameraConsoleTimelineBar::GetRowLabelText(int32 Index) const
{
	const TArray<FTheatreTimelineBarRow> RowList = Rows.Get(TArray<FTheatreTimelineBarRow>());
	if (RowList.IsValidIndex(Index) && !RowList[Index].Label.IsEmpty())
	{
		return RowList[Index].Label;
	}

	// "[prim name]/[take name]" -- the camera row's own label, per explicit user request. Distinct from
	// the header's "sh001 / Take01" breadcrumb pill; this one pairs the row's prim with its take.
	const FString PrimPath = RowList.IsValidIndex(Index) ? RowList[Index].PrimPath : CrumbPrimPath.Get(FString());
	const UTheatreTakeBase* RowTake = GetRowTake(Index);
	FText TakeText = LOCTEXT("NoTake", "No Take");
	if (RowTake)
	{
		const FName TakeName = RowTake->GetTakeName();
		TakeText = TakeName.IsNone() ? LOCTEXT("UnnamedTake", "Take") : FText::FromName(TakeName);
	}
	return FText::FromString(FString::Printf(TEXT("%s/%s"), *GetPrimDisplayNameText(PrimPath).ToString(), *TakeText.ToString()));
}

TSharedRef<SWidget> SCameraConsoleTimelineBar::MakeRecordButton()
{
	// Reference header draws Record as a fully round button (unlike Rewind/Play/Stop's softer
	// rounded-square corners) with a solid red glyph -- a circle at rest, a small square while
	// recording -- so this reuses STheatreIconButton like its neighbours instead of the old bespoke
	// SButton/SOverlay/ring composition, just with CornerRadius set to a full circle.
	static const FSlateBrush IdleMarkBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 7.f);
	static const FSlateBrush RecordingMarkBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 2.f);
	const TAttribute<bool> IsRecordingAttr = bIsRecording;

	return SNew(STheatreIconButton)
		.bFlat(true)
		.Width(24.f)
		.Height(24.f)
		.IconSize(14.f)
		.CornerRadius(12.f)
		.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Destructive")))
		.Icon_Lambda([IsRecordingAttr]() -> const FSlateBrush*
		{
			return IsRecordingAttr.Get(false) ? &RecordingMarkBrush : &IdleMarkBrush;
		})
		.OnClicked(OnRecordClicked);
}

UTheatreTimeline* SCameraConsoleTimelineBar::GetTimeline()
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
}

UTheatreShots* SCameraConsoleTimelineBar::GetShot() const
{
	UTheatreTimeline* Timeline = GetTimeline();
	return Timeline ? Timeline->GetCurrentShot() : nullptr;
}

UTheatreTakeBase* SCameraConsoleTimelineBar::GetActiveTake() const
{
	UTheatreShots* Shot = GetShot();
	const FString Prim = CrumbPrimPath.Get(FString());
	if (!Shot || Prim.IsEmpty())
	{
		return nullptr;
	}
	return Shot->GetActiveTakeForPrim(Prim).Get();
}

FReply SCameraConsoleTimelineBar::OnRewindClicked()
{
	if (UTheatreTimeline* Timeline = GetTimeline())
	{
		Timeline->Rewind();
	}
	return FReply::Handled();
}

FReply SCameraConsoleTimelineBar::OnPlayPauseClicked()
{
	if (UTheatreTimeline* Timeline = GetTimeline())
	{
		if (Timeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		{
			Timeline->Pause();
		}
		else if (OnPlayClicked.IsBound())
		{
			// Doc 92 P2: the owner decides what Play means (Blocking: simulate a dirty take first); it plays the timeline itself.
			return OnPlayClicked.Execute();
		}
		else
		{
			Timeline->Play();
		}
	}
	return FReply::Handled();
}

FReply SCameraConsoleTimelineBar::OnStopClicked()
{
	if (UTheatreTimeline* Timeline = GetTimeline())
	{
		Timeline->Stop();
	}
	return FReply::Handled();
}

FReply SCameraConsoleTimelineBar::OnToggleExpandedClicked()
{
	bExpanded = !bExpanded;
	return FReply::Handled();
}

FReply SCameraConsoleTimelineBar::OnSaveClicked()
{
	// Same action the real STheatreTimeline header's Save button performs -- saves the whole scene,
	// not just this camera's shot/take (UTheatreShots::SaveShot already runs on every take add/
	// activate/remove, so this is for the rest of the scene's state).
	//
	// Per explicit user report ("hitting save makes focus distance zero, nothing should change on
	// scene"): this used to ALSO call CommitLensIntrinsicsToUsd to persist Focal/Aperture/Focus
	// Distance here. Reverted -- that dispatch's own USD write triggers an immediate Stage Actor
	// resync that re-applies whatever is ACTUALLY composed in USD, and since something still authors
	// a stronger focusDistance=0 opinion somewhere in the layer stack (still-unresolved "which layer"
	// question), the resync was visibly reverting the camera's focus distance to 0 the instant Save
	// was clicked -- a live, scene-visible side effect Save must never have. Do not re-add this call
	// until that layer question is answered and the write is confirmed to target the winning layer.
	if (UTheatreTimeline* Timeline = GetTimeline())
	{
		Timeline->SaveScene();
	}

	return FReply::Handled();
}

const FSlateBrush* SCameraConsoleTimelineBar::GetPlayPauseIcon() const
{
	return TheatreTimelineTransportHelpers::GetPlayPauseIcon(GetTimeline());
}

FText SCameraConsoleTimelineBar::GetShotNameText() const
{
	const UTheatreShots* Shot = GetShot();
	return Shot ? FText::FromName(Shot->ShotName) : LOCTEXT("NoShot", "No Shot");
}

FText SCameraConsoleTimelineBar::GetTakeBreadcrumbText() const
{
	const UTheatreTakeBase* Take = GetActiveTake();
	if (!Take)
	{
		return LOCTEXT("NoTake", "No Take");
	}
	// UTheatreTakeBase::SetTakeName is never called anywhere in this codebase, so a take's Name is
	// almost always NAME_None -- and FText::FromName(NAME_None) renders as the literal string "None",
	// not empty, which read as a confusing bug. The real Shot Timeline panel's own take row
	// (SOutlinerTakeRow) sidesteps this entirely by hardcoding the literal label "Take" instead of
	// reading GetTakeName() at all; fall back to that same word here so this reads the same as what
	// the operator already sees in Shot Design.
	const FName TakeName = Take->GetTakeName();
	return TakeName.IsNone() ? LOCTEXT("UnnamedTake", "Take") : FText::FromName(TakeName);
}

FText SCameraConsoleTimelineBar::GetCameraDisplayNameText() const
{
	return GetPrimDisplayNameText(CrumbPrimPath.Get(FString()));
}

FText SCameraConsoleTimelineBar::GetPrimDisplayNameText(const FString& PrimPath) const
{
	if (PrimPath.IsEmpty())
	{
		return LOCTEXT("NoCamera", "Camera");
	}
	int32 SlashIndex = INDEX_NONE;
	if (PrimPath.FindLastChar(TEXT('/'), SlashIndex))
	{
		return FText::FromString(PrimPath.Mid(SlashIndex + 1));
	}
	return FText::FromString(PrimPath);
}

FText SCameraConsoleTimelineBar::GetTimecodeText() const
{
	const UTheatreTimeline* Timeline = GetTimeline();
	if (!Timeline)
	{
		return FText::FromString(TEXT("00:00:00:00"));
	}
	return TheatreTimelineTransportHelpers::FormatTimecode(Timeline->GetCurrentFrame().Value, Timeline->GetTargetFrameRate());
}

EVisibility SCameraConsoleTimelineBar::GetExpandedContentVisibility() const
{
	return bExpanded ? EVisibility::Visible : EVisibility::Collapsed;
}

const FSlateBrush* SCameraConsoleTimelineBar::GetExpandCollapseIcon() const
{
	return FTheatreAppStyle::Get().GetBrush(bExpanded ? "Theatre.Icons.ChevronDown" : "Theatre.Icons.ChevronUp");
}

bool SCameraConsoleTimelineBar::CanInteractWithTransport() const
{
	// Also locked during the 5-second pre-recording countdown (UTheatreCameraTake::AddSection), not
	// just once actually recording -- fiddling with transport while a take is about to start is just
	// as disruptive as doing it mid-take.
	// Injected lock (doc 66 §9A.4) wins when supplied; unset keeps the Camera Console's own rule.
	if (bTransportLocked.IsSet())
	{
		return !bTransportLocked.Get(false);
	}
	return !UTheatreCameraTake::bIsRecording() && !UTheatreCameraTake::bIsCountingDown()
		&& !UTheatreVCamTake::IsRecording() && !UTheatreVCamTake::IsCountingDown();
}

#undef LOCTEXT_NAMESPACE
