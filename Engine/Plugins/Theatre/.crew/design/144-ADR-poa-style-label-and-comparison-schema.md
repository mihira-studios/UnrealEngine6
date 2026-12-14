# 144 — ADR: POA style label + take / comparison / pick data schema

Status: **PROPOSED** — the lead ratifies. Revised 2026-12-11 after the lead's rulings: the "can't tell"
choice is **ruled 2026-12-11** (approved); one lead is the taste authority (lead ruling 2026-12-11: "one
lead is the authority"), which adds an authority record; the deliverable is a USD file (ADR 143), which
replaces the dropped canonical take file in `take.file_hash`; the rig mirror is gone (ADR 146).
Design: `142-architecture-principled-animation-pass.md` sections R, C, 3, 5, 8. Door: **one-way** for the
style label (lead, brief 141 decision 7: "every comparison and every generated take is labelled") and for
the pick records (they are the only training data the taste model will ever have; a pick without its
context cannot be recovered later).

## Context
- Two leads; one is the taste authority (lead ruling 2026-12-11). The authority makes ~100 picks/week; the
  second lead 0, ~35 or ~100 depending on doc 142 conflict c. First year: ~5,000 authority picks.
- One model with a style label from day one; split later only if needed (lead, brief 141).
- Phase 2 trains on the pass's own baked output (lead, brief 141), so takes must keep their settings,
  style, model version and verdicts.
- Brief 141: review = pick one + optional single tag (timing / pose / overlap / too much); no notes.
  "Can't tell" is a third choice (lead ruling 2026-12-11).

## Decision (proposed)
**Storage:** SQLite (one file) + a content-addressed blob folder (sha256 names) for USD deliverables (and
FBX where used) and renders. Smallest thing for two users (architect). Picks are **append-only**: a
correction is a new row that supersedes, never an update.

**Style id:** a string, hierarchical by `/`, with a parent pointer: `show:<code>` today; later
`show:<code>/character:<name>` or `show:<code>/seq:<id>` without a migration. Required (non-null) on every
clip, take, render and comparison. A comparison's two takes must share the style id (doc 142 Q14,
DEFERRED; the constraint stays until the lead rules otherwise).

**Authority (added 2026-12-11):** who the authority is must be recorded, not implied, because (a) every
pick keeps its lead identity forever, (b) the authority can change (doc 142 conflict c: what if the
authority fails the gate), and (c) a model must be rebuildable from exactly the picks it was trained on.
Kept as an **append-only table** rather than a flag on `lead`, so a change of authority is a new row and
history is kept. Global, not per style: per-style authority is not ruled and is not designed (architect;
revisit if a show brings its own lead).

**Tables (fields abbreviated; all have `created_utc`, `schema_version`):**
- `style(style_id PK, parent_id, display_name, active)`
- `lead(lead_id PK, display_name)` — two rows; identity is kept on every pick.
- `taste_authority(row_id PK, lead_id, effective_from_utc, note)` — append-only; the current authority is
  the row with the latest `effective_from_utc`. (added 2026-12-11)
- `clip(clip_id PK, style_id, source_kind {kimodo, choreograph, spike1}, source_hash, blocking_package_hash,
  stage_path, shot, cast_slot, duration_frames, fps, context_json, split {train, acceptance})` — the
  `acceptance` split is never used in training or search (doc 142 section 5.6).
- `take(take_id PK, clip_id, style_id, kind {raw_kimodo_identity, pass, variant_spike1},
  generator_version, rig_spec_hash, working_space {control, joint} (doc 142 section 6), settings_json
  (theta), taste_model_id (that scored it), file_hash (the ADR 143 USD file; null for search candidates
  never baked), fbx_hash (nullable; only where FBX is used), evaluated_in {ue_control_rig, joint_fk},
  critic_json (z), defects_json, k_term, camera_take_hash, cast_hashes_json, search_run_id)` — the old
  `baked_by {ue, mirror}` field is removed with the mirror (2026-12-11).
- `render(render_id PK, take_id, recipe_hash (body, material, camera, resolution, renderer version),
  camera_source {shot, default}, blob_hash)`
- `comparison(comparison_id PK, style_id, clip_id, take_a, take_b, render_a, render_b, kind {active,
  progress, control, retest, spike1, acceptance, spare}, retest_of (nullable), shared (bool),
  shown_left (a|b), session_id, lead_id, presented_utc)` — one row per presentation to one lead.
- `pick(pick_id PK, comparison_id, lead_id, choice {left, right, cant_tell}, tag {timing, pose, overlap,
  too_much, null}, response_ms, device_class, supersedes (nullable))` — `cant_tell` **ruled 2026-12-11**.
  The pick stores the screen side; the chosen take is derived via `comparison.shown_left`, which is what
  self-consistency on a left/right-swapped repeat compares (doc 142 section 3.4).
- `session(session_id PK, lead_id, planned_mix_json, started_utc, finished_utc)`
- `taste_model(taste_model_id PK, kind {gp, bt}, authority_lead_id, trained_lead_ids_json,
  trained_on_pick_max_id, hyper_json, heldout_json, blob_hash, promoted bool)` — `authority_lead_id` and
  `trained_lead_ids_json` added 2026-12-11 (the second lead's id appears there only under doc 142
  conflict c answer iii).
- `search_run(search_run_id PK, night_utc, taste_model_id, rig_spec_hash, working_space {control, joint},
  ue_throughput_json, promoted bool)` — `mirror_conformance_json` removed with the mirror (2026-12-11).
- `preregistration(name PK, json)` — slice 1 / acceptance thresholds fixed before data, including the
  gate's repeat count and "can't tell" counting rule (doc 142 conflicts a, b, i).

## Options considered
- *Postgres / cloud DB:* unnecessary at 2 users and ~10k rows/year; adds hosting decisions (doc 142 Q8,
  DEFERRED). Swappable later — the schema is plain relational.
- *Style as an enum column:* rejected; a hierarchical string absorbs finer styles without migration.
- *Updatable picks:* rejected; mutable training labels make model versions unreproducible.
- *Authority as a boolean on `lead`:* rejected; loses history when the authority changes, and a model
  could not say whose taste it was trained as.
- *Drop the second lead's picks:* rejected; picks are cheap to keep, append-only, and are the agreement
  warning's data whatever conflict c's answer is.

## Consequences
- Any taste model can be rebuilt exactly from `pick.pick_id <= trained_on_pick_max_id` filtered to
  `trained_lead_ids_json`.
- The phase-2 dataset is a query over `take` joined to verdicts.
- Schema changes bump `schema_version` with a migration script; old rows are never rewritten
  destructively.

## Revisit when
Hosting moves off one machine; a third judge is added; the authority changes or becomes per show;
doc 142 conflict c is answered.
