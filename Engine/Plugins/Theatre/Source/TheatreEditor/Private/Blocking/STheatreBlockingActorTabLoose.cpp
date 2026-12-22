// Copyright Mihira Visual Labs Pvt Ltd.

// =====================================================================================
// Doc 129 "Loosen a group" - the character tab's own looseness fields (members of STheatreBlockingActorTab, kept in THEIR OWN file so the
// tab's large .cpp is touched by two one-line hooks only):
//   - the take row's "Pace" % field (MakeLooseRow; blank / 0 / off = remove), hooked in the tab's Rebuild after the Arms row;
//   - "leaves +x.xx s" on the START card and every STOP card (AddLooseDelaySlot), hooked in MakeMarkCard before the "Arrive with" items.
// Each commit is ONE animlib.set_route_loose through the tab's Submit (UTheatreRouteEditService::SubmitEdit) = one Ctrl+Z; a refusal from
// python (e.g. a delay on a mark that is not START / STOP) is shown by the service verbatim. The "(loose)" sync sentence on the cards comes
// from the solve preview's own message (TheatreBlockingCast::ShortSyncStatus / SyncStatusLine) and is not built here.
// Names are prefixed Lse so the unity blobs never see a clash with the tab's own helpers.
// =====================================================================================

#include "STheatreBlockingActorTab.h"

#include "FTheatreAppStyle.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingActorTabLoose"

namespace
{
	FSlateColor LseColour(const TCHAR* Token)
	{
		return FSlateColor(FTheatreAppStyle::Get().GetColor(Token));
	}

	FSlateFontInfo LseFont(const TCHAR* Token)
	{
		return FTheatreAppStyle::Get().GetFontStyle(Token);
	}

	/** "-3", "0.25", "1.5": at most two decimals, trailing zeros and a bare point dropped (what the field shows and re-parses to). */
	FString LseNumberText(double Value)
	{
		FString Text = FString::Printf(TEXT("%.2f"), Value);
		if (Text.Contains(TEXT(".")))
		{
			while (Text.EndsWith(TEXT("0")))
			{
				Text.LeftChopInline(1);
			}
			if (Text.EndsWith(TEXT(".")))
			{
				Text.LeftChopInline(1);
			}
		}
		return Text;
	}

	enum class ELseParse : uint8
	{
		/** A number to store. */
		Set,
		/** Blank / 0 / off / none: remove the value (python: 0 = remove). */
		Remove,
		/** Not a number. */
		Invalid,
	};

	/** A pace (percent; "-3", "+3", "3 %") or a delay (seconds) field's text. */
	ELseParse LseParseField(const FString& Text, double& OutValue)
	{
		FString T = Text.TrimStartAndEnd().ToLower();
		T.RemoveFromEnd(TEXT("%"));
		T.TrimEndInline();
		OutValue = 0.0;
		if (T.IsEmpty() || T == TEXT("off") || T == TEXT("none") || T == TEXT("natural"))
		{
			return ELseParse::Remove;
		}
		if (!T.IsNumeric())
		{
			return ELseParse::Invalid;
		}
		OutValue = FCString::Atod(*T);
		return FMath::IsNearlyZero(OutValue) ? ELseParse::Remove : ELseParse::Set;
	}
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeLooseRow(const FTheatreRouteTakeView& V)
{
	const bool bHasPace = V.Loose.bSet && V.Loose.PacePercent.IsSet() && !FMath::IsNearlyZero(V.Loose.PacePercent.GetValue());
	const FString PaceText = bHasPace ? LseNumberText(V.Loose.PacePercent.GetValue()) : FString();

	TSharedRef<SWrapBox> Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	Row->AddSlot().VAlign(VAlign_Center)
	[
		SNew(SBox)
		.ToolTipText(LOCTEXT("LoosePaceTip", "Looseness: how much faster (+) or slower (-) than its natural pace this character moves, in percent (+3 walks 3 % faster, -3 walks 3 % slower). Blank, 0 or off removes it. One Ctrl+Z. Together's Loosen fills this in for the followers."))
		[
			MakeLabeled(LOCTEXT("LoosePaceLabel", "Pace"),
				MakeTextField(PaceText, LOCTEXT("LoosePaceHint", "none"), 48.f, [this](const FString& Text) { CommitLoosePace(Text); }))
		]
	];
	Row->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("LoosePercent", "%"))
		.Font(LseFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(LseColour(TEXT("Theatre.Colours.TextMuted")))
	];
	return Row;
}

void STheatreBlockingActorTab::AddLooseDelaySlot(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, const TSharedRef<SWrapBox>& Row)
{
	// Python refuses a delay on any mark that is not START or STOP (a PASS never waits; a GOAL has nowhere to leave to): offer none there.
	const bool bStart = Mark.Index == 0;
	if ((!bStart && Mark.Kind != TEXT("STOP")) || (!V.Body.IsEmpty() && V.Body != TEXT("character")))
	{
		return;
	}
	// A one-mark (standing) take's lone START has no departure: the solver ignores a delay there (LOOSE_DELAY_IGNORED), so offer none.
	if (bStart && V.Marks.Num() == 1)
	{
		return;
	}
	TOptional<double> Current;
	if (const double* Stored = V.Loose.DepartDelays.Find(Mark.Name))
	{
		Current = *Stored;
	}
	else if (Mark.DepartDelaySeconds.IsSet())
	{
		Current = Mark.DepartDelaySeconds.GetValue();
	}
	const FString DelayText = (Current.IsSet() && !FMath::IsNearlyZero(Current.GetValue())) ? LseNumberText(Current.GetValue()) : FString();
	const FString MarkName = Mark.Name;

	Row->AddSlot().VAlign(VAlign_Center)
	[
		SNew(SBox)
		.ToolTipText(bStart
			? LOCTEXT("LooseLeavesStartTip", "How many seconds later than the group's clock this character leaves START. Blank, 0 or off removes it. One Ctrl+Z.")
			: LOCTEXT("LooseLeavesStopTip", "How many seconds after the leader leaves this stop this character leaves it (when it arrived later than that, it leaves straight after its beats). Blank, 0 or off removes it. One Ctrl+Z."))
		[
			MakeLabeled(LOCTEXT("LooseLeavesLabel", "leaves +"),
				MakeTextField(DelayText, LOCTEXT("LooseLeavesHint", "0"), 44.f, [this, MarkName](const FString& Text) { CommitLooseDelay(MarkName, Text); }))
		]
	];
	Row->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("LooseSeconds", "s"))
		.Font(LseFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(LseColour(TEXT("Theatre.Colours.TextMuted")))
	];
}

void STheatreBlockingActorTab::CommitLoosePace(const FString& Text)
{
	double Value = 0.0;
	const ELseParse Parsed = LseParseField(Text, Value);
	if (Parsed == ELseParse::Invalid)
	{
		if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
		{
			S->ReportInputError(FString::Printf(TEXT("Pace '%s' is not a percent (use +3 for 3 %% faster, -5 for 5 %% slower; leave it blank to remove it)."), *Text));
		}
		return;
	}
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetNumberField(TEXT("pace_percent"), Parsed == ELseParse::Remove ? 0.0 : Value); // python: 0 = remove, omitted = leave
	Submit(TEXT("animlib.set_route_loose"), Kw,
		Parsed == ELseParse::Remove ? LOCTEXT("LoosePaceRemoveLabel", "Remove pace")
			: FText::Format(LOCTEXT("LoosePaceSetLabel", "Set pace {0} %"), FText::FromString(LseNumberText(Value))));
}

void STheatreBlockingActorTab::CommitLooseDelay(const FString& MarkName, const FString& Text)
{
	double Value = 0.0;
	const ELseParse Parsed = LseParseField(Text, Value);
	if (Parsed == ELseParse::Invalid)
	{
		if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
		{
			S->ReportInputError(FString::Printf(TEXT("Leaves '%s' is not a number of seconds (leave it blank to remove it)."), *Text));
		}
		return;
	}
	const TSharedRef<FJsonObject> Delays = MakeShared<FJsonObject>();
	Delays->SetNumberField(MarkName, Parsed == ELseParse::Remove ? 0.0 : Value); // python: 0 = remove
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetObjectField(TEXT("depart_delays"), Delays);
	Submit(TEXT("animlib.set_route_loose"), Kw,
		Parsed == ELseParse::Remove ? FText::Format(LOCTEXT("LooseDelayRemoveLabel", "{0} leaves with the group's clock"), FText::FromString(MarkName))
			: FText::Format(LOCTEXT("LooseDelaySetLabel", "{0} leaves +{1} s"), FText::FromString(MarkName), FText::FromString(LseNumberText(Value))));
}

#undef LOCTEXT_NAMESPACE
