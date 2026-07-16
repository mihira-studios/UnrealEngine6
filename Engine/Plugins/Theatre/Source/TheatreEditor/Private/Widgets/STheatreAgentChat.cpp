// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreAgentChat.h"

#include "Editor.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Styling/AppStyle.h"
#include "TheatreAgentChatHistory.h"
#include "TheatreAgentChatShared.h"
#include "TheatreAgentSettings.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

#define LOCTEXT_NAMESPACE "TheatreAgentChat"

using namespace TheatreAgentChatShared;

namespace
{
	FAgentChatMessage::ERole FromSubsystemRole(ETheatreAgentChatRole Role)
	{
		switch (Role)
		{
			case ETheatreAgentChatRole::User:   return FAgentChatMessage::ERole::User;
			case ETheatreAgentChatRole::Agent:  return FAgentChatMessage::ERole::Agent;
			case ETheatreAgentChatRole::System: return FAgentChatMessage::ERole::System;
		}
		return FAgentChatMessage::ERole::System;
	}

	ETheatreAgentChatRole ToSubsystemRole(FAgentChatMessage::ERole Role)
	{
		switch (Role)
		{
			case FAgentChatMessage::ERole::User:   return ETheatreAgentChatRole::User;
			case FAgentChatMessage::ERole::Agent:  return ETheatreAgentChatRole::Agent;
			case FAgentChatMessage::ERole::System: return ETheatreAgentChatRole::System;
		}
		return ETheatreAgentChatRole::System;
	}
}

void STheatreAgentChat::Construct(const FArguments& InArgs)
{
	// Subscribe to subsystem changes so replies that land while this widget
	// instance is alive (or while a different one was) are reflected in the
	// visible list. The initial population also runs through SyncFromHistory.
	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		HistoryChangedHandle = History->OnChanged.AddSP(this, &STheatreAgentChat::SyncFromHistory);
	}

	ChildSlot
	[
		SNew(SVerticalBox)

		// Output window
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		.Padding(4.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(2.f)
			[
				SAssignNew(MessageList, SListView<TSharedPtr<FAgentChatMessage>>)
				.ListItemsSource(&Messages)
				.OnGenerateRow(this, &STheatreAgentChat::OnGenerateMessageRow)
				.SelectionMode(ESelectionMode::None)
			]
		]

		// "Agent is thinking…" status row
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(6.f, 2.f)
		[
			SNew(SBox)
			.Visibility(this, &STheatreAgentChat::GetBusyVisibility)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SCircularThrobber)
					.Radius(8.f)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AgentThinking", "Agent is thinking..."))
				]
			]
		]

		// Input row: multi-line text + Send
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SAssignNew(InputBox, SMultiLineEditableTextBox)
				.HintText(LOCTEXT("InputHint", "Ask the agent..."))
				.AutoWrapText(true)
				.AlwaysShowScrollbars(false)
				.OnKeyDownHandler(this, &STheatreAgentChat::HandleInputKeyDown)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Send", "Send"))
				.IsEnabled_Lambda([this]() { return IsSendEnabled(); })
				.OnClicked(this, &STheatreAgentChat::HandleSendClicked)
			]
		]
	];

	// Initial population — MessageList exists now, so a list refresh works.
	SyncFromHistory();
}

TSharedRef<ITableRow> STheatreAgentChat::OnGenerateMessageRow(TSharedPtr<FAgentChatMessage> Item, const TSharedRef<STableViewBase>& Owner)
{
	FLinearColor RoleColor = FLinearColor::White;
	FString Prefix;
	switch (Item->Role)
	{
		case FAgentChatMessage::ERole::User:
			Prefix = TEXT("You: ");
			RoleColor = FLinearColor(0.7f, 0.85f, 1.f);
			break;
		case FAgentChatMessage::ERole::Agent:
			Prefix = TEXT("Agent: ");
			RoleColor = FLinearColor(0.75f, 1.f, 0.75f);
			break;
		case FAgentChatMessage::ERole::System:
			Prefix = TEXT("[system] ");
			RoleColor = FLinearColor(1.f, 0.6f, 0.6f);
			break;
	}

	return SNew(STableRow<TSharedPtr<FAgentChatMessage>>, Owner)
		.Padding(FMargin(2.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Prefix + Item->Text))
			.ColorAndOpacity(FSlateColor(RoleColor))
			.AutoWrapText(true)
		];
}

FReply STheatreAgentChat::HandleInputKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent)
{
	if (KeyEvent.GetKey() == EKeys::Enter && !KeyEvent.IsShiftDown())
	{
		HandleSendClicked();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply STheatreAgentChat::HandleSendClicked()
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
	AppendMessage(FAgentChatMessage::ERole::User, Prompt);

	bIsAgentBusy = true;
	DispatchPrompt(Prompt);

	return FReply::Handled();
}

bool STheatreAgentChat::IsSendEnabled() const
{
	if (bIsAgentBusy)
	{
		return false;
	}
	return InputBox.IsValid() && !InputBox->GetText().IsEmpty();
}

EVisibility STheatreAgentChat::GetBusyVisibility() const
{
	return bIsAgentBusy ? EVisibility::Visible : EVisibility::Collapsed;
}

void STheatreAgentChat::AppendMessage(FAgentChatMessage::ERole Role, const FString& Text)
{
	// Single source of truth: write to the subsystem; its OnChanged broadcast
	// will trigger SyncFromHistory and refresh the list.
	if (UTheatreAgentChatHistory* History = GetChatHistory())
	{
		History->Append(ToSubsystemRole(Role), Text);
		return;
	}

	// Defensive fallback for non-editor contexts (shouldn't happen in practice).
	TSharedPtr<FAgentChatMessage> Msg = MakeShared<FAgentChatMessage>();
	Msg->Role = Role;
	Msg->Text = Text;
	Messages.Add(Msg);
	if (MessageList.IsValid())
	{
		MessageList->RequestListRefresh();
		MessageList->RequestScrollIntoView(Msg);
	}
}

void STheatreAgentChat::SyncFromHistory()
{
	const UTheatreAgentChatHistory* History = GetChatHistory();
	if (!History)
	{
		return;
	}

	Messages.Reset();
	Messages.Reserve(History->GetEntries().Num());
	for (const FTheatreAgentChatEntry& Entry : History->GetEntries())
	{
		TSharedPtr<FAgentChatMessage> Msg = MakeShared<FAgentChatMessage>();
		Msg->Role = FromSubsystemRole(Entry.Role);
		Msg->Text = Entry.Text;
		Messages.Add(MoveTemp(Msg));
	}

	if (MessageList.IsValid())
	{
		MessageList->RequestListRefresh();
		if (Messages.Num() > 0)
		{
			MessageList->RequestScrollIntoView(Messages.Last());
		}
	}
}

STheatreAgentChat::~STheatreAgentChat()
{
	if (HistoryChangedHandle.IsValid())
	{
		if (UTheatreAgentChatHistory* History = GetChatHistory())
		{
			History->OnChanged.Remove(HistoryChangedHandle);
		}
	}
}

namespace
{
	// Helper for the streaming parse: appends to the chat history if the
	// editor subsystem is alive, no-ops otherwise.
	void WriteToHistory(FAgentChatMessage::ERole Role, const FString& Text)
	{
		if (UTheatreAgentChatHistory* History = GetChatHistory())
		{
			History->Append(ToSubsystemRole(Role), Text);
		}
	}

	// Translate one parsed NDJSON event into a chat-history entry.
	void HandleEvent(const TSharedPtr<FJsonObject>& Event)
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
				WriteToHistory(FAgentChatMessage::ERole::Agent, Text);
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
			WriteToHistory(FAgentChatMessage::ERole::System,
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
			WriteToHistory(FAgentChatMessage::ERole::System,
				FString::Printf(TEXT("[%s] %s %s %s"),
					*Agent, *Name, bIsError ? TEXT("!!") : TEXT("=>"), *Truncated));
		}
		else if (Type == TEXT("delegate"))
		{
			FString Parent, Child, Task;
			Event->TryGetStringField(TEXT("parent"), Parent);
			Event->TryGetStringField(TEXT("child"), Child);
			Event->TryGetStringField(TEXT("task"), Task);
			WriteToHistory(FAgentChatMessage::ERole::System,
				FString::Printf(TEXT("[%s -> %s] %s"), *Parent, *Child, *Task));
		}
		else if (Type == TEXT("ask_user"))
		{
			FString Question;
			Event->TryGetStringField(TEXT("question"), Question);
			WriteToHistory(FAgentChatMessage::ERole::Agent, Question);
		}
		else if (Type == TEXT("final"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			if (!Text.IsEmpty())
			{
				WriteToHistory(FAgentChatMessage::ERole::Agent, Text);
			}
		}
		else if (Type == TEXT("error"))
		{
			FString Text;
			Event->TryGetStringField(TEXT("text"), Text);
			WriteToHistory(FAgentChatMessage::ERole::System, Text);
		}
	}

	// Per-request stream state: how much of the cumulative response we've
	// already consumed, and any partial trailing line waiting for its '\n'.
	struct FStreamState
	{
		int32 ConsumedChars = 0;
		FString PartialLine;
	};

	// Drain newly-arrived bytes from the response, parse complete lines as
	// JSON events, and dispatch them. Idempotent across repeated calls.
	void DrainAvailable(const FHttpResponsePtr& Response, FStreamState& State)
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
				HandleEvent(Event);
			}
		}
		State.PartialLine = MoveTemp(Combined);
	}
}

void STheatreAgentChat::DispatchPrompt(const FString& Prompt)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	// Agent turns (Anthropic round-trips + nested USD ops) routinely run past
	// HttpRequestTimeout (default 30s). Override BOTH timers per-request:
	//  - SetTimeout caps total request duration (otherwise HttpRequestTimeout).
	//  - SetActivityTimeout caps no-bytes-received gaps (otherwise
	//    HttpReceiveTimeout, ~30s by default). Without this the connection
	//    drops mid-stream the first time Anthropic takes more than 30s to
	//    produce a chunk, even though the total budget is hours.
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

	// Shared state across the progress and complete callbacks: tracks how
	// many bytes we've already parsed and any partial trailing line.
	TSharedPtr<FStreamState, ESPMode::ThreadSafe> State = MakeShared<FStreamState, ESPMode::ThreadSafe>();

	Request->OnRequestProgress64().BindLambda(
		[State](FHttpRequestPtr Req, uint64 /*BytesSent*/, uint64 /*BytesReceived*/)
		{
			DrainAvailable(Req->GetResponse(), *State);
		});

	TWeakPtr<STheatreAgentChat> WeakSelf = StaticCastSharedRef<STheatreAgentChat>(AsShared());
	Request->OnProcessRequestComplete().BindLambda(
		[WeakSelf, State](FHttpRequestPtr, FHttpResponsePtr Response, bool bSuccess)
		{
			// Final flush — any line that arrived in the very last chunk
			// without a trailing newline still needs to be processed.
			DrainAvailable(Response, *State);
			const FString Tail = State->PartialLine.TrimStartAndEnd();
			if (!Tail.IsEmpty())
			{
				TSharedPtr<FJsonObject> Event;
				TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Tail);
				if (FJsonSerializer::Deserialize(Reader, Event) && Event.IsValid())
				{
					HandleEvent(Event);
				}
			}

			if (TSharedPtr<STheatreAgentChat> Live = WeakSelf.Pin())
			{
				Live->bIsAgentBusy = false;
			}

			if (!bSuccess || !Response.IsValid())
			{
				WriteToHistory(FAgentChatMessage::ERole::System, TEXT("Request failed: no response from agent service."));
				return;
			}

			const int32 Code = Response->GetResponseCode();
			if (Code < 200 || Code >= 300)
			{
				WriteToHistory(FAgentChatMessage::ERole::System,
					FString::Printf(TEXT("Agent service returned HTTP %d"), Code));
			}
		});

	Request->ProcessRequest();
}

#undef LOCTEXT_NAMESPACE
