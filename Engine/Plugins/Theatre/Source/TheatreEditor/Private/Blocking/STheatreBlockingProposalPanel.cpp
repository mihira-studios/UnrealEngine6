// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingProposalPanel.h"

#include "Blocking/TheatreBlockingProposal.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"

#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingProposalPanel"

namespace
{
	FSlateColor ProposalColour(const TCHAR* Token)
	{
		return FSlateColor(FTheatreAppStyle::Get().GetColor(Token));
	}

	// Not a theme token: a warning colour for blockers / broken state, which the theme has no name for.
	const FLinearColor WarningColour(0.95f, 0.70f, 0.15f, 1.f);

	FString LastSegmentOf(const FString& Path)
	{
		int32 Slash = INDEX_NONE;
		return Path.FindLastChar(TEXT('/'), Slash) ? Path.Mid(Slash + 1) : Path;
	}

	/** One line for a take's BA1 solve prediction. Times after a moment chip carry "(unsynchronised)": a moment does not
	 *  synchronise participants in the preview (brief limit 2), so those times are single-character estimates. */
	FString PreviewLine(const FTheatreProposalPathPreview& P)
	{
		const FString Who = LastSegmentOf(P.PrimPath);
		if (!P.Skipped.IsEmpty())
		{
			return FString::Printf(TEXT("%s: path not previewed (%s)"), *Who, *P.Skipped);
		}
		if (!P.bOk)
		{
			// A prop / camera take that cannot record yet (e.g. a follower whose leader has no recording) has no path to
			// show: that is a finding about the proposal, not a failed solve.
			return P.bKinematic
				? FString::Printf(TEXT("%s: no path to show - %s"), *Who, *P.Message)
				: FString::Printf(TEXT("%s: path solve failed - %s"), *Who, *P.Message);
		}
		FString Times;
		for (int32 I = 0; I < P.ArriveSeconds.Num(); ++I)
		{
			if (!Times.IsEmpty())
			{
				Times += TEXT("   ");
			}
			Times += FString::Printf(TEXT("%s %.1fs%s"), P.MarkRefs.IsValidIndex(I) ? *P.MarkRefs[I] : TEXT("?"), P.ArriveSeconds[I],
				P.ArriveUnsynchronised.IsValidIndex(I) && P.ArriveUnsynchronised[I] ? TEXT(" (unsynchronised)") : TEXT(""));
		}
		// A follower / follow camera has no marks of its own to arrive at: its path is the line in the viewport.
		return Times.IsEmpty()
			? FString::Printf(TEXT("%s: predicted path %.1fs"), *Who, P.TotalSeconds)
			: FString::Printf(TEXT("%s: predicted path %.1fs - arrive %s"), *Who, P.TotalSeconds, *Times);
	}
}

void STheatreBlockingProposalPanel::Construct(const FArguments& /*InArgs*/)
{
	ChildSlot
	[
		SAssignNew(Host, SBox)
	];

	if (UTheatreBlockingProposalService* Service = UTheatreBlockingProposalService::Get())
	{
		ViewChangedHandle = Service->OnViewChanged.AddSP(this, &STheatreBlockingProposalPanel::Rebuild);
		Service->BeginObserving();
		bObserving = true;
	}
	Rebuild();
}

STheatreBlockingProposalPanel::~STheatreBlockingProposalPanel()
{
	if (UTheatreBlockingProposalService* Service = UTheatreBlockingProposalService::Get())
	{
		if (ViewChangedHandle.IsValid())
		{
			Service->OnViewChanged.Remove(ViewChangedHandle);
		}
		if (bObserving)
		{
			Service->EndObserving();
		}
	}
}

void STheatreBlockingProposalPanel::Rebuild()
{
	const UTheatreBlockingProposalService* Service = UTheatreBlockingProposalService::Get();
	if (!Host.IsValid())
	{
		return;
	}
	if (!Service || !Service->GetView().bValid)
	{
		Host->SetContent(SNullWidget::NullWidget);
		SetVisibility(EVisibility::Collapsed);
		return;
	}
	SetVisibility(EVisibility::SelfHitTestInvisible);

	const FTheatreProposalView& View = Service->GetView();
	const bool bBusy = Service->IsBusy();
	const ISlateStyle& Style = FTheatreAppStyle::Get();

	// ---- header ----
	FString HeaderRight = FString::Printf(TEXT("rev %d  -  %d op(s)"), View.Revision, View.NumOps);
	if (!View.BaseChanged.IsEmpty())
	{
		HeaderRight += TEXT("  -  the shot changed since this was built");
	}

	// ---- change list ----
	TSharedRef<SVerticalBox> Changes = SNew(SVerticalBox);
	if (View.Changes.IsEmpty())
	{
		Changes->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoChanges", "No changes yet."))
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(ProposalColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}
	for (const FTheatreProposalChange& Change : View.Changes)
	{
		Changes->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Change.Text))
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(ProposalColour(TEXT("Theatre.Colours.TextPrimary")))
		];
	}

	// ---- preview times / blockers ----
	TSharedRef<SVerticalBox> Notes = SNew(SVerticalBox);
	for (const FTheatreProposalPathPreview& P : View.Previews)
	{
		Notes->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(PreviewLine(P)))
			.AutoWrapText(true)
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(ProposalColour(TEXT("Theatre.Colours.TextMuted")))
		];
		for (const FString& Note : P.Notes)
		{
			Notes->AddSlot().AutoHeight().Padding(FMargin(12.f, 1.f, 0.f, 1.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(FString::Printf(TEXT("%s: %s"), *LastSegmentOf(P.PrimPath), *Note)))
				.AutoWrapText(true)
				.Font(Style.GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(WarningColour))
			];
		}
	}
	if (!View.Broken.IsEmpty())
	{
		Notes->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("Broken", "BROKEN - {0}. Ask the agent to drop that op."), FText::FromString(View.Broken)))
			.AutoWrapText(true)
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(WarningColour))
		];
	}
	for (const FString& Blocker : View.AcceptBlockers)
	{
		Notes->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Blocker))
			.AutoWrapText(true)
			.Font(Style.GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(WarningColour))
		];
	}

	const bool bCanAccept = View.bAcceptReady && !bBusy;
	const FText AcceptTip = View.bAcceptReady
		? LOCTEXT("AcceptTip", "Write this proposal into the shot's Route and direction files as ONE undo step.")
		: FText::FromString(FString::Join(View.AcceptBlockers, TEXT("\n")));

	Host->SetContent(
		SNew(SBorder)
		.BorderImage(Style.GetBrush("Theatre.Toast.Background"))
		.Padding(FMargin(8.f, 6.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ProposalTitle", "PROPOSAL"))
					.Font(Style.GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(ProposalColour(TEXT("Theatre.Colours.Accent")))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(FMargin(8.f, 0.f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(View.Summary.IsEmpty() ? View.ProposalId : View.Summary))
					.Font(Style.GetFontStyle("Theatre.Font.Label"))
					.ColorAndOpacity(ProposalColour(TEXT("Theatre.Colours.TextPrimary")))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(HeaderRight))
					.Font(Style.GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(ProposalColour(TEXT("Theatre.Colours.TextMuted")))
				]
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				SNew(SBox)
				.MaxDesiredHeight(76.f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						Changes
					]
					+ SScrollBox::Slot().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
					[
						Notes
					]
				]
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNullWidget::NullWidget
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.f, 0.f, 6.f, 0.f))
				[
					SNew(STheatreIconButton)
					.Width(0.f)
					.Height(26.f)
					.CornerRadius(13.f)
					.Label(LOCTEXT("Reject", "Reject"))
					.IsFocusable(false)
					.IsEnabled(!bBusy)
					.ToolTipText(LOCTEXT("RejectTip", "Discard this proposal. Nothing was written, so nothing is undone."))
					.OnClicked_Lambda([]()
					{
						if (UTheatreBlockingProposalService* S = UTheatreBlockingProposalService::Get())
						{
							S->Reject();
						}
						return FReply::Handled();
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STheatreIconButton)
					.Width(0.f)
					.Height(26.f)
					.CornerRadius(13.f)
					.DefaultBtnColor(Style.GetColor("Theatre.Colours.Accent"))
					.Label(LOCTEXT("Accept", "Accept"))
					.IsFocusable(false)
					.IsEnabled(bCanAccept)
					.ToolTipText(AcceptTip)
					.OnClicked_Lambda([]()
					{
						if (UTheatreBlockingProposalService* S = UTheatreBlockingProposalService::Get())
						{
							S->Accept();
						}
						return FReply::Handled();
					})
				]
			]
		]);
}

#undef LOCTEXT_NAMESPACE
