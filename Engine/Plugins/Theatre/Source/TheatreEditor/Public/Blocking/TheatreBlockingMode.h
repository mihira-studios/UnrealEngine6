// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Delegates/Delegate.h"
#include "Blocking/TheatreShellPanelSnapshot.h"
#include "Blocking/TheatreRouteRow.h"
#include "Misc/FrameNumber.h"
#include "Math/Range.h"
#include "Widgets/SWidget.h"

#include "Templates/UniquePtr.h"

class AActor;
class FTheatreBlockingTieService;
class SWidget;
class UTheatreShots;

namespace TheatreRouteGroup
{
	/** Doc 129 "Loosen a group" (declared in Blocking/TheatreRouteGroup.h). */
	enum class ELoosenAction : uint8;
}

/** Why a Blocking mode ended. Only User/Shutdown restore nothing special; see FTheatreBlockingMode::ExitInternal. */
enum class ETheatreBlockingExitReason : uint8
{
	/** Close button or Esc. */
	User,
	/** The Camera Console opened: Camera and Blocking are mutually exclusive (66 §9A.2). */
	CameraTookOver,
	/** The current shot was unloaded or replaced under the mode. */
	ShotChanged,
	/** Module shutdown. */
	Shutdown,
};

/** What a prim pick (FTheatreBlockingMode::ArmPrimPick) resolves a viewport click to. */
enum class ETheatrePrimPickKind : uint8
{
	/** A traversal obstacle: a prop / foliage slot, or the environment piece clicked (ResolveObstaclePrimPath). */
	Obstacle,
	/** What a camera looks at: a character or prop slot; cameras refused (ResolveAimTargetPrimPath). */
	AimTarget,
};

/** What a Shift-click on a character in the viewport does to the characters selected together (doc 94 15.10 slice 9). */
enum class ETheatreBlockingViewportToggle : uint8
{
	/** Nothing: no Shift, a pick / placement armed (one click tool at a time, 15.9 R10), or not a stage prim (e.g. a mark handle). */
	None,
	/** Ticked: it joins the characters selected together. */
	Added,
	/** Unticked: it leaves them (the leader rule applies). */
	Removed,
	/** A character of the stage that is not in the cast: nothing changes (MY call: Shift-click never adds to the cast - + Add does). */
	NotInCast,
	/** A prop or a camera: rows are characters only in v1 (doc 94 15.5). */
	NotCharacter,
};

/**
 * UI state of the Blocking mode (doc 66 §9A.3 "FBlockingShellState"): the cast, which tab is selected and whether the
 * tray is collapsed. UI state, NOT a data model - nothing here is written to USD (Q12), and islands stay derived
 * (65-R4), never read from the cast.
 *
 * Doc 94 15.10 slice 1, "Several characters selected": the characters directed together (the Cast view's ticked lanes), their
 * leader, the row sync choice and the row spacing. Still UI state: the only stored tie between characters is "Arrive with" on the
 * followers' marks (lead 2026-10-24 ruling 3, "no lasting group/link"). The UI never says "group" (15.2: a group is an island).
 * Rules (the mutators below keep them; FTheatreBlockingMode persists per user per shot like the cast):
 *   - SelectedGroup is a subset of CastPrims, each prim once, in the order ticked;
 *   - the leader is always a member (empty only when SelectedGroup is empty); the first ticked is the default (15.3);
 *   - removing the leader picks the next member (the one ticked after it; the first when it was the last);
 *   - one member is not a group (IsGroup): it is kept so a second tick makes one, but nothing acts on it as a group.
 */
struct FTheatreBlockingShellState
{
	/** Prim paths of the cast members (slot prims, e.g. /world/sc_01/chr/manny1), in the order they were added. */
	TArray<FString> CastPrims;

	/** Selected tab: empty = the Scene tab, otherwise one of CastPrims. */
	FString SelectedTab;

	/**
	 * The FOCUSED character (lead 2026-10-25, ties): whose ties the viewport draws bright and whose lane the Cast view marks. Set at Enter
	 * (the selection's character, else the first character with a take), by opening a character's tab, by clicking a character or one of
	 * its mark handles in the viewport, and by a takedown row of the Ties list. Empty = none. One of CastPrims. Not persisted (MY call).
	 */
	FString FocusedPrim;

	bool bTrayCollapsed = false;

	/** The characters selected together (a subset of CastPrims), in the order ticked. Use the mutators; IsGroup = two or more. */
	TArray<FString> SelectedGroup;

	/** The leader: one of SelectedGroup, empty only when it is empty (ruling 2: picked in the tray). */
	FString GroupLeader;

	/** Which row marks the followers sync (ruling 4; default every mark, the main agent's call). */
	TheatreRouteRow::ESyncPolicy SyncPolicy = TheatreRouteRow::ESyncPolicy::EveryMark;

	/** Row spacing between centres, cm (ruling 1; default 100). Always > 0. */
	double RowSpacingCm = TheatreRouteRow::GDefaultSpacingCm;

	/**
	 * Doc 129: the Cast view's "Show all" toggle. False (default): with two or more characters together the Cast view lists ONLY them
	 * (leader first, then the order ticked); true: the whole cast, as before. UI only - not persisted, like FocusedPrim.
	 */
	bool bCastShowAll = false;

	/** Two or more selected: the group tools apply. */
	bool IsGroup() const { return SelectedGroup.Num() >= 2; }

	/** GroupLeader when IsGroup, else empty (one member is not a group). */
	FString GetLeaderIfGroup() const { return IsGroup() ? GroupLeader : FString(); }

	/** Tick a cast member. False: empty, not in the cast, or already selected. The first one ticked becomes the leader. */
	bool AddGroupMember(const FString& PrimPath);

	/** Untick. False when not selected. Removing the leader picks the next member. */
	bool RemoveGroupMember(const FString& PrimPath);

	/** False (nothing changes) unless PrimPath is selected. */
	bool SetGroupLeader(const FString& PrimPath);

	/** False when there was nothing to clear. */
	bool ClearGroup();

	/** False (nothing changes) for a spacing that is not finite and > 0. */
	bool SetRowSpacingCm(double SpacingCm);

	/**
	 * Re-establish every rule after the cast changed or persisted values were loaded: drops empty / duplicate / non-cast members
	 * (through RemoveGroupMember, so the leader rule applies), and a leader that is not a member becomes the first member. A spacing
	 * that is not finite and > 0 returns to the default. True when anything changed.
	 */
	bool NormalizeGroup();

	/**
	 * Doc 94 15.10 slice 9: what a viewport Shift-click on SlotPrim (the clicked actor's cast slot prim, FTheatreBlockingMode::
	 * ResolveSlotPrimPath; empty = not a stage prim) does. Pure: decides, changes nothing. Off (None) without Shift and while any pick or
	 * placement is armed (bClickToolArmed). A character is a slot under a `chr` segment.
	 */
	ETheatreBlockingViewportToggle DecideViewportToggle(const FString& SlotPrim, bool bShiftDown, bool bClickToolArmed) const;
};

/** Builds the tray's actor-tab body for one cast member. Bound by C5; unbound = the placeholder. */
DECLARE_DELEGATE_RetVal_OneParam(TSharedRef<SWidget>, FTheatreBlockingActorTabBuilder, const FString& /*CastPrimPath*/);

DECLARE_MULTICAST_DELEGATE(FTheatreBlockingModeEvent);

/**
 * The Blocking mode shell (doc 74 B1-B6, 66 §9A, build plan C4). Pure editor UI: it hides the Outliner and the
 * bottom dock, mounts one bottom dock panel (`TheatreBlocking`: tray on top, the promoted
 * SCameraConsoleTimelineBar underneath) and a top bar (mode badge, shot, Close), and puts everything back on exit.
 *
 * There is no mode switch (Q14 ruled): it is entered from the viewport toolbar's Blocking button (or the
 * `Theatre.Blocking.Enter` console command) and left with the top bar's Close button or Esc.
 *
 * This class owns the mode's lifecycle, snapshot/restore, cast, Esc routing and viewport pick. It has no access to
 * Route-take data: the tray's actor tab (marks row, leg pills, details panel) is C5's and plugs in through
 * ActorTabBuilder.
 *
 * Game thread only. One instance, owned by FTheatreEditorModule (Get() is null outside Theatre.exe's lifetime).
 */
class THEATREEDITOR_API FTheatreBlockingMode
{
public:
	/** Module-supplied queries this class needs and must not own (they live on FTheatreEditorModule). */
	struct FHost
	{
		TFunction<bool()> IsTimelinePanelRegistered;
		TFunction<bool()> IsShotDesignMode;
		/** Shot Design's scene view (no shot open); Blocking needs an open shot. */
		TFunction<bool()> IsSceneViewActive;
	};

	explicit FTheatreBlockingMode(FHost InHost);
	~FTheatreBlockingMode();

	/** The module's instance, or nullptr when not constructed. */
	static FTheatreBlockingMode* Get();
	/** True while the mode is up. Safe from any lambda (null-checks the instance). */
	static bool IsActive();

	// --- Lifecycle ----------------------------------------------------------------------------------------

	/** Why Enter would be refused right now, or an empty text when it would succeed. */
	FText GetEnterBlockedReason() const;
	bool CanEnter() const { return GetEnterBlockedReason().IsEmpty(); }

	/** Enter the mode. Refuses (toast + false) when GetEnterBlockedReason is non-empty. */
	bool Enter();

	/**
	 * Leave the mode on the next frame. UI-initiated exits (Close button, Esc) go through this rather than tearing
	 * the dock panel down from inside its own button click. Idempotent while one is pending.
	 */
	void RequestExit(ETheatreBlockingExitReason Reason = ETheatreBlockingExitReason::User);

	/** Leave the mode now. No-op when not active. Prefer RequestExit from widget callbacks. */
	void Exit(ETheatreBlockingExitReason Reason = ETheatreBlockingExitReason::User);

	/**
	 * The mode coordinator's poll hook (called from FTheatreEditorModule::TickConsoleVisibilityCoordination, ~10 Hz):
	 * ends the mode when the Camera Console opens or the shot it was entered on is gone.
	 */
	void CoordinatorTick(bool bCameraConsoleOpen);

	// --- Esc ------------------------------------------------------------------------------------------------

	/**
	 * Register a cancellable viewport/tray gesture (drag-to-meet, socket placement, mark drag, an open popup...).
	 * Esc calls the scopes most-recent-first; the first to return true (it cancelled something) consumes the key and
	 * the mode stays up. Returns an id for PopEscapeScope. C5/C6 gestures register here.
	 */
	uint32 PushEscapeScope(TFunction<bool()> TryCancel);
	void PopEscapeScope(uint32 ScopeId);

	/**
	 * The Esc key while the mode is active. Precedence (66 §9A.2): a registered gesture cancels first; else a press in
	 * progress (a drag) is swallowed so Esc during a drag can never discard the mode; else viewport pick mode ends;
	 * else an open cast picker closes; only then does Esc exit the mode.
	 */
	void HandleEscape();

	// --- Cast / tabs (UI state, Q12) --------------------------------------------------------------------------

	const FTheatreBlockingShellState& GetState() const { return State; }
	const TArray<FString>& GetCast() const { return State.CastPrims; }
	bool IsInCast(const FString& PrimPath) const { return State.CastPrims.Contains(PrimPath); }

	/** Add a slot prim to the cast (persists per user per shot). False if already present or protected. */
	bool AddToCast(const FString& PrimPath);
	void RemoveFromCast(const FString& PrimPath);

	/** The current shot's prims that are not yet in the cast: UTheatreShots::ShotPrims (character + camera slots) plus every prim with a
	 *  Route take on the stage, minus the scene camera. Props with no take are reached by Pick in viewport. */
	TArray<FString> GetCastCandidates() const;

	/** Opening a character's tab also focuses it (FTheatreBlockingShellState::FocusedPrim); the Cast tab (empty) keeps the focus. */
	void SetSelectedTab(const FString& PrimPathOrEmptyForScene);
	void SetTrayCollapsed(bool bCollapsed);

	/** Focus a cast member (empty = none). Broadcasts OnStateChanged only when it changed. Never changes the tab. */
	void SetFocusedPrim(const FString& PrimPath);

	/** The ties between the cast's characters (graph, colours, viewport lines). Null while the mode is not active. */
	FTheatreBlockingTieService* GetTieService() { return TieService.Get(); }
	const FTheatreBlockingTieService* GetTieService() const { return TieService.Get(); }

	/**
	 * A Ties-list row clicked (GroupIndex into the tie graph's groups): a set with an "Arrive with" becomes exactly the Together selection,
	 * its root leader leading and focused; a takedown pair only focuses its attacker. False (nothing changes) for a bad index / no ties.
	 * OutWhat = what was done, for the log. Console twin: Theatre.Blocking.Ties.Select <row, 1-based>.
	 */
	bool ApplyTieRow(int32 GroupIndex, FString& OutWhat);

	/** How the cast was seeded at the last Enter, one line per member with why ("take, remembered, selected") - Theatre.Blocking.Cast.Dump. */
	const TArray<FString>& GetCastSeedReport() const { return CastSeedReport; }

	// --- Several characters selected (doc 94 15.10 slice 1; UI state, persisted per user per shot like the cast) -------------------
	// Each applies the FTheatreBlockingShellState rule, persists and broadcasts OnStateChanged only when something changed.

	bool AddToGroup(const FString& PrimPath);
	void RemoveFromGroup(const FString& PrimPath);
	void ClearGroup();
	bool SetGroupLeader(const FString& PrimPath);
	void SetSyncPolicy(TheatreRouteRow::ESyncPolicy Policy);
	bool SetRowSpacingCm(double SpacingCm);

	/** Doc 129: the Cast view's "Show all" toggle (UI only, not persisted). Broadcasts OnStateChanged only when it changed. */
	void SetCastShowAll(bool bShowAll);

	/**
	 * Doc 129 "Loosen a group": one press of Loosen / more / less / clear on the characters selected together (leader = the shell's
	 * GroupLeader). ONE group-service batch = one Ctrl+Z; a plain Loosen then switches SyncPolicy to "stops" (the batch's row sync
	 * already applied it; ratified: clear does NOT revert it). False = refused whole (a toast + the service's refusal say why).
	 * Console twin: Theatre.Blocking.Group.Loosen [more|less|clear].
	 */
	bool LoosenGroup(TheatreRouteGroup::ELoosenAction Action);

	/** Short display name for a prim path (its last segment). */
	static FString GetPrimDisplayName(const FString& PrimPath);

	/**
	 * Maps any prim path to its cast slot prim: the child of the first `chr` / `prp` / `cameras` segment
	 * (/world/s/chr/manny1/root/mesh -> /world/s/chr/manny1). Empty when the path is under none of them.
	 */
	static FString ResolveSlotPrimPath(const FString& AnyPrimPath);

	// --- Viewport pick (B3) ------------------------------------------------------------------------------------

	/**
	 * Arm / disarm click-to-pick. Armed, a viewport click that selects a stage actor (Theatre.exe selects through hit
	 * proxies, so NoCollision handles and USD-generated components resolve like any other click, 66 §9A.6) adds
	 * that actor's slot prim to the cast instead of leaving the selection changed. Stays armed until Esc or the
	 * button is toggled off.
	 */
	void SetPickArmed(bool bArmed);
	bool IsPickArmed() const { return bPickArmed; }

	/**
	 * Arm the same click-to-pick for ONE prim instead of a cast add (the actor tab's Pass by / Arrive by obstacle pick): the next viewport
	 * click that resolves to an obstacle prim calls OnPicked with its path and disarms. A prop / foliage click resolves to its
	 * slot prim (the whole placed asset is the obstacle); an environment click keeps the most specific prim clicked (one piece
	 * of an assembled set); characters, cameras and anything else are refused with a toast and the pick stays armed. Esc, mode
	 * exit or turning picking off cancels it without calling OnPicked. Tag identifies the request for the UI (e.g. which mark
	 * card shows "picking..."). Replaces an earlier prim pick. False when the mode is not active.
	 * Validate (optional): runs on the resolved path before OnPicked; false = refused - its OutRefusal is toasted and the pick stays
	 * armed (the obstacle pick refuses ground / building-scale prims this way).
	 * Kind: what a click resolves to. Obstacle (the default, above) = ResolveObstaclePrimPath; AimTarget (a camera mark's "Look at...")
	 * = ResolveAimTargetPrimPath - a character or prop slot, cameras and everything else refused with the aim pick's own toast.
	 */
	bool ArmPrimPick(const FText& Prompt, const FString& Tag, TFunction<void(const FString& /*PrimPath*/)> OnPicked,
		TFunction<bool(const FString& /*PrimPath*/, FText& /*OutRefusal*/)> Validate = nullptr,
		ETheatrePrimPickKind Kind = ETheatrePrimPickKind::Obstacle);
	/**
	 * 2026-11-11 ("Pick the seat"): where the click that completed the LAST prim pick hit the picked prim (UE world), read under the
	 * cursor when the pick completed - the first hit along the cursor ray whose prim resolves to the picked one. Unset when nothing
	 * along the ray belongs to it (or no viewport). Valid inside OnPicked and until the next pick completes.
	 */
	const TOptional<FVector>& GetLastPrimPickHit() const { return LastPrimPickHit; }
	/** A prim pick (ArmPrimPick) is armed, rather than the cast pick. */
	bool IsPrimPickArmed() const { return bPickArmed && PrimPickHandler != nullptr; }
	/** The armed prim pick's Tag; empty when none is armed. */
	FString GetPrimPickTag() const { return IsPrimPickArmed() ? PrimPickTag : FString(); }
	/** What the tray header says while a pick is armed. */
	FText GetPickStatusText() const;

	/**
	 * Maps a clicked prim path to the obstacle it stands for (see ArmPrimPick): /world/s/prp/box/geo/mesh -> /world/s/prp/box,
	 * /world/s/env/street/wall_03 -> itself; empty for characters, cameras or anything outside prp / fol / env.
	 */
	static FString ResolveObstaclePrimPath(const FString& AnyPrimPath);

	/**
	 * Maps a clicked prim path to what a camera can look at (ArmPrimPick's AimTarget kind): /world/s/chr/hero/geo/body -> /world/s/chr/hero,
	 * /world/s/prp/box/geo/mesh -> /world/s/prp/box; empty for cameras, foliage, environment or anything else.
	 */
	static FString ResolveAimTargetPrimPath(const FString& AnyPrimPath);

	/** Set by the tray while its cast picker popup is open, so Esc closes it before exiting the mode. */
	void SetCastPickerOpen(bool bOpen) { bCastPickerOpen = bOpen; }
	bool IsCastPickerOpen() const { return bCastPickerOpen; }

	// --- Extension points for C5 -------------------------------------------------------------------------------

	/** C5: builds the tray body for a cast member's tab. Unbound = a clearly-labelled placeholder. */
	FTheatreBlockingActorTabBuilder ActorTabBuilder;

	/**
	 * C5: the tray header's action cluster (status, + Mark, Bake / Sim island) for the selected tab (empty prim path =
	 * the Scene tab). Same signature as ActorTabBuilder. Unbound = the cluster is empty.
	 */
	FTheatreBlockingActorTabBuilder HeaderActionsBuilder;

	/** C5: the bar's Record button (Record = Bake in Blocking, Q13). Unbound = a "not wired yet" toast. */
	FSimpleDelegate OnRecordRequested;

	FTheatreBlockingModeEvent OnEntered;
	/** Fires at the START of Exit, before anything is torn down: C5 cancels a running bake/island sim here. */
	FTheatreBlockingModeEvent OnExiting;
	/** Cast, tab or collapse state changed (the tray refreshes from this). */
	FTheatreBlockingModeEvent OnStateChanged;

	/** The dock panel id (ITheatreViewportService::RegisterDockPanel). */
	static const FName DockPanelId;

private:
	struct FEscapeScope
	{
		uint32 Id = 0;
		TFunction<bool()> TryCancel;
	};

	void ExitInternal(ETheatreBlockingExitReason Reason);

	// Snapshot / restore
	void SnapshotSelectionAndView();
	void RestoreSelection();
	static void ApplySelection(const TArray<TWeakObjectPtr<AActor>>& Actors);

	// Stage / prim resolution
	static class AUsdStageActor* FindStageActor();
	static FString ActorToSlotPrimPath(AActor* Actor, class AUsdStageActor* StageActor);
	/** The most specific stage prim an actor was generated from (walking up its attach chain); empty if none. */
	static FString ActorToPrimPath(AActor* Actor, class AUsdStageActor* StageActor);
	UTheatreShots* GetCurrentShot() const;
	FString GetShotKey() const;

	// Cast persistence (per user, per shot; a dedicated Saved/Config ini so EditorPerProjectUserSettings is never
	// rewritten - see FTheatreEditorModule::DisableEnginePackageAutoSave)
	static FString GetCastIniPath();
	TArray<FString> LoadPersistedCast() const;
	void PersistCast() const;
	void SeedCast();
	/** The group fields (members, leader, sync choice, spacing), same file and shot key as the cast, one section each. */
	void LoadPersistedGroup();
	void PersistGroup() const;
	void NotifyStateChanged();

	// Widgets
	void MountWidgets();
	void UnmountWidgets();

	// Doc 94 slice 9: Shift-click a character in the viewport = toggle it among the characters selected together.
	void OnSelectionChangedForGroup(UObject* NewSelection);
	bool ProcessGroupShiftClick(float DeltaTime);
	void StopGroupShiftClickListening();

	// Pick
	void OnEditorSelectionChanged(UObject* NewSelection);
	bool ProcessPendingPick(float DeltaTime);
	/** Start listening for the pick click (shared by the cast pick and the prim pick). */
	void BeginPickListening(const FText& Toast);
	void ClearPrimPick();

	FHost Host;
	bool bActive = false;
	bool bExitPending = false;
	ETheatreBlockingExitReason PendingExitReason = ETheatreBlockingExitReason::User;
	FTSTicker::FDelegateHandle PendingExitHandle;

	FTheatreBlockingShellState State;
	TWeakObjectPtr<UTheatreShots> ShotAtEnter;

	// Enter snapshot (66 §9A.2): panels, selection, view range.
	FTheatreShellPanelSnapshot PanelSnapshot;
	TArray<TWeakObjectPtr<AActor>> SelectionAtEnter;
	FFrameNumberRange ViewRangeAtEnter;
	bool bViewRangeSnapshotted = false;

	TArray<FEscapeScope> EscapeScopes;
	uint32 NextEscapeScopeId = 1;

	bool bPickArmed = false;
	bool bCastPickerOpen = false;
	bool bPickRestoringSelection = false;
	bool bPickPending = false;
	FDelegateHandle SelectionChangedHandle;
	FTSTicker::FDelegateHandle PendingPickHandle;
	TArray<TWeakObjectPtr<AActor>> SelectionAtPickArm;
	/** Set while a prim pick (ArmPrimPick) is armed; null = the cast pick. */
	TFunction<void(const FString&)> PrimPickHandler;
	/** ArmPrimPick's optional Validate; null = every resolved obstacle prim is accepted. */
	TFunction<bool(const FString&, FText&)> PrimPickValidator;
	/** ArmPrimPick's Kind: which resolver a click goes through. */
	ETheatrePrimPickKind PrimPickKind = ETheatrePrimPickKind::Obstacle;
	/** GetLastPrimPickHit's value: set just before a prim pick's OnPicked runs. */
	TOptional<FVector> LastPrimPickHit;
	FString PrimPickTag;
	FText PrimPickPrompt;

	/** Slice 9: listening for Shift-clicks while the mode is up (Enter .. Exit). */
	FDelegateHandle GroupSelectHandle;
	FTSTicker::FDelegateHandle GroupSelectTickHandle;
	/** The editor selection before the click being processed: what a Shift-click toggle puts back, and what "newly clicked" is told from. */
	TArray<TWeakObjectPtr<AActor>> GroupSelectBaseline;
	/** Shift / a click tool, as they were when the click's selection change fired (read then, not a tick later). */
	bool bGroupShiftAtClick = false;
	bool bGroupToolArmedAtClick = false;
	bool bGroupRestoringSelection = false;

	TSharedPtr<SWidget> TopBarWidget;
	TSharedPtr<SWidget> DockWidget;

	/** Ties (Enter .. Exit). */
	TUniquePtr<FTheatreBlockingTieService> TieService;
	/** SeedCast's log lines, kept for Theatre.Blocking.Cast.Dump. */
	TArray<FString> CastSeedReport;
	/** Viewport focus: a plain click (no Shift, no click tool armed) on a cast character or one of its mark handles focuses it. */
	void FocusFromViewportClick(const TArray<TWeakObjectPtr<AActor>>& NewlyClicked);

	static FTheatreBlockingMode* Instance;
};
