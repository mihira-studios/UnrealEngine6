// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavCoords.h"

#include <type_traits>

// The only Recast header this TU needs. RecastLargeWorldCoordinates.h has no dependency beyond
// <limits>, so this stays a near-zero-cost include.
#include "Recast/RecastLargeWorldCoordinates.h"

/**
 *  TheatreNavCoords.h is entirely inline, so this TU exists solely to hold the one thing that header
 *  promises but cannot check for itself: that `rcReal` really is `double` in this engine tree.
 *
 *  Why it matters. Every conversion helper in that header takes and returns `double`, deliberately,
 *  so the header needs no Recast include. That is only correct while `rcReal` is `double`. Epic gates
 *  it on RC_LARGE_WORLD_COORDINATES_DISABLED (RecastLargeWorldCoordinates.h:8-18), which is 0 in this
 *  tree — so `rcReal` is `double` (`:16`). If that ever flips, or Theatre is rebased onto a tree where
 *  it is set, every `double*` handed to Recast becomes a silent reinterpretation of a float buffer:
 *  half the values garbage, no compile error, no runtime error, a navmesh built from noise.
 *
 *  Failing the build is the correct response, which is what this does.
 */
static_assert(
	sizeof(rcReal) == sizeof(double),
	"rcReal is not double in this engine tree (RC_LARGE_WORLD_COORDINATES_DISABLED is set). "
	"TheatreNavCoords.h's double-based helpers would silently reinterpret float buffers. "
	"Either restore LWC for Navmesh, or change the helpers to take rcReal and accept the Recast "
	"include in Public/ — do not simply relax this assert.");

static_assert(
	std::is_same_v<rcReal, double>,
	"rcReal has the same size as double but is not double. TheatreNavCoords.h's helpers assume the "
	"exact type, not just the width.");
