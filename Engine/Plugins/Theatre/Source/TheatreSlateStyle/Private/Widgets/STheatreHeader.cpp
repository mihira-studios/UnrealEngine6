// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreHeader.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreHeaderTitle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

namespace TheatreHeaderPrivate
{
	// Placeholder chrome metrics — Phase 2 has no spacing-scale token yet
	// (FTheatreSpacing is still pending per Docs/UI_System_Decisions.md "Implementation phase").
	constexpr float HeaderHeight = 40.f;
	constexpr float OuterPaddingH = 12.f;
	constexpr float InterRegionSpacing = 8.f;

	// The Hide button auto-sizes to its "Hide" label + chevron (Width/Height 0), so it needs a
	// content padding rather than a fixed square. CornerRadius 6 matches the other labelled buttons
	// on these panels (the Timeline's Actors/Camera filter buttons) so it does not read as a
	// different class of control.
	constexpr float HideButtonCornerRadius = 6.f;
	const FMargin HideButtonPadding(10.f, 4.f);
}

void STheatreHeader::Construct(const FArguments& InArgs)
{
	using namespace TheatreHeaderPrivate;

	TSharedRef<SHorizontalBox> RegionsBox =
		SNew(SHorizontalBox)

		// LEFT — title cluster + optional breadcrumb/extra content
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STheatreHeaderTitle)
				.Icon(InArgs._Icon)
				.Title(InArgs._Title)
				.Subtitle(InArgs._Subtitle)
				.IconColor(InArgs._IconColor)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(InterRegionSpacing, 0.f, 0.f, 0.f)
			[
				InArgs._LeftExtra.Widget
			]
		]

		// CENTER — pure slot, empty by default
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			InArgs._CenterContent.Widget
		]

		// RIGHT — variable buttons + Hide (rendered only if a consumer actually binds
		// OnHideClicked — e.g. Outliner has no working Hide behavior and omits it).
		//
		// Hide is a LABELLED button ("Hide" + down chevron by default), not a bare X: for a panel
		// registered with FTheatreDockPanelDesc::bHideChipWhenOpen its drawer tab is gone while the
		// panel is open, so this is the only pointer-driven way back to the collapsed state and has
		// to be unmistakable. The chevron points the way the panel travels when collapsing, and
		// matches the icon on the drawer tab it collapses into. HideLabel/HideIcon let a consumer
		// override both -- the Camera Console has no collapsed state at all (bRegisterChip=false,
		// no drawer tab to travel into), so its Hide button reads "Close" with an X instead.
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, InterRegionSpacing, 0.f)
			[
				InArgs._RightContent.Widget
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				InArgs._OnHideClicked.IsBound()
					? StaticCastSharedRef<SWidget>(SNew(STheatreIconButton)
						.Width(0.f)   // auto-size to the label + icon
						.Height(0.f)
						.bFlat(true)
						.CornerRadius(HideButtonCornerRadius)
						.ContentPadding(HideButtonPadding)
						.Label(InArgs._HideLabel.IsEmpty() ? NSLOCTEXT("TheatreHeader", "HidePanel", "Hide") : InArgs._HideLabel)
						.Icon(InArgs._HideIcon ? InArgs._HideIcon : FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronDown"))
						.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
						.IconSize(14.f)
						// Non-focusable: these panels are children of the viewport overlay, and a focus
						// grab here would steal Slate keyboard focus from the viewport, killing its
						// F / P / gizmo shortcuts and the "3" drawer toggle.
						.IsFocusable(false)
						.OnClicked(InArgs._OnHideClicked))
					: StaticCastSharedRef<SWidget>(SNullWidget::NullWidget)
			]
		];

	ChildSlot
	[
		SNew(SBox)
		.HeightOverride(HeaderHeight)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SBorder)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
				.Padding(FMargin(OuterPaddingH, 0.f))
				[
					RegionsBox
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.f)
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
		]
	];
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION