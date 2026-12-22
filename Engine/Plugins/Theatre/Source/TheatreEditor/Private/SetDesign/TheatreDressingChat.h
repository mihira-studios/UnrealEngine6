// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

/**
 * "Build my set for this scene" from the agent chat (lead 2026-12-03: "build (a)").
 *
 * SetDesg runs the research step and streams ONE `dressing_list` event:
 *   {"type": "dressing_list", "agent": "setdesg", "text": "<one-line summary>", "research": {place_proposal/1}}
 * Every chat panel hands it here. Theatre writes the research to Saved/TheatreDressing/ and shows a notification with
 * **Dress it** / **Cancel**. Only the director's click seeds (UTheatreDressingProposalService::Seed, exactly what
 * Theatre.Dressing.Seed runs, at the same default spot): agents still never seed. A notification, not a chat card, so
 * the docked chat (which drops question cards) works too. A newer list replaces an older offer that is still open.
 */
namespace TheatreDressingChat
{
	inline const TCHAR* const EventType = TEXT("dressing_list");

	/** Handle a `dressing_list` event (any thread; the work hops to the game thread). */
	void OfferFromEvent(const TSharedPtr<FJsonObject>& Event);
}
