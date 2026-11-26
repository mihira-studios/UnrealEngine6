// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingCastView.h"

#include "TheatreBlockingCastLayout.h"
#include "TheatreBlockingPairText.h"
#include "TheatreBlockingTies.h"
#include "TheatreBlockingTieService.h"

#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Blocking/TheatreRouteGroup.h"
#include "Blocking/TheatreRouteRow.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreDropDownPill.h"

#include "Framework/Application/SlateApplication.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingCastView"

namespace
{
	constexpr float CastPillRadius = 11.f;
	constexpr float CastCellRadius = 6.f;
	constexpr float CastLaneHeaderWidth = 150.f;
	constexpr float CastCellWidth = 132.f;
	// Tray round 2 (defect 4): 58 -> 50 (three small lines fit), so five lanes fit the default tray with the Together header open. MY call.
	constexpr float CastCellHeight = 50.f;
	/** The Ties line folded to its "TIES (n)" toggle. Session UI state (the view is rebuilt on every tab switch). Open by default. */
	bool GCastTiesCollapsed = false;
	constexpr float CastColumnHeaderHeight = 24.f;
	constexpr float CastCellGap = 4.f;

	FSlateColor CastColour(const TCHAR* Token)
	{
		return FSlateColor(FTheatreAppStyle::Get().GetColor(Token));
	}

	FSlateFontInfo CastFont(const TCHAR* Token)
	{
		return FTheatreAppStyle::Get().GetFontStyle(Token);
	}

	const TCHAR* CastToneColour(TheatreBlockingCast::ESyncTone Tone)
	{
		switch (Tone)
		{
		case TheatreBlockingCast::ESyncTone::Warning: return TEXT("Theatre.Colours.Warning");
		case TheatreBlockingCast::ESyncTone::Problem: return TEXT("Theatre.Colours.Destructive");
		default: return TEXT("Theatre.Colours.TextSecondary");
		}
	}

	FString CastName(const FString& Prim)
	{
		return FTheatreBlockingMode::GetPrimDisplayName(Prim);
	}

	/** The selected members' index in the group service's member list (its membership's member order), or INDEX_NONE. */
	int32 CastMemberIndex(const UTheatreRouteGroupService* Group, const FString& Prim)
	{
		if (!Group)
		{
			return INDEX_NONE;
		}
		const TArray<FTheatreRouteGroupMember>& Members = Group->GetMembers();
		for (int32 M = 0; M < Members.Num(); ++M)
		{
			if (Members[M].PrimPath == Prim)
			{
				return M;
			}
		}
		return INDEX_NONE;
	}

	/** Columns for the group service's current reads (empty outside group mode). */
	TArray<TheatreBlockingCast::FCastColumn> CastColumnsNow(const UTheatreRouteGroupService* Group)
	{
		if (!Group || !Group->IsGroupMode())
		{
			return {};
		}
		const TArray<FTheatreRouteGroupMember>& Members = Group->GetMembers();
		TArray<int32> Counts;
		int32 Leader = INDEX_NONE;
		for (int32 M = 0; M < Members.Num(); ++M)
		{
			Counts.Add(Members[M].View.bValid ? Members[M].View.Marks.Num() : 0);
			if (Members[M].PrimPath == Group->GetSelection().Leader)
			{
				Leader = M;
			}
		}
		return TheatreBlockingCast::ComputeColumns(Counts, Group->GetMembership(), Leader);
	}
}

// =========================================================================================================
// Construction / rebuild
// =========================================================================================================

void STheatreBlockingCastView::Construct(const FArguments& /*InArgs*/)
{
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	PillBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.ButtonDefault"), CastPillRadius);
	PillOnBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.Accent"), CastPillRadius);
	CellBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.ButtonDefault"), CastCellRadius);
	CellSelectedBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.Accent"), CastCellRadius);
	HeaderBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.PanelBackground"), CastCellRadius);
	FlatStyle = FTheatreAppStyle::MakeFlatButtonStyle(Style.GetColor("Theatre.Colours.ButtonDefault"), CastPillRadius);
	SwatchBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 3.f);
	LaneFocusBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.Accent"), CastCellRadius);

	ChildSlot
	[
		SAssignNew(Host, SBox)
	];

	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		Mode->OnStateChanged.AddSP(this, &STheatreBlockingCastView::RequestRebuild);
		if (FTheatreBlockingTieService* Ties = Mode->GetTieService())
		{
			Ties->OnChanged.AddSP(this, &STheatreBlockingCastView::RequestRebuild);
		}
	}
	if (UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get())
	{
		Group->OnChanged.AddSP(this, &STheatreBlockingCastView::RequestRebuild);
	}
	Rebuild();
}

STheatreBlockingCastView::~STheatreBlockingCastView()
{
	if (RebuildTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(RebuildTickHandle);
		RebuildTickHandle.Reset();
	}
}

bool STheatreBlockingCastView::IsTyping() const
{
	return (SpacingBox.IsValid() && SpacingBox->HasKeyboardFocus()) || (TravelBox.IsValid() && TravelBox->HasKeyboardFocus());
}

void STheatreBlockingCastView::RequestRebuild()
{
	if (bRebuildQueued)
	{
		return;
	}
	bRebuildQueued = true;
	// Next tick, never inside the click that changed the state; and not while a field of this view is being typed in (re-checked every
	// 0.1 s), so a read landing mid-typing does not tear the text box down.
	TWeakPtr<STheatreBlockingCastView> WeakThis = StaticCastSharedRef<STheatreBlockingCastView>(AsShared());
	RebuildTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float) -> bool
	{
		const TSharedPtr<STheatreBlockingCastView> Self = WeakThis.Pin();
		if (!Self.IsValid())
		{
			return false;
		}
		if (Self->IsTyping())
		{
			return true;
		}
		Self->bRebuildQueued = false;
		Self->RebuildTickHandle.Reset();
		Self->Rebuild();
		return false;
	}), 0.1f);
}

TArray<FString> STheatreBlockingCastView::GetLanes()
{
	TArray<FString> Characters;
	TArray<FString> Lanes;
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Mode)
	{
		return Lanes;
	}
	for (const FString& Prim : Mode->GetCast())
	{
		if (Prim.Contains(TEXT("/chr/")))
		{
			Characters.Add(Prim);
		}
	}
	// Ties first (lead 2026-10-25: "i couldn't figure out which two mannys are animated together"): each set of tied characters
	// together, in the Ties list's order, then everyone else in cast order.
	if (const FTheatreBlockingTieService* Ties = Mode->GetTieService())
	{
		for (const TheatreBlockingTies::FTieGroup& G : Ties->GetGraph().Groups)
		{
			for (const FString& Prim : G.Members)
			{
				if (Characters.Contains(Prim))
				{
					Lanes.AddUnique(Prim);
				}
			}
		}
	}
	for (const FString& Prim : Characters)
	{
		Lanes.AddUnique(Prim);
	}
	return Lanes;
}

TArray<FString> STheatreBlockingCastView::GetVisibleLanes()
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (Mode && Mode->GetState().IsGroup() && !Mode->GetState().bCastShowAll)
	{
		const FTheatreBlockingShellState& State = Mode->GetState();
		TArray<FString> Lanes;
		if (State.SelectedGroup.Contains(State.GroupLeader))
		{
			Lanes.Add(State.GroupLeader);
		}
		for (const FString& Prim : State.SelectedGroup)
		{
			Lanes.AddUnique(Prim);
		}
		return Lanes;
	}
	return GetLanes();
}

const FTheatreRouteMarkView* STheatreBlockingCastView::FindPreviewMark(const FString& TakePath, const FString& MarkName)
{
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	if (!Edit || TakePath.IsEmpty() || !Edit->GetView().bValid || Edit->GetView().TakePath != TakePath || !Edit->GetView().bHasPreview)
	{
		return nullptr;
	}
	return Edit->GetView().FindMark(MarkName);
}

void STheatreBlockingCastView::Rebuild()
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Host.IsValid() || !Mode)
	{
		return;
	}
	SpacingBox.Reset();
	TravelBox.Reset();

	const TArray<FString> Lanes = GetVisibleLanes();
	const FTheatreBlockingShellState& State = Mode->GetState();
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);

	if (Lanes.Num() == 0)
	{
		Body->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("CastTitle", "CAST"))
			.Font(CastFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.Accent")))
		];
		Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			MakeLine(Mode->GetCast().Num() == 0
				? FString(TEXT("The cast is empty. Use + Add, or turn on picking and click characters in the viewport."))
				: FString(TEXT("No characters in the cast. Props and cameras are edited on their own tabs.")), TEXT("Theatre.Colours.TextMuted"))
		];
		Host->SetContent(Body);
		return;
	}

	// Tray round 2 (defect 4): "CAST" + the Ties as ONE line of chips (collapsible); before, a wrapped sentence list ate the lanes' height.
	Body->AddSlot().AutoHeight()[ MakeTiesList() ];

	if (State.IsGroup())
	{
		Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ MakeTogetherHeader() ];
		const int32 Row = ResolveSelectedRow();
		if (Row != INDEX_NONE)
		{
			// The row's number as its column header shows it (rows in column order, 1-based).
			int32 Number = 0;
			int32 Counter = 0;
			for (const TheatreBlockingCast::FCastColumn& C : CastColumnsNow(Group))
			{
				if (C.Kind == TheatreBlockingCast::EColumnKind::Row)
				{
					++Counter;
					if (C.RowIndex == Row)
					{
						Number = Counter;
					}
				}
			}
			Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ MakeRowTools(Row, Number) ];
		}
	}
	else
	{
		// Tray round 2 wording: one short line, the sentence in the tooltip.
		Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(State.SelectedGroup.Num() == 1
				? FText::Format(LOCTEXT("OneTickedShort", "{0} ticked - tick another to direct them together"), FText::FromString(CastName(State.SelectedGroup[0])))
				: LOCTEXT("NoneTickedShort", "tick two or more to direct them together"))
			.ToolTipText(State.SelectedGroup.Num() == 1
				? FText::Format(LOCTEXT("OneTickedTip", "{0} is ticked. Tick another character to direct them together, or click a name to open its marks."), FText::FromString(CastName(State.SelectedGroup[0])))
				: LOCTEXT("NoneTickedTip", "Tick two or more characters (or Shift-click them in the viewport) to direct them together. Click a name to open its marks."))
			.Font(CastFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}
	if (!LocalError.IsEmpty())
	{
		Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))[ MakeLine(LocalError, TEXT("Theatre.Colours.Destructive")) ];
	}

	Body->AddSlot().FillHeight(1.f).Padding(FMargin(0.f, 4.f, 0.f, 0.f))
	[
		SNew(SScrollBox)
		.Orientation(Orient_Vertical)
		+ SScrollBox::Slot()
		[
			MakeGrid(Lanes)
		]
	];
	Host->SetContent(Body);
}

// =========================================================================================================
// Ties list (lead 2026-10-25)
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingCastView::MakeTiesList()
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const FTheatreBlockingTieService* Ties = Mode ? Mode->GetTieService() : nullptr;
	// Tray round 2 (defect 4 + 5): ONE wrapping line - "CAST", a collapse toggle "TIES (n)", then one CHIP per tie ("paler_1 → Bro_1 · with",
	// "trailer_1 → paler_1 · takedown"; the sentence and the click's action in its tooltip, a warning glyph for a tie naming another take),
	// then the untied / reading / unknown as small muted words. Before: a wrapped sentence per set, the untied line, the problems - the
	// lanes got one row of the tray.
	const int32 NumGroups = Ties ? Ties->GetGraph().Groups.Num() : 0;
	TSharedRef<SWrapBox> List = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 2.f));
	List->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("CastTitle", "CAST"))
		.Font(CastFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.Accent")))
	];
	List->AddSlot().VAlign(VAlign_Center)
	[
		SNew(SButton)
		.ButtonStyle(&FlatStyle)
		.ContentPadding(FMargin(2.f, 1.f))
		.IsFocusable(false)
		.ToolTipText(LOCTEXT("TiesTitleTip", "Characters whose takes are tied: \"Arrive with\" marks and takedowns. Click a tie to select them Together (or, for a takedown, to focus the attacker). Click here to show / hide the ties."))
		.OnClicked_Lambda([this]()
		{
			GCastTiesCollapsed = !GCastTiesCollapsed;
			RequestRebuild();
			return FReply::Handled();
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 3.f, 0.f))
			[
				STheatreDropDownPill::MakeChevron(CastColour(TEXT("Theatre.Colours.TextMuted")), STheatreDropDownPill::ChevronSizeFor(false), GCastTiesCollapsed ? -90.f : 0.f)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("TiesTitleCount", "TIES ({0})"), FText::AsNumber(NumGroups)))
				.Font(CastFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.TextMuted")))
			]
		]
	];
	if (!Ties || !Mode || GCastTiesCollapsed)
	{
		return List;
	}
	const TheatreBlockingTies::FTieGraph& Graph = Ties->GetGraph();
	const FTheatreBlockingShellState& State = Mode->GetState();

	for (int32 G = 0; G < Graph.Groups.Num(); ++G)
	{
		const TheatreBlockingTies::FTieGroup& Group = Graph.Groups[G];
		FString Focus;
		const bool bTogether = TheatreBlockingTies::RowAction(Graph, G, Focus) == TheatreBlockingTies::ERowAction::SelectTogether;
		// Bright = what the viewport draws bright: the focused character's set, or a set the Together selection sits in.
		bool bBright = Graph.GroupIndexOf(State.FocusedPrim) == G;
		if (State.IsGroup())
		{
			for (const FString& M : State.SelectedGroup)
			{
				bBright |= Graph.GroupIndexOf(M) == G;
			}
		}
		const FText Action = bTogether
			? FText::Format(LOCTEXT("TieRowTogetherTip", "{0}\nClick: select exactly these characters Together, {1} leading."),
				FText::FromString(TheatreBlockingTies::GroupName(Graph, G)), FText::FromString(TheatreBlockingTies::NameOf(Group.RootLeader)))
			: FText::Format(LOCTEXT("TieRowFocusTip", "{0}\nClick: focus {1} (its tab holds the takedown's tie and side)."),
				FText::FromString(TheatreBlockingTies::GroupName(Graph, G)), FText::FromString(TheatreBlockingTies::NameOf(Focus)));
		for (const TheatreBlockingTies::FTieChip& Chip : TheatreBlockingTies::TieChips(Graph, G))
		{
			const FText Tip = FText::Format(LOCTEXT("TieChipTip", "{0}\n{1}"), FText::FromString(Chip.Tooltip), Action);
			List->AddSlot().VAlign(VAlign_Center)
			[
				SNew(SBorder)
				.BorderImage(&PillBrush)
				.Padding(FMargin(0.f))
				[
					SNew(SButton)
					.ButtonStyle(&FlatStyle)
					.ContentPadding(FMargin(6.f, 1.f))
					.IsFocusable(false)
					.ToolTipText(Tip)
					.OnClicked_Lambda([G]()
					{
						// Next tick: the selection change rebuilds this view, which must not happen inside its own button's click.
						FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([G](float) -> bool
						{
							if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
							{
								FString What;
								if (M->ApplyTieRow(G, What))
								{
									UE_LOG(LogTemp, Display, TEXT("[blocking] ties: row %d -> %s"), G + 1, *What);
								}
							}
							return false;
						}), 0.f);
						return FReply::Handled();
					})
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 6.f, 0.f))
						[
							SNew(SBox).WidthOverride(10.f).HeightOverride(10.f)
							[
								SNew(SBorder)
								.BorderImage(&SwatchBrush)
								.BorderBackgroundColor(FSlateColor(TheatreBlockingTies::PaletteColour(Group.Colour)))
							]
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(FText::FromString(Chip.Text))
							.Font(CastFont(bBright ? TEXT("Theatre.Font.Label") : TEXT("Theatre.Font.Small")))
							.ColorAndOpacity(CastColour(bBright ? TEXT("Theatre.Colours.TextPrimary") : TEXT("Theatre.Colours.TextSecondary")))
						]
						// The old "(names paler_1's other take)": a small amber glyph, the sentence in the chip's tooltip.
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(4.f, 0.f, 0.f, 0.f))
						[
							SNew(SImage)
							.Visibility(Chip.bOtherTake ? EVisibility::Visible : EVisibility::Collapsed)
							.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AlertTriangle"))
							.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.Warning")))
							.DesiredSizeOverride(FVector2D(10.f, 10.f))
						]
					]
				]
			];
		}
	}
	// Small words after the chips; each sentence in its tooltip.
	auto AddWord = [&List](const FString& Text, const FString& Tooltip, const TCHAR* Colour)
	{
		List->AddSlot().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Text))
			.ToolTipText(FText::FromString(Tooltip))
			.Font(CastFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(CastColour(Colour))
		];
	};
	if (Graph.Groups.Num() == 0)
	{
		AddWord(Ties->IsReading() ? FString(TEXT("reading...")) : FString(TEXT("none yet")),
			TEXT("No characters are tied yet (Arrive with, or a takedown)."), TEXT("Theatre.Colours.TextMuted"));
	}
	else if (Ties->IsReading())
	{
		AddWord(TEXT("reading..."), TEXT("reading ties..."), TEXT("Theatre.Colours.TextMuted"));
	}
	const FString Untied = TheatreBlockingTies::UntiedLine(Graph);
	if (!Untied.IsEmpty() && Graph.Groups.Num() > 0)
	{
		AddWord(FString::Printf(TEXT("untied: %d"), Graph.Untied.Num()), Untied, TEXT("Theatre.Colours.TextMuted"));
	}
	if (Ties->GetReadProblems().Num() > 0)
	{
		FString All;
		for (const FString& Problem : Ties->GetReadProblems())
		{
			All += (All.IsEmpty() ? TEXT("") : TEXT("\n")) + FString(TEXT("ties unknown for ")) + Problem;
		}
		AddWord(FString::Printf(TEXT("ties unknown: %d"), Ties->GetReadProblems().Num()), All, TEXT("Theatre.Colours.Warning"));
	}
	return List;
}

// =========================================================================================================
// Header: "Together: ..." + leader, sync choice, spacing, + Row, notes
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingCastView::MakeTogetherHeader()
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	const FTheatreBlockingShellState& State = Mode->GetState();

	TArray<FString> Names;
	for (const FString& Prim : State.SelectedGroup)
	{
		Names.Add(Prim == State.GroupLeader ? FString::Printf(TEXT("%s (leader)"), *CastName(Prim)) : CastName(Prim));
	}

	// The leader drop-down. With "Arrive with" links among the selected characters, a new leader re-points them (ChangeLeader, one
	// Ctrl+Z) and the item is greyed with the reason when the links are not a star; with none there is nothing to re-point and the choice
	// only says who leads the next rows.
	bool bAnyLinkedRow = false;
	if (Group)
	{
		for (const TheatreRouteRow::FRow& Row : Group->GetMembership().Rows)
		{
			bAnyLinkedRow |= Row.Source == TheatreRouteRow::ERowSource::Synced;
		}
	}
	TArray<FTheatreDropDownPillItem> LeaderItems;
	bool bAnyChoice = false;
	FString WhyNotAny;
	for (const FString& Prim : State.SelectedGroup)
	{
		FTheatreDropDownPillItem Item;
		Item.Label = FText::FromString(CastName(Prim));
		Item.bChecked = Prim == State.GroupLeader;
		if (Prim == State.GroupLeader)
		{
			Item.Tooltip = LOCTEXT("LeaderCurrentTip", "Leads now: the others' marks arrive with this character's");
			Item.bEnabled = false;
		}
		else if (bAnyLinkedRow && Group)
		{
			FString WhyNot;
			Item.bEnabled = Group->CanChangeLeader(Prim, WhyNot);
			Item.Tooltip = Item.bEnabled
				? FText::Format(LOCTEXT("LeaderChangeTip", "{0} leads: every row's Arrive with is re-pointed to {0}'s marks, offsets kept exact. One Ctrl+Z."), FText::FromString(CastName(Prim)))
				: FText::FromString(WhyNot);
			if (!Item.bEnabled && WhyNotAny.IsEmpty())
			{
				WhyNotAny = WhyNot;
			}
			Item.Action = [Prim]()
			{
				if (UTheatreRouteGroupService* G = UTheatreRouteGroupService::Get())
				{
					G->ChangeLeader(Prim); // writes the links; the new leader is pushed with SetGroup by the mode below
				}
				if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
				{
					M->SetGroupLeader(Prim);
				}
			};
		}
		else
		{
			Item.Tooltip = FText::Format(LOCTEXT("LeaderNewRowsTip", "{0} leads the next rows (no Arrive with links to re-point yet)"), FText::FromString(CastName(Prim)));
			Item.Action = [Prim]()
			{
				if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
				{
					M->SetGroupLeader(Prim);
				}
			};
		}
		bAnyChoice |= Item.bEnabled;
		LeaderItems.Add(MoveTemp(Item));
	}

	TSharedRef<SWrapBox> Line1 = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8.f, 4.f));
	Line1->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(FText::Format(LOCTEXT("Together", "Together: {0}"), FText::FromString(FString::Join(Names, TEXT(", ")))))
		.Font(CastFont(TEXT("Theatre.Font.Label")))
		.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.TextPrimary")))
	];
	Line1->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STheatreDropDownPill)
		.Label(FText::Format(LOCTEXT("LeaderPill", "Leader: {0}"), FText::FromString(CastName(State.GroupLeader))))
		.ToolTipText(bAnyChoice || WhyNotAny.IsEmpty()
			? LOCTEXT("LeaderPillTip", "Who the others arrive with")
			: FText::Format(LOCTEXT("LeaderPillGreyTip", "The leader can't be changed here: {0}"), FText::FromString(WhyNotAny)))
		.Items(MoveTemp(LeaderItems))
		.bEnabled(bAnyChoice)
		.CornerRadius(CastPillRadius)
		.Placement(MenuPlacement_AboveAnchor)
	];

	// Sync choice (ruling 4), spacing (ruling 1), + Row. Tray round 2 (defect 4): on the SAME wrapping line as "Together" + the leader (the
	// tray is full width, so it is one line in practice; it wraps on a narrow window).
	const bool bEvery = State.SyncPolicy == TheatreRouteRow::ESyncPolicy::EveryMark;
	const TSharedRef<SWrapBox>& Line2 = Line1;
	Line2->AddSlot().VAlign(VAlign_Center).Padding(FMargin(8.f, 0.f, 0.f, 0.f))[ MakeLine(TEXT("Sync:"), TEXT("Theatre.Colours.TextMuted"), false) ];
	Line2->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("SyncEvery", "every mark"), LOCTEXT("SyncEveryTip", "Every row mark of the others arrives with the leader's"), []()
		{
			if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
			{
				M->SetSyncPolicy(TheatreRouteRow::ESyncPolicy::EveryMark);
			}
		}, true, bEvery)
	];
	Line2->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("SyncStops", "stops and goal"), LOCTEXT("SyncStopsTip", "Only the others' stops and their goal arrive with the leader; pass-through marks run loosely"), []()
		{
			if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
			{
				M->SetSyncPolicy(TheatreRouteRow::ESyncPolicy::StopsAndGoal);
			}
		}, true, !bEvery)
	];
	Line2->AddSlot().VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))[ MakeLine(TEXT("Spacing"), TEXT("Theatre.Colours.TextMuted"), false) ];
	Line2->AddSlot().VAlign(VAlign_Center)
	[
		MakeTextField(TheatreBlockingCast::FormatSeconds(State.RowSpacingCm), LOCTEXT("SpacingHint", "100"), 56.f,
			[this](const FString& Text) { CommitSpacing(Text); }, SpacingBox)
	];
	Line2->AddSlot().VAlign(VAlign_Center)[ MakeLine(TEXT("cm"), TEXT("Theatre.Colours.TextMuted"), false) ];
	const bool bArmed = Group && Group->IsRowPlacementArmed();
	Line2->AddSlot().VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
	[
		MakePill(bArmed ? LOCTEXT("RowArmed", "+ Row (click in the viewport, Esc stops)") : LOCTEXT("AddRow", "+ Row"),
			LOCTEXT("AddRowTipMoves", "Click in the viewport: one mark per character, side by side across the way they are going, one Ctrl+Z per row.\nWhile these characters are selected, dragging one row mark moves the row (they move together)."),
			[]()
			{
				if (UTheatreRouteGroupService* G = UTheatreRouteGroupService::Get())
				{
					G->SetRowPlacementArmed(!G->IsRowPlacementArmed());
				}
			}, Group != nullptr, bArmed)
	];
	TSharedRef<SVerticalBox> Header = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ Line1 ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))[ MakeLoosenBar() ];

	// What "Together" means for THIS selection (lead 2026-10-25: "what if i pick up paler and scaler?") - never silent. Tray round 2 (lead:
	// "too verbose"; the old lines repeated the tie text three times): ONE short line ("+ Row will tie paler_1 to scaler_1" amber, "already
	// tied - rows can still be added"), every sentence in its tooltip. The ties themselves are the chips above.
	TSharedRef<SWrapBox> Notes = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(12.f, 2.f));
	auto AddNote = [&Notes](const FString& Text, const FString& Tooltip, const TCHAR* Colour)
	{
		Notes->AddSlot().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Text))
			.ToolTipText(FText::FromString(Tooltip))
			.Font(CastFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(CastColour(Colour))
		];
	};
	if (const FTheatreBlockingTieService* Ties = Mode->GetTieService())
	{
		const TheatreBlockingTies::FTogetherSummary Summary = TheatreBlockingTies::TogetherSummary(Ties->GetGraph(), State.SelectedGroup, State.GroupLeader);
		if (!Summary.Text.IsEmpty())
		{
			AddNote(Summary.Text, Summary.Tooltip, Summary.bWarning ? TEXT("Theatre.Colours.Warning") : TEXT("Theatre.Colours.TextSecondary"));
		}
	}

	// The service's last refusal (red) / note (amber), unreadable members, rows that no longer line up - short words on the same notes line,
	// each sentence in its tooltip (tray round 2).
	if (Group)
	{
		if (!Group->GetLastRefusal().IsEmpty())
		{
			AddNote(TheatreBlockingCast::Shorten(Group->GetLastRefusal(), 60), Group->GetLastRefusal(), TEXT("Theatre.Colours.Destructive"));
		}
		if (!Group->GetLastNote().IsEmpty())
		{
			AddNote(TheatreBlockingCast::Shorten(Group->GetLastNote(), 60), Group->GetLastNote(), TEXT("Theatre.Colours.Warning"));
		}
		const TArray<FTheatreRouteGroupMember>& Members = Group->GetMembers();
		for (const FTheatreRouteGroupMember& M : Members)
		{
			if (M.TakePath.IsEmpty())
			{
				AddNote(FString::Printf(TEXT("%s: no Route take"), *M.DisplayName),
					FString::Printf(TEXT("%s has no Route take yet: open its tab and create one."), *M.DisplayName), TEXT("Theatre.Colours.Warning"));
			}
			else if (!M.ReadError.IsEmpty())
			{
				AddNote(FString::Printf(TEXT("%s: marks unreadable"), *M.DisplayName),
					FString::Printf(TEXT("%s's marks could not be read: %s"), *M.DisplayName, *M.ReadError), TEXT("Theatre.Colours.Destructive"));
			}
		}
		const TheatreRouteRow::FRowMembership& Membership = Group->GetMembership();
		// One note for every mismatch (they would all read the same short words); each one's sentence in the tooltip.
		FString MismatchShort;
		TArray<FString> MismatchTips;
		for (const TheatreRouteRow::FOrdinalMismatch& Mismatch : Membership.Mismatches)
		{
			TArray<FString> Counts;
			for (int32 M = 0; M < Mismatch.UnsyncedCountByMember.Num() && M < Members.Num(); ++M)
			{
				Counts.Add(FString::Printf(TEXT("%s %d"), *Members[M].DisplayName, Mismatch.UnsyncedCountByMember[M]));
			}
			const TheatreBlockingTies::FTogetherSummary Line = TheatreBlockingTies::RowMismatchLine(Counts);
			MismatchShort = Line.Text;
			MismatchTips.Add(Line.Tooltip);
		}
		if (!MismatchShort.IsEmpty())
		{
			AddNote(MismatchShort, FString::Join(MismatchTips, TEXT("\n")), TEXT("Theatre.Colours.Warning"));
		}
		if (Membership.bFullRowsCrossed)
		{
			AddNote(TEXT("rows: out of order"),
				TEXT("The rows are in a different order on different characters' routes: pass-through marks are not lined up."), TEXT("Theatre.Colours.Warning"));
		}
	}
	if (Notes->GetChildren()->Num() > 0)
	{
		Header->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))[ Notes ];
	}

	return SNew(SBorder)
		.BorderImage(&HeaderBrush)
		.Padding(FMargin(8.f, 5.f))
		[
			Header
		];
}

// =========================================================================================================
// Loosen a group (doc 129): the header's buttons and its one summary line
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingCastView::MakeLoosenBar()
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	if (!Mode)
	{
		return SNullWidget::NullWidget;
	}
	const FTheatreBlockingShellState& State = Mode->GetState();

	FString WhyNot;
	const bool bCan = Group && Group->CanLoosen(WhyNot);
	// A greyed button says why in its tooltip (a read or write still landing, or not together).
	auto Tip = [&WhyNot, bCan](const FText& Base)
	{
		return bCan ? Base : FText::Format(LOCTEXT("LoosenGreyTip", "{0}\nNot now: {1}."), Base, FText::FromString(WhyNot));
	};
	auto Press = [](TheatreRouteGroup::ELoosenAction Action)
	{
		return [Action]()
		{
			if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
			{
				M->LoosenGroup(Action);
			}
		};
	};

	TSharedRef<SWrapBox> Line = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	Line->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("LoosenPill", "Loosen"),
			Tip(LOCTEXT("LoosenTip", "Fills only blanks, at the base level (no stored level). Never touches the leader. Switches the sync to stops and goal. One Ctrl+Z.")),
			Press(TheatreRouteGroup::ELoosenAction::Loosen), bCan)
	];
	Line->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("LoosenMorePill", "more"),
			Tip(LOCTEXT("LoosenMoreTip", "Loosen a step more (the leader's own stored values move too, if it has any). One Ctrl+Z.")),
			Press(TheatreRouteGroup::ELoosenAction::More), bCan)
	];
	Line->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("LoosenLessPill", "less"),
			Tip(LOCTEXT("LoosenLessTip", "Loosen a step less (the leader's own stored values move too, if it has any). One Ctrl+Z.")),
			Press(TheatreRouteGroup::ELoosenAction::Less), bCan)
	];
	Line->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("LoosenClearPill", "clear"),
			Tip(LOCTEXT("LoosenClearTip", "Remove the stored pace and start delays. The sync stays as it is (stops and goal). One Ctrl+Z.")),
			Press(TheatreRouteGroup::ELoosenAction::Clear), bCan, false, true)
	];
	Line->AddSlot().VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
	[
		MakePill(LOCTEXT("ShowAllPill", "Show all"),
			LOCTEXT("ShowAllTip", "On: list the whole cast. Off: list only the characters together."),
			[bShowAll = State.bCastShowAll]()
			{
				if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
				{
					M->SetCastShowAll(!bShowAll);
				}
			}, true, State.bCastShowAll)
	];

	// The one summary line: how many of the others are loose, or - when the leader itself carries values - that the whole row moves with it.
	if (Group)
	{
		TArray<TheatreRouteGroup::FRowEditMember> Rows;
		for (const FTheatreRouteGroupMember& M : Group->GetMembers())
		{
			TheatreRouteGroup::FRowEditMember Row;
			Row.DisplayName = M.DisplayName;
			if (M.View.bValid)
			{
				Row.View = M.View;
			}
			Rows.Add(MoveTemp(Row));
		}
		const int32 Leader = Group->GetMembers().IndexOfByPredicate([&State](const FTheatreRouteGroupMember& M) { return M.PrimPath == State.GroupLeader; });
		Line->AddSlot().VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TheatreRouteGroup::LooseSummaryLine(Rows, Leader)))
			.Font(CastFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.TextSecondary")))
		];
	}
	return Line;
}

// =========================================================================================================
// Row tools (the selected column)
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingCastView::MakeRowTools(int32 RowIndex, int32 RowNumber)
{
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Group || !Mode || !Group->GetMembership().Rows.IsValidIndex(RowIndex))
	{
		return SNullWidget::NullWidget;
	}
	const TArray<FTheatreRouteGroupMember>& Members = Group->GetMembers();
	const TheatreRouteRow::FRow& Row = Group->GetMembership().Rows[RowIndex];
	const FString Leader = Mode->GetState().GroupLeader;
	const int32 LeaderIndex = CastMemberIndex(Group, Leader);

	// The gait every member's leg into the row mark has (the menu checks it), or none when they differ.
	FString CommonGait;
	bool bGaitMixed = false;
	const FTheatreRouteMarkView* LeaderMark = nullptr;
	for (int32 M = 0; M < Members.Num() && M < Row.MarkIndexByMember.Num(); ++M)
	{
		const int32 I = Row.MarkIndexByMember[M];
		if (I == INDEX_NONE || !Members[M].View.Marks.IsValidIndex(I))
		{
			continue;
		}
		const FTheatreRouteMarkView& Mark = Members[M].View.Marks[I];
		const FString Gait = Mark.Gait.IsEmpty() ? FString(TEXT("auto")) : Mark.Gait;
		if (CommonGait.IsEmpty())
		{
			CommonGait = Gait;
		}
		else if (CommonGait != Gait)
		{
			bGaitMixed = true;
		}
		if (M == LeaderIndex)
		{
			LeaderMark = &Mark;
		}
	}

	TArray<FTheatreDropDownPillItem> GaitItems;
	for (const TCHAR* Gait : { TEXT("auto"), TEXT("walk"), TEXT("run"), TEXT("sprint") }) // theatre_py _route_take.GAITS (there is no jog)
	{
		FTheatreDropDownPillItem Item;
		Item.Label = FText::FromString(Gait);
		Item.bChecked = !bGaitMixed && CommonGait == Gait;
		Item.Tooltip = FText::Format(LOCTEXT("RowGaitItemTip", "Every character's leg into this row: {0}"), FText::FromString(Gait));
		Item.Action = [RowIndex, G = FString(Gait)]()
		{
			if (UTheatreRouteGroupService* S = UTheatreRouteGroupService::Get())
			{
				S->SetRowGait(RowIndex, G);
			}
		};
		GaitItems.Add(MoveTemp(Item));
	}

	TArray<FTheatreDropDownPillItem> BeatItems;
	{
		// MY call: idle only, 1 s like the single-character + Beat (the row call takes one duration for every member; turn needs a turn
		// angle and sitOn / lookAt a place / target, which the row API does not carry). Lengths are edited per character afterwards.
		FTheatreDropDownPillItem Item;
		Item.Label = LOCTEXT("RowBeatIdle", "idle (1 s)");
		Item.Tooltip = LOCTEXT("RowBeatIdleTip", "Every character waits 1 s at its mark in this row (elastic on the others when that is on)");
		Item.Action = [this, RowIndex]()
		{
			if (UTheatreRouteGroupService* S = UTheatreRouteGroupService::Get())
			{
				S->AddRowBeat(RowIndex, TEXT("idle"), 1.0, bElasticOnFollowers);
			}
		};
		BeatItems.Add(MoveTemp(Item));
	}

	const FString LeaderName = CastName(Leader);
	const FString TravelValue = (LeaderMark && LeaderMark->TravelSeconds.IsSet()) ? TheatreBlockingCast::FormatSeconds(LeaderMark->TravelSeconds.GetValue()) : FString();

	TSharedRef<SWrapBox> Tools = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(FText::Format(LOCTEXT("RowToolsTitle", "Row {0}:"), FText::AsNumber(RowNumber)))
		.Font(CastFont(TEXT("Theatre.Font.Label")))
		.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.Accent")))
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STheatreDropDownPill)
		.Label(FText::Format(LOCTEXT("RowGaitPill", "gait: {0}"), FText::FromString(bGaitMixed ? FString(TEXT("mixed")) : CommonGait)))
		.ToolTipText(LOCTEXT("RowGaitTip", "The gait of every character's leg into this row"))
		.Items(MoveTemp(GaitItems))
		.CornerRadius(CastPillRadius)
		.Placement(MenuPlacement_AboveAnchor)
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		MakeLine(FString::Printf(TEXT("time (%s's leg)"), *LeaderName), TEXT("Theatre.Colours.TextMuted"), false)
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		SNew(SBox)
		.IsEnabled(LeaderMark != nullptr)
		.ToolTipText(LeaderMark
			? FText::Format(LOCTEXT("RowTravelTip", "Only {0}'s leg into this row: the others keep pace through Arrive with (a set time on them would switch that off). Blank = natural."), FText::FromString(LeaderName))
			: FText::Format(LOCTEXT("RowTravelNoLeader", "{0} has no mark in this row"), FText::FromString(LeaderName)))
		[
			MakeTextField(TravelValue, LOCTEXT("RowTravelHint", "natural"), 60.f, [this, RowIndex](const FString& Text) { CommitRowTravel(RowIndex, Text); }, TravelBox)
		]
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STheatreDropDownPill)
		.Label(LOCTEXT("RowAddBeat", "+ Beat"))
		.ToolTipText(LOCTEXT("RowAddBeatTip", "Add a beat to every character's mark in this row"))
		.Items(MoveTemp(BeatItems))
		.CornerRadius(CastPillRadius)
		.Placement(MenuPlacement_AboveAnchor)
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("ElasticOnFollowers", "elastic on followers"),
			FText::Format(LOCTEXT("ElasticOnFollowersTip", "+ Beat makes the others' beats elastic: they wait there as long as it takes to arrive with {0}"), FText::FromString(LeaderName)),
			[this]()
			{
				bElasticOnFollowers = !bElasticOnFollowers;
				RequestRebuild();
			}, true, bElasticOnFollowers)
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("RowAcceptVault", "Accept vault"),
			LOCTEXT("RowAcceptVaultTip", "Every character whose leg into this row has a vault suggestion over the same obstacle gets its own pass-by mark on it; the others walk around and are listed"),
			[RowIndex]()
			{
				if (UTheatreRouteGroupService* S = UTheatreRouteGroupService::Get())
				{
					S->AcceptRowVault(RowIndex);
				}
			})
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("RowReLay", "Re-lay row"),
			LOCTEXT("RowReLayTip", "Re-space this row across the way the characters are going, at the spacing above, centred where it is now"),
			[RowIndex]()
			{
				if (UTheatreRouteGroupService* S = UTheatreRouteGroupService::Get())
				{
					S->ReLayRow(RowIndex);
				}
			})
	];
	Tools->AddSlot().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("RowDelete", "Delete row"),
			LOCTEXT("RowDeleteTip", "Remove every character's mark in this row. Ctrl+Z brings the whole row back."),
			[RowIndex]()
			{
				if (UTheatreRouteGroupService* S = UTheatreRouteGroupService::Get())
				{
					S->DeleteRow(RowIndex);
				}
			}, Row.Source == TheatreRouteRow::ERowSource::Synced || Row.Source == TheatreRouteRow::ERowSource::Ordinal, false, true)
	];
	return Tools;
}

// =========================================================================================================
// Grid: lane headers on the left (fixed), columns of cells on the right (scroll sideways)
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingCastView::MakeGrid(const TArray<FString>& Lanes)
{
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	const TArray<TheatreBlockingCast::FCastColumn> Columns = CastColumnsNow(Group);
	const int32 SelectedRow = ResolveSelectedRow();

	TSharedRef<SVerticalBox> HeaderColumn = SNew(SVerticalBox);
	HeaderColumn->AddSlot().AutoHeight()[ SNew(SBox).HeightOverride(CastColumnHeaderHeight) ];

	TSharedRef<SVerticalBox> CellRows = SNew(SVerticalBox);
	{
		TSharedRef<SHorizontalBox> Headers = SNew(SHorizontalBox);
		int32 RowNumber = 0;
		for (const TheatreBlockingCast::FCastColumn& Column : Columns)
		{
			if (Column.Kind == TheatreBlockingCast::EColumnKind::Row)
			{
				++RowNumber;
			}
			Headers->AddSlot().AutoWidth().Padding(FMargin(0.f, 0.f, CastCellGap, 0.f))[ MakeColumnHeader(Column, RowNumber) ];
		}
		CellRows->AddSlot().AutoHeight()[ Headers ];
	}

	for (const FString& Lane : Lanes)
	{
		HeaderColumn->AddSlot().AutoHeight().Padding(FMargin(0.f, CastCellGap, 0.f, 0.f))[ MakeLaneHeader(Lane) ];

		TSharedRef<SHorizontalBox> Cells = SNew(SHorizontalBox);
		const int32 M = (Group && Group->IsGroupMode()) ? CastMemberIndex(Group, Lane) : INDEX_NONE;
		if (M == INDEX_NONE)
		{
			Cells->AddSlot().AutoWidth()
			[
				SNew(SBox)
				.HeightOverride(CastCellHeight)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("LaneUntickedShort", "tick to direct together"))
					.ToolTipText(LOCTEXT("LaneUntickedTip", "Tick to direct with the others - or click the name to open its marks."))
					.Font(CastFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.TextMuted")))
				]
			];
		}
		else
		{
			const FTheatreRouteGroupMember& Member = Group->GetMembers()[M];
			if (!Member.View.bValid)
			{
				Cells->AddSlot().AutoWidth()
				[
					SNew(SBox)
					.HeightOverride(CastCellHeight)
					.VAlign(VAlign_Center)
					[
						MakeLine(Member.TakePath.IsEmpty() ? FString(TEXT("no Route take")) : (Member.ReadError.IsEmpty() ? FString(TEXT("reading...")) : FString(TEXT("could not be read"))),
							TEXT("Theatre.Colours.TextMuted"), false)
					]
				];
			}
			for (const TheatreBlockingCast::FCastColumn& Column : Columns)
			{
				const int32 I = Column.MarkIndexByMember.IsValidIndex(M) ? Column.MarkIndexByMember[M] : INDEX_NONE;
				const bool bSelected = Column.Kind == TheatreBlockingCast::EColumnKind::Row && Column.RowIndex == SelectedRow && SelectedRow != INDEX_NONE;
				Cells->AddSlot().AutoWidth().Padding(FMargin(0.f, 0.f, CastCellGap, 0.f))
				[
					(I == INDEX_NONE || !Member.View.Marks.IsValidIndex(I))
						? StaticCastSharedRef<SWidget>(SNew(SBox).WidthOverride(CastCellWidth).HeightOverride(CastCellHeight))
						: MakeCell(Member.View, I, bSelected, Member.bPreviewPending)
				];
			}
		}
		CellRows->AddSlot().AutoHeight().Padding(FMargin(0.f, CastCellGap, 0.f, 0.f))[ Cells ];
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		[
			SNew(SBox)
			.WidthOverride(CastLaneHeaderWidth)
			[
				HeaderColumn
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			SNew(SScrollBox)
			.Orientation(Orient_Horizontal)
			+ SScrollBox::Slot()
			[
				CellRows
			]
		];
}

TSharedRef<SWidget> STheatreBlockingCastView::MakeLaneHeader(const FString& Prim)
{
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const bool bLeader = Mode && Mode->GetState().IsGroup() && Mode->GetState().GroupLeader == Prim;
	const FString Label = bLeader ? FString::Printf(TEXT("%s (leader)"), *CastName(Prim)) : CastName(Prim);
	const bool bFocused = Mode && Mode->GetState().FocusedPrim == Prim;

	// Ties (lead 2026-10-25): the set's colour as a stripe, and what ties this character ("leads Bro_1, paler_1", "taken down by
	// trailer_1") under the name. Untied: no stripe, no label.
	FString TieLabel;
	TOptional<FLinearColor> TieColour;
	if (const FTheatreBlockingTieService* Ties = Mode ? Mode->GetTieService() : nullptr)
	{
		const TheatreBlockingTies::FTieGraph& Graph = Ties->GetGraph();
		const int32 G = Graph.GroupIndexOf(Prim);
		if (G != INDEX_NONE)
		{
			TieColour = TheatreBlockingTies::PaletteColour(Graph.Groups[G].Colour);
			TieLabel = TheatreBlockingTies::LaneLabel(Graph, Prim);
		}
	}

	// Doc 129: this take's stored looseness as small chips under the name ("pace -3 %", "leaves +0.25 s"); nothing when it has none.
	FString LooseChips;
	if (const UTheatreRouteGroupService* LooseGroup = UTheatreRouteGroupService::Get())
	{
		if (const FTheatreRouteGroupMember* Read = LooseGroup->FindRead(Prim); Read && Read->View.bValid)
		{
			TArray<FString> Chips;
			const FString Pace = TheatreRouteGroup::LoosePaceChip(Read->View.Loose);
			const FString Leaves = TheatreRouteGroup::LooseStartDelayChip(Read->View);
			if (!Pace.IsEmpty())
			{
				Chips.Add(Pace);
			}
			if (!Leaves.IsEmpty())
			{
				Chips.Add(Leaves);
			}
			LooseChips = FString::Join(Chips, TEXT("  "));
		}
	}

	return SNew(SBox)
		.HeightOverride(CastCellHeight)
		[
			// The focused character's lane is outlined (its ties draw bright in the viewport).
			SNew(SBorder)
			.BorderImage(bFocused ? &LaneFocusBrush : &HeaderBrush)
			.Padding(FMargin(bFocused ? 2.f : 0.f))
			[
			SNew(SBorder)
			.BorderImage(&HeaderBrush)
			.Padding(FMargin(4.f, 2.f))
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Fill).Padding(FMargin(0.f, 2.f, 4.f, 2.f))
				[
					SNew(SBox)
					.WidthOverride(4.f)
					.Visibility(TieColour.IsSet() ? EVisibility::Visible : EVisibility::Hidden)
					[
						SNew(SBorder)
						.BorderImage(&SwatchBrush)
						.BorderBackgroundColor(FSlateColor(TieColour.Get(FLinearColor::Transparent)))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 4.f, 0.f))
				[
					SNew(SCheckBox)
					.IsFocusable(false)
					.ToolTipText(LOCTEXT("LaneTickTip", "Direct this character together with the other ticked ones"))
					.IsChecked_Lambda([Prim]()
					{
						const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
						return (M && M->GetState().SelectedGroup.Contains(Prim)) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this, Prim](ECheckBoxState NewState)
					{
						SetLaneTicked(Prim, NewState == ECheckBoxState::Checked);
					})
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(&FlatStyle)
					.ContentPadding(FMargin(4.f, 2.f))
					.IsFocusable(false)
					.ToolTipText(LOCTEXT("LaneNameTip", "Click: open this character's marks. Ctrl-click: tick / untick. Shift-click: tick every character from the last one clicked."))
					.OnClicked_Lambda([this, Prim]()
					{
						HandleLaneClicked(Prim);
						return FReply::Handled();
					})
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock)
							.Text(FText::FromString(Label))
							.Font(CastFont(TEXT("Theatre.Font.Label")))
							.ColorAndOpacity(CastColour(bLeader ? TEXT("Theatre.Colours.Accent") : TEXT("Theatre.Colours.TextPrimary")))
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock)
							.Visibility(TieLabel.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
							.Text(FText::FromString(TieLabel))
							.ToolTipText(FText::FromString(TieLabel))
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.Font(CastFont(TEXT("Theatre.Font.Small")))
							.ColorAndOpacity(FSlateColor(TieColour.Get(FLinearColor::White)))
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock)
							.Visibility(LooseChips.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
							.Text(FText::FromString(LooseChips))
							.ToolTipText(LOCTEXT("LooseChipsTip", "This character's stored looseness: a pace faster (+) or slower (-) than natural (pace +3 % walks 3 % faster, pace -3 % walks 3 % slower), and how long it leaves after the leader's clock."))
							.Font(CastFont(TEXT("Theatre.Font.Small")))
							.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.Warning")))
						]
					]
				]
			]
			]
		];
}

TSharedRef<SWidget> STheatreBlockingCastView::MakeColumnHeader(const TheatreBlockingCast::FCastColumn& Column, int32 RowNumber)
{
	FText Label;
	FText Tooltip;
	const TCHAR* Colour = TEXT("Theatre.Colours.TextMuted");
	switch (Column.Kind)
	{
	case TheatreBlockingCast::EColumnKind::Start:
		Label = LOCTEXT("ColumnStart", "START");
		Tooltip = LOCTEXT("ColumnStartTip", "Where each character stands at the start of the shot");
		break;
	case TheatreBlockingCast::EColumnKind::Row:
		Label = FText::Format(LOCTEXT("ColumnRow", "Row {0}"), FText::AsNumber(RowNumber));
		Tooltip = LOCTEXT("ColumnRowTip", "Click to select this row: its tools appear above");
		Colour = TEXT("Theatre.Colours.TextPrimary");
		break;
	default:
		Label = Column.bOutOfOrder ? LOCTEXT("ColumnOutOfOrder", "out of row order") : LOCTEXT("ColumnOwn", "on its own");
		Tooltip = Column.bOutOfOrder
			? LOCTEXT("ColumnOutOfOrderTip", "This mark belongs to a row, but the rows are in a different order on different routes, so it is shown apart")
			: LOCTEXT("ColumnOwnTip", "A mark in no row: it moves alone");
		break;
	}

	const bool bRow = Column.Kind == TheatreBlockingCast::EColumnKind::Row;
	const int32 RowIndex = Column.RowIndex;
	const bool bSelected = bRow && RowIndex != INDEX_NONE && RowIndex == ResolveSelectedRow();
	TSharedRef<SWidget> Text = SNew(STextBlock)
		.Text(Label)
		.Font(CastFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(CastColour(bSelected ? TEXT("Theatre.Colours.Accent") : Colour));

	TSharedRef<SWidget> Content = bRow
		? StaticCastSharedRef<SWidget>(SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(4.f, 1.f))
			.IsFocusable(false)
			.ToolTipText(Tooltip)
			.OnClicked_Lambda([this, RowIndex, bSelected]()
			{
				if (bSelected)
				{
					SelectedColumnKey.Reset(); // a second click deselects
				}
				else
				{
					SelectRow(RowIndex);
				}
				RequestRebuild();
				return FReply::Handled();
			})
			[
				Text
			])
		: StaticCastSharedRef<SWidget>(SNew(SBox).ToolTipText(Tooltip).Padding(FMargin(4.f, 1.f))[ Text ]);

	return SNew(SBox)
		.WidthOverride(CastCellWidth)
		.HeightOverride(CastColumnHeaderHeight)
		.VAlign(VAlign_Center)
		[
			Content
		];
}

TSharedRef<SWidget> STheatreBlockingCastView::MakeCell(const FTheatreRouteTakeView& View, int32 MarkIndex, bool bInSelectedColumn, bool bPredicting)
{
	const FTheatreRouteMarkView& Mark = View.Marks[MarkIndex];
	// Doc 94 17d: the group service merges each member's own solve preview into its view (leaders first, so a follower's late / early is
	// against its leader's number). Without one (preview switched off, not a character take) the edit service's preview of the take it
	// observes is used when it is this take; otherwise arrive times and badges are left out, never guessed.
	const FTheatreRouteMarkView* Preview = View.bHasPreview ? &Mark : FindPreviewMark(View.TakePath, Mark.Name);
	FTheatreRouteSyncView Sync = Mark.Sync;
	if (bPredicting)
	{
		// The stored link only ("with Manny1 +0.5 s"): a carried late / early would describe the marks before the edit.
		Sync.bHasPreview = false;
		Sync.Status.Reset();
		Sync.Message.Reset();
		Sync.LateSeconds = 0.0;
		Sync.EarlySeconds = 0.0;
		Sync.Basis.Reset();
		Sync.TargetSeconds.Reset();
	}
	else if (Preview && Preview->Sync.bSet && Preview->Sync.bHasPreview)
	{
		Sync = Preview->Sync;
	}

	FString Second = MarkIndex == 0 ? FString() : (Mark.Gait.IsEmpty() ? FString(TEXT("auto")) : Mark.Gait);
	const FString Predicted = bPredicting ? FString(TEXT("predicting..."))
		: (Preview && Preview->ArriveSeconds.IsSet()) ? FString::Printf(TEXT("arrive %.1fs"), Preview->ArriveSeconds.GetValue()) : FString();
	if (!Predicted.IsEmpty())
	{
		Second = Second.IsEmpty() ? Predicted : FString::Printf(TEXT("%s, %s"), *Second, *Predicted);
	}

	TheatreBlockingCast::FSyncStatusLine Badge = TheatreBlockingCast::SyncCellBadge(Sync);
	if (Badge.Text.IsEmpty() && Mark.FollowedBy.Num() > 0)
	{
		Badge.Text = Mark.FollowedBy.Num() == 1 ? FString(TEXT("1 arrives with it")) : FString::Printf(TEXT("%d arrive with it"), Mark.FollowedBy.Num());
	}
	FString Tip = !Sync.bSet ? TheatreBlockingCast::FollowedByNote(Mark.FollowedBy)
		: FString::Printf(TEXT("%s\n%s"), *TheatreBlockingCast::SyncPillLabel(Sync), *TheatreBlockingCast::SyncStatusLine(Sync).Text);
	if (!bPredicting && Sync.bSet)
	{
		// "predicted from Manny1's plan (not recorded yet)" - the leader number's source (doc 94 5.4, resolved by the preview).
		const FString Basis = TheatreBlockingCast::SyncBasisLine(Sync);
		if (!Basis.IsEmpty())
		{
			Tip += TEXT("\n") + Basis;
		}
	}
	if (!bPredicting && View.bHasPreview && !View.bPreviewOk && !View.PreviewMessage.IsEmpty())
	{
		Tip += (Tip.IsEmpty() ? TEXT("") : TEXT("\n")) + View.PreviewMessage;
	}
	// Doc 95 C3: a takedown on this mark ("takedown by Manny2" / "takedown of Manny1"; red for a validity problem, amber for an amber
	// prediction). It takes the badge line - the cell has room for one - and the "Arrive with" badge, if any, moves to the tooltip with
	// the takedown's card lines (MY call: the takedown is the last thing the character does, so it is the more important word here).
	for (const FTheatreRouteBeatView& Beat : Mark.Beats)
	{
		if (Beat.Kind != TEXT("paired"))
		{
			continue;
		}
		const FTheatreRouteBeatView* PreviewBeat = Preview
			? Preview->Beats.FindByPredicate([&Beat](const FTheatreRouteBeatView& B) { return B.Name == Beat.Name; }) : nullptr;
		const TheatreBlockingPair::FAuthored Pair = TheatreBlockingPair::AuthoredOf(Beat);
		const TheatreBlockingPair::FPreview PairPreview = (bPredicting || !PreviewBeat) ? TheatreBlockingPair::FPreview() : TheatreBlockingPair::PreviewOf(*PreviewBeat);
		const TheatreBlockingCast::FSyncStatusLine PairBadge = TheatreBlockingPair::CellBadge(Pair, PairPreview, FString());
		if (PairBadge.Text.IsEmpty())
		{
			break;
		}
		if (!Badge.Text.IsEmpty())
		{
			Tip += (Tip.IsEmpty() ? TEXT("") : TEXT("\n")) + Badge.Text;
		}
		Badge = PairBadge;
		const TArray<TheatreBlockingPair::FLine> Lines = Pair.IsVictim()
			? TheatreBlockingPair::VictimCardLines(Pair, PairPreview, bPredicting)
			: TheatreBlockingPair::AttackerCardLines(Pair, PairPreview, Preview ? Preview->ArriveSeconds : TOptional<double>(), FString(), bPredicting);
		for (const TheatreBlockingPair::FLine& Line : Lines)
		{
			Tip += (Tip.IsEmpty() ? TEXT("") : TEXT("\n")) + Line.Text;
		}
		for (const TheatreBlockingPair::FLine& Line : TheatreBlockingPair::ProblemLines(Pair))
		{
			Tip += TEXT("\n") + Line.Text;
		}
		if (TheatreBlockingPair::IsNotRecordableYet(Pair))
		{
			Tip += TEXT("\n") + TheatreBlockingPair::NotRecordableLine();
		}
		break;
	}

	return SNew(SBox)
		.WidthOverride(CastCellWidth)
		.HeightOverride(CastCellHeight)
		.ToolTipText(FText::FromString(Tip))
		[
			SNew(SBorder)
			.BorderImage(bInSelectedColumn ? &CellSelectedBrush : &CellBrush)
			.Padding(FMargin(2.f))
			[
				SNew(SBorder)
				.BorderImage(&CellBrush)
				.Padding(FMargin(6.f, 3.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(FString::Printf(TEXT("%s  %s"), *Mark.Name, *Mark.Kind)))
						.Font(CastFont(TEXT("Theatre.Font.Label")))
						.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.TextPrimary")))
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(Second))
						.Font(CastFont(TEXT("Theatre.Font.Small")))
						.ColorAndOpacity(CastColour(TEXT("Theatre.Colours.TextSecondary")))
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(Badge.Text))
						.Font(CastFont(TEXT("Theatre.Font.Small")))
						.ColorAndOpacity(CastColour(CastToneColour(Badge.Tone)))
					]
				]
			]
		];
}

// =========================================================================================================
// Small factories
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingCastView::MakePill(const FText& Label, const FText& Tooltip, TFunction<void()> OnClicked, bool bEnabled, bool bOn, bool bDestructive)
{
	const TCHAR* TextToken = !bEnabled ? TEXT("Theatre.Colours.TextMuted") : (bDestructive ? TEXT("Theatre.Colours.Destructive") : TEXT("Theatre.Colours.TextPrimary"));
	return SNew(SBorder)
		.BorderImage(bOn ? &PillOnBrush : &PillBrush)
		.Padding(FMargin(0.f))
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(10.f, 3.f))
			.IsFocusable(false)
			.IsEnabled(bEnabled)
			.ToolTipText(Tooltip)
			.OnClicked_Lambda([OnClicked]()
			{
				if (OnClicked)
				{
					OnClicked();
				}
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(CastFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(CastColour(TextToken))
			]
		];
}

TSharedRef<SWidget> STheatreBlockingCastView::MakeTextField(const FString& Value, const FText& Hint, float Width, TFunction<void(const FString&)> OnCommit, TSharedPtr<SEditableTextBox>& OutBox)
{
	return SNew(SBox)
		.WidthOverride(Width)
		[
			SAssignNew(OutBox, SEditableTextBox)
			.Text(FText::FromString(Value))
			.HintText(Hint)
			.Font(CastFont(TEXT("Theatre.Font.Small")))
			.SelectAllTextWhenFocused(true)
			// Release keyboard focus on Enter: Ctrl+Z / Ctrl+Y only reach the undo buffer when no text box owns them.
			.ClearKeyboardFocusOnCommit(true)
			.OnTextCommitted_Lambda([OnCommit, Value](const FText& NewText, ETextCommit::Type CommitType)
			{
				if (CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus)
				{
					return;
				}
				const FString Entered = NewText.ToString().TrimStartAndEnd();
				if (Entered == Value.TrimStartAndEnd())
				{
					return; // unchanged: no write, no undo step
				}
				if (OnCommit)
				{
					OnCommit(Entered);
				}
			})
		];
}

TSharedRef<SWidget> STheatreBlockingCastView::MakeLine(const FString& Text, const TCHAR* ColourToken, bool bWrap)
{
	return SNew(STextBlock)
		.Text(FText::FromString(Text))
		.AutoWrapText(bWrap)
		.Font(CastFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(CastColour(ColourToken));
}

// =========================================================================================================
// Selection and edits
// =========================================================================================================

void STheatreBlockingCastView::SetLaneTicked(const FString& Prim, bool bTicked)
{
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Mode)
	{
		return;
	}
	if (bTicked)
	{
		Mode->AddToGroup(Prim);
	}
	else
	{
		Mode->RemoveFromGroup(Prim);
	}
	AnchorLane = Prim;
}

void STheatreBlockingCastView::HandleLaneClicked(const FString& Prim)
{
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Mode)
	{
		return;
	}
	const FModifierKeysState Keys = FSlateApplication::Get().GetModifierKeys();
	if (Keys.IsControlDown())
	{
		SetLaneTicked(Prim, !Mode->GetState().SelectedGroup.Contains(Prim));
		return;
	}
	if (Keys.IsShiftDown())
	{
		// Tick every lane between the last one clicked and this one (both included); nothing is unticked.
		const TArray<FString> Lanes = GetLanes();
		const int32 To = Lanes.IndexOfByKey(Prim);
		const int32 From = AnchorLane.IsEmpty() ? INDEX_NONE : Lanes.IndexOfByKey(AnchorLane);
		if (To != INDEX_NONE)
		{
			const int32 Lo = From == INDEX_NONE ? To : FMath::Min(From, To);
			const int32 Hi = From == INDEX_NONE ? To : FMath::Max(From, To);
			for (int32 I = Lo; I <= Hi; ++I)
			{
				Mode->AddToGroup(Lanes[I]); // already ticked = a no-op
			}
		}
		AnchorLane = Prim;
		return;
	}
	// A plain click opens the character's own tab (its detail editor); the selection stays as it is. Next tick: switching tabs destroys
	// this view, which must not happen inside its own button's click.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Prim](float) -> bool
	{
		if (FTheatreBlockingMode* M = FTheatreBlockingMode::Get())
		{
			M->SetSelectedTab(Prim);
		}
		return false;
	}), 0.f);
}

void STheatreBlockingCastView::CommitSpacing(const FString& Text)
{
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const FString T = Text.TrimStartAndEnd();
	const double Value = T.IsNumeric() ? FCString::Atod(*T) : -1.0;
	if (!Mode || !T.IsNumeric() || !FMath::IsFinite(Value) || Value <= 0.0)
	{
		LocalError = FString::Printf(TEXT("Spacing '%s' is not a number of centimetres greater than 0."), *Text);
		RequestRebuild();
		return;
	}
	LocalError.Reset();
	if (!Mode->SetRowSpacingCm(Value))
	{
		RequestRebuild(); // unchanged: put the stored value back in the field
	}
}

void STheatreBlockingCastView::CommitRowTravel(int32 RowIndex, const FString& Text)
{
	UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	if (!Group)
	{
		return;
	}
	const FString T = Text.TrimStartAndEnd().ToLower();
	if (T.IsEmpty() || T == TEXT("natural"))
	{
		LocalError.Reset();
		Group->SetRowTravelSeconds(RowIndex, TOptional<double>());
		return;
	}
	const double Seconds = T.IsNumeric() ? FCString::Atod(*T) : -1.0;
	if (!T.IsNumeric() || !FMath::IsFinite(Seconds) || Seconds <= 0.0)
	{
		LocalError = FString::Printf(TEXT("Travel time '%s' is not a number of seconds greater than 0 (leave it blank, or type 'natural', for the natural pace)."), *Text);
		RequestRebuild();
		return;
	}
	LocalError.Reset();
	Group->SetRowTravelSeconds(RowIndex, Seconds);
}

int32 STheatreBlockingCastView::ResolveSelectedRow() const
{
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	if (!Group || !Group->IsGroupMode() || SelectedColumnKey.IsEmpty())
	{
		return INDEX_NONE;
	}
	FString TakePath, MarkName;
	if (!SelectedColumnKey.Split(TEXT("|"), &TakePath, &MarkName))
	{
		return INDEX_NONE;
	}
	const TArray<FTheatreRouteGroupMember>& Members = Group->GetMembers();
	const TArray<TheatreRouteRow::FRow>& Rows = Group->GetMembership().Rows;
	for (int32 M = 0; M < Members.Num(); ++M)
	{
		if (Members[M].View.TakePath != TakePath)
		{
			continue;
		}
		for (int32 R = 0; R < Rows.Num(); ++R)
		{
			const int32 I = Rows[R].MarkIndexByMember.IsValidIndex(M) ? Rows[R].MarkIndexByMember[M] : INDEX_NONE;
			if (Members[M].View.Marks.IsValidIndex(I) && Members[M].View.Marks[I].Name == MarkName)
			{
				return R;
			}
		}
	}
	return INDEX_NONE;
}

void STheatreBlockingCastView::SelectRow(int32 RowIndex)
{
	SelectedColumnKey.Reset();
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	if (!Group || !Group->GetMembership().Rows.IsValidIndex(RowIndex))
	{
		return;
	}
	const TArray<FTheatreRouteGroupMember>& Members = Group->GetMembers();
	const TheatreRouteRow::FRow& Row = Group->GetMembership().Rows[RowIndex];
	for (int32 M = 0; M < Members.Num() && M < Row.MarkIndexByMember.Num(); ++M)
	{
		const int32 I = Row.MarkIndexByMember[M];
		if (Members[M].View.Marks.IsValidIndex(I))
		{
			SelectedColumnKey = Members[M].View.TakePath + TEXT("|") + Members[M].View.Marks[I].Name;
			return;
		}
	}
}

#undef LOCTEXT_NAMESPACE
