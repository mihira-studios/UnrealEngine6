// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

struct FSlateBrush;

/** One swatch the picker shows. Plain data: this module cannot see the Theatre palette (ADR 65). */
struct FTheatreColourTagSwatch
{
	/** Palette key handed back on pick, e.g. "chr.06". */
	FString Key;
	FText Name;
	/** Display colour (linear, as Slate draws). */
	FLinearColor Colour = FLinearColor::White;
};

DECLARE_DELEGATE_OneParam(FOnColourTagPicked, const FString& /*Key*/);

/**
 * Colour-tag picker popup (ADR 65): a header (title, kind chip, Clear tag, close) over a grid of
 * swatches, five per row, numbered in palette order. Picking a swatch fires OnPicked; Clear fires
 * OnCleared; the close button fires OnClosed. The host owns the popup's lifetime (menu/anchor) and
 * closes it from those callbacks.
 */
class THEATRESLATESTYLE_API STheatreColourTagPicker : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreColourTagPicker)
		: _Columns(5)
		{
		}
		SLATE_ARGUMENT(FText, Title)
		/** Short tag shown in the header chip, e.g. "chr/  warm". */
		SLATE_ARGUMENT(FText, KindLabel)
		SLATE_ARGUMENT(TArray<FTheatreColourTagSwatch>, Swatches)
		/** The current key; its swatch shows the selection ring. Empty = untagged (Clear disabled). */
		SLATE_ATTRIBUTE(FString, SelectedKey)
		SLATE_ARGUMENT(int32, Columns)
		SLATE_EVENT(FOnColourTagPicked, OnPicked)
		SLATE_EVENT(FSimpleDelegate, OnCleared)
		SLATE_EVENT(FSimpleDelegate, OnClosed)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TSharedRef<SWidget> MakeSwatch(int32 Index);
	TSharedRef<SWidget> MakeHeader(const FArguments& InArgs);

	TArray<FTheatreColourTagSwatch> Swatches;
	/** Per-swatch fill brushes; owned here so they outlive every paint. */
	TArray<TSharedPtr<FSlateBrush>> FillBrushes;
	TSharedPtr<FSlateBrush> RingBrush;
	TSharedPtr<FSlateBrush> ChipBrush;
	TAttribute<FString> SelectedKey;
	/** SelectedKey, read once per frame in Tick; the swatch and header lambdas compare against this. */
	FString CurrentKey;
	FOnColourTagPicked OnPicked;
	FSimpleDelegate OnCleared;
	FSimpleDelegate OnClosed;
};
