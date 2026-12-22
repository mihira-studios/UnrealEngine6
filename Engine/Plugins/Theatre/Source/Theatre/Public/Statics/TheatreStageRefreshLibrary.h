// Copyright Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreStageRefreshLibrary.generated.h"

class AUsdStageActor;

/**
 * Stage-refresh entry points for `stagelib.refresh_stage` (theatre_py) and the
 * `Theatre.RefreshStage` console command.
 *
 * Exists because the only way to make an AUsdStageActor re-translate its CURRENT in-memory stage is
 * a StageState round-trip (see RetranslateStageActor), and that needs a GUndo guard, a time restore
 * and a camera-gizmo resync that UE Python cannot do on its own. AUsdStageActor::LoadUsdStage itself
 * would be the direct call, but it is protected AND not USDSTAGE_API-exported (the class is
 * MinimalAPI, USDStageActor.h:50,438), so it cannot be linked from this module.
 *
 * Deliberately NOT UTheatreStatics::RefreshStage. That function calls SetRootLayer(<the loaded root's
 * own real path>), which AUsdStageActor::SetRootLayer early-returns on (USDStageActor.cpp:2444-2455,
 * via DoesPathPointToLayer :443) - it does nothing at all for a file-backed stage.
 */
UCLASS()
class THEATRE_API UTheatreStageRefreshLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Destroy and rebuild every actor/component/asset binding the stage actor generated, from the
	 * stage it ALREADY holds in memory. No USD layer is opened, reloaded, closed or saved, so unsaved
	 * in-memory edits are kept exactly as they are.
	 *
	 * Mechanism: SetStageState(Opened) then SetStageState(OpenedAndLoaded).
	 *   Opened          -> UnloadUsdStage() + OpenUsdStage()  (USDStageActor.cpp:2490-2494)
	 *                      OpenUsdStage() early-returns because UsdStage is still valid (:2956).
	 *   OpenedAndLoaded -> LoadUsdStage(true)                  (:2495-2501)
	 *                      the `!UsdStage && bOpenIfNeeded` guard skips OpenUsdStage (:3208), and the
	 *                      load translates GetUsdStage() - the live in-memory stage (:3245).
	 * CloseUsdStage() is on neither path. The function additionally verifies stage identity before
	 * and after and fails loudly if the actor ended up holding a different stage.
	 *
	 * Preserved: Time (LoadUsdStage resets it to StartTimeCode at :3273 - restored here), purposes,
	 * InitialLoadSet and every other actor property (untouched), and everything that lives on the pxr
	 * stage itself - per-payload load state, population mask, edit target, isolated layer.
	 * NOT preserved: editor selection of generated actors/components (the unload deselects them,
	 * :3353), the open Sequencer on the stage's generated LevelSequence (closed at :3359-3389 and not
	 * reopened), and every UObject pointer anyone cached to a generated component (they are destroyed).
	 *
	 * Not undoable, by design: GUndo is suppressed for the round-trip, mirroring what the engine does
	 * for stage open/close under USD.DiscardUndoBufferOnStageOpenClose. Without that, a caller inside
	 * an open transaction would record the respawned components in it, and undoing that transaction
	 * would destroy them.
	 *
	 * Game thread only. Returns false (and says why in OutMessage) without touching the actor if it is
	 * invalid, has no stage, or is not in OpenedAndLoaded.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Stage", meta = (CallInEditor = "true"))
	static bool RetranslateStageActor(AUsdStageActor* StageActor, FString& OutMessage);

	/**
	 * Real (on-disk) path of the root layer of the stage actor's BASE stage (never the isolated one),
	 * exactly as the engine resolved it. Empty if there is no stage or the root layer is anonymous.
	 * Lets Python find the actor's stage without re-implementing the RootLayer project-relative path
	 * resolution in AUsdStageActor::OpenUsdStage (USDStageActor.cpp:2972-2983).
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Stage", meta = (CallInEditor = "true"))
	static FString GetBaseStageRootLayerRealPath(AUsdStageActor* StageActor);

	/**
	 * "Show proxies" (viewport top bar). Published assets carry two copies of their geometry: geo/render (the real
	 * mesh) and geo/proxy (a light, unshaded stand-in). Many publishes re-tag geo/render as purpose "default", which
	 * USD always draws, so loading "proxy" on top showed both - white proxy shapes around the real trees. Off (the
	 * default) loads "render" instead of "proxy": the real mesh only. On loads "proxy" (Theatre's old behaviour).
	 *
	 * The choice is per user (GEditorPerProjectIni [Theatre.Viewport] bShowProxies) and is applied when Theatre spawns
	 * the scene's stage actor (FTheatreOpenUsdStage) and whenever it is toggled. The render child copies the editor
	 * stage actor's PurposesToLoad into its manifest (TheatreRenderLauncher), so renders match the viewport.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Stage", meta = (CallInEditor = "true"))
	static bool IsShowingProxies();

	/**
	 * Saves the choice and, when a scene is loaded, re-translates it with the new purposes from the in-memory stage
	 * (same safeguards as RetranslateStageActor: no undo record, time restored, camera gizmos refreshed; unsaved USD
	 * edits are kept). Refused while Play-In-Editor runs. Returns false with the reason in OutMessage.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Stage", meta = (CallInEditor = "true"))
	static bool SetShowProxies(bool bShow, FString& OutMessage);

	/** The EUsdPurpose flags for the saved choice (Proxy when showing proxies, else Render). */
	static int32 GetPreferredPurposesToLoad();

	/**
	 * "Show sky" (viewport top bar). Off hides the sky mesh - the gradient or HDRI behind the scene, black instead - while
	 * the sky light keeps lighting the scene from its own cube of the same image. Per user (GEditorPerProjectIni
	 * [Theatre.Viewport] bShowSkyBackground, default on), viewport and Play only: renders always show the sky, and
	 * nothing is written to USD. See TheatreLevelEnvironment::IsSkyBackgroundShown.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Stage", meta = (CallInEditor = "true"))
	static bool IsShowingSky();

	/** Saves the choice and applies it to the editor world (and the Play world, if running). */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Stage", meta = (CallInEditor = "true"))
	static void SetShowSky(bool bShow);
};
