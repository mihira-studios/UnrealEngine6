// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreViewportToolbar.h"

#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreStatics.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Layout/SBorder.h"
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
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);

	auto Add = [&Row](const TSharedRef<SWidget>& Widget, float LeftGap)
	{
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(LeftGap, 0.f, 0.f, 0.f))[Widget];
	};

	// --- File -------------------------------------------------------------------------------
	Add(MakeButton(
			TEXT("Theatre.Icons.Save"),
			LOCTEXT("SaveTooltip", "Save the USD stage"),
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

	Add(MakeButton(
			TEXT("Theatre.Icons.Settings"),
			LOCTEXT("SettingsTooltip", "Theatre settings"),
			// Intentionally blank for now (user's call): the button holds its place in the layout while
			// the settings surface it should open is still undecided. Bound to an empty delegate rather
			// than left unbound so the button still renders and hit-tests like its neighbours.
			FSimpleDelegate()),
		ViewportToolbarStyles::ToolbarButtonGap);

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
