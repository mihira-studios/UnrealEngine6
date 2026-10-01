---
name: blockout-plan
description: The blockout_plan/1 format -- how to write a whole blockout (a room, an apartment, a house, a row of buildings) as one plan that validate_blockout_plan checks and build_blockout_plan builds deterministically, instead of hand-placing parts. Invoke before writing or fixing a blockout plan, when reading validate_blockout_plan's issues, or when deciding between a plan and hand-placed parts.
---

# Write the plan; the compiler builds it

A plan says **what** the blockout is: boxes, slabs, walls and their openings, in
centimetres, grouped into reusable types placed by instances. The compiler decides every
kit part, scale, pivot and prim name. The same plan always builds the same geometry, and
it is checked before anything touches the stage.

Build with a plan whenever you would otherwise invent a layout, or place more than a few
parts. Hand-place (create_assembly_draft / add_assembly_part / place_assembly_draft) only
for a small edit, or for what the format below refuses.

## Units and frames

- **UE centimetres. X right, Y forward, Z up. Yaw in degrees about +Z**, positive turning
  +X toward +Y. No metres, and no scale factors: every size is the dimension the thing
  should BE.
- The plan never deals with kit pivots. A box says where its **min corner** (`at`) or its
  **centre** (`center`) is; the compiler reads each kit item's measured extent and places
  its pivot so the box lands there.
- A **type** has its own frame. Its elements are in that frame, with the type's origin
  wherever is convenient (a room's corner, a crate's centre).
- An **instance** places a type: its origin goes to `at` in the site frame, rotated by
  `yaw`. `site` (optional; default origin [0, 0, 0], yaw 0) places the whole plan.

## The shape

```json
{
  "format": "blockout_plan/1",
  "plan_id": "flat_a",
  "site": {"origin": [0, 0, 0], "yaw": 0},
  "types": {
    "room": {"asset_type": "props", "elements": [
      {"id": "floor", "kind": "slab", "rect": [0, 0, 600, 450], "z": 0, "thickness": 20},
      {"id": "wall_s", "kind": "wall", "from": [0, 10], "to": [600, 10], "thickness": 20,
       "height": 280, "base_z": 20,
       "openings": [{"kind": "door", "offset": 80, "width": 90},
                    {"kind": "window", "offset": 300, "width": 200, "sill": 90, "head": 210,
                     "fill": "frame_tiled"}]}
    ]},
    "counter": {"elements": [{"id": "body", "kind": "box", "size": [240, 60, 90], "at": [0, 0, 0]}]},
    "chair": {"elements": [{"id": "seat", "kind": "box", "size": [45, 45, 45], "center": [0, 0, 22.5]}]}
  },
  "instances": [
    {"type": "room", "at": [0, 0, 0], "tag": "flat_shell"},
    {"type": "counter", "at": [340, 380, 20], "tag": "counter"},
    {"type": "chair", "at": [150, 200, 20], "yaw": 90, "tag": "chair"},
    {"type": "chair", "at": [230, 200, 20], "yaw": 270, "tag": "chair"}
  ]
}
```

- `plan_id`, type ids and element ids: lower_snake_case. Element ids are unique within a
  type. `tag` (defaults to the type id) becomes the placed prim's name, `<tag>_<N>`.
- `asset_type`: `props` (default) or `foliage`.
- **Instances of one type share one draft**: it is built once and placed N times. Repeat a
  thing with instances, never by copying its elements.
- **Types are assets** (`set-asset-structure`):
  - one type for the whole shell (floor, walls, ceiling);
  - one type per wild wall the brief named;
  - one type per furniture item.
  The example below is the whole-shell case.

## Elements (P0)

| kind | fields | notes |
|---|---|---|
| `box` | `id`, `size` [w, d, h], `at` [x, y, z] (min corner) **or** `center`, `yaw`?, `kit`? (`cube`) | `yaw` inside a type: multiples of 90 only |
| `mass` | as `box`, `kit` required | silhouettes: `cone`, `hemisphere`, `wedge`, `cylinder`, ... |
| `slab` | `id`, `rect` [x0, y0, x1, y1], `z` (its bottom), `thickness`, `kit`? (`slab`) | floors, ceilings, plinths |
| `wall` | `id`, `from` [x, y], `to` [x, y] (its centreline), `thickness`, `height`, `base_z`, `openings[]`, `kit`? (`cube`) | along X or along Y only |

**Openings** sit on a wall, measured along it from `from`:
`{kind: door | window | arch | gap, offset, width, sill?, head?, fill?}`.
- Defaults: a door is 0 to 210 cm, a window 90 to 210, an arch 0 to 240, a gap the full
  height.
- `fill`: `none` (a hole) or `frame_tiled`. `frame_tiled` fills the hole with `frame`
  tiles close to the frame's own size, **never one stretched frame** (blockout-assembly).
  Make windows a multiple of about 100 cm wide and tall, or the validator warns about the
  tiles' aspect.

**Walls that meet** at a corner or a T are fine: run each centreline to the shared point.
Doubled or crossing walls are errors.

## What the compiler does for you

- It splits each wall around its openings.
- It cuts a `cube` or `slab` part longer than 10x its kit size into segments, so every
  solved scale stays in band.
- It splits a type of more than 250 parts into several drafts, placed together.
- It names drafts `<plan_id>_<type>_<hash>`. Rebuilding an unchanged type reuses its
  draft, and a changed type gets a new one.

## Validation

`validate_blockout_plan` returns `ok`, `issues` (each with a `severity`, a `code`, the
`element` and a `hint`), `counts`, a rough `estimate` and the `expanded` build.
- **Errors block the build.** Fix every one and send the WHOLE plan again. Common ones:
  - `solids_interpenetrate`: two solids overlap by more than 1 cm. A wall standing IN a
    floor slab counts; set its `base_z` to the slab's top.
  - `instances_interpenetrate`: the same, between instances.
  - `opening_outside_wall`, `openings_overlap`, `bad_size`, `bad_anchor`,
    `unknown_kit_item`.
- **Warnings go to the director.** Examples:
  - a prior outside its usual range (door width, wall thickness);
  - `scale_out_of_band` on a part that can't be cut (a wrong-primitive signal: report it);
  - `instances_may_interpenetrate` for yawed instances, whose world-aligned boxes are loose;
  - `frame_tile_aspect`.
- **Refused in P0, each with its own code. Don't approximate these; say what's missing:**
  - `domain` blocks (`interior`, `building`, `block`, `exterior`): `domain_not_built`;
  - `scatter`: `scatter_not_built`;
  - polygon slabs: `polygon_not_built`;
  - `fill: arch`: `arch_fill_not_built`;
  - diagonal walls: `wall_not_axis_aligned`;
  - yaw inside a type that isn't a multiple of 90: `yaw_not_orthogonal` (yaw the
    instance instead).

## Building

`build_blockout_plan` validates again, refuses on any error (or when
`expected_fingerprint` no longer matches), then builds:
- one draft per type, all its parts with one save;
- one `draft`-state prim per instance.

It needs the session values (`proj_root`, `proj_name`, `kit_version`) and a previz-scale
`ruler`. Afterwards, check the layout against what was already on the stage; the plan
only knows its own solids. Placed drafts are reviewed and published like any other
(assembly-publish): never publish from here.
