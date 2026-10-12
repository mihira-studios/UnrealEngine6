// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

#include <atomic>

/**
 * Agent <-> GenAnim bake mutual exclusion (lead's rule 2026-10-10: "allow the agent to finish and only then allow
 * the bake; then during bake exec gets no new calls").
 *
 * Two halves, both checked on the game thread:
 *   1. An agent TURN blocks a bake from STARTING. The in-editor chat panels (TheatreEditor: STheatreAgentChat,
 *      STheatreViewportAgentChat) open a turn when they POST a prompt and close it on every terminal path.
 *      UTheatreGenAnimBaker::StartBake refuses while any turn is open. Refuse, never queue.
 *   2. A running BAKE blocks every agent tool call. TheatreAgentBridge's /exec refuses everything (queries too -
 *      the stage is moving under the bake) while IsGenAnimBakeRunning().
 *
 * The registry is keyed by source and COUNTED, so the docked panel and the viewport pill (and more than one pill,
 * if more than one viewport mounts one) never clobber each other. It lives in Theatre, not TheatreEditor, because
 * the baker (Theatre) and the bridge (TheatreAgentBridge -> Theatre) must both read it.
 *
 * Callers should hold a FTheatreAgentTurn rather than pair BeginTurn/EndTurn by hand: its End() is idempotent and
 * its destructor is the backstop, so a turn whose owner forgets a terminal path still closes when the last
 * reference (widget member, HTTP request callbacks) goes away. A turn that never closes would block bakes forever.
 */
namespace TheatreAgentActivity
{
	/** Open one turn for Source. Prefer FTheatreAgentTurn::Begin. Any thread (the registry is locked). */
	THEATRE_API void BeginTurn(FName Source);

	/** Close one turn for Source. ensure()s on an unbalanced call (no open turn for Source) and ignores it. */
	THEATRE_API void EndTurn(FName Source);

	/** True while any turn is open. OutWho (optional) names the open sources, e.g. "ViewportAgentChat x2". */
	THEATRE_API bool IsAgentTurnActive(FString* OutWho = nullptr);

	/**
	 * True while UTheatreGenAnimBaker is baking. Here so TheatreAgentBridge can ask without including the baker's
	 * header (it pulls EditorSubsystem.h, i.e. UnrealEd, which the bridge does not otherwise depend on).
	 * OutTakePath / OutBakeSerial (optional) identify the running bake; the serial changes on every StartBake that
	 * gets past the agent-turn check, so a caller can do something once per bake. Game thread.
	 */
	THEATRE_API bool IsGenAnimBakeRunning(FString* OutTakePath = nullptr, uint32* OutBakeSerial = nullptr);

	/**
	 * Held by UTheatreGenAnimBaker::StartBake for its whole synchronous body. StartBake snapshots the stage, solves
	 * the navmesh and runs Python BEFORE it sets its Run (only then does IsBaking() turn true); if anything in there
	 * pumps the game-thread task queue, a queued /exec AsyncTask would run against a stage the bake is already
	 * reading. IsGenAnimBakeRunning() reports true while this scope is alive, closing that window. Game thread.
	 */
	struct THEATRE_API FScopedBakeStarting
	{
		explicit FScopedBakeStarting(const FString& TakePath);
		~FScopedBakeStarting();
		FScopedBakeStarting(const FScopedBakeStarting&) = delete;
		FScopedBakeStarting& operator=(const FScopedBakeStarting&) = delete;
	};
}

/**
 * One open agent turn. Begin() opens it; End() closes it exactly once no matter how many terminal paths call it;
 * the destructor closes it if nothing did. Thread-safe ref (HTTP callbacks capture it).
 */
class THEATRE_API FTheatreAgentTurn
{
public:
	static TSharedRef<FTheatreAgentTurn, ESPMode::ThreadSafe> Begin(FName InSource);

	/** Idempotent. Safe from any thread. */
	void End();

	bool IsEnded() const { return bEnded.load(); }

	~FTheatreAgentTurn();

	FTheatreAgentTurn(const FTheatreAgentTurn&) = delete;
	FTheatreAgentTurn& operator=(const FTheatreAgentTurn&) = delete;

private:
	explicit FTheatreAgentTurn(FName InSource) : Source(InSource) {}

	FName Source;
	std::atomic<bool> bEnded{ false };
};
