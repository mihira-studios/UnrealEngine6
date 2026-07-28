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
	constexpr float HideButtonSize = 24.f;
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
		// OnHideClicked — e.g. Outliner has no working Hide behavior and omits it;
		// see Docs/UI_System_Decisions.md § In Progress)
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
						.Width(HideButtonSize)
						.Height(HideButtonSize)
						.bFlat(true)
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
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