// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteLandingNote.h"

namespace TheatreRouteLandingNote
{
	bool IsArrivalMark(const FString& MarkKind)
	{
		// GOAL_PASS is a goal the character walks on through: nothing arrives there.
		return MarkKind == TEXT("STOP") || MarkKind == TEXT("GOAL");
	}

	FString Describe(const FInput& Input)
	{
		if (!Input.bUsed || !Input.bLandingIsArrival || !IsArrivalMark(Input.MarkKind) || !Input.OffMarkCm.IsSet())
		{
			return FString();
		}
		const double OffCm = Input.OffMarkCm.GetValue();
		if (OffCm <= GMinOffMarkCm)
		{
			return FString();
		}
		const bool bPast = Input.PastMarkCm.IsSet() && Input.PastMarkCm.GetValue() >= OffCm - 1.0;
		return FString::Printf(TEXT("lands %.1f m %s %s - set the leg into it to walk, or move the mark"), OffCm / 100.0, bPast ? TEXT("past") : TEXT("from"),
			*Input.MarkName);
	}
}
