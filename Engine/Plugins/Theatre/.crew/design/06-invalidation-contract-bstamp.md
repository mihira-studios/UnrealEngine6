# Part B — Pre-Parse Memo & the `theatre:contentRevision` Invalidation Contract (B-Stamp)

**Status:** Design for ratification. **DESIGN ONLY — no translator/memo/publish code is shipped by
this document.** The stamp name + semantics (§3) is a **one-way door** (a published-asset schema
commitment) and must be ratified by the lead before anything ships. The ratifiable decision lives in
the companion ADR `.crew/design/07-ADR-contentrevision-stamp.md`; this document is the evidence.

**Charter (inherited, settled — not re-derived):** dropping a heavy foliage asset freezes the editor
~75 s because on every drop the USD mesh translator **re-parses the source geometry to recompute a
content hash that is already cached** (`newBuild=0`, `UStaticMesh` reused), then discards the parse —
the parse is upstream of the cache lookup (root cause **O2**). Fix = a **pre-parse memo**: a cheap
source-identity → already-known content-hash map, so an unchanged asset **skips the re-parse**.

**Hard thesis (inherited, non-negotiable):** UE produces **zero catalog artifacts**; USD composition
is the single source of truth; catalog root = `T:`. The stamp is authored by the **publish side**
(Python), never by UE.

**Correctness posture (the whole point of this effort):** silently-stale geometry is the failure
class we are avoiding. Every design choice below is biased so the worst case is **slow-but-correct**
(a real parse), never **fast-but-wrong** (a memo hit that returns the wrong mesh). A miss always
falls through safely.

All engine citations are relative to `C:\dev\UnrealEngine\Engine\`, read from source on disk
2026-07-24 against this **UE 5.8 / USD 26.03 source build**.

---

## §0 — What is being verified vs. taken as given

Taken as given (unreal-engineer, source-verified; **not** re-derived here):

- Build locus is a **plugin-side** `FTheatreGeomMeshTranslator : FUsdGeomMeshTranslator`, registered
  at `Theatre` module startup. The registry is LIFO (`.Top()` wins,
  `USDSchemaTranslator.cpp:57`); Theatre loads `PostEngineInit`, after the engine registers built-ins,
  so the override wins. `CreateAssets()` is a public exported virtual. Rollback = unregister (two-way
  door). A miss falls through to `Super::CreateAssets()` safely.
- **Blast radius:** the override replaces the mesh translator for **all** USD meshes in the editor,
  not just Theatre foliage. A wrong invalidation corrupts **any** stage. This is why §6 exists.
- The memo is **session-scoped, in-memory, keyed per mesh prim**, must collapse both the ~5
  within-drop payload-fan-out notices and across-drop repeats, and must **not** persist across
  sessions.

Verified here on disk (because these drive the memo-key correctness argument, which is the make-or-break):

- `FUsdGeomMeshTranslator::CreateAssets()` — `USDGeomMeshTranslator.cpp:1914`. On a mesh prim it
  builds `FGeomMeshCreateAssetsTaskChain` and enqueues it (`:1949-1951`); it does **not** complete it
  inline. Completion happens later in `Context->CompleteTasks()`.
- The expensive parse is `UsdGeomMeshTranslatorImpl::LoadMeshDescriptions(...)` inside the task
  chain's first task (`:1854-1862`) — this is the work O2 wastes.
- The content hash is computed in `UsdGeomMeshTranslatorImpl::CreateStaticMesh`
  (`:594-650`), then looked up via `Context.UsdAssetCache->GetOrCreateCachedAsset(PrefixedAssetHash, …, &bOutIsNew)`
  (`:664`). The `[THEATRE-SPIKE]` log at `:666` is the discriminator that proved O2 (`newBuild=0`).
- Cache API for the HIT path exists: `UUsdAssetCache3::GetCachedAsset(const FString& Hash)`
  (`USDAssetCache3.h:162`) and the O(1) reverse map `GetHashForAsset(const FSoftObjectPath&)`
  (`USDAssetCache3.h:187`).

---

## §1 — Content-hash anatomy (this is what the memo must be safe against)

The memo shortcuts the computation of `PrefixedAssetHash` (`CreateStaticMesh`, `:594-650`). To skip
that computation **safely**, the memo key must capture *every input that changes the hash*. Read from
source, the hash is:

```
PrefixedAssetHash =
    GetAssetHashPrefix(Prim, Context.bShareAssetsForIdenticalPrims)     // :650  — SHARE-PREFIX input
  + SHA1(
        for each LOD:  ComputeSHAHash(MeshDescription)                  // :600-604 — GEOMETRY
      , bShouldEnableNanite                                             // :626    — build flag
      , USD.MeshNormalRepairThreshold  (cvar, default 1.0)             // :629-633 — cvar
      , USD.SkipMeshTangentComputation (cvar, default false)           // :630-634 — cvar
      , bIsCollisionEnabled                                            // :642    — collision
      , CollisionApproximationType                                     // :643    — collision
    )
```

The `MeshDescription` bytes (`:600-604`) are the output of `LoadMeshDescriptions` (`:1854`), which is
itself driven by **`UsdToUnreal::FUsdMeshConversionOptions`** assembled at `:1845-1852` from the
translation context:

| Option (`:1845-1852`) | Source | Changes the MeshDescription (hence the hash)? |
|---|---|---|
| `TimeCode` | `Context->Time` | **Yes** for animated meshes — geometry sampled at a different time hashes differently |
| `PurposesToLoad` | `Context->PurposesToLoad` | **Yes** — controls which purpose subtrees are meshed |
| `RenderContext` | `Context->RenderContext` | **Yes** — selects the shading/geometry render context |
| `MaterialPurpose` | `Context->MaterialPurpose` | **Yes** — affects material-slot layout baked into the description |
| `bMergeIdenticalMaterialSlots` | `Context->bMergeIdenticalMaterialSlots` | **Yes** — changes slot topology |
| `AdditionalTransform` | task-chain ctor arg | **Yes** — folded into vertex positions (prototypes/instancers) |
| `SubdivisionLevel` | `Context->SubdivisionLevel` | **Yes** — more/less tessellation → different vertices |
| `bAllowInterpretingLODs` | `Context->bAllowInterpretingLODs` | **Yes** — LOD-variant parsing changes which/how many LODs are hashed |

**This is the kill shot for the brief's memo-key list.** The brief enumerated: primPath +
stageRootLayerIdentifier + contributing geo-layer identifier(s) + geo-revision proxy (the stamp) +
`bShouldEnableNanite` + the two cvars + collision settings. That list **omits the entire
`FUsdMeshConversionOptions` block and the share-prefix input** (`bShareAssetsForIdenticalPrims`). If
any of those differs between the drop that populated the memo and a later drop, the *true* hash
differs — but a memo keyed without them returns the **stale** hash → **wrong mesh, no crash.** That is
precisely the silently-stale failure class this whole effort exists to avoid.

The fix is not to enumerate-and-pray. It is to make the key **over-inclusive on purpose** (§2.2): fold
a digest of the full translation-option set into the memo key. An over-specific key can only ever cost
a correct re-parse (slow-but-right); an under-specific key ships wrong geometry. That asymmetry is the
entire design rule.

---

## §2 — The memo: value, key, lifecycle

### §2.1 — Value = the exact `PrefixedAssetHash` string (do not reconstruct it)

Because `GetHashForAsset(FSoftObjectPath)` is an O(1) reverse map (`USDAssetCache3.h:187`), the memo
stores the **verbatim `PrefixedAssetHash`** that the real parse produced, retrieved *after* the task
chain completes and the mesh is linked. On a HIT the translator feeds that exact string back into
`GetCachedAsset(hash)` (`USDAssetCache3.h:162`).

This eliminates a whole bug class: the memo never re-derives the hash from components, so there is no
risk of a plugin-side hash reconstruction drifting from the engine's `CreateStaticMesh` computation
across engine upgrades. The stamp and the other key components are used **only as a change-detector to
decide whether the stored hash is still valid** — never to recompute it.

### §2.2 — The full memo key (Deliverable 5)

```
MemoKey  = primPath
         ⊕ stageRootLayerIdentifier
         ⊕ ContributingGeoRevision            // the B-stamp component — see §3
         ⊕ bShouldEnableNanite
         ⊕ USD.MeshNormalRepairThreshold
         ⊕ USD.SkipMeshTangentComputation
         ⊕ CollisionSettingsDigest            // {bIsCollisionEnabled, ApproximationType}
         ⊕ bShareAssetsForIdenticalPrims      // feeds GetAssetHashPrefix (:650)
         ⊕ ConversionOptionsDigest            // digest of the FUsdMeshConversionOptions block (§1 table)
```

Why each component is present:

| Component | Why in the key | If omitted |
|---|---|---|
| `primPath` | the memo is per mesh prim; two prims are different assets | cross-prim collision → wrong mesh |
| `stageRootLayerIdentifier` | disambiguates the same prim path across two open stages | cross-stage collision |
| `ContributingGeoRevision` (B-stamp, §3) | the geometry-change detector: the *only* proxy for "did the source mesh change" | **stale geometry** (the core failure) |
| `bShouldEnableNanite` | hashed at `:626`; same geometry, different Nanite flag = different asset | wrong Nanite state |
| `USD.MeshNormalRepairThreshold` | hashed at `:633` | wrong normals |
| `USD.SkipMeshTangentComputation` | hashed at `:634` | wrong tangents |
| `CollisionSettingsDigest` | hashed at `:642-643` | wrong collision shape |
| `bShareAssetsForIdenticalPrims` | changes the hash **prefix** at `:650` | prefix mismatch → wrong/no hit |
| `ConversionOptionsDigest` | drives `LoadMeshDescriptions` → the MeshDescription bytes → the hash | **wrong geometry** (the gap the brief missed) |

`ConversionOptionsDigest` is a cheap hash of the `FUsdMeshConversionOptions` fields listed in §1
(TimeCode, PurposesToLoad, RenderContext, MaterialPurpose, bMergeIdenticalMaterialSlots,
AdditionalTransform, SubdivisionLevel, bAllowInterpretingLODs). These are read straight off the
`FUsdSchemaTranslationContext` — no parse required, so computing the digest stays cheap (the whole
point). Within a normal session these are stage-constant, so the digest is constant and the memo hits
across drops; if a user changes a stage-actor translation setting mid-session, the digest changes and
the memo **self-corrects** by falling through to a real parse that repopulates under the new digest.
That is the intended behavior: settings changes are rare and a one-time re-parse after one is correct.

**Design rule made explicit:** when unsure whether an input belongs in the key, **include it**. The
cost of an extra key component is at worst a correct re-parse; the cost of a missing one is shipped
wrong geometry. Over-key deliberately.

### §2.3 — Population sequencing (a correction to the brief's phrasing)

The brief says memo-MISS → `Super::CreateAssets()` then "populate memo via `GetHashForAsset`."
`Super::CreateAssets()` only **enqueues** the task chain (`:1951`); the hash does not exist until
`Context->CompleteTasks()` runs the chain and the mesh is linked. So the population point is **after
completion**, not immediately after `CreateAssets()` returns:

1. MISS path: call `Super::CreateAssets()` to enqueue the real chain (real parse, real build/lookup).
2. After the chain completes and the asset is linked to the prim, resolve the linked `UStaticMesh`,
   call `Context.UsdAssetCache->GetHashForAsset(mesh)` to get the exact `PrefixedAssetHash`, and
   `memo[MemoKey] = PrefixedAssetHash`.

The clean seam is a **`FTheatreGeomMemo::Record(MemoKey, PrefixedAssetHash)`** call placed at the
completion boundary (a post-task callback or a wrapper around the completion step). §8 requires this
same `Record` entry point to be callable from a future off-thread pre-build path, so it must not be
private to the notice-path miss branch.

3. HIT path (memo has a valid entry and all gates §4/§5/§6 pass): resolve
   `mesh = GetCachedAsset(memo[MemoKey])`; if non-null, `LinkAssetToPrim` and **reproduce the exact
   prim-linking side effects the task chain would have produced** (see §6 fidelity note), then return
   **without** enqueuing the chain. If `GetCachedAsset` returns null (asset evicted since population),
   treat as a MISS and fall through.

---

## §3 — Deliverable 1: `theatre:contentRevision` stamp semantics **[ONE-WAY DOOR]**

This is the ratifiable schema commitment. Three sub-decisions; recommendations given, lead ratifies.

### 3a. What the value IS

A **content revision token** authored at publish time whose only contract is:

> The token changes **iff** the layer's UE-translation-relevant content changes; identical token ⟹
> identical geometry for translation purposes.

- **Recommended:** a **content hash of the published payload** — simplest correct choice is a hash of
  the published layer file's bytes. Any change to the file yields a new token; an unchanged file
  yields the same token. This is trivially correct and impossible to get subtly wrong.
- **Monotonicity is NOT required** and must not be assumed — the memo uses the token only for
  **equality** (a change-detector), never ordering. State this so no consumer builds ordering logic on
  it.
- A random **publish UUID** (new every publish) is also *safe* — it over-invalidates on no-op
  republishes (same geometry, new token → memo miss → correct re-parse) — but strictly less efficient
  than a content hash for the "republished but unchanged" case. Recommend the content hash; accept the
  UUID as a valid fallback if computing a payload hash at publish is inconvenient.
- **The token need not match UE's `PrefixedAssetHash` algorithm.** It is not compared to the UE hash;
  it only decides whether the *stored* UE hash is still valid for this session. Decoupling the two is
  deliberate and keeps the publish side free of engine-version coupling.

### 3b. WHERE it is authored (locus)

**Recommended: layer metadata (`customLayerData["theatre:contentRevision"]`) on each published geo
layer**, not a prim attribute.

Rationale:

- The memo gate (§4) is "a valid stamp for **every contributing geo layer**." `customLayerData` is
  **per physical layer**, matching that gate 1:1. Readback walks the prim stack, and each stack entry
  names exactly one layer whose `customLayerData` is read directly — **no composition ambiguity** (a
  prim attribute composes across arcs, so its resolved value hides which layer supplied it).
- It is the natural publish-time write: publish emits one layer file and stamps *that* file.
- Granularity: one token per published layer. A multi-asset layer over-invalidates (any prim from that
  layer re-parses if the layer changes) — **safe**, just less efficient. Published single-asset payload
  layers (the foliage case) are exactly precise.

**Alternative (ratifiable):** a per-prim attribute `theatre:contentRevision` on the asset-root/mesh
prim in each layer, read as the **layer-local opinion** (via each `SdfPrimSpec` in the prim stack, not
the composed value). More precise (no multi-asset over-invalidation) but more complex to author and
read correctly. Recommend layer metadata unless multi-asset payload layers prove common enough that
over-invalidation measurably hurts.

### 3c. HOW the translator reads it back (for all contributing geo layers)

For the mesh prim:

1. Walk `prim.GetPrimStack()` → the ordered list of `SdfPrimSpec`s contributing to the prim.
2. For each spec, take its owning `SdfLayer`. Deduplicate layers.
3. **Which layers count as "contributing geo layers":** conservatively, **every layer in the prim
   stack** counts (§4 explains why this over-conservative choice is the safe one). For each, read
   `layer.customLayerData["theatre:contentRevision"]`.
4. If **every** contributing layer yields a valid non-empty token → compose them into
   `ContributingGeoRevision` = the tokens concatenated in a **canonical order** (sorted by layer
   identifier, so the composition is deterministic regardless of stack ordering). This is the geo
   component of the memo key (§2.2).
5. If **any** contributing layer lacks a resolvable token, or the stack cannot be resolved → **no
   `ContributingGeoRevision`; fall through to a real parse** (§4).

The readback is pure metadata reads over the already-composed prim stack — **no geometry parse** — so
it stays cheap, preserving the O2 win.

---

## §4 — Deliverable 2: fall-through-to-slow-when-absent **[SAFETY INVARIANT]**

> **INVARIANT B-1 (memo engagement).** The memo engages for a mesh prim **only if** a valid
> `theatre:contentRevision` token is resolvable for **every** contributing geo layer of that prim,
> **and** every other memo-key component (§2.2) is resolvable, **and** the dirty-layer gate (§5) and
> the blast-radius guard (§6) both pass. If **any** of these is absent, ambiguous, or
> unresolvable — for any reason — the translator takes the **stock slow path** (`Super::CreateAssets()`,
> real parse). Absence is never treated as "unchanged."

Consequences of B-1:

- An unstamped asset (pre-back-fill, §7) → every drop is a correct real parse. No speedup, no
  staleness. The library simply doesn't get faster until re-stamped.
- A partially-stamped composition (asset stamped, but a shot-override layer on the mesh prim is not) →
  fall through. Safe.
- The "every contributing layer" quantifier is what makes an in-place republish safe: republishing any
  contributing layer changes that layer's token (3a), which changes `ContributingGeoRevision`, which
  changes the memo key → miss → re-parse → the memo repopulates under the new key. There is no path by
  which a changed layer keeps a stale token *and* keeps its old memo entry, because the token change
  moves the key.

This invariant is the reason the design is correct-by-construction rather than correct-by-vigilance:
the fast path is gated behind a conjunction of positive resolutions, and the default for every failure
is the stock behavior that exists today.

---

## §5 — Deliverable 3: the dirty-layer gate

Live editing is the staleness case a stamp alone does **not** cover: an artist edits a contributing
layer in-editor (unsaved), so its geometry differs from what the on-disk token describes, yet the
token still reads as the published value.

> **INVARIANT B-2 (dirty-layer gate).** If **any** contributing geo layer of the mesh prim is dirty
> (has unsaved in-memory edits) or is an anonymous/in-memory layer, the memo is **skipped** for that
> prim → real parse.

Detection (USD-native, no parse):

- For each contributing `SdfLayer` gathered in §3c, check `layer.IsDirty()` (Sdf tracks the
  authored-since-save state) and `layer.IsAnonymous()` (in-memory/session layers have no stable
  published identity or token). Either true → skip the memo.
- The session layer and any transient sublayers are anonymous/dirty by nature, so any mesh prim whose
  stack includes a live-authored spec is automatically excluded. This kills the live-edit staleness
  case without special-casing it.

B-2 is a subset of B-1's "resolvable for every contributing geo layer" — a dirty/anonymous layer has
no trustworthy published token — but is called out separately because it is the specific failure the
mtime-proxy alternative could not cover, and because the check is a distinct API (`IsDirty` /
`IsAnonymous`) that the reviewer gate (§10) must confirm is present.

---

## §6 — Deliverable 4: blast-radius gating (non-Theatre / unstamped stages)

The override is editor-wide (§0). A non-Theatre user opening an arbitrary USD stage gets
`FTheatreGeomMeshTranslator` on **every** mesh. The contract:

> **INVARIANT B-3 (non-Theatre transparency).** For any stage that does not present valid
> `theatre:contentRevision` stamps on the contributing layers, the override's behavior is
> **byte-identical to stock `FUsdGeomMeshTranslator`.**

B-3 falls out of B-1 automatically: an unstamped stage never satisfies the §4 conjunction, so **every
mesh takes `Super::CreateAssets()`** — the stock path — and the memo is never consulted for output.
The override adds only:

1. a cheap metadata probe per mesh prim (walk the prim stack, read `customLayerData`), which on an
   unstamped stage finds nothing and falls through; and
2. the memo `Record` after completion **only** on the paths that were memo-eligible — an unstamped
   stage records nothing.

**Guard specification (belt-and-suspenders on top of B-1):** gate memo eligibility on an explicit
front-door predicate evaluated **before** any memo work:

- `IsMeshPrim()` and not a skip case (mirror the stock early-outs at `:1918-1947`: draw-mode,
  collision mesh, skinnable-skip, instance-skip) — if the stock path would early-out, do **not**
  intercept; call `Super::CreateAssets()`.
- The `ContributingGeoRevision` resolves (§3c) **and** B-2 passes. Otherwise `Super::CreateAssets()`.

Because the fast path is entered only when *all* of these hold, and every one of them is false on a
stock/non-Theatre stage, such a stage is provably identical to today. The **non-Theatre-stage safety
test** (§10) is the mechanical proof: open a stock USD stage with the override registered and assert
the produced `UStaticMesh` set and the per-mesh render data are identical to the same stage with the
override unregistered.

Fidelity note (build-time, flagged for the reviewer gate, not resolved here): the HIT path must
reproduce **exactly** the prim-linking side effects the task chain produces on a normal drop —
`LinkAssetToPrim`, the `UUsdMeshAssetUserData` on the asset, and any material-slot assignment the
chain performs from `LODIndexToMaterialInfo`. A HIT that links the mesh but skips a side effect the
chain would have done is a silent divergence. The safe construction is to **factor the task chain's
post-build linking step so both the HIT path and the normal completion path call the same code**,
rather than re-implementing it in the override. This is an implementation constraint for
unreal-engineer and a mandatory code-reviewer checklist item (§10).

---

## §7 — Deliverable 6: back-fill pass (ticket **T-C**, publish/Python side)

The existing published library has no `theatre:contentRevision`. Per B-1, those assets simply take the
correct slow path until stamped — **no regression, no speedup**. Back-fill is what unlocks the win.

- **Owner:** publish/Python side (`stagelib`/publish tooling), **not** UE. This preserves the thesis:
  UE writes zero catalog artifacts; the stamp is authored where every other published-asset property
  is authored.
- **Scope:** a batch pass over published payload layers on `T:` that, for each layer, computes the
  content token (3a — recommend the payload file-byte hash) and writes it to that layer's
  `customLayerData["theatre:contentRevision"]` (3b).
- **Idempotent + safe to re-run:** re-stamping a layer whose bytes are unchanged writes the same
  token, so re-runs are no-ops; a layer whose bytes changed since a prior stamp gets a new token
  (which is exactly correct — it should invalidate). Because the write itself changes the file, the
  tool must compute the token over the **geometry-relevant content**, or over the file **excluding**
  the `customLayerData` slot it is about to write, to avoid a self-referential token that changes on
  every run. (Simplest robust rule: hash the layer's flattened geometry specs, or hash the file bytes
  with the `theatre:contentRevision` entry stripped/zeroed. Reviewer must confirm the token is stable
  across re-runs of an unchanged asset — otherwise back-fill churns tokens and defeats the memo.)
- **Rollout:** back-fill is decoupled from the UE build. Ship the translator first (it is safe and
  inert on unstamped assets); run T-C to stamp the library incrementally; the speedup appears
  per-asset as each is stamped. No coordinated cutover, no flag day. An asset re-published through the
  normal publish path after T-C ships is stamped by the publish tool going forward (fold the stamp
  write into the standard publish so new assets are born stamped).
- **Pre-back-fill translator behavior:** exactly today's behavior (B-1 fall-through). This is the
  property that lets the two efforts ship independently.

**Publish-discipline gap to name (why B-stamp beats the mtime proxy):** the mtime proxy was rejected
because it was only as safe as the weakest customer's publish discipline (in-place republish with
preserved mtime → silently-stale geometry). The B-stamp moves the trust boundary to an **explicit
authored token the publish tool controls** — but that only holds if publish **always** re-stamps on
content change. The single publish-side discipline the whole contract rests on:

> **Every publish that changes a layer's geometry MUST write a new `theatre:contentRevision`.**

Recommend enforcing this by making the stamp write an **integral, non-optional step of the publish
atomic** (not a separate opt-in pass), so a content change cannot land without a token change. A
content-hash token (3a) makes this automatic — the token is a function of the content, so it cannot
lag the content. This is the strongest reason to prefer the content-hash form over a UUID: correctness
does not depend on the publisher remembering to bump it.

---

## §8 — Deliverable 7: integration hook for a future "Part C" pre-warm

Part C (pre-build off the game thread, feasibility under separate investigation — see
`.crew/design/04-nanite-prewarm-ddc.md` for the DDC half) wants a first drop to skip **both** the
parse (this memo) and the cook (Nanite DDC). Design the memo so a pre-build path can populate it — do
**not** design Part C here.

Requirement on this design: the memo's population entry point (§2.3, `FTheatreGeomMemo::Record`) must
be **callable from outside the notice-path miss branch**. Concretely:

- The memo is a **session store with a public two-method surface**: `TryGet(MemoKey) -> optional<hash>`
  and `Record(MemoKey, hash)`. Neither method assumes it is being called from `CreateAssets()`.
- A Part C pre-build path that (on any thread, then marshalled to the game thread for the cache touch)
  runs the identical translation to warm the Nanite DDC will, as a byproduct, have computed the same
  `PrefixedAssetHash` for the same `MemoKey`. It calls `Record(MemoKey, hash)` so the artist's first
  drop is a memo HIT **and** a DDC hit — skipping parse and cook together.
- The `MemoKey` derivation (§2.2) must therefore be a **pure function of (prim, stage-context)** that
  Part C can call with the same inputs — it must not depend on hidden state private to the notice
  drain. Keep the key-derivation function free-standing and reusable.
- Threading: the memo store is game-thread-only for read/write to match the cache's game-thread
  constraint (`GetCachedAsset`/`GetHashForAsset` are game-thread-only per their headers). A Part C
  worker computes off-thread but **marshals the `Record` call to the game thread** — same discipline
  as the `TheatreAgentBridge` `/exec` hop. The memo API must not invite off-thread mutation.

That is the entire Part C seam: a reusable key function + a public `Record`. No Part C mechanism is
designed here.

---

## §9 — Honest risk register (hard-tier)

| # | Risk | Severity | Mitigation in this design |
|---|---|---|---|
| R1 | **Under-specified memo key** ships stale geometry (the brief's list omitted conversion options + share-prefix). | **Critical** | §2.2 over-inclusive key + `ConversionOptionsDigest`; design rule "over-key deliberately." |
| R2 | HIT path skips a task-chain side effect (material assignment, user data) → subtly wrong asset linkage. | High | §6 fidelity note: factor the linking step so HIT and normal completion share code; mandatory reviewer item. |
| R3 | Publish fails to re-stamp on a content change → stale token → stale geometry. | High | §7: make stamp write integral to the publish atomic; prefer content-hash token so it can't lag content. |
| R4 | `GetPrimStack` includes layers that don't actually author geometry (transform-only overrides), so a legit unstamped transform layer defeats the memo. | Low (perf only) | Accepted: over-conservative "every stack layer must be stamped" trades some speedup for guaranteed safety. Refining to geo-authoring-only layers is itself risky (must classify geo-affecting attrs) and is **not** in scope. |
| R5 | Cached asset evicted between `Record` and a later HIT → `GetCachedAsset` returns null. | Low | §2.3: null HIT is treated as a MISS → fall through. No crash, no staleness. |
| R6 | Engine upgrade changes the `PrefixedAssetHash` algorithm; stored hashes from a prior session would be wrong. | None | Memo is session-scoped in-memory (never persisted); a new session recomputes. The stamp is decoupled from the UE hash algorithm (§3a) so it survives upgrades. |
| R7 | Multi-asset payload layer over-invalidates on any change. | Low (perf) | Accepted; §3b. Per-prim-attribute alternative available if it bites. |

**The one thing that must not be waved through:** R1. The brief's memo-key list is incomplete, and the
missing components (`FUsdMeshConversionOptions` + `bShareAssetsForIdenticalPrims`) sit on the
silently-stale failure path. If the eventual build keys the memo on the brief's list verbatim, it is a
latent correctness bug. §2.2 is the corrected contract and must be the built one.

---

## §10 — Verification & mandatory review gates

Because this is a correctness one-way door, the build is gated on:

1. **code-reviewer on the invalidation path** — checklist:
   - Memo key includes **all** §2.2 components (explicitly confirm `ConversionOptionsDigest` and
     `bShareAssetsForIdenticalPrims` are present — the two the brief omitted).
   - HIT path reproduces the task chain's linking side effects via **shared code**, not a
     re-implementation (R2).
   - B-1/B-2/B-3 conjunction is evaluated **before** any fast-path work, and every failure branch calls
     `Super::CreateAssets()`.
   - Dirty/anonymous detection uses `SdfLayer::IsDirty`/`IsAnonymous` on every contributing layer.
   - Null `GetCachedAsset` on a HIT falls through (R5).
2. **Non-Theatre-stage safety test (qa-engineer)** — the mechanical proof of B-3: open a stock USD
   stage (no Theatre stamps) with the override **registered**, and assert the produced `UStaticMesh`
   set + per-mesh render data are **identical** to the same stage with the override **unregistered**.
   This is the regression fence for the editor-wide blast radius.
3. **Within-drop collapse test** — a single drop's ~5 payload-fan-out notices for one mesh prim must
   parse **once** (first notice MISS populates; the rest HIT). Assert exactly one `LoadMeshDescriptions`
   for the prim per drop.
4. **Republish-invalidation test** — stamp an asset, drop it (populate memo), change its geometry +
   re-stamp on disk, drop again in the same session → the second drop must **re-parse** (new token →
   new key → miss), not serve the stale mesh. This is the direct test that the B-stamp actually gates
   correctly.
5. **Back-fill token-stability test (T-C)** — re-running the back-fill on an unchanged asset produces
   the **same** token (no churn); changing geometry produces a different token.

---

## Ratification record

_Pending lead sign-off. The ratifiable decisions are consolidated in
`.crew/design/07-ADR-contentrevision-stamp.md`._
