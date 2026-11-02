// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteTakeReader - read ANY Route take of the current shot as a take view (doc 94 slice S5).
//
// The tray's "Arrive with" picker lists another character's marks; the route edit service reads only the observed take and the group
// service only the characters selected together, so neither can answer "which marks does Manny1's take have". This is the one read they
// lack: querylib.get_route_take, parsed by the shared UTheatreRouteEditService::ParseTakeView. Read-only - it never writes, never records
// an undo step. A new file (not a method on either service) because both are owned by other tracks right now (doc 94 15.9 R1).
// =====================================================================================

#include "CoreMinimal.h"

#include "Blocking/TheatreRouteEdit.h"

namespace TheatreRouteTakeReader
{
	/**
	 * querylib.get_route_take of TakePath on the timeline's current shot. Game thread, and NOT inside an open transaction (run it from
	 * TheatreGenAnim::Edit::RunOutsideTransaction, as the group service does its reads). False + OutError (the Python refusal, last
	 * line only) when there is no shot, the take does not read, or the answer is not a take view. ~0.3 s.
	 */
	THEATRE_API bool ReadTakeView(const FString& TakePath, FTheatreRouteTakeView& OutView, FString& OutError);
}
