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
- **Static overrides = genuine USD defaults + `theatre_manifestOverride` customData marker**
  (corrected from the originally-specified colon form during Phase 1 — Sdf customData dict keys go
  through TfIsValidIdentifier and reject ':'; see Phase 1 row), not disguised single-sample
  "animation." Deliberately not routed around — see design §3.4.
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
- **CORRECTED post-ratification (independent review, 2026-08-04): provenance attrs
  (`theatre:promotedFrom`, `theatre:promotedTake`) ARE marked with `mark_manifest_override`, not
  left unmarked.** Original §4.5 reasoning ("provenance for humans/tools inspecting the take file
  directly, not part of the runtime attribute contract") was wrong — `set_custom_string_attr`'s own
  docstring documents that its output "WILL ride into flatten_stage_for_clip output," so under the
  ratified per-shot-clip-resident design (§1) these attrs land in the shot's clip file and get
  scanned by `GenerateClipManifestFromLayers` same as any other attribute; left unmarked and static,
  `filter_manifest_to_animated` strips them, making provenance invisible at composed-scene
  resolution — the exact consumption path the brief's acceptance criterion cares about. Fix: two
  `mark_manifest_override` calls added in `promote_camera_to_scene`, `set_custom_string_attr` itself
  left untouched (shared with unrelated `theatre:skelRootSuffix` use case). See design §4.5.
- **Ordering correction found during the same review: the trailing `flatten_stage_for_clip` call
  (§4.9) must run strictly after provenance stamping, not immediately after the static-attribute
  writes.** `_propagate_manifest_override_markers` only sees markers present on the source stage at
  flatten time — provenance must be stamped before that flatten runs, or its markers never reach
  the clip file even though the marking code ran. See design §4.9 (now explicit about this).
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
| 1 | Manifest allowlist rework (`stagelib/_manifest_utils.py` + `stagelib/flatten_stage_for_clip.py`) | python-engineer | DONE — implemented as specified but with `MANIFEST_OVERRIDE_MARKER` renamed `theatre:manifestOverride` → `theatre_manifestOverride` (colon form verified to raise `Tf.ErrorException`: Sdf customData dict keys must be valid identifiers, unlike namespaced property names) and `_propagate_manifest_override_markers` switched from `SetCustomDataByKey` (does not exist on `Sdf.AttributeSpec`, only on composed `Usd.Attribute`) to the same dict-reassignment pattern `mark_manifest_override` uses — both verified against a real pxr 26.8 install, not assumed; new test file `tests/test_manifest_override.py` (5 tests), all pass standalone and under pytest; full existing suite `tests/test_camera_anim_take.py` (17 tests) still passes, ruff clean |
| 2 | `querylib/list_cameras_in_file.py` | python-engineer | DONE — added try/except around `Usd.Stage.Open` (empirically raises `Tf.ErrorException` on an unopenable path rather than returning falsy; the spec's own "never raises" contract needed it), tests 4/4 pass under hython |
| 3 | `animlib/promote_camera_to_scene.py` + `primlib/set_camera_intrinsics_on_layer.py` + `primlib/set_static_xform_on_layer.py` + `animlib/_take_family_utils.py` | python-engineer | DONE — all 4 files created as specified. Bootstrap-marker choice: **(a)** (accept the harmless-but-meaningless `theatre_manifestOverride` marker on master content; master is never clip-registered). `_derive_master_path` imported cross-module from `animlib/load_skel_anim_to_layer.py` as spec'd, kept as-is (not promoted to a shared non-underscore helper — still only 2 call sites). One factoring beyond the literal spec: `_take_family_utils.py` also exposes a private `_evict_take_family` (eviction only, no activate), used both by `_evict_and_activate_take` (unchanged public contract) and directly by `promote_camera_to_scene`'s animated-xform branch, which must evict BEFORE calling `save_animation` (which does its own activation) — `_evict_and_activate_take` alone can't express "evict now, activate later." Two guards added beyond spec, both raising `RuntimeError` (never silently guessing): a source authoring only one of `xformOp:translate`/`xformOp:orient` (Theatre cameras always author both as a pair), and a source with nothing promotable at all. New test file `tests/test_promote_camera_to_scene.py`, 9 tests (bootstrap idempotency, fully-animated, mixed animated-translate/static-orient, fully-static + real manifest-filter survival, idempotent re-promotion residue-clearing, provenance survival off the flattened clip, never-manufactures-fStop, partial-xform-pair raise, non-camera-source raise), all pass standalone. Full regression: `test_camera_anim_take.py` (17), `test_manifest_override.py` (5), `test_list_cameras_in_file.py` (4), `test_content_revision.py` (8) all still pass — 43/43 total, `ruff check` clean on all 5 new/touched files. `mypy`/`semgrep` not available in this environment, not run. Minor doc-only correction: `_validate_camera_anim_source.py` actually lives in `animlib/`, not `primlib/` as the task text said. |
| 4 | `animlib/import_camera_animation.py` | python-engineer | DONE — created `animlib/import_camera_animation.py`, reusing Phase 2/3 atomics (`list_cameras_in_file`, `set_camera_intrinsics_on_layer`, `set_static_xform_on_layer`, `save_animation`, `_new_take_path` imported cross-module from `promote_camera_to_scene`). Unlike Phase 3's same-stage shortcut, every value here is converted source-native → UE → target-native using the SOURCE stage for decode and the TARGET stage for encode (fStop excepted, dimensionless, copied raw). `_compute_offset` implements the 3-tier timecode fallback verified against a live pxr 26.8 install (`Usd.Stage.HasAuthoredTimeCodeRange()`/`GetStartTimeCode()`, not `Sdf.Layer.startTimeCode`). Two deviations beyond the literal spec, both flagged: (1) added a `RuntimeError` guard for a partial `xformOp:translate`/`xformOp:orient` pair (not in the spec's own `Raises:` list) — neither `save_animation` nor `set_static_xform_on_layer` supports authoring one op without the other, and manufacturing an identity default for the missing half would itself be a silently-wrong import, so this fails loudly instead of guessing, extending Phase 3's identical same-shape guard to external sources; (2) added an unconditional trailing `flatten_stage_for_clip` call before return (spec's numbered algorithm didn't list one) — closes a real gap where `xform_is_animated=True` + additional static intrinsics on the same take would be written to disk AFTER `save_animation`'s own flatten and stay invisible to playback until an unrelated later flatten, mirroring `promote_camera_to_scene`'s own step-9 rationale for the same failure class. New test file `tests/test_import_camera_animation.py`, 11 tests (critical mismatched-upAxis+metersPerUnit conversion with a raw-value negative control, all 3 offset-fallback tiers, multi-camera explicit-selection isolation, never-manufactures-missing-fStop, fStop-never-unit-converted at mismatched mpu, fully-static no-time-samples-created, target-side rejection, source-side rejection with a distinct message, unopenable-source-file rejection), all pass standalone. Full regression: `test_camera_anim_take.py` (17), `test_manifest_override.py` (5), `test_list_cameras_in_file.py` (4), `test_promote_camera_to_scene.py` (9), `test_content_revision.py` (8) all still pass — 54/54 total under both standalone runs and `pytest`. `ruff check` clean on both new files. `mypy`/`semgrep` not available in this environment, not run (same as Phase 3). |
| 5 | QA: Part B skel regression, promotion idempotency (differing attr subsets), **empirical clip-fallthrough test (usdview + UE, Houdini if available) — gates sign-off**, import round-trip fidelity, timecode-offset fallback branch | qa-engineer | **IN PROGRESS — BLOCKING FINDINGS, does NOT gate sign-off clean.** New file `tests/test_scene_composition_fallthrough.py` (5 tests) builds the commissioned empirical clip-fallthrough test with plain `pxr` (`Usd.Stage.Open` on a fully-assembled, 2-shot composed `{seq}_scene.usda`, built via the REAL `stagelib.update_master_clips` + `animlib.promote_camera_to_scene` call path, not hand-rolled) and found THREE independent, reproducible, confirmed bugs — all asserted as the CORRECT/intended behavior per instruction (not softened into passing characterizations), so all three currently FAIL on purpose: **(1)** `stagelib/update_master_clips.py`'s `master_usda_rel` (step 3) is authored as `master/lay/layout/{seq}_master.usda`, which does not exist on disk — the real master lives at `master/{seq}_master.usda` (matches `create_shot.py`, `load_skel_anim_to_layer._derive_master_path`, `exit_shot.py`'s `find_master_layer` lookup, and CLAUDE.md's documented shape; only `update_master_clips.py` disagrees). Confirmed via a runtime Usd/Sdf warning ("Could not load sublayer ...; skipping") plus a direct file-existence check. Consequence, also confirmed: with this live, `/world/{seq}/cameras/cam_{seq}` does not compose AT ALL on the scene stage, in ANY shot's window — not a fallthrough problem, a total absence, and it affects ALL master-owned scene-level content (skel bindings included), not just cameras, for every sequence's first scene assembly. **(2)** `Usd.ClipsAPI.GenerateClipManifestFromLayers` — called for real by both `add_shot_clip` and `update_master_clips` — drops any attribute with zero time samples before `filter_manifest_to_animated`'s `theatre_manifestOverride` marker is ever consulted (a pxr behavior `test_manifest_override.py`'s own docstring already documented, and `test_promote_camera_to_scene.py` already worked around by hand-building its manifest instead of calling the real generator) — but no existing test, until this one, exercised the marker mechanism through the REAL production call path. It does not survive there: a purely-static promoted camera's data never reaches the real scene manifest at all, for any shot. **(3, the primary commissioned question)** with (1) patched out-of-band (documented in-code exactly why — a one-line post-hoc fix to the scene root's `subLayerPaths`, not a rewrite of any logic under test) and (2) bypassed via an ANIMATED promotion, a manifest-declared attribute in a shot that never authored it resolves to **`None` (completely unresolved)** for the shot's entire active window — not master's baseline default, not shot A's leaked value (explicitly ruled out), not an exception. Confirmed reproducible at the window's start/mid/end; a `Usd.TimeCode.Default()` (untimed) query on the same attribute DOES correctly show master's baseline (clips only engage for numbered timecodes), and an attribute no shot ever promoted (`focalLength`) correctly falls through to master uniformly in BOTH shots' windows — isolating the gap specifically to "manifest-declared-by-a-sibling-shot" attributes. This confirms the design brief's exact stated risk: promoting a camera in one shot silently breaks every other shot's camera on the composed SEQUENCE stage (per-shot playback via `enter_shot`'s clip-swap is a separate arc, NOT implicated). **Honest scope limit, per instruction: this is a faithful plain-`pxr` composition test (same engine usdview/UE's stage actor use for value-clip/manifest resolution), NOT a UE-editor or Houdini/Solaris run — neither was available this session. Whether UE's or Houdini's particular USD fork diverges from stock pxr on this exact resolution rule is UNVERIFIED and NOT claimed closed** (this codebase's own `normalize_manifest` docstring already documents one such divergence point elsewhere, so the concern is not hypothetical). — Separately, coverage-gap tests added to `tests/test_promote_camera_to_scene.py` (9→14, 12→14 after Phase 6's own +3 matrix-form tests already present): `test_KNOWN_GAP_zero_xform_ops_evicts_prior_promotion_position` (characterization, PASSES — documents that a source authoring NEITHER `xformOp:translate` NOR `xformOp:orient` is let through silently for an intrinsics-only promotion, and because re-promotion evicts the whole `promoted` take family regardless of the new source's attribute subset, this silently WIPES a prior promotion's position with no error, reverting to master's bootstrap baseline; flagged as a fix candidate, not fixed by QA, not the orchestrator's call to make unilaterally) and `test_idempotent_repromotion_three_plus_cycles_no_residue_at_any_step` (PASSES — 4 successive re-promotions with alternating animated/static/absent attribute subsets, residue checked after EVERY cycle, not just the end state; the pre-existing `test_idempotent_repromotion_clears_residue` only covered 2 cycles). — Re-verified (read-only) `tests/test_import_camera_animation.py::test_mismatched_units_and_axis_conversion` is genuinely rigorous: source is authored Z-up/`metersPerUnit=0.01`, target is Y-up/`metersPerUnit=1.0` — a real 2-axis + 100x-scale difference, not vacuously identical values; no change needed. **Full regression: 67 collected (64 passed, 3 failed — the three findings above, all in the new file), both standalone and under `pytest`: `test_camera_anim_take.py` (17), `test_manifest_override.py` (5), `test_list_cameras_in_file.py` (4), `test_promote_camera_to_scene.py` (14), `test_import_camera_animation.py` (14), `test_content_revision.py` (8), `test_scene_composition_fallthrough.py` (5, 2 pass / 3 fail).** Do not mark this row DONE, and do not "fix" the 3 failing tests to match current output — they assert the intended/correct behavior on purpose; either the production code needs a fix (candidates noted per-finding above) or an explicit ruling accepting current behavior is needed, at which point the specific test(s) should be converted to documented characterizations, not silently inverted. |
| 6 | code-reviewer checkpoint — flag shared `flatten_stage_for_clip` change specifically; confirm retirement blocker (Phase 7 below) still holds | code-reviewer | Found and flagged a confirmed blocker (matrix-form xform detection gap in both Phase 3/4 `_classify` helpers — independently verified by the orchestrator against `set_prim_transform.py`); fix implemented, see "Post-implementation fixes" below. Retirement blocker (Phase 7) not re-examined by this pass. |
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

## Post-implementation fixes

- **2026-08-04 — matrix-form xform detection gap (confirmed blocker, now fixed).** Found by
  code-reviewer's Phase 6 pass, independently confirmed by the orchestrator by reading
  `primlib/set_prim_transform.py` directly (not taken on trust): both Phase 3's
  `promote_camera_to_scene.py::_classify` and Phase 4's `import_camera_animation.py::_classify`
  detected a source camera's transform ONLY via `GetAttribute("xformOp:translate")` /
  `GetAttribute("xformOp:orient")`. That assumption is false whenever the source's active
  `xformOpOrder` is a single combined `xformOp:transform` matrix — which is exactly the shape
  `set_prim_transform.py` leaves behind once a camera has ever been moved through UE's Set Design
  gizmo write-back path (its matrix branch, once taken, never reverts to separate ops), and is also
  the ordinary shape of a DCC matrix-track export (Maya/Houdini/etc.), not a UE-specific edge case.
  On such a source both attribute lookups returned an absent attribute, both `translate_c`/`orient_c`
  classified as `None`, and — since any other promotable/importable attribute (near-universal;
  `focalLength` etc.) was still present — promotion/import proceeded anyway, silently producing a
  camera with NO baked position/rotation at all. For `promote_camera_to_scene` specifically this also
  evicts the prior promotion's take family first, so a re-promotion from a matrix-form source silently
  wiped the previous promotion's position data and put nothing back.

  **Fix:** factored the fixed detection logic into one new shared, underscore-prefixed helper,
  `animlib/_camera_xform_classify.py` (`classify_camera_xform`), used by both
  `promote_camera_to_scene.py` and `import_camera_animation.py` — code-reviewer had already flagged
  the two independently-written partial-pair guards as a drift risk even before they disagreed; this
  bug was that risk materializing (the identical wrong assumption, written twice), so a second
  duplicated fix was rejected in favor of one shared implementation. The helper builds
  `{op.GetOpType(): op for op in UsdGeom.Xformable(source_prim).GetOrderedXformOps()}` — mirroring
  `set_prim_transform.py`'s own pattern exactly — and if `UsdGeom.XformOp.TypeTransform` is present,
  decomposes it via `Gf.Transform` (per-time-sample when `GetTimeSamples()` has 2+ samples, i.e. the
  matrix-form ANIMATED case neither original `_classify` had any path for at all; single resolved
  value otherwise). `Gf.Transform.GetRotation()` returns a `Gf.Rotation`; the verified conversion
  chain to what `usd_cam_rot_to_ue`/`ue_rot_to_usd_cam` accept is `Gf.Rotation.GetQuat()` → `Gf.Quatd`
  → `Gf.Quatf(quatd)` (the sibling `GetQuaternion()` returns the legacy non-templated `Gf.Quaternion`
  and does **not** construct a `Gf.Quatf` — raises `TypeError` — confirmed empirically against the
  live pxr 25.08/26.8-family install at `C:\Python\Python313\Lib\site-packages\pxr`, not assumed).
  `Gf.Transform.GetScale()` is checked against identity with `math.isclose(rel_tol=1e-5,
  abs_tol=1e-5)` (grounded in `_validate_camera_anim_source.py`'s existing `_MPU_REL_TOL = 1e-6`
  `math.isclose` idiom, loosened one order of magnitude for the extra `Matrix4d` round-trip); a
  non-identity scale raises `RuntimeError` naming the source prim path and the scale values, rather
  than silently dropping it — this pipeline's camera attribute contract (`add_camera` /
  `save_animation` / `set_static_xform_on_layer`) has no scale-authoring concept anywhere. The
  original separate-op-form detection and partial-pair guard are preserved byte-for-byte as the
  fallback path when no `TypeTransform` op is present.

  A related, minimal, consequential fix was needed and made in the same pass:
  `import_camera_animation.py::_compute_offset`'s tier-1 "camera's own earliest authored sample" scan
  iterated `_ALL_ATTRS`, which never included `xformOp:transform` — so a matrix-form **animated**
  import source would have its detection fixed but its timecode-remap offset silently fall through to
  the tier-2/3 stage-level fallback instead of anchoring on the camera's own data, misplacing every
  imported frame by the gap between the two. Fixed by adding `"xformOp:transform"` to that scan's
  attribute-name list. This is the identical failure shape (matrix-form not recognized as authoring
  xform data) relocated to a second call site, not a new concern — flagged here explicitly rather than
  folded in silently.

  `promote_camera_to_scene.py`'s pre-existing out-of-range (`shot_start`/`shot_end`) sanity warning
  for animated `xformOp:translate`/`xformOp:orient` samples — previously implicit in that file's
  `_classify` closure — was reproduced explicitly at the call site after switching to the shared
  helper (`classify_camera_xform` has no notion of `shot_end`, since it is shared with
  `import_camera_animation`, which has none), so this is a pure refactor with no diagnostic lost.

  **Files changed:** new `python/animlib/_camera_xform_classify.py`; edited
  `python/animlib/promote_camera_to_scene.py`, `python/animlib/import_camera_animation.py`; edited
  `tests/test_promote_camera_to_scene.py` (+3 tests: matrix-form static, matrix-form animated,
  non-identity-scale raise), `tests/test_import_camera_animation.py` (+3 tests: same three, at
  mismatched upAxis/metersPerUnit — the realistic DCC-export shape). Full regression: 60/60 passed
  (`test_promote_camera_to_scene.py` 12, `test_import_camera_animation.py` 14,
  `test_camera_anim_take.py` 17, `test_manifest_override.py` 5, `test_list_cameras_in_file.py` 4,
  `test_content_revision.py` 8), both standalone and under `pytest`; all pre-existing separate-ops
  tests pass **unchanged** (zero regressions). `ruff check` clean on all new/touched files.
  `mypy`/`semgrep` still not available in this environment (same limitation Phases 3/4 recorded), not
  run.

## Next action

Phase 0 is DONE. Next: dispatch Phase 1 (manifest allowlist rework) to `python-engineer` with the
exact diffs from `13-camera-promotion-and-import.md` §3.2/§3.3 inlined into the task — do not make
the subagent re-read this ledger or the design doc from scratch; hand it the concrete diff text.
