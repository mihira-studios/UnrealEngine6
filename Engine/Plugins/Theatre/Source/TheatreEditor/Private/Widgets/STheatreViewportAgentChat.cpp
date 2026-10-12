// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreViewportAgentChat.h"

#include "Editor.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Styling/CoreStyle.h"
#include "TheatreAgentChatHistory.h"
#include "TheatreAgentSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreOverlayCard.h"
#include "FTheatreAppStyle.h"
#include "SlateOptMacros.h"
#include "TheatreAgentChatShared.h"

using namespace TheatreAgentChatShared;

#define LOCTEXT_NAMESPACE "STheatreViewportAgentChat"

/**
 * Thin readers over FTheatreAppStyle. Every colour and font in this widget resolves through here, so
 * the token names live in one place instead of being restated at the ~30 text and brush sites below.
 */
namespace AgentChatStyle
{
	static FLinearColor Col(const FName& Token) { return FTheatreAppStyle::Get().GetColor(Token); }
	static FSlateFontInfo Font(const FName& Token) { return FTheatreAppStyle::Get().GetFontStyle(Token); }

	/** The floating-overlay card tone, shared with the toast and Media Panel. */
	static FLinearColor Surface() { return Col("Theatre.Colours.ToastBackground"); }
	static FLinearColor Accent()  { return Col("Theatre.Colours.Accent"); }

	/** Text tones, named by role rather than by token so the call sites read as intent. */
	static FSlateColor TextPrimary()   { return FSlateColor(Col("Theatre.Colours.TextPrimary")); }
	static FSlateColor TextSecondary() { return FSlateColor(Col("Theatre.Colours.TextSecondary")); }
	static FSlateColor TextMuted()     { return FSlateColor(Col("Theatre.Colours.TextMuted")); }
}

/** Leading chat-icon badge: a circular plate (radius = half its box) with the icon centred in it. */
static constexpr float IconBadgeSize   = 36.f;
static constexpr float IconBadgeRadius = IconBadgeSize * 0.5f;
static constexpr float IconBadgeGlyph  = 18.f;

/**
 * Transcript bubble metrics. The text wraps at a fixed width rather than a fraction of the panel:
 * the panel is a fixed-width card, and a hard wrap point is what keeps a right-aligned user bubble
 * from jittering as its content changes.
 */
static constexpr float BubbleIconSize     = 22.f;
static constexpr float BubbleIconRadius   = BubbleIconSize * 0.5f;
static constexpr float BubbleIconGlyph    = 13.f;
static constexpr float BubbleIconGap      = 8.f;
static constexpr float BubbleMaxTextWidth = 420.f;
static const FMargin   BubblePadding(10.f, 8.f);

/** The peek line and Show-chat bar: stadium strips centred above the pill. */
static constexpr float ChatBarHeight    = 32.f;
static constexpr float ChatBarRadius    = ChatBarHeight * 0.5f;
static constexpr float BarIconGlyph     = 12.f;
static constexpr float CountBadgeRadius = 9.f;
static const FMargin   BarPadding(12.f, 0.f);
/** Between the Show-chat bar and "Let the agent decide" when both are up. */
static constexpr float BarGap           = 8.f;
/** Peek text is one line, so it is shortened rather than wrapped. */
static constexpr int32 PeekMaxChars     = 64;

/**
 * Answer cards, laid out as a UNIFORM GRID: equal-width columns that fill the panel, and a row whose
 * cells are all as tall as its tallest card. Every part of a card has a fixed home - index top-right,
 * flag bottom-left, tick bottom-right - so nothing shifts as the option text grows or wraps.
 */
static constexpr float CardRadius       = 10.f;
static constexpr float CardGap          = 6.f;
/** One text line's band. The number and flag are pinned to it so they track the answer's first line. */
static constexpr float CardLineHeight   = 16.f;
/** Stroke on the picked card. Thin enough to read as a ring, not as a second border. */
static constexpr float CardOutlineWidth = 1.5f;
/**
 * How far the card row reaches past the widget's own width, per side. The widget is sized to the pill,
 * and the cards are meant to be wider than it - this is the difference, and it all goes into card width.
 *
 * A fixed number rather than a share of the viewport: the widget only ever knows its OWN width (the
 * pill's), not the viewport's. At 160 the row comes out ~1040 wide, which clears the Outliner card and
 * the window edges at 1080p and above. Worth revisiting if it ever has to survive a narrow window.
 */
static constexpr float ClarificationOverhang = 160.f;
static const FMargin   CardPadding(12.f, 10.f);
/** Approve / Deny. Wide enough that neither is the easier target to hit by accident. */
static const FMargin   ApprovalButtonPadding(16.f, 6.f);

/** Conclusion footer and its feedback form. */
static constexpr float RatingGlyph        = 11.f;
static constexpr float FeedbackChipGap    = 5.f;
static constexpr float FeedbackChipRadius = 4.f;
static constexpr float FeedbackTextHeight = 52.f;
static constexpr float FeedbackTickBox    = 14.f;
/** Keeps the form from being shaped by a one-word conclusion; the bubble hugs its content otherwise. */
static constexpr float FeedbackFormWidth  = 360.f;

/**
 * What "let the agent decide" looks like on the wire.
 *
 * Answers still go back as a prose prompt (see DispatchPrompt), so this has to be a phrase rather than a
 * flag. Named once so the structured reply channel that eventually replaces it has one thing to change.
 */
static const TCHAR* AgentChoiceWireValue = TEXT("(no preference - let the agent decide)");

/**
 * One column per option: the cards always sit in a single horizontal row, as the reference has them.
 *
 * The row divides the available width evenly, so more options mean narrower cards - past four they get
 * narrow enough that the option name wraps and the cards grow tall. They all stay IDENTICAL in size
 * either way (SUniformGridPanel), so the row reads as one set; it is the proportions that suffer.
 */
static int32 CardColumnsFor(int32 OptionCount)
{
	return FMath::Max(1, OptionCount);
}

/** Pill metrics. The finished height is derived, so the stadium radius can never drift from it. */
static constexpr float PillContentHeight = 40.f;
static constexpr float PillPaddingH      = 8.f;
static constexpr float PillPaddingV      = 6.f;
static constexpr float PillHeight        = PillContentHeight + PillPaddingV * 2.f;

/** Open/close timing. Growing is the longer half - it is the part the eye actually follows. */
static constexpr float PillGrowSeconds   = 0.24f;
static constexpr float PillSettleSeconds = 0.19f;

namespace
{
	void WriteToHistory(ETheatreAgentChatRole Role, const FString& Text)
	{
		if (UTheatreAgentChatHistory* History = GetChatHistory())
		{
			History->Append(Role, Text);
		}
	}

	/** Streamed agent text — deltas and the final that repeats them coalesce into one message. */
	void WriteAgentStream(const FString& Text)
	{
		if (UTheatreAgentChatHistory* History = GetChatHistory())
		{
			History->AppendAgentStream(Text);
		}
	}

	void VPHandleEvent(const TSharedPtr<FJsonObject>& Event)
	{
		if (!Event.IsValid())
		{
			return;
		}

		FString Type;
		Event->TryGetStringField(TEXT("type"), Type);

		if (Type == TEXT("heartbeat"))
		{
			// Keep-alive from the host: it resets the idle timer just by having arrived. Deliberately no
			// history entry; VPDrainAvailable flags it for the busy indicator. Any OTHER unknown type falls
			// through every branch and is ignored.
		}
		else if (Type == TEXT("assistant_text"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			WriteAgentStream(Text);
		}
		else if (Type == TEXT("tool_call"))
		{
			FString Agent, Name;
			Event->TryGetStringField(TEXT("agent"), Agent);
			Event->TryGetStringField(TEXT("name"), Name);
			const TSharedPtr<FJsonObject>* InputObj = nullptr;
			Event->TryGetObjectField(TEXT("input"), InputObj);
			const FString Args = (InputObj && InputObj->IsValid()) ? FormatToolInput(*InputObj) : FString();
			WriteToHistory(ETheatreAgentChatRole::System,
				FString::Printf(TEXT("[%s] %s(%s)"), *Agent, *Name, *Args));
		}
		else if (Type == TEXT("tool_result"))
		{
			FString Agent, Name, Result;
			bool bIsError = false;
			Event->TryGetStringField(TEXT("agent"), Agent);
			Event->TryGetStringField(TEXT("name"), Name);
			Event->TryGetStringField(TEXT("result"), Result);
			Event->TryGetBoolField(TEXT("is_error"), bIsError);
			const FString Truncated = Result.Len() > 240 ? Result.Left(240) + TEXT("...") : Result;
			WriteToHistory(ETheatreAgentChatRole::System,
				FString::Printf(TEXT("[%s] %s %s %s"),
					*Agent, *Name, bIsError ? TEXT("!!") : TEXT("=>"), *Truncated));
		}
		else if (Type == TEXT("delegate"))
		{
			FString Parent, Child, Task;
			Event->TryGetStringField(TEXT("parent"), Parent);
			Event->TryGetStringField(TEXT("child"), Child);
			Event->TryGetStringField(TEXT("task"), Task);
			WriteToHistory(ETheatreAgentChatRole::System,
				FString::Printf(TEXT("[%s -> %s] %s"), *Parent, *Child, *Task));
		}
		else if (Type == TEXT("approval_request"))
		{
			// The host decides what needs asking about; nothing here judges an action, it only renders the
			// request and reports the answer. `destructive` is the host's call too - it picks the colour
			// scheme, not the consequences.
			FString EventId, Agent, Text;
			bool bDestructive = false;
			Event->TryGetStringField(TEXT("id"), EventId);
			Event->TryGetStringField(TEXT("agent"), Agent);
			Event->TryGetStringField(TEXT("text"), Text);
			Event->TryGetBoolField(TEXT("destructive"), bDestructive);
			if (UTheatreAgentChatHistory* History = GetChatHistory())
			{
				History->AppendApproval(EventId, Agent, Text, bDestructive);
			}
		}
		else if (Type == TEXT("ask_user"))
		{
			FString Question;
			Event->TryGetStringField(TEXT("question"), Question);
			WriteToHistory(ETheatreAgentChatRole::Agent, Question);
		}
		else if (Type == TEXT("final"))
		{
			// Normally a verbatim repeat of the streamed deltas, which AppendAgentStream drops. Routed
			// through it rather than skipped outright so a final that says something NEW still lands.
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			WriteAgentStream(Text);

			// A final that ENDED the turn is its conclusion. `clarification_needed` is not: that turn is
			// still open, waiting on an answer, and rating it would be rating something unfinished.
			FString Status;
			Event->TryGetStringField(TEXT("status"), Status);
			if (Status != TEXT("clarification_needed"))
			{
				FString EventId;
				Event->TryGetStringField(TEXT("id"), EventId);
				if (UTheatreAgentChatHistory* History = GetChatHistory())
				{
					History->MarkTurnConcluded(EventId);
				}
			}
		}
		else if (Type == TEXT("error"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			WriteToHistory(ETheatreAgentChatRole::System, Text);
		}
	}

	/**
	 * Read one option, in either shape the host may send it.
	 *
	 * A bare string is the shape the host sends TODAY, and stays valid: it becomes the label and the
	 * value, with no description and no flag - which renders exactly as it always has. The
	 * object shape carries the rest. Unknown fields are ignored rather than rejected, so a host that
	 * runs ahead of this parse cannot break the panel.
	 */
	FClarificationOption ParseOption(const TSharedPtr<FJsonValue>& OptVal)
	{
		FClarificationOption Option;

		FString AsString;
		if (OptVal->TryGetString(AsString))
		{
			Option.Label = AsString;
			Option.Value = AsString;
			return Option;
		}

		const TSharedPtr<FJsonObject>* OptObj = nullptr;
		if (!OptVal->TryGetObject(OptObj) || !OptObj->IsValid())
		{
			return Option;
		}

		(*OptObj)->TryGetStringField(TEXT("label"), Option.Label);
		(*OptObj)->TryGetStringField(TEXT("value"), Option.Value);
		(*OptObj)->TryGetStringField(TEXT("description"), Option.Description);
		(*OptObj)->TryGetBoolField(TEXT("recommended"), Option.bRecommended);

		// Either identifier alone is enough: an option with only a value is shown by it, and one with
		// only a label answers with it. Both being empty is the host's error, and the option is dropped
		// by the caller rather than rendered as a blank card.
		if (Option.Label.IsEmpty())  { Option.Label = Option.Value; }
		if (Option.Value.IsEmpty())  { Option.Value = Option.Label; }

		return Option;
	}

	/**
	 * Mark the first option as recommended when the host flagged none.
	 *
	 * This is the pre-existing behaviour, kept: the panel has always presented the first option as the
	 * agent's suggestion, and a host that sends no flags should not silently lose the badge. The moment
	 * ANY option in the question carries the flag, the host is deciding and this stands down entirely -
	 * including the case where the host deliberately recommends nothing but flags another question.
	 */
	void ApplyRecommendedFallback(FClarificationQuestion& Question)
	{
		if (Question.Options.IsEmpty())
		{
			return;
		}
		const bool bHostFlagged = Question.Options.ContainsByPredicate(
			[](const FClarificationOption& O) { return O.bRecommended; });
		if (!bHostFlagged)
		{
			Question.Options[0].bRecommended = true;
		}
	}

	/** The whole `clarification` payload → the questions the panel walks the user through. */
	void ParseClarification(const TSharedPtr<FJsonObject>& ClarObj, TArray<FClarificationQuestion>& OutQuestions)
	{
		OutQuestions.Reset();

		const TArray<TSharedPtr<FJsonValue>>* QArr = nullptr;
		if (!ClarObj.IsValid() || !ClarObj->TryGetArrayField(TEXT("questions"), QArr))
		{
			return;
		}

		for (const TSharedPtr<FJsonValue>& QVal : *QArr)
		{
			const TSharedPtr<FJsonObject>* QObj = nullptr;
			if (!QVal->TryGetObject(QObj) || !QObj->IsValid()) { continue; }

			FClarificationQuestion Q;
			(*QObj)->TryGetStringField(TEXT("key"), Q.Key);
			(*QObj)->TryGetStringField(TEXT("question"), Q.QuestionText);
			(*QObj)->TryGetBoolField(TEXT("optional"), Q.bOptional);
			(*QObj)->TryGetBoolField(TEXT("allow_agent_choice"), Q.bAllowAgentChoice);

			const TArray<TSharedPtr<FJsonValue>>* OptArr = nullptr;
			if ((*QObj)->TryGetArrayField(TEXT("options"), OptArr))
			{
				for (const TSharedPtr<FJsonValue>& OptVal : *OptArr)
				{
					FClarificationOption Option = ParseOption(OptVal);
					if (!Option.Label.IsEmpty())
					{
						Q.Options.Add(MoveTemp(Option));
					}
				}
			}

			ApplyRecommendedFallback(Q);
			OutQuestions.Add(MoveTemp(Q));
		}
	}

	struct FVPStreamState
	{
		int32 ConsumedChars = 0;
		FString PartialLine;
		TSharedPtr<FJsonObject> PendingClarification;
		// Set by a `heartbeat` line; the progress callback drains it into the panel.
		bool bSawHeartbeat = false;
		// This request's agent turn; a terminal line ends it (EndTurnIfTerminal).
		TSharedPtr<FTheatreAgentTurn, ESPMode::ThreadSafe> Turn;
	};

	// Removes JSON objects/arrays from text, keeping surrounding prose.
	FString StripJsonBlocks(const FString& Input)
	{
		FString Result;
		int32 Depth = 0;
		bool bInString = false;

		for (int32 i = 0; i < Input.Len(); ++i)
		{
			const TCHAR C = Input[i];

			if (Depth > 0)
			{
				if (bInString)
				{
					if (C == TEXT('\\')) { ++i; } // skip escaped character
					else if (C == TEXT('"')) { bInString = false; }
				}
				else
				{
					if      (C == TEXT('"'))                        { bInString = true; }
					else if (C == TEXT('{') || C == TEXT('['))      { ++Depth; }
					else if (C == TEXT('}') || C == TEXT(']'))      { --Depth; }
				}
			}
			else
			{
				if (C == TEXT('{') || C == TEXT('['))
				{
					Depth = 1;
				}
				else
				{
					Result.AppendChar(C);
				}
			}
		}

		// Strip markdown code-fence lines (```json, ```, ~~~, etc.)
		TArray<FString> Lines;
		Result.ParseIntoArray(Lines, TEXT("\n"), false);
		Result.Empty();
		for (const FString& Line : Lines)
		{
			const FString Trimmed = Line.TrimStartAndEnd();
			if (Trimmed.StartsWith(TEXT("```")) || Trimmed.StartsWith(TEXT("~~~")))
			{
				continue;
			}
			Result += Line + TEXT("\n");
		}

		// Collapse runs of blank lines left behind by removed blocks
		Result = Result.TrimStartAndEnd();
		while (Result.Contains(TEXT("\n\n\n")))
		{
			Result = Result.Replace(TEXT("\n\n\n"), TEXT("\n\n"));
		}
		return Result;
	}

	/**
	 * The chips offered for a rating.
	 *
	 * Written here for now. The design has them GENERATED - the host looking at what actually happened
	 * and naming the ways it could have been wrong - so these are placeholders, and deliberately generic:
	 * anything that only makes sense for one kind of task would be wrong for most conclusions.
	 */
	TArray<FString> FeedbackCategoriesFor(ETheatreConclusionRating Rating)
	{
		if (Rating == ETheatreConclusionRating::Liked)
		{
			return { TEXT("Exactly right"), TEXT("Saved me time"), TEXT("Explained it well") };
		}
		return { TEXT("Wrong result"), TEXT("Not what I asked"), TEXT("Changed too much"),
		         TEXT("Made something up") };
	}

	/**
	 * What an entry actually reads as on screen.
	 *
	 * JSON-stripping applies to the AGENT'S PROSE only, where it hides raw tool blobs the model emitted
	 * mid-sentence. It must not touch a System line: those are formatted by us as "[Agent] action" with a
	 * JSON payload, and stripping every {...} and [...] eats both the agent name and the result - which
	 * is the whole content of an activity line.
	 *
	 * Shared by the rebuild (which drops an entry that comes out empty) and the row (which draws it), so
	 * the two can never disagree about whether there is anything to show.
	 */
	FString EntryDisplayText(const FTheatreAgentChatEntry& Entry)
	{
		return (Entry.Role == ETheatreAgentChatRole::Agent)
			? StripJsonBlocks(Entry.Text).TrimStartAndEnd()
			: Entry.Text.TrimStartAndEnd();
	}

	void VPDrainAvailable(const FHttpResponsePtr& Response, FVPStreamState& State)
	{
		if (!Response.IsValid())
		{
			return;
		}
		const FString Cumulative = Response->GetContentAsString();
		if (Cumulative.Len() <= State.ConsumedChars)
		{
			return;
		}
		FString Combined = State.PartialLine + Cumulative.Mid(State.ConsumedChars);
		State.ConsumedChars = Cumulative.Len();

		int32 NewlineIdx;
		while (Combined.FindChar(TEXT('\n'), NewlineIdx))
		{
			const FString Line = Combined.Left(NewlineIdx).TrimStartAndEnd();
			Combined = Combined.Mid(NewlineIdx + 1);
			if (Line.IsEmpty())
			{
				continue;
			}
			TSharedPtr<FJsonObject> Event;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
			if (FJsonSerializer::Deserialize(Reader, Event) && Event.IsValid())
			{
				VPHandleEvent(Event);
				EndTurnIfTerminal(Event, State.Turn);

				FString EventType, EventStatus;
				Event->TryGetStringField(TEXT("type"), EventType);
				if (EventType == TEXT("heartbeat"))
				{
					State.bSawHeartbeat = true;
				}
				if (EventType == TEXT("final"))
				{
					Event->TryGetStringField(TEXT("status"), EventStatus);
					if (EventStatus == TEXT("clarification_needed"))
					{
						const TSharedPtr<FJsonObject>* ClarObj;
						if (Event->TryGetObjectField(TEXT("clarification"), ClarObj))
						{
							State.PendingClarification = *ClarObj;
						}
					}
				}
			}
		}
		State.PartialLine = MoveTemp(Combined);
	}
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreViewportAgentChat::Construct(const FArguments& InArgs)
{
	// Chat panel — rounded top, flat bottom, docked above pill. Same surface tone as the pill, so the
	// two read as one card when the transcript expands; per-corner radii rule out MakeRoundedBrush.
	ChatBgBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	ChatBgBrush.OutlineSettings = FSlateBrushOutlineSettings(FVector4(16.f, 16.f, 0.f, 0.f));
	ChatBgBrush.TintColor = FSlateColor(AgentChatStyle::Surface());

	// Input field background — the recessed tone, one step darker than the pill it sits in.
	InputBgBrush = FTheatreAppStyle::MakeRoundedBrush(AgentChatStyle::Col("Theatre.Colours.InputDefault"), 16.f);

	// Dismiss progress bar — filled portion. Accent, because on the dark surface the countdown has to
	// read as the pill's one live element; the old dark fill is invisible against it.
	ProgressFilledBrush = FTheatreAppStyle::MakeRoundedBrush(AgentChatStyle::Accent(), 1.5f);

	// Transcript bubbles — one step lighter than the panel behind them, so a run of messages reads as
	// separate cards rather than as one block of text. Both roles share the fill; only the icon differs.
	BubbleBrush = FTheatreAppStyle::MakeRoundedBrush(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), FTheatreAppStyle::ToastBackgroundRadius);

	// Icon plates. The agent's carries the accent (it is the same tinted-glass treatment as the pill's
	// badge, just smaller); the user's stays neutral, so the accent always means "the agent".
	AgentIconPlateBrush = FTheatreAppStyle::MakeRoundedBrush(
		FTheatreAppStyle::Blend(AgentChatStyle::Surface(), AgentChatStyle::Accent(), 0.28f), BubbleIconRadius);
	UserIconPlateBrush = FTheatreAppStyle::MakeRoundedBrush(
		AgentChatStyle::Col("Theatre.Colours.InputDefault"), BubbleIconRadius);

	// Peek line and Show-chat bar — stadium strips, so they read as siblings of the pill below them
	// rather than as part of the transcript card above.
	BarBrush = FTheatreAppStyle::MakeRoundedBrush(AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), ChatBarRadius);
	BarButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), ChatBarRadius);
	BarButtonStyle.SetNormalPadding(BarPadding).SetPressedPadding(BarPadding);

	// Message count — solid accent, the one saturated element in the collapsed chrome.
	CountBadgeBrush = FTheatreAppStyle::MakeRoundedBrush(AgentChatStyle::Accent(), CountBadgeRadius);

	// Answer cards. A picked card is a FAINT accent wash, not a solid fill: at full accent the card
	// swallowed everything on it (the recommendation label went purple-on-purple) and read as a slab
	// rather than as a choice. The wash plus a tick is enough to say "this one".
	CardButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), CardRadius);
	CardButtonStyle.SetNormalPadding(CardPadding).SetPressedPadding(CardPadding);

	// Picked = an accent OUTLINE, over the same fill as every other card. Selection is a ring around the
	// card rather than a change of surface, so the row stays one even tone and the flag on a picked card
	// still reads. MakeRoundedBrush already carries the corner radii; only the stroke is added here.
	CardSelectedButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), CardRadius);
	CardSelectedButtonStyle.SetNormalPadding(CardPadding).SetPressedPadding(CardPadding);

	auto StrokeAccent = [](FSlateBrush& Brush)
	{
		Brush.OutlineSettings.Color = FSlateColor(AgentChatStyle::Accent());
		Brush.OutlineSettings.Width = CardOutlineWidth;
	};
	StrokeAccent(CardSelectedButtonStyle.Normal);
	StrokeAccent(CardSelectedButtonStyle.Hovered);
	StrokeAccent(CardSelectedButtonStyle.Pressed);
	StrokeAccent(CardSelectedButtonStyle.Disabled);

	// RECOMMENDED badge: a tinted plate carrying accent text, so it reads as a contained flag. Solid
	// accent shouted over the answer; unbounded accent text did not read as a flag at all.
	RecommendedBadgeBrush = FTheatreAppStyle::MakeRoundedBrush(
		FTheatreAppStyle::Blend(AgentChatStyle::Surface(), AgentChatStyle::Accent(), 0.34f), CountBadgeRadius);

	// Approval bubbles. The ordinary one reuses BubbleBrush - it is the agent talking, and the buttons
	// are what mark it out. The destructive one takes a red-tinted surface and plate, because by the time
	// someone is reading the words they should already know which kind it is.
	DestructiveBubbleBrush = FTheatreAppStyle::MakeRoundedBrush(
		FTheatreAppStyle::Blend(AgentChatStyle::Col("Theatre.Colours.ButtonDefault"),
			AgentChatStyle::Col("Theatre.Colours.Destructive"), 0.18f),
		FTheatreAppStyle::ToastBackgroundRadius);
	DestructiveIconPlateBrush = FTheatreAppStyle::MakeRoundedBrush(
		FTheatreAppStyle::Blend(AgentChatStyle::Surface(),
			AgentChatStyle::Col("Theatre.Colours.Destructive"), 0.34f), BubbleIconRadius);

	// Approve carries the weight - it is the action being asked for. Deny stays neutral: refusing should
	// be the easy, unremarkable option, not one the styling argues against.
	ApproveButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(AgentChatStyle::Accent(), 6.f);
	ApproveButtonStyle.SetNormalPadding(ApprovalButtonPadding).SetPressedPadding(ApprovalButtonPadding);
	DestructiveApproveButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.Destructive"), 6.f);
	DestructiveApproveButtonStyle.SetNormalPadding(ApprovalButtonPadding).SetPressedPadding(ApprovalButtonPadding);
	DenyButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.InputDefault"), 6.f);
	DenyButtonStyle.SetNormalPadding(ApprovalButtonPadding).SetPressedPadding(ApprovalButtonPadding);

	// Conclusion footer. Flat at rest so a finished reply is not trailed by two more buttons competing
	// with it; the fill arrives on hover, which is where they have to admit to being controls. Shared by
	// the project-rule toggle, which is the same kind of quiet switch.
	RatingButtonStyle = FTheatreAppStyle::MakeFlatButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), 5.f);
	RatingButtonStyle.SetNormalPadding(FMargin(7.f, 3.f)).SetPressedPadding(FMargin(7.f, 3.f));

	// Feedback chips. Picked ones borrow the answer cards' accent ring, so "selected" means the same
	// thing in both places.
	FeedbackChipStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.InputDefault"), FeedbackChipRadius);
	FeedbackChipStyle.SetNormalPadding(FMargin(9.f, 4.f)).SetPressedPadding(FMargin(9.f, 4.f));

	// "Let the agent decide" - a stadium strip, the same treatment as the Show-chat bar and the peek line.
	// It was flat to begin with, which made it unreadable: everything else in this layer floats on its
	// own dark plate, and a bare line of text was left contending with whatever the viewport was showing
	// behind it. Quiet has to come from SIZE here, not from dropping the surface.
	AgentChoiceButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), ChatBarRadius);
	// The Show-chat bar's own padding: the two sit shoulder to shoulder, and any difference reads as one
	// of them being slightly wrong rather than as a deliberate hierarchy.
	AgentChoiceButtonStyle.SetNormalPadding(BarPadding).SetPressedPadding(BarPadding);

	// The review card sits ON the panel, so it needs a tone clearly above it - at ButtonDefault the two
	// were near enough to read as one flat block.
	ReviewCardBrush = FTheatreAppStyle::MakeRoundedBrush(
		AgentChatStyle::Col("Theatre.Colours.CardSurface"), CardRadius);

	// The question glyph gets the same tinted plate as an agent bubble - it IS the agent asking.
	QuestionIconPlateBrush = FTheatreAppStyle::MakeRoundedBrush(
		FTheatreAppStyle::Blend(AgentChatStyle::Surface(), AgentChatStyle::Accent(), 0.28f), BubbleIconRadius);

	// Review rows: transparent at rest so the card stays calm, filling on hover so the row announces
	// itself as something you can act on the moment the cursor crosses it.
	ReviewRowButtonStyle = FTheatreAppStyle::MakeFlatButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), 6.f);
	ReviewRowButtonStyle
		.SetNormalPadding(FMargin(6.f, 5.f))
		.SetPressedPadding(FMargin(6.f, 5.f));

	// Hairline between review entries. Flat, not rounded - it is a rule, not a shape.
	DividerBrush = FTheatreAppStyle::MakeRoundedBrush(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), 0.f);

	// The pill's action button. A plain SButton with a bound label rather than STheatreIconButton,
	// because that template takes its Label as a fixed argument and MEASURES it at construction to
	// auto-size - a label that changes between Send / Next / Skip / Submit cannot go through it.
	ActionButtonStyle = FTheatreAppStyle::MakeRoundedButtonStyle(
		AgentChatStyle::Col("Theatre.Colours.ButtonDefault"), 20.f);
	ActionButtonStyle.SetNormalPadding(FMargin(18.f, 8.f)).SetPressedPadding(FMargin(18.f, 8.f));


	// Circular plate behind the leading chat icon: the accent mixed down into the surface, so the badge
	// reads as tinted glass on the pill rather than a saturated dot. Blend (not a runtime alpha) keeps
	// it opaque, so it does not pick up whatever the viewport shows through the translucent pill.
	const FLinearColor IconBadgeFill =
		FTheatreAppStyle::Blend(AgentChatStyle::Surface(), AgentChatStyle::Accent(), 0.28f);
	IconBadgeBrush = FTheatreAppStyle::MakeRoundedBrush(IconBadgeFill, IconBadgeRadius);

	// The badge is the collapse/expand control in BOTH states, so it is a button rather than a plate.
	// Same fill as the plate it replaces, with hover and pressed derived from it, so the resting look
	// is unchanged.
	PillToggleStyle = FTheatreAppStyle::MakeRoundedButtonStyle(IconBadgeFill, IconBadgeRadius);

	// Two stages back to back: the pill grows outward from the centred circle, then the badge settles
	// to the leading edge while the contents fade in. Closing plays the same thing backwards, so the
	// contents fade out and the badge re-centres before the pill shrinks back into it.
	PillGrowCurve   = PillAnim.AddCurve(0.f, PillGrowSeconds, ECurveEaseFunction::CubicOut);
	PillSettleCurve = PillAnim.AddCurve(PillGrowSeconds, PillSettleSeconds, ECurveEaseFunction::CubicOut);

	ChildSlot
	[
		SNew(SVerticalBox)

		// ── Chat panel (questions / summary) ─────────────────────────────
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(TAttribute<FMargin>::CreateLambda([]() -> FMargin
		{
			if (GEditor)
			{
				if (FViewport* VP = GEditor->GetActiveViewport())
				{
					const FIntPoint S = VP->GetSizeXY();
					if (S.X > 100)
					{
						const float M = S.X * 0.13f + 24.f;
						return FMargin(M, 0.f, M, 0.f);
					}
				}
			}
			return FMargin(56.f, 0.f, 56.f, 0.f);
		}))
		[
			// Held shut whenever the pill is retracted. ChatBox's own visibility is driven
			// imperatively from several places (a reply arriving, the dismiss countdown), any of which
			// would otherwise pop the panel open above a closed circle.
			SNew(SBox)
			.Visibility(this, &STheatreViewportAgentChat::GetTranscriptHostVisibility)
			[
			SAssignNew(ChatBox, SBorder)
			.BorderImage(&ChatBgBrush)
			.Padding(FMargin(12.f, 10.f))
			.Visibility(EVisibility::Collapsed)
			[
				SNew(SVerticalBox)

				// Panel header. An SOverlay rather than a row, so the centred "earlier messages" control
				// is centred on the PANEL and does not shift with the Hide button's width beside it.
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 0.f, 0.f, 6.f))
				[
					SNew(SOverlay)

					// Hide — same treatment as the Outliner / Asset Library header button (flat,
					// radius 6, "Hide" + down chevron), so collapsing a Theatre panel is one gesture
					// everywhere. Placed left here rather than right, per the panel's own design.
					+SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Center)
					[
						SNew(STheatreIconButton)
						.Width(0.f)
						.Height(0.f)
						.bFlat(true)
						.CornerRadius(6.f)
						.ContentPadding(FMargin(10.f, 4.f))
						.Label(LOCTEXT("HidePanel", "Hide"))
						.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronDown"))
						.IconColor(AgentChatStyle::TextSecondary())
						.IconSize(14.f)
						.IsFocusable(false)
						.OnClicked(this, &STheatreViewportAgentChat::HandleShowChatClicked)
					]

					// "Showing recent · N earlier messages" — only once the cap is actually hiding
					// some. Clicking lifts the cap for the rest of the session.
					+SOverlay::Slot()
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SButton)
						.ButtonStyle(&BarButtonStyle)
						.VAlign(VAlign_Center)
						.IsFocusable(false)
						.Visibility(this, &STheatreViewportAgentChat::GetEarlierMessagesVisibility)
						.OnClicked(this, &STheatreViewportAgentChat::HandleShowEarlierClicked)
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(FMargin(0.f, 0.f, 6.f, 0.f))
							[
								SNew(SImage)
								.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronUp"))
								.DesiredSizeOverride(FVector2D(BarIconGlyph, BarIconGlyph))
								.ColorAndOpacity(AgentChatStyle::TextSecondary())
							]
							+SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(this, &STheatreViewportAgentChat::GetEarlierMessagesText)
								.Font(AgentChatStyle::Font("Theatre.Font.Body"))
								.ColorAndOpacity(AgentChatStyle::TextSecondary())
							]
						]
					]
				]

				+SVerticalBox::Slot()
				.AutoHeight()
				// Insets the SCROLL VIEWPORT from the header above it, so a row clipped mid-height as it
				// scrolls out is cut away from the header rather than against it.
				.Padding(FMargin(0.f, 4.f, 0.f, 0.f))
				[
					SNew(SBox)
					.MaxDesiredHeight(300.f)
					[
						SAssignNew(MessageScroller, SScrollBox)
					]
				]
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
				[
					SAssignNew(DismissProgressBar, SHorizontalBox)
					.Visibility(EVisibility::Collapsed)
					+SHorizontalBox::Slot()
					.FillWidth(TAttribute<float>::CreateLambda([this]() -> float { return DismissProgress; }))
					[
						SNew(SBorder)
						.BorderImage(&ProgressFilledBrush)
						.Padding(FMargin(0.f))
						[
							SNew(SBox).HeightOverride(3.f)
						]
					]
					+SHorizontalBox::Slot()
					.FillWidth(TAttribute<float>::CreateLambda([this]() -> float { return FMath::Max(0.0001f, 1.f - DismissProgress); }))
					[
						SNew(SBox).HeightOverride(3.f)
					]
				]
			]
			]
		]

		// ── Clarification — FLOATS between the transcript and the pill ───────────
		//
		// Outside the transcript panel, as in the reference. Two reasons beyond looks: the question is
		// still answerable with the transcript collapsed, and picking an option rebuilds only this
		// layer. Inside the scroll box every click tore down and rebuilt the whole conversation, which
		// is what made the panel jump.
		+SVerticalBox::Slot()
		.AutoHeight()
		// Widest element in the stack, deliberately - wider than the pill, as the reference has it. Every
		// pixel here goes into card width, which is what keeps a card rectangular rather than square.
		// NEGATIVE horizontal padding, deliberately: the host sizes this widget to the PILL's width, and
		// the card row is meant to be wider than the pill (as it is in the reference). Overhanging is the
		// only way to buy card width without also widening the pill and the transcript. Nothing in the
		// overlay chain clips, so the row renders past the wrapper's bounds.
		.Padding(FMargin(-ClarificationOverhang, 6.f, -ClarificationOverhang, 0.f))
		[
			// Held shut while retracted, for the same reason as the transcript above: this box's own
			// visibility is set imperatively as clarifications arrive and would otherwise raise cards
			// over a closed circle.
			SNew(SBox)
			.Visibility(this, &STheatreViewportAgentChat::GetClarificationHostVisibility)
			[
				SAssignNew(ClarificationBox, SVerticalBox)
				.Visibility(EVisibility::Collapsed)
			]
		]

		// ── Peek line — the latest agent line while the transcript is collapsed ──
		+SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(SBox)
			.HeightOverride(ChatBarHeight)
			.Visibility(this, &STheatreViewportAgentChat::GetPeekVisibility)
			[
				SNew(SBorder)
				.BorderImage(&BarBrush)
				.Padding(BarPadding)
				.VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
					[
						SNew(SImage)
						.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Sparkles"))
						.DesiredSizeOverride(FVector2D(BarIconGlyph, BarIconGlyph))
						.ColorAndOpacity(FSlateColor(AgentChatStyle::Accent()))
					]
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &STheatreViewportAgentChat::GetPeekText)
						.Font(AgentChatStyle::Font("Theatre.Font.Body"))
						.ColorAndOpacity(AgentChatStyle::TextSecondary())
					]
				]
			]
		]

		// ── Show / hide chat bar ─────────────────────────────────────────
		// A plain SButton rather than STheatreIconButton because the content is composite (chevron +
		// label + count badge) and that template takes only an icon and a label. The style is still
		// Theatre-derived, so no engine accent leaks in.
		+SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(FMargin(0.f, 6.f, 0.f, 2.f))
		[
			// Both bars share this row, so an open clarification puts "Let the agent decide" SIDE BY SIDE
			// with Show-chat rather than stacking a second strip above it. Each carries its own
			// visibility; whichever survives alone stays centred, because a collapsed slot takes no space
			// and contributes no padding.
			//
			// The ROW needs a visibility of its own for the same reason. A parent skips a collapsed child
			// AND that child's padding - but this box is not collapsed just because everything inside it
			// is, so with both bars away it left its slot padding behind as a gap between the panel and
			// the pill.
			SNew(SHorizontalBox)
			.Visibility(this, &STheatreViewportAgentChat::GetBarRowVisibility)

			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.HeightOverride(ChatBarHeight)
				.Visibility(this, &STheatreViewportAgentChat::GetShowChatVisibility)
				[
					SNew(SButton)
					.ButtonStyle(&BarButtonStyle)
					.VAlign(VAlign_Center)
					.IsFocusable(false)
					.OnClicked(this, &STheatreViewportAgentChat::HandleShowChatClicked)
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
						[
							SNew(SImage)
							.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.ChevronUp"))
							.DesiredSizeOverride(FVector2D(BarIconGlyph, BarIconGlyph))
							.ColorAndOpacity(AgentChatStyle::TextPrimary())
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("ShowChat", "Show chat"))
							.Font(AgentChatStyle::Font("Theatre.Font.Label"))
							.ColorAndOpacity(AgentChatStyle::TextPrimary())
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
						[
							SNew(SBorder)
							.BorderImage(&CountBadgeBrush)
							.Padding(FMargin(7.f, 1.f))
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(this, &STheatreViewportAgentChat::GetMessageCountText)
								.Font(AgentChatStyle::Font("Theatre.Font.Label"))
								.ColorAndOpacity(AgentChatStyle::TextPrimary())
							]
						]
					]
				]
			]

			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SSpacer)
				.Size(FVector2D(BarGap, 0.f))
				.Visibility(this, &STheatreViewportAgentChat::GetAgentChoiceGapVisibility)
			]

			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.HeightOverride(ChatBarHeight)
				.Visibility(this, &STheatreViewportAgentChat::GetAgentChoiceVisibility)
				[
					SNew(SButton)
					.ButtonStyle(&AgentChoiceButtonStyle)
					.VAlign(VAlign_Center)
					.IsFocusable(false)
					.ToolTipText(LOCTEXT("AgentChoiceTip", "Send no preference for this question and let the agent choose."))
					.OnClicked(this, &STheatreViewportAgentChat::HandleAgentChoiceClicked)
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
						[
							SNew(SImage)
							.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Sparkles"))
							.DesiredSizeOverride(FVector2D(BarIconGlyph, BarIconGlyph))
							.ColorAndOpacity(this, &STheatreViewportAgentChat::GetAgentChoiceTint)
						]
						+SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("AgentChoice", "Let the agent decide"))
							.Font(AgentChatStyle::Font("Theatre.Font.Label"))
							.ColorAndOpacity(this, &STheatreViewportAgentChat::GetAgentChoiceTint)
						]
					]
				]
			]
		]

		// ── Pill ─────────────────────────────────────────────────────────
		// Margin = (1 - 0.64) / 2 * viewport_width  →  pill fills 64% of viewport.
		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(TAttribute<FMargin>::CreateLambda([this]() -> FMargin
		{
			// None until the pill is fully open: the box around this widget is sized to the exact
			// current width on every frame of the animation, so any margin here would eat into it and
			// the card could never reach either a full diameter or a full width.
			if (GetPillGrowAlpha() < 1.f)
			{
				return FMargin(0.f);
			}

			if (GEditor)
			{
				if (FViewport* VP = GEditor->GetActiveViewport())
				{
					const FIntPoint S = VP->GetSizeXY();
					if (S.X > 100)
						return FMargin(S.X * 0.13f, 0.f);
				}
			}
			return FMargin(32.f, 0.f);
		}))
		[
			SNew(STheatreOverlayCard)
			// Stadium: the radius is half the FINISHED pill height, which is what makes the ends read as
			// true semicircles instead of soft corners. The height itself comes from the content box
			// below plus this padding, so the two can never disagree.
			.CornerRadius(PillHeight * 0.5f)
			.Padding(FMargin(PillPaddingH, PillPaddingV))
			[
				SNew(SBox)
				.HeightOverride(PillContentHeight)
				// The input carries a minimum width, so it cannot be squeezed - it has to be CUT. This
				// is what makes the pill read as opening over its contents rather than squashing them.
				.Clipping(EWidgetClipping::ClipToBounds)
				[
					SNew(SHorizontalBox)

					// Leading chat-icon badge — the pill's identity mark, always present regardless of
					// which mode the switcher beside it is in, and the control that collapses the pill
					// to a circle or opens it back out.
					//
					// Its slot padding is symmetric while collapsed so the badge centres in the circle:
					// card padding (8) + badge (36) + card padding (8) is exactly the collapsed
					// diameter, and any asymmetric slot padding would push it off centre.
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(TAttribute<FMargin>(this, &STheatreViewportAgentChat::GetBadgeSlotPadding))
					[
						SNew(SBox)
						.WidthOverride(IconBadgeSize)
						.HeightOverride(IconBadgeSize)
						[
							SNew(SButton)
							.ButtonStyle(&PillToggleStyle)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.ContentPadding(FMargin(0.f))
							// Not focusable: taking Slate focus here would kill the viewport's camera and
							// gizmo keys. Expanding hands focus to the input deliberately instead.
							.IsFocusable(false)
							.ToolTipText(this, &STheatreViewportAgentChat::GetPillToggleTooltip)
							.OnClicked(this, &STheatreViewportAgentChat::HandlePillToggleClicked)
							[
								SNew(SImage)
								.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Chat"))
								.DesiredSizeOverride(FVector2D(IconBadgeGlyph, IconBadgeGlyph))
								.ColorAndOpacity(FSlateColor(AgentChatStyle::Accent()))
							]
						]
					]

					// Everything past the badge fades in together over the second stage, so it sits under
					// one wrapper whose opacity is pushed from TickPillAnimation. RenderOpacity is a plain
					// construction argument rather than an attribute, so it cannot be bound and has to be
					// driven imperatively.
					+SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(FMargin(0.f))
					[
						SAssignNew(PillContentFade, SHorizontalBox)

					// Left area — switches between input / spinner / options
					+SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(FMargin(0.f))
					[
						SAssignNew(PillModeSwitcher, SWidgetSwitcher)
						.WidgetIndex(0)
						.Visibility(this, &STheatreViewportAgentChat::GetPillExpandedVisibility)

						// Slot 0 — idle: text input (Send lives outside the switcher)
						+SWidgetSwitcher::Slot()
						[
							SNew(SHorizontalBox)
							+SHorizontalBox::Slot()
							.FillWidth(1.f)
							.VAlign(VAlign_Center)
							.Padding(8.f, 0.f, 8.f, 0.f)
							[
								SNew(SBorder)
								.BorderImage(&InputBgBrush)
								.Padding(FMargin(12.f, 6.f))
								[
									SNew(SBox)
									.MinDesiredWidth(280.f)
									[
										SAssignNew(InputBox, SEditableText)
										// Locked while a clarification is open; the hint carries the
										// instruction for whichever stage that is.
										.IsReadOnly(this, &STheatreViewportAgentChat::IsInputReadOnly)
										.HintText(this, &STheatreViewportAgentChat::GetInputHintText)
										.Font(AgentChatStyle::Font("Theatre.Font.Body"))
										.ColorAndOpacity(AgentChatStyle::TextPrimary())
										.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type CommitMethod)
										{
											if (CommitMethod == ETextCommit::OnEnter)
												HandleSendClicked();
										})
									]
								]
							]
						]

						// Slot 1 — busy: ASCII spinner + cycling status text in one STextBlock
						+SWidgetSwitcher::Slot()
						[
							SNew(SBox)
							.VAlign(VAlign_Center)
							.Padding(FMargin(12.f, 0.f))
							[
								SAssignNew(StatusTextWidget, STextBlock)
								.Text(FText::FromString(TEXT("|  Thinking...")))
								.Font(AgentChatStyle::Font("Theatre.Font.BodyItalic"))
								.ColorAndOpacity(AgentChatStyle::TextSecondary())
							]
						]

					]

					// Two modes only. The clarification options used to be a third; they are cards in the
					// panel now, so nothing replaces the input while the agent waits on an answer.

					// The one action button: Send / Next / Skip / Submit. Everything about it is bound,
					// so it re-reads the state each layout pass and never needs rebuilding.
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.MinDesiredWidth(88.f)
						.Visibility(this, &STheatreViewportAgentChat::GetPillExpandedVisibility)
						[
							SNew(SButton)
							.ButtonStyle(&ActionButtonStyle)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.IsFocusable(false)
							.IsEnabled(this, &STheatreViewportAgentChat::IsActionEnabled)
							.OnClicked(this, &STheatreViewportAgentChat::HandleActionClicked)
							[
								SNew(STextBlock)
								.Text(this, &STheatreViewportAgentChat::GetActionLabel)
								.Font(AgentChatStyle::Font("Theatre.Font.Label"))
								.ColorAndOpacity(AgentChatStyle::TextPrimary())
							]
						]
					]
					]
				]
			]
		]
	];

	if (PillContentFade.IsValid())
	{
		PillContentFade->SetRenderOpacity(0.f);
	}

	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		HistoryChangedHandle = History->OnChanged.AddSP(this, &STheatreViewportAgentChat::SyncDisplay);
		SyncDisplay();
	}
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

STheatreViewportAgentChat::~STheatreViewportAgentChat()
{
	// Closing the panel is a Stop: with no total cap an orphaned request has no Stop anywhere, and a reopened panel
	// starts not-busy, so a second run could start against the same stage. The shared flag (not the serial) is what
	// silences the completion - WeakSelf no longer pins inside the destructor.
	++RequestSerial;
	if (ActiveCancelled.IsValid())
	{
		*ActiveCancelled = true;
		ActiveCancelled.Reset();
	}
	if (ActiveRequest.IsValid())
	{
		ActiveRequest->CancelRequest();
		ActiveRequest.Reset();
	}
	if (ActiveTurn.IsValid())
	{
		ActiveTurn->End();
		ActiveTurn.Reset();
	}

	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		History->OnChanged.Remove(HistoryChangedHandle);
	}
}

TSharedRef<SWidget> STheatreViewportAgentChat::MakeMessageRow(const FTheatreAgentChatEntry& Entry, int32 EntryIndex)
{
	if (Entry.Kind == ETheatreAgentChatKind::Approval)
	{
		return MakeApprovalRow(Entry);
	}

	const ETheatreAgentChatRole Role = Entry.Role;
	const FString Text = EntryDisplayText(Entry);

	// System entries are the tool calls, delegations and errors. They render as a muted line rather
	// than a bubble - secondary to the conversation, but present, which is the only reason an error is
	// visible at all. Where the event carried an agent name, VPHandleEvent has already formatted it
	// into Text, so nothing needs parsing back out of it.
	if (Role == ETheatreAgentChatRole::System)
	{
		return SNew(SBox)
			// Indented to the bubbles' text column, so the activity reads as belonging under them.
			.Padding(FMargin(BubbleIconSize + BubbleIconGap, 2.f, 0.f, 2.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Text))
				.Font(AgentChatStyle::Font("Theatre.Font.BodyItalic"))
				.ColorAndOpacity(AgentChatStyle::TextMuted())
				.WrapTextAt(BubbleMaxTextWidth)
			];
	}

	const bool bIsUser = (Role == ETheatreAgentChatRole::User);

	// A conclusion is an ordinary agent bubble that grew a footer. The text and the footer stack inside
	// the bubble, right of the icon, so the rating lines up under the words it is rating.
	const bool bConcluding = !bIsUser && (Role == ETheatreAgentChatRole::Agent) && Entry.bConcludesTurn;

	const TSharedRef<SVerticalBox> Content = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(FText::FromString(Text))
			.Font(AgentChatStyle::Font("Theatre.Font.Body"))
			.ColorAndOpacity(AgentChatStyle::TextPrimary())
			.WrapTextAt(BubbleMaxTextWidth)
		];

	if (bConcluding)
	{
		Content->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.f, 8.f, 0.f, 0.f))
		[
			MakeConclusionFooter(Entry, EntryIndex)
		];

		// The form belongs to ONE conclusion at a time. Feedback already given closes it for good.
		if (FeedbackEntryIndex == EntryIndex && !Entry.bFeedbackGiven)
		{
			Content->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.f, 8.f, 0.f, 0.f))
			[
				MakeFeedbackForm(EntryIndex)
			];
		}
	}

	const TSharedRef<SWidget> Bubble =
		SNew(SBorder)
		.BorderImage(&BubbleBrush)
		.Padding(BubblePadding)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Top)
			.Padding(FMargin(0.f, 0.f, BubbleIconGap, 0.f))
			[
				SNew(SBox)
				.WidthOverride(BubbleIconSize)
				.HeightOverride(BubbleIconSize)
				[
					SNew(SBorder)
					.BorderImage(bIsUser ? &UserIconPlateBrush : &AgentIconPlateBrush)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image(FTheatreAppStyle::Get().GetBrush(
							bIsUser ? "Theatre.Icons.Person" : "Theatre.Icons.Sparkles"))
						.DesiredSizeOverride(FVector2D(BubbleIconGlyph, BubbleIconGlyph))
						.ColorAndOpacity(bIsUser
							? AgentChatStyle::TextSecondary()
							: FSlateColor(AgentChatStyle::Accent()))
					]
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				Content
			]
		];

	// A bubble hugs its content, so the row is what places it: the FillWidth spacer goes on whichever
	// side should collapse - leading for the user (pushing the bubble right), trailing for the agent.
	const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	if (bIsUser)
	{
		Row->AddSlot().FillWidth(1.f);
	}
	Row->AddSlot().AutoWidth()[ Bubble ];
	if (!bIsUser)
	{
		Row->AddSlot().FillWidth(1.f);
	}
	return Row;
}

// ── Conclusion & feedback ────────────────────────────────────────────────────

TSharedRef<SWidget> STheatreViewportAgentChat::MakeConclusionFooter(const FTheatreAgentChatEntry& Entry, int32 EntryIndex)
{
	if (Entry.bFeedbackGiven)
	{
		return SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 5.f, 0.f))
			[
				SNew(SImage)
				.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Check"))
				.DesiredSizeOverride(FVector2D(RatingGlyph, RatingGlyph))
				.ColorAndOpacity(FSlateColor(AgentChatStyle::Accent()))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FeedbackThanks", "Thanks for the feedback"))
				.Font(AgentChatStyle::Font("Theatre.Font.Small"))
				.ColorAndOpacity(AgentChatStyle::TextMuted())
			];
	}

	auto MakeRatingButton = [this, EntryIndex](ETheatreConclusionRating Rating, const FName& Icon,
		const FText& Label, bool bActive)
	{
		const FSlateColor Tint = bActive
			? FSlateColor(AgentChatStyle::Accent())
			: AgentChatStyle::TextMuted();

		return SNew(SButton)
			.ButtonStyle(&RatingButtonStyle)
			.VAlign(VAlign_Center)
			.IsFocusable(false)
			.OnClicked(this, &STheatreViewportAgentChat::HandleRatingClicked, EntryIndex, Rating)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 0.f, 5.f, 0.f))
				[
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush(Icon))
					.DesiredSizeOverride(FVector2D(RatingGlyph, RatingGlyph))
					.ColorAndOpacity(Tint)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(Label)
					.Font(AgentChatStyle::Font("Theatre.Font.Small"))
					.ColorAndOpacity(Tint)
				]
			];
	};

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(FMargin(0.f, 0.f, 4.f, 0.f))
		[
			MakeRatingButton(ETheatreConclusionRating::Liked, "Theatre.Icons.ThumbsUp",
				LOCTEXT("RateUp", "Helpful"), Entry.Rating == ETheatreConclusionRating::Liked)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			MakeRatingButton(ETheatreConclusionRating::Disliked, "Theatre.Icons.ThumbsDown",
				LOCTEXT("RateDown", "Not helpful"), Entry.Rating == ETheatreConclusionRating::Disliked)
		];
}

TSharedRef<SWidget> STheatreViewportAgentChat::MakeFeedbackForm(int32 EntryIndex)
{
	const UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History || !History->GetEntries().IsValidIndex(EntryIndex))
	{
		return SNullWidget::NullWidget;
	}

	const ETheatreConclusionRating Rating = History->GetEntries()[EntryIndex].Rating;
	const bool bLiked = (Rating == ETheatreConclusionRating::Liked);

	const TSharedRef<SVerticalBox> Form = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 0.f, 0.f, 7.f))
		[
			SNew(STextBlock)
			.Text(bLiked ? LOCTEXT("FeedbackPromptUp", "What did you like?")
			             : LOCTEXT("FeedbackPromptDown", "What was off?"))
			.Font(AgentChatStyle::Font("Theatre.Font.Label"))
			.ColorAndOpacity(AgentChatStyle::TextPrimary())
		];

	// Chips wrap rather than clip: they are written by us for now and will come from the host later,
	// where their number and length are nobody's guess.
	const TSharedRef<SWrapBox> Chips = SNew(SWrapBox)
		.UseAllottedSize(true)
		.InnerSlotPadding(FVector2D(FeedbackChipGap, FeedbackChipGap));

	for (const FString& Category : FeedbackCategoriesFor(Rating))
	{
		const bool bPicked = FeedbackCategories.Contains(Category);
		const FString CategoryCopy = Category;

		Chips->AddSlot()
		[
			SNew(SButton)
			.ButtonStyle(bPicked ? &CardSelectedButtonStyle : &FeedbackChipStyle)
			.VAlign(VAlign_Center)
			.IsFocusable(false)
			.OnClicked_Lambda([this, CategoryCopy]() -> FReply
			{
				// A draft change touches nothing in history, so it rebuilds THIS layer only - going
				// through SyncDisplay would re-scroll the transcript on every chip.
				if (FeedbackCategories.Contains(CategoryCopy)) { FeedbackCategories.Remove(CategoryCopy); }
				else                                           { FeedbackCategories.Add(CategoryCopy); }
				RebuildTranscript();
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(FText::FromString(CategoryCopy))
				.Font(AgentChatStyle::Font("Theatre.Font.Small"))
				.ColorAndOpacity(bPicked ? AgentChatStyle::TextPrimary() : AgentChatStyle::TextSecondary())
			]
		];
	}

	Form->AddSlot()
	.AutoHeight()
	[
		Chips
	];

	// SMultiLineEditableText inside a Theatre-brushed border, the same construction the pill uses for its
	// input - the engine's boxed variants bring their own styling, and with it the engine accent.
	Form->AddSlot()
	.AutoHeight()
	.Padding(FMargin(0.f, 8.f, 0.f, 0.f))
	[
		SNew(SBorder)
		.BorderImage(&InputBgBrush)
		.Padding(FMargin(8.f, 6.f))
		[
			SNew(SBox)
			.HeightOverride(FeedbackTextHeight)
			[
				SNew(SMultiLineEditableText)
				.Text(FText::FromString(FeedbackText))
				.HintText(LOCTEXT("FeedbackTextHint", "Tell the agent more (optional)"))
				// TextStyle, not Font: this widget has no ColorAndOpacity, and its colour, selection
				// highlight and shadow all ride on the style - a bare Font leaves FCoreStyle's NormalText
				// supplying the rest.
				.TextStyle(&FTheatreAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("Theatre.Text.Body"))
				.AutoWrapText(true)
				// Straight into the draft on every keystroke: the transcript rebuilds underneath this
				// widget, and anything left only in the text box would go with it.
				.OnTextChanged_Lambda([this](const FText& NewText)
				{
					FeedbackText = NewText.ToString();
				})
			]
		]
	];

	Form->AddSlot()
	.AutoHeight()
	.Padding(FMargin(0.f, 9.f, 0.f, 0.f))
	[
		SNew(SHorizontalBox)

		// A toggle button rather than SCheckBox, which arrives with the engine's own checked-state blue.
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(&RatingButtonStyle)
			.VAlign(VAlign_Center)
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("ProjectRuleTip", "Remember this for the whole project, not just this task."))
			.OnClicked_Lambda([this]() -> FReply
			{
				bFeedbackProjectRule = !bFeedbackProjectRule;
				RebuildTranscript();
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 0.f, 6.f, 0.f))
				[
					SNew(SImage)
					.Image(FTheatreAppStyle::Get().GetBrush(bFeedbackProjectRule
						? "Theatre.Icons.CheckboxChecked" : "Theatre.Icons.Checkbox"))
					.DesiredSizeOverride(FVector2D(FeedbackTickBox, FeedbackTickBox))
					.ColorAndOpacity(bFeedbackProjectRule
						? FSlateColor(AgentChatStyle::Accent())
						: AgentChatStyle::TextSecondary())
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ProjectRule", "Set as a project rule"))
					.Font(AgentChatStyle::Font("Theatre.Font.Small"))
					.ColorAndOpacity(bFeedbackProjectRule
						? AgentChatStyle::TextPrimary()
						: AgentChatStyle::TextSecondary())
				]
			]
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(&ApproveButtonStyle)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.IsFocusable(false)
			.OnClicked(this, &STheatreViewportAgentChat::HandleFeedbackSubmit, EntryIndex)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FeedbackSubmit", "Submit"))
				.Font(AgentChatStyle::Font("Theatre.Font.Label"))
				.ColorAndOpacity(AgentChatStyle::TextPrimary())
			]
		]
	];

	// A minimum width so the form does not collapse onto a one-word conclusion ("Done.") - the bubble
	// hugs its content, and without this the chips and the text box would be shaped by the reply above.
	return SNew(SBox)
		.MinDesiredWidth(FeedbackFormWidth)
		[
			Form
		];
}

FReply STheatreViewportAgentChat::HandleRatingClicked(int32 EntryIndex, ETheatreConclusionRating Rating)
{
	UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History || !History->GetEntries().IsValidIndex(EntryIndex))
	{
		return FReply::Handled();
	}
	if (History->GetEntries()[EntryIndex].bFeedbackGiven)
	{
		return FReply::Handled();
	}

	// Clicking the rating that is already showing closes the form. The rating STAYS - it is worth
	// something on its own, and someone who rated but had nothing to add should not have to undo it.
	const bool bClosing = (FeedbackEntryIndex == EntryIndex)
		&& (History->GetEntries()[EntryIndex].Rating == Rating);

	ResetFeedbackDraft();
	History->SetConclusionRating(EntryIndex, Rating);
	FeedbackEntryIndex = bClosing ? INDEX_NONE : EntryIndex;

	// SetConclusionRating has already broadcast, which rebuilt the transcript with the OLD form state.
	// Rebuilt again here so the form opens (or closes) in the same click.
	RebuildTranscript();
	if (MessageScroller.IsValid())
	{
		MessageScroller->ScrollToEnd();
	}
	return FReply::Handled();
}

FReply STheatreViewportAgentChat::HandleFeedbackSubmit(int32 EntryIndex)
{
	UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History)
	{
		return FReply::Handled();
	}

	// NOTHING IS SENT YET. The agent host has no feedback route, and the one channel that exists - a
	// prompt POSTed to /chat - would start a whole agent turn in reply, which is not what submitting
	// feedback should do. The draft is recorded on the entry so the form does not reopen, and this is
	// the single place a real call goes when the route lands.
	History->MarkFeedbackGiven(EntryIndex);

	ResetFeedbackDraft();
	FeedbackEntryIndex = INDEX_NONE;
	RebuildTranscript();
	return FReply::Handled();
}

void STheatreViewportAgentChat::ResetFeedbackDraft()
{
	FeedbackCategories.Reset();
	FeedbackText.Reset();
	bFeedbackProjectRule = false;
}

// ── Clarification (HITL) ─────────────────────────────────────────────────────

TSharedRef<SWidget> STheatreViewportAgentChat::MakeOptionCards(const FClarificationQuestion& Question)
{
	// SUniformGridPanel, not SGridPanel: it sizes EVERY cell to the largest child and divides the
	// available width evenly, so all cards match in both dimensions. SGridPanel only equalised within a
	// row, so one option wrapping to a second line made the whole bottom row taller than the top.
	const TSharedRef<SUniformGridPanel> Cards = SNew(SUniformGridPanel)
		// Applied around every cell, so the visible gap between two cards is twice this.
		.SlotPadding(FMargin(CardGap * 0.5f));

	const int32 Columns = CardColumnsFor(Question.Options.Num());

	const FString QuestionKey = Question.Key;
	const FClarificationAnswer CurrentAnswer = ClarificationAnswers.FindRef(QuestionKey);

	for (int32 Index = 0; Index < Question.Options.Num(); ++Index)
	{
		const FClarificationOption& Option = Question.Options[Index];
		const FString OptionValue = Option.Value;
		const FString OptionLabel = Option.Label;
		// Matched on VALUE, which is what was stored - two options may legitimately share a label. An
		// answer of "let the agent decide" rings no card, so it is excluded here rather than left to
		// coincide with an empty value.
		const bool bSelected = !CurrentAnswer.bAgentChoice && CurrentAnswer.Value == OptionValue
			&& !CurrentAnswer.Value.IsEmpty();
		const bool bRecommended = Option.bRecommended;

		const int32 Column = Index % Columns;
		const int32 Row = Index / Columns;

		Cards->AddSlot(Column, Row)
		[
			SNew(SButton)
			.ButtonStyle(bSelected ? &CardSelectedButtonStyle : &CardButtonStyle)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.IsFocusable(false)
			.OnClicked_Lambda([this, QuestionKey, OptionValue, OptionLabel]() -> FReply
			{
				ClarificationAnswers.Add(QuestionKey, FClarificationAnswer{ OptionValue, OptionLabel, false });
				// Only this layer. SyncDisplay would rebuild the transcript and re-scroll it, for a
				// change that touches nothing but which card is ringed.
				RefreshClarification();
				return FReply::Handled();
			})
			[
				// Reference layout: a header line carrying the index and, on the suggested option, the
				// badge - then the option itself beneath it in the heading weight. The header is a fixed
				// height, so a card with a badge cannot come out taller than one without.
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(CardLineHeight)
					[
						SNew(SHorizontalBox)

						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							// Zero-padded as in the reference, 1-based to match the number keys it advertises
							// (those are not wired yet - see the tracker).
							.Text(FText::FromString(FString::Printf(TEXT("%02d"), Index + 1)))
							.Font(AgentChatStyle::Font("Theatre.Font.Small"))
							.ColorAndOpacity(bSelected
								? FSlateColor(AgentChatStyle::Accent())
								: AgentChatStyle::TextMuted())
						]

						+ SHorizontalBox::Slot()
						.FillWidth(1.f)

						// Solid accent with a sparkle, as in the reference. This is the agent's endorsement,
						// and the one element on these cards that earns the full accent.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
						[
							SNew(SBorder)
							.BorderImage(&RecommendedBadgeBrush)
							.Padding(FMargin(6.f, 1.f))
							.VAlign(VAlign_Center)
							.Visibility(bRecommended ? EVisibility::Visible : EVisibility::Collapsed)
							[
								SNew(SHorizontalBox)

								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(FMargin(0.f, 0.f, 4.f, 0.f))
								[
									SNew(SImage)
									.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Sparkles"))
									.DesiredSizeOverride(FVector2D(9.f, 9.f))
									.ColorAndOpacity(AgentChatStyle::TextPrimary())
								]

								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text(LOCTEXT("Recommended", "RECOMMENDED"))
									.Font(AgentChatStyle::Font("Theatre.Font.Small"))
									.ColorAndOpacity(AgentChatStyle::TextPrimary())
								]
							]
						]
					]
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 5.f, 0.f, 0.f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(OptionLabel))
					// Heading weight: the option name is the card's subject, whether or not a description
					// follows it.
					.Font(AgentChatStyle::Font("Theatre.Font.Heading"))
					.ColorAndOpacity(AgentChatStyle::TextPrimary())
					.AutoWrapText(true)
				]

				// Below the label in weight but still meant to be READ - it is the difference between two
				// framings, not a footnote. Small/muted put it a step too far down and it went grey on
				// grey. Collapsed when absent, which is what keeps a host that sends no descriptions
				// rendering exactly as before.
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.f, 4.f, 0.f, 0.f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(Option.Description))
					.Font(AgentChatStyle::Font("Theatre.Font.Body"))
					.ColorAndOpacity(AgentChatStyle::TextSecondary())
					.AutoWrapText(true)
					.Visibility(Option.Description.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
				]
			]
		];
	}

	return Cards;
}

EVisibility STheatreViewportAgentChat::GetAgentChoiceVisibility() const
{
	// Only while a question is actually on screen. In review the cards are gone and every answer is
	// already settled - an escape hatch there would be offering a way out of a decision already made.
	if (PendingClarification.IsEmpty() || IsInSummaryState())
	{
		return EVisibility::Collapsed;
	}
	if (!PendingClarification.IsValidIndex(CurrentQuestionIndex))
	{
		return EVisibility::Collapsed;
	}
	return PendingClarification[CurrentQuestionIndex].bAllowAgentChoice
		? EVisibility::Visible
		: EVisibility::Collapsed;
}

EVisibility STheatreViewportAgentChat::GetBarRowVisibility() const
{
	// Nothing sits above the circle while retracted, including an agent-choice bar raised by a
	// clarification that arrived in the meantime.
	if (bPillCollapsed)
	{
		return EVisibility::Collapsed;
	}

	return (GetShowChatVisibility() == EVisibility::Visible
		|| GetAgentChoiceVisibility() == EVisibility::Visible)
		? EVisibility::Visible
		: EVisibility::Collapsed;
}

EVisibility STheatreViewportAgentChat::GetAgentChoiceGapVisibility() const
{
	// A collapsed slot contributes no padding, so the surviving bar stays centred on its own; the gap
	// only has to exist when there are two of them.
	return (GetShowChatVisibility() == EVisibility::Visible
		&& GetAgentChoiceVisibility() == EVisibility::Visible)
		? EVisibility::Visible
		: EVisibility::Collapsed;
}

FSlateColor STheatreViewportAgentChat::GetAgentChoiceTint() const
{
	if (!PendingClarification.IsValidIndex(CurrentQuestionIndex))
	{
		return AgentChatStyle::TextSecondary();
	}
	const FClarificationAnswer Answer =
		ClarificationAnswers.FindRef(PendingClarification[CurrentQuestionIndex].Key);
	return Answer.bAgentChoice ? FSlateColor(AgentChatStyle::Accent()) : AgentChatStyle::TextSecondary();
}

FReply STheatreViewportAgentChat::HandleAgentChoiceClicked()
{
	if (!PendingClarification.IsValidIndex(CurrentQuestionIndex))
	{
		return FReply::Handled();
	}

	// Label as well as flag: the review card and the transcript both read Label, and neither should have
	// to know what an empty value means.
	ClarificationAnswers.Add(PendingClarification[CurrentQuestionIndex].Key,
		FClarificationAnswer{ FString(), LOCTEXT("AgentChoice", "Let the agent decide").ToString(), true });

	// Rebuilds the cards, so whichever one was ringed lets go. This bar's own state is bound and needs
	// no rebuild of its own.
	RefreshClarification();
	return FReply::Handled();
}

TSharedRef<SWidget> STheatreViewportAgentChat::MakeApprovalRow(const FTheatreAgentChatEntry& Entry)
{
	const bool bDestructive = Entry.bDestructive;
	const bool bPending     = (Entry.ApprovalState == ETheatreApprovalState::Pending);
	const bool bApproved    = (Entry.ApprovalState == ETheatreApprovalState::Approved);

	const FSlateColor Mark = bDestructive
		? FSlateColor(AgentChatStyle::Col("Theatre.Colours.Destructive"))
		: FSlateColor(AgentChatStyle::Accent());

	// "Niepce wants to:" where the event named the agent, and the neutral form where it did not. The name
	// is used ONLY because this event carries it - it is never carried forward from an earlier one.
	const FText Heading = Entry.AgentName.IsEmpty()
		? LOCTEXT("ApprovalHeadingAnon", "The agent needs your approval")
		: FText::Format(LOCTEXT("ApprovalHeading", "{0} needs your approval"), FText::FromString(Entry.AgentName));

	const FString EventId = Entry.EventId;

	const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(STextBlock)
			.Text(Heading)
			.Font(AgentChatStyle::Font("Theatre.Font.Small"))
			.ColorAndOpacity(Mark)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(0.f, 3.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Entry.Text))
			.Font(AgentChatStyle::Font("Theatre.Font.Body"))
			.ColorAndOpacity(AgentChatStyle::TextPrimary())
			.WrapTextAt(BubbleMaxTextWidth)
		];

	if (bPending)
	{
		Body->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.f, 9.f, 0.f, 0.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(0.f, 0.f, 6.f, 0.f))
			[
				SNew(SButton)
				.ButtonStyle(bDestructive ? &DestructiveApproveButtonStyle : &ApproveButtonStyle)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.IsFocusable(false)
				.OnClicked(this, &STheatreViewportAgentChat::HandleApprovalClicked, EventId, true)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Approve", "Approve"))
					.Font(AgentChatStyle::Font("Theatre.Font.Label"))
					.ColorAndOpacity(AgentChatStyle::TextPrimary())
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(&DenyButtonStyle)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.IsFocusable(false)
				.OnClicked(this, &STheatreViewportAgentChat::HandleApprovalClicked, EventId, false)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Deny", "Deny"))
					.Font(AgentChatStyle::Font("Theatre.Font.Label"))
					.ColorAndOpacity(AgentChatStyle::TextSecondary())
				]
			]
		];
	}
	else
	{
		// Answered: the verdict replaces the buttons rather than disabling them. A greyed-out pair still
		// reads as something you might yet press, and this exchange is closed.
		Body->AddSlot()
		.AutoHeight()
		.Padding(FMargin(0.f, 8.f, 0.f, 0.f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 5.f, 0.f))
			[
				SNew(SImage)
				.Image(FTheatreAppStyle::Get().GetBrush(bApproved ? "Theatre.Icons.Check" : "Theatre.Icons.Close"))
				.DesiredSizeOverride(FVector2D(BarIconGlyph, BarIconGlyph))
				.ColorAndOpacity(bApproved ? Mark : AgentChatStyle::TextMuted())
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(bApproved ? LOCTEXT("Approved", "Approved") : LOCTEXT("Denied", "Denied"))
				.Font(AgentChatStyle::Font("Theatre.Font.Label"))
				.ColorAndOpacity(bApproved ? Mark : AgentChatStyle::TextMuted())
			]
		];
	}

	// Left-aligned and icon-first, like any agent bubble - it IS the agent talking. Icon pinned to the
	// TOP rather than centred, because this bubble grows with its buttons and a centred mark would drift
	// away from the line it belongs to.
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SBorder)
			.BorderImage(bDestructive ? &DestructiveBubbleBrush : &BubbleBrush)
			.Padding(BubblePadding)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Top)
				.Padding(FMargin(0.f, 0.f, BubbleIconGap, 0.f))
				[
					SNew(SBox)
					.WidthOverride(BubbleIconSize)
					.HeightOverride(BubbleIconSize)
					[
						SNew(SBorder)
						.BorderImage(bDestructive ? &DestructiveIconPlateBrush : &AgentIconPlateBrush)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						[
							SNew(SImage)
							// The variants differ in glyph as well as colour: a question is being asked
							// either way, but only one of them cannot be taken back.
							.Image(FTheatreAppStyle::Get().GetBrush(
								bDestructive ? "Theatre.Icons.AlertTriangle" : "Theatre.Icons.HelpCircle"))
							.DesiredSizeOverride(FVector2D(BubbleIconGlyph, BubbleIconGlyph))
							.ColorAndOpacity(Mark)
						]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					Body
				]
			]
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.f);
}

FReply STheatreViewportAgentChat::HandleApprovalClicked(FString EventId, bool bApproved)
{
	UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History)
	{
		return FReply::Handled();
	}

	// The history refuses a second answer, so a double click or a stale button cannot overturn a verdict
	// the host has already been told about - and nothing is sent when it refuses.
	if (!History->SetApprovalState(EventId,
		bApproved ? ETheatreApprovalState::Approved : ETheatreApprovalState::Denied))
	{
		return FReply::Handled();
	}

	// Structured for a host that understands it, prose for one that does not - both say the same thing.
	const TSharedRef<FJsonObject> Approval = MakeShared<FJsonObject>();
	Approval->SetStringField(TEXT("id"), EventId);
	Approval->SetBoolField(TEXT("approved"), bApproved);
	const TSharedRef<FJsonObject> Structured = MakeShared<FJsonObject>();
	Structured->SetObjectField(TEXT("approval"), Approval);

	bIsDismissing = false;
	CurrentBusyText.Empty();
	CurrentPillMode = -1;
	bIsAgentBusy = true;
	SyncDisplay();

	DispatchPrompt(bApproved ? TEXT("Approved.") : TEXT("Denied."), Structured);
	return FReply::Handled();
}

TSharedRef<SWidget> STheatreViewportAgentChat::MakeQuestionRow(const FString& Question, const FText& Counter) const
{
	// The same bubble shape as an agent message, with the question glyph in place of the agent's: it is
	// the agent talking, just asking rather than reporting. It floats with the cards while live, and
	// moves into the transcript once answered (see HandleNavButtonClicked).
	//
	// Hugs its content so the caller can centre it over the cards, as the reference does - a question
	// addressed to the whole card row rather than one more left-aligned message.
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SBorder)
			.BorderImage(&BubbleBrush)
			.Padding(BubblePadding)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(0.f, 0.f, BubbleIconGap, 0.f))
				[
					SNew(SBox)
					.WidthOverride(BubbleIconSize)
					.HeightOverride(BubbleIconSize)
					[
						SNew(SBorder)
						.BorderImage(&QuestionIconPlateBrush)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						[
							SNew(SImage)
							.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.HelpCircle"))
							.DesiredSizeOverride(FVector2D(BubbleIconGlyph, BubbleIconGlyph))
							.ColorAndOpacity(FSlateColor(AgentChatStyle::Accent()))
						]
					]
				]

				// Question, and the progress line stacked under it. Both live INSIDE the bubble: on its own
				// line below, the counter was bare text on the live viewport - the one element in this layer
				// with no surface behind it - and vanished against a bright scene.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Text(FText::FromString(Question))
						.Font(AgentChatStyle::Font("Theatre.Font.Label"))
						.ColorAndOpacity(AgentChatStyle::TextPrimary())
						.WrapTextAt(BubbleMaxTextWidth)
					]

					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(FMargin(0.f, 2.f, 0.f, 0.f))
					[
						SNew(STextBlock)
						.Text(Counter)
						.Font(AgentChatStyle::Font("Theatre.Font.Small"))
						.ColorAndOpacity(AgentChatStyle::TextSecondary())
						.Visibility(Counter.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
					]
				]
			]
		];
}

void STheatreViewportAgentChat::RefreshClarification()
{
	if (!ClarificationBox.IsValid())
	{
		return;
	}

	ClarificationBox->ClearChildren();

	if (PendingClarification.IsEmpty())
	{
		ClarificationBox->SetVisibility(EVisibility::Collapsed);
		return;
	}

	// The question bubble heads BOTH stages. In review CurrentQuestionIndex has run past the end, so it
	// clamps to the last question - the one just answered - and the bubble simply stays put while the
	// cards beneath it are replaced by the review card.
	const int32 HeadingIndex = FMath::Clamp(CurrentQuestionIndex, 0, PendingClarification.Num() - 1);

	// "2 of 3", only when there IS more than one question, and only while answering: in review the card
	// below lists every question, so a counter beside one of them says nothing.
	FText Counter;
	if (PendingClarification.Num() > 1 && !IsInSummaryState())
	{
		Counter = FText::Format(LOCTEXT("QuestionProgress", "Question {0} of {1}"),
			FText::AsNumber(CurrentQuestionIndex + 1),
			FText::AsNumber(PendingClarification.Num()));
	}

	ClarificationBox->AddSlot()
	.AutoHeight()
	.HAlign(HAlign_Center)
	.Padding(FMargin(0.f, 0.f, 0.f, 8.f))
	[
		MakeQuestionRow(PendingClarification[HeadingIndex].QuestionText, Counter)
	];

	if (IsInSummaryState())
	{
		ClarificationBox->AddSlot()
		.AutoHeight()
		[
			MakeReviewCard()
		];
	}
	else
	{
		// "Let the agent decide" is NOT added here - it rides in the bar row beside Show-chat, in the
		// persistent tree, and shows itself when the current question allows it.
		ClarificationBox->AddSlot()
		.AutoHeight()
		[
			MakeOptionCards(PendingClarification[CurrentQuestionIndex])
		];
	}

	ClarificationBox->SetVisibility(EVisibility::Visible);
}

TSharedRef<SWidget> STheatreViewportAgentChat::MakeReviewCard()
{
	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);

	Rows->AddSlot()
	.AutoHeight()
	.Padding(FMargin(2.f, 0.f, 0.f, 1.f))
	[
		SNew(STextBlock)
		.Text(LOCTEXT("ReviewHeading", "Review your answers"))
		.Font(AgentChatStyle::Font("Theatre.Font.Label"))
		.ColorAndOpacity(AgentChatStyle::TextPrimary())
	];

	// Says outright that the rows below are editable. Hover feedback alone only helps someone who
	// already suspects it; this is what tells a first-time reader the step is not read-only.
	Rows->AddSlot()
	.AutoHeight()
	.Padding(FMargin(2.f, 0.f, 0.f, 10.f))
	[
		SNew(STextBlock)
		.Text(LOCTEXT("ReviewSubheading", "Select any answer to change it, or press Submit to send."))
		.Font(AgentChatStyle::Font("Theatre.Font.Small"))
		.ColorAndOpacity(AgentChatStyle::TextMuted())
		.AutoWrapText(true)
	];

	// Every question, answered or skipped - the point of the stage is that nothing is off screen when
	// the user commits. STACKED, not two columns: a 55/45 split left a canyon between a short question
	// and its answer, and broke down entirely once either ran long.
	for (int32 i = 0; i < PendingClarification.Num(); ++i)
	{
		const FClarificationQuestion& Q = PendingClarification[i];
		const FClarificationAnswer* AnswerPtr = ClarificationAnswers.Find(Q.Key);
		// Label, not value: the row says what was picked, in the words it was picked by. "Let the agent
		// decide" carries its own label, so it needs no case of its own here.
		const FString Answer = AnswerPtr ? AnswerPtr->Label : LOCTEXT("SkippedAnswer", "Skipped").ToString();

		if (i > 0)
		{
			Rows->AddSlot()
			.AutoHeight()
			.Padding(FMargin(0.f, 8.f))
			[
				SNew(SBox)
				.HeightOverride(1.f)
				[
					SNew(SImage).Image(&DividerBrush)
				]
			];
		}

		const int32 QuestionIndex = i;

		Rows->AddSlot()
		.AutoHeight()
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(2.f, 0.f, 0.f, 3.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Q.QuestionText))
				.Font(AgentChatStyle::Font("Theatre.Font.Body"))
				.ColorAndOpacity(AgentChatStyle::TextSecondary())
				.AutoWrapText(true)
			]

			// The ANSWER is the control, per row - which is what makes ANY earlier question reachable, not
			// just the last. As a flat button the whole row lights up under the cursor, so it reads as
			// something you can act on; a label parked at the card's far edge did not.
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SButton)
				.ButtonStyle(&ReviewRowButtonStyle)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Center)
				.IsFocusable(false)
				.ToolTipText(LOCTEXT("ChangeAnswerTip", "Change this answer"))
				.OnClicked_Lambda([this, QuestionIndex]() -> FReply
				{
					CurrentQuestionIndex = QuestionIndex;
					// Came from review to change ONE answer, so answering it goes back to review rather than
					// marching through every question after it.
					bReturnToReview = true;
					RefreshClarification();
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Answer))
						.Font(AgentChatStyle::Font("Theatre.Font.Label"))
						// A skipped question is dimmed rather than absent, so the gap reads as a choice.
						.ColorAndOpacity(AnswerPtr ? AgentChatStyle::TextPrimary() : AgentChatStyle::TextMuted())
						.AutoWrapText(true)
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(10.f, 0.f, 5.f, 0.f))
					[
						SNew(SImage)
						.Image(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Edit"))
						.DesiredSizeOverride(FVector2D(BarIconGlyph, BarIconGlyph))
						.ColorAndOpacity(AgentChatStyle::TextSecondary())
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ChangeAnswer", "Change"))
						.Font(AgentChatStyle::Font("Theatre.Font.Small"))
						.ColorAndOpacity(AgentChatStyle::TextSecondary())
					]
				]
			]
		];
	}

	return SNew(SBorder)
		.BorderImage(&ReviewCardBrush)
		.Padding(FMargin(12.f, 10.f))
		[
			Rows
		];
}

// ── Collapsed / expanded transcript ──────────────────────────────────────────

bool STheatreViewportAgentChat::IsTranscriptOpen() const
{
	return ChatBox.IsValid() && ChatBox->GetVisibility() != EVisibility::Collapsed;
}

float STheatreViewportAgentChat::GetCollapsedSize()
{
	// The pill's full height, NOT the badge's. A circle of this diameter and the open pill are the
	// same shape with the same ends - only the width differs - which is what a later open/close
	// animation needs in order to look like one thing growing rather than two things swapping.
	return PillHeight;
}

float STheatreViewportAgentChat::GetPillGrowAlpha() const
{
	return PillGrowCurve.GetLerp();
}

EVisibility STheatreViewportAgentChat::GetPillExpandedVisibility() const
{
	// Laid out from the FIRST frame of opening, and kept laid out until the close finishes - the fade
	// alone carries it in and out. Tying this to the grow curve instead looked identical but broke
	// focus: the curve still reads 0 on the frame the pill is clicked open, so the input was collapsed
	// at the moment it was asked to take keyboard focus, and Slate will not focus a collapsed widget.
	//
	// Laying it out early is safe because the card's width is driven from outside, so the contents'
	// own minimum width cannot push it around, and the card clips whatever does not fit yet.
	return (!bPillCollapsed || PillAnim.IsPlaying()) ? EVisibility::Visible : EVisibility::Collapsed;
}

EActiveTimerReturnType STheatreViewportAgentChat::TickPillAnimation(double, float)
{
	if (PillContentFade.IsValid())
	{
		PillContentFade->SetRenderOpacity(PillSettleCurve.GetLerp());
	}

	if (bFocusInputOnOpen && InputBox.IsValid() && FSlateApplication::IsInitialized()
		&& InputBox->GetVisibility().IsVisible())
	{
		bFocusInputOnOpen = false;
		FSlateApplication::Get().SetKeyboardFocus(InputBox, EFocusCause::SetDirectly);
	}

	if (PillAnim.IsPlaying())
	{
		return EActiveTimerReturnType::Continue;
	}

	// Give up on a focus request that never found a visible input, so it cannot fire into a later open.
	bFocusInputOnOpen = false;
	bPillAnimTimerRunning = false;
	return EActiveTimerReturnType::Stop;
}

EVisibility STheatreViewportAgentChat::GetPanelHostVisibility(const TSharedPtr<SWidget>& Panel) const
{
	// Mirrors the panel it holds, rather than just tracking the pill.
	//
	// A slot contributes nothing - padding included - only while its DIRECT child is collapsed. These
	// hosts sit between the vertical box and a panel whose own visibility is set imperatively, so a
	// host that stayed visible over an empty panel would still apply its slot's padding and leave a
	// gap above the pill with nothing in it.
	if (bPillCollapsed || !Panel.IsValid())
	{
		return EVisibility::Collapsed;
	}

	return Panel->GetVisibility() == EVisibility::Collapsed
		? EVisibility::Collapsed
		: EVisibility::Visible;
}

EVisibility STheatreViewportAgentChat::GetTranscriptHostVisibility() const
{
	return GetPanelHostVisibility(ChatBox);
}

EVisibility STheatreViewportAgentChat::GetClarificationHostVisibility() const
{
	return GetPanelHostVisibility(ClarificationBox);
}

FMargin STheatreViewportAgentChat::GetBadgeSlotPadding() const
{
	// While the pill grows, the badge is held in the MIDDLE of whatever width the card currently has,
	// so it appears to stay put as the ends travel away from it. The second stage then walks it over to
	// the leading edge. Measured off this widget's own allotted width, which is the width the overlay
	// wrapper is driving, so the two cannot disagree about where the middle is.
	const float ContentWidth = FMath::Max(0.f, GetTickSpaceGeometry().GetLocalSize().X - PillPaddingH * 2.f);
	const float CentredLeft  = FMath::Max(0.f, (ContentWidth - IconBadgeSize) * 0.5f);
	const float SettleAlpha  = PillSettleCurve.GetLerp();

	return FMargin(
		FMath::Lerp(CentredLeft, 2.f, SettleAlpha), 0.f,
		FMath::Lerp(0.f, 4.f, SettleAlpha), 0.f);
}

FText STheatreViewportAgentChat::GetPillToggleTooltip() const
{
	return bPillCollapsed
		? LOCTEXT("PillExpandTip", "Open the agent chat")
		: LOCTEXT("PillCollapseTip", "Close the agent chat");
}

FReply STheatreViewportAgentChat::HandlePillToggleClicked()
{
	bPillCollapsed = !bPillCollapsed;

	// Relative rather than from the start: interrupting a half-open pill reverses from where it is
	// instead of snapping to one end and replaying.
	PillAnim.PlayRelative(AsShared(), /*bForward*/ !bPillCollapsed);

	// Push once up front: the timer first fires on the next tick, which would otherwise leave one
	// frame of fully-opaque contents inside a pill that has not opened yet.
	if (PillContentFade.IsValid())
	{
		PillContentFade->SetRenderOpacity(PillSettleCurve.GetLerp());
	}

	if (!bPillAnimTimerRunning)
	{
		bPillAnimTimerRunning = true;
		RegisterActiveTimer(0.f,
			FWidgetActiveTimerDelegate::CreateSP(this, &STheatreViewportAgentChat::TickPillAnimation));
	}

	// Both directions reset the transcript, so opening always lands on the clean peek state rather
	// than restoring whatever was on screen before - including anything the agent put there while the
	// pill was shut. Any dismiss countdown over it is abandoned with it.
	bTranscriptPinned = false;
	bIsDismissing = false;
	if (DismissProgressBar.IsValid())
	{
		DismissProgressBar->SetVisibility(EVisibility::Collapsed);
	}
	if (ChatBox.IsValid())
	{
		ChatBox->SetVisibility(EVisibility::Collapsed);
	}

	if (bPillCollapsed)
	{
		// Hand the keyboard back. Holding focus in a hidden text box would leave the viewport's camera
		// and gizmo keys dead with nothing on screen to explain why.
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
		}
	}
	else
	{
		// Opened by hand means the user intends to type, so the input takes focus. This is the one place
		// overlay chrome deliberately takes keyboard focus from the viewport.
		//
		// Deferred to the animation tick rather than done here: the input's visibility is a bound
		// attribute, so on this frame it may still hold the value from the last update pass - and Slate
		// silently refuses focus to a widget that is collapsed at the moment it is asked.
		bFocusInputOnOpen = true;
	}

	return FReply::Handled();
}

FReply STheatreViewportAgentChat::HandleShowChatClicked()
{
	const bool bOpening = !IsTranscriptOpen();

	// Pinned follows the user's intent exactly: opening by hand pins, closing by hand unpins. Only a
	// pinned transcript survives the end of a turn.
	bTranscriptPinned = bOpening;

	if (bOpening)
	{
		// Cancel any countdown in flight - it would collapse the panel the user just asked for.
		bIsDismissing = false;
		if (DismissProgressBar.IsValid())
		{
			DismissProgressBar->SetVisibility(EVisibility::Collapsed);
		}
		const bool bHasContent = RebuildTranscript();
		ChatBox->SetVisibility(bHasContent ? EVisibility::Visible : EVisibility::Collapsed);
		MessageScroller->ScrollToEnd();
	}
	else
	{
		ChatBox->SetVisibility(EVisibility::Collapsed);
	}

	return FReply::Handled();
}

int32 STheatreViewportAgentChat::CountMessages() const
{
	const UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History)
	{
		return 0;
	}

	int32 Count = 0;
	for (const FTheatreAgentChatEntry& Entry : History->GetEntries())
	{
		// Activity lines are not messages - counting tool calls would inflate the badge well past what
		// the user would call a conversation.
		if (Entry.Role != ETheatreAgentChatRole::System)
		{
			++Count;
		}
	}
	return Count;
}

FText STheatreViewportAgentChat::GetMessageCountText() const
{
	return FText::AsNumber(CountMessages());
}

EVisibility STheatreViewportAgentChat::GetShowChatVisibility() const
{
	// Nothing above the pill survives the collapse - the circle is the whole widget while retracted.
	if (bPillCollapsed)
	{
		return EVisibility::Collapsed;
	}

	// Strictly a REVEAL control: it disappears once the transcript is up, where the panel's own Hide
	// button takes over. One bar that flips between "Show chat" and "Hide chat" read badly - it sat
	// under an open panel still competing for the same job.
	return (!IsTranscriptOpen() && CountMessages() > 0) ? EVisibility::Visible : EVisibility::Collapsed;
}

FText STheatreViewportAgentChat::GetPeekText() const
{
	const UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History)
	{
		return FText::GetEmpty();
	}

	const TArray<FTheatreAgentChatEntry>& Entries = History->GetEntries();
	for (int32 i = Entries.Num() - 1; i >= 0; --i)
	{
		if (Entries[i].Role != ETheatreAgentChatRole::Agent)
		{
			continue;
		}
		FString Line = StripJsonBlocks(Entries[i].Text).TrimStartAndEnd();
		if (Line.IsEmpty())
		{
			continue;
		}
		// One line only: cut at the first newline, then to length.
		int32 NewlineIdx;
		if (Line.FindChar(TEXT('\n'), NewlineIdx))
		{
			Line = Line.Left(NewlineIdx).TrimStartAndEnd();
		}
		if (Line.Len() > PeekMaxChars)
		{
			Line = Line.Left(PeekMaxChars - 3) + TEXT("...");
		}
		return FText::FromString(Line);
	}
	return FText::GetEmpty();
}

EVisibility STheatreViewportAgentChat::GetPeekVisibility() const
{
	if (bPillCollapsed)
	{
		return EVisibility::Collapsed;
	}

	// The peek exists to say what happened while the transcript is away, so it is mutually exclusive
	// with the transcript and needs something to report.
	//
	// It also stands down for a clarification: the floating layer above is already showing the question,
	// and the peek reads the last agent line - which IS that question, printed a second time.
	return (!IsTranscriptOpen() && PendingClarification.IsEmpty() && !GetPeekText().IsEmpty())
		? EVisibility::Visible
		: EVisibility::Collapsed;
}

FText STheatreViewportAgentChat::GetEarlierMessagesText() const
{
	return FText::Format(
		LOCTEXT("EarlierMessages", "Showing recent · {0} earlier messages"),
		FText::AsNumber(HiddenMessageCount));
}

EVisibility STheatreViewportAgentChat::GetEarlierMessagesVisibility() const
{
	return HiddenMessageCount > 0 ? EVisibility::Visible : EVisibility::Collapsed;
}

FReply STheatreViewportAgentChat::HandleShowEarlierClicked()
{
	// 0 means uncapped. Deliberately one-way for the session: someone who asked for the whole history
	// does not want it re-hidden the next time a reply lands.
	VisibleMessageCap = 0;
	RebuildTranscript();
	return FReply::Handled();
}

bool STheatreViewportAgentChat::RebuildTranscript()
{
	if (!MessageScroller.IsValid())
	{
		return false;
	}

	MessageScroller->ClearChildren();
	HiddenMessageCount = 0;

	const UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History)
	{
		return false;
	}

	// Only the most recent VisibleMessageCap entries are built. A long conversation would otherwise
	// build hundreds of widgets on every refresh, and the panel only shows ~300px of them anyway.
	const TArray<FTheatreAgentChatEntry>& AllEntries = History->GetEntries();
	int32 FirstIndex = 0;
	if (VisibleMessageCap > 0 && AllEntries.Num() > VisibleMessageCap)
	{
		FirstIndex = AllEntries.Num() - VisibleMessageCap;
		HiddenMessageCount = FirstIndex;
	}

	bool bHasContent = false;
	for (int32 Index = FirstIndex; Index < AllEntries.Num(); ++Index)
	{
		const FTheatreAgentChatEntry& Entry = AllEntries[Index];
		if (EntryDisplayText(Entry).IsEmpty())
		{
			continue;
		}

		MessageScroller->AddSlot()
		.Padding(FMargin(0.f, 3.f))
		[
			MakeMessageRow(Entry, Index)
		];
		bHasContent = true;
	}

	return bHasContent;
}

void STheatreViewportAgentChat::SyncDisplay()
{
	if (!MessageScroller.IsValid() || !ChatBox.IsValid() || !PillModeSwitcher.IsValid())
	{
		return;
	}

	// Ahead of the state branches, and unconditional: the clarification layer is not one of those
	// states, and submitting answers goes straight to the busy branch - which would leave the cards on
	// screen for the rest of the turn if this only ran on the idle path.
	RefreshClarification();

	// ── Busy mode ────────────────────────────────────────────────────────────
	// Only rebuild the scroller once when entering busy mode.
	// Skip it on every subsequent streaming event to prevent flicker.
	if (bIsAgentBusy)
	{
		if (CurrentPillMode != 1)
		{
			// Rebuilt ONCE on entering busy, not per streaming event - the rebuild is what used to make
			// the panel flicker while a reply streamed in. The consequence is that a reply lands in the
			// transcript when the turn ends rather than as it arrives; the pill's own status line is what
			// moves in the meantime.
			ChatBox->SetVisibility(RebuildTranscript() ? EVisibility::Visible : EVisibility::Collapsed);
			MessageScroller->ScrollToEnd();
			PillModeSwitcher->SetActiveWidgetIndex(1);
			CurrentPillMode = 1;
		}

		// Always update live streaming text for the pill (no scroller touch)
		if (const UTheatreAgentChatHistory* History = GetChatHistory())
		{
			const TArray<FTheatreAgentChatEntry>& Entries = History->GetEntries();
			for (int32 i = Entries.Num() - 1; i >= 0; --i)
			{
				if (Entries[i].Role != ETheatreAgentChatRole::Agent) { continue; }
				const FString Stripped = StripJsonBlocks(Entries[i].Text).TrimStartAndEnd();
				if (Stripped.IsEmpty()) { continue; }
				int32 NLIdx;
				FString OneLine = Stripped.FindChar(TEXT('\n'), NLIdx)
					? Stripped.Left(NLIdx).TrimStartAndEnd()
					: Stripped;
				if (OneLine.Len() > 45) { OneLine = OneLine.Left(42) + TEXT("..."); }
				CurrentBusyText = MoveTemp(OneLine);
				break;
			}
		}
		StartStatusAnimation();
		return;
	}

	// ── Idle mode ────────────────────────────────────────────────────────────
	PillModeSwitcher->SetActiveWidgetIndex(0);
	CurrentPillMode = 0;

	// Dismiss countdown is running — leave scroller and chat visibility untouched
	if (bIsDismissing)
	{
		return;
	}

	const bool bHasContent = RebuildTranscript();

	// A clarification collapses the transcript: the question and its cards are the only thing being
	// asked for, and the reference shows them over a clear viewport. It collapses a PINNED transcript
	// too - the pin survives the clarification and brings the transcript back once it is answered.
	//
	// An unanswered APPROVAL does the opposite and forces the transcript OPEN. Its buttons live in the
	// transcript, and the input is locked until they are pressed - collapsing it would leave the user
	// with no way to answer and no way to type, which is a deadlock rather than a tidy panel.
	const bool bYieldToClarification = !PendingClarification.IsEmpty();

	ChatBox->SetVisibility((bHasContent && (HasPendingApproval() || !bYieldToClarification))
		? EVisibility::Visible
		: EVisibility::Collapsed);
	MessageScroller->ScrollToEnd();
}

FReply STheatreViewportAgentChat::OnMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
	return FReply::Handled();
}

FReply STheatreViewportAgentChat::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	return FReply::Handled();
}

FReply STheatreViewportAgentChat::OnMouseMove(const FGeometry&, const FPointerEvent&)
{
	return FReply::Handled();
}

FReply STheatreViewportAgentChat::OnMouseWheel(const FGeometry&, const FPointerEvent&)
{
	// Consume wheel events so the viewport camera doesn't zoom when hovering over this widget.
	// SScrollBox handles its own wheel events before they reach here, so scrolling still works.
	return FReply::Handled();
}

FVector2D STheatreViewportAgentChat::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	FVector2D Size = SCompoundWidget::ComputeDesiredSize(LayoutScaleMultiplier);
	// Report full viewport width so the parent overlay gives us a full-width
	// allocation. The pill's visual width is controlled by slot padding, not
	// by our desired size — but we need the full allocation for that to work.
	if (GEditor)
	{
		if (FViewport* VP = GEditor->GetActiveViewport())
		{
			const FIntPoint S = VP->GetSizeXY();
			if (S.X > 0) Size.X = S.X;
		}
	}
	return Size;
}

FReply STheatreViewportAgentChat::SubmitClarificationAnswers()
{
	// Submit is where the exchange becomes final, so this is where it enters the transcript: each
	// question as the agent asked it, each answer as the user finally left it. Two forms are built - the
	// keyed one the host expects, and the readable pair the conversation shows.
	FString AnswerText;
	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		for (const FClarificationQuestion& Q : PendingClarification)
		{
			const FClarificationAnswer* Answer = ClarificationAnswers.Find(Q.Key);

			History->Append(ETheatreAgentChatRole::Agent, Q.QuestionText);
			// The transcript reads LABELS - it is the conversation, and it should say what the user saw
			// themselves choose. The wire below sends values.
			History->Append(ETheatreAgentChatRole::User,
				Answer ? Answer->Label : LOCTEXT("SkippedAnswer", "Skipped").ToString());

			if (Answer)
			{
				if (!AnswerText.IsEmpty()) { AnswerText += TEXT("\n"); }
				AnswerText += Q.Key + TEXT(": ")
					+ (Answer->bAgentChoice ? FString(AgentChoiceWireValue) : Answer->Value);
			}
		}
	}

	PendingClarification.Empty();
	ClarificationAnswers.Empty();
	CurrentQuestionIndex = 0;
	bReturnToReview = false;
	bIsDismissing = false;
	CurrentBusyText.Empty();
	CurrentPillMode = -1;  // force scroller rebuild on first SyncDisplay in busy mode

	bIsAgentBusy = true;
	SyncDisplay();
	DispatchPrompt(AnswerText);

	return FReply::Handled();
}

FReply STheatreViewportAgentChat::HandleSendClicked()
{
	if (!IsSendEnabled())
	{
		return FReply::Handled();
	}

	const FString Prompt = InputBox->GetText().ToString().TrimStartAndEnd();
	if (Prompt.IsEmpty())
	{
		return FReply::Handled();
	}

	InputBox->SetText(FText::GetEmpty());
	PendingClarification.Empty();
	ClarificationAnswers.Empty();
	CurrentQuestionIndex = 0;
	bReturnToReview = false;

	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		History->Append(ETheatreAgentChatRole::User, Prompt);
	}

	bIsDismissing = false;
	CurrentBusyText.Empty();
	CurrentPillMode = -1;  // force scroller rebuild on first SyncDisplay in busy mode
	bIsAgentBusy = true;
	SyncDisplay();
	DispatchPrompt(Prompt);

	return FReply::Handled();
}

bool STheatreViewportAgentChat::HasPendingInput() const
{
	return InputBox.IsValid() && !InputBox->GetText().ToString().TrimStartAndEnd().IsEmpty();
}

void STheatreViewportAgentChat::CancelAgentRequest()
{
	if (!bIsAgentBusy)
	{
		return;
	}

	// Serial first: CancelRequest may fire the completion delegate re-entrantly, and that delegate must see
	// itself as stale so it neither reports "Request failed" nor clears a newer request's busy flag.
	++RequestSerial;
	if (ActiveCancelled.IsValid())
	{
		*ActiveCancelled = true;
		ActiveCancelled.Reset();
	}
	if (ActiveRequest.IsValid())
	{
		ActiveRequest->CancelRequest();
		ActiveRequest.Reset();
	}
	// Stopping ends the turn (see STheatreAgentChat::HandleStopClicked).
	if (ActiveTurn.IsValid())
	{
		ActiveTurn->End();
		ActiveTurn.Reset();
	}
	bIsAgentBusy = false;
	bHeartbeatSeen = false;
	CurrentBusyText.Empty();

	// The history write broadcasts OnChanged -> SyncDisplay, which puts the pill back to idle.
	WriteToHistory(ETheatreAgentChatRole::System, TEXT("Request stopped."));
	SyncDisplay();
	if (!HasPendingApproval())
	{
		StartDismissTimer();
	}
}

FString STheatreViewportAgentChat::GetBusyDisplayText() const
{
	if (!CurrentBusyText.IsEmpty())
	{
		return CurrentBusyText;
	}
	// Claims liveness only once the host has heartbeated; otherwise the plain indicator.
	if (bHeartbeatSeen)
	{
		return FString::Printf(TEXT("Still working (%ds)"),
			FMath::FloorToInt(FPlatformTime::Seconds() - BusyStartSeconds));
	}
	return TEXT("Thinking...");
}

FText STheatreViewportAgentChat::GetActionLabel() const
{
	// While a request is in flight the one action button becomes Stop: with no total timeout by default it
	// is the only way to end a runaway request.
	if (bIsAgentBusy)
	{
		return LOCTEXT("StopLabel", "Stop");
	}
	// An open clarification owns the button outright - there is nothing to send while the input is
	// locked, so Next / Skip / Submit is the only thing a click can mean.
	return PendingClarification.IsEmpty() ? LOCTEXT("SendLabel", "Send") : GetNavButtonLabel();
}

bool STheatreViewportAgentChat::IsActionEnabled() const
{
	if (bIsAgentBusy)
	{
		return true;	// Stop
	}
	if (!PendingClarification.IsEmpty())
	{
		// The clarification's own rule: a required question must be answered before Next, an optional
		// one may be skipped, and review is always submittable.
		return IsNavButtonEnabled();
	}
	return HasPendingInput();
}

FReply STheatreViewportAgentChat::HandleActionClicked()
{
	if (bIsAgentBusy)
	{
		CancelAgentRequest();
		return FReply::Handled();
	}
	if (!PendingClarification.IsEmpty())
	{
		return HandleNavButtonClicked();
	}
	return HandleSendClicked();
}

bool STheatreViewportAgentChat::IsSendEnabled() const
{
	// A pending clarification blocks sending outright: the agent is waiting on an answer to a specific
	// question, and a free-text prompt sent past it would abandon that question without saying so. The
	// input is read-only while one is open (see IsInputReadOnly), so this is the second half of the
	// same rule rather than a redundant guard.
	return !bIsAgentBusy && PendingClarification.IsEmpty() && !HasPendingApproval()
		&& InputBox.IsValid() && !InputBox->GetText().IsEmpty();
}

bool STheatreViewportAgentChat::HasPendingApproval() const
{
	const UTheatreAgentChatHistory* History = GetChatHistory();
	return History && History->FindPendingApproval() != nullptr;
}

bool STheatreViewportAgentChat::IsInputReadOnly() const
{
	// An unanswered approval locks the input for the same reason a clarification does: the agent is
	// stopped, waiting on a yes or a no, and a free-text prompt sent past it would abandon the question
	// without ever saying so. Approve or Deny is the way out.
	return !PendingClarification.IsEmpty() || HasPendingApproval();
}

FText STheatreViewportAgentChat::GetInputHintText() const
{
	// The input doubles as the instruction while it is locked: it is the widest, most-read strip on
	// screen, so it is where someone looks to find out what is being asked of them.
	if (PendingClarification.IsEmpty())
	{
		return HasPendingApproval()
			? LOCTEXT("ApprovalHint", "Approve or deny the request above")
			: LOCTEXT("InputHint", "Ask the agent...");
	}

	// Each hint names the button it is talking about, in full, so the two cannot disagree the way they
	// did when the button became "Done" and this still said "Next".
	switch (GetClarificationStage())
	{
	case EClarificationStage::Review:
		return LOCTEXT("ReviewHint", "Review your answers, then press Submit");
	case EClarificationStage::EditingFromReview:
		return LOCTEXT("EditHint", "Select a different option, then press Done");
	case EClarificationStage::AnsweringOptional:
		return LOCTEXT("SkipHint", "Select an option, or press Skip");
	case EClarificationStage::Answering:
		return LOCTEXT("PickHint", "Select an option, then press Next");
	}
	return LOCTEXT("PickHint", "Select an option, then press Next");
}

void STheatreViewportAgentChat::DispatchPrompt(const FString& Prompt, const TSharedPtr<FJsonObject>& Structured)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();

	// Separate settings: a long-but-alive run (host heartbeating) must not hit a total cap, while a silent
	// host is still cut off by the idle one.
	const UTheatreAgentSettings* Settings = GetDefault<UTheatreAgentSettings>();
	Request->SetTimeout(Settings->GetEffectiveTotalTimeOut());	// 0 = no total timer
	Request->SetActivityTimeout(Settings->GetEffectiveIdleTimeOut());
	Request->SetURL(Settings->ChatBackendUrl);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/x-ndjson"));

	FString ConversationId;
	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		ConversationId = History->GetConversationId();
	}

	// The body is built as an object rather than written field by field so a caller can attach STRUCTURED
	// fields beside the prompt. That is the whole reply channel: an approval verdict travels as
	// `approval: {id, approved}` on the same POST, with the prompt carrying a readable form of the same
	// thing. A host that knows nothing of the field still reads a sensible sentence; one that does can
	// correlate the answer to the request it asked. When a dedicated endpoint exists, only this changes.
	const TSharedRef<FJsonObject> BodyObj = MakeShared<FJsonObject>();
	BodyObj->SetStringField(TEXT("prompt"), Prompt);
	if (!ConversationId.IsEmpty())
	{
		BodyObj->SetStringField(TEXT("conversation_id"), ConversationId);
	}
	if (Structured.IsValid())
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Structured->Values)
		{
			BodyObj->SetField(Pair.Key, Pair.Value);
		}
	}

	FString Body;
	{
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Body);
		FJsonSerializer::Serialize(BodyObj, Writer);
	}
	Request->SetContentAsString(Body);

	TSharedPtr<FVPStreamState, ESPMode::ThreadSafe> State = MakeShared<FVPStreamState, ESPMode::ThreadSafe>();

	// Opens the agent turn that blocks GenAnim bakes. Send and clarification submit only dispatch when not busy; an
	// approval reply (HandleApprovalClicked) does not check, and replaces ActiveRequest without cancelling it. Either
	// way the previous handle is closed here so the widget only ever owns one, and that request's own completion
	// still ends its turn (idempotent) - the NEW turn is what holds the lock from now on.
	if (ActiveTurn.IsValid())
	{
		ActiveTurn->End();
	}
	const TSharedRef<FTheatreAgentTurn, ESPMode::ThreadSafe> Turn = FTheatreAgentTurn::Begin(ViewportChatTurnSource());
	ActiveTurn = Turn;
	State->Turn = Turn;

	TWeakPtr<STheatreViewportAgentChat> WeakSelf = StaticCastSharedRef<STheatreViewportAgentChat>(AsShared());
	const uint32 Serial = ++RequestSerial;
	bHeartbeatSeen = false;
	BusyStartSeconds = FPlatformTime::Seconds();
	ActiveRequest = Request;
	TSharedPtr<bool, ESPMode::ThreadSafe> Cancelled = MakeShared<bool, ESPMode::ThreadSafe>(false);
	ActiveCancelled = Cancelled;

	Request->OnRequestProgress64().BindLambda(
		[WeakSelf, State, Serial, Cancelled](FHttpRequestPtr Req, uint64, uint64)
		{
			if (*Cancelled)
			{
				return;
			}
			TSharedPtr<STheatreViewportAgentChat> Live = WeakSelf.Pin();
			if (Live.IsValid() && Live->RequestSerial != Serial)
			{
				return;	// abandoned by Stop
			}
			VPDrainAvailable(Req->GetResponse(), *State);
			if (Live.IsValid() && State->bSawHeartbeat)
			{
				State->bSawHeartbeat = false;
				Live->bHeartbeatSeen = true;
			}
		});

	Request->OnProcessRequestComplete().BindLambda(
		[WeakSelf, State, Serial, Cancelled, Turn](FHttpRequestPtr, FHttpResponsePtr Response, bool bSuccess)
		{
			// Every completion - success, HTTP error, connection failure, idle/total timeout, cancel - ends this
			// request's turn, before any early-out below. Idempotent with the `final`/Stop/destructor ends.
			Turn->End();

			if (*Cancelled)
			{
				return;	// stopped, or the panel closed; nothing may reach history
			}
			if (TSharedPtr<STheatreViewportAgentChat> Stale = WeakSelf.Pin())
			{
				if (Stale->RequestSerial != Serial)
				{
					return;	// the user stopped this request; CancelAgentRequest already reported it
				}
			}
			VPDrainAvailable(Response, *State);
			const FString Tail = State->PartialLine.TrimStartAndEnd();
			if (!Tail.IsEmpty())
			{
				TSharedPtr<FJsonObject> Event;
				TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Tail);
				if (FJsonSerializer::Deserialize(Reader, Event) && Event.IsValid())
				{
					VPHandleEvent(Event);

					FString EventType, EventStatus;
					Event->TryGetStringField(TEXT("type"), EventType);
					if (EventType == TEXT("final"))
					{
						Event->TryGetStringField(TEXT("status"), EventStatus);
						if (EventStatus == TEXT("clarification_needed"))
						{
							const TSharedPtr<FJsonObject>* ClarObj;
							if (Event->TryGetObjectField(TEXT("clarification"), ClarObj))
							{
								State->PendingClarification = *ClarObj;
							}
						}
					}
				}
			}

			if (TSharedPtr<STheatreViewportAgentChat> Live = WeakSelf.Pin())
			{
				Live->bIsAgentBusy = false;
				Live->bHeartbeatSeen = false;
				Live->ActiveRequest.Reset();
				Live->ActiveTurn.Reset();

				if (State->PendingClarification.IsValid())
				{
					Live->ClarificationAnswers.Empty();
					Live->CurrentQuestionIndex = 0;
					Live->bReturnToReview = false;
					ParseClarification(State->PendingClarification, Live->PendingClarification);
				}

				Live->SyncDisplay();

				// An unanswered approval keeps the panel up for the same reason a clarification does: the
				// turn is not finished, it is stopped on the user, and the controls it is stopped on are
				// in the transcript the countdown would put away.
				if (!State->PendingClarification.IsValid() && !Live->HasPendingApproval())
				{
					Live->StartDismissTimer();
				}
			}

			if (!bSuccess || !Response.IsValid())
			{
				WriteToHistory(ETheatreAgentChatRole::System,
					TEXT("Request failed: no response from agent service."));
				return;
			}

			const int32 Code = Response->GetResponseCode();
			if (Code < 200 || Code >= 300)
			{
				WriteToHistory(ETheatreAgentChatRole::System,
					FString::Printf(TEXT("Agent service returned HTTP %d"), Code));
			}
		});

	Request->ProcessRequest();
}

// ── Clarification navigation ──────────────────────────────────────────────────

EClarificationStage STheatreViewportAgentChat::GetClarificationStage() const
{
	// Order is the precedence the consumers used to apply separately: being in review outranks
	// everything, editing one answer outranks the question's own optionality, and optional-without-an-
	// answer outranks the ordinary case.
	if (IsInSummaryState())
	{
		return EClarificationStage::Review;
	}
	if (bReturnToReview)
	{
		return EClarificationStage::EditingFromReview;
	}
	if (IsCurrentQuestionOptional() && !CurrentQuestionHasAnswer())
	{
		return EClarificationStage::AnsweringOptional;
	}
	return EClarificationStage::Answering;
}

bool STheatreViewportAgentChat::IsInSummaryState() const
{
	return !PendingClarification.IsEmpty() && CurrentQuestionIndex >= PendingClarification.Num();
}

bool STheatreViewportAgentChat::IsCurrentQuestionOptional() const
{
	if (CurrentQuestionIndex >= PendingClarification.Num()) { return false; }
	return PendingClarification[CurrentQuestionIndex].bOptional;
}

bool STheatreViewportAgentChat::CurrentQuestionHasAnswer() const
{
	if (CurrentQuestionIndex >= PendingClarification.Num()) { return false; }
	return ClarificationAnswers.Contains(PendingClarification[CurrentQuestionIndex].Key);
}

bool STheatreViewportAgentChat::IsNavButtonEnabled() const
{
	switch (GetClarificationStage())
	{
	// Review is always submittable, an optional question is always skippable, and returning to review
	// is always allowed - the answer being edited was already given.
	case EClarificationStage::Review:
	case EClarificationStage::EditingFromReview:
	case EClarificationStage::AnsweringOptional:
		return true;
	case EClarificationStage::Answering:
		return CurrentQuestionHasAnswer();
	}
	return false;
}

FText STheatreViewportAgentChat::GetNavButtonLabel() const
{
	// No default case: adding a stage should surface here rather than silently fall through to "Next".
	switch (GetClarificationStage())
	{
	case EClarificationStage::Review:            return LOCTEXT("SubmitLabel", "Submit");
	case EClarificationStage::EditingFromReview: return LOCTEXT("DoneLabel", "Done");
	case EClarificationStage::AnsweringOptional: return LOCTEXT("SkipLabel", "Skip");
	case EClarificationStage::Answering:         return LOCTEXT("NextLabel", "Next");
	}
	return LOCTEXT("NextLabel", "Next");
}

FReply STheatreViewportAgentChat::HandleNavButtonClicked()
{
	if (IsInSummaryState())
	{
		return SubmitClarificationAnswers();
	}

	// Nothing is written to the transcript here. Answers can be revisited from the review card, so a
	// question may be advanced past more than once - recording on advance would print the exchange twice
	// and leave the FIRST answer in the log even after it was changed. The whole exchange is written at
	// submit instead, when the answers are final.

	if (bReturnToReview)
	{
		// Straight back to review: index past the end IS the summary state.
		bReturnToReview = false;
		CurrentQuestionIndex = PendingClarification.Num();
		SyncDisplay();
		return FReply::Handled();
	}

	++CurrentQuestionIndex;
	SyncDisplay();
	return FReply::Handled();
}

// ── Status animation ──────────────────────────────────────────────────────────

void STheatreViewportAgentChat::StartStatusAnimation()
{
	if (!bStatusAnimRunning)
	{
		bStatusAnimRunning = true;
		StatusTextIndex = 0;
		RegisterActiveTimer(0.25f,
			FWidgetActiveTimerDelegate::CreateSP(this, &STheatreViewportAgentChat::TickStatusAnimation));
	}
	// Immediately reflect the latest text (called on every streaming event)
	if (StatusTextWidget.IsValid())
	{
		static const TCHAR Spinners[] = { TEXT('|'), TEXT('/'), TEXT('-'), TEXT('\\') };
		TCHAR SpinStr[2] = { Spinners[StatusTextIndex % 4], TEXT('\0') };
		const FString Display = GetBusyDisplayText();
		StatusTextWidget->SetText(FText::FromString(FString(SpinStr) + TEXT("  ") + Display));
	}
}

EActiveTimerReturnType STheatreViewportAgentChat::TickStatusAnimation(double, float)
{
	if (!bIsAgentBusy)
	{
		bStatusAnimRunning = false;
		return EActiveTimerReturnType::Stop;
	}

	static const TCHAR Spinners[] = { TEXT('|'), TEXT('/'), TEXT('-'), TEXT('\\') };
	const TCHAR Spinner = Spinners[StatusTextIndex % 4];
	++StatusTextIndex;

	if (StatusTextWidget.IsValid())
	{
		TCHAR SpinStr[2] = { Spinner, TEXT('\0') };
		const FString Display = GetBusyDisplayText();
		StatusTextWidget->SetText(FText::FromString(FString(SpinStr) + TEXT("  ") + Display));
	}
	return EActiveTimerReturnType::Continue;
}

// ── Dismiss timer ─────────────────────────────────────────────────────────────

void STheatreViewportAgentChat::StartDismissTimer()
{
	// A pinned transcript is never taken away: the user opened it by hand, so it stays until they close
	// it. It still gets rebuilt, just without a countdown over it.
	if (bTranscriptPinned)
	{
		if (RebuildTranscript())
		{
			ChatBox->SetVisibility(EVisibility::Visible);
			MessageScroller->ScrollToEnd();
		}
		return;
	}

	// The countdown runs over the WHOLE transcript, not over a lone last reply: the panel is a
	// conversation now, so shrinking it to one line at the end of every turn would throw away the
	// context the user is reading. Nothing to count down over if there is nothing to show.
	if (!RebuildTranscript())
	{
		if (ChatBox.IsValid()) { ChatBox->SetVisibility(EVisibility::Collapsed); }
		return;
	}

	MessageScroller->ScrollToEnd();

	DismissProgress = 1.f;
	bIsDismissing = true;
	DismissProgressBar->SetVisibility(EVisibility::Visible);
	ChatBox->SetVisibility(EVisibility::Visible);

	if (!bDismissTimerRunning)
	{
		bDismissTimerRunning = true;
		RegisterActiveTimer(0.016f,
			FWidgetActiveTimerDelegate::CreateSP(this, &STheatreViewportAgentChat::TickDismissTimer));
	}
}

EActiveTimerReturnType STheatreViewportAgentChat::TickDismissTimer(double, float InDeltaTime)
{
	if (!bIsDismissing)
	{
		bDismissTimerRunning = false;
		return EActiveTimerReturnType::Stop;
	}

	DismissProgress -= InDeltaTime / 5.f;

	if (DismissProgress <= 0.f)
	{
		DismissProgress = 0.f;
		bIsDismissing = false;
		bDismissTimerRunning = false;
		if (DismissProgressBar.IsValid())
		{
			DismissProgressBar->SetVisibility(EVisibility::Collapsed);
		}
		// Pinned means the user opened this by hand while the countdown was running; leave it up.
		if (ChatBox.IsValid() && !bTranscriptPinned)
		{
			ChatBox->SetVisibility(EVisibility::Collapsed);
		}
		return EActiveTimerReturnType::Stop;
	}

	return EActiveTimerReturnType::Continue;
}

#undef LOCTEXT_NAMESPACE