// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * The two halves of "a click in the 3D view places something there", shared by every click-to-place tool: GenAnim's Add Marks
 * (FTheatreGenAnimPlacementInput) and choreoGRAPH's Add Marks (UTheatreRouteEditService). Moved here verbatim from
 * TheatreGenAnimEditorSubsystem.cpp, which had copy-adapted them from TheatreWaypointEditorSubsystem.cpp (PF1).
 *
 * Both are meant to be called from an IInputProcessor, i.e. BEFORE Slate routes the event. Game thread only.
 */
namespace TheatreViewportClick
{
	/**
	 * Whether the cursor is over the 3D view itself rather than any UI on top of it (a card, the tray, the transport controls).
	 * Must run PRE Slate routing: a click on an overlay is still geometrically over the viewport and would deproject perfectly well.
	 */
	THEATRE_API bool IsCursorOverViewport(const FVector2D& ScreenPosition);

	/**
	 * Deproject a screen position onto the scene: the surface under the cursor, else a default distance along the view ray.
	 * Theatre shell: ITheatreViewportService::GetDropWorldLocation. Stock editor: the first active level viewport's trace.
	 * False when the point is not over a viewport.
	 */
	THEATRE_API bool ResolveWorldLocation(const FVector2D& ScreenPosition, FVector& OutLocation);
}
