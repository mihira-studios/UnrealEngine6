// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreWaypointPanel.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "TheatreWaypointEditorSubsystem.h"
#include "TimelineObjects/TheatreWaypointTake.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreNumericBox.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreWaypointPanel"

namespace
{
	constexpr float PanelWidth = 296.f;
	constexpr float RowHeight = 28.f;
	constexpr float TimeBoxWidth = 62.f;
	constexpr float MaxRowAreaHeight = 260.f;
}

void STheatreWaypointPanel::Construct(const FArguments& InArgs)
{
	if (UTheatreWaypointEditorSubsystem* Editor = GetEditor())
	{
		EditTargetChangedHandle = Editor->OnEditTargetChanged.AddSP(
			this, &STheatreWaypointPanel::RebuildRows);
	}

	ChildSlot
	[
		SNew(STheatreOverlayCard)
		.Width(PanelWidth)
		.Padding(FMargin(12.f, 10.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 8.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("WaypointsTitle", "Waypoints"))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 8.f)
			[
				SAssignNew(PlacementButton, STheatreIconToggleButton)
				.Width(PanelWidth - 24.f)
				.Height(32.f)
				.CornerRadius(6.f)
				.Label(LOCTEXT("AddWaypoints", "Add Waypoints"))
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Cursor"))
				.OnToggled(this, &STheatreWaypointPanel::OnPlacementToggled)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.MaxDesiredHeight(MaxRowAreaHeight)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(RowContainer, SVerticalBox)
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(this, &STheatreWaypointPanel::GetSummaryText)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
			]
		]
	];

	RebuildRows();
}

STheatreWaypointPanel::~STheatreWaypointPanel()
{
	if (UTheatreWaypointEditorSubsystem* Editor = GetEditor())
	{
		Editor->OnEditTargetChanged.Remove(EditTargetChangedHandle);
	}
}

void STheatreWaypointPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Placement can be disarmed from outside this panel - Escape, or the section being deselected -
	// so the button follows the editor's state rather than owning it.
	const UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	if (PlacementButton.IsValid() && Editor && PlacementButton->IsToggled() != Editor->IsPlacementArmed())
	{
		PlacementButton->SetToggled(Editor->IsPlacementArmed(), false);
	}
}

UTheatreWaypointEditorSubsystem* STheatreWaypointPanel::GetEditor() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreWaypointEditorSubsystem>() : nullptr;
}

UTheatreWaypointTake* STheatreWaypointPanel::GetTake() const
{
	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	return Editor ? Editor->GetActiveTake() : nullptr;
}

void STheatreWaypointPanel::RebuildRows()
{
	if (!RowContainer.IsValid())
	{
		return;
	}

	RowContainer->ClearChildren();

	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	UTheatreWaypointTake* Take = GetTake();
	const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
		? Take->GetWaypoints(Editor->GetActiveSectionIndex())
		: nullptr;

	if (!Waypoints || Waypoints->Num() == 0)
	{
		RowContainer->AddSlot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoWaypoints", "Click in the viewport to place the first waypoint."))
			.AutoWrapText(true)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
		];
		return;
	}

	for (int32 i = 0; i < Waypoints->Num(); ++i)
	{
		RowContainer->AddSlot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			BuildRow(i)
		];
	}
}

TSharedRef<SWidget> STheatreWaypointPanel::BuildRow(int32 WaypointIndex)
{
	// Times are read back through the take on every paint rather than cached, so a value edited
	// here and one changed elsewhere always agree.
	auto GetTravel = [this, WaypointIndex]() -> TOptional<float>
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		UTheatreWaypointTake* Take = GetTake();
		const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
			? Take->GetWaypoints(Editor->GetActiveSectionIndex()) : nullptr;
		return (Waypoints && Waypoints->IsValidIndex(WaypointIndex))
			? TOptional<float>((*Waypoints)[WaypointIndex].TravelTimeToNext)
			: TOptional<float>();
	};

	auto GetWait = [this, WaypointIndex]() -> TOptional<float>
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		UTheatreWaypointTake* Take = GetTake();
		const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
			? Take->GetWaypoints(Editor->GetActiveSectionIndex()) : nullptr;
		return (Waypoints && Waypoints->IsValidIndex(WaypointIndex))
			? TOptional<float>((*Waypoints)[WaypointIndex].WaitTime)
			: TOptional<float>();
	};

	auto SetTravel = [this, WaypointIndex](float NewValue)
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		if (UTheatreWaypointTake* Take = GetTake())
		{
			Take->SetWaypointTiming(Editor->GetActiveSectionIndex(), WaypointIndex, NewValue, -1.f);
		}
	};

	auto SetWait = [this, WaypointIndex](float NewValue)
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		if (UTheatreWaypointTake* Take = GetTake())
		{
			Take->SetWaypointTiming(Editor->GetActiveSectionIndex(), WaypointIndex, -1.f, NewValue);
		}
	};

	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	UTheatreWaypointTake* Take = GetTake();
	const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
		? Take->GetWaypoints(Editor->GetActiveSectionIndex()) : nullptr;
	const bool bIsLast = Waypoints && (WaypointIndex == Waypoints->Num() - 1);

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(22.f)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(WaypointIndex + 1))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			]
		]

		// Travel time is meaningless on the last waypoint - there is nothing after it to reach.
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(TimeBoxWidth)
			.IsEnabled(!bIsLast)
			[
				SNew(STheatreNumericBox<float>)
				.Width(TimeBoxWidth)
				.Height(RowHeight)
				.MinValue(0.f)
				.Value_Lambda(GetTravel)
				.OnValueChanged_Lambda(SetTravel)
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(STheatreNumericBox<float>)
			.Width(TimeBoxWidth)
			.Height(RowHeight)
			.MinValue(0.f)
			.Value_Lambda(GetWait)
			.OnValueChanged_Lambda(SetWait)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STheatreIconButton)
			.Width(RowHeight)
			.Height(RowHeight)
			.CornerRadius(6.f)
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Delete"))
			.IsFocusable(false)
			.OnClicked(this, &STheatreWaypointPanel::OnDeleteWaypoint, WaypointIndex)
		];
}

FText STheatreWaypointPanel::GetSummaryText() const
{
	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	UTheatreWaypointTake* Take = GetTake();
	if (!Editor || !Take)
	{
		return FText::GetEmpty();
	}

	const TArray<FTheatreWaypoint>* Waypoints = Take->GetWaypoints(Editor->GetActiveSectionIndex());
	const FTheatreWaypointCurve* Curve = Take->GetCurve(Editor->GetActiveSectionIndex());
	if (!Waypoints || !Curve)
	{
		return FText::GetEmpty();
	}

	FNumberFormattingOptions DurationFormat;
	DurationFormat.MinimumFractionalDigits = 1;
	DurationFormat.MaximumFractionalDigits = 2;

	return FText::Format(
		LOCTEXT("WaypointSummary", "{0} waypoints  -  {1}s"),
		FText::AsNumber(Waypoints->Num()),
		FText::AsNumber(Curve->GetDuration(), &DurationFormat));
}

void STheatreWaypointPanel::OnPlacementToggled(bool bIsToggled)
{
	if (UTheatreWaypointEditorSubsystem* Editor = GetEditor())
	{
		Editor->SetPlacementArmed(bIsToggled);
	}
}

FReply STheatreWaypointPanel::OnDeleteWaypoint(int32 WaypointIndex)
{
	if (UTheatreWaypointEditorSubsystem* Editor = GetEditor())
	{
		Editor->RemoveWaypointAt(WaypointIndex);
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
