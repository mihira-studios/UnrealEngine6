// Copyright Epic Games, Inc. All Rights Reserved.

#include "STheatreChipDock.h"

#include "ITheatreChipFactory.h"
// Include-path-only, no link dependency -- same reach ITheatreViewportService.h documents, walked in
// the opposite direction (the launcher queries a plugin-implemented feature). See BuildInterior's
// viewport-padding attribute below (Item 3, camera-mode-gated dynamic viewport sizing).
#include "Input/ITheatreCameraHandlerFactory.h"
#include "STheatreChip.h"

#include "InputCoreTypes.h"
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
	constexpr float FloatPadding  = 4.f;
	constexpr float ExpandedFloor = 480.f; // maximized displace-slice floor (proves collision-proofing)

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

	/** Rounded brush with per-corner radii. FVector4 order is X=TopLeft, Y=TopRight, Z=BottomRight, W=BottomLeft. */
	FSlateBrush MakeRoundedCornersBrush(const FLinearColor& Fill, const FVector4& Radii)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings = FSlateBrushOutlineSettings(Radii);
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}

	/**
	 * Corner radii for content sitting FLUSH against Edge: round only the two corners facing into
	 * the interior, leaving the pair touching the window edge square so that side reads as cut off
	 * by the window rather than as a floating card.
	 */
	FVector4 FlushCornerRadii(ETheatreDockEdge Edge, float Radius)
	{
		switch (Edge)
		{
		case ETheatreDockEdge::Top:   return FVector4(0.f, 0.f, Radius, Radius); // round the bottom pair
		case ETheatreDockEdge::Left:  return FVector4(0.f, Radius, Radius, 0.f); // round the right pair
		case ETheatreDockEdge::Right: return FVector4(Radius, 0.f, 0.f, Radius); // round the left pair
		case ETheatreDockEdge::Bottom:
		default:                      return FVector4(Radius, Radius, 0.f, 0.f); // round the top pair
		}
	}

	/** Index a per-edge array by ETheatreDockEdge without relying on its underlying values elsewhere. */
	int32 EdgeIndex(ETheatreDockEdge Edge)
	{
		switch (Edge)
		{
		case ETheatreDockEdge::Top:    return 0;
		case ETheatreDockEdge::Bottom: return 1;
		case ETheatreDockEdge::Left:   return 2;
		case ETheatreDockEdge::Right:  return 3;
		default:                       return 1;
		}
	}

	// Inset a panel keeps off its OWN docking edge to clear that edge's chips, and off the
	// perpendicular edges to clear other open panels. Hoisted out of BuildInterior so the
	// drawer-flush math below can reuse the exact same numbers instead of restating them.
	constexpr float ChipGutterH = 46.f; // left column clears the ~52px chip column + ~8px gap
	constexpr float ChipGutterV = 30.f; // bottom bar sits ~10px above the ~36px-tall chip row

	/**
	 * Extra size an OPEN DRAWER panel gains on its docking axis by going flush to the window edge.
	 * Exactly the inset that is dropped (the chip gutter it no longer has to clear, plus the float
	 * padding), so the panel's INNER edge stays put and it grows outward into the window edge rather
	 * than sliding down. Keeping the inner edge fixed is what lets EdgeReserve/EdgeOccupancy - and
	 * therefore the Outliner column's bottom pin - remain correct with no changes.
	 */
	constexpr float DrawerFlushGain = ChipGutterV + FloatPadding;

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

	// Same fill as PanelStripBrush, but rounded only on the corners facing into the interior - used
	// for an open drawer panel, which is flush against its window edge.
	for (const ETheatreDockEdge Edge : { ETheatreDockEdge::Top, ETheatreDockEdge::Bottom, ETheatreDockEdge::Left, ETheatreDockEdge::Right })
	{
		DrawerPanelBrushes[EdgeIndex(Edge)] = MakeRoundedCornersBrush(PanelFill, FlushCornerRadii(Edge, PanelRadius));
	}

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

	// bRegisterChip=false: this panel is opened by some other affordance (e.g. an outliner row
	// button) and never gets a chip at all -- not one that's hidden while open, none, ever. The panel
	// above is still registered and toggleable via Id (SetPanelOpen/SetDockPanelOpen), so callers
	// outside this dock are unaffected; only the chip strip's own contents change.
	if (Desc.bRegisterChip)
	{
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
		Chip.bDrawer = Desc.bDrawerChip;
		Chip.CollapsedHint = Desc.CollapsedHint;
		Chip.bHideWhenOpen = Desc.bHideChipWhenOpen;
		Chip.IsActive = TAttribute<bool>::CreateLambda([this, Id]() { return IsPanelOpen(Id); });
		Chip.OnClicked = FSimpleDelegate::CreateLambda([this, Id]() { SetPanelOpen(Id, !IsPanelOpen(Id)); });
		Chips.Add(Chip);
	}

	RebuildLayout();
}

bool STheatreChipDock::IsChipVisible(const FChipRecord& Chip) const
{
	// Only a toggle chip has a panel to be open, so bHideWhenOpen is meaningless on action/mode chips.
	return !(Chip.bHideWhenOpen && Chip.Kind == EChipKind::Toggle && IsPanelOpen(Chip.Id));
}

bool STheatreChipDock::EdgeHasChips(ETheatreDockEdge Edge) const
{
	return Chips.ContainsByPredicate([Edge](const FChipRecord& R) { return R.ChipEdge == Edge; });
}

bool STheatreChipDock::EdgeHasVisibleChips(ETheatreDockEdge Edge) const
{
	return Chips.ContainsByPredicate([this, Edge](const FChipRecord& R)
	{
		return R.ChipEdge == Edge && IsChipVisible(R);
	});
}

bool STheatreChipDock::ClaimsKey(const FKey& Key) const
{
	// Bare key only - a modified chord belongs to whatever command system owns it, not to a panel
	// shortcut. Mirrors the guard in OnKeyDown so the viewport's deferral and our handling agree.
	if (!Key.IsValid())
	{
		return false;
	}
	return Panels.ContainsByPredicate([&Key](const FPanelRecord& R)
	{
		return !R.Desc.ToggleKey.IsNone() && FKey(R.Desc.ToggleKey) == Key;
	});
}

void STheatreChipDock::RegisterGlobalShortcut(FName Id, const FKey& Key, bool bCtrl, bool bShift, bool bAlt, FSimpleDelegate OnPressed)
{
	GlobalShortcuts.RemoveAll([Id](const FGlobalShortcut& S) { return S.Id == Id; });

	FGlobalShortcut Shortcut;
	Shortcut.Id = Id;
	Shortcut.Key = Key;
	Shortcut.bCtrl = bCtrl;
	Shortcut.bShift = bShift;
	Shortcut.bAlt = bAlt;
	Shortcut.OnPressed = MoveTemp(OnPressed);
	GlobalShortcuts.Add(MoveTemp(Shortcut));
}

FReply STheatreChipDock::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// Plugin-registered global shortcuts (e.g. Ctrl+D duplicate). Checked BEFORE the panel toggle keys
	// because those are deliberately bare-key only, so the two sets cannot collide. Reached by bubble
	// routing, so a focused text field has already had its chance at the key.
	for (const FGlobalShortcut& Shortcut : GlobalShortcuts)
	{
		if (InKeyEvent.GetKey() == Shortcut.Key
			&& InKeyEvent.IsControlDown() == Shortcut.bCtrl
			&& InKeyEvent.IsShiftDown() == Shortcut.bShift
			&& InKeyEvent.IsAltDown() == Shortcut.bAlt)
		{
			Shortcut.OnPressed.ExecuteIfBound();
			return FReply::Handled();
		}
	}

	// Panel shortcuts, declared per panel as FTheatreDockPanelDesc::ToggleKey ("3" for the bottom
	// drawer, "O" for the Outliner) so the launcher never hard-codes a plugin's panel Id or key.
	//
	// Reached by BUBBLE routing, so it deliberately fires only if no focused descendant claimed the key
	// first - typing "3" into the Asset Library's search box still types a 3. The viewport explicitly
	// defers keys we claim (STheatreViewport::SetKeyClaimSource) so they reach us from there too.
	const FKey PressedKey = InKeyEvent.GetKey();
	const bool bBareKey = !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsCommandDown();
	if (bBareKey)
	{
		for (const FPanelRecord& Panel : Panels)
		{
			if (Panel.Desc.ToggleKey.IsNone() || !Panel.Content.IsValid())
			{
				continue;
			}
			if (FKey(Panel.Desc.ToggleKey) == PressedKey)
			{
				const FName Id = Panel.Desc.Id;
				SetPanelOpen(Id, !IsPanelOpen(Id));
				return FReply::Handled();
			}
		}
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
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

float STheatreChipDock::PanelExtent(const FPanelRecord& Panel) const
{
	// Must stay in lockstep with the sizing/padding BuildInterior applies to this same panel: the
	// rendered thickness, plus the inset it keeps off its docking edge (zero for a flush drawer,
	// which instead grows by DrawerFlushGain). Callers gate on open/valid/PanelSize before calling.
	const ETheatreDockEdge Edge = Panel.Desc.PanelEdge;
	const float Size = Panel.bExpanded ? FMath::Max(Panel.Desc.PanelSize * 2.f, ExpandedFloor) : Panel.Desc.PanelSize;

	if (Panel.Desc.bDrawerChip)
	{
		return Size + DrawerFlushGain; // flush against the edge: no inset, grown by the dropped inset
	}

	const float Gutter = EdgeHasChips(Edge) ? (IsVerticalStrip(Edge) ? ChipGutterH : ChipGutterV) : 0.f;
	return Size + Gutter + FloatPadding;
}

float STheatreChipDock::GetPanelEdgeExtent(FName Id) const
{
	const FPanelRecord* Panel = Panels.FindByPredicate([Id](const FPanelRecord& R) { return R.Desc.Id == Id; });
	if (!Panel || !Panel->bOpen || !Panel->Content.IsValid() || Panel->Desc.PanelSize <= 0.f)
	{
		return 0.f;
	}
	return PanelExtent(*Panel);
}

float STheatreChipDock::GetEdgeChromeExtent(ETheatreDockEdge Edge) const
{
	// Whichever panel is OPEN on this edge wins - the caller does not need to know which one that is,
	// which is the point: bottom-anchored chrome should clear the Asset Library in Set Design and the
	// Timeline in Shot Design without naming either.
	for (const FPanelRecord& P : Panels)
	{
		if (P.bOpen && P.Content.IsValid() && P.Desc.PanelEdge == Edge && P.Desc.PanelSize > 0.f)
		{
			return PanelExtent(P);
		}
	}

	// Nothing open: the edge is occupied by its visible chip strip instead (e.g. a collapsed drawer
	// tab). Report the deepest visible chip, since chips sit flush to the edge - so callers clear a
	// collapsed tab rather than clipping its top edge. A drawer tab that auto-sizes on the measured
	// axis (size 0) contributes nothing here; today only the perpendicular axis auto-sizes.
	if (!EdgeHasVisibleChips(Edge))
	{
		return 0.f;
	}

	const bool bVertical = IsVerticalStrip(Edge);
	float Deepest = 0.f;
	for (const FChipRecord& C : Chips)
	{
		if (C.ChipEdge == Edge && IsChipVisible(C))
		{
			Deepest = FMath::Max(Deepest, bVertical ? C.Width : C.Height);
		}
	}
	return Deepest;
}

float STheatreChipDock::GetChromeGap() const
{
	return FloatPadding;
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

void STheatreChipDock::SetPanelSize(FName Id, float PanelSize)
{
	if (FPanelRecord* Panel = FindPanel(Id))
	{
		if (Panel->Desc.PanelSize != PanelSize)
		{
			Panel->Desc.PanelSize = PanelSize;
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

	// The interior (full-bleed viewport + panels) fills the whole window; the chip strips are
	// TRANSPARENT overlays anchored to each used edge, ON TOP of the interior. The viewport renders
	// behind them, so the chips read as floating directly on the 3D view - and because the strip
	// overlay is composited ABOVE the panels, a maximized panel still cannot cover the chips
	// (collision-proof by z-order rather than by spatial reservation).
	TSharedRef<SOverlay> Root = SNew(SOverlay);
	Root->AddSlot()[ BuildInterior() ];

	auto AddEdgeStrip = [&](ETheatreDockEdge Edge, EHorizontalAlignment H, EVerticalAlignment V)
	{
		// VISIBLE chips, not merely registered ones: a strip whose only chip is a drawer tab hidden
		// behind its own open panel must not render an empty (but still laid-out) strip.
		if (EdgeHasVisibleChips(Edge))
		{
			Root->AddSlot().HAlign(H).VAlign(V)[ BuildStrip(Edge) ];
		}
	};
	AddEdgeStrip(ETheatreDockEdge::Left,   HAlign_Left,  VAlign_Fill);
	AddEdgeStrip(ETheatreDockEdge::Right,  HAlign_Right, VAlign_Fill);
	AddEdgeStrip(ETheatreDockEdge::Top,    HAlign_Fill,  VAlign_Top);
	AddEdgeStrip(ETheatreDockEdge::Bottom, HAlign_Fill,  VAlign_Bottom);

	// LAST slot, so it covers the strips too - a blocking dialog that a chip could be clicked through
	// would not be blocking. Re-added on every rebuild because this function rebuilds the root overlay
	// from scratch; a slot added once would silently vanish the next time a panel toggled.
	if (BlockingOverlay.IsValid())
	{
		Root->AddSlot()[ BlockingOverlay.ToSharedRef() ];
	}

	// ABSOLUTE last slot -- above even BlockingOverlay, so e.g. a toast notification stays visible
	// while the Camera Console (or the slow-task scrim) owns that slot. Re-added every rebuild for the
	// same reason BlockingOverlay is. SelfHitTestInvisible: this host has no visuals of its own and
	// must never swallow clicks meant for the blocking overlay/chips beneath it when nothing is
	// currently added to it (individual children control their own hit-testing).
	if (TopmostOverlayHost.IsValid())
	{
		Root->AddSlot()
			[
				SNew(SBox)
				.Visibility(EVisibility::SelfHitTestInvisible)
				[ TopmostOverlayHost.ToSharedRef() ]
			];
	}

	RootHost->SetContent(Root);
}

void STheatreChipDock::SetBlockingOverlay(const TSharedPtr<SWidget>& InWidget)
{
	if (BlockingOverlay == InWidget)
	{
		return;
	}
	BlockingOverlay = InWidget;
	RebuildLayout();
}

void STheatreChipDock::AddTopmostOverlay(const TSharedRef<SWidget>& InWidget)
{
	if (!TopmostOverlayHost.IsValid())
	{
		TopmostOverlayHost = SNew(SOverlay);
		RebuildLayout(); // first use -- the host itself needs to be added to Root
	}
	TopmostOverlayHost->AddSlot()[ InWidget ];
}

void STheatreChipDock::RemoveTopmostOverlay(const TSharedRef<SWidget>& InWidget)
{
	if (TopmostOverlayHost.IsValid())
	{
		TopmostOverlayHost->RemoveSlot(InWidget);
	}
}

TSharedRef<SWidget> STheatreChipDock::BuildChipWidget(const FChipRecord& Chip)
{
	// Prefer the studio button via the plugin chip factory; fall back to the built-in chip if the
	// factory is not yet available (before the plugin loads, or outside Theatre.exe).
	const bool bHasHint = !Chip.CollapsedHint.IsEmpty();
	const FText DrawerText = bHasHint ? Chip.CollapsedHint : Chip.Label;

	if (ITheatreChipFactory* Factory = GetTheatreChipFactory())
	{
		if (Chip.bDrawer)
		{
			return Factory->MakeDrawerTab(DrawerText, Chip.Icon, Chip.OnClicked, Chip.Width, Chip.Height,
				static_cast<uint8>(EdgeIndex(Chip.ChipEdge)));
		}
		return Factory->MakeChip(Chip.Label, Chip.Icon, Chip.IsActive, Chip.OnClicked, Chip.Width, Chip.Height);
	}

	// Fallback (factory absent: before the plugin loads, or running outside Theatre.exe). A drawer
	// chip degrades to a plain chip carrying the hint text - the affordance still works, it just
	// loses the edge-flush chrome. Not worth a second bespoke fallback widget for that window.
	FSimpleDelegate Click = Chip.OnClicked;
	return SNew(STheatreChip)
		.Label(Chip.bDrawer ? DrawerText : Chip.Label)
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

	// Gather this edge's VISIBLE chips in registration order, then stable-sort by explicit Order so
	// the strip reads in the intended order regardless of async registration timing. A chip hidden
	// because its own panel is open (bHideWhenOpen) is skipped entirely rather than collapsed, so it
	// contributes no slot and no inter-chip gap.
	TArray<const FChipRecord*> EdgeChips;
	bool bEdgeHasDrawer = false;
	for (const FChipRecord& Chip : Chips)
	{
		if (Chip.ChipEdge == Edge && IsChipVisible(Chip))
		{
			EdgeChips.Add(&Chip);
			bEdgeHasDrawer |= Chip.bDrawer;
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

	// The strip itself is a thin TRANSPARENT region so its chips read as floating on the viewport at
	// the edge. This SBorder spans the full edge (VAlign_Fill/HAlign_Fill from AddEdgeStrip) so it
	// must be SelfHitTestInvisible — otherwise its empty transparent area still intercepts clicks
	// meant for whatever is underneath it (e.g. a docked panel that extends under this edge). The
	// chips inside (Line) keep their own default hit-test visibility, so they still receive clicks.
	//
	// Layout differs by chip kind: ordinary chips PACK from the start of the strip (left on a
	// bottom/top strip, top on a left/right one) with uniform padding all round — the original
	// behaviour. A drawer tab is instead CENTERED along its strip and sits FLUSH against the window
	// edge (zero padding on the docking side), so its outer corners read as cut off by the window.
	const EHorizontalAlignment InnerHAlign = bVertical
		? HAlign_Center
		: (bEdgeHasDrawer ? HAlign_Center : HAlign_Left);
	const EVerticalAlignment InnerVAlign = bVertical
		? (bEdgeHasDrawer ? VAlign_Center : VAlign_Top)
		: VAlign_Center;

	FMargin StripMargin(StripPadding);
	if (bEdgeHasDrawer)
	{
		switch (Edge)
		{
		case ETheatreDockEdge::Top:    StripMargin.Top = 0.f; break;
		case ETheatreDockEdge::Bottom: StripMargin.Bottom = 0.f; break;
		case ETheatreDockEdge::Left:   StripMargin.Left = 0.f; break;
		case ETheatreDockEdge::Right:  StripMargin.Right = 0.f; break;
		}
	}

	return SNew(SBorder)
		.BorderImage(&TransparentStripBrush)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(InnerHAlign)
		.VAlign(InnerVAlign)
		.Padding(StripMargin)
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
		// REVERTED (was: camera-mode+Timeline-gated bottom padding on this slot, "Item 3" from
		// .crew/RUN-STATE-taskK.md). `Viewport.ToSharedRef()` is the whole STheatreViewport
		// (an SEditorViewport), and every AddViewportOverlay child -- including MediaPanelOverlayWidget
		// and the Outliner restore chip in TheatreEditor.cpp, which have nothing to do with cameras --
		// mounts INSIDE that same widget's own ViewportOverlay. Padding this outer slot shrinks the
		// widget's allotted geometry as a whole, so every bottom-anchored AddViewportOverlay child
		// (camera-related or not) inherited the shrink and anchored "bottom" against the smaller box,
		// not the true window edge -- which is what made the media panel and restore chip visibly
		// jump to a wrong position the instant camera mode + Timeline were both active. There is no
        // lever from OUTSIDE STheatreViewport to shrink only its 3D render while leaving its overlay
		// layer's reference frame at the full, unshrunk size -- that would need to happen INSIDE
		// STheatreViewport/SEditorViewport's own internal composition, not here. Reverting to
		// unconditional zero padding restores the media panel/outliner-chip's pre-regression behavior;
		// the "shrink the rendered camera view away from the Timeline" feature needs a properly-scoped
		// follow-up that touches STheatreViewport's own internals instead of this outer slot.
		Center->AddSlot()
		[
			Viewport.ToSharedRef()
		];
	}
	// ChipGutterH / ChipGutterV now live in this file's anonymous namespace (shared with
	// DrawerFlushGain). Note that every use below goes through the member EdgeHasChips(), which
	// counts REGISTERED chips and deliberately ignores whether a drawer chip is transiently hidden
	// behind its own open panel - so opening a drawer does not re-flow the Outliner column.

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
	// Outliner) ends above a bottom panel instead of running behind it.
	//
	// A DRAWER panel takes the exact path instead: it is flush to its edge (no inset) and grown by
	// DrawerFlushGain, plus its ExtraOverflow verbatim. ExtraOverflow is defined as the whole band the
	// panel's associated chrome occupies above its top edge INCLUDING the gap separating them (for the
	// Timeline: one chrome gap + the Media Panel's height), so the caller's own +FloatPadding then
	// supplies the matching gap above that chrome - which is what makes the
	// Timeline -> Media Panel -> Outliner spacing equidistant. Non-drawer panels keep the older
	// HALVED-gap approximation, which no registered panel relies on today.
	auto EdgeOccupancy = [this](ETheatreDockEdge Edge) -> float
	{
		for (const FPanelRecord& P : Panels)
		{
			if (P.bOpen && !P.Desc.bDisplaceViewport && P.Desc.PanelEdge == Edge && P.Content.IsValid() && P.Desc.PanelSize > 0.f)
			{
				const float Size = P.bExpanded ? FMath::Max(P.Desc.PanelSize * 2.f, ExpandedFloor) : P.Desc.PanelSize;
				if (P.Desc.bDrawerChip)
				{
					return Size + DrawerFlushGain + P.Desc.ExtraOverflow;
				}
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
	auto EdgeReserve = [this](ETheatreDockEdge Edge) -> float
	{
		for (const FPanelRecord& P : Panels)
		{
			if (!P.Desc.bDisplaceViewport && P.Desc.PanelEdge == Edge && P.Content.IsValid() && P.Desc.PanelSize > 0.f)
			{
				const float Size = (P.bOpen && P.bExpanded) ? FMath::Max(P.Desc.PanelSize * 2.f, ExpandedFloor) : P.Desc.PanelSize;
				if (P.Desc.bDrawerChip)
				{
					return Size + DrawerFlushGain + P.Desc.ExtraOverflow;
				}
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

		// A DRAWER panel is flush against its own docking edge: it slides out of that edge, so there
		// is nothing on that side to clear (its chip is hidden while it is open) and no float padding
		// there either. It keeps the perpendicular insets, so it still reads as a card whose far side
		// is cut off by the window.
		const bool bDrawerFlush = Panel.Desc.bDrawerChip;

		// Inset off the docking edge to clear that edge's chips, and off the perpendicular edges to
		// clear any other open panel there (so, e.g., the left Outliner sits above the bottom bar).
		FMargin Pad(FloatPadding);
		if (bDrawerFlush)
		{
			switch (Edge)
			{
			case ETheatreDockEdge::Left:   Pad.Left   = 0.f; break;
			case ETheatreDockEdge::Right:  Pad.Right  = 0.f; break;
			case ETheatreDockEdge::Top:    Pad.Top    = 0.f; break;
			case ETheatreDockEdge::Bottom: Pad.Bottom = 0.f; break;
			}
		}
		else if (EdgeHasChips(Edge))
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

		// On-demand vertical nudge, added AFTER the chip-gutter/EdgeReserve insets above so it moves
		// the panel independent of that layout math (PanelExtent/EdgeReserve/EdgeOccupancy, which model
		// the docking-axis extent, are untouched). Only moves a panel anchored by FloatVAlign to Fill or
		// Top (i.e. registered on Left/Right/Top) - a Bottom-edge panel is VAlign_Bottom, so extra top
		// padding shrinks empty space above it rather than shifting it. Today's only caller (the camera
		// console, Right edge) is the intended case; a Bottom-edge use would need Pad.Bottom instead.
		Pad.Top += Panel.Desc.VerticalDisplacement;

		// Size a full-span bar to its PanelSize on the docking axis (height for top/bottom, width for
		// left/right); the other axis fills. Panels that self-size (e.g. the fixed-width Outliner
		// card) leave PanelSize 0 and are used as-is.
		TSharedRef<SWidget> PanelWidget = WrapPanelForDisplay(Panel);
		if (Panel.Desc.PanelSize > 0.f)
		{
			float Size = Panel.bExpanded ? FMath::Max(Panel.Desc.PanelSize * 2.f, ExpandedFloor) : Panel.Desc.PanelSize;

			// A flush drawer GROWS by exactly the inset it dropped, so it stretches into the window
			// edge while its INNER edge stays exactly where PanelSize alone would have put it. That
			// invariant is what keeps EdgeReserve/EdgeOccupancy - and so the Outliner column's bottom
			// pin - correct without touching that math: the lane those functions reserve is still the
			// lane the panel visually occupies.
			if (bDrawerFlush)
			{
				Size += DrawerFlushGain;
			}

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

	// A drawer panel is flush against its docking edge, so it must be rounded ONLY on the two
	// corners facing into the interior - a fully-rounded card would show two floating corners
	// against the window edge it is supposed to be cut off by.
	const FSlateBrush* CardBrush = Panel.Desc.bDrawerChip
		? &DrawerPanelBrushes[EdgeIndex(Panel.Desc.PanelEdge)]
		: &PanelStripBrush;

	// Drop the inset on the flush side too: an 8px pad there would leave a visible gap of card fill
	// between the content and the window edge, re-introducing the floating look.
	FMargin CardPadding(8.f);
	if (Panel.Desc.bDrawerChip)
	{
		switch (Panel.Desc.PanelEdge)
		{
		case ETheatreDockEdge::Top:    CardPadding.Top    = 0.f; break;
		case ETheatreDockEdge::Bottom: CardPadding.Bottom = 0.f; break;
		case ETheatreDockEdge::Left:   CardPadding.Left   = 0.f; break;
		case ETheatreDockEdge::Right:  CardPadding.Right  = 0.f; break;
		}
	}

	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.BorderImage(CardBrush)
			.Padding(CardPadding)
			[
				Content
			]
		];
}

#undef LOCTEXT_NAMESPACE
