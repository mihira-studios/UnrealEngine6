// Copyright Epic Games, Inc. All Rights Reserved.

#include "STheatreChip.h"

#include "Styling/SlateColor.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// Palette mirrored from FTheatreAppStyle (the plugin's style set) so the launcher-built chips
	// read as the same design language without a cross-module style link.
	const FLinearColor ChipNormal    = FLinearColor(FColor::FromHex(TEXT("#242736"))).CopyWithNewOpacity(0.92f); // ButtonDefault
	const FLinearColor ChipHover     = FLinearColor(FColor::FromHex(TEXT("#343850"))).CopyWithNewOpacity(0.95f); // lifted
	const FLinearColor ChipAccent    = FLinearColor(FColor::FromHex(TEXT("#8B5CF6")));                            // Accent (active)
	const FLinearColor ChipAccentHi  = FLinearColor(FColor::FromHex(TEXT("#A17DF8")));                            // Accent hover
	constexpr float ChipCornerRadius = 8.f;

	FSlateBrush MakeChipBrush(const FLinearColor& Fill)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.OutlineSettings = FSlateBrushOutlineSettings(ChipCornerRadius);
		Brush.TintColor = FSlateColor(Fill);
		return Brush;
	}
}

void STheatreChip::Construct(const FArguments& InArgs)
{
	IsActive = InArgs._IsActive;
	OnClicked = InArgs._OnClicked;

	NormalBrush      = MakeChipBrush(ChipNormal);
	HoverBrush       = MakeChipBrush(ChipHover);
	ActiveBrush      = MakeChipBrush(ChipAccent);
	ActiveHoverBrush = MakeChipBrush(ChipAccentHi);

	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);

	if (InArgs._Icon)
	{
		Row->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SImage)
				.Image(InArgs._Icon)
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
	}

	Row->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(InArgs._Label)
			.ColorAndOpacity(TAttribute<FSlateColor>::CreateSP(this, &STheatreChip::GetForegroundColor))
		];

	// SBox lets an optional MinWidth give the W/E/R chips equal width; content is centered.
	TSharedRef<SWidget> Content =
		SNew(SBox)
		.MinDesiredWidth(InArgs._MinWidth)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Padding(FMargin(12.f, 6.f))
		[
			Row
		];

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(TAttribute<const FSlateBrush*>::CreateSP(this, &STheatreChip::GetBackgroundBrush))
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(0.f)
		[
			Content
		]
	];
}

const FSlateBrush* STheatreChip::GetBackgroundBrush() const
{
	const bool bActive = IsActive.Get(false);
	const bool bHovered = IsHovered();
	if (bActive)
	{
		return bHovered ? &ActiveHoverBrush : &ActiveBrush;
	}
	return bHovered ? &HoverBrush : &NormalBrush;
}

FSlateColor STheatreChip::GetForegroundColor() const
{
	// Active chip: crisp white text on the accent. Inactive: muted secondary text.
	if (IsActive.Get(false))
	{
		return FSlateColor(FLinearColor::White);
	}
	return FSlateColor(FLinearColor(FColor::FromHex(TEXT("#C7CBD6"))));
}

FReply STheatreChip::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bPressed = true;
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	return FReply::Unhandled();
}

FReply STheatreChip::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && bPressed)
	{
		bPressed = false;
		FReply Reply = FReply::Handled().ReleaseMouseCapture();
		// Only fire if the release is still over the chip (standard button behaviour).
		if (MyGeometry.IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
		{
			OnClicked.ExecuteIfBound();
		}
		return Reply;
	}
	return FReply::Unhandled();
}
