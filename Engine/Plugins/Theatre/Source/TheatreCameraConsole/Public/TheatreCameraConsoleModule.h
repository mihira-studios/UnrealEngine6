// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// FTheatreCameraConsoleModule -- the only symbol either outliner module needs to know about
// (Doc 16 §4). Implements ITheatreCameraHandlerFactory (Theatre module) to break the
// Theatre <-> TheatreCameraConsole dependency cycle via IModularFeatures, mirroring exactly how
// TheatreEditorLauncher registers ITheatreViewportService (see ITheatreViewportService.h for the
// idiom this follows). Owns the per-camera FCameraConsoleState map, the HUD-overlay singleton, the
// console-panel singleton, and the loaded camera/sensor catalog.

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Modules/ModuleManager.h"
#include "Input/ITheatreCameraHandlerFactory.h"
#include "CameraConsoleState.h"
#include "CameraSensorDB.h"
#include "Widgets/SWidget.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class AUsdStageActor;
class ITheatreCameraInputContext;
class FCameraLiveOperationContext;
class SCameraHudOverlay;
class SCameraConsoleViewfinder;
//class FCameraSensorDB;
struct FCameraBodyEntry;

class THEATRECAMERACONSOLE_API FTheatreCameraConsoleModule : public IModuleInterface, public ITheatreCameraHandlerFactory
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** Matches the idiom other Theatre modules use for their Get() accessor. */
	static FTheatreCameraConsoleModule& Get();

	// --- ITheatreCameraHandlerFactory (contract 1) ---
	virtual TSharedPtr<IInputProcessor> CreateRootCameraContext(AActor* CameraActor) override;
	virtual bool IsCameraModeActive() const override { return bConsoleDrivingPilot; }

	// --- Contract 2: the one entry point either outliner module calls. ---
	void OpenConsoleForCamera(const FString& PrimPath);
	TSharedRef<SWidget> BuildCameraConsolePanel();

	/** Closes the console (Exit button / equivalent). Mirrors OpenConsoleForCamera as the other
	 *  half of the full-viewport-overlay lifecycle: clears the blocking overlay and lets
	 *  WatchForConsoleClose's existing recording-guarded restore run as before. Safe to call when
	 *  already closed (no-op). */
	void CloseConsole();

	/** True from the moment the console's full-viewport overlay is mounted (SetDockBlockingOverlay)
	 *  until CloseConsole() clears it. Replaces the old IsDockPanelOpen(ConsoleDockPanelId) polling
	 *  now that the console is no longer a dock panel; also the signal TheatreEditor uses to hide/
	 *  restore the Outliner, Timeline-or-Asset-Library, and Media Panel overlay while open, and that
	 *  FCameraLiveOperationContext::OnActivated uses to suppress the legacy SCameraHudOverlay. */
	bool IsConsoleOverlayOpen() const { return bConsoleOverlayMounted; }

	/**
	 * Console-driven camera moves (gamepad live operation, the console panel's pose fields, the Direction
	 * sheet) set the actor transform directly, so AUsdStageActor never hears about them and never writes them
	 * to USD - a save persisted nothing, and re-entering rebuilt the camera at its old position. Call this after
	 * such a move (only on a REAL change); once the camera has been still for a short idle window the module
	 * writes its root transform back through the same property-changed path the gizmo uses. Set Design only:
	 * in Shot Design camera motion belongs to takes. Game thread.
	 */
	void NotifyCameraMovedByConsole(AActor* CameraActor);

	/** Write every pending console camera move back to USD now (before a save, a mode switch, console close). */
	void FlushPendingCameraWriteBacks();

	/** The USD prim path the console is currently bound to, or empty if the console is closed. Lets
	 *  an outliner-side widget (e.g. STimelineOutliner) filter itself down to just the camera
	 *  currently being operated -- without reaching into camera-console internals, matching the
	 *  same "one public entry point" contract as OpenConsoleForCamera/OnOpenCameraConsole. */
	FString GetOpenConsoleCameraPrimPath() const;

	// --- Internal wiring used by the console panel and by the overlay contexts themselves to
	// push/pop FCameraMenuNavContext / FCameraTargetPickContext onto a camera's root context stack.
	// Not part of either external contract; safe to call with a stale/unknown actor (no-op). ---
	void PushOverlayContext(AActor* CameraActor, TSharedRef<ITheatreCameraInputContext> Ctx);
	void PopOverlayContext(AActor* CameraActor);

	/** Starts (via UTheatreCameraTake::AddSection's 5-second countdown) or stops (immediately)
	 *  recording CameraActor's active take -- the one shared implementation for what used to be
	 *  gamepad-A-only logic inline in FCameraLiveOperationContext::HandleKeyDownEvent. Also called
	 *  from the console's own UI Record button (SCameraConsoleViewfinder::OnRecordClicked), which
	 *  previously only pushed the recording overlay silently without ever actually starting anything
	 *  -- per explicit user request, EITHER trigger must be able to start/stop recording on its own.
	 *  Pushes FCameraTakeRecordingContext (if not already active for CameraActor) the moment
	 *  recording actually starts, regardless of which trigger fired. Safe to call with a stale/null
	 *  actor (shows a toast, matching the old inline behaviour). */
	void StartOrStopRecording(AActor* CameraActor);

	/** True if CameraActor has a resident root context AND that root's ContextStack.Top() is
	 *  non-null -- i.e. some overlay (FCameraMenuNavContext / FCameraTargetPickContext /
	 *  FCameraTakeRecordingContext) is already active for it. Doc 20 §6: called from the panel to
	 *  gate Arm-Take/Pick-Target/D-Pad-Browse-toggle buttons so a second overlay can never be pushed
	 *  while a first is still active -- stacking a second overlay would silently strand the first one,
	 *  unreachable, since only ContextStack.Top() gets first refusal. Safe to call with a stale/unknown
	 *  actor (returns false, matching PushOverlayContext/PopOverlayContext's own no-op-on-unknown-actor
	 *  contract). */
	bool IsOverlayActiveForCamera(AActor* CameraActor) const;

	/** Looks up or creates the FCameraConsoleState for CameraActor. Shared by the selection path
	 *  (CreateRootCameraContext) and the panel-open path (OpenConsoleForCamera) so either one can
	 *  happen first. */
	TSharedRef<FCameraConsoleState> GetOrCreateState(AActor* CameraActor);

	/** Module-owned singleton HUD overlay widget (Doc 17 §1.1's "created once and reused"). Lazily
	 *  constructed on first use. */
	TSharedRef<SCameraHudOverlay> GetOrCreateHudOverlay();

	/** The loaded camera/sensor catalog (Doc 18). Empty (with a logged warning) if
	 *  Content/Resources/CameraSensorDB.json was not present at module startup. */
	const TArray<FCameraBodyEntry>& GetSensorCatalog() const;

	/** True while a VCam phone HUD is drawing Theatre's finder frame. That HUD is drawn in Theatre's
	 *  viewport too, so the console hides its own frame meanwhile (the aspect fill would double up). */
	bool IsFinderFrameOnVCamHud() const;

private:
	/** Not const any more -- resolving an actor is also this module's one chance to make sure it's
	 *  bound to that prim's CURRENT stage actor (EnsureBoundToStage), since every caller that needs
	 *  the actor also needs the console to survive whatever resync destroys/regenerates it later. */
	AActor* ResolveActorForPrimPath(const FString& PrimPath);

	/**
	 * Bug fix: activating/deactivating a take (UTheatreCameraTake::SetTakeActiveState -> Python
	 * activate_take/deactivate_take, driven by either the Take sheet's dropdown or recording
	 * starting/stopping) can resync the USD stage, which can destroy and regenerate the console's
	 * piloted camera actor -- exactly like AUsdStageActor::GetSourcePrimPath/GetGeneratedComponent's
	 * own doc warns for ANY structural resync. Before this fix, nothing re-resolved or re-piloted
	 * after that happened, so the console's whole UI effectively "went away" (still mounted via
	 * SetDockBlockingOverlay, but piloting a stale/destroyed actor with no live view through it).
	 * Binds StageActor's OnPrimChanged exactly once per stage actor (rebinding if it changed since
	 * last time), mirroring UTheatreTimeline::EnsureBoundToStage/FTheatreModule::
	 * HandleUsdStageActorLoaded's identical pattern for the SAME underlying problem elsewhere in
	 * this codebase.
	 */
	void EnsureBoundToStage(AUsdStageActor* StageActor);

	/** OnPrimChanged handler (see EnsureBoundToStage). On a resync (bResync=true) while the console
	 *  is open, re-resolves the console's own bound prim path and re-pilots/re-selects the result if
	 *  it's a different (or newly valid) actor -- the same recovery OpenConsoleForCamera itself does
	 *  on a fresh open, just triggered by the stage instead of the operator. */
	void OnUsdPrimChanged(const FString& PrimPath, bool bResync);

	/** Deferred body of OnUsdPrimChanged's recovery, run one tick after the resync notice fires --
	 *  see bPendingResyncRecovery's comment for why this can't run synchronously inside the notice
	 *  itself. Self-unregisters every call (always returns false); re-armed by OnUsdPrimChanged. */
	bool RecoverFromPendingResync(float DeltaTime);

	/** Reverse of ResolveActorForPrimPath: the USD prim path that generated CameraActor, via
	 *  AUsdStageActor::GetSourcePrimPath, or (if CameraActor isn't USD-generated) a fallback key
	 *  derived from its path name. This is the actual key GetOrCreateState stores under -- see that
	 *  function's comment for why prim path, not actor pointer. */
	FString GetStateKeyForActor(AActor* CameraActor) const;

	/**
	 * Pilot CameraActor through the viewport-handle bus (same ITheatreViewportService::SetPilotActor
	 * call TheatreInputSubsystem.cpp's resync-restore path and TheatreStatics.cpp's pilot ops use).
	 * Called from OpenConsoleForCamera on every (re)open, including a same-panel retarget to a
	 * different camera while already open.
	 *
	 * On the FIRST engagement since the last restore (bConsoleDrivingPilot false -> true), snapshots
	 * whatever was piloted beforehand into SavedPilotActorBeforeConsole so a later close restores
	 * THAT, not whichever camera the console last happened to be pointed at. A subsequent retarget
	 * while still open (bConsoleDrivingPilot already true) does not re-snapshot -- otherwise closing
	 * after switching camera1 -> camera2 inside one console session would "restore" to camera1 (a
	 * console artifact) instead of whatever was truly piloted before the console ever engaged.
	 *
	 * Guards the same invariant WatchForConsoleClose enforces on the close side: never steal the
	 * pilot lock away from a camera that is actively recording (UTheatreCameraTake::bIsRecording()).
	 * No-op if no chip-dock is present (GetTheatreViewportService() == nullptr) or CameraActor is null.
	 */
	void BeginConsolePilot(AActor* CameraActor);

	/**
	 * FTSTicker callback registered by BeginConsolePilot; polls bConsoleOverlayMounted because
	 * ITheatreViewportService has no open/closed CHANGE delegate for the blocking-overlay slot --
	 * this is the only way to observe a close that happens by a route other than this module's own
	 * call. Returns true to keep polling (overlay still mounted, or closed-but-recording -- see the
	 * deferred-restore judgment call in .crew/RUN-STATE-taskF.md, which predates the switch from a
	 * dock panel to SetDockBlockingOverlay but still applies unchanged), false once it has restored
	 * (one-shot; the ticker system then drops this registration on its own).
	 */
	bool WatchForConsoleClose(float DeltaTime);

	/**
	 * Re-pilots SavedPilotActorBeforeConsole (or clears pilot entirely if that snapshot was null,
	 * meaning nothing was piloted before the console engaged), then clears bConsoleDrivingPilot so the
	 * next BeginConsolePilot call takes a fresh snapshot. Called only from WatchForConsoleClose, after
	 * that callback has already confirmed the panel is closed and nothing is recording.
	 */
	void RestoreConsolePilot();

	/** Keyed by prim path (GetStateKeyForActor), not actor pointer -- see GetOrCreateState's comment. */
	TMap<FString, TSharedRef<FCameraConsoleState>> StateByPrimPath;

	// Weak on purpose: Theatre module (via UTheatreInputSubsystem::SelectionInputProcessor) owns
	// the STRONG reference to each camera's root context. This module must never keep one alive
	// past deselection -- a weak map entry naturally clears itself when that strong ref drops.
	TMap<TWeakObjectPtr<AActor>, TWeakPtr<FCameraLiveOperationContext>> RootContextByActor;

	TSharedPtr<SCameraHudOverlay> HudOverlay;
	TSharedPtr<SCameraConsoleViewfinder> ConsolePanel;
	TUniquePtr<FCameraSensorDB> SensorDB;

	/** True while the full-viewport console overlay is mounted via SetDockBlockingOverlay. See
	 *  IsConsoleOverlayOpen(). */
	bool bConsoleOverlayMounted = false;

	/** True from the moment the console first takes the pilot lock until RestoreConsolePilot runs.
	 *  See BeginConsolePilot's comment for why this gates re-snapshotting rather than every open. */
	bool bConsoleDrivingPilot = false;

	/** Snapshot of ITheatreViewportService::GetPilotActor() taken the moment bConsoleDrivingPilot
	 *  first flips false -> true. Null means "nothing was piloted" (restore = ClearPilotActor(), not
	 *  SetPilotActor(nullptr)). */
	TWeakObjectPtr<AActor> SavedPilotActorBeforeConsole;

	/** Snapshot of ITheatreViewportService::IsInGameView(), taken/restored on the same
	 *  bConsoleDrivingPilot false->true/true->false transition as SavedPilotActorBeforeConsole (see
	 *  BeginConsolePilot/RestoreConsolePilot) -- the console forces Game View on while it's open, the
	 *  same way it forces the pilot lock, so a viewer composing a shot isn't fighting camera
	 *  frustums/volume wireframes/other editor gizmos cluttering the view. */
	bool bSavedGameViewBeforeConsole = false;

	/** Snapshot of ULevelEditorViewportSettings::bPreviewSelectedCameras, taken/restored on the same
	 *  bConsoleDrivingPilot transition as the two above -- per explicit user request, the stock
	 *  "camera preview" picture-in-picture must never show while the console (which has its own
	 *  dedicated viewfinder) is open. Forced off on entry, restored to whatever the user actually had
	 *  it set to on exit -- not unconditionally back on. */
	bool bSavedCameraPreviewBeforeConsole = true;

	/** Snapshot of r.DOF.Kernel.MaxForegroundRadius / MaxBackgroundRadius, taken/restored on the same
	 *  bConsoleDrivingPilot transition as the three above. These are screen-space FRACTIONS (not
	 *  pixels) that hard-clamp the renderer's own blur kernel regardless of FStop -- and
	 *  BaseScalability.ini sets them as low as 0.006 (Medium Post Process quality), which makes
	 *  FStop's own optically-correct blur read as doing almost nothing even when it's wired
	 *  correctly. Per explicit user request ("can't see the effect"): floor both to a console-usable
	 *  minimum while the console is open, restoring whatever scalability had them at on close -- same
	 *  snapshot-then-force idiom as Game View/camera preview above, not a permanent scalability change. */
	float SavedMaxForegroundRadiusBeforeConsole = 0.f;
	float SavedMaxBackgroundRadiusBeforeConsole = 0.f;

	/** Owned by BeginConsolePilot (Add) / removed explicitly in ShutdownModule -- CreateRaw binds a
	 *  raw `this`, so a ticker outliving module teardown would dangle. WatchForConsoleClose itself
	 *  also self-unregisters (returns false) once it restores, but that leaves this handle stale
	 *  rather than reset; harmless, since bConsoleDrivingPilot (not this handle) gates re-adding. */
	FTSTicker::FDelegateHandle ConsoleCloseWatchHandle;

	/** Stage actor whose OnPrimChanged we're currently bound to (EnsureBoundToStage), and the
	 *  binding handle -- removed in ShutdownModule and rebound whenever a different stage actor is
	 *  resolved. */
	TWeakObjectPtr<AUsdStageActor> ObservedStageActor;
	FDelegateHandle PrimChangedHandle;

	/** True from OnUsdPrimChanged (a resync notice fired) until RecoverFromPendingResync consumes it
	 *  next tick. BUG FIX: re-resolving/re-piloting synchronously inside OnPrimChanged was racing the
	 *  stage's own resync -- the camera prim's actor/component isn't guaranteed to have been
	 *  regenerated yet when the notice fires, so GetGeneratedComponent could return a stale or
	 *  unrelated placeholder actor (observed: console ends up piloting a default-material mesh, not
	 *  the camera). Deferring one tick lets the resync fully settle first. Also coalesces multiple
	 *  OnPrimChanged notices in the same resync into a single recovery. */
	bool bPendingResyncRecovery = false;
	FTSTicker::FDelegateHandle ResyncRecoveryTickerHandle;

	/** Console camera moves not yet written to USD, keyed by actor, valued by the last move's wall time. */
	TMap<TWeakObjectPtr<AActor>, double> PendingCameraWriteBacks;
	/** Runs only while PendingCameraWriteBacks is non-empty (CreateRaw on `this` - removed in ShutdownModule). */
	FTSTicker::FDelegateHandle CameraWriteBackTickerHandle;
	FDelegateHandle PreSaveStageHandle;
	bool TickCameraWriteBacks(float DeltaTime);

	/** Saving console changes as they happen (CameraConsolePersistence.h): the lens to the camera prim, per-camera
	 *  console settings to the camera in master, operator preferences to the user's editor settings. Diffs every
	 *  console state against what was last saved and writes after a short idle; never while recording. */
	bool TickConsolePersistence(float DeltaTime);
	/** Writes whatever TickConsolePersistence has pending now, skipping the idle wait (pre-save, console close). */
	void FlushConsolePersistence();
	void PersistConsoleState(bool bIgnoreIdle);
	/** A freshly created state takes the user's operator preferences and the camera's stored console settings. */
	void RestoreSavedSettings(const FString& PrimPath, FCameraConsoleState& State);
	FTSTicker::FDelegateHandle PersistenceTickerHandle;
	FDelegateHandle PreStageRecomposeHandle;
	/** Operator preferences as last saved to (or loaded from) the user's editor settings. */
	FString SavedOperatorSettingsJson;

	/** UTheatreVCamTake::OnSessionStarted: seed a new VCam with this camera's framing, then keep it in
	 *  step live (SyncVCamFraming on a ticker) for as long as the session lives. */
	void ApplyConsoleFramingToVCam(AActor* VCamActor, const FString& CameraPrimPath);
	/** Push delivery aspect, guides, letterbox, Body & Sensor and lens from Theatre to the VCam --
	 *  everything when bForce, otherwise only what changed in Theatre since the last push. */
	void SyncVCamFraming(AActor* VCamActor, const FString& CameraPrimPath, bool bForce);
	FDelegateHandle VCamSessionStartedHandle;
	/** Broadcast the root component's RelativeLocation/RelativeRotation change so AUsdStageActor authors the prim. */
	static void WriteBackCameraTransform(AActor* CameraActor);

	friend class FCameraLiveOperationContext; // registers itself into RootContextByActor on construction
};
