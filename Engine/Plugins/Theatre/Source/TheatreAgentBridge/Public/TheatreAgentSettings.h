// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "TheatreAgentSettings.generated.h"

/**
 * Project-level settings for the Theatre autonomous agent stack.
 *
 * - ChatBackendUrl: where the in-editor chat panel posts user prompts.
 *   Defaults to a localhost agent host. (Tools/AgentHost is deprecated as of
 *   2026-09-10 and must not be revived; the bridge no longer reads anything
 *   from it, including its token.)
 *
 * - ToolBridgePort: TCP port the in-editor TheatreAgentBridge HTTP server
 *   binds to (localhost only). The agent host POSTs tool calls here.
 */
UCLASS(Config = Editor, DefaultConfig, meta = (DisplayName = "Theatre Agents"))
class THEATREAGENTBRIDGE_API UTheatreAgentSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UTheatreAgentSettings();

	UPROPERTY(Config, EditAnywhere, Category = "Agent Host")
	FString ChatBackendUrl;
	
	UPROPERTY(Config, EditAnywhere, Category = "Tool Bridge")
	float TimeOut;

	UPROPERTY(Config, EditAnywhere, Category = "Tool Bridge", meta = (ClampMin = "1024", ClampMax = "65535"))
	int32 ToolBridgePort;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};
