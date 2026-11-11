// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/TheatreMocapUi.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SOverlay.h"
#include "Styling/AppStyle.h"
#include "ITheatreViewportService.h"

namespace TheatreMocapUi
{
	FLinearColor Hex(const TCHAR* InHex)
	{
		return FLinearColor(FColor::FromHex(InHex));
	}

	FSlateFontInfo Font(int32 Size, bool bBold)
	{
		return FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size);
	}

	FSlateFontInfo Mono(int32 Size)
	{
		return FCoreStyle::GetDefaultFontStyle("Mono", Size);
	}

	const FSlateBrush* Rounded(const FLinearColor& Fill, float Radius, const FLinearColor& Outline, float OutlineWidth)
	{
		static TMap<FString, TUniquePtr<FSlateBrush>> Brushes;
		const FString Key = FString::Printf(TEXT("%s|%.1f|%s|%.1f"), *Fill.ToString(), Radius, *Outline.ToString(), OutlineWidth);
		if (const TUniquePtr<FSlateBrush>* Found = Brushes.Find(Key))
		{
			return Found->Get();
		}
		TUniquePtr<FSlateBrush> Brush = MakeUnique<FSlateRoundedBoxBrush>(Fill, Radius, Outline, OutlineWidth);
		const FSlateBrush* Raw = Brush.Get();
		Brushes.Add(Key, MoveTemp(Brush));
		return Raw;
	}

	static const FButtonStyle& ButtonStyleFor(EButton Kind)
	{
		static TMap<uint8, FButtonStyle> Styles;
		if (const FButtonStyle* Found = Styles.Find(static_cast<uint8>(Kind)))
		{
			return *Found;
		}
		FLinearColor Fill, Hover, Line = FLinearColor::Transparent;
		switch (Kind)
		{
		case EButton::Primary:     Fill = Accent(); Hover = Hex(TEXT("#9D74F8")); break;
		case EButton::Destructive: Fill = FLinearColor::Transparent; Hover = Hex(TEXT("#2A1518")); Line = BadBorder(); break;
		case EButton::Ghost:       Fill = FLinearColor::Transparent; Hover = Field(); break;
		default:                   Fill = ButtonBg(); Hover = Hex(TEXT("#2E3245")); break;
		}
		const float Width = Line.A > 0.f ? 1.f : 0.f;
		FButtonStyle Style;
		Style.SetNormal(FSlateRoundedBoxBrush(Fill, 6.f, Line, Width));
		Style.SetHovered(FSlateRoundedBoxBrush(Hover, 6.f, Line, Width));
		Style.SetPressed(FSlateRoundedBoxBrush(Hover, 6.f, Line, Width));
		Style.SetDisabled(FSlateRoundedBoxBrush(Fill * FLinearColor(1, 1, 1, 0.4f), 6.f, Line, Width));
		Style.SetNormalPadding(FMargin(0));
		Style.SetPressedPadding(FMargin(0));
		return Styles.Add(static_cast<uint8>(Kind), Style);
	}

	TSharedRef<SWidget> MakeButton(const FText& Label, EButton Kind, FOnClicked OnClicked, TAttribute<bool> IsEnabled, float Height)
	{
		const FLinearColor TextColor = Kind == EButton::Primary ? FLinearColor::White : Kind == EButton::Destructive ? Bad() : Text();
		return SNew(SBox)
			.HeightOverride(Height)
			[
				SNew(SButton)
				.ButtonStyle(&ButtonStyleFor(Kind))
				.IsEnabled(IsEnabled)
				.OnClicked(OnClicked)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				.ContentPadding(FMargin(14.f, 0.f))
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(Font(11, Kind == EButton::Primary))
					.ColorAndOpacity(TextColor)
				]
			];
	}

	TSharedRef<SWidget> MakeSectionLabel(const FString& Label)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Label))
			.Font(Font(9, true))
			.ColorAndOpacity(Muted());
	}

	TSharedRef<SWidget> MakeText(const TAttribute<FText>& InText, int32 Size, const FLinearColor& Color, bool bBold, bool bWrap)
	{
		return SNew(STextBlock)
			.Text(InText)
			.Font(Font(Size, bBold))
			.ColorAndOpacity(Color)
			.AutoWrapText(bWrap);
	}

	TSharedRef<SWidget> MakeStepPills(int32 Current)
	{
		static const TCHAR* Names[] = { TEXT("Video"), TEXT("Solve"), TEXT("Review") };
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const int32 Step = Index + 1;
			const bool bDone = Step < Current;
			const bool bNow = Step == Current;
			if (Index > 0)
			{
				Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f)
				[
					SNew(SBox).WidthOverride(16.f).HeightOverride(1.f)
					[
						SNew(SBorder).BorderImage(Rounded(Border(), 0.f))
					]
				];
			}
			const FLinearColor Fill = bNow ? Accent() : bDone ? GoodSoft() : Field();
			const FLinearColor Fore = bNow ? FLinearColor::White : bDone ? Good() : Muted();
			const FString Label = bDone ? FString::Printf(TEXT("✓ %s"), Names[Index]) : FString::Printf(TEXT("%d %s"), Step, Names[Index]);
			Row->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBorder)
				.BorderImage(Rounded(Fill, 13.f))
				.Padding(FMargin(10.f, 4.f))
				[
					SNew(STextBlock).Text(FText::FromString(Label)).Font(Font(10, bNow)).ColorAndOpacity(Fore)
				]
			];
		}
		return Row;
	}

	TSharedPtr<SWindow> GetParentWindow()
	{
		if (TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow())
		{
			return Root;
		}
		return FSlateApplication::Get().GetActiveTopLevelWindow();
	}
}

// ---- The panel host ---------------------------------------------------------------------------------------------------

FTheatreMocapPanelHost& FTheatreMocapPanelHost::Get()
{
	static FTheatreMocapPanelHost Host;
	return Host;
}

bool FTheatreMocapPanelHost::Contains(int32 Token) const
{
	return Stack.ContainsByPredicate([Token](const FEntry& E) { return E.Token == Token; });
}

int32 FTheatreMocapPanelHost::Push(const TSharedRef<SWidget>& Content, bool bBlocking, EPlacement Placement)
{
	FEntry Entry;
	Entry.Token = NextToken++;
	Entry.Content = Content;
	Entry.bBlocking = bBlocking;
	Entry.Placement = Placement;
	Stack.Add(Entry);
	Refresh();
	return Entry.Token;
}

void FTheatreMocapPanelHost::Remove(int32 Token)
{
	CardButtons.Remove(Token);
	const int32 Removed = Stack.RemoveAll([Token](const FEntry& E) { return E.Token == Token; });
	if (Removed > 0)
	{
		Refresh();
	}
}

void FTheatreMocapPanelHost::RegisterCardButtons(int32 Token, const TArray<FString>& Labels, TFunction<void(int32)> Press)
{
	CardButtons.Add(Token, TPair<TArray<FString>, TFunction<void(int32)>>(Labels, MoveTemp(Press)));
}

bool FTheatreMocapPanelHost::PressTopCardButton(const FString& Label)
{
	if (Stack.IsEmpty())
	{
		return false;
	}
	const int32 Token = Stack.Last().Token;
	const TPair<TArray<FString>, TFunction<void(int32)>>* Card = CardButtons.Find(Token);
	if (!Card)
	{
		return false;
	}
	const int32 Index = Card->Key.IndexOfByPredicate([&](const FString& L) { return L.Equals(Label, ESearchCase::IgnoreCase); });
	if (Index == INDEX_NONE)
	{
		return false;
	}
	TFunction<void(int32)> Press = Card->Value;
	Press(Index);
	return true;
}

void FTheatreMocapPanelHost::Clear()
{
	Stack.Reset();
	Refresh();
}

void FTheatreMocapPanelHost::Refresh()
{
	using namespace TheatreMocapUi;
	ITheatreViewportService* Service = GetTheatreViewportService();

	if (Stack.IsEmpty())
	{
		if (bMounted && Root.IsValid() && Service)
		{
			Service->RemoveTopmostOverlay(Root.ToSharedRef());
		}
		if (FallbackWindow.IsValid())
		{
			FallbackWindow->RequestDestroyWindow();
			FallbackWindow.Reset();
		}
		bMounted = false;
		Root.Reset();
		Frame.Reset();
		Placer.Reset();
		return;
	}

	const FEntry& Top = Stack.Last();
	if (!Root.IsValid())
	{
		// Backdrop (dims and swallows clicks while the top entry is blocking) + the one fixed-size frame.
		Root = SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
				.BorderBackgroundColor_Lambda([this]() { return FSlateColor(!Stack.IsEmpty() && Stack.Last().bBlocking ? Ground() * FLinearColor(1, 1, 1, 0.62f) : FLinearColor::Transparent); })
				.Visibility_Lambda([this]() { return !Stack.IsEmpty() && Stack.Last().bBlocking ? EVisibility::Visible : EVisibility::HitTestInvisible; })
			]
			+ SOverlay::Slot()
			[
				SAssignNew(Placer, SBox)
				.VAlign(VAlign_Center)
				[
					SAssignNew(Frame, SBox)
					.WidthOverride(PanelWidth)
					.HeightOverride(PanelHeight)
				]
			];
	}
	const bool bLeft = Top.Placement == EPlacement::Left;
	Placer->SetHAlign(bLeft ? HAlign_Left : HAlign_Center);
	Placer->SetPadding(bLeft ? FMargin(24.f, 0.f, 0.f, 0.f) : FMargin(0.f));
	Frame->SetContent(
		SNew(SBorder)
		.BorderImage(Rounded(Dialog(), 10.f, Border(), 1.f))
		.Padding(1.f)
		[
			Top.Content.ToSharedRef()
		]);

	if (!bMounted)
	{
		if (Service)
		{
			Service->AddTopmostOverlay(Root.ToSharedRef());
		}
		else
		{
			// Plain editor (no Theatre shell): a window of the same size.
			FallbackWindow = SNew(SWindow)
				.Title(FText::FromString(TEXT("Solve Mocap")))
				.ClientSize(FVector2D(PanelWidth, PanelHeight))
				.SizingRule(ESizingRule::FixedSize)
				.AutoCenter(EAutoCenter::PreferredWorkArea);
			FallbackWindow->SetContent(Frame.ToSharedRef());
			if (TSharedPtr<SWindow> Parent = GetParentWindow())
			{
				FSlateApplication::Get().AddWindowAsNativeChild(FallbackWindow.ToSharedRef(), Parent.ToSharedRef());
			}
			else
			{
				FSlateApplication::Get().AddWindow(FallbackWindow.ToSharedRef());
			}
		}
		bMounted = true;
	}
}

// ---- Cards -----------------------------------------------------------------------------------------------------------

void FTheatreMocapCard::Show(TFunction<void(int32)> OnChoice) const
{
	using namespace TheatreMocapUi;

	const FLinearColor Mark = Kind == EKind::Error ? Bad() : Kind == EKind::Warning ? Warn() : AccentText();
	TSharedRef<int32> Token = MakeShared<int32>(0);

	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
	Content->AddSlot().AutoHeight()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
		[
			SNew(SBorder)
			.BorderImage(Rounded(Mark * FLinearColor(1, 1, 1, 0.18f), 14.f))
			.Padding(FMargin(11.f, 4.f))
			[
				SNew(STextBlock).Text(FText::FromString(Kind == EKind::Info ? TEXT("i") : TEXT("!"))).Font(Font(14, true)).ColorAndOpacity(Mark)
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			MakeText(FText::FromString(Title), 18, Text(), true, true)
		]
	];
	if (!Body.IsEmpty())
	{
		Content->AddSlot().AutoHeight().Padding(0.f, 16.f, 0.f, 0.f)
		[
			MakeText(FText::FromString(Body), 12, Text2(), false, true)
		];
	}
	if (!Facts.IsEmpty())
	{
		TSharedRef<SVerticalBox> FactBox = SNew(SVerticalBox);
		for (const TPair<FString, FString>& Fact : Facts)
		{
			FactBox->AddSlot().AutoHeight().Padding(0.f, 3.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)[MakeText(FText::FromString(Fact.Key), 12, Muted())]
				+ SHorizontalBox::Slot().AutoWidth()[MakeText(FText::FromString(Fact.Value), 12, Text(), true)]
			];
		}
		Content->AddSlot().AutoHeight().Padding(0.f, 18.f, 0.f, 0.f)
		[
			SNew(SBox).MaxDesiredWidth(620.f)
			[
				SNew(SBorder).BorderImage(Rounded(Field(), 6.f)).Padding(FMargin(14.f, 10.f))[FactBox]
			]
		];
	}
	if (!Footnote.IsEmpty())
	{
		Content->AddSlot().AutoHeight().Padding(0.f, 14.f, 0.f, 0.f)
		[
			MakeText(FText::FromString(Footnote), 11, Muted(), false, true)
		];
	}
	Content->AddSlot().FillHeight(1.f)[SNullWidget::NullWidget];

	TSharedRef<SHorizontalBox> ButtonRow = SNew(SHorizontalBox);
	ButtonRow->AddSlot().FillWidth(1.f)[SNullWidget::NullWidget];
	for (int32 Index = 0; Index < Buttons.Num(); ++Index)
	{
		const FButton& Button = Buttons[Index];
		ButtonRow->AddSlot().AutoWidth().Padding(10.f, 0.f, 0.f, 0.f)
		[
			MakeButton(FText::FromString(Button.Label), Button.Kind, FOnClicked::CreateLambda([Token, Index, OnChoice]()
			{
				FTheatreMocapPanelHost::Get().Remove(*Token);
				if (OnChoice)
				{
					OnChoice(Index);
				}
				return FReply::Handled();
			}), Button.bEnabled, 38.f)
		];
	}
	Content->AddSlot().AutoHeight()[ButtonRow];

	// The same panel as every screen: the card's content sits at the top, its buttons at the bottom right.
	TArray<FString> Labels;
	for (const FButton& Button : Buttons)
	{
		Labels.Add(Button.bEnabled ? Button.Label : FString());   // a disabled button cannot be pressed
	}
	*Token = FTheatreMocapPanelHost::Get().Push(
		SNew(SBorder)
		.BorderImage(Rounded(Dialog(), 10.f))
		.Padding(FMargin(48.f, 44.f))
		[
			SNew(SBox).MaxDesiredWidth(760.f).HAlign(HAlign_Fill)
			[
				Content
			]
		], /*bBlocking*/ true);
	FTheatreMocapPanelHost::Get().RegisterCardButtons(*Token, Labels, [Token, OnChoice](int32 Index)
	{
		FTheatreMocapPanelHost::Get().Remove(*Token);
		if (OnChoice)
		{
			OnChoice(Index);
		}
	});
}
