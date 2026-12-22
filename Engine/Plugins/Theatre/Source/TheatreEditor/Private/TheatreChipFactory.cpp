// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreChipFactory.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	FSlateBrush MakeRounded(const FLinearColor& Fill, float Radius)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings = FSlateBrushOutlineSettings(Radius);
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}

	/** Rounded brush with per-corner radii. FVector4 order is X=TopLeft, Y=TopRight, Z=BottomRight, W=BottomLeft. */
	FSlateBrush MakeRoundedCorners(const FLinearColor& Fill, const FVector4& Radii)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings = FSlateBrushOutlineSettings(Radii);
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}

	/**
	 * Corner radii for a tab sitting FLUSH against InEdge: round only the two corners that face
	 * into the interior, leaving the two touching the window edge square so the tab reads as cut
	 * off by that edge rather than as a floating pill. InEdge is a uint8 cast of ETheatreDockEdge
	 * (Top=0, Bottom=1, Left=2, Right=3) - see ITheatreChipFactory::MakeDrawerTab on why the bus
	 * passes it untyped.
	 */
	FVector4 FlushCornerRadii(uint8 InEdge, float Radius)
	{
		switch (InEdge)
		{
		case 0:  return FVector4(0.f, 0.f, Radius, Radius);     // Top    -> round the bottom pair
		case 2:  return FVector4(0.f, Radius, Radius, 0.f);     // Left   -> round the right pair
		case 3:  return FVector4(Radius, 0.f, 0.f, Radius);     // Right  -> round the left pair
		case 1:
		default: return FVector4(Radius, Radius, 0.f, 0.f);     // Bottom -> round the top pair
		}
	}

	constexpr float DrawerCornerRadius = 12.f; // matches STheatreChipDock's PanelRadius so the tab and the panel it opens read as the same object
}

FTheatreChipFactory::FTheatreChipFactory()
{
	// Every chip has an OPAQUE pill background (the enclosing edge strip is transparent, but the
	// buttons themselves are solid): accent when active, the studio ButtonDefault dark when not.
	ActiveBrush = MakeRounded(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent").CopyWithNewOpacity(0.97f), 10.f);
	InactiveBrush = MakeRounded(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault").CopyWithNewOpacity(0.97f), 10.f);

	// Drawer tabs: same fill family as an inactive chip, but rounded per-edge in every state.
	// PanelBackground (not ButtonDefault) so the collapsed tab matches the panel that slides out of
	// it - the tab should read as the panel's peeking edge, not as a button sitting on the panel.
	const FLinearColor DrawerFill = FTheatreAppStyle::Get().GetColor("Theatre.Colours.PanelBackground").CopyWithNewOpacity(0.98f);
	for (uint8 EdgeIndex = 0; EdgeIndex < 4; ++EdgeIndex)
	{
		const FVector4 Radii = FlushCornerRadii(EdgeIndex, DrawerCornerRadius);
		DrawerStyles[EdgeIndex] = FButtonStyle()
			.SetNormal(MakeRoundedCorners(DrawerFill, Radii))
			.SetHovered(MakeRoundedCorners(FTheatreAppStyle::Hovered(DrawerFill), Radii))
			.SetPressed(MakeRoundedCorners(FTheatreAppStyle::Pressed(DrawerFill), Radii))
			.SetDisabled(MakeRoundedCorners(FTheatreAppStyle::Disabled(DrawerFill), Radii))
			.SetNormalPadding(FMargin(0.f))
			.SetPressedPadding(FMargin(0.f));
	}
}

TSharedRef<SWidget> FTheatreChipFactory::MakeChip(
	const FText& Label,
	const FSlateBrush* Icon,
	const TAttribute<bool>& IsActive,
	const FSimpleDelegate& OnClicked,
	float Width,
	float Height) const
{
	FSimpleDelegate ClickCopy = OnClicked;

	TSharedRef<SWidget> Button = SNew(STheatreIconButton)
		.bFlat(true)
		.CornerRadius(10.f)
		.Icon(Icon)
		.Label(Label)
		.Width(Width)
		.Height(Height)
		.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"))
		.OnClicked_Lambda([ClickCopy]()
		{
			ClickCopy.ExecuteIfBound();
			return FReply::Handled();
		});

	// Poll the launcher-supplied IsActive each paint; swap the accent backing in/out. This is what
	// keeps a mode chip (W/E/R) highlighted in sync with the viewport widget mode - including when
	// the mode is changed by a keypress rather than a chip click.
	return SNew(SBorder)
		.Padding(0.f)
		.BorderImage_Lambda([this, IsActive]() -> const FSlateBrush*
		{
			return IsActive.Get(false) ? &ActiveBrush : &InactiveBrush;
		})
		[
			Button
		];
}

TSharedRef<SWidget> FTheatreChipFactory::MakeDrawerTab(
	const FText& Hint,
	const FSlateBrush* Icon,
	const FSimpleDelegate& OnClicked,
	float Width,
	float Height,
	uint8 Edge) const
{
	FSimpleDelegate ClickCopy = OnClicked;

	// Built from a raw SButton rather than STheatreIconButton because the tab needs PER-CORNER radii
	// in every visual state (see DrawerStyles), and STheatreIconButton only exposes a single uniform
	// CornerRadius - its hover fill would round the flush corners back on.
	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	if (Icon)
	{
		Content->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
			[
				SNew(SImage)
				.Image(Icon)
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				.DesiredSizeOverride(FVector2D(14.f, 14.f))
			];
	}

	Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Hint)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
			// Secondary, not primary: the tab is an ambient hint on the viewport edge, not a
			// primary action competing with the panel content it opens.
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
		];

	const uint8 EdgeIndex = Edge < 4 ? Edge : 1; // defensive: unknown edge falls back to Bottom

	return SNew(SBox)
		.WidthOverride(Width > 0.f ? FOptionalSize(Width) : FOptionalSize())
		.HeightOverride(Height > 0.f ? FOptionalSize(Height) : FOptionalSize())
		[
			SNew(SButton)
			.ButtonStyle(&DrawerStyles[EdgeIndex])
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(FMargin(18.f, 0.f))
			// Non-focusable for the same reason as the viewport overlay controls: the tab sits on the
			// viewport's edge strip, and grabbing Slate keyboard focus here would kill the viewport's
			// F / P / gizmo shortcuts AND the "3" toggle this tab advertises.
			.IsFocusable(false)
			.OnClicked_Lambda([ClickCopy]()
			{
				ClickCopy.ExecuteIfBound();
				return FReply::Handled();
			})
			[
				Content
			]
		];
}
