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

	/** Reverses CPython's str.__repr__ (what TheatreExecutePythonCmdJson hands back) to the raw string. The ONE copy in
	 *  this module - TheatreGenAnimEdit.cpp's raw-snapshot fetch uses it too; a second file-local definition breaks a
	 *  unity build (C2084) as soon as the two .cpp files land in the same blob. */
	bool UnescapePythonStrRepr(const FString& InRepr, FString& OutValue, FString& OutError);
}
