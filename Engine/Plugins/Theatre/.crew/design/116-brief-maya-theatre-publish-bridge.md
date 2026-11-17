# Brief: Maya → Theatre Publish Bridge

Status: **SUPERSEDED 2026-11-13 by doc 119** (`119-brief-maya-previz-export.md`) — the lead scratched this design
and restarted from "artists stay out of the pipeline for previz". Kept for history; do not build from it.

## Problem
Artists build assets, environments, set assemblies and shot layouts in Maya, but want to ideate cameras and
lenses in Theatre, which gives a far better view. Nothing today moves Maya work into Theatre's USD pipeline in a
form Theatre composes correctly, or brings later Maya fixes back in without clobbering Theatre-side work. The
creative process is iterative, so a one-shot export is not enough.

## Goals
- One shelf button exports the open Maya scene to the publish tree, driven by the rez-set context. A separate
  **Check** button runs the same validation without writing.
- Four export types: **asset**, **environment**, **environment assembly** (a layout of references to published
  assets), **shot** (layout, cast animation, cameras).
- Re-exports reach Theatre as **"update available — apply?"** prompts. Nothing is applied without the user choosing.
- Static layout gets a per-prim three-way merge. Only real conflicts prompt; everything else applies cleanly.
- Theatre → Maya: Maya opens Theatre's USD comp **read-only** as reference context.

## Non-goals (v1)
- Maya never writes into Theatre's `sequences/` tree. Theatre stays the only writer of the scene format.
- No reverse-export script (the comp already is the export).
- No automatic matching of placements across shots in (b) pipelines.
- No look-dev translation: materials are `UsdPreviewSurface` from the main textures only.
- No choreoGRAPH casting: exported characters only play their Maya animation as takes.
- No warehouse writes: the exporter only reads the warehouse.
- Maya-side views of the comp are snapshots, not live.

## Users & key scenarios
- **Layout artist:** lays out a shot in Maya → exports → explores cameras in Theatre → fixes layout in Maya →
  re-exports → Theatre prompts per conflict.
- **Animator:** fixes animation on the rig with the Theatre comp loaded as context → exports → Theatre offers to
  activate the new take.
- **Modeller:** republishes `chair_a` v4 → Theatre prompts "used in assemblies X, Y and shots Z. Update?"
- **Set dresser:** builds an environment assembly from published assets → published as a pinned layout of references.

## Constraints
- Maya runs under rez; context (project, asset or shot, task) comes from environment variables.
- The project must exist in the warehouse (imaginarium records API). Reads go through `assets_core`; categories
  are always scoped to the project.
- Assets publish to the studio's existing shape on `T:`: interface → `_base` → `_luk` → `{_gpl,_mat}`, with
  version folders (`geo/`, `luk/`, `mat/`).
- Theatre stages are Y-up, `metersPerUnit` 1.0. Transforms use Theatre's format-2 order (translate, orient, scale).
- Theatre's backward-compatibility rule (doc 105) applies: every change to what is authored needs a format bump,
  an upgrade step and an old-format fixture test.
- Both shot-file models must work:
  - **(a)** shot files reference a master layout file (the studio's target; pipeline under construction).
  - **(b)** shot files are standalone (what the studio is building towards now).

## Key decisions & rationale
1. **Maya publishes, Theatre composes.** (One-way door.) A Theatre-side import reuses the existing writers
   (`save_animation`, `load_skel_anim_to_layer`, `UTheatreCameraTakeLibrary::AdoptCameraTake`) so the scene format
   keeps one owner.
2. **Animation and cameras are takes.** An update = activate a new take version; declining = keep the current one.
   If the prim has a Theatre per-shot offset (nudge), the prompt asks whether to keep it (a new take normally clears it).
3. **Static layout merges on opinions, not values.**
   - Each Maya layout publish is its own layer, below Theatre's layers.
   - Conflict = a prim attribute that changed between Maya publish N-1 and N *and* has a Theatre opinion.
   - "Take Maya" deletes Theatre's opinion. Accepting swaps in the new layer version, so it can be reverted.
   - The diff reads both static values and time samples.
4. **Per-shot values are single time samples** (transforms and visibility). A static default in a shot layer does
   not survive the scene view's value clips (same reason as the per-shot offset op).
5. **Placement ID stamped in Maya.** (One-way door.)
   - Every placed instance (not the asset) gets a UUID, exported as `theatre:sourceId`.
   - The validator rejects duplicate IDs (Ctrl+D copies).
   - Merges match by ID first, then path, so renames and re-parents carry Theatre's opinions across.
   - Deleting a prim that has Theatre opinions is always a conflict.
6. **Identity depends on role.**
   - Cast: identified by name, stable across shots in (a) and (b). The validator refuses unknown cast names.
   - Set dressing: placement ID — shared through the master layout in (a), per shot in (b).
   - (b) is (a) without a master. Moving (b) → (a) is an explicit linking step: backed up, user-confirmed,
     never automatic. No auto-matching across shots, ever.
7. **The context decides the destination; the outliner decides the type; they must agree or nothing exports.** The
   file path is only a check ("this file is sh020 but your session is sh010"). Nothing is guessed.
8. **Convention.** (One-way door.)
   - Roles (`cast`, `set_dressing`, `camera`, `environment`, `assembly_ref`, …) and what they mean to Theatre are
     fixed in code. A new role is a code change and a version bump.
   - YAML sets names, paths, patterns, per-check severity and allowed types per project.
   - Layered config (studio default → project override) delivered by rez; schema-checked at load.
   - Each publish records the config hash. Changing the config never reclassifies old publishes.
9. **Assemblies and assets are pinned, with an update prompt.** Same pattern as shot updates; deliberately unlike
   `previz` (overwrite in place).
10. **The warehouse is read-only.** Unreachable, or project/entity row missing → refuse. Versions and back-references
    come from a **file-based publish index** written next to each publish (version, placement IDs, referenced
    assets, config hash, validator report). `report_asset_back_references` alone (local tree, may under-count) is
    not enough.
11. **Units and up axis are converted and stamped explicitly.** Scenes in unexpected units are refused.
12. **Materials are `UsdPreviewSurface`.** Untranslatable → magenta placeholder plus a warning, never black. The
    source shader network is kept for reference.

## Validation UX
- Check is separate from Export; same validator.
- Every error selects the offending nodes and names the broken rule.
- Mechanical fix-its only (stamp/re-stamp IDs, re-parent loose meshes); never judgement calls (cast vs dressing).
- Errors block; warnings don't.
- The validator report (who, validator version, waivers) is written into the publish.

## Risks & open questions
- **Kill shot: shot data may not exist yet.** Unconfirmed that the studio has shot entities in the warehouse, shot
  context in rez and per-shot Maya files. Confirm with the studio before any shot-side work.
- **Master bloat in (b).** Every placement in every shot becomes a master slot, switched off elsewhere. Load and
  scene-view cost at thousands of slots is unmeasured — spike it.
- **Placement IDs depend on discipline.** Tools that strip custom attributes break the merge silently.
- **Merge UI fatigue.** Clean updates must produce zero prompts; conflicts shown per prim, readably.
- **Nudge vs new take** decided case by case in the prompt — watch whether artists understand it.
- **Theatre-originated animation** (choreoGRAPH recordings, Niepce moves) can't be edited on a Maya rig. Known limitation.
- **Warehouse API has no authorizer.** Doesn't block a read-only v1; put it on the studio's to-do list.
- Open: publish-index schema; how Theatre triggers the import (shot entry, manual check, or both); whether a
  separate cast registry is needed beyond names.

## Acceptance criteria
- Check selects offending nodes for every error and states the rule. Export refused on any error, context/file
  mismatch, or warehouse refusal.
- Asset export produces the studio publish shape and renders in UE with a preview surface (magenta, never black);
  scale correct within 0.1 cm.
- Shot export, once imported: shot views and the scene view show identical placements; cameras are registered takes
  on the timeline; cast animation plays as takes.
- Re-export with no Theatre edits: applies with **zero** prompts.
- Re-export after a Theatre nudge of the same prim: **exactly one** conflict; each resolution gives the expected
  composed result.
- Rename / re-parent in Maya carries Theatre opinions across; Ctrl+D caught by the validator.
- Republishing a referenced asset produces a correct "used in…" prompt; declining changes nothing.
- Each publish records validator report, config hash and exporter version.
- Old-format fixtures exist from day one for the publish index and the Maya layout layer.

## Suggested next step
Orchestrator → architect for the system design. Disciplines: Python (Maya exporter, validator, YAML config);
Python/USD (publish shape, Maya layout layer, merge engine); Unreal (Theatre import, update/conflict prompts, take
adoption); data (publish index schema); QA (fixtures for (a) and (b), merge matrix).

Order: (1) confirm the shot-pipeline kill shot with the studio; (2) spike master-bloat cost; (3) build assets and
environments first — they depend on neither.
