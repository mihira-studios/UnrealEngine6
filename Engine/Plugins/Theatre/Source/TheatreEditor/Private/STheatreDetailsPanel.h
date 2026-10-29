#pragma once

#include "CoreMinimal.h"
#include "Framework/SlateDelegates.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SVectorInputBox.h"

class FTheatreDetailsContext;
class SVerticalBox;
struct FTheatreDetailProperty;

class THEATREEDITOR_API STheatreDetailsPanel : public SCompoundWidget
{
	public:
	SLATE_BEGIN_ARGS(STheatreDetailsPanel)
		: _ActorName (FText::FromString("None"))
	{}
		SLATE_ATTRIBUTE(FText, ActorName)

		/** Supplies both the rows to draw and the values they read. */
		SLATE_ARGUMENT(TSharedPtr<FTheatreDetailsContext>, Context)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreDetailsPanel() override;

	private:
	//Cached attributes
	TAttribute<FText> ActorName;

	TSharedPtr<FTheatreDetailsContext> Context;

	/**
	 * Styles backing the transform fields. SVectorInputBox takes these as SLATE_STYLE_ARGUMENTs,
	 * which store a raw pointer rather than a copy - so they must outlive the widget and cannot be
	 * locals in Construct.
	 */
	FEditableTextBoxStyle TransformInputStyle;
	FSpinBoxStyle TransformSpinBoxStyle;
	/** The Advanced heading behaves as a button but must not look like one until hovered. */
	FButtonStyle AdvancedHeaderStyle;
	/** The choice row's picker, and the rows inside its list. */
	FButtonStyle ChoiceButtonStyle;
	FButtonStyle ChoiceRowStyle;

	/** The rows area, repopulated whenever the focused subject's row set changes. */
	TSharedPtr<SVerticalBox> RowsBox;

	/** What RowsBox currently holds, so an unchanged row set does not rebuild widgets. */
	TArray<const FTheatreDetailProperty*> BuiltRows;

	/** The rows a subject keeps out of the way, revealed by the Advanced disclosure. */
	TSharedPtr<SVerticalBox> AdvancedRowsBox;
	bool bAdvancedExpanded = false;


	FDelegateHandle ContextChangedHandle;

	void HandleContextChanged();
	void RebuildRows();

	/** The editable half of a row - the widget the value is read from and written through. */
	TSharedRef<SWidget> MakeValueWidget(const FTheatreDetailProperty& Row);

	/** One numeric field, shared by the single-value rows and the multi-field ones. */
	TSharedRef<SWidget> MakeScalarField(const FTheatreDetailProperty& Row, int32 Channel);

	/** A named pick from a fixed list, showing whatever the subjects currently resolve to. */
	TSharedRef<SWidget> MakeChoiceField(const FTheatreDetailProperty& Row);
	FText GetChoiceLabel(const FTheatreDetailProperty* Row) const;
	void  CommitChoice(const FTheatreDetailProperty& Row, int32 Index);

	/** A date, shown as "26 Oct 2026", picked from a calendar that drops down from it. */
	TSharedRef<SWidget> MakeDateField(const FTheatreDetailProperty& Row);
	TOptional<FDateTime> GetSharedDate(const FTheatreDetailProperty* Row) const;
	void  CommitDate(const FTheatreDetailProperty& Row, const FDateTime& Date);

	/** Appends one row, with its group heading if the group just changed. */
	void AddRowTo(const TSharedRef<SVerticalBox>& Box, const FTheatreDetailProperty& Row, FName& InOutGroup);

	/** The unit drawn after a value; empty when the row has none or the selection disagrees. */
	FText GetUnitSuffix(const FTheatreDetailProperty* Row) const;

	/** Reads one channel across the whole selection; unset when they disagree. */
	TOptional<float> ReadChannel(const FTheatreDetailProperty* Row, int32 Channel) const;

	void DragChannel(const FTheatreDetailProperty& Row, int32 Channel, float Value);
	void CommitChannel(const FTheatreDetailProperty& Row, int32 Channel, float Value);

	/** Unset when the selection's colours disagree, which is what swaps the swatch for a label. */
	TOptional<FLinearColor> ReadColor(const FTheatreDetailProperty* Row) const;
	FLinearColor GetSwatchColor(const FTheatreDetailProperty* Row) const;
	int32 GetColorWidgetIndex(const FTheatreDetailProperty* Row) const;
	void CommitColor(const FTheatreDetailProperty& Row, FLinearColor NewColor);

	void BeginEditTransaction(const FTheatreDetailProperty& Row);
	void EndEditTransaction();

	/** Open only for the duration of a spinner drag. */
	bool bIsDragging = false;
	/** USD.HandleNoticesImmediately as it was before a bLiveWhileDragging drag turned it on; unset otherwise. */
	TOptional<bool> SavedHandleNoticesImmediately;

	TSharedRef<SWidget> MakeCategoryHeader(const FString& Title);

	TSharedRef<SWidget> MakePropertyRow(const FText& Label, TSharedRef<SWidget> ValueWidget);
};
