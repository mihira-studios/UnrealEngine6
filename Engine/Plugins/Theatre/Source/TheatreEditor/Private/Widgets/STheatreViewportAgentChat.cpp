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
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/STheatreIconButton.h"
#include "SlateOptMacros.h"
#include "TheatreAgentChatShared.h"

using namespace TheatreAgentChatShared;

#define LOCTEXT_NAMESPACE "STheatreViewportAgentChat"

namespace
{
	void WriteToHistory(ETheatreAgentChatRole Role, const FString& Text)
	{
		if (UTheatreAgentChatHistory* History = GetChatHistory())
		{
			History->Append(Role, Text);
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

		if (Type == TEXT("assistant_text"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			if (!Text.IsEmpty())
			{
				WriteToHistory(ETheatreAgentChatRole::Agent, Text);
			}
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
		else if (Type == TEXT("ask_user"))
		{
			FString Question;
			Event->TryGetStringField(TEXT("question"), Question);
			WriteToHistory(ETheatreAgentChatRole::Agent, Question);
		}
		else if (Type == TEXT("final"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			if (!Text.IsEmpty())
			{
				WriteToHistory(ETheatreAgentChatRole::Agent, Text);
			}
		}
		else if (Type == TEXT("error"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			WriteToHistory(ETheatreAgentChatRole::System, Text);
		}
	}

	struct FVPStreamState
	{
		int32 ConsumedChars = 0;
		FString PartialLine;
		TSharedPtr<FJsonObject> PendingClarification;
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
	// Chat panel — rounded top, flat bottom, docked above pill
	ChatBgBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	ChatBgBrush.OutlineSettings = FSlateBrushOutlineSettings(FVector4(16.f, 16.f, 0.f, 0.f));
	ChatBgBrush.TintColor = FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f, 0.45f));

	// Pill — fully rounded
	PillBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	PillBrush.OutlineSettings = FSlateBrushOutlineSettings(24.f);
	PillBrush.TintColor = FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f, 0.45f));

	// Input field background
	InputBgBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	InputBgBrush.OutlineSettings = FSlateBrushOutlineSettings(16.f);
	InputBgBrush.TintColor = FSlateColor(FLinearColor(0.6f, 0.6f, 0.6f, 0.55f));

	// Dismiss progress bar — filled portion
	ProgressFilledBrush.DrawAs = ESlateBrushDrawType::RoundedBox;
	ProgressFilledBrush.OutlineSettings = FSlateBrushOutlineSettings(1.5f);
	ProgressFilledBrush.TintColor = FSlateColor(FLinearColor(0.12f, 0.12f, 0.12f, 0.6f));

	// Option buttons — unselected
	{
		FSlateBrush N, H, P;
		N.DrawAs = H.DrawAs = P.DrawAs = ESlateBrushDrawType::RoundedBox;
		N.OutlineSettings = H.OutlineSettings = P.OutlineSettings = FSlateBrushOutlineSettings(8.f);
		N.TintColor = FSlateColor(FLinearColor(0.5f, 0.5f, 0.5f, 0.15f));
		H.TintColor = FSlateColor(FLinearColor(0.28f, 0.28f, 0.28f, 0.85f));
		P.TintColor = FSlateColor(FLinearColor(0.15f, 0.15f, 0.15f, 0.95f));
		OptionButtonStyle
			.SetNormal(N).SetHovered(H).SetPressed(P)
			.SetNormalPadding(FMargin(10.f, 6.f)).SetPressedPadding(FMargin(10.f, 6.f));
	}

	// Option buttons — selected
	{
		FSlateBrush N, H, P;
		N.DrawAs = H.DrawAs = P.DrawAs = ESlateBrushDrawType::RoundedBox;
		N.OutlineSettings = H.OutlineSettings = P.OutlineSettings = FSlateBrushOutlineSettings(8.f);
		N.TintColor = FSlateColor(FLinearColor(0.22f, 0.22f, 0.22f, 0.92f));
		H.TintColor = FSlateColor(FLinearColor(0.32f, 0.32f, 0.32f, 0.95f));
		P.TintColor = FSlateColor(FLinearColor(0.12f, 0.12f, 0.12f, 1.f));
		OptionButtonSelectedStyle
			.SetNormal(N).SetHovered(H).SetPressed(P)
			.SetNormalPadding(FMargin(10.f, 6.f)).SetPressedPadding(FMargin(10.f, 6.f));
	}

	// Nav button (Next / Skip / Submit) — filled pill style
	{
		FSlateBrush N, H, P;
		N.DrawAs = H.DrawAs = P.DrawAs = ESlateBrushDrawType::RoundedBox;
		N.OutlineSettings = H.OutlineSettings = P.OutlineSettings = FSlateBrushOutlineSettings(10.f);
		N.TintColor = FSlateColor(FLinearColor(0.28f, 0.28f, 0.28f, 0.85f));
		H.TintColor = FSlateColor(FLinearColor(0.38f, 0.38f, 0.38f, 0.9f));
		P.TintColor = FSlateColor(FLinearColor(0.15f, 0.15f, 0.15f, 0.95f));
		NavButtonStyle
			.SetNormal(N).SetHovered(H).SetPressed(P)
			.SetNormalPadding(FMargin(16.f, 6.f)).SetPressedPadding(FMargin(16.f, 7.f));
	}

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
			SAssignNew(ChatBox, SBorder)
			.BorderImage(&ChatBgBrush)
			.Padding(FMargin(12.f, 10.f))
			.Visibility(EVisibility::Collapsed)
			[
				SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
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

		// ── Pill ─────────────────────────────────────────────────────────
		// Margin = (1 - 0.64) / 2 * viewport_width  →  pill fills 64% of viewport.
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
						return FMargin(S.X * 0.13f, 0.f);
				}
			}
			return FMargin(32.f, 0.f);
		}))
		[
			SAssignNew(PillBorder, SBorder)
			.BorderImage(&PillBrush)
			.Padding(FMargin(8.f, 6.f))
			[
				SNew(SBox)
				.HeightOverride(40.f)
				[
					SNew(SHorizontalBox)

					// Left area — switches between input / spinner / options
					+SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SAssignNew(PillModeSwitcher, SWidgetSwitcher)
						.WidgetIndex(0)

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
										.HintText(LOCTEXT("InputHint", "Ask the agent..."))
										.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
										.ColorAndOpacity(FSlateColor(FLinearColor(0.1f, 0.1f, 0.1f, 0.75f)))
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
								.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
								.ColorAndOpacity(FSlateColor(FLinearColor(0.1f, 0.1f, 0.1f, 0.65f)))
							]
						]

						// Slot 2 — options/summary: rebuilt dynamically in SyncDisplay
						+SWidgetSwitcher::Slot()
						[
							SNew(SOverlay)
							+SOverlay::Slot()
							[
								SAssignNew(PillOptionsBar, SHorizontalBox)
								.Visibility(TAttribute<EVisibility>::CreateLambda([this]() -> EVisibility
								{
									return (CurrentPillMode == 2 && !IsInSummaryState())
										? EVisibility::Visible : EVisibility::Collapsed;
								}))
							]
							+SOverlay::Slot()
							[
								SAssignNew(PillSummaryBar, SHorizontalBox)
								.Visibility(TAttribute<EVisibility>::CreateLambda([this]() -> EVisibility
								{
									return IsInSummaryState()
										? EVisibility::Visible : EVisibility::Collapsed;
								}))
							]
						]
					]

					// Send button — hidden while Next/Submit nav is showing (mode 2)
					+SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.Visibility(TAttribute<EVisibility>::CreateLambda([this]() -> EVisibility
						{
							return (CurrentPillMode == 2) ? EVisibility::Collapsed : EVisibility::Visible;
						}))
						[
							SNew(STheatreIconButton)
							.Width(80.f)
							.Height(40.f)
							.Label(LOCTEXT("SendLabel", "Send"))
							.bFlat(false)
							.DefaultBtnColor(FLinearColor(0.28f, 0.28f, 0.28f, 0.85f))
							.IsEnabled(this, &STheatreViewportAgentChat::IsSendEnabled)
							.OnClicked_Lambda([this]() -> FReply { return HandleSendClicked(); })
						]
					]
				]
			]
		]
	];

	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		HistoryChangedHandle = History->OnChanged.AddSP(this, &STheatreViewportAgentChat::SyncDisplay);
		SyncDisplay();
	}
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

STheatreViewportAgentChat::~STheatreViewportAgentChat()
{
	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		History->OnChanged.Remove(HistoryChangedHandle);
	}
}

void STheatreViewportAgentChat::SyncDisplay()
{
	if (!MessageScroller.IsValid() || !ChatBox.IsValid() || !PillModeSwitcher.IsValid())
	{
		return;
	}

	// ── Busy mode ────────────────────────────────────────────────────────────
	// Only rebuild the scroller once when entering busy mode.
	// Skip it on every subsequent streaming event to prevent flicker.
	if (bIsAgentBusy)
	{
		if (CurrentPillMode != 1)
		{
			// First entry into busy — show user prompts in chat
			MessageScroller->ClearChildren();
			bool bHasContent = false;
			if (const UTheatreAgentChatHistory* History = GetChatHistory())
			{
				for (const FTheatreAgentChatEntry& Entry : History->GetEntries())
				{
					if (Entry.Role != ETheatreAgentChatRole::User) { continue; }
					MessageScroller->AddSlot()
					.Padding(FMargin(0.f, 2.f))
					[
						SNew(STextBlock)
						.Text(FText::FromString(TEXT("You: ") + Entry.Text))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.05f, 0.05f, 0.05f, 0.9f)))
						.AutoWrapText(true)
					];
					bHasContent = true;
				}
			}
			ChatBox->SetVisibility(bHasContent ? EVisibility::Visible : EVisibility::Collapsed);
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

	// ── Clarification (question or summary) ──────────────────────────────────
	if (!PendingClarification.IsEmpty())
	{
		// ── Chat box: answered Q→A history + current question text ────────
		MessageScroller->ClearChildren();

		for (int32 i = 0; i < CurrentQuestionIndex && i < PendingClarification.Num(); ++i)
		{
			const FClarificationQuestion& PQ = PendingClarification[i];
			const FString* AnswerPtr = ClarificationAnswers.Find(PQ.Key);
			const FString Answer = AnswerPtr ? *AnswerPtr : TEXT("(skipped)");

			MessageScroller->AddSlot()
			.Padding(FMargin(0.f, 4.f, 0.f, 1.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(PQ.QuestionText))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.05f, 0.05f, 0.05f, 0.65f)))
				.AutoWrapText(true)
			];
			MessageScroller->AddSlot()
			.Padding(FMargin(8.f, 0.f, 0.f, 4.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("→ ") + Answer))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.02f, 0.08f, 0.18f, 0.8f)))
				.AutoWrapText(true)
			];
		}

		if (!IsInSummaryState())
		{
			const FClarificationQuestion& CQ = PendingClarification[CurrentQuestionIndex];
			MessageScroller->AddSlot()
			.Padding(FMargin(0.f, CurrentQuestionIndex > 0 ? 8.f : 0.f, 0.f, 4.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(CQ.QuestionText))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.05f, 0.05f, 0.05f, 0.9f)))
				.AutoWrapText(true)
			];
		}

		// ── Pill: options scroll bar (questions) or summary bar (review) ─────
		PillOptionsBar->ClearChildren();
		PillSummaryBar->ClearChildren();

		if (!IsInSummaryState())
		{
			// Options + Next/Skip inside the scrollable bar
			const FClarificationQuestion& CQ = PendingClarification[CurrentQuestionIndex];
			const FString QuestionKey = CQ.Key;

			for (const FString& Option : CQ.Options)
			{
				const FString OptionCopy = Option;
				const bool bSelected = ClarificationAnswers.FindRef(QuestionKey) == OptionCopy;
				const FButtonStyle& BtnStyle = bSelected ? OptionButtonSelectedStyle : OptionButtonStyle;

				PillOptionsBar->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(4.f, 4.f))
				[
					SNew(SButton)
					.ButtonStyle(&BtnStyle)
					.HAlign(HAlign_Center)
					.OnClicked_Lambda([this, QuestionKey, OptionCopy]() -> FReply
					{
						ClarificationAnswers.Add(QuestionKey, OptionCopy);
						SyncDisplay();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::FromString(OptionCopy))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.05f, 0.05f, 0.05f, 0.9f)))
					]
				];
			}

			// Spacer pushes Nav button to the right
			PillOptionsBar->AddSlot()
			.FillWidth(1.f);

			// Next / Skip nav button
			PillOptionsBar->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.f, 4.f))
			[
				SNew(SBox)
				.MinDesiredWidth(72.f)
				[
					SNew(SButton)
					.ButtonStyle(&NavButtonStyle)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.IsEnabled_Lambda([this]() -> bool { return IsNavButtonEnabled(); })
					.OnClicked_Lambda([this]() -> FReply { return HandleNavButtonClicked(); })
					[
						SNew(STextBlock)
						.Text_Lambda([this]() -> FText { return GetNavButtonLabel(); })
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.95f, 0.95f, 0.9f)))
					]
				]
			];
		}
		else
		{
			// Summary bar: label expands to fill, Submit pins to the right.
			// No SScrollBox parent here so FillWidth works correctly.
			PillSummaryBar->AddSlot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			.Padding(FMargin(8.f, 0.f, 8.f, 0.f))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ReviewLabel", "Review your answers"))
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.05f, 0.05f, 0.05f, 0.6f)))
			];

			PillSummaryBar->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.f, 4.f))
			[
				SNew(SBox)
				.MinDesiredWidth(72.f)
				[
					SNew(SButton)
					.ButtonStyle(&NavButtonStyle)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.IsEnabled_Lambda([this]() -> bool { return IsNavButtonEnabled(); })
					.OnClicked_Lambda([this]() -> FReply { return HandleNavButtonClicked(); })
					[
						SNew(STextBlock)
						.Text_Lambda([this]() -> FText { return GetNavButtonLabel(); })
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.95f, 0.95f, 0.9f)))
					]
				]
			];
		}

		ChatBox->SetVisibility(EVisibility::Visible);
		PillModeSwitcher->SetActiveWidgetIndex(2);
		CurrentPillMode = 2;
		MessageScroller->ScrollToEnd();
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

	MessageScroller->ClearChildren();

	// Find the very last non-empty agent message (reverse scan past last user entry)
	FString LastAgentMsg;
	if (const UTheatreAgentChatHistory* History = GetChatHistory())
	{
		const TArray<FTheatreAgentChatEntry>& Entries = History->GetEntries();
		// Find index of last User entry so we only look at agent replies after it
		int32 LastUserIdx = INDEX_NONE;
		for (int32 i = Entries.Num() - 1; i >= 0; --i)
		{
			if (Entries[i].Role == ETheatreAgentChatRole::User) { LastUserIdx = i; break; }
		}
		if (LastUserIdx != INDEX_NONE)
		{
			for (int32 i = Entries.Num() - 1; i > LastUserIdx; --i)
			{
				if (Entries[i].Role != ETheatreAgentChatRole::Agent) { continue; }
				const FString S = StripJsonBlocks(Entries[i].Text).TrimStartAndEnd();
				if (!S.IsEmpty()) { LastAgentMsg = S; break; }
			}
		}
	}

	bool bHasContent = false;
	if (const UTheatreAgentChatHistory* History = GetChatHistory())
	{
		for (const FTheatreAgentChatEntry& Entry : History->GetEntries())
		{
			if (Entry.Role != ETheatreAgentChatRole::User) { continue; }
			MessageScroller->AddSlot()
			.Padding(FMargin(0.f, 2.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("You: ") + Entry.Text))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FSlateColor(FLinearColor(0.05f, 0.05f, 0.05f, 0.9f)))
				.AutoWrapText(true)
			];
			bHasContent = true;
		}
	}
	if (!LastAgentMsg.IsEmpty())
	{
		MessageScroller->AddSlot()
		.Padding(FMargin(0.f, 2.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(LastAgentMsg))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.02f, 0.08f, 0.18f, 0.9f)))
			.AutoWrapText(true)
		];
		bHasContent = true;
	}

	ChatBox->SetVisibility(bHasContent ? EVisibility::Visible : EVisibility::Collapsed);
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
	FString AnswerText;
	for (const FClarificationQuestion& Q : PendingClarification)
	{
		const FString* Answer = ClarificationAnswers.Find(Q.Key);
		if (Answer)
		{
			if (!AnswerText.IsEmpty()) { AnswerText += TEXT("\n"); }
			AnswerText += Q.Key + TEXT(": ") + *Answer;
		}
	}

	PendingClarification.Empty();
	ClarificationAnswers.Empty();
	CurrentQuestionIndex = 0;
	bIsDismissing = false;
	CurrentBusyText.Empty();
	CurrentPillMode = -1;  // force scroller rebuild on first SyncDisplay in busy mode

	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		History->Append(ETheatreAgentChatRole::User, AnswerText);
	}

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

bool STheatreViewportAgentChat::IsSendEnabled() const
{
	return !bIsAgentBusy && PendingClarification.IsEmpty()
		&& InputBox.IsValid() && !InputBox->GetText().IsEmpty();
}

void STheatreViewportAgentChat::DispatchPrompt(const FString& Prompt)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();

	const float Timeout = GetDefault<UTheatreAgentSettings>()->TimeOut;
	Request->SetTimeout(Timeout);
	Request->SetActivityTimeout(Timeout);
	Request->SetURL(GetDefault<UTheatreAgentSettings>()->ChatBackendUrl);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/x-ndjson"));

	FString ConversationId;
	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		ConversationId = History->GetConversationId();
	}

	FString Body;
	{
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Body);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("prompt"), Prompt);
		if (!ConversationId.IsEmpty())
		{
			Writer->WriteValue(TEXT("conversation_id"), ConversationId);
		}
		Writer->WriteObjectEnd();
		Writer->Close();
	}
	Request->SetContentAsString(Body);

	TSharedPtr<FVPStreamState, ESPMode::ThreadSafe> State = MakeShared<FVPStreamState, ESPMode::ThreadSafe>();

	Request->OnRequestProgress64().BindLambda(
		[State](FHttpRequestPtr Req, uint64, uint64)
		{
			VPDrainAvailable(Req->GetResponse(), *State);
		});

	TWeakPtr<STheatreViewportAgentChat> WeakSelf = StaticCastSharedRef<STheatreViewportAgentChat>(AsShared());
	Request->OnProcessRequestComplete().BindLambda(
		[WeakSelf, State](FHttpRequestPtr, FHttpResponsePtr Response, bool bSuccess)
		{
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

				if (State->PendingClarification.IsValid())
				{
					Live->PendingClarification.Empty();
					Live->ClarificationAnswers.Empty();
					Live->CurrentQuestionIndex = 0;
					const TArray<TSharedPtr<FJsonValue>>* QArr;
					if (State->PendingClarification->TryGetArrayField(TEXT("questions"), QArr))
					{
						for (const TSharedPtr<FJsonValue>& QVal : *QArr)
						{
							const TSharedPtr<FJsonObject>* QObj;
							if (!QVal->TryGetObject(QObj)) { continue; }
							FClarificationQuestion Q;
							(*QObj)->TryGetStringField(TEXT("key"), Q.Key);
							(*QObj)->TryGetStringField(TEXT("question"), Q.QuestionText);
							(*QObj)->TryGetBoolField(TEXT("optional"), Q.bOptional);
							const TArray<TSharedPtr<FJsonValue>>* OptArr;
							if ((*QObj)->TryGetArrayField(TEXT("options"), OptArr))
							{
								for (const TSharedPtr<FJsonValue>& OptVal : *OptArr)
								{
									FString OptStr;
									if (OptVal->TryGetString(OptStr))
									{
										Q.Options.Add(OptStr);
									}
								}
							}
							Live->PendingClarification.Add(MoveTemp(Q));
						}
					}
				}

				Live->SyncDisplay();

				if (!State->PendingClarification.IsValid())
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
	if (IsInSummaryState())        { return true; }
	if (IsCurrentQuestionOptional()) { return true; }
	return CurrentQuestionHasAnswer();
}

FText STheatreViewportAgentChat::GetNavButtonLabel() const
{
	if (IsInSummaryState())
		return LOCTEXT("SubmitLabel", "Submit");
	if (IsCurrentQuestionOptional() && !CurrentQuestionHasAnswer())
		return LOCTEXT("SkipLabel", "Skip");
	return LOCTEXT("NextLabel", "Next");
}

FReply STheatreViewportAgentChat::HandleNavButtonClicked()
{
	if (IsInSummaryState())
	{
		return SubmitClarificationAnswers();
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
		const FString Display = CurrentBusyText.IsEmpty() ? TEXT("Thinking...") : CurrentBusyText;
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
		const FString Display = CurrentBusyText.IsEmpty() ? TEXT("Thinking...") : CurrentBusyText;
		StatusTextWidget->SetText(FText::FromString(FString(SpinStr) + TEXT("  ") + Display));
	}
	return EActiveTimerReturnType::Continue;
}

// ── Dismiss timer ─────────────────────────────────────────────────────────────

void STheatreViewportAgentChat::StartDismissTimer()
{
	// Find last agent message after the last user entry
	FString LastAgentMsg;
	if (const UTheatreAgentChatHistory* History = GetChatHistory())
	{
		const TArray<FTheatreAgentChatEntry>& Entries = History->GetEntries();
		int32 LastUserIdx = INDEX_NONE;
		for (int32 i = Entries.Num() - 1; i >= 0; --i)
		{
			if (Entries[i].Role == ETheatreAgentChatRole::User) { LastUserIdx = i; break; }
		}
		if (LastUserIdx != INDEX_NONE)
		{
			for (int32 i = Entries.Num() - 1; i > LastUserIdx; --i)
			{
				if (Entries[i].Role != ETheatreAgentChatRole::Agent) { continue; }
				const FString S = StripJsonBlocks(Entries[i].Text).TrimStartAndEnd();
				if (!S.IsEmpty()) { LastAgentMsg = S; break; }
			}
		}
	}

	if (LastAgentMsg.IsEmpty())
	{
		// Nothing worth showing — collapse immediately
		if (ChatBox.IsValid()) { ChatBox->SetVisibility(EVisibility::Collapsed); }
		return;
	}

	MessageScroller->ClearChildren();
	MessageScroller->AddSlot()
	.Padding(FMargin(0.f, 2.f))
	[
		SNew(STextBlock)
		.Text(FText::FromString(LastAgentMsg))
		.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
		.ColorAndOpacity(FSlateColor(FLinearColor(0.02f, 0.08f, 0.18f, 0.9f)))
		.AutoWrapText(true)
	];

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
		if (ChatBox.IsValid())
		{
			ChatBox->SetVisibility(EVisibility::Collapsed);
		}
		return EActiveTimerReturnType::Stop;
	}

	return EActiveTimerReturnType::Continue;
}

#undef LOCTEXT_NAMESPACE