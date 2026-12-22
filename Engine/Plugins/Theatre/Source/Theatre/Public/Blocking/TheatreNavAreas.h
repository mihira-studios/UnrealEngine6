// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"

/**
 *  ADR 33 Amendment A1 D10 — nav area policy.
 *
 *  Which geometry contributes walkable floor is decided by PRIM CATEGORY FIRST, then slope. Slope
 *  alone is not sufficient and never was: measured on bb3 sq01 (2026-08-26), 223 triangles in a tree
 *  canopy passed a 44-degree walkable-slope test in a single ~15m box containing two plants —
 *  `fol/ficutb1` contributed 81 walkable triangles, ALL of them more than a metre above the ground,
 *  and `fol/ficupa1` another 142. Rasterising that generates navmesh floor in the branches, and once
 *  those polygons exist dtNavMeshQuery::findNearestPoly can snap a mark onto them.
 *
 *  Zero Recast includes on purpose. The two area IDs are mirrored as constants rather than pulled
 *  from Recast.h so this header — and its tests — compile against Core alone. They are static_assert
 *  -checked against the real values at the one call site that includes Recast.
 */

/** Prim category, parsed from a Theatre USD path. Mirrors the stage convention in CLAUDE.md. */
enum class ETheatreNavCategory : uint8
{
	/** No prim path, or a path that does not match the convention. NOT walkable — see
	 *  TheatreNavAreas::IsCategoryWalkable for why this fails loud rather than permissive. */
	Unknown,
	Env,
	Prp,
	Fol,
	Chr,
	/** Matched the convention but named a category the policy does not know. Distinct from Unknown so
	 *  a new category added to the stage convention shows up as a specific finding rather than
	 *  blending into unattributed components. */
	Other
};

/** Result of applying the override attribute. Kept separate from the area ID so a malformed value is
 *  a reportable condition rather than a silent fallback to the category default. */
enum class ETheatreNavAreaOverride : uint8
{
	/** No `theatre:navArea` authored — use the category default. */
	Absent,
	Walkable,
	Blocking,
	/** Authored but unparseable. The caller MUST report this; see ResolveAreaId. */
	Malformed
};

namespace TheatreNavAreas
{
	/** Recast's RC_WALKABLE_AREA. 63, not 1 — it is the maximum value of rcSpanData's 6-bit area
	 *  field (Recast.h:736, :360). Mirrored so this header stays Recast-free. */
	constexpr uint8 WalkableAreaId = 63;

	/** Recast's RC_NULL_AREA (Recast.h:731). Blocks, never becomes floor. */
	constexpr uint8 NullAreaId = 0;

	/** The attribute name authored on a prim to override its category default.
	 *
	 *  ONE-WAY DOOR, ratified as such 2026-08-26. Once shots author this, its name, its value set and
	 *  its meaning-when-absent are a pipeline contract. Do not rename it, do not add a value without
	 *  deciding what an older build does when it reads that value. */
	inline const TCHAR* NavAreaAttributeName = TEXT("theatre:navArea");

	THEATRE_API const TCHAR* LexToString(ETheatreNavCategory InCategory);
	THEATRE_API const TCHAR* LexToString(ETheatreNavAreaOverride InOverride);

	/**
	 *  Parses the category from a Theatre prim path.
	 *
	 *  The convention is `/world/{scope}/{category}/...` (CLAUDE.md, "USD Stage Convention"), so the
	 *  category is the THIRD element. Deliberately positional rather than a substring search: a
	 *  substring match for "env" would classify `/world/sq01/prp/env_console1` as environment, which
	 *  is a silently-wrong walkability verdict on a prop.
	 *
	 *  An empty or non-conforming path yields Unknown. That case is real, not defensive — bb3 sq01
	 *  contains a 16.4km component that resolves no prim path at all and is present in every probe.
	 */
	THEATRE_API ETheatreNavCategory CategoryFromPrimPath(const FString& InPrimPath);

	/**
	 *  D10's category table: `env/` and `prp/` contribute floor; everything else blocks.
	 *
	 *  `prp/` is walkable by lead ruling 2026-08-26, overriding an earlier proposal that grouped it
	 *  with `fol/`. The reason is worth keeping: a blocking prop is an OBSTACLE, so a 30cm rock
	 *  half-buried in terrain would punch a hole in walkable ground and make the character path
	 *  AROUND it. Measured, `prp/grocka1` contributed 3443 walkable triangles all at ground level — a
	 *  rock to step over, not circle.
	 *
	 *  Unknown is NOT walkable, and that is a deliberate choice between two bad failures. If an
	 *  unattributed landscape is treated as blocking, the navmesh comes back empty and the failure is
	 *  obvious. If it is treated as walkable and it turns out to be a skybox or a backdrop, the solve
	 *  produces floor in the air and looks like it worked. Loud beats silent — but the caller must
	 *  still REPORT unattributed components, or the loud failure has no explanation attached.
	 */
	THEATRE_API bool IsCategoryWalkable(ETheatreNavCategory InCategory);

	/**
	 *  Parses a `theatre:navArea` attribute value.
	 *
	 *  Strict by design: exactly "walkable" or "null" (case-insensitive), empty means Absent, and
	 *  ANYTHING else is Malformed rather than silently falling back to the category default. This is
	 *  the open one-way door — ADR 33 A1 open sub-question 1 leaves the full value set undecided, and
	 *  a lenient parser would let a future value like an explicit Recast area ID be silently ignored
	 *  by an older build instead of rejected. A rejected value is a bug report; an ignored one is a
	 *  wrong navmesh.
	 */
	THEATRE_API ETheatreNavAreaOverride ParseNavAreaOverride(const FString& InAttributeValue);

	/**
	 *  The whole policy in one call: category default, overridden by the attribute where present.
	 *
	 *  @param InPrimPath        Prim path from FTheatreNavSourceSpan. May be empty.
	 *  @param InOverrideValue   Raw `theatre:navArea` value, or empty if the prim does not author it.
	 *  @param OutCategory       The parsed category, for reporting.
	 *  @param OutOverride       How the attribute was interpreted. A Malformed value falls back to the
	 *                           category default AND must be surfaced by the caller — returning an
	 *                           area ID silently would defeat the strict parse above.
	 *  @return                  WalkableAreaId or NullAreaId.
	 */
	THEATRE_API uint8 ResolveAreaId(
		const FString& InPrimPath,
		const FString& InOverrideValue,
		ETheatreNavCategory& OutCategory,
		ETheatreNavAreaOverride& OutOverride);
}
