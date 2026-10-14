// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// SPIKE S1 (doc 71 section S1, Revision 3) - the montage root-motion harness. Console commands are registered in the .cpp.
//
// 2026-10-13 (doc 89a slice X1): the motion-warping adapter that used to live here (UTheatreMontageSpikeWarpAdapter) was LIFTED
// verbatim into production as UTheatreRouteMontageWarpAdapter (Blocking/TheatreRouteMontage.h), together with the root-motion
// consumer, the warp-target geometry, the hand-off rule and the P4 descent. The spike now runs through that code and is its
// regression harness (its CSVs must stay byte-identical). Nothing reflected is declared here any more.
// =====================================================================================

#include "CoreMinimal.h"
