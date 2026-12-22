// Copyright Mihira Visual Labs Pvt Ltd.

#include "Generate/STheatreGenerateTab.h"

#include "Generate/STheatreGeneratePreviewViewport.h"
#include "Generate/TheatreGenerateBuildService.h"
#include "Generate/TheatreGenerateHost.h"

#include "FTheatreAppStyle.h"
#include "TheatreAssetLibrarySubsystem.h"
#include "TheatreSiteRoot.h"
#include "Widgets/STheatreConfirmDialog.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "DesktopPlatformModule.h"
#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "IDesktopPlatform.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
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
			FMath::RoundToInt32(Row.BoundsCm.X), FMath::RoundToInt32(Row.BoundsCm.Y), FMath::RoundToInt32(Row.BoundsCm.Z));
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

namespace TheatreGenerateReferences
{
	/** The agent host refuses a reference larger than this (doc 140 s6); refused here first, by name. */
	constexpr int64 MaxBytes = 20 * 1024 * 1024;
	constexpr float ThumbSize = 56.f;

	bool IsImageExtension(const FString& Path)
	{
		const FString Ext = FPaths::GetExtension(Path).ToLower();
		return Ext == TEXT("png") || Ext == TEXT("jpg") || Ext == TEXT("jpeg") || Ext == TEXT("webp");
	}

	/** One path from a pasted line: quotes and surrounding blanks dropped, made absolute. Empty when nothing is left. */
	FString CleanPastedPath(const FString& Line)
	{
		FString Path = Line.TrimStartAndEnd();
		Path.TrimQuotesInline();
		Path.TrimStartAndEndInline();
		if (Path.IsEmpty())
		{
			return Path;
		}
		Path = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Path);
		return Path;
	}
}

struct STheatreGenerateTab::FThumbnail
{
	TStrongObjectPtr<UTexture2D> Texture;
	FSlateBrush Brush;
	bool bLoaded = false;
};

// --- widget ----------------------------------------------------------------------------------------------------------

void STheatreGenerateTab::Construct(const FArguments& InArgs)
{
	Target = InArgs._Target;
	Key = Target.Key();
	Proj = InArgs._Proj;

	if (!TheatreAssetGenerate::MakeKwargs(Target.Type, Target.Category, Target.Code, BaseKwargs, KwargsError))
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

	if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get())
	{
		StateChangedHandle = Service->OnBuildStateChanged.AddSP(this, &STheatreGenerateTab::HandleBuildStateChanged);
		StepsChangedHandle = Service->OnJobStepsChanged.AddSP(this, &STheatreGenerateTab::HandleJobStepsChanged);
		bApproved = Service->WasApproved(Key);
	}
	bWasBuilding = IsBuilding();
	SeenBuildingVersion = GetBuildingVersion();

	if (LoadSession())
	{
		FinishStaleBuildingRows();
		if (!Session.bAllowed)
		{
			SetBanner(Session.Refusal.IsEmpty() ? FString(TEXT("This asset cannot be generated here.")) : Session.Refusal, true);
		}
		// A build already running for this key (e.g. a seed's v001): show it, so its parts are seen landing.
		SelectVersion(bWasBuilding && SeenBuildingVersion > 0 ? SeenBuildingVersion : Session.DefaultShownVersion(), /*bForceReload*/ false);
	}
	// A build that ended while no tab showed this asset (a seed's v001): its outcome is the first thing said here.
	FTheatreGenerateOutcome Outcome;
	if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get(); Service && Service->TakeOutcome(Key, Outcome))
	{
		SetBanner(Outcome.Text, Outcome.bError);
	}
	RebuildVersions();
	RebuildSteps();
	RebuildReferences();
}

STheatreGenerateTab::~STheatreGenerateTab()
{
	// The build is the service's and goes on (doc 140 s2). Only the subscriptions end here; the shared viewport is the
	// host's and is re-claimed by the next foreground tab.
	if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get())
	{
		Service->OnBuildStateChanged.Remove(StateChangedHandle);
		Service->OnJobStepsChanged.Remove(StepsChangedHandle);
	}
}

void STheatreGenerateTab::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	// The catalog description is a warehouse (network) read on the game thread: done when the tab is first SEEN, never
	// for a tab opened in the background by a finished build or a sequence reopen.
	if (!bDescribed && BaseKwargs.IsValid())
	{
		bDescribed = true;
		LoadSession(/*bDescribe*/ true);
	}
	// Only the foreground tab of a stack is ticked: that is the tab the one shared viewport belongs in.
	if (ViewportSlot.IsValid() && TheatreGenerateHost::ClaimViewport(StaticCastSharedRef<STheatreGenerateTab>(AsShared()), ViewportSlot.ToSharedRef()))
	{
		ShowSelectedVersion(/*bForceReload*/ false);
	}
}

FText STheatreGenerateTab::GetLabel() const
{
	return FText::FromString(bHasSession && !Session.Asset.Name.IsEmpty() ? Session.Asset.Name : Target.DisplayName());
}

TSharedPtr<STheatreGeneratePreviewViewport> STheatreGenerateTab::Viewport() const
{
	return TheatreGenerateHost::GetViewportFor(this);
}

// --- theatre_py --------------------------------------------------------------------------------------------------------

TSharedRef<FJsonObject> STheatreGenerateTab::CopyKwargs() const
{
	TSharedRef<FJsonObject> Copy = MakeShared<FJsonObject>();
	if (BaseKwargs.IsValid())
	{
		Copy->Values = BaseKwargs->Values;
	}
	return Copy;
}

bool STheatreGenerateTab::CallGenerate(const FString& Command, const TSharedRef<FJsonObject>& Kwargs, FString& OutJson)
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

bool STheatreGenerateTab::LoadSession(bool bDescribe)
{
	FString Json;
	TSharedRef<FJsonObject> Kwargs = CopyKwargs();
	if (!bDescribe)
	{
		Kwargs->SetBoolField(TEXT("describe"), false);
	}
	if (!CallGenerate(TEXT("generate_session_open"), Kwargs, Json))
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
	if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get())
	{
		Service->NoteSession(Key, Session.Versions);
	}
	return true;
}

void STheatreGenerateTab::FinishStaleBuildingRows()
{
	// The build service is the only builder (doc 140 s2), so a `building` row it is not building is left over from a closed
	// or crashed editor: its request died with that editor. Mark it stopped (the contract's own state). The row the
	// service IS building (a seed's v001 running while this tab opens) is left alone.
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	TArray<int32> Stale;
	for (const FTheatreGenerateVersion& Row : Session.Versions)
	{
		if (Row.State == ETheatreGenerateState::Building && !(Service && Service->IsBuildingVersion(Key, Row.Version)))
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

void STheatreGenerateTab::FinishVersion(int32 Version, ETheatreGenerateState State)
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
	}
}

// --- the build service ---------------------------------------------------------------------------------------------------

bool STheatreGenerateTab::IsBuilding() const
{
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	return Service && Service->IsBuilding(Key);
}

bool STheatreGenerateTab::IsQueued() const
{
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	return Service && Service->IsQueued(Key);
}

int32 STheatreGenerateTab::GetBuildingVersion() const
{
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	const FTheatreGenerateActiveJob* Job = Service ? Service->GetActiveJob(Key) : nullptr;
	return Job ? Job->Version : 0;
}

FString STheatreGenerateTab::GetBuildingDirection() const
{
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	const FTheatreGenerateActiveJob* Job = Service ? Service->GetActiveJob(Key) : nullptr;
	return Job ? Job->Direction : FString();
}

void STheatreGenerateTab::HandleBuildStateChanged(const FString& ChangedKey)
{
	if (ChangedKey != Key)
	{
		return;
	}
	UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	const bool bNowBuilding = IsBuilding();
	const int32 NowVersion = GetBuildingVersion();
	if (Service && Service->WasApproved(Key))
	{
		bApproved = true;
	}

	if (bNowBuilding && (!bWasBuilding || NowVersion != SeenBuildingVersion))
	{
		// Started: the begin call added the row. Watch the parts land: the agent's tools author this layer in-process
		// (theatre_dispatch via /exec), the same Sdf layer object the preview stage holds, so its USD notices update it live.
		LoadSession();
		SetBanner(FString(), false);
		if (NowVersion > 0)
		{
			SelectVersion(NowVersion, /*bForceReload*/ true);
		}
	}
	else if (!bNowBuilding && bWasBuilding)
	{
		// Finished (ready / failed / stopped): a fresh open of the finished layer, so what is shown is what it now holds.
		const int32 Finished = SeenBuildingVersion;
		LoadSession();
		SelectVersion(Finished > 0 ? Finished : Session.DefaultShownVersion(), /*bForceReload*/ true);
	}
	bWasBuilding = bNowBuilding;
	SeenBuildingVersion = NowVersion;

	FTheatreGenerateOutcome Outcome;
	if (Service && Service->TakeOutcome(Key, Outcome))
	{
		SetBanner(Outcome.Text, Outcome.bError);
	}
	RebuildVersions();
	RebuildSteps();
}

void STheatreGenerateTab::HandleJobStepsChanged(const FString& ChangedKey)
{
	if (ChangedKey != Key)
	{
		return;
	}
	// A sign-in warning arrives this way too (the request still goes out).
	FTheatreGenerateOutcome Outcome;
	if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get(); Service && Service->TakeOutcome(Key, Outcome))
	{
		SetBanner(Outcome.Text, Outcome.bError);
	}
	RebuildSteps();
}

// --- actions -------------------------------------------------------------------------------------------------------------

bool STheatreGenerateTab::CanGenerate() const
{
	return bHasSession && Session.bAllowed && BaseKwargs.IsValid() && !Proj.IsEmpty() && !IsBuilding() && !IsQueued() && !bApproved && !bApproveConfirmOpen;
}

bool STheatreGenerateTab::CanApprove() const
{
	const FTheatreGenerateVersion* Row = GetShownRow();
	FString Site;
	FText SiteError;
	return Row && Row->State == ETheatreGenerateState::Ready && !IsBuilding() && !IsQueued() && !bApproved && Session.bAllowed
		&& TheatreGenerateSite::Resolve(Session, Site, SiteError);
}

bool STheatreGenerateTab::CanDiscard() const
{
	return bHasSession && Session.Versions.Num() > 0 && !IsBuilding() && !IsQueued() && !bApproved && !bApproveConfirmOpen;
}

const FTheatreGenerateVersion* STheatreGenerateTab::GetShownRow() const
{
	return bHasSession ? Session.FindVersion(ShownVersion) : nullptr;
}

FReply STheatreGenerateTab::OnGenerateClicked()
{
	UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	if (!CanGenerate() || !Service)
	{
		return FReply::Handled();
	}
	UTheatreGenerateBuildService::FRequest Request;
	Request.Target = Target;
	Request.Direction = DirectionBox.IsValid() ? DirectionBox->GetText().ToString().TrimStartAndEnd() : FString();
	Request.ReferenceImages = Service->GetReferences(Key);
	FString Error;
	if (!Service->Enqueue(Request, Error))
	{
		SetBanner(Error, true);
		return FReply::Handled();
	}
	if (DirectionBox.IsValid())
	{
		DirectionBox->SetText(FText::GetEmpty());
	}
	const FString Ahead = Service->GetActiveName();
	SetBanner(Ahead.IsEmpty() ? FString(TEXT("Queued: it starts in a moment."))
		: FString::Printf(TEXT("Queued behind %s: one agent build runs at a time."), *Ahead), false);
	RebuildSteps();
	return FReply::Handled();
}

FReply STheatreGenerateTab::OnStopClicked()
{
	if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get())
	{
		Service->Stop(Key);	// OnBuildStateChanged reloads this tab and shows the outcome
	}
	return FReply::Handled();
}

FReply STheatreGenerateTab::OnDiscardClicked()
{
	if (!CanDiscard())
	{
		return FReply::Handled();
	}
	// Not on the canvas: deleting every version is irreversible, so it is confirmed like any other destructive action.
	const bool bConfirmed = STheatreConfirmDialog::Ask(
		LOCTEXT("DiscardWindowTitle", "Discard all versions"),
		FText::Format(LOCTEXT("DiscardTitle", "Discard every version of {0}?"), FText::FromString(Target.DisplayName())),
		LOCTEXT("DiscardMessage", "This deletes all versions and their drafts from your local work area. Nothing published is touched. It cannot be undone."),
		LOCTEXT("DiscardConfirm", "Discard all"),
		/*bDestructive*/ true);
	if (!bConfirmed)
	{
		return FReply::Handled();
	}

	// Release the drafts before their folders are deleted (a stage holds its layers; a crate can be memory-mapped).
	if (const TSharedPtr<STheatreGeneratePreviewViewport> View = Viewport())
	{
		View->ClearStage();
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

FReply STheatreGenerateTab::OnApproveClicked()
{
	if (CanApprove())
	{
		bApproveConfirmOpen = true;
	}
	return FReply::Handled();
}

FReply STheatreGenerateTab::OnApproveBack()
{
	bApproveConfirmOpen = false;
	return FReply::Handled();
}

FReply STheatreGenerateTab::OnApproveConfirmed()
{
	bApproveConfirmOpen = false;
	if (!CanApprove())
	{
		return FReply::Handled();
	}
	const int32 Version = ShownVersion;

	// The publish flattens and copies the draft: release it from the preview first.
	if (const TSharedPtr<STheatreGeneratePreviewViewport> View = Viewport())
	{
		View->ClearStage();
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
			if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get())
			{
				Service->NoteApproved(Key);
			}
			// Doc 140 s4: the user's Approve is the action that may write master - swap this code's stand-ins in the open
			// sequence through the tag sweep (only when its plan has prims for the code; refusals are shown).
			UTheatreGenerateBuildService::SweepAfterApprove(Target);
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

void STheatreGenerateTab::SelectVersion(int32 Version, bool bForceReload)
{
	ShownVersion = Version;
	ShowSelectedVersion(bForceReload);
	RebuildVersions();
}

void STheatreGenerateTab::ShowSelectedVersion(bool bForceReload)
{
	const TSharedPtr<STheatreGeneratePreviewViewport> View = Viewport();
	if (!View.IsValid())
	{
		return;	// a background tab: shown when it comes to the foreground and claims the viewport
	}
	const FTheatreGenerateVersion* Row = GetShownRow();
	if (!Row || Row->DraftLayer.IsEmpty())
	{
		View->ClearStage();
		return;
	}
	FString Error;
	if (!View->ShowLayer(Row->DraftLayer, bForceReload, Error))
	{
		SetBanner(Error, true);
	}
}

// --- reference strip (doc 140 s6) ---------------------------------------------------------------------------------------

FReply STheatreGenerateTab::OnAddReferenceFiles()
{
	IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
	if (!Desktop)
	{
		SetBanner(TEXT("No file dialog is available here: paste the image paths instead."), true);
		return FReply::Handled();
	}
	void* ParentWindow = nullptr;
	if (const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(AsShared()))
	{
		ParentWindow = Window->GetNativeWindow() ? Window->GetNativeWindow()->GetOSWindowHandle() : nullptr;
	}
	TArray<FString> Files;
	const TArray<FString>& Existing = UTheatreGenerateBuildService::Get() ? UTheatreGenerateBuildService::Get()->GetReferences(Key) : TArray<FString>();
	const bool bPicked = Desktop->OpenFileDialog(ParentWindow, TEXT("Add reference images"),
		Existing.Num() > 0 ? FPaths::GetPath(Existing.Last()) : FString(), FString(),
		TEXT("Images (*.png, *.jpg, *.jpeg, *.webp)|*.png;*.jpg;*.jpeg;*.webp"), EFileDialogFlags::Multiple, Files);
	if (bPicked)
	{
		AddReferences(Files);
	}
	return FReply::Handled();
}

FReply STheatreGenerateTab::OnAddReferencePaths()
{
	if (!ReferencePathBox.IsValid())
	{
		return FReply::Handled();
	}
	TArray<FString> Lines;
	ReferencePathBox->GetText().ToString().ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
	AddReferences(Lines);
	ReferencePathBox->SetText(FText::GetEmpty());
	return FReply::Handled();
}

void STheatreGenerateTab::AddReferences(const TArray<FString>& Paths)
{
	UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	if (!Service)
	{
		return;
	}
	TArray<FString> Current = Service->GetReferences(Key);
	TArray<FString> Refused;
	for (const FString& Raw : Paths)
	{
		const FString Path = TheatreGenerateReferences::CleanPastedPath(Raw);
		if (Path.IsEmpty() || Current.Contains(Path))
		{
			continue;
		}
		const int64 Size = IFileManager::Get().FileSize(*Path);
		if (Size < 0)
		{
			Refused.Add(FString::Printf(TEXT("%s (no such file)"), *Path));
		}
		else if (!TheatreGenerateReferences::IsImageExtension(Path))
		{
			Refused.Add(FString::Printf(TEXT("%s (not a .png / .jpg / .webp image)"), *Path));
		}
		else if (Size > TheatreGenerateReferences::MaxBytes)
		{
			Refused.Add(FString::Printf(TEXT("%s (larger than 20 MB)"), *Path));
		}
		else
		{
			Current.Add(Path);
		}
	}
	Service->SetReferences(Key, MoveTemp(Current));
	if (Refused.Num() > 0)
	{
		SetBanner(FString::Printf(TEXT("Not added:\n%s"), *FString::Join(Refused, TEXT("\n"))), true);
	}
	RebuildReferences();
}

void STheatreGenerateTab::RemoveReference(const FString& Path)
{
	if (UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get())
	{
		TArray<FString> Current = Service->GetReferences(Key);
		Current.Remove(Path);
		Service->SetReferences(Key, MoveTemp(Current));
	}
	Thumbnails.Remove(Path);
	RebuildReferences();
}

const FSlateBrush* STheatreGenerateTab::GetThumbnail(const FString& Path)
{
	TSharedPtr<FThumbnail>& Thumb = Thumbnails.FindOrAdd(Path);
	if (!Thumb.IsValid())
	{
		Thumb = MakeShared<FThumbnail>();
		// Plain image file through the loader the library's thumbnails use; no asset, no import. Kept alive by this tab.
		if (UTexture2D* Texture = FImageUtils::ImportFileAsTexture2D(Path))
		{
			Thumb->Texture.Reset(Texture);
			Thumb->Brush.SetResourceObject(Texture);
			Thumb->Brush.ImageSize = FVector2D(TheatreGenerateReferences::ThumbSize, TheatreGenerateReferences::ThumbSize);
			Thumb->Brush.DrawAs = ESlateBrushDrawType::Image;
			Thumb->bLoaded = true;
		}
	}
	return Thumb->bLoaded ? &Thumb->Brush : nullptr;
}

TSharedRef<SWidget> STheatreGenerateTab::BuildReferenceStrip()
{
	using namespace TheatreGenerateLook;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 6.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SectionLabel(LOCTEXT("ReferencesLabel", "REFERENCE IMAGES · SENT WITH THE NEXT VERSION"))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(&ToolbarButton())
				.IsEnabled_Lambda([this]() { return !IsBuilding(); })
				.ToolTipText(LOCTEXT("AddFilesTip", "Pick image files (.png, .jpg, .webp; up to 20 MB each). Kept for this asset until the editor closes."))
				.OnClicked(this, &STheatreGenerateTab::OnAddReferenceFiles)
				[
					SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextPrimary())).Text(LOCTEXT("AddFiles", "Add files..."))
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SBox)
				.HeightOverride(30.f)
				[
					SAssignNew(ReferencePathBox, SMultiLineEditableTextBox)
					.Style(&DirectionStyle())
					.Font(Small())
					.HintText(LOCTEXT("PastePathsHint", "or paste image paths, one per line"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f).VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(&ToolbarButton())
				.IsEnabled_Lambda([this]() { return ReferencePathBox.IsValid() && !ReferencePathBox->GetText().IsEmpty(); })
				.OnClicked(this, &STheatreGenerateTab::OnAddReferencePaths)
				[
					SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextPrimary())).Text(LOCTEXT("AddPaths", "Add"))
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 6.f, 0.f, 0.f)
		[
			SAssignNew(ReferencesBox, SWrapBox)
			.UseAllottedSize(true)
			.InnerSlotPadding(FVector2D(6.f, 6.f))
		];
}

void STheatreGenerateTab::RebuildReferences()
{
	using namespace TheatreGenerateLook;
	if (!ReferencesBox.IsValid())
	{
		return;
	}
	ReferencesBox->ClearChildren();
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	if (!Service)
	{
		return;
	}
	for (const FString& Path : Service->GetReferences(Key))
	{
		const FSlateBrush* Brush = GetThumbnail(Path);
		const FString Name = FPaths::GetCleanFilename(Path);
		ReferencesBox->AddSlot()
		[
			SNew(SBox)
			.WidthOverride(TheatreGenerateReferences::ThumbSize)
			.HeightOverride(TheatreGenerateReferences::ThumbSize)
			.ToolTipText(FText::FromString(Path))
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SBorder)
					.BorderImage(CardBrush())
					.Padding(0.f)
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					[
						Brush
							? StaticCastSharedRef<SWidget>(SNew(SImage).Image(Brush))
							: StaticCastSharedRef<SWidget>(SNew(STextBlock).Font(Small()).AutoWrapText(true)
								.ColorAndOpacity(FSlateColor(TextMuted())).Text(FText::FromString(Name)))
					]
				]
				+ SOverlay::Slot()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Top)
				[
					SNew(SButton)
					.ButtonStyle(&FlatButton())
					.ContentPadding(FMargin(3.f, 0.f))
					.IsEnabled_Lambda([this]() { return !IsBuilding(); })
					.ToolTipText(LOCTEXT("RemoveReference", "Remove this image"))
					.OnClicked_Lambda([this, Path]() { RemoveReference(Path); return FReply::Handled(); })
					[
						SNew(STextBlock).Font(Label()).ColorAndOpacity(FSlateColor(TextPrimary())).Text(FText::FromString(TEXT("x")))
					]
				]
			]
		];
	}
}

// --- view ------------------------------------------------------------------------------------------------------------------

void STheatreGenerateTab::SetBanner(const FString& Text, bool bError)
{
	BannerText = Text;
	bBannerIsError = bError && !Text.IsEmpty();
	if (bBannerIsError)
	{
		UE_LOG(LogTemp, Warning, TEXT("Generate It [%s]: %s"), *Key, *Text);
	}
}

void STheatreGenerateTab::SetMode(ETheatreGeneratePreviewMode Mode)
{
	if (const TSharedPtr<STheatreGeneratePreviewViewport> View = Viewport())
	{
		View->SetMode(Mode);
	}
}

FText STheatreGenerateTab::GetBadgeText() const
{
	if (bApproved)
	{
		return LOCTEXT("BadgePublished", "Published");
	}
	if (IsBuilding())
	{
		return FText::Format(LOCTEXT("BadgeGenerating", "Generating v{0}"), FText::AsNumber(GetBuildingVersion()));
	}
	if (IsQueued())
	{
		return LOCTEXT("BadgeQueued", "Queued");
	}
	return LOCTEXT("BadgeNotGenerated", "Not generated");
}

FText STheatreGenerateTab::GetShownText() const
{
	const TSharedPtr<STheatreGeneratePreviewViewport> View = Viewport();
	return ShownVersion > 0 && View.IsValid() && !View->GetShownLayer().IsEmpty()
		? FText::Format(LOCTEXT("ShowingVersion", "Showing v{0}"), FText::AsNumber(ShownVersion))
		: LOCTEXT("ShowingNothing", "Nothing shown");
}

FText STheatreGenerateTab::GetSizeText() const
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
		FMath::RoundToInt32(Row->BoundsCm.X), FMath::RoundToInt32(Row->BoundsCm.Y), FMath::RoundToInt32(Row->BoundsCm.Z)));
}

FText STheatreGenerateTab::GetPublishLineText() const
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

FText STheatreGenerateTab::GetBuildingStatusText() const
{
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	const FTheatreGenerateActiveJob* Job = Service ? Service->GetActiveJob(Key) : nullptr;
	FString Current;
	if (Job)
	{
		for (int32 Index = Job->Mapper.GetSteps().Num() - 1; Index >= 0 && Current.IsEmpty(); --Index)
		{
			Current = Job->Mapper.GetSteps()[Index].DisplayLabel(80);
		}
	}
	const int32 Version = GetBuildingVersion();
	return FText::FromString(Current.IsEmpty()
		? FString::Printf(TEXT("The set-design agent is building v%d"), Version)
		: FString::Printf(TEXT("The set-design agent is building v%d: %s"), Version, *Current));
}

TSharedRef<SWidget> STheatreGenerateTab::BuildViewportColumn()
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
				.BorderImage_Lambda([this, Mode]() { return Viewport().IsValid() && Viewport()->GetMode() == Mode ? ModeActive() : NoBrush(); })
				[
					SNew(STextBlock)
					.Text(Text)
					.Font(Label())
					.ColorAndOpacity_Lambda([this, Mode]()
					{
						return FSlateColor(Viewport().IsValid() && Viewport()->GetMode() == Mode ? FLinearColor::White : TextSecondary());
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
							if (Viewport().IsValid())
							{
								Viewport()->SetFigureVisible(!Viewport()->IsFigureVisible());
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Font(Label())
							.ColorAndOpacity(FSlateColor(TextPrimary()))
							.Text_Lambda([this]()
							{
								return Viewport().IsValid() && Viewport()->IsFigureVisible()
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
							if (Viewport().IsValid())
							{
								Viewport()->Frame();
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
				SAssignNew(ViewportSlot, SBox)
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this]()
				{
					return !IsBuilding() && Viewport().IsValid() && Viewport()->GetShownLayer().IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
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
				.Visibility_Lambda([this]() { return IsBuilding() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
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

TSharedRef<SWidget> STheatreGenerateTab::BuildPanel()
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
					.Text_Lambda([this]() { return FText::FromString(bHasSession && !Session.Asset.Name.IsEmpty() ? Session.Asset.Name : Target.DisplayName()); })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBorder)
					.Padding(FMargin(7.f, 2.f))
					.BorderImage_Lambda([this]() { return bApproved ? GreenChip() : (IsBuilding() ? AccentChip() : PlainChip()); })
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
				.Text(FText::FromString(FString::Printf(TEXT("Code %s \u00B7 %s \u00B7 %s \u00B7 set-design agent"), *Target.Code, *Target.Type, *Target.Category)))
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
					return IsBuilding() ? FText::Format(LOCTEXT("DirectionForLabel", "YOUR DIRECTION FOR V{0}"), FText::AsNumber(GetBuildingVersion()))
						: LOCTEXT("DirectionLabel", "YOUR DIRECTION");
				})
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(96.f)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(!IsBuilding()); })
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
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(IsBuilding()); })
				.BorderImage(CardBrush())
				.Padding(FMargin(14.f, 12.f))
				[
					SNew(STextBlock).AutoWrapText(true).Font(Body()).ColorAndOpacity(FSlateColor(TextSecondary()))
					.Text_Lambda([this]()
					{
						return GetBuildingDirection().IsEmpty() ? LOCTEXT("FromDescriptionOnly", "From the description only.") : FText::FromString(GetBuildingDirection());
					})
				]
			]
			// Reference images (doc 140 s6): sent with the next version as context.reference_images.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 12.f, 0.f, 0.f)
			[
				BuildReferenceStrip()
			]
			// Generating board: agent progress.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 16.f, 0.f, 8.f)
			[
				SNew(SBox)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(IsBuilding()); })
				[
					SectionLabel(LOCTEXT("ProgressLabel", "AGENT PROGRESS"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.MaxDesiredHeight(180.f)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(IsBuilding()); })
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
					.OnClicked(this, &STheatreGenerateTab::OnGenerateClicked)
					[
						ButtonLabel(TAttribute<FText>::CreateLambda([this]()
						{
							if (IsQueued())
							{
								return LOCTEXT("QueuedButton", "Queued...");
							}
							const int32 Next = IsBuilding() ? GetBuildingVersion() : (bHasSession ? Session.NextVersionNumber() : 1);
							return IsBuilding() ? FText::Format(LOCTEXT("GeneratingButton", "Generating v{0}..."), FText::AsNumber(Next))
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
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(IsBuilding() || IsQueued()); })
				[
					SNew(SButton)
					.ButtonStyle(&OutlineButton())
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.OnClicked(this, &STheatreGenerateTab::OnStopClicked)
					[
						ButtonLabel(TAttribute<FText>::CreateLambda([this]()
						{
							return IsQueued() ? LOCTEXT("RemoveFromQueue", "Remove from the queue") : LOCTEXT("Stop", "Stop");
						}), TextPrimary())
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this, VisibleIf]() { return VisibleIf(IsBuilding() || IsQueued()); })
				.AutoWrapText(true)
				.Font(Small())
				.ColorAndOpacity(FSlateColor(TextMuted()))
				.Text_Lambda([this]()
				{
					if (IsQueued())
					{
						const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
						const FString Ahead = Service ? Service->GetActiveName() : FString();
						return Ahead.IsEmpty() ? LOCTEXT("QueuedNoteNext", "Starts next: one agent build runs at a time.")
							: FText::Format(LOCTEXT("QueuedNote", "Waiting for {0} to finish: one agent build runs at a time."), FText::FromString(Ahead));
					}
					return GetBuildingVersion() > 1
						? FText::Format(LOCTEXT("StopNoteMany", "v1 to v{0} stay as they were. Stopping marks v{1} stopped."), FText::AsNumber(GetBuildingVersion() - 1), FText::AsNumber(GetBuildingVersion()))
						: FText::Format(LOCTEXT("StopNoteOne", "Stopping marks v{0} stopped."), FText::AsNumber(GetBuildingVersion()));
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
						.OnClicked(this, &STheatreGenerateTab::OnDiscardClicked)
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
						.OnClicked(this, &STheatreGenerateTab::OnApproveClicked)
						[
							ButtonLabel(TAttribute<FText>::CreateLambda([this]()
							{
								return ShownVersion > 0 && !IsBuilding() ? FText::Format(LOCTEXT("ApproveVersion", "Approve v{0}"), FText::AsNumber(ShownVersion))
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
					return IsBuilding() || IsQueued() ? LOCTEXT("OffWhileBuilding", "Approve and Discard are off while a version is being built or queued.") : GetPublishLineText();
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

void STheatreGenerateTab::RebuildVersions()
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

void STheatreGenerateTab::RebuildSteps()
{
	using namespace TheatreGenerateLook;
	if (!StepsBox.IsValid())
	{
		return;
	}
	StepsBox->ClearChildren();
	static const TArray<FTheatreGenerateStep> NoSteps;
	const UTheatreGenerateBuildService* Service = UTheatreGenerateBuildService::Get();
	const FTheatreGenerateActiveJob* Job = Service ? Service->GetActiveJob(Key) : nullptr;
	const TArray<FTheatreGenerateStep>& Steps = Job ? Job->Mapper.GetSteps() : NoSteps;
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
		const bool bRunning = IsBuilding() && Index == Steps.Num() - 1 && !Step.bDone;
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

TSharedRef<SWidget> STheatreGenerateTab::BuildApproveOverlay()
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
										FText::FromString(bHasSession && !Session.Asset.Name.IsEmpty() ? Session.Asset.Name : Target.DisplayName()), FText::AsNumber(ShownVersion));
								})
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
							[
								SNew(STextBlock).Font(Small()).ColorAndOpacity(FSlateColor(TextMuted()))
								.Text_Lambda([this]()
								{
									const FTheatreGenerateVersion* Row = GetShownRow();
									FString Line = FString::Printf(TEXT("%s \u00B7 %s"), *Target.Type, *Target.Category);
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
								.OnClicked(this, &STheatreGenerateTab::OnApproveBack)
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
								.OnClicked(this, &STheatreGenerateTab::OnApproveConfirmed)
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
