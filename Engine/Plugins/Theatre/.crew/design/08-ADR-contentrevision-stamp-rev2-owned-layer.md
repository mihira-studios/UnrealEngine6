# ADR 08 — `theatre:contentRevision` in Theatre-Owned Layers (Rev 2 of the B-Stamp Invalidation Contract)

**Status:** Proposed — awaiting lead ratification. **Supersedes** the *stamp-locus* and *read-predicate*
half of `07-ADR-contentrevision-stamp.md`; inherits the rest of ADR 07 + `06-invalidation-contract-bstamp.md`
verbatim (see "What ADR 07/06 still governs", below).
**Forcing ruling (user, 2026-07-24):** *the `theatre:contentRevision` stamp must live in
**Theatre-owned** layers (master/shot). DCC-published geometry crates — `*_base_arg_v###.usd` for
characters on `T:`, `*_geo_v###.usdc` for props/foliage on `P:`/`J:` — are **IMMUTABLE**; Theatre must
**not** author `customLayerData` (or anything) into them.* Rationale: publish immutability + a **sold
product must never mutate customer-published crates.**
**One-way door:** the new stamp shape/locus is a Theatre-authored schema commitment (studios' Theatre
project layers carry it; back-fill writes it). Ratify **R1** explicitly.
**Silently-stale-geometry one-way door:** the revised read predicate (**R2**) is paired with a
mandatory **code-reviewer gate** — a wrong predicate here ships plausible-but-wrong meshes.
**Context version:** UE 5.8 / USD 26.03 source build; all citations read on disk 2026-07-24 against the
**already-built** `Source/TheatreMeshTranslator/*` and `theatre_py/python/stagelib/_content_revision.py`.

---

## Context — why the ruling is not a mechanical find-and-replace

ADR 07 stamped the **points-bearing crate** (`customLayerData` on `*_geo_v###.usdc` /
`*_base_arg_v###.usd`). That made the token **co-located with the geometry**: the same file that holds
the points holds the token, so *any* change to that file's geometry, re-stamped, bumps the token —
guaranteed. The UE read was correspondingly simple (built, `TheatreGeomMeshTranslator.cpp:155-241`):
walk the **mesh prim's** `GetPrimStack()`, require **every** contributing layer to carry a token, and
compose those tokens into the memo key.

Moving the stamp off the crate breaks that co-location, and two source-verified facts make the break
non-trivial:

1. **The mesh prim's stack is crate-layers-only.** Theatre references *whole assets* on the **slot**
   Xform (`add_asset.py:44-47`: payload arc authored on `/world/{scope}/{type_dir}/{asset_id}`), and
   authors **no opinion on the mesh leaf**. For rigged characters the `_gpl_` payload wrapper is absent
   from composition entirely and the points come straight from the crate
   (`backfill_content_revision.py:9-18`). So `GetPrimStack(meshPrim)` frequently contains **no
   Theatre-owned layer at all** — the current "read a token off every stack layer" read would find no
   token and **disengage forever**. The read must move to a **walk-up to the governing slot**.

2. **The Theatre reference is FLOATING, not version-pinned.** `add_asset` references
   `get_asset_path(...)` = `T:/{proj}/publish/{type}/{cat}/{name}/{name}.usda` — the **asset wrapper**,
   which *internally* resolves the versioned crate. Re-publishing the wrapper to point at a newer crate
   version changes the composed geometry **without touching any Theatre-owned layer**. A token authored
   on a Theatre layer therefore reflects the crate **as of stamp time**; if the wrapper re-pins and the
   slot is not re-stamped, the token is **stale → silently-wrong geometry**. ADR 07's co-located token
   could not have this problem (it was recomputed from the very bytes it lived beside). This ADR's
   central job is to make that staleness **impossible to hit**, not merely unlikely.

**Design thesis of this ADR (the crux):** we do **not** *trust* that the reference is version-pinned —
we **verify it at read time, cheaply, with no geometry parse**, and **disengage** whenever we cannot
prove the composed geometry matches what the token was computed against. The stamp is restored to
co-location — but co-located with **the pin (the reference)**, not with the geometry. Changing the pin
means editing the Theatre-owned layer, which is exactly where the re-stamp belongs.

---

## Decision R1 — Stamp locus & shape: an **identity-bound token map** on the slot prim **[ONE-WAY DOOR]**

**Where.** Prim metadata **`customData["theatre:contentRevision"]`** on the **asset-slot prim**
`/world/{scope}/{type_dir}/{asset_id}`, authored in the **same Theatre-owned layer that authors the
slot's payload arc** (the master layer for `add_asset`; the shot layer for shot-scoped adds). This
co-locates the stamp with the *reference/pin* it describes — a re-pin and a re-stamp are one authoring
act on one layer.

- **`customData` (prim metadata), not a `custom string` attribute.** The existing `theatre:skelRootSuffix`
  uses a `custom string` attr *deliberately* — for stage-level attribute queryability by agents
  (`set_custom_string_attr.py:6-16`). `contentRevision`'s **only** consumer is the UE translator, and a
  map value would pollute the attribute surface and ride into flattened clips/manifests. `customData` is
  the idiomatic sidecar and stays out of the clip/manifest path. (This is the case the
  `set_custom_string_attr` note itself points to: "switch the bookkeeping keys back to `customData`.")

**Shape.** A dictionary binding **each resolved geo-crate layer's canonical identity → its
content token**:

```
slot.customData["theatre:contentRevision"] = {
    "<crate-realpath-normalized>": "gv1:<hex>",     // one entry per points-bearing crate the
    ...                                             // slot's payload resolves to at author time
}
```

- **Token value** = `compute_geo_token(crate_layer)` — **reused verbatim** from
  `stagelib/_content_revision.py` (SHA-256 over that crate layer's *own* Mesh geometry specs, excluding
  xform/material/bookkeeping; `gv1:` versioned). The algorithm, its exclusion set, and its
  over-include-on-doubt bias are **unchanged**; only the *authoring destination* moves.
- **Key** = the crate layer's **canonical identity** (see the identity contract below). This is the new
  ingredient: it lets the read *verify* which crate the token belongs to.

**Identity contract (the one fragile interface point — reviewer-gated).** WRITE (Python) and READ (UE)
**must** normalize crate identity identically, and **conservatively**:

- Identity = the crate `SdfLayer`'s **resolved real path** (`SdfLayer.realPath` / UE
  `SdfLayer::GetRealPath()`), normalized: absolute, forward-slashed, `normcase`/lower-cased on Windows.
- Match = **exact** equality of normalized real paths. Never match on the raw `identifier` (may be
  relative/anonymous/arg-bearing).
- If **either** side yields an empty/unresolved real path for a contributing layer → that layer is
  **not matchable → disengage** (slow-but-correct).
- **Bias:** a normalization loose enough to *false-match two different crates* is a **stale hit
  (critical)**; a normalization strict enough to *miss a true match* is only a lost speed-up
  (slow-but-correct). Tune strict. This asymmetry is a mandatory code-reviewer checklist item.

**Why one-way.** Studios' Theatre project layers will carry this `customData` shape; back-fill writes it
across existing sequences; the publish/assembly path authors it going forward. The key name, the
map shape, and the identity-normalization rule become a contract the tooling on both sides depends on.
Ratify deliberately.

*Rejected alternative — re-pin the Theatre reference to the versioned crate directly (drop the floating
wrapper), so the reference arc **is** the pin.* Cleaner in theory, but (a) it is a larger pipeline change
that discards whatever variant/purpose/entry configuration the `{name}.usda` wrapper carries, and (b) it
**still** stale-hits if a Theatre-side edit bumps the pin without re-stamping. Identity-verified reading
(R2) is safe under **both** floating and pinned references, so we do not require the pipeline change.
Explicit pinning remains a compatible future optimization (fewer disengagements), not a correctness
prerequisite.

---

## Decision R2 — UE read + revised predicate **[SAFETY INVARIANT B-1′ / B-3′]**

The built `TryBuildMemoKeyInputs` (`TheatreGeomMeshTranslator.cpp:155`) is **replaced** in its
*sourcing* only. It no longer reads a token off each mesh-prim-stack layer. Instead:

**Read algorithm (all steps are cheap Sdf/composition inspection — NO geometry parse):**

1. **Walk up** from the mesh prim via `GetParent()` to the **nearest ancestor prim carrying composed
   `customData["theatre:contentRevision"]`** — the *governing slot*. If none before `/world/{scope}` (or
   the pseudo-root) → **disengage**. Read the slot's stamp map `M = { crateRealPath → token }`.
2. Enumerate the mesh prim's `GetPrimStack()` layers `S` (deduped, composition-strength order — already
   done in the built code).
3. **Partition & validate every layer in `S`:**
   - If the layer's normalized real path is a **key in `M`** → it is a *recognized crate*; take its token
     from `M[realPath]` as a geo-revision component.
   - Else the layer is a *non-crate contributor*. It is admissible **only if it authors NO geometry
     attribute on the mesh leaf spec** — check the layer's `SdfPrimSpec` for this prim path and reject if
     it declares any geometry-relevant attribute (`points`, `faceVertexIndices`, `faceVertexCounts`,
     `normals`, `primvars:*`, subdivision/crease attrs — the **same** geometry classification the Python
     `_is_geometry_attr` uses, mirrored on the UE side). This is a cheap `SdfPrimSpec` property
     inspection, no parse. A non-crate layer that authors geometry the token never saw → **disengage**.
   - (Transform-only / material-only / metadata overrides on Theatre layers are thus tolerated — they do
     not change the hashed geometry. A Theatre `over` that authors mesh points does not, and correctly
     forces the real parse.)
4. **Dirty/anonymous gate (carried over from ADR 07 C4, already built, `:194`):** any layer in `S`
   dirty or anonymous → **disengage** (kills the live-edit staleness case a stamp cannot see).
5. **Coverage requirement:** the set of *recognized crates* found in `S` must be **non-empty**, and
   every geometry-authoring layer in `S` must be a recognized crate (guaranteed by step 3's reject). The
   geo-revision component = the recognized crates' `(normalizedRealPath, token)` pairs in canonical
   order — this drops straight into the existing `FTheatreGeomMeshMemoKeyInputs::GeoLayerRevisions`
   **with no struct change**.
6. If all pass → build the memo key exactly as today (R6) and proceed to `TryGet`. Any failure at any
   step → `Super::CreateAssets()`.

> **INVARIANT B-1′ (revised engagement).** The memo engages for a mesh prim **only if** a governing
> Theatre-owned slot ancestor carries a `theatre:contentRevision` map, **and every layer currently
> composing into that mesh prim's stack is either (a) a crate whose canonical identity is a key in that
> map — so its immutable geometry was hashed into the recorded token — or (b) a non-crate layer that
> authors no geometry on the mesh leaf**, **and** no contributing layer is dirty/anonymous, **and**
> every other memo-key component (R6) resolves. Any absence, identity mismatch, unrecognized
> geometry-authoring layer, dirtiness, or ambiguity → the stock slow path. **Absence is never
> "unchanged."**

**Safety invariant, in one sentence:** *the memo returns a cached mesh only when it can prove, from
composition metadata alone, that **every source of geometry currently composing into the mesh** is an
immutable crate whose content was hashed into the slot's token — so a crate-version change, an
unstamped geometry layer, or a live edit each necessarily fails the proof and forces the real parse.*

**B-3′ (non-Theatre / unstamped transparency) still holds, and more cheaply.** A non-Theatre stage has
no stamped slot ancestor → step 1 disengages on the **first** mesh prim → byte-identical to stock
`FUsdGeomMeshTranslator`. The mandatory non-Theatre-stage safety test (ADR 07 §10.2 / design-doc §6) is
unchanged and remains a merge blocker.

---

## Decision R3 — Version-pin precondition: **verified, not trusted** **[SAFETY INVARIANT V-1]**

> **PRECONDITION V-1.** Geometry composing into a Theatre-referenced mesh prim originates entirely from
> **immutable, version-identified crate layers** (`*_geo_v###.usdc` / `*_base_arg_v###.usd`).
> "Immutable" = a given crate **identity**'s geometry never changes in place; a content change is
> published under a **new** crate identity (a new version). The ruling asserts this as a publish-side
> guarantee; it is the **only** assumption the token's freshness rests on.

**Enforcement — the design does not rely on the reference being pinned; it detects when it is not.**
Because the stamp binds *crate-identity → token* (R1) and the read *requires the currently-resolved
crate identity to be a key in the stamp* (R2 step 3a), the failure modes resolve safely:

| Situation | What the read sees | Outcome |
|---|---|---|
| Reference pinned/stable, crate unchanged | resolved crate real path ∈ `M` | **HIT** (correct) |
| Floating wrapper re-pins to a **new** crate version | resolved crate real path ∉ `M`, and it authors geometry | **disengage → real parse** (safe) |
| Slot never re-stamped after a version bump | same as above, every drop | **permanent slow path** until re-stamp (safe, signals "re-stamp needed") |
| Reference is not version-pinned at all | first drop resolves *some* crate id ∉ `M` | **disengage** (safe) |

So a non-pinned / floating / drifted reference can **never** produce a stale hit — at worst it produces a
correct slow path. **A reference that is not version-pinned falls through to a real parse; it never
stale-hits.** That is the checkable behavior the deliverable asks for, and it is structural, not
vigilant.

**Residual trust (named honestly — this is the cost the ruling imposes).** The **one** case identity
verification cannot catch is an **in-place mutation of a crate that keeps its identity** (same version
filename, different bytes). That is precisely the immutability violation the ruling *forbids*, so it sits
outside the trust boundary — the same class of "publish discipline" ADR 07 already depended on. **But the
ruling has genuinely downgraded us here:** ADR 07's co-located token was recomputed *from* the crate's
own bytes, so a re-stamp of a mutated crate could not lag its content. With the token exiled to a Theatre
layer, catching a same-identity crate mutation now requires **actively re-stamping the slot** (re-running
back-fill over the Theatre stage). Until then, a same-identity mutation is invisible to the fast path.
The content token in the map therefore pulls **secondary** weight in this world (it only bites when the
slot is re-stamped); the **primary** correctness mechanism is crate-identity verification backed by the
immutability guarantee. This is the correct and unavoidable consequence of "do not touch the crate," and
it must be ratified with eyes open — not papered over. (Risk **R8**.)

---

## Decision R4 — When the token is computed & authored

**Forward-going (new assets, `add_asset`).** After `add_payload` sets the slot's payload arc, add a
stamp step to `add_asset`:

1. Resolve the crate layer(s) the payload composes to — the **same** `resolve_geo_layers` logic the
   back-fill already implements (`backfill_content_revision.py:82-107`: open the payload, traverse Mesh
   prims, collect the distinct points-bearing `SdfLayer`s in each mesh's `GetPrimStack`).
2. For each, `compute_geo_token(crate_layer)` (reused) and record
   `{ normalized_realpath(crate) : token }`.
3. Author that map into the slot prim's `customData["theatre:contentRevision"]` in the **master layer**
   (the same layer `add_asset` already authors the payload + `skelRootSuffix` into) via a new
   layer-direct atomic (sibling to `set_custom_string_attr`, e.g. `set_content_revision_map`). Do **not**
   save (matches `add_asset`'s "save prompt persists later" contract, `add_asset.py:18-19`).

Cost: one extra payload open per `add_asset` (add_asset already opens the Theatre stage; the crate open
is one-time at assembly). New assets are **born stamped**, so a version bump cannot land a mesh without
the slot's stamp being authored in the same assembly act — *provided* re-adds/re-pins go through this
path (publish-discipline invariant, unchanged in spirit from ADR 07 §7).

**`compute_geo_token` reconciliation.** Unchanged and reused. What is new is a small write-side helper on
the *slot* side (`set_content_revision_map` / a `merge_content_revision`-style map merge into prim
`customData`), because the existing `merge_content_revision`/`read_content_revision`
(`_content_revision.py:132-153`) target **layer** `customLayerData` with a **scalar** token. The token
*computation* does not fork; the *authoring destination and value shape* do.

---

## Decision R5 — Back-fill: **target changes from crates to Theatre stages** (scope change)

The built back-fill (`tools/backfill_content_revision.py`) walks **`T:/{proj}/publish`** and stamps
**crate `customLayerData`**. Under the ruling **that tool's write target is now forbidden.** Back-fill is
**re-scoped**:

- **Old:** walk the published catalog; `resolve_geo_layers` → stamp each crate's `customLayerData`.
- **New:** walk **Theatre-owned sequence stages** (master/shot layers under `sequences/{seq}/…`); for
  each **slot prim** (`/world/{scope}/{type_dir}/{asset_id}`), resolve its payload's crate layer(s)
  (reuse `resolve_geo_layers` — the *resolution* logic is intact), compute tokens, and author the
  `{ crateRealPath → token }` map into the slot's `customData` **in the Theatre-owned layer that owns
  the slot**, never into the crate.
- The `--apply` / `--i-understand-target` guardrail and the dry-run-by-default posture carry over. The
  tool's open `HOLD` (`backfill_content_revision.py:19-26`, "mesh-prim vs component-root read target")
  is **resolved by this ADR**: the read target is the **slot ancestor** (walk-up, R2 step 1), and the
  crate is **read-only** (identity + `compute_geo_token` only, never written). Update the tool's docstring
  and target resolver accordingly.
- **Idempotent / re-runnable / no-churn** properties are unchanged and still required (the map merge
  writes nothing when tokens+identities are unchanged). Back-fill remains **decoupled** from the UE
  build: the translator is safe and inert on unstamped slots (B-1′), so it ships first; slots gain the
  speed-up as they are stamped. No flag day.

**Scope note for the orchestrator:** this is a *rewrite of the back-fill tool's traversal and write
target*, not a tweak — new tests (slot-map stability, crate-never-written) are required, and the
`stamp_content_revision` dispatchable atomic (`stagelib/stamp_content_revision.py`) — which stamps a
**crate layer** — is **retired from the write path** (its `compute_geo_token` core survives inside the
new slot-map author).

---

## Decision R6 — Memo key/value mechanics: **unchanged except the geo-revision source**

Confirmed against the built code — the ruling touches **only** where the geo-revision component comes
from:

- **Memo value** = verbatim `PrefixedAssetHash`, recorded at the task-chain completion boundary
  (`TheatreGeomMeshTranslator.cpp:369-393`) — **unchanged**.
- **Over-keying / non-geo components** — `ConversionOptionsDigest`, `NaniteDigest`, `CvarDigest`,
  `CollisionDigest`, `bShareAssetsForIdenticalPrims`, `PrimPath`, `StageRootLayerIdentifier`
  (`FTheatreGeomMeshMemoKeyInputs`) — **unchanged**, all still read off the context with no parse.
- **`GeoLayerRevisions`** (`TArray<TPair<FString,FString>>`) — **same struct field, same shape**
  `(layerIdentity, token)`. Only its **provenance** changes: the pairs are now
  `(normalized crate real path, token-looked-up-from-the-slot-stamp)` validated by identity match,
  instead of `(prim-stack layer identifier, token-read-from-that-layer's-customLayerData)`. `ComputeMemoKey`,
  `TryGet`/`Record`, the store, and the Part C `Record` seam (ADR 07 C6 / design-doc §8) are **untouched**.
- **R2 shared-linking fidelity constraint** (HIT reproduces the task chain's linking side effects via
  shared engine API, `:320-334`) — **unchanged and still reviewer-gated.**

Net UE blast radius of this ADR: **rewrite `TryBuildMemoKeyInputs`'s layer sourcing** (walk-up +
identity-matched slot map + geometry-attr-on-non-crate check) and **mirror the `_is_geometry_attr`
classification** on the UE side. Everything downstream of `GeoLayerRevisions` is byte-for-byte the same.

---

## What ADR 07 / design-doc 06 still governs (inherited, not re-litigated)

Token algorithm & `gv1:` versioning (07 C1 value / `_content_revision.py`); memo value = verbatim
`PrefixedAssetHash` (C3); full over-keyed non-geo memo key + "over-key deliberately" (C3); dirty/anonymous
gate (C4); shared-linking HIT fidelity + non-Theatre byte-identical guard + its safety test (C5 / §6);
Part C `TryGet`/`Record` + pure-key seam (C6); the slow-but-correct worst-case posture (C2 spirit); the
full risk register R1–R7 and the verification gates §10 (with the target-locus items updated to R1/R2/R5
here).

---

## Consequences

- **Positive:** honors the ruling (zero writes to immutable crates; sold-product-safe); **eliminates**
  the floating-reference stale-hit by *verifying* crate identity rather than trusting a pin (R3);
  restores co-location against the *pin*; **minimal UE change** (only `TryBuildMemoKeyInputs` sourcing;
  memo store/key/value/Part-C seam untouched); reuses `compute_geo_token` verbatim; back-fill stays
  decoupled and no-flag-day.
- **Negative / accepted:** **(R8, the real cost)** a same-identity in-place crate mutation is invisible
  to the fast path until the slot is re-stamped — the token's freshness is now *secondary* to identity
  verification, a genuine downgrade from ADR 07's co-located hash, forced by "don't touch the crate" and
  bounded by the immutability guarantee the ruling itself provides. Env assemblies / nested-asset meshes
  whose governing slot is unstamped simply disengage (no speed-up, correct). Floating references that
  drift permanently disengage until re-stamped (correct, signals re-stamp). Identity-normalization is a
  fragile interface point → reviewer-gated conservative matching.
- **Deferred:** explicit crate-version pinning of the Theatre reference (would reduce disengagements;
  correctness-neutral given R2/R3) — future optimization, not required. The geo-authoring-only-layer
  refinement remains out of scope (07 R4).

---

## Risk register delta (extends ADR 07 §9)

| # | Risk | Severity | Mitigation |
|---|---|---|---|
| **R8** | Same-identity in-place crate mutation (immutability violation) is invisible until the slot is re-stamped — the new cost of exiling the token off the crate. | **High (accepted)** | Rests on the ruling's immutability guarantee; identity verification (R3) catches *every version-change* path; re-stamp re-establishes the content check. Named for ratification; reviewer-gated precondition. |
| **R9** | Identity-normalization mismatch between Python WRITE and UE READ. | High | Exact normalized-real-path contract (R1); loose match = stale hit (critical) so tune **strict**; strict miss = slow-but-correct. Mandatory reviewer item + a WRITE/READ round-trip test on a real `T:` crate path. |
| **R10** | Walk-up finds a *wrong* ancestor stamp (e.g. nested assemblies) and applies a token for a crate not actually composing this mesh. | Medium | R2 step 3 requires every mesh-stack crate identity to be a key in the found map; a mismatch disengages. Nearest-stamped-ancestor + identity match makes a wrong-slot hit impossible (its map won't contain this mesh's crate). |
| **R11** | UE-side `_is_geometry_attr` mirror drifts from the Python classification, letting a geometry-authoring non-crate override slip through as "harmless." | Medium | Single sourced list, cross-referenced in both files with a comment pointer; reviewer confirms parity; bias to **treat unknown attrs as geometry** (disengage) on the UE side. |

---

## Ratification checklist for the lead

1. **R1 accepted?** Stamp = `customData["theatre:contentRevision"]` **map** `{crateRealPath → token}` on
   the **slot prim** in the Theatre-owned (master/shot) layer; `customData` over a `custom string` attr;
   the conservative real-path identity contract. **This is the one-way door.**
2. **R2 accepted?** Walk-up-to-slot read; engage only under B-1′ (recognized-crate-or-harmless-override
   for **every** mesh-stack layer + dirty/anon gate); the stated one-sentence safety invariant.
3. **R3 accepted?** Version-pin is **verified, not trusted**; a non-pinned/floating reference **falls
   through, never stale-hits**; **R8 residual** (same-identity mutation blind until re-stamp) accepted
   with eyes open.
4. **R4 accepted?** `add_asset` stamps the slot at assembly (reuse `compute_geo_token` + `resolve_geo_layers`);
   new slot-map author atomic; born-stamped forward path.
5. **R5 accepted?** Back-fill **re-targeted** from crates → Theatre sequence stages/slots; `stamp_content_revision`
   crate-write atomic retired from the write path; crate stays read-only.
6. **R6 confirmed?** Memo value/over-keying/store/Part-C seam **unchanged**; only `GeoLayerRevisions`
   *provenance* moves.
7. **Gates:** code-reviewer on the revised predicate (**silently-stale one-way door**) + R9 identity
   round-trip test + R2 mesh-stack-coverage test + carried-over non-Theatre-stage & republish/version-bump
   invalidation tests, all merge blockers.

> **Ratification record:** _pending._

---

# Amendment 1 — Baked-geometry contributor closure (closes code-review **BLOCKER 1**)

**Status:** Proposed — appended 2026-07-24 after a parallel code review, verified against
UE 5.8 / USD 26.03 source read on disk. **Extends R1/R2/R4; does not supersede them.** Adds decisions
**R12–R15** and risks **R12–R14**. Carries forward the still-open gates **R9** and **R1/R8** (below).

## The hole (verified against `Source/USDSchemas/Private/USDGeomMeshTranslator.cpp`)

R2's predicate verifies crate identity only over the **mesh leaf prim's own** `GetPrimStack()`. But the
engine bakes `UStaticMesh` geometry from prim paths that stack **does not contain**, so a change reachable
without touching the mesh leaf produces a **stale HIT with no crash**:

| Baked-from source | Engine site | Reachable-without-touching-mesh-leaf vector |
|---|---|---|
| `UsdGeomSubset` children (`/mesh/<subset>`) — material face-membership → `UStaticMesh` sections | `CollectAuxiliaryPrims` collects **all** subset descendants via `GetAllPrimsOfType(..., UsdGeomSubset)` (`:2118`) | an untokened per-shot **lay `over`** editing a subset's `indices`/`familyName`, or adding/deactivating a subset, without an opinion on the mesh leaf |
| Sibling custom-collision meshes (`UCX_`/`UBX_`/`UCP_`/`USP_`) → `BodySetup` | `CollectAuxiliaryPrims` adds parent's collision-mesh children (`:2127-2133`); `CollectCustomCollisionShapes` bakes their geometry **and local xform** (`:1349-1352`) | a lay `over` on a sibling collision mesh's geometry or **xform** |
| Interpreted-LOD child meshes (`LOD0`/`LOD1`) + baked **per-LOD xform** | `IsMeshPrim` → `DoesPrimContainMeshLODs` (`:2142`); LOD children are separate prims, **not** returned by `CollectAuxiliaryPrims` | a lay `over` on any LOD child's geometry or per-LOD xform |

The engine tracks the first two **precisely** via `CollectAuxiliaryPrims(PrimPath)` (read at translate
time from `Context->UsdInfoCache->GetAuxiliaryPrims(PrimPath)`, `:2102`); the LOD children are the
engine's own LOD interpretation. **The fix is to enumerate exactly what the engine bakes from — using the
engine's own enumeration — and identity-verify every one of those contributors, not just the mesh leaf.**

> **Value-clip geometry — stated as an explicit invariant, not an assumption.**
> **PRECONDITION V-2.** Mesh `points` (and `faceVertexIndices`/`faceVertexCounts`/`normals`/subset
> `indices`) are **never** value-clip-driven on a Theatre-referenced static mesh. Skel/xform animation is
> clip-driven (per the sequence layout); **geometry topology and points are not.** Under V-2 the
> value-clip arcs contribute no baked-geometry component the token must see. R15 makes this **checked**,
> not trusted: any contributing prim presenting **time samples on a geometry attribute** (from a clip or
> any layer) → unconditional disengage.

---

## R12 — The slot map covers **every** baked-geometry contributor (extends R1)

The slot map is no longer "one entry per points-bearing crate the mesh leaf resolves to." It is **one
identity→token entry per crate that contributes baked geometry to the mesh**, across the full contributor
set the engine bakes from.

**Contributor set (enumerated identically on WRITE and READ):**

1. **The mesh leaf** (or, for interpreted-LOD, the **LOD-group prim**).
2. **Interpreted-LOD child meshes** — when `bAllowInterpretingLODs && DoesPrimContainMeshLODs(prim)`,
   each `LOD{n}` child mesh prim (the engine's own LOD interpretation; these are **not** in
   `CollectAuxiliaryPrims`).
3. **`CollectAuxiliaryPrims(PrimPath)`** — the **exact** set the engine bakes from: all `UsdGeomSubset`
   descendants (recursive, incl. those under LOD children) + sibling custom-collision meshes.
   READ reuses `Context->UsdInfoCache->GetAuxiliaryPrims(PrimPath)` **verbatim** — it must not re-derive
   the set (re-derivation is a drift surface — see **R12** in the risk delta). WRITE mirrors the same
   traversal in Python (`GetAllPrimsOfType(UsdGeomSubset)` + `IsCollisionMesh` sibling scan + LOD-child
   scan) so the two enumerations are provably the same set.

**Map shape (extends R1):** for each contributor, resolve its points/partition-bearing `SdfLayer`(s) and
add `{ normalized_realpath(crate) : compute_geo_token(...) }`. Multiple contributors resolving to the
**same** crate collapse to one entry (subsets + collision + LOD frequently co-live in the mesh's own
crate — so N is often still 1–2, and the extra hashing is over an already-open crate). To close the
**removal/deactivation** sub-hole (R13), the slot also records the **contributing-prim-path set**
`customData["theatre:contentRevisionAux"] = <sorted list of contributor SdfPaths as of stamp time>`
(or, equivalently, that set's hash folded into a sentinel map entry). The token map answers *"did any
surviving contributor's crate change?"*; the path set answers *"did the set of contributors itself
change (a subset added or deactivated)?"* — both are required.

---

## R13 — Revised predicate **[SAFETY INVARIANT B-1″]** (extends R2)

For the mesh prim **and each auxiliary/LOD contributor** (R12 set), run the R2 step-3 partition —
per-contributor, with a **role-aware** geometry classification:

- **Recognized crate:** the contributor's currently-resolved points/partition-bearing crate identity is a
  **key in the slot map** with its token → take that `(realPath, token)` as a component.
- **Harmless non-crate override — admissible only if the non-crate layer authors nothing that changes
  what is baked for that contributor.** "Nothing baked-relevant" is **role-dependent**:
  - *mesh leaf / LOD-group:* geometry attrs (`points`, `faceVertexIndices`, `faceVertexCounts`,
    `normals`, `primvars:*`, crease/subdiv) — xform **excluded** (it becomes the component transform).
  - *subset prim:* partition attrs (`indices`, `elementType`, `familyName`) **and** `active` / specifier
    (add/remove of the subset) **and** any variant selection on the contributor path.
  - *collision mesh / LOD child:* geometry attrs **and `xformOp:*` / `xformOpOrder`** — because the engine
    **bakes** their local xform (`CollectCustomCollisionShapes` `:1349-1352`; per-LOD xform). This is the
    one place R1's blanket xform-exclusion is **wrong**, and R14 reconciles the WRITE side to match.
  - A non-crate layer that authors any of the above for its role → **disengage**.
- **Contributing-set match:** the enumerated contributor path set must **equal** the recorded
  `theatre:contentRevisionAux` set. A subset **added** by a lay layer is already caught (new
  geometry-authoring non-crate contributor → disengage); a subset **deactivated/removed** drops out of
  read-time enumeration *and out of every surviving contributor's stack* — invisible to per-contributor
  checks — so the **set mismatch** is the only thing that catches it → **disengage**.
- Then the R2 dirty/anonymous gate and R6 non-geo components apply unchanged.

The geo-revision component fed to `GeoLayerRevisions` is the **union** of recognized-crate `(realPath,
token)` pairs across all contributors, in canonical order — **still no `FTheatreGeomMeshMemoKeyInputs`
struct change** (it is already `TArray<TPair<FString,FString>>`; it simply now spans contributors).

> **INVARIANT B-1″ (revised engagement).** The memo engages **only if**, for the mesh leaf **and every
> auxiliary/LOD prim the engine bakes geometry from**, the currently-composing baked-geometry source is
> either (a) a crate whose canonical identity is a key in the slot map with a matching token, or (b) a
> non-crate layer authoring nothing baked-relevant *for that contributor's role*; **and** the enumerated
> contributor-path set equals the recorded set; **and** no contributor's stack is dirty/anonymous; **and**
> every R6 component resolves. Any absence, identity mismatch, unrecognized baked-geometry author,
> contributor-set delta, dirtiness, clip-driven geometry, or ambiguity → `Super::CreateAssets()`.

> **Safety invariant, one sentence:** *any change to the baked static mesh — main points, a subset's
> membership, a collision shape or its baked xform, a LOD child or its baked per-LOD xform, or the set of
> contributors itself — necessarily bumps some crate's token (re-stamp), or presents a crate identity
> absent from the map, or changes the contributor set, or authors a baked-relevant attr on a non-crate
> layer, or dirties a layer — every one of which fails B-1″ and forces the real parse. There is no
> silently-stale path.*

---

## R14 — `compute_geo_token` must cover each contributor's baked contribution (extends R4; WRITE side)

`compute_geo_token` today hashes only a mesh's **own** point buffers. Under R12 a crate's token must bump
**iff that crate's baked *contribution* changes** — so for each contributor a crate owns, the hash must
additionally cover:

- **subset** contributors: the subset's `indices`, `elementType`, `familyName` (face→section membership);
- **collision-mesh** contributors: the collision mesh's geometry **and its local xform** (both baked);
- **LOD-child** contributors: the child mesh's geometry **and its per-LOD local xform** (both baked).

**Reconciliation with R1's xform-exclusion:** exclusion stays correct for the **mesh leaf / LOD-group**
(their xform → component transform, not baked). It is **overridden** for collision and LOD-child
contributors, whose local xform **is** baked. The WRITE-side per-role hashing and the READ-side per-role
admissibility (R13) share **one** classification table (role → baked-relevant attr set), cross-referenced
in both `_content_revision.py` and the UE translator — a single source, reviewer-checked for parity
(the same anti-drift discipline as ADR 07 R11). A token that hashed only mesh points while the READ side
trusts it to cover a subset/collision/LOD change would be a fresh silently-stale hole; R14 forbids it.

The WRITE path (R4 `add_asset` stamp + R5 back-fill) computes tokens over this **extended** per-crate
contribution and authors both `theatre:contentRevision` (map) and `theatre:contentRevisionAux` (set).

---

## R15 — Unconditional fall-through shapes (extends R2 step-4; when enumeration is infeasible, DISENGAGE)

If the contributor set cannot be enumerated **or** verified for any contributor, do **not** guess —
`Super`. Enumerated force-disengage shapes:

1. **`Context->UsdInfoCache` unavailable or `bIsBuildingInfoCache`** — the engine's own auxiliary set is
   not yet resolvable → disengage (never re-derive it ad hoc; that is R12 drift).
2. **Any contributor with time-sampled geometry** (points/indices/normals/subset-`indices`), or any
   value-clip arc authoring a geometry attr on a contributor path → disengage (enforces V-2 rather than
   trusting it).
3. **Skinnable / skel-bound mesh** (`ShouldSkipSkinnablePrim`, `:2150`) — not `UStaticMesh`-translated;
   out of scope, disengage.
4. **PointInstancer-sourced / geometry-cache / non-`FUsdGeomMeshTranslator` contributor** — different
   translator, different baking → disengage.
5. **A contributor whose baked geometry cannot be resolved to a single crate identity** (multi-crate
   blend across an authored `over`, in-memory/anonymous layer, empty/unresolved real path) → disengage.
6. **A variant selection authored on any contributor path by a non-crate layer** that our cheap check
   cannot prove geometry-neutral → disengage.

These are lost speed-ups, never stale hits — consistent with the ADR's slow-but-correct posture.

---

## Cost / win — why "cover the aux crates" beats "exclude aux assets"

The naive BLOCKER-1 fix — *disengage whenever a mesh has any subset/collision/LOD contributor* — would
**zero the win on exactly the heavy assets worth caching**, including the measured foliage `bantrc`
(which carries material subsets) and any collision-bearing prop. The R12 map-covers-contributors approach
**preserves** the win: heavy assets still HIT as long as every contributor resolves to a stamped crate.

**Added cost, stated honestly:** the slot map now holds **N** entries (one per contributing crate, often
1–2 since subsets/collision/LOD usually co-live in the mesh crate) plus the `contentRevisionAux` path
set; the WRITE side hashes each crate's subset/collision/LOD contribution (extra hashing is mostly over
an already-open crate); the READ side does one `GetAuxiliaryPrims` lookup (cached) + per-contributor
`SdfPrimSpec` inspection (no geometry parse) + one set-equality check. All cheap relative to a real parse.

---

## Risk register delta (extends the ADR 08 register)

| # | Risk | Severity | Mitigation |
|---|---|---|---|
| **R12** | READ re-derives the auxiliary set instead of reusing `Context->UsdInfoCache->GetAuxiliaryPrims` (or the WRITE mirror drifts from the engine's `CollectAuxiliaryPrims` + LOD interpretation) → a baked contributor is missed → stale hit. | **High** | READ reuses the engine's cached set verbatim; WRITE mirrors `GetAllPrimsOfType(UsdGeomSubset)` + `IsCollisionMesh` sibling scan + `DoesPrimContainMeshLODs` LOD scan; a round-trip test asserts WRITE-enumerated set == `CollectAuxiliaryPrims` on a subset+collision+LOD fixture. Reviewer-gated. |
| **R13** | Subset **deactivation/removal** in a lay layer changes baked sections with no token bump and no new identity — invisible to per-contributor checks. | **High** | The `theatre:contentRevisionAux` path-set equality check (R13) — the only mechanism that sees a vanished contributor; forced disengage on mismatch. Test: deactivate a subset via a lay `over`, assert disengage. |
| **R14** | Per-role xform handling diverges: token excludes xform (correct for mesh leaf) but collision/LOD-child xform **is** baked; if WRITE hashes without it or READ admits an xform `over` on those roles → stale hit. | **High** | Single role→baked-attr table shared by `_content_revision.py` and the translator (R14); reviewer parity check; test: author a collision-mesh xform `over` in a lay layer, assert token/predicate catches it. |

## Carried-forward open gates (still pending user ratification — unchanged by this amendment)

- **R9** — crate-identity normalization must be **byte-identical** between Python WRITE and UE READ
  (normalized resolved real path; exact match; err **STRICT** — a loose match is a critical stale hit, a
  strict miss is only a lost speed-up). This amendment **widens R9's surface**: the same strict-identity
  contract now applies to every auxiliary/LOD crate identity, not just the mesh crate. Still a merge
  blocker with the WRITE/READ round-trip test.
- **R1 / R8** — the identity-map contract (R1 one-way door) and the same-identity-in-place-crate-mutation
  residual (R8: a crate mutated without a version bump is blind to the fast path until re-stamp) remain
  **as stated in ADR 08 and still awaiting ratification**. This amendment does not resolve them and does
  not change their character — it extends the *identity-verified* map across more contributors, so R8's
  residual now spans auxiliary crates identically (a mutated-in-place collision/LOD/subset crate is blind
  until re-stamp, bounded by the same immutability guarantee).

> **Amendment ratification record:** _pending — R12–R15 + risks R12–R14 to be ratified alongside R1/R2._
