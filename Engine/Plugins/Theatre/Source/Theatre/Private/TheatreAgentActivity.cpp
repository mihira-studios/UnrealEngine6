// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreAgentActivity.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Editor.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreAgentActivity, Log, All);

namespace
{
	// Locked rather than game-thread-only: the turn handle's destructor runs wherever its last reference dies, and
	// that can be an HTTP thread releasing a request's callbacks. The two READERS that form the lock (StartBake and
	// the bridge's /exec check) are both on the game thread, so the mutex costs nothing there.
	FCriticalSection& AgentActivityRegistryLock()
	{
		static FCriticalSection Lock;
		return Lock;
	}

	TMap<FName, int32>& AgentActivityOpenTurns()
	{
		static TMap<FName, int32> Turns;
		return Turns;
	}
}

void TheatreAgentActivity::BeginTurn(FName Source)
{
	int32 Count = 0;
	{
		FScopeLock Lock(&AgentActivityRegistryLock());
		Count = ++AgentActivityOpenTurns().FindOrAdd(Source);
	}
	UE_LOG(LogTheatreAgentActivity, Verbose, TEXT("Agent turn BEGIN: %s (open: %d)"), *Source.ToString(), Count);
}

void TheatreAgentActivity::EndTurn(FName Source)
{
	int32 Remaining = 0;
	{
		FScopeLock Lock(&AgentActivityRegistryLock());
		int32* Count = AgentActivityOpenTurns().Find(Source);
		if (!ensureMsgf(Count && *Count > 0, TEXT("Unbalanced TheatreAgentActivity::EndTurn(%s): no open turn."), *Source.ToString()))
		{
			return;
		}
		Remaining = --(*Count);
		if (Remaining == 0)
		{
			AgentActivityOpenTurns().Remove(Source);
		}
	}
	UE_LOG(LogTheatreAgentActivity, Verbose, TEXT("Agent turn END: %s (open: %d)"), *Source.ToString(), Remaining);
}

bool TheatreAgentActivity::IsAgentTurnActive(FString* OutWho)
{
	FScopeLock Lock(&AgentActivityRegistryLock());
	const TMap<FName, int32>& Turns = AgentActivityOpenTurns();
	if (OutWho)
	{
		TArray<FString> Parts;
		for (const TPair<FName, int32>& Pair : Turns)
		{
			Parts.Add(Pair.Value > 1 ? FString::Printf(TEXT("%s x%d"), *Pair.Key.ToString(), Pair.Value) : Pair.Key.ToString());
		}
		*OutWho = FString::Join(Parts, TEXT(", "));
	}
	// Entries are removed at zero, so any entry is an open turn.
	return Turns.Num() > 0;
}

namespace
{
	// FScopedBakeStarting state. Game thread only (StartBake and the /exec check both run there).
	FString GAgentActivityStartingTakePath;
	// Bumped per StartBake that reaches the scope; NOT reset by the destructor - it stays the identity of the bake
	// that StartBake went on to run. No second scope can open while that bake runs (StartBake refuses on
	// Run.IsValid() before it constructs one).
	uint32 GAgentActivityBakeSerial = 0;
	bool bGAgentActivityBakeStarting = false;
}

TheatreAgentActivity::FScopedBakeStarting::FScopedBakeStarting(const FString& TakePath)
{
	check(IsInGameThread());
	ensureMsgf(!bGAgentActivityBakeStarting, TEXT("FScopedBakeStarting nested - StartBake re-entered?"));
	bGAgentActivityBakeStarting = true;
	GAgentActivityStartingTakePath = TakePath;
	++GAgentActivityBakeSerial;
}

TheatreAgentActivity::FScopedBakeStarting::~FScopedBakeStarting()
{
	bGAgentActivityBakeStarting = false;
	GAgentActivityStartingTakePath.Reset();
}

bool TheatreAgentActivity::IsGenAnimBakeRunning(FString* OutTakePath, uint32* OutBakeSerial)
{
	check(IsInGameThread());
	const UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	if (!Baker || !Baker->IsBaking())
	{
		if (!bGAgentActivityBakeStarting)
		{
			return false;
		}
		// StartBake is mid-body: not yet IsBaking(), but already reading the stage.
		if (OutTakePath)
		{
			*OutTakePath = GAgentActivityStartingTakePath;
		}
		if (OutBakeSerial)
		{
			*OutBakeSerial = GAgentActivityBakeSerial;
		}
		return true;
	}
	if (OutTakePath)
	{
		*OutTakePath = Baker->GetActiveTakePath();
	}
	if (OutBakeSerial)
	{
		*OutBakeSerial = GAgentActivityBakeSerial;
	}
	return true;
}

TSharedRef<FTheatreAgentTurn, ESPMode::ThreadSafe> FTheatreAgentTurn::Begin(FName InSource)
{
	TheatreAgentActivity::BeginTurn(InSource);
	return MakeShareable(new FTheatreAgentTurn(InSource));
}

void FTheatreAgentTurn::End()
{
	// exchange, not load+store: two terminal paths racing (a `final` line and the request completing, or Stop and a
	// re-entrant completion) must close the turn once between them.
	if (!bEnded.exchange(true))
	{
		TheatreAgentActivity::EndTurn(Source);
	}
}

FTheatreAgentTurn::~FTheatreAgentTurn()
{
	// The backstop. Reaching here with the turn still open means an owner missed a terminal path; it is closed
	// anyway (a leaked turn blocks every bake for the rest of the session) but said out loud so the path gets fixed.
	if (!bEnded.load())
	{
		UE_LOG(LogTheatreAgentActivity, Warning, TEXT("Agent turn %s closed by its handle's destructor - a terminal path did not end it."),
			*Source.ToString());
		End();
	}
}
