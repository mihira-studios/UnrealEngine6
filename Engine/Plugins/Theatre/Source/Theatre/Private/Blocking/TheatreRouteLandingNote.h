// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteLandingNote - the amber line on the card of a STOP / GOAL mark whose arrival is carried far past it by a traversal
// (doc 94 slice S7, lead 2026-10-23: "yes").
//
// A jump / drop / mantle / climb whose landing is the ARRIVAL of a STOP or GOAL (TheatreRouteJump / TheatreRouteCrossing:
// bLandingIsArrival - the character arrives where it lands, no walk back to the mark) can land well away from the mark the director
// authored; the log says "ARRIVES AT THE LANDING ... 252 cm past the mark" only after a bake. The solve preview already carries the
// same numbers, so the card says it before any bake. PURE: the tray (via the route edit service) feeds it the preview's numbers.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreRouteLandingNote
{
	/** A landing farther than this from the authored STOP / GOAL mark is worth an amber line (lead: "more than ~50 cm"). */
	inline constexpr double GMinOffMarkCm = 50.0;

	struct FInput
	{
		FString MarkName;
		/** The authored mark's kind as the route view spells it: START | PASS | STOP | GOAL | GOAL_PASS. */
		FString MarkKind;
		/** The traversal into this mark was PLANNED and USED, and its landing is the mark's arrival. */
		bool bUsed = false;
		bool bLandingIsArrival = false;
		/** 2D distance from the landing to the authored mark, cm. Unset = the preview did not say. */
		TOptional<double> OffMarkCm;
		/** How far along the traversal's direction the landing is past the mark (negative = short), cm. Unset = not known. */
		TOptional<double> PastMarkCm;
	};

	/** True for the marks a character ARRIVES at (STOP and GOAL); a pass-through mark has no arrival to carry. */
	bool IsArrivalMark(const FString& MarkKind);

	/**
	 * "lands 2.5 m past m008 - set the leg into it to walk, or move the mark"; empty when there is nothing to say: the mark is not a
	 * STOP / GOAL, the traversal is not used, its landing is not the arrival, the distance is unknown, or it is within
	 * GMinOffMarkCm. "past" when the landing is on the far side along the traversal (it is at least the distance, give or take 1 cm),
	 * else "from" (it drifted sideways). The distance is in metres to one decimal.
	 */
	FString Describe(const FInput& Input);
}
