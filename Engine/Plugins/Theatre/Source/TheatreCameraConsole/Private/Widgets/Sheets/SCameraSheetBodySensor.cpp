// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetBodySensor.h"

#include "CameraConsoleCameraAccess.h"
#include "CameraSensorDB.h"
#include "FTheatreAppStyle.h"
#include "TheatreCameraConsoleModule.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/STheatreOutlineRow.h"

#define LOCTEXT_NAMESPACE "SCameraSheetBodySensor"

void SCameraSheetBodySensor::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;

	AllBodies.Reset();
	for (const FCameraBodyEntry& Body : FTheatreCameraConsoleModule::Get().GetSensorCatalog())
	{
		AllBodies.Add(MakeShared<FCameraBodyEntry>(Body));
	}
	FilteredBodies = AllBodies;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
		[
			SAssignNew(BodySearchBox, SSearchBox)
			.HintText(LOCTEXT("SearchHint", "Search manufacturer / model"))
			.OnTextChanged(this, &SCameraSheetBodySensor::OnBodySearchChanged)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox)
			.HeightOverride(160.f)
			[
				SAssignNew(BodyListView, SListView<TSharedPtr<FCameraBodyEntry>>)
				.ListItemsSource(&FilteredBodies)
				.OnGenerateRow(this, &SCameraSheetBodySensor::OnGenerateBodyRow)
				.OnSelectionChanged(this, &SCameraSheetBodySensor::OnBodySelected)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ModeSectionLabel", "Sensor / Mode"))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(SBox)
			.MaxDesiredHeight(160.f)
			[
				SAssignNew(ModeListView, SListView<TSharedPtr<FCameraModeEntry>>)
				.ListItemsSource(&FilteredModes)
				.OnGenerateRow(this, &SCameraSheetBodySensor::OnGenerateModeRow)
				.OnSelectionChanged(this, &SCameraSheetBodySensor::OnModeSelected)
			]
		]
	];

	RebuildBodyList();
}

TSharedRef<ITableRow> SCameraSheetBodySensor::OnGenerateBodyRow(TSharedPtr<FCameraBodyEntry> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FCameraBodyEntry>>, OwnerTable)
		[
			SNew(STheatreOutlineRow)
			.Label(FText::FromString(Item.IsValid() ? FString::Printf(TEXT("%s %s"), *Item->Manufacturer, *Item->Model) : FString()))
		];
}

void SCameraSheetBodySensor::OnBodySelected(TSharedPtr<FCameraBodyEntry> Item, ESelectInfo::Type SelectInfo)
{
	SelectedBody = Item;
	RebuildModeList();
}

void SCameraSheetBodySensor::OnBodySearchChanged(const FText& NewText)
{
	RebuildBodyList();
}

void SCameraSheetBodySensor::RebuildBodyList()
{
	const FString Filter = BodySearchBox.IsValid() ? BodySearchBox->GetText().ToString() : FString();
	FilteredBodies.Reset();
	for (const TSharedPtr<FCameraBodyEntry>& Body : AllBodies)
	{
		if (Filter.IsEmpty()
			|| Body->Manufacturer.Contains(Filter)
			|| Body->Model.Contains(Filter))
		{
			FilteredBodies.Add(Body);
		}
	}
	if (BodyListView.IsValid())
	{
		BodyListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SCameraSheetBodySensor::OnGenerateModeRow(TSharedPtr<FCameraModeEntry> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	// pv (provenance) badge -- open string set, same mapping the disabled panel used.
	FLinearColor BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted");
	if (Item.IsValid())
	{
		if (Item->Provenance == TEXT("official")) BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent");
		else if (Item->Provenance == TEXT("derived")) BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary");
		else if (Item->Provenance == TEXT("mixed")) BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning");
	}

	static const FSlateBrush PillBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 4.f);

	return SNew(STableRow<TSharedPtr<FCameraModeEntry>>, OwnerTable)
		[
			SNew(STheatreOutlineRow)
			.Label(FText::FromString(Item.IsValid() ? Item->Name : FString()))
			.Trailing()
			[
				SNew(SBorder)
				.BorderImage(&PillBrush)
				.BorderBackgroundColor(BadgeColor.CopyWithNewOpacity(0.18f))
				.Padding(FMargin(6.f, 2.f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(Item.IsValid() ? Item->Provenance : FString()))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FSlateColor(BadgeColor))
				]
			]
		];
}

void SCameraSheetBodySensor::OnModeSelected(TSharedPtr<FCameraModeEntry> Item, ESelectInfo::Type SelectInfo)
{
	SelectedMode = Item;
	if (Item.IsValid())
	{
		CommitSensorMode(*Item);
	}
}

void SCameraSheetBodySensor::RebuildModeList()
{
	FilteredModes.Reset();
	if (SelectedBody.IsValid())
	{
		for (const FCameraModeEntry& Mode : SelectedBody->Modes)
		{
			FilteredModes.Add(MakeShared<FCameraModeEntry>(Mode));
		}
	}
	if (ModeListView.IsValid())
	{
		ModeListView->RequestListRefresh();
	}
}

void SCameraSheetBodySensor::CommitSensorMode(const FCameraModeEntry& Mode)
{
	// Live-actor write, exactly like the disabled panel's CommitSensorMode -- USD persistence still
	// happens via Commit Pose (a later phase), not here.
	if (UCineCameraComponent* Cine = GetCineCameraComponent(*State))
	{
		Cine->Filmback.SensorWidth = Mode.GateWidthMm;
		Cine->Filmback.SensorHeight = Mode.GateHeightMm;

		// Keeps the Letterbox toggle's "reveal more, don't stretch" fix correct if the sensor's
		// orientation (narrower vs. wider than the viewport) just changed -- see this function's
		// own comment for the full explanation. Harmless/inert while bConstrainAspectRatio is true.
		ApplyLetterboxAspectAxisConstraint(Cine);
	}

	if (State.IsValid())
	{
		State->SelectedSensorModeName = Mode.Name;
		if (SelectedBody.IsValid())
		{
			State->SelectedBodyId = FString::Printf(TEXT("%s %s"), *SelectedBody->Manufacturer, *SelectedBody->Model);
		}
	}
}

#undef LOCTEXT_NAMESPACE
