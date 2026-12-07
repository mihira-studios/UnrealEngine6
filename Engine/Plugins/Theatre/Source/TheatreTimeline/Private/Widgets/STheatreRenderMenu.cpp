// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreRenderMenu.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreDetailTooltip.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreToggleSwitch.h"

#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreRenderMenu"

namespace TheatreRenderMenuStyles
{
	/** Card content width; the STheatreMenuCard look, wider for the folder path. */
	constexpr float Width = 340.f;
	/** Inset around the content (STheatreMenuCard's CardPadding). */
	constexpr float CardPadding = 12.f;
	/** Space above each section label. */
	constexpr float SectionGap = 12.f;
	/** Hover pill of a pass row (STheatreMenuCard's RowRadius). */
	constexpr float RowRadius = 8.f;
}

void STheatreRenderMenu::Construct(const FArguments& InArgs)
{
	Settings = InArgs._Settings.IsValid() ? InArgs._Settings : MakeShared<FTheatreRenderRequest>();
	DefaultFolder = InArgs._DefaultFolder;
	OnBrowseFolder = InArgs._OnBrowseFolder;
	OnSettingsChanged = InArgs._OnSettingsChanged;
	OnRender = InArgs._OnRender;

	const ISlateStyle& Style = FTheatreAppStyle::Get();
	RowStyle = FTheatreAppStyle::MakeFlatButtonStyle(Style.GetColor("Theatre.Colours.ButtonDefault"), TheatreRenderMenuStyles::RowRadius);
	FolderStyle = FTheatreAppStyle::MakeRoundedInputStyle(Style.GetColor("Theatre.Colours.InputDefault"), FTheatreAppStyle::InputCornerRadius, FMargin(8.f, 5.f));

	using namespace TheatreRenderMenuStyles;
	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox)
		// Title + what Render does.
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.Font(Style.GetFontStyle("Theatre.Font.Heading"))
			.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextPrimary")))
			.Text(InArgs._Title)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextMuted")))
			.WrapTextAt(Width)	// fixed, not AutoWrapText: the host measures the card before it is shown
			.Text(InArgs._Subtitle)
		]

		// Format: EXR | PNG pills.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, SectionGap, 0.f, 6.f)
		[
			MakeSectionLabel(LOCTEXT("Format", "Format"))
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(STheatreToggleSwitch)
			.SegmentWidth(80.f)
			.Height(30.f)
			.CornerRadius(15.f)
			.IsFocusable(false)
			.LeftLabel(LOCTEXT("Exr", "EXR"))
			.RightLabel(LOCTEXT("Png", "PNG"))
			.bRightActive(Settings->Format == ETheatreRenderImageFormat::Png)
			.OnSwitched_Lambda([this](bool bPng)
			{
				Settings->Format = bPng ? ETheatreRenderImageFormat::Png : ETheatreRenderImageFormat::Exr;
				Changed();
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextMuted")))
			.WrapTextAt(Width)
			.Text_Lambda([this]()
			{
				return Settings->Format == ETheatreRenderImageFormat::Png
					? LOCTEXT("PngHint", "Each pass as its own PNG sequence in png/<pass>/.")
					: LOCTEXT("ExrHint", "One multi-layer EXR per frame, holding every selected pass.");
			})
		]

		// Passes.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, SectionGap, 0.f, 4.f)
		[
			MakeSectionLabel(LOCTEXT("Passes", "Passes"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakePassRow(ETheatreRenderPass::Beauty, LOCTEXT("Beauty", "Beauty"), LOCTEXT("BeautyHint", "The lit image"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakePassRow(ETheatreRenderPass::Depth, LOCTEXT("Depth", "Depth"), LOCTEXT("DepthHint", "Distance in cm, plus a viewable preview"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakePassRow(ETheatreRenderPass::Normal, LOCTEXT("Normal", "Normal"), LOCTEXT("NormalHint", "Surface normals"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakePassRow(ETheatreRenderPass::Mattes, LOCTEXT("Mattes", "Tag mattes"), LOCTEXT("MattesHint", "One matte per colour tag"))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.Warning")))
			.Text(LOCTEXT("NoPass", "Select at least one pass to render."))
			.Visibility_Lambda([this]() { return HasAnyPass() ? EVisibility::Collapsed : EVisibility::Visible; })
		]

		// Output folder.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, SectionGap, 0.f, 6.f)
		[
			MakeSectionLabel(LOCTEXT("ExportTo", "Export to"))
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(SEditableTextBox)
				.Style(&FolderStyle)
				.Font(Style.GetFontStyle("Theatre.Font.Small"))
				.Text(this, &STheatreRenderMenu::GetFolderText)
				.HintText(LOCTEXT("FolderHint", "The project's renders folder"))
				.ToolTip(STheatreDetailTooltip::MakeText(TAttribute<FText>::CreateSP(this, &STheatreRenderMenu::GetFolderText)))
				.OnTextCommitted_Lambda([this](const FText& NewText, ETextCommit::Type)
				{
					FString Folder = NewText.ToString().TrimStartAndEnd();
					FPaths::NormalizeDirectoryName(Folder);
					FString Default = DefaultFolder;
					FPaths::NormalizeDirectoryName(Default);
					Settings->OutputFolder = Folder.Equals(Default, ESearchCase::IgnoreCase) ? FString() : Folder;
					Changed();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f, 0.f, 0.f)
			[
				SNew(STheatreIconButton)
				.Width(0.f)
				.Height(28.f)
				.CornerRadius(14.f)
				.IsFocusable(false)
				.Label(LOCTEXT("Browse", "Browse..."))
				.ToolTip(STheatreDetailTooltip::MakeText(LOCTEXT("BrowseTip", "Choose the folder the render is written to.")))
				.OnClicked_Lambda([this]()
				{
					OnBrowseFolder.ExecuteIfBound();
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(Style.GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextMuted")))
				.WrapTextAt(Width - 110.f)	// leaves room for "Use default"
				.Text(LOCTEXT("FolderLayout", "Each shot goes to <folder>/<sequence>/<shot>/v###."))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f, 0.f, 0.f)
			[
				SNew(STheatreIconButton)
				.Width(0.f)
				.Height(24.f)
				.CornerRadius(12.f)
				.bFlat(true)
				.IsFocusable(false)
				.Label(LOCTEXT("UseDefault", "Use default"))
				.ToolTip(STheatreDetailTooltip::MakeText(LOCTEXT("UseDefaultTip", "Write to the project's own renders folder again.")))
				.Visibility_Lambda([this]() { return Settings->OutputFolder.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				.OnClicked_Lambda([this]()
				{
					Settings->OutputFolder.Empty();
					Changed();
					return FReply::Handled();
				})
			]
		]

		// Render.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, SectionGap + 4.f, 0.f, 0.f)
		[
			SNew(SBox)
			.IsEnabled_Lambda([this]() { return HasAnyPass(); })
			[
				SNew(STheatreIconButton)
				.Width(Width)
				.Height(34.f)
				.CornerRadius(17.f)
				.IsFocusable(false)
				.DefaultBtnColor(Style.GetColor("Theatre.Colours.Accent"))
				.Icon(Style.GetBrush("Theatre.Icons.Filmstrip"))
				.IconSize(16.f)
				.Label(LOCTEXT("Render", "Render"))
				.OnClicked_Lambda([this]()
				{
					if (HasAnyPass())
					{
						OnRender.ExecuteIfBound();
					}
					return FReply::Handled();
				})
			]
		];

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(Style.GetBrush("Theatre.Toast.Background"))
		.Padding(FMargin(CardPadding))
		[
			SNew(SBox)
			.WidthOverride(Width)
			[
				Content
			]
		]
	];
}

TSharedRef<SWidget> STheatreRenderMenu::MakeSectionLabel(const FText& Label) const
{
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	return SNew(STextBlock)
		.Font(Style.GetFontStyle("Theatre.Font.Label"))
		.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextSecondary")))
		.Text(Label);
}

TSharedRef<SWidget> STheatreRenderMenu::MakePassRow(ETheatreRenderPass Pass, const FText& Label, const FText& Hint)
{
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	const auto Toggle = [this, Pass]()
	{
		Settings->Passes ^= Pass;
		Changed();
	};
	// The whole row toggles (a hover pill, as in STheatreMenuCard), not just the box.
	return SNew(SButton)
		.ButtonStyle(&RowStyle)
		.ContentPadding(FMargin(4.f, 3.f))
		.IsFocusable(false)
		.OnClicked_Lambda([Toggle]() { Toggle(); return FReply::Handled(); })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SCheckBox)
				.IsFocusable(false)
				.IsChecked_Lambda([this, Pass]() { return EnumHasAnyFlags(Settings->Passes, Pass) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Toggle](ECheckBoxState) { Toggle(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(STextBlock)
				.Font(Style.GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextPrimary")))
				.Text(Label)
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(Style.GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(Style.GetColor("Theatre.Colours.TextMuted")))
				.Text(Hint)
			]
		];
}

bool STheatreRenderMenu::HasAnyPass() const
{
	return EnumHasAnyFlags(Settings->Passes, ETheatreRenderPass::All);
}

FText STheatreRenderMenu::GetFolderText() const
{
	return FText::FromString(Settings->OutputFolder.IsEmpty() ? DefaultFolder : Settings->OutputFolder);
}

void STheatreRenderMenu::Changed() const
{
	OnSettingsChanged.ExecuteIfBound();
}

#undef LOCTEXT_NAMESPACE
