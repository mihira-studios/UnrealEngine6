// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class AUsdStageActor;

/**
 * Previz update-on-open (doc 113 section 4, plan slice D2) and the previz layout step's offer (slice D3).
 *
 * Bound exactly like TheatreSceneFormat's upgrade offer: AUsdStageActor::OnActorLoaded plus each editor-world stage
 * actor's OnStageChanged, deferred one tick. On each newly opened sequence (once per master per session) it calls
 * theatre_py querylib.check_previz_pins and renders the answer; every decision and every sentence is Python's:
 *   1. alarms: a pinned version missing / half there / too new = an EMPTY prim otherwise. Errors are persistent
 *      notifications, shown before any update prompt. Theatre never fetches.
 *   2. offers: "brownstone v004 is available ..." [Update all] [Not now], once per asset version per session. Update
 *      = stagelib.update_previz_pin (master, in memory), recorded as ONE undo step (master's text before / after).
 *      Read-only scenes (lock, newer format) show the offer without the Update button, with the reason.
 *   3. legacy placements: "Upgrade them?" -> stagelib.upgrade_previz_layout (explicit, backed up; not an undo step,
 *      like the scene-format upgrade).
 * While theatre_py's versioned previz layout is off the Python check answers {"enabled": false} without reading any
 * layer, so this hook changes nothing visible. Console twins: Theatre.Previz.Check / .Update / .Upgrade.
 */
namespace TheatrePrevizPins
{
	void Startup();
	void Shutdown();

	/** Run the check for the sequence of StagePath (any layer of it). bForce: ignore the once-per-session rule and ask
	 *  theatre_py to read even while the versioned layout is off. Game thread. */
	void CheckSequence(const FString& StagePath, bool bForce);

	// --- pure helpers (unit-tested by Theatre.PrevizPins.*) ---------------------------------------------------------

	/** The session key of one offer: normalised master + the offer key Python gave ("{type}/{asset}@v004"). */
	FString OfferSessionKey(const FString& MasterPath, const FString& OfferKey);

	/** True the first time a key is seen (and records it); false after. "Not now" is never re-asked this session. */
	bool MarkFirstAsk(TSet<FString>& Asked, const FString& Key);

	enum class EAlarmDisplay : uint8
	{
		Persistent,	   // severity "error": stays until dismissed
		Toast,		   // severity "warning"
		LogOnly,	   // severity "info" or unknown
	};
	EAlarmDisplay ClassifyAlarm(const FString& Severity);

	/** The offer notification's text: Python's message, plus the read-only reason when the user may not update. */
	FString OfferText(const FString& Message, bool bCanUpdate, const FString& BlockedReason);
}
