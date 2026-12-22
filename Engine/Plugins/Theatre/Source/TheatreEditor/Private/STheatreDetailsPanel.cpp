#include "STheatreDetailsPanel.h"
#include "Details/TheatreDetailProperty.h"
#include "Details/TheatreDetailsContext.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AxisDisplayInfo.h"
#include "ScopedTransaction.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/STheatreSubHeaderStrip.h"
#include "Widgets/STheatreCalendar.h"
#include "FTheatreAppStyle.h"

void STheatreDetailsPanel::Construct(const FArguments& InArgs)
{
    ActorName = InArgs._ActorName;
    Context = InArgs._Context;

    // The two halves of a numeric field: the spin box it rests as, and the editable text box it
    // swaps to on click. Both carry InputCornerRadius so the silhouette does not change between them.
    TransformInputStyle = FTheatreAppStyle::MakeRoundedInputStyle(
        FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"),
        FTheatreAppStyle::InputCornerRadius,
        FMargin(7.f, 2.5f));
    TransformSpinBoxStyle = FTheatreAppStyle::Get().GetWidgetStyle<FSpinBoxStyle>("Theatre.SpinBox");

    // Transparent at rest so the Advanced heading reads as a heading, with a hover to say it is
    // clickable. The picker uses the same fill as a numeric field, so a choice row and a value row
    // look like the same kind of control.
    AdvancedHeaderStyle = FTheatreAppStyle::MakeFlatButtonStyle(
        FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"), FTheatreAppStyle::InputCornerRadius);
    ChoiceButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
        FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"), FTheatreAppStyle::InputCornerRadius);
    ChoiceRowStyle = FTheatreAppStyle::MakeFlatButtonStyle(
        FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"), FTheatreAppStyle::InputCornerRadius);

    // Same two-tone split as the Outliner above it in the overlay card: the panel paints the darker
    // chrome tone, the header strip sits directly on it, and the BODY sits on the recessed
    // BodyBackground surface. That tone step is what separates the two panels - neither draws a border.
    ChildSlot
    [
        SNew(SBorder)
        .BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
        .Padding(0.f)
        [
            SNew(SVerticalBox)
            // ==============================================================
            // CHROME — header strip, pinned at top (matches the Outliner's)
            // ==============================================================
            + SVerticalBox::Slot()
            .AutoHeight()
            .Padding(FMargin(12.f, 0.f, 16.f, 0.f))
            [
                SNew(STheatreSubHeaderStrip)
                .Title(FText::FromString(TEXT("DETAILS")))
            ]

            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(SSeparator)
                .Orientation(Orient_Horizontal)
                .Thickness(1.f)
                .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
            ]

            // ==============================================================
            // BODY (recessed surface, scrollable)
            // ==============================================================
            + SVerticalBox::Slot()
            .FillHeight(1.0f)
            [
                SNew(SBorder)
                .BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.BodyBackground"))
                .Padding(0.f)
                [
                    SNew(SScrollBox)
                    +SScrollBox::Slot()
                    [
                        SNew(SVerticalBox)

                        // --- Actor Info ---
                        +SVerticalBox::Slot().AutoHeight().Padding(FMargin(8.f, 8.f, 8.f, 4.f))
                        [
                            SNew(SHorizontalBox)
                            +SHorizontalBox::Slot()
                            .FillWidth(1.f)
                            .VAlign(VAlign_Top)
                            [
                                SNew(SVerticalBox)
                                +SVerticalBox::Slot().AutoHeight()
                                [
                                    SNew(STextBlock)
                                    .Text(FText::FromString("ACTOR NAME"))
                                    .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
                                    .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
                                ]
                                +SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
                                [
                                    SNew(STextBlock)
                                    .Text(ActorName)
                                    .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
                                    .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
                                ]
                            ]
                        ]

                        // ==============================================================
                        // PROPERTY ROWS — whatever the focused subject offers
                        // ==============================================================
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SAssignNew(RowsBox, SVerticalBox)
                        ]
                    ]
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

    if (Context.IsValid())
    {
        ContextChangedHandle = Context->OnChanged().AddSP(this, &STheatreDetailsPanel::HandleContextChanged);
    }

    RebuildRows();

    // Rows whose presence follows a value (bDynamicApplies) come and go without a selection change. Cheap when the
    // set is unchanged: GetRows re-filters only when such a row is registered, and RebuildRows returns early.
    RegisterActiveTimer(0.2f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
    {
        RebuildRows();
        return EActiveTimerReturnType::Continue;
    }));
}

STheatreDetailsPanel::~STheatreDetailsPanel()
{
    if (Context.IsValid() && ContextChangedHandle.IsValid())
    {
        Context->OnChanged().Remove(ContextChangedHandle);
    }
}

void STheatreDetailsPanel::HandleContextChanged()
{
    RebuildRows();
}

void STheatreDetailsPanel::RebuildRows()
{
    if (!RowsBox.IsValid())
    {
        return;
    }

    const TArray<const FTheatreDetailProperty*> Rows = Context.IsValid()
        ? Context->GetRows()
        : TArray<const FTheatreDetailProperty*>();

    // Values are attribute-polled, so a focus change within the same kind of subject needs no new
    // widgets - only a different row set does.
    if (Rows == BuiltRows)
    {
        return;
    }

    BuiltRows = Rows;
    RowsBox->ClearChildren();
    AdvancedRowsBox.Reset();

    // Split first: a row a subject keeps out of the way goes behind the disclosure, wherever it was
    // registered. Reach is a headline control on a point light and an Advanced one on a rect light, so
    // the decision cannot live on the row alone.
    TArray<const FTheatreDetailProperty*> PlainRows;
    TArray<const FTheatreDetailProperty*> AdvancedRows;
    for (const FTheatreDetailProperty* Row : Rows)
    {
        if (!Row)
        {
            continue;
        }

        // Advanced only when EVERY subject says so, matching how a row qualifies at all.
        bool bAdvanced = Row->IsAdvanced && Context.IsValid() && Context->GetSubjects().Num() > 0;
        if (bAdvanced)
        {
            for (const FResolvedSubject& Subject : Context->GetSubjects())
            {
                if (!Row->IsAdvanced(Subject))
                {
                    bAdvanced = false;
                    break;
                }
            }
        }

        (bAdvanced ? AdvancedRows : PlainRows).Add(Row);
    }

    FName CurrentGroup = NAME_None;
    for (const FTheatreDetailProperty* Row : PlainRows)
    {
        AddRowTo(RowsBox.ToSharedRef(), *Row, CurrentGroup);
    }

    if (AdvancedRows.Num() == 0)
    {
        return;
    }

    // The disclosure: a heading that toggles the rows under it. Collapsed by default - the whole point
    // of a Shape is that these do not need looking at.
    RowsBox->AddSlot()
        .AutoHeight()
        [
            SNew(SButton)
            .ButtonStyle(&AdvancedHeaderStyle)
            .ContentPadding(FMargin(0.f))
            .IsFocusable(false)
            .OnClicked_Lambda([this]()
            {
                bAdvancedExpanded = !bAdvancedExpanded;
                return FReply::Handled();
            })
            [
                SNew(SHorizontalBox)

                + SHorizontalBox::Slot()
                .AutoWidth()
                .VAlign(VAlign_Center)
                .Padding(FMargin(8.f, 0.f, 0.f, 0.f))
                [
                    SNew(SImage)
                    .Image_Lambda([this]()
                    {
                        return FTheatreAppStyle::Get().GetBrush(
                            bAdvancedExpanded ? "Theatre.Icons.ChevronUp" : "Theatre.Icons.ChevronDown");
                    })
                    .DesiredSizeOverride(FVector2D(12.f, 12.f))
                    .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
                ]

                + SHorizontalBox::Slot()
                .FillWidth(1.f)
                [
                    MakeCategoryHeader(TEXT("ADVANCED"))
                ]
            ]
        ];

    RowsBox->AddSlot()
        .AutoHeight()
        [
            SAssignNew(AdvancedRowsBox, SVerticalBox)
            .Visibility_Lambda([this]()
            {
                return bAdvancedExpanded ? EVisibility::Visible : EVisibility::Collapsed;
            })
        ];

    // Their own group headings are dropped: they already sit under ADVANCED, and a second level of
    // heading inside a disclosure reads as more structure than there is.
    for (const FTheatreDetailProperty* Row : AdvancedRows)
    {
        AdvancedRowsBox->AddSlot()
            .AutoHeight()
            [ MakePropertyRow(Row->Label, MakeValueWidget(*Row)) ];
    }
}

void STheatreDetailsPanel::AddRowTo(const TSharedRef<SVerticalBox>& Box,
                                    const FTheatreDetailProperty& Row, FName& InOutGroup)
{
    if (Row.Group != InOutGroup)
    {
        InOutGroup = Row.Group;
        Box->AddSlot()
            .AutoHeight()
            [ MakeCategoryHeader(InOutGroup.ToString()) ];
    }

    Box->AddSlot()
        .AutoHeight()
        [ MakePropertyRow(Row.Label, MakeValueWidget(Row)) ];
}

TOptional<float> STheatreDetailsPanel::ReadChannel(const FTheatreDetailProperty* Row, int32 Channel) const
{
    if (!Context.IsValid() || !Row || !Row->ReadChannel)
    {
        return TOptional<float>();
    }

    return Context->Aggregate<float>(
        [Row, Channel](const FResolvedSubject& Subject, float& OutValue)
        {
            return Row->ReadChannel(Subject, Channel, OutValue);
        });
}

void STheatreDetailsPanel::DragChannel(const FTheatreDetailProperty& Row, int32 Channel, float Value)
{
    if (!Context.IsValid() || !Row.WriteChannel)
    {
        return;
    }

    for (const FResolvedSubject& Subject : Context->GetSubjects())
    {
        Row.WriteChannel(Subject, Channel, Value);
    }

    if (GEditor)
    {
        GEditor->RedrawAllViewports(false);
    }
}

void STheatreDetailsPanel::CommitChannel(const FTheatreDetailProperty& Row, int32 Channel, float Value)
{
    if (!Context.IsValid() || !Row.WriteChannel || Context->GetSubjects().Num() == 0)
    {
        return;
    }

    FScopedTransaction Transaction(Row.TransactionName);

    for (const FResolvedSubject& Subject : Context->GetSubjects())
    {
        if (UObject* UndoTarget = Row.GetUndoTarget ? Row.GetUndoTarget(Subject) : Subject.ValueSource.Get())
        {
            UndoTarget->Modify();
        }

        Row.WriteChannel(Subject, Channel, Value);

        if (Row.PostWrite)
        {
            Row.PostWrite(Subject);
        }
    }
}

TOptional<FLinearColor> STheatreDetailsPanel::ReadColor(const FTheatreDetailProperty* Row) const
{
    FLinearColor Color = FLinearColor::White;

    for (int32 Channel = 0; Channel < 4; ++Channel)
    {
        const TOptional<float> ChannelValue = ReadChannel(Row, Channel);
        if (!ChannelValue.IsSet())
        {
            return TOptional<FLinearColor>();
        }

        Color.Component(Channel) = ChannelValue.GetValue();
    }

    return Color;
}

FLinearColor STheatreDetailsPanel::GetSwatchColor(const FTheatreDetailProperty* Row) const
{
    return ReadColor(Row).Get(FLinearColor::White);
}

int32 STheatreDetailsPanel::GetColorWidgetIndex(const FTheatreDetailProperty* Row) const
{
    return ReadColor(Row).IsSet() ? 0 : 1;
}

void STheatreDetailsPanel::CommitColor(const FTheatreDetailProperty& Row, FLinearColor NewColor)
{
    if (!Context.IsValid() || !Row.WriteChannel || Context->GetSubjects().Num() == 0)
    {
        return;
    }

    // While the picker is being dragged the transaction is already open, bracketing the whole
    // gesture; opening one per callback would put an undo entry on every frame of the drag.
    TUniquePtr<FScopedTransaction> Transaction;
    if (!bIsDragging)
    {
        Transaction = MakeUnique<FScopedTransaction>(Row.TransactionName);
    }

    for (const FResolvedSubject& Subject : Context->GetSubjects())
    {
        if (UObject* UndoTarget = Row.GetUndoTarget ? Row.GetUndoTarget(Subject) : Subject.ValueSource.Get())
        {
            UndoTarget->Modify();
        }

        // All four channels then one notification, rather than routing through CommitChannel per
        // channel, which would open four transactions and announce four separate edits.
        for (int32 Channel = 0; Channel < 4; ++Channel)
        {
            Row.WriteChannel(Subject, Channel, NewColor.Component(Channel));
        }

        if (Row.PostWrite)
        {
            Row.PostWrite(Subject);
        }
    }
}

void STheatreDetailsPanel::BeginEditTransaction(const FTheatreDetailProperty& Row)
{
    if (!Context.IsValid() || !GEditor || Context->GetSubjects().Num() == 0)
    {
        return;
    }

    bIsDragging = true;
    GEditor->BeginTransaction(Row.TransactionName);

    // Live rows: the stage handles each step now instead of when the transaction ends (restored in EndEditTransaction).
    if (Row.bLiveWhileDragging)
    {
        if (IConsoleVariable* HandleNow = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.HandleNoticesImmediately")))
        {
            SavedHandleNoticesImmediately = HandleNow->GetBool();
            HandleNow->Set(true, ECVF_SetByCode);
        }
    }

    for (const FResolvedSubject& Subject : Context->GetSubjects())
    {
        if (UObject* UndoTarget = Row.GetUndoTarget ? Row.GetUndoTarget(Subject) : Subject.ValueSource.Get())
        {
            UndoTarget->Modify();
        }
    }
}

void STheatreDetailsPanel::EndEditTransaction()
{
    if (bIsDragging && GEditor)
    {
        GEditor->EndTransaction();
        bIsDragging = false;
    }
    if (SavedHandleNoticesImmediately.IsSet())
    {
        if (IConsoleVariable* HandleNow = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.HandleNoticesImmediately")))
        {
            HandleNow->Set(SavedHandleNoticesImmediately.GetValue(), ECVF_SetByCode);
        }
        SavedHandleNoticesImmediately.Reset();
    }
}

FText STheatreDetailsPanel::GetUnitSuffix(const FTheatreDetailProperty* Row) const
{
    if (!Context.IsValid() || !Row || !Row->UnitSuffix)
    {
        return FText::GetEmpty();
    }

    // Subjects that disagree show nothing, rather than letting one subject's unit stand for a
    // selection where it is not true.
    FText Common;
    bool bHaveCommon = false;

    for (const FResolvedSubject& Subject : Context->GetSubjects())
    {
        const FText Unit = Row->UnitSuffix(Subject);
        if (!bHaveCommon)
        {
            Common = Unit;
            bHaveCommon = true;
        }
        else if (!Common.EqualTo(Unit))
        {
            return FText::GetEmpty();
        }
    }

    return Common;
}

TSharedRef<SWidget> STheatreDetailsPanel::MakeScalarField(const FTheatreDetailProperty& Row, int32 Channel)
{
    const FTheatreDetailProperty* RowPtr = &Row;

    // Bounds must be passed explicitly: SNumericEntryBox defaults its slider to 0..100, so a row
    // that says nothing is silently capped there. Unset means unbounded, as UE treats a property
    // with no UIMin/UIMax metadata.
    TSharedRef<SNumericEntryBox<float>> Field =
        SNew(SNumericEntryBox<float>)
        .AllowSpin(true)
        .EditableTextBoxStyle(&TransformInputStyle)
        .SpinBoxStyle(&TransformSpinBoxStyle)
        .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
        .IsEnabled(!Row.bReadOnly)
        .MinValue(Row.Range.ClampMin)
        .MaxValue(Row.Range.ClampMax)
        .MinSliderValue(Row.Range.UIMin)
        .MaxSliderValue(Row.Range.UIMax)
        .SliderExponent(Row.Range.SliderExponent)
        .Value(this, &STheatreDetailsPanel::ReadChannel, RowPtr, Channel)
        .OnValueChanged_Lambda([this, RowPtr, Channel](float NewValue) { DragChannel(*RowPtr, Channel, NewValue); })
        .OnValueCommitted_Lambda([this, RowPtr, Channel](float NewValue, ETextCommit::Type) { CommitChannel(*RowPtr, Channel, NewValue); })
        .OnBeginSliderMovement_Lambda([this, RowPtr]() { BeginEditTransaction(*RowPtr); })
        .OnEndSliderMovement_Lambda([this](float) { EndEditTransaction(); })
        .PreventThrottling(true);

    return Field;
}

FText STheatreDetailsPanel::GetChoiceLabel(const FTheatreDetailProperty* Row) const
{
    if (Context.IsValid() && Row && Row->GetChoiceText)
    {
        TOptional<FString> Shared;
        bool bDisagree = false;
        for (const FResolvedSubject& Subject : Context->GetSubjects())
        {
            const FString Text = Row->GetChoiceText(Subject).ToString();
            bDisagree |= Shared.IsSet() && Shared.GetValue() != Text;
            Shared = Text;
        }
        return bDisagree ? NSLOCTEXT("Theatre", "TheatreDetailMultipleValues", "Multiple Values")
                         : FText::FromString(Shared.Get(FString()));
    }

    if (!Context.IsValid() || !Row || !Row->GetChoiceIndex)
    {
        return FText::GetEmpty();
    }

    // Same rule as every other row: subjects that disagree show nothing rather than one subject's
    // answer standing for all of them.
    const TOptional<int32> Index = Context->Aggregate<int32>(
        [Row](const FResolvedSubject& Subject, int32& OutValue)
        {
            OutValue = Row->GetChoiceIndex(Subject);
            return OutValue != INDEX_NONE;
        });

    if (!Index.IsSet() || !Row->ChoiceOptions.IsValidIndex(Index.GetValue()))
    {
        return NSLOCTEXT("Theatre", "TheatreDetailMultipleValues", "Multiple Values");
    }
    return Row->ChoiceOptions[Index.GetValue()];
}

void STheatreDetailsPanel::CommitChoice(const FTheatreDetailProperty& Row, int32 Index)
{
    if (!Context.IsValid() || !Row.SetChoiceIndex || Context->GetSubjects().Num() == 0)
    {
        return;
    }

    FScopedTransaction Transaction(Row.TransactionName);

    for (const FResolvedSubject& Subject : Context->GetSubjects())
    {
        if (UObject* UndoTarget = Row.GetUndoTarget ? Row.GetUndoTarget(Subject) : Subject.ValueSource.Get())
        {
            UndoTarget->Modify();
        }

        Row.SetChoiceIndex(Subject, Index);

        if (Row.PostWrite)
        {
            Row.PostWrite(Subject);
        }
    }
}

TOptional<FDateTime> STheatreDetailsPanel::GetSharedDate(const FTheatreDetailProperty* Row) const
{
    if (!Context.IsValid() || !Row || !Row->GetDate)
    {
        return TOptional<FDateTime>();
    }
    return Context->Aggregate<FDateTime>(
        [Row](const FResolvedSubject& Subject, FDateTime& OutValue) { return Row->GetDate(Subject, OutValue); });
}

void STheatreDetailsPanel::CommitDate(const FTheatreDetailProperty& Row, const FDateTime& Date)
{
    if (!Context.IsValid() || !Row.SetDate || Context->GetSubjects().Num() == 0)
    {
        return;
    }

    FScopedTransaction Transaction(Row.TransactionName);

    for (const FResolvedSubject& Subject : Context->GetSubjects())
    {
        if (UObject* UndoTarget = Row.GetUndoTarget ? Row.GetUndoTarget(Subject) : Subject.ValueSource.Get())
        {
            UndoTarget->Modify();
        }

        Row.SetDate(Subject, Date);

        if (Row.PostWrite)
        {
            Row.PostWrite(Subject);
        }
    }
}

TSharedRef<SWidget> STheatreDetailsPanel::MakeDateField(const FTheatreDetailProperty& Row)
{
    const FTheatreDetailProperty* RowPtr = &Row;

    // Same cell trick as MakeChoiceField: the button is built before SAssignNew fills the anchor.
    TSharedRef<TSharedPtr<SMenuAnchor>> AnchorCell = MakeShared<TSharedPtr<SMenuAnchor>>();

    return SAssignNew(*AnchorCell, SMenuAnchor)
        .Placement(MenuPlacement_ComboBox)
        .ShowMenuBackground(false)
        .Method(EPopupMethod::UseCurrentWindow)
        .OnGetMenuContent_Lambda([this, RowPtr, AnchorCell]() -> TSharedRef<SWidget>
        {
            // Opens on the shared date; on today when the subjects disagree.
            return SNew(STheatreCalendar)
                .Date(GetSharedDate(RowPtr).Get(FDateTime::Today()))
                .OnDatePicked_Lambda([this, RowPtr, AnchorCell](const FDateTime& Date)
                {
                    CommitDate(*RowPtr, Date);
                    if (AnchorCell->IsValid())
                    {
                        (*AnchorCell)->SetIsOpen(false);
                    }
                });
        })
        [
            SNew(SButton)
            .ButtonStyle(&ChoiceButtonStyle)
            .ContentPadding(FMargin(8.f, 3.f))
            .IsFocusable(false)
            .IsEnabled(!Row.bReadOnly)
            .OnClicked_Lambda([AnchorCell]()
            {
                if (AnchorCell->IsValid())
                {
                    (*AnchorCell)->SetIsOpen(!(*AnchorCell)->IsOpen());
                }
                return FReply::Handled();
            })
            [
                SNew(SHorizontalBox)

                + SHorizontalBox::Slot()
                .FillWidth(1.f)
                .VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Text_Lambda([this, RowPtr]()
                    {
                        const TOptional<FDateTime> Date = GetSharedDate(RowPtr);
                        static const TCHAR* Months[] = {TEXT("Jan"), TEXT("Feb"), TEXT("Mar"), TEXT("Apr"), TEXT("May"), TEXT("Jun"),
                            TEXT("Jul"), TEXT("Aug"), TEXT("Sep"), TEXT("Oct"), TEXT("Nov"), TEXT("Dec")};
                        return Date.IsSet()
                            ? FText::FromString(FString::Printf(TEXT("%d %s %d"), Date->GetDay(), Months[Date->GetMonth() - 1], Date->GetYear()))
                            : NSLOCTEXT("Theatre", "TheatreDetailMultipleValues", "Multiple Values");
                    })
                    .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
                    .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
                ]

                + SHorizontalBox::Slot()
                .AutoWidth()
                .VAlign(VAlign_Center)
                .Padding(FMargin(6.f, 0.f, 0.f, 0.f))
                [
                    SNew(SImage)
                    .Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronDown"))
                    .DesiredSizeOverride(FVector2D(10.f, 10.f))
                    .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
                ]
            ]
        ];
}

TSharedRef<SWidget> STheatreDetailsPanel::MakeChoiceField(const FTheatreDetailProperty& Row)
{
    const FTheatreDetailProperty* RowPtr = &Row;
    const FSlateFontInfo FieldFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body");

    // A cell rather than the anchor itself: the button below is built as an ARGUMENT to the anchor,
    // so it is constructed before SAssignNew has anything to assign. Capturing the cell defers the
    // lookup to click time, by which point it is filled.
    TSharedRef<TSharedPtr<SMenuAnchor>> AnchorCell = MakeShared<TSharedPtr<SMenuAnchor>>();

    auto ToggleMenu = [AnchorCell]()
    {
        if (AnchorCell->IsValid())
        {
            (*AnchorCell)->SetIsOpen(!(*AnchorCell)->IsOpen());
        }
        return FReply::Handled();
    };

    return SAssignNew(*AnchorCell, SMenuAnchor)
        .Placement(MenuPlacement_ComboBox)
        // Same two reasons as the toolbar's light menu: the menu stack's own square panel, and the
        // popup window behind it, both paint through a rounded card otherwise.
        .ShowMenuBackground(false)
        .Method(EPopupMethod::UseCurrentWindow)
        .OnGetMenuContent_Lambda([this, RowPtr, AnchorCell]() -> TSharedRef<SWidget>
        {
            TSharedRef<SVerticalBox> List = SNew(SVerticalBox);

            for (int32 Index = 0; Index < RowPtr->ChoiceOptions.Num(); ++Index)
            {
                if (Index == RowPtr->ReadoutChoiceIndex)
                {
                    continue;   // reported, never offered
                }

                List->AddSlot()
                    .AutoHeight()
                    .Padding(FMargin(0.f, 1.f))
                    [
                        SNew(SButton)
                        .ButtonStyle(&ChoiceRowStyle)
                        .ContentPadding(FMargin(10.f, 5.f))
                        .HAlign(HAlign_Left)
                        .IsFocusable(false)
                        .OnClicked_Lambda([this, RowPtr, Index, AnchorCell]()
                        {
                            CommitChoice(*RowPtr, Index);
                            if (AnchorCell->IsValid())
                            {
                                (*AnchorCell)->SetIsOpen(false);
                            }
                            return FReply::Handled();
                        })
                        [
                            SNew(STextBlock)
                            .Text(RowPtr->ChoiceOptions[Index])
                            .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
                            .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
                        ]
                    ];
            }

            return SNew(SBorder)
                .BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
                .Padding(FMargin(6.f))
                [
                    List
                ];
        })
        [
            SNew(SButton)
            .ButtonStyle(&ChoiceButtonStyle)
            .ContentPadding(FMargin(8.f, 3.f))
            .IsFocusable(false)
            .IsEnabled(!Row.bReadOnly)
            .OnClicked_Lambda(ToggleMenu)
            [
                SNew(SHorizontalBox)

                + SHorizontalBox::Slot()
                .FillWidth(1.f)
                .VAlign(VAlign_Center)
                [
                    SNew(STextBlock)
                    .Text(this, &STheatreDetailsPanel::GetChoiceLabel, RowPtr)
                    .Font(FieldFont)
                    .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
                ]

                + SHorizontalBox::Slot()
                .AutoWidth()
                .VAlign(VAlign_Center)
                .Padding(FMargin(6.f, 0.f, 0.f, 0.f))
                [
                    SNew(SImage)
                    .Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronDown"))
                    .DesiredSizeOverride(FVector2D(10.f, 10.f))
                    .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
                ]
            ]
        ];
}

TSharedRef<SWidget> STheatreDetailsPanel::MakeValueWidget(const FTheatreDetailProperty& Row)
{
    const FTheatreDetailProperty* RowPtr = &Row;

    const FSlateFontInfo FieldFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body");
    const FSlateColor MutedText(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"));
    const FLinearColor AxisXColor  = FTheatreAppStyle::Get().GetColor("Theatre.Colours.AxisX");
    const FLinearColor AxisYColor  = FTheatreAppStyle::Get().GetColor("Theatre.Colours.AxisY");
    const FLinearColor AxisZColor  = FTheatreAppStyle::Get().GetColor("Theatre.Colours.AxisZ");

    if (Row.Row == ETheatreDetailRow::Choice)
    {
        return MakeChoiceField(Row);
    }

    if (Row.Row == ETheatreDetailRow::Date)
    {
        return MakeDateField(Row);
    }

    if (Row.Row == ETheatreDetailRow::Toggle)
    {
        // Subjects that disagree show the undetermined state; clicking it turns them all on.
        return SNew(SCheckBox)
            .IsEnabled(!Row.bReadOnly)
            .IsChecked_Lambda([this, RowPtr]()
            {
                if (!Context.IsValid() || !RowPtr->GetChoiceIndex)
                {
                    return ECheckBoxState::Undetermined;
                }
                const TOptional<int32> Index = Context->Aggregate<int32>(
                    [RowPtr](const FResolvedSubject& Subject, int32& OutValue)
                    {
                        OutValue = RowPtr->GetChoiceIndex(Subject);
                        return OutValue != INDEX_NONE;
                    });
                return !Index.IsSet() ? ECheckBoxState::Undetermined
                    : Index.GetValue() != 0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
            })
            .OnCheckStateChanged_Lambda([this, RowPtr](ECheckBoxState State)
            {
                CommitChoice(*RowPtr, State == ECheckBoxState::Unchecked ? 0 : 1);
            });
    }

    if (Row.Row == ETheatreDetailRow::Color)
    {
        // A swatch cannot show "these disagree" the way an empty numeric field can, so the row
        // swaps to the same wording the numeric fields fall back to when the selection disagrees.
        return SNew(SWidgetSwitcher)
            .WidgetIndex(this, &STheatreDetailsPanel::GetColorWidgetIndex, RowPtr)

            + SWidgetSwitcher::Slot()
            [
                SNew(SBox)
                .HeightOverride(18.f)
                [
                    SNew(SColorBlock)
                    .Color(this, &STheatreDetailsPanel::GetSwatchColor, RowPtr)
                    .CornerRadius(FVector4(
                        FTheatreAppStyle::InputCornerRadius, FTheatreAppStyle::InputCornerRadius,
                        FTheatreAppStyle::InputCornerRadius, FTheatreAppStyle::InputCornerRadius))
                    .AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
                    .IsEnabled(!Row.bReadOnly)
                    .OnMouseButtonDown_Lambda(
                        [this, RowPtr](const FGeometry&, const FPointerEvent& PointerEvent) -> FReply
                        {
                            if (PointerEvent.GetEffectingButton() != EKeys::LeftMouseButton || RowPtr->bReadOnly)
                            {
                                return FReply::Unhandled();
                            }

                            // The picker is its own window and can outlive this panel, so it must not
                            // hold a raw pointer back into it.
                            TWeakPtr<STheatreDetailsPanel> WeakSelf = SharedThis(this);

                            FColorPickerArgs PickerArgs(
                                GetSwatchColor(RowPtr),
                                FOnLinearColorValueChanged::CreateLambda(
                                    [WeakSelf, RowPtr](FLinearColor NewColor)
                                    {
                                        if (TSharedPtr<STheatreDetailsPanel> Self = WeakSelf.Pin())
                                        {
                                            Self->CommitColor(*RowPtr, NewColor);
                                        }
                                    }));
                            PickerArgs.bUseAlpha = false;

                            // Refresh as the wheel is dragged, not only on release, so the light in
                            // the viewport tracks the picker. The interactive bracket keeps that from
                            // becoming one undo entry per frame - same split as the numeric spinners.
                            PickerArgs.bOnlyRefreshOnMouseUp = false;
                            PickerArgs.OnInteractivePickBegin = FSimpleDelegate::CreateLambda(
                                [WeakSelf, RowPtr]()
                                {
                                    if (TSharedPtr<STheatreDetailsPanel> Self = WeakSelf.Pin())
                                    {
                                        Self->BeginEditTransaction(*RowPtr);
                                    }
                                });
                            PickerArgs.OnInteractivePickEnd = FSimpleDelegate::CreateLambda(
                                [WeakSelf]()
                                {
                                    if (TSharedPtr<STheatreDetailsPanel> Self = WeakSelf.Pin())
                                    {
                                        Self->EndEditTransaction();
                                    }
                                });
                            PickerArgs.ParentWidget = AsShared();

                            OpenColorPicker(PickerArgs);
                            return FReply::Handled();
                        })
                ]
            ]

            + SWidgetSwitcher::Slot()
            [
                SNew(STextBlock)
                .Text(NSLOCTEXT("Theatre", "TheatreDetailMultipleValues", "Multiple Values"))
                .Font(FieldFont)
                .ColorAndOpacity(MutedText)
            ];
    }

    if (Row.Row == ETheatreDetailRow::Vector2)
    {
        TSharedRef<SHorizontalBox> Fields = SNew(SHorizontalBox);

        for (int32 Channel = 0; Channel < 2; ++Channel)
        {
            const FText ChannelLabel = Row.ChannelLabels.IsValidIndex(Channel)
                ? Row.ChannelLabels[Channel]
                : FText::GetEmpty();

            Fields->AddSlot()
                .FillWidth(1.f)
                .Padding(Channel == 0 ? FMargin(0.f, 0.f, 3.f, 0.f) : FMargin(3.f, 0.f, 0.f, 0.f))
                [
                    SNew(SHorizontalBox)

                    + SHorizontalBox::Slot()
                    .AutoWidth()
                    .VAlign(VAlign_Center)
                    .Padding(FMargin(0.f, 0.f, 5.f, 0.f))
                    [
                        SNew(STextBlock)
                        .Text(ChannelLabel)
                        .Font(FieldFont)
                        .ColorAndOpacity(MutedText)
                    ]

                    + SHorizontalBox::Slot()
                    .FillWidth(1.f)
                    [
                        MakeScalarField(Row, Channel)
                    ]
                ];
        }

        return Fields;
    }

    if (Row.Row == ETheatreDetailRow::Scalar)
    {
        TSharedRef<SWidget> Field = MakeScalarField(Row, 0);

        if (!Row.UnitSuffix)
        {
            return Field;
        }

        return SNew(SHorizontalBox)

            + SHorizontalBox::Slot()
            .FillWidth(1.f)
            [
                Field
            ]

            + SHorizontalBox::Slot()
            .AutoWidth()
            .VAlign(VAlign_Center)
            .Padding(FMargin(6.f, 0.f, 2.f, 0.f))
            [
                SNew(STextBlock)
                .Text(this, &STheatreDetailsPanel::GetUnitSuffix, RowPtr)
                .Font(FieldFont)
                .ColorAndOpacity(MutedText)
            ];
    }

    // SVectorInputBox rather than SRotatorInputBox for the rotation row: the rotator exposes no
    // EditableTextBoxStyle or SpinBoxStyle argument, so its fields are locked to the engine's
    // NormalEditableTextBox and NumericEntrySpinBox and would render engine blue between a themed
    // Location and Scale. Both widgets build the same SNumericEntryBox per component, so this is the
    // same control - only the rotator's Roll/Pitch/Yaw tooltip naming has to be restated, which is
    // what the DisplayNames do (same AxisDisplayInfo call the rotator makes, so it stays
    // axis-display-config aware).
    const bool bIsRotator = Row.Row == ETheatreDetailRow::Rotator;

    return SNew(SVectorInputBox)
        .AllowSpin(true)
        .bColorAxisLabels(true)
        .XColor(AxisXColor).YColor(AxisYColor).ZColor(AxisZColor)
        .XDisplayName(bIsRotator ? AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::X) : FText::GetEmpty())
        .YDisplayName(bIsRotator ? AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::Y) : FText::GetEmpty())
        .ZDisplayName(bIsRotator ? AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::Z) : FText::GetEmpty())
        .EditableTextBoxStyle(&TransformInputStyle)
        .SpinBoxStyle(&TransformSpinBoxStyle)
        .Font(FieldFont)
        .IsEnabled(!Row.bReadOnly)
        .X(this, &STheatreDetailsPanel::ReadChannel, RowPtr, 0)
        .Y(this, &STheatreDetailsPanel::ReadChannel, RowPtr, 1)
        .Z(this, &STheatreDetailsPanel::ReadChannel, RowPtr, 2)
        .OnXChanged_Lambda([this, RowPtr](float NewValue) { DragChannel(*RowPtr, 0, NewValue); })
        .OnYChanged_Lambda([this, RowPtr](float NewValue) { DragChannel(*RowPtr, 1, NewValue); })
        .OnZChanged_Lambda([this, RowPtr](float NewValue) { DragChannel(*RowPtr, 2, NewValue); })
        .OnXCommitted_Lambda([this, RowPtr](float NewValue, ETextCommit::Type) { CommitChannel(*RowPtr, 0, NewValue); })
        .OnYCommitted_Lambda([this, RowPtr](float NewValue, ETextCommit::Type) { CommitChannel(*RowPtr, 1, NewValue); })
        .OnZCommitted_Lambda([this, RowPtr](float NewValue, ETextCommit::Type) { CommitChannel(*RowPtr, 2, NewValue); })
        .OnBeginSliderMovement_Lambda([this, RowPtr]() { BeginEditTransaction(*RowPtr); })
        .OnEndSliderMovement_Lambda([this](float) { EndEditTransaction(); })
        // Keeps the viewport redrawing while the spinner is dragged.
        .PreventThrottling(true);
}

TSharedRef<SWidget> STheatreDetailsPanel::MakeCategoryHeader(const FString& Title)
{
    // Unfilled: a heading is carried by weight and the rule under it, not by a plate. A filled bar
    // here would be the lightest thing in the panel and would read as a chip sitting on the body
    // rather than as a label introducing it.
    return SNew(SVerticalBox)

        + SVerticalBox::Slot()
        .AutoHeight()
        .Padding(FMargin(8.f, 8.f, 8.f, 4.f))
        [
            SNew(STextBlock)
            .Text(FText::FromString(Title))
            .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
            .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
        ]

        + SVerticalBox::Slot()
        .AutoHeight()
        [
            SNew(SSeparator)
            .Orientation(Orient_Horizontal)
            .Thickness(1.f)
            .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
        ];
}

// ─────────────────────────────────────────────────────────────────────────────
// MakePropertyRow
//
// Transparent row — inherits the dark background from the panel fill. A thin
// SSeparator below each row draws the divider.
// ─────────────────────────────────────────────────────────────────────────────
TSharedRef<SWidget> STheatreDetailsPanel::MakePropertyRow(const FText& Label,
                                                           TSharedRef<SWidget> ValueWidget)
{
    return SNew(SVerticalBox)

        // Row content
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SHorizontalBox)

            // Label — 30 %
            + SHorizontalBox::Slot()
            .FillWidth(0.3f)
            .VAlign(VAlign_Center)
            .Padding(FMargin(8.f, 3.f, 4.f, 3.f))
            [
                SNew(STextBlock)
                .Text(Label)
                .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
                .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
            ]

            // 1 px vertical rule separating label from value
            + SHorizontalBox::Slot()
            .AutoWidth()
            [
                SNew(SSeparator)
                .Orientation(Orient_Vertical)
                .Thickness(1.f)
                .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
            ]

            // Value — 70 %
            + SHorizontalBox::Slot()
            .FillWidth(0.7f)
            .VAlign(VAlign_Center)
            .Padding(FMargin(4.f, 2.f, 4.f, 2.f))
            [
                ValueWidget
            ]
        ]

        // 1 px horizontal rule below the row
        + SVerticalBox::Slot().AutoHeight()
        [
            SNew(SSeparator)
            .Orientation(Orient_Horizontal)
            .Thickness(1.f)
            .ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
        ];
}
