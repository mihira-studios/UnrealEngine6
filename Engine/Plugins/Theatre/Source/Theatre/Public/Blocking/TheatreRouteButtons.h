// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteButtons - what the choreoGRAPH timeline bar's Play and Record do with each cast member's Route take (doc 92 sections
// 5 and 10). Pure (no world, no Python), so the table is automation-tested (Theatre.Route.Buttons.*). The controller in
// TheatreEditor (FTheatreBlockingBakeController) and the baker's batch act on these answers.
//
// Dirty (doc 92 D1 + D3, lead: "Treat it as dirty") = NEVER_BAKED, MISSING_ARTIFACT, STALE (edited since recorded) or SOLVER_DRIFT
// (out of date: the bake code or settings changed). Everything StartRouteBake still refuses at run time (an open agent proposal on
// the route file, a not-yet-bakeable beat kind, an island) becomes that take's skip reason in the baker's own words.
// =====================================================================================

#include "CoreMinimal.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "TimelineObjects/TheatreRouteTake.h"

namespace TheatreRouteButtons
{
	enum class EAction : uint8
	{
		/** Play: a clean (FRESH) take plays its recording. */
		PlayRecording,
		/** Play: a dirty take is simulated first (or its kept simulation reused). */
		Simulate,
		/** Record: a dirty take is written (its kept simulation, or simulate then write). */
		Write,
		/** Record: a clean take - nothing to do. */
		Nothing,
		/** Neither: OutReason says why (the recording, if any, still plays). */
		Skip,
	};

	/** What Classify reads of a take - the projection's fields, so the table is testable without a UObject. */
	struct FTakeFacts
	{
		ETheatreRouteTakeState State = ETheatreRouteTakeState::Unknown;
		FString StateString;
		/** UTheatreRouteTake::GetReason (INVALID's rule sentence, a hard state's reason, SOLVER_DRIFT's reason). */
		FString Reason;
		bool bBakeable = false;
		ETheatreRouteBody Body = ETheatreRouteBody::Unknown;
	};

	THEATRE_API FTakeFacts FactsOf(const UTheatreRouteTake& Take);

	THEATRE_API bool IsDirty(ETheatreRouteTakeState State);

	/** The doc 92 section 5 table. OutReason is set (a plain sentence) exactly when the answer is Skip. */
	THEATRE_API EAction Classify(const FTakeFacts& Take, ETheatreRouteBatchMode Mode, FString& OutReason);

	/** The order a batch runs the cast in: the selected tab's prim first (when it is in the cast), then the cast's own order; each prim
	 *  once. SelectedTab empty (the Scene tab) = the cast order. */
	THEATRE_API TArray<FString> OrderCast(const TArray<FString>& Cast, const FString& SelectedTab);
}
