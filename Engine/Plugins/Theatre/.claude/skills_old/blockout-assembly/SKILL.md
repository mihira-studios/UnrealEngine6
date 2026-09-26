---
name: blockout-assembly
description: How to build a multi-part blockout assembly from kit primitives and place it on a stage as one tagged draft. Invoke when asked to build, block out, mass out, rough in or assemble a set piece, building, facade, street, room, wall, structure or environment from primitives ("build a brownstone", "block out the street", "rough in the alley", "make a placeholder building", "assemble a facade"), or whenever more than one kit primitive has to be combined into a single stand-in asset.
---

# Blockout assembly — build a stand-in, off-stage, from the kit only

An **assembly** is a stand-in mass: the right size, in the right place, built from a small
fixed vocabulary of primitives, so that layout and camera work can start before the real asset
exists. A later tag-resolve sweep swaps the whole assembly for the published asset in one
operation.

Two consequences pull against each other, and getting the balance backwards is the
characteristic way this work goes wrong:

- **The dimensions must be right.** Camera decisions are made against them. See the
  `previz-scale` skill — it is a hard prerequisite, not a suggestion.
- **The shape need only be approximate.** Nothing downstream depends on silhouette detail.

Spending effort on the silhouette at the cost of the metrics is the failure. A beautifully
detailed facade at the wrong height is worthless; a crude box at the right height is exactly
what previz needs.

## Hard constraint — closed geometry sources

Assemble **only** from blockout-kit primitives.

- Never generate a mesh.
- Never import an external model.
- Never boolean, carve, extrude or CSG anything.

The kit is the entire vocabulary. When the kit cannot express the shape, that is a
**stop-and-ask** situation — see the `kit-ceiling` skill. Do not improvise a substitute.

## The kit — 14 items as of kitVersion 1.2.0

Thirteen of type `props`:

`cube`, `cylinder`, `sphere`, `cone`, `slab`, `plane`, `torus`, `hemisphere`, `frame`,
`wedge`, `arch`, `tube`, `frustumrect`

One of type `characters`:

`manny` — a real skinned figure.

Three things to get right:

- The spelling is **`frustumrect`** — one word, no underscore.
- `add_assembly_part`'s `kit_item_type` defaults to **`"props"`**, which is correct for
  thirteen of the fourteen. **Placing `manny` requires passing `kit_item_type="characters"`
  explicitly.** The default is silent: leave it and the lookup is for a prop named `manny`.
  The tool's own published description now says this too — it was corrected on 2026-09-12,
  having previously claimed every kit item was type `props`. If you are reading a tool
  description that still makes that claim, the spec you hold is stale: trust the manifest.
- This list is accurate as of kit 1.2.0 and items get added on request. **Confirm against the
  kit manifest** (`Content/BlockoutKit/kit.json`) rather than treating the list as closed.

### Tile hole-punched primitives; never stretch one

`frame`, `arch` and `tube` are the primitives with holes. They exist because facades are
mostly holes and previz needs to shoot *through* windows.

**Scaling a hole-punched primitive non-uniformly scales its border by the same factor.** A
`frame` stretched 10x in x does not become a wide window — it becomes a window with
10x-fatter piers. The aperture is now mostly solid and the sightline the primitive existed to
preserve is gone.

So **tile several parts side by side to span a distance**: six `frame` parts across a facade,
not one `frame` stretched six times.

Honest limit: **you cannot verify this yourself.** The line-of-sight tools trace bounding
boxes, and a window always reads as solid to them. Say so when it matters and leave the
sightline check to a person.

## Assemblies are authored OFF-STAGE

Every part goes into the assembly's own **draft layer** via `add_assembly_part`. The internal
parts are **never** placed onto a shot stage with `add_asset`.

This is a real invariant with a real detector. The blockout census (`list_blockout_tags`)
walks the stage and flags any prim carrying a placeholder payload path but no tag as a rogue
entry. Every one of an assembly's internal parts carries such a payload — so if the parts were
reachable from the scope root, all ~40 of them would be reported as orphans, and the census
would be useless for its actual job.

A draft reaches the stage as **one prim**, and its parts stay inside it.

## One assembly, one root, named for the asset

`create_assembly_draft` creates the root, and every part lands beneath it. The **root prim
name, the asset name, the directory name and the layer stem are all the same string**, and it
must match `^[a-z][a-z0-9_]*$`.

Why it matters: the published wrapper payloads a **specific prim path**. If the names
disagree, the payload resolves to nothing — **an empty prim in the viewport, with no error
anywhere.** The stage opens, the prim exists, and there is simply nothing in it.

`flatten_assembly` enforces the single-root rule and raises `AssemblyFlattenError` on a
violation; `publish_assembly` raises `ValueError` if the crate's root prim does not match the
asset name. Your job is to pass **one consistent name**, not to remember the rule.

## Session parameters — ask, do not guess

`proj_root` (the project's LOCAL tree) and `proj_name` (the project code, e.g. `bb3`) are
required by the draft chain, and **no tool returns them.** `get_current_usd_stage` returns a
stage path, but deriving a project root from that path is inference, not a lookup.

Likewise `kit_version`: `create_assembly_draft` requires it and no tool returns it. Read it
from the kit manifest (`Content/BlockoutKit/kit.json` — currently `1.2.0`) or ask. **Never
guess it**, because the recorded version is what tells a later reader which kit geometry the
sizing was solved for.

If you do not have these values, **ask for them.** The concrete stake is verified: a wrong
`proj_root` on a `previz` placement aims the asset's payload at the managed network store
instead of the project tree.

## The draft chain

1. **Derive dimensions first.** Run `previz-scale`. Name a ruler, state ratios, do the
   arithmetic. **Do not start at step 2** — `create_assembly_draft` wants the ruler as an
   argument, and you cannot supply an honest one retroactively.
2. **`create_assembly_draft`** — all six arguments are required: `proj_root`, `proj_name`,
   `asset_type` (`'props'` or `'foliage'` only), `asset_name`, `ruler`, `kit_version`. It
   refuses without a ruler (`RulerRequiredError`). It returns `draft_layer`, `root_prim`,
   `ruler`, `kit_version`. It raises `ValueError` on an empty `proj_root`/`proj_name`, an
   illegal `asset_name`, or an existing draft layer that belongs to a different assembly.
3. **`add_assembly_part`**, once per part. Pass the `draft_layer` returned in step 2, plus
   `asset_name`, `kit_item`, `size_cm` (the DIMENSION in cm the part should BE — not a scale
   factor) and `location_cm` (in the assembly's own space). Optional `rotate` is a quaternion
   in UE world convention; optional `part_name` otherwise defaults to `{kit_item}_{NNN}` at
   the lowest free ordinal.
   **Author the largest masses first.** The big volumes set the bounds that everything else is
   positioned against; doing them last means re-deriving all the small parts.
4. **Read every return.** `solved_scale_ue` far from 1.0 (beyond roughly 10x or under 0.1x) is
   a wrong-primitive signal — **report it, do not absorb it.** `source_extent_cm` tells you
   what the primitive actually measured. There is a hard part limit and `add_assembly_part`
   raises when it is reached; the refusal is correct, so report it rather than working around
   it. Other raises to expect: `ValueError` on a flat axis given a thickness, an illegal or
   duplicate part name, or missing `proj_root`/`proj_name`; `RuntimeError` if the draft root
   prim is absent or the kit primitive cannot be measured; `PayloadRefError` if the payload
   was not authored as demanded.
5. **`place_assembly_draft`** to put the draft on the stage for review as one tagged prim.
   Required: `stage_path`, `draft_layer`, `asset_name`, `blockout_tag`, `location_cm`; optional
   `asset_type` (default `"props"`, which selects the scope folder — props to `prp`, foliage
   to `fol`). It authors **exactly one tag** and state `draft`. The placed prim is named
   `<tag>_<N>`, so the tag **must be a legal USD prim-name component.** It raises `ValueError`
   on an illegal tag, a missing draft layer, or a draft layer on a different volume from the
   master layer; `RuntimeError` if the stage has no master layer or the draft cannot be
   measured; `PayloadRefError`.
6. **Verify analytically and emit the approval block** (`previz-verification`), then **STOP.**
   **Do not publish.** Publishing is a separate, human-gated step — see `assembly-publish`.

## Draft state, and how to reject a draft

A placed draft carries `blockout_state: "draft"`. The census deliberately prunes a draft's
subtree, so a draft awaiting approval correctly reports **zero** rogue entries.

**Rejecting a draft means removing the placed prim** — call `delete_prim` on the placed draft
prim. It does not mean merely declining to publish. If you only decline, unflattened drafts
accumulate on the stage and every one of them is a mass that a camera can see.

**The draft layer stays on disk, on purpose.** It is the record of what was built and the
input to a re-derivation. Do not delete it and do not ask for it to be deleted.

## Worked example — six-storey brownstone facade

Dimensions carried from `previz-scale`: queried ruler = footpath at 240 cm;
240 x 8.1 = **1944 cm** tall; 240 x 5.04 = **1210 cm** wide; cross-check 1944 / 320 = 6.1
storeys, consistent with the six-storey reference.

| Element | Kit item | `size_cm` | Count |
|---|---|---|---|
| Main mass | `cube` | `[1210, 800, 1944]` | 1 |
| Window apertures | `frame` | per-storey window size, **tiled** | 6 per storey |
| Storey floor plates | `slab` | facade footprint x plate thickness | 1 per storey |
| Stoop | `cube` | stoop dimensions | 1 |

Six tiled `frame` parts per storey across six storeys, plus the mass, the plates and the
stoop, lands at **around 42 parts** — a normal count for a facade. Do not stretch one `frame`
per storey to save part count; that is exactly the aperture-destroying mistake above.

Note the main mass `size_cm` reads `[width, depth, height]` in the UE basis: x = 1210 across,
y = 800 deep, z = 1944 tall. Do not permute it.

## Changing or republishing a placed assembly

Anything about editing, re-sizing or republishing an assembly that is already on a stage goes
through the `assembly-publish` skill — including deciding whether a request means one shot or
every shot.
