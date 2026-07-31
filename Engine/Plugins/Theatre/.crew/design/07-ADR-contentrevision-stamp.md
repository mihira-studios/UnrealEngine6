# ADR — `theatre:contentRevision` Stamp & the Part B Pre-Parse Memo Invalidation Contract

> **⚠ SUPERSEDED (2026-07-24) by [`08-ADR-contentrevision-stamp-rev2-owned-layer.md`](./08-ADR-contentrevision-stamp-rev2-owned-layer.md).**
> A user ruling — *the stamp must stay in **Theatre-owned** layers; DCC-published geometry crates
> (`*_base_arg_v###.usd`, `*_geo_v###.usdc`) are immutable and must not be mutated by Theatre* —
> invalidates the **stamp LOCUS** decided here. **C1's locus (`customLayerData` on the published geo
> crate)** and the **strict-all-tokens-over-the-mesh-prim-stack read (C1 readback / C2 / C5 front
> door)** are replaced by ADR 08. What **carries over unchanged**: the token *algorithm*
> (`compute_geo_token`, `gv1:` — reused verbatim), the memo **value** (verbatim `PrefixedAssetHash`,
> C3), the over-keying rule and every non-geo key component (C3), the dirty/anonymous gate (C4), the
> slow-but-correct worst-case posture (C2's *spirit*), and the Part C seam (C6). Read ADR 08 for the
> ratifiable contract; this document remains the evidence base for everything the ruling did not touch.

**Status:** **Superseded by ADR 08** (locus + read predicate). Non-locus decisions carry forward.
Original status: Proposed — awaiting lead ratification. **Decision C1 (stamp name + semantics) is a
one-way door** (a published-asset schema commitment; studios author it at publish time and back-fill
their catalogs against it).
**Companion analysis:** `.crew/design/06-invalidation-contract-bstamp.md` (source-grounded evidence,
full memo-key anatomy, risk register, test gates). This ADR is the ratifiable decision; the design doc
is the proof.
**Context version:** UE 5.8 / USD 26.03 source build; all `USDGeomMeshTranslator.cpp` and
`USDAssetCache3.h` citations read on disk 2026-07-24.

---

## Context

Dropping a heavy foliage asset freezes the editor ~75 s. Root cause **O2**: on every drop the USD mesh
translator re-parses the source geometry to recompute a content hash that is **already cached**
(`newBuild=0`, `UStaticMesh` reused), then discards the parse — the parse
(`LoadMeshDescriptions`, `USDGeomMeshTranslator.cpp:1854`) is upstream of the cache lookup
(`GetOrCreateCachedAsset`, `:664`). Fix (Part B) = a session-scoped, per-mesh-prim **pre-parse memo**:
cheap source-identity → already-known content hash, so an unchanged asset **skips the re-parse**.

The memo is only as safe as its invalidation. A memo hit that returns the wrong mesh is
**silently-stale geometry** — the exact failure class this whole effort has spent its budget avoiding.
So the memo must be gated on a **trusted, publish-authored** change signal, not an mtime proxy (mtime
is only as safe as the weakest customer's publish discipline: an in-place republish with preserved
mtime silently serves stale geometry). That signal is **`theatre:contentRevision`** (the "B-stamp").

**Hard thesis (inherited, non-negotiable):** UE produces zero catalog artifacts; USD composition is
the single source of truth; catalog root `T:`. The stamp is authored by the publish/Python side,
never by UE.

**Worst-case guarantee we are ratifying:** every gate defaults to the stock slow path. The failure
mode of this design is **slow-but-correct**, never **fast-but-wrong**.

---

## Decision C1 — `theatre:contentRevision` stamp **[ONE-WAY DOOR]**

**Name:** `theatre:contentRevision`.

**Value (3a):** a content-revision token authored at publish time whose sole contract is *changes iff
the layer's UE-translation-relevant content changes*. **Recommended form: a content hash of the
published payload** (simplest correct: the layer file's byte hash, computed excluding the
`contentRevision` slot itself so re-stamping is idempotent). **Monotonicity is NOT required** — the
memo uses the token for **equality only** (a change-detector), never ordering. A random per-publish
UUID is an accepted-but-less-efficient fallback (it over-invalidates no-op republishes; still safe).
The token is **not** compared to UE's `PrefixedAssetHash` and need not match its algorithm — it only
decides whether the session-stored UE hash is still valid, which keeps the publish side free of
engine-version coupling.

**Locus (3b):** **layer metadata — `customLayerData["theatre:contentRevision"]` — on each published
geo layer.** This matches the memo gate ("valid stamp for *every* contributing geo layer") 1:1, is
read per-physical-layer with no composition ambiguity, and is the natural publish-time write.
*Alternative on the table:* a per-prim attribute read as the layer-local opinion (more precise for
multi-asset layers, more complex). Recommend layer metadata; ratify one.

**Readback:** for a mesh prim, walk `prim.GetPrimStack()`, dedupe the owning `SdfLayer`s, and read
each layer's `customLayerData["theatre:contentRevision"]`. If **every** contributing layer yields a
valid token, compose them (concatenated in canonical layer-identifier order) into the
`ContributingGeoRevision` component of the memo key. If **any** is missing → no revision → fall through
(C2). Readback is pure metadata reads over the already-composed prim stack — **no geometry parse** — so
the O2 win is preserved.

### Why one-way

Once studios author `theatre:contentRevision` into their publish pipelines and back-fill their `T:`
catalogs against it, the name and its "changes-iff-geometry-changes / equality-only" semantics are a
commitment their tooling depends on. Renaming it or redefining the value later breaks every stamped
asset and every publish tool. We ratify the name and semantics as deliberately as any public contract.

---

## Decision C2 — Fall-through-to-slow-when-absent **[SAFETY INVARIANT B-1]**

The memo engages for a mesh prim **only if** *all* of: a valid `theatre:contentRevision` for **every**
contributing geo layer (C1); **every** other memo-key component resolvable (C3); the dirty-layer gate
(C4) passes; and the blast-radius guard (C5) passes. **Any** absence, ambiguity, or failure → the
stock slow path (`Super::CreateAssets()`, real parse). **Absence is never "unchanged."**

This makes correctness structural: the fast path sits behind a conjunction of positive resolutions;
every failure defaults to today's behavior. An in-place republish changes the republished layer's
token → changes the memo key → miss → correct re-parse; there is no path that keeps a stale token and a
stale memo entry.

---

## Decision C3 — Full memo key composition (corrects an incomplete brief)

```
MemoKey = primPath ⊕ stageRootLayerIdentifier ⊕ ContributingGeoRevision
        ⊕ bShouldEnableNanite ⊕ USD.MeshNormalRepairThreshold ⊕ USD.SkipMeshTangentComputation
        ⊕ CollisionSettingsDigest ⊕ bShareAssetsForIdenticalPrims ⊕ ConversionOptionsDigest
```

The memo **value** is the **verbatim `PrefixedAssetHash`** retrieved after task-chain completion via
`UUsdAssetCache3::GetHashForAsset` (`USDAssetCache3.h:187`, O(1) reverse map); on a HIT it is fed back
into `GetCachedAsset(hash)` (`:162`). The memo never reconstructs the hash — it uses the key only to
decide whether the stored hash is still valid.

**Why C3 is called out as a correction:** the source hash (`USDGeomMeshTranslator.cpp:594-650`) depends
not only on the brief's listed inputs (nanite flag, the two cvars, collision) but also on the
`FUsdMeshConversionOptions` that drive `LoadMeshDescriptions` (TimeCode, PurposesToLoad, RenderContext,
MaterialPurpose, bMergeIdenticalMaterialSlots, AdditionalTransform, SubdivisionLevel,
bAllowInterpretingLODs; `:1845-1852`) **and** on `bShareAssetsForIdenticalPrims` via the hash prefix
(`:650`). The brief's memo-key list omitted both. Omitting them puts wrong geometry on the
silently-stale path. `ConversionOptionsDigest` folds the option block into the key; these are read off
the translation context with **no parse**, so the key stays cheap and self-corrects on a settings
change. **Design rule ratified here: over-key deliberately** — an extra key component costs at worst a
correct re-parse; a missing one ships wrong geometry.

---

## Decision C4 — Dirty-layer gate **[SAFETY INVARIANT B-2]**

If **any** contributing geo layer is dirty (`SdfLayer::IsDirty`) or anonymous/in-memory
(`SdfLayer::IsAnonymous`), the memo is skipped for that prim → real parse. This kills the live-edit
staleness case (an artist's unsaved geometry edit whose on-disk token still reads as published) that a
stamp alone cannot see. Session/transient layers are anonymous by nature, so any prim with a
live-authored spec is auto-excluded.

---

## Decision C5 — Blast-radius guard: non-Theatre stages are byte-identical **[SAFETY INVARIANT B-3]**

The override replaces the mesh translator for **all** editor meshes, not just Theatre foliage. For any
stage without valid `theatre:contentRevision` stamps, the override's behavior is **byte-identical to
stock `FUsdGeomMeshTranslator`**. This falls out of C2 (an unstamped stage never satisfies the
conjunction → every mesh takes `Super::CreateAssets()`), reinforced by an explicit front-door
predicate: intercept only when the stock early-outs (`:1918-1947`) would *not* fire **and**
`ContributingGeoRevision` resolves **and** C4 passes; otherwise `Super::CreateAssets()`. The mandatory
**non-Theatre-stage safety test** (design doc §10.2) is the mechanical proof: identical `UStaticMesh`
set + render data with the override registered vs. unregistered on a stock stage.

**Build-time fidelity constraint (reviewer-gated):** the HIT path must reproduce the task chain's
prim-linking side effects (`LinkAssetToPrim`, `UUsdMeshAssetUserData`, material-slot assignment) via
**shared code**, not a re-implementation — a HIT that links the mesh but skips a side effect is a
silent divergence.

---

## Decision C6 — Back-fill (ticket **T-C**) and the Part C population seam

**Back-fill (T-C, publish/Python side, not UE):** a batch, idempotent pass over published `T:` payload
layers that computes the token (C1) and writes it to `customLayerData`. Ships **decoupled** from the UE
translator: the translator is safe and inert on unstamped assets (C2), so it ships first; T-C stamps
the catalog incrementally; the per-asset speedup appears as each asset is stamped — no flag day. Fold
the stamp write into the standard publish atomic so new assets are **born stamped** and a geometry
change **cannot** land without a token change (the single publish-discipline invariant the whole
contract rests on). Pre-back-fill translator behavior = exactly today's (correct slow path).

**Part C seam (do not design Part C here):** the memo is a session store with a public
`TryGet(MemoKey)` / `Record(MemoKey, hash)` surface, and `MemoKey` derivation is a **pure free-standing
function of (prim, stage-context)**. A future off-game-thread pre-build path that warms the Nanite DDC
runs the identical translation, computes the same `PrefixedAssetHash`, and calls `Record` (marshalled
to the game thread, matching the cache's game-thread constraint) so a first drop skips **both** parse
and cook. The only requirement on *this* design is that `Record` and the key function are callable
outside the notice-path miss branch — satisfied above.

---

## Consequences

- **Positive:** the ~75 s O2 freeze on an unchanged stamped asset collapses to a memo HIT (cache
  resolve + link, no parse); correctness is structural (C2 conjunction, stock default on every
  failure); the override is provably transparent on non-Theatre stages (C5); the stamp is decoupled
  from the UE hash algorithm so it survives engine upgrades; the memo is session-scoped so no
  cross-session staleness is possible; back-fill and Part C compose without redesign.
- **Negative / accepted:** unstamped assets get **no speedup** until back-filled (correct, not a
  regression); over-conservative "every stack layer must be stamped" (C1 readback) and multi-asset
  layer over-invalidation (C1 locus) both trade some speedup for guaranteed safety (design doc R4/R7);
  correctness depends on the publish-discipline invariant (C6) — mitigated by making the stamp a
  content hash written inside the publish atomic so it cannot lag content.
- **Deferred:** the geo-authoring-only-layer refinement (restrict the stamp gate to layers that
  actually author geometry) is **out of scope** — it requires classifying geo-affecting attributes and
  carries its own staleness risk; do not attempt it without the same rigor as this ADR. Part C itself
  is deferred to its own investigation.

---

## Ratification checklist for the lead

1. **C1 name + value + locus accepted?** `theatre:contentRevision`; content-hash token,
   equality-only, non-monotonic; `customLayerData` per published geo layer (vs. the per-prim-attribute
   alternative). This is the one-way door — ratify explicitly.
2. **C2 accepted?** Memo engages only on the full positive conjunction; every absence → stock slow
   path. Slow-but-correct is the ratified worst case.
3. **C3 accepted?** The corrected full memo key, including `ConversionOptionsDigest` and
   `bShareAssetsForIdenticalPrims` (the two the brief omitted), and the "over-key deliberately" rule.
4. **C4 + C5 accepted?** Dirty/anonymous-layer gate; non-Theatre byte-identical guard with the
   safety test as the verification bar; the shared-linking-code fidelity constraint.
5. **C6 accepted?** T-C back-fill owned by publish/Python, shipped decoupled, stamp folded into the
   publish atomic; the `TryGet`/`Record` + pure-key-function seam for a future Part C.
6. **Mandatory gates accepted?** code-reviewer on the invalidation path + the non-Theatre-stage
   safety test + republish-invalidation test as merge blockers (design doc §10).

> **Ratification record:** _pending._
