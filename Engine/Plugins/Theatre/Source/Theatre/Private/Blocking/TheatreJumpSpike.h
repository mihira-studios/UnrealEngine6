// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// SPIKE J (doc 90 §5) - one ballistic gap jump in the 72 Hz fixed-step editor-world sim. LEAD-RUN. Writes nothing to USD.
// Console: Theatre.GenAnim.JumpSpike / Theatre.GenAnim.JumpSpike.Cancel (registered in the .cpp; usage and gates in its header).
// Throwaway with the spike; the production pieces it drives live in Blocking/TheatreRouteJump.{h,cpp} and the proxy's jump seam.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreJumpSpike
{
	/** True while a run owns the fixed step. */
	bool IsRunning();
}
