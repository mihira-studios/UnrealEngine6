# Shot Camera Promotion, Manifest Allowlist, and USD Camera Import — Design

Status: DESIGN COMPLETE, pending lead ratification of items marked **RULING NEEDED** (there are
none left open by me — every fork was resolved below with reasoning; anything still genuinely
open is marked **QA-GATED** or **BLOCKED**, not left to guesswork).

Companion ledger: `.crew/RUN-STATE-camera-promotion-import.md`.

Target repo for all `.py` changes below: **`C:\dev\python\theatre_py\python\`** (external repo,
`THEATRE_PY_API`-resolved — see plugin `CLAUDE.md`, "Python Scripts" section). Nothing in this
design touches the Theatre plugin's C++ modules except the light-touch UI note in §8.

---

## 0. Two filename collisions in the brief's own deliverable paths — redirected, not silently obeyed

The brief asked for this doc at `.crew/design/03-camera-promotion-and-import.md` and for
`.crew/RUN-STATE.md` to be "initialized." Both paths already hold live, referenced content
unrelated to this effort:

- **`.crew/design/03-migration-plan.md`** exists and is the **authoritative** plan for the
  (separate, still-active) outliner MVVM migration — `.crew/MIGRATION-STATE.md` line 5 names it
  by that exact filename as the source of truth. Overwriting `03-*` would silently break that
  cross-reference.
- **`.crew/RUN-STATE.md`** exists and holds a completed, still-relevant ledger for the heavy-asset
  drag-drop-stall effort (banked ~72s→~14.5s coalescing fix, parked follow-ups). It is not a stub.

Resolution (applied, not asking): this document lives at
**`.crew/design/13-camera-promotion-and-import.md`** (next free number after `12-*`), and the
ledger lives at **`.crew/RUN-STATE-camera-promotion-import.md`** — matching the repo's own existing
convention of scoped ledgers (`RUN-STATE-pr89-merge.md`, `RUN-STATE-usd-recompose-spike.md`)
instead of the single shared `RUN-STATE.md`. Nothing at `03-*` or the original `RUN-STATE.md` was
touched.

---

## 1. Ruling on the per-shot-clip-resident hypothesis: **RATIFIED**

The user's hypothesis is correct, and it is not close — it is the *only* reading under which
Part A and Part B are mutually consistent. Proof, from the actual code (not the brief's prose):

- `filter_manifest_to_animated(manifest, clip_layers)` is called from exactly two places
  (`add_shot_clip.py:129`, `update_master_clips.py:114`), and in both, `clip_layers` is built by
  resolving `Sdf.Layer.FindOrOpen` on the **per-shot flattened clip files** registered as
  `ClipAssetPaths` (`add_shot_clip.py:121-126`, `update_master_clips.py:108`). It never sees, and
  cannot see, anything authored on a scene-wide direct sublayer.
- A direct-authoring implementation of `cam_scene` (write once, addressed by absolute
  scene-composed frame numbers, sitting in a plain sublayer of `{seq}_scene.usda` or in master)
  registers no clip layer and appears in no manifest. Part B would be **inapplicable** to it, not
  merely unnecessary — the brief's own framing of Part B as "a hard prerequisite for Part A" would
  be false under that reading.
- Conversely, per-shot authoring composes correctly today with zero new C++ or resolver logic:
  `add_shot_clip`/`update_master_clips` already flatten each shot's `lay` layer stack
  (`flatten_stage_for_clip`) into that shot's own `_clip.usda`, and `SetClipTimes` maps the
  scene-composed shifted window `[eff_start, eff_end]` back to **shot-local** `[shot_start,
  shot_end]` inside that file (`add_shot_clip.py:91-118`, `update_master_clips.py:60-73`). Any
  attribute manifest-declared under `/world` therefore resolves, for any consumer of the composed
  scene stage (UE, usdview, farm, other DCCs — all of them, because this is plain USD value-clip
  composition, not UE-only runtime logic), from that shot's own clip file at that shot's own local
  time. This is exactly what "not just the live UE editor" requires, and it falls out of machinery
  that already exists.

**Ratified: promotion is per-shot, authored via `save_animation`'s exact copy-and-author pattern
into that shot's own take/clip-contributing layer stack, never as scene-wide direct authoring.**

---

## 2. Naming clarification: "scene_name" = "seq_name" = `ctx.scope`

The brief's `cam_<scene_name>` and "composed scene-clip stage" map onto this codebase's own
vocabulary as follows, confirmed by reading `update_master_clips.py` / `create_shot.py`:

- `{seq_name}_scene.usda` is literally the file this codebase calls "the scene."
- `create_shot.py:24-25` reads `seq_name = os.environ.get("MVL_SCOPE", "")`, and
  `config.get_context().scope` reads the same `MVL_SCOPE` var (`config.py:39`). **`ctx.scope` and
  `seq_name` are the same string in every code path that touches this pipeline** — there is no
  case where they diverge.
- `add_camera.py:49-50` already builds its camera path as
  `f"/world/{ctx.scope}/cameras/{asset_id}"`.

Consequence: `promote_camera_to_scene` does **not** need a `scene_name` parameter at all — it
calls `get_context()` internally, exactly like `add_camera` does, and builds
`cam_prim_path = f"/world/{ctx.scope}/cameras/cam_{ctx.scope}"`. This removes a parameter and an
entire naming-ambiguity axis rather than threading a redundant string through the call. Flagging
this explicitly because reusing the brief's word ("scene_name") for what the code calls `scope`/
`seq_name` is exactly the kind of label drift this project's own conventions warn about.

---

## 3. Part B — manifest allowlist rework

### 3.1 The mechanism (ratifying the user's recommendation, with one required refinement)

The user's recommendation — OR the existing time-sample test with a `customData` marker read
directly off the **clip layer's** attribute spec inside the same loop — is correct and is what
ships. The refinement: **the marker must survive being re-flattened, and the user's recommendation
didn't address that `update_master_clips` unconditionally re-flattens every shot's clip on every
full-sequence regen** (`update_master_clips.py:51-52`, comment: "Flatten (always - cheap,
guarantees freshness)"). A marker stamped only on the take layer is invisible to
`filter_manifest_to_animated`, which reads `clip_layers` (the **flattened** files) — and a marker
stamped only on a flattened file is wiped the next time any shot in the sequence changes and
triggers a full regen, since `flatten_stage_for_clip` rebuilds that file from scratch via a fresh
`stage.Flatten()` every time.

Whether `Usd.Stage.Flatten()` itself propagates attribute-level `customData` through composition is
something this design does **not** assume either way — guessing wrong here is exactly the
silently-broken-until-someone-checks-usdview failure mode. Instead of depending on that behavior,
`flatten_stage_for_clip` explicitly **re-derives and re-stamps** the marker from the composed
source stage immediately after every flatten, using `Usd.Attribute.HasCustomDataKey` /
`SetCustomDataByKey` — both of which are well-defined, ordinary composed-value queries regardless
of what `Flatten()` internally does with metadata. This makes correctness independent of that
unverified behavior instead of resting on it.

### 3.2 `stagelib/_manifest_utils.py` — exact diff

```python
# New: module-level constant, exported for callers that need to stamp it.
MANIFEST_OVERRIDE_MARKER = "theatre_manifestOverride"


def mark_manifest_override(layer_path: str, attr_path) -> None:
    """
    Stamp `theatre_manifestOverride = True` as customData on the attribute
    spec at attr_path (Sdf.Path or path string, e.g.
    "/world/sq01/cameras/cam_sq01.focalLength") in layer_path.

    Layer-direct (Sdf), no save — mirrors set_custom_string_attr's contract.
    Marks an attribute authored as a plain (non-time-sampled) default as a
    genuine per-shot override that filter_manifest_to_animated must keep,
    even though it carries zero time samples. Callers: primlib's
    set_camera_intrinsics_on_layer / set_static_xform_on_layer (auto-stamp
    every attribute they author — see 13-camera-promotion-and-import.md §5).
    """
    layer = Sdf.Layer.FindOrOpen(layer_path)
    if not layer:
        raise RuntimeError(f"mark_manifest_override: cannot open {layer_path}")
    attr = layer.GetAttributeAtPath(attr_path)
    if attr is None:
        raise RuntimeError(f"mark_manifest_override: no attribute at {attr_path}")
    attr.customData = {**attr.customData, MANIFEST_OVERRIDE_MARKER: True}


def filter_manifest_to_animated(manifest, clip_layers) -> None:
    """
    ... (existing docstring, plus:)

    An attribute survives if EITHER it carries time samples in any clip layer
    (the existing test — still what strips joints/scales, unchanged), OR its
    attribute spec in any clip layer carries
    customData[MANIFEST_OVERRIDE_MARKER] == True (a genuine per-shot static
    override, e.g. a locked-off promoted camera's static intrinsics, or a
    static prop placement delta). The marker is read off clip_layers — the
    SAME layers the time-sample test already iterates — never off the
    generated manifest spec, so this does not depend on whether
    GenerateClipManifestFromLayers preserves customData when copying specs
    (untested, and irrelevant either way).

    Skel-authoring code (bind_skel_topology_to_master, load_skel_anim_to_layer)
    never stamps this marker, so joints/scales keep stripping with zero
    changes to those modules.
    """
    def _survives(attr_path) -> bool:
        for lyr in clip_layers:
            if not lyr:
                continue
            if lyr.GetNumTimeSamplesForPath(attr_path) > 0:
                return True
            attr_spec = lyr.GetAttributeAtPath(attr_path)
            if attr_spec is not None and attr_spec.customData.get(MANIFEST_OVERRIDE_MARKER):
                return True
        return False

    doomed = []

    def _visit(prim_spec):
        for attr in prim_spec.attributes:
            if not _survives(attr.path):
                doomed.append((prim_spec, attr.name))
        for child in prim_spec.nameChildren:
            _visit(child)

    root = manifest.GetPrimAtPath("/world")
    if root is not None:
        _visit(root)

    for prim_spec, name in doomed:
        prim_spec.RemoveProperty(prim_spec.properties[name])
```

`normalize_manifest` is untouched. `add_shot_clip.py` / `update_master_clips.py` need **no
changes** — both already call `filter_manifest_to_animated(manifest, clip_layers)` with the same
arguments; the new OR-branch is internal to the function.

**Name correction (Phase 1 implementation):** the marker constant above was originally specified
as `"theatre:manifestOverride"` (colon form). That was found to be invalid during implementation —
`Sdf` customData dict keys are run through `TfIsValidIdentifier`, which rejects `:`, unlike
namespaced property names — reproduced as `attr.customData = {...}` raising
`Tf.ErrorException: "theatre:manifestOverride" is not a valid identifier"`. Corrected to
`theatre_manifestOverride` (underscore) throughout this design and the implementation.

### 3.3 `stagelib/flatten_stage_for_clip.py` — exact diff

```python
from ._manifest_utils import MANIFEST_OVERRIDE_MARKER

def flatten_stage_for_clip(stage_path: str) -> str:
    ...
    stage = Usd.Stage.Open(stage_path)
    if not stage:
        raise RuntimeError(f"Could not open stage at {stage_path}")

    flat = stage.Flatten()
    flat.pseudoRoot.SetInfo(UsdGeom.Tokens.upAxis, UsdGeom.Tokens.y)
    flat.pseudoRoot.SetInfo("metersPerUnit", 1.0)

    _propagate_manifest_override_markers(stage, flat)

    flat.Export(str(flat_path))
    return flat_path.as_posix()


def _propagate_manifest_override_markers(source_stage, flat_layer) -> None:
    """
    Re-stamp theatre_manifestOverride onto the flattened output, derived
    directly from the composed SOURCE stage rather than relying on
    Stage.Flatten() to carry attribute customData through (unverified either
    way — see 13-camera-promotion-and-import.md §3.1). No-op for any stage
    where nothing sets the marker (all skel/master content, all pre-existing
    callers of this function) — this is purely additive.
    """
    for prim in source_stage.Traverse():
        for attr in prim.GetAttributes():
            if not attr.HasCustomDataKey(MANIFEST_OVERRIDE_MARKER):
                continue
            flat_attr = flat_layer.GetAttributeAtPath(attr.GetPath())
            if flat_attr is not None:
                flat_attr.SetCustomDataByKey(MANIFEST_OVERRIDE_MARKER, True)
```

`flat_layer` here is the `Sdf.Layer` `stage.Flatten()` returns (it returns an `Sdf.Layer`, not a
`Usd.Stage` — confirmed against the existing code's own use of `flat.pseudoRoot.SetInfo`, which is
an `Sdf.Layer`/`Sdf.PrimSpec` API, not `Usd.Stage`). `GetAttributeAtPath` on an `Sdf.Layer` returns
an `Sdf.AttributeSpec` or `None`; `SetCustomDataByKey` is the `Sdf.Spec` API, which is what we want
since we're writing into the about-to-be-exported flat layer, not a live stage.

**This is a change to shared machinery used by every clip-flattening call site (skel included).**
It is additive/no-op for all existing callers by construction (nothing today stamps the marker),
but it is still touching a function `bind_skel_topology_to_master`'s sibling flows depend on for
correctness — call this out explicitly to `code-reviewer` and `qa-engineer` as the one Part-B
change with blast radius beyond cameras, and regression-test the skel path (joints/scales still
strip) alongside the new marker behavior.

### 3.4 Why not dodge Part B with a fake single time-sample instead

Tempting shortcut considered and rejected: since `GetNumTimeSamplesForPath > 0` already passes
under the *unmodified* filter, authoring every "locked" attribute as one time sample (instead of a
plain default) would make Part B unnecessary for those cases. Rejected because (a) the brief
explicitly specifies Part B as a required prerequisite and names this exact scenario as its
motivating case — routing around it satisfies the letter of "make tests pass" while ignoring the
explicit ask; (b) it produces an inconsistent authoring style (some static camera data as
disguised one-sample "animation," some as real defaults) that reads as a bug to anyone opening the
file in usdview or Houdini; (c) `add_camera`/`set_camera_intrinsics` already establish plain
defaults as the idiomatic representation for non-promoted cameras — matching that for promoted
ones keeps the USD authoring style uniform. Static data is authored as genuine defaults; Part B is
implemented as designed.

> **REVERSED — see §13 (ADR-2-REVERSED).** Every reason given above is about authoring-style
> consistency and the letter of the Part B ask. None of them checked USD's actual value-clip
> *resolution* behavior for a plain `.default` on a clip-templated attribute. QA proved (two
> independent ways, including a from-scratch minimal `pxr` repro with zero `theatre_py` code) that
> a clip-templated attribute's plain `.default` **never resolves, at any timecode** — only genuine
> time samples do. The "disguised single time sample" this section rejected is the one that
> actually works. §13 formally reverses this decision with the exact fix.

---

## 4. Part A — `promote_camera_to_scene`

### 4.1 Master's static `cam_scene` bootstrap

**Lazy, idempotent, inside `promote_camera_to_scene` — no separate setup command.** Reasoning:
every comparable idempotent-create in this pipeline (`create_clip_layer`, `create_or_open_layer`,
`define_prim` itself) is check-and-create-inline, not a prerequisite step callers must remember to
run first. A separate one-time command adds an ordering dependency for zero benefit — there is no
scenario where you'd want `cam_sq01` to exist in master *without* ever calling
`promote_camera_to_scene`. Discoverability concern (bootstrap logic buried inside a promote call)
is mitigated with a clear log line and docstring; this is a two-way door, trivially split into a
separate command later if that turns out wrong.

`define_prim` (`primlib/define_prim.py`) is already idempotent — re-running upgrades the
specifier/typeName and leaves existing children alone. Bootstrap check-and-create:

```python
def _ensure_scene_camera_defined(master_path: str, cam_prim_path: str) -> bool:
    """Returns True if this call created the prim (so the caller knows to also
    stamp baseline defaults), False if it already existed as a typed Def."""
    layer = Sdf.Layer.FindOrOpen(master_path)
    existing = layer.GetPrimAtPath(cam_prim_path) if layer else None
    already_defined = (
        existing is not None
        and existing.specifier == Sdf.SpecifierDef
        and existing.typeName == "Camera"
    )
    define_prim(master_path, cam_prim_path, "Camera")   # idempotent either way
    if not already_defined:
        # baseline defaults — add_camera's own constants, identity xform.
        # Authored Sdf-direct into master_path specifically (NOT via
        # set_camera_intrinsics(stage_path, ...), which authors onto whatever
        # the CALLER's current stage edit target happens to be — wrong target
        # for a sequence-wide static fallback that must live in master
        # regardless of which shot's context is currently open).
        ...
    return not already_defined
```

Baseline defaults: `add_camera.py`'s own constants — `focal_mm=35.0`,
`horizontal_aperture_mm=36.0`, `vertical_aperture_mm=24.0`, `projection=perspective`, identity
translate/orient. Authored via the two new Sdf-direct primitives in §5 (`
set_camera_intrinsics_on_layer` / `set_static_xform_on_layer`), targeting `master_path` directly —
**not** marked with `mark_manifest_override` (this is master content, never clip-registered, the
marker is meaningless here).

### 4.2 Idempotent re-promotion: fresh take + eviction, not in-place mutation

**Ratified: fresh take + reactivate, old take file left on disk but superseded** — matching every
other take-versioning flow (`next_take_version`, `activate_take`). The brief's "delete existing
time samples ... then write fresh" describes the required *observable* outcome (composed playback
shows only the new promotion's data, nothing bleeds through from a stale prior promotion), not a
literal in-place `Sdf` rewrite mandate.

**But this needed one real fix, found by reading the actual composition code, not by trusting the
brief's phrasing.** `add_sublayer` (`stagelib/add_sublayer.py:24`) only checks "is this exact entry
already present" — it never removes a *different* prior entry for the same prim family, and
`activate_take` (`animlib/activate_take.py`) is a thin wrapper over it. `get_active_take`'s own
docstring confirms this is already a live behavior elsewhere in the codebase: *"When several of a
prim's takes are sublayered at once, returns the STRONGEST"* — i.e. old vcam/controller takes
already accumulate as sublayers today, and only happen not to cause visible residue because
`save_animation` always authors the *same* fixed attribute set (translate+orient
[+focusDistance]) every time, so a new take's opinions always fully shadow an old one's.

Camera promotion breaks that assumption: promotion N might animate `focusDistance` (source take
had it time-varying) while re-promotion N+1 (director picks a *different* source take, now
lens-locked) does not author `focusDistance` at all. Under plain `activate_take` semantics, take
N's stale `focusDistance` samples would remain sublayered (weaker, but still present and still
stronger than `edits.usda`) and leak through — genuine residue, exactly what "idempotent, no
residue" rules out.

Fix, scoped to promotion only (not touching `save_animation`/`activate_take`/vcam/controller —
those are out of scope and their current behavior is a pre-existing, unrelated gap, not something
this effort is asked to fix): a private helper, `animlib/_take_family_utils.py` (underscore-prefixed,
non-dispatchable, same convention as `_manifest_utils.py` / `_validate_camera_anim_source.py`):

```python
def _evict_and_activate_take(layout_layer_path: str, prim_path: str,
                             prefix: str, take_file_path: str) -> list[str]:
    """
    Remove every currently-sublayered take belonging to {prim_path}/{prefix}/
    (any version) from layout_layer_path's subLayerPaths, then activate
    take_file_path in a single edit + save + re-flatten.

    Scoped strictly to the (prim_path, prefix) family — a camera's other take
    families (vcam/controller, if any ever exist on the same prim) are left
    untouched. Returns the relative paths evicted, for logging/testing.
    """
```

`promote_camera_to_scene` calls this instead of bare `activate_take` for the `cam_<scope>` prim
only. Documented invariant: **`cam_<scope>` is a promotion-owned prim** — it must never be
targeted by `save_animation`/vcam/controller recording directly; only `promote_camera_to_scene`
authors onto it. Not enforced in code this pass (no ask for it); flagged as a two-way-door
hardening candidate for later (a guard rejecting non-`promoted`-prefix activation on a `cam_*`
path).

### 4.3 Behavior for shots that never had a camera promoted — QA-GATED, not asserted

Once any shot registers `cam_<scope>` attributes in its clip file, `GenerateClipManifestFromLayers`
declares them in the shared manifest (union across all registered clip layers — confirmed from
`update_master_clips.py:108-109` / `add_shot_clip.py:122-128`, both call
`GenerateClipManifestFromLayers` over the *union* of all shots' clip layers). For a shot whose own
clip file has no `cam_<scope>` attribute specs at all, this design does **not** assert what USD's
active-clip resolution does when a manifest-declared attribute has no opinion in the active clip —
whether it falls through to master's static `def Camera` opinion, or does something else. This
codebase already documents at least one point of divergence between Pixar USD and the UE/Houdini
USD forks on value-clip/manifest specifics (`normalize_manifest`'s own docstring), so "the Pixar
docs say X" is not sufficient evidence here even if I were confident of X.

**Required qa-engineer test (usdview-independent, per the user's own instruction not to assume):**
build a 2-shot sequence where only shot A promotes a camera; open the composed `{seq}_scene.usda`
in (1) usdview, (2) UE's USD stage actor, and ideally (3) Houdini/Solaris if available; scrub into
shot B's window; assert `cam_<scope>`'s resolved transform/intrinsics equal master's static
bootstrap defaults in all three, not garbage/empty/held-at-shot-A's-last-value. This gates Phase 3
sign-off (see ledger) — do not ship promotion as "done" without this result recorded.

### 4.4 Manifest allowlist — resolved in §3, applied here

Every static attribute `promote_camera_to_scene` authors goes through
`set_camera_intrinsics_on_layer` / `set_static_xform_on_layer` (§5), which auto-stamp
`mark_manifest_override`. No separate call needed from the promotion logic itself.

### 4.5 Provenance attributes

Via `primlib.set_custom_string_attr`, exactly mirroring the `SKEL_ROOT_SUFFIX_KEY` pattern —
authored onto the **new promoted take file** (not master), so provenance is naturally superseded
on re-promotion, consistent with §4.2's answer:

```python
PROMOTED_FROM_KEY = "theatre:promotedFrom"   # animlib/promote_camera_to_scene.py
PROMOTED_TAKE_KEY = "theatre:promotedTake"
```

- `theatre:promotedFrom` = absolute prim path of the source camera on the shot's composed stage at
  promotion time, e.g. `"/world/sq01/cameras/camera3"` (matches this codebase's convention of
  absolute-path identifiers everywhere else — `find_skel_root_in_asset`, `get_prim_transform`, etc).
- `theatre:promotedTake` = `"{prefix}/{take_name}"` of whichever take was active on the source
  camera at promotion time, e.g. `"vcam/vcam_v004"` — resolved via `get_active_take
  (layout_layer_path, source_prim_path)` and parsed out of the returned path's
  `takes/{prim_name}/{prefix}/{prefix}_vNNN/` segment. Unambiguous, matches the on-disk directory
  structure, and distinguishes take *families* (a camera could have vcam and controller takes).

**Correction (post-ratification review, caught against `set_custom_string_attr`'s own docstring,
not checked when this section was first written): these ARE marked with `mark_manifest_override`.**
The original reasoning here — "provenance for humans/tools inspecting the take file ... not part of
the playing camera's runtime attribute contract" — is wrong on this codebase's own terms.
`set_custom_string_attr.py`'s docstring is explicit that it authors a real attribute specifically
*because* "this value WILL ride into flatten_stage_for_clip output," not customData. Given §1's
ratified per-shot-clip-resident design, that flattened output is the shot's clip file, which is
exactly what `GenerateClipManifestFromLayers` scans. A static, unmarked attribute is precisely what
`filter_manifest_to_animated` (§3.2) strips. Net effect if left unmarked: the provenance attrs exist
in the take file and the flattened clip file, but never in the manifest, so composed-scene
resolution (usdview/UE/farm scrubbing the shot) never sees them — the one consumption path the
brief's acceptance criterion ("provenance attrs ... present and correct" as part of the *bake onto
cam_scene* bullet) actually cares about. Deferring this was wrong: it's a one-line fix now
(`mark_manifest_override`, the exact function built for this in §3.2) versus a QA bounce discovering
"provenance missing" against a stated acceptance criterion later.

Fix — two additional calls right after the `set_custom_string_attr` calls, same function §5's
primitives already use:

```python
set_custom_string_attr(take_path, cam_prim_path, PROMOTED_FROM_KEY, source_prim_path)
mark_manifest_override(take_path, f"{cam_prim_path}.{PROMOTED_FROM_KEY}")
set_custom_string_attr(take_path, cam_prim_path, PROMOTED_TAKE_KEY, f"{prefix}/{take_name}")
mark_manifest_override(take_path, f"{cam_prim_path}.{PROMOTED_TAKE_KEY}")
```

Attribute-path format matches §3.2's own docstring example (`"prim_path.attr_name"` string, not an
`Sdf.Path` object) — consistent with every other `mark_manifest_override` call site in this design.

**Scope note: do not change `set_custom_string_attr` itself.** It is shared with the unrelated
`theatre:skelRootSuffix` use case on asset slot prims (`animlib/load_skel_anim_to_layer.py`), which
has no manifest-survival concern (asset slot prims are never clip-registered). Marking every caller
unconditionally inside `set_custom_string_attr` would be scope creep onto that call site. The two
calls above are made explicitly from `promote_camera_to_scene`, not folded into the shared atomic.

**`_survives()` is attribute-type-agnostic — confirmed, no change needed.** §3.2's `_survives`
checks `GetNumTimeSamplesForPath` and `customData.get(MANIFEST_OVERRIDE_MARKER)` only — both are
generic `Sdf` operations with no type dispatch. A `String`-typed attribute (these two) marks and
survives identically to `Float`/`Double3`/`Quatf`. Stated here explicitly so a future reader doesn't
have to re-derive it.

**Ordering — this is now load-bearing, not just tidy: provenance stamping (`set_custom_string_attr`
+ its two `mark_manifest_override` calls) MUST run before the trailing `flatten_stage_for_clip`
call §4.9 requires, never after.** `_propagate_manifest_override_markers` fires once per flatten
call and reads whatever customData is on the composed source stage *at that moment*. §4.9's own
text justifies the trailing flatten by referencing only the static-attribute writes — if an
implementer places that flatten immediately after the static writes and stamps provenance
afterward (a natural misreading of §4.8's listed step order, "static subset → stamp provenance →
done," against §4.9's phrasing), the provenance markers would never reach the clip file and this
same bug resurfaces despite the marker calls existing in code. See the corrected §4.8/§4.9 text
below — the trailing flatten is now stated as strictly the last step, after provenance.

### 4.6 Exact attribute set — confirmed complete

xform: `xformOp:translate` (Double3), `xformOp:orient` (Quatf), `xformOpOrder`. Intrinsics:
`projection` (token), `focalLength`, `horizontalAperture`, `verticalAperture` (float, mm-derived),
`fStop` (float, dimensionless), `focusDistance` (float, cm-derived), `clippingRange` (Vec2f pair).
Nothing else exists on a `UsdGeom.Camera` in this codebase's authoring surface
(`add_camera.py` + `set_camera_intrinsics.py` read in full — this is the complete set both author).
`clippingRange` is authored/classified as **one atomic unit** (near+far together), matching
`set_camera_intrinsics`'s own existing "preserve the other from existing" pairing logic — never
independently time-varied/locked per-component.

### 4.7 Per-attribute animated-vs-static classification — the actual algorithm

Considered and rejected: resampling the source at a fixed frame stride across
`[shot_start, shot_end]` and comparing values within a float epsilon to decide "static." Rejected
because (a) it invents an unpinned magic-number threshold with a real, asymmetric failure mode —
too loose silently flattens genuine subtle animation into a locked camera (a director would notice
"my camera doesn't move" with no error anywhere); too tight authors bloated near-duplicate samples
for actually-static data (harmless, just noisy) — the risk is not symmetric, so any single chosen
epsilon is a guess with a silent-wrong-output failure mode on one side; (b) it resamples instead of
copying exact authored keys, which can alias/misrepresent a curve `set_time_sampled_attr`'s
`"linear"`/`"held"` interpolation wouldn't reproduce faithfully anyway.

**Actual rule: read the resolved (composed) `Usd.Attribute` on the source prim and use
`GetTimeSamples()` directly** — this is a structural test, not a numeric one:

```python
source_prim = shot_stage.GetPrimAtPath(source_prim_path)
for attr_name in (xform + intrinsics attrs):
    attr = source_prim.GetAttribute(attr_name)
    if not attr or not attr.HasAuthoredValue():
        continue  # never manufacture — skip entirely
    times = attr.GetTimeSamples()
    if len(times) >= 2:
        # ANIMATED — copy every authored time verbatim, no resampling.
        samples_usd = {t: attr.Get(t) for t in times}
    else:
        # STATIC — 0 or 1 sample. Read the single resolved value (works for
        # both cases: Get() on a 1-sample or plain-default attr both resolve
        # correctly for any timecode).
        static_value_usd = attr.Get(Usd.TimeCode.Default())
```

`Usd.Attribute.GetTimeSamples()` resolves through the **composed** stage — if the currently-active
take on `source_prim_path` authors the attribute, its samples win outright (USD does not blend a
stronger layer's partial samples with a weaker layer's for the same attribute — whichever layer
holds *any* opinion governs the whole attribute). If the active take doesn't author it and it falls
through to a weaker layer (e.g. `add_camera`'s original default), that's picked up transparently
too. No separate "which layer is this coming from" bookkeeping needed.

- **Animated path** for `translate`/`orient`/`focusDistance`: convert `times`→UE via
  `usd_loc_to_ue` / `usd_cam_rot_to_ue` / `usd_length_to_ue_cm` against the shot's own stage, build
  `t_anim_data`/`r_anim_data`/`f_anim_data` dicts, and **delegate straight to `save_animation`**
  (full reuse — see §4.8). Animated non-xform, non-focus intrinsics (rare, but structurally
  possible — e.g. an animated `focalLength` zoom) are authored via `set_time_sampled_attr` directly
  onto the same take file `save_animation` returns, converted via `ue_mm_to_usd_length` /
  `ue_cm_to_usd_length` as appropriate.
- **Static path**: authored via `set_camera_intrinsics_on_layer` (intrinsics) or
  `set_static_xform_on_layer` (translate/orient) onto the same take file — both auto-stamp
  `mark_manifest_override`.

Sanity check (soft — a warning, not a hard failure): if any animated sample's time falls outside
`[shot_start, shot_end]`, log a warning. Not a hard reject — a slightly-overhanging source take is
legitimate and harmless (see §6.7's identical reasoning for import).

### 4.8 Full signature

```python
# animlib/promote_camera_to_scene.py

PROMOTED_FROM_KEY = "theatre:promotedFrom"
PROMOTED_TAKE_KEY = "theatre:promotedTake"


def promote_camera_to_scene(stage_path: str, layout_layer_path: str,
                            source_prim_path: str,
                            shot_start: float, shot_end: float,
                            master_path: str | None = None,
                            prefix: str = "promoted") -> str:
    """
    Bake the resolved transform + intrinsics of source_prim_path (an existing
    Theatre camera on THIS shot's stage, whatever take is currently active on
    it) onto the shot's fixed-path scene camera cam_<scope>
    (/world/{ctx.scope}/cameras/cam_{ctx.scope}), as a new versioned take on
    layout_layer_path — save_animation's exact copy-and-author pattern for
    animated attributes, a parallel Sdf-direct static path (marked for
    manifest survival) for locked ones.

    Idempotent: evicts every previously-active 'promoted'-family take for
    cam_<scope> on this layout before activating the new one (see §4.2) — a
    re-promotion leaves no residual opinions from a prior promotion, even if
    the new source authors a different attribute subset than the old one.

    Bootstraps cam_<scope> as a def'd Camera in master (baseline
    add_camera-style defaults) on first call for this sequence; a no-op
    thereafter.

    Args:
        stage_path:        Shot root stage .usda — used to read
                           source_prim_path's live composed values and for
                           axis/unit-aware conversion (matches save_animation's
                           stage_path contract).
        layout_layer_path: Shot's layout (`lay`) layer .usda.
        source_prim_path:  Absolute path of the director-approved camera on
                           THIS shot's stage, e.g.
                           "/world/sq01/cameras/camera3". Whatever take is
                           currently active on it (per get_active_take) is
                           what gets baked — this atomic does not itself
                           choose or activate a source take.
        shot_start, shot_end: Shot's LOCAL frame range (matches create_shot's
                           stamped timecodes) — used only for the
                           out-of-range sanity warning in §4.7.
        master_path:       Optional explicit master layer path for the
                           cam_<scope> bootstrap. Derived from
                           layout_layer_path when omitted, using the same
                           ancestor-walk load_skel_anim_to_layer._derive_master_path
                           already implements.
        prefix:            Take-family prefix. Default "promoted".

    Returns:
        Absolute path to the created take .usda.

    Raises:
        RuntimeError: source_prim_path is absent or not a UsdGeom.Camera on
                     stage_path, or master_path cannot be resolved/opened.
    """
```

Internally: bootstrap (§4.1) → classify + collect per-attribute UE-space data (§4.7) → call
`save_animation(stage_path, layout_layer_path, cam_prim_path, t_anim_data, r_anim_data,
f_anim_data, prefix=prefix)` for the animated subset (this single call already handles
`next_take_version`, `build_prim_hierarchy_over`, `set_time_sampled_attr` ×2/3,
`set_xform_op_order`, and — critically — **also already calls `activate_take`-equivalent logic
itself** via its own `add_sublayer`+flatten tail; see the important wrinkle in §4.9) → author the
static subset onto the *same* take path via `set_camera_intrinsics_on_layer` /
`set_static_xform_on_layer` → stamp provenance (`set_custom_string_attr` ×2 + `mark_manifest_override`
×2, §4.5) → **trailing `flatten_stage_for_clip` call (§4.9) — strictly last, after provenance, not
before.**

### 4.9 Wrinkle: `save_animation` activates itself; the eviction step must run *before* it

`save_animation` (line 76-81) inserts its own take at sublayer index 0 and re-flattens
unconditionally, using plain `add_sublayer` — **not** `activate_take`, and with no family-eviction
awareness. So `promote_camera_to_scene` cannot just call `save_animation` and then separately call
`_evict_and_activate_take` afterward (the flatten would run twice, and eviction after the fact
would remove the *new* take too since it's now sublayered under the same prefix family).

Correct ordering: **evict the old promoted-family entries first** (before calling
`save_animation`), so `save_animation`'s own `add_sublayer(index=0)` inserts the new take cleanly
with no stale sibling present, and its own flatten is the only flatten needed for the animated
path. The static-attribute authoring step (§4.7's static path) runs *after* `save_animation`
returns, writing into the *same* take file — this does **not** need another `activate_take` call
(the take is already sublayered).

**The trailing `flatten_stage_for_clip(layout_layer_path)` call is needed at the very end — and
"very end" is strict, not approximate.** It must run *after both* the static-attribute writes
*and* the provenance stamp (§4.5's `set_custom_string_attr` + `mark_manifest_override` calls), not
immediately after the static writes alone. Reason: `_propagate_manifest_override_markers` (§3.3)
fires once, at flatten time, and only propagates markers present on the composed source stage at
that instant. Provenance attrs are marked exactly the same way static intrinsics/xform are
(`mark_manifest_override`) — if the flatten runs before provenance is stamped, provenance's markers
never reach the clip file and §4.5's fix is defeated even though the marking code executed.
Net: one eviction pass, one `save_animation` call, one static-attribute write, one provenance
stamp, ONE trailing re-flatten — in that exact order. This ordering must be implemented exactly as
stated — reversing eviction and `save_animation` reopens the residue bug §4.2 exists to close;
reordering the trailing flatten ahead of provenance reopens the manifest-visibility gap §4.5
exists to close.

---

## 5. New shared primitives (used by both Part A and Part C)

Two new dispatchable `primlib` atomics — kept separate (not merged into one file) because
CLAUDE.md's dispatch-discovery rule requires the module stem to match the exported function name,
and "atomic-first" is this project's own stated tool-surface philosophy.

```python
# primlib/set_camera_intrinsics_on_layer.py
def set_camera_intrinsics_on_layer(layer_path: str, prim_path: str, stage_for_units,
                                   focal_mm: float | None = None,
                                   horizontal_aperture_mm: float | None = None,
                                   vertical_aperture_mm: float | None = None,
                                   f_stop: float | None = None,
                                   focus_distance_cm: float | None = None,
                                   clipping_near_cm: float | None = None,
                                   clipping_far_cm: float | None = None,
                                   projection: str | None = None) -> bool:
    """
    Sdf-layer-direct counterpart to set_camera_intrinsics: authors the same
    UsdGeomCamera intrinsics as explicit AttributeSpecs into a SPECIFIC layer
    file (e.g. a take/override layer), instead of through a stage's current
    edit target.

    Why this exists instead of reusing set_camera_intrinsics directly: that
    function resolves its target via get_stage(stage_path) + the stage's
    CURRENT edit target. Pointing stage_path at a bare take file doesn't work
    (a take file authored via build_prim_hierarchy_over is `over`-only in its
    own layer stack — Usd.Stage.Open on it alone never resolves a `def`
    anywhere, so prim.IsA(UsdGeom.Camera) is False and
    set_camera_intrinsics's own guard rejects it). Pointing stage_path at the
    real shot stage and temporarily calling SetEditTarget is unsafe: get_stage
    caches by resolved root-layer identity (UsdUtils.StageCache), so a second,
    independent get_stage(stage_path) call — e.g. inside
    set_camera_intrinsics's own body — is not guaranteed to return the SAME
    Stage object whose edit target was just changed; it can silently reopen a
    fresh Stage with the default edit target, and author into the wrong layer.
    This function sidesteps both failure modes by never going through
    get_stage/edit-target machinery at all — it authors AttributeSpecs
    directly via Sdf, exactly like set_time_sampled_attr/set_xform_op_order/
    build_prim_hierarchy_over already do for override layers.

    Every attribute this function authors is unconditionally marked via
    stagelib._manifest_utils.mark_manifest_override — this function's whole
    purpose is authoring per-shot-clip-surviving static overrides. Use
    set_camera_intrinsics instead for any caller that does NOT want that
    (e.g. authoring directly onto master, or onto a live edit target where
    manifest survival is irrelevant).

    Args:
        layer_path:      Layer to author into. Must already have a prim spec
                         at prim_path (build_prim_hierarchy_over it first).
        prim_path:       Camera prim path.
        stage_for_units: An already-open Usd.Stage (e.g. the shot's stage),
                         read-only, used ONLY for metersPerUnit-aware mm/cm
                         conversion. Never written to.
        (remaining args identical in meaning/units to set_camera_intrinsics)

    Raises:
        RuntimeError: layer_path won't open, or no prim spec exists at
                     prim_path (caller must build_prim_hierarchy_over first).
    """
```

```python
# primlib/set_static_xform_on_layer.py
def set_static_xform_on_layer(layer_path: str, prim_path: str, stage_for_units,
                              translate_ue: list, rotation_ue,
                              is_camera: bool = True) -> bool:
    """
    Author xformOp:translate / xformOp:orient as plain (non-time-sampled)
    defaults + xformOpOrder into a specific layer file — the "locked-off"
    counterpart to save_animation's time-sampled xform authoring.

    Uses ue_rot_to_usd_cam when is_camera, ue_rot_to_usd_world otherwise (this
    module is used for cameras today, but the split costs nothing and keeps
    the function honest about which convention it's applying).

    Every attribute authored (translate, orient) is unconditionally marked
    via stagelib._manifest_utils.mark_manifest_override, for the same reason
    as set_camera_intrinsics_on_layer.

    Raises:
        RuntimeError: layer_path won't open, or no prim spec at prim_path.
    """
```

Both are Sdf-direct (`Sdf.Layer.FindOrOpen` + `Sdf.AttributeSpec` + `.default = value`), call
`layer.Save()` themselves (matching `set_time_sampled_attr`/`set_xform_op_order`'s own
save-on-every-call contract), and both import
`from ..stagelib._manifest_utils import mark_manifest_override` (primlib→stagelib imports are
already precedented — `add_camera.py` imports `stagelib.gen_unique_asset_name`).

---

## 6. Part C — USD camera import redesign

### 6.1 `querylib/list_cameras_in_file.py`

```python
def list_cameras_in_file(file_path: str) -> list[str]:
    """
    Open file_path as its own stage and return the absolute prim paths of
    every UsdGeom.Camera-typed prim in it, walked via Usd.PrimRange from the
    pseudo-root.

    Unlike find_skel_root_in_asset (which scopes to a payload target because
    Theatre assets have one canonical defaultPrim), this opens the WHOLE file
    unscoped: a DCC export can legitimately pack multiple shots' cameras with
    no single defaultPrim/payload-target convention to anchor on — that is
    exactly the multi-camera-per-export case Part C exists to support (see
    create_camera_anim_take's single-camera-per-file assumption, retired).

    Read-only. Does not modify, save, or cache anything beyond USD's own
    stage cache.

    Returns:
        Sorted list of absolute prim path strings, e.g.
        ["/root/cam_hero", "/root/cam_wide"]. Empty list if file_path won't
        open or contains no cameras — never raises on "no cameras found",
        only on a file that plainly doesn't open (matches
        find_skel_root_in_asset's own "return None on unopenable" posture,
        adapted to a list).
    """
    from pxr import Usd, UsdGeom
    stage = Usd.Stage.Open(file_path)
    if not stage:
        return []
    return sorted(
        str(prim.GetPath())
        for prim in Usd.PrimRange(stage.GetPseudoRoot())
        if prim.IsA(UsdGeom.Camera)
    )
```

**Lazy-import ruling:** `find_skel_root_in_asset.py` imports `pxr` at module top, which is a
**pre-existing violation** of CLAUDE.md's documented rule ("All pxr imports must still be lazy —
inside the handler body, not at module level"). This design follows **CLAUDE.md's documented
rule**, not the sibling's actual precedent — `list_cameras_in_file` imports `pxr` inside the
function body. Reasoning: CLAUDE.md is the codified contract new code is written against; the
sibling's module-top import means simply importing that module (e.g. from a test harness without
`pxr` on `sys.path`) breaks at import time rather than at dispatch time, which is precisely the
failure mode the lazy-import rule exists to prevent — `_build_index()`'s filesystem-only discovery
tolerates it today only because nothing imports the lib package eagerly in production, not because
the pattern is safe. **Flagging `find_skel_root_in_asset.py`'s existing top-level import as a
pre-existing bug, not fixing it here** — touching an unrelated existing file is unnecessary blast
radius for this effort; route it to the orchestrator as a small standalone cleanup ticket if
wanted.

### 6.2 Timecode-remap fallback rule

**Ratified, with the fallback chain made precise** (the user's proposal didn't state what happens
when the source prim has no time samples at all — a legitimate case per the "copies only what's
authored" contract):

```
offset = target_shot_start - source_start

source_start resolution order:
  1. min(GetTimeSamples()) across every attribute source_prim_path itself
     authors (translate/orient/intrinsics) — PREFERRED. A multi-camera
     export's stage-level startTimeCode may be untrimmed/irrelevant to this
     specific camera; this is the earliest frame THIS camera's own data
     actually starts.
  2. else (source prim authors no time-sampled attribute anywhere — a fully
     static imported camera, a legitimate case): the SOURCE STAGE's own
     authored startTimeCode metadata, if present.
  3. else: 0.0.
```

Offset is a **single scalar**, applied uniformly to every time sample copied from every authored
attribute on the source prim — not computed per-attribute.

**No clamping to `[shot_start, shot_end]`.** Considered and rejected trimming samples that land
outside the target shot's local window: (a) it would silently drop data the director might
deliberately want to keep (an intentionally-overhanging take); (b) it's unnecessary for
correctness — value-clip resolution on the composed scene only ever queries this shot's clip file
within its own mapped window (see §1's proof), so samples outside `[shot_start, shot_end]` in the
take file are simply never read, not harmful. Copy everything, offset it, done.

### 6.3 `animlib/import_camera_animation.py`

```python
def import_camera_animation(stage_path: str, layout_layer_path: str, prim_path: str,
                            source_file_path: str, source_prim_path: str,
                            prefix: str = "import") -> str:
    """
    Copy the resolved animation + intrinsics authored on source_prim_path
    inside source_file_path onto the EXISTING Theatre camera at prim_path, as
    a new versioned take on layout_layer_path — mirrors save_animation's
    copy-and-author pattern. Never sublayers source_file_path directly (that
    is create_camera_anim_take's retired approach — see its docstring for why
    it broke on multi-camera exports and mismatched prim paths).

    Immune to create_camera_anim_take's "xformOp:transform timeSamples with
    no matching xformOpOrder composes as a silently stationary camera" gap by
    construction: this reads the source's fully-COMPOSED resolved xform via
    UsdGeom.Xformable (whichever op form — decomposed ops or a matrix — the
    source actually used), not raw op names, so the source's internal
    authoring choice is invisible to this atomic.

    Args:
        stage_path:        Target shot's root stage .usda (axis/unit-aware
                           conversion context, matches save_animation).
        layout_layer_path: Target shot's layout (`lay`) layer .usda.
        prim_path:         EXISTING Theatre camera prim path receiving the
                           animation, e.g. "/world/sq01/cameras/camera1".
                           Must already be a def'd UsdGeom.Camera — this
                           atomic does not create cameras.
        source_file_path:  External USD file containing the DCC camera
                           export. Opened read-only, never modified.
        source_prim_path:  Absolute prim path of the SPECIFIC camera inside
                           source_file_path to import, as returned by
                           list_cameras_in_file. Required, explicit — no
                           "first camera found" default, ever.
        prefix:            Take-family/version-folder prefix. Default
                           "import".

    Returns:
        Absolute path to the created take .usda.

    Raises:
        RuntimeError: source_file_path doesn't open, source_prim_path is
                     absent or not a UsdGeom.Camera in it, or prim_path is
                     not an existing UsdGeom.Camera on the target stage.
    """
```

Algorithm (full reuse of §4.7's classification + §4.8's delegation pattern, applied cross-file
instead of same-stage):

1. `source_stage = Usd.Stage.Open(source_file_path)`; validate `source_prim` exists and
   `IsA(UsdGeom.Camera)`. Validate target `prim_path` on `get_stage(stage_path)` is an existing,
   def'd `UsdGeom.Camera` (fail loudly otherwise — this atomic does not create cameras).
2. Compute `offset` per §6.2, reading time samples off `source_prim`'s own attributes on
   `source_stage`.
3. For each attribute in the same set as §4.6 (xform + 6 intrinsics): skip if unauthored
   (`HasAuthoredValue()` false). Read `GetTimeSamples()` on `source_stage`. Decode every sampled
   value via the **source stage's own** `usd_loc_to_ue` / `usd_cam_rot_to_ue` /
   `usd_length_to_ue_mm` / `usd_length_to_ue_cm` (these already read `UsdGeom.GetStageUpAxis` /
   `GetStageMetersPerUnit` off whichever stage object is passed in — since `source_stage` carries
   the SOURCE's own authored `upAxis`/`metersPerUnit`, or USD's schema fallback when unauthored,
   this is exactly "reads the selected camera's own authored upAxis/metersPerUnit, falling back to
   USD's own defaults when unauthored" with **zero new conversion code** — the existing helpers
   already do this correctly for whatever stage you hand them; passing the source stage instead of
   the target stage is the entire trick). Apply `offset` to every sample time.
4. Re-encode the resulting UE-space dicts through the TARGET stage's units via `save_animation`
   for translate/orient/focusDistance (**direct delegation**, identical to §4.8) — this single call
   already provides `next_take_version`, `build_prim_hierarchy_over`, `set_time_sampled_attr`,
   `set_xform_op_order`, `activate_take`-equivalent sublayering, and re-flatten, satisfying "MUST
   reuse existing take/version/activate/flatten machinery" directly.
5. Any remaining animated non-xform/non-focus intrinsics (rare): `set_time_sampled_attr` onto the
   same take file, offset-shifted, target-encoded. Static intrinsics: `set_camera_intrinsics_on_layer`
   onto the same take file (marked for manifest survival — imported cameras are ordinary
   per-shot cameras, and a locked-off *imported* camera hits the exact same zero-time-sample-strip
   problem Part B fixes; this is not promotion-specific, and §5's helpers already generalize to
   it for free).
6. No eviction step (§4.2's fix is promotion-specific — an ordinary camera is not required to have
   "one active take per family" beyond whatever `get_active_take`'s existing strongest-wins
   semantics already provide; not introducing new behavior here beyond what Part C asks for).

Note the naming choice: `import_camera_animation`, not reusing `create_camera_anim_take`'s name —
avoids any collision risk during the period both may coexist (see §7), and the verb distinguishes
"import" (copy resolved values) from "create...take" (the retiring sublayer-stub approach) at a
glance.

---

## 7. Retirement of `create_camera_anim_take` — BLOCKED, flagged plainly

**Do not delete `animlib/create_camera_anim_take.py` or `animlib/_validate_camera_anim_source.py`
as part of this effort.** The brief itself already names the blocker: confirm no existing shots
have `dcc`-prefixed takes on disk before removing the sublayer-based import path. That requires
scanning **actual production asset storage** (`PROJECTS_ROOT_DIR`-rooted network paths — `T:`/`J:`
per this project's conventions) outside both the plugin and `theatre_py` repos, which is not
verifiable from source alone and is explicitly out of this design pass's reach.

This is a **standing blocker** on any future step that deletes those two files — recorded as such
in the ledger (Phase 6). Both new commands (`import_camera_animation`, `list_cameras_in_file`) ship
alongside the old ones with zero interaction; nothing about building Part A/B/C requires touching
or removing `create_camera_anim_take`.

---

## 8. Camera-picker UI — recommendation: defer

Read `Source/TheatreUsdOutliner/Public/Widgets/TheatreUsdOutlinerTreeView.h` and
`TheatreVmTreeBinder.h` (light-touch, as scoped). Both are purpose-built for the **live, USD-notice-
reconciled stage tree**: `STheatreUsdOutlinerTreeView<ItemType>` is a template requiring
`SetupColumns`/`OnGenerateRow`/`OnGetChildren` overrides wired to real tree items, and
`FTheatreVmTreeBinder` explicitly binds `TheatreVm::FBatch` reconciliation output from the VM store
(`FTheatreVmBinding`) into `FNodeId`-keyed, notice-driven tree items — its own header states the
binder "Applies VM batches... onto a TMap<FNodeId, ...>" and is coupled to
`FTheatreUsdStageVm`/live stage state throughout. A camera picker's data source
(`list_cameras_in_file`'s output) is a flat, static list of strings from one console/tool call
against an **arbitrary external file** with no `FNodeId`, no store, no notices, and no
reconciliation lifecycle — fundamentally the wrong shape for this machinery. Forcing it through
would mean faking a `FTheatreVmBinding` for non-stage data, fighting the abstraction for no benefit.

**Recommendation: defer entirely to a fast-follow.** Acceptance criteria for this pass are already
satisfied without any UI — `list_cameras_in_file` plus `import_camera_animation`'s required,
explicit `source_prim_path` argument together rule out "silent first-one-found" via the existing
`Theatre.TheatreExecutePythonCmd` console path, which is exactly what the brief's acceptance
criteria ask for. If a picker is ever built, it should be a small, new, plain `SListView<FString>`
modal (tens of lines) — not a reuse of the VM-tree machinery.

---

## 13. FINDING #4 fix — clip-resident static overrides must be a forced single time sample

Confirmed by QA two independent ways (through the real production call path on a composed
SEQUENCE stage, and via a from-scratch minimal `pxr` repro with zero `theatre_py` code, both
against this environment's live pxr `(0, 26, 8)` build): **`Usd.ClipsAPI` value-clip resolution
never consults a manifest-declared attribute's plain, non-time-sampled `.default` opinion, at ANY
timecode — only genuine time samples resolve.** `set_static_xform_on_layer` and
`set_camera_intrinsics_on_layer`'s fully-static authoring path both author exactly this failure
shape whenever a camera's xform/intrinsics are locked — the ordinary shape of every
default-promoted camera and every locked-off real promotion. This section is the fix.

**Scope boundary (unchanged from the brief, restated): this only affects attributes that are
clip-templated** (manifest-declared, sourced from a shot's own clip-resident layer — per §1's
ratified per-shot-clip-resident design). **Master's own baseline defaults, authored through
ordinary sublayering outside the clip set, are unaffected and must stay genuine plain `.default`s.**
§13.4 gives master its own authoring path specifically so this boundary cannot be crossed by
accident.

### 13.1 ADR-2-REVERSED — formal text

**Original ADR-2 (§10, §3.4): static overrides are genuine USD defaults + a `customData` marker,
never disguised single-sample "animation."** §3.4 gave three reasons: (a) authoring a fake single
sample routes around the brief's explicit Part-B ask; (b) it produces an inconsistent authoring
style next to genuine defaults; (c) it breaks uniformity with `add_camera`/`set_camera_intrinsics`'s
plain-default convention for non-promoted cameras.

**All three reasons are about authoring *style* and the letter of the Part-B ask. None of them
asked, or answered, the actual runtime-resolution question: does USD's value-clip machinery ever
resolve a plain `.default` for a clip-templated attribute?** It does not, at any timecode, full
stop — confirmed empirically, not assumed. §3.4's own rejected option ("disguised single-sample
animation") is exactly the mechanism that works. The root cause of the miss: an authoring-style
question was answered in isolation, on the implicit and never-checked assumption that it had no
bearing on the runtime-resolution question — it did, decisively, and the two were never
cross-checked against each other before this design shipped.

**ADR-2 is REVERSED as of 2026-08-05.** Static overrides on **clip-resident** layers (per-shot
takes/overrides registered as clip assets) are authored as a **forced single time sample**, not a
plain default. This is exactly the technique this codebase's own `promote_camera_to_scene.py`
already uses and ships for the *mixed* animated/static xform-pair case (step 6's own comment:
"Forced through as a single sample: survives the manifest filter via the pre-existing '>=1 time
sample' test, no marker needed") — this section generalizes that same, already-proven mechanism to
the fully-static case, which previously had no such path. **Master's own baseline defaults are
explicitly carved out and unaffected** (§13.4) — ADR-2's original reasoning remains fully correct
for that content, which is never clip-registered and never subject to value-clip resolution at all.

### 13.2 The shared-atomic gap — resolved: **(b)**, without renaming

Two call-site shapes exist for `set_static_xform_on_layer`/`set_camera_intrinsics_on_layer`:

1. **Master bootstrap** (`promote_camera_to_scene.py` step 3) — never clip-registered, must keep
   authoring plain `.default`s.
2. **Per-shot clip-resident static path** (`promote_camera_to_scene.py` step 7,
   `import_camera_animation.py`'s static path) — clip-registered, needs the forced-single-sample
   fix.

**Chosen: direction (b) — the master-bootstrap call site stops using these two atomics; they
become exclusively the clip-resident, forced-single-sample atomics — WITHOUT renaming them.**

Rejected direction (a) (`as_time_sample: bool` parameter, each call site passes it explicitly).
Steelmanned first: it is the smaller line-level diff, and it keeps one implementation instead of
splitting authoring paths. **Rejected because it reintroduces exactly the class of defect this
whole fix exists to close: a silent, plausible-looking wrong choice with no error at the call
site.** A future caller (the brief's own named "static prop placement delta" case, or any other
clip-resident use) must remember, unaided, to pass the boolean correctly — get it backwards and the
attribute authors fine, saves fine, shows up in the manifest fine, and simply never resolves on the
composed sequence stage. That is the *exact* failure shape of the bug being fixed, just relocated
into a caller's judgment call instead of removed. A boolean flag is not narrower than the bug it
patches.

**(b) removes the choice instead of flagging it.** After this fix, `set_static_xform_on_layer` /
`set_camera_intrinsics_on_layer` have exactly one behavior — forced single time sample — and are
documented as **exclusively for clip-resident layers**. Master's bootstrap gets its own small,
private, obviously-different function (§13.4) that a reviewer can see at a glance authors genuine
defaults. There is no flag to get backwards, because there is no longer a choice to make at either
call site.

**Not renaming, despite the brief's "rename if that clarifies" latitude:** both atomics are
already-shipped **dispatchable** commands (`primlib.set_static_xform_on_layer`,
`primlib.set_camera_intrinsics_on_layer` — module stem = function name = dispatch command name per
CLAUDE.md's discovery rule) with committed, generated artifacts (`theatre_api.pyi`,
`theatre_tools.json`) and exactly two production call sites, both already being edited by this same
fix. Renaming would force a `gen_theatre_api` regen, a diff across two generated files, and a
theoretical break for anything external already bound to the old command name (the agent's
`bind_tools()` surface) — real cost for zero functional benefit, since the docstring-level "this is
now clip-resident-only" contract is exactly as enforceable as a new name would be. "Static" in the
name describes the *semantic* value (it does not change across the shot), not the storage mechanism
— already true and already relied on for the mixed-pair case, which forces a static op through as a
single sample under the same function family without ever renaming anything.

### 13.3 Exact new signatures

**`primlib/set_time_sampled_attr.py` — one new, additive, backward-compatible parameter:**

```python
def set_time_sampled_attr(layer_path: str, prim_path: str,
                          attr_name: str, value_type_name: str,
                          samples: dict, interpolation: str = "linear",
                          custom: bool = False) -> bool:
    ...
    with Sdf.ChangeBlock():
        attr = prim_spec.attributes.get(attr_name)
        if attr is None:
            attr = Sdf.AttributeSpec(prim_spec, attr_name, type_name)
        if custom:
            attr.custom = True     # property assignment, NOT the constructor
                                    # kwarg (that one is named declaresCustom —
                                    # see _manifest_utils.py's already-verified
                                    # note on this exact pxr quirk).
        attr.interpolation = interpolation
        for tc, v in samples.items():
            layer.SetTimeSample(attr.path, float(tc), v)
        layer.Save()
    return True
```

`custom` defaults to `False` — every existing caller (`save_animation.py` ×3,
`promote_camera_to_scene.py`, `import_camera_animation.py`'s "other intrinsics" paths) is
unaffected. Needed because §13.7 moves the string provenance attrs onto this same atomic, and
`set_custom_string_attr`'s established contract (`attr.custom = True`) must be preserved through
that move — a provenance attribute must stay a `custom` USD attribute, not silently become a
schema-shaped one.

**`primlib/set_static_xform_on_layer.py` — `frame: float` inserted before `is_camera` (required,
no default):**

```python
def set_static_xform_on_layer(layer_path: str, prim_path: str, stage_for_units,
                              translate_ue: list, rotation_ue, frame: float,
                              is_camera: bool = True) -> bool:
```

Body: `xformOp:translate`/`xformOp:orient` are now authored via
`set_time_sampled_attr(layer_path, prim_path, "xformOp:translate", "Double3", {frame: translate_usd},
interpolation="held")` (and the `Quatf`/orient equivalent) instead of building an
`Sdf.AttributeSpec` and setting `.default`. `interpolation="held"` — not `"linear"` — chosen purely
for authored-intent honesty: with exactly one sample the two are numerically identical (nothing to
interpolate against), but "held" correctly signals "this is a locked-off, non-animating value" to
anyone who later adds a second sample by mistake. The two `mark_manifest_override` calls for
`xformOp:translate`/`xformOp:orient` are **removed** — both attributes now carry a real time sample
and pass the ORIGINAL, unmodified `GetNumTimeSamplesForPath > 0` test on their own.
`xformOpOrder`'s authoring via `set_xform_op_order` and its `mark_manifest_override` call are
**unchanged** — see §13.8 for why.

**`primlib/set_camera_intrinsics_on_layer.py` — `frame: float` inserted before the first
defaulted kwarg (required, no default):**

```python
def set_camera_intrinsics_on_layer(layer_path: str, prim_path: str, stage_for_units,
                                   frame: float,
                                   focal_mm: float | None = None,
                                   horizontal_aperture_mm: float | None = None,
                                   vertical_aperture_mm: float | None = None,
                                   f_stop: float | None = None,
                                   focus_distance_cm: float | None = None,
                                   clipping_near_cm: float | None = None,
                                   clipping_far_cm: float | None = None,
                                   projection: str | None = None) -> bool:
```

The internal `_author` closure changes from building an `Sdf.AttributeSpec` + `.default = value` to:

```python
def _author(attr_name: str, type_name: str, value) -> None:
    # type_name is now a STRING ("Token"/"Float"/"Float2"), matching
    # set_time_sampled_attr's contract — NOT an Sdf.ValueTypeNames.* object,
    # which is what every _author(...) call site passed before this fix.
    # Every call site below is updated accordingly.
    set_time_sampled_attr(layer_path, prim_path, attr_name, type_name,
                          {frame: value}, interpolation="held")
```

Every `_author(...)` call site's second argument changes from an `Sdf.ValueTypeNames.X` object to
the equivalent string: `_author("projection", "Token", projection)`, `_author("focalLength",
"Float", ...)`, `_author("clippingRange", "Float2", ...)`, etc. — mechanical, one-for-one. The
`mark_manifest_override` import and every `_author`-internal call to it are **removed** — nothing
this function authors needs it anymore (every intrinsic now carries a real time sample).

**Required, non-obvious accompanying fix inside the `clippingRange` pair-preservation block** —
flagging this explicitly because it is exactly the kind of silent regression a "just add a frame
param" description would miss: the existing "preserve the other side" logic reads
`existing_attr.default` to recover a previously-authored near/far value when the caller supplies
only one side. Once this attribute is authored via time samples instead of `.default`, `.default`
is permanently `None`/unset — reading it would **silently discard every previously-authored value**
on every partial call, always falling back to USD's schema default `(1, 1_000_000)`, with no error
anywhere. Corrected read:

```python
if clipping_near_cm is not None or clipping_far_cm is not None:
    existing_attr = prim_spec.attributes.get("clippingRange")
    existing = None
    if existing_attr is not None:
        existing_times = layer.ListTimeSamplesForPath(existing_attr.path)
        if existing_times:
            existing = layer.QueryTimeSample(existing_attr.path, existing_times[0])
    if existing is None:
        existing = Gf.Vec2f(1.0, 1000000.0)
    near_usd = (ue_cm_to_usd_length(clipping_near_cm, stage_for_units)
                if clipping_near_cm is not None else float(existing[0]))
    far_usd = (ue_cm_to_usd_length(clipping_far_cm, stage_for_units)
               if clipping_far_cm is not None else float(existing[1]))
    _author("clippingRange", "Float2", Gf.Vec2f(float(near_usd), float(far_usd)))
```

**Both atomics' docstrings gain an explicit CALLER CONTRACT paragraph:** "This function now
unconditionally authors a forced single time sample — exclusively for clip-resident (per-shot
take/override) layers whose declared attributes must survive USD value-clip resolution (design doc
§13). Do NOT use this for master-only/non-clip content — use
`animlib.promote_camera_to_scene._bootstrap_master_camera_defaults` (or an equivalent plain-Sdf
`.default` author) instead."

### 13.4 New private helper — `_bootstrap_master_camera_defaults` (master bootstrap only)

Colocated in `animlib/promote_camera_to_scene.py`, underscore-prefixed, non-dispatchable — same
convention as the file's own existing `_new_take_path`. This is the **only** change needed to keep
master's bootstrap authoring genuine plain `.default`s once the two shared atomics stop supporting
that mode:

```python
def _bootstrap_master_camera_defaults(master_path: str, cam_prim_path: str,
                                      stage_for_units) -> None:
    """
    Author cam_<scope>'s baseline intrinsics + identity xform directly onto
    MASTER as genuine plain `.default` opinions -- NOT via
    set_camera_intrinsics_on_layer / set_static_xform_on_layer, which (as of
    design doc SS13) unconditionally author a forced single time sample and
    are reserved exclusively for clip-resident (per-shot take) layers.
    Master is never registered as a clip layer -- ordinary sublayer
    composition, never Usd.ClipsAPI, resolves its content -- so a plain
    default is correct AND idiomatic here, matching add_camera/
    set_camera_intrinsics's own convention for every other real camera.

    No mark_manifest_override call: this content is never clip-registered,
    so the marker would be inert. (Previously accepted as "harmless but
    meaningless" when this bootstrap routed through the two shared atomics
    -- now moot, since this function never calls them.)

    Private to this module; the ONLY call site is promote_camera_to_scene's
    own step-3 bootstrap. Mirrors the two shared atomics' PRE-SS13 authoring
    logic exactly (same Sdf-direct pattern, same unit-conversion calls),
    minus the frame parameter / mark_manifest_override calls neither of
    which apply to master content.
    """
    layer = Sdf.Layer.FindOrOpen(master_path)
    if not layer:
        raise RuntimeError(f"_bootstrap_master_camera_defaults: cannot open {master_path}")
    prim_spec = layer.GetPrimAtPath(cam_prim_path)
    if prim_spec is None:
        raise RuntimeError(f"_bootstrap_master_camera_defaults: no prim at {cam_prim_path}")

    translate_usd = ue_loc_to_usd([0.0, 0.0, 0.0], stage_for_units)
    orient_usd = ue_rot_to_usd_cam(Gf.Quatf(1.0, 0.0, 0.0, 0.0), stage_for_units)

    with Sdf.ChangeBlock():
        def _default(attr_name, type_name, value):
            attr = prim_spec.attributes.get(attr_name)
            if attr is None:
                attr = Sdf.AttributeSpec(prim_spec, attr_name, type_name)
            attr.default = value

        _default("xformOp:translate", Sdf.ValueTypeNames.Double3, translate_usd)
        _default("xformOp:orient", Sdf.ValueTypeNames.Quatf, orient_usd)
        _default("projection", Sdf.ValueTypeNames.Token, UsdGeom.Tokens.perspective)
        _default("focalLength", Sdf.ValueTypeNames.Float,
                 ue_mm_to_usd_length(_DEFAULT_FOCAL_MM, stage_for_units))
        _default("horizontalAperture", Sdf.ValueTypeNames.Float,
                 ue_mm_to_usd_length(_DEFAULT_H_APERTURE_MM, stage_for_units))
        _default("verticalAperture", Sdf.ValueTypeNames.Float,
                 ue_mm_to_usd_length(_DEFAULT_V_APERTURE_MM, stage_for_units))

    set_xform_op_order(master_path, cam_prim_path, ["xformOp:translate", "xformOp:orient"])
    layer.Save()
```

`promote_camera_to_scene.py`'s step 3 becomes:

```python
    define_prim(resolved_master_path, cam_prim_path, "Camera")
    if not already_defined_camera:
        _bootstrap_master_camera_defaults(resolved_master_path, cam_prim_path, shot_stage)
```

(replacing the old two-call block and its "Choice (a) ... harmless-but-meaningless marker" comment,
which is now moot — this path no longer touches the marker-authoring atomics at all).

**New imports required in `promote_camera_to_scene.py`:** `ue_loc_to_usd`, `ue_rot_to_usd_cam`,
`ue_mm_to_usd_length` added to the existing `from ..utils.usd_conversion_utils import (...)` line
(previously only the reverse-direction `usd_*_to_ue` helpers were imported, because the old
bootstrap delegated unit conversion to the two shared atomics); `from
..primlib.set_xform_op_order import set_xform_op_order` added (previously only reached
transitively through the shared atomics). The `from ..stagelib._manifest_utils import
mark_manifest_override` import is **removed** — see §13.7, no call site in this file needs it
after this fix.

### 13.5 `promote_camera_to_scene.py` step 7 — the per-shot static path (the one that needed fixing)

```python
        if xform_pair_present and not xform_is_animated:
            set_static_xform_on_layer(
                take_path, cam_prim_path, shot_stage,
                translate_ue=usd_loc_to_ue(translate_c[1], shot_stage),
                rotation_ue=usd_cam_rot_to_ue(orient_c[1], shot_stage),
                frame=shot_start,
                is_camera=True,
            )

        if static_kwargs:
            set_camera_intrinsics_on_layer(take_path, cam_prim_path, shot_stage,
                                          frame=shot_start, **static_kwargs)
```

One new keyword argument at each call (`frame=shot_start`); nothing else in step 7 changes.

### 13.6 `import_camera_animation.py` — its one static-path call site

No signature change to `import_camera_animation` itself — `shot_start` is already a required
top-level parameter, already in scope at this exact call site:

```python
        if xform_present and not xform_is_animated:
            set_static_xform_on_layer(
                take_path, prim_path, target_stage,
                translate_ue=usd_loc_to_ue(translate_c[1], source_stage),
                rotation_ue=usd_cam_rot_to_ue(orient_c[1], source_stage),
                frame=shot_start,
                is_camera=True,
            )

        if static_kwargs:
            set_camera_intrinsics_on_layer(take_path, prim_path, target_stage,
                                          frame=shot_start, **static_kwargs)
```

This is unconditional for this file — the brief's framing is confirmed correct: unlike
`promote_camera_to_scene`, which has a master-bootstrap call site that must NOT get this fix,
`import_camera_animation` targets an existing, real per-shot camera every single time, so both its
`set_static_xform_on_layer`/`set_camera_intrinsics_on_layer` calls always need `frame=shot_start`.

### 13.7 Marker mechanism — narrowed scope, determined precisely (not assumed)

**Does `mark_manifest_override`/`MANIFEST_OVERRIDE_MARKER` have any remaining necessary caller
after §13.3–13.6? Two, not zero — and one of them is a new finding this pass surfaced, fixed in the
same pass, not left for later:**

**1. `xformOpOrder` (`set_static_xform_on_layer.py`) — still necessary, unchanged. See §13.8.**
Structural, not stylistic: `xformOpOrder` is authored with `Sdf.VariabilityUniform`
(`set_xform_op_order.py`), and USD does not permit time samples on a Uniform-variability attribute
at all. It cannot receive the §13.3 fix under any circumstance, so it must keep relying on the
marker for **manifest-declaration survival** (the FINDING #2 axis — already fixed, and orthogonal
to the FINDING #4 value-resolution axis this section fixes).

**2. A new finding, fixed in this same pass: the three string provenance attributes
(`theatre:promotedFrom`, `theatre:promotedTake`, `theatre:promotedIsDefault`,
`promote_camera_to_scene.py` step 8) were ALSO exposed to FINDING #4 and needed the identical fix.**

The brief's own framing describes these as "string-valued and inherently not sensibly
time-sampleable" — checked against actual USD capability, not accepted at face value: **USD fully
supports time-sampled `String`-typed attributes.** There is no structural obstacle here, unlike
`xformOpOrder`'s Uniform-variability case. These attrs are authored via `set_custom_string_attr` as
plain `.default`s, `Varying` variability (the same variability xform/intrinsics had before this
fix) — i.e. they are in the **exact same failure shape** FINDING #4 describes generally: a
manifest-declared, clip-resident, Varying attribute with a plain default. Leaving them as-is after
fixing xform/intrinsics would leave a **known, now-understood instance of the same bug
unaddressed** in the same function, on data the acceptance criteria explicitly care about
("provenance attrs ... present and correct," per §4.5's own citation) — provenance would still
resolve to `None` on the composed sequence stage even after this fix ships. This is squarely inside
the stated scope boundary ("any attribute that is clip-templated"), not outside it — the brief did
not exclude provenance, it simply didn't trace far enough to notice the same defect shape recurring
there.

**Fix: `promote_camera_to_scene.py` step 8 switches provenance authoring from
`set_custom_string_attr` + `mark_manifest_override` to `set_time_sampled_attr` directly, `frame=shot_start`,
`custom=True`** (the new §13.3 parameter, preserving `set_custom_string_attr`'s established "real
`custom` attribute, not customData" contract through the switch — see that function's own docstring
for why this distinction matters):

```python
    set_time_sampled_attr(take_path, cam_prim_path, PROMOTED_FROM_KEY, "String",
                          {shot_start: source_prim_path}, interpolation="held", custom=True)

    if is_default:
        set_time_sampled_attr(take_path, cam_prim_path, PROMOTED_IS_DEFAULT_KEY, "String",
                              {shot_start: "true"}, interpolation="held", custom=True)

    source_take = get_active_take(layout_layer_path, source_prim_path)
    if source_take:
        st_path = Path(source_take)
        promoted_take_value = f"{st_path.parent.parent.name}/{st_path.parent.name}"
        set_time_sampled_attr(take_path, cam_prim_path, PROMOTED_TAKE_KEY, "String",
                              {shot_start: promoted_take_value}, interpolation="held", custom=True)
```

`set_custom_string_attr` itself is **not touched** — same reasoning as §4.5's original scope note
(shared with the unrelated `theatre:skelRootSuffix` use case on asset slot prims, which has no
manifest-survival concern at all). Only this file's own call sites change. New import needed in
`promote_camera_to_scene.py`: `from ..primlib.set_time_sampled_attr import set_time_sampled_attr`
(not previously imported there). The `set_custom_string_attr` import is removed if nothing else in
the file uses it (confirmed: nothing else does).

**Net effect: after this fix, `promote_camera_to_scene.py` never calls `mark_manifest_override`
anywhere, and neither does `set_camera_intrinsics_on_layer.py`.** The marker mechanism's only
remaining live, necessary caller in the entire codebase is `set_static_xform_on_layer.py`'s single
`xformOpOrder` call.

**Should the marker mechanism be kept as general infrastructure? Yes — concretely, not
speculatively.** Considered and rejected the tempting alternative of making `filter_manifest_to_
animated` auto-survive any Uniform-variability attribute (removing the need for explicit marking of
`xformOpOrder`-shaped attributes entirely): **rejected because skel's `joints`/`scales` (`UsdSkel
Animation`) are ALSO Uniform-variability**, and the entire point of `filter_manifest_to_animated`
is to strip exactly those so they fall through to master's static `SkelAnimation` binding
(function's own docstring). A blanket "Uniform survives" rule would silently break the skel path —
this is not a hypothetical, it is the one thing this function was originally built to do. The
explicit, opt-in marker is therefore the *correct* general mechanism, not a historical artifact:
any future clip-resident static override that needs to touch a Uniform-variability attribute (the
brief's own named "static prop placement delta" case would hit exactly this if a prop's own
`xformOpOrder` were ever authored per-shot) will need this exact mechanism, for the exact same
structural reason `xformOpOrder` does today. **Recommendation: keep `_manifest_utils.py` and the
marker mechanism unmodified in logic; update only its docstrings/comments** (module-level
`MANIFEST_OVERRIDE_MARKER` comment block and `mark_manifest_override`'s own docstring) to drop the
now-stale "e.g. a locked-off promoted camera's static intrinsics" motivating example and replace it
with the accurate, narrower one: *"for Uniform-variability attributes specifically, which cannot
carry time samples at all (e.g. `xformOpOrder`). A Varying attribute should be authored as a forced
single time sample instead (see `set_static_xform_on_layer`/`set_camera_intrinsics_on_layer`,
design doc §13) — marking alone does not make a Varying attribute's plain default resolve through
value-clip templating (§13, FINDING #4)."* This is a doc-only change to `_manifest_utils.py`; no
logic in that file changes.

### 13.8 `xformOpOrder` — flagged, not fixed, added to the mandatory test plan

**Determination, not left silently assumed:** FINDING #4 was empirically confirmed for
**Varying**-variability attributes with a plain default (translate/orient/intrinsics — none of the
`Sdf.AttributeSpec(...)` constructions in either shared atomic ever pass a `variability=` kwarg, so
all of them default to `Sdf.VariabilityVarying`, matching idiomatic UsdGeomXformable/UsdGeomCamera
schema expectations for these specific attributes). `xformOpOrder` is **not** in that category — it
is authored `Sdf.VariabilityUniform` by explicit construction in `set_xform_op_order.py`, and this
was true **before** camera promotion existed at all (`save_animation`'s animated-camera path has
called `set_xform_op_order` this way, unmarked, for as long as vcam/controller recording has
existed in this codebase).

This raises a real question this design does **not** resolve by assumption: does USD's value-clip
resolution even apply the same "plain-default-never-resolves" defect to a *Uniform*-variability
attribute, or does clip templating only intercept time-varying (Varying) data, leaving Uniform
attributes to resolve via ordinary strength-based composition (which would fall through past the
clip layer to master's own bootstrap-authored `xformOpOrder` default, harmlessly, regardless of
what any shot's clip says)? The strongest evidence available favors the latter: animated
vcam/controller cameras are the oldest, most heavily used feature in this pipeline, predate camera
promotion entirely, and are relied on in real production today with `xformOpOrder` authored exactly
this way, unmarked — if Uniform attributes were subject to the same clip-resolution defect as
Varying ones, ordinary animated cameras would already be silently non-functional (no ops in
`GetOrderedXformOps()`) on every composed sequence stage, which is not consistent with this
pipeline's known-working history. This is a **plausibility argument, not a verified fact** — per
this codebase's own hard-won discipline ("verified against a real pxr install, not assumed" is the
recurring phrase throughout this ledger), it must not be silently accepted as closed.

**Not fixed in this pass — out of the assigned scope, and there is no viable fix available anyway**
(making `xformOpOrder` Varying would be a materially larger, riskier, schema-idiom-breaking change
with its own separate blast radius, not a narrow extension of this fix). **Instead: added as an
explicit, mandatory addition to the §13.10 test plan** — the composed-stage verification must
assert `UsdGeom.Xformable(cam_prim).GetOrderedXformOps()` actually returns the expected two ops (not
an empty list) at a real numbered timecode, for both a statically-promoted and an
animated-promoted camera, on the fully composed SEQUENCE stage — closing the open question with
evidence instead of leaving it as an assumption baked silently into a "done" fix.

### 13.9 `stagelib/_manifest_utils.py` — diff (documentation only, no logic change)

- `MANIFEST_OVERRIDE_MARKER`'s module-level comment block (lines ~10–17): replace the stale "e.g. a
  locked-off promoted camera's static intrinsics, or a static prop placement delta" example with
  the narrowed, accurate one from §13.7 (Uniform-variability attributes specifically).
- `mark_manifest_override`'s docstring: append the same narrowing note — a Varying attribute must
  use the forced-single-time-sample technique instead; marking alone is insufficient for it to
  resolve.
- `normalize_manifest`, `_ensure_manifest_prim_spec`, `_restore_marked_overrides`,
  `filter_manifest_to_animated`: **no changes.** The "Uniform blanket-survive" alternative was
  considered and rejected (§13.7) — the existing explicit, opt-in, type-agnostic marker check is
  correct and stays exactly as implemented and already tested.

### 13.10 Test plan — standing verification bar (restated, made explicit for this fix)

**Nothing about this fix counts as verified unless confirmed via an actual `Usd.Stage.Open` query
on the FULLY COMPOSED SEQUENCE stage (`{seq}_scene.usda`, real multi-shot assembly via
`stagelib.update_master_clips`), at a real numbered timecode, reading the actual resolved value.**
Not manifest presence (that is FINDING #2's axis, already fixed and already proven separately).
Not file contents on the take or flattened clip layer (proves authoring, not resolution — this
exact gap is what let FINDING #4 itself go undiscovered through two prior review/QA passes, per
QA's own Phase 11 finding that `test_add_shot_clip_happy_path_default_promotion` only ever proved
file-level content, never composed resolution). Not the shot's own local (non-sequence-composed)
stage — value-clip templating never engages there, so it cannot exercise this bug at all.

Required assertions, all against the composed SEQUENCE stage at a real numbered timecode inside the
relevant shot's own active window:

1. A **fully-static** promoted camera's `xformOp:translate`/`xformOp:orient`/every static intrinsic
   resolves to the promoted value (not `None`), re-running the exact fixture/method that originally
   proved FINDING #4 (`test_default_camera_promotion.py`'s
   `test_add_shot_clip_default_promotion_resolves_on_composed_sequence_stage`, and
   `test_scene_composition_fallthrough.py`'s
   `test_manifest_declared_attr_falls_through_to_master_defaults_in_non_promoting_shot` and
   `test_backfill_default_camera_promotions_remedies_the_legacy_shot_gap`) — these three tests were
   written asserting the CORRECT/intended behavior on purpose and currently FAIL; **this fix must
   flip all three to PASS**, not have them softened or re-labeled as characterizations.
2. **§13.8's `xformOpOrder` check** — `UsdGeom.Xformable(cam_prim).GetOrderedXformOps()` returns the
   expected two ops (not empty) at a real numbered timecode, for both a static and an animated
   promoted camera, on the composed sequence stage.
3. Provenance (`theatre:promotedFrom`/`theatre:promotedTake`/`theatre:promotedIsDefault`) resolves
   correctly (not `None`) on the composed sequence stage at a real numbered timecode — this is a
   NEW assertion this fix's §13.7 extension requires; no prior test exercised provenance through
   value-clip resolution at all (the existing `test_provenance_present_and_manifest_surviving`
   reads `attr.default` directly off the take/clip layer via raw `Sdf`, which will need updating to
   read the time sample instead — see §13.11 — but that update alone is still a file-level check,
   not a composed-stage one; a genuinely new assertion is required to close this gap).
4. Regression: `test_promote_camera_to_scene.py` (14), `test_import_camera_animation.py` (14),
   `test_camera_anim_take.py` (17), `test_manifest_override.py` (7), `test_list_cameras_in_file.py`
   (4), `test_content_revision.py` (8), `test_default_camera_promotion.py`, and
   `test_scene_composition_fallthrough.py` all pass, including every mixed-pair
   forced-single-sample assertion (unaffected by this fix — it already worked).

### 13.11 Test-file impact — precise, not left for the implementer to discover

Grep-confirmed (whole `theatre_py` repo): the only production callers of
`set_static_xform_on_layer`/`set_camera_intrinsics_on_layer` are `promote_camera_to_scene.py` and
`import_camera_animation.py` (both amended above). No test file calls either atomic directly —
every test file builds its own source-camera/master fixtures via raw `Sdf`, independent of these
two atomics' signatures — so the required test-file changes are all about **reading** the new
authoring shape, not about updating call sites:

- **`tests/test_promote_camera_to_scene.py`**: `test_provenance_present_and_manifest_surviving`
  reads `from_attr.default`/`take_attr.default` directly (raw `Sdf.AttributeSpec.default`) — this
  is now permanently `None`/unset once provenance is time-sampled (§13.7) and **must** change to
  read the time sample (e.g. `take_lyr.QueryTimeSample(attr.path, shot_start)`, or reopen via
  `Usd.Stage` and call `.Get(shot_start)`/`.Get()` — the latter is expected to still resolve per
  this codebase's own already-established §4.7 claim that `Get()` at Default resolves correctly for
  a single-sample-only attribute, but this specific case should be spot-checked, not assumed, since
  it is a `Usd.Attribute.Get()` call, not the raw `Sdf` field read the current test uses). Every
  other assertion in this file that reads a promoted static value via a **composed** `Usd.Prim`
  (e.g. `prim2.GetAttribute("xformOp:translate").Get()`, the idempotent-re-promotion test) is
  expected to keep passing unchanged, per the same §4.7 claim — flagged for regression
  confirmation, not a required edit.
- **`tests/test_import_camera_animation.py`**: same category of check — confirm no direct
  `.default` reads of the static-path attributes; none were found in the grep pass, but qa-engineer
  should re-scan directly rather than trust this negative result blindly.
- **`tests/test_default_camera_promotion.py`**, **`tests/test_scene_composition_fallthrough.py`**:
  do not call either atomic directly (grep-confirmed) — no signature-driven edits needed. These are
  exactly the files whose FINDING #3/#4 characterization tests must flip from FAIL to PASS per
  §13.10 item 1.
- **`tests/test_manifest_override.py`**: does not call either atomic (grep-confirmed) — tests
  `_manifest_utils.py` directly via hand-built fixtures. Unaffected; still valid as-is.

### 13.12 Amended command surface (supersedes §9/§12.9 for these two rows)

| Command | Module | Dispatchable | Signature (abridged) |
|---|---|---|---|
| `set_camera_intrinsics_on_layer` (amended) | `primlib/set_camera_intrinsics_on_layer.py` | Yes | `(layer_path, prim_path, stage_for_units, frame: float, focal_mm=None, horizontal_aperture_mm=None, vertical_aperture_mm=None, f_stop=None, focus_distance_cm=None, clipping_near_cm=None, clipping_far_cm=None, projection=None) -> bool` |
| `set_static_xform_on_layer` (amended) | `primlib/set_static_xform_on_layer.py` | Yes | `(layer_path, prim_path, stage_for_units, translate_ue, rotation_ue, frame: float, is_camera=True) -> bool` |
| `set_time_sampled_attr` (amended) | `primlib/set_time_sampled_attr.py` | Yes | `(layer_path, prim_path, attr_name, value_type_name, samples: dict, interpolation="linear", custom: bool = False) -> bool` |
| `_bootstrap_master_camera_defaults` (new, private) | `animlib/promote_camera_to_scene.py` | No (colocated helper) | `(master_path: str, cam_prim_path: str, stage_for_units) -> None` |
| `promote_camera_to_scene` | `animlib/promote_camera_to_scene.py` | Yes | unchanged signature — internal step 3/7/8 bodies amended, see §13.4/§13.5/§13.7 |
| `import_camera_animation` | `animlib/import_camera_animation.py` | Yes | unchanged signature — internal static-path body amended, see §13.6 |

**Breaking change, called out plainly:** `set_static_xform_on_layer` and
`set_camera_intrinsics_on_layer` both gain a new **required** parameter (`frame`, no default) —
this is an intentional, non-additive signature change to an already-shipped, dispatchable command.
Justified in §13.3: a default value cannot safely distinguish "caller needs `shot_start`-anchored,
clip-safe authoring" from "caller doesn't care" without risking exactly the silent-wrong-output
failure mode this whole fix exists to close, so no default is offered — every call site must decide
explicitly. Both production call sites are fully specified above (§13.4 replaces master's call
sites entirely; §13.5/§13.6 add `frame=shot_start` to the two remaining ones).

### 13.13 Build plan addendum (appends to §11/§12.10 — new phase numbers)

1. **Phase 14 — python-engineer**: implement §13.3 (both shared atomics + `set_time_sampled_attr`'s
   new `custom` param), §13.4 (`_bootstrap_master_camera_defaults` + step-3 call-site swap),
   §13.5/§13.6 (the two remaining call sites' `frame=shot_start`), §13.7 (provenance switched to
   `set_time_sampled_attr`), §13.9 (doc-only `_manifest_utils.py` comment updates). One PR — all of
   this is one coherent fix across a small, fully-enumerated file set:
   `primlib/set_static_xform_on_layer.py`, `primlib/set_camera_intrinsics_on_layer.py`,
   `primlib/set_time_sampled_attr.py`, `animlib/promote_camera_to_scene.py`,
   `animlib/import_camera_animation.py`, `stagelib/_manifest_utils.py` (comments only).
2. **Phase 15 — python-engineer/qa-engineer**: update the test files named in §13.11
   (`test_promote_camera_to_scene.py`'s provenance-read test at minimum); do **not** touch
   `test_manifest_override.py` (unaffected) or `stagelib/add_shot_clip.py` (explicitly out of scope
   for this pass — separate, concurrent fix in flight).
3. **Phase 16 — qa-engineer**: run the full §13.10 test plan against the REAL composed sequence
   stage. This phase is the actual close of FINDING #4 (and, transitively, the final close of
   Blocker 2 / FINDING #3, which has been blocked on this exact defect since Phase 11). Do not mark
   Phase 5/Phase 11 DONE, or this design's own Finding #4 closed, until all items in §13.10 pass —
   including the new `xformOpOrder` and provenance-resolution assertions, which are net-new
   coverage, not just re-runs of existing tests.
4. **Phase 17 — code-reviewer checkpoint**: confirm (a) master's bootstrap path
   (`_bootstrap_master_camera_defaults`) never calls either shared atomic and never authors a time
   sample; (b) neither shared atomic nor `promote_camera_to_scene.py` calls
   `mark_manifest_override` anywhere except the single `xformOpOrder` call in
   `set_static_xform_on_layer.py`; (c) the `clippingRange` existing-value read (§13.3) was changed
   from `.default` to a time-sample query, not left reading a field that can no longer be
   authored; (d) `ruff`/existing test suite all still pass with zero regressions outside the
   flagged findings.
5. **Phase 18 — docs-writer**: no CLAUDE.md changes required by this fix specifically (the
   dispatch surface's public contract — command names, module locations — is unchanged; only two
   already-documented-as-internal parameters were added). Optional: a short note in this design
   doc's own change log that ADR-2 was reversed, for anyone who only skims §10.

---

## 9. Command surface summary

| Command | Module | Dispatchable | Signature (abridged) |
|---|---|---|---|
| `list_cameras_in_file` | `querylib/list_cameras_in_file.py` | Yes | `(file_path: str) -> list[str]` |
| `promote_camera_to_scene` | `animlib/promote_camera_to_scene.py` | Yes | `(stage_path, layout_layer_path, source_prim_path, shot_start, shot_end, master_path=None, prefix="promoted") -> str` |
| `import_camera_animation` | `animlib/import_camera_animation.py` | Yes | `(stage_path, layout_layer_path, prim_path, source_file_path, source_prim_path, prefix="import") -> str` |
| `set_camera_intrinsics_on_layer` | `primlib/set_camera_intrinsics_on_layer.py` | Yes | `(layer_path, prim_path, stage_for_units, focal_mm=None, ..., projection=None) -> bool` |
| `set_static_xform_on_layer` | `primlib/set_static_xform_on_layer.py` | Yes | `(layer_path, prim_path, stage_for_units, translate_ue, rotation_ue, is_camera=True) -> bool` |
| `filter_manifest_to_animated` (rework) | `stagelib/_manifest_utils.py` | No (`_`-prefixed) | unchanged signature; OR-branch added internally |
| `mark_manifest_override` (new) | `stagelib/_manifest_utils.py` | No | `(layer_path: str, attr_path) -> None` |
| `_propagate_manifest_override_markers` (new) | `stagelib/flatten_stage_for_clip.py` | No | `(source_stage, flat_layer) -> None` |
| `_evict_and_activate_take` (new) | `animlib/_take_family_utils.py` | No | `(layout_layer_path, prim_path, prefix, take_file_path) -> list[str]` |

Unchanged: `create_camera_anim_take.py`, `_validate_camera_anim_source.py` (retirement blocked,
§7), `save_animation.py`, `activate_take.py`, `add_sublayer.py`, `bind_skel_topology_to_master.py`,
`load_skel_anim_to_layer.py`, `update_master_clips.py` (call sites into `_manifest_utils` are
unchanged — the fix is internal to the function they already call).

**§12 amends this table** (found post-Phase-5, cross-shot manifest-fallthrough flaw): `add_shot_clip.py`
gains one call, `promote_camera_to_scene.py` gains one optional parameter, and three new atomics ship.
See §12.9 for the full amended command surface.

---

## 10. ADRs

**ADR-1: Promotion authors per-shot, never scene-wide.** One-way-adjacent (changing this later
means re-deriving the whole clip-registration relationship). Decision: ratified per §1. Reversible
in principle but expensive — treat as settled unless empirical QA (§4.3) surfaces a fork-specific
failure that makes per-shot authoring untenable, which would be a genuine one-way-door event
requiring re-escalation.

**ADR-2: Static overrides are genuine USD defaults + a customData marker, not disguised
single-sample animation.** Two-way door in principle, but see §3.4 — deliberately not routed
around. Consequence: `flatten_stage_for_clip` (shared, all clip flows) gains an additive
marker-propagation step (§3.3) — reviewed for zero behavior change on skel content specifically.

**ADR-2 — REVERSED, 2026-08-05 (see §13 for full text and evidence).** For any *Varying*-variability
clip-templated attribute (xform ops, camera intrinsics, and — as of §13's own extension — the
string provenance attrs), a plain `.default` never resolves through value-clip templating at any
timecode; only a genuine time sample does. Static overrides on clip-resident layers are now
authored as a **forced single time sample**, exactly the mechanism this section originally rejected.
The marker mechanism (`mark_manifest_override`) is **not** removed — it remains the only fix for
*Uniform*-variability attributes (`xformOpOrder`), which USD does not permit to carry time samples
at all. See §13.2/§13.7 for the precise, narrowed scope.

**ADR-3: `cam_<scope>` is a promotion-owned prim.** Convention only this pass (not enforced in
code). One-way-ish if violated silently (a stray vcam take on `cam_<scope>` would defeat §4.2's
eviction scoping) — worth a code-reviewer note now, a real guard later if it's ever violated in
practice.

**ADR-4: `create_camera_anim_take` retirement is blocked on a production-data check this design
cannot perform.** Explicit, not implicit. See §7.

**ADR-5 (§12): default-camera-promotion runs once, at shot-clip creation, via the identical
`promote_camera_to_scene` atomic — never a recurring backfill, never a change to clip/manifest
resolution itself.** Two-way door (a later change can add a recurring reconciler without touching
this hook), but the *absence* of one is deliberate: see §12.6.

**ADR-6 (§12): `stagelib` now imports from `animlib` for the first time** (`add_shot_clip.py` →
`animlib._default_camera_promotion`). Checked both directions for a cycle — none exists (`animlib`
already imports `stagelib`; nothing in `stagelib` is imported by the new `animlib` helper). Two-way
door, flagged because it is a new architectural edge, not because it is unsafe.

---

## 11. Build plan (for the orchestrator)

1. **Phase 1 — manifest allowlist rework** (`python-engineer`): §3.2/§3.3 diffs. Unblocks nothing
   else technically, but should land first since Phases 3/4 depend on `mark_manifest_override`
   existing.
2. **Phase 2 — `list_cameras_in_file`** (`python-engineer`): §6.1. Independent, no dependencies.
3. **Phase 3 — `promote_camera_to_scene` + the two new `primlib` static-authoring atomics + the
   take-family eviction helper** (`python-engineer`): §4, §5. Depends on Phase 1.
4. **Phase 4 — `import_camera_animation`** (`python-engineer`): §6. Depends on Phase 1 and Phase 2
   (needs `list_cameras_in_file` to exist for the workflow to be exercisable end-to-end, and the
   §5 primitives from Phase 3 for its static-intrinsics path).
5. **Phase 5 — qa-engineer**: (a) Part B regression — skel joints/scales still strip, existing
   flows untouched; (b) promotion idempotency — re-promote twice with differing attribute subsets,
   assert no residue; (c) the §4.3 empirical clip-fallthrough test (usdview + UE, Houdini if
   available) — **gates sign-off, not optional**; (d) import round-trip fidelity against a
   synthetic multi-camera source file; (e) timecode-offset correctness including the no-time-
   samples fallback branch.
6. **Phase 6 — code-reviewer checkpoint**: flag `flatten_stage_for_clip`'s shared-machinery change
   specifically; confirm `create_camera_anim_take`/`_validate_camera_anim_source` retirement
   remains blocked (§7) — reviewer should treat any PR that deletes them without the production
   scan as an automatic request-changes.
7. **Phase 7 — docs-writer**: update `CLAUDE.md`'s "Adding a new command" surface table if it lists
   examples by name; document the new atomics' UE-coords-boundary conversion responsibilities per
   the existing "Agent Surface — UE Coords Contract" table shape.

---

## 12. Cross-shot default-camera-promotion at shot-clip creation (post-Phase-5 fix)

Phase 5 (QA) found and confirmed, against the REAL production call path (not a synthetic fixture):
once any shot promotes a camera onto `cam_<scope>`, `Usd.ClipsAPI`'s union-of-all-clip-layers
manifest generation declares that attribute for the WHOLE sequence, and any sibling shot whose own
clip has no `cam_<scope>` opinion resolves it to `None` — not master's baseline, not a fallback.
This section is the fix. Nothing here reopens §1's ratified per-shot-clip-resident design or moves
`cam_<scope>` out of clip/manifest resolution — both explicitly out of scope, per the brief that
commissioned this pass.

**The fix, in one sentence:** at the moment `add_shot_clip` registers a shot's clip, if that shot's
`cam_<scope>` has no opinion yet, default-promote the first non-`cam_<scope>` camera on that shot's
composed stage as `cam_<scope>`'s initial take, via `promote_camera_to_scene` itself, so every
registered clip always carries some `cam_<scope>` opinion by construction.

### 12.1 Gap A — excluding `cam_<scope>` from "first camera found"

`cam_<scope>`'s prim path is fully deterministic —
`f"/world/{ctx.scope}/cameras/cam_{ctx.scope}"` (§2 of this doc; `ctx = get_context()`,
`get_context()` is a real, already-used call in this exact file family, see
`promote_camera_to_scene.py` line 117). Exclusion is **plain string equality** against that
freshly-computed path, not a type check or a customData marker: since the candidate path is known
exactly ahead of time (unlike "all real cameras," which genuinely needs `IsA(UsdGeom.Camera)`),
string equality is exact and cannot false-negative/false-positive. No `Sdf.Path` normalization is
needed — USD prim paths are canonical forward-slash strings with no OS-path ambiguity, and
`list_cameras_on_stage` (§12.2) returns `str(prim.GetPath())`, which for the `cam_<scope>` prim
itself is byte-identical to the string `cam_prim_path` computes.

### 12.2 Refinement 1 — `querylib/list_cameras_on_stage.py` (new)

`list_cameras_in_file.py` (§6.1) is the wrong shape for this caller: it does a fresh
`Usd.Stage.Open(file_path)` on every call, which would make `add_shot_clip` open the same shot root
layer a second, independent time from whatever the rest of the pipeline already has cached via
`get_stage`'s `UsdUtils.StageCache`. New sibling atomic:

```python
# querylib/list_cameras_on_stage.py
def list_cameras_on_stage(stage_path: str) -> list[str]:
    """
    Return the absolute prim paths of every UsdGeom.Camera-typed prim on the
    ALREADY-COMPOSED stage at stage_path, sorted by path string.

    Sibling of list_cameras_in_file, shaped for a stage this pipeline already
    manages via get_stage's caching (UsdUtils.StageCache) rather than an
    arbitrary external file: uses get_stage(stage_path) instead of a fresh
    Usd.Stage.Open, so a caller that already has this root layer open
    elsewhere in the same dispatch call (e.g. add_shot_clip's own
    just-created shot stage) doesn't pay for, or risk drifting from, a
    second independent stage load of the same root layer.

    Deliberately does NOT exclude any particular camera (e.g. cam_<scope>) —
    that is caller-specific (see maybe_default_promote_camera, which is the
    ONLY current caller and does its own exclusion by exact path-string
    match). Baking a promotion-specific exclusion into a generic enumerator
    would make this atomic lie about what it actually lists.

    Read-only. Makes no attempt to cache or save.

    Args:
        stage_path: Absolute path to an already-materialized stage root
                    layer (e.g. a shot's root .usda, i.e. what create_shot
                    returns).

    Returns:
        Sorted list of absolute prim path strings. Empty list if the stage
        has no cameras.

    Raises:
        RuntimeError: get_stage(stage_path) cannot open the root layer —
                     propagated, not swallowed. Unlike list_cameras_in_file
                     (which treats "won't open" as routine, since it takes
                     an arbitrary external file), a shot's OWN root stage
                     failing to open here is a real pipeline bug (create_shot
                     just built it), and this codebase's own convention
                     (get_stage never returns falsy, always raises) makes
                     "propagate loudly" the natural, zero-extra-code outcome.
    """
    from pxr import Usd, UsdGeom              # lazy — matches list_cameras_in_file's
    from ..utils.usd_utils import get_stage   # explicit precedent in this same package.
    # NOTE: get_stage's own module (utils/usd_utils.py) imports pxr eagerly at
    # ITS top. Importing get_stage at OUR module top would transitively
    # reintroduce an eager pxr import despite the `from pxr import ...` above
    # being lazy — so the get_stage import is ALSO deferred into the function
    # body, not just the pxr one. Easy trap; calling it out explicitly.

    stage = get_stage(stage_path)
    return sorted(
        str(prim.GetPath())
        for prim in Usd.PrimRange(stage.GetPseudoRoot())
        if prim.IsA(UsdGeom.Camera)
    )
```

**Determinism:** sorted-by-path-string (matching `list_cameras_in_file`'s own existing sibling) is
sufficient. **Confirmed: candidate selection is `filtered_list[0]`** where `filtered_list` is
`list_cameras_on_stage(stage_path)` with `cam_prim_path` removed by a single list-comprehension pass
— no second `sorted()` call needed, since filtering a sorted list preserves order.

**Residual limitation, recorded not re-litigated:** because cameras live only in master (§4.3 of
this doc — sequence-wide, not per-shot), "first camera on this shot's stage" really means "first
camera ever created anywhere in the sequence." A shot's default-promoted camera can therefore be one
that has nothing to do with that shot's own content. This is inherent to the brief's ratified fix
(reusing `promote_camera_to_scene` with automatic source selection, no new selection heuristic asked
for) — flagged as an accepted, known-shallow default, not silently smoothed over. A director
overriding it later with a real promotion is the expected remedy, and refinement 2's gate correctly
lets that override through cleanly (§12.3).

### 12.3 Refinement 2 — the gate check

`get_active_take(layout_layer_path, cam_prim_path) is not None` is sufficient exactly as proposed —
**confirmed, no further distinction needed.** The brief asked whether "a take exists" needs to be
distinguished from "a take exists AND was successfully flattened into this shot's clip." It does
not, because those two states are inseparable in this call path by construction:
`promote_camera_to_scene`'s own step 9 (§4.9) is a **synchronous, unconditional trailing flatten**
that always runs before the function returns — and every code path that can make
`get_active_take` return non-`None` for `cam_<scope>` (a director's real promotion, or this
section's default promotion) goes through `promote_camera_to_scene`, which never returns without
having already flattened. The only way to reach "active in subLayerPaths but not yet flattened"
is a crash mid-call — an existing, pre-existing risk class shared by every Sdf-direct
save-then-flatten step in this pipeline, not something new introduced here, and not in scope to
solve in this pass.

### 12.4 Refinement 3 — provenance flag: `theatre:promotedIsDefault`

**Naming:** `theatre:promotedIsDefault`, not the brief's suggested `promotionIsDefault`. Reason:
`promote_camera_to_scene.py` already establishes `theatre:promotedFrom` / `theatre:promotedTake` —
grouping a third key under the same `promoted*` prefix keeps all three adjacent under
`grep "theatre:promoted"` and in a sorted attribute listing; a sibling `promotion*` prefix would sit
oddly next to them for no benefit.

**Mechanism:** reuse `set_custom_string_attr` with `"true"`, exactly as the brief suggests — no
boolean-attribute equivalent exists that fits this call shape. `primlib/set_prim_attrs.py` supports
`bool` values, but it is stage-level (`get_stage(stage_path).GetPrimAtPath(...).CreateAttribute`,
authoring onto the stage's current edit target), not layer-direct — and a take file authored via
`build_prim_hierarchy_over` is `over`-only in its own layer stack, so `Usd.Stage.Open` on it alone
never resolves a `def` (the exact reason `set_camera_intrinsics_on_layer`'s own docstring gives for
why it can't reuse `set_camera_intrinsics` either — see §5). `set_custom_string_attr` is Sdf-direct
and already the established pattern for exactly this shape of bookkeeping.

**Authored ONLY when `is_default=True` — reversed from an initial "always stamp true/false" instinct
after checking house style.** `promote_camera_to_scene.py`'s own `_classify` closure comments "never
manufacture — skip entirely," and `add_camera.py`'s optional intrinsics are all "skipped when None."
This codebase's convention is: author the interesting case, don't manufacture the negative. Always
stamping `"false"` on every real promotion would also touch the observable output of all 12+14
already-shipped, already-reviewed Phase 3/4 tests for zero functional benefit — pure blast radius
for a cosmetic completeness preference. **Final: `theatre:promotedIsDefault` exists on a take iff
that take was default-promoted; its absence means real/director-driven — including every promotion
made before this fix ships**, which is the correct reading since no promotion before this fix could
have been anything else.

**Marked via `mark_manifest_override` — yes, same treatment as `promotedFrom`/`promotedTake`.**
Same reasoning as those two (§4.5): it lands in the take file, which is exactly what
`flatten_stage_for_clip` copies into the shot's clip file, which is exactly what
`GenerateClipManifestFromLayers` scans — an unmarked static string attribute is precisely what
`filter_manifest_to_animated` strips, making the flag invisible at composed-scene resolution, which
is the one consumption path a "distinguish default from real" provenance flag exists to serve
(a director/tool inspecting the composed scene to see "has this shot's camera actually been
approved" needs it resolvable there, not just readable off the take file directly).

**Exact, minimal change to `promote_camera_to_scene.py` (the only touch to that file this pass
makes — its internal algorithm, ordering, and eviction logic are untouched):**

```python
# Signature — new trailing keyword-only-by-convention param, default False,
# fully backward compatible (every existing call site and all 12+14
# existing tests pass is_default=<unset> and see zero behavior change):
def promote_camera_to_scene(stage_path: str, layout_layer_path: str,
                            source_prim_path: str,
                            shot_start: float, shot_end: float,
                            master_path: str | None = None,
                            prefix: str = "promoted",
                            is_default: bool = False) -> str:
    ...

# New module-level constant, alongside the existing two:
PROMOTED_IS_DEFAULT_KEY = "theatre:promotedIsDefault"

# In step 8 (provenance), immediately after the existing
# theatre:promotedTake stamp+mark and BEFORE take_layer.Save() —
# same take_path, same ordering guarantee (§4.9: must precede the step-9
# trailing flatten, never follow it):
if is_default:
    set_custom_string_attr(take_path, cam_prim_path, PROMOTED_IS_DEFAULT_KEY, "true")
    mark_manifest_override(take_path, f"{cam_prim_path}.{PROMOTED_IS_DEFAULT_KEY}")
```

Docstring `Args:` gains one line: `is_default: True when this take was authored by automatic
default-camera-promotion (add_shot_clip / backfill_default_camera_promotions) rather than a
director's explicit pick. Default False — every existing caller is unaffected.`

**Regression note for qa-engineer/code-reviewer, stated plainly:** this is an additive,
default-False, backward-compatible signature change to an already-shipped, already-tested atomic.
Re-run the full existing `test_promote_camera_to_scene.py` (14 tests) and
`test_scene_composition_fallthrough.py` suites unmodified to confirm zero regression, then add new
tests for `is_default=True` (attribute present + marked + survives a real
`filter_manifest_to_animated` pass) and `is_default=False`/omitted (attribute absent, matching every
existing test's current expectation exactly).

### 12.5 Gap B — the zero-camera bootstrap case

Because cameras live only in master, "zero candidates after Gap A's exclusion" can only happen when
**no camera has ever been created anywhere in this sequence** — the very first shot created before
anyone has called `add_camera`. **Resolution: (b), a loud explicit warning naming the shot and the
sequence — not a silent no-op, and not a hard raise** (a shot with no cameras yet in a brand-new
sequence is not `add_shot_clip`'s fault, and shot-clip creation must still succeed). No on-disk
marker is stamped for this case: refinement 4's migration pass (§12.6) uses the **identical** gate
check (`get_active_take(...) is not None`), so it will pick this exact shot back up automatically
the first time it runs after any camera exists anywhere in the sequence — the trace lives in the
gate check's own semantics, not in a separate bookkeeping attribute that could itself drift out of
sync.

```python
print(
    f"WARNING: maybe_default_promote_camera: sequence {ctx.scope!r} has NO camera "
    f"anywhere yet -- shot {shot_name!r} created with NO cam_{ctx.scope} opinion. Run "
    f"stagelib.backfill_default_camera_promotions once at least one camera exists "
    f"in this sequence."
)
```

This matches this codebase's own existing warning idiom (`print(...)`, not `logging`) — see
`update_master_clips.py`'s "Warning: no layout versions found..." and
`promote_camera_to_scene.py`'s own out-of-range sanity warning.

### 12.6 The new shared helper — `animlib/_default_camera_promotion.py`

Underscore-prefixed, non-dispatchable — same convention as `_take_family_utils.py`,
`_manifest_utils.py`, `_camera_xform_classify.py`. Both `add_shot_clip` (per-shot, at creation time)
and `backfill_default_camera_promotions` (sequence-wide, one-time migration, §12.8) call this
**exact same function**, so the two entry points can never drift into different gate/selection
logic.

```python
# animlib/_default_camera_promotion.py
def maybe_default_promote_camera(stage_path: str, layout_layer_path: str,
                                 shot_name: str,
                                 shot_start: float, shot_end: float) -> str | None:
    """
    If this shot's cam_<scope> has NO active take yet (default or real),
    default-promote the first camera found on this shot's composed stage
    (excluding cam_<scope> itself) as cam_<scope>'s initial take, via the
    exact same promote_camera_to_scene atomic a director's explicit
    promotion uses, with is_default=True.

    No-op (returns None), gate-checked via get_active_take, if cam_<scope>
    already has ANY active take (default or director-approved) -- refinement
    2. Logs a loud warning and returns None (no raise) if this shot's
    composed stage has no camera other than cam_<scope> itself -- Gap B,
    the sequence's-first-shot-ever bootstrap case.

    Args:
        stage_path:        Shot's root (composed) stage .usda -- create_shot's
                           own return value; sublayers lay + master, so
                           EVERY camera ever created in the sequence is
                           visible here (cameras always live in master).
        layout_layer_path: Shot's layout (`lay`) layer .usda.
        shot_name:         Used only for the Gap-B warning message.
        shot_start, shot_end: Passed straight through to
                           promote_camera_to_scene (shot's LOCAL frame range).

    Returns:
        The created take's absolute path if a default promotion ran, else
        None (gated no-op or Gap-B bootstrap case).
    """
    from ..config import get_context
    from ..querylib.list_cameras_on_stage import list_cameras_on_stage
    from .get_active_take import get_active_take
    from .promote_camera_to_scene import promote_camera_to_scene

    ctx = get_context()
    cam_prim_path = f"/world/{ctx.scope}/cameras/cam_{ctx.scope}"

    if get_active_take(layout_layer_path, cam_prim_path) is not None:
        return None  # refinement 2: some take (default or real) already active.

    candidates = [p for p in list_cameras_on_stage(stage_path) if p != cam_prim_path]
    if not candidates:
        print(
            f"WARNING: maybe_default_promote_camera: sequence {ctx.scope!r} has NO "
            f"camera anywhere yet -- shot {shot_name!r} created with NO cam_{ctx.scope} "
            f"opinion. Run stagelib.backfill_default_camera_promotions once at least "
            f"one camera exists in this sequence."
        )
        return None

    source_prim_path = candidates[0]  # refinement 1: deterministic, path-string order.

    return promote_camera_to_scene(
        stage_path, layout_layer_path, source_prim_path,
        shot_start, shot_end, prefix="promoted", is_default=True,
    )
```

**No fallback-to-next-candidate loop if `promote_camera_to_scene` raises "nothing promotable" on
`candidates[0]`.** Checked `add_camera.py` (the ONLY way a normal Theatre camera is ever created):
every camera it defines always authors `focalLength`/`horizontalAperture`/`verticalAperture`/
`projection` intrinsics AND a `translate`+`orient` xform pair at creation time — `promote_camera_to_
scene`'s "nothing promotable" raise is realistically unreachable for any camera created through this
pipeline's own path. If it is ever hit (a hand-crafted or corrupted prim), letting the `RuntimeError`
propagate out of `add_shot_clip` — blocking that shot's clip registration outright — is the correct
behavior: a malformed camera in master is a real data problem that should block loudly, not be
silently routed around by trying an arbitrary different camera.

**Cross-package edge (ADR-6):** `add_shot_clip.py` (`stagelib`) importing this helper (`animlib`) is
a new dependency direction for this codebase. Checked: `animlib` already imports `stagelib`
extensively (`promote_camera_to_scene.py` imports `stagelib._manifest_utils`,
`stagelib.create_or_open_layer`, `stagelib.flatten_stage_for_clip`); nothing in `stagelib` is
imported back by this new helper or by `promote_camera_to_scene.py` — no cycle. `add_shot_clip.py`
already imports `pxr` eagerly at its own module top today (pre-existing, unrelated to this change),
so transitively pulling in `promote_camera_to_scene.py`'s own eager `pxr` import via this new helper
introduces no new violation of CLAUDE.md's lazy-import rule beyond what already ships.

### 12.7 Gap C — exact modified `add_shot_clip.py` call sequence

**Resolution: the gate-check-and-attempt runs once, right after `layout_path` is validated to
exist, strictly BEFORE `add_shot_clip`'s own existing `flatten_stage_for_clip(str(layout_path))`
call.** `add_shot_clip`'s own flatten is left in place, unmoved, immediately after the new call —
**not removed, not conditionalized.**

**On the "redundant flatten" question — accepted, deliberately, not routed around.** When default-
promotion actually fires, `promote_camera_to_scene`'s own step-9 trailing flatten (§4.9) already
flattens `layout_layer_path` (== `str(layout_path)`) before returning; `add_shot_clip`'s subsequent
flatten of the same file is then a second, redundant-but-idempotent flatten in that one branch only.
Two alternatives were considered and rejected:

- Return `flat_path` from `promote_camera_to_scene` instead of `take_path` so `add_shot_clip` could
  skip its own flatten — rejected: changes an already-shipped, already-tested return contract for a
  caller-side convenience, and existing callers/tests depend on `take_path`.
- Have `add_shot_clip` independently compute the flat path via `flatten_stage_for_clip`'s own
  internal naming formula (`shot_dir/clip/{seq}_{shot}_clip.usda`) instead of calling it — rejected:
  duplicates path-construction logic across two files with no enforced sync; if
  `flatten_stage_for_clip`'s naming scheme ever changes, `add_shot_clip`'s copy silently goes stale.
  Exactly the kind of duplicated-assumption drift `_camera_xform_classify.py`'s own docstring
  already names as a real, previously-materialized risk in this codebase (§ "Post-implementation
  fixes" in the ledger).

A cheap, idempotent, extra flatten call in the one branch where default-promotion fires is strictly
safer than either alternative, and matches this codebase's own explicit stance
(`update_master_clips.py`: `# Flatten (always - cheap, guarantees freshness)`).

**Exact diff:**

```python
# stagelib/add_shot_clip.py — new import, alongside the existing ones:
from ..animlib._default_camera_promotion import maybe_default_promote_camera
```

```python
    layout_path = lay_file_pth / version / f"{seq_name}_{shot_name}_lay_{version}.usda"
    if not layout_path.exists():
        raise RuntimeError(f"add_shot_clip: layout missing: {layout_path}")

    # Cross-shot camera-promotion bootstrap (design doc §12): guarantee this
    # shot's clip carries SOME cam_<scope> opinion before it is ever
    # registered into the union-of-all-clips manifest, so a sibling shot
    # that later promotes a real camera can never leave THIS shot's
    # cam_<scope> unresolved (None) on the composed scene stage. No-op if
    # this shot already has an active cam_<scope> take (default or
    # director-approved) -- see maybe_default_promote_camera's own
    # docstring for the exact gate. Must run BEFORE the flatten immediately
    # below: default-promotion authors new content into layout_path that
    # this flatten needs to pick up.
    maybe_default_promote_camera(sht_file, str(layout_path), shot_name,
                                 shot_start, shot_end)

    flat_path = Path(flatten_stage_for_clip(str(layout_path)))
```

Everything after this (the `rel_flat`/`new_asset_path` computation, the clips-metadata upsert, the
manifest regen, `tmp_stage.GetRootLayer().Save()`) is **completely unchanged** — `flat_path` already
reflects whatever `layout_path` now contains (default-promoted camera or not) because the new call
sits before the flatten that produces it.

`sht_file` is confirmed (read `stagelib/create_shot.py` in full) to be exactly the right
`stage_path` argument: `create_shot` sublayers `lay_path` at index 0 (strongest) and `master_path`
at index -1 (weakest) under `sht_path`, so `sht_file` is the shot's own composed root stage —
identical in shape to what `promote_camera_to_scene`'s own `stage_path` contract already expects,
and it is exactly the stage on which every camera ever created in the sequence (master-resident) is
visible for `list_cameras_on_stage` to enumerate.

**Re-registration safety, checked, not assumed:** `add_shot_clip` is re-runnable for an existing
shot (its own asset-path upsert logic — "Same flat path -> replace, else append" — proves this).
`create_shot` is idempotent (`create_or_open_layer` + `add_sublayer`'s own "exact entry already
present" check never clears `lay_path`'s other sublayers), so re-running `add_shot_clip` for a shot
that already has a real or default promotion does not wipe it — and the gate check
(`get_active_take`) correctly no-ops in that case regardless. This is exactly the scenario
refinement 2 exists to protect, not a hypothetical.

### 12.8 Refinement 4 — one-time migration: `stagelib/backfill_default_camera_promotions.py`

Dispatchable, new. Parameterized identically to `update_master_clips` (`proj_root, proj, seq_name,
shots`) — the same `shots` list shape the C++ caller already assembles for that function (dicts with
at least `"path"`, `"name"`, `"master_start"`, `"shot_start"`, `"shot_end"`), so no new
shot-enumeration convention is invented.

```python
# stagelib/backfill_default_camera_promotions.py
def backfill_default_camera_promotions(proj_root: str, proj: str, seq_name: str,
                                       shots: list) -> list[str]:
    """
    One-time, manually-invoked migration: for every shot in `shots` whose own
    clip/layout lacks ANY cam_<scope> opinion (same gate
    maybe_default_promote_camera uses), run the identical default-promotion
    logic clip-creation now runs automatically for NEW shots. Existing shots
    created before this fix landed never got that automatic call; this is
    the backfill for them.

    NOT wired into any recurring/automatic trigger -- a manually-invoked,
    one-time operational tool, per the brief's explicit scoping. Safe to
    re-run: shots that already have an opinion (default or real) are skipped
    via the same gate, so a second run touches nothing and is a no-op.

    Regenerates the scene-wide manifest/clips metadata via
    stagelib.update_master_clips afterward, ONLY if at least one shot was
    actually backfilled -- a no-op run leaves the scene files untouched.

    Args:
        proj_root, proj, seq_name, shots: identical shape/contract to
            update_master_clips.

    Returns:
        List of shot names that were actually backfilled (empty if none
        needed it).
    """
    from pathlib import Path
    from ..animlib._default_camera_promotion import maybe_default_promote_camera
    from ..utils.version_utils import get_latest_version
    from .update_master_clips import update_master_clips

    backfilled: list[str] = []

    for shot in shots:
        raw_path = shot["path"].strip('"')
        shot_root = Path(raw_path)
        shot_dir = shot_root.parent
        lay_base = shot_dir / "lay" / "layout"
        version = get_latest_version(lay_base)
        if not version:
            print(f"backfill_default_camera_promotions: no layout versions found in "
                  f"{lay_base} for shot {shot['name']}, skipping")
            continue
        layout_path = lay_base / version / f"{seq_name}_{shot['name']}_lay_{version}.usda"
        if not layout_path.exists():
            print(f"backfill_default_camera_promotions: layout missing: {layout_path}, "
                  f"skipping shot {shot['name']}")
            continue

        result = maybe_default_promote_camera(
            str(shot_root), str(layout_path), shot["name"],
            float(shot["shot_start"]), float(shot["shot_end"]),
        )
        if result is not None:
            backfilled.append(shot["name"])

    if backfilled:
        update_master_clips(proj_root, proj, seq_name, shots)

    return backfilled
```

**Manifest regen: yes, via `update_master_clips`, conditionally.** New take content (a newly-authored
promotion + a re-flattened clip) needs the scene-wide manifest/clips metadata to pick it up — the
same function `add_shot_clip` itself defers to for full-sequence regen. Gated on `backfilled` being
non-empty purely to avoid an unnecessary full-sequence rewrite on a no-op run; `update_master_clips`
would be harmless to call unconditionally too (it is itself idempotent/always-safe per its own
"cheap, guarantees freshness" convention), so this gate is an optimization, not a correctness
requirement.

**Out of scope, explicitly, per the brief:** no recurring trigger, no cron, no hook into any other
command. This is invoked by an operator, once, after this fix lands, against sequences that already
have shots.

### 12.9 Amended command surface (supersedes §9 for these three items)

| Command | Module | Dispatchable | Signature (abridged) |
|---|---|---|---|
| `promote_camera_to_scene` (amended) | `animlib/promote_camera_to_scene.py` | Yes | `(stage_path, layout_layer_path, source_prim_path, shot_start, shot_end, master_path=None, prefix="promoted", is_default: bool = False) -> str` |
| `list_cameras_on_stage` (new) | `querylib/list_cameras_on_stage.py` | Yes | `(stage_path: str) -> list[str]` |
| `backfill_default_camera_promotions` (new) | `stagelib/backfill_default_camera_promotions.py` | Yes | `(proj_root: str, proj: str, seq_name: str, shots: list) -> list[str]` |
| `maybe_default_promote_camera` (new, private) | `animlib/_default_camera_promotion.py` | No (`_`-prefixed) | `(stage_path, layout_layer_path, shot_name, shot_start, shot_end) -> str \| None` |
| `add_shot_clip` (amended — one new call, no signature change) | `stagelib/add_shot_clip.py` | Yes | unchanged: `(scene_root_path, shot_name, master_start, shot_start, shot_end) -> str` |

### 12.10 Build plan addendum (for the orchestrator — appends to §11, does not replace it)

1. **Phase 9 — `promote_camera_to_scene` amendment + `list_cameras_on_stage` +
   `_default_camera_promotion` + `add_shot_clip` hook** (`python-engineer`): §12.1–§12.7. One PR,
   these four are load-bearing on each other. Depends on nothing new (all Phase-1/3 machinery this
   reuses already ships).
2. **Phase 10 — `backfill_default_camera_promotions`** (`python-engineer`): §12.8. Depends on
   Phase 9 (reuses `maybe_default_promote_camera` verbatim).
3. **Phase 11 — qa-engineer**: (a) regression on `test_promote_camera_to_scene.py` (14) and
   `test_scene_composition_fallthrough.py` (5) unmodified; (b) new tests for
   `is_default=True`/absent on the take's manifest-survival; (c) `add_shot_clip` integration test:
   create shot A with one pre-existing camera in master → assert A's clip carries a default
   `cam_<scope>` opinion, `theatre:promotedIsDefault=="true"`; then create shot B in the same
   sequence with NO camera created yet (Gap B) → assert the warning fires, B's clip has no
   `cam_<scope>` opinion, and does NOT crash; (d) re-run the §4.3-style composed-scene
   fallthrough test with this fix applied end-to-end (both shots via `add_shot_clip`, then
   `update_master_clips`) — **this is the actual close of the Phase-5 finding, gates sign-off**;
   (e) `backfill_default_camera_promotions` against a fixture sequence with pre-existing,
   never-promoted shots — assert idempotent on a second run.
4. **Phase 12 — code-reviewer checkpoint**: confirm the `promote_camera_to_scene` signature change
   is genuinely additive (grep every existing call site); confirm the new `stagelib` → `animlib`
   edge (ADR-6) introduces no cycle; confirm `add_shot_clip`'s accepted redundant-flatten tradeoff
   (§12.7) is implemented as specified, not "optimized" into one of the two rejected alternatives.
5. **Phase 13 — docs-writer**: note in `CLAUDE.md`'s Sequence Layer Layout section (or a new short
   subsection) that `cam_<scope>` is guaranteed to carry SOME opinion in every registered shot clip
   from shot-clip-creation time onward, and that `theatre:promotedIsDefault` distinguishes an
   auto-default from a director's approved pick.
