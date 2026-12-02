// Copyright Mihira Visual Labs Pvt Ltd.

#include "SetDesign/STheatreDressingPanel.h"

#include "SetDesign/TheatreDressingProposal.h"

#include "Generate/TheatreGenerateBuildModel.h"
#include "Generate/TheatreGenerateBuildService.h"
#include "Generate/TheatreGenerateHost.h"

#include "FTheatreAppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreDressingPanel"

namespace TheatreDressingPanel
{
	constexpr float PanelWidth = 440.f;
	constexpr float MaxListHeight = 320.f;

	UTheatreDressingProposalService* Service()
	{
		return UTheatreDressingProposalService::Get();
	}

	FText SizeText(const FVector& Size)
	{
		return FText::FromString(FString::Printf(TEXT("%.0f x %.0f x %.0f cm"), Size.X, Size.Y, Size.Z));
	}

	/** The Generate It target of a script prop (doc 140 s1: published under its OWN catalog category, never the room's). */
	FTheatreGenerateTarget ScriptPropTarget(const FTheatreDressingEntry& Entry)
	{
		FTheatreGenerateTarget Target;
		Target.Type = TEXT("props");
		Target.Category = Entry.CatalogCategory;
		Target.Code = Entry.Code;
		Target.Name = Entry.Name;
		return Target;
	}

	/** Doc 140 s4: "Generate It: building | vNNN ready | published | not offered (<why>)" - empty for anything else. */
	FText ScriptPropStatus(const FTheatreDressingEntry& Entry)
	{
		if (!Entry.bInScript)
		{
			return FText::GetEmpty();
		}
		FTheatreScriptPropStatusInput In;
		In.bInScript = true;
		In.CatalogCategory = Entry.CatalogCategory;
		In.bPublished = Entry.bPublished;
		if (Entry.CatalogCategory.IsEmpty())
		{
			const UTheatreDressingProposalService* S = Service();
			In.NotOfferedReason = TheatreGenerateBuild::NotOfferedReason(S ? S->GetView().Warnings : TArray<FString>(), Entry.Code);
		}
		else if (const UTheatreGenerateBuildService* Builds = UTheatreGenerateBuildService::Get())
		{
			const FString Key = ScriptPropTarget(Entry).Key();
			In.bPublished = In.bPublished || Builds->WasApproved(Key);
			In.bBuilding = Builds->IsBuilding(Key);
			if (const FTheatreGenerateActiveJob* Job = Builds->GetActiveJob(Key))
			{
				In.BuildingVersion = Job->Version;
			}
			In.bQueued = Builds->IsQueued(Key);
			In.QueuePosition = Builds->GetQueuePosition(Key);
			if (const FTheatreGenerateKeySummary* Summary = Builds->FindSummary(Key))
			{
				In.Summary = *Summary;
			}
		}
		return FText::FromString(TheatreGenerateBuild::FormatScriptPropStatus(In));
	}
}

void STheatreDressingPanel::Construct(const FArguments& InArgs)
{
	using namespace TheatreDressingPanel;
	const ISlateStyle& Style = FTheatreAppStyle::Get();

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(PanelWidth)
		[
			SNew(SBorder)
			.BorderImage(Style.GetBrush("Theatre.Overlay.Panel.Background"))
			.Padding(FMargin(10.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
				[
					SNew(STextBlock)
					.Font(Style.GetFontStyle("Theatre.Font.Heading"))
					.Text(this, &STheatreDressingPanel::GetHeaderText)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox)
					.MaxDesiredHeight(MaxListHeight)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							SAssignNew(Rows, SVerticalBox)
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.Text(LOCTEXT("Accept", "Accept"))
						.ToolTipText(LOCTEXT("AcceptTip", "Place every proposed item in master (one Ctrl+Z), then register them in the catalog."))
						.IsEnabled(this, &STheatreDressingPanel::CanAcceptOrReject)
						.OnClicked_Lambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->Accept(); } return FReply::Handled(); })
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("Reject", "Reject"))
						.ToolTipText(LOCTEXT("RejectTip", "Drop the proposal. Nothing is written."))
						.IsEnabled(this, &STheatreDressingPanel::CanAcceptOrReject)
						.OnClicked_Lambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->Reject(); } return FReply::Handled(); })
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f)
					[
						SNew(SButton)
						.Text(LOCTEXT("Close", "Close"))
						.ToolTipText(LOCTEXT("CloseTip", "Close this card. The placed items and the catalog registration stay as they are; a new proposal opens the card again. A registration that could not reach the catalog can no longer be retried from here."))
						.Visibility_Lambda([]() { const UTheatreDressingProposalService* S = Service(); return (S && S->CanDismiss()) ? EVisibility::Visible : EVisibility::Collapsed; })
						.OnClicked_Lambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->Dismiss(); } return FReply::Handled(); })
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					.Visibility(this, &STheatreDressingPanel::GetRegistrationVisibility)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(Style.GetFontStyle("Theatre.Font.Small"))
						.AutoWrapText(true)
						.Text(this, &STheatreDressingPanel::GetRegistrationText)
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f).VAlign(VAlign_Center)
					[
						SNew(SButton)
						.Visibility(this, &STheatreDressingPanel::GetRetryVisibility)
						.Text(LOCTEXT("Retry", "Retry"))
						.ToolTipText(LOCTEXT("RetryTip", "The catalog could not be reached: register again with the same key (items already registered are not duplicated)."))
						.OnClicked_Lambda([]() { if (UTheatreDressingProposalService* S = Service()) { S->RetryRegistration(); } return FReply::Handled(); })
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Font(Style.GetFontStyle("Theatre.Font.Small"))
					.AutoWrapText(true)
					.Text_Lambda([]() { const UTheatreDressingProposalService* S = Service(); return S ? FText::FromString(S->GetStatusLine()) : FText::GetEmpty(); })
					.Visibility_Lambda([]() { const UTheatreDressingProposalService* S = Service(); return (S && !S->GetStatusLine().IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed; })
				]
			]
		]
	];

	if (UTheatreDressingProposalService* S = Service())
	{
		ViewChangedHandle = S->OnViewChanged.AddSP(this, &STheatreDressingPanel::Rebuild);
	}
	Rebuild();
}

STheatreDressingPanel::~STheatreDressingPanel()
{
	if (UTheatreDressingProposalService* S = TheatreDressingPanel::Service())
	{
		S->OnViewChanged.Remove(ViewChangedHandle);
	}
}

void STheatreDressingPanel::Rebuild()
{
	if (!Rows.IsValid())
	{
		return;
	}
	Rows->ClearChildren();
	const UTheatreDressingProposalService* S = TheatreDressingPanel::Service();
	if (!S)
	{
		return;
	}
	for (int32 Index = 0; Index < S->GetView().Entries.Num(); ++Index)
	{
		Rows->AddSlot().AutoHeight().Padding(0.f, 1.f)[MakeRow(Index)];
	}
}

TSharedRef<SWidget> STheatreDressingPanel::MakeRow(int32 Index)
{
	using namespace TheatreDressingPanel;
	const ISlateStyle& Style = FTheatreAppStyle::Get();
	const FTheatreDressingEntry Entry = Service()->GetView().Entries[Index];
	const FString EntryId = Entry.EntryId;

	const bool bScriptProp = Entry.bInScript;
	const bool bOffered = bScriptProp && !Entry.CatalogCategory.IsEmpty() && !Entry.Code.IsEmpty();
	const FTheatreGenerateTarget Target = ScriptPropTarget(Entry);

	TSharedRef<SBorder> Row = SNew(SBorder)
		.Padding(FMargin(4.f, 2.f))
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor_Lambda([EntryId]()
		{
			const UTheatreDressingProposalService* S = Service();
			const bool bHot = S && S->GetHoveredEntry() == EntryId;
			return FSlateColor(bHot ? FLinearColor(1.0f, 0.86f, 0.30f, 0.25f) : FLinearColor(1.f, 1.f, 1.f, 0.03f));
		})
		.ToolTipText(FText::FromString(Entry.Reason.IsEmpty() ? Entry.Name : FString::Printf(TEXT("%s\n\n%s"), *Entry.Name, *Entry.Reason)))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.34f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(Style.GetFontStyle("Theatre.Font.Body")).Text(FText::FromString(Entry.Name)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]
				+ SHorizontalBox::Slot().FillWidth(0.24f).VAlign(VAlign_Center).Padding(4.f, 0.f)
				[
					SNew(STextBlock).Font(Style.GetFontStyle("Theatre.Font.Small")).Text(SizeText(Entry.SizeCm))
				]
				+ SHorizontalBox::Slot().FillWidth(0.30f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(Style.GetFontStyle("Theatre.Font.Small")).Text(FText::FromString(TheatreDressing::TrimReason(Entry.Reason, 34)))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				]
				+ SHorizontalBox::Slot().FillWidth(0.12f).VAlign(VAlign_Center).HAlign(HAlign_Right)
				[
					SNew(STextBlock).Font(Style.GetFontStyle("Theatre.Font.Small")).Text(FText::FromString(Entry.Status))
				]
			]
			// Script props only (doc 140 s4): the Generate It state of its asset, and Open.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				.Visibility(bScriptProp ? EVisibility::Visible : EVisibility::Collapsed)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(Style.GetFontStyle("Theatre.Font.Small"))
					.AutoWrapText(true)
					.Text_Lambda([Entry]() { return ScriptPropStatus(Entry); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f).VAlign(VAlign_Center)
				[
					SNew(SButton)
					.Visibility(bOffered ? EVisibility::Visible : EVisibility::Collapsed)
					.Text(LOCTEXT("OpenGenerate", "Open"))
					.ToolTipText(FText::Format(LOCTEXT("OpenGenerateTip", "Open {0} in Generate It ({1} / {2})."),
						FText::FromString(Target.DisplayName()), FText::FromString(Target.Category), FText::FromString(Target.Code)))
					.OnClicked_Lambda([Target]() { TheatreGenerateHost::Open(Target); return FReply::Handled(); })
				]
			]
		];

	Row->SetOnMouseEnter(FNoReplyPointerEventHandler::CreateLambda([EntryId](const FGeometry&, const FPointerEvent&)
	{
		if (UTheatreDressingProposalService* S = Service())
		{
			S->SetRowHover(EntryId);
		}
	}));
	Row->SetOnMouseLeave(FSimpleNoReplyPointerEventHandler::CreateLambda([EntryId](const FPointerEvent&)
	{
		if (UTheatreDressingProposalService* S = Service())
		{
			S->ClearRowHover(EntryId);
		}
	}));
	return Row;
}

FText STheatreDressingPanel::GetHeaderText() const
{
	const UTheatreDressingProposalService* S = TheatreDressingPanel::Service();
	if (!S || !S->GetView().bValid)
	{
		return LOCTEXT("NoProposal", "Set dressing");
	}
	const FTheatreDressingView& V = S->GetView();
	int32 Proposed = 0;
	for (const FTheatreDressingEntry& E : V.Entries)
	{
		Proposed += E.IsProposed() ? 1 : 0;
	}
	FString Busy;
	if (S->IsBusy())
	{
		Busy = TEXT("  (working...)");
	}
	return FText::FromString(FString::Printf(TEXT("Set dressing: %d item(s), %d proposed  [%s, rev %d]%s"),
		V.Entries.Num(), Proposed, *V.State.ToLower(), V.Revision, *Busy));
}

FText STheatreDressingPanel::GetRegistrationText() const
{
	const UTheatreDressingProposalService* S = TheatreDressingPanel::Service();
	if (!S)
	{
		return FText::GetEmpty();
	}
	if (S->IsRegistering())
	{
		return LOCTEXT("Registering", "Catalog: registering...");
	}
	return FText::FromString(TheatreDressing::FormatRegistrationText(S->GetView().Registration, S->GetView().Entries));
}

EVisibility STheatreDressingPanel::GetRegistrationVisibility() const
{
	const UTheatreDressingProposalService* S = TheatreDressingPanel::Service();
	const bool bShow = S && (S->IsRegistering() || (S->GetView().Registration.bPresent && S->GetView().Registration.State != TEXT("none")));
	return bShow ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility STheatreDressingPanel::GetRetryVisibility() const
{
	const UTheatreDressingProposalService* S = TheatreDressingPanel::Service();
	return (S && !S->IsRegistering() && S->GetView().Registration.OffersRetry()) ? EVisibility::Visible : EVisibility::Collapsed;
}

bool STheatreDressingPanel::CanAcceptOrReject() const
{
	const UTheatreDressingProposalService* S = TheatreDressingPanel::Service();
	return S && !S->IsBusy() && S->GetView().IsOpen();
}

#undef LOCTEXT_NAMESPACE
