// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * The scene camera (`cam_<scope>`) is Theatre-managed: the final shot camera's values are baked onto
 * it when a shot is exited, so it is never selected, moved, renamed or deleted by hand.
 */
namespace TheatreSceneCamera
{
	/**
	 * True when PrimPath is a prim the editor must never select:
	 *   - `/world/{s}/cameras/cam_{s}`, anything under it (`.../cam_{s}/...`) or one of its properties
	 *     (`.../cam_{s}.focalLength`), where {s} is the SAME scope segment in both places; or
	 *   - `/world/{s}/cameras` itself (moving the scope moves the scene camera).
	 *
	 * Pure string logic: the scope is read from the path, never from MVL_SCOPE.
	 *
	 * MIRRORS C:\dev\python\theatre_py\mcp_server\scene_camera_guard.py (SCENE_CAMERA and CAMERAS_SCOPE
	 * regexes). The two MUST change together.
	 */
	THEATRE_API bool IsProtectedPrimPath(FStringView PrimPath);

	/**
	 * The UI-side refusal for an action that would OPEN, PILOT or EDIT PrimPath (Camera Console, outliner
	 * pilot, structural ops). Returns true (and the caller must bail out) when PrimPath is protected: logs
	 * a Warning naming Action + path and shows a toast. Returns false, silently, for any other path.
	 *
	 * NOT for read-only uses (FindSceneCameraActor, GetGeneratedComponent, ResolveActorForPrimPath) and
	 * NOT for scene mode's own view-through, which never goes through a prim-path entry point.
	 */
	THEATRE_API bool RefuseProtectedPrimPath(FStringView PrimPath, const TCHAR* Action);
}
