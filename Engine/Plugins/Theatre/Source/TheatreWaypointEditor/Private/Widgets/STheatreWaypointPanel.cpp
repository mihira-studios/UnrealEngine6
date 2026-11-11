// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreWaypointPanel.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Widgets/STheatreDetailTooltip.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreWaypointEditorSubsystem.h"
#include "TimelineObjects/TheatreWaypointTake.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreNumericBox.h"
#include "Widgets/STheatreOverlayCard.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreWaypointPanel"

/** The extra-rotation row (tilt / turn / roll offset). The take still applies any authored offset;
 *  only the controls are withheld until the feature is exposed. */
#define THEATRE_WAYPOINT_EXTRA_ROTATION_UI 0

namespace
{
	constexpr float PanelWidth = 320.f;
	constexpr float ContentWidth = PanelWidth - 24.f;
	constexpr float RowHeight = 28.f;
	constexpr float IndexColumnWidth = 22.f;
	constexpr float TimeBoxWidth = 80.f;
	constexpr float SpeedColumnWidth = 58.f;
	constexpr float ColumnGap = 6.f;
	constexpr float MaxRowAreaHeight = 176.f;
	constexpr float SectionGap = 16.f;
	constexpr float ButtonGap = 6.f;
	constexpr float HalfButtonWidth = (ContentWidth - ButtonGap) / 2.f;
	constexpr float AxisBoxWidth = (ContentWidth - 2.f * ButtonGap) / 3.f;

	/** Small uppercase label that opens a group of controls. */
	TSharedRef<SWidget> BuildSectionLabel(const FText& Text)
	{
		return SNew(STextBlock)
			.Text(Text)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"));
	}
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

			// Title, with the path's size and length at a glance on the right.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 10.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("WaypointsTitle", "Waypoints"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
					.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &STheatreWaypointPanel::GetSummaryText)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(ColumnGap, 0.f, 0.f, 0.f)
				[
					SNew(STheatreIconButton)
					.Width(24.f)
					.Height(24.f)
					.CornerRadius(6.f)
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
					.bFlat(true)
					.IconSize(14.f)
					.IconColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
					.ToolTipText(LOCTEXT("CloseTip", "Close the waypoint editor and deselect the section."))
					.IsFocusable(false)
					.OnClicked(this, &STheatreWaypointPanel::OnCloseClicked)
				]
			]

			// An inactive take is shown, never edited: say so before any control it disables.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 10.f)
			[
				SNew(STextBlock)
				.Text(this, &STheatreWaypointPanel::GetInactiveWarningText)
				.Visibility_Lambda([this]()
				{
					return IsTakeEditable() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.WrapTextAt(ContentWidth - 4.f)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SAssignNew(PlacementButton, STheatreIconToggleButton)
				.IsEnabled(this, &STheatreWaypointPanel::IsTakeEditable)
				.Width(ContentWidth)
				.Height(32.f)
				.CornerRadius(6.f)
				.Label(LOCTEXT("AddWaypoints", "Add Waypoints"))
				.ToolTipText(LOCTEXT("AddWaypointsTip", "Click in the viewport to drop points along the path."))
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Cursor"))
				.OnToggled(this, &STheatreWaypointPanel::OnPlacementToggled)
			]

			// What to do next, so the first step is never a guess.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.f, 6.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(this, &STheatreWaypointPanel::GetPlacementHintText)
				.Visibility_Lambda([this]()
				{
					return GetPlacementHintText().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.WrapTextAt(ContentWidth - 4.f)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			]

			// --- Path: one row per point, only once there is something to list -------------------
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, SectionGap, 0.f, 0.f)
			[
				SNew(SVerticalBox)
				.Visibility(this, &STheatreWaypointPanel::GetPathListVisibility)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 6.f)
				[
					BuildColumnHeader()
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
							.IsEnabled(this, &STheatreWaypointPanel::IsTakeEditable)
						]
					]
				]

				// Steering: what turning the selected point does, and the way back once it has.
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2.f, 6.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					.Visibility_Lambda([this]()
					{
						const UTheatreWaypointEditorSubsystem* Editor = GetEditor();
						return (Editor && Editor->GetSelectedWaypointIndex() != INDEX_NONE)
							? EVisibility::Visible : EVisibility::Collapsed;
					})

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &STheatreWaypointPanel::GetDirectionHintText)
						.WrapTextAt(ContentWidth - 72.f)
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(ColumnGap, 0.f, 0.f, 0.f)
					[
						SNew(STheatreIconButton)
						.Width(64.f)
						.Height(RowHeight)
						.CornerRadius(6.f)
						.Label(LOCTEXT("ResetDirection", "Reset"))
						.ToolTipText(LOCTEXT("ResetDirectionTip", "Let the path choose this point's direction again."))
						.IsFocusable(false)
						.Visibility_Lambda([this]()
						{
							return IsSelectedPointSteered() ? EVisibility::Visible : EVisibility::Collapsed;
						})
						.IsEnabled(this, &STheatreWaypointPanel::IsTakeEditable)
						.OnClicked(this, &STheatreWaypointPanel::OnResetDirectionClicked)
					]
				]

			]

			// --- Rotation -------------------------------------------------------------------------
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, SectionGap, 0.f, 6.f)
			[
				BuildSectionLabel(LOCTEXT("RotationSection", "ROTATION"))
			]

			// Two modes, at most one on. Both off leaves the prim at the rotation it was placed with.
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				.IsEnabled(this, &STheatreWaypointPanel::IsTakeEditable)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, ButtonGap, 0.f)
				[
					SAssignNew(AutoOrientButton, STheatreIconToggleButton)
					.Width(HalfButtonWidth)
					.Height(32.f)
					.CornerRadius(6.f)
					.Label(LOCTEXT("AutoOrient", "Along Path"))
					.ToolTipText(LOCTEXT("AutoOrientTip", "Always point the way it is travelling."))
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Rotate"))
					.OnToggled(this, &STheatreWaypointPanel::OnAutoOrientToggled)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SAssignNew(TangentRelativeButton, STheatreIconToggleButton)
					.Width(HalfButtonWidth)
					.Height(32.f)
					.CornerRadius(6.f)
					.Label(LOCTEXT("TangentRelative", "Maintain Offset"))
					.ToolTipText(LOCTEXT("TangentRelativeTip", "Keep the angle it has right now relative to the path, and turn with the path as it bends. Needs at least two points."))
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Route"))
					.OnToggled(this, &STheatreWaypointPanel::OnTangentRelativeToggled)
				]
			]

			// What the current choice does, in one sentence.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.f, 6.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Text(this, &STheatreWaypointPanel::GetRotationHintText)
				.WrapTextAt(ContentWidth - 4.f)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			]

#if THEATRE_WAYPOINT_EXTRA_ROTATION_UI
			// Extra rotation in the prim's own axes, added on top of whichever mode is active - or on
			// top of the placed rotation with both off - so it stays editable in every mode.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 12.f, 0.f, 4.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ExtraRotation", "Extra rotation (degrees)"))
				.ToolTipText(LOCTEXT("ExtraRotationTip", "Added on top of the rotation above. Useful when the model's front does not face forward."))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				.IsEnabled(this, &STheatreWaypointPanel::IsTakeEditable)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, ButtonGap, 0.f)
				[
					BuildOffsetBox(EAxis::Y)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, ButtonGap, 0.f)
				[
					BuildOffsetBox(EAxis::Z)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					BuildOffsetBox(EAxis::X)
				]
			]
#endif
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
	// Runs on every edit-target change, which is also when the section whose path-facing state the
	// toggle shows can have swapped underneath it.
	SyncAutoOrientButton();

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

	// The empty state is spoken by the placement hint, and the whole list hides with no rows.
	if (!Waypoints || Waypoints->Num() == 0)
	{
		return;
	}

	for (int32 i = 0; i < Waypoints->Num(); ++i)
	{
		RowContainer->AddSlot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			// Highlights the row whose handle is selected in the viewport. Read every paint, because
			// viewport selection changes without telling the panel. No padding, so the columns stay
			// lined up with the header.
			SNew(SBorder)
			.Padding(0.f)
			.BorderImage_Lambda([this, i]() -> const FSlateBrush*
			{
				static const FSlateNoResource NoBrush;
				const UTheatreWaypointEditorSubsystem* Editor = GetEditor();
				return (Editor && Editor->IsWaypointSelected(i))
					? FTheatreAppStyle::Get().GetBrush("Theatre.OverlayCard.RowSelected")
					: &NoBrush;
			})
			[
				BuildRow(i)
			]
		];
	}
}

TSharedRef<SWidget> STheatreWaypointPanel::BuildOffsetBox(EAxis::Type Axis)
{
	// Read back through the take on every paint, like the timing boxes, so a value edited here and
	// one changed elsewhere always agree.
	auto ReadOffset = [this]() -> TOptional<FRotator>
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		UTheatreWaypointTake* Take = GetTake();

		bool bAutoOrient = false;
		FRotator Offset = FRotator::ZeroRotator;
		return (Editor && Take
			&& Take->GetSectionOrientation(Editor->GetActiveSectionIndex(), bAutoOrient, Offset))
			? TOptional<FRotator>(Offset)
			: TOptional<FRotator>();
	};

	// Artist words for pitch / yaw / roll, tinted like the gizmo ring that turns the same way.
	FText Label;
	FText ToolTip;
	FName AxisColour;
	switch (Axis)
	{
	case EAxis::Y:
		Label = LOCTEXT("OffsetPitch", "Tilt");
		ToolTip = LOCTEXT("OffsetPitchTip", "Tilt the front up or down (pitch), in degrees.");
		AxisColour = "Theatre.Colours.AxisY";
		break;
	case EAxis::Z:
		Label = LOCTEXT("OffsetYaw", "Turn");
		ToolTip = LOCTEXT("OffsetYawTip", "Turn left or right (yaw), in degrees.");
		AxisColour = "Theatre.Colours.AxisZ";
		break;
	default:
		Label = LOCTEXT("OffsetRoll", "Roll");
		ToolTip = LOCTEXT("OffsetRollTip", "Lean to one side (roll), in degrees.");
		AxisColour = "Theatre.Colours.AxisX";
		break;
	}

	return SNew(SVerticalBox)
		.ToolTipText(ToolTip)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.f, 0.f, 0.f, 3.f)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor(AxisColour))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STheatreNumericBox<float>)
			.Width(AxisBoxWidth)
			.Height(RowHeight)
			.Value_Lambda([Axis, ReadOffset]() -> TOptional<float>
			{
				const TOptional<FRotator> Offset = ReadOffset();
				if (!Offset.IsSet())
				{
					return TOptional<float>();
				}

				switch (Axis)
				{
				case EAxis::Y: return Offset->Pitch;
				case EAxis::Z: return Offset->Yaw;
				default:       return Offset->Roll;
				}
			})
			.OnValueChanged_Lambda([this, Axis, ReadOffset](float NewValue)
			{
				UTheatreWaypointEditorSubsystem* Editor = GetEditor();
				UTheatreWaypointTake* Take = GetTake();

				TOptional<FRotator> Offset = ReadOffset();
				if (!Take || !Offset.IsSet())
				{
					return;
				}

				switch (Axis)
				{
				case EAxis::Y: Offset->Pitch = NewValue; break;
				case EAxis::Z: Offset->Yaw = NewValue; break;
				default:       Offset->Roll = NewValue; break;
				}

				Take->SetSectionRotationOffset(Editor->GetActiveSectionIndex(), *Offset);
			})
		];
}

TSharedRef<SWidget> STheatreWaypointPanel::BuildColumnHeader() const
{
	auto ColumnLabel = [](const FText& Text, const FText& ToolTip, float Width)
	{
		return SNew(SBox)
			.WidthOverride(Width)
			.ToolTipText(ToolTip)
			[
				SNew(STextBlock)
				.Text(Text)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			];
	};

	// Opens with the group label like ROTATION does, then column labels laid out on the same widths
	// as BuildRow so each sits over its boxes.
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 6.f)
		[
			BuildSectionLabel(LOCTEXT("PathSection", "PATH"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(0.f, 0.f, ColumnGap, 0.f)
			[
				SNew(SBox)
				.WidthOverride(IndexColumnWidth)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(0.f, 0.f, ColumnGap, 0.f)
			[
				ColumnLabel(LOCTEXT("TravelColumn", "Travel time (s)"),
					LOCTEXT("TravelColumnTip", "Seconds to travel to this point from the previous one."), TimeBoxWidth)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(0.f, 0.f, ColumnGap, 0.f)
			[
				ColumnLabel(LOCTEXT("WaitColumn", "Wait time (s)"),
					LOCTEXT("WaitColumnTip", "Seconds to wait at this point once it arrives. At the first point, before it sets off."), TimeBoxWidth)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			[
				ColumnLabel(LOCTEXT("SpeedColumn", "Speed (m/s)"),
					LOCTEXT("SpeedColumnTip", "How fast it travels to this point: the path length from the previous point over the travel time. Constant along the way."), SpeedColumnWidth)
			]
		];
}

EVisibility STheatreWaypointPanel::GetPathListVisibility() const
{
	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	UTheatreWaypointTake* Take = GetTake();
	const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
		? Take->GetWaypoints(Editor->GetActiveSectionIndex()) : nullptr;
	return (Waypoints && Waypoints->Num() > 0) ? EVisibility::Visible : EVisibility::Collapsed;
}

bool STheatreWaypointPanel::IsSelectedPointSteered() const
{
	const UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	const UTheatreWaypointTake* Take = GetTake();
	return Editor && Take
		&& Take->HasCustomDirection(Editor->GetActiveSectionIndex(), Editor->GetSelectedWaypointIndex());
}

FText STheatreWaypointPanel::GetDirectionHintText() const
{
	const UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	const int32 Index = Editor ? Editor->GetSelectedWaypointIndex() : INDEX_NONE;
	if (Index == INDEX_NONE)
	{
		return FText::GetEmpty();
	}

	return IsSelectedPointSteered()
		? FText::Format(LOCTEXT("SteeredHint", "Point {0} sets the path's direction through it."), FText::AsNumber(Index + 1))
		: FText::Format(LOCTEXT("SteerHint", "Rotate point {0} to steer the path through it."), FText::AsNumber(Index + 1));
}

FReply STheatreWaypointPanel::OnResetDirectionClicked()
{
	if (UTheatreWaypointEditorSubsystem* Editor = GetEditor())
	{
		Editor->ResetSelectedWaypointDirection();
	}
	return FReply::Handled();
}

bool STheatreWaypointPanel::IsTakeEditable() const
{
	const UTheatreWaypointTake* Take = GetTake();
	return Take && Take->IsEditable();
}

FText STheatreWaypointPanel::GetInactiveWarningText() const
{
	const UTheatreWaypointTake* Take = GetTake();
	if (!Take || Take->IsEditable())
	{
		return FText::GetEmpty();
	}

	return Take->NeedsRecapture()
		? LOCTEXT("InactiveUnbakedWarning", "Previewing an inactive take. This path has not been recorded yet. Activate the take to edit or record it.")
		: LOCTEXT("InactiveWarning", "Previewing an inactive take. Activate the take to edit or record it.");
}

FText STheatreWaypointPanel::GetPlacementHintText() const
{
	// The inactive warning already says why nothing here can be used.
	if (!IsTakeEditable())
	{
		return FText::GetEmpty();
	}

	const UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	if (Editor && Editor->IsPlacementArmed())
	{
		return LOCTEXT("PlacementArmedHint", "Click in the viewport to add points to the end. Click on the path to add one between two points. Press Esc when you are done.");
	}

	return GetPathListVisibility() == EVisibility::Visible
		? FText::GetEmpty()
		: LOCTEXT("PlacementEmptyHint", "No points yet. Turn on Add Waypoints, then click in the viewport.");
}

FText STheatreWaypointPanel::GetRotationHintText() const
{
	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	UTheatreWaypointTake* Take = GetTake();
	if (!Editor || !Take)
	{
		return FText::GetEmpty();
	}

	const int32 SectionIndex = Editor->GetActiveSectionIndex();
	bool bAutoOrient = false;
	FRotator Offset = FRotator::ZeroRotator;
	Take->GetSectionOrientation(SectionIndex, bAutoOrient, Offset);

	if (bAutoOrient)
	{
		return LOCTEXT("FacePathHint", "Points the way it is travelling.");
	}
	if (Take->IsSectionKeepingTangentRelative(SectionIndex))
	{
		return LOCTEXT("TurnWithPathHint", "Keeps its current angle to the path as the path bends. For a new angle: switch off, rotate it, switch on.");
	}
	return LOCTEXT("KeepRotationHint", "Both off: keeps the rotation it was placed with.");
}

TSharedRef<SWidget> STheatreWaypointPanel::BuildRow(int32 WaypointIndex)
{
	// Times are read back through the take on every paint rather than cached, so a value edited
	// here and one changed elsewhere always agree.
	//
	// A row shows the travel that ARRIVES at its point. The take stores that time on the point the
	// travel leaves from, so this row reads and writes the previous waypoint's TravelTimeToNext.
	const int32 DepartureIndex = WaypointIndex - 1;

	auto GetTravel = [this, DepartureIndex]() -> TOptional<float>
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		UTheatreWaypointTake* Take = GetTake();
		const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
			? Take->GetWaypoints(Editor->GetActiveSectionIndex()) : nullptr;
		return (Waypoints && Waypoints->IsValidIndex(DepartureIndex))
			? TOptional<float>((*Waypoints)[DepartureIndex].TravelTimeToNext)
			: TOptional<float>();
	};

	// Path length over travel time. The curve moves at constant speed along each leg, so this is
	// the speed throughout the leg, not an average.
	auto GetSpeed = [this, DepartureIndex]() -> FText
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		UTheatreWaypointTake* Take = GetTake();
		const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
			? Take->GetWaypoints(Editor->GetActiveSectionIndex()) : nullptr;
		const FTheatreWaypointCurve* Curve = (Editor && Take) ? Take->GetCurve(Editor->GetActiveSectionIndex()) : nullptr;
		if (!Waypoints || !Curve || !Waypoints->IsValidIndex(DepartureIndex))
		{
			return FText::GetEmpty();
		}

		const float TravelTime = (*Waypoints)[DepartureIndex].TravelTimeToNext;
		if (TravelTime <= UE_KINDA_SMALL_NUMBER)
		{
			return LOCTEXT("InstantSpeed", "instant");
		}

		FNumberFormattingOptions SpeedFormat;
		SpeedFormat.MinimumFractionalDigits = 2;
		SpeedFormat.MaximumFractionalDigits = 2;

		const float MetresPerSecond = Curve->GetSegmentLength(DepartureIndex) / 100.f / TravelTime;
		return FText::AsNumber(MetresPerSecond, &SpeedFormat);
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

	auto SetTravel = [this, DepartureIndex](float NewValue)
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		if (UTheatreWaypointTake* Take = GetTake())
		{
			Take->SetWaypointTiming(Editor->GetActiveSectionIndex(), DepartureIndex, NewValue, -1.f);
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

	const bool bIsFirst = WaypointIndex == 0;

	auto IsBridge = [this, WaypointIndex]()
	{
		UTheatreWaypointEditorSubsystem* Editor = GetEditor();
		UTheatreWaypointTake* Take = GetTake();
		const TArray<FTheatreWaypoint>* Waypoints = (Editor && Take)
			? Take->GetWaypoints(Editor->GetActiveSectionIndex()) : nullptr;
		return Waypoints && Waypoints->IsValidIndex(WaypointIndex) && (*Waypoints)[WaypointIndex].bBridgePoint;
	};

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, ColumnGap, 0.f)
		[
			SNew(SBox)
			.WidthOverride(IndexColumnWidth)
			[
				SNew(STextBlock)
				.Text_Lambda([IsBridge, WaypointIndex]()
				{
					return IsBridge() ? LOCTEXT("BridgePointIndex", "B") : FText::AsNumber(WaypointIndex + 1);
				})
				.ToolTip(STheatreDetailTooltip::MakeText(TAttribute<FText>::CreateLambda([IsBridge]()
				{
					return IsBridge()
						? LOCTEXT("BridgePointTip", "Bridge Point: where this shot was split from the shot next to it. It keeps the path's original bend so the two shots join smoothly. Moving or turning it keeps that bend; removing it drops it.")
						: FText::GetEmpty();
				})))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			]
		]

		// Travel time is meaningless on the first waypoint - nothing comes before it to travel from -
		// so it says so instead of showing a box that cannot be used.
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, ColumnGap, 0.f)
		[
			SNew(SBox)
			.WidthOverride(TimeBoxWidth)
			[
				bIsFirst
				? StaticCastSharedRef<SWidget>(
					SNew(STextBlock)
					.Text(LOCTEXT("FirstPointTravel", "start"))
					.ToolTipText(LOCTEXT("FirstPointTravelTip", "The first point - the path starts here."))
					.Margin(FMargin(8.f, 0.f, 0.f, 0.f))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
				: StaticCastSharedRef<SWidget>(
					SNew(STheatreNumericBox<float>)
					.Width(TimeBoxWidth)
					.Height(RowHeight)
					.MinValue(0.f)
					.ToolTipText(LOCTEXT("TravelBoxTip", "Seconds to travel to this point from the previous one."))
					.Value_Lambda(GetTravel)
					.OnValueChanged_Lambda(SetTravel))
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 0.f, ColumnGap, 0.f)
		[
			SNew(STheatreNumericBox<float>)
			.Width(TimeBoxWidth)
			.Height(RowHeight)
			.MinValue(0.f)
			.ToolTipText(bIsFirst
				? LOCTEXT("FirstWaitBoxTip", "Seconds to wait here before setting off.")
				: LOCTEXT("WaitBoxTip", "Seconds to wait at this point once it arrives."))
			.Value_Lambda(GetWait)
			.OnValueChanged_Lambda(SetWait)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(SpeedColumnWidth)
			[
				SNew(STextBlock)
				.Text_Lambda(GetSpeed)
				.ToolTipText(LOCTEXT("SpeedTip", "How fast it travels to this point, in metres per second."))
				.Margin(FMargin(4.f, 0.f, 0.f, 0.f))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			]
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		[
			SNew(STheatreIconButton)
			.Width(RowHeight)
			.Height(RowHeight)
			.CornerRadius(6.f)
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Delete"))
			.bFlat(true)
			.IconSize(14.f)
			.IconColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			.ToolTipText(LOCTEXT("DeletePointTip", "Remove this point."))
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
		LOCTEXT("WaypointSummary", "{0} {0}|plural(one=point,other=points)  \u00B7  {1} s"),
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

void STheatreWaypointPanel::OnAutoOrientToggled(bool bIsToggled)
{
	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	if (UTheatreWaypointTake* Take = GetTake())
	{
		Take->SetSectionAutoOrient(Editor->GetActiveSectionIndex(), bIsToggled);
	}

	// Turning Along Path on turns Maintain Offset off.
	SyncAutoOrientButton();
}

void STheatreWaypointPanel::OnTangentRelativeToggled(bool bIsToggled)
{
	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	if (UTheatreWaypointTake* Take = GetTake())
	{
		Take->SetSectionKeepTangentRelative(Editor->GetActiveSectionIndex(), bIsToggled);
	}

	// The take can refuse the lock (no tangent yet), and turning it on turns Along Path off, so both
	// buttons re-read the take instead of trusting the click.
	SyncAutoOrientButton();
}

void STheatreWaypointPanel::SyncAutoOrientButton()
{
	if (!AutoOrientButton.IsValid())
	{
		return;
	}

	UTheatreWaypointEditorSubsystem* Editor = GetEditor();
	UTheatreWaypointTake* Take = GetTake();

	bool bAutoOrient = false;
	FRotator RotationOffset = FRotator::ZeroRotator;
	if (Editor && Take)
	{
		Take->GetSectionOrientation(Editor->GetActiveSectionIndex(), bAutoOrient, RotationOffset);
	}

	AutoOrientButton->SetToggled(bAutoOrient, false);

	if (TangentRelativeButton.IsValid())
	{
		const bool bTangentRelative = Editor && Take && Take->IsSectionKeepingTangentRelative(Editor->GetActiveSectionIndex());
		TangentRelativeButton->SetToggled(bTangentRelative, false);
	}
}

FReply STheatreWaypointPanel::OnCloseClicked()
{
	// Deselecting the section is what ends the session: the editor follows the timeline's selection.
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->ClearSectionSelection();
	}
	return FReply::Handled();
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
