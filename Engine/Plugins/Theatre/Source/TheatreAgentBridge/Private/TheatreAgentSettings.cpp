// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAgentSettings.h"

#include "Misc/ConfigCacheIni.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreAgentSettings, Log, All);

UTheatreAgentSettings::UTheatreAgentSettings()
	: ChatBackendUrl(TEXT("http://localhost:8080/chat"))
	, TimeOut(600.f)
	, IdleTimeOut(120.f)
	, TotalTimeOut(0.f)
	, ToolBridgePort(7878)
{
}

void UTheatreAgentSettings::PostInitProperties()
{
	Super::PostInitProperties();

	// TimeOut is ignored, not migrated (see the header). It is a member default of 600, so the value
	// cannot say whether a config set it; the config cache can. CDO only, so it logs once.
	if (HasAnyFlags(RF_ClassDefaultObject) && GConfig)
	{
		float Ignored = 0.f;
		if (GConfig->GetFloat(*GetClass()->GetPathName(), TEXT("TimeOut"), Ignored, GEditorIni))
		{
			UE_LOG(LogTheatreAgentSettings, Warning,
				TEXT("TheatreAgentSettings 'TimeOut=%g' in the editor config no longer has any effect. ")
				TEXT("Use IdleTimeOut (silence cap) / TotalTimeOut (0 = no cap) instead."), Ignored);
		}
	}
}
