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
class ITheatreCameraInputContext;
class FCameraLiveOperationContext;
class SCameraHudOverlay;
class SCameraConsolePanel;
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

	// --- Internal wiring used by the console panel and by the overlay contexts themselves to
	// push/pop FCameraMenuNavContext / FCameraTargetPickContext onto a camera's root context stack.
	// Not part of either external contract; safe to call with a stale/unknown actor (no-op). ---
	void PushOverlayContext(AActor* CameraActor, TSharedRef<ITheatreCameraInputContext> Ctx);
	void PopOverlayContext(AActor* CameraActor);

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

private:
	AActor* ResolveActorForPrimPath(const FString& PrimPath) const;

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
	 * FTSTicker callback registered by BeginConsolePilot; polls because ITheatreViewportService has
	 * no open/closed CHANGE delegate (SetDockPanelOpen is fire-and-forget both from the launcher's
	 * chip toggle and from any in-panel Hide button) -- this is the only way to observe a close that
	 * happens by a route other than this module's own call. Returns true to keep polling (panel still
	 * open, or closed-but-recording -- see the deferred-restore judgment call in
	 * .crew/RUN-STATE-taskF.md), false once it has restored (one-shot; the ticker system then drops
	 * this registration on its own).
	 */
	bool WatchForConsoleClose(float DeltaTime);

	/**
	 * Re-pilots SavedPilotActorBeforeConsole (or clears pilot entirely if that snapshot was null,
	 * meaning nothing was piloted before the console engaged), then clears bConsoleDrivingPilot so the
	 * next BeginConsolePilot call takes a fresh snapshot. Called only from WatchForConsoleClose, after
	 * that callback has already confirmed the panel is closed and nothing is recording.
	 */
	void RestoreConsolePilot();

	TMap<TWeakObjectPtr<AActor>, TSharedRef<FCameraConsoleState>> StateByActor;

	// Weak on purpose: Theatre module (via UTheatreInputSubsystem::SelectionInputProcessor) owns
	// the STRONG reference to each camera's root context. This module must never keep one alive
	// past deselection -- a weak map entry naturally clears itself when that strong ref drops.
	TMap<TWeakObjectPtr<AActor>, TWeakPtr<FCameraLiveOperationContext>> RootContextByActor;

	TSharedPtr<SCameraHudOverlay> HudOverlay;
	TSharedPtr<SCameraConsolePanel> ConsolePanel;
	TUniquePtr<FCameraSensorDB> SensorDB;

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

	/** Owned by BeginConsolePilot (Add) / removed explicitly in ShutdownModule -- CreateRaw binds a
	 *  raw `this`, so a ticker outliving module teardown would dangle. WatchForConsoleClose itself
	 *  also self-unregisters (returns false) once it restores, but that leaves this handle stale
	 *  rather than reset; harmless, since bConsoleDrivingPilot (not this handle) gates re-adding. */
	FTSTicker::FDelegateHandle ConsoleCloseWatchHandle;

	static const FName ConsoleDockPanelId;

	friend class FCameraLiveOperationContext; // registers itself into RootContextByActor on construction
};
