// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/SlateDelegates.h"
#include "Input/Reply.h"
#include "Layout/Margin.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Widgets/SWidget.h"

class SWindow;

/**
 * The Solve Mocap screens' look, from the design canvas (dark Theatre panels, violet accent). Shared by the Video,
 * Solve, Review screens and the cards.
 */
namespace TheatreMocapUi
{
	// Palette (canvas hexes).
	FLinearColor Hex(const TCHAR* InHex);
	inline FLinearColor Ground()      { return Hex(TEXT("#0B0C12")); }
	inline FLinearColor Panel()       { return Hex(TEXT("#101119")); }
	inline FLinearColor Dialog()      { return Hex(TEXT("#14151D")); }
	inline FLinearColor Field()       { return Hex(TEXT("#1B1D27")); }
	inline FLinearColor ButtonBg()    { return Hex(TEXT("#242736")); }
	inline FLinearColor Border()      { return Hex(TEXT("#2E3245")); }
	inline FLinearColor Divider()     { return Hex(TEXT("#1F2130")); }
	inline FLinearColor Accent()      { return Hex(TEXT("#8B5CF6")); }
	inline FLinearColor AccentSoft()  { return Hex(TEXT("#2E2650")); }
	inline FLinearColor AccentText()  { return Hex(TEXT("#B9A2FF")); }
	inline FLinearColor Text()        { return Hex(TEXT("#F2F3F7")); }
	inline FLinearColor Text2()       { return Hex(TEXT("#C9CBD3")); }
	inline FLinearColor Muted()       { return Hex(TEXT("#9AA1B0")); }
	inline FLinearColor Faint()       { return Hex(TEXT("#6B7280")); }
	inline FLinearColor Good()        { return Hex(TEXT("#4ADE80")); }
	inline FLinearColor GoodSoft()    { return Hex(TEXT("#1F3A2C")); }
	inline FLinearColor Bad()         { return Hex(TEXT("#F87171")); }
	inline FLinearColor BadBorder()   { return Hex(TEXT("#7F2A2A")); }
	inline FLinearColor Warn()        { return Hex(TEXT("#FBBF24")); }
	inline FLinearColor P1()          { return Hex(TEXT("#E0565B")); }
	inline FLinearColor P2()          { return Hex(TEXT("#3B82F6")); }

	FSlateFontInfo Font(int32 Size, bool bBold = false);
	FSlateFontInfo Mono(int32 Size);

	/** A rounded solid brush (kept alive for the module's lifetime). */
	const FSlateBrush* Rounded(const FLinearColor& Fill, float Radius = 6.f, const FLinearColor& Outline = FLinearColor::Transparent, float OutlineWidth = 0.f);

	enum class EButton : uint8 { Normal, Primary, Destructive, Ghost };

	TSharedRef<SWidget> MakeButton(const FText& Label, EButton Kind, FOnClicked OnClicked, TAttribute<bool> IsEnabled = true, float Height = 34.f);
	TSharedRef<SWidget> MakeSectionLabel(const FString& Label);
	TSharedRef<SWidget> MakeText(const TAttribute<FText>& InText, int32 Size = 12, const FLinearColor& Color = Text(), bool bBold = false, bool bWrap = false);
	/** "1 Video — 2 Solve — 3 Review" with Current highlighted and the earlier ones ticked. */
	TSharedRef<SWidget> MakeStepPills(int32 Current);

	/** The main frame window, or the active top-level one (file dialogs' parent; Minimise Theatre). */
	TSharedPtr<SWindow> GetParentWindow();

	/** Every Solve Mocap screen and card is this one size (user, 2026-11-05: "all the same size"). */
	constexpr float PanelWidth = 1160.f;
	constexpr float PanelHeight = 790.f;
}

/**
 * Where every Solve Mocap screen lives: INSIDE Theatre's own UI (user, 2026-11-05: not separate windows), on the
 * viewport service's topmost overlay. One fixed-size panel; a stack, so a card shows over the screen it belongs to and
 * closing it shows that screen again. A blocking entry dims Theatre behind it and takes every click; a non-blocking
 * one (Review) leaves the viewport usable.
 */
class FTheatreMocapPanelHost
{
public:
	enum class EPlacement : uint8 { Center, Left };

	static FTheatreMocapPanelHost& Get();

	/** Shows Content on top. Returns a token for Remove. */
	int32 Push(const TSharedRef<SWidget>& Content, bool bBlocking, EPlacement Placement = EPlacement::Center);
	/** Removes that entry (wherever it is in the stack); the one below shows again. */
	void Remove(int32 Token);
	/** Removes everything. */
	void Clear();
	bool IsEmpty() const { return Stack.IsEmpty(); }

	/** Cards register their buttons here (Theatre.Mocap.Card.Press). */
	void RegisterCardButtons(int32 Token, const TArray<FString>& Labels, TFunction<void(int32)> Press);
	/** Presses the button labelled Label on the top card, as a click. False if the top entry is not a card or has no such button. */
	bool PressTopCardButton(const FString& Label);
	bool Contains(int32 Token) const;

private:
	struct FEntry
	{
		int32 Token = 0;
		TSharedPtr<SWidget> Content;
		bool bBlocking = true;
		EPlacement Placement = EPlacement::Center;
	};
	void Refresh();

	TArray<FEntry> Stack;
	TMap<int32, TPair<TArray<FString>, TFunction<void(int32)>>> CardButtons;
	int32 NextToken = 1;
	TSharedPtr<class SBox> Frame;
	TSharedPtr<class SBox> Placer;
	TSharedPtr<class SWidget> Root;
	TSharedPtr<class SWindow> FallbackWindow;   // only when Theatre's viewport service is not there (plain editor)
	bool bMounted = false;
};

/** One C4 card: a title, a plain reason, optional facts and buttons, in the shared panel. */
struct FTheatreMocapCard
{
	enum class EKind : uint8 { Info, Warning, Error };
	struct FButton
	{
		FString Label;
		TheatreMocapUi::EButton Kind = TheatreMocapUi::EButton::Normal;
		bool bEnabled = true;
	};

	EKind Kind = EKind::Error;
	FString Title;
	FString Body;
	TArray<TPair<FString, FString>> Facts;
	FString Footnote;
	TArray<FButton> Buttons;

	/** Shows the card on top of the panel stack; OnChoice gets the clicked button's index. */
	void Show(TFunction<void(int32)> OnChoice = nullptr) const;
};
