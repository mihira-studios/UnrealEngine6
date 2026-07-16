#include "STheatreDetailsPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"

void STheatreDetailsPanel::Construct(const FArguments& InArgs)
{
    ActorName = InArgs._ActorName;
    Category = InArgs._Category;
    HierarchyPath = InArgs._HierarchyPath;
    
    LocationX = InArgs._LocationX;
    LocationY = InArgs._LocationY;
    LocationZ = InArgs._LocationZ;
    
    RotationRoll = InArgs._RotationRoll;
    RotationPitch = InArgs._RotationPitch;
    RotationYaw = InArgs._RotationYaw;
    
    ScaleX = InArgs._ScaleX;
    ScaleY = InArgs._ScaleY;
    ScaleZ = InArgs._ScaleZ;
    
    Brightness = InArgs._Brightness;
    
    TSharedRef<SWidget> LocationWidget =
        SNew(SVectorInputBox)
        .X(LocationX).Y(LocationY).Z(LocationZ)
        .AllowSpin(true)
        .bColorAxisLabels(true)
        .OnXCommitted(InArgs._OnLocationXCommitted)
        .OnYCommitted(InArgs._OnLocationYCommitted)
        .OnZCommitted(InArgs._OnLocationZCommitted)
		.OnXChanged(InArgs._OnLocationXChanged)
		.OnYChanged(InArgs._OnLocationYChanged)
		.OnZChanged(InArgs._OnLocationZChanged)
    	.OnBeginSliderMovement(InArgs._OnTransformBeginChange)
		.OnEndSliderMovement(InArgs._OnTransformEndChange);
    
    TSharedRef<SWidget> RotationWidget = 
        SNew(SRotatorInputBox)
        .Roll(RotationRoll).Pitch(RotationPitch).Yaw(RotationYaw)
        .bColorAxisLabels(true)
        .OnRollCommitted(InArgs._OnRotationRollCommitted)
        .OnPitchCommitted(InArgs._OnRotationPitchCommitted)
        .OnYawCommitted(InArgs._OnRotationYawCommitted)
    	.OnRollChanged(InArgs._OnRotationRollChanged)
		.OnPitchChanged(InArgs._OnRotationPitchChanged)
		.OnYawChanged(InArgs._OnRotationYawChanged)
    	.OnBeginSliderMovement(InArgs._OnTransformBeginChange)
		.OnEndSliderMovement(InArgs._OnTransformEndChange);
    
    TSharedRef<SWidget> ScaleWidget =
        SNew(SVectorInputBox)
        .X(ScaleX).Y(ScaleY).Z(ScaleZ)
        .AllowSpin(true)
        .bColorAxisLabels(true)
        .OnXCommitted(InArgs._OnScaleXCommitted)
        .OnYCommitted(InArgs._OnScaleYCommitted)
        .OnZCommitted(InArgs._OnScaleZCommitted)
    	.OnXChanged(InArgs._OnScaleXChanged)
		.OnYChanged(InArgs._OnScaleYChanged)
		.OnZChanged(InArgs._OnScaleZChanged)
    	.OnBeginSliderMovement(InArgs._OnTransformBeginChange)
		.OnEndSliderMovement(InArgs._OnTransformEndChange);
    
    TSharedRef<SWidget> BrightnessWidget =
        SNew(SNumericEntryBox<float>)
        .Value(Brightness)
        .AllowSpin(true)
        .OnValueCommitted(InArgs._OnBrightnessCommitted)
        .MinValue(0.f).MaxValue(100000.f)
        .MinSliderValue(0.f).MaxSliderValue(100000.f)
        .Delta(0.1f)
        .MinDesiredValueWidth(60.f)
        .EditableTextBoxStyle(FAppStyle::Get(), "NoBorder");
    
    ChildSlot
    [
        SNew(SBorder)
        .BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
        .Padding(0.f)
        [
            SNew(SVerticalBox)

            // ==============================================================	
            // HEADER (Pinned at top)
            // ==============================================================
            + SVerticalBox::Slot()
            .AutoHeight()
            [
                SNew(SBorder)
                .BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
                .Padding(FMargin(10.f, 5.f))
                [
                    SNew(STextBlock)
                    .Text(FText::FromString("Theatre Details"))
                    .Font(FAppStyle::GetFontStyle("PropertyWindow.BoldFont"))
                    .ColorAndOpacity(FLinearColor::White)
                ]
            ]

            // ==============================================================	
            // CONTENT (Scrollable)
            // ==============================================================
            + SVerticalBox::Slot()
            .FillHeight(1.0f)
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
                                .Font(FAppStyle::GetFontStyle("SmallText"))
                                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                            ]
                            +SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
                            [
                                SNew(STextBlock)
                                .Text(ActorName)
                                .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
                                .ColorAndOpacity(FSlateColor::UseForeground())
                            ]
                        ]

                        +SHorizontalBox::Slot()
                        .AutoWidth()
                        .VAlign(VAlign_Top)
                        .HAlign(HAlign_Right)
                        [
                            SNew(SVerticalBox)

                            +SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
                            [
                                SNew(STextBlock)
                                .Text(FText::FromString("CATEGORY"))
                                .Font(FAppStyle::GetFontStyle("SmallText"))
                                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                            ]

                            +SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f).HAlign(HAlign_Right)
                            [
                                SNew(STextBlock)
                                .Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
                                .ColorAndOpacity(FSlateColor::UseForeground())
                            ]
                        ]
                    ]
                    +SVerticalBox::Slot().AutoHeight().Padding(FMargin(8.f, 0.f, 8.f, 8.f))
                    [
                        SNew(SBox)
                        .MinDesiredHeight(80.f)
                        [
                            SNew(SBorder)
                            .BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
                            .Padding(FMargin(10.f, 8.f))
                            [
                                SNew(STextBlock)
                                .Text(HierarchyPath)
                                .Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
                                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
                                .AutoWrapText(true)
                            ]
                        ]
                    ]
                    // Thin separator between actor info and the first section header
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SSeparator)
                        .Orientation(Orient_Horizontal)
                        .Thickness(1.f)
                        .SeparatorImage(FAppStyle::GetBrush("Separator"))
                    ]

                    // ==============================================================
                    // TRANSFORM
                    // ==============================================================
                    + SVerticalBox::Slot().AutoHeight()
                    [ MakeCategoryHeader("Transform") ]

                    + SVerticalBox::Slot().AutoHeight()
                    [ MakePropertyRow(FText::FromString("Location"), LocationWidget) ]

                    + SVerticalBox::Slot().AutoHeight()
                    [ MakePropertyRow(FText::FromString("Rotation"), RotationWidget) ]

                    + SVerticalBox::Slot().AutoHeight()
                    [ MakePropertyRow(FText::FromString("Scale"), ScaleWidget) ]

                    // ==============================================================
                    // ACTIONS
                    // ==============================================================
                    + SVerticalBox::Slot().AutoHeight()
                    [ MakeCategoryHeader("Actions") ]

                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            // Thin top separator to visually open the section
                            SNew(SSeparator)
                            .Orientation(Orient_Horizontal)
                            .Thickness(1.f)
                            .SeparatorImage(FAppStyle::GetBrush("Separator"))
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SHorizontalBox)
                            // Indent matches the label column
                            + SHorizontalBox::Slot().AutoWidth().Padding(FMargin(8.f, 4.f, 4.f, 4.f))
                            [ MakeDetailButton(FText::FromString("Control"), InArgs._OnControlClicked) ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.f, 4.f, 4.f, 4.f))
                            [ MakeDetailButton(FText::FromString("Track"),   InArgs._OnTrackClicked)   ]
                            + SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.f, 4.f, 0.f, 4.f))
                            [ MakeDetailButton(FText::FromString("Refresh"), InArgs._OnRefreshClicked) ]
                        ]
                        + SVerticalBox::Slot().AutoHeight()
                        [
                            SNew(SSeparator)
                            .Orientation(Orient_Horizontal)
                            .Thickness(1.f)
                            .SeparatorImage(FAppStyle::GetBrush("Separator"))
                        ]
                    ]

                    // ==============================================================
                    // PROPERTIES
                    // ==============================================================
                    + SVerticalBox::Slot().AutoHeight()
                    [ MakeCategoryHeader("Properties") ]

                    + SVerticalBox::Slot().AutoHeight()
                    [ MakePropertyRow(FText::FromString("Brightness"), BrightnessWidget) ]
                ]
            ]
        ]
    ];
    
}

TSharedRef<SWidget> STheatreDetailsPanel::MakeCategoryHeader(const FString& Title)
{
    return SNew(SBorder)
        .BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
        .Padding(FMargin(6.f, 4.f))
        [
            SNew(STextBlock)
            .Text(FText::FromString(Title))
            .Font(FAppStyle::GetFontStyle("PropertyWindow.BoldFont"))
            .ColorAndOpacity(FLinearColor::White)
        ];
}

// ─────────────────────────────────────────────────────────────────────────────
// MakePropertyRow
//
// Transparent row — inherits the dark background from ToolPanel.GroupBorder.
// A thin SSeparator below each row replaces the CategoryBottom brush divider
// (which was also causing white rendering issues).
// ─────────────────────────────────────────────────────────────────────────────
TSharedRef<SWidget> STheatreDetailsPanel::MakePropertyRow(const FText& Label,
                                                           TSharedRef<SWidget> ValueWidget,
                                                           bool /*bIsLastRow*/)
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
                .Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
                .ColorAndOpacity(FSlateColor::UseSubduedForeground())
            ]

            // 1 px vertical rule separating label from value
            + SHorizontalBox::Slot()
            .AutoWidth()
            [
                SNew(SSeparator)
                .Orientation(Orient_Vertical)
                .Thickness(1.f)
                .SeparatorImage(FAppStyle::GetBrush("Separator"))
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
            .SeparatorImage(FAppStyle::GetBrush("Separator"))
        ];
}

// ─────────────────────────────────────────────────────────────────────────────
// MakeDetailButton  –  FlatButton: dark bg, subtle hover, no white fill
// ─────────────────────────────────────────────────────────────────────────────
TSharedRef<SWidget> STheatreDetailsPanel::MakeDetailButton(
    const FText& Label, FSimpleDelegate Callback)
{
    return SNew(SButton)
        .ButtonStyle(FAppStyle::Get(), "FlatButton")
        .OnClicked_Lambda([Callback]()
        {
            Callback.ExecuteIfBound();
            return FReply::Handled();
        })
        .ContentPadding(FMargin(8.f, 3.f))
        [
            SNew(STextBlock)
            .Text(Label)
            .Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
            .ColorAndOpacity(FSlateColor::UseForeground())
        ];
}
