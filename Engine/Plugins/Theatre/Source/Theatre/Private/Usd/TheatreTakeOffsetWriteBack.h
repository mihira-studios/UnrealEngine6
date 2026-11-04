// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

/**
 * Routes a viewport / details edit of a TAKE-ANIMATED prim into the reserved per-shot offset op instead
 * of UE's stock write-back.
 *
 * The stock write-back (UnrealToUsd::ConvertSceneComponent -> ForceMatrixXform) runs on every watched
 * property edit; for a prim whose xform ops are time-sampled by a take it bakes EVERY composed sample into
 * the edit target (`edits`) as an xformOp:transform track and rewrites xformOpOrder there. Takes outrank
 * `edits`, so the edit is inert while the take is active and silently replays the old animation once the
 * take is removed. Lead ruling 2026-10-08: the edit is an OFFSET composed on top of the take.
 *
 * Contract shared with theatre_py's primlib/_xform_offset.py: the op is `xformOp:transform:theatreOffset`,
 * first in the take's order (outermost: local = take * offset), declared valueless in the take layer, and
 * valued in `edits` as ONE time sample (a default does not survive value-clip templating).
 *
 * Bound to AUsdStageActor::TransformWriteBackOverride (an engine-side THEATRE hook). Static prims are
 * left to the stock path untouched.
 */
namespace TheatreTakeOffsetWriteBack
{
	void Register();
	void Unregister();
}
