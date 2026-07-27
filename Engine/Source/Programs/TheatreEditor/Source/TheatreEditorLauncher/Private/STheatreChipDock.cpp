// Copyright Epic Games, Inc. All Rights Reserved.

#include "STheatreChipDock.h"

#include "ITheatreChipFactory.h"
#include "STheatreChip.h"

#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

#define LOCTEXT_NAMESPACE "TheatreChipDock"

namespace
{
	const FLinearColor PanelFill  = FLinearColor(FColor::FromHex(TEXT("#101119"))).CopyWithNewOpacity(0.98f); // displacing strip card
	constexpr float StripPadding  = 8.f;
	constexpr float ChipGap       = 6.f;
	constexpr float PanelRadius   = 12.f;
	constexpr float FloatPadding  = 16.f;
	constexpr float ExpandedFloor = 480.f; // maximized displace-slice floor (proves collision-proofing)

	// Left strip (Outliner toggle + Save + W/E/R gizmo-mode chips) is not built; set to true to
	// restore it. Read by both EdgeHasChips lambdas below so panel layout stops reserving a gutter
	// for a strip that no longer renders.
	constexpr bool bShowLeftChipStrip = false;

	FSlateBrush MakeFlatBrush(const FLinearColor& Fill)
	{
		FSlateBrush Brush;
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}

	FSlateBrush MakeRoundedBrush(const FLinearColor& Fill, float Radius)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings = FSlateBrushOutlineSettings(Radius);
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}

	EHorizontalAlignment FloatHAlign(ETheatreDockEdge Edge)
	{
		switch (Edge)
		{
		case ETheatreDockEdge::Left:  return HAlign_Left;
		case ETheatreDockEdge::Right: return HAlign_Right;
		default:                      return HAlign_Fill;
		}
	}

	EVerticalAlignment FloatVAlign(ETheatreDockEdge Edge)
	{
		switch (Edge)
		{
		case ETheatreDockEdge::Top:    return VAlign_Top;
		case ETheatreDockEdge::Bottom: return VAlign_Bottom;
		default:                       return VAlign_Fill;
		}
	}
}

void STheatreChipDock::Construct(const FArguments& InArgs)
{
	Viewport = InArgs._Viewport;
	// Refinement: edge strips are fully transparent so the chips read as floating on the viewport.
	TransparentStripBrush = MakeFlatBrush(FLinearColor(0.f, 0.f, 0.f, 0.f));
	PanelStripBrush = MakeRoundedBrush(PanelFill, PanelRadius);

	ChildSlot
	[
		SAssignNew(RootHost, SBox)
	];

	RebuildLayout();
}

STheatreChipDock::FChipRecord* STheatreChipDock::FindChip(FName Id)
{
	return Chips.FindByPredicate([Id](const FChipRecord& R) { return R.Id == Id; });
}

STheatreChipDock::FPanelRecord* STheatreChipDock::FindPanel(FName Id)
{
	return Panels.FindByPredicate([Id](const FPanelRecord& R) { return R.Desc.Id == Id; });
}

void STheatreChipDock::AddPanel(const FTheatreDockPanelDesc& Desc, const TSharedRef<SWidget>& PanelContent)
{
	if (FindPanel(Desc.Id))
	{
		return; // idempotent
	}

	FPanelRecord Panel;
	Panel.Desc = Desc;
	Panel.Content = PanelContent;
	Panel.bOpen = Desc.bInitiallyOpen;
	Panels.Add(Panel);

	const FName Id = Desc.Id;
	FChipRecord Chip;
	Chip.Id = Id;
	Chip.Kind = EChipKind::Toggle;
	Chip.ChipEdge = Desc.ChipEdge;
	Chip.Order = Desc.ChipOrder;
	Chip.Label = Desc.Label;
	Chip.Icon = Desc.Icon;
	Chip.Width = Desc.ChipWidth;
	Chip.Height = Desc.ChipHeight;
	Chip.IsActive = TAttribute<bool>::CreateLambda([this, Id]() { return IsPanelOpen(Id); });
	Chip.OnClicked = FSimpleDelegate::CreateLambda([this, Id]() { SetPanelOpen(Id, !IsPanelOpen(Id)); });
	Chips.Add(Chip);

	RebuildLayout();
}

void STheatreChipDock::RemovePanel(FName Id)
{
	const int32 NumPanels = Panels.RemoveAll([Id](const FPanelRecord& R) { return R.Desc.Id == Id; });
	const int32 NumChips = Chips.RemoveAll([Id](const FChipRecord& R) { return R.Id == Id && R.Kind == EChipKind::Toggle; });
	if (NumPanels > 0 || NumChips > 0)
	{
		RebuildLayout();
	}
}

void STheatreChipDock::SetPanelOpen(FName Id, bool bOpen)
{
	if (FPanelRecord* Panel = FindPanel(Id))
	{
		if (Panel->bOpen != bOpen)
		{
			Panel->bOpen = bOpen;
			RebuildLayout();
		}
	}
}

bool STheatreChipDock::IsPanelOpen(FName Id) const
{
	const FPanelRecord* Panel = Panels.FindByPredicate([Id](const FPanelRecord& R) { return R.Desc.Id == Id; });
	return Panel && Panel->bOpen;
}

void STheatreChipDock::SetPanelExpanded(FName Id, bool bExpanded)
{
	if (FPanelRecord* Panel = FindPanel(Id))
	{
		if (Panel->bExpanded != bExpanded)
		{
			Panel->bExpanded = bExpanded;
			RebuildLayout();
		}
	}
}

bool STheatreChipDock::IsPanelExpanded(FName Id) const
{
	const FPanelRecord* Panel = Panels.FindByPredicate([Id](const FPanelRecord& R) { return R.Desc.Id == Id; });
	return Panel && Panel->bExpanded;
}

void STheatreChipDock::AddActionChip(FName Id, ETheatreDockEdge ChipEdge, int32 ChipOrder, const FText& Label,
	const FSlateBrush* Icon, FSimpleDelegate OnClicked, float Width, float Height)
{
	if (FindChip(Id))
	{
		return;
	}
	FChipRecord Chip;
	Chip.Id = Id;
	Chip.Kind = EChipKind::Action;
	Chip.ChipEdge = ChipEdge;
	Chip.Order = ChipOrder;
	Chip.Label = Label;
	Chip.Icon = Icon;
	Chip.OnClicked = OnClicked;
	Chip.Width = Width;
	Chip.Height = Height;
	Chips.Add(Chip);
	RebuildLayout();
}

void STheatreChipDock::AddModeChip(FName Id, ETheatreDockEdge ChipEdge, int32 ChipOrder, const FText& Label, const FSlateBrush* Icon,
	TAttribute<bool> IsActive, FSimpleDelegate OnActivated, float Width, float Height)
{
	if (FindChip(Id))
	{
		return;
	}
	FChipRecord Chip;
	Chip.Id = Id;
	Chip.Kind = EChipKind::Mode;
	Chip.ChipEdge = ChipEdge;
	Chip.Order = ChipOrder;
	Chip.Label = Label;
	Chip.Icon = Icon;
	Chip.IsActive = IsActive;
	Chip.OnClicked = OnActivated;
	Chip.Width = Width;
	Chip.Height = Height;
	Chips.Add(Chip);
	RebuildLayout();
}

void STheatreChipDock::RebuildLayout()
{
	if (!RootHost.IsValid())
	{
		return;
	}

	auto EdgeHasChips = [this](ETheatreDockEdge Edge)
	{
		if (Edge == ETheatreDockEdge::Left && !bShowLeftChipStrip)
		{
			return false;
		}
		return Chips.ContainsByPredicate([Edge](const FChipRecord& R) { return R.ChipEdge == Edge; });
	};

	// The interior (full-bleed viewport + panels) fills the whole window; the chip strips are
	// TRANSPARENT overlays anchored to each used edge, ON TOP of the interior. The viewport renders
	// behind them, so the chips read as floating directly on the 3D view - and because the strip
	// overlay is composited ABOVE the panels, a maximized panel still cannot cover the chips
	// (collision-proof by z-order rather than by spatial reservation).
	TSharedRef<SOverlay> Root = SNew(SOverlay);
	Root->AddSlot()[ BuildInterior() ];

	auto AddEdgeStrip = [&](ETheatreDockEdge Edge, EHorizontalAlignment H, EVerticalAlignment V)
	{
		if (EdgeHasChips(Edge))
		{
			Root->AddSlot().HAlign(H).VAlign(V)[ BuildStrip(Edge) ];
		}
	};
	AddEdgeStrip(ETheatreDockEdge::Left,   HAlign_Left,  VAlign_Fill);
	AddEdgeStrip(ETheatreDockEdge::Right,  HAlign_Right, VAlign_Fill);
	AddEdgeStrip(ETheatreDockEdge::Top,    HAlign_Fill,  VAlign_Top);
	AddEdgeStrip(ETheatreDockEdge::Bottom, HAlign_Fill,  VAlign_Bottom);

	RootHost->SetContent(Root);
}

TSharedRef<SWidget> STheatreChipDock::BuildChipWidget(const FChipRecord& Chip)
{
	// Prefer the studio button via the plugin chip factory; fall back to the built-in chip if the
	// factory is not yet available (before the plugin loads, or outside Theatre.exe).
	if (ITheatreChipFactory* Factory = GetTheatreChipFactory())
	{
		return Factory->MakeChip(Chip.Label, Chip.Icon, Chip.IsActive, Chip.OnClicked, Chip.Width, Chip.Height);
	}

	FSimpleDelegate Click = Chip.OnClicked;
	return SNew(STheatreChip)
		.Label(Chip.Label)
		.Icon(Chip.Icon)
		.IsActive(Chip.IsActive)
		.MinWidth(Chip.Width)
		.OnClicked_Lambda([Click]() { Click.ExecuteIfBound(); });
}

TSharedRef<SWidget> STheatreChipDock::BuildStrip(ETheatreDockEdge Edge)
{
	const bool bVertical = IsVerticalStrip(Edge);

	TSharedRef<SBoxPanel> Line = bVertical
		? StaticCastSharedRef<SBoxPanel>(SNew(SVerticalBox))
		: StaticCastSharedRef<SBoxPanel>(SNew(SHorizontalBox));

	// Gather this edge's chips in registration order, then stable-sort by explicit Order so the
	// strip reads in the intended order regardless of async registration timing.
	TArray<const FChipRecord*> EdgeChips;
	for (const FChipRecord& Chip : Chips)
	{
		if (Chip.ChipEdge == Edge)
		{
			EdgeChips.Add(&Chip);
		}
	}
	EdgeChips.StableSort([](const FChipRecord& A, const FChipRecord& B) { return A.Order < B.Order; });

	bool bFirst = true;
	for (const FChipRecord* ChipPtr : EdgeChips)
	{
		const FMargin Gap = bVertical
			? FMargin(0.f, bFirst ? 0.f : ChipGap, 0.f, 0.f)
			: FMargin(bFirst ? 0.f : ChipGap, 0.f, 0.f, 0.f);

		if (bVertical)
		{
			StaticCastSharedRef<SVerticalBox>(Line)->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(Gap)[ BuildChipWidget(*ChipPtr) ];
		}
		else
		{
			StaticCastSharedRef<SHorizontalBox>(Line)->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(Gap)[ BuildChipWidget(*ChipPtr) ];
		}
		bFirst = false;
	}

	// Chips pack from the left (bottom/top strip) / top (left/right strip). The strip itself is a
	// thin TRANSPARENT region so the chips read as floating on the viewport at the edge. This
	// SBorder spans the full edge (VAlign_Fill/HAlign_Fill from AddEdgeStrip) so it must be
	// SelfHitTestInvisible — otherwise its empty transparent area still intercepts clicks meant
	// for whatever is underneath it (e.g. a docked panel that extends under this edge). The chips
	// inside (Line) keep their own default hit-test visibility, so they still receive clicks.
	return SNew(SBorder)
		.BorderImage(&TransparentStripBrush)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(bVertical ? HAlign_Center : HAlign_Left)
		.VAlign(bVertical ? VAlign_Top : VAlign_Center)
		.Padding(FMargin(StripPadding))
		[
			Line
		];
}

TSharedRef<SWidget> STheatreChipDock::BuildInterior()
{
	// Center = viewport + floating (non-displacing) open panels, all confined to the interior.
	TSharedRef<SOverlay> Center = SNew(SOverlay);
	if (Viewport.IsValid())
	{
		Center->AddSlot()[ Viewport.ToSharedRef() ];
	}
	auto EdgeHasChips = [this](ETheatreDockEdge Edge)
	{
		if (Edge == ETheatreDockEdge::Left && !bShowLeftChipStrip)
		{
			return false;
		}
		return Chips.ContainsByPredicate([Edge](const FChipRecord& R) { return R.ChipEdge == Edge; });
	};

	// Sized so an expanded panel HUGS its toggle chip with a small, tasteful gap (reads as spawned
	// from the chip): a left/right column starts just past the chip's edge, a top/bottom bar sits
	// just off the chip - close, but never overlapping it.
	constexpr float ChipGutterH = 46.f; // left column clears the ~52px chip column + ~8px gap
	constexpr float ChipGutterV = 30.f; // bottom bar sits ~10px above the ~36px-tall chip row

	// Constant bottom lane a vertical (left/right) float ALWAYS reserves, even with NO bottom panel
	// registered/open, so the left Outliner column's bottom edge is PERMANENTLY pinned and never grows
	// into empty space. Needed because the standalone shell has no tab-dock area (TheatreMainWindow):
	// the Timeline opens as a SEPARATE FLOATING WINDOW that cannot bound this column, and in Shot
	// Design the Asset Library is UNREGISTERED (so EdgeReserve -> 0). The value MIRRORS EdgeReserve's
	// normal-panel return - std bottom PanelSize (260, the Asset Library's; defined plugin-side as
	// TheatreAssetLibraryStripHeight and mirrored here since the plugin constant is not reachable from
	// the launcher) + ChipGutterV + FloatPadding - so the pin height is IDENTICAL whether the lane is
	// occupied by the registered Asset Library, the floating Timeline, or nothing at all.
	//
	// NOTE (intentional side effect): this makes the reserve UNCONDITIONAL, so ALL left/right chip-dock
	// floats now always reserve the bottom lane even when it is empty. Today the Outliner is the only
	// such float, so the effect is exactly intended. Applied to the BOTTOM edge ONLY (see below).
	constexpr float kStdBottomPanelSize = 260.f;
	const float kMinVerticalFloatBottomReserve = kStdBottomPanelSize + ChipGutterV + FloatPadding;

	// Screen occupancy (from its edge inward) of an open float panel on a given edge = its own size
	// plus the chip gutter that lifts it off that edge. Used so a perpendicular panel (e.g. the left
	// Outliner) ends above a bottom panel (the Asset Library bar) instead of running behind it. A
	// panel reporting ExtraOverflow (e.g. Timeline's Media Panel floating above its own top edge)
	// gets a HALVED gap above the overflow region instead of the normal ChipGutterV+FloatPadding -
	// that normal gap is for clearing the base PanelSize, not repeated on top of the overflow too.
	auto EdgeOccupancy = [this, &EdgeHasChips, ChipGutterV](ETheatreDockEdge Edge) -> float
	{
		for (const FPanelRecord& P : Panels)
		{
			if (P.bOpen && !P.Desc.bDisplaceViewport && P.Desc.PanelEdge == Edge && P.Content.IsValid() && P.Desc.PanelSize > 0.f)
			{
				const float Size = P.bExpanded ? FMath::Max(P.Desc.PanelSize * 2.f, ExpandedFloor) : P.Desc.PanelSize;
				const float NormalGap = (EdgeHasChips(Edge) ? ChipGutterV : 0.f) + FloatPadding;
				const float Gap = P.Desc.ExtraOverflow > 0.f ? NormalGap * 0.5f : NormalGap;
				return Size + P.Desc.ExtraOverflow + Gap;
			}
		}
		return 0.f;
	};

	// Lane a REGISTERED float panel on this edge reserves for perpendicular (left/right) columns,
	// INDEPENDENT of its open state. Same math as EdgeOccupancy but without the bOpen gate, so a
	// closed-but-registered bottom panel (e.g. the Asset Library collapsed via its chip) still keeps
	// the left Outliner pinned above its lane instead of letting it grow into the freed space. A
	// closed panel reserves its NORMAL PanelSize; only a panel that is open AND expanded reserves the
	// larger expanded slice (the column shrinks further then, which is fine - it must never GROW past
	// the normal-lane pin, only shrink). An unregistered panel reserves nothing.
	auto EdgeReserve = [this, &EdgeHasChips, ChipGutterV](ETheatreDockEdge Edge) -> float
	{
		for (const FPanelRecord& P : Panels)
		{
			if (!P.Desc.bDisplaceViewport && P.Desc.PanelEdge == Edge && P.Content.IsValid() && P.Desc.PanelSize > 0.f)
			{
				const float Size = (P.bOpen && P.bExpanded) ? FMath::Max(P.Desc.PanelSize * 2.f, ExpandedFloor) : P.Desc.PanelSize;
				const float NormalGap = (EdgeHasChips(Edge) ? ChipGutterV : 0.f) + FloatPadding;
				const float Gap = P.Desc.ExtraOverflow > 0.f ? NormalGap * 0.5f : NormalGap;
				return Size + P.Desc.ExtraOverflow + Gap;
			}
		}
		return 0.f;
	};

	for (const FPanelRecord& Panel : Panels)
	{
		if (!Panel.bOpen || Panel.Desc.bDisplaceViewport || !Panel.Content.IsValid())
		{
			continue;
		}
		const ETheatreDockEdge Edge = Panel.Desc.PanelEdge;
		const bool bVerticalEdge = IsVerticalStrip(Edge);

		// Inset off the docking edge to clear that edge's chips, and off the perpendicular edges to
		// clear any other open panel there (so, e.g., the left Outliner sits above the bottom bar).
		FMargin Pad(FloatPadding);
		if (EdgeHasChips(Edge))
		{
			switch (Edge)
			{
			case ETheatreDockEdge::Left:   Pad.Left   += ChipGutterH; break;
			case ETheatreDockEdge::Right:  Pad.Right  += ChipGutterH; break;
			case ETheatreDockEdge::Top:    Pad.Top    += ChipGutterV; break;
			case ETheatreDockEdge::Bottom: Pad.Bottom += ChipGutterV; break;
			}
		}
		if (bVerticalEdge)
		{
			// BOTTOM: pin the column above the bottom lane at a CONSTANT height. The pin is the max of
			//   - EdgeReserve(Bottom): a registered bottom panel's reserved lane (open OR closed via its
			//     chip -> keeps the pin while the Asset Library is collapsed); grows to the expanded
			//     slice when that panel is maximised (column shrinks further, which is fine); and
			//   - kMinVerticalFloatBottomReserve: a constant floor so the pin holds EVEN WHEN NOTHING is
			//     registered at the bottom (Shot Design: Asset Library unregistered + Timeline floating
			//     in its own window, which cannot bound this column). kMin mirrors EdgeReserve's normal
			//     return, so the pin height is identical across all three cases (occupied / floating /
			//     empty). The column can only ever SHRINK from here (window shrink or an expanded panel).
			Pad.Bottom = FMath::Max(Pad.Bottom, FMath::Max(EdgeReserve(ETheatreDockEdge::Bottom), kMinVerticalFloatBottomReserve) + FloatPadding);
			// TOP: reserve only against an actually-registered top panel (no constant floor). There is
			// no top-edge lane occupant in this shell, and a constant top reserve would push the column
			// down with an empty top gap (contradicts the target chrome, where the card sits near the
			// top). If a top lane is ever added, mirror the bottom treatment here.
			Pad.Top    = FMath::Max(Pad.Top,    EdgeReserve(ETheatreDockEdge::Top) + FloatPadding);
		}

		// Size a full-span bar to its PanelSize on the docking axis (height for top/bottom, width for
		// left/right); the other axis fills. Panels that self-size (e.g. the fixed-width Outliner
		// card) leave PanelSize 0 and are used as-is.
		TSharedRef<SWidget> PanelWidget = WrapPanelForDisplay(Panel);
		if (Panel.Desc.PanelSize > 0.f)
		{
			const float Size = Panel.bExpanded ? FMath::Max(Panel.Desc.PanelSize * 2.f, ExpandedFloor) : Panel.Desc.PanelSize;
			PanelWidget = SNew(SBox)
				.WidthOverride(bVerticalEdge ? FOptionalSize(Size) : FOptionalSize())
				.HeightOverride(bVerticalEdge ? FOptionalSize() : FOptionalSize(Size))
				[
					PanelWidget
				];
		}

		Center->AddSlot()
			.HAlign(FloatHAlign(Edge))
			.VAlign(FloatVAlign(Edge))
			.Padding(Pad)
			[
				PanelWidget
			];
	}

	TSharedRef<SWidget> Interior = Center;

	// Wrap displacing open panels as opaque slices. Order Bottom, Top, Left, Right so left/right
	// slices sit between the top and bottom ones (e.g. a left column shortens above a bottom bar).
	auto WrapDisplace = [this, &Interior](ETheatreDockEdge Edge)
	{
		for (const FPanelRecord& Panel : Panels)
		{
			if (!Panel.bOpen || !Panel.Desc.bDisplaceViewport || Panel.Desc.PanelEdge != Edge || !Panel.Content.IsValid())
			{
				continue;
			}
			const float Size = Panel.bExpanded ? FMath::Max(Panel.Desc.PanelSize * 2.f, ExpandedFloor) : Panel.Desc.PanelSize;
			TSharedRef<SWidget> Slice = SNew(SBox)
				.WidthOverride(IsVerticalStrip(Edge) ? FOptionalSize(Size) : FOptionalSize())
				.HeightOverride(IsVerticalStrip(Edge) ? FOptionalSize() : FOptionalSize(Size))
				[
					WrapPanelForDisplay(Panel)
				];

			if (Edge == ETheatreDockEdge::Bottom || Edge == ETheatreDockEdge::Top)
			{
				TSharedRef<SVerticalBox> V = SNew(SVerticalBox);
				if (Edge == ETheatreDockEdge::Top)
				{
					V->AddSlot().AutoHeight()[ Slice ];
					V->AddSlot().FillHeight(1.f)[ Interior ];
				}
				else
				{
					V->AddSlot().FillHeight(1.f)[ Interior ];
					V->AddSlot().AutoHeight()[ Slice ];
				}
				Interior = V;
			}
			else
			{
				TSharedRef<SHorizontalBox> H = SNew(SHorizontalBox);
				if (Edge == ETheatreDockEdge::Left)
				{
					H->AddSlot().AutoWidth()[ Slice ];
					H->AddSlot().FillWidth(1.f)[ Interior ];
				}
				else
				{
					H->AddSlot().FillWidth(1.f)[ Interior ];
					H->AddSlot().AutoWidth()[ Slice ];
				}
				Interior = H;
			}
		}
	};

	WrapDisplace(ETheatreDockEdge::Bottom);
	WrapDisplace(ETheatreDockEdge::Top);
	WrapDisplace(ETheatreDockEdge::Left);
	WrapDisplace(ETheatreDockEdge::Right);

	return Interior;
}

TSharedRef<SWidget> STheatreChipDock::WrapPanelForDisplay(const FPanelRecord& Panel)
{
	TSharedRef<SWidget> Content = Panel.Content.IsValid()
		? Panel.Content.ToSharedRef()
		: StaticCastSharedRef<SWidget>(SNew(SBox));

	if (!Panel.Desc.bWrapInStrip)
	{
		return Content;
	}

	// Opaque rounded strip card + a small maximize/restore chip (top-right) so the panel can be
	// expanded to prove the chip strip is never covered (collision-proof verification).
	const FName Id = Panel.Desc.Id;
	const bool bExpanded = Panel.bExpanded;

	FChipRecord MaxChip;
	MaxChip.Id = FName(*(Id.ToString() + TEXT("_max")));
	MaxChip.Label = bExpanded ? LOCTEXT("Restore", "Restore") : LOCTEXT("Expand", "Expand");
	MaxChip.Width = 90.f;
	MaxChip.IsActive = TAttribute<bool>::CreateLambda([this, Id]() { return IsPanelExpanded(Id); });
	MaxChip.OnClicked = FSimpleDelegate::CreateLambda([this, Id]() { SetPanelExpanded(Id, !IsPanelExpanded(Id)); });

	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.BorderImage(&PanelStripBrush)
			.Padding(FMargin(8.f))
			[
				Content
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.f, 10.f, 14.f, 0.f))
		[
			BuildChipWidget(MaxChip)
		];
}

#undef LOCTEXT_NAMESPACE
