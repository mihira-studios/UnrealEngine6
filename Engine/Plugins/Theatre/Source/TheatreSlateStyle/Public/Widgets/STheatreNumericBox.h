// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "Styling/AppStyle.h"
#include "FTheatreAppStyle.h"

/**
 * Rounded numeric entry box, styled to match STheatreDropDown / STheatreIconButton.
 * Templated on the numeric type (e.g. float or int32).
 *
 * Header-only because it is a template; include directly and instantiate with SNew(STheatreNumericBox<float>).
 */
template <typename NumericType>
class STheatreNumericBox : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnValueChanged, NumericType);

	SLATE_BEGIN_ARGS(STheatreNumericBox<NumericType>)
		: _Width(200.f)
		, _Height(36.f)
		, _CornerRadius(6.f)
		, _DefaultColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"))
		, _AllowSpin(false)
		{
		}
		SLATE_ARGUMENT(float, Width)
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(float, CornerRadius)
		SLATE_ARGUMENT(FLinearColor, DefaultColor)
		SLATE_ATTRIBUTE(TOptional<NumericType>, Value)
		SLATE_ATTRIBUTE(TOptional<NumericType>, MinValue)
		SLATE_ATTRIBUTE(TOptional<NumericType>, MaxValue)
		SLATE_ARGUMENT(bool, AllowSpin)
		SLATE_EVENT(FOnValueChanged, OnValueChanged)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs)
	{
		const float CornerRadius = InArgs._CornerRadius;
		const FLinearColor DefColor = InArgs._DefaultColor;

		BoxStyle = FTheatreAppStyle::MakeRoundedInputStyle(DefColor, CornerRadius, FMargin(10.f, 0.f));

		ChildSlot
		[
			SNew(SBox)
			.WidthOverride(InArgs._Width)
			.HeightOverride(InArgs._Height)
			[
				SNew(SNumericEntryBox<NumericType>)
				.EditableTextBoxStyle(&BoxStyle)
				.Value(InArgs._Value)
				.MinValue(InArgs._MinValue)
				.MaxValue(InArgs._MaxValue)
				.AllowSpin(InArgs._AllowSpin)
				.Justification(ETextJustify::Left)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.OnValueChanged_Lambda([Callback = InArgs._OnValueChanged](NumericType NewValue)
				{
					Callback.ExecuteIfBound(NewValue);
				})
			]
		];
	}

private:
	/** Persisted style backing the inner SNumericEntryBox (must outlive the widget). */
	FEditableTextBoxStyle BoxStyle;
};
