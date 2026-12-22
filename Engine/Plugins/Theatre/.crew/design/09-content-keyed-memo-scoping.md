# 09 — Scoping the Surviving (Content/Source-Identity-Keyed) Pre-Parse Memo — Decision Package

**Status:** Design/scoping for **user ratification**. **DESIGN ONLY — no code.** Batch-scoping is dead
(see "The reframe"); this document scopes the three candidate content-keyed mechanisms (**A/B/C**),
weighs each on correctness surface + cost + whether it opens the **R1/R8 schema one-way door**, and
makes one recommendation. The one-way-door question (option A) is the **user's call** and is called out
explicitly at the end.

**Inherits verbatim** (not re-litigated here):
`.crew/design/06-invalidation-contract-bstamp.md` (memo-key anatomy, the content-hash-input table,
the "over-key deliberately" rule, risk register R1–R7, verification gates §10);
`.crew/design/07-ADR-contentrevision-stamp.md` (superseded on locus, but its token algorithm + memo
value + non-geo key survive); `.crew/design/08-ADR-contentrevision-stamp-rev2-owned-layer.md` + its
Amendment 1 (the full owned-layer stamp design = **Option A** in this document).

**Context version:** UE 5.8 / USD 26.03 source build; citations relative to `C:\dev\UnrealEngine\Engine\`.
Reusable-shell claims read on disk 2026-07-27 against the built `Source/TheatreMeshTranslator/*`.

---

## The reframe — why the key must be timing-independent, and what that kills

**Root cause (O2, unchanged):** dropping a heavy asset re-parses the *same* mesh prim ~5× (~15 s each,
~75 s total) because ~5 USD notices resync overlapping subtrees; the engine caches the built
`UStaticMesh` (`newBuild=0`) but the **parse** (`LoadMeshDescriptions`) repeats on every notice, upstream
of the cache lookup. The mesh is cached; the parse is not skipped. "Do nothing" is not viable — this is
every-drop.

**What the live diagnostic proved (the batch key is decisively dead):** the 5 parses occur across **≥5
separate, temporally-scattered notice drains**. One drain re-parses a given prim at most once
(`PrimsToUpdate` path-dedup), so 5 same-prim parses ⇒ ≥5 drains, with **no common stack-RAII enclosure**
at any boundary (dispatch / drain / transaction). The `[THEATRE-DIAG]` log fires ~5× with `BatchId==0`
— every fan-out parse ran *outside* the dispatch scope. A stack-scoped batch id **cannot span deferred
drains**. This kills the entire `FTheatreMeshDispatchBatchScope` / `AllocateBatchId` / `PurgeBatch`
mechanism (`TheatreGeomMeshMemoStore.h:105-157`, `TheatreGeomMeshTranslator.cpp:56-68`).

**The invariant that survives the reframe:** the only thing that spans temporally-scattered drains is
**content / source identity**. A memo keyed on identity hits on drain #2 whatever the tick, transaction,
or thread. So the surviving key must be **timing-independent** — derived from cheap **pre-parse**
signals, never from a batch id and never from the engine's post-parse content hash (that hash is
*downstream* of the ~15 s parse we are trying to skip). All three options below satisfy timing-
independence; they differ only in **what identity signal proves "the geometry has not changed."**

---

## The shared substrate (identical under A, B, and C)

Reusing this correctly is what makes any of the three cheap. None of it is re-decided here.

**Reused from the dead batch build (survives unchanged):**
- `FTheatreGeomMeshMemoStore::KeyToEntry` (`TMap<uint64, FTheatreGeomMeshMemoEntry>`),
  `TryGet` / `Record` / `Reset` / `Num`, and `FTheatreGeomMeshMemoEntry {PrefixedAssetHash,
  RecordedObjectId}`.
- The translator shell: `FTheatreGeomMeshTranslator::CreateAssets` / `TryCreateAssetsFromMemo` /
  `HasRenderableGeometry`, the **record-at-completion** continuation (`Chain->Then`,
  `TheatreGeomMeshTranslator.cpp:204-236` — the hash only exists after `CompleteTasks`), the **BLOCKER-2
  identity belt** (re-resolve `GetCachedAsset` and confirm `GetUniqueID()` matches, `:138`), the
  **zero-geometry record guard** (`:224`), and the **shared-linking HIT reproduction**
  (`LinkAssetToPrim` + `UUsdMeshAssetUserData` re-assert, `:150-156`).
- The eligibility early-outs (`IsMeshPrim`, non-instance, drawmode/collision, `ShouldSkipSkinnablePrim`,
  `:74-109`) — mirror the stock early-outs so a non-Theatre stage falls straight through.

**Dead for all three (removed):** everything `BatchId` — `FTheatreMeshDispatchBatchScope`,
`AllocateBatchId`, `Get/SetCurrentBatchId`, `PurgeBatch`, `BatchToKeys`, the `BatchId==0` gate. **Note
the lifetime consequence:** without `PurgeBatch`, the store no longer self-reclaims per batch. All three
options are **session-scoped, bounded by distinct (prim × key-variant) in the session**, and `Reset` on
stage close. This is fine (bounded by scene size), but it is a real change from the batch model and must
be stated.

**The non-geo key components (from ADR 06 §2.2 / 07 C3 — MANDATORY under all three, this is risk R1):**
whichever geo-revision signal we pick, the key MUST also fold in every non-geometry input to the engine's
`PrefixedAssetHash`, or the memo serves the wrong *variant* of the mesh (wrong Nanite state, wrong
collision, wrong material-slot topology) with no crash:

```
NonGeoKey = PrimPath ⊕ StageRootLayerIdentifier
          ⊕ ConversionOptionsDigest      // TimeCode, PurposesToLoad, RenderContext, MaterialPurpose,
                                          //   bMergeIdenticalMaterialSlots, AdditionalTransform,
                                          //   SubdivisionLevel, bAllowInterpretingLODs  (§1 06)
          ⊕ NaniteDigest ⊕ CvarDigest    // bShouldEnableNanite; MeshNormalRepairThreshold,
                                          //   SkipMeshTangentComputation
          ⊕ CollisionDigest              // bIsCollisionEnabled, ApproximationType
          ⊕ bShareAssetsForIdenticalPrims // feeds the hash PREFIX (GetAssetHashPrefix)
```

All are read off `FUsdSchemaTranslationContext` with **no parse**. This block is **identical work under
A, B, and C** — the options differ *only* in the `GeoRevision` component appended to it. The live shell's
`ComputeMemoKey` currently hashes only `(PrimPath, StageRootLayerIdentifier, BatchId)`; extending it to
`NonGeoKey` is shared, unavoidable, non-optional scope regardless of which option wins. **Over-key
deliberately: an extra component costs at worst a correct re-parse; a missing one ships wrong geometry.**

So the *entire* A-vs-B-vs-C decision reduces to one question:

> **What produces the `GeoRevision` component — a published authored token (A), a live source mtime
> (B), or a notice signal (C)?**

---

## Option A — Full published content-stamp (ADR 08 + Amendment 1)

`GeoRevision` = the identity-bound token map `customData["theatre:contentRevision"]` on the asset-slot
prim, read by walk-up, identity-verified against the currently-resolved crate real-paths, extended over
the full baked-geometry contributor set (mesh leaf + interpreted-LOD children + `GetAuxiliaryPrims`
subsets/collision), plus the `contentRevisionAux` contributor-path set. Token = `compute_geo_token`
(`gv1:`) over crate geometry specs.

**Correctness surface.** Correct-by-construction and timing-independent. Residual = **R8**: a
same-identity in-place crate mutation (same version filename, different bytes) is **invisible to the fast
path until the slot is re-stamped** (a back-fill re-run over the Theatre stage). This is genuine and was
ratified-with-eyes-open in ADR 08. **Crucial honest point for this comparison:** A does **not** recompute
the token at read time — R2 step 3a takes the token *from the frozen map*, not from the crate bytes. So A
catches crate **version bumps** (new filename ∉ map → disengage) but is **blind to *any* same-filename
mutation** until re-stamp — regardless of whether that mutation changed the file's mtime.

**A's correctness also rests on a human/tooling discipline:** *every* geometry change must re-stamp
(fold the stamp into the publish/assembly atomic; run back-fill). For a **sold product** deployed at
studios of varying pipeline maturity, that discipline is a standing liability — a studio that bumps a
crate but forgets to re-stamp the slot stale-hits on every subsequent drop that session.

**Implementation cost (the largest of the three).**
- READ side (UE): walk-up-to-slot, strict real-path identity normalization (R9, fragile, reviewer-gated),
  full baked-contributor enumeration (`GetAuxiliaryPrims` + LOD children), role-aware geometry-attr
  partition, the `_is_geometry_attr` UE mirror, the `contentRevisionAux` set-equality check.
- WRITE side (Python): `add_asset` stamp step (R4), **back-fill rewrite** from crate-walk → Theatre-stage
  walk (R5), role-aware `compute_geo_token` extension (R14), `set_content_revision_map` atomic, retire
  `stamp_content_revision` from the write path.
- **Catalog back-fill** across existing sequences before any speed-up appears on legacy assets.
- The WRITE/READ **parity discipline** (R11/R12/R14) — two enumerations that must provably match the
  engine's `CollectAuxiliaryPrims`, cross-referenced by hand, reviewer-gated for drift.

**Opens the R1/R8 one-way door: YES — explicitly.** R1 is a Theatre-authored schema commitment (studios'
project layers carry the `customData` map shape; back-fill writes it; assembly authors it forward). The
identity-normalization rule and map shape become a contract both sides depend on. This is irreversible in
the sense that matters: once catalogs are stamped and studio tooling depends on the shape, renaming or
reshaping it breaks every stamped sequence. **This is the door the user must decide to walk through.**

---

## Option B — Session source-identity + mtime memo (schema-free)  ★ RECOMMENDED

`GeoRevision` = for the mesh leaf **and every baked contributor** (same READ-side enumeration as A —
`GetAuxiliaryPrims` + LOD children), the set of `{ contributing-geo-layer canonical identity,
layer modification-timestamp }` pairs, read **live from composition** on each drain, plus the carried-over
dirty/anonymous gate. No published stamp, no schema, no back-fill, no WRITE side at all.

**Timing-independent: yes.** The session memo persists across the deferred drains *and* across drops in a
session (it is not the per-notice `FUsdSchemaTranslationContext`). For an unchanged asset the layer set +
mtimes + digests are constant across all 5 drains → identical key → drain #1 MISS populates, drains #2–5
HIT. Collapse achieved by the same mechanism as A. Not persisted cross-session.

**Correctness surface — and why it is a *strict subset* of A's on the shared axis.** B's key is recomputed
live every drain, so it self-adjusts to reality in ways A's frozen map cannot:

| Change to the source geometry | A (frozen token map) | B (live identity + mtime) |
|---|---|---|
| Crate **version bump** (new filename) | catches (id ∉ map → disengage) | catches (new id **and** new mtime) |
| Same-filename in-place mutation, **mtime updated** (the normal republish — filesystem bumps mtime on write) | **MISSES until re-stamp (R8)** | **catches** (mtime changed → new key → reparse) |
| Same-filename in-place mutation, **mtime deliberately preserved** (`touch -r`) | misses until re-stamp | **misses** (B's sole residual) |
| Subset added / collision / LOD-child change (BLOCKER-1) | catches (Amendment 1 aux coverage) | catches (aux enumeration + that layer's live mtime) |
| Subset **deactivated/removed** | catches (`contentRevisionAux` set-check) | catches **for free** (contributor drops out of live enumeration → key component vanishes → new key) |
| Live in-editor unsaved edit | catches (dirty gate) | catches (same dirty gate, carried over) |

**B's *entire* silently-stale residual = {in-place content change with a deliberately-preserved mtime,
after the layer is reloaded into the running stage}.** That is a strict **subset** of A's R8 residual
({any same-identity in-place mutation until re-stamp}). On the one axis both designs worry about, **B is
strictly safer than A** — because B reads the live disk timestamp and A reads a token frozen at stamp
time. This inverts the usual "an authored token is more trustworthy than an mtime" intuition *for this
specific problem*, because A's token is deliberately divorced from the crate bytes (the ruling forbids
co-locating it), so it cannot see a same-identity mutation at all.

**Two more correctness bounds worth stating plainly:**
- B's over-invalidation failures (mtime changed on disk but the in-memory layer was never reloaded, so the
  parse would have produced the same mesh) are **slow-but-correct** — a spurious re-parse, never a wrong
  mesh.
- B's staleness signal is **congruent with USD's own layer-reload staleness model**: USD uses the
  resolver modification timestamp to decide whether a layer is current. If a preserved-mtime republish can
  fool B, it can equally fool USD into not reloading — meaning the running stage would already show stale
  geometry independent of Theatre's memo. **B introduces no staleness class USD itself does not already
  have.** That is a clean, honest upper bound on B's residual.

**Cost (≈40% of A's engineering, 0% of A's pipeline/schema).** B needs the READ-side baked-contributor
enumeration (identical to A's Amendment-1 READ half — this is *not* free; the measured heavy asset
`bantrc` carries material subsets, so the naive "disengage on any aux contributor" shortcut would zero the
win and is rejected for B exactly as it was for A). But B needs **none** of A's WRITE side: no
`compute_geo_token`, no `add_asset` stamp, no back-fill rewrite, no `set_content_revision_map`, no
WRITE/READ parity discipline, no `contentRevisionAux` set (the live enumeration replaces it), no schema.
The `GeoLayerRevisions` struct field (`TArray<TPair<FString,FString>>`) is reused with pairs of
`(layerIdentity, mtimeStamp)` instead of `(layerIdentity, token)` — **no struct change**.

**Opens the R1/R8 one-way door: NO.** B is entirely in-engine, schema-free, session-scoped. It is a
**two-way door** — rip it out or replace it with A later at zero external cost. Shipping B does **not
foreclose A**.

**The one genuine risk to de-risk before building B:** the cheap layer-mtime accessor. USD's `ArResolver`
exposes a modification timestamp (`GetModificationTimestamp`, the same signal `UsdStage` reload uses), and
`SdfLayer` tracks external-asset timestamps — but the exact UE-wrapper accessor and its behavior on the
`T:` **network drive** must be confirmed by a small spike, not designed against memory. Network-drive
mtime resolution/granularity is the specific thing to verify. If a per-drop mtime `stat` on the network
proves too slow or unreliable, fall back to the SdfLayer in-memory reload-state signal (see Option C's
salvaged hook). **This spike is the single gating unknown for B.**

---

## Option C — Notice-invalidated session memo (collapses into content identity)

Idea: a session memo that **invalidates** a prim's entry when a notice that *could* change that prim's
geometry fires, so it self-corrects.

**Why it is not viable as a standalone mechanism.** The core question — *can "a notice that could change
geometry" be distinguished from "a re-composition of unchanged geometry" without parsing?* — answers
**no** for the exact notices that cause O2. The ~5 fan-out notices **are resyncs** of the prim's subtree
(payload load → recomposition). USD's `ObjectsChanged` splits `GetResyncedPaths` (composition/structural)
from `GetChangedInfoOnlyPaths` (attribute value), but that split does **not** separate "payload fan-out,
geometry unchanged" from "geometry edit": a payload load is a resync, and a topology edit is *also* a
resync. So:
- If C invalidates on resync → **all 5 fan-out notices invalidate the entry → nothing collapses** (entry
  populated, invalidated, re-populated, invalidated… → 5 parses). The memo's whole purpose is defeated.
- If C invalidates only on info-only changes to geometry attrs → it **misses resync/topology-based
  geometry edits → stale**.

Distinguishing "redundant fan-out resync" from "real-edit resync" requires either **timing scope** (dead)
or **content/source identity** (that is B or A). **C therefore collapses into needing content identity
anyway** — as the brief anticipated. As a standalone mechanism, C is not viable.

**The salvageable grain — C as an optional *hardening hook* on top of B.** There is one useful, cheap
form: a **layer-reload/mute invalidation hook**. B's sole residual is a preserved-mtime republish *that
gets reloaded into the running stage*. A layer reload is **notice-observable** (`SdfNotice` layer-content
notices / the stage's reload path) **independent of mtime** — it is the exact event that lets stale bytes
enter composition. Wiring the memo store to drop entries for prims whose contributing layers reloaded
would shrink B's residual to **near-zero** (self-correcting even under mtime preservation). The plugin
already centralizes USD-notice listening in `TheatreUsdOutlinerViewModels`, so the listener pattern
exists — but the memo store is in a different module, so this is **additional, bounded machinery**
(a `TfNotice::Register`, game-thread marshalling, key invalidation).

**Recommendation on C:** do **not** build the hook in v1. B's residual is already a
forbidden-immutability-violation sub-case, and its default is slow-but-correct; the reload hook is
strictly optional hardening to adopt *only if* the mtime-preservation residual is later judged
unacceptable. Note it as a designed, available follow-up — not v1 scope. Opens no schema door.

---

## Head-to-head

| | **A — published stamp** | **B — session mtime** ★ | **C — notice-invalidated** |
|---|---|---|---|
| Timing-independent | yes | yes | no (standalone) |
| Collapses the 5 fan-out parses | yes | yes | **no** (invalidates on resync) |
| Silently-stale residual | **any same-identity mutation until re-stamp (R8)** | **preserved-mtime republish only** (⊂ A's) | collapses to A/B |
| Catches normal in-place republish (mtime bumped) | **no** (until re-stamp) | **yes** | — |
| Over-invalidation failure mode | slow-but-correct | slow-but-correct | n/a |
| Correctness depends on human/tooling discipline | **yes** (re-stamp on every geo change) | **no** (filesystem bumps mtime automatically) | — |
| BLOCKER-1 aux coverage | explicit (Amendment 1, WRITE+READ) | READ-only enumeration; set-change **free** | — |
| Engineering cost | **highest** (READ + WRITE + parity + back-fill) | **~40% of A** (READ enumeration only) | not viable alone |
| Pipeline / catalog cost | back-fill + publish-tooling change | **none** | none |
| Opens R1/R8 schema one-way door | **YES** | **NO** (two-way) | no |
| Cross-session / cross-machine portable | yes | **no** (mtime is machine-local) | — |
| Gating unknown | R9 identity normalization (fragile) | layer-mtime accessor on `T:` (one spike) | notice classification |

---

## Recommendation — **B**, with C's reload-hook designed-but-deferred, and A preserved as the migration path

**Ship B.** For the ratified problem (O2, a *within-session* ~75 s freeze), B is the correct-and-cheapest
mechanism, and — the finding that should drive the decision — **B has a strictly smaller silently-stale
residual than A** on the axis both designs care about, because B reads a live disk timestamp while A reads
a token frozen at stamp time and is blind to same-identity mutation until re-stamp (R8). B also removes
A's standing dependency on studio publish discipline, which matters for a **sold** product deployed across
studios of varying maturity.

**The pushback-core crux (one-way vs two-way door).** A is a **one-way door** — schema R1, catalog
back-fill, publish-tooling commitment — spent to solve a problem that has **zero cross-session
requirement**. B is a **two-way door** that solves the same problem with less code, no pipeline change, a
smaller correctness residual, and no schema commitment. **You do not walk through a one-way door to solve
a two-way-door problem.** Spending the irreversible budget (A) on a within-session optimization, before
the only thing that would *justify* a content-authored token — Part C persisted/cross-machine pre-warm —
has even been scoped, is the textbook over-engineering-behind-a-one-way-door that this review exists to
stop.

**Where A genuinely wins, and why it is not needed *now*.** A's content-authored token is portable across
sessions and machines; B's mtime is machine-local (and `T:` is a network drive whose mtimes reflect copy
time, not content time). **If and when Part C (off-thread persisted pre-warm / shared DDC) is ratified**,
mtime is insufficient and a content-derived, publish-authored token becomes genuinely required — and at
*that* point the schema one-way door is justified by a real cross-session need. Because **B is schema-free,
shipping B does not foreclose A**: the entire ADR-08 design remains on the shelf, and the `GeoLayerRevisions`
struct + memo store + Part-C `Record` seam are unchanged whether the pairs carry mtimes (B) or tokens (A).
So the correct sequencing is: **B now; A later, gated on Part-C ratification** — not A now on spec.

**Do not build C's hook in v1.** B's residual is already a forbidden immutability-violation sub-case with
a slow-but-correct default. Keep the reload-invalidation hook as a designed, available hardening step.

---

## The one-way-door decision this package puts to the user

The recommendation is to **not** open the R1/R8 schema one-way door now. Ratify explicitly:

1. **Accept B for v1?** Session source-identity + mtime memo, schema-free, two-way door; residual =
   preserved-mtime in-place republish only (⊂ A's R8), slow-but-correct otherwise.
2. **Defer A (the `theatre:contentRevision` schema one-way door) until Part C is ratified?** ADR 08 +
   Amendment 1 remain the ready design; nothing about B forecloses adopting A later. **This is the
   irreversible-commitment call and is yours to make with eyes open.**
3. **Defer C's reload-invalidation hook** to optional hardening (no schema impact).

If instead the user wants the cross-session/publish-grade contract **now** (e.g. Part C is imminent, or a
sold-product guarantee is preferred to rest on an authored token rather than a filesystem timestamp), then
A is the ratifiable design — but that is the one-way door, and it buys *less* within-session safety than B
for materially more cost.

---

## De-risking spikes & carried-forward gates (whichever option is ratified)

**B-specific gating spike (must precede B build):** confirm the cheap layer modification-timestamp
accessor in the UE `SdfLayer`/`ArResolver` wrapper and its **behavior/granularity/latency on the `T:`
network drive**. Fallback if unreliable: the in-memory SdfLayer reload-state signal (the C-hook substrate).
Do not design against a remembered API — verify on disk/live.

**Shared, non-optional scope under any option (from ADR 06 §2.2 / 07 C3):** extend the live shell's
`ComputeMemoKey` from `(PrimPath, StageRootLayerIdentifier, BatchId)` to the full **`NonGeoKey`**
(ConversionOptionsDigest + Nanite + cvars + collision + `bShareAssetsForIdenticalPrims`). Omitting these
is risk **R1** — wrong mesh variant, no crash. This is required for B just as much as for A.

**Verification gates carried forward (ADR 06 §10 — adapt to B):**
1. **Within-drop collapse test** — one drop's ~5 fan-out notices parse the prim **exactly once** (assert
   one `LoadMeshDescriptions` / `ParseCounter==1` per prim per drop). *Note the record-timing dependency:
   drain #1's completion `Chain->Then` must record before drain #2's `CreateAssets` reads; this is a
   shared property of A and B and must be confirmed live, not assumed.*
2. **Non-Theatre-stage byte-identical safety test** — stock USD stage, override registered vs unregistered,
   identical `UStaticMesh` set + render data. The editor-wide-blast-radius fence; unchanged.
3. **Republish-invalidation test (B form)** — drop asset (populate), republish its crate on disk (mtime
   bumped, the normal case), drop again same session → **must re-parse**, not serve the stale mesh.
4. **BLOCKER-1 aux-coverage test** — a subset/collision/LOD change reachable without touching the mesh
   leaf must invalidate (exercises B's aux enumeration).
5. **Lifetime/bound test** — store bounded by distinct (prim × key-variant) across a session, `Reset` on
   stage close (there is no longer a `PurgeBatch`).

---

## Ratification record

_Pending user sign-off. Recommended: ratify B for v1; defer A's schema one-way door to Part-C
ratification; defer C's reload hook to optional hardening._
