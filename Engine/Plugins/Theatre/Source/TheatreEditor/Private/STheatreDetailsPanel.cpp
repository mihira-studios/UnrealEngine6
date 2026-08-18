#include "STheatreDetailsPanel.h"
#include "Misc/AxisDisplayInfo.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/STheatreSubHeaderStrip.h"
#include "FTheatreAppStyle.h"

void STheatreDetailsPanel::Construct(const FArguments& InArgs)
{
    ActorName = InArgs._ActorName;

    LocationX = InArgs._LocationX;
    LocationY = InArgs._LocationY;
    LocationZ = InArgs._LocationZ;

    RotationRoll = InArgs._RotationRoll;
    RotationPitch = InArgs._RotationPitch;
    RotationYaw = InArgs._RotationYaw;

    ScaleX = InArgs._ScaleX;
    ScaleY = InArgs._ScaleY;
    ScaleZ = InArgs._ScaleZ;

    // The two halves of a numeric field: the spin box it rests as, and the editable text box it
    // swaps to on click. Both carry InputCornerRadius so the silhouette does not change between them.
    TransformInputStyle = FTheatreAppStyle::MakeRoundedInputStyle(
        FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"),
        FTheatreAppStyle::InputCornerRadius,
        FMargin(7.f, 2.5f));
    TransformSpinBoxStyle = FTheatreAppStyle::Get().GetWidgetStyle<FSpinBoxStyle>("Theatre.SpinBox");

    const FSlateFontInfo FieldFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body");
    const FLinearColor AxisXColor  = FTheatreAppStyle::Get().GetColor("Theatre.Colours.AxisX");
    const FLinearColor AxisYColor  = FTheatreAppStyle::Get().GetColor("Theatre.Colours.AxisY");
    const FLinearColor AxisZColor  = FTheatreAppStyle::Get().GetColor("Theatre.Colours.AxisZ");

    TSharedRef<SWidget> LocationWidget =
        SNew(SVectorInputBox)
        .X(LocationX).Y(LocationY).Z(LocationZ)
        .AllowSpin(true)
        .bColorAxisLabels(true)
        .XColor(AxisXColor).YColor(AxisYColor).ZColor(AxisZColor)
        .EditableTextBoxStyle(&TransformInputStyle)
        .SpinBoxStyle(&TransformSpinBoxStyle)
        .Font(FieldFont)
        .OnXCommitted(InArgs._OnLocationXCommitted)
        .OnYCommitted(InArgs._OnLocationYCommitted)
        .OnZCommitted(InArgs._OnLocationZCommitted)
		.OnXChanged(InArgs._OnLocationXChanged)
		.OnYChanged(InArgs._OnLocationYChanged)
		.OnZChanged(InArgs._OnLocationZChanged)
    	.OnBeginSliderMovement(InArgs._OnTransformBeginChange)
		.OnEndSliderMovement(InArgs._OnTransformEndChange)
    	// Keeps the viewport redrawing while the spinner is dragged.
		.PreventThrottling(true);

    // SVectorInputBox rather than SRotatorInputBox: the rotator exposes no EditableTextBoxStyle or
    // SpinBoxStyle argument, so its fields are locked to the engine's NormalEditableTextBox and
    // NumericEntrySpinBox and would render engine blue between a themed Location and Scale. Both
    // widgets build the same SNumericEntryBox per component, so this is the same control - only the
    // rotator's Roll/Pitch/Yaw tooltip naming has to be restated, which is what the DisplayNames do
    // (same AxisDisplayInfo call the rotator makes, so it stays axis-display-config aware).
    TSharedRef<SWidget> RotationWidget =
        SNew(SVectorInputBox)
        .X(RotationRoll).Y(RotationPitch).Z(RotationYaw)
        .AllowSpin(true)
        .bColorAxisLabels(true)
        .XColor(AxisXColor).YColor(AxisYColor).ZColor(AxisZColor)
        .XDisplayName(AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::X))
        .YDisplayName(AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::Y))
        .ZDisplayName(AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::Z))
        .EditableTextBoxStyle(&TransformInputStyle)
        .SpinBoxStyle(&TransformSpinBoxStyle)
        .Font(FieldFont)
        .OnXCommitted(InArgs._OnRotationRollCommitted)
        .OnYCommitted(InArgs._OnRotationPitchCommitted)
        .OnZCommitted(InArgs._OnRotationYawCommitted)
    	.OnXChanged(InArgs._OnRotationRollChanged)
		.OnYChanged(InArgs._OnRotationPitchChanged)
		.OnZChanged(InArgs._OnRotationYawChanged)
    	.OnBeginSliderMovement(InArgs._OnTransformBeginChange)
		.OnEndSliderMovement(InArgs._OnTransformEndChange)
		.PreventThrottling(true);

    TSharedRef<SWidget> ScaleWidget =
        SNew(SVectorInputBox)
        .X(ScaleX).Y(ScaleY).Z(ScaleZ)
        .AllowSpin(true)
        .bColorAxisLabels(true)
        .XColor(AxisXColor).YColor(AxisYColor).ZColor(AxisZColor)
        .EditableTextBoxStyle(&TransformInputStyle)
        .SpinBoxStyle(&TransformSpinBoxStyle)
        .Font(FieldFont)
        .OnXCommitted(InArgs._OnScaleXCommitted)
        .OnYCommitted(InArgs._OnScaleYCommitted)
        .OnZCommitted(InArgs._OnScaleZCommitted)
    	.OnXChanged(InArgs._OnScaleXChanged)
		.OnYChanged(InArgs._OnScaleYChanged)
		.OnZChanged(InArgs._OnScaleZChanged)
    	.OnBeginSliderMovement(InArgs._OnTransformBeginChange)
		.OnEndSliderMovement(InArgs._OnTransformEndChange)
		.PreventThrottling(true);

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
                        // TRANSFORM
                        // ==============================================================
                        + SVerticalBox::Slot().AutoHeight()
                        [ MakeCategoryHeader("TRANSFORM") ]

                        + SVerticalBox::Slot().AutoHeight()
                        [ MakePropertyRow(FText::FromString("Location"), LocationWidget) ]

                        + SVerticalBox::Slot().AutoHeight()
                        [ MakePropertyRow(FText::FromString("Rotation"), RotationWidget) ]

                        + SVerticalBox::Slot().AutoHeight()
                        [ MakePropertyRow(FText::FromString("Scale"), ScaleWidget) ]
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
