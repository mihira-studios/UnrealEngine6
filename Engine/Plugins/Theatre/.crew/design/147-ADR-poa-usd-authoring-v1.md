# 147 — ADR: POA writes no USD into Theatre's scene format in v1; an in-Theatre pass take reuses the existing DCC joint-take shape

Status: **PROPOSED** — the lead ratifies. Revised 2026-12-11 to keep it distinct from the deliverable
ruling (below); its decision is unchanged.
Design: `142-architecture-principled-animation-pass.md` section 9. Door: **one-way** if anything new is
authored (CLAUDE.md "Scene format & backward compatibility": every change to what Theatre authors in USD
bumps a version and ships an upgrade step plus an old-format fixture test in the same change).

## Not to be confused with the deliverable
The lead ruled on 2026-12-11 that **the deliverable is a USD file, FBX the backup** (lead ruling
2026-12-11: "USD is default, FBX is a backup"; ADR 143). That is a **standalone file per take** handed to
animators; it is not placed in any Theatre sequence and authors nothing into a Theatre stage. This ADR is
only about **writing into Theatre's scene format** (stages, lay / edits layers, takes, scene data), which
v1 does not do. The two are separate decisions: the deliverable being USD does not make POA a Theatre
USD author.

## Context
- The deliverable goes to Maya / Blender (lead, brief 141), as the ADR 143 USD file.
- Theatre already writes DCC-shaped joint takes for previz vehicles (CLAUDE.md, slice B4):
  `takes/<slot>/anim/vNNN/{seq}_{shot}_{slot}_anim_vNNN.usdc`, payloaded by the shot's lay layer through
  `animlib.load_skel_anim_to_layer` (handler exists in theatre_py; file layout not re-read here).
- UsdSkel scales are `half3[]` (verified) — the same precision as the deliverable, so an in-Theatre copy
  is no less exact than what animators receive.

## Decision (proposed)
1. **v1 authors no USD into Theatre stages.** The POA store keeps provenance keyed by the deliverable
   file's hash.
2. **Optional later slice (doc 142 slice 17):** to see a pass take inside a shot, write it in **exactly**
   the existing DCC joint-take shape and payload it via `load_skel_anim_to_layer`. Nothing new is
   authored, so no scene-format bump. Since the deliverable is already a UsdSkel file, slice 17 may be a
   copy of it into that shape rather than a second writer — **but the copy must drop the deliverable's
   `poa:*` metadata keys** (ADR 143 decision 7), or it carries something Theatre never authored before
   (decision 3). Whether the deliverable's shape matches the B4 shape closely enough to copy is
   `[unverified]` (B4 layout not re-read).
3. **Anything beyond that shape** (a POA metadata key, a new take kind, registration in the timeline as a
   distinct take type) is a format change: version bump + upgrade step + old-format fixture test in the
   same change, per CLAUDE.md. Not planned for v1.

## Options considered
- *A new "POA take" type in USD:* most visible in Theatre, but a format change for no v1 need. Rejected.
- *Reusing GenAnim / Route take machinery:* those are bake-owned, fingerprinted simulation takes; a POA
  take is not a simulation result and would read "out of date" under their rules. Rejected.

## Consequences
- v1 is invisible inside Theatre unless slice 17 is built; layout users read POA output in the DCCs.
- Whether a DCC joint take is listed / switchable in the timeline is whatever B4 provides (listed
  read-only per CLAUDE.md); not extended here.

## Revisit when
Layout users need to switch between Kimodo and POA takes inside Theatre; ADR 143's file shape is fixed
(slice 2 / slice 9), which decides whether slice 17 is a copy or a writer.
