// Copyright Mihira Visual Labs Pvt Ltd.
#pragma once

#include "Editor.h"
#include "TheatreAgentChatHistory.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

// Helpers shared between STheatreAgentChat and STheatreViewportAgentChat.
// Defined inline to avoid ODR violations under Unity Builds.
namespace TheatreAgentChatShared
{
	FORCEINLINE UTheatreAgentChatHistory* GetChatHistory()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UTheatreAgentChatHistory>() : nullptr;
	}

	FORCEINLINE FString FormatToolInput(const TSharedPtr<FJsonObject>& Input)
	{
		if (!Input.IsValid())
		{
			return TEXT("");
		}
		FString Compact;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> W =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Compact);
		FJsonSerializer::Serialize(Input.ToSharedRef(), W);
		return Compact;
	}
}