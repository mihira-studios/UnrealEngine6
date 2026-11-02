# 67 — ADR: one "place with slots" schema for sit sockets, moment spots and group marks

Status: **RATIFIED with amendments R67-1 and R67-2** (lead, 2026-10-07: *"rat-i-fied"*). Proposed by the Architect
2026-10-06 (revision 2 folds in doc 73 — A3, A4, A6). One-way door. **Where the amendments below conflict with the
body, the amendments win.**

## Amendments (ratified with the ADR, 2026-10-07)
**R67-1: sit places re-snap to the anchor's real surface.** For `kind = "sit"`, `translate` is the authored click
point. At plan time (and at placement) the validator casts a short vertical probe **against the anchor prim only**
within a ±window (proposal: from the profile's warp tolerance) and uses the hit as the seat height. Validity adds a
**surface-contact** check: no anchor surface within the window means INVALID ("no seat surface under S1"), never a
floating or sunken seat. Rationale: blockout benches are sized by scale, and a blockout sweep swaps the anchor's
geometry at the same path. With the orthonormalised anchor frame alone, the seat would stay where the old surface
was, and the height-band check would not catch it. `spot` and `groupMark` places snap to ground/navmesh at plan time
as the solver already does; they don't use this anchor probe.

**R67-2: renames carry places along.** The structural rename path (`Store->Request*` rename → its `theatre_dispatch`
atomic) also rewrites `theatre:place:anchorPath` on every place in the shot's direction file whose anchor is the
renamed prim or one of its descendants (prefix rewrite), in the same undo step, honouring the `save` flag (73-A4).
ORPHANED remains the loud safety net for **deleted** anchors and for renames done outside Theatre's rename path.
Architecture: doc 66 §4, §6.1, §8.1, §9.
Rulings in force: RULED 65-R3 (sit sockets are dynamic, per shot, placed by right-click on any surface of sittable
height, nothing written into the asset); RULED 65-R7 (drag-to-meet, "Moment here", "Interact with…").
The unifying idea ("sockets, spots and group marks are all a place with slots") is Claude's proposal in doc 65,
accepted there as the UX basis — not a ruling on the schema.

## Context
Three features need a location that characters go *to*, with one or more standing/sitting positions, each with a
facing and sometimes a role: a sit socket on a wall (1 slot), a shove spot (attacker + victim slots spaced by the
paired clip), a group mark (N formation slots). All three are per shot, must survive the anchor being moved, must
be agent-addressable, and must fail loudly when the thing they sit on disappears.

Constraints verified in source: a `rel` authored in a referenced file is dropped when its target lies outside the
reference's namespace, with no composition error (doc 53 §4.2, tested in usd-core); take data is written only via
Sdf into its own file, never the edit target (doc 53 §4.1); `/world/{scope}/takes` is hidden in the outliner
(D16(9)).

## Options considered
| | Option | Verdict |
|---|---|---|
| O1 | **One `place` prim type** (typeless + `theatre:place:*`) with child `slot` prims; occupancy (who uses which slot) lives with the referencer (beat, moment, group) | **Chosen** |
| O2 | Three schemas (socket / spot / groupMark) | Rejected: three validators, three agent surfaces, three orphan rules for the same geometry problem; a group "filling a moment role" (N6) would need cross-schema joins |
| O3 | Places as UE-side actors / uasset data (like `BP_SmartBench`) | Rejected: never reaches USD (65 fact on `BP_SmartBench`), violates D2 and agent addressability |
| O4 | Slots authored as children of the anchor prim (`/world/sq01/env/wall_03/sitSocket`) | Rejected: writes into the composed asset namespace (edits/lay), shadow hazard (doc 53 §4.4(i)), and an unloaded payload hides it |
| O5 | Store occupancy on the slot (`slot.occupant = hero1_1`) | Rejected: a second writer of "who is in the moment" next to the moment itself; two copies disagree |

## Decision (proposed)
Places live in the **direction file** (ADR 68) under `/_direction/places/pl_<8hex>` (composed
`/world/{scope}/takes/_direction/places/…`).

```
pl_<8hex>                         def (typeless)
  token    theatre:place:kind         = "sit" | "spot" | "groupMark"
  string   theatre:place:placeId      = RFC-4122 GUID (identity; prim name = first 8 hex, never renamed)
  string   theatre:place:anchorPath   = "/world/sq01/env/wall_03"  | ""  ("" = world-anchored)
  double3  theatre:place:translate    = place origin in the ANCHOR FRAME, stage units
  vector3d theatre:place:facing       = place forward in the ANCHOR FRAME, unit, horizontal after composition
  token[]  theatre:place:slotOrder    = ["s0","s1",…]
  int      theatre:place:nextSlot
  string   theatre:place:provenance   = e.g. "provider:gasp.shove" | "formation:line:120cm" | "click"  (informational)
  s0 … sN                         def
    double3  theatre:place:slot:translate  (PLACE frame, stage units)
    vector3d theatre:place:slot:facing     (PLACE frame, unit)
    token    theatre:place:slot:role       ("seat" | provider role token e.g. "attacker" | "member")
```

**Anchor frame (the one invented transform — defined exactly).** `A(t) = orthonormalize(L2W(anchor, t))`: the
anchor's composed local-to-world, with scale and shear removed by `Gf.Matrix4d.GetOrthonormalized()` (the call
already used for facing in theatre_py), translation kept. **Authoring and validation** use `A(shot start)` (the shot
root's `startTimeCode`). **Moving anchors are allowed** (73-A6, CLAUDE accepted): when the anchor is a prim driven by
a Route take, the sim reads `A(t)` from that prop's **bake**; the anchor must be stationary from the start of the
sitter's approach until seated (checked: the anchor's baked transform over that window varies by ≤ the sit
warp's position/facing tolerance from `profiles/sit.json`; otherwise the sitter's bake is refused with the frames
named); after seated, the sitter is attached and follows `A(t)`. A seat that moves while he sits into it is "later"
(73-A6). World anchor (`""`) ⇒ `A = identity`. Rationale: a non-uniformly scaled
anchor (blockout pillars authored `[0.4, 0.4, 3.0]`, CLAUDE.md scale note) must not stretch a seat offset.
Consequence, stated: re-scaling the anchor does **not** move the place; translating or rotating it does.

**World resolution.** `slot_world = A · P · s`, where `P` = rigid transform from `translate` + `facing` (facing
rotates about the **stage up axis**), and `s` likewise. Up is always the stage up axis: sitting, standing and
formations are upright by definition. If the composed slot facing has a vertical component > the provider's
facing tolerance (anchor tilted), the place is INVALID with that reason.

**Facing as a vector, not a quaternion or a yaw number.** A direction vector converts with the existing
`ue_dir_to_usd` / `usd_dir_to_ue` helpers. A stored UE yaw would be a UE convention inside USD; a quaternion would
need a local-axis convention for "forward" that Theatre does not define for non-camera prims in USD space. Both
are the silent-transform class of bug.

**Occupancy lives with the referencer** (O5 rejected): a sit beat holds `placeRef` + `placeSlot`; a moment
participant holds `slot`; a group member's mark holds `placeRef` + `placeSlot`. The place is geometry only.

**States (derived, never stored), first match wins:**
| State | Rule | Effect |
|---|---|---|
| ORPHANED | `anchorPath` non-empty and resolves to no valid prim on the composed stage | Loud on card + `get_shot_direction`; every referencing take refuses to bake. **Never re-attached** to a similarly named prim. Repair = director re-places or deletes. |
| INVALID | Validator verdict (sit: height band, depth, approach clearance per entry direction from `profiles/sit.json`; spot: slot spacing vs measured paired range; groupMark: slot clearance ≥ 2 × agent radius) | Shown with reasons; bake allowed only for spot spacing warnings (stylistic), refused for sit geometry the clips cannot reach |
| OK | otherwise | — |

Validity is **computed, not stored** (doc 53 §7 principle): the C++ validator (it needs ground/navmesh traces) runs
at placement and again at plan time; agents reach it through an editor-only query.

**Hash participation.** A place referenced by a take enters that take's `inputHash` as its canonical attributes plus
`A(shot start)` (row-major, `float.hex()`). Moving the wall makes every dependent take STALE. If the anchor is a
Route-take prop, the sitter additionally carries a **dependent edge** on that prop's active bake artifact (doc 66
§6.1/§6.3): re-baking the prop makes the sitter STALE; the prop never joins the sitter's island. Props bake
instantly, so the prop is always solved first.

**Writes.** `stagelib.create_place / move_place / set_place_slots / delete_place` write only the direction file and
take `save: bool = True` (RULED 73-A4).

## Consequences
- One validator interface, one agent surface (`stagelib.create_place/move_place/set_place_slots/delete_place`),
  one orphan rule for three features; "group fills a moment role" is a slot-role assignment, not a join.
- Deleting a place that is referenced is refused with the referencers listed (no dangling `placeRef`).
- Anchors driven by a Route take are supported under the stationary-until-seated rule above (73-A6); anchors
  animated by anything other than a Route take bake (e.g. an imported anim take) are evaluated from the composed
  stage per step with the same stationary check.
- A dependency cycle (the anchor prop looks at its own sitter) is refused at plan time (doc 66 §6.1).
- ~~Anchor renames orphan the place.~~ **Superseded by R67-2:** renames through Theatre's rename path rewrite
  `anchorPath`. Only deletions, or renames done outside Theatre, orphan a place (loud, never silent).
- Re-scaling or re-geometrying a sit anchor no longer leaves the seat behind (R67-1): it re-snaps to the surface, or
  goes INVALID with a reason.

## What would make this wrong
- If directors need to sit into a seat that is already moving (73-A6 defers it): the stationary check refuses those
  shots today. Fix path is solver-side (warp to a moving target); the schema does not change.
- If a provider needs slot data that is not a rigid (translate + facing) — e.g. a hand-hold target, a seat
  *height* distinct from the slot origin — slots grow typed extra attributes; a new `kind` would be a migration only
  if the slot meaning itself changed.
- If the orthonormalised frame is not what directors expect on scaled anchors (they expect the seat to stretch
  with a stretched bench), this is a silent mismatch of intent — S0's sit measurement must be checked on a scaled
  blockout bench before ratification.
