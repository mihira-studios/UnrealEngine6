# CHECKPOINT — prim-animation-requirements

**Date:** 2026-09-22
**Branch:** TTR-561-Character-Animation
**Status:** CODE WRITTEN, PYTHON TESTED GREEN, **C++ UNBUILT — lead owns the build and visual QA**

## Goal

`save_animation` worked for cameras only. Make it work for cameras AND ordinary Xformable
prims (props, characters), with minimal changes at the C++ and Python call sites.

Scope grew once two latent defects surfaced (below). Lead approved the widened scope.

---

## What shipped

### 1. Camera/xform detection moved into Python

Was going to be a C++ argument; lead pushed back, correctly. Three reasons it is better in Python:

- `UTheatreStatics::IsCameraPrim` (`TheatreStatics.cpp:829`) is ALREADY `UsdPrim.IsA(TEXT("Camera"))`
  — a schema check, not a path heuristic. Passing it over the bridge ships the same predicate twice.
- 17 existing Python handlers already do `prim.IsA(UsdGeom.Camera)` (`set_prim_transform`,
  `get_prim_transform`, `set_prim_lookat`, `scene_snapshot`, `list_cameras_on_stage`, …).
  A flag would have made `save_animation` the outlier.
- `get_stage` (`utils/usd_utils.py:8-11`) checks `UsdUtils.StageCache` FIRST, so when the editor
  holds the stage Python gets the same live in-memory Stage object the `AUsdStageActor` has —
  not a stale disk read. The split-brain risk does not exist on the editor path.

**HARD CONSTRAINT — detect against `stage_path`, never the layout layer or the take file.**
`set_camera_intrinsics_on_layer.py:36-38`: a take file authored by `build_prim_hierarchy_over` is
`over`-only in its own layer stack, so `Usd.Stage.Open` on it never resolves a `def` and
`prim.IsA(UsdGeom.Camera)` returns **False for a real camera**. Detecting there would author a
camera with the world rotation convention, silently.

**New precondition:** the prim must exist on `stage_path`. The old code never read the prim, so
`tests/test_save_animation.py` passed with no camera prim in its fixture — an accident. Fixture fixed.

### 2. DEFECT A — `xformOpOrder` silently deleted a prim's scale

`save_animation` unconditionally authored `set_xform_op_order(..., ["xformOp:translate",
"xformOp:orient"])`. `xformOpOrder` is a uniform attribute resolved strongest-layer-wins —
**REPLACED, never merged** — and the take is sublayered at index 0 of `lay`, the strongest opinion.
So that literal did not "declare the two ops we wrote"; it DELETED every other op from the composed
transform.

Invisible on a camera (`add_camera` authors exactly those two, cameras carry no scale). On a prop
it is silent and total: a pillar placed at `[0.4, 0.4, 3.0]` snaps to unit scale the instant a take
is saved onto it, nothing raised anywhere.

Same defect class `_xform_authoring.apply_trs_on_layer` already documents ("reading layer-locally
would … author a SHORTER xformOpOrder"). That function reads the COMPOSED prim to dodge it.

### 3. DEFECT B — the first fix was built backwards (lead caught this)

First attempt treated a combined `xformOp:transform` as an exotic state and RAISED on it.
Wrong: `_camera_xform_classify.py:12-16` records that the UE gizmo write-back produces exactly
that shape and `set_prim_transform` **never reverts to separate ops once a matrix exists**. So
the matrix is the STEADY STATE, not an edge case — every prim a user has nudged. Raising on a
take-save path throws away a performance the operator just recorded.

The guard was also junk. Measured against real shapes:

| Matrix shape | `Gf.Transform` decompose round-trip |
|---|---|
| `S·R·T` (UE gizmo write-back) | exact |
| `R·S·T` (shear) | **FAILS** (maxerr 1.84) — legitimate shape |
| parent-scale baked `S·R·S2·T` | **FAILS** (maxerr 0.31) — legitimate shape |
| explicit shear `M[1][0]=0.7` | **passes, reports scale (1,1,1)** — false negative |

It fired on two legitimate shapes and silently passed an actual shear.

### 4. The replacement — never decompose scale

`primlib/_xform_op_order_plan.py` retargets ONLY rotation and translation, carrying everything
else through as a matrix:

```
L0 = linear part of local transform
R0 = L0.GetOrthonormalized()        # pure rotation
K  = L0 · R0⁻¹                      # scale + shear + mirror, NEVER inspected
L_frame = K · R_new(frame)
```

Measured: exact for UE gizmo matrices; ≤1e-9 for shear, parent-baked scale, and **negative
(mirrored) scale**. One input it cannot survive: a **singular linear part** (zero scale on an
axis, det≈0) which blows up to ~1e+77. That is the sole remaining raise, and such a prim has no
visible geometry.

**Decision table — one raise total:**

| Prim's current local xform | Mode | `xformOpOrder` authored |
|---|---|---|
| no ops, or only bare translate/rotate | ops | `[translate, orient]` — *identical to today* |
| bare translate/rotate + bare `scale` | ops | `[translate, orient, scale]` (scale resolves from the weaker layer) |
| matrix op, `K ≈ identity` | ops | `[translate, orient]` — *identical to today*; covers EVERY camera and every gizmo-moved-but-unscaled prop |
| matrix op with real scale/shear | matrix | `[xformOp:transform]` |
| suffixed ops (`:pivot`, `:rotateAxis`) or unknown ops | matrix | `[xformOp:transform]` (a lone matrix op supersedes the whole stack) |
| `abs(det(L0)) < 1e-12` | — | **raise** (degenerate prim) |

Row 3 is deliberate: it keeps the shipped camera path byte-identical rather than switching cameras
to a matrix track downstream readers have never seen.

`mark_manifest_override` is now stamped on `xformOpOrder` (uniform → cannot carry time samples →
`filter_manifest_to_animated` would strip it from the clip manifest and the order would fall back
to master's). Harmless when the order was always `[translate, orient]`; not harmless now that it
carries real information. Mirrors `set_static_xform_on_layer`.

### 5. Animated camera intrinsics — a gap that was actively losing data

`TheatreCameraConsole/Private/Contexts/FCameraLiveOperationContext.cpp` drives, per tick, on the
live actor: `SetCurrentFocalLength` (L388) and `Filmback.SensorHorizontal/VerticalOffset`
(L404, L410). `FTransformInfo` carried only `Location`, `Rotation`, `FocusDistance` — so an
operator's zoom or lens shift during a take was captured nowhere, written nowhere, and raised
nothing. The take played back the move at whatever focal length the camera held when loaded.

`TheatreVCamTake.cpp:33-34` even copies `CurrentFocalLength`/`CurrentAperture` to the capture
proxy at setup, so the INITIAL value was deliberately preserved and its animation then discarded.

Also asymmetric: the DCC import path (`import_camera_animation._INTRINSIC_TYPE_NAMES`) already
keyed five intrinsics the live-capture path structurally could not.

**Now captured (6):** `focalLength`, `fStop`, `horizontalAperture`, `verticalAperture`,
`horizontalApertureOffset`, `verticalApertureOffset`.

**Constant tracks are suppressed.** A take flattens into a value clip, and an attribute present in
the clip RESOLVES FROM THE CLIP — shadowing master's static opinion for the life of the take. A
flat `focalLength` track would pin the lens to capture-time forever and silently defeat later
changes to master. Only tracks that actually vary are authored. `f_anim_data` (focusDistance) is
deliberately EXEMPT so the shipped camera path stays byte-identical.

---

## Files changed

**Python — `C:\dev\python\theatre_py\`**

| Path | Change |
|---|---|
| `python\primlib\_xform_op_order_plan.py` | **NEW** — `plan_take_xform` + `compose_retargeted_matrix`. Non-dispatchable. |
| `python\animlib\save_animation.py` | Rewritten — camera/xform split, ops-vs-matrix authoring, 6 intrinsics. |
| `tests\test_save_animation.py` | Fixture defines the camera prim; 3 new tests; `_TESTS` updated. |

**C++ — `C:\dev\UnrealEngine\Engine\Plugins\Theatre\`**

| Path | Change |
|---|---|
| `Source\Theatre\Public\TheatreStatics.h` | `TheatreJson::Val(TMap<FString,T>)`; `SaveAnimationForPrim` gains defaulted `FocusKeys` + `IntrinsicKeys`; declares `CaptureCineIntrinsics` / `BuildCameraIntrinsicTracks`; fwd-decls `UCineCameraComponent`, `FTransformInfo`. |
| `Source\Theatre\Private\TheatreStatics.cpp` | Both helpers defined; `IntrinsicKeys` appended to `Args`; `#include "TimelineObjects/TheatreSection.h"`. |
| `Source\Theatre\Public\TimelineObjects\TheatreSection.h` | `FTransformInfo` +6 `UPROPERTY` floats. |
| `Source\Theatre\Private\TimelineObjects\TheatreVCamTake.cpp` | Both capture sites → `CaptureCineIntrinsics`; save call passes intrinsic tracks. |
| `Source\Theatre\Private\TimelineObjects\TheatreCameraTake.cpp` | Same two changes. |

No new decoder was needed on the Python side: `theatre_dispatch._decode` (line 105) passes plain
dicts through key-for-key WITHOUT converting keys, which is why handlers already do `int(tc)`.
A nested `{"focalLength": {"1001": 32.0}}` decodes correctly as-is.

---

## Verification

- `tests/test_save_animation.py` — **6/6**. Three new tests pin the real bugs: `xformOp:scale`
  surviving in `xformOpOrder`; matrix mode preserving `K` to <1e-6 with translation exactly the
  converted input; intrinsics raising on a non-camera prim.
- **All 37 theatre_py suites pass**, incl. `test_camera_anim_take` 17/17 and
  `test_import_camera_animation` 16/16 — shipped camera paths intact.
- **C++ NOT BUILT.** Lead owns builds and visual QA.

---

## OPEN — needs the lead

1. **BUILD + visual QA.** Nothing C++ has been compiled.
2. **`theatre_tools.json` is stale** — `save_animation` gained `intrinsic_anim_data`. Deliberately
   NOT regenerated: the last regeneration moved it 88→94 tools, sweeping in unrelated drift.
   One `gen_theatre_api.generate()` when wanted.
3. **Aperture-offset SIGN IS UNVERIFIED.** `horizontalApertureOffset`/`verticalApertureOffset` ←
   `Filmback.SensorHorizontal/VerticalOffset`. Nothing in Theatre has ever authored these, so
   there is no reference behaviour. If a lens shift reads mirrored, that is the cause — one
   character. Needs a visual check, not a code read.
4. **New on-disk shape.** A prop with real scale/shear now gets an `xformOp:transform` track.
   Cameras and unscaled props are unchanged. Worth a look in the outliner on the first scaled-prop take.
5. **`FTransformInfo` is serialized** into saved shot data (`FTheatreTransformSectionBase::Transforms`).
   Additive with defaults so old saves load clean, but a downgrade past this change drops the six fields.

## Deliberately OUT of scope (lead ruling, 2026-09-22)

- `shutter:open`/`shutter:close`, `exposure`, `exposure:{iso,time,fStop,responsivity}` — UE has no
  per-frame shutter on `UCineCameraComponent` (motion blur is post-process) and exposure lives in
  post-process volumes. No 1:1 mapping; inventing one authors numbers a renderer will act on.
- `clippingRange` — **cannot be captured live.** `UCameraComponent` exposes only
  `CustomNearClippingPlane`; there is no per-camera far plane in UE. Still covered by
  `set_camera_intrinsics` (static) and `import_camera_animation` (DCC).
- `clippingPlanes`, `projection`, `visibility` — meaningless to animate or out of scope.

## Pre-existing, NOT touched

- **`primlib/set_static_xform_on_layer.py:88`** carries the same hardcoded
  `["xformOp:translate","xformOp:orient"]` literal and the same latent scale-drop. Safe today only
  because it is camera-only. Should adopt `plan_take_xform` — separate change, separate QA.
- **Takes dirs are keyed by LEAF PRIM NAME** (`{shot}/takes/{prim_name}/{prefix}`), shared by
  `list_takes_for_prim` and `create_anim_take`. Collision-free while only cameras were animated;
  `/world/sq01/prp/box` and `/world/sq01/chr/box` would now share a dir and `get_active_take` would
  return the wrong prim's take. Changing the layout would strand takes already on disk.

## Trap for the next person

**`m4[r][c] = v` on a `Gf.Matrix4d` is a SILENT NO-OP in the pxr Python binding** — `m4[r]` hands
back a `Vec4d` by value, so the write lands on a temporary and is discarded with no error. This
invalidated two full rounds of measurement before it was caught. Build matrices through the
`(Matrix3d, Vec3d)` constructor. Documented in `compose_retargeted_matrix`'s docstring.
