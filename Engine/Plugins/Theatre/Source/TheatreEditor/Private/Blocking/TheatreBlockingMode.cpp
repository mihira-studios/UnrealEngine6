// Copyright Mihira Visual Labs Pvt Ltd.

#include "Blocking/TheatreBlockingMode.h"

#include "STheatreBlockingDock.h"
#include "STheatreBlockingTopBar.h"

#include "Editor.h"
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
#include "Actors/TheatreGhostActor.h"
#include "TheatreSceneCamera.h"
#include "Systems/TheatreTimeline.h"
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

	bActive = true;
	MountWidgets();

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
	if (UTheatreRouteEditService* RouteEdit = UTheatreRouteEditService::Get())
	{
		// The tray's tabs stop observing as the dock unmounts (which disarms too); stopped here first so no click lands mid-teardown.
		RouteEdit->SetMarkPlacementArmed(false);
	}
	bCastPickerOpen = false;
	PersistCast();

	// Teardown before restore, so the bottom dock slot is free of our panel when the previous one comes back.
	UnmountWidgets();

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
	// Q12 (ruled): seed from the selection on entry, else the shot's last cast; per-user per-shot editor state.
	AUsdStageActor* StageActor = FindStageActor();

	TArray<FString> Seeded;
	if (StageActor)
	{
		for (const TWeakObjectPtr<AActor>& Weak : SelectionAtEnter)
		{
			if (AActor* Actor = Weak.Get())
			{
				const FString Slot = ActorToSlotPrimPath(Actor, StageActor);
				if (!Slot.IsEmpty() && !TheatreSceneCamera::IsProtectedPrimPath(Slot))
				{
					Seeded.AddUnique(Slot);
				}
			}
		}
	}

	if (Seeded.Num() == 0)
	{
		for (const FString& Path : LoadPersistedCast())
		{
			// Drop prims that no longer have a generated component (deleted since). With no stage at all keep
			// everything rather than empty the remembered cast on a load race. Persistence is only rewritten on
			// the next cast change, so a transient miss does not lose it.
			const bool bExists = !StageActor || StageActor->GetGeneratedComponent(Path) != nullptr;
			if (bExists && !TheatreSceneCamera::IsProtectedPrimPath(Path))
			{
				Seeded.AddUnique(Path);
			}
		}
	}

	State.CastPrims = MoveTemp(Seeded);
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
	}
	return Out;
}

void FTheatreBlockingMode::SetSelectedTab(const FString& PrimPathOrEmptyForScene)
{
	if (!PrimPathOrEmptyForScene.IsEmpty() && !State.CastPrims.Contains(PrimPathOrEmptyForScene))
	{
		return;
	}
	if (State.SelectedTab != PrimPathOrEmptyForScene)
	{
		State.SelectedTab = PrimPathOrEmptyForScene;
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
	OnStateChanged.Broadcast();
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
