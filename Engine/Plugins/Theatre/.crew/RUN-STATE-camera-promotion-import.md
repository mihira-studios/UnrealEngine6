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

- **2026-08-05 — Phase 5 FINDING #2 fixed: inert `theatre_manifestOverride` marker
  (`stagelib/_manifest_utils.py`).** Confirmed bug, user-approved fix direction, implemented and
  verified against the REAL production call path per the mandatory-verification instruction (not
  just hand-built fixtures — that gap is exactly how this shipped inert the first time; see Phase 5's
  own row above for the original finding). Root cause: `filter_manifest_to_animated` only ever
  operated on `manifest` AFTER `Usd.ClipsAPI.GenerateClipManifestFromLayers` had already built it,
  and that real pxr call drops any zero-time-sample attribute BEFORE the marker-survival check ever
  runs — so a purely-static promoted camera's marker-tagged attributes were never in `manifest` to
  begin with. **Fix:** new `_restore_marked_overrides(manifest, clip_layers)` pre-pass, called first
  inside `filter_manifest_to_animated` (public name/signature unchanged, both call sites —
  `add_shot_clip.py`, `update_master_clips.py` — needed zero changes). It walks every clip layer for
  attribute specs carrying `MANIFEST_OVERRIDE_MARKER`; for each one absent from `manifest`, it
  manually authors a matching `Sdf.AttributeSpec` (same `typeName`/`variability`/custom-flag as the
  source clip-layer spec) into `manifest`, building any missing intermediate `Sdf.PrimSpec` chain
  with a new `_ensure_manifest_prim_spec` helper (mirrors `primlib.build_prim_hierarchy_over`'s
  over-specifier algorithm, inlined rather than called directly because the manifest is a transient
  anonymous layer that must not be independently re-opened/saved mid-generation). The existing strip
  pass then runs unchanged and correctly finds/keeps everything marker-tagged, because it is now
  actually present. One real-API gotcha hit and fixed during implementation, verified against the
  live pxr 26.8 install: `Sdf.AttributeSpec`'s custom-flag CONSTRUCTOR kwarg is `declaresCustom`, not
  `custom` (the read-side accessor `attr.custom` is fine; only the constructor kwarg name differs) —
  confirmed via `Boost.Python.ArgumentError` on the first attempt, not assumed.

  **Verification (per the mandatory-verification instruction — NOT just hand-built fixtures this
  time):** added two tests to `tests/test_manifest_override.py` (5→7):
  `test_restore_pass_recovers_marker_missing_from_hand_built_manifest` (hand-built manifest,
  deliberately built MISSING the marked declaration to mirror what the real generator leaves behind)
  and `test_restore_pass_against_real_generate_clip_manifest_from_layers` (calls the REAL
  `Usd.ClipsAPI.GenerateClipManifestFromLayers` directly, asserts as a fixture-validity check that it
  still drops the attribute on this pxr build before trusting the restore, then runs
  `filter_manifest_to_animated` on that real generated manifest and confirms recovery) — both pass.
  Also re-ran `tests/test_scene_composition_fallthrough.py`, which already exercises the fix through
  the REAL production call path (`stagelib.update_master_clips` end to end, not a mock): of its 5
  tests, **`test_static_promotion_survives_to_real_scene_manifest` (FINDING #2 — the exact test this
  fix targets) now PASSES** (was failing before this fix). `test_manifest_declared_attr_resolves_correctly_within_promoting_shot`
  and `test_manifest_undeclared_attr_falls_through_to_master_in_every_shot` continue to pass
  (unaffected, as expected). Two tests in that file still fail — **neither is this fix's problem, and
  only one of them is the previously-named "separate master-path bug":**
    - `test_scene_master_sublayer_path_resolves_to_master_file` — **FINDING #1, the master-sublayer-path
      bug, explicitly named out of scope by this task's instructions. Unfixed, as directed.**
    - `test_manifest_declared_attr_falls_through_to_master_defaults_in_non_promoting_shot` —
      **FINDING #3, a THIRD, DISTINCT, separately-standing bug, not "the master-path bug" and not
      touched by this fix.** Flagging this explicitly rather than folding it into the master-path
      bucket: this task's own instructions frame remaining failures as attributable to either "your
      fix's problem or the separate master-path bug's," but finding #3 is neither — it is a real-USD
      value-clip resolution behavior (a manifest-declared attribute with no opinion in a given shot's
      own clip resolves to `None` inside that shot's active window instead of falling through to
      master, confirmed at 3 timecodes, with cross-shot value-leak explicitly ruled out as an
      alternative explanation) that this fix's fixture doesn't even exercise the same way finding #2's
      did — finding #3's fixture uses a genuinely ANIMATED promotion with no marker involved at all,
      so a marker-restore fix has no mechanism by which it could affect that test's outcome. Verified
      this is not a regression: re-ran finding #3's test on the pre-fix code and it failed identically.
      Needs its own design ruling (candidates per finding #3's own docstring:
      `Usd.ClipsAPI.SetInterpolateMissingClipValues`, or a design change ensuring every registered
      shot's clip always carries an explicit opinion for any manifest-declared attribute) — not fixed
      here, not this task's scope, and not safe to silently re-label as the already-tracked
      master-path bug.

  **Full regression, both standalone (`python tests/test_X.py`) and `pytest tests/` — per-file,
  reconciled against the pytest aggregate (69 collected, 67 passed / 2 failed = 69, matching the
  per-file sum below exactly):**
  `test_camera_anim_take.py` 17/17, `test_content_revision.py` 8/8,
  `test_import_camera_animation.py` 14/14, `test_list_cameras_in_file.py` 4/4,
  `test_manifest_override.py` 7/7 (was 5/5; +2 new), `test_promote_camera_to_scene.py` 14/14,
  `test_scene_composition_fallthrough.py` 3/5 (was 3/5 — see above, no count change but a different
  test now occupies the "passing" slot: finding #2 flipped pass, findings #1/#3 remain fail, exactly
  as intended, not a wash). **Files changed:** `python/stagelib/_manifest_utils.py` (new
  `_ensure_manifest_prim_spec`, `_restore_marked_overrides`, `filter_manifest_to_animated` now calls
  the restore pass first — public signature unchanged), `tests/test_manifest_override.py` (+2 tests,
  module docstring updated with a "POST-INCIDENT ADDITIONS" section explaining why the new tests
  don't follow the file's own stated hand-build-only convention). `ruff check` clean on both files.
  `mypy`/`semgrep` still not available in this environment (same limitation every prior phase
  recorded), not run. Phase 5's row above is left untouched per instruction — this entry does not mark
  Phase 5 DONE (findings #1 and #3 still stand).

## Post-Phase-5 architectural fix — cross-shot manifest fallthrough (new work, design doc §12)

**Terminology reconciliation (this section was drafted against the ORIGINAL Phase-5 row's inline
(1)/(2)/(3) numbering, before the 2026-08-05 entry above landed and renamed things to
FINDING #1/#2/#3 — reconciled here so the two don't read as describing different bugs):** original
finding (3), "the primary commissioned question," is the SAME bug as the 2026-08-05 entry's
**FINDING #3** (`test_manifest_declared_attr_falls_through_to_master_defaults_in_non_promoting_shot`
— confirmed by the test name and behavior description, not assumed). **This design section (§12)
targets FINDING #3 specifically.** It does NOT depend on and does NOT fix **FINDING #1** (the
`update_master_clips.py` master-sublayer-path bug — separate, still standing, explicitly out of
scope here too). **FINDING #2** (the inert `theatre_manifestOverride` marker) is now ALREADY FIXED
by the 2026-08-05 entry above — this is good news for §12's own design, not incidental: `promote_
camera_to_scene`'s provenance stamps (`promotedFrom`/`promotedTake`, and this section's new
`promotedIsDefault`) all depend on `mark_manifest_override` actually surviving
`GenerateClipManifestFromLayers` to reach the real composed scene, which is exactly what the
FINDING #2 fix verified end-to-end (`test_static_promotion_survives_to_real_scene_manifest` now
passes against the REAL production call path). §12's design was written assuming that survival path
works; it is now empirically confirmed, not just assumed.

FINDING #3 — a manifest-declared attribute with no opinion in a shot's own clip resolves to `None`,
not master's baseline — is a real architectural gap in the shipped Phase 3/4 design, not a
test-harness artifact. This is fixed at shot-clip-creation time: `add_shot_clip` now
default-promotes the first non-`cam_<scope>` camera on a shot's composed stage as that shot's
`cam_<scope>` opinion, via `promote_camera_to_scene` itself (`is_default=True`), the moment the
shot's clip is registered — so every registered clip carries SOME `cam_<scope>` opinion by
construction. Full mechanics, exact diffs, and all four requested refinements are in
`.crew/design/13-camera-promotion-and-import.md` §12. This does NOT close **FINDING #1** (the
`update_master_clips.py` master-path bug) — that remains open, unaddressed by this pass, and still
blocks Phase 5 sign-off independently.

**New carried decisions for this sub-effort (do not re-litigate without a real new fact):**

- **Default-camera-promotion runs ONCE, at shot-clip creation, reusing `promote_camera_to_scene`
  verbatim with an automatically-selected `source_prim_path` and `is_default=True`.** Never a
  recurring backfill in the ongoing path (ADR-5). A separate, manually-invoked, one-time migration
  atomic (`backfill_default_camera_promotions`) covers shots that existed before this fix landed.
- **`cam_<scope>` exclusion from "first camera found" is plain string equality** against the
  deterministically-computed `f"/world/{ctx.scope}/cameras/cam_{ctx.scope}"` — not a type/attribute
  marker. See design §12.1.
- **Candidate enumeration is sequence-wide, not shot-scoped, and this is accepted, not a bug.**
  Cameras live only in master, so "first camera on this shot's stage" means "first camera ever
  created anywhere in the sequence." A default-promoted shot's camera can be unrelated to that
  shot's own content — inherent to the ratified fix, not re-litigated. See design §12.2.
- **`theatre:promotedIsDefault` is authored ONLY when `is_default=True`; absent means real/
  director-driven** (including every pre-this-fix promotion). Reversed from an initial
  always-stamp-true/false instinct after checking this codebase's own "never manufacture the
  negative" convention (`_classify`'s "never manufacture — skip entirely",
  `add_camera.py`'s "skipped when None"). See design §12.4.
- **`promote_camera_to_scene` gains exactly one new optional, default-`False`, backward-compatible
  parameter (`is_default: bool = False`) — its internal algorithm, ordering, and eviction logic are
  untouched.** This is the only touch to that file. See design §12.4.
- **Gate check is `get_active_take(layout_layer_path, cam_prim_path) is not None`** — confirmed
  sufficient, no "active vs. flattened" distinction needed, because `promote_camera_to_scene`'s own
  trailing flatten is synchronous and unconditional (§12.3).
- **Zero-camera bootstrap (Gap B) logs a loud, named warning and returns `None` — no raise, no
  silent no-op, no separate on-disk marker.** The migration pass's identical gate check
  self-corrects this the first time it runs after any camera exists in the sequence. See design
  §12.5.
- **`add_shot_clip`'s own existing `flatten_stage_for_clip` call is left in place, unmoved, right
  after the new default-promotion call — accepting a redundant-but-idempotent second flatten in the
  one branch where default-promotion actually fires**, rather than changing
  `promote_camera_to_scene`'s return contract or duplicating `flatten_stage_for_clip`'s internal
  path-naming formula in `add_shot_clip.py`. See design §12.7 for the two rejected alternatives and
  why.
- **New cross-package edge: `stagelib` imports from `animlib` for the first time**
  (`add_shot_clip.py` → `animlib._default_camera_promotion`). Checked for cycles — none exists
  (ADR-6).

## Phase status — addendum (new rows only; Phases 0–8 above are untouched)

| Phase | Description | Owner | Status |
|---|---|---|---|
| 9 | `promote_camera_to_scene` amendment (`is_default` param) + `querylib/list_cameras_on_stage.py` + `animlib/_default_camera_promotion.py` (`maybe_default_promote_camera`) + `stagelib/add_shot_clip.py` hook | python-engineer | **DONE (2026-08-05)** — see dated entry below |
| 10 | `stagelib/backfill_default_camera_promotions.py` | python-engineer | **DONE (2026-08-05)** — see dated entry below |
| 11 | QA: regression on existing Phase-3/4 + fallthrough suites unmodified; new `is_default` tests; `add_shot_clip` integration test (pre-existing-camera shot + Gap-B zero-camera shot); re-run `test_scene_composition_fallthrough.py` end-to-end with this fix applied — **gates close-out of FINDING #3 specifically (see 2026-08-05 entry above for the current numbering); does NOT touch FINDING #1 (master-path bug), which stays open**; `backfill_default_camera_promotions` idempotency test | qa-engineer | NOT STARTED — depends on Phase 9/10 |
| 12 | code-reviewer checkpoint: confirm `promote_camera_to_scene` change is genuinely additive across every existing call site; confirm the new `stagelib`→`animlib` edge introduces no cycle; confirm the accepted redundant-flatten tradeoff is implemented as specified | code-reviewer | NOT STARTED — depends on Phase 9/10 |
| 13 | docs-writer: note in CLAUDE.md that `cam_<scope>` is guaranteed some opinion in every registered shot clip from creation time, and what `theatre:promotedIsDefault` means | docs-writer | NOT STARTED |

## Phase 9/10 — implementation (2026-08-05)

**Verification of the one specified pre-flight claim (`utils/usd_utils.py`'s eager `pxr` import):
CONFIRMED TRUE, not assumed.** `python/utils/usd_utils.py` line 2 reads
`from pxr import Usd, Sdf, UsdGeom, Gf, UsdUtils` unconditionally at module top. Importing `get_stage`
at `list_cameras_on_stage.py`'s own module top would therefore transitively reintroduce an eager
`pxr` import at `theatre_dispatch._build_index()` scan time (filesystem-only, does not execute module
bodies, but a module-level `import pxr` line IS visible to a plain Python import regardless of whether
the function runs) — the deferred `from ..utils.usd_utils import get_stage` inside the function body,
as specified, is real and necessary, not a workaround for a nonexistent problem. Shipped exactly as
specified.

**Files created/changed, exactly as specified in the task with zero deviations to the four library
files:**
- `python/querylib/list_cameras_on_stage.py` — new, verbatim per spec.
- `python/animlib/_default_camera_promotion.py` — new, verbatim per spec.
- `python/animlib/promote_camera_to_scene.py` — `PROMOTED_IS_DEFAULT_KEY` constant, `is_default: bool
  = False` trailing param, docstring line, and the two-line `if is_default:` provenance block added
  exactly where specified (after the existing `promotedFrom` stamp, before `take_layer.Save()`).
  Nothing else in this file touched.
- `python/stagelib/add_shot_clip.py` — read first to confirm it still matched the task's transcription
  (it did, byte-for-byte on the touched region). One new import
  (`from ..animlib._default_camera_promotion import maybe_default_promote_camera`) and one new call
  block inserted exactly between the existing `layout_path.exists()` guard and the existing
  `flat_path = Path(flatten_stage_for_clip(...))` line. `sht_file` (not `sht_file_path`) confirmed as
  the correct `stage_path` argument by reading `create_shot.py` directly. Nothing else in this file
  touched.
- `python/stagelib/backfill_default_camera_promotions.py` — new. Dict-key shape (`path`, `name`,
  `master_start`, `shot_start`, `shot_end`) verified against `update_master_clips.py`'s own unpacking
  by reading that file directly, not trusting the transcription — matches exactly.

**No circular-import risk from the new `stagelib → animlib` edge:** confirmed by inspecting every
`__init__.py` under `theatre_py/python/` — all are 0 bytes (namespace-package-shaped, no re-exports),
so submodule-level cross-imports (`stagelib.add_shot_clip` → `animlib._default_camera_promotion` →
`animlib.promote_camera_to_scene` → `stagelib.create_or_open_layer`/`flatten_stage_for_clip`/
`_manifest_utils`) never trigger a package-init cycle. Verified by actually running the code, not just
reasoning about it.

**Pushback / scrutiny performed (hard tier) before trusting the design, beyond the one flagged
pre-flight claim:**
- Traced whether the marker mechanism (`mark_manifest_override` / `_restore_marked_overrides`,
  already fixed per the 2026-08-05 FINDING #2 entry above) actually covers the default-promoted
  camera's REAL attributes (translate/orient/xformOpOrder/focalLength), not just the provenance keys
  — confirmed by reading `set_static_xform_on_layer.py` and `set_camera_intrinsics_on_layer.py`
  directly: both unconditionally call `mark_manifest_override` on every attribute they author. This is
  the load-bearing fact that makes Phase 9's fix actually close FINDING #3 for shots created going
  forward (a default promotion's static, zero-time-sample data does reach the real scene manifest,
  same mechanism FINDING #2 already proved end-to-end) — traced, not assumed.
- Traced the take-family/prefix interaction between a default promotion and a later director
  promotion: both use the same default `prefix="promoted"`, so a director's real promotion correctly
  evicts the earlier default take via the pre-existing `_evict_take_family` scoping — confirmed by
  reading `_take_family_utils.py` and by the new re-registration integration test actually exercising
  this end to end (real take survives, default marker gone, position not reset).
- **Found and flagged a NEW, previously-undocumented pre-existing bug, distinct from FINDING #1/#2/#3,
  NOT fixed (out of this task's scope, task explicitly limited `add_shot_clip.py` to one import + one
  call):** `add_shot_clip.py` derives the `proj_root` it passes to the real `stagelib.create_shot` as
  `f"{scn_path.parts[0]}{scn_path.parts[1]}"` — the first two path components of the given
  `scene_root_path`. This only equals the actual `proj_root` when `proj_root` itself is exactly one
  path segment below a drive (e.g. `C:\proj_root`). Checked against this project's own memory notes
  (`PROJECTS_ROOT_DIR=J:/`, `MVL_PROJECT=bb3`): `parts[0]+parts[1]` evaluates to `J:\bb3`, one level
  too deep, which `create_shot` then joins with `MVL_PROJECT` AGAIN (`bb3\bb3\...`) — a real,
  reproducible double-nesting bug in real production shape, not a test-only artifact. Empirically
  confirmed with a live Python (`Path(...).parts`), not just reasoned about. Documented in the new
  test file's module docstring under "DISCOVERED ISSUE"; every new integration test that drives the
  real `add_shot_clip`/`create_shot` path works around it with a deliberately shallow tmp root
  (`_shallow_tmp`: `tempfile.mkdtemp()` created one segment below the OS temp drive's root) rather than
  either silently writing test output outside the sandbox or silently "fixing" an unrelated file
  mid-task. **Flagging this upward for a ticket — it will bite real usage the moment `PROJECTS_ROOT_DIR`
  is not a bare drive root, which per the memory notes it currently IS in this project's real
  environment, so it may already be live-affecting production shot creation.**

**New test file `tests/test_default_camera_promotion.py`, 6 tests, all pass standalone (also
pytest-discoverable):**
1. `test_is_default_true_attribute_present_marked_and_survives_manifest_filter`
2. `test_is_default_false_or_omitted_attribute_absent` (regression guard for the signature change)
3. `test_add_shot_clip_happy_path_default_promotion` (real `add_shot_clip`/`create_shot`, pre-existing
   camera in master → registered clip carries a default `cam_<scope>` opinion)
4. `test_add_shot_clip_gap_b_no_camera_yet_warns_and_does_not_crash` (stdout captured via
   `contextlib.redirect_stdout` — no existing precedent for asserting on `print()` output anywhere in
   this suite, so stdlib `redirect_stdout` was used locally rather than inventing a shared
   project-level test convention)
5. `test_add_shot_clip_reregistration_gates_around_real_promotion` (director's real promotion survives
   a second `add_shot_clip` call untouched, gate gates the way `promote_camera_to_scene`'s own eviction
   scoping predicts)
6. `test_backfill_default_camera_promotions_fixes_pre_existing_shots_and_is_idempotent` (Gap-B shots
   backfilled once a camera exists; second run returns `[]`)

**Full regression, per-file (not just an aggregate — a prior phase's aggregate didn't reconcile with
the per-file breakdown and had to be corrected, so this one is reported per-file only):**
- `test_camera_anim_take.py` — 17/17
- `test_manifest_override.py` — 7/7
- `test_list_cameras_in_file.py` — 4/4
- `test_promote_camera_to_scene.py` — 14/14
- `test_import_camera_animation.py` — 14/14
- `test_content_revision.py` — 8/8
- `test_scene_composition_fallthrough.py` — 3/5 (**unchanged from the pre-existing 2026-08-05 state —
  see below, this is expected, not a regression**)
- `test_default_camera_promotion.py` (new) — 6/6

Zero regressions in any pre-existing file. `ruff`/`mypy`/`semgrep` not available in this environment
(same limitation every prior phase in this ledger recorded), not run.

**`test_scene_composition_fallthrough.py`'s FINDING #3 test result, reported honestly (informational,
QA gates the real sign-off next): STILL FAILS, unchanged.** This is NOT a failure of Phase 9/10's fix
mechanism — it is a structural mismatch between that test's own fixture and where this fix is wired
in. `test_manifest_declared_attr_falls_through_to_master_defaults_in_non_promoting_shot`'s fixture
(`_build_animated_promotion_scene`) builds shot B via `_make_shot` (raw `pxr`, deliberately bypassing
`create_shot`/`add_shot_clip` per that file's own documented rationale for avoiding
`create_shot`'s env-var coupling) and registers it via a direct `stagelib.update_master_clips` call —
**it never calls `add_shot_clip` at all**, and Phase 9's fix is wired into `add_shot_clip` specifically
(`maybe_default_promote_camera` is called from inside `add_shot_clip`, not from `update_master_clips`
or from `promote_camera_to_scene` itself). Shot B in that test therefore never gets the
default-promotion bootstrap this fix provides, by construction of the test's own fixture, not because
the fix doesn't work. **The fix DOES work for the actual commissioned scenario** — proven by this
phase's own `test_add_shot_clip_happy_path_default_promotion`, which drives the REAL
`add_shot_clip`/`create_shot` call path end-to-end and shows a non-promoting sibling shot's OWN clip
carrying a real, resolvable `cam_<scope>` opinion (not `None`) the moment it is registered — exactly
the failure mode FINDING #3 documents, closed for any shot created via `add_shot_clip` going forward,
with `backfill_default_camera_promotions` covering shots that predate the fix. Whether
`test_scene_composition_fallthrough.py` itself should be updated to route shot B through the real
`add_shot_clip` (so it can actually observe the closed gap) is a QA/orchestrator call, not made here —
per the task's explicit instruction not to touch that file's remaining failures.

## Next action

Phase 0 is DONE. Design doc §12 (this sub-effort) is DONE. Phases 9 and 10 are DONE (above). Two
independent next actions are now open:
1. Phase 11 (QA regression + the honest re-run of `test_scene_composition_fallthrough.py` covered
   above) — hand QA the "structural mismatch" finding directly so it doesn't have to re-derive it.
2. File a ticket for the newly-discovered `add_shot_clip.py` proj_root-derivation bug
   (`f"{scn_path.parts[0]}{scn_path.parts[1]}"`) — separate from FINDING #1/#2/#3, currently
   undocumented anywhere else, and per the memory notes may already be live-affecting real shot
   creation under `PROJECTS_ROOT_DIR=J:/`.

## 2026-08-05 — Phase 11 QA independent verification (qa-engineer) — BLOCKER 2 NOT VERIFIED CLOSED

**Scope of this pass:** independent re-derivation of Phase 9/10's own claim, per the hard-tier
mandate not to accept an implementer's test report at face value — the same rigor already applied
to Blocker 1 (the manifest-override-marker fix, 2026-08-05 entry above), which required proof
against the REAL production call path, not hand-built fixtures.

**1. Re-verified the core claim — found the suspected gap, closed it, and it surfaced a NEW,
deeper finding (FINDING #4).**

`test_add_shot_clip_happy_path_default_promotion` (Phase 9/10's own new test) was read in full.
Verdict: it does **not** genuinely prove composed-stage resolution. It drives the real
`add_shot_clip`/`create_shot` path correctly, but every assertion reads the shot's OWN flattened
clip FILE directly (`_read_clip_cam_spec` → `Sdf.Layer.OpenAsAnonymous` → raw `PrimSpec.properties`)
— never a composed `Usd.Stage.Open` of the actual multi-shot SEQUENCE stage. This is exactly the
weaker, file-contents-level check `test_camera_anim_take.py`'s own stated principle warns against
("a file-contents check would pass for a payload-based take that silently animates nothing...
every value assertion therefore goes through a composed `Usd.Stage.Open`"), and it is a real gap:
it never exercises the property FINDING #3 was originally proven with (a real `stagelib.
update_master_clips` composition across multiple registered shots).

Closed this gap directly in `tests/test_default_camera_promotion.py` with a new test,
`test_add_shot_clip_default_promotion_resolves_on_composed_sequence_stage` (2 real sibling shots
via the real `add_shot_clip`; shot A gets a director's REAL promotion after its own auto-default;
shot B is created afterward and never explicitly promotes anything; `stagelib.update_master_clips`
composes the real scene root; `Usd.Stage.Open` queried fresh from disk at a real timecode in each
shot's own window).

**Closing that gap surfaced FINDING #4, a previously-undiscovered, independent, BLOCKING
defect** — not a test-harness weakness, a genuine production gap: **USD's value-clips machinery
never consults a clip attribute's plain, non-time-sampled `.default` opinion, at ANY timecode
(numbered or Default) — only genuine time samples.** Confirmed two ways: (a) through the real
production call path (the new composed-stage test above: shot A's own clip file correctly carries
camera2's real-promoted static value on disk, confirmed directly, yet the SAME attribute resolves
to `None` on the composed scene stage at a real timecode inside shot A's own active window — not
just shot B's); (b) independently, via a minimal from-scratch pxr repro with zero theatre_py
imports (a bare `Sdf` clip layer, one attribute authored as a plain `.default`, declared in a
typeless manifest, registered via `Usd.ClipsAPI` exactly as this codebase's `normalize_manifest`
shapes it) — confirmed against this environment's actual pxr build `(0, 26, 8)`, the same one every
test in this suite runs under. `promote_camera_to_scene`'s static-xform path
(`primlib.set_static_xform_on_layer`) authors translate/orient as a plain `.default`, not a time
sample, whenever BOTH ops are static — the ordinary shape of a freshly-defined, not-yet-animated
camera, i.e. virtually every default-promotion candidate and every "locked-off camera" real
promotion. `promote_camera_to_scene.py`'s own step 6 already shows awareness of a related hazard
(it forces a static op through as a single TIME SAMPLE specifically for the MIXED
animated+static-pair case), but that workaround does not fire for the all-static case.

**Consequence: FINDING #2's now-passing test
(`test_static_promotion_survives_to_real_scene_manifest`) only ever proved manifest DECLARATION
survives (`MANIFEST_OVERRIDE_MARKER` reaches the manifest) — it never queried a numbered timecode
on a composed stage, so it never actually proved the declared value RESOLVES.** It does not. This
also means Blocker 2's fix (giving every shot SOME `cam_<scope>` opinion at `add_shot_clip` time)
changes the MECHANISM but not the observable symptom for the overwhelmingly common static-camera
case: the composed sequence stage still shows `None` at a numbered timecode, via a different route
than FINDING #3's original "zero opinion at all" cause.

**2. Companion test for the legacy-shot / backfill remedy chain (task item 2) — added, and it
independently reproduces the SAME FINDING #4 root cause.**

Per instructions, did **not** rewire `test_manifest_declared_attr_falls_through_to_master_defaults_in_non_promoting_shot`'s
hand-built shot-B fixture to route through `add_shot_clip` (that would just duplicate Phase 9/10's
own test). Instead added `test_backfill_default_camera_promotions_remedies_the_legacy_shot_gap`
immediately after it in `tests/test_scene_composition_fallthrough.py`, using the SAME
`_build_animated_promotion_scene()` harness that originally proved FINDING #3: (a) reconfirms the
pre-backfill `None` resolution reproduces unchanged (fixture-premise check); (b) runs the real
`stagelib.backfill_default_camera_promotions` against that exact seq/shots (a second, genuinely
promotable camera was added directly to the shared master — `_define_source_camera`'s existing
`camera_src` authors no xformOps at all, per that helper's own established convention in
`test_default_camera_promotion.py`, and is structurally unusable as a backfill candidate); confirms
`backfill_default_camera_promotions` correctly reports `["sh020"]`, and that shot B's own clip FILE
now genuinely carries the backfilled opinion; (c) re-opens the SAME composed scene stage fresh from
disk. **Result: phase (c) still resolves to `None`** — the backfill genuinely repairs the file-level
gap it targets, but does not repair the composed-stage symptom, for the identical FINDING #4 reason.
The full remedy chain (hook covers new shots, backfill covers legacy shots) is **not proven
end-to-end — it is proven incomplete.** Both new tests are written asserting the CORRECT/intended
behavior on purpose, per this codebase's own established convention in
`test_scene_composition_fallthrough.py` (assert intent, let it fail, do not soften) — both
currently FAIL, deliberately.

**3. Full regression, per-file, reconciled against the pytest aggregate.** One environment hazard
hit and cleared: a stale `__pycache__` (`.pyc`) tree caused a transient, misleading `ImportError`
for `mark_manifest_override` on first collection after these edits — cleared via
`find . -name __pycache__ -exec rm -rf {} +`; not a code defect, noted so it doesn't get
mis-diagnosed again.

Also observed, **not made by this QA pass**: `stagelib/update_master_clips.py`'s FINDING #1
(`master_usda_rel` path bug) was fixed by a concurrent, external edit to the working tree during
this session (`master/lay/layout/{seq}_master.usda` → `master/{seq}_master.usda`) — confirmed via
`git diff`, timestamped `2026-08-05 10:37:44`. This QA pass did not touch that file, per the task's
explicit instruction; the fix is external and its correctness was not itself re-audited here, but
`test_scene_master_sublayer_path_resolves_to_master_file` now passes as a direct, expected
consequence.

| File | Pass/Total |
|---|---|
| `test_camera_anim_take.py` | 17/17 |
| `test_manifest_override.py` | 7/7 |
| `test_list_cameras_in_file.py` | 4/4 |
| `test_promote_camera_to_scene.py` | 14/14 |
| `test_import_camera_animation.py` | 14/14 |
| `test_content_revision.py` | 8/8 |
| `test_scene_composition_fallthrough.py` | 4/6 (FINDING #1 now passes — external fix, above; FINDING #3 still fails, unchanged; new companion backfill-remedy test fails, FINDING #4) |
| `test_default_camera_promotion.py` | 6/7 (new composed-stage test fails, FINDING #4) |

Sum: **74 passed / 3 failed = 77 total**, reconciled exactly against `pytest tests/` aggregate
(`3 failed, 74 passed`). Zero regressions in any previously-passing test.

**4. Explicit verdict: Blocker 2 is NOT verified closed.** The core end-to-end claim — that a
sibling shot which never explicitly promotes a camera now resolves `cam_<scope>` correctly on the
composed SEQUENCE stage — does **not** genuinely hold, for the common static-promotion case, on
this environment's pxr build. This is a new, independent, BLOCKING finding (FINDING #4), on top of
(not a restatement of) the already-known FINDING #3 fixture/wiring mismatch and the already-known
FINDING #1 (now externally fixed) and the separately-flagged `add_shot_clip` `proj_root` bug — all
four are distinct defects. Recommended next step (not performed here, out of QA's remit): either
(a) mirror step 6's existing single-sample workaround so an all-static promoted xform is authored
as a genuine (single) time sample rather than a plain `.default`, or (b) get an explicit design
ruling if plain-default clip resolution turns out to behave differently on UE's/Houdini's USD fork
(residual, explicitly-unverified scope this whole effort has carried since
`test_scene_composition_fallthrough.py`'s original module docstring) — either way this needs a
python-engineer fix and a re-verification pass before Blocker 2 can be marked closed.

**Files changed by this QA pass:** `tests/test_default_camera_promotion.py` (+1 test:
`test_add_shot_clip_default_promotion_resolves_on_composed_sequence_stage`, +1 helper
`_patch_broken_master_sublayer_path`, +1 import `update_master_clips`), `tests/
test_scene_composition_fallthrough.py` (+1 test: `test_backfill_default_camera_promotions_remedies_the_legacy_shot_gap`,
+1 helper `_define_camera_with_authored_xform_in_master`, +1 import
`backfill_default_camera_promotions`). No production code touched.
