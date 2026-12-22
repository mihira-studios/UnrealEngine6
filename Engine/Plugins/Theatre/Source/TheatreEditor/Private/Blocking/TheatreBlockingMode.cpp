// Copyright Mihira Visual Labs Pvt Ltd.

#include "Blocking/TheatreBlockingMode.h"

#include "STheatreBlockingDock.h"
#include "STheatreBlockingTopBar.h"
#include "TheatreBlockingTies.h"
#include "TheatreBlockingTieService.h"

#include "Editor.h"
#include "EditorViewportClient.h"
#include "LevelEditorViewport.h"
#include "Engine/World.h"
#include "CollisionQueryParams.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "Selection.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "USDStageActor.h"

#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBox.h"

#include "ITheatreViewportService.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Blocking/TheatreRouteGroup.h"
#include "Actors/TheatreGhostActor.h"
#include "TheatreSceneCamera.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreScene.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STheatreToast.h"
#include "TheatreCameraConsoleModule.h"

#define LOCTEXT_NAMESPACE "TheatreBlockingMode"

FTheatreBlockingMode* FTheatreBlockingMode::Instance = nullptr;
const FName FTheatreBlockingMode::DockPanelId(TEXT("TheatreBlocking"));

namespace
{
	// The one section of Saved/Config/TheatreBlockingCast.ini; one key per shot.
	const TCHAR* BlockingCastIniSection = TEXT("TheatreBlockingCast");
	// Doc 94 slice 1: the characters selected together, their leader, the row sync choice and spacing - same file, same shot key,
	// one section each (as the cast).
	const TCHAR* BlockingGroupIniSection = TEXT("TheatreBlockingGroup");
	const TCHAR* BlockingGroupLeaderIniSection = TEXT("TheatreBlockingGroupLeader");
	const TCHAR* BlockingRowSyncIniSection = TEXT("TheatreBlockingRowSync");
	const TCHAR* BlockingRowSpacingIniSection = TEXT("TheatreBlockingRowSpacing");

	UTheatreTimeline* BlockingGetTimelineSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	}

	void BlockingCollectSelectedActors(TArray<TWeakObjectPtr<AActor>>& Out)
	{
		Out.Reset();
		if (!GEditor)
		{
			return;
		}
		if (USelection* Selected = GEditor->GetSelectedActors())
		{
			for (FSelectionIterator It(*Selected); It; ++It)
			{
				if (AActor* Actor = Cast<AActor>(*It))
				{
					Out.Add(Actor);
				}
			}
		}
	}
}

/** Doc 94 slice 4: hand the characters selected together to the group service (the cast reaches the clearance service the same way). */
static void BlockingPushGroup(const FTheatreBlockingShellState& State, bool bActive)
{
	UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	if (!Group)
	{
		return;
	}
	if (!bActive)
	{
		Group->ClearGroup();
		return;
	}
	FTheatreRouteGroupSelection Selection;
	Selection.Members = State.SelectedGroup;
	Selection.Leader = State.GroupLeader;
	Selection.Policy = State.SyncPolicy;
	Selection.SpacingCm = State.RowSpacingCm;
	Group->SetGroup(Selection);
}

/** A cast prim from a console word: a full prim path, or its last segment (case-insensitive). Empty = not in the cast. */
static FString BlockingResolveCastWord(const FTheatreBlockingMode& Mode, const FString& Word)
{
	for (const FString& Prim : Mode.GetCast())
	{
		if (Prim == Word || FPaths::GetCleanFilename(Prim).Equals(Word, ESearchCase::IgnoreCase))
		{
			return Prim;
		}
	}
	return FString();
}

/** The active mode or a log line saying why not. */
static FTheatreBlockingMode* BlockingActiveModeForConsole()
{
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Mode || !FTheatreBlockingMode::IsActive())
	{
		UE_LOG(LogTemp, Warning, TEXT("[blocking] group: enter choreoGRAPH first (Theatre.Blocking.Enter)."));
		return nullptr;
	}
	return Mode;
}

// Doc 94 slice 4: the group from the console until the Cast view (slice 5) gives it a UI.
static FAutoConsoleCommand GTheatreBlockingGroupSetCmd(
	TEXT("Theatre.Blocking.Group.Set"),
	TEXT("Select characters together: Theatre.Blocking.Group.Set <name|prim|all> ... (clears first; the first named leads; names = a cast prim's last segment)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode)
		{
			return;
		}
		TArray<FString> Prims;
		for (const FString& Arg : Args)
		{
			if (Arg.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				for (const FString& Prim : Mode->GetCast())
				{
					Prims.AddUnique(Prim);
				}
				continue;
			}
			const FString Prim = BlockingResolveCastWord(*Mode, Arg);
			if (Prim.IsEmpty())
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] group: '%s' is not in the cast - nothing changed."), *Arg);
				return;
			}
			Prims.AddUnique(Prim);
		}
		Mode->ClearGroup();
		for (const FString& Prim : Prims)
		{
			Mode->AddToGroup(Prim);
		}
		if (Prims.Num() > 0)
		{
			Mode->SetGroupLeader(Prims[0]);
		}
		UE_LOG(LogTemp, Display, TEXT("[blocking] group: %d selected together, leader %s"), Mode->GetState().SelectedGroup.Num(),
			*Mode->GetState().GroupLeader);
	}));

static FAutoConsoleCommand GTheatreBlockingGroupClearCmd(
	TEXT("Theatre.Blocking.Group.Clear"),
	TEXT("Clear the characters selected together."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (FTheatreBlockingMode* Mode = BlockingActiveModeForConsole())
		{
			Mode->ClearGroup();
			UE_LOG(LogTemp, Display, TEXT("[blocking] group: cleared"));
		}
	}));

static FAutoConsoleCommand GTheatreBlockingGroupLeaderCmd(
	TEXT("Theatre.Blocking.Group.Leader"),
	TEXT("Pick the group's leader: Theatre.Blocking.Group.Leader <name|prim> (must be selected together already)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode || Args.Num() != 1)
		{
			return;
		}
		const FString Prim = BlockingResolveCastWord(*Mode, Args[0]);
		const bool bOk = !Prim.IsEmpty() && Mode->SetGroupLeader(Prim);
		UE_LOG(LogTemp, Display, TEXT("[blocking] group: leader %s%s"), *Mode->GetState().GroupLeader,
			bOk ? TEXT("") : TEXT(" (unchanged: not one of the characters selected together)"));
	}));

static FAutoConsoleCommand GTheatreBlockingGroupSyncCmd(
	TEXT("Theatre.Blocking.Group.Sync"),
	TEXT("The row's Arrive with choice: Theatre.Blocking.Group.Sync every|stops."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		TheatreRouteRow::ESyncPolicy Policy;
		if (!Mode || Args.Num() != 1 || !TheatreRouteRow::TryParseSyncPolicy(Args[0], Policy))
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] group: usage Theatre.Blocking.Group.Sync every|stops"));
			return;
		}
		Mode->SetSyncPolicy(Policy);
		UE_LOG(LogTemp, Display, TEXT("[blocking] group: sync %s"), TheatreRouteRow::LexToString(Policy));
	}));

static FAutoConsoleCommand GTheatreBlockingGroupSpacingCmd(
	TEXT("Theatre.Blocking.Group.Spacing"),
	TEXT("The row's spacing: Theatre.Blocking.Group.Spacing <cm> (> 0)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode || Args.Num() != 1 || !Mode->SetRowSpacingCm(FCString::Atod(*Args[0])))
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] group: usage Theatre.Blocking.Group.Spacing <cm>, cm > 0"));
			return;
		}
		UE_LOG(LogTemp, Display, TEXT("[blocking] group: spacing %.1f cm"), Mode->GetState().RowSpacingCm);
	}));

// Ties + cast on open (lead 2026-10-25): unattended checks.
static FAutoConsoleCommand GTheatreBlockingCastDumpCmd(
	TEXT("Theatre.Blocking.Cast.Dump"),
	TEXT("choreoGRAPH (must be open): log how the cast was seeded at Enter (each member and why: take / remembered / selected) and the cast, tab and focus now."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode)
		{
			return;
		}
		for (const FString& Line : Mode->GetCastSeedReport())
		{
			UE_LOG(LogTemp, Display, TEXT("[blocking] %s"), *Line);
		}
		const FTheatreBlockingShellState& S = Mode->GetState();
		UE_LOG(LogTemp, Display, TEXT("[blocking] cast now: [%s]; tab %s; focus %s"),
			*FString::JoinBy(S.CastPrims, TEXT(", "), [](const FString& P) { return FTheatreBlockingMode::GetPrimDisplayName(P); }),
			S.SelectedTab.IsEmpty() ? TEXT("Cast") : *FTheatreBlockingMode::GetPrimDisplayName(S.SelectedTab),
			S.FocusedPrim.IsEmpty() ? TEXT("none") : *FTheatreBlockingMode::GetPrimDisplayName(S.FocusedPrim));
	}));

static FAutoConsoleCommand GTheatreBlockingFocusCmd(
	TEXT("Theatre.Blocking.Focus"),
	TEXT("choreoGRAPH (must be open): focus a cast character (its ties draw bright): Theatre.Blocking.Focus <name|prim> ('none' clears)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode || Args.Num() != 1)
		{
			return;
		}
		const FString Prim = Args[0].Equals(TEXT("none"), ESearchCase::IgnoreCase) ? FString() : BlockingResolveCastWord(*Mode, Args[0]);
		if (Prim.IsEmpty() && !Args[0].Equals(TEXT("none"), ESearchCase::IgnoreCase))
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] focus: '%s' is not in the cast - nothing changed."), *Args[0]);
			return;
		}
		Mode->SetFocusedPrim(Prim);
		UE_LOG(LogTemp, Display, TEXT("[blocking] focus %s"), Prim.IsEmpty() ? TEXT("none") : *FTheatreBlockingMode::GetPrimDisplayName(Prim));
	}));

// Main agent 2026-10-25: open a tray tab from the console (unattended layout screenshots), same as clicking its chip.
static FAutoConsoleCommand GTheatreBlockingTabCmd(
	TEXT("Theatre.Blocking.Tab"),
	TEXT("choreoGRAPH (must be open): open a tray tab, as clicking its chip: Theatre.Blocking.Tab <name|prim|cast>."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode || Args.Num() != 1)
		{
			return;
		}
		const bool bCast = Args[0].Equals(TEXT("cast"), ESearchCase::IgnoreCase);
		const FString Prim = bCast ? FString() : BlockingResolveCastWord(*Mode, Args[0]);
		if (!bCast && Prim.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] tab: '%s' is not in the cast - nothing changed."), *Args[0]);
			return;
		}
		Mode->SetSelectedTab(Prim);
		UE_LOG(LogTemp, Display, TEXT("[blocking] tab %s"), bCast ? TEXT("Cast") : *FTheatreBlockingMode::GetPrimDisplayName(Prim));
	}));

// Props are never seeded into the cast on Enter (characters only), so an unattended prop check adds its prop first, as the + picker does.
static FAutoConsoleCommand GTheatreBlockingCastAddCmd(
	TEXT("Theatre.Blocking.Cast.Add"),
	TEXT("choreoGRAPH (must be open): add a prim to the cast, as the + picker does: Theatre.Blocking.Cast.Add <full prim path>. Then Theatre.Blocking.Tab <name>."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode || Args.Num() != 1)
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] cast add: usage Theatre.Blocking.Cast.Add </world/scope/prp/name>"));
			return;
		}
		const bool bAdded = Mode->AddToCast(Args[0]);
		UE_LOG(LogTemp, Display, TEXT("[blocking] cast add %s: %s; cast now %d"), *Args[0], bAdded ? TEXT("added") : TEXT("not added (already there, or refused)"), Mode->GetCast().Num());
	}));

static FAutoConsoleCommand GTheatreBlockingTiesSelectCmd(
	TEXT("Theatre.Blocking.Ties.Select"),
	TEXT("choreoGRAPH (must be open): what clicking a Ties-list row does: Theatre.Blocking.Ties.Select <row> (1-based, as Theatre.Blocking.Ties.Dump numbers them)."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FTheatreBlockingMode* Mode = BlockingActiveModeForConsole();
		if (!Mode || Args.Num() != 1 || !Args[0].IsNumeric())
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] ties: usage Theatre.Blocking.Ties.Select <row>"));
			return;
		}
		FString What;
		const bool bOk = Mode->ApplyTieRow(FCString::Atoi(*Args[0]) - 1, What);
		UE_LOG(LogTemp, Display, TEXT("[blocking] ties: row %s -> %s"), *Args[0], bOk ? *What : TEXT("no such row (nothing changed)"));
	}));

static FAutoConsoleCommand GTheatreBlockingEnterCmd(
	TEXT("Theatre.Blocking.Enter"),
	TEXT("Enter choreoGRAPH (needs Shot Design with a shot open). Same as the viewport toolbar's choreoGRAPH button."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			Mode->Enter();
		}
	}));

static FAutoConsoleCommand GTheatreBlockingExitCmd(
	TEXT("Theatre.Blocking.Exit"),
	TEXT("Leave choreoGRAPH (same as the top bar's Close button / Esc)."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			Mode->RequestExit();
		}
	}));

FTheatreBlockingMode::FTheatreBlockingMode(FHost InHost)
	: Host(MoveTemp(InHost))
{
	Instance = this;
}

FTheatreBlockingMode::~FTheatreBlockingMode()
{
	if (bActive)
	{
		ExitInternal(ETheatreBlockingExitReason::Shutdown);
	}
	if (Instance == this)
	{
		Instance = nullptr;
	}
}

FTheatreBlockingMode* FTheatreBlockingMode::Get()
{
	return Instance;
}

bool FTheatreBlockingMode::IsActive()
{
	return Instance && Instance->bActive;
}

// ---------------------------------------------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------------------------------------------

FText FTheatreBlockingMode::GetEnterBlockedReason() const
{
	if (!GetTheatreViewportService())
	{
		return LOCTEXT("NoShell", "choreoGRAPH needs the Theatre shell.");
	}
	if (bActive)
	{
		return LOCTEXT("AlreadyActive", "choreoGRAPH is already open.");
	}
	// Camera and Blocking are mutually exclusive (66 §9A.2): never nest the two snapshots.
	if (FTheatreCameraConsoleModule::Get().IsConsoleOverlayOpen())
	{
		return LOCTEXT("CameraOpen", "Close the Camera Console before entering choreoGRAPH.");
	}
	const bool bShotOpen = Host.IsShotDesignMode && Host.IsShotDesignMode()
		&& !(Host.IsSceneViewActive && Host.IsSceneViewActive())
		&& Host.IsTimelinePanelRegistered && Host.IsTimelinePanelRegistered()
		&& GetCurrentShot() != nullptr;
	if (!bShotOpen)
	{
		return LOCTEXT("NoShotOpen", "choreoGRAPH needs Shot Design with a shot open.");
	}
	return FText::GetEmpty();
}

bool FTheatreBlockingMode::Enter()
{
	const FText Blocked = GetEnterBlockedReason();
	if (!Blocked.IsEmpty())
	{
		UE_LOG(LogTemp, Display, TEXT("[blocking] Enter refused: %s"), *Blocked.ToString());
		STheatreToast::Show(Blocked);
		return false;
	}

	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	check(ViewportService); // GetEnterBlockedReason checked it

	// Order matters: selection is read BEFORE the cast is seeded from it, and the panels are snapshotted before
	// they are hidden.
	ShotAtEnter = GetCurrentShot();
	SnapshotSelectionAndView();
	PanelSnapshot.CaptureAndHide(*ViewportService, Host.IsTimelinePanelRegistered && Host.IsTimelinePanelRegistered());

	State = FTheatreBlockingShellState();
	SeedCast();
	LoadPersistedGroup(); // after the cast: the group is kept to it

	bActive = true;
	BlockingPushGroup(State, true);
	TieService = MakeUnique<FTheatreBlockingTieService>(); // reads the ties of the cast just seeded (next tick on)
	if (State.IsGroup())
	{
		UE_LOG(LogTemp, Display, TEXT("[blocking] restored %d characters selected together (leader %s)"), State.SelectedGroup.Num(), *State.GroupLeader);
	}
	MountWidgets();

	// Doc 94 slice 9: Shift-click a character in the viewport toggles it among the characters selected together.
	BlockingCollectSelectedActors(GroupSelectBaseline);
	GroupSelectHandle = USelection::SelectionChangedEvent.AddRaw(this, &FTheatreBlockingMode::OnSelectionChangedForGroup);

	UE_LOG(LogTemp, Display, TEXT("[blocking] entered; shot '%s', cast of %d"),
		ShotAtEnter.IsValid() ? *ShotAtEnter->ShotName.ToString() : TEXT("?"), State.CastPrims.Num());
	OnEntered.Broadcast();
	return true;
}

void FTheatreBlockingMode::RequestExit(ETheatreBlockingExitReason Reason)
{
	if (!bActive || bExitPending)
	{
		return;
	}
	bExitPending = true;
	PendingExitReason = Reason;
	PendingExitHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
	{
		PendingExitHandle.Reset();
		ExitInternal(PendingExitReason);
		return false;
	}), 0.f);
}

void FTheatreBlockingMode::Exit(ETheatreBlockingExitReason Reason)
{
	ExitInternal(Reason);
}

void FTheatreBlockingMode::ExitInternal(ETheatreBlockingExitReason Reason)
{
	if (!bActive)
	{
		return;
	}

	if (PendingExitHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PendingExitHandle);
		PendingExitHandle.Reset();
	}
	bExitPending = false;

	// C5 cancels a running bake / island sim here (66 §9A.2: Exit is not instant while one runs).
	OnExiting.Broadcast();

	// An in-flight gesture's preview is discarded; gestures write only on commit, so there is no USD state to undo.
	{
		TArray<FEscapeScope> Scopes = MoveTemp(EscapeScopes);
		EscapeScopes.Reset();
		for (int32 Index = Scopes.Num() - 1; Index >= 0; --Index)
		{
			if (Scopes[Index].TryCancel)
			{
				Scopes[Index].TryCancel();
			}
		}
	}

	SetPickArmed(false);
	StopGroupShiftClickListening();
	if (UTheatreRouteEditService* RouteEdit = UTheatreRouteEditService::Get())
	{
		// The tray's tabs stop observing as the dock unmounts (which disarms too); stopped here first so no click lands mid-teardown.
		RouteEdit->SetMarkPlacementArmed(false);
	}
	BlockingPushGroup(State, false); // disarms + Row, restores handles
	bCastPickerOpen = false;
	PersistCast();
	PersistGroup();

	// Teardown before restore, so the bottom dock slot is free of our panel when the previous one comes back.
	UnmountWidgets();
	TieService.Reset(); // after the Cast view is gone; destroys the tie lines

	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		PanelSnapshot.Restore(*ViewportService,
			Host.IsTimelinePanelRegistered && Host.IsTimelinePanelRegistered(),
			/*bSkipBottomDockIfSwitched*/ true);
	}
	PanelSnapshot = FTheatreShellPanelSnapshot();

	// Selection: back to what it was, so no cast pick leaks into the editor selection. Not when the Camera Console took
	// over: it selected its own camera on open and that selection is its, not ours to overwrite.
	if (Reason != ETheatreBlockingExitReason::CameraTookOver && Reason != ETheatreBlockingExitReason::Shutdown)
	{
		RestoreSelection();
	}

	// View range belongs to the shot it was read on.
	if (bViewRangeSnapshotted)
	{
		UTheatreTimeline* Timeline = BlockingGetTimelineSubsystem();
		if (Timeline && Timeline->GetCurrentShot() && Timeline->GetCurrentShot() == ShotAtEnter.Get())
		{
			Timeline->SetViewRange(ViewRangeAtEnter);
		}
		bViewRangeSnapshotted = false;
	}

	bActive = false;
	SelectionAtEnter.Reset();
	ShotAtEnter.Reset();

	UE_LOG(LogTemp, Display, TEXT("[blocking] exited (reason %d)"), static_cast<int32>(Reason));
}

void FTheatreBlockingMode::CoordinatorTick(bool bCameraConsoleOpen)
{
	if (!bActive || bExitPending)
	{
		return;
	}

	if (bCameraConsoleOpen)
	{
		ExitInternal(ETheatreBlockingExitReason::CameraTookOver);
		return;
	}

	const UTheatreShots* CurrentShot = GetCurrentShot();
	const bool bSceneView = Host.IsSceneViewActive && Host.IsSceneViewActive();
	if (!CurrentShot || CurrentShot != ShotAtEnter.Get() || bSceneView || !GetTheatreViewportService())
	{
		ExitInternal(ETheatreBlockingExitReason::ShotChanged);
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Snapshot / restore
// ---------------------------------------------------------------------------------------------------------------

void FTheatreBlockingMode::SnapshotSelectionAndView()
{
	BlockingCollectSelectedActors(SelectionAtEnter);

	bViewRangeSnapshotted = false;
	if (const UTheatreTimeline* Timeline = BlockingGetTimelineSubsystem())
	{
		// Snapshot only. Nothing is widened yet: the pre/post-roll hatch (66 §9A.4) has no bake range to cover until
		// C5/B supply one, and a guessed margin would be an invented constant.
		ViewRangeAtEnter = Timeline->GetViewRange();
		bViewRangeSnapshotted = true;
	}
}

void FTheatreBlockingMode::ApplySelection(const TArray<TWeakObjectPtr<AActor>>& Actors)
{
	if (!GEditor)
	{
		return;
	}
	UEditorActorSubsystem* ActorSubsystem = GEditor->GetEditorSubsystem<UEditorActorSubsystem>();
	if (!ActorSubsystem)
	{
		return;
	}
	TArray<AActor*> Live;
	for (const TWeakObjectPtr<AActor>& Weak : Actors)
	{
		if (AActor* Actor = Weak.Get())
		{
			Live.Add(Actor);
		}
	}
	// Empty array deselects everything (SelectNone + NoteSelectionChange inside).
	ActorSubsystem->SetSelectedLevelActors(Live);
}

void FTheatreBlockingMode::RestoreSelection()
{
	// The pick binding is already gone (SetPickArmed(false) ran), so this cannot recurse into the pick handler.
	ApplySelection(SelectionAtEnter);
}

// ---------------------------------------------------------------------------------------------------------------
// Esc
// ---------------------------------------------------------------------------------------------------------------

uint32 FTheatreBlockingMode::PushEscapeScope(TFunction<bool()> TryCancel)
{
	FEscapeScope Scope;
	Scope.Id = NextEscapeScopeId++;
	Scope.TryCancel = MoveTemp(TryCancel);
	EscapeScopes.Add(MoveTemp(Scope));
	return EscapeScopes.Last().Id;
}

void FTheatreBlockingMode::PopEscapeScope(uint32 ScopeId)
{
	EscapeScopes.RemoveAll([ScopeId](const FEscapeScope& Scope) { return Scope.Id == ScopeId; });
}

void FTheatreBlockingMode::HandleEscape()
{
	if (!bActive || bExitPending)
	{
		return;
	}

	// 1. A registered gesture (drag-to-meet, socket placement, mark drag, ...) cancels first. Copy: a cancel may
	// pop its own scope.
	{
		const TArray<FEscapeScope> Scopes = EscapeScopes;
		for (int32 Index = Scopes.Num() - 1; Index >= 0; --Index)
		{
			if (Scopes[Index].TryCancel && Scopes[Index].TryCancel())
			{
				UE_LOG(LogTemp, Display, TEXT("[blocking] Esc cancelled gesture scope %u (mode stays)"), Scopes[Index].Id);
				return;
			}
		}
	}

	// 2. A press in progress is a drag: Esc during it must never discard the whole mode. There is no cancel API for
	// the engine gizmo drag, so a gesture that wants a true cancel registers a scope (above); this is the backstop.
	// UNVERIFIED: that the chip dock's global shortcut sees Esc while the viewport holds mouse capture.
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Num() > 0)
	{
		UE_LOG(LogTemp, Display, TEXT("[blocking] Esc swallowed: a mouse button is down (drag in progress)"));
		return;
	}

	// 3. Viewport pick mode.
	if (bPickArmed)
	{
		SetPickArmed(false);
		return;
	}

	// 4. The cast picker popup closes itself on Esc through its own menu stack when it has focus; when it does not,
	// the flag keeps this Esc from exiting the mode out from under an open popup.
	if (bCastPickerOpen)
	{
		bCastPickerOpen = false;
		OnStateChanged.Broadcast(); // the tray closes its anchor from the refresh
		return;
	}

	// 5. Nothing in flight: leave the mode.
	RequestExit(ETheatreBlockingExitReason::User);
}

// ---------------------------------------------------------------------------------------------------------------
// Cast
// ---------------------------------------------------------------------------------------------------------------

UTheatreShots* FTheatreBlockingMode::GetCurrentShot() const
{
	const UTheatreTimeline* Timeline = BlockingGetTimelineSubsystem();
	return Timeline ? Timeline->GetCurrentShot() : nullptr;
}

FString FTheatreBlockingMode::GetShotKey() const
{
	const UTheatreTimeline* Timeline = BlockingGetTimelineSubsystem();
	const UTheatreScene* Scene = Timeline ? Timeline->GetScene() : nullptr;
	const UTheatreShots* Shot = GetCurrentShot();

	FString Key = FString::Printf(TEXT("%s_%s"),
		Scene ? *Scene->GetSceneName().ToString() : TEXT("noscene"),
		Shot ? *Shot->ShotName.ToString() : TEXT("noshot"));
	// Ini keys cannot carry '=' / whitespace / separators.
	for (TCHAR& Char : Key)
	{
		if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT('-'))
		{
			Char = TEXT('_');
		}
	}
	return Key;
}

FString FTheatreBlockingMode::GetCastIniPath()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Config/TheatreBlockingCast.ini"));
}

TArray<FString> FTheatreBlockingMode::LoadPersistedCast() const
{
	TArray<FString> Out;
	FConfigFile File;
	File.Read(GetCastIniPath());
	FString Joined;
	if (File.GetString(BlockingCastIniSection, *GetShotKey(), Joined))
	{
		Joined.ParseIntoArray(Out, TEXT("|"), /*bCullEmpty*/ true);
	}
	return Out;
}

void FTheatreBlockingMode::PersistCast() const
{
	const FString Path = GetCastIniPath();
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree*/ true);

	FConfigFile File;
	File.Read(Path);
	File.SetString(BlockingCastIniSection, *GetShotKey(), *FString::Join(State.CastPrims, TEXT("|")));
	File.Write(Path);
}

void FTheatreBlockingMode::SeedCast()
{
	// Lead 2026-10-25: "when we open the choreoGRAPH, I would like all the items, which are already animated using this to be loaded into
	// the graph. currently it appears blank, or just loads in the first selection". Supersedes Q12's "selection, else the last cast": the
	// cast on Enter = every CHARACTER with a Route take in the shot + the remembered cast + the selection, de-duplicated, characters with
	// takes first (TheatreBlockingTies::SeedCast, pure). The selection no longer replaces the cast: it only picks the focused character.
	AUsdStageActor* StageActor = FindStageActor();
	auto OnStage = [StageActor](const FString& Path)
	{
		// With no stage at all keep everything rather than empty the remembered cast on a load race.
		return !StageActor || StageActor->GetGeneratedComponent(Path) != nullptr;
	};

	TheatreBlockingTies::FCastSeedInput Input;
	if (StageActor)
	{
		for (const TWeakObjectPtr<AActor>& Weak : SelectionAtEnter)
		{
			if (AActor* Actor = Weak.Get())
			{
				const FString Slot = ActorToSlotPrimPath(Actor, StageActor);
				if (!Slot.IsEmpty() && !TheatreSceneCamera::IsProtectedPrimPath(Slot))
				{
					Input.Selection.AddUnique(Slot);
				}
			}
		}
	}
	for (const FString& Path : LoadPersistedCast())
	{
		// Drop prims that no longer have a generated component (deleted since). Persistence is only rewritten on the next cast change,
		// so a transient miss does not lose it.
		if (OnStage(Path) && !TheatreSceneCamera::IsProtectedPrimPath(Path))
		{
			Input.Persisted.AddUnique(Path);
		}
	}
	// Every prim with a Route take, any take state - an INVALID or never-recorded take is still "animated using this" (MY call); a take
	// whose prim is gone from the stage (ORPHANED) does not pull a missing prim in. Lead 2026-11-04: props and cameras with choreoGRAPH
	// marks load too (they used to need + Add / Theatre.Blocking.Cast.Add every time).
	if (const UTheatreShots* Shot = GetCurrentShot())
	{
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			const UTheatreRouteTake* Take = Pair.Value;
			const FString Prim = Take ? Take->GetRoutePrimPath() : FString();
			if (Prim.IsEmpty() || !OnStage(Prim) || TheatreSceneCamera::IsProtectedPrimPath(Prim))
			{
				continue;
			}
			if (Take->GetBody() == ETheatreRouteBody::Character && TheatreBlockingTies::IsCharacterPrim(Prim))
			{
				Input.WithTakes.AddUnique(Prim);
			}
			else if ((Take->GetBody() == ETheatreRouteBody::Prop || Take->GetBody() == ETheatreRouteBody::Camera) && !TheatreBlockingTies::IsCharacterPrim(Prim))
			{
				Input.KinematicWithTakes.AddUnique(Prim);
			}
		}
	}

	const TheatreBlockingTies::FCastSeed Seed = TheatreBlockingTies::SeedCast(Input);
	State.CastPrims = Seed.Cast;
	State.FocusedPrim = Seed.Focus;
	// The selection's character opens its own tab (the user pointed at it); with no selection the tray opens on the Cast view, where the
	// Ties list answers "who is animated with whom", and the first character with a take is only FOCUSED (MY call - the brief said
	// SelectedTab for both; opening a character tab by default would hide the ties the lead could not find).
	State.SelectedTab = Seed.bFocusFromSelection ? Seed.Focus : FString();

	CastSeedReport.Reset();
	CastSeedReport.Add(FString::Printf(TEXT("cast on Enter: %d (characters with a Route take %d, props / cameras with a Route take %d, remembered %d, selected %d); focus %s%s; tab %s"),
		Seed.Cast.Num(), Input.WithTakes.Num(), Input.KinematicWithTakes.Num(), Input.Persisted.Num(), Input.Selection.Num(),
		Seed.Focus.IsEmpty() ? TEXT("none") : *GetPrimDisplayName(Seed.Focus), Seed.bFocusFromSelection ? TEXT(" (from the selection)") : TEXT(""),
		State.SelectedTab.IsEmpty() ? TEXT("Cast") : *GetPrimDisplayName(State.SelectedTab)));
	for (int32 I = 0; I < Seed.Cast.Num(); ++I)
	{
		CastSeedReport.Add(FString::Printf(TEXT("  %d. %s (%s)"), I + 1, *GetPrimDisplayName(Seed.Cast[I]), *Seed.Why[I]));
	}
	for (const FString& Line : CastSeedReport)
	{
		UE_LOG(LogTemp, Display, TEXT("[blocking] %s"), *Line);
	}
}

void FTheatreBlockingMode::SetFocusedPrim(const FString& PrimPath)
{
	if (!PrimPath.IsEmpty() && !State.CastPrims.Contains(PrimPath))
	{
		return;
	}
	if (State.FocusedPrim != PrimPath)
	{
		State.FocusedPrim = PrimPath;
		NotifyStateChanged();
	}
}

bool FTheatreBlockingMode::ApplyTieRow(int32 GroupIndex, FString& OutWhat)
{
	OutWhat.Reset();
	if (!bActive || !TieService)
	{
		return false;
	}
	const TheatreBlockingTies::FTieGraph& Graph = TieService->GetGraph();
	if (!Graph.Groups.IsValidIndex(GroupIndex))
	{
		return false;
	}
	FString Focus;
	if (TheatreBlockingTies::RowAction(Graph, GroupIndex, Focus) == TheatreBlockingTies::ERowAction::SelectTogether)
	{
		// Exactly this set, root leader first (the first ticked leads, then made explicit).
		State.ClearGroup();
		for (const FString& Prim : Graph.Groups[GroupIndex].Members)
		{
			State.AddGroupMember(Prim); // a member outside the cast is skipped by the rule
		}
		State.SetGroupLeader(Focus);
		if (State.CastPrims.Contains(Focus))
		{
			State.FocusedPrim = Focus;
		}
		PersistGroup();
		NotifyStateChanged();
		OutWhat = FString::Printf(TEXT("together = [%s], %s leads"),
			*FString::JoinBy(State.SelectedGroup, TEXT(", "), [](const FString& P) { return GetPrimDisplayName(P); }), *GetPrimDisplayName(State.GroupLeader));
		return true;
	}
	SetFocusedPrim(Focus);
	OutWhat = FString::Printf(TEXT("focus %s (takedown pair)"), *GetPrimDisplayName(Focus));
	return true;
}

void FTheatreBlockingMode::FocusFromViewportClick(const TArray<TWeakObjectPtr<AActor>>& NewlyClicked)
{
	AUsdStageActor* StageActor = FindStageActor();
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
	for (const TWeakObjectPtr<AActor>& Weak : NewlyClicked)
	{
		AActor* Actor = Weak.Get();
		if (!Actor)
		{
			continue;
		}
		FString Prim;
		FString Mark;
		if (Group && Group->FindHandleOwner(Actor, Prim, Mark))
		{
			// a row handle: its character
		}
		else if (Edit && !Edit->FindHandleMark(Actor).IsEmpty())
		{
			Prim = Edit->GetObservedPrim(); // the edit service's handles are the observed character's
		}
		else
		{
			Prim = ActorToSlotPrimPath(Actor, StageActor);
		}
		if (!Prim.IsEmpty() && TheatreBlockingTies::IsCharacterPrim(Prim) && State.CastPrims.Contains(Prim))
		{
			if (Prim != State.FocusedPrim)
			{
				UE_LOG(LogTemp, Display, TEXT("[blocking] focus %s (viewport click)"), *GetPrimDisplayName(Prim));
			}
			// On a character tab the tab follows the focus (the tray stays on who you clicked); on the Cast view only the focus moves.
			if (!State.SelectedTab.IsEmpty() && State.SelectedTab != Prim)
			{
				SetSelectedTab(Prim);
			}
			SetFocusedPrim(Prim);
			return;
		}
	}
}

bool FTheatreBlockingMode::AddToCast(const FString& PrimPath)
{
	if (!bActive || PrimPath.IsEmpty() || State.CastPrims.Contains(PrimPath))
	{
		return false;
	}
	if (TheatreSceneCamera::IsProtectedPrimPath(PrimPath))
	{
		STheatreToast::Show(LOCTEXT("SceneCameraRefused", "The scene camera is Theatre-managed and cannot join the cast."));
		return false;
	}
	State.CastPrims.Add(PrimPath);
	PersistCast();
	NotifyStateChanged();
	return true;
}

void FTheatreBlockingMode::RemoveFromCast(const FString& PrimPath)
{
	if (State.CastPrims.Remove(PrimPath) == 0)
	{
		return;
	}
	if (State.SelectedTab == PrimPath)
	{
		State.SelectedTab.Reset(); // back to the Scene tab
	}
	if (State.FocusedPrim == PrimPath)
	{
		State.FocusedPrim.Reset();
	}
	if (State.RemoveGroupMember(PrimPath)) // the group is a subset of the cast
	{
		PersistGroup();
	}
	PersistCast();
	NotifyStateChanged();
}

TArray<FString> FTheatreBlockingMode::GetCastCandidates() const
{
	TArray<FString> Out;
	if (const UTheatreShots* Shot = GetCurrentShot())
	{
		for (const FString& Path : Shot->ShotPrims)
		{
			if (!Path.IsEmpty() && !State.CastPrims.Contains(Path) && !TheatreSceneCamera::IsProtectedPrimPath(Path))
			{
				Out.AddUnique(Path);
			}
		}
		// ShotPrims lists only character and camera slots; a prop with a Route take (e.g. one removed from the cast) is offered too.
		// Props without one stay off the list (a desert set would flood it) - Pick in viewport reaches them.
		AUsdStageActor* StageActor = FindStageActor();
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			const FString Prim = Pair.Value ? Pair.Value->GetRoutePrimPath() : FString();
			if (!Prim.IsEmpty() && !State.CastPrims.Contains(Prim) && !TheatreSceneCamera::IsProtectedPrimPath(Prim)
				&& (!StageActor || StageActor->GetGeneratedComponent(Prim) != nullptr))
			{
				Out.AddUnique(Prim);
			}
		}
	}
	return Out;
}

void FTheatreBlockingMode::SetSelectedTab(const FString& PrimPathOrEmptyForScene)
{
	if (!PrimPathOrEmptyForScene.IsEmpty() && !State.CastPrims.Contains(PrimPathOrEmptyForScene))
	{
		return;
	}
	const bool bFocus = !PrimPathOrEmptyForScene.IsEmpty() && TheatreBlockingTies::IsCharacterPrim(PrimPathOrEmptyForScene)
		&& State.FocusedPrim != PrimPathOrEmptyForScene;
	if (State.SelectedTab != PrimPathOrEmptyForScene || bFocus)
	{
		State.SelectedTab = PrimPathOrEmptyForScene;
		if (bFocus)
		{
			State.FocusedPrim = PrimPathOrEmptyForScene; // opening a character's tab focuses it
		}
		NotifyStateChanged();
	}
}

void FTheatreBlockingMode::SetTrayCollapsed(bool bCollapsed)
{
	if (State.bTrayCollapsed != bCollapsed)
	{
		State.bTrayCollapsed = bCollapsed;
		NotifyStateChanged();
	}
}

void FTheatreBlockingMode::NotifyStateChanged()
{
	BlockingPushGroup(State, bActive);
	OnStateChanged.Broadcast();
}

// --- Several characters selected (doc 94 15.10 slice 1) ------------------------------------------------------------------------------

bool FTheatreBlockingShellState::AddGroupMember(const FString& PrimPath)
{
	if (PrimPath.IsEmpty() || !CastPrims.Contains(PrimPath) || SelectedGroup.Contains(PrimPath))
	{
		return false;
	}
	SelectedGroup.Add(PrimPath);
	if (GroupLeader.IsEmpty())
	{
		GroupLeader = PrimPath; // 15.3: the first ticked leads until the tray picks another
	}
	return true;
}

bool FTheatreBlockingShellState::RemoveGroupMember(const FString& PrimPath)
{
	const int32 Index = SelectedGroup.IndexOfByKey(PrimPath);
	if (Index == INDEX_NONE)
	{
		return false;
	}
	SelectedGroup.RemoveAt(Index);
	if (GroupLeader == PrimPath)
	{
		// The next member: the one ticked after it (now at Index), else the first.
		GroupLeader = SelectedGroup.Num() == 0 ? FString() : SelectedGroup[SelectedGroup.IsValidIndex(Index) ? Index : 0];
	}
	return true;
}

bool FTheatreBlockingShellState::SetGroupLeader(const FString& PrimPath)
{
	if (PrimPath.IsEmpty() || !SelectedGroup.Contains(PrimPath) || GroupLeader == PrimPath)
	{
		return false;
	}
	GroupLeader = PrimPath;
	return true;
}

bool FTheatreBlockingShellState::ClearGroup()
{
	if (SelectedGroup.Num() == 0 && GroupLeader.IsEmpty())
	{
		return false;
	}
	SelectedGroup.Reset();
	GroupLeader.Reset();
	return true;
}

bool FTheatreBlockingShellState::SetRowSpacingCm(double SpacingCm)
{
	if (!FMath::IsFinite(SpacingCm) || SpacingCm <= 0.0 || SpacingCm == RowSpacingCm)
	{
		return false;
	}
	RowSpacingCm = SpacingCm;
	return true;
}

bool FTheatreBlockingShellState::NormalizeGroup()
{
	TArray<FString> Kept;
	int32 NextAfterDroppedLeader = INDEX_NONE;
	for (const FString& Prim : SelectedGroup)
	{
		if (!Prim.IsEmpty() && CastPrims.Contains(Prim) && !Kept.Contains(Prim))
		{
			Kept.Add(Prim);
		}
		else if (Prim == GroupLeader && !Kept.Contains(Prim))
		{
			NextAfterDroppedLeader = Kept.Num(); // the leader rule: the member after it takes over
		}
	}
	bool bChanged = Kept != SelectedGroup;
	SelectedGroup = MoveTemp(Kept);

	FString Leader = GroupLeader;
	if (SelectedGroup.Num() == 0)
	{
		Leader.Reset();
	}
	else if (!SelectedGroup.Contains(Leader))
	{
		Leader = SelectedGroup[SelectedGroup.IsValidIndex(NextAfterDroppedLeader) ? NextAfterDroppedLeader : 0];
	}
	bChanged |= Leader != GroupLeader;
	GroupLeader = MoveTemp(Leader);

	if (!FMath::IsFinite(RowSpacingCm) || RowSpacingCm <= 0.0)
	{
		RowSpacingCm = TheatreRouteRow::GDefaultSpacingCm;
		bChanged = true;
	}
	return bChanged;
}

ETheatreBlockingViewportToggle FTheatreBlockingShellState::DecideViewportToggle(const FString& SlotPrim, bool bShiftDown, bool bClickToolArmed) const
{
	// One click tool at a time (doc 94 15.9 R10): while a pick or a placement is armed the click is that tool's, never a toggle.
	if (!bShiftDown || bClickToolArmed || SlotPrim.IsEmpty())
	{
		return ETheatreBlockingViewportToggle::None;
	}
	if (!SlotPrim.Contains(TEXT("/chr/")))
	{
		return ETheatreBlockingViewportToggle::NotCharacter;
	}
	if (!CastPrims.Contains(SlotPrim))
	{
		return ETheatreBlockingViewportToggle::NotInCast;
	}
	return SelectedGroup.Contains(SlotPrim) ? ETheatreBlockingViewportToggle::Removed : ETheatreBlockingViewportToggle::Added;
}

bool FTheatreBlockingMode::AddToGroup(const FString& PrimPath)
{
	if (!bActive || !State.AddGroupMember(PrimPath))
	{
		return false;
	}
	PersistGroup();
	NotifyStateChanged();
	return true;
}

void FTheatreBlockingMode::RemoveFromGroup(const FString& PrimPath)
{
	if (bActive && State.RemoveGroupMember(PrimPath))
	{
		PersistGroup();
		NotifyStateChanged();
	}
}

void FTheatreBlockingMode::ClearGroup()
{
	if (bActive && State.ClearGroup())
	{
		PersistGroup();
		NotifyStateChanged();
	}
}

bool FTheatreBlockingMode::SetGroupLeader(const FString& PrimPath)
{
	if (!bActive || !State.SetGroupLeader(PrimPath))
	{
		return false;
	}
	PersistGroup();
	NotifyStateChanged();
	return true;
}

void FTheatreBlockingMode::SetSyncPolicy(TheatreRouteRow::ESyncPolicy Policy)
{
	if (bActive && State.SyncPolicy != Policy)
	{
		State.SyncPolicy = Policy;
		PersistGroup();
		NotifyStateChanged();
	}
}

bool FTheatreBlockingMode::SetRowSpacingCm(double SpacingCm)
{
	if (!bActive || !State.SetRowSpacingCm(SpacingCm))
	{
		return false;
	}
	PersistGroup();
	NotifyStateChanged();
	return true;
}

void FTheatreBlockingMode::SetCastShowAll(bool bShowAll)
{
	if (bActive && State.bCastShowAll != bShowAll)
	{
		State.bCastShowAll = bShowAll; // UI only: no PersistGroup (like FocusedPrim)
		NotifyStateChanged();
	}
}

bool FTheatreBlockingMode::LoosenGroup(TheatreRouteGroup::ELoosenAction Action)
{
	UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	if (!bActive || !State.IsGroup() || !Group)
	{
		UE_LOG(LogTemp, Log, TEXT("[blocking] LOOSEN %s REFUSED: select two or more characters together first (choreoGRAPH open)."), TheatreRouteGroup::LexToString(Action));
		return false;
	}
	TheatreRouteGroup::ELoosenAction Effective = Action;
	if (!Group->LoosenGroup(Action, &Effective))
	{
		return false; // refused whole: the service logged why and showed the toast
	}
	if (Effective == TheatreRouteGroup::ELoosenAction::Loosen)
	{
		// The batch's last step already applied "stops" (ratified); keep the shell's choice in step with what was written.
		// Effective, not Action: "more" with nothing stored is planned as a plain Loosen (python's fallback), so it sends "stops" too.
		if (Action != Effective)
		{
			UE_LOG(LogTemp, Log, TEXT("[blocking] LOOSEN more: nothing stored on any member, done as a plain Loosen (sync switched to stops)."));
		}
		SetSyncPolicy(TheatreRouteRow::ESyncPolicy::StopsAndGoal);
	}
	return true;
}

void FTheatreBlockingMode::LoadPersistedGroup()
{
	FConfigFile File;
	File.Read(GetCastIniPath());
	const FString Key = GetShotKey();

	State.SelectedGroup.Reset();
	FString Joined;
	if (File.GetString(BlockingGroupIniSection, *Key, Joined))
	{
		Joined.ParseIntoArray(State.SelectedGroup, TEXT("|"), /*bCullEmpty*/ true);
	}
	FString Leader;
	State.GroupLeader = File.GetString(BlockingGroupLeaderIniSection, *Key, Leader) ? Leader : FString();
	FString Sync;
	if (File.GetString(BlockingRowSyncIniSection, *Key, Sync))
	{
		TheatreRouteRow::TryParseSyncPolicy(Sync, State.SyncPolicy); // anything else keeps the default
	}
	FString Spacing;
	if (File.GetString(BlockingRowSpacingIniSection, *Key, Spacing) && Spacing.IsNumeric())
	{
		State.RowSpacingCm = FCString::Atod(*Spacing);
	}
	// Members no longer in the (re-seeded) cast drop out here; persistence is rewritten on the next change or on exit, like the cast.
	State.NormalizeGroup();
}

void FTheatreBlockingMode::PersistGroup() const
{
	const FString Path = GetCastIniPath();
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree*/ true);

	FConfigFile File;
	File.Read(Path);
	const FString Key = GetShotKey();
	File.SetString(BlockingGroupIniSection, *Key, *FString::Join(State.SelectedGroup, TEXT("|")));
	File.SetString(BlockingGroupLeaderIniSection, *Key, *State.GroupLeader);
	File.SetString(BlockingRowSyncIniSection, *Key, TheatreRouteRow::LexToString(State.SyncPolicy));
	File.SetString(BlockingRowSpacingIniSection, *Key, *FString::SanitizeFloat(State.RowSpacingCm));
	File.Write(Path);
}

FString FTheatreBlockingMode::GetPrimDisplayName(const FString& PrimPath)
{
	int32 LastSlash = INDEX_NONE;
	if (PrimPath.FindLastChar(TEXT('/'), LastSlash))
	{
		return PrimPath.Mid(LastSlash + 1);
	}
	return PrimPath;
}

FString FTheatreBlockingMode::ResolveSlotPrimPath(const FString& AnyPrimPath)
{
	// A property path (".focalLength") is not part of any prim name.
	FString PrimOnly = AnyPrimPath;
	int32 DotIndex = INDEX_NONE;
	if (PrimOnly.FindChar(TEXT('.'), DotIndex))
	{
		PrimOnly.LeftInline(DotIndex);
	}

	TArray<FString> Segments;
	PrimOnly.ParseIntoArray(Segments, TEXT("/"), /*bCullEmpty*/ true);

	// Stage convention (CLAUDE.md "USD Stage Convention"): /world/{scope}/{chr|prp|fol|env|cameras|lightrig}/{slot}.
	// Cast members are characters, route props and cameras; start the search after /world/{scope}.
	for (int32 Index = 2; Index + 1 < Segments.Num(); ++Index)
	{
		const FString& Segment = Segments[Index];
		if (Segment == TEXT("chr") || Segment == TEXT("prp") || Segment == TEXT("cameras"))
		{
			FString Slot;
			for (int32 Part = 0; Part <= Index + 1; ++Part)
			{
				Slot += TEXT("/") + Segments[Part];
			}
			return Slot;
		}
	}
	return FString();
}

AUsdStageActor* FTheatreBlockingMode::FindStageActor()
{
	if (!GEditor)
	{
		return nullptr;
	}
	for (TActorIterator<AUsdStageActor> It(GEditor->GetEditorWorldContext().World()); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

FString FTheatreBlockingMode::ActorToPrimPath(AActor* Actor, AUsdStageActor* StageActor)
{
	if (!Actor || !StageActor)
	{
		return FString();
	}
	for (USceneComponent* Component = Actor->GetRootComponent(); Component; Component = Component->GetAttachParent())
	{
		const FString PrimPath = StageActor->GetSourcePrimPath(Component);
		if (!PrimPath.IsEmpty())
		{
			return PrimPath;
		}
		if (Component == StageActor->GetRootComponent())
		{
			break;
		}
	}
	return FString();
}

FString FTheatreBlockingMode::ResolveObstaclePrimPath(const FString& AnyPrimPath)
{
	FString PrimOnly = AnyPrimPath;
	int32 DotIndex = INDEX_NONE;
	if (PrimOnly.FindChar(TEXT('.'), DotIndex))
	{
		PrimOnly.LeftInline(DotIndex);
	}
	TArray<FString> Segments;
	PrimOnly.ParseIntoArray(Segments, TEXT("/"), /*bCullEmpty*/ true);
	// /world/{scope}/{category}/{slot}/...: the category is segment 2.
	if (Segments.Num() < 4 || Segments[0] != TEXT("world"))
	{
		return FString();
	}
	const FString& Category = Segments[2];
	if (Category == TEXT("prp") || Category == TEXT("fol"))
	{
		// A placed prop is ONE obstacle: its slot prim (the crossing is later derived from the obstacle's bounds).
		return FString::Printf(TEXT("/%s/%s/%s/%s"), *Segments[0], *Segments[1], *Segments[2], *Segments[3]);
	}
	if (Category == TEXT("env"))
	{
		// An environment slot is a whole set; the piece clicked is the obstacle.
		return TEXT("/") + FString::Join(Segments, TEXT("/"));
	}
	return FString();
}

FString FTheatreBlockingMode::ResolveAimTargetPrimPath(const FString& AnyPrimPath)
{
	FString PrimOnly = AnyPrimPath;
	int32 DotIndex = INDEX_NONE;
	if (PrimOnly.FindChar(TEXT('.'), DotIndex))
	{
		PrimOnly.LeftInline(DotIndex);
	}
	TArray<FString> Segments;
	PrimOnly.ParseIntoArray(Segments, TEXT("/"), /*bCullEmpty*/ true);
	// /world/{scope}/{category}/{slot}/...: the category is segment 2. A camera looks at a whole character or placed prop, so
	// any piece clicked resolves to its slot prim; cameras (and lights, foliage, environment) are not aim targets.
	if (Segments.Num() < 4 || Segments[0] != TEXT("world"))
	{
		return FString();
	}
	const FString& Category = Segments[2];
	if (Category == TEXT("chr") || Category == TEXT("prp"))
	{
		return FString::Printf(TEXT("/%s/%s/%s/%s"), *Segments[0], *Segments[1], *Segments[2], *Segments[3]);
	}
	return FString();
}

FString FTheatreBlockingMode::ActorToSlotPrimPath(AActor* Actor, AUsdStageActor* StageActor)
{
	if (!Actor || !StageActor)
	{
		return FString();
	}
	// Walk from the actor's root component up the attach chain until a component the stage generated is found:
	// a USD prim's actor may be a child of the slot's, and the most specific path is resolved to its slot below.
	for (USceneComponent* Component = Actor->GetRootComponent(); Component; Component = Component->GetAttachParent())
	{
		const FString PrimPath = StageActor->GetSourcePrimPath(Component);
		if (!PrimPath.IsEmpty())
		{
			return ResolveSlotPrimPath(PrimPath);
		}
		if (Component == StageActor->GetRootComponent())
		{
			break;
		}
	}
	return FString();
}

// ---------------------------------------------------------------------------------------------------------------
// Viewport pick
// ---------------------------------------------------------------------------------------------------------------

void FTheatreBlockingMode::SetPickArmed(bool bArmed)
{
	if (bArmed == bPickArmed)
	{
		return;
	}
	if (bArmed && !bActive)
	{
		return;
	}

	if (bArmed)
	{
		BeginPickListening(LOCTEXT("PickArmed", "Click a character, prop or camera in the viewport to add it to the cast. Esc stops."));
		NotifyStateChanged();
		return;
	}

	bPickArmed = false;
	ClearPrimPick();
	if (SelectionChangedHandle.IsValid())
	{
		USelection::SelectionChangedEvent.Remove(SelectionChangedHandle);
		SelectionChangedHandle.Reset();
	}
	if (PendingPickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PendingPickHandle);
		PendingPickHandle.Reset();
	}
	bPickPending = false;
	SelectionAtPickArm.Reset();
	NotifyStateChanged();
}

void FTheatreBlockingMode::BeginPickListening(const FText& Toast)
{
	// One click-in-the-viewport tool at a time: a pick (cast or obstacle) stops the actor tab's Add Marks placement, which would
	// otherwise consume the very click the pick waits for.
	if (UTheatreRouteEditService* RouteEdit = UTheatreRouteEditService::Get())
	{
		RouteEdit->SetMarkPlacementArmed(false);
	}
	if (UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get())
	{
		Group->SetRowPlacementArmed(false);
	}
	bPickArmed = true;
	BlockingCollectSelectedActors(SelectionAtPickArm);
	SelectionChangedHandle = USelection::SelectionChangedEvent.AddRaw(this, &FTheatreBlockingMode::OnEditorSelectionChanged);
	STheatreToast::Show(Toast);
}

void FTheatreBlockingMode::ClearPrimPick()
{
	PrimPickHandler = nullptr;
	PrimPickValidator = nullptr;
	PrimPickKind = ETheatrePrimPickKind::Obstacle;
	PrimPickTag.Reset();
	PrimPickPrompt = FText::GetEmpty();
}

bool FTheatreBlockingMode::ArmPrimPick(const FText& Prompt, const FString& Tag, TFunction<void(const FString&)> OnPicked,
	TFunction<bool(const FString&, FText&)> Validate, ETheatrePrimPickKind Kind)
{
	if (!bActive || !OnPicked)
	{
		return false;
	}
	PrimPickHandler = MoveTemp(OnPicked);
	PrimPickValidator = MoveTemp(Validate);
	PrimPickKind = Kind;
	PrimPickTag = Tag;
	PrimPickPrompt = Prompt;
	if (bPickArmed)
	{
		// Already listening (a cast pick, or an earlier prim pick): this request takes it over. Placement cannot be armed alongside
		// (BeginPickListening stopped it, and the tray's Add Marks stops the pick), so there is nothing else to stop here.
		STheatreToast::Show(Prompt);
	}
	else
	{
		BeginPickListening(Prompt);
	}
	NotifyStateChanged();
	return true;
}

FText FTheatreBlockingMode::GetPickStatusText() const
{
	if (IsPrimPickArmed())
	{
		return PrimPickPrompt;
	}
	return LOCTEXT("PickingStatus", "Click an actor in the viewport to add it (Esc to stop)");
}

void FTheatreBlockingMode::OnEditorSelectionChanged(UObject* /*NewSelection*/)
{
	if (!bPickArmed || bPickRestoringSelection || bPickPending)
	{
		return;
	}
	// Deferred one tick: this fires inside the viewport click's own selection change, and restoring the selection
	// from within it would re-enter the notification.
	bPickPending = true;
	PendingPickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FTheatreBlockingMode::ProcessPendingPick), 0.f);
}

bool FTheatreBlockingMode::ProcessPendingPick(float /*DeltaTime*/)
{
	PendingPickHandle.Reset();
	bPickPending = false;
	if (!bPickArmed || !bActive)
	{
		return false;
	}

	TArray<TWeakObjectPtr<AActor>> Clicked;
	BlockingCollectSelectedActors(Clicked);
	if (Clicked.Num() == 0)
	{
		return false; // a click on empty space deselected; nothing to pick
	}

	AUsdStageActor* StageActor = FindStageActor();

	if (PrimPickHandler)
	{
		const bool bAimPick = PrimPickKind == ETheatrePrimPickKind::AimTarget;
		FString Picked;
		for (const TWeakObjectPtr<AActor>& Weak : Clicked)
		{
			const FString ClickedPrim = ActorToPrimPath(Weak.Get(), StageActor);
			Picked = bAimPick ? ResolveAimTargetPrimPath(ClickedPrim) : ResolveObstaclePrimPath(ClickedPrim);
			if (!Picked.IsEmpty())
			{
				break;
			}
		}
		bPickRestoringSelection = true;
		ApplySelection(SelectionAtPickArm);
		bPickRestoringSelection = false;
		if (Picked.IsEmpty())
		{
			STheatreToast::Show(bAimPick
				? LOCTEXT("PickNotAnAimTarget", "A camera cannot look at that: click a character or a prop (Esc cancels).")
				: LOCTEXT("PickNotAnObstacle", "That cannot be an obstacle: click a prop or a piece of the environment (Esc cancels)."));
			return false; // still armed
		}
		FText Refusal;
		if (PrimPickValidator && !PrimPickValidator(Picked, Refusal))
		{
			// e.g. a ground slab or a building for the obstacle pick: say why, stay armed for the right click.
			STheatreToast::Show(Refusal);
			return false; // still armed
		}
		// Where the click hit the picked prim (the seat pick needs the point, not only the prim): the cursor ray, first hit on Picked.
		LastPrimPickHit.Reset();
		// The viewport the click was made in: the editor viewport client whose FViewport is the active one (Theatre.exe's own
		// FTheatreViewportClient is an FEditorViewportClient too), else the level editor's current one.
		FEditorViewportClient* ClickClient = nullptr;
		if (GEditor)
		{
			const FViewport* Active = GEditor->GetActiveViewport();
			for (FEditorViewportClient* C : GEditor->GetAllViewportClients())
			{
				if (C && Active && C->Viewport == Active)
				{
					ClickClient = C;
					break;
				}
			}
		}
		if (!ClickClient)
		{
			ClickClient = GCurrentLevelEditingViewportClient;
		}
		if (FEditorViewportClient* Client = ClickClient)
		{
			if (UWorld* World = Client->GetWorld())
			{
				const FViewportCursorLocation Cursor = Client->GetCursorWorldLocationFromMousePos();
				FCollisionQueryParams Params(SCENE_QUERY_STAT(TheatreSeatPick), /*bTraceComplex*/ true);
				const FVector From = Cursor.GetOrigin();
				const FVector To = From + Cursor.GetDirection() * 1000000.0;
				// Up to 8 surfaces along the ray (a mark handle, a ghost or a nearer prop in front): each one that is not the picked
				// prim is ignored and the trace repeated.
				for (int32 Try = 0; Try < 8; ++Try)
				{
					FHitResult Hit;
					if (!World->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility, Params) || !Hit.GetComponent())
					{
						break;
					}
					FString HitPrim;
					for (const USceneComponent* C = Hit.GetComponent(); C && StageActor && HitPrim.IsEmpty(); C = C->GetAttachParent())
					{
						HitPrim = StageActor->GetSourcePrimPath(C);
					}
					if (!HitPrim.IsEmpty() && (bAimPick ? ResolveAimTargetPrimPath(HitPrim) : ResolveObstaclePrimPath(HitPrim)) == Picked)
					{
						LastPrimPickHit = Hit.ImpactPoint;
						break;
					}
					Params.AddIgnoredComponent(Hit.GetComponent());
				}
			}
		}
		// One-shot: disarm first (that clears the handler), then hand the path over.
		const TFunction<void(const FString&)> Handler = PrimPickHandler;
		SetPickArmed(false);
		Handler(Picked);
		return false;
	}

	// A click on a mark handle (or a proposal's ghost) while the cast pick is still on: the user has moved on to the marks. Stop the
	// pick and leave the handle selected, instead of refusing the click and restoring the old selection out from under it.
	if (Clicked.ContainsByPredicate([](const TWeakObjectPtr<AActor>& Weak) { return Cast<ATheatreGhostActor>(Weak.Get()) != nullptr; }))
	{
		SetPickArmed(false);
		return false;
	}

	bool bAnyResolved = false;
	for (const TWeakObjectPtr<AActor>& Weak : Clicked)
	{
		const FString Slot = ActorToSlotPrimPath(Weak.Get(), StageActor);
		if (!Slot.IsEmpty())
		{
			bAnyResolved = true;
			AddToCast(Slot); // already-in-cast is a silent no-op
		}
	}
	if (!bAnyResolved)
	{
		STheatreToast::Show(LOCTEXT("PickNotACastPrim", "That is not a character, prop or camera of this stage."));
	}

	// The click must not change the editor selection (it is restored on exit anyway; do it per pick so the details
	// panel does not follow the cast pick).
	bPickRestoringSelection = true;
	ApplySelection(SelectionAtPickArm);
	bPickRestoringSelection = false;
	// One-shot (lead 2026-10-23): a pick that added someone stops the picker, so the next click is the user's again. A miss stays
	// armed (the toast says why) for the right click.
	if (bAnyResolved)
	{
		SetPickArmed(false);
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------------------
// Shift-click a character = toggle it among the characters selected together (doc 94 15.10 slice 9)
// ---------------------------------------------------------------------------------------------------------------

void FTheatreBlockingMode::OnSelectionChangedForGroup(UObject* /*NewSelection*/)
{
	// A pick restoring the selection is NOT skipped: the pick is still armed then, so the tick only re-takes the baseline.
	if (!bActive || bGroupRestoringSelection)
	{
		return;
	}
	// Read the modifier and the click tools NOW (inside the click's own selection change); the work runs a tick later, like the pick,
	// because restoring the selection from inside this notification would re-enter it. Several notifications of one click coalesce.
	const bool bShift = FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsShiftDown();
	const UTheatreRouteEditService* RouteEdit = UTheatreRouteEditService::Get();
	const UTheatreRouteGroupService* Group = UTheatreRouteGroupService::Get();
	const bool bToolArmed = bPickArmed || (RouteEdit && RouteEdit->IsMarkPlacementArmed()) || (Group && Group->IsRowPlacementArmed());
	if (!GroupSelectTickHandle.IsValid())
	{
		bGroupShiftAtClick = bShift;
		bGroupToolArmedAtClick = bToolArmed;
		GroupSelectTickHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FTheatreBlockingMode::ProcessGroupShiftClick), 0.f);
	}
	else
	{
		bGroupShiftAtClick |= bShift;
		bGroupToolArmedAtClick |= bToolArmed;
	}
}

bool FTheatreBlockingMode::ProcessGroupShiftClick(float /*DeltaTime*/)
{
	GroupSelectTickHandle.Reset();
	TArray<TWeakObjectPtr<AActor>> Current;
	BlockingCollectSelectedActors(Current);
	if (!bActive)
	{
		return false;
	}

	// The prims of what the click newly selected (a Shift-click ADDS the clicked actor to the editor selection).
	AUsdStageActor* StageActor = FindStageActor();
	TArray<FString> ClickedSlots;
	for (const TWeakObjectPtr<AActor>& Weak : Current)
	{
		if (Weak.IsValid() && !GroupSelectBaseline.Contains(Weak))
		{
			const FString Slot = ActorToSlotPrimPath(Weak.Get(), StageActor);
			if (!Slot.IsEmpty())
			{
				ClickedSlots.AddUnique(Slot);
			}
		}
	}

	bool bToggled = false;
	for (const FString& Slot : ClickedSlots)
	{
		const FString Name = GetPrimDisplayName(Slot);
		switch (State.DecideViewportToggle(Slot, bGroupShiftAtClick, bGroupToolArmedAtClick))
		{
		case ETheatreBlockingViewportToggle::Added:
			bToggled |= AddToGroup(Slot);
			break;
		case ETheatreBlockingViewportToggle::Removed:
			RemoveFromGroup(Slot);
			bToggled = true;
			break;
		case ETheatreBlockingViewportToggle::NotInCast:
			bToggled = true; // still a Shift-click on a character: it must not change the editor selection
			STheatreToast::Show(FText::Format(LOCTEXT("ShiftClickNotInCast", "{0} is not in the cast: add it with + Add first."), FText::FromString(Name)));
			break;
		case ETheatreBlockingViewportToggle::NotCharacter:
			bToggled = true;
			STheatreToast::Show(FText::Format(LOCTEXT("ShiftClickNotCharacter", "{0} is not a character: only characters move together."), FText::FromString(Name)));
			break;
		case ETheatreBlockingViewportToggle::None:
		default:
			break;
		}
	}

	if (bToggled)
	{
		// The Shift-click selected characters for directing, not for the details panel: put the editor selection back.
		bGroupRestoringSelection = true;
		ApplySelection(GroupSelectBaseline);
		bGroupRestoringSelection = false;
		TArray<FString> Names;
		for (const FString& Prim : State.SelectedGroup)
		{
			Names.Add(Prim == State.GroupLeader && State.IsGroup()
				? FString::Printf(TEXT("%s (leader)"), *GetPrimDisplayName(Prim)) : GetPrimDisplayName(Prim));
		}
		UE_LOG(LogTemp, Display, TEXT("[blocking] shift-click: together = [%s]"), *FString::Join(Names, TEXT(", ")));
		if (ClickedSlots.Num() > 0 && Names.Num() > 0)
		{
			STheatreToast::Show(FText::Format(LOCTEXT("ShiftClickTogether", "Together: {0}"), FText::FromString(FString::Join(Names, TEXT(", ")))));
		}
	}
	else
	{
		// Ties: a plain click (no Shift, no click tool armed) on a cast character or one of its mark handles focuses it - its ties draw
		// bright. The editor selection is left as the click made it (the handle stays selected for dragging).
		if (!bGroupShiftAtClick && !bGroupToolArmedAtClick)
		{
			TArray<TWeakObjectPtr<AActor>> Newly;
			for (const TWeakObjectPtr<AActor>& Weak : Current)
			{
				if (Weak.IsValid() && !GroupSelectBaseline.Contains(Weak))
				{
					Newly.Add(Weak);
				}
			}
			FocusFromViewportClick(Newly);
		}
		GroupSelectBaseline = MoveTemp(Current);
	}
	bGroupShiftAtClick = false;
	bGroupToolArmedAtClick = false;
	return false;
}

void FTheatreBlockingMode::StopGroupShiftClickListening()
{
	if (GroupSelectHandle.IsValid())
	{
		USelection::SelectionChangedEvent.Remove(GroupSelectHandle);
		GroupSelectHandle.Reset();
	}
	if (GroupSelectTickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GroupSelectTickHandle);
		GroupSelectTickHandle.Reset();
	}
	GroupSelectBaseline.Reset();
	bGroupShiftAtClick = false;
	bGroupToolArmedAtClick = false;
}

// ---------------------------------------------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------------------------------------------

void FTheatreBlockingMode::MountWidgets()
{
	ITheatreViewportService* ViewportService = GetTheatreViewportService();
	if (!ViewportService)
	{
		return;
	}

	// Top bar: a compact pill at the top-LEFT (the Outliner column that normally sits there is hidden in-mode), so it
	// collides with neither the top-centre viewport toolbar nor the top-right mode switch. SelfHitTestInvisible
	// wrapper: only the pill itself takes input, the rest of the viewport still navigates.
	TopBarWidget = SNew(SBox)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Cursor(EMouseCursor::Default)
		.Padding(FMargin(12.f, 12.f, 0.f, 0.f))
		[
			SNew(STheatreBlockingTopBar)
		];
	ViewportService->AddViewportOverlay(TopBarWidget.ToSharedRef());

	// Bottom dock (66 §9A.2 option A): one self-sizing, full-span bottom panel. PanelSize 0 = content self-sizes, so
	// the tray collapse (292 -> 44) and the bar's own Hide/Show both shrink it with no re-registration. The dock does
	// not report an extent for a self-sizing panel (GetDockEdgeChromeExtent -> 0), so the bottom-left chrome that
	// would otherwise have to clear it (Media Panel stack, agent chat pill) is collapsed while the mode is active.
	DockWidget = SNew(STheatreBlockingDock);

	FTheatreDockPanelDesc Desc;
	Desc.Id = DockPanelId;
	Desc.bRegisterChip = false;
	Desc.PanelEdge = ETheatreDockEdge::Bottom;
	Desc.bDisplaceViewport = false; // 66 §9A.2: "a flag to try in the first build"; self-sizing needs PanelSize 0
	Desc.bFullSpan = true;
	Desc.bWrapInStrip = true;
	Desc.PanelSize = 0.f;
	Desc.bInitiallyOpen = true;
	ViewportService->RegisterDockPanel(Desc, DockWidget.ToSharedRef());
}

void FTheatreBlockingMode::UnmountWidgets()
{
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->UnregisterDockPanel(DockPanelId);
		if (TopBarWidget.IsValid())
		{
			ViewportService->RemoveViewportOverlay(TopBarWidget.ToSharedRef());
		}
	}
	DockWidget.Reset();
	TopBarWidget.Reset();
}

#undef LOCTEXT_NAMESPACE
