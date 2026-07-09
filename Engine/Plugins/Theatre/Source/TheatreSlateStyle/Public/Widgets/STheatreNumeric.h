// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "FTheatreAppStyle.h"

template<typename NumericType>
class STheatreNumeric : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreNumeric)
		: _Width(200.f)
		, _Height(32.f)
		, _CornerRadius(6.0f)
		, _DefaultColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"))
		, _IsEnabled(true)
		{}
		SLATE_ARGUMENT(float, Width)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultColor)
		SLATE_ARGUMENT(bool, IsEnabled)
		SLATE_ATTRIBUTE(TOptional<NumericType>, Value)
		SLATE_EVENT(typename SNumericEntryBox<NumericType>::FOnValueChanged, OnValueChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		const FMargin Padding(10.f, 8.f);
		InputStyle = FTheatreAppStyle::MakeRoundedInputStyle(InArgs._DefaultColor, InArgs._CornerRadius, Padding);

		ChildSlot
		[
			SNew(SBox)
			.WidthOverride(InArgs._Width)
			.HeightOverride(InArgs._Height)
			[
				SNew(SNumericEntryBox<NumericType>)
				.EditableTextBoxStyle(&InputStyle)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.IsEnabled(InArgs._IsEnabled)
				.Value(InArgs._Value)
				.OnValueChanged(InArgs._OnValueChanged)
				.AllowSpin(true)
			]
		];
	}

private:
	FEditableTextBoxStyle InputStyle;
};
