// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreViewportToolbar.h"

#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreMatteView.h"
#include "TheatreStatics.h"
#include "Statics/TheatreStageRefreshLibrary.h"
#include "TheatreDefaultLightRig.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "USDStageActor.h"

#include "SlateOptMacros.h"

#define LOCTEXT_NAMESPACE "TheatreViewportToolbar"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace ViewportToolbarStyles
{
	constexpr float ToolbarButtonSize = 30.f;
	constexpr float ToolbarIconSize = 17.f;
	constexpr float ToolbarButtonRadius = 8.f;
	constexpr float ToolbarPadding = 6.f;
	constexpr float ToolbarButtonGap = 1.f;
	constexpr float ToolbarSeparatorGap = 5.f;
	constexpr float ToolbarCornerRadius = 12.f;

	/** Wide enough for the longest light label ("Distance Light") beside its icon. */
	constexpr float LightMenuWidth = 190.f;
	constexpr float LightScopeMenuWidth = 150.f;

	/** Wide enough for the settings labels beside their icons. */
	constexpr float SettingsMenuWidth = 130.f;

	/** Gutter between a row's icon and its label. */
	constexpr float MenuIconGap = 10.f;

	constexpr float MenuRowPaddingX = 10.f;
	constexpr float MenuRowPaddingY = 6.f;

	/** Inset around the rows, so a hovered row's highlight floats clear of the card edge. */
	constexpr float MenuCardPadding = 8.f;

	/** Clearance between the toolbar and the card below it. */
	constexpr float MenuTopGap = 8.f;

	/** Breathing room between rows, so each hover highlight reads as its own pill. */
	constexpr float MenuRowGap = 1.5f;

	/** Diameter of the unsaved-changes dot on the Save button, and its inset from the button's corner. */
	constexpr float DirtyDotSize = 7.f;
	constexpr float DirtyDotInset = 3.f;

	/** How far in front of the view a new light lands, in cm. */
	constexpr double LightSpawnDistanceAhead = 500.0;

	FSlateBrush MakeRounded(const FLinearColor& Fill, float Radius)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings = FSlateBrushOutlineSettings(Radius);
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}

	/** The stage actor every stage-scoped toolbar action operates on, or nullptr. */
	AUsdStageActor* FindStageActor()
	{
		if (!GEditor)
		{
			return nullptr;
		}
		for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}
}	 // namespace

void STheatreViewportToolbar::Construct(const FArguments& InArgs)
{
	OnToggleLayers = InArgs._OnToggleLayers;
	OnToggleLog = InArgs._OnToggleLog;
	IsStageDirty = InArgs._IsStageDirty;

	// Once, before any dropdown is built: SButton holds its style by raw pointer, so every row in
	// both menus points at this one member.
	MenuRowStyle = FTheatreAppStyle::MakeFlatButtonStyle(
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"),
		ViewportToolbarStyles::ToolbarButtonRadius);

	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);

	auto Add = [&Row](const TSharedRef<SWidget>& Widget, float LeftGap)
	{
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(LeftGap, 0.f, 0.f, 0.f))[Widget];
	};

	// --- File -------------------------------------------------------------------------------
	Add(MakeSaveButton(
			FSimpleDelegate::CreateLambda([]()
			{
				if (AUsdStageActor* StageActor = ViewportToolbarStyles::FindStageActor())
				{
					UTheatreStatics::SaveStage(StageActor);
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("[toolbar] Save: no USD stage actor in the editor world."));
				}
			})),
		0.f);

	Add(MakeSettingsMenuButton(), ViewportToolbarStyles::ToolbarButtonGap);

	Add(MakeSeparator(), ViewportToolbarStyles::ToolbarSeparatorGap);

	// --- History ----------------------------------------------------------------------------
	// GEditor's transaction stack, which is the same one the USD stage actor participates in - Theatre's
	// dispatches run inside FScopedTransaction, so undo/redo covers stage mutations too.
	Add(MakeButton(
			TEXT("Theatre.Icons.Undo"),
			LOCTEXT("UndoTooltip", "Undo"),
			FSimpleDelegate::CreateLambda([]()
			{
				if (GEditor)
				{
					GEditor->UndoTransaction();
				}
			})),
		ViewportToolbarStyles::ToolbarSeparatorGap);

	Add(MakeButton(
			TEXT("Theatre.Icons.Redo"),
			LOCTEXT("RedoTooltip", "Redo"),
			FSimpleDelegate::CreateLambda([]()
			{
				if (GEditor)
				{
					GEditor->RedoTransaction();
				}
			})),
		ViewportToolbarStyles::ToolbarButtonGap);

	// --- Duplicate ---------------------------------------------------------------------------
	// A BUTTON rather than only Ctrl+D: a command-list binding fires only while its own widget has
	// focus, and a chip-dock global shortcut is still being swallowed somewhere before the dock sees it
	// (unresolved). A toolbar button has no key-routing dependency at all, so it works regardless of
	// which panel was last clicked.
	Add(MakeButton(
			TEXT("Theatre.Icons.Copy"),
			LOCTEXT("DuplicateTooltip", "Duplicate the selected prims"),
			FSimpleDelegate::CreateLambda([]()
			{
				// Read the ONE store directly (ADR-06 §A: one VM store for the one stage actor, never
				// null after module load) rather than reaching through the Outliner widget - fewer
				// dependencies, and it works even if the Outliner panel is collapsed.
				//
				// The store's selection is fed by BOTH the tree and the viewport, so this duplicates
				// whatever the user last picked in either. RequestDuplicate is the MVVM structural-edit
				// path: it dispatches the Python atomic and is notice-confirmed, never optimistic.
				const TSharedRef<FTheatreUsdStageVm> Store =
					FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();

				// Copy: RequestDuplicate mutates the stage, and the resulting notices can reassign the
				// store's live selection array while we are still iterating it.
				const TArray<TheatreVm::FNodeId> Selection = Store->GetSelection();
				if (Selection.Num() == 0)
				{
					UE_LOG(LogTemp, Display, TEXT("[toolbar] Duplicate: nothing selected."));
					return;
				}

				Store->RequestDuplicate(Selection);
				UE_LOG(LogTemp, Display, TEXT("[toolbar] Duplicate -> RequestDuplicate on %d prim(s)."), Selection.Num());
			})),
		ViewportToolbarStyles::ToolbarButtonGap);

	Add(MakeSeparator(), ViewportToolbarStyles::ToolbarSeparatorGap);

	// --- Gizmo mode (mutually exclusive; polled, not latched) --------------------------------
	// "Select" is WM_None: no transform gizmo, click-to-select only.
	Add(MakeGizmoButton(TEXT("Theatre.Icons.Cursor"), LOCTEXT("SelectTooltip", "Select"), (int32)ETheatreGizmoMode::None), ViewportToolbarStyles::ToolbarSeparatorGap);
	Add(MakeGizmoButton(TEXT("Theatre.Icons.Move"), LOCTEXT("MoveTooltip", "Move (W)"), (int32)ETheatreGizmoMode::Translate), ViewportToolbarStyles::ToolbarButtonGap);
	Add(MakeGizmoButton(TEXT("Theatre.Icons.Rotate"), LOCTEXT("RotateTooltip", "Rotate (E)"), (int32)ETheatreGizmoMode::Rotate), ViewportToolbarStyles::ToolbarButtonGap);
	Add(MakeGizmoButton(TEXT("Theatre.Icons.Scale"), LOCTEXT("ScaleTooltip", "Scale (R)"), (int32)ETheatreGizmoMode::Scale), ViewportToolbarStyles::ToolbarButtonGap);

	Add(MakeSeparator(), ViewportToolbarStyles::ToolbarSeparatorGap);

	// --- Camera -----------------------------------------------------------------------------
	Add(MakeButton(
			TEXT("Theatre.Icons.Camera"),
			LOCTEXT("CameraTooltip", "Add a camera at the current view"),
			FSimpleDelegate::CreateLambda([]()
			{
				AUsdStageActor* StageActor = ViewportToolbarStyles::FindStageActor();
				if (!StageActor)
				{
					UE_LOG(LogTemp, Warning, TEXT("[toolbar] Add camera: no USD stage actor in the editor world."));
					return;
				}

				// Spawn AT THE CURRENT VIEW, so the new camera frames whatever the user is looking at -
				// the view transform lives on the launcher's viewport client, hence the bus call. If the
				// bus is absent (outside Theatre.exe) fall back to the stage origin rather than refusing:
				// a camera at the origin is recoverable, no camera at all is just a dead button.
				FVector Location = FVector::ZeroVector;
				FRotator Rotation = FRotator::ZeroRotator;
				if (ITheatreViewportService* VS = GetTheatreViewportService())
				{
					VS->GetViewTransform(Location, Rotation);
				}

				UTheatreStatics::AddCameraToStage(StageActor, Location, Rotation);
			})),
		ViewportToolbarStyles::ToolbarSeparatorGap);

	// --- Lights -----------------------------------------------------------------------------
	// Grouped tight against the camera: both create something on the stage at the current view.
	Add(MakeLightMenuButton(), ViewportToolbarStyles::ToolbarButtonGap);

	// View-state buttons (Matte View, Show proxies, Hide helpers, Hide sky) are hidden from the toolbar for now; set
	// this to true to bring them back. The features themselves stay (console commands, config preferences).
	constexpr bool bShowViewStateButtons = false;
	if (bShowViewStateButtons)
	{
		Add(MakeSeparator(), ViewportToolbarStyles::ToolbarSeparatorGap);

		// --- Matte View -------------------------------------------------------------------------
		// Slots drawn in their colour-tag ID colour (ADR 65). A view state, so it lights up like the gizmos.
		Add(MakeToggleButton(
				TEXT("Theatre.Icons.Matte"),
				LOCTEXT("MatteTooltip", "Matte View: show each character, prop and environment in its colour tag"),
				FSimpleDelegate::CreateStatic(&FTheatreMatteView::Toggle),
				TAttribute<bool>::CreateStatic(&FTheatreMatteView::IsEnabled)),
			ViewportToolbarStyles::ToolbarButtonGap);

		// --- Show proxies -----------------------------------------------------------------------
		// Assets' light stand-in geometry (USD purpose "proxy") instead of their render geometry. Reloads the scene.
		Add(MakeToggleButton(
				TEXT("Theatre.Icons.Cube"),
				LOCTEXT("ProxiesTooltip", "Show proxies: the assets' light stand-in geometry instead of the full meshes (reloads the scene)"),
				FSimpleDelegate::CreateLambda([]()
				{
					FString Message;
					if (!UTheatreStageRefreshLibrary::SetShowProxies(!UTheatreStageRefreshLibrary::IsShowingProxies(), Message))
					{
						FNotificationInfo Info(FText::FromString(Message));
						Info.ExpireDuration = 4.f;
						FSlateNotificationManager::Get().AddNotification(Info);
					}
				}),
				TAttribute<bool>::CreateStatic(&UTheatreStageRefreshLibrary::IsShowingProxies)),
			ViewportToolbarStyles::ToolbarButtonGap);

		// --- Hide helpers -----------------------------------------------------------------------
		// Light icons, camera bodies and camera frustums off for a clean view; selection outlines and gizmos stay. Lights
		// up while hidden, like Hide sky. Viewport only.
		Add(MakeToggleButton(
				TEXT("Theatre.Icons.Invisible"),
				LOCTEXT("HideHelpersTooltip", "Hide helpers: light icons, camera bodies and camera frustums (viewport only)"),
				FSimpleDelegate::CreateLambda([]()
				{
					if (ITheatreViewportService* VS = GetTheatreViewportService())
					{
						VS->SetHelpersVisible(!VS->AreHelpersVisible());
					}
				}),
				TAttribute<bool>::CreateLambda([]()
				{
					const ITheatreViewportService* VS = GetTheatreViewportService();
					return VS && !VS->AreHelpersVisible();
				})),
			ViewportToolbarStyles::ToolbarButtonGap);

		// --- Hide sky ---------------------------------------------------------------------------
		// Black behind the scene instead of the gradient / HDRI; the sky's light stays. Lights up while hidden, like the
		// other view states. Viewport only: renders always show the sky.
		Add(MakeToggleButton(
				TEXT("Theatre.Icons.DomeLight"),
				LOCTEXT("HideSkyTooltip", "Hide sky: black behind the scene instead of the gradient or HDRI; the sky still lights the scene (viewport only, renders keep the sky)"),
				FSimpleDelegate::CreateLambda([]()
				{
					UTheatreStageRefreshLibrary::SetShowSky(!UTheatreStageRefreshLibrary::IsShowingSky());
				}),
				TAttribute<bool>::CreateLambda([]() { return !UTheatreStageRefreshLibrary::IsShowingSky(); })),
			ViewportToolbarStyles::ToolbarSeparatorGap);
	}

	ChildSlot
	[
		SNew(SBorder)
		// Same floating-card tone as the Media Panel and the progress dialog, so all the viewport
		// chrome reads as one system.
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
		.Padding(FMargin(ViewportToolbarStyles::ToolbarPadding))
		// Force the ORDINARY arrow cursor over the toolbar.
		//
		// Without this the viewport's cursor leaks through, so hovering a button shows the gizmo's
		// move/plus cursor. Slate resolves the cursor by walking the hovered widget path LEAF-FIRST and
		// taking the first HANDLED reply (SlateUser.cpp:860), and SWidget::OnCursorQuery only answers when
		// a Cursor is set - which buttons do not set. So the walk continued outward past this toolbar to
		// SEditorViewport, which answers with the viewport client's cursor. Setting it here makes this card
		// answer first; the buttons inherit it simply by not competing.
		.Cursor(EMouseCursor::Default)
		[
			Row
		]
	];
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeButton(
	const FName& IconName,
	const FText& Tooltip,
	FSimpleDelegate OnClicked)
{
	FSimpleDelegate ClickCopy = OnClicked;

	TSharedRef<SWidget> Button = SNew(STheatreIconButton)
		.bFlat(true)
		.CornerRadius(ViewportToolbarStyles::ToolbarButtonRadius)
		.Width(ViewportToolbarStyles::ToolbarButtonSize)
		.Height(ViewportToolbarStyles::ToolbarButtonSize)
		.Icon(FTheatreAppStyle::Get().GetBrush(IconName))
		.IconSize(ViewportToolbarStyles::ToolbarIconSize)
		.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
		// Non-focusable: this toolbar is a CHILD of the viewport widget, so taking Slate keyboard focus
		// here would kill the viewport's F / P / gizmo shortcuts and the 3 / O panel keys - and
		// OnMouseEnter cannot re-arm them for a child of the viewport. Same rule as the mode switch.
		.IsFocusable(false)
		.OnClicked_Lambda([ClickCopy]()
		{
			ClickCopy.ExecuteIfBound();
			return FReply::Handled();
		});

	// SetToolTipText, NOT the .ToolTipText() named arg: that arg exists on every SWidget's base args and
	// so would COMPILE, but STheatreIconButton::Construct never forwards base named args, so it would be
	// silently dropped - leaving an icon-only button with no affordance at all.
	Button->SetToolTipText(Tooltip);
	return Button;
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeSaveButton(FSimpleDelegate OnClicked)
{
	TAttribute<bool> DirtyAttr = IsStageDirty;

	// Accent, matching the countdown card's icon: both are saying the same thing about the same layer.
	DirtyDotBrush = ViewportToolbarStyles::MakeRounded(
		FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"),
		ViewportToolbarStyles::DirtyDotSize * 0.5f);

	TSharedRef<SWidget> Button = MakeButton(TEXT("Theatre.Icons.Save"), FText::GetEmpty(), OnClicked);

	// The tooltip has to be an ATTRIBUTE, so it can follow the dot - hence set here rather than being
	// passed to MakeButton, which takes a fixed FText.
	Button->SetToolTipText(TAttribute<FText>::CreateLambda([DirtyAttr]()
	{
		return DirtyAttr.Get(false)
			? LOCTEXT("SaveTooltipDirty", "Save the USD stage (unsaved changes)")
			: LOCTEXT("SaveTooltip", "Save the USD stage");
	}));

	// Overlaid rather than placed beside the icon: a badge must not change the button's footprint, or
	// the whole toolbar would shift sideways every time the stage went dirty.
	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			Button
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.f, ViewportToolbarStyles::DirtyDotInset, ViewportToolbarStyles::DirtyDotInset, 0.f))
		[
			SNew(SBox)
			// HitTestInvisible, not Collapsed-when-clean-only: the dot sits ON the button, so it must
			// never eat the click that saves.
			.Visibility_Lambda([DirtyAttr]()
			{
				return DirtyAttr.Get(false) ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
			})
			.WidthOverride(ViewportToolbarStyles::DirtyDotSize)
			.HeightOverride(ViewportToolbarStyles::DirtyDotSize)
			[
				SNew(SImage)
				.Image(&DirtyDotBrush)
			]
		];
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeGizmoButton(const FName& IconName, const FText& Tooltip, int32 GizmoMode)
{
	// Re-query the bus on every click AND every paint rather than caching it (see
	// ITheatreViewportService): it degrades to a no-op outside Theatre.exe and during teardown.
	FSimpleDelegate SetMode = FSimpleDelegate::CreateLambda([GizmoMode]()
	{
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			VS->SetGizmoMode(GizmoMode);
		}
	});

	TAttribute<bool> IsActive = TAttribute<bool>::CreateLambda([GizmoMode]()
	{
		if (ITheatreViewportService* VS = GetTheatreViewportService())
		{
			return VS->GetGizmoMode() == GizmoMode;
		}
		return false;
	});

	return MakeToggleButton(IconName, Tooltip, SetMode, IsActive);
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeToggleButton(const FName& IconName, const FText& Tooltip, FSimpleDelegate SetMode, TAttribute<bool> IsActive)
{
	// TWO PREBUILT VARIANTS, visibility-swapped - not one button with an accent SBorder behind it.
	//
	// The SBorder approach produced an active button whose icon was effectively invisible against the
	// accent fill, and tinting the icon white did not fix it. STheatreIconButton's `bFlat` and
	// `DefaultBtnColor` are ARGUMENTS (fixed at construction), so the accent cannot be driven onto the
	// button itself dynamically - hence building both states up front and toggling which one is shown.
	//
	// The active variant is therefore a NON-FLAT button whose own style paints the accent
	// (MakeRoundedButtonStyle -> Normal = accent), with a pure-white icon as a direct child. Nothing
	// layers over anything, so there is no compositing path left in which the icon can disappear.
	TSharedRef<SWidget> ActiveVariant = SNew(STheatreIconButton)
		.bFlat(false)
		.CornerRadius(ViewportToolbarStyles::ToolbarButtonRadius)
		.Width(ViewportToolbarStyles::ToolbarButtonSize)
		.Height(ViewportToolbarStyles::ToolbarButtonSize)
		.Icon(FTheatreAppStyle::Get().GetBrush(IconName))
		.IconSize(ViewportToolbarStyles::ToolbarIconSize)
		.IconColor(FSlateColor(FLinearColor::White))
		.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
		.IsFocusable(false)
		.OnClicked_Lambda([SetMode]()
		{
			SetMode.ExecuteIfBound();
			return FReply::Handled();
		});
	ActiveVariant->SetToolTipText(Tooltip);

	TSharedRef<SWidget> InactiveVariant = MakeButton(IconName, Tooltip, SetMode);

	// Collapsed (not Hidden) on the hidden variant so exactly one occupies layout space.
	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBox)
			.Visibility_Lambda([IsActive]() { return IsActive.Get(false) ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				ActiveVariant
			]
		]
		+ SOverlay::Slot()
		[
			SNew(SBox)
			.Visibility_Lambda([IsActive]() { return IsActive.Get(false) ? EVisibility::Collapsed : EVisibility::Visible; })
			[
				InactiveVariant
			]
		];
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeLightMenuButton()
{
	struct FLightOption
	{
		const TCHAR* Type;
		FText Label;
		FName Icon;
	};

	const TArray<FLightOption> Options = {
		{TEXT("Sphere"),   LOCTEXT("SphereLight", "Sphere Light"),      TEXT("Theatre.Icons.PointLight")},
		{TEXT("Rect"),     LOCTEXT("RectLight", "Rect Light"),          TEXT("Theatre.Icons.RectLight")},
		{TEXT("Disk"),     LOCTEXT("DiskLight", "Disk Light"),          TEXT("Theatre.Icons.DiskLight")},
		{TEXT("Distance"), LOCTEXT("DistanceLight", "Distance Light"),  TEXT("Theatre.Icons.DirectionalLight")},
	};

	return SAssignNew(LightMenuAnchor, SMenuAnchor)
		.Placement(MenuPlacement_BelowAnchor)
		// Without this the menu stack wraps the content in its own opaque SQUARE panel
		// (MenuStack.cpp: WrapContent), which paints behind the rounded card and squares off its
		// corners. SComboBox turns it off for the same reason.
		.ShowMenuBackground(false)
		// Draw inside the existing window rather than spawning an OS popup window. A popup window
		// paints its own opaque background, which shows through anywhere the card is transparent -
		// its rounded corners and the clearance above it - as a grey rectangle around the card.
		.Method(EPopupMethod::UseCurrentWindow)
		.OnGetMenuContent_Lambda([this, Options]() -> TSharedRef<SWidget>
		{
			TSharedRef<SVerticalBox> List = SNew(SVerticalBox);

			// Adds the light ahead of the view and closes the whole menu (the scope menu with it).
			auto AddLight = [this](const FString& LightType, bool bShotOnly)
			{
				AUsdStageActor* StageActor = ViewportToolbarStyles::FindStageActor();
				if (!StageActor)
				{
					UE_LOG(LogTemp, Warning, TEXT("[toolbar] Add light: no USD stage actor in the editor world."));
					return;
				}

				// One sun per scene, as one sky: a second distant light would be a second sun.
				if (LightType == TEXT("Distance") && TheatreDefaultLightRig::HasSun(StageActor->GetUsdStage()))
				{
					FNotificationInfo Info(LOCTEXT("OneSun", "The scene already has its sun. Select \"sun\" to change it, or delete it first."));
					Info.ExpireDuration = 5.f;
					FSlateNotificationManager::Get().AddNotification(Info);
					if (LightMenuAnchor.IsValid())
					{
						LightMenuAnchor->SetIsOpen(false);
					}
					return;
				}

				// Ahead of the view rather than at it, unlike the camera: a light sitting on
				// the camera lights nothing the user can see. Falls back to the stage origin
				// when there is no viewport bus (i.e. outside Theatre.exe).
				FVector Location = FVector::ZeroVector;
				FRotator Rotation = FRotator::ZeroRotator;
				if (ITheatreViewportService* VS = GetTheatreViewportService())
				{
					VS->GetViewTransform(Location, Rotation);
					Location += Rotation.Vector() * ViewportToolbarStyles::LightSpawnDistanceAhead;
				}

				UTheatreStatics::AddLightToStage(StageActor, LightType, Location, bShotOnly);

				if (LightMenuAnchor.IsValid())
				{
					LightMenuAnchor->SetIsOpen(false);
				}
			};

			// Every light lives in master (the whole rig, all shots). Inside a shot a light can instead be hidden in
			// master and shown only in this shot, so there clicking a light opens a small scope menu to its left;
			// outside a shot the only choice is "all shots" and the click adds it directly.
			const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
			const bool bInShot = TSS && TSS->GetCurrentShot();

			// One scope menu per row; opening one closes the others. Weak, so the rows (which capture this list) and the
			// anchors (which own the rows) do not keep each other alive.
			TSharedRef<TArray<TWeakPtr<SMenuAnchor>>> ScopeAnchors = MakeShared<TArray<TWeakPtr<SMenuAnchor>>>();

			for (const FLightOption& Option : Options)
			{
				const FString LightType = Option.Type;

				if (!bInShot)
				{
					List->AddSlot()
						.AutoHeight()
						.Padding(FMargin(0.f, ViewportToolbarStyles::MenuRowGap))
						[
							MakeMenuRow(Option.Icon, Option.Label, FSimpleDelegate::CreateLambda([AddLight, LightType]()
							{
								AddLight(LightType, /*bShotOnly*/ false);
							}))
						];
					continue;
				}

				TSharedPtr<SMenuAnchor> ScopeAnchor;
				const int32 AnchorIndex = ScopeAnchors->Num();
				List->AddSlot()
					.AutoHeight()
					.Padding(FMargin(0.f, ViewportToolbarStyles::MenuRowGap))
					[
						SAssignNew(ScopeAnchor, SMenuAnchor)
						.Placement(MenuPlacement_MenuLeft)
						// Same two flags as the light menu itself (rounded card, no OS popup window).
						.ShowMenuBackground(false)
						.Method(EPopupMethod::UseCurrentWindow)
						.OnGetMenuContent_Lambda([this, AddLight, LightType]() -> TSharedRef<SWidget>
						{
							TSharedRef<SVerticalBox> Scope = SNew(SVerticalBox);
							Scope->AddSlot()
								.AutoHeight()
								.Padding(FMargin(0.f, ViewportToolbarStyles::MenuRowGap))
								[
									MakeMenuRow(TEXT("Theatre.Icons.Scene"), LOCTEXT("LightScopeAllShots", "All shots"),
										FSimpleDelegate::CreateLambda([AddLight, LightType]() { AddLight(LightType, /*bShotOnly*/ false); }))
								];
							Scope->AddSlot()
								.AutoHeight()
								.Padding(FMargin(0.f, ViewportToolbarStyles::MenuRowGap))
								[
									MakeMenuRow(TEXT("Theatre.Icons.Shot"), LOCTEXT("LightScopeShotOnly", "Only in this shot"),
										FSimpleDelegate::CreateLambda([AddLight, LightType]() { AddLight(LightType, /*bShotOnly*/ true); }))
								];
							return MakeMenuCard(Scope, ViewportToolbarStyles::LightScopeMenuWidth);
						})
						[
							MakeMenuRow(Option.Icon, Option.Label, FSimpleDelegate::CreateLambda([ScopeAnchors, AnchorIndex]()
							{
								for (int32 Index = 0; Index < ScopeAnchors->Num(); ++Index)
								{
									if (const TSharedPtr<SMenuAnchor> Anchor = (*ScopeAnchors)[Index].Pin())
									{
										Anchor->SetIsOpen(Index == AnchorIndex ? !Anchor->IsOpen() : false);
									}
								}
							}))
						]
					];
				ScopeAnchors->Add(ScopeAnchor);
			}

			// The scene's default sun, sky dome and sky mesh, back after a delete (adds only what is missing).
			List->AddSlot()
				.AutoHeight()
				.Padding(FMargin(0.f, ViewportToolbarStyles::MenuRowGap * 2.f))
				[
					SNew(SSeparator)
					.Orientation(Orient_Horizontal)
					.Thickness(1.f)
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
				];
			List->AddSlot()
				.AutoHeight()
				.Padding(FMargin(0.f, ViewportToolbarStyles::MenuRowGap))
				[
					MakeMenuRow(TEXT("Theatre.Icons.Undo"), LOCTEXT("RestoreDefaultLights", "Restore default lights"),
						FSimpleDelegate::CreateLambda([this]()
						{
							TheatreDefaultLightRig::RestoreInEditorScene();
							if (LightMenuAnchor.IsValid())
							{
								LightMenuAnchor->SetIsOpen(false);
							}
						}))
				];

			return MakeMenuCard(List, ViewportToolbarStyles::LightMenuWidth);
		})
		[
			MakeButton(
				TEXT("Theatre.Icons.Lights"),
				LOCTEXT("LightsTooltip", "Add a light at the current view"),
				FSimpleDelegate::CreateLambda([this]()
				{
					if (LightMenuAnchor.IsValid())
					{
						LightMenuAnchor->SetIsOpen(!LightMenuAnchor->IsOpen());
					}
				}))
		];
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeSettingsMenuButton()
{
	return SAssignNew(SettingsMenuAnchor, SMenuAnchor)
		.Placement(MenuPlacement_BelowAnchor)
		// Same two flags as the light menu, for the same reasons: no square menu-stack panel behind
		// the rounded card, and no OS popup window painting grey around it.
		.ShowMenuBackground(false)
		.Method(EPopupMethod::UseCurrentWindow)
		.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
		{
			struct FSettingsOption
			{
				FName Icon;
				FText Label;
				FSimpleDelegate Action;
			};

			const FSettingsOption Options[] = {
				{TEXT("Theatre.Icons.Layers"), LOCTEXT("LayersRow", "Layers"), OnToggleLayers},
				{TEXT("Theatre.Icons.Log"),    LOCTEXT("LogRow", "Log"),       OnToggleLog},
			};

			TSharedRef<SVerticalBox> List = SNew(SVerticalBox);

			for (const FSettingsOption& Option : Options)
			{
				const FSimpleDelegate Action = Option.Action;

				List->AddSlot()
					.AutoHeight()
					.Padding(FMargin(0.f, ViewportToolbarStyles::MenuRowGap))
					[
						MakeMenuRow(Option.Icon, Option.Label, FSimpleDelegate::CreateLambda([this, Action]()
						{
							Action.ExecuteIfBound();

							if (SettingsMenuAnchor.IsValid())
							{
								SettingsMenuAnchor->SetIsOpen(false);
							}
						}))
					];
			}

			return MakeMenuCard(List, ViewportToolbarStyles::SettingsMenuWidth);
		})
		[
			MakeButton(
				TEXT("Theatre.Icons.Settings"),
				LOCTEXT("SettingsTooltip", "Theatre settings"),
				FSimpleDelegate::CreateLambda([this]()
				{
					if (SettingsMenuAnchor.IsValid())
					{
						SettingsMenuAnchor->SetIsOpen(!SettingsMenuAnchor->IsOpen());
					}
				}))
		];
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeMenuRow(const FName& IconName, const FText& Label, FSimpleDelegate OnClicked)
{
	return SNew(SButton)
		.ButtonStyle(&MenuRowStyle)
		.ContentPadding(FMargin(ViewportToolbarStyles::MenuRowPaddingX,
		                        ViewportToolbarStyles::MenuRowPaddingY))
		.IsFocusable(false)
		.OnClicked_Lambda([OnClicked]()
		{
			OnClicked.ExecuteIfBound();
			return FReply::Handled();
		})
		.Content()
		[
			SNew(SHorizontalBox)

			// Fixed-width gutter, so every label starts at the same x whatever the icon is - the
			// thing that makes a list read as a list.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, ViewportToolbarStyles::MenuIconGap, 0.f))
			[
				SNew(SBox)
				.WidthOverride(ViewportToolbarStyles::ToolbarIconSize)
				.HeightOverride(ViewportToolbarStyles::ToolbarIconSize)
				[
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush(IconName))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				]
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			]
		];
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeMenuCard(const TSharedRef<SWidget>& Content, float Width) const
{
	// The gap sits OUTSIDE the card so the card floats clear of the toolbar rather than reading as
	// attached to it.
	return SNew(SBox)
		.Padding(FMargin(0.f, ViewportToolbarStyles::MenuTopGap, 0.f, 0.f))
		[
			SNew(SBorder)
			// Same card tone as the toolbar itself, so the list reads as part of it.
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
			.Padding(FMargin(ViewportToolbarStyles::MenuCardPadding))
			[
				SNew(SBox)
				.WidthOverride(Width)
				[
					Content
				]
			]
		];
}

TSharedRef<SWidget> STheatreViewportToolbar::MakeSeparator() const
{
	return SNew(SBox)
		.HeightOverride(ViewportToolbarStyles::ToolbarButtonSize * 0.6f)
		.WidthOverride(1.f)
		[
			SNew(SSeparator)
			.Orientation(Orient_Vertical)
			.Thickness(1.f)
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
		];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

#undef LOCTEXT_NAMESPACE
