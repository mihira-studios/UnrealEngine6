// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "Misc/Guid.h"
#include "TheatreAgentChatHistory.generated.h"

UENUM()
enum class ETheatreAgentChatRole : uint8
{
	User,
	Agent,
	System,
};

USTRUCT()
struct FTheatreAgentChatEntry
{
	GENERATED_BODY()

	UPROPERTY()
	ETheatreAgentChatRole Role = ETheatreAgentChatRole::User;

	UPROPERTY()
	FString Text;
};

DECLARE_MULTICAST_DELEGATE(FOnTheatreAgentChatHistoryChanged);

/**
 * Holds the agent chat panel's persistent state across drawer close/reopen.
 *
 * The Slate widget is destroyed every time the drawer closes; without this
 * subsystem the message log and the conversation id would die with it. The
 * agent host is keyed off `ConversationId`, so keeping it stable here means
 * the host's history and the editor's display stay aligned for the editor's
 * lifetime.
 *
 * Mutations broadcast `OnChanged` so a live widget can sync its visible list
 * — needed when an HTTP reply lands while the drawer was reopened to a new
 * widget instance.
 *
 * Lifetime: editor session. No serialisation across editor restarts (yet).
 */
UCLASS()
class THEATREEDITOR_API UTheatreAgentChatHistory : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/** Stable id sent with every /chat request so the agent host can key its conversation history. */
	const FString& GetConversationId() const { return ConversationId; }

	const TArray<FTheatreAgentChatEntry>& GetEntries() const { return Entries; }

	void Append(ETheatreAgentChatRole Role, const FString& Text);

	/** Wipe local display history and rotate the conversation id. The caller is responsible for
	 *  hitting /chat/reset on the host so the host's pending+history dicts also clear. */
	void Clear();

	FOnTheatreAgentChatHistoryChanged OnChanged;

private:
	UPROPERTY()
	TArray<FTheatreAgentChatEntry> Entries;

	FString ConversationId;
};
