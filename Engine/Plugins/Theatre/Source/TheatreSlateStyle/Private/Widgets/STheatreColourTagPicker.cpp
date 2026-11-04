// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreColourTagPicker.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "FTheatreAppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreColourTagPicker"

namespace TheatreColourTagPickerImpl
{
	constexpr float SwatchSize = 40.f;
	constexpr float SwatchGap = 8.f;
	constexpr float SwatchRadius = 6.f;

	/** Dark text on light swatches, white on dark ones. */
	static FLinearColor NumberColour(const FLinearColor& Fill)
	{
		const FColor SRGB = Fill.ToFColorSRGB();
		const float Luma = (0.299f * SRGB.R + 0.587f * SRGB.G + 0.114f * SRGB.B) / 255.f;
		return Luma > 0.6f ? FLinearColor(0.f, 0.f, 0.f, 0.55f) : FLinearColor(1.f, 1.f, 1.f, 0.75f);
	}
}

void STheatreColourTagPicker::Construct(const FArguments& InArgs)
{
	using namespace TheatreColourTagPickerImpl;
	const ISlateStyle& Style = FTheatreAppStyle::Get();

	Swatches = InArgs._Swatches;
	SelectedKey = InArgs._SelectedKey;
	CurrentKey = SelectedKey.Get();
	OnPicked = InArgs._OnPicked;
	OnCleared = InArgs._OnCleared;
	OnClosed = InArgs._OnClosed;

	for (const FTheatreColourTagSwatch& Swatch : Swatches)
	{
		FillBrushes.Add(MakeShared<FSlateRoundedBoxBrush>(Swatch.Colour, SwatchRadius, FLinearColor(1.f, 1.f, 1.f, 0.08f), 1.f));
	}
	RingBrush = MakeShared<FSlateRoundedBoxBrush>(FLinearColor::Transparent, SwatchRadius + 2.f, Style.GetColor("Theatre.Colours.Accent"), 2.f);
	ChipBrush = MakeShared<FSlateRoundedBoxBrush>(Style.GetColor("Theatre.Colours.ButtonDefault"), 9.f);

	const int32 Columns = FMath::Max(1, InArgs._Columns);
	TSharedRef<SUniformGridPanel> Grid = SNew(SUniformGridPanel).SlotPadding(FMargin(SwatchGap * 0.5f));
	for (int32 Index = 0; Index < Swatches.Num(); ++Index)
	{
		Grid->AddSlot(Index % Columns, Index / Columns)
		[
			MakeSwatch(Index)
		];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("Theatre.Overlay.Panel.Background"))
		.Padding(FMargin(14.f, 10.f, 14.f, 14.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeHeader(InArgs)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 10.f)
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.f)
				.ColorAndOpacity(FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.06f)))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			[
				Grid
			]
		]
	];
}

TSharedRef<SWidget> STheatreColourTagPicker::MakeHeader(const FArguments& InArgs)
{
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	const FSlateColor Secondary(Style.GetColor("Theatre.Colours.TextSecondary"));

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(InArgs._Title)
			.Font(Style.GetFontStyle("Theatre.Font.Heading"))
			.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextPrimary")))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(10.f, 0.f, 6.f, 0.f)
		[
			SNew(SBorder)
			.BorderImage(ChipBrush.Get())
			.Padding(FMargin(8.f, 1.f))
			.Visibility(InArgs._KindLabel.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			[
				SNew(STextBlock)
				.Text(InArgs._KindLabel)
				.Font(Style.GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(Secondary)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(&Style, "Theatre.Button.NoBorder")
			.ContentPadding(FMargin(6.f, 2.f))
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("ClearTip", "Remove the colour tag"))
			.IsEnabled_Lambda([this]() { return !CurrentKey.IsEmpty(); })
			.OnClicked_Lambda([this]()
			{
				OnCleared.ExecuteIfBound();
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(LOCTEXT("Clear", "Clear tag"))
				.Font(Style.GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(Secondary)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(&Style, "Theatre.Button.NoBorder")
			.ContentPadding(FMargin(4.f))
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("CloseTip", "Close"))
			.OnClicked_Lambda([this]()
			{
				OnClosed.ExecuteIfBound();
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(Style.GetBrush("Theatre.Icons.Close"))
				.DesiredSizeOverride(FVector2D(14.f, 14.f))
				.ColorAndOpacity(Secondary)
			]
		];
}

TSharedRef<SWidget> STheatreColourTagPicker::MakeSwatch(int32 Index)
{
	using namespace TheatreColourTagPickerImpl;
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	const FTheatreColourTagSwatch& Swatch = Swatches[Index];
	const FString Key = Swatch.Key;

	return SNew(SButton)
		.ButtonStyle(&Style, "Theatre.Button.NoBorder")
		.ContentPadding(FMargin(0.f))
		.IsFocusable(false)
		.ToolTipText(FText::Format(LOCTEXT("SwatchTip", "{0}  ({1})"), Swatch.Name, FText::FromString(Key)))
		.OnClicked_Lambda([this, Key]()
		{
			OnPicked.ExecuteIfBound(Key);
			return FReply::Handled();
		})
		[
			SNew(SBox)
			.WidthOverride(SwatchSize + 4.f)
			.HeightOverride(SwatchSize + 4.f)
			[
				SNew(SOverlay)
				// selection ring, drawn just outside the swatch
				+ SOverlay::Slot()
				[
					SNew(SBorder)
					.BorderImage(RingBrush.Get())
					.Visibility_Lambda([this, Key]()
					{
						return CurrentKey.Equals(Key, ESearchCase::CaseSensitive) ? EVisibility::HitTestInvisible : EVisibility::Hidden;
					})
				]
				+ SOverlay::Slot()
				.Padding(2.f)
				[
					SNew(SBorder)
					.BorderImage(FillBrushes[Index].Get())
					.Padding(FMargin(4.f, 2.f))
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					[
						SNew(STextBlock)
						.Text(FText::AsNumber(Index + 1))
						.Font(Style.GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FSlateColor(NumberColour(Swatch.Colour)))
					]
				]
			]
		];
}

void STheatreColourTagPicker::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	// One read per frame for all 22 swatches and the Clear button (the attribute resolves through the store).
	CurrentKey = SelectedKey.Get();
}

#undef LOCTEXT_NAMESPACE
