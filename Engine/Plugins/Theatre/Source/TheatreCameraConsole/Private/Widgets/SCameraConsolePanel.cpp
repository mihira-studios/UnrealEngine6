// Copyright Mihira Visual Labs Pvt Ltd.

// DISABLED (Camera Console viewfinder redesign) -- see the matching #if 0 banner comment in
// SCameraConsolePanel.h. Kept for revert; not part of the current build.
#if 0

#include "Widgets/SCameraConsolePanel.h"

#include "CameraSensorDB.h"
#include "Contexts/FCameraMenuNavContext.h"
#include "Contexts/FCameraTargetPickContext.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreCameraConsoleModule.h"
#include "TheatreCameraContextStack.h"
#include "Widgets/SCameraHudOverlay.h"

#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmBinding.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "TimelineObjects/TheatreCameraTake.h"
#include "TimelineObjects/TheatreVCamTake.h"
#include "Systems/VCamTheatreBridgeFunctionLibrary.h"

// Both of these are the PARALLEL task's files (task-prompt: "a parallel task is creating this
// exact header ... use these exact field names/signature, they are the fixed contract"). Neither
// exists on disk as of this pass -- see this file's report for the resulting compile-risk. Kept as
// two separate includes (not one) so a partial landing of the parallel task is still visible as
// exactly one missing file rather than a single opaque error.
#include "TakeMode/FTakeControlArbitration.h"
#include "Contexts/FCameraTakeRecordingContext.h"

#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplication.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/STheatreHeader.h"
#include "Widgets/STheatreSubHeaderStrip.h"
#include "Widgets/STheatreOutlineRow.h"
#include "Widgets/STheatreNumericBox.h"
#include "Widgets/STheatreSlider.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreToggleSwitch.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreHudBindingRow.h"

#define LOCTEXT_NAMESPACE "SCameraConsolePanel"

namespace
{
	FText ParamDisplayNameLocal(ELogicalParam Param)
	{
		switch (Param)
		{
		case ELogicalParam::Focus: return LOCTEXT("ParamFocus", "Focus");
		case ELogicalParam::Focal: return LOCTEXT("ParamFocal", "Focal");
		case ELogicalParam::SensorShiftH: return LOCTEXT("ParamSensorH", "Sensor H");
		case ELogicalParam::SensorShiftV: return LOCTEXT("ParamSensorV", "Sensor V");
		default: return FText::GetEmpty();
		}
	}

	// aspectRatio strings are "W:H" (Doc 18 §2); parses to a float ratio for the guide preview.
	TOptional<float> ParseAspectRatioString(const FString& Value)
	{
		FString Left, Right;
		if (!Value.Split(TEXT(":"), &Left, &Right))
		{
			return TOptional<float>();
		}
		const float W = FCString::Atof(*Left);
		const float H = FCString::Atof(*Right);
		if (H <= 0.f)
		{
			return TOptional<float>();
		}
		return W / H;
	}

	// Fix 4 (task-prompt): the Scene/Shot Design mode switch + Layers/Log buttons are a fixed
	// top-right viewport overlay mounted by FTheatreEditorModule as a raw
	// ITheatreViewportService::AddViewportOverlay call (TheatreEditor.cpp's ModeSwitchOverlayWidget
	// block), NOT a chip-dock panel or chip. That means it never participates in
	// ITheatreViewportService's reserved-region math -- GetDockPanelEdgeExtent/GetDockEdgeChromeExtent
	// only see panels/chips registered through RegisterDockPanel, so both answer 0 for this cluster
	// and there is genuinely no live API this panel can query for its footprint.
	//
	// These two constants duplicate that cluster's literal layout by hand (its wrapping SBox's
	// Padding top-inset of 12.f, plus the shared 30.f control height every child in it uses -- the
	// Layers/Log buttons' explicit Height(30.f) and BuildModeSwitch's STheatreToggleSwitch
	// .Height(30.f)). THIS WILL SILENTLY DRIFT if that cluster is resized in TheatreEditor.cpp without
	// a matching edit here; there is no shared constant or reserved-region API to prevent that. Cheap
	// to reverse (a two-way door -- just a pixel value), so recorded here rather than escalated; see
	// .crew/RUN-STATE-taskGH.md for the full finding and a compile-risk/runtime checkpoint to verify
	// the actual clearance visually.
	constexpr float ModeSwitchClusterTopInset = 12.f;
	constexpr float ModeSwitchClusterHeight = 30.f;

	// STheatreSlider drag-range constants (task-prompt: swap Pose X/Y/Z/Pitch/Yaw/Roll and Lens
	// Focal/Focus/Sensor-Shift-H/V from STheatreNumericBox<float> to STheatreSlider). Unlike the
	// numeric boxes these fields used before, a slider needs a FIXED bound to place its thumb, and
	// none of these fields had one anywhere: neither the current STheatreNumericBox call sites
	// below (all built with no .MinValue/.MaxValue), nor engine precedent (grepped
	// CineCameraComponent.h / CineCameraSettings.h -- CurrentFocalLength, ManualFocusDistance, and
	// Filmback.Sensor{Horizontal,Vertical}Offset all carry NO ClampMin/UIMin/UIMax metadata; the only
	// clamp anywhere near this is FCameraLensSettings::MinFocalLength/MaxFocalLength's ClampMin =
	// "0.001", which bounds a LENS ASSET's own definition, not this live-preview UI), nor this
	// module's own gamepad rig (FCameraLiveOperationContext adds Pan/Tilt/Roll deltas with no clamp
	// at all -- it's a free-look rig). Every value below is therefore a genuine judgment call, not a
	// restatement of an existing bound -- see .crew/RUN-STATE-taskI.md for the full rationale.
	//
	// CORRECTED: the original PoseLocationRangeCm was a fixed, absolute +/-100m window centred on
	// world-space ZERO. That materialized exactly the risk its own comment predicted -- a camera at
	// ~21000cm (well outside any fixed window that also needs to be small enough to give useful drag
	// precision near the origin) clamped to the window's edge on first touch and "zapped" there.
	// Position now uses a window that RE-CENTRES on the axis's own current value (see
	// GetLocationSliderAnchor) instead of a fixed global bound, so the slider is always usable at any
	// scene scale. PoseLocationHalfWindowCm is now the half-width of that re-centring window, not an
	// absolute limit -- still a disclosed judgment call (no existing convention to anchor a "nice
	// increment" size to), just a smaller one now that it only has to cover a single nudge rather than
	// the whole scene.
	//
	// UPDATED: Dolly/Truck/Pedestal (formerly raw X/Y/Z) are logical offsets along camera-relative
	// directions, not world coordinates -- see PoseAxisValue's declaration in the header for why
	// GetLocationComponent can no longer just read back CameraActor->GetActorLocation().
	constexpr float PoseLocationHalfWindowCm = 250.f;  // +/-2.5m per nudge -- re-centres past that, see below
	constexpr float PosePitchRangeDeg = 90.f;       // +/-90 deg: standard cine tilt-up/down convention (>90 is upside-down, not a useful slider position)
	constexpr float PoseYawRollRangeDeg = 180.f;    // +/-180 deg: full pan/dutch-angle convention, matches FRotator's own normalized range
	constexpr float LensFocalMinMm = 4.f;           // wide end of practical cine primes/zooms
	constexpr float LensFocalMaxMm = 300.f;         // long end; a 4-1000mm span (sometimes quoted as "the" UE range) would squeeze the common 24-70mm normal range to a sliver
	constexpr float LensFocusDistanceMaxCm = 3000.f; // 30m; covers most narrative focus-pull blocking -- beyond that, use Pick Target/tracking instead of a manual slider
	constexpr float LensSensorShiftRangeMm = 15.f;   // +/-15mm; matches real shift-lens mechanical travel (~11-17mm), independent of the selected sensor's own gate size
}

void SCameraConsolePanel::Construct(const FArguments& InArgs)
{
	AllBodies.Reset();
	for (const FCameraBodyEntry& Body : FTheatreCameraConsoleModule::Get().GetSensorCatalog())
	{
		AllBodies.Add(MakeShared<FCameraBodyEntry>(Body));
	}
	FilteredBodies = AllBodies;

	// Fix 4 (task-prompt): this panel docks on the Right edge with no vertical inset of its own
	// (FTheatreCameraConsoleModule::OpenConsoleForCamera's Desc has PanelSize=0, and a Right-edge
	// chip-dock float is VAlign_Fill per STheatreChipDock.cpp's FloatVAlign -- it spans the full
	// viewport height), so its opaque background was painting straight over the top-right mode
	// switch/Layers/Log cluster. That cluster is composited INSIDE the viewport widget itself
	// (STheatreViewport::AddOverlayWidget), a layer strictly BELOW every chip-dock panel float by
	// construction -- so there is no Z-order lever on this side either. The fix reserves the same
	// rectangle as an empty, SelfHitTestInvisible gap at the top of this panel's own content instead,
	// so the panel's card starts below the cluster and never paints or hit-tests over it.
	const float TopClearance = []() -> float
	{
		float Clearance = ModeSwitchClusterTopInset + ModeSwitchClusterHeight;
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			Clearance += ViewportService->GetDockChromeGap(); // stay flush with the dock's own float-spacing unit
		}
		return Clearance;
	}();

	ChildSlot
	[
		SNew(SBorder)
		.Padding(0.f)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STheatreHeader)
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Camera"))
				.Title(LOCTEXT("PanelTitle", "Camera Console"))
				.OnHideClicked(this, &SCameraConsolePanel::OnHideClicked)
				// "Close" + X, not the default "Hide" + chevron: this button closes the console
				// outright rather than collapsing it into a drawer tab (see OnHideClicked).
				.HideLabel(LOCTEXT("ClosePanel", "Close"))
				.HideIcon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
			]
			// Camera prim path moved OUT of the header's own Subtitle and into its own strip below:
			// the path can run long, and as the header's LEFT (title) region it was AutoWidth --
			// pushing wide enough to shove the RIGHT region's Close button past the panel's fixed
			// 378px width, off-screen. This strip is FillWidth on its own row, so a long path just
			// clips/ellipses in place instead of fighting the header's other regions for space.
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STheatreSubHeaderStrip)
				.Title_Lambda([this]() { return FText::FromString(CameraPrimPath); })
			]
			// Tab restructure (task-prompt section 1): 3 tab-header buttons drive a 3-way
			// SWidgetSwitcher, replacing the old single SScrollBox-of-five. Each header is
			// the shared segmented-button swap (see MakeSegmentedButton's comment) so the
			// active tab reads as accent-filled without fighting STheatreIconButton's
			// construction-time-only DefaultBtnColor.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 2.f, 0.f)
				[
					MakeSegmentedButton(
						LOCTEXT("TabBodySensor", "Body & Sensor"),
						TAttribute<bool>::CreateLambda([this]() { return ActiveTabIndex == 0; }),
						FOnClicked::CreateSP(this, &SCameraConsolePanel::OnTabHeaderClicked, 0))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).Padding(2.f, 0.f)
				[
					MakeSegmentedButton(
						LOCTEXT("TabLensPose", "Lens & Pose"),
						TAttribute<bool>::CreateLambda([this]() { return ActiveTabIndex == 1; }),
						FOnClicked::CreateSP(this, &SCameraConsolePanel::OnTabHeaderClicked, 1))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).Padding(2.f, 0.f, 0.f, 0.f)
				[
					MakeSegmentedButton(
						LOCTEXT("TabGuides", "Guides"),
						TAttribute<bool>::CreateLambda([this]() { return ActiveTabIndex == 2; }),
						FOnClicked::CreateSP(this, &SCameraConsolePanel::OnTabHeaderClicked, 2))
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex_Lambda([this]() { return ActiveTabIndex; })
				+ SWidgetSwitcher::Slot()
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						BuildBodySection()
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						BuildSensorModeSection()
					]
				]
				+ SWidgetSwitcher::Slot()
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()[BuildLensSection()]
					+ SScrollBox::Slot()[BuildPoseSection()]
					+ SScrollBox::Slot()[BuildAddTakeSection()]
				]
				+ SWidgetSwitcher::Slot()
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()[BuildGuidesSection()]
				]
			]
		]
	];
}

// ============================================================
// Read path (Doc 16 §3.1)
// ============================================================

void SCameraConsolePanel::SetCamera(AActor* InCameraActor, const FString& InPrimPath, TSharedRef<FCameraConsoleState> InState)
{
	CameraActor = InCameraActor;
	CameraPrimPath = InPrimPath;
	State = InState;

	// Fresh camera, fresh dolly/truck/pedestal track -- these are logical offsets, not world
	// coordinates, so they don't carry over from whatever camera this panel was previously bound to.
	PoseAxisValue[0] = PoseAxisValue[1] = PoseAxisValue[2] = 0.f;
	LocationSliderAnchor[0] = LocationSliderAnchor[1] = LocationSliderAnchor[2] = 0.f;

	TSharedRef<FTheatreUsdStageVm> Store = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();
	CameraNodeId = Store->ResolveByPath(InPrimPath);

	VmBinding = Store->CreateBinding(FName(TEXT("CameraConsolePanel")));
	VmBinding->OnBatch().AddSP(SharedThis(this), &SCameraConsolePanel::OnStoreBatch);

	RebuildBodyList();
	RebuildModeList();
}

void SCameraConsolePanel::OnStoreBatch(const TheatreVm::FBatch& Batch)
{
	RefreshFromStore();
}

void SCameraConsolePanel::RefreshFromStore()
{
	if (!VmBinding.IsValid())
	{
		return;
	}
	const TSharedPtr<FTheatreUsdStageVm> Store = VmBinding->GetStore();
	if (!Store.IsValid())
	{
		return;
	}
	if (!Store->FindNode(CameraNodeId))
	{
		// The prim behind this panel disappeared (delete/rename/resync). Doc 16 §3.1: close or
		// re-title accordingly -- re-titling via the Subtitle binding already reads CameraPrimPath
		// live; closing the dock panel itself is the module's call (OpenConsoleForCamera reopens
		// cleanly next time), so this panel just stops trying to act on a dead node.
		CameraNodeId = TheatreVm::InvalidNodeId;
	}
}

ACineCameraActor* SCameraConsolePanel::GetCineCameraActor() const
{
	return Cast<ACineCameraActor>(CameraActor.Get());
}

bool SCameraConsolePanel::IsGamepadAttached() const
{
	const TSharedPtr<GenericApplication> PlatformApp = FSlateApplication::Get().GetPlatformApplication();
	return PlatformApp.IsValid() && PlatformApp->IsGamepadAttached();
}

// ============================================================
// Body section (Doc 16 §3.1, §5.3)
// ============================================================

TSharedRef<SWidget> SCameraConsolePanel::BuildBodySection()
{
	return SNew(SBox)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STheatreSubHeaderStrip)
				.Title(LOCTEXT("BodySection", "Body"))
				.Trailing()
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.Width(0.f)
					.Height(0.f)
					.Label(LOCTEXT("BrowseWithController", "D-Pad Browse"))
					// Overlay-stacking guard (task-prompt: Add-Take section's arm-gate note, applied here
					// too). NOT a bare CanPushNewOverlay() call: that would disable this exact button the
					// instant it pushes its OWN FCameraMenuNavContext, since IsOverlayActiveForCamera can't
					// tell "my own overlay" from "someone else's" -- which would permanently lock the toggle
					// on with no way to click it back off. The ActiveMenuNavContext.IsValid() exception
					// keeps this button clickable to pop itself; it still goes fully inert to a DIFFERENT
					// overlay (Pick Target, an armed take) exactly as the guard intends.
					.IsEnabled_Lambda([this]() { return ActiveMenuNavContext.IsValid() || CanPushNewOverlay(); })
					.OnClicked(this, &SCameraConsolePanel::ToggleControllerBrowse)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SAssignNew(BodySearchBox, SSearchBox)
				.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("Theatre.SearchBox"))
				.HintText(LOCTEXT("BodySearchHint", "Search manufacturer / model"))
				.OnTextChanged(this, &SCameraConsolePanel::OnBodySearchChanged)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(160.f)
				[
					SAssignNew(BodyListView, SListView<TSharedPtr<FCameraBodyEntry>>)
					.ListItemsSource(&FilteredBodies)
					.OnGenerateRow(this, &SCameraConsolePanel::OnGenerateBodyRow)
					.OnSelectionChanged(this, &SCameraConsolePanel::OnBodySelected)
				]
			]
		];
}

TSharedRef<ITableRow> SCameraConsolePanel::OnGenerateBodyRow(TSharedPtr<FCameraBodyEntry> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FCameraBodyEntry>>, OwnerTable)
		[
			SNew(STheatreOutlineRow)
			.Label(FText::FromString(Item.IsValid() ? FString::Printf(TEXT("%s %s"), *Item->Manufacturer, *Item->Model) : FString()))
		];
}

void SCameraConsolePanel::OnBodySelected(TSharedPtr<FCameraBodyEntry> Item, ESelectInfo::Type SelectInfo)
{
	SelectedBody = Item;
	RebuildModeList();
}

void SCameraConsolePanel::OnBodySearchChanged(const FText& NewText)
{
	RebuildBodyList();
}

void SCameraConsolePanel::RebuildBodyList()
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

FReply SCameraConsolePanel::ToggleControllerBrowse()
{
	if (!CameraActor.IsValid())
	{
		return FReply::Handled();
	}

	if (ActiveMenuNavContext.IsValid())
	{
		FTheatreCameraConsoleModule::Get().PopOverlayContext(CameraActor.Get());
		ActiveMenuNavContext.Reset();
		return FReply::Handled();
	}

	if (!IsGamepadAttached() || !State.IsValid())
	{
		return FReply::Handled();
	}

	ActiveMenuNavContext = MakeShared<FCameraMenuNavContext>(CameraActor.Get(), State.ToSharedRef(), CameraNodeId,
		&FTheatreCameraConsoleModule::Get().GetSensorCatalog());
	ActiveMenuNavContext->OnClosed.BindLambda([this]() { ActiveMenuNavContext.Reset(); });

	FTheatreCameraConsoleModule::Get().PushOverlayContext(CameraActor.Get(), ActiveMenuNavContext.ToSharedRef());
	return FReply::Handled();
}

// ============================================================
// Sensor / Mode section (Doc 16 §3.2, §5.3)
// ============================================================

TSharedRef<SWidget> SCameraConsolePanel::BuildSensorModeSection()
{
	return SNew(SBox)
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STheatreSubHeaderStrip)
				.Title(LOCTEXT("SensorModeSection", "Sensor / Mode"))
			]
			+SVerticalBox::Slot()
			.MaxHeight(160.f)
			[
				// Empty-state (task-prompt section 3): FilteredModes naturally empties out via
				// RebuildModeList() whenever SelectedBody->Modes.Num() == 0 -- no change to that
				// population logic, only to what renders when the result is empty. List-population
				// internals (OnGenerateModeRow/OnModeSelected/RebuildModeList) are unchanged.
				SNew(SWidgetSwitcher)
				.WidgetIndex_Lambda([this]() { return FilteredModes.Num() > 0 ? 0 : 1; })
				+ SWidgetSwitcher::Slot()
				[
					SAssignNew(ModeListView, SListView<TSharedPtr<FCameraModeEntry>>)
					.ListItemsSource(&FilteredModes)
					.OnGenerateRow(this, &SCameraConsolePanel::OnGenerateModeRow)
					.OnSelectionChanged(this, &SCameraConsolePanel::OnModeSelected)
				]
				+ SWidgetSwitcher::Slot()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("NoSensorModes", "No compatible sensor modes"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
					.Justification(ETextJustify::Center)
					.Visibility(EVisibility::HitTestInvisible) // non-interactive per task-prompt
				]
			]
		];
}

TSharedRef<ITableRow> SCameraConsolePanel::OnGenerateModeRow(TSharedPtr<FCameraModeEntry> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	// pv (provenance) badge -- open string set (Doc 18 §1.2), mapped per Doc 16 §5.3's table with a
	// muted fallback for anything outside the three observed values.
	FLinearColor BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted");
	if (Item.IsValid())
	{
		if (Item->Provenance == TEXT("official")) BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent");
		else if (Item->Provenance == TEXT("derived")) BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary");
		else if (Item->Provenance == TEXT("mixed")) BadgeColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning");
	}

	// A rounded white brush tinted via BorderBackgroundColor per row -- avoids baking a per-row
	// FSlateBrush that would need to outlive this function call (FTheatreAppStyle::MakeRoundedBrush
	// returns by value); the pill's OWN color comes from BorderBackgroundColor, not the brush.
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

void SCameraConsolePanel::OnModeSelected(TSharedPtr<FCameraModeEntry> Item, ESelectInfo::Type SelectInfo)
{
	SelectedMode = Item;
	if (Item.IsValid())
	{
		CommitSensorMode(*Item);
	}
}

void SCameraConsolePanel::RebuildModeList()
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

void SCameraConsolePanel::CommitSensorMode(const FCameraModeEntry& Mode)
{
	// CORRECTED (task-prompt, overrules Doc 16 §3.2's "corrected" reading, which was itself the live
	// bug this pass fixes): a Body/Sensor-Mode pick must land on the LIVE ACTOR -- exactly the same
	// shape as every other Lens-section control (OnFocalLengthChanged, OnSensorShiftHChanged, ...) --
	// not go straight to USD via Store->RequestSetCameraIntrinsics. The old path bypassed
	// UCineCameraComponent entirely, so selecting a mode never visibly changed anything on the camera.
	// Persisting this to USD is Commit Pose's job (OnCommitPoseClicked), which already reads
	// Filmback.SensorWidth/SensorHeight back into horizontal_aperture_mm/vertical_aperture_mm -- same
	// keys used here previously -- so only this live-preview half was actually broken.
	if (UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr)
	{
		Cine->Filmback.SensorWidth = Mode.GateWidthMm;
		Cine->Filmback.SensorHeight = Mode.GateHeightMm;
	}
}

// ============================================================
// Lens section (Doc 16 §3 item 3, §5.4)
// ============================================================

TSharedRef<SWidget> SCameraConsolePanel::BuildLensSection()
{
	auto MakeChannelGlyphRow = [this](ELogicalParam Param) -> TSharedRef<SWidget>
	{
		return SNew(STheatreHudBindingRow)
			.bCompact(true)
			.GlyphText_Lambda([this, Param]() { return GetChannelGlyphForParam(Param); })
			.AssignedLabel_Lambda([Param]() { return ParamDisplayNameLocal(Param); })
			.bHeld_Lambda([this, Param]() { return IsParamHeld(Param); });
	};

	return SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STheatreSubHeaderStrip).Title(LOCTEXT("LensSection", "Lens"))
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STheatreSlider)
					.Label(LOCTEXT("LensFocal", "Focal (mm)"))
					.MinValue(LensFocalMinMm)
					.MaxValue(LensFocalMaxMm)
					.InSliderColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))
					.Value_Lambda([this]() { return GetFocalLength().Get(0.f); })
					.OnValueChanged(this, &SCameraConsolePanel::OnFocalLengthChanged)
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(6.f, 0.f)
				[
					MakeChannelGlyphRow(ELogicalParam::Focal)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				// F-stop stays a plain numeric box -- not one of the fields task-prompt asked to
				// swap (Focal/Focus/Sensor-Shift-H/V only), and its picker-driven values (typically
				// the lens's own discrete stop set) don't map onto a continuous drag range.
				SNew(STheatreNumericBox<float>)
				.Value_Lambda([this]() { return GetFStop(); })
				.OnValueChanged(this, &SCameraConsolePanel::OnFStopChanged)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STheatreSlider)
					.Label(LOCTEXT("LensFocus", "Focus (cm)"))
					.MinValue(0.f)
					.MaxValue(LensFocusDistanceMaxCm)
					.StepSize(10.f)
					.InSliderColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))
					.Value_Lambda([this]() { return GetFocusDistanceCm().Get(0.f); })
					.OnValueChanged(this, &SCameraConsolePanel::OnFocusDistanceChanged)
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(6.f, 0.f)
				[
					MakeChannelGlyphRow(ELogicalParam::Focus)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STheatreSlider)
					.Label(LOCTEXT("LensSensorShiftH", "Sensor Shift H (mm)"))
					.MinValue(-LensSensorShiftRangeMm)
					.MaxValue(LensSensorShiftRangeMm)
					.StepSize(0.5f)
					.InSliderColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))
					.Value_Lambda([this]() { return GetSensorShiftH().Get(0.f); })
					.OnValueChanged(this, &SCameraConsolePanel::OnSensorShiftHChanged)
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(6.f, 0.f)
				[
					MakeChannelGlyphRow(ELogicalParam::SensorShiftH)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STheatreSlider)
					.Label(LOCTEXT("LensSensorShiftV", "Sensor Shift V (mm)"))
					.MinValue(-LensSensorShiftRangeMm)
					.MaxValue(LensSensorShiftRangeMm)
					.StepSize(0.5f)
					.InSliderColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))
					.Value_Lambda([this]() { return GetSensorShiftV().Get(0.f); })
					.OnValueChanged(this, &SCameraConsolePanel::OnSensorShiftVChanged)
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(6.f, 0.f)
				[
					MakeChannelGlyphRow(ELogicalParam::SensorShiftV)
				]
			]
		];
}

FText SCameraConsolePanel::GetChannelGlyphForParam(ELogicalParam Param) const
{
	if (!State.IsValid())
	{
		return FText::GetEmpty();
	}
	for (const auto& Pair : State->Assignment)
	{
		if (Pair.Value == Param)
		{
			switch (Pair.Key)
			{
			case EPhysicalChannel::LS_X: return LOCTEXT("GlyphLSX", "LS ◄►");
			case EPhysicalChannel::LS_Y: return LOCTEXT("GlyphLSY", "LS ▲▼");
			case EPhysicalChannel::RS_X: return LOCTEXT("GlyphRSX", "RS ◄►");
			case EPhysicalChannel::RS_Y: return LOCTEXT("GlyphRSY", "RS ▲▼");
			case EPhysicalChannel::LT: return LOCTEXT("GlyphLT", "LT");
			case EPhysicalChannel::RT: return LOCTEXT("GlyphRT", "RT");
			}
		}
	}
	return FText::GetEmpty();
}

bool SCameraConsolePanel::IsParamHeld(ELogicalParam Param) const
{
	return State.IsValid() && State->HeldParams.Contains(Param);
}

TOptional<float> SCameraConsolePanel::GetFocalLength() const
{
	const UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr;
	return Cine ? TOptional<float>(Cine->CurrentFocalLength) : TOptional<float>();
}

void SCameraConsolePanel::OnFocalLengthChanged(float NewValue)
{
	if (UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr)
	{
		Cine->SetCurrentFocalLength(NewValue);
	}
}

TOptional<float> SCameraConsolePanel::GetFStop() const
{
	const UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr;
	return Cine ? TOptional<float>(Cine->CurrentAperture) : TOptional<float>();
}

void SCameraConsolePanel::OnFStopChanged(float NewValue)
{
	if (UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr)
	{
		Cine->SetCurrentAperture(NewValue);
	}
}

TOptional<float> SCameraConsolePanel::GetFocusDistanceCm() const
{
	const UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr;
	return Cine ? TOptional<float>(Cine->FocusSettings.ManualFocusDistance) : TOptional<float>();
}

void SCameraConsolePanel::OnFocusDistanceChanged(float NewValue)
{
	if (UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr)
	{
		Cine->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
		Cine->FocusSettings.ManualFocusDistance = FMath::Max(0.f, NewValue);
	}
}

TOptional<float> SCameraConsolePanel::GetSensorShiftH() const
{
	const UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr;
	return Cine ? TOptional<float>(Cine->Filmback.SensorHorizontalOffset) : TOptional<float>();
}

void SCameraConsolePanel::OnSensorShiftHChanged(float NewValue)
{
	if (UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr)
	{
		Cine->Filmback.SensorHorizontalOffset = NewValue;
	}
}

TOptional<float> SCameraConsolePanel::GetSensorShiftV() const
{
	const UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr;
	return Cine ? TOptional<float>(Cine->Filmback.SensorVerticalOffset) : TOptional<float>();
}

void SCameraConsolePanel::OnSensorShiftVChanged(float NewValue)
{
	if (UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr)
	{
		Cine->Filmback.SensorVerticalOffset = NewValue;
	}
}

// ============================================================
// Pose section (Doc 16 §3 item 4, §5.4)
// ============================================================

TSharedRef<SWidget> SCameraConsolePanel::BuildPoseSection()
{
	// STheatreSlider renders its own [Label ... value] row (matching the reference artifact's Sld
	// composition), so these no longer need a separate STextBlock label alongside the control --
	// the widget swap absorbs that row instead of duplicating it.
	auto MakeLocRow = [this](int32 Axis, const FText& Label)
	{
		return SNew(STheatreSlider)
			.Label(Label)
			.MinValue_Lambda([this, Axis]() { return GetLocationSliderAnchor(Axis) - PoseLocationHalfWindowCm; })
			.MaxValue_Lambda([this, Axis]() { return GetLocationSliderAnchor(Axis) + PoseLocationHalfWindowCm; })
			.StepSize(10.f)
			.InSliderColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))
			.Value_Lambda([this, Axis]() { return GetLocationComponent(Axis).Get(0.f); })
			.OnValueChanged_Lambda([this, Axis](float V) { OnLocationComponentChanged(V, Axis); });
	};
	auto MakeRotRow = [this](int32 Axis, const FText& Label)
	{
		// Axis: 0=Pitch (+/-90, cine tilt convention), 1=Yaw, 2=Roll (both +/-180).
		const float RangeDeg = (Axis == 0) ? PosePitchRangeDeg : PoseYawRollRangeDeg;
		return SNew(STheatreSlider)
			.Label(Label)
			.MinValue(-RangeDeg)
			.MaxValue(RangeDeg)
			.InSliderColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Warning"))
			.Value_Lambda([this, Axis]() { return GetRotationComponent(Axis).Get(0.f); })
			.OnValueChanged_Lambda([this, Axis](float V) { OnRotationComponentChanged(V, Axis); });
	};

	return SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STheatreSubHeaderStrip).Title(LOCTEXT("PoseSection", "Pose"))
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[MakeLocRow(0, LOCTEXT("LocDolly", "Dolly"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[MakeLocRow(1, LOCTEXT("LocTruck", "Truck"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[MakeLocRow(2, LOCTEXT("LocPedestal", "Pedestal"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[MakeRotRow(0, LOCTEXT("RotPitch", "Pitch"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[MakeRotRow(1, LOCTEXT("RotYaw", "Yaw"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)[MakeRotRow(2, LOCTEXT("RotRoll", "Roll"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 2.f)[SNew(SSeparator)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return GetAimReadoutText(); })
				.ColorAndOpacity_Lambda([this]() { return GetAimReadoutColor(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(50.f).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.Label(LOCTEXT("PickTarget", "Pick Target..."))
					// Overlay-stacking guard (task-prompt): unlike D-Pad Browse, this button has no
					// existing self-toggle-off path (OnPickTargetClicked always pushes a fresh
					// FCameraTargetPickContext), so the plain guard is safe here with no self-lock risk.
					.IsEnabled_Lambda([this]() { return CanPushNewOverlay(); })
					.OnClicked(this, &SCameraConsolePanel::OnPickTargetClicked)
				]
				+ SHorizontalBox::Slot().FillWidth(50.f).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.Label(LOCTEXT("DisableTracking", "Disable Tracking"))
					.OnClicked(this, &SCameraConsolePanel::OnDisableTrackingClicked)
				]
			]
		];
}

TOptional<float> SCameraConsolePanel::GetLocationComponent(int32 Axis) const
{
	if (!CameraActor.IsValid())
	{
		return TOptional<float>();
	}
	return PoseAxisValue[Axis];
}

void SCameraConsolePanel::OnLocationComponentChanged(float NewValue, int32 Axis)
{
	if (!CameraActor.IsValid())
	{
		return;
	}
	const float Delta = NewValue - PoseAxisValue[Axis];
	PoseAxisValue[Axis] = NewValue;

	// Yaw-only basis: Pitch and Roll are deliberately dropped so Dolly/Truck stay on the horizontal
	// plane no matter how the camera is tilted or dutched. Pedestal (world +Z) doesn't need it at all
	// -- a yaw-only rotation's up axis is always world up.
	FVector Direction;
	if (Axis == 2)
	{
		Direction = FVector::UpVector;
	}
	else
	{
		const FQuat YawOnly = FRotator(0.f, CameraActor->GetActorRotation().Yaw, 0.f).Quaternion();
		Direction = (Axis == 0) ? YawOnly.GetForwardVector() : YawOnly.GetRightVector();
	}
	CameraActor->SetActorLocation(CameraActor->GetActorLocation() + Direction * Delta);
	FTheatreCameraConsoleModule::Get().NotifyCameraMovedByConsole(CameraActor.Get());
}

float SCameraConsolePanel::GetLocationSliderAnchor(int32 Axis) const
{
	const float Current = GetLocationComponent(Axis).Get(LocationSliderAnchor[Axis]);
	// Re-anchor once the current value reaches (or has already passed, e.g. a typed exact value, or
	// the anchor's stale default of 0 on the very first evaluation) the edge of the existing window --
	// not every frame -- so the window stays fixed while a drag is comfortably inside it (normal
	// slider feel: the thumb visibly moves away from center as you drag) and only jumps to re-centre
	// when you'd otherwise run out of room, giving effectively unbounded travel in either direction
	// without ever clamping against a fixed absolute limit.
	if (FMath::Abs(Current - LocationSliderAnchor[Axis]) >= PoseLocationHalfWindowCm)
	{
		LocationSliderAnchor[Axis] = Current;
	}
	return LocationSliderAnchor[Axis];
}

TOptional<float> SCameraConsolePanel::GetRotationComponent(int32 Axis) const
{
	if (!CameraActor.IsValid())
	{
		return TOptional<float>();
	}
	const FRotator Rot = CameraActor->GetActorRotation();
	return Axis == 0 ? Rot.Pitch : (Axis == 1 ? Rot.Yaw : Rot.Roll);
}

void SCameraConsolePanel::OnRotationComponentChanged(float NewValue, int32 Axis)
{
	if (!CameraActor.IsValid())
	{
		return;
	}
	FRotator Rot = CameraActor->GetActorRotation();
	if (Axis == 0) Rot.Pitch = NewValue;
	else if (Axis == 1) Rot.Yaw = NewValue;
	else Rot.Roll = NewValue;
	CameraActor->SetActorRotation(Rot);
	FTheatreCameraConsoleModule::Get().NotifyCameraMovedByConsole(CameraActor.Get());
}

bool SCameraConsolePanel::IsRecording() const
{
	return UTheatreCameraTake::bIsRecording() || UTheatreVCamTake::IsRecording();
}

FReply SCameraConsolePanel::OnCommitPoseClicked()
{
	if (!CameraActor.IsValid() || CameraNodeId == TheatreVm::InvalidNodeId || IsRecording())
	{
		return FReply::Handled();
	}

	// CORRECTION applied here (task-prompt, overrides Doc 16 §1's literal text): commit through
	// Store->RequestSetTransform/RequestSetCameraIntrinsics (Task E's ops), not
	// UTheatreStatics::TheatreExecutePythonCmd directly.
	const FVector Location = CameraActor->GetActorLocation();
	const FQuat Rotation = CameraActor->GetActorRotation().Quaternion();

	TSharedRef<FTheatreUsdStageVm> Store = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();
	Store->RequestSetTransform(CameraNodeId, Location, Rotation);

	if (const UCineCameraComponent* Cine = GetCineCameraActor() ? GetCineCameraActor()->GetCineCameraComponent() : nullptr)
	{
		TMap<FString, float> Intrinsics;
		Intrinsics.Add(TEXT("focal_mm"), Cine->CurrentFocalLength);
		Intrinsics.Add(TEXT("f_stop"), Cine->CurrentAperture);
		Intrinsics.Add(TEXT("focus_distance_cm"), Cine->FocusSettings.ManualFocusDistance);
		// horizontal_aperture_mm / vertical_aperture_mm (from Filmback.SensorWidth/SensorHeight) --
		// this is the read-back Fix 3 (task-prompt) asked for: without it, CommitSensorMode's now
		// actor-local Body/Sensor-Mode write would visibly change the camera but silently fail to
		// persist here. Verified already present when this pass started; left as-is, not re-added.
		Intrinsics.Add(TEXT("horizontal_aperture_mm"), Cine->Filmback.SensorWidth);
		Intrinsics.Add(TEXT("vertical_aperture_mm"), Cine->Filmback.SensorHeight);
		Store->RequestSetCameraIntrinsics(CameraNodeId, Intrinsics);
	}

	// Commit Pose is purely the panel's "I'm done, save this" gesture -- it does NOT close the
	// console (the header's own Hide button is the close affordance; see OnHideClicked), so
	// iterating on a pose is repeated Commit-Pose clicks with the console staying open throughout.
	return FReply::Handled();
}

FText SCameraConsolePanel::GetAimReadoutText() const
{
	if (State.IsValid() && State->bEnableLookAtTracking)
	{
		return FText::Format(LOCTEXT("AimTracking", "TRACKING -> {0}"), FText::FromString(State->TrackingTargetDescription));
	}
	return LOCTEXT("AimManual", "MANUAL");
}

FSlateColor SCameraConsolePanel::GetAimReadoutColor() const
{
	const bool bTracking = State.IsValid() && State->bEnableLookAtTracking;
	return FSlateColor(FTheatreAppStyle::Get().GetColor(bTracking ? "Theatre.Colours.Accent" : "Theatre.Colours.TextSecondary"));
}

FReply SCameraConsolePanel::OnHideClicked()
{
	// CLOSES the console -- unlike the Outliner/Timeline/Asset Library's Hide button, there is no
	// minimized/restore chip to fall back into (BuildCameraConsolePanel registers this panel with
	// bRegisterChip=false; it is opened exclusively from an outliner row). Reopening means picking
	// the camera again.
	//
	// Just flips the dock panel closed; FTheatreCameraConsoleModule's WatchForConsoleClose ticker
	// (already running since the console opened -- see BeginConsolePilot) detects the close on its
	// next tick and un-pilots the camera + restores whatever Game View state preceded the console
	// (see RestoreConsolePilot), so hitting this also exits Game Mode with no extra call needed here.
	//
	// The Id is hardcoded rather than referencing FTheatreCameraConsoleModule::ConsoleDockPanelId
	// (which is private to that module) -- mirrors STheatreAssetLibrary::OnHideClicked's identical
	// choice. Must stay in sync with ConsoleDockPanelId's value in TheatreCameraConsoleModule.cpp.
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetDockPanelOpen(FName(TEXT("TheatreCameraConsole")), false);
	}
	return FReply::Handled();
}

FReply SCameraConsolePanel::OnPickTargetClicked()
{
	if (!CameraActor.IsValid() || !State.IsValid())
	{
		return FReply::Handled();
	}

	// Doc 15 §3: entered from the console panel only; defaults to Track Prim, the operator's
	// segmented control (not built out further in this pass -- see .crew/RUN-STATE-taskB.md) would
	// switch ETargetPickMode before this push in a fuller build.
	TSharedRef<FCameraTargetPickContext> Ctx = MakeShared<FCameraTargetPickContext>(
		CameraActor.Get(), State.ToSharedRef(), ETargetPickMode::TrackPrim);
	FTheatreCameraConsoleModule::Get().PushOverlayContext(CameraActor.Get(), Ctx);
	return FReply::Handled();
}

FReply SCameraConsolePanel::OnDisableTrackingClicked()
{
	if (ACineCameraActor* Cine = GetCineCameraActor())
	{
		Cine->LookatTrackingSettings.bEnableLookAtTracking = false;
	}
	if (State.IsValid())
	{
		State->bEnableLookAtTracking = false;
		State->TrackingTargetDescription.Empty();
	}
	return FReply::Handled();
}

// ============================================================
// Segmented-choice helpers shared by the tab headers, the Add-Take section's VCam/Controller
// choice and axis picker, and its two lock-toggle rows (task-prompt).
// ============================================================

TSharedRef<SWidget> SCameraConsolePanel::MakeSegmentedButton(const FText& Label, TAttribute<bool> IsActiveAttr, FOnClicked OnClickedDelegate)
{
	FLinearColor BtnColor = FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent");
	if (Label.EqualTo(LOCTEXT("TabBodySensor", "Body & Sensor")))
	{
		BtnColor = FLinearColor(0.35f, 0.26f, .85f);
	}
	else if (Label.EqualTo(LOCTEXT("TabLensPose", "Lens & Pose")))
	{
		BtnColor = FLinearColor(0.7f, 0.35f, 0.15f);
	}
	else if (Label.EqualTo(LOCTEXT("TabGuides", "Guides")))
	{
		BtnColor = FLinearColor(0.75f, 0.25f, 0.75f);
	}
	// STheatreIconButton's bFlat/DefaultBtnColor are construction-time SLATE_ARGUMENTs, not
	// attributes (confirmed against STheatreIconButton.h/.cpp) -- they cannot be re-colored after
	// Construct() runs. STheatreViewportToolbar::MakeGizmoButton already hit this exact wall for its
	// gizmo-mode group and solved it the same way: build both looks up front, visibility-swap them.
	// Applied here for the 3 tab headers, the VCam/Controller choice, and the axis picker, instead
	// of three bespoke copies of the same fix.
	TSharedRef<SWidget> ActiveVariant = SNew(STheatreIconButton)
		.bFlat(false)
		.Width(0.f)
		.Height(40.f)
		.CornerRadius(5.f)
		.Label(Label)
		.DefaultBtnColor(BtnColor)
		.OnClicked(OnClickedDelegate);

	TSharedRef<SWidget> InactiveVariant = SNew(STheatreIconButton)
		.bFlat(false)
		.Width(0.f)
		.Height(40.f)
		.CornerRadius(5.f)
		.Label(Label)
		.OnClicked(OnClickedDelegate);

	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBox)
			.Visibility_Lambda([IsActiveAttr]() { return IsActiveAttr.Get(false) ? EVisibility::Visible : EVisibility::Collapsed; })
			[ ActiveVariant ]
		]
		+ SOverlay::Slot()
		[
			SNew(SBox)
			.Visibility_Lambda([IsActiveAttr]() { return IsActiveAttr.Get(false) ? EVisibility::Collapsed : EVisibility::Visible; })
			[ InactiveVariant ]
		];
}

TSharedRef<SWidget> SCameraConsolePanel::MakeLockToggleRow(const FText& BaseLabel, bool* bUnlockedFlag)
{
	// Same swap idiom as MakeSegmentedButton, but over STheatreIconToggleButton: its Label is ALSO a
	// construction-time argument (STheatreIconToggleButton.cpp bakes .Text(InArgs._Label) once), so
	// the bullet-glyph prefix the task asks for ("held" vs "live") cannot live-update from a single
	// instance even though the widget's own bToggled DOES reactively re-style color on click. Two
	// pre-built variants -- correct glyph+label baked into each -- swapped on *bUnlockedFlag, is the
	// only way to get a truly live-updating glyph out of this widget without touching its source.
	auto GlyphLabel = [BaseLabel](bool bUnlocked) -> FText
	{
		return FText::Format(LOCTEXT("LockToggleGlyphLabel", "{0} {1}"),
			FText::FromString(bUnlocked ? TEXT("○") : TEXT("●")), BaseLabel);
	};

	TSharedRef<SWidget> LockedVariant = SNew(STheatreIconToggleButton)
		.bFlat(true)
		.Label(GlyphLabel(false))
		.bIsToggled(true)
		.OnToggled_Lambda([bUnlockedFlag](bool) { *bUnlockedFlag = true; });

	TSharedRef<SWidget> UnlockedVariant = SNew(STheatreIconToggleButton)
		.bFlat(true)
		.Label(GlyphLabel(true))
		.bIsToggled(false)
		.OnToggled_Lambda([bUnlockedFlag](bool) { *bUnlockedFlag = false; });

	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBox)
			.Visibility_Lambda([bUnlockedFlag]() { return *bUnlockedFlag ? EVisibility::Collapsed : EVisibility::Visible; })
			[ LockedVariant ]
		]
		+ SOverlay::Slot()
		[
			SNew(SBox)
			.Visibility_Lambda([bUnlockedFlag]() { return *bUnlockedFlag ? EVisibility::Visible : EVisibility::Collapsed; })
			[ UnlockedVariant ]
		];
}

FReply SCameraConsolePanel::OnTabHeaderClicked(int32 TabIndex)
{
	ActiveTabIndex = TabIndex;
	return FReply::Handled();
}

bool SCameraConsolePanel::CanPushNewOverlay() const
{
	// FTheatreCameraConsoleModule::IsOverlayActiveForCamera is the PARALLEL task's method (task-
	// prompt: "a parallel task is adding this exact method") -- does not exist on disk as of this
	// pass. See this file's report for the resulting compile-risk.
	return CameraActor.IsValid() && !FTheatreCameraConsoleModule::Get().IsOverlayActiveForCamera(CameraActor.Get());
}

bool SCameraConsolePanel::CanEditReclaimedAxis() const
{
	// task-prompt's enable rule: enabled only when EXACTLY ONE of the two focus-lock toggles is
	// checked (held/"locked", i.e. NOT unlocked) AND Auto-Orient is off. "Checked" here is read as
	// this control's own on/off state (bIsToggled==true), which this file's mapping ties to the
	// held/locked (glyph) reading -- see MakeLockToggleRow / bFocusDistanceUnlocked's comment.
	const bool bFocusHeld = !bFocusDistanceUnlocked;
	const bool bFocalHeld = !bFocalLengthUnlocked;
	return (bFocusHeld != bFocalHeld) && !bAutoOrientToggled;
}

// ============================================================
// Add-Take section (task-prompt, new). VCam / Controller choice, Controller-only lock-config
// block, and the Arm Take button that pushes FCameraTakeRecordingContext.
//
// COMPILE-RISK (disclosed, not silently worked around): this section's body depends on two headers
// a PARALLEL task is authoring and which do not exist on disk as of this pass --
// "TakeMode/FTakeControlArbitration.h" (FTakeControlLockState, ETakeRotationAxis) and
// "Contexts/FCameraTakeRecordingContext.h" (FCameraTakeRecordingContext) -- plus one method on the
// already-existing FTheatreCameraConsoleModule the same parallel task is adding
// (IsOverlayActiveForCamera). Written verbatim against the task-prompt's documented contract per
// its own instruction ("still write the call against this exact documented signature -- it will
// exist by integration time"); this file will not compile stand-alone until that lands.
//
// DEVIATION FROM THE LITERAL TASK TEXT (disclosed): the task text says "VCam calls
// UTheatreVCamTake::StartCapture()", but StartCapture() is a non-static member function -- there is
// no instance to call it on from a bare qualified call, so that line does not compile as literally
// written. UTheatreVCamTake.h explicitly forbids modifying that class for this pass, and the
// existing, already-shipped UVCamTheatreBridgeFunctionLibrary::BeginRecordingToCurrentShot
// (Systems/VCamTheatreBridgeFunctionLibrary.h) is the sanctioned production entry point that does
// exactly this lookup (Timeline -> current Shot -> GetActiveTakeForPrim -> StartCapture()) with the
// necessary null-checks already in place -- reusing it fits the task's own "reuse existing, working
// ... builders" framing better than hand-rolling the Shot/Take lookup inline here. Trade-off: unlike
// FCameraLiveOperationContext's A-button record path, this bridge function does NOT create a
// UTheatreVCamTake if one doesn't already exist for this prim -- it just returns false. Take/Shot
// creation is out of this pass's scope (task-prompt: "do not modify TheatreVCamTake ... out of scope
// otherwise"), so a camera with no VCam take yet will see the VCam button silently no-op the first
// time; flagged here as a runtime checkpoint for the user, not something this pass invents a fix for.
// ============================================================

TSharedRef<SWidget> SCameraConsolePanel::BuildAddTakeSection()
{
	return SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STheatreSubHeaderStrip).Title(LOCTEXT("AddTakeSection", "Add Take"))
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SVerticalBox)
			// 1. VCam / Controller choice -- segmented-by-color, same idiom as the tab headers.
			// "Controller" being the active/accent-colored member of the pair is what
			// bShowControllerTakeConfig itself already means; "VCam" is simply "not Controller",
			// and re-clicking it also collapses the lock-config block back down.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(STheatreIconButton)
				.DefaultBtnColor(FLinearColor(0.7f, 0.35f, 0.15f))
				.Label(LOCTEXT("AddTakeButton", "Add Take"))
				.bFlat(false)
				.CornerRadius(2.f)
				.Height(40.f)
			]
			// 2. Lock-configuration block -- Controller path only.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 2.f)
			[
				SNew(SVerticalBox)
				.Visibility_Lambda([this]() { return bShowControllerTakeConfig ? EVisibility::Visible : EVisibility::Collapsed; })
				// Gate note (task-prompt's "and this whole block"): while a different overlay/an
				// already-armed take is active for this camera, the lock/axis controls are frozen
				// alongside the Arm button itself below -- fiddling with locks that can't currently
				// be armed is not useful and would drift from whatever the active take already locked.
				.IsEnabled_Lambda([this]() { return CanPushNewOverlay(); })
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
				[
					MakeLockToggleRow(LOCTEXT("FocusDistanceLock", "Focus Distance"), &bFocusDistanceUnlocked)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
				[
					MakeLockToggleRow(LOCTEXT("FocalLengthLock", "Focal Length"), &bFocalLengthUnlocked)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
				[
					SNew(STheatreIconToggleButton)
					.Label(LOCTEXT("AutoOrientToggle", "Auto-Orient"))
					// Exact lambda documented by the task-prompt: a target must already be designated
					// via "Pick Target..." before Auto-Orient can be armed.
					.IsEnabled_Lambda([this]() { return State.IsValid() && State->bEnableLookAtTracking; })
					.OnToggled(this, &SCameraConsolePanel::OnAutoOrientTakeToggled)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
				[
					SNew(SHorizontalBox)
					.IsEnabled_Lambda([this]() { return CanEditReclaimedAxis(); })
					+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 2.f, 0.f)
					[
						MakeSegmentedButton(
							LOCTEXT("AxisPitch", "Pitch"),
							TAttribute<bool>::CreateLambda([this]() { return ReclaimedRotationAxisSelection == 0; }),
							FOnClicked::CreateSP(this, &SCameraConsolePanel::OnReclaimedAxisSelected, 0))
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).Padding(2.f, 0.f)
					[
						MakeSegmentedButton(
							LOCTEXT("AxisYaw", "Yaw"),
							TAttribute<bool>::CreateLambda([this]() { return ReclaimedRotationAxisSelection == 1; }),
							FOnClicked::CreateSP(this, &SCameraConsolePanel::OnReclaimedAxisSelected, 1))
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).Padding(2.f, 0.f, 0.f, 0.f)
					[
						MakeSegmentedButton(
							LOCTEXT("AxisRoll", "Roll"),
							TAttribute<bool>::CreateLambda([this]() { return ReclaimedRotationAxisSelection == 2; }),
							FOnClicked::CreateSP(this, &SCameraConsolePanel::OnReclaimedAxisSelected, 2))
					]
				]
			]
			// 3. Arm button -- Controller path only (locks/axis/aim-lock above have no meaning while
			// VCam is the active choice); disclosed interpretation, task-prompt did not say whether
			// Arm Take should be visible outside the Controller path.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(STheatreIconButton)
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
				.Label(LOCTEXT("ArmTake", "Arm Take"))
				.Visibility_Lambda([this]() { return bShowControllerTakeConfig ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsEnabled_Lambda([this]() { return CanPushNewOverlay(); })
				.OnClicked(this, &SCameraConsolePanel::OnArmTakeClicked)
			]
		];
}

FReply SCameraConsolePanel::OnVCamTakeClicked()
{
	bShowControllerTakeConfig = false;
	if (CameraActor.IsValid())
	{
		// See this section's banner comment: reuses the existing bridge function rather than the
		// literal (non-static, uncallable-as-written) UTheatreVCamTake::StartCapture() the task text
		// named. No-ops (returns false) if this prim has no active VCam take yet -- disclosed, not
		// silently patched over, since creating one is out of this pass's scope.
		UVCamTheatreBridgeFunctionLibrary::BeginRecordingToCurrentShot(CameraActor.Get(), CameraPrimPath);
	}
	return FReply::Handled();
}

FReply SCameraConsolePanel::OnControllerTakeClicked()
{
	bShowControllerTakeConfig = true;
	return FReply::Handled();
}

void SCameraConsolePanel::OnAutoOrientTakeToggled(bool bNewValue)
{
	bAutoOrientToggled = bNewValue;
}

FReply SCameraConsolePanel::OnReclaimedAxisSelected(int32 AxisOrdinal)
{
	ReclaimedRotationAxisSelection = AxisOrdinal;
	return FReply::Handled();
}

FReply SCameraConsolePanel::OnArmTakeClicked()
{
	if (!CameraActor.IsValid() || !State.IsValid() || !CanPushNewOverlay())
	{
		return FReply::Handled();
	}

	FTakeControlLockState LockState;
	LockState.bFocusDistanceUnlocked = bFocusDistanceUnlocked;
	LockState.bFocalLengthUnlocked = bFocalLengthUnlocked;
	LockState.bAimLockEnabled = bAutoOrientToggled;
	LockState.bTargetDesignated = State->bEnableLookAtTracking;
	// Only meaningful when the picker itself is enabled (task-prompt: "set from the axis picker's
	// current selection only when it's enabled per the rule above, unset otherwise") -- CanEditReclaimedAxis()
	// is the exact same rule the picker's own IsEnabled_Lambda uses, so Arm Take and the picker's
	// greyed-out state can never disagree about whether a selection is live.
	LockState.ReclaimedRotationAxis = CanEditReclaimedAxis()
		? TOptional<ETakeRotationAxis>(static_cast<ETakeRotationAxis>(ReclaimedRotationAxisSelection))
		: TOptional<ETakeRotationAxis>();

	// Mirrors OnPickTargetClicked's own call shape below (named context ref, same module-singleton
	// access pattern) rather than inlining the MakeShared call.
	TSharedRef<FCameraTakeRecordingContext> Ctx = MakeShared<FCameraTakeRecordingContext>(
		CameraActor.Get(), State.ToSharedRef(), LockState);
	FTheatreCameraConsoleModule::Get().PushOverlayContext(CameraActor.Get(), Ctx);

	return FReply::Handled();
}

// ============================================================
// Guides section (Doc 16 §3 item 5, §5.5)
// ============================================================

TSharedRef<SWidget> SCameraConsolePanel::BuildGuidesSection()
{
	return SNew(SExpandableArea)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.BorderBackgroundColor(FLinearColor::White)
		.BodyBorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.HeaderContent()
		[
			SNew(STheatreSubHeaderStrip).Title(LOCTEXT("GuidesSection", "Guides"))
		]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(STheatreToggleSwitch)
				.LeftLabel(LOCTEXT("Thirds", "Thirds"))
				.RightLabel(LOCTEXT("Golden", "Golden"))
				.OnSwitched(this, &SCameraConsolePanel::OnGuideGridSwitched)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(STheatreIconToggleButton)
					.Label(LOCTEXT("SafeAreas", "Safe Areas"))
					.OnToggled(this, &SCameraConsolePanel::OnGuideSafeAreasToggled)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STheatreIconToggleButton)
					.Label(LOCTEXT("AspectMattes", "Aspect Mattes"))
					.IsEnabled_Lambda([this]() { return CanEnableAspectMattes(); })
					.OnToggled(this, &SCameraConsolePanel::OnGuideAspectMattesToggled)
				]
			]
		];
}

void SCameraConsolePanel::OnGuideGridSwitched(bool bRightActive)
{
	FTheatreCameraConsoleModule::Get().GetOrCreateHudOverlay()->SetGuideGridMode(
		bRightActive ? ECameraGuideGridMode::Golden : ECameraGuideGridMode::Thirds);
}

void SCameraConsolePanel::OnGuideSafeAreasToggled(bool bToggled)
{
	FTheatreCameraConsoleModule::Get().GetOrCreateHudOverlay()->SetGuideSafeAreas(bToggled);
}

void SCameraConsolePanel::OnGuideAspectMattesToggled(bool bToggled)
{
	float Ratio = 1.78f;
	if (SelectedMode.IsValid() && SelectedMode->AspectRatio.IsSet())
	{
		if (TOptional<float> Parsed = ParseAspectRatioString(SelectedMode->AspectRatio.GetValue()))
		{
			Ratio = Parsed.GetValue();
		}
	}
	FTheatreCameraConsoleModule::Get().GetOrCreateHudOverlay()->SetGuideAspectMattes(bToggled, Ratio);
}

bool SCameraConsolePanel::CanEnableAspectMattes() const
{
	// Judgment call (Doc 16 §3's disclosed gap): grey out Aspect Mattes when the current
	// Sensor/Mode's aspectRatio is the Doc 18 null-sentinel case, rather than drawing an undefined
	// guide.
	return SelectedMode.IsValid() && SelectedMode->AspectRatio.IsSet();
}

#undef LOCTEXT_NAMESPACE

#endif // 0 -- SCameraConsolePanel disabled, see banner comment at top of file
