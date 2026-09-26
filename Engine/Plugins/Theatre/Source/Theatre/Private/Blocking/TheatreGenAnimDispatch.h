#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
namespace TheatreGenAnim
{
	/** Calls theatre_dispatch handler `Cmd` (e.g. "querylib.get_gen_anim_take") with keyword args, and decodes the
	 *  handler's RETURN VALUE into OutResult. False + OutError on a Python exception, an empty result, or a result that
	 *  does not decode as JSON. Game thread only. Logs the command and the error. */
	bool CallPython(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, TSharedPtr<FJsonValue>& OutResult, FString& OutError);
}
