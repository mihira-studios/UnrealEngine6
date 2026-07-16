// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAgentSettings.h"

UTheatreAgentSettings::UTheatreAgentSettings()
	: ChatBackendUrl(TEXT("http://localhost:8080/chat"))
	, ToolBridgePort(7878)
	, TimeOut(600.f)
{
}
