// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * Engine-level backstop that keeps the scene camera (cam_<scope>) and its `cameras` scope out of the
 * editor's actor/component selection, whatever put them there: viewport click, marquee, outliner,
 * timeline, scripts. Bound to USelection::SelectionChangedEvent for the whole session, so it works
 * with or without an outliner panel open. Predicate: TheatreSceneCamera::IsProtectedPrimPath.
 *
 * Primary defence is at the source: every primitive of the scene camera's generated actor gets
 * bSelectable=false (re-applied on each AUsdStageActor stage load / resync, since the actor is
 * regenerated), so the viewport produces no hit proxy and a click passes through. The deselect pass
 * above is the backstop for non-click paths and for any regeneration we did not catch.
 *
 * Selection-only: it never touches piloting (SetPilotActor), scene-mode possession or the bake.
 */
namespace TheatreSceneCameraSelectionGuard
{
	void Install();
	void Uninstall();
}
