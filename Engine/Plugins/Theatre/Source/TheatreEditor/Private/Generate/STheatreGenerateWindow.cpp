// Copyright Mihira Visual Labs Pvt Ltd.

#include "Generate/STheatreGenerateWindow.h"

#include "Generate/STheatreGeneratePreviewViewport.h"

#include "FTheatreAppStyle.h"
#include "TheatreAgentActivity.h"
#include "TheatreAgentChatShared.h"
#include "TheatreAssetDefinition.h"
#include "TheatreAssetLibrarySubsystem.h"
#include "TheatreSiteRoot.h"
#include "Widgets/STheatreConfirmDialog.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformMisc.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreGenerateWindow"

// The canvas's Main / Generating / Approve boards, translated to FTheatreAppStyle tokens:
//   #101119 bars / panel -> Theatre.Colours.PanelBackground   #1b1c27 cards, inputs -> Theatre.Colours.InputDefault
//   #2b2c3a / #34354a rules, outlines -> Theatre.Colours.ButtonDefault   #8b5cf6 -> Theatre.Colours.Accent
//   #e8e8ef / #a9a9b8 / #8a8a99 text -> TextPrimary / TextSecondary / TextMuted
// Two board colours have no token and are local constants below (approve green, done tick green).
namespace TheatreGenerateLook
{
	FLinearColor Colour(const FName Token) { return FTheatreAppStyle::Get().GetColor(Token); }
	FLinearColor Panel() { return Colour("Theatre.Colours.PanelBackground"); }
	FLinearColor Card() { return Colour("Theatre.Colours.InputDefault"); }
	FLinearColor Rule() { return Colour("Theatre.Colours.ButtonDefault"); }
	FLinearColor Accent() { return Colour("Theatre.Colours.Accent"); }
	FLinearColor TextPrimary() { return Colour("Theatre.Colours.TextPrimary"); }
	FLinearColor TextSecondary() { return Colour("Theatre.Colours.TextSecondary"); }
	FLinearColor TextMuted() { return Colour("Theatre.Colours.TextMuted"); }
	FLinearColor Destructive() { return Colour("Theatre.Colours.Destructive"); }
	/** The board's Approve button (#2f8a5b): FTheatreAppStyle has no success token. */
	FLinearColor ApproveGreen() { return FLinearColor(FColor(0x2F, 0x8A, 0x5B)); }
	/** The board's done tick (#7ee0a8). */
	FLinearColor DoneGreen() { return FLinearColor(FColor(0x7E, 0xE0, 0xA8)); }

	FSlateFontInfo Font(const ANSICHAR* Weight, int32 Size) { return FCoreStyle::GetDefaultFontStyle(Weight, Size); }
	FSlateFontInfo Body() { return Font("Regular", 10); }
	FSlateFontInfo Small() { return Font("Regular", 9); }
	FSlateFontInfo Label() { return Font("Bold", 10); }
	FSlateFontInfo Caps() { return Font("Bold", 8); }
	FSlateFontInfo Title() { return Font("Bold", 15); }
	FSlateFontInfo Mono() { return Font("Mono", 9); }

	FButtonStyle MakeButton(const FLinearColor& Fill, float Radius, const FLinearColor& Outline = FLinearColor::Transparent, float OutlineWidth = 0.f)
	{
		const FMargin Pad(12.f, 6.f);
		return FButtonStyle()
			.SetNormal(FSlateRoundedBoxBrush(Fill, Radius, Outline, OutlineWidth))
			.SetHovered(FSlateRoundedBoxBrush(FTheatreAppStyle::Hovered(Fill.A > 0.f ? Fill : Rule()), Radius, Outline, OutlineWidth))
			.SetPressed(FSlateRoundedBoxBrush(FTheatreAppStyle::Pressed(Fill.A > 0.f ? Fill : Rule()), Radius, Outline, OutlineWidth))
			.SetDisabled(FSlateRoundedBoxBrush(FTheatreAppStyle::Disabled(Fill.A > 0.f ? Fill : FLinearColor::Transparent), Radius, Outline, OutlineWidth))
			.SetNormalPadding(Pad)
			.SetPressedPadding(Pad);
	}

	const FButtonStyle& PrimaryButton() { static const FButtonStyle S = MakeButton(Accent(), 8.f); return S; }
	const FButtonStyle& ApproveButton() { static const FButtonStyle S = MakeButton(ApproveGreen(), 8.f); return S; }
	const FButtonStyle& OutlineButton() { static const FButtonStyle S = MakeButton(FLinearColor::Transparent, 8.f, Rule(), 1.f); return S; }
	const FButtonStyle& ToolbarButton() { static const FButtonStyle S = MakeButton(Card(), 6.f); return S; }
	const FButtonStyle& FlatButton() { static const FButtonStyle S = FTheatreAppStyle::MakeFlatButtonStyle(Rule(), 6.f); return S; }

	const FSlateBrush* PanelBrush() { static const FSlateColorBrush B(Panel()); return &B; }
	const FSlateBrush* CardBrush() { static const FSlateRoundedBoxBrush B(Card(), 8.f); return &B; }
	const FSlateBrush* RuleBrush() { static const FSlateColorBrush B(Rule()); return &B; }
	const FSlateBrush* AccentChip() { static const FSlateRoundedBoxBrush B(Accent(), 6.f); return &B; }
	const FSlateBrush* PlainChip() { static const FSlateRoundedBoxBrush B(Card(), 6.f, Rule(), 1.f); return &B; }
	const FSlateBrush* GreenChip() { static const FSlateRoundedBoxBrush B(ApproveGreen(), 6.f); return &B; }
	const FSlateBrush* ErrorBanner() { static const FSlateRoundedBoxBrush B(FTheatreAppStyle::Blend(Panel(), Destructive(), 0.22f), 8.f, Destructive(), 1.f); return &B; }
	const FSlateBrush* InfoBanner() { static const FSlateRoundedBoxBrush B(FTheatreAppStyle::Blend(Panel(), Accent(), 0.18f), 8.f, FTheatreAppStyle::Blend(Panel(), Accent(), 0.5f), 1.f); return &B; }
	const FSlateBrush* ReadoutCard() { static const FSlateRoundedBoxBrush B(Panel().CopyWithNewOpacity(0.9f), 8.f, Rule(), 1.f); return &B; }
	const FSlateBrush* Dim() { static const FSlateColorBrush B(FLinearColor(0.f, 0.f, 0.f, 0.6f)); return &B; }
	const FSlateBrush* DialogCard() { static const FSlateRoundedBoxBrush B(Panel(), 14.f, Rule(), 1.f); return &B; }
	const FSlateBrush* RowNormal() { static const FSlateRoundedBoxBrush B(Card(), 8.f, FLinearColor::Transparent, 1.f); return &B; }
	const FSlateBrush* RowSelected() { static const FSlateRoundedBoxBrush B(FTheatreAppStyle::Blend(Panel(), Accent(), 0.25f), 8.f, Accent(), 1.f); return &B; }
	const FSlateBrush* ModeActive() { static const FSlateRoundedBoxBrush B(Accent(), 6.f); return &B; }
	const FSlateBrush* NoBrush() { static const FSlateNoResource B; return &B; }
	const FSlateBrush* DoneDot() { static const FSlateRoundedBoxBrush B(DoneGreen(), 4.f); return &B; }
	const FSlateBrush* ErrorDot() { static const FSlateRoundedBoxBrush B(Destructive(), 4.f); return &B; }

	/** The version row's 40 x 40 square, tinted by state (the board's placeholder thumbnail). */
	const FSlateBrush* ThumbBrush(ETheatreGenerateState State)
	{
		static const FSlateRoundedBoxBrush Ready(Colour("Theatre.Colours.CardSurface"), 6.f);
		static const FSlateRoundedBoxBrush Building(FTheatreAppStyle::Blend(Panel(), Accent(), 0.45f), 6.f);
		static const FSlateRoundedBoxBrush Failed(FTheatreAppStyle::Blend(Panel(), Destructive(), 0.35f), 6.f);
		static const FSlateRoundedBoxBrush Stopped(Rule(), 6.f);
		switch (State)
		{
		case ETheatreGenerateState::Ready:    return &Ready;
		case ETheatreGenerateState::Building: return &Building;
		case ETheatreGenerateState::Failed:   return &Failed;
		case ETheatreGenerateState::Stopped:  return &Stopped;
		}
		return &Ready;
	}

	const FEditableTextBoxStyle& DirectionStyle()
	{
		static const FEditableTextBoxStyle S = FTheatreAppStyle::MakeRoundedInputStyle(Card(), 8.f, FMargin(12.f, 10.f));
		return S;
	}

	TSharedRef<SWidget> SectionLabel(const FText& Text)
	{
		return SNew(STextBlock).Text(Text).Font(Caps()).ColorAndOpacity(FSlateColor(TextMuted()));
	}

	TSharedRef<SWidget> ButtonLabel(const TAttribute<FText>& Text, const FLinearColor& Colour)
	{
		return SNew(STextBlock).Text(Text).Font(Label()).ColorAndOpacity(FSlateColor(Colour)).Justification(ETextJustify::Center);
	}

	FString SizeLine(const FTheatreGenerateVersion& Row)
	{
		return FString::Printf(TEXT("W %d \u00B7 D %d \u00B7 H %d cm"),
			FMath::RoundToInt(Row.BoundsCm.X), FMath::RoundToInt(Row.BoundsCm.Y), FMath::RoundToInt(Row.BoundsCm.Z));
	}

	/** Agent-turn source (TheatreAgentActivity.h): a running generation blocks a bake from starting, like a chat turn. */
	FName TurnSource() { return FName(TEXT("GenerateWindow")); }
}

// --- registry / hooks --------------------------------------------------------------------------------------------------

namespace TheatreGenerateWindowRegistry
{
	struct FEntry
	{
		TWeakPtr<SWindow> Window;
		TWeakPtr<STheatreGenerateWindow> Widget;
	};

	TMap<FString, FEntry>& Entries()
	{
		static TMap<FString, FEntry> Map;
		return Map;
	}
}

void TheatreGenerateWindow::Startup()
{
	FTheatreGenerateWindowHooks& Hooks = FTheatreGenerateWindowHooks::Get();
	Hooks.OpenWindow = [](const FTheatreAsset& Asset) { Open(Asset); };
	Hooks.IsBuilding = [](const FString& Key) { return IsBuilding(Key); };
}

void TheatreGenerateWindow::Shutdown()
{
	FTheatreGenerateWindowHooks& Hooks = FTheatreGenerateWindowHooks::Get();
	Hooks.OpenWindow = nullptr;
	Hooks.IsBuilding = nullptr;
	for (TPair<FString, TheatreGenerateWindowRegistry::FEntry>& Pair : TheatreGenerateWindowRegistry::Entries())
	{
		if (TSharedPtr<SWindow> Window = Pair.Value.Window.Pin())
		{
			Window->RequestDestroyWindow();	   // OnWindowClosed stops a running build
		}
	}
	TheatreGenerateWindowRegistry::Entries().Reset();
}

bool TheatreGenerateWindow::IsBuilding(const FString& Key)
{
	const TheatreGenerateWindowRegistry::FEntry* Entry = TheatreGenerateWindowRegistry::Entries().Find(Key);
	const TSharedPtr<STheatreGenerateWindow> Widget = Entry ? Entry->Widget.Pin() : nullptr;
	return Widget.IsValid() && Widget->IsBuilding();
}

void TheatreGenerateWindow::Open(const FTheatreAsset& Asset)
{
	using namespace TheatreGenerateWindowRegistry;
	const FString Key = TheatreAssetGenerate::MakeKey(Asset);
	if (const FEntry* Existing = Entries().Find(Key))
	{
		if (TSharedPtr<SWindow> Window = Existing->Window.Pin())
		{
			if (Window->IsWindowMinimized())
			{
				Window->Restore();
			}
			Window->BringToFront(/*bForce*/ true);
			return;
		}
		Entries().Remove(Key);
	}

	const FString Proj = FPlatformMisc::GetEnvironmentVariable(TEXT("MVL_PROJECT")).TrimStartAndEnd();
	const FText Title = FText::FromString(FString::Printf(TEXT("Generate \u00B7 %s \u00B7 %s / %s \u00B7 %s"),
		*Asset.Name, *Asset.Type, *Asset.Category, Proj.IsEmpty() ? TEXT("(no project)") : *Proj));

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(Title)
		.ClientSize(FVector2D(1440.f, 860.f))
		.SizingRule(ESizingRule::UserSized)
		.SupportsMaximize(true)
		.SupportsMinimize(true);

	TSharedRef<STheatreGenerateWindow> Widget = SNew(STheatreGenerateWindow)
		.AssetType(Asset.Type)
		.Category(Asset.Category)
		.AssetCode(Asset.DisplayName)
		.AssetName(Asset.Name)
		.Proj(Proj)
		.ParentWindow(Window);
	Window->SetContent(Widget);

	const TWeakPtr<STheatreGenerateWindow> WeakWidget = Widget;
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([WeakWidget, Key](const TSharedRef<SWindow>&)
	{
		if (TSharedPtr<STheatreGenerateWindow> Live = WeakWidget.Pin())
		{
			Live->HandleWindowClosed();
		}
		Entries().Remove(Key);
	}));

	// A native child of the shell's root window stays above it, so "bring forward" is never hidden behind the main frame.
	const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
	if (Root.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, Root.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}
	Entries().Add(Key, FEntry{ Window, Widget });
}

// --- widget ----------------------------------------------------------------------------------------------------------

void STheatreGenerateWindow::Construct(const FArguments& InArgs)
{
	AssetType = InArgs._AssetType;
	Category = InArgs._Category;
	AssetCode = InArgs._AssetCode;
	AssetName = InArgs._AssetName;
	Proj = InArgs._Proj;
	ParentWindow = InArgs._ParentWindow;

	if (!TheatreAssetGenerate::MakeKwargs(AssetType, Category, AssetCode, BaseKwargs, KwargsError))
	{
		BaseKwargs.Reset();
	}

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				BuildViewportColumn()
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(1.f)
				[
					SNew(SBorder).BorderImage(TheatreGenerateLook::RuleBrush())
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(380.f)
				[
					BuildPanel()
				]
			]
		]
		+ SOverlay::Slot()
		[
			BuildApproveOverlay()
		]
	];

	if (!BaseKwargs.IsValid())
	{
		SetBanner(KwargsError, /*bError*/ true);
	}
	else if (Proj.IsEmpty())
	{
		SetBanner(TEXT("MVL_PROJECT is not set, so the agent's conversation cannot be named (doc 135: generate:<proj>:...). Start Theatre from the launcher."), true);
	}

	if (LoadSession())
	{
		FinishStaleBuildingRows();
		if (!Session.bAllowed)
		{
			SetBanner(Session.Refusal.IsEmpty() ? FString(TEXT("This asset cannot be generated here.")) : Session.Refusal, true);
		}
		SelectVersion(Session.DefaultShownVersion(), /*bForceReload*/ false);
	}
	RebuildVersions();
	RebuildSteps();
}

STheatreGenerateWindow::~STheatreGenerateWindow()
{
	// HandleWindowClosed has normally run already; this is the backstop (no Python here: the editor may be exiting).
	ReleaseRequest(/*bCancelHttp*/ true);
}

void STheatreGenerateWindow::HandleWindowClosed()
{
	if (bBuilding)
	{
		if (IsEngineExitRequested())
		{
			bBuilding = false;
			ReleaseRequest(/*bCancelHttp*/ true);	// no Python at exit; the row stays `building` and is marked stopped on the next open
		}
		else
		{
			OnStopClicked();
		}
	}
	if (Viewport.IsValid())
	{
		Viewport->ClearStage();
	}
}

// --- theatre_py --------------------------------------------------------------------------------------------------------

TSharedRef<FJsonObject> STheatreGenerateWindow::CopyKwargs() const
{
	TSharedRef<FJsonObject> Copy = MakeShared<FJsonObject>();
	if (BaseKwargs.IsValid())
	{
		Copy->Values = BaseKwargs->Values;
	}
	return Copy;
}

bool STheatreGenerateWindow::CallGenerate(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson)
{
	FString Error;
	if (!BaseKwargs.IsValid())
	{
		SetBanner(KwargsError, true);
		return false;
	}
	if (!TheatreAssetGenerate::CallHandler(Command, Kwargs, OutJson, Error))
	{
		SetBanner(FString::Printf(TEXT("%s failed: %s"), *Command, *Error), true);
		return false;
	}
	return true;
}

bool STheatreGenerateWindow::LoadSession()
{
	FString Json;
	if (!CallGenerate(TEXT("generate_session_open"), CopyKwargs(), Json))
	{
		return false;
	}
	FTheatreGenerateSession Loaded;
	FString Error;
	if (!TheatreGenerateJson::ParseSession(Json, Loaded, Error))
	{
		SetBanner(Error, true);
		return false;
	}
	// A refresh that missed the warehouse (description_source "none", doc 135 s3) keeps the description already shown.
	if (bHasSession && Loaded.Asset.DescriptionSource == TEXT("none") && Session.Asset.DescriptionSource != TEXT("none")
		&& !Session.Asset.Description.IsEmpty())
	{
		Loaded.Asset.Description = Session.Asset.Description;
		Loaded.Asset.DescriptionSource = Session.Asset.DescriptionSource;
		Loaded.AssetJson = Session.AssetJson;
	}
	Session = MoveTemp(Loaded);
	bHasSession = true;
	return true;
}

void STheatreGenerateWindow::FinishStaleBuildingRows()
{
	// One window per asset (Open brings an existing one forward), so a `building` row with no window building it is left
	// over from a closed or crashed editor: its request died with that editor. Mark it stopped (the contract's own state).
	TArray<int32> Stale;
	for (const FTheatreGenerateVersion& Row : Session.Versions)
	{
		if (Row.State == ETheatreGenerateState::Building)
		{
			Stale.Add(Row.Version);
		}
	}
	if (Stale.Num() == 0)
	{
		return;
	}
	TArray<FString> Names;
	for (const int32 Version : Stale)
	{
		FinishVersion(Version, ETheatreGenerateState::Stopped);
		Names.Add(FString::Printf(TEXT("v%d"), Version));
	}
	LoadSession();
	SetBanner(FString::Printf(TEXT("%s was still marked building from an earlier session (its agent request did not survive it), so it is now marked stopped."),
		*FString::Join(Names, TEXT(", "))), false);
}

void STheatreGenerateWindow::FinishVersion(int32 Version, ETheatreGenerateState State)
{
	TSharedRef<FJsonObject> Kwargs = CopyKwargs();
	// Written as a bare integer (a number value could print as 4.0, and the handler names a folder from it).
	Kwargs->SetField(TEXT("version"), MakeShared<FJsonValueNumberString>(FString::FromInt(Version)));
	Kwargs->SetStringField(TEXT("state"), TheatreGenerateJson::StateToString(State));
	FString Json;
	if (!CallGenerate(TEXT("generate_version_finish"), Kwargs, Json))
	{
		return;
	}
	FTheatreGenerateVersion Row;
	FString Error;
	if (!TheatreGenerateJson::ParseVersionRowText(Json, Row, Error))
	{
		SetBanner(Error, true);
		return;
	}
	if (FTheatreGenerateVersion* Existing = Session.Versions.FindByPredicate([Version](const FTheatreGenerateVersion& R) { return R.Version == Version; }))
	{
		const FString KeepDraft = Existing->DraftLayer;
		*Existing = Row;
		if (Existing->DraftLayer.IsEmpty())
		{
			Existing->DraftLayer = KeepDraft;
		}
	}
}

namespace TheatreGenerateSite
{
	/**
	 * Where Approve publishes to, for display and for the Approve gate. The session's own publish_dir_site wins; when the
	 * host did not report one, the site root comes from PROJECTS_ROOT_DIR (TheatreSiteRoot) - never a guessed drive.
	 * False = OutError says why (names PROJECTS_ROOT_DIR); OutSite is empty.
	 */
	bool Resolve(const FTheatreGenerateSession& Session, FString& OutSite, FText& OutError)
	{
		OutSite.Reset();
		OutError = FText::GetEmpty();
		if (!Session.PublishDirSite.IsEmpty())
		{
			OutSite = Session.PublishDirSite;
			return true;
		}
		return TheatreSiteRoot::Get(OutSite, OutError);
	}
}

// --- actions -------------------------------------------------------------------------------------------------------------

bool STheatreGenerateWindow::CanGenerate() const
{
	return bHasSession && Session.bAllowed && BaseKwargs.IsValid() && !Proj.IsEmpty() && !bBuilding && !bApproved && !bApproveConfirmOpen;
}

bool STheatreGenerateWindow::CanApprove() const
{
	const FTheatreGenerateVersion* Row = GetShownRow();
	FString Site;
	FText SiteError;
	return Row && Row->State == ETheatreGenerateState::Ready && !bBuilding && !bApproved && Session.bAllowed
		&& TheatreGenerateSite::Resolve(Session, Site, SiteError);
}

bool STheatreGenerateWindow::CanDiscard() const
{
	return bHasSession && Session.Versions.Num() > 0 && !bBuilding && !bApproved && !bApproveConfirmOpen;
}

const FTheatreGenerateVersion* STheatreGenerateWindow::GetShownRow() const
{
	return bHasSession ? Session.FindVersion(ShownVersion) : nullptr;
}

FReply STheatreGenerateWindow::OnGenerateClicked()
{
	if (!CanGenerate())
	{
		return FReply::Handled();
	}
	const FString Direction = DirectionBox.IsValid() ? DirectionBox->GetText().ToString().TrimStartAndEnd() : FString();

	TSharedRef<FJsonObject> Kwargs = CopyKwargs();
	Kwargs->SetStringField(TEXT("direction"), Direction);
	FString Json;
	if (!CallGenerate(TEXT("generate_version_begin"), Kwargs, Json))
	{
		return FReply::Handled();
	}
	int32 Version = 0;
	FString DraftLayer, Error;
	if (!TheatreGenerateJson::ParseBegin(Json, Version, DraftLayer, Error))
	{
		SetBanner(Error, true);
		return FReply::Handled();
	}

	// The new row, as begin recorded it, until the next session load replaces it.
	FTheatreGenerateVersion Row;
	Row.Version = Version;
	Row.Direction = Direction;
	Row.State = ETheatreGenerateState::Building;
	Row.DraftLayer = DraftLayer;
	Session.Versions.RemoveAll([Version](const FTheatreGenerateVersion& R) { return R.Version == Version; });
	Session.Versions.Insert(Row, 0);

	bBuilding = true;
	BuildingVersion = Version;
	BuildingDirection = Direction;
	Mapper = FTheatreGenerateStreamMapper();
	SetBanner(FString(), false);
	if (DirectionBox.IsValid())
	{
		DirectionBox->SetText(FText::GetEmpty());
	}

	// Watch the parts land: the agent's tools author this layer in-process (theatre_dispatch via /exec), the same Sdf
	// layer object the preview stage holds, so its USD notices update the preview live.
	SelectVersion(Version, /*bForceReload*/ true);

	FString SendError;
	if (!SendChatRequest(Version, DraftLayer, Direction, SendError))
	{
		Mapper.MarkInterrupted(SendError);
		CompleteBuild();
		return FReply::Handled();
	}
	RebuildVersions();
	RebuildSteps();
	return FReply::Handled();
}

FReply STheatreGenerateWindow::OnStopClicked()
{
	if (!bBuilding)
	{
		return FReply::Handled();
	}
	const int32 Version = BuildingVersion;
	Mapper.MarkInterrupted(TEXT("Stopped."));
	bBuilding = false;
	ReleaseRequest(/*bCancelHttp*/ true);
	FinishVersion(Version, ETheatreGenerateState::Stopped);
	LoadSession();
	SetBanner(FString::Printf(TEXT("v%d stopped. Nothing more is read from the agent; the other versions are unchanged."), Version), false);
	SelectVersion(Version, /*bForceReload*/ true);
	RebuildVersions();
	RebuildSteps();
	return FReply::Handled();
}

FReply STheatreGenerateWindow::OnDiscardClicked()
{
	if (!CanDiscard())
	{
		return FReply::Handled();
	}
	// Not on the canvas: deleting every version is irreversible, so it is confirmed like any other destructive action.
	const bool bConfirmed = STheatreConfirmDialog::Ask(
		LOCTEXT("DiscardWindowTitle", "Discard all versions"),
		FText::Format(LOCTEXT("DiscardTitle", "Discard every version of {0}?"), FText::FromString(AssetName)),
		LOCTEXT("DiscardMessage", "This deletes all versions and their drafts from your local work area. Nothing published is touched. It cannot be undone."),
		LOCTEXT("DiscardConfirm", "Discard all"),
		/*bDestructive*/ true);
	if (!bConfirmed)
	{
		return FReply::Handled();
	}

	// Release the drafts before their folders are deleted (a stage holds its layers; a crate can be memory-mapped).
	if (Viewport.IsValid())
	{
		Viewport->ClearStage();
	}
	FString Json;
	if (CallGenerate(TEXT("generate_discard_all"), CopyKwargs(), Json))
	{
		TArray<int32> Removed;
		FString Error;
		if (TheatreGenerateJson::ParseDiscard(Json, Removed, Error))
		{
			SetBanner(FString::Printf(TEXT("Discarded %d version(s)."), Removed.Num()), false);
		}
		else
		{
			SetBanner(Error, true);
		}
	}
	LoadSession();
	SelectVersion(Session.DefaultShownVersion(), /*bForceReload*/ true);
	RebuildVersions();
	return FReply::Handled();
}

FReply STheatreGenerateWindow::OnApproveClicked()
{
	if (CanApprove())
	{
		bApproveConfirmOpen = true;
	}
	return FReply::Handled();
}

FReply STheatreGenerateWindow::OnApproveBack()
{
	bApproveConfirmOpen = false;
	return FReply::Handled();
}

FReply STheatreGenerateWindow::OnApproveConfirmed()
{
	bApproveConfirmOpen = false;
	if (!CanApprove())
	{
		return FReply::Handled();
	}
	const int32 Version = ShownVersion;

	// The publish flattens and copies the draft: release it from the preview first.
	if (Viewport.IsValid())
	{
		Viewport->ClearStage();
	}
	TSharedRef<FJsonObject> Kwargs = CopyKwargs();
	Kwargs->SetField(TEXT("version"), MakeShared<FJsonValueNumberString>(FString::FromInt(Version)));
	FString Json;
	if (CallGenerate(TEXT("generate_approve"), Kwargs, Json))
	{
		FString Local, Site, Error;
		if (TheatreGenerateJson::ParseApprove(Json, Local, Site, Error))
		{
			bApproved = true;
			SetBanner(FString::Printf(TEXT("v%d approved and published to %s. A local copy is at %s."), Version, *Site, *Local), false);
			// The tile flips to published once the listing sees T: (doc 135 s2: "T: wins").
			if (UTheatreAssetLibrarySubsystem* Library = GEditor ? GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>() : nullptr)
			{
				Library->RebuildAssetLibrary();
			}
		}
		else
		{
			SetBanner(FString::Printf(TEXT("generate_approve returned something unexpected (the publish may still have happened; check the paths): %s"), *Error), true);
		}
	}
	SelectVersion(Version, /*bForceReload*/ true);
	RebuildVersions();
	return FReply::Handled();
}

void STheatreGenerateWindow::SelectVersion(int32 Version, bool bForceReload)
{
	ShownVersion = Version;
	if (!Viewport.IsValid())
	{
		return;
	}
	const FTheatreGenerateVersion* Row = GetShownRow();
	if (!Row || Row->DraftLayer.IsEmpty())
	{
		Viewport->ClearStage();
	}
	else
	{
		FString Error;
		if (!Viewport->ShowLayer(Row->DraftLayer, bForceReload, Error))
		{
			SetBanner(Error, true);
		}
	}
	RebuildVersions();
}

// --- the agent stream ----------------------------------------------------------------------------------------------------

bool STheatreGenerateWindow::SendChatRequest(int32 Version, const FString& DraftLayer, const FString& Direction, FString& OutError)
{
	// Doc 135 s4: the existing chat request (the host's ChatRequest: prompt, conversation_id, context), surface "generate".
	const TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
	Context->SetStringField(TEXT("surface"), TEXT("generate"));
	Context->SetObjectField(TEXT("asset"), Session.AssetJson.IsValid() ? Session.AssetJson : MakeShared<FJsonObject>());
	Context->SetField(TEXT("version"), MakeShared<FJsonValueNumberString>(FString::FromInt(Version)));
	Context->SetStringField(TEXT("draft_layer"), DraftLayer);
	Context->SetStringField(TEXT("proj_root"), BaseKwargs.IsValid() ? BaseKwargs->GetStringField(TEXT("proj_root")) : FString());

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	// The direction IS the message. An empty one reads as the version row's own label for it.
	Body->SetStringField(TEXT("prompt"), Direction.IsEmpty() ? FString(TEXT("From the description only.")) : Direction);
	Body->SetStringField(TEXT("conversation_id"), TheatreGenerateJson::MakeConversationId(Proj, Session.Asset.Type.IsEmpty() ? AssetType : Session.Asset.Type,
		Session.Asset.Category.IsEmpty() ? Category : Session.Asset.Category, Session.Asset.Code.IsEmpty() ? AssetCode : Session.Asset.Code));
	Body->SetObjectField(TEXT("context"), Context);
	FString BodyText;
	{
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&BodyText);
		FJsonSerializer::Serialize(Body, Writer);
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = TheatreAgentChatShared::CreateChatRequest();
	const FString Url = Request->GetURL();
	if (Url.IsEmpty())
	{
		OutError = TEXT("Project Settings > Plugins > Theatre Agents > Chat Backend Url is empty.");
		return false;
	}
	Request->SetContentAsString(BodyText);

	const TSharedRef<FTheatreAgentTurn, ESPMode::ThreadSafe> Turn = FTheatreAgentTurn::Begin(TheatreGenerateLook::TurnSource());
	const TSharedRef<TheatreAgentChatShared::FNdjsonCursor, ESPMode::ThreadSafe> Cursor = MakeShared<TheatreAgentChatShared::FNdjsonCursor, ESPMode::ThreadSafe>();
	const TSharedRef<bool, ESPMode::ThreadSafe> Cancelled = MakeShared<bool, ESPMode::ThreadSafe>(false);
	const TWeakPtr<STheatreGenerateWindow> WeakSelf = StaticCastSharedRef<STheatreGenerateWindow>(AsShared());
	const uint32 Serial = ++RequestSerial;

	// HTTP delegates complete on the game thread (the engine default, as the chat panels rely on), so the widget and the
	// Python calls below are only ever touched there. Nothing here cancels the request from inside its own callback.
	Request->OnRequestProgress64().BindLambda(
		[WeakSelf, Cursor, Cancelled, Serial](FHttpRequestPtr Req, uint64, uint64)
		{
			TSharedPtr<STheatreGenerateWindow> Live = WeakSelf.Pin();
			if (*Cancelled || !Live.IsValid() || Live->RequestSerial != Serial)
			{
				return;
			}
			TheatreAgentChatShared::DrainNdjson(Req->GetResponse(), *Cursor,
				[&Live](const TSharedPtr<FJsonObject>& Event) { Live->HandleStreamEvent(Event); });
		});

	Request->OnProcessRequestComplete().BindLambda(
		[WeakSelf, Cursor, Cancelled, Serial, Turn, Url](FHttpRequestPtr, FHttpResponsePtr Response, bool bSuccess)
		{
			Turn->End();	// every completion ends the turn, before any early-out (idempotent)
			TSharedPtr<STheatreGenerateWindow> Live = WeakSelf.Pin();
			if (*Cancelled || !Live.IsValid() || Live->RequestSerial != Serial)
			{
				return;
			}
			TheatreAgentChatShared::DrainNdjson(Response, *Cursor,
				[&Live](const TSharedPtr<FJsonObject>& Event) { Live->HandleStreamEvent(Event); });
			TheatreAgentChatShared::FlushNdjsonTail(*Cursor,
				[&Live](const TSharedPtr<FJsonObject>& Event) { Live->HandleStreamEvent(Event); });

			if (Live->bBuilding && Live->Mapper.IsRunning())
			{
				FString Reason;
				if (!bSuccess || !Response.IsValid())
				{
					Reason = FString::Printf(TEXT("No response from the agent service at %s. Is the agent host running? (Project Settings > Plugins > Theatre Agents > Chat Backend Url)"), *Url);
				}
				else if (Response->GetResponseCode() < 200 || Response->GetResponseCode() >= 300)
				{
					const FString Detail = Response->GetContentAsString().TrimStartAndEnd().Left(300);
					Reason = Detail.IsEmpty()
						? FString::Printf(TEXT("The agent service returned HTTP %d."), Response->GetResponseCode())
						: FString::Printf(TEXT("The agent service returned HTTP %d: %s"), Response->GetResponseCode(), *Detail);
				}
				else
				{
					Reason = TEXT("The agent stream ended without a final line, so the version was not finished.");
				}
				Live->Mapper.MarkInterrupted(Reason);
				Live->CompleteBuild();
			}
			Live->ActiveRequest.Reset();
			Live->ActiveCancelled.Reset();
			Live->ActiveTurn.Reset();
		});

	ActiveRequest = Request;
	ActiveCancelled = Cancelled;
	ActiveTurn = Turn;
	// Sent once the sign-in token is on it, never stalling the editor. With no token it is sent without one (the banner says
	// so); a ProcessRequest that refuses (UE 5.8 fires the completion itself then) reaches the completion above, which marks
	// the version interrupted with the reason; so this always returns true.
	TheatreAgentChatShared::SendChatRequest(Request, Cancelled,
		[WeakSelf](const FString& Reason)
		{
			if (TSharedPtr<STheatreGenerateWindow> Live = WeakSelf.Pin())
			{
				Live->SetBanner(TheatreAgentChatShared::FormatChatTokenFailure(Reason), /*bError*/ true);
			}
		});
	return true;
}

void STheatreGenerateWindow::HandleStreamEvent(const TSharedPtr<FJsonObject>& Event)
{
	if (!bBuilding)
	{
		return;
	}
	TheatreAgentChatShared::EndTurnIfTerminal(Event, ActiveTurn);
	if (Mapper.HandleEvent(Event))
	{
		RebuildSteps();
		if (!Mapper.IsRunning())
		{
			CompleteBuild();
		}
	}
}

void STheatreGenerateWindow::ReleaseRequest(bool bCancelHttp)
{
	// Flag first: a CancelRequest may fire the completion re-entrantly, and it must see itself as abandoned.
	++RequestSerial;
	if (ActiveCancelled.IsValid())
	{
		*ActiveCancelled = true;
	}
	if (bCancelHttp && ActiveRequest.IsValid())
	{
		ActiveRequest->CancelRequest();
	}
	if (ActiveTurn.IsValid())
	{
		ActiveTurn->End();
	}
	ActiveRequest.Reset();
	ActiveCancelled.Reset();
	ActiveTurn.Reset();
}

void STheatreGenerateWindow::CompleteBuild()
{
	if (!bBuilding)
	{
		return;
	}
	const int32 Version = BuildingVersion;
	const bool bReady = Mapper.GetOutcome() == FTheatreGenerateStreamMapper::EOutcome::Ready;
	bBuilding = false;
	// Possibly inside the request's own progress callback: abandon it (callbacks become no-ops) without cancelling it
	// from in there. A `final` ends the host's stream anyway; after an `error` the rest is ignored.
	ReleaseRequest(/*bCancelHttp*/ false);

	SetBanner(FString(), false);
	FinishVersion(Version, bReady ? ETheatreGenerateState::Ready : ETheatreGenerateState::Failed);
	const bool bFinishFailed = bBannerIsError;
	const FString FinishError = BannerText;
	LoadSession();
	if (!bReady)
	{
		FString Text = FString::Printf(TEXT("v%d failed: %s"), Version, *Mapper.GetFailureReason());
		if (bFinishFailed)
		{
			Text += TEXT("\n") + FinishError;
		}
		SetBanner(Text, true);
	}
	else if (!bFinishFailed)
	{
		SetBanner(FString::Printf(TEXT("v%d is ready."), Version), false);
	}
	// A fresh open of the finished layer: what is shown is what the version now holds.
	SelectVersion(Version, /*bForceReload*/ true);
	RebuildVersions();
	RebuildSteps();
}

// --- view ------------------------------------------------------------------------------------------------------------------

void STheatreGenerateWindow::SetBanner(const FString& Text, bool bError)
{
	BannerText = Text;
	bBannerIsError = bError && !Text.IsEmpty();
	if (bBannerIsError)
	{
		UE_LOG(LogTemp, Warning, TEXT("Generate It [%s]: %s"), *TheatreAssetGenerate::MakeKey(AssetType, Category, AssetCode), *Text);
	}
}

void STheatreGenerateWindow::SetMode(ETheatreGeneratePreviewMode Mode)
{
	if (Viewport.IsValid())
	{
		Viewport->SetMode(Mode);
	}
}

FText STheatreGenerateWindow::GetBadgeText() const
{
	if (bApproved)
	{
		return LOCTEXT("BadgePublished", "Published");
	}
	if (bBuilding)
	{
		return FText::Format(LOCTEXT("BadgeGenerating", "Generating v{0}"), FText::AsNumber(BuildingVersion));
	}
	return LOCTEXT("BadgeNotGenerated", "Not generated");
}

FText STheatreGenerateWindow::GetShownText() const
{
	return ShownVersion > 0 && Viewport.IsValid() && !Viewport->GetShownLayer().IsEmpty()
		? FText::Format(LOCTEXT("ShowingVersion", "Showing v{0}"), FText::AsNumber(ShownVersion))
		: LOCTEXT("ShowingNothing", "Nothing shown");
}

FText STheatreGenerateWindow::GetSizeText() const
{
	const FTheatreGenerateVersion* Row = GetShownRow();
	if (!Row)
	{
		return FText::GetEmpty();
	}
	if (!Row->bHasBounds)
	{
		return LOCTEXT("SizeUnknown", "Size: measured when the version is ready");
	}
	return FText::FromString(FString::Printf(TEXT("W %d cm    D %d cm    H %d cm"),
		FMath::RoundToInt(Row->BoundsCm.X), FMath::RoundToInt(Row->BoundsCm.Y), FMath::RoundToInt(Row->BoundsCm.Z)));
}

FText STheatreGenerateWindow::GetPublishLineText() const
{
	FString Site;
	FText SiteError;
	if (!TheatreGenerateSite::Resolve(Session, Site, SiteError))
	{
		return FText::Format(LOCTEXT("PublishSiteError", "Approve is off: {0}"), SiteError);
	}
	if (bApproved)
	{
		return FText::FromString(FString::Printf(TEXT("Published to %s"), *Site));
	}
	return FText::FromString(ShownVersion > 0
		? FString::Printf(TEXT("Approve publishes v%d to %s and keeps a local copy."), ShownVersion, *Site)
		: FString::Printf(TEXT("Approve publishes the shown version to %s and keeps a local copy."), *Site));
}

FText STheatreGenerateWindow::GetBuildingStatusText() const
{
	FString Current;
	for (int32 Index = Mapper.GetSteps().Num() - 1; Index >= 0 && Current.IsEmpty(); --Index)
	{
		Current = Mapper.GetSteps()[Index].DisplayLabel(80);
	}
	return FText::FromString(Current.IsEmpty()
		? FString::Printf(TEXT("The set-design agent is building v%d"), BuildingVersion)
		: FString::Printf(TEXT("The set-design agent is building v%d: %s"), BuildingVersion, *Current));
}

TSharedRef<SWidget> STheatreGenerateWindow::BuildViewportColumn()
{
	using namespace TheatreGenerateLook;

	auto ModeButton = [this](ETheatreGeneratePreviewMode Mode, const FText& Text) -> TSharedRef<SWidget>
	{
		return SNew(SButton)
			.ButtonStyle(&FlatButton())
			.ContentPadding(FMargin(0.f))
			.OnClicked_Lambda([this, Mode]() { SetMode(Mode); return FReply::Handled(); })
			[
				SNew(SBorder)
				.Padding(FMargin(12.f, 6.f))
				.BorderImage_Lambda([this, Mode]() { return Viewport.IsValid() && Viewport->GetMode() == Mode ? ModeActive() : NoBrush(); })
				[
					SNew(STextBlock)
					.Text(Text)
					.Font(Label())
					.ColorAndOpacity_Lambda([this, Mode]()
					{
						return FSlateColor(Viewport.IsValid() && Viewport->GetMode() == Mode ? FLinearColor::White : TextSecondary());
					})
				]
			];
	};

	return SNew(SVerticalBox)
		// Toolbar: Lit / Unlit / Wireframe | Scale figure, Frame ............ Showing vN
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox)
			.HeightOverride(44.f)
			[
				SNew(SBorder)
				.BorderImage(PanelBrush())
				.Padding(FMargin(14.f, 0.f))
				.VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[ModeButton(ETheatreGeneratePreviewMode::Lit, LOCTEXT("ModeLit", "Lit"))]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[ModeButton(ETheatreGeneratePreviewMode::Unlit, LOCTEXT("ModeUnlit", "Unlit"))]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)[ModeButton(ETheatreGeneratePreviewMode::Wireframe, LOCTEXT("ModeWire", "Wireframe"))]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.f, 0.f, 12.f, 0.f)
					[
						SNew(SBox).WidthOverride(1.f).HeightOverride(20.f)[SNew(SBorder).BorderImage(RuleBrush())]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(&ToolbarButton())
						.OnClicked_Lambda([this]()
						{
							if (Viewport.IsValid())
							{
								Viewport->SetFigureVisible(!Viewport->IsFigureVisible());
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Font(Label())
							.ColorAndOpacity(FSlateColor(TextPrimary()))
							.Text_Lambda([this]()
							{
								return Viewport.IsValid() && Viewport->IsFigureVisible()
									? LOCTEXT("FigureOn", "Scale figure (180 cm): on") : LOCTEXT("FigureOff", "Scale figure (180 cm): off");
							})
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.ButtonStyle(&ToolbarButton())
						.OnClicked_Lambda([this]()
						{
							if (Viewport.IsValid())
							{
								Viewport->Frame();
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Font(Label()).ColorAndOpacity(FSlateColor(TextPrimary())).Text(LOCTEXT("Frame", "Frame"))
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.f)[SNullWidget::NullWidget]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextSecondary())).Text_Lambda([this]() { return GetShownText(); })
					]
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SBox).HeightOverride(1.f)[SNew(SBorder).BorderImage(RuleBrush())]
		]
		// The preview, with the size readout (bottom left) and the build status (top) over it.
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(Viewport, STheatreGeneratePreviewViewport)
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this]()
				{
					return !bBuilding && Viewport.IsValid() && Viewport->GetShownLayer().IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
				})
				.Font(Body())
				.ColorAndOpacity(FSlateColor(TextMuted()))
				.Text(LOCTEXT("NothingToShow", "No version to show yet. Write a direction and generate one."))
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Top)
			.Padding(16.f)
			[
				SNew(SBorder)
				.Visibility_Lambda([this]() { return bBuilding ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				.BorderImage(ReadoutCard())
				.Padding(FMargin(14.f, 10.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
						[
							SNew(SCircularThrobber).Radius(7.f)
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock).Font(Body()).ColorAndOpacity(FSlateColor(TextPrimary())).Text_Lambda([this]() { return GetBuildingStatusText(); })
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 4.f, 0.f, 0.f)
					.HAlign(HAlign_Center)
					[
						SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextMuted())).Text(LOCTEXT("PartsLand", "The viewport shows each part as it lands"))
					]
				]
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Bottom)
			.Padding(16.f)
			[
				SNew(SBorder)
				.Visibility_Lambda([this]() { return GetShownRow() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				.BorderImage(ReadoutCard())
				.Padding(FMargin(12.f, 8.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 14.f, 0.f)
					[
						SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextPrimary())).Text_Lambda([this]() { return GetSizeText(); })
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextMuted())).Text(LOCTEXT("FromBounds", "from the version's bounds"))
					]
				]
			]
		];
}

TSharedRef<SWidget> STheatreGenerateWindow::BuildPanel()
{
	using namespace TheatreGenerateLook;
	EVisibility (*VisibleIf)(bool) = [](bool b) { return b ? EVisibility::Visible : EVisibility::Collapsed; };

	return SNew(SBorder)
		.BorderImage(PanelBrush())
		.Padding(20.f)
		[
			SNew(SVerticalBox)
			// Asset + badge, and its code line.
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
				[
					SNew(STextBlock).Font(Title()).ColorAndOpacity(FSlateColor(TextPrimary()))
					.Text_Lambda([this]() { return FText::FromString(bHasSession && !Session.Asset.Name.IsEmpty() ? Session.Asset.Name : AssetName); })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBorder)
					.Padding(FMargin(7.f, 2.f))
					.BorderImage_Lambda([this]() { return bApproved ? GreenChip() : (bBuilding ? AccentChip() : PlainChip()); })
					[
						SNew(STextBlock).Font(Caps()).ColorAndOpacity(FSlateColor(TextPrimary())).Text_Lambda([this]() { return GetBadgeText(); })
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 6.f, 0.f, 0.f)
			[
				SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextMuted()))
				.Text(FText::FromString(FString::Printf(TEXT("Code %s \u00B7 %s \u00B7 %s \u00B7 set-design agent"), *AssetCode, *AssetType, *Category)))
			]
			// Banner: every failure lands here (and in the log).
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 14.f, 0.f, 0.f)
			[
				SNew(SBorder)
				.Visibility_Lambda([this]() { return BannerText.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
				.BorderImage_Lambda([this]() { return bBannerIsError ? ErrorBanner() : InfoBanner(); })
				.Padding(FMargin(12.f, 8.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).AutoWrapText(true).Font(Small()).ColorAndOpacity(FSlateColor(TextPrimary()))
						.Text_Lambda([this]() { return FText::FromString(BannerText); })
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(8.f, 0.f, 0.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(&FlatButton())
						.ToolTipText(LOCTEXT("DismissBanner", "Dismiss"))
						.OnClicked_Lambda([this]() { SetBanner(FString(), false); return FReply::Handled(); })
						[
							SNew(STextBlock).Font(Label()).ColorAndOpacity(FSlateColor(TextSecondary())).Text(FText::FromString(TEXT("x")))
						]
					]
				]
			]
			// Description, read-only.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 8.f)
			[
				SectionLabel(LOCTEXT("DescriptionLabel", "DESCRIPTION \u00B7 FROM THE CATALOG"))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(CardBrush())
				.Padding(FMargin(14.f, 12.f))
				[
					SNew(SBox)
					.MaxDesiredHeight(110.f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							SNew(STextBlock).AutoWrapText(true).Font(Body())
							.ColorAndOpacity_Lambda([this]() { return FSlateColor(Session.Asset.Description.IsEmpty() ? TextMuted() : TextSecondary()); })
							.Text_Lambda([this]()
							{
								if (!bHasSession)
								{
									return LOCTEXT("DescriptionNotLoaded", "Not loaded.");
								}
								return Session.Asset.Description.IsEmpty()
									? LOCTEXT("DescriptionNone", "The catalog has no description for this asset. The agent works from your direction alone.")
									: FText::FromString(Session.Asset.Description);
							})
						]
					]
				]
			]
			// Main board: Your direction + Generate.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 8.f)
			[
				SNew(STextBlock)
				.Font(Caps())
				.ColorAndOpacity(FSlateColor(TextMuted()))
				.Text_Lambda([this]()
				{
					return bBuilding ? FText::Format(LOCTEXT("DirectionForLabel", "YOUR DIRECTION FOR V{0}"), FText::AsNumber(BuildingVersion))
						: LOCTEXT("DirectionLabel", "YOUR DIRECTION");
				})
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(96.f)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(!bBuilding); })
				[
					SAssignNew(DirectionBox, SMultiLineEditableTextBox)
					.Style(&DirectionStyle())
					.Font(Body())
					.AutoWrapText(true)
					.IsEnabled_Lambda([this]() { return CanGenerate(); })
					.HintText(LOCTEXT("DirectionHint", "What should this version change? e.g. wall-mounted, chipped enamel, about 60 cm wide"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(bBuilding); })
				.BorderImage(CardBrush())
				.Padding(FMargin(14.f, 12.f))
				[
					SNew(STextBlock).AutoWrapText(true).Font(Body()).ColorAndOpacity(FSlateColor(TextSecondary()))
					.Text_Lambda([this]()
					{
						return BuildingDirection.IsEmpty() ? LOCTEXT("FromDescriptionOnly", "From the description only.") : FText::FromString(BuildingDirection);
					})
				]
			]
			// Generating board: agent progress.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 8.f)
			[
				SNew(SBox)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(bBuilding); })
				[
					SectionLabel(LOCTEXT("ProgressLabel", "AGENT PROGRESS"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.MaxDesiredHeight(180.f)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(bBuilding); })
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(StepsBox, SVerticalBox)
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 0.f)
			[
				SNew(SBox)
				.HeightOverride(44.f)
				[
					SNew(SButton)
					.ButtonStyle(&PrimaryButton())
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.IsEnabled_Lambda([this]() { return CanGenerate(); })
					.OnClicked(this, &STheatreGenerateWindow::OnGenerateClicked)
					[
						ButtonLabel(TAttribute<FText>::CreateLambda([this]()
						{
							const int32 Next = bBuilding ? BuildingVersion : (bHasSession ? Session.NextVersionNumber() : 1);
							return bBuilding ? FText::Format(LOCTEXT("GeneratingButton", "Generating v{0}..."), FText::AsNumber(Next))
								: FText::Format(LOCTEXT("GenerateButton", "Generate version v{0}"), FText::AsNumber(Next));
						}), FLinearColor::White)
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(SBox)
				.HeightOverride(40.f)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(bBuilding); })
				[
					SNew(SButton)
					.ButtonStyle(&OutlineButton())
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked(this, &STheatreGenerateWindow::OnStopClicked)
					[
						ButtonLabel(LOCTEXT("Stop", "Stop"), TextPrimary())
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(bBuilding); })
				.AutoWrapText(true)
				.Font(Small())
				.ColorAndOpacity(FSlateColor(TextMuted()))
				.Text_Lambda([this]()
				{
					return BuildingVersion > 1
						? FText::Format(LOCTEXT("StopNoteMany", "v1 to v{0} stay as they were. Stopping marks v{1} stopped."), FText::AsNumber(BuildingVersion - 1), FText::AsNumber(BuildingVersion))
						: FText::Format(LOCTEXT("StopNoteOne", "Stopping marks v{0} stopped."), FText::AsNumber(BuildingVersion));
				})
			]
			// Discard all + Approve vN, the publish path under them.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 14.f, 0.f, 14.f)
			[
				SNew(SBox).HeightOverride(1.f)[SNew(SBorder).BorderImage(RuleBrush())]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(40.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(&OutlineButton())
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.IsEnabled_Lambda([this]() { return CanDiscard(); })
						.OnClicked(this, &STheatreGenerateWindow::OnDiscardClicked)
						[
							ButtonLabel(LOCTEXT("DiscardAll", "Discard all"), TextPrimary())
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						SNew(SButton)
						.ButtonStyle(&ApproveButton())
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.IsEnabled_Lambda([this]() { return CanApprove(); })
						.ToolTipText_Lambda([this]()
						{
							const FTheatreGenerateVersion* Row = GetShownRow();
							if (Row && Row->State != ETheatreGenerateState::Ready)
							{
								return LOCTEXT("ApproveNotReady", "Only a ready version can be approved.");
							}
							FString Site;
							FText SiteError;
							return TheatreGenerateSite::Resolve(Session, Site, SiteError) ? FText::GetEmpty() : SiteError;
						})
						.OnClicked(this, &STheatreGenerateWindow::OnApproveClicked)
						[
							ButtonLabel(TAttribute<FText>::CreateLambda([this]()
							{
								return ShownVersion > 0 && !bBuilding ? FText::Format(LOCTEXT("ApproveVersion", "Approve v{0}"), FText::AsNumber(ShownVersion))
									: LOCTEXT("Approve", "Approve");
							}), FLinearColor::White)
						]
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Font(Small())
				.ColorAndOpacity(FSlateColor(TextMuted()))
				.Text_Lambda([this]()
				{
					return bBuilding ? LOCTEXT("OffWhileBuilding", "Approve and Discard are off while a version is being built.") : GetPublishLineText();
				})
			]
			// Versions.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 8.f)
			[
				SectionLabel(LOCTEXT("VersionsLabel", "VERSIONS"))
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
				[
					SAssignNew(VersionsBox, SVerticalBox)
				]
			]
		];
}

void STheatreGenerateWindow::RebuildVersions()
{
	using namespace TheatreGenerateLook;
	if (!VersionsBox.IsValid())
	{
		return;
	}
	VersionsBox->ClearChildren();
	if (!bHasSession || Session.Versions.Num() == 0)
	{
		VersionsBox->AddSlot()
		.AutoHeight()
		[
			SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextMuted())).Text(LOCTEXT("NoVersions", "No versions yet."))
		];
		return;
	}

	const int32 Latest = Session.Versions[0].Version;	 // sorted newest first
	for (const FTheatreGenerateVersion& Row : Session.Versions)
	{
		FString RowLabel = FString::Printf(TEXT("v%d"), Row.Version);
		if (Row.Version == Latest)
		{
			RowLabel += TEXT(" \u00B7 latest");
		}
		if (Row.State != ETheatreGenerateState::Ready)
		{
			RowLabel += TEXT(" \u00B7 ") + TheatreGenerateJson::StateToString(Row.State);
		}
		const FString Sub = Row.Direction.IsEmpty() ? FString(TEXT("from the description only")) : Row.Direction;
		const int32 Version = Row.Version;
		const bool bSelected = Version == ShownVersion;

		VersionsBox->AddSlot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 6.f)
		[
			SNew(SButton)
			.ButtonStyle(&FlatButton())
			.ContentPadding(FMargin(0.f))
			.ToolTipText(FText::FromString(Row.DraftLayer.IsEmpty() ? Sub : FString::Printf(TEXT("%s\n%s%s"), *Sub, *Row.DraftLayer,
				Row.Created.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("\nCreated %s"), *Row.Created))))
			.OnClicked_Lambda([this, Version]()
			{
				if (Version != ShownVersion)
				{
					SelectVersion(Version, /*bForceReload*/ false);
				}
				return FReply::Handled();
			})
			[
				SNew(SBorder)
				.BorderImage(bSelected ? RowSelected() : RowNormal())
				.Padding(FMargin(8.f, 6.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SBox).WidthOverride(40.f).HeightOverride(40.f)[SNew(SBorder).BorderImage(ThumbBrush(Row.State))]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Font(Label()).ColorAndOpacity(FSlateColor(TextPrimary())).Text(FText::FromString(RowLabel))
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
						[
							SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextSecondary()))
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.Text(FText::FromString(Sub))
						]
					]
				]
			]
		];
	}
}

void STheatreGenerateWindow::RebuildSteps()
{
	using namespace TheatreGenerateLook;
	if (!StepsBox.IsValid())
	{
		return;
	}
	StepsBox->ClearChildren();
	const TArray<FTheatreGenerateStep>& Steps = Mapper.GetSteps();
	if (Steps.Num() == 0)
	{
		StepsBox->AddSlot()
		.AutoHeight()
		[
			SNew(STextBlock).Font(Body()).ColorAndOpacity(FSlateColor(TextMuted())).Text(LOCTEXT("Waiting", "Waiting for the agent..."))
		];
		return;
	}
	for (int32 Index = 0; Index < Steps.Num(); ++Index)
	{
		const FTheatreGenerateStep& Step = Steps[Index];
		const bool bRunning = bBuilding && Index == Steps.Num() - 1 && !Step.bDone;
		TSharedRef<SWidget> Icon = SNullWidget::NullWidget;
		if (Step.bError)
		{
			Icon = SNew(SBox).WidthOverride(8.f).HeightOverride(8.f)[SNew(SBorder).BorderImage(ErrorDot())];
		}
		else if (bRunning)
		{
			Icon = SNew(SCircularThrobber).Radius(6.f);
		}
		else
		{
			Icon = SNew(SBox).WidthOverride(8.f).HeightOverride(8.f)[SNew(SBorder).BorderImage(DoneDot())];
		}

		StepsBox->AddSlot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 10.f, 0.f)
			[
				SNew(SBox).WidthOverride(14.f).HAlign(HAlign_Center).VAlign(VAlign_Center)[Icon]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Font(bRunning ? Label() : Body())
				.ColorAndOpacity(FSlateColor(bRunning ? TextPrimary() : TextSecondary()))
				.ToolTipText(FText::FromString(Step.Text))
				.Text(FText::FromString(Step.DisplayLabel()))
			]
		];
	}
}

TSharedRef<SWidget> STheatreGenerateWindow::BuildApproveOverlay()
{
	using namespace TheatreGenerateLook;

	auto NumberedLine = [](const FString& Number, const TAttribute<FText>& Text) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 10.f, 0.f)
			[
				SNew(STextBlock).Font(Label()).ColorAndOpacity(FSlateColor(Accent())).Text(FText::FromString(Number))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(STextBlock).AutoWrapText(true).Font(Body()).ColorAndOpacity(FSlateColor(TextSecondary())).Text(Text)
			];
	};
	auto PathBlock = [](const TAttribute<FText>& Text) -> TSharedRef<SWidget>
	{
		return SNew(SBorder)
			.BorderImage(CardBrush())
			.Padding(FMargin(10.f, 8.f))
			[
				SNew(STextBlock).AutoWrapText(true).Font(Mono()).ColorAndOpacity(FSlateColor(TextPrimary())).Text(Text)
			];
	};

	return SNew(SBorder)
		.Visibility_Lambda([this]() { return bApproveConfirmOpen ? EVisibility::Visible : EVisibility::Collapsed; })
		.BorderImage(Dim())
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(560.f)
			[
				SNew(SBorder)
				.BorderImage(DialogCard())
				.Padding(28.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 16.f, 0.f)
						[
							SNew(SBox).WidthOverride(72.f).HeightOverride(72.f)[SNew(SBorder).BorderImage(ThumbBrush(ETheatreGenerateState::Ready))]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(STextBlock).Font(Title()).ColorAndOpacity(FSlateColor(TextPrimary()))
								.Text_Lambda([this]()
								{
									return FText::Format(LOCTEXT("ApproveTitle", "Approve {0} v{1}?"),
										FText::FromString(bHasSession && !Session.Asset.Name.IsEmpty() ? Session.Asset.Name : AssetName), FText::AsNumber(ShownVersion));
								})
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
							[
								SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextMuted()))
								.Text_Lambda([this]()
								{
									const FTheatreGenerateVersion* Row = GetShownRow();
									FString Line = FString::Printf(TEXT("%s \u00B7 %s"), *AssetType, *Category);
									if (Row && Row->bHasBounds)
									{
										Line += TEXT(" \u00B7 ") + SizeLine(*Row);
									}
									return FText::FromString(Line);
								})
							]
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 20.f, 0.f, 0.f)
					[
						NumberedLine(TEXT("1"), TAttribute<FText>::CreateLambda([this]()
						{
							return FText::Format(LOCTEXT("ApproveStep1", "v{0} is flattened and published as the asset, with the same layout every published asset has:"),
								FText::AsNumber(ShownVersion));
						}))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(22.f, 10.f, 0.f, 0.f)
					[
						PathBlock(TAttribute<FText>::CreateLambda([this]()
						{
							FString Site;
							FText SiteError;
							if (!TheatreGenerateSite::Resolve(Session, Site, SiteError))
							{
								Site = SiteError.ToString();
							}
							return FText::FromString(FString::Printf(TEXT("%s\n%s (local copy)"),
								*Site,
								Session.PublishDirLocal.IsEmpty() ? TEXT("(path not reported)") : *Session.PublishDirLocal));
						}))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 10.f, 0.f, 0.f)
					[
						NumberedLine(TEXT("2"), LOCTEXT("ApproveStep2", "Its tile in the asset library loses \"Not generated\" and can be dragged into a shot."))
					]
					// The canvas's open question, answered by the lead (doc 135 s0 ruling 2).
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 20.f, 0.f, 0.f)
					[
						SNew(SBorder)
						.BorderImage(InfoBanner())
						.Padding(FMargin(14.f, 12.f))
						[
							SNew(STextBlock).AutoWrapText(true).Font(Body()).ColorAndOpacity(FSlateColor(TextPrimary()))
							.Text_Lambda([this]()
							{
								FString Site;
								FText SiteError;
								if (!TheatreGenerateSite::Resolve(Session, Site, SiteError))
								{
									return SiteError;
								}
								return FText::Format(LOCTEXT("ApproveNote", "Publishes to {0} and keeps a local copy. An approved asset is final: it cannot be approved again here."),
									FText::FromString(Site));
							})
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Right)
					.Padding(0.f, 20.f, 0.f, 0.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 10.f, 0.f)
						[
							SNew(SBox).HeightOverride(40.f)
							[
								SNew(SButton).ButtonStyle(&OutlineButton()).VAlign(VAlign_Center)
								.OnClicked(this, &STheatreGenerateWindow::OnApproveBack)
								[
									ButtonLabel(LOCTEXT("ApproveBack", "Back"), TextPrimary())
								]
							]
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SBox).HeightOverride(40.f)
							[
								SNew(SButton).ButtonStyle(&PrimaryButton()).VAlign(VAlign_Center)
								.OnClicked(this, &STheatreGenerateWindow::OnApproveConfirmed)
								[
									ButtonLabel(LOCTEXT("ApproveAndPublish", "Approve and publish"), FLinearColor::White)
								]
							]
						]
					]
				]
			]
		];
}

#undef LOCTEXT_NAMESPACE
