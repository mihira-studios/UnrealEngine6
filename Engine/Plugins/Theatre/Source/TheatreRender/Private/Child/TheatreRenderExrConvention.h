// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace TheatreRender::Child
{
	/**
	 * Rewrite one MRQ multi-part EXR in place to the Theatre conventions (lead, 2026-10-01: "5. yes and yes"; ADR 59):
	 *  - part "FinalImage" -> part "beauty", channels "beauty.R/G/B/A";
	 *  - part "depth" (RGBA float32 from the post-process pass) -> ONE float32 channel "depth.Z" (from depth.R);
	 *  - every other part (normal) is copied unchanged.
	 * Compression, windows and all other header attributes are preserved. Writes a sibling temp file, then replaces the
	 * original, so a failure never leaves a half-written frame. The replace is covered by ADR 59's carve-out (files this run
	 * created, in its own v###, before render_result.json).
	 *
	 * Why a post-step (main agent's decision): MRQ has no setting for either convention. The only LayerNameOverride setter is
	 * the burn-in widget node (MovieGraphWidgetRendererBaseNode.cpp:266), and the EXR writer writes every channel a pass
	 * provides (MoviePipelineEXROutput.cpp:507-517).
	 */
	bool RewriteExrToTheatreConvention(const FString& InPath, FString& OutError);
}
