// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingTray.h"

#include "STheatreBlockingActorTab.h"
#include "STheatreBlockingChatLine.h"
#include "STheatreBlockingProposalPanel.h"

#include "Blocking/TheatreBlockingMode.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"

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
		// Fixed outer height: ExpandedHeight / CollapsedHeight (doc 74 layout; 340 / 44). Attribute-driven, so a collapse needs no
		// rebuild.
		SNew(SBox)
		.HeightOverride_Lambda([]() -> FOptionalSize
		{
			const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
			return (M && M->GetState().bTrayCollapsed) ? CollapsedHeight : ExpandedHeight;
		})
		[
			SNew(SVerticalBox)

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
	if (Mode && (!bBodyBuilt || Mode->GetState().SelectedTab != BuiltBodyTab))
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
		// Scene tab = moments only (doc 65 N1b) + a "solo in this shot" summary: not part of C4.
		Body = MakePlaceholder(
			LOCTEXT("SceneTabTitle", "Scene"),
			Mode->GetCast().Num() == 0
				? LOCTEXT("SceneTabEmptyCast", "The cast is empty. Use + Add, or turn on picking and click characters, props or cameras in the viewport.")
				: LOCTEXT("SceneTabDetail", "Scene tab: moments and the solo-in-this-shot summary arrive in a later slice."));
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
		? LOCTEXT("SceneChip", "Scene")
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
			.ToolTipText(bIsScene ? LOCTEXT("SceneChipTip", "Scene tab") : FText::FromString(PrimPath))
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
