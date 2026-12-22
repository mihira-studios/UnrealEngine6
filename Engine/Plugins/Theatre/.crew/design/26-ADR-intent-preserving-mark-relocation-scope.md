# ADR — Intent-Preserving Mark Relocation: v1 Scope

> ## ⚠ SUPERSEDED — DEAD FOR v1. DO NOT BUILD ANY OF THIS.
>
> **Lead ruling, 2026-08-25:** agent-proposed mark relocation is out of v1 entirely. On an infeasible
> mark the system **reports the failure and stops**; the human extends the mark's time, moves the
> mark, or changes the set. Recorded as amendment **A6** in
> `21-brief-agent-driven-procedural-animation.md`, which also lists the two places in the brief body
> this overturns. Consequences for the C++/Python surface are in
> `33-ADR-bounded-aabb-nav-solve.md` (open item 3, now resolved).
>
> **Nothing in this document survives as a v1 decision.** D1's candidate generation was already
> amended by ADR 30; D2's three-term scoring function is withdrawn; D3 was a statement of scope gaps
> that are now simply wider.
>
> **What this means concretely — do not build:** `UTheatreStatics::GetReachableCandidatesNear`,
> `blocklib/score_mark_candidates.py`, or `FTheatreMarkSection::bUsedAlternative`.
>
> **Retained** as the record of what intent-preserving relocation would have required, for whenever
> it is reconsidered. It is a genuinely two-way door — the reason it died is scope, not a defect in
> the approach.

**Status:** SUPERSEDED — dead for v1 (was: Proposed — awaiting lead ratification). **Two-way door** (a scoring function's weights and
term set are cheap to retune or extend later — this ADR ratifies the v1/stretch *boundary*, not a
fixed algorithm).
**Companion doc:** `.crew/design/22-architecture-agent-driven-procedural-animation.md` §3.2, §4.
**Precedent grounded in shipped code:** `C:\dev\python\theatre_py\python\querylib\{score_camera_candidates.py,check_camera_los.py,do_raycast.py,get_bounds_centroid.py}`.

---

## Context

When a mark is infeasible (unreachable on the navmesh, or reachable only in a way that breaks the
leg's timing budget), the brief requires the agent to propose the closest reachable alternative that
**best preserves the mark's original intent** — never silently drop the mark, never silently
"succeed" with a degraded result the human wasn't told about. "Intent" is underspecified in the
brief on purpose (facing direction, line-of-sight to a target prop, or the mark's *functional*
purpose, e.g. "reach for a prop" implying proximity+orientation to that prop matters more than raw
distance) — scoping how much of that is realistically buildable in v1 is explicitly named as
architect/engineer work, not resolved in the brief.

This codebase already has a working precedent for exactly this shape of problem:
`querylib/score_camera_candidates.py` scores camera candidate points by directional alignment
(`dot(unit(candidate - target), unit(desired_direction))`), returns a descending-sorted list of
`{"point": [...], "score": ...}`. `check_camera_los.py` already implements a subject-aware,
AABB-capped raycast LOS check. `get_bounds_centroid.py` already aggregates AABBs (skel-aware) for a
group of prims. None of these were written for character blocking, but their *shape* — pure,
UE-coords, dot-product/raycast-based scoring over candidate points — is directly reusable.

---

## Decision — v1: a 3-term weighted scoring function; functional-purpose reasoning is explicitly out of scope

**D1. Candidate generation.** For an infeasible mark, generate candidates via the navmesh itself —
`UNavigationSystemV1::ProjectPointToNavigation` for the nearest on-mesh point, plus a bounded ring/
grid of `GetRandomReachablePointInRadius`-style samples around the original mark within a capped
search radius (default 500cm — a two-way-door tunable, not escalated). This requires a new
`UTheatreStatics::GetReachableCandidatesNear` C++ wrapper (the Recast query surface, same convention
as `SolveBlockingPath` — Python does not talk to Recast directly).

**D2. v1 scoring — three terms, data-driven by what the mark actually declares:**

```python
# theatre_py/python/blocklib/score_mark_candidates.py — modeled directly on
# querylib/score_camera_candidates.py's style: pure function, UE coords, sorted output.
def score_mark_candidates(candidates: list, original_mark: dict,
                          desired_facing: list | None = None,
                          target_prim_aabb: dict | None = None,
                          weights: dict | None = None) -> list:
    """
    score = -w_dist * normalized_distance(candidate, original_mark)
            + w_facing * facing_alignment(candidate, desired_facing)      [if desired_facing given]
            + w_target * target_proximity_and_los(candidate, target_prim_aabb)  [if target given]

    Returns candidates sorted descending by score, each carrying a
    "components" breakdown so the rationale surfaced to the human
    (via clarification_needed) is never a bare number.
    """
```

- **Distance penalty (always active).** Straight-line distance from the original mark, normalized
  against the search radius. Always the baseline term — an alternative twice as far for no reason is
  always worse, all else equal.
- **Facing preservation (active iff the mark declared a non-default `DesiredFacing`).** Reuses
  `score_camera_candidates`'s exact dot-product math: alignment between the candidate's facing
  requirement and the original desired facing.
- **Target-prim proximity/LOS (active iff the mark declared a `TargetPrimPath`).** Reuses
  `check_camera_los`'s raycast-with-AABB-cap pattern and `get_bounds_centroid`'s AABB aggregation:
  candidates closer to, and with unobstructed LOS to, the target prim's AABB score higher. This is
  the mechanism for "reach for a prop" style actions — proximity+orientation to the *target*, not
  just the mark point, matters more than raw distance from the original mark.

Default weights (two-way door, tune later): `w_dist=0.4, w_facing=0.35, w_target=0.25` when all three
terms are active; renormalized when a term is inactive (e.g., no `TargetPrimPath` → distance/facing
only, weights renormalized to sum to 1).

**D3. What is explicitly OUT of v1 — named, not silently dropped.** Full "functional purpose"
reasoning — e.g., understanding that a "pick up a cup" action implies a specific hand-reach envelope,
approach angle, and grasp point, not just torso-level proximity to the cup's AABB — **is not
implementable in v1** without deeper per-action metadata (reach envelopes, grasp points, approach
cones) that the curated action library does not currently author. This is being honest about a real
gap, not a placeholder: building this properly would require extending the action library's schema
before the scoring function could use it, which is out of this architecture's v1 scope. **Stretch,
explicitly deferred:**
- Per-action declared "requires" metadata beyond a single target prim (reach envelope, approach cone,
  grasp point).
- Multi-mark cascading re-solve (v1 re-scores only the failing leg's own candidates; it does not
  re-plan neighboring legs even if a better global solution exists) — consistent with the brief's
  closed "no cascading invalidation" decision, restated here because it also bounds this scoring
  function's scope, not just the take-versioning model.

### Why two-way

The exact weights, the search-radius constant, and even the three-term shape are all cheap to
retune or extend once real mark-solve data exists — nothing here is a schema or a public contract.
What's being ratified is the **v1/stretch boundary**: that functional-purpose reasoning is honestly
out of scope now, not a promise to deliver it later without new action-metadata authoring work.

### Rejected alternatives

- **Nearest-point-on-navmesh only (no scoring).** Rejected as explicitly insufficient per the brief's
  own framing ("this needs an actual algorithmic approach, not nearest-point-on-navmesh") — raw
  distance ignores facing and target-proximity entirely, which the Kattappa walk-and-lift validation
  shot plausibly depends on (the "lift" action almost certainly cares about orientation/proximity to
  whatever is being lifted, not just standing somewhere nearby).
- **Full functional-purpose reasoning in v1** (attempting grasp-envelope/approach-angle modeling
  now). Rejected: the curated action library has no metadata to reason over yet; building the scoring
  math without the data it needs to consume would be speculative complexity with nothing to validate
  it against.
- **A generic ML-learned scoring model instead of a hand-weighted function.** Rejected as
  over-engineering for v1 — the existing `score_camera_candidates.py` precedent shows a simple,
  interpretable, hand-weighted function is exactly this team's established pattern for this class of
  problem, and interpretability matters here specifically because the score's components are what
  gets surfaced to the human as the rationale (an opaque model score would fail the "explained
  rationale" acceptance criterion).

---

## Consequences

- **Positive:** reuses proven, already-shipped scoring/LOS/AABB code patterns almost verbatim;
  produces a human-readable rationale (component breakdown) for free, satisfying the "never silently
  succeed" acceptance criterion structurally; cheap to retune post-launch.
- **Negative / accepted:** v1 cannot faithfully reason about "why" an action needs proximity beyond a
  single declared target prim — a mark relocated to be "close to the prop" may still be a poor grasp
  position for that specific action. This is accepted, not hidden — flagged in the rationale text
  itself when a mark's action isn't a simple target-prim case.
- **Deferred:** richer per-action metadata (reach envelope, approach cone, grasp point) and the
  scoring terms that would consume it; multi-mark cascading re-solve.

---

## Ratification checklist for the lead

1. **D1–D2 accepted?** Navmesh-based candidate generation; the 3-term weighted scoring function with
   the stated default weights and renormalization rule.
2. **D3 accepted as the honest v1 boundary?** Functional-purpose/reach-envelope reasoning is
   explicitly deferred, not silently approximated as "good enough" by the 3-term function.
3. **Search radius (500cm) and default weights accepted** as two-way-door tunables?

> **Ratification record:** _pending._
