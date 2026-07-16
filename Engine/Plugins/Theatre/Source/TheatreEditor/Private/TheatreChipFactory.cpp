// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreChipFactory.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/Layout/SBorder.h"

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
}

FTheatreChipFactory::FTheatreChipFactory()
{
	// Every chip has an OPAQUE pill background (the enclosing edge strip is transparent, but the
	// buttons themselves are solid): accent when active, the studio ButtonDefault dark when not.
	ActiveBrush = MakeRounded(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent").CopyWithNewOpacity(0.97f), 10.f);
	InactiveBrush = MakeRounded(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault").CopyWithNewOpacity(0.97f), 10.f);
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
