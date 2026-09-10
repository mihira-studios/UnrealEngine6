# ADR 45 — Scale is UE-basis on the agent surface, and the transform atomics must convert it

**Status:** **ACCEPTED — ratified by lead 2026-09-09.** All four items of the ratification checklist confirmed. A **genuine one-way door**: it adds a row to the
studio's agent-surface coordinate contract and changes the meaning of a value two shipped handlers
already return. **Blocks** `43`'s W7/W8 (the sweep's entire scale half) and should land before them.
**Context version:** OpenUSD 26.03, `theatre_py` at `C:\dev\python\theatre_py`. Every source claim below
was verified by direct read on 2026-09-09.

**One-line summary:** `set_prim_transform` and `get_prim_transform` pass per-axis scale triples across
the UE↔USD boundary **without the basis permutation they apply to every other spatial quantity**. It is
latent today because nothing has ever passed a scale. The blockout sweep is the first consumer, so the
sweep would be the feature that ships it.

---

## Context

CLAUDE.md's *Agent Surface — UE Coords Contract* is a hard architectural commitment: every value
crossing the `theatre_dispatch` boundary is in UE conventions, and conversion happens at handler
entry/exit via `theatre_py/python/utils/usd_conversion_utils.py`. The table enumerates locations,
rotations, directions, distances, lens values, AABBs and yaw/pitch.

**It has no row for scale.** And the code behaves accordingly.

`primlib/set_prim_transform.py`, both authoring branches:

```python
:63    new_xform.SetScale(Gf.Vec3d(*scale) if scale is not None else current_xform.GetScale())
:94    op.Set(Gf.Vec3f(*scale))
```

with the docstring at `:37` stating the reasoning explicitly:

> `scale: [sx, sy, sz]. Scale is dimensionless — passed through.`

`primlib/get_prim_transform.py` has the mirror-image behaviour:

```python
:51    result["scale"] = [v[0], v[1], v[2]]          # raw USD components off xformOp:scale
:77    result["scale"] = [s_vec[0], s_vec[1], s_vec[2]]   # raw components off a decomposed matrix
```

while translate and rotate in the **same functions** are converted with `ue_loc_to_usd` /
`ue_rot_to_usd_world` / `ue_rot_to_usd_cam`.

### Why "dimensionless" is true and irrelevant

"Dimensionless" answers a question nobody asked. The UE↔USD conversion is not a unit change, it is a
**basis permutation**. `usd_conversion_utils.py:24-30`:

```python
def ue_loc_to_usd(location, stage):
    s = UsdGeom.GetStageMetersPerUnit(stage) * 100.0
    x, y, z = location[0], location[1], location[2]
    if UsdGeom.GetStageUpAxis(stage) == UsdGeom.Tokens.y:
        return Gf.Vec3f(x / s, z / s, y / s)      # UE (x,y,z) -> USD (x,z,y)
    return Gf.Vec3f(x / s, -y / s, z / s)
```

The `/ s` is the unit change. The **`(x, z, y)` reordering is the basis change**, and it is present in
every helper in the file (`ue_dir_to_usd:43-47`, `_remap_ue_to_usd:92-98`) including the ones that do no
unit scaling at all.

A per-axis scale triple is **indexed by axis**. Under a change of basis it transforms by the same
permutation as any other axis-indexed quantity. Theatre's stages are Y-up
(CLAUDE.md's stage convention; `metersPerUnit 1.0`), so:

| Intent | UE triple | Correct USD triple | What is authored today |
|---|---|---|---|
| A pillar: 3× tall | `[0.4, 0.4, 3.0]` (3× along UE **+Z = up**) | `(0.4, 3.0, 0.4)` (3× along USD **+Y = up**) | `(0.4, 0.4, 3.0)` — 3× along USD **+Z**, i.e. **3× along UE +Y, depth** |

**The pillar comes out lying on its side, at the right size, with no error anywhere.** This is a textbook
silently-wrong-output case: it composes, it renders, it looks like geometry.

Sign flips do not matter (`|−1| = 1`), so the Z-up branch is a no-op and only the Y-up permutation is at
stake — which is every Theatre stage.

### Why nothing has broken

A repo-wide grep of `theatre_py` finds **exactly one** caller of `set_prim_transform`
(`add_asset.py:54`) and it passes `location` only. Nothing in the codebase has ever passed `scale`
across this boundary. And because `get_prim_transform` has the *same* error in the opposite direction, a
`get → set` round trip is self-consistent — the two errors cancel, which is why nobody has noticed.

The blockout sweep breaks that symmetry. Brief 42 D6 is entirely about scale: reading a placeholder's
authored scale, deciding a policy, computing a corrective factor, writing one back. `utils/scene_snapshot.py:354`
also already surfaces non-unit scales from `get_prim_transform` into the snapshot an agent reads, so the
value is **already on the agent surface, already wrong**, and merely unexercised.

---

## Decision

**D1 — Scale is a UE-basis triple on the agent surface.** Add a row to CLAUDE.md's coordinate contract:

| Quantity | UE convention on the agent surface |
|---|---|
| Scale | `[sx, sy, sz]`, dimensionless, indexed in the **UE basis** (x fwd, y right, z up) |

**D2 — Add the conversion pair, and name it in the same family as the others.** In
`utils/usd_conversion_utils.py`:

```python
def ue_scale_to_usd(scale, stage):
    """UE-basis per-axis scale -> USD-basis. Basis PERMUTATION only; no unit
    scaling (scale is dimensionless) and no sign handling (|-1| == 1)."""
    if UsdGeom.GetStageUpAxis(stage) == UsdGeom.Tokens.y:
        return Gf.Vec3f(scale[0], scale[2], scale[1])     # UE (x,y,z) -> USD (x,z,y)
    return Gf.Vec3f(scale[0], scale[1], scale[2])         # Z-up: identity (sign flip is |.|-invariant)


def usd_scale_to_ue(usd_scale, stage):
    """Inverse. The Y-up permutation is its own inverse."""
    if UsdGeom.GetStageUpAxis(stage) == UsdGeom.Tokens.y:
        return [usd_scale[0], usd_scale[2], usd_scale[1]]
    return [usd_scale[0], usd_scale[1], usd_scale[2]]
```

**D3 — Fix both atomics, together, in one change.** `set_prim_transform` (both the matrix-decompose
branch at `:53-66` and the discrete-op branch at `:88-94`) converts on the way in;
`get_prim_transform` (`:51` and `:77`) converts on the way out. **They must land in the same commit**,
because either one alone breaks the round-trip symmetry that is currently masking the defect and would
produce a *new* live bug in `scene_snapshot`.

**D4 — Replace the misleading docstring.** `"Scale is dimensionless — passed through"` is the sentence
that made this look intentional. It is replaced with a statement of why dimensionlessness does not
exempt a quantity from a basis permutation, so nobody re-derives the same wrong conclusion.

**D5 — Non-uniformity detection is explicitly basis-free and stays that way.** The ratio
`max(s)/min(s)` is invariant under permutation, so brief D6's flagging logic is correct in either basis.
This is recorded as a deliberate robustness property, **not** as a reason to skip D3: the *reported* and
*written* triples are basis-dependent even though the *flag* is not.

---

## Alternatives considered

| Option | Verdict |
|---|---|
| **Do nothing; the round trip is self-consistent** | Rejected. It is only consistent for `get → set`. Any comparison of a returned scale against a UE-basis expectation — which is exactly what brief D6's fit-to-volume computation does against a `theatre:blockoutSize` in UE cm — is wrong, and wrong in a way that renders |
| **Convert only inside the blockout sweep; leave the atomics alone** | Rejected, and this is the tempting one. It would leave two contradictory scale conventions in one library, make `get_prim_transform`'s `scale` field mean something different from every other field it returns, and guarantee the next handler that touches scale gets it wrong. It also does not fix `scene_snapshot.py:354`, which is already publishing an unconverted triple to the agent |
| **Declare scale to be USD-basis on the agent surface and document that** | Rejected. It contradicts CLAUDE.md's stated hard commitment ("*every* value crossing the boundary is in UE conventions") for one field, and it would require agents — which per `feedback_no_raw_quats_to_agents` already struggle with basis reasoning — to hold two bases at once |
| **Make scale a scalar on the agent surface** | Rejected. Brief D6's whole non-uniform-detection requirement needs the three components |

---

## Why one-way

Three reasons, in strength order:

1. **It is a public contract.** CLAUDE.md's coordinate table is the studio's agent-surface commitment.
   Adding a row is cheap; *changing* it later means auditing every handler and every agent prompt
   written against it.
2. **It changes the meaning of a value two shipped handlers already return.** `get_prim_transform`'s
   `scale` field and, through it, `utils/scene_snapshot.py:354`'s snapshot output are consumed by the
   agent. Anything that has reasoned about a non-unit scale from a snapshot reasoned about a
   USD-basis triple labelled as UE.
3. **The generated tool surface moves with it.** `theatre_tools.json` and `theatre_api.pyi` are
   regenerated on import and committed, so the change shows as a diff in the agent's function-calling
   spec — the correct behaviour, and the reason it must be a deliberate, ratified change rather than a
   quiet fix folded into a feature.

---

## Consequences

- **Blast radius is small today and grows monotonically.** One caller of `set_prim_transform`, passing
  no scale; one consumer of `get_prim_transform`'s scale field (`scene_snapshot.py:354`, which drops
  unit scales via `_is_unit_scale` at `:311` and therefore only ever emitted the value for prims an
  artist had already scaled). **Every day this is not fixed, the surface it can be wrong on gets
  bigger.** Fixing it now costs two functions; fixing it after the sweep ships costs an audit.
- **Required test, and it must not be a round-trip test.** A `get → set → get` test passes against the
  broken implementation — that is precisely the symmetry that hid this. The test must assert against
  **USD ground truth**: author `scale=[1, 1, 3]` (UE) on a prim in a **Y-up** stage, then read
  `xformOp:scale` off the layer with raw `pxr` and assert `(1, 3, 1)`. Name:
  `test_ue_scale_authored_in_usd_basis`. A second case must cover the **matrix branch** (prim carrying a
  combined `xformOp:transform`, decomposed via `Gf.Transform`), because `set_prim_transform` has two
  independent scale paths and only one of them is exercised by a prim with discrete ops.
- **`add_asset` is unaffected** — it passes translate only.
- **Camera paths are unaffected** — `animlib/_camera_xform_classify.py:169-191` refuses any non-identity
  scale outright on camera sources, so no camera path carries a scale to convert.
- **CLAUDE.md, `theatre_api.pyi` and `theatre_tools.json` all need regenerating** (doc 43, W14).
- **Once ratified, brief 42 D6 is buildable.** Until then, any sweep code that reads or writes a scale
  is building on a value whose basis is undefined.

---

## Ratification checklist

1. Accept that scale joins the agent-surface coordinate contract as a **UE-basis** triple.
2. Accept that `get_prim_transform`'s `scale` field changes meaning for existing consumers — in
   practice `utils/scene_snapshot.py:354` and any agent reasoning off a snapshot.
3. Confirm the fix lands as **one change covering both atomics**, gated on
   `test_ue_scale_authored_in_usd_basis` (ground-truth, not round-trip) plus its matrix-branch case.
4. Confirm this lands **before** doc 43's W7/W8 (the sweep's scale half).

---

## Ratification record

**Ratified by the lead, 2026-09-09.** All four checklist items confirmed:

1. Scale joins the agent-surface coordinate contract as a **UE-basis triple**. ✓
2. `get_prim_transform`'s `scale` field changes meaning for existing consumers
   (`utils/scene_snapshot.py:354`). ✓
3. The fix lands as **one change covering both atomics**, gated on
   `test_ue_scale_authored_in_usd_basis` — **ground-truth, not round-trip** — plus its matrix-branch
   case. ✓
4. It lands **before** doc 43's W7/W8. ✓

**Amendment to "Why one-way" (added at ratification).** Reason 2 overstates the cost. There is **no data
migration**: USD layers store USD-basis scale, which is ground truth and unaffected by this change. The
defect and the fix both live entirely at the `theatre_dispatch` boundary, so the *code* change is fully
revertible. Only two things are genuinely one-way — the CLAUDE.md contract row, and the regenerated
`theatre_tools.json` / `theatre_api.pyi` that agents are prompted against.
