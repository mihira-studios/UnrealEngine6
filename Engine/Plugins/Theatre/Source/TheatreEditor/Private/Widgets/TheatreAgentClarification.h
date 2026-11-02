// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

/**
 * A `final` event's `clarification` payload, as the chat panels read it, and the reply they send back.
 *
 * Shared by the viewport chat (STheatreViewportAgentChat) and the choreoGRAPH chat window (STheatreBlockingChatLine).
 * Moved out of STheatreViewportAgentChat.h/.cpp unchanged, so the two parse the host's questions one way and answer
 * them in one wire format. Inline (header-only) for the unity build, like TheatreAgentChatShared.h.
 */

/**
 * One selectable answer to a clarification question.
 *
 * The host may send an option either as a bare string or as an object carrying the fields below; a
 * bare string becomes Label and Value alike. Everything past Label is optional, so an option the host
 * sends today renders exactly as it always has.
 */
struct FClarificationOption
{
	/** What is sent back to the host. Falls back to the label when the option arrives as a string. */
	FString Value;
	/** What the card shows. */
	FString Label;
	/** A second, muted line under the label. Empty leaves the card in its one-line form. */
	FString Description;
	/** The agent's suggestion. See ApplyRecommendedFallback for what happens when nothing is flagged. */
	bool bRecommended = false;
};

struct FClarificationQuestion
{
	FString Key;
	FString QuestionText;
	TArray<FClarificationOption> Options;
	bool bOptional = false;
	/** The user may decline to choose and hand the decision back to the agent. */
	bool bAllowAgentChoice = false;
};

/**
 * A settled answer to one question.
 *
 * Value goes to the host, Label goes on screen - they diverge the moment the host sends options as
 * objects. Both are kept here rather than looked up again from the question, so the review card and the
 * transcript cannot disagree with what was actually picked.
 */
struct FClarificationAnswer
{
	FString Value;
	FString Label;
	/** The user chose to let the agent decide; Value carries no option of its own. */
	bool bAgentChoice = false;
};

namespace TheatreAgentClarification
{
	/**
	 * What "let the agent decide" looks like on the wire.
	 *
	 * Answers still go back as a prose prompt (see STheatreViewportAgentChat::DispatchPrompt), so this has to be a
	 * phrase rather than a flag. Named once so the structured reply channel that eventually replaces it has one thing
	 * to change. The agent host matches it verbatim (mihira_agents server/app.py AGENT_CHOICE_WIRE).
	 */
	inline const TCHAR* const AgentChoiceWireValue = TEXT("(no preference - let the agent decide)");

	/**
	 * Read one option, in either shape the host may send it.
	 *
	 * A bare string is the shape the host sends TODAY, and stays valid: it becomes the label and the
	 * value, with no description and no flag - which renders exactly as it always has. The
	 * object shape carries the rest. Unknown fields are ignored rather than rejected, so a host that
	 * runs ahead of this parse cannot break the panel.
	 */
	inline FClarificationOption ParseOption(const TSharedPtr<FJsonValue>& OptVal)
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
	inline void ApplyRecommendedFallback(FClarificationQuestion& Question)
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

	/** The whole `clarification` payload -> the questions the panel walks the user through. */
	inline void ParseClarification(const TSharedPtr<FJsonObject>& ClarObj, TArray<FClarificationQuestion>& OutQuestions)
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

	/**
	 * Append one answered question to the reply prompt: `key: value`, one line per answered question, a skipped one
	 * simply absent. The host (server/app.py parse_answers / expand_answers) rebuilds the questions from this.
	 */
	inline void AppendAnswerLine(FString& InOutWire, const FString& Key, const FClarificationAnswer& Answer)
	{
		if (!InOutWire.IsEmpty()) { InOutWire += TEXT("\n"); }
		InOutWire += Key + TEXT(": ") + (Answer.bAgentChoice ? FString(AgentChoiceWireValue) : Answer.Value);
	}
}
