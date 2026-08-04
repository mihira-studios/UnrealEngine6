# RUN-STATE — Camera Promotion, Manifest Allowlist, USD Camera Import

Orchestrator run ledger. Tier: HARD. Rewritten after each completed step.
Target repo for design: `C:\dev\UnrealEngine\Engine\Plugins\Theatre` (this plugin's `.crew/`).
Target repo for ALL code changes: `C:\dev\python\theatre_py\python\` (external repo, resolved via
`THEATRE_PY_API` — see plugin `CLAUDE.md`). Nothing in this effort touches plugin C++.

Design doc: `.crew/design/13-camera-promotion-and-import.md` (NOT `03-*` — that filename collides
with the live, cross-referenced outliner-MVVM migration plan; see design doc §0).

Note on this ledger's own filename: this is `RUN-STATE-camera-promotion-import.md`, not
`RUN-STATE.md` — the latter already holds a completed, still-relevant ledger for the heavy-asset
drag-drop-stall effort. This follows the repo's own existing convention of scoped ledgers
(`RUN-STATE-pr89-merge.md`, `RUN-STATE-usd-recompose-spike.md`).

## Carried decisions (do not re-litigate without a real new fact)

- **Promotion is per-shot-clip-resident, never scene-wide direct authoring.** Ratified — see
  design §1. This is the load-bearing architectural fact everything else depends on.
- **`scene_name` (brief) = `seq_name` = `ctx.scope`** (all the same string via `MVL_SCOPE`).
  `promote_camera_to_scene` takes no `scene_name`/`seq_name` param — it calls `get_context()`
  internally, matching `add_camera`'s own convention.
- **Static overrides = genuine USD defaults + `theatre:manifestOverride` customData marker**, not
  disguised single-sample "animation." Deliberately not routed around — see design §3.4.
- **Idempotent re-promotion = fresh take + family eviction + reactivate**, not in-place Sdf
  mutation. Requires a NEW promotion-scoped eviction step (`_evict_and_activate_take`) because
  `add_sublayer`/`activate_take` do not remove prior same-prim takes today (pre-existing, unrelated
  behavior elsewhere in the take system — not being fixed generally, only worked around for
  `cam_<scope>` specifically). See design §4.2.
- **`cam_<scope>` is a promotion-owned prim by convention** — never targeted by vcam/controller
  recording directly. Not code-enforced this pass (ADR-3).
- **Manifest-override marker survival is made independent of `Usd.Stage.Flatten()`'s customData
  propagation behavior** (unverified either way) via an explicit re-stamp step added to
  `flatten_stage_for_clip` (§3.3) — this is the one Part-B change with blast radius beyond cameras
  (shared by skel flows too); it is additive/no-op for them by construction but must be regression-
  tested as such.
- **No frame-stride + epsilon resampling anywhere.** Animated-vs-static classification uses
  `Usd.Attribute.GetTimeSamples()` directly (structural test), copying exact authored keys. See
  design §4.7.
- **Import always double-round-trips through UE units** (source-USD → UE → target-USD), reusing
  `usd_conversion_utils.py`'s existing helpers by passing them the SOURCE stage vs the TARGET
  stage — no new conversion math. See design §6.3 step 3.
- **`create_camera_anim_take.py` / `_validate_camera_anim_source.py` retirement is BLOCKED** on a
  production-data scan (any `dcc`-prefixed takes on disk under `PROJECTS_ROOT_DIR`) that cannot be
  performed from source. Standing blocker on any step that deletes those files. See design §7.
- **Camera-picker UI: deferred entirely.** `STheatreUsdOutlinerTreeView`/`FTheatreVmTreeBinder` are
  the wrong shape (live VM-store/NodeId-coupled tree machinery) for a flat static list from an
  arbitrary external file. If ever built: a small new `SListView<FString>` modal, not a reuse. See
  design §8. No UI ticket opened this pass — acceptance criteria already met via
  `Theatre.TheatreExecutePythonCmd` + `list_cameras_in_file` + required explicit `source_prim_path`.

## Phase status

| Phase | Description | Owner | Status |
|---|---|---|---|
| 0 | Design pass (this doc + `13-camera-promotion-and-import.md`) | architect | **DONE** |
| 1 | Manifest allowlist rework (`stagelib/_manifest_utils.py` + `stagelib/flatten_stage_for_clip.py`) | python-engineer | NOT STARTED |
| 2 | `querylib/list_cameras_in_file.py` | python-engineer | NOT STARTED |
| 3 | `animlib/promote_camera_to_scene.py` + `primlib/set_camera_intrinsics_on_layer.py` + `primlib/set_static_xform_on_layer.py` + `animlib/_take_family_utils.py` | python-engineer | NOT STARTED (depends on Phase 1) |
| 4 | `animlib/import_camera_animation.py` | python-engineer | NOT STARTED (depends on Phase 1, Phase 2, and Phase 3's new primlib atomics) |
| 5 | QA: Part B skel regression, promotion idempotency (differing attr subsets), **empirical clip-fallthrough test (usdview + UE, Houdini if available) — gates sign-off**, import round-trip fidelity, timecode-offset fallback branch | qa-engineer | NOT STARTED (depends on Phases 1-4) |
| 6 | code-reviewer checkpoint — flag shared `flatten_stage_for_clip` change specifically; confirm retirement blocker (Phase 7 below) still holds | code-reviewer | NOT STARTED |
| 7 | Production-data check: scan `PROJECTS_ROOT_DIR`-rooted network storage (`T:`/`J:`) for any `dcc`-prefixed takes on disk BEFORE any deletion of `create_camera_anim_take.py` / `_validate_camera_anim_source.py`. **STANDING BLOCKER — do not delete those files without this check's result recorded here.** | orchestrator/user (needs production filesystem access outside both repos) | NOT STARTED — BLOCKING |
| 8 | docs-writer: CLAUDE.md command-surface touch-ups if needed | docs-writer | NOT STARTED |

## Pre-existing issues found and flagged during design (not fixed, out of this effort's scope)

- `querylib/find_skel_root_in_asset.py` imports `pxr` at module top, violating CLAUDE.md's
  documented lazy-import rule. `list_cameras_in_file.py` (Phase 2) follows the DOCUMENTED rule
  (lazy import), not this sibling's actual precedent. Route a small standalone cleanup ticket for
  `find_skel_root_in_asset.py` if wanted — not bundled into this effort.
- `add_sublayer`/`activate_take` never evict a prior take for the same (prim, prefix) family —
  `get_active_take`'s own docstring documents "returns the strongest when several are sublayered at
  once" as expected behavior today. This is masked in existing vcam/controller flows only because
  `save_animation` always authors the same fixed attribute set every time. Camera promotion needed
  a scoped fix (`_evict_and_activate_take`, Phase 3) because it does not share that invariant. Not
  generalized to fix vcam/controller/skel takes — no ask for it, real but separate scope.

## Next action

Phase 0 is DONE. Next: dispatch Phase 1 (manifest allowlist rework) to `python-engineer` with the
exact diffs from `13-camera-promotion-and-import.md` §3.2/§3.3 inlined into the task — do not make
the subagent re-read this ledger or the design doc from scratch; hand it the concrete diff text.
