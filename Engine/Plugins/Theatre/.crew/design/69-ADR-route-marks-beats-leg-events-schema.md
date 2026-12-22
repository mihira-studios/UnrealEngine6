# 69 — ADR: marks, beats and leg events inside the Route take file

Status: **RATIFIED with amendments R69-1, R69-2 and clarification C69-1** (lead, 2026-10-07: *"rat-i-fied"*).
Proposed by the Architect 2026-10-06 (revision 2 folds in doc 73 — A1 last-mark end behaviour, A3 no GenAnim
compatibility, A4 save flag, A5 intent-only moment chips, A8 per-leg orient/face offset and Ease: None).
One-way door. **Where the amendments conflict with the body, the amendments win.**

## Amendments (ratified with the ADR, 2026-10-07)
**R69-1: a leg event's crossing is DERIVED, not authored.** Authored on `eNNN`: `kind`, `obstaclePath`, an optional
`provider`/`variant` pin, and an optional director **pin** (`theatre:route:event:pinned = true` plus `crossPoint` /
`crossDirection`) for the rare case where the exact crossing matters. Unpinned (the default), `crossPoint` and
`crossDirection` are **plan outputs**, computed from where the leg meets the obstacle and recorded in the plan/bake,
not in the authored file. If the leg no longer crosses `obstaclePath` after an edit (e.g. a mark drag), the event is
**INVALID** with the reason and the card offers "remove" or "keep and re-route through the obstacle" (board C's undo
toast). It is never silently kept at a stale world point.

**R69-2: Theatre's rename path rewrites EVERY stored prim-path string (generalises R67-2).** The structural rename
atomic rewrites, by prefix, every prim-path string in the shot's route files and direction file:
`theatre:place:anchorPath` (ADR 67), `theatre:route:event:obstaclePath`, `theatre:route:beat:target` (prim-path
form), moment participant `primPath` and group member `primPath` (ADR 68), and the take's own character/prim link.
This happens in the same undo step and honours the `save` flag. ORPHANED/LINK_BROKEN remain loud safety nets for
deletions and for renames done outside Theatre.

**C69-1: `untilShotEnd` means "through the end of the SIM range", including the post-roll** (73-A1), so a seated or
idle final beat never ends at the last shot frame and pops during the post-roll. The attribute name stays; its
meaning is the sim range. Architecture: doc 66 §4, §6.4, §9. Answers doc 64 Q3; doc 64 Q1 is answered here by 73-A1.
Rulings in force: D3 (travel counts from departure of the previous mark), D5 (gait on mark N applies to the leg INTO
N), D13 (pass-through vs stop marks), D15 (travel optional, auto = walk; START row fixed), D16(2)/(3)/(5) (auto gait
when travel is set; START facing = placed yaw; a standing turn happens inside the hold), RULED 64-R6 (start mark =
position at first frame), RULED 65-R1 (actions on marks re-enter scope), RULED 65-R10 (cameras get plain marks and
legs, no special camera leg types). The beat / leg-event / moment *model* is Claude's proposal accepted in doc 65
as the UX basis; its storage is this ADR's proposal.

## Context
The Route take is greenfield (RULED 73-A3: GenAnim takes are deleted, no compatibility owed). The as-built GenAnim
take is used only as evidence of what worked: serial child prims ordered by `token[] markOrder`
(`_gen_anim.py:70-96`). Doc 65 replaces "hold + turn" with an ordered beat stack, adds events on legs, and
needs one mark format that means the same thing for Character, Prop and Camera bodies (64-Q3: "switching solvers
silently changes what the marks mean").

## Options considered
| | Option | Verdict |
|---|---|---|
| O1 | **Serial child prims + explicit order lists at every level** (`markOrder`, `beatOrder`, `eventOrder`), never renamed | **Chosen** — the as-built GenAnim pattern (doc 53 §13.5) extended one level down |
| O2 | Beats as parallel arrays on the mark (`token[] beatKinds`, `double[] beatDurations`, …) | Rejected: per-kind params (target, placeRef, momentRef) make ragged arrays; a reorder rewrites every array and a partial write misaligns them silently |
| O3 | Child-prim order (`reorder nameChildren`) for ordering | Rejected in doc 53 §13.5 (per-layer list-op metadata, lost by tools/flattening) |
| O4 | Keep `hold` + `turn` on marks and add beats beside them | Rejected: two representations of time-at-mark; they will disagree |

## Decision (proposed)

### Mark (`mNNN`, child of the take)
| Attribute | Type | Meaning / rule |
|---|---|---|
| `theatre:route:position` | `double3` | USD world, stage units, via `ue_loc_to_usd_d` (double end to end — the `Vec3f` rounding lesson, CLAUDE.md "Agent Camera Moves"). **Unauthored iff `placeRef` is authored** (position then derives from the place slot, ADR 67). |
| `theatre:route:heightMode` | token | `ground` (projected to ground/navmesh at plan time; the authored value is the click) \| `free` (exact 3D). Character: `ground` only in v1. Prop/Camera default `free`. |
| `theatre:route:legPath` | token | leg INTO this mark (D5 placement): `navmesh` \| `direct`. Unauthored on START. Character default `navmesh`; Prop/Camera `direct` only in v1 (props on navmesh = 65 non-goal: refused with reason "not built"). |
| `theatre:route:travelSeconds` | double | leg INTO this mark, D3 semantics; unauthored = natural pace (D15). |
| `theatre:route:gait` | token | Character only; `auto`/`walk`/`run`/`sprint` (D5, D16(2)). |
| `theatre:route:ease` | token | Prop/Camera only; `none` (default — reproduces the Waypoint take's arc-length constant speed, 73-A8) \| `easeIn` \| `easeOut` \| `easeInOut`, applied to the leg's arc-length parameter. |
| `theatre:route:orient` | token | Prop only, leg INTO this mark (73-A8: per leg, replacing Waypoint's per-take `bAutoOrient`): `faceTravel` \| `fixed` (keeps the orientation it had at the leg's start). Unauthored on a leg = inherit the previous leg's value; first leg default `fixed`. |
| ~~`theatre:route:faceOffset`~~ | ~~quatd~~ | **SUPERSEDED 2026-11-17 (lead: "do it"), never built or written** - see `faceOffsetDeg` below. Was: Prop only, leg INTO this mark (73-A8: per leg, replacing per-take `RotationOffset`); rotation composed in the prim's USD-native local frame after `faceTravel`. Converted from the UE rotator by a new helper, golden-tested against `UTheatreWaypointTake::ComposePathRotation` (`TheatreWaypointTake.h:169-171`) **before Waypoint is deleted** (ADR 70). Agents never receive it as a quaternion. |
| `theatre:route:faceOffsetDeg` | double3 | **AMENDMENT 2026-11-17.** Prop only, leg INTO this mark (`faceTravel` or `fixed`): `[yaw, pitch, roll]` degrees, each in [-180, 180]; `[0, 0, 0]` is never stored (clear it). Yaw is added to the leg's heading (+ = to the right, UE yaw), so it turns in holds, snaps with a warning across a zero hold and lays a Follow Ground footprint like the heading; pitch (+ = nose up) then roll (+ = right side down) are about the prop's OWN right / forward axes (forward = rig +Y, right = -X), UE rotator order, about its origin, blended across a hold like the heading. Ground tilt and banking compose on top. Ignored (with a take warning) on a held prop and a convoy follower. Why degrees, not the quatd above: the tray edits three numbers, and a quaternion does not convert back to the numbers typed (yaw 180 = pitch 180 + roll 180); and the quatd's Waypoint-era +X-forward local frame turns "pitch" into a roll on a Route prop (forward +Y, ruled 2026-10-12). Additive: an older build ignores it; fingerprint `;faceoff=route-faceoff/N` (a C++ CODE key) only on a marks-driven prop take with an offset. Code: theatre_py `_route_take.A_FACE_OFFSET`, `_route_kinematic._Orient` / `body_tilt_quat`; tests `test_route_face_offset.py`. |
| `theatre:route:holdSeconds` | double | **Prop/Camera only.** Characters express time at a mark only through beats (O4 rejected); a Character mark with `holdSeconds` authored is refused. |
| `theatre:route:endBehavior` | token | **Last mark only** (73-A1, CLAUDE accepted; resolves 64-Q1): `stop` (default; arrives on the authored timing, post-roll idles there) \| `walkOn` (the last mark is a pass-through; the post-roll keeps moving along the last heading at the arrival speed until the sim range ends). Character and Prop. Refused on any other mark, and `walkOn` refused when the last mark has beats or a hold. |
| `theatre:route:placeRef`, `theatre:route:placeSlot` | string, int | Mark stands on a place slot (sit approach, moment spot, group mark). |
| `theatre:route:beatOrder`, `theatre:route:eventOrder` | token[] | Same validation as `markOrder` (`_gen_anim.py:350-360`): duplicates and child mismatch are errors. Beats `bNNN`, events `eNNN`, one `nextSerial` per take. |

**Mark kind (derived, never stored — D13 generalised):** START = index 0; GOAL = last with `endBehavior = stop`;
GOAL_PASS = last with `walkOn` (timed at closest approach, like PASS); STOP = interior with ≥ 1 beat (Character) or
`holdSeconds > 0` (Prop/Camera); PASS = otherwise. This is the Waypoint mapping of 73-A8: a waypoint with a wait is
STOP, without one PASS.

**What PASS means per Body × legPath (the 64-Q3 answer — one format, meaning stated per body):**
| Body | legPath | PASS mark means | STOP/GOAL means |
|---|---|---|---|
| Character | navmesh | route hint; corner rounded, may miss the vertex ≈ 0.41 r; timing at closest approach (D13) | velocity 0 within 5.0 cm (D13) |
| Character | direct | straight polyline through the mark, corner rounded as above | same |
| Prop / Camera | direct | the curve passes **exactly** through the mark (Catmull-Rom interpolates its control points) | curve split; velocity 0 at the mark |

Body is derived from the prim and never switchable (ADR 70), so the only switch a director has is `legPath` on a
Character, and the table states what it changes. This is not a hidden reinterpretation.

### Beat (`bNNN`, child of a mark)
| Attribute | Type | Rule |
|---|---|---|
| `theatre:route:beat:kind` | token | v1: `idle`, `turn`, `lookAround`, `sitOn`, `standUp`, `moment` (chip, ADR 68), `lookAt` (disabled until spike S4). Registry: `Content/Direction/direction_kinds.json`. |
| `theatre:route:beat:durationSeconds` | double | Unauthored = provider's natural length (clip length; `idle` requires a value unless `elastic` or `untilShotEnd`). For `turn`: total time at this beat = `max(duration, turn time)`, a longer turn extends it and warns — **D16(5) preserved exactly**. |
| `theatre:route:beat:elastic` | bool | Absorbs slack (moment waits, synced arrivals). Slack is split across elastic beats in proportion to their authored durations; none elastic ⇒ an implicit idle "waiting" segment is solved and shown, never hidden. |
| `theatre:route:beat:untilShotEnd` | bool | Only on the final beat of the GOAL mark (validated). |
| `theatre:route:beat:turnDegrees` | double | `turn`, relative; `+` = right (as built, doc 53 §10.3 — semantic, no conversion). |
| `theatre:route:beat:faceDirection` | vector3d | `turn` to an absolute direction: USD world, horizontal, via `ue_dir_to_usd` (never a stored UE yaw). |
| `theatre:route:beat:target` | string | `turn`/`lookAt` toward a prim path or `place:<placeId>`; a string, never a rel (doc 53 §4.2). |
| `theatre:route:beat:placeRef` / `placeSlot` | string / int | `sitOn` (the seat slot). The mark's own `placeRef` is the approach point. |
| `theatre:route:beat:momentRef` | string | `moment` chip. **A chip carries nothing else** — no provider, no variant (73-A5 door rule: moment intent lives in the moment, MMI's choice in the bake record). `provider`/`variant` on a `moment` beat is refused. |
| `theatre:route:beat:provider` / `variant` | token / string | Optional pin for **non-moment** beats only (montage-driven kinds: `sitOn`, `standUp`); unauthored = resolved by selectors (doc 66 §8). |

Exactly one of `turnDegrees` / `faceDirection` / `target` on a `turn` beat (validated). Beats on START run at the
shot's first frame on the start mark: with any beat on START the character stands on the mark at `first` and the
run-up is empty — the behaviour RULED 64-R6 already describes for a hold.

### Leg event (`eNNN`, child of the destination mark of the leg it sits on)
| Attribute | Type | Rule |
|---|---|---|
| `theatre:route:event:kind` | token | `vault` \| `hurdle` \| `mantle` (v1 content, `Traversal/*_1_0_*`; `climb` is the 2.5 m class, offered only if measured heights warrant) |
| `theatre:route:event:crossPoint` | double3 | USD world, where the root crosses the obstacle line |
| `theatre:route:event:crossDirection` | vector3d | USD world, horizontal |
| `theatre:route:event:obstaclePath` | string | the obstacle prim the planner detected (provenance + staleness: its world xform enters `inputHash`) |
| `theatre:route:event:provider` / `variant` | token / string | optional pin (vault content is sparse: `walk_F_Rfoot`, `run_F_Lfoot`, `stand_F_Lfoot` only, verified in `Traversal/Vault/`) |

The leg becomes: navmesh (or direct) to an entry point → MONTAGE (doc 66 §7.1) warped to `crossPoint` /
`crossDirection` → RECLAIM → navmesh to the mark. Events are ordered along the leg by `eventOrder`.

### Writes
All mark/beat/event atomics write only the route file and take `save: bool = True` (RULED 73-A4). No GenAnim
converter exists (RULED 73-A3).

## Consequences
- Every reorder is one attribute write; delete = prim + list entry in one `Sdf.ChangeBlock`; nothing is ever renamed,
  so agents can hold `m003/b002` across edits.
- Mark position has exactly one source: authored `position` **or** a place slot.
- Character time-at-mark = Σ beats, hold is derived (doc 65 model). A Prop/Camera keeps a plain hold, matching
  Waypoint parity (doc 66 §10.3).
- The schema is larger than GenAnim's; every attribute is validated on read and refused when inconsistent with the
  body (a `gait` on a prop mark is an error, not ignored).

## What would make this wrong
- If directors need beats **during** a leg (wave while walking) rather than at a mark: that is an upper-body layer on a
  leg (spike S4), which would need a `legBeats` container — additive, not a migration.
- If one beat must reference several targets (look from A to B) the single `target` string is too small; additive.
- If a Character must hit a PASS mark exactly while running (D13 notes it is not expressible in v1), the PASS row of
  the table changes meaning for that body — that would be a new `exact` flag, not a reinterpretation.
