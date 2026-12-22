// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * Lights cannot be edited in Shot Design's scene view.
 *
 * Scene view's edit target is master, and what it shows for a light is the scene clips + manifest: a shot that keys
 * a light setting keeps its own value, every other shot shows the manifest's snapshot of master (regenerated on shot
 * exit / Shot Design entry). An edit there would be written to master at once by AUsdStageActor's write-back (every
 * light input, the transform and visibility - there is no engine switch to stop it) and still not show. So instead of
 * a preview, lights are locked: they are dropped from the editor selection (which keeps the Details panel and the
 * gizmo off them) and the Outliner eye refuses them, with a one-time notice per scene-view visit.
 *
 * Agent tools (set_prim_attrs and the like) write USD directly and are not covered.
 *
 * WIDENED 2026-11-05 (lead: users were moving props in scene view): the WHOLE selection is dropped in scene view, not
 * just lights - the same write-back to master applies to every prim. The class keeps its name for the outliner's
 * light-eye check (IsLightRigPathOrAncestor).
 */
class FTheatreSceneViewLightLock
{
public:
	static void Startup();
	static void Shutdown();

	/** Shot Design with no shot loaded. */
	static bool IsSceneView();

	/** A prim under /world/<scope>/lightrig, the rig itself, or one of its ancestors (whose visibility toggle cascades
	 *  onto every light). */
	static bool IsLightRigPathOrAncestor(const FString& PrimPath);

	/** Shows the notice, once per scene-view visit. */
	static void NotifyBlocked();

	/** Scene-view edge (FTheatreEditorModule::UpdateSceneViewChrome): drops the selection on entry and
	 *  re-arms the notice on exit. */
	static void OnSceneViewChanged(bool bInSceneView);

private:
	static void OnSelectionChanged(UObject* Object);
	static void StripSelection(bool bNotify);
};
