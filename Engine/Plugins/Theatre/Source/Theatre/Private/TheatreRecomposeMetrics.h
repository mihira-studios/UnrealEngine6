// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// TheatreRecomposeMetrics — MEASUREMENT ONLY. No behavioural change, no caching, no fix.
//
// Purpose: attribute the wall-clock cost of a Theatre stage mutation between
//   (1) "python-authoring"  — the theatre_dispatch round trip that writes USD, and
//   (2) "notice-drain"      — AUsdStageActor's response to the resulting USD notices
//                             (UnloadAssets / LoadAssets / component respawn).
//
// WHY A NAIVE TIMER LIES
// ----------------------
// Theatre wraps its dispatches in an FScopedTransaction on purpose (see the BUILD-COALESCE
// comment in TheatreStatics.cpp). With GUndo != nullptr, AUsdStageActor::OnUsdObjectsChanged
// takes the ACCUMULATE branch instead of the immediate-drain branch
// (USDStageActor.cpp:1374 — `if (GHandleNoticesImmediately || !GUndo)`), and the accumulated
// notices are flushed exactly ONCE from
//   UTransBuffer::End -> AUsdStageActor::HandleTransactionStateChanged
//       (USDStageActor.cpp:3782-3793, on ETransactionStateEventType::PreTransactionFinalized)
//       -> HandleAccumulatedNotices (USDStageActor.cpp:1383)
// i.e. inside the FScopedTransaction DESTRUCTOR. TheatreExecutePythonCmd therefore returns
// BEFORE any rebuild happens, and a timer that stops at the dispatch return measures only
// the USD authoring — it misses the entire rebuild, which is the cost we are chasing.
//
// So the timer MUST outlive the transaction. Every call site uses this shape:
//
//     FTheatreScopedRecomposeTimer Timer(TEXT("Label"), Detail);   // outer scope
//     {
//         FScopedTransaction Transaction(...);                     // INNER block
//         ... dispatch ...
//         Timer.MarkAuthoringDone();                               // before the close
//     }   // <-- transaction destructs here; HandleAccumulatedNotices runs here
//     // Timer destructs at end of the enclosing scope and logs both numbers.
//
// The explicit inner block is deliberate. Declaring the timer before the transaction in the
// SAME scope would also work (destruction is reverse order of declaration, so the timer's
// dtor runs after the transaction's), but that correctness would be invisible and one
// innocent reordering would silently amputate the number we care about. The nested block
// makes the ordering structural instead of conventional.
//
// HOW COMPLETE IS "total"? Honest bound: asset translation is synchronous within the drain —
// AUsdStageActor::LoadAssets calls TranslationContext.CompleteTasks() ("Finish the assets
// tasks before moving on", USDStageActor.cpp:5008) before returning, so mesh/material/
// texture creation IS inside the measured window. Work that is genuinely deferred past the
// transaction close (async DDC/Nanite completion, texture streaming, downstream
// OnPrimChanged consumers on later ticks) is NOT captured here — read that tail off an
// Unreal Insights timeline instead.
//
// Everything here is gated behind Theatre.Recompose.LogTimings (default 0).
// =====================================================================================

#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTheatreRecompose, Log, All);

namespace TheatreRecompose
{
	/** True when Theatre.Recompose.LogTimings != 0. Cheap (cached cvar pointer). */
	bool IsTimingLogEnabled();

	/** Shared monotonic counter so interleaved log lines can be ordered unambiguously. */
	uint64 NextSequence();
}

/**
 * RAII wall-clock probe that spans an FScopedTransaction's destruction. Emits two labelled
 * numbers plus their delta, and an Insights bookmark at each end so a log line can be
 * lined up against a trace timeline. No-op (a single cached-cvar bool test) when disabled.
 */
class FTheatreScopedRecomposeTimer
{
public:
	FTheatreScopedRecomposeTimer(const TCHAR* InLabel, const FString& InDetail);
	~FTheatreScopedRecomposeTimer();

	FTheatreScopedRecomposeTimer(const FTheatreScopedRecomposeTimer&) = delete;
	FTheatreScopedRecomposeTimer& operator=(const FTheatreScopedRecomposeTimer&) = delete;

	/**
	 * Call immediately after the theatre_dispatch call returns and BEFORE the transaction
	 * closes. Splits the measured window into python-authoring vs notice-drain. Idempotent —
	 * only the first call is recorded.
	 */
	void MarkAuthoringDone();

	/** Seconds elapsed since construction. Valid even when logging is disabled. */
	double ElapsedSeconds() const;

private:
	const TCHAR* Label = nullptr;
	FString Detail;
	uint64 Sequence = 0;
	double StartSeconds = 0.0;
	double AuthoringDoneSeconds = -1.0;
	bool bEnabled = false;
};
