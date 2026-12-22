// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// =====================================================================================
// FTheatreBlockingTieService - the data + viewport half of choreoGRAPH's ties (TheatreBlockingTies is the pure half).
//
// While choreoGRAPH is up (owned by FTheatreBlockingMode, Enter .. Exit) it keeps, for the cast's CHARACTERS:
//   - the take views of every chosen take that takes part in a dependency edge (UTheatreRouteTake::GetDependsOnPrims, either end), plus
//     any leader take such a view names - read with the existing query (TheatreRouteTakeReader::ReadTakeView = querylib.get_route_take),
//     ONE read per tick, cached per take by its projected input hash, and borrowed from the group service when it already holds a fresh
//     read. A character in no edge is never read (a crowd of untied extras costs nothing);
//   - the tie graph (links from the views' "Arrive with" syncs and attacker paired beats -> TheatreBlockingTies::ComputeGraph), with
//     stable colours;
//   - the viewport tie lines: one ULineBatchComponent (+ a text label per line) on a transient holder actor, rebuilt on a projection /
//     cast / focus / selection change, never per frame. Bright for the focused character's group and the group the Together selection
//     sits in; faint (thin, low alpha) for the others - hidden with `Theatre.Blocking.Ties.ShowFaint 0`; all hidden with
//     `Theatre.Blocking.Ties.Show 0`.
// Never writes. Game thread only.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"

#include "Blocking/TheatreRouteEdit.h"
#include "TheatreBlockingTies.h"

class AActor;
class ULineBatchComponent;
class UTheatreShots;

class FTheatreBlockingTieService
{
public:
	FTheatreBlockingTieService();
	~FTheatreBlockingTieService();

	/** The graph as of the last rebuild (empty until the first). */
	const TheatreBlockingTies::FTieGraph& GetGraph() const { return Graph; }
	/** Reads still queued or running: the Cast view says "reading ties..." while true. */
	bool IsReading() const { return ReadQueue.Num() > 0 || bReadInFlight; }
	/** One short line per take that could not be read (shown under the Ties list). */
	const TArray<FString>& GetReadProblems() const { return ReadProblems; }

	/** The graph or the reads changed. Broadcast from the tick. */
	FSimpleMulticastDelegate OnChanged;

	/** Re-derive (next tick): the cast, the projection or a chosen take changed. Cheap when nothing moved (cached reads). */
	void RequestRefresh();
	/** Redraw the lines only (focus / Together selection changed). */
	void RequestRedraw();
	/** Forget every cached read and re-read (console). */
	void ForceReread();

	/** Log the groups, colours, rows, lane labels, untied characters and pending reads (Theatre.Blocking.Ties.Dump). */
	void Dump() const;

	/** The cached take view of TakePath (any read the ties made: the tied takes and the takes they name), or null. */
	const FTheatreRouteTakeView* FindCachedView(const FString& TakePath) const;

	// ---- takedown contact marks (doc 95 "As built (tray layout + takedown setup)"; lead 2026-10-25: "getting the takedown location right.
	//      i had to use multiple tries") ----

	/** One planned Re-place / Place of an attacker's contact mark. */
	struct FContactFix
	{
		FString AttackerTake;
		FString AttackerName;
		FString MarkName;
		/** Horizontal cm the mark was off the takedown's spot (Re-place); < 0 for a Place. */
		double OffCm = -1.0;
		bool bPlace = false;
		/** Explicit take_path on every step (a batch may hold several attackers). */
		TArray<FTheatreRouteEditStep> Steps;
	};

	/**
	 * Plan the fix of AttackerTake's contact mark from a FRESH read + solve preview (UTheatreRouteGroupService::ReadAndPreviewTake): the
	 * take's tied attacker beat, TheatreBlockingPair::DecidePlace on it. Re-place (the attack is the last beat of the last, non-START mark)
	 * = place_route_pair_attacker on that mark - only when it is more than GContactStaleCm off with bOnlyIfStale; Place = remove the beat +
	 * place_route_pair_attacker (a new contact mark). False + OutWhyNot when there is nothing to do or it cannot be done (no tied attack,
	 * no prediction of the spot). Synchronous (~0.6 s); outside a transaction.
	 */
	static bool PlanContactFix(const FString& AttackerTake, bool bOnlyIfStale, FContactFix& Out, FString& OutWhyNot);

	/**
	 * Queue an automatic Re-place of AttackerTake's contact mark (after a tie, a side change): it runs once nothing is in flight and the
	 * edit that asked for it has landed, as ONE labelled undo step ("Re-place trailer_1 for the takedown (after the tie)"), logged; nothing
	 * is written when the mark is already on the spot. Why = the label's reason.
	 */
	void RequestContactReplace(const FString& AttackerTake, const FString& Why);

	/** Plan + submit now (console Theatre.Blocking.Pair.Replace, Play / Record): every take of AttackerTakes that needs it, ONE batch named
	 *  Label. Returns how many marks were fixed; OutLog = one line per take (fixed / why not). Synchronous; outside a transaction. */
	static int32 FixContactsNow(const TArray<FString>& AttackerTakes, bool bOnlyIfStale, const FString& Label, TArray<FString>& OutLog);

	/**
	 * The attacker's "Attack from" (lead: "tried to ask for a right side attack, it simply refused"): the side lives on the VICTIM's paired
	 * beat, so this rewrites THAT beat - pair_direction = Side, pair_entry stand, variant = the side's default standing catalogue entry - as
	 * ONE edit with the victim's explicit take_path, then RequestContactReplace for the attacker. False + OutWhat (the refusal) when the
	 * attacker has no tied attack, the side has no standing takedown, or it is already that side. Synchronous read; outside a transaction.
	 */
	static bool ChangeAttackSide(const FString& AttackerPrim, const FString& Side, FString& OutWhat);

	/**
	 * Doc 95 "As built (get-up)" (lead 2026-10-26: "go ahead, stays down as default."): the victim card's "after:" pill as a console twin -
	 * set_route_beat pair_after on the VICTIM's takedown beat ("getsUp" / "staysDown", the default being a clear), ONE edit with its explicit
	 * take_path, one Ctrl+Z. False + OutWhat when the character has no Route take, no takedown beat, or it already is that choice. A takedown
	 * that does not end in a ragdoll is NOT refused here (theatre_py's PAIR_AFTER_NOT_RAGDOLL says why on the card). Synchronous read.
	 */
	static bool SetVictimAfter(const FString& VictimPrim, bool bGetsUp, FString& OutWhat);

private:
	struct FCachedView
	{
		FTheatreRouteTakeView View;
		/** UTheatreRouteTake::GetInputHash when read; a different hash = re-read. */
		FString InputHash;
		/** Non-empty = the read failed (not retried on an unchanged hash). */
		FString Error;
	};

	bool Tick(float DeltaTime);
	/** Takedown contact marks are derived: lock their handles (UTheatreRouteEditService::SetMarkLock) - NewLocks = "<take>|<mark>" ->
	 *  reason; locks this service set earlier and no longer wants are released. */
	void ApplyLocks(const TMap<FString, FString>& NewLocks);
	void Rebuild();
	void ReadOne(const FString& TakePath);
	void BindShot(UTheatreShots* Shot);
	void DrawLines();
	void ClearLines();
	AActor* EnsureHolder();

	FTSTicker::FDelegateHandle TickHandle;
	TWeakObjectPtr<UTheatreShots> BoundShot;
	FDelegateHandle ProjectionHandle;
	FDelegateHandle ModeStateHandle;
	FDelegateHandle GroupChangedHandle;

	TMap<FString, FCachedView> Cache;
	TArray<FString> ReadQueue;
	bool bReadInFlight = false;
	bool bRefreshQueued = true;
	bool bRedrawQueued = false;
	bool bChanged = false;

	TheatreBlockingTies::FTieGraph Graph;
	TMap<FString, int32> ColourOf;
	TArray<FString> ReadProblems;
	/** The locks this service holds ("<take>|<mark>" -> reason). */
	TMap<FString, FString> HeldLocks;

	/** RequestContactReplace: attacker take -> why; run when nothing is in flight and PendingReplaceDue has passed. */
	TMap<FString, FString> PendingReplaces;
	double PendingReplaceDue = 0.0;
	bool bReplaceInFlight = false;
	/** The last draw inputs (flags, focus, Together), so an unchanged redraw request draws nothing. */
	FString LastDrawSig;
	/** The graph + read state last broadcast, so an unchanged rebuild neither rebuilds the Cast view nor redraws. */
	FString LastGraphSig;

	TWeakObjectPtr<AActor> Holder;
	TWeakObjectPtr<ULineBatchComponent> Lines;

	/** A deferred read (RunOutsideTransaction may queue it) checks this before touching the service: gone = the mode exited. */
	TSharedPtr<bool> AliveToken = MakeShared<bool>(true);
};
