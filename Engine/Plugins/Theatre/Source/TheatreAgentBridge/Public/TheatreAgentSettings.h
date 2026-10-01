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
	
	/**
	 * DEPRECATED AND IGNORED. This used to feed both the total and the idle HTTP timers, which capped every
	 * agent turn at 600 s even while the host was alive. Kept only so old configs still load; use
	 * IdleTimeOut / TotalTimeOut. Not migrated on purpose: an old `TimeOut=600` would silently re-impose
	 * the cap this change removes.
	 */
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Ignored. Use IdleTimeOut / TotalTimeOut."))
	float TimeOut;

	/** Seconds of silence (no bytes from the agent host) before the chat request is dropped. The host is
	 *  expected to send `{"type":"heartbeat"}` lines at least this often during long steps. */
	UPROPERTY(Config, EditAnywhere, Category = "Agent Host", meta = (ClampMin = "10", UIMin = "10"))
	float IdleTimeOut;

	/** Hard cap on one chat request's total duration, in seconds. 0 = no cap (the Stop button and
	 *  IdleTimeOut are then the only ways a request ends early). */
	UPROPERTY(Config, EditAnywhere, Category = "Agent Host", meta = (ClampMin = "0", UIMin = "0"))
	float TotalTimeOut;

	UPROPERTY(Config, EditAnywhere, Category = "Tool Bridge", meta = (ClampMin = "1024", ClampMax = "65535"))
	int32 ToolBridgePort;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	virtual void PostInitProperties() override;

	/** IdleTimeOut with the >= 10 floor applied (ClampMin only guards the settings UI, not a hand-edited ini). */
	float GetEffectiveIdleTimeOut() const { return FMath::Max(IdleTimeOut, 10.f); }

	/** TotalTimeOut for IHttpRequest::SetTimeout: 0 means no total timer (HttpRequestCommon.cpp skips it). */
	float GetEffectiveTotalTimeOut() const { return FMath::Max(TotalTimeOut, 0.f); }
};
