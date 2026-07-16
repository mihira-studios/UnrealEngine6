#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SVectorInputBox.h"
#include "Widgets/Input/SRotatorInputBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SEditableTextBox.h"

class THEATREEDITOR_API STheatreDetailsPanel : public SCompoundWidget
{
	public:
	SLATE_BEGIN_ARGS(STheatreDetailsPanel)
		: _ActorName (FText::FromString("None"))
		, _Category (FText::FromString("None"))
		, _HierarchyPath (FText::FromString(""))
		, _LocationX (TOptional<float>())
		, _LocationY (TOptional<float>())
		, _LocationZ (TOptional<float>())
		, _RotationRoll (TOptional<float>())
		, _RotationPitch (TOptional<float>())
		, _RotationYaw (TOptional<float>())
		, _ScaleX (TOptional<float>())
		, _ScaleY (TOptional<float>())
		, _ScaleZ (TOptional<float>())
		, _Brightness (TOptional<float>())
	{}
		SLATE_ATTRIBUTE(FText, ActorName)
		SLATE_ATTRIBUTE(FText, Category)
		SLATE_ATTRIBUTE(FText, HierarchyPath)

		SLATE_ATTRIBUTE(TOptional<float>, LocationX)
		SLATE_ATTRIBUTE(TOptional<float>, LocationY)
		SLATE_ATTRIBUTE(TOptional<float>, LocationZ)

		SLATE_ATTRIBUTE(TOptional<float>, RotationRoll)
		SLATE_ATTRIBUTE(TOptional<float>, RotationPitch)
		SLATE_ATTRIBUTE(TOptional<float>, RotationYaw)

		SLATE_ATTRIBUTE(TOptional<float>, ScaleX)
		SLATE_ATTRIBUTE(TOptional<float>, ScaleY)
		SLATE_ATTRIBUTE(TOptional<float>, ScaleZ)

		SLATE_ATTRIBUTE(TOptional<float>, Brightness)

		SLATE_EVENT(FOnFloatValueCommitted, OnLocationXCommitted)
		SLATE_EVENT(FOnFloatValueCommitted, OnLocationYCommitted)
		SLATE_EVENT(FOnFloatValueCommitted, OnLocationZCommitted)

		SLATE_EVENT(FOnFloatValueCommitted, OnRotationRollCommitted)
		SLATE_EVENT(FOnFloatValueCommitted, OnRotationPitchCommitted)
		SLATE_EVENT(FOnFloatValueCommitted, OnRotationYawCommitted)

		SLATE_EVENT(FOnFloatValueCommitted, OnScaleXCommitted)
		SLATE_EVENT(FOnFloatValueCommitted, OnScaleYCommitted)
		SLATE_EVENT(FOnFloatValueCommitted, OnScaleZCommitted)

		SLATE_EVENT(FOnFloatValueChanged, OnLocationXChanged)
		SLATE_EVENT(FOnFloatValueChanged, OnLocationYChanged)
		SLATE_EVENT(FOnFloatValueChanged, OnLocationZChanged)

		SLATE_EVENT(FOnFloatValueChanged, OnRotationRollChanged)
		SLATE_EVENT(FOnFloatValueChanged, OnRotationPitchChanged)
		SLATE_EVENT(FOnFloatValueChanged, OnRotationYawChanged)

		SLATE_EVENT(FOnFloatValueChanged, OnScaleXChanged)
		SLATE_EVENT(FOnFloatValueChanged, OnScaleYChanged)
		SLATE_EVENT(FOnFloatValueChanged, OnScaleZChanged)

		SLATE_EVENT(FSimpleDelegate, OnTransformBeginChange)
		SLATE_EVENT(FOnFloatValueChanged, OnTransformEndChange)

		SLATE_EVENT(FOnFloatValueCommitted, OnBrightnessCommitted)

		SLATE_EVENT(FSimpleDelegate, OnControlClicked)
		SLATE_EVENT(FSimpleDelegate, OnTrackClicked)
		SLATE_EVENT(FSimpleDelegate, OnRefreshClicked)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	
	private:
	//Cached attributes
	TAttribute<FText> ActorName;
	TAttribute<FText> Category;
	TAttribute<FText> HierarchyPath;
	
	TAttribute<TOptional<float>> LocationX, LocationY, LocationZ;
	TAttribute<TOptional<float>> RotationRoll, RotationPitch, RotationYaw;
	TAttribute<TOptional<float>> ScaleX, ScaleY, ScaleZ;
	TAttribute<TOptional<float>> Brightness;
	
	TSharedRef<SWidget> MakeCategoryHeader(const FString& Title);
	
	TSharedRef<SWidget> MakePropertyRow(const FText& Label, TSharedRef<SWidget> ValueWidget, bool IsLastRow = false);
	
	TSharedRef<SWidget> MakeDetailButton(const FText& Label, FSimpleDelegate Callback);
};