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

## Massing (S0): far and huge masses as ONE part

`"massing": true` on a `box`, `mass` or `slab` builds it as one part of any size: never cut
into tiles, and exempt from the 10x scale band.

```json
{"id": "outer_wall_s", "kind": "box", "size": [450000, 2000, 6000], "at": [-225000, -225000, 0], "massing": true}
```

- **Only for far or very large masses the camera never meets up close:** a wall kilometres
  long, far city blocks, a floating base, the ground under a whole place. Never on a
  building, anything walkable, or anything near the camera. It is opt-in per element: no
  pack and no default turns it on, and a `wall` element can't take it (`bad_element`).
- **The caps:** at most 10,000x the kit item on any axis (10 km of the 1 m cube), and at most
  1,000 massing parts AUTHORED in one plan. Instances are free: a far block placed 4,000
  times is one authored part per element. Past either cap is the error `massing_over_cap`.
- **The low band still runs:** a massing part thinner than 0.1x still warns
  (`scale_out_of_band`).
- **One warning per plan, `massing_parts`:** how many parts, in how many elements, how many
  are beyond the band, and the largest. So a massing plan always goes to the director's
  card. `counts.massing_parts` counts them. Say in the plan's summary which elements are
  massing and that they are far masses.
- **The tag:** every massing part carries the prim attribute `theatre:massing` = its kit
  item (a custom string attribute, like `theatre:lookdev`), so a later large-tier kit item
  (KIT_REQUESTS #18/#19) can replace it without changing the plan.
- The build reports no scale flag for a massing part's high scale: the one warning covers it.

**Material:** `"material": "gold"` on a TYPE writes `theatre:material` on every part of it
(elements, a building, a recipe), for lookdev. Lower_snake names only. Setting it gives the
type new drafts once (its parts change).

## Streets (P3a): a street is ONE object; never place its lots by hand
For a street, write `streets: [...]` next to `types` and `instances`:

```json
"streets": [{"id": "market_road", "from": [0, 0], "to": [8000, 0], "seed": 11,
             "district": "delhi_plotted_colony",
             "sides": {"left":  {"mix": {"india_market_shophouse": 0.6, "delhi_builder_floor": 0.4},
                                 "frontage": [600, 900], "depth": [1500, 2000]},
                       "right": {"frontage": {"grid": "250sqm"}}},
             "lots": {"left.4": {"type": "temple"}},
             "furniture": [{"recipe": "pcc_pole_lt", "side": "both", "every": [3000, 3800], "offset": 30,
                            "connect": {"anchor": "wire", "sag": 60}},
                           {"recipe": "vending_cart", "side": "left", "every": [1800, 2600], "offset": 220}]}]
```
- **The street frame:** `from` → `to` is the street's centreline. `left` and `right` are as
  seen walking from `from` to `to`.
- **Lots:** cut from the `from` end, so lengthening a street never reshuffles them.
- **What `resolved_streets` reports for each lot:** its style, seed, storeys and footprint.
  Show the director the style histogram.
- **District:** take it from `list_districts`. Its plot grids, setbacks, height cap and
  projection caps (balconies, chhajjas) win over the style (D23). Without a district, give
  `section`, `frontage` and `depth` yourself.
- **Party walls are geometric:** a side is blank only where a neighbour stands within
  5 cm. Bengaluru and Chennai setbacks make detached houses; Delhi plots build wall to wall.
- **Furniture** comes from `list_recipes` (poles, lights, a DP transformer, bins, trees,
  bus shelters, thelas, kiosks, bollards, speed humps).
  - `side` is `left`, `right`, `both` or `road`.
  - `offset` is cm from the kerb, and the recipe must fit the footpath.
  - `connect` hangs wires between the recipes' anchors: aerial bunched cable, 10 cm thick.
    It warns below the CEA 5.5 m clearance, or nearer a building than 1.2 m.
- **Changing one building:** `lots: {"left.4": {...}}` takes a style, seed or storeys, a
  hand-made `type`, or `{"type": null}` for an empty plot. Never move a built lot.
- **Compliance:** `"compliance": "lax"` lets furniture and projections encroach (warned,
  not refused) and leaves the district's height and projection caps unenforced. Use it when
  the director wants a real, messy street. Never lecture the director about bye-laws.
  Every Indian district defaults to lax: leave `compliance` out unless the director asks
  for strict.
- **Facade chaos:** each lot draws a front treatment from the district's `facade_mix`:
  `windows`, `balconies`, `alternating`, `ends` or `middle`, sometimes with a plain top
  floor. The card's lots name it (`facade`). `"facade_mix": {}` on a street turns it off.
- **Junctions:** `junctions: [{"id", "at"}]`, and a street's `from` / `to` may name one.
  Streets END at a junction, at right angles or straight through. List the main road first,
  because it owns the corner lots.
- **Limits:** at most 120 lots, and at most 600 s of build per plan. Every street confirms.

## Recipes: custom objects
A type can BE a recipe: `{"recipe": {"recipe": "tea_kiosk", "seed": 2, "params": {"w": 200}}}`.
Pick it from `list_recipes` and read it with `get_recipe`. If no recipe fits, build the
object from `elements` (box / mass / slab / wall); never invent a recipe's dimensions.

## Building styles (P2s): start here for any building in a known tradition
A **style pack** is a reviewed, sourced rule set for one building tradition. Name it, and the
builder writes the grammar below for you:

```json
"shop_row": {"building": {"style": "nyc_prewar_tower", "seed": 3, "storeys": 12,
                          "footprint": {"rect": [0, 0, 1200, 2400]}, "front": "south",
                          "overrides": {"roof": {"height": 120}}}}
```
- **Pick from `list_building_styles`.** Read the pack with `get_building_style` before you
  plan with it. It tells you the storey range, the footprint that suits it, and what it
  can't express yet (`not_yet`).
- **Never invent a style.** If none fits the brief, ask the director. A plausible-looking
  "Chinese building" from your own idea of one is wrong in ways a sourced pack isn't.
- **`seed`** picks within the pack's ranges. The same seed always gives the same building;
  use different seeds for the siblings in a street.
- **`overrides`** win over the pack:
  - grammar fragments, e.g. `{"facades": {"sides": {"blank": true}}}` for party walls in a
    row, or `{"roof": {"height": 120}}`;
  - `storey_heights: {"-1": 400}` changes a storey's height. The storey COUNT is `storeys`.
- **Facades are relative to `front`:** `front`, `back`, `sides`, `left`, `right` (as seen
  from outside), and `court` for a courtyard.
- **The validator returns the resolved building** under `resolved.<type>.building`. Show
  the director that, not the style name.
- **`style_unsourced`** lists the pack's designer assumptions. It's fine for previz; say so
  if the director asks how authentic the building is.

## Buildings (P2a/P2b): a type can BE a building
For any building, use `"building"` instead of `elements`. **Never hand-write walls storey by
storey.** The builder lays out piers, bands, windows, doors, slabs and the roof, with clean
corners and seams on the storey grid:

```json
"tower": {"building": {
  "footprint": {"rect": [0, 0, 1200, 1200]},
  "storeys": [{"height": 450}, {"repeat": 9, "height": 320}],
  "walls": {"thickness": 20}, "slab": 30, "plinth": 45, "front": "south",
  "facades": {
    "default": {"bays": {"count": 3}, "window": {"width": 200, "sill": 100, "head": 220}},
    "south": {"ground": {"openings": [{"bays": [2, 2], "kind": "shopfront", "head": 360, "recess": 60}]}},
    "east": {"blank": true}},
  "roof": {"type": "parapet", "height": 90}}}
```

**Geometry:**
- `footprint.rect` is the walls' **outer faces**.
- `south` (−Y) and `north` (+Y) run the full width; `east` and `west` fit between.
- Storeys run bottom to top; `{repeat: n, height}` gives n identical ones.
- `sill` and `head` are measured from each storey's floor.
- `plinth` raises the ground floor, and every ground-floor entrance gets steps.
  `{"height": 60, "margin": 100}` makes it a platform that runs out past the walls.
- `footprint.courtyard: [x0, y0, x1, y1]` builds a ring of four wings round an open court.
  `facades.court` dresses the court side, and `wings.<side>` gives a wing its own
  `storeys` / `roof` / `facades`.

**Facades:**
- `default`, overridden per facade.
- `ground` is storey 1's rule.
- `rules: [{"storeys": [a, b], ...}]` applies to a range of storeys (negative counts from
  the top).
- `bays` is `{count}` or `{spacing}`. A window must leave a ≥ 30 cm pier in its bay
  (`min_pier`).
- `blank: true` makes a party wall: no openings, and no courses.
- `window.width_of_bay: 0.45` sizes a window as a share of its bay.
- `course_above: {"height", "projection"}` puts a cornice, string course or chhajja on top of
  the storey. It runs out over a corner where the next facade has one too.
- `veranda: {"depth", "column"}` puts a row of columns in front of the facade, with a beam
  over them.
- `window.jharokha: {"projection"}` builds a projecting balcony window: a corbelled base,
  posts and a canopy.

**Openings** (`openings: [{"bays": [i, j], "kind": ...}]`) replace the windows of bays
i..j. `bays` can also be `"middle"`, `"first"` or `"last"` (as seen from outside), `"odd"`,
`"even"`, `"ends"`, or `"each"` (every bay that no other opening has taken):
- kinds: `shopfront`, `door`, `double_door`, `shutter`, `gate`, `arch`, `arch_door`, and
  `window` (the storey's window with keys changed, e.g. `{"kind": "window", "bays": "odd",
  "sill": 0, "balcony": {"projection": 100}}` for balconies on alternate bays);
- arched heads are built square until P2b.

**Windows are closed:**
- `frame` tiles plus a glass `plane` (`glazing: "none"` opts out).
- `panes: 1` halves the frame count: use it on big buildings.

**Doors:**
- A closed leaf by default (`fill: "open"` swings it inward), with a projecting surround.
- **Every building needs an entrance.** One is added to the front facade's middle bay if you
  give none (`auto_entrance`). A shopfront counts as one, and has its own door inside its
  glazing.

**Roof:**
- `flat` or `parapet`. Either can carry
  `chhatris: {"at": "corners" | "front_corners" | "centre" | "front", "size", "height"}`.
- `gable`, `hip` or `hip_gable` (a Chinese xieshan), with `pitch` (rise over half-span),
  `overhang` (the eaves), `overhang_ends` (`0` makes a hard gable) and `ridge`
  (`auto`, `x` or `y`).
- A roof span over about 10 m trips the wedge's scale band (a warning, not an error).

**Refused for now:** polygon footprints, onion domes and tiered roofs.

**Modules:** a building is built as a modular kit of at most three kinds of module:
- **ground** (storey 1), **mid** (the typical storeys) and **top** (the last storey and the roof);
- each one is authored once **at its own base** (z from 0) and placed at every height that
  repeats it, so a 10-storey tower is 3 drafts, with the mid module placed 4 times;
- a storey that differs (another height, other openings) starts its own mid module.

Never move, scale or edit one module's placement by hand: that breaks the stack. Change the
plan and rebuild.

## Interiors (I1, as built): rooms inside a building

A building can carry `interior`, which lays rooms out on its storeys:
- **What it builds:** partitions on the bay grid, doors between rooms, a pool, a mural wall, and
  walk paths for characters.
- **What it needs:**
  - `style`, an `interior_style/1` pack. No tool lists interior packs yet, so use the one the
    project names: the Tripura palace's is `mayasura_palace_interior`, the project's own pack.
  - `subject_height_cm` when the characters aren't 180 cm tall (door and walk clearances scale
    with it);
  - `programme`.

```json
"interior": {"style": "mayasura_palace_interior", "seed": 1, "subject_height_cm": 240,
  "programme": {
    "spine": [{"id": "chamber", "wing": "front", "storeys": [3, 3], "kind": "room", "width": {"bays": 4},
               "sides": {"kind": "rooms"}, "openings": "doorway",
               "mural_wall": {"wall": "far", "lookdev": "mural_gold"},
               "pool": {"across": 1000, "along": 700, "depth": 70, "wall": "far", "from_wall": 400,
                        "steps": "near", "align": "doorway"}}],
    "walks": [{"id": "pool_to_balcony", "from": "chamber.centre.s3.pool", "to": "chamber.centre.s3.out"}]}}
```

**The fields:**
- **`spine`:** bands of rooms. `kind` is `room` (one big room), `rooms`, `corridor` or `gatehall`.
  - `width` and room sizes are in bays (`{"bays": n}`), never bare numbers.
  - `wing: front|back` puts a band in a courtyard building's front or back range. `near` is the
    building's front side, `far` its back (on the front range, `far` is the court wall).
  - **Behind a pavilion:** a band's centre room that has a pavilion's whole front box before its
    wall takes the box on its storey: the wall between them is cut away, and the box's facade door
    is the room's doorway (the Tripura chamber, behind the balcony over the entrance).
- **`openings: "doorway"`:** the centre room keeps only its widest facade door, for "one wide
  doorway".
- **`pool`:** `{across, along, depth, from_wall?, wall?, steps?: near|far, align?}`, in cm. It is
  sunk into the floor with steps, and centred on the doorway by default.
- **`mural_wall`:** `{wall?: near|far|left|right, height?, lookdev?}`. A full-wall panel tagged for
  lookdev.
- **`walks`:** from and to room endpoints (`<room>`, `<room>.pool`, `<room>.out` = through its
  facade door). Writes customData Niepce reads (`get_walk_paths`).

**When the director describes a room** ("his chamber: a pool, a gold mural behind it, a wide
doorway to the balcony"), write the programme. Ask only for what you can't infer.

**Checks:**
- **Errors:** doors under 90 x 200 cm (scaled by `subject_height_cm`), an unreachable room, a
  blocked walk.
- **Warning:** `storey_unreached` on upper storeys, until stairs arrive.

**Not built yet:** pillared halls and courts as rooms (I2), stairs (I3), side ranges.

## What the compiler does for you

- It splits each wall around its openings.
- It cuts a `cube` or `slab` part longer than 10x its kit size into segments, so every
  solved scale stays in band (unless the element is `massing`).
- It splits a type of more than 250 parts into several drafts, placed together.
- It names drafts `<plan_id>_<type>_<hash>` (a building's `<plan_id>_<type>_<module>_<hash>`).
  Rebuilding an unchanged type reuses its draft, and a changed type gets a new one.
- `counts.parts` is what gets authored; `counts.placed_parts` is what lands in the scene.
- The estimate charges 0.4 s a draft, 6 ms an authored part and 6.5 ms a PLACED part (live
  batch placement, 2026-10-06). Placed parts, not placements, drive a big plan's time.
- It writes each part's attributes (`theatre:massing`, `theatre:material`,
  `theatre:lookdev`) on the part's prim in the draft, for every plan.

## Validation

`validate_blockout_plan` returns `ok`, `issues` (each with a `severity`, a `code`, the
`element` and a `hint`), `counts`, a rough `estimate` and the `expanded` build.
- **Errors block the build.** Fix every one and send the WHOLE plan again. Common ones:
  - `solids_interpenetrate`: two solids overlap by more than 1 cm. A wall standing IN a
    floor slab counts; set its `base_z` to the slab's top.
  - `instances_interpenetrate`: the same, between instances.
  - `opening_outside_wall`, `openings_overlap`, `bad_size`, `bad_anchor`,
    `unknown_kit_item`;
  - `massing_over_cap`: a massing part past 10,000x, or over 1,000 massing parts.
- **Warnings go to the director.** Examples:
  - a prior outside its usual range (door width, wall thickness);
  - `scale_out_of_band` on a part that can't be cut (a wrong-primitive signal: report it);
  - `massing_parts`, the one line about a plan's massing (repeat it in the report);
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

## Editing a layout (never rebuild it whole)
When the director asks to change something already on the stage, edit it; don't design it
afresh, and never quote a bye-law at them. The director outranks every district rule.

**A layout you built** (the run's "Built on this stage" note names its plan):
- Call `propose_edit` with `base_ref`, a few `ops`, the director's words (`said`) and a
  `summary`.
- Ops: `set {at, value}` (null removes a field), `replace`, `remove {all?}`, `add` (to a
  list), `move {by|to}`, `rotate {by|to}`.
- Addresses are paths of keys and `key[field=value]` selectors, never indexes:
  `streets[id=market_road]/lots/left.4`, `instances[tag=sofa]`,
  `streets[id=market_road]/furniture[recipe=bus_shelter]`.
- A lot's `storeys` set here is never capped by the district.
- Only what changed is rebuilt. Unchanged buildings keep their prims.

**A layout the director built by hand:**
- `adopt_layout` (optionally `under` a path, or by `name_contains`) reads it once.
- Then `propose_edit` with ops on prims: `move`, `rotate`, `scale`, `remove`, `deactivate`
  (hidden, kept) or `duplicate`, addressed `prim:<path>`, `name:<name>` or `tag:<tag>`.
- After a hand-layout edit, `adopt_layout` again before the next one.

**Rebuild or replace (one copy, one card):** "rebuild the palace, same as before, with the
chamber at the front" replaces what stands there; it never adds a second one inside it.
- The "Built on this stage" note names it: `propose_edit` on that plan, e.g. `set` the type's
  `building` fields that change. The build deletes what goes and keeps what doesn't change.
- It doesn't (built in another conversation, or by hand): one `propose_plan` with
  `replaces: ["<its tag>"]`. The card says what is removed, and `execute_plan` deletes those
  prims once the new build lands.
- Never `adopt_layout` and then build a new copy on top. `propose_plan` refuses an instance
  placed inside a standing prim with its tag (unless `replaces` names that tag).

**Both:**
- An address that matches several things is an error: ask the director which.
- Small edits (at most 3 things) run at once. Bigger ones, and any `on_drift: overwrite`,
  ask on a card that shows what is rebuilt, removed and untouched.
- **A prim changed by hand since it was built or read refuses the edit; nothing is
  written.** Ask the director whether to keep their version or replace it. Use
  `on_drift: overwrite` only when they say to replace it.
