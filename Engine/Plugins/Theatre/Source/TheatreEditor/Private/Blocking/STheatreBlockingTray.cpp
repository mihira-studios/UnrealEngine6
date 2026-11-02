// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingTray.h"

#include "STheatreBlockingActorTab.h"
#include "STheatreBlockingCastView.h"
#include "STheatreBlockingChatLine.h"
#include "STheatreBlockingProposalPanel.h"

#include "Blocking/TheatreBlockingMode.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"

#include "CoreGlobals.h"
#include "InputCoreTypes.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/ConfigCacheIni.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingTray"

namespace
{
	constexpr float BlockingTrayRadius = 8.f;
	constexpr float BlockingChipHeight = 28.f;
	constexpr float BlockingPickerWidth = 260.f;
	constexpr float BlockingIconSize = 14.f;

	FSlateColor BlockingColour(const TCHAR* Token)
	{
		return FSlateColor(FTheatreAppStyle::Get().GetColor(Token));
	}

	// ---- the tray's height (tray round 2) ----
	const TCHAR* const TrayConfigSection = TEXT("Theatre.Blocking.Tray");
	const TCHAR* const TrayConfigKey = TEXT("ExpandedHeight");
	/** The session's expanded height; < 0 = not read from the config yet. */
	float GTrayExpandedHeight = -1.f;

	/**
	 * The tray's top-edge grip: drag up to grow the tray, down to shrink it (the dock self-sizes, so the tray owns its height). Captures the
	 * mouse for the drag; reports the pointer's travel in slate units (screen px / the geometry's scale) and the most the window allows.
	 */
	/** (DeltaDown, MaxHeight) - aliased: a comma inside SLATE_ARGUMENT's type would split the macro's arguments. */
	using FOnTrayGripDrag = TFunction<void(float, float)>;
	using FOnTrayGripEvent = TFunction<void()>;

	class STrayResizeGrip : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(STrayResizeGrip) {}
			SLATE_ARGUMENT(FOnTrayGripEvent, OnBegin)
			SLATE_ARGUMENT(FOnTrayGripDrag, OnDrag)
			SLATE_ARGUMENT(FOnTrayGripEvent, OnEnd)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			OnBegin = InArgs._OnBegin;
			OnDrag = InArgs._OnDrag;
			OnEnd = InArgs._OnEnd;
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(0.f, 8.f);
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			// A short centred bar, brighter while hovered or dragged (the usual "drag here" handle).
			const FVector2f Size = AllottedGeometry.GetLocalSize();
			const FVector2f Bar(48.f, 3.f);
			const FLinearColor Tint = FTheatreAppStyle::Get().GetColor(bDragging || IsHovered() ? "Theatre.Colours.TextPrimary" : "Theatre.Colours.TextMuted");
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(Bar, FSlateLayoutTransform(FVector2f((Size.X - Bar.X) * 0.5f, (Size.Y - Bar.Y) * 0.5f))),
				FCoreStyle::Get().GetBrush("GenericWhiteBox"), ESlateDrawEffect::None, Tint);
			return LayerId + 1;
		}

		virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override
		{
			return FCursorReply::Cursor(EMouseCursor::ResizeUpDown);
		}

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return FReply::Unhandled();
			}
			bDragging = true;
			StartScreenY = MouseEvent.GetScreenSpacePosition().Y;
			if (OnBegin)
			{
				OnBegin();
			}
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}

		virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (!bDragging || !HasMouseCapture())
			{
				return FReply::Unhandled();
			}
			// Screen px -> slate units. Screen space, not local: the grip itself moves as the tray grows under the drag.
			const float Scale = FMath::Max(MyGeometry.GetAccumulatedLayoutTransform().GetScale(), KINDA_SMALL_NUMBER);
			const float DeltaDown = (MouseEvent.GetScreenSpacePosition().Y - StartScreenY) / Scale;
			// The window's height in slate units bounds the tray (the caller keeps room for the bar and the viewport).
			float WindowUnits = 0.f;
			if (FSlateApplication::IsInitialized())
			{
				if (const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(AsShared()))
				{
					WindowUnits = Window->GetSizeInScreen().Y / Scale;
				}
			}
			if (OnDrag)
			{
				OnDrag(DeltaDown, WindowUnits);
			}
			return FReply::Handled();
		}

		virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (!bDragging)
			{
				return FReply::Unhandled();
			}
			EndDrag();
			return FReply::Handled().ReleaseMouseCapture();
		}

		virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override
		{
			EndDrag();
		}

	private:
		void EndDrag()
		{
			if (bDragging)
			{
				bDragging = false;
				if (OnEnd)
				{
					OnEnd();
				}
			}
		}

		TFunction<void()> OnBegin;
		TFunction<void(float, float)> OnDrag;
		TFunction<void()> OnEnd;
		bool bDragging = false;
		float StartScreenY = 0.f;
	};
}

float STheatreBlockingTray::GetExpandedHeight()
{
	if (GTrayExpandedHeight < 0.f)
	{
		float Stored = DefaultExpandedHeight;
		if (GConfig && !GEditorPerProjectIni.IsEmpty() && GConfig->GetFloat(TrayConfigSection, TrayConfigKey, Stored, GEditorPerProjectIni) && Stored >= MinExpandedHeight)
		{
			GTrayExpandedHeight = Stored;
		}
		else
		{
			GTrayExpandedHeight = DefaultExpandedHeight;
		}
	}
	return GTrayExpandedHeight;
}

void STheatreBlockingTray::HandleResizeBegin()
{
	ResizeStartHeight = GetExpandedHeight();
}

void STheatreBlockingTray::HandleResizeDrag(float DeltaDown, float MaxHeight)
{
	// MY call: leave the window ~260 units for the timeline bar below and a strip of viewport above (the top bar's pill).
	const float Max = MaxHeight > 0.f ? FMath::Max(MinExpandedHeight, MaxHeight - 260.f) : 2000.f;
	GTrayExpandedHeight = FMath::Clamp(ResizeStartHeight - DeltaDown, MinExpandedHeight, Max);
}

void STheatreBlockingTray::HandleResizeEnd()
{
	if (GConfig && !GEditorPerProjectIni.IsEmpty())
	{
		GConfig->SetFloat(TrayConfigSection, TrayConfigKey, GetExpandedHeight(), GEditorPerProjectIni);
	}
}

void STheatreBlockingTray::Construct(const FArguments& /*InArgs*/)
{
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Mode)
	{
		return;
	}

	const ISlateStyle& Style = FTheatreAppStyle::Get();

	TrayBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.CardSurface"), BlockingTrayRadius);
	ChipBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.ButtonDefault"), BlockingChipHeight * 0.5f);
	ChipSelectedBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.Accent"), BlockingChipHeight * 0.5f);
	FlatStyle = FTheatreAppStyle::MakeFlatButtonStyle(Style.GetColor("Theatre.Colours.ButtonDefault"), BlockingChipHeight * 0.5f);

	Mode->OnStateChanged.AddSP(this, &STheatreBlockingTray::HandleStateChanged);

	// Built once and re-parented by every RebuildBody: it owns the proposal service's observing reference, so it must
	// outlive a tab switch.
	ProposalPanel = SNew(STheatreBlockingProposalPanel);

	ChildSlot
	[
		// Outer height: GetExpandedHeight() (default 460, the grip's drag) / CollapsedHeight 44. Attribute-driven, so a collapse or a drag
		// needs no rebuild.
		SNew(SBox)
		.HeightOverride_Lambda([]() -> FOptionalSize
		{
			const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
			return (M && M->GetState().bTrayCollapsed) ? CollapsedHeight : GetExpandedHeight();
		})
		[
			SNew(SVerticalBox)

			// --- Grip (tray round 2): drag the top edge to resize. Hidden while collapsed (the header alone is 44). ----------------
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STrayResizeGrip)
				.Visibility_Lambda([]()
				{
					const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
					return (M && M->GetState().bTrayCollapsed) ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.ToolTipText(LOCTEXT("ResizeGripTip", "Drag to make the tray taller or shorter"))
				.OnBegin([this]() { HandleResizeBegin(); })
				.OnDrag([this](float DeltaDown, float MaxHeight) { HandleResizeDrag(DeltaDown, MaxHeight); })
				.OnEnd([this]() { HandleResizeEnd(); })
			]

			// --- Header (44 px): cast strip + Add + header actions (C5) + agent chat + collapse --------------------
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(CollapsedHeight)
				.Padding(FMargin(4.f, 0.f))
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(SScrollBox)
						.Orientation(Orient_Horizontal)
						.ScrollBarVisibility(EVisibility::Collapsed)
						+ SScrollBox::Slot()
						[
							SAssignNew(ChipsBox, SHorizontalBox)
						]
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(6.f, 0.f, 0.f, 0.f))
					[
						MakeAddButton()
					]

					// Armed pick mode: say so, loudly enough that nobody wonders why a click did not select.
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(10.f, 0.f, 0.f, 0.f))
					[
						SNew(STextBlock)
						.Visibility_Lambda([]()
						{
							const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
							return (M && M->IsPickArmed()) ? EVisibility::Visible : EVisibility::Collapsed;
						})
						// The cast pick's line, or the actor tab's obstacle-pick prompt while that is what is armed.
						.Text_Lambda([]()
						{
							const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
							return M ? M->GetPickStatusText() : FText::GetEmpty();
						})
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.Accent")))
					]

					// C5: status, + Mark, Bake / Sim island. Empty until HeaderActionsBuilder is bound.
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(10.f, 0.f, 0.f, 0.f))
					[
						SAssignNew(HeaderActionsHost, SBox)
					]

					// Ask the choreoGRAPH agent: opens (or focuses) its own chat window. In the header, so it is there with the
					// tray collapsed too; the collapse chevron's flat treatment, so the two read as one pair of tray controls.
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.CornerRadius(8.f)
						.Width(28.f)
						.Height(28.f)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Chat"))
						.IconSize(BlockingIconSize)
						.IsFocusable(false)
						.ToolTipText(LOCTEXT("AskAgentTip", "Ask the choreoGRAPH agent"))
						.OnClicked_Lambda([]()
						{
							FTheatreBlockingChatWindow::OpenOrFocus();
							return FReply::Handled();
						})
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
					[
						SNew(STheatreIconButton)
						.bFlat(true)
						.CornerRadius(8.f)
						.Width(28.f)
						.Height(28.f)
						.IconSize(BlockingIconSize)
						.IsFocusable(false)
						.ToolTipText_Lambda([]()
						{
							const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
							return (M && M->GetState().bTrayCollapsed)
								? LOCTEXT("ExpandTray", "Expand the tray")
								: LOCTEXT("CollapseTray", "Collapse the tray");
						})
						.Icon_Lambda([]() -> const FSlateBrush*
						{
							const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
							const bool bCollapsed = M && M->GetState().bTrayCollapsed;
							return FTheatreAppStyle::Get().GetBrush(bCollapsed ? "Theatre.Icons.ChevronUp" : "Theatre.Icons.ChevronDown");
						})
						.OnClicked_Lambda([]()
						{
							if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
							{
								M->SetTrayCollapsed(!M->GetState().bTrayCollapsed);
							}
							return FReply::Handled();
						})
					]
				]
			]

			// --- Body: the selected tab ------------------------------------------------------------------------
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(FMargin(0.f, 0.f, 0.f, 4.f))
			[
				SNew(SBorder)
				.Visibility_Lambda([]()
				{
					const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
					return (M && M->GetState().bTrayCollapsed) ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.BorderImage(&TrayBrush)
				.Padding(FMargin(12.f))
				.Clipping(EWidgetClipping::ClipToBounds)
				[
					SAssignNew(BodyHost, SBox)
				]
			]
		]
	];

	RebuildChips();
	RebuildBody();
}

void STheatreBlockingTray::HandleStateChanged()
{
	RebuildChips();

	// Rebuild the body only when the tab changed: a cast add/remove elsewhere must not tear down C5's actor tab
	// (and whatever edit state it holds) under the user.
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	// The Cast tab also swaps between its empty-cast line and the Cast view (which then refreshes itself) when the cast empties / fills.
	const bool bCastTabEmptyChanged = Mode && Mode->GetState().SelectedTab.IsEmpty() && (Mode->GetCast().Num() == 0) != bBuiltCastEmpty;
	if (Mode && (!bBodyBuilt || Mode->GetState().SelectedTab != BuiltBodyTab || bCastTabEmptyChanged))
	{
		RebuildBody();
	}

	// Esc with the picker open clears the mode's flag; mirror it onto the anchor.
	if (Mode && AddAnchor.IsValid() && AddAnchor->IsOpen() && !Mode->IsCastPickerOpen())
	{
		AddAnchor->SetIsOpen(false);
	}
}

void STheatreBlockingTray::RebuildChips()
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!ChipsBox.IsValid() || !Mode)
	{
		return;
	}

	const FTheatreBlockingShellState& State = Mode->GetState();
	ChipsBox->ClearChildren();

	// Scene tab first, then one chip per cast member.
	ChipsBox->AddSlot().AutoWidth().Padding(FMargin(0.f, 0.f, 6.f, 0.f))
	[
		MakeChip(FString(), State.SelectedTab.IsEmpty())
	];
	for (const FString& PrimPath : State.CastPrims)
	{
		ChipsBox->AddSlot().AutoWidth().Padding(FMargin(0.f, 0.f, 6.f, 0.f))
		[
			MakeChip(PrimPath, State.SelectedTab == PrimPath)
		];
	}
}

void STheatreBlockingTray::RebuildBody()
{
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!BodyHost.IsValid() || !Mode)
	{
		return;
	}

	const FString Tab = Mode->GetState().SelectedTab;

	TSharedRef<SWidget> Body = SNullWidget::NullWidget;
	TSharedRef<SWidget> Actions = SNullWidget::NullWidget;

	if (Tab.IsEmpty())
	{
		// Doc 94 15.2 / slice 5 (15.11 Q3, MY recommendation there): the first tab is the Cast view - one lane per character, rows as
		// columns, the characters directed together. It replaced the Scene placeholder (moments / solo summary, never built).
		Body = Mode->GetCast().Num() == 0
			? MakePlaceholder(
				LOCTEXT("CastTabTitle", "Cast"),
				LOCTEXT("CastTabEmptyCast", "The cast is empty. Use + Add, or turn on picking and click characters, props or cameras in the viewport."))
			: StaticCastSharedRef<SWidget>(SNew(STheatreBlockingCastView));
	}
	else
	{
		if (Mode->ActorTabBuilder.IsBound())
		{
			Body = Mode->ActorTabBuilder.Execute(Tab);
		}
		else
		{
			// The manual Route editor: marks row, leg pills, beat stack, Create Route take (STheatreBlockingActorTab). A bound
			// ActorTabBuilder (a future C5 replacement) still wins over it.
			Body = SNew(STheatreBlockingActorTab).PrimPath(Tab);
		}
	}

	if (Mode->HeaderActionsBuilder.IsBound())
	{
		Actions = Mode->HeaderActionsBuilder.Execute(Tab);
	}

	// The proposal strip (collapsed when the shot has no open proposal) sits above the tab body; the body itself never
	// scrolls vertically.
	BodyHost->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 0.f, 0.f, 6.f))
		[
			ProposalPanel.IsValid() ? StaticCastSharedRef<SWidget>(ProposalPanel.ToSharedRef()) : SNullWidget::NullWidget
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			Body
		]);
	if (HeaderActionsHost.IsValid())
	{
		HeaderActionsHost->SetContent(Actions);
	}

	BuiltBodyTab = Tab;
	bBodyBuilt = true;
	bBuiltCastEmpty = Mode->GetCast().Num() == 0;
}

TSharedRef<SWidget> STheatreBlockingTray::MakePlaceholder(const FText& Title, const FText& Detail) const
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(Title)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
			.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextPrimary")))
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(Detail)
			.AutoWrapText(true)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextMuted")))
		];
}

const FSlateBrush* STheatreBlockingTray::GetRoleIcon(const FString& PrimPath)
{
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	if (PrimPath.Contains(TEXT("/cameras/")))
	{
		return Style.GetBrush("Theatre.Icons.Camera");
	}
	if (PrimPath.Contains(TEXT("/prp/")))
	{
		return Style.GetBrush("Theatre.Icons.Props");
	}
	if (PrimPath.IsEmpty())
	{
		return Style.GetBrush("Theatre.Icons.Scene");
	}
	return Style.GetBrush("Theatre.Icons.Character");
}

TSharedRef<SWidget> STheatreBlockingTray::MakeChip(const FString& PrimPath, bool bSelected)
{
	const bool bIsScene = PrimPath.IsEmpty();
	const FText Label = bIsScene
		? LOCTEXT("CastChip", "Cast")
		: FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath));

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.f, 0.f, 6.f, 0.f))
		[
			SNew(SImage)
			.Image(GetRoleIcon(PrimPath))
			.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextPrimary")))
			.DesiredSizeOverride(FVector2D(BlockingIconSize, BlockingIconSize))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextPrimary")))
		];

	TSharedRef<SHorizontalBox> Chip = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(10.f, 4.f, bIsScene ? 10.f : 4.f, 4.f))
			.IsFocusable(false)
			.ToolTipText(bIsScene ? LOCTEXT("CastChipTip", "Cast: every character in a lane; tick several to direct them together") : FText::FromString(PrimPath))
			.OnClicked_Lambda([PrimPath]()
			{
				if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
				{
					M->SetSelectedTab(PrimPath);
				}
				return FReply::Handled();
			})
			[
				Content
			]
		];

	// A cast member can be removed from its chip; the Scene tab cannot.
	if (!bIsScene)
	{
		Chip->AddSlot()
		.AutoWidth()
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(4.f, 4.f, 8.f, 4.f))
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("RemoveFromCast", "Remove from the cast"))
			.OnClicked_Lambda([PrimPath]()
			{
				if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
				{
					M->RemoveFromCast(PrimPath);
				}
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
				.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextPrimary")))
				.DesiredSizeOverride(FVector2D(10.f, 10.f))
			]
		];
	}

	return SNew(SBox)
		.HeightOverride(BlockingChipHeight)
		[
			SNew(SBorder)
			.BorderImage(bSelected ? &ChipSelectedBrush : &ChipBrush)
			.Padding(FMargin(0.f))
			.VAlign(VAlign_Center)
			[
				Chip
			]
		];
}

TSharedRef<SWidget> STheatreBlockingTray::MakeAddButton()
{
	return SAssignNew(AddAnchor, SMenuAnchor)
		.Placement(MenuPlacement_AboveAnchor)
		// Same two flags as the viewport toolbar's dropdowns: no square menu-stack panel behind the rounded card, and
		// no OS popup window painting grey around it.
		.ShowMenuBackground(false)
		.Method(EPopupMethod::UseCurrentWindow)
		.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget> { return MakeCastPickerContent(); })
		.OnMenuOpenChanged_Lambda([](bool bOpen)
		{
			if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
			{
				M->SetCastPickerOpen(bOpen);
			}
		})
		[
			SNew(STheatreIconButton)
			.bFlat(false)
			.CornerRadius(BlockingChipHeight * 0.5f)
			.Width(0.f)
			.Height(BlockingChipHeight)
			.Label(LOCTEXT("AddToCast", "Add"))
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
			.IconSize(BlockingIconSize)
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("AddToCastTip", "Add characters, props or cameras to the cast"))
			.OnClicked_Lambda([this]()
			{
				if (AddAnchor.IsValid())
				{
					AddAnchor->SetIsOpen(!AddAnchor->IsOpen());
				}
				return FReply::Handled();
			})
		];
}

TSharedRef<SWidget> STheatreBlockingTray::MakePickerRow(const FSlateBrush* Icon, const FText& Label, FSimpleDelegate OnClicked)
{
	return SNew(SButton)
		.ButtonStyle(&FlatStyle)
		.ContentPadding(FMargin(8.f, 6.f))
		.IsFocusable(false)
		.OnClicked_Lambda([this, OnClicked]()
		{
			OnClicked.ExecuteIfBound();
			if (AddAnchor.IsValid())
			{
				AddAnchor->SetIsOpen(false);
			}
			return FReply::Handled();
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
			[
				SNew(SImage)
				.Image(Icon)
				.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextPrimary")))
				.DesiredSizeOverride(FVector2D(BlockingIconSize, BlockingIconSize))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextPrimary")))
			]
		];
}

TSharedRef<SWidget> STheatreBlockingTray::MakeCastPickerContent()
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();

	TSharedRef<SVerticalBox> List = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(8.f, 2.f, 8.f, 6.f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PickerTitle", "ADD TO CAST"))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextMuted")))
		];

	// Candidates are the current shot's prims (read fresh each time the popup opens).
	const TArray<FString> Candidates = Mode ? Mode->GetCastCandidates() : TArray<FString>();
	if (Candidates.Num() == 0)
	{
		List->AddSlot()
		.AutoHeight()
		.Padding(FMargin(8.f, 2.f, 8.f, 6.f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoCandidates", "No other prims in this shot."))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(BlockingColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}
	for (const FString& PrimPath : Candidates)
	{
		List->AddSlot().AutoHeight()
		[
			MakePickerRow(GetRoleIcon(PrimPath), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath)),
				FSimpleDelegate::CreateLambda([PrimPath]()
				{
					if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
					{
						M->AddToCast(PrimPath);
					}
				}))
		];
	}

	// Click-to-pick (B3): the viewport selects through hit proxies, so this reaches NoCollision handles and any USD
	// prim's generated component.
	const bool bArmed = Mode && Mode->IsPickArmed();
	List->AddSlot()
	.AutoHeight()
	.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
	[
		MakePickerRow(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Cursor"),
			bArmed ? LOCTEXT("StopPicking", "Stop picking in viewport") : LOCTEXT("PickInViewport", "Pick in viewport..."),
			FSimpleDelegate::CreateLambda([]()
			{
				if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
				{
					M->SetPickArmed(!M->IsPickArmed());
				}
			}))
	];

	// Card + clearance, mirroring STheatreViewportToolbar::MakeMenuCard (the gap floats the card clear of its anchor).
	return SNew(SBox)
		.Padding(FMargin(0.f, 0.f, 0.f, 8.f))
		[
			SNew(SBorder)
			.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
			.Padding(FMargin(8.f))
			[
				SNew(SBox)
				.WidthOverride(BlockingPickerWidth)
				[
					List
				]
			]
		];
}

#undef LOCTEXT_NAMESPACE
