// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreRecomposeMetrics.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/MiscTrace.h"

#include <atomic>

DEFINE_LOG_CATEGORY(LogTheatreRecompose);

static TAutoConsoleVariable<int32> CVarTheatreRecomposeLogTimings(
	TEXT("Theatre.Recompose.LogTimings"),
	0,
	TEXT("Measurement only — off by default.\n")
	TEXT("When 1, Theatre logs wall-clock for stage mutations under LogTheatreRecompose, split into\n")
	TEXT("  python-authoring            = the theatre_dispatch call only, and\n")
	TEXT("  total-including-notice-drain = through the FScopedTransaction close, where\n")
	TEXT("                                 AUsdStageActor::HandleAccumulatedNotices rebuilds assets.\n")
	TEXT("The delta between them is the re-composition cost. Also emits Insights bookmarks."),
	ECVF_Default);

namespace TheatreRecompose
{
	bool IsTimingLogEnabled()
	{
		return CVarTheatreRecomposeLogTimings.GetValueOnAnyThread() != 0;
	}

	uint64 NextSequence()
	{
		static std::atomic<uint64> Counter{0};
		return Counter.fetch_add(1, std::memory_order_relaxed) + 1;
	}
}

FTheatreScopedRecomposeTimer::FTheatreScopedRecomposeTimer(const TCHAR* InLabel, const FString& InDetail)
	: Label(InLabel)
	, StartSeconds(FPlatformTime::Seconds())
	, bEnabled(TheatreRecompose::IsTimingLogEnabled())
{
	// The FString copy is deliberately conditional: when the cvar is off this ctor is a cvar
	// read, a clock read and two stores. Nothing is allocated and nothing is logged.
	if (!bEnabled)
	{
		return;
	}

	Detail = InDetail;
	Sequence = TheatreRecompose::NextSequence();

	UE_LOG(LogTheatreRecompose, Log,
		TEXT("[seq=%llu] %s BEGIN t0=%.6f detail=\"%s\""),
		Sequence, Label, StartSeconds, *Detail);

	TRACE_BOOKMARK(TEXT("Theatre.Recompose.Begin seq=%llu %s"), Sequence, Label);
}

FTheatreScopedRecomposeTimer::~FTheatreScopedRecomposeTimer()
{
	if (!bEnabled)
	{
		return;
	}

	const double EndSeconds = FPlatformTime::Seconds();
	const double TotalMs = (EndSeconds - StartSeconds) * 1000.0;

	if (AuthoringDoneSeconds >= 0.0)
	{
		const double AuthoringMs = (AuthoringDoneSeconds - StartSeconds) * 1000.0;

		UE_LOG(LogTheatreRecompose, Log,
			TEXT("[seq=%llu] %s END python-authoring=%.2fms total-including-notice-drain=%.2fms ")
			TEXT("notice-drain-delta=%.2fms t1=%.6f detail=\"%s\""),
			Sequence, Label, AuthoringMs, TotalMs, TotalMs - AuthoringMs, EndSeconds, *Detail);
	}
	else
	{
		// No MarkAuthoringDone() — either an early return before the dispatch, or a call site
		// that only wants the total. Do NOT synthesise a split; say it is unavailable.
		UE_LOG(LogTheatreRecompose, Log,
			TEXT("[seq=%llu] %s END python-authoring=n/a total-including-notice-drain=%.2fms ")
			TEXT("notice-drain-delta=n/a t1=%.6f detail=\"%s\""),
			Sequence, Label, TotalMs, EndSeconds, *Detail);
	}

	TRACE_BOOKMARK(TEXT("Theatre.Recompose.End seq=%llu %s total=%.2fms"), Sequence, Label, TotalMs);
}

void FTheatreScopedRecomposeTimer::MarkAuthoringDone()
{
	if (AuthoringDoneSeconds < 0.0)
	{
		AuthoringDoneSeconds = FPlatformTime::Seconds();
	}
}

double FTheatreScopedRecomposeTimer::ElapsedSeconds() const
{
	return FPlatformTime::Seconds() - StartSeconds;
}
