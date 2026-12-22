# ADR — DDC Cache Posture & Config Surface for the Nanite First-Cold-Build Tail

**Status:** Proposed — awaiting lead ratification. **One-way door.**
**Companion analysis:** `.crew/design/04-nanite-prewarm-ddc.md` (analyses 1–5, honest verdict,
(a)-vs-(b) recommendation). This ADR is the ratifiable decision; the design doc is the evidence.
**Context version:** UE 5.8 / USD 26.03 source build; all `Config/BaseEngine.ini` and
`Source/Developer/DerivedDataCache/` citations read on disk 2026-07-24.

---

## Context

Dropping a heavy Nanite asset triggers a cold Nanite build that blocks the editor game thread for
minutes via the synchronous `FUsdSchemaTranslationContext::CompleteTasks` spin-loop
(`Plugins/Runtime/USDCore/Source/USDUtilities/Private/Objects/USDSchemaTranslator.cpp:174-217`).
Repeat drops of the same asset already reuse (content-hash cache + DDC + persistent
`UUsdAssetCache3`). The remaining pain is the **first cold build of each distinct asset**. We make
the drop-time `RenderData->Cache()` (`USDGeomMeshTranslator.cpp:735`) a **hit** by warming the DDC
earlier/elsewhere. Two customer-facing commitments must be ratified because they are expensive to
reverse once studios deploy against them: **D1** the config surface, **D2** the T:-invariant.

The honest ceiling on the win (design doc §1): pre-warm kills the multi-minute build term but leaves
an irreducible residual GT hitch (mesh-description parse+hash, render-state flush, DDC deserialize,
GPU resource init) roughly equal to today's **repeat-drop** hitch. Pre-warm is **necessary but not
sufficient** for full responsiveness. Ratify against the achievable bar.

---

## Decision D1 — Stand on UE-native DDC config; mint zero Theatre keys

Theatre's cache posture is **UE Derived Data Cache**, configured through **UE 5.8's own DDC config
surface**. Theatre introduces **no new DDC configuration keys**. Studios wire their cache tiers
through the engine's native env-var / editor-setting / command-line overrides. The
local→shared→cloud **layering is already native** (the ordered read graph
`Default=(ProjectPak, EnginePak, ZenLocal, Local, ZenShared, Shared, Cloud)`,
`BaseEngine.ini:2771`; writes propagate to all writable stores).

**The contract keys Theatre documents and depends on** (this is what becomes hard to change):

| Tier | Env override (recommended deployment surface) | Editor setting | Command-line | Store def |
|---|---|---|---|---|
| **Local** (default; always present) | `UE-LocalDataCachePath` | `LocalDerivedDataCache` | `-LocalDataCachePath=` | `BaseEngine.ini:2866` |
| **Shared** (FileSystem UNC) | `UE-SharedDataCachePath` | `SharedDerivedDataCache` | `-SharedDataCachePath=` | `:2868` |
| **ZenShared** | `UE-ZenSharedDataCacheHost` | — | `-ZenSharedDataCacheHost=` | `:2824` → `[StorageServers] Shared` `:2741` |
| **Cloud** (Unreal Cloud DDC) | `UE-CloudDataCacheHost` (+ OAuth overrides on the `Cloud` store) | — | `-CloudDataCacheHost=` | `:2849` → `[StorageServers] Cloud` `:2742` |

Override resolution is in `FileSystemCacheStore.cpp:3020-3064` (Path `:3020`, `EnvPathOverride`
`:3022-3024`, `CommandLineOverride` `:3036`, `EditorOverrideSetting` `:3043-3045`), and for
Zen/Cloud in `ZenCacheStore.cpp:2352` / `HttpCacheStore.cpp:3434`. Active graph selected by `-DDC=`
or the read-only `DDC.Graph` cvar (`DerivedDataBackends.cpp:698,705`).

**Default behavior with nothing configured:** the `Local` store alone
(`Path=%ENGINEDIR%DerivedDataCache`). A solo/indie seat therefore works **out of the box, no shared
infra**: its local DDC warms after the first drop of each distinct asset; repeat drops and repeat
sessions are hits. This is the mandated default.

**Recommended (not mandated) network tier:** `ZenShared` or Unreal Cloud DDC for heavy Nanite blobs;
FileSystem `Shared` UNC as the simplest entry point (tradeoff table in design doc §2). **For the
organic first-touch warm model (W1/(a)) the shared tier must be writable by artist seats** — a
read-only shared tier implicitly requires the (b) farm.

**`bUseHashAsGuid` is not exposed.** It is a per-call flag (`StaticMesh.h:1658`) already set `true`
by the USD translator (`USDGeomMeshTranslator.cpp:1541`); it is what makes DDC keys content-derived
and shareable. Load-bearing, not customer-tunable.

### Why one-way

Once customers bake `UE-SharedDataCachePath` (or the Zen/Cloud host env vars) into seat provisioning
and studio deployment docs, "the Theatre way to wire caching" is those keys. Later minting
`Theatre.Cache.*` keys or a Theatre DDC settings object would break every deployment. We ratify the
**absence** of a Theatre-specific surface as deliberately as its presence.

### Rejected alternatives

- **Invent a Theatre DDC config surface** (`Theatre.Cache.Mode = Local|Shared|Cloud`, custom paths)
  layered over UE's DDC. Rejected: forks configuration, duplicates a battle-tested engine surface,
  and creates two places a cache can be misconfigured. Over-engineering; the native surface already
  models exactly local→shared→cloud.
- **Cite the pre-5.8 `[DerivedDataBackendGraph]` schema.** Rejected as *factually wrong for 5.8* —
  that section/`Boot=` node no longer exist as authored config in this build (verified). Documenting
  it would send customers editing dead config.
- **Mandate a single backend (e.g. force Unreal Cloud DDC).** Rejected: a solo seat has no cloud;
  the default must be zero-infra `Local`. Studios choose their network tier.

---

## Decision D2 — T:-invariant: warm output is DDC-only, never `T:`

**Invariant (verifiable):** every byte the pre-warm/build path emits lands in a store named in
`[DerivedDataCacheStores]`, whose resolved `Path`/`Host` is **disjoint from `T:` by configuration**;
the source USD on `T:` is opened **read-only** and the warm path **authors nothing**. No UE artifact
ever reaches `T:`.

**Basis:** DDC writes target only the active-graph stores (`Local` = engine/local path, shared tier =
studio backend) — none is `T:`; `RenderData->Cache()` writes through the DDC interface keyed by
content hash, never to a source-derived path; the warm path is the read-only translation path (reads
geometry, triggers `Cache()`, holds no write edit-target on any catalog layer).

**Acceptance tests (the invariant is not "asserted," it is checked):**
1. Active-graph store `Path`/`Host` values contain no `T:` reference.
2. Procmon/filesystem audit of a warm run shows **zero writes under `T:`**.
3. The persistent `UUsdAssetCache3` on-disk location is asserted **not on `T:`** (the one on-disk
   cache to verify; defaults to a project/local path).
4. For the (b) farm: the commandlet runs with **no writable edit-target on catalog layers**.

### Why one-way

The hard thesis (USD composition is the single source of truth; UE produces zero catalog artifacts)
is a product-defining promise to VFX-studio customers. Violating it — a stray UE artifact on `T:` —
forks the source of truth and breaks the thesis. The invariant is cheap to hold and expensive to
walk back after customers rely on "your engine never writes to our catalog."

---

## Consequences

- **Positive:** first-cold-build multi-minute freeze becomes a once-per-studio-per-asset cost under
  W1/(a); config-only; zero new Theatre code for the baseline; solo seats work unchanged; the
  T:-invariant is preserved and testable.
- **Negative / accepted:** the residual per-drop hitch is irreducible via caching (design doc §1,
  V1) — pre-warm does not deliver full responsiveness. Engine upgrades / settings changes invalidate
  keys and cause a first-touch rebuild storm (design doc §3), self-healing under (a), or pre-empted
  by (b) at upgrade time. A read-only shared tier silently disables organic warming (must be a
  documented studio choice).
- **Deferred:** the (b) farm/commandlet pre-warm (its own small Theatre config surface: warm-pass
  enable + catalog scope) is gated on a measured need — hero-asset intolerance or an engine-upgrade
  storm — and must run the **identical** editor translation path to avoid warming keys nobody hits.

---

## Ratification checklist for the lead

1. **V1 verdict accepted?** The achievable bar is "kill the multi-minute tail," measured against the
   repeat-drop-today anchor — not "no perceptible hitch." (If the real bar is the latter, escalate
   the out-of-scope translation-path question; do **not** expect this ADR to reach it.)
2. **D1 accepted?** UE-native DDC keys as Theatre's contract; zero Theatre DDC keys; env-var
   overrides as the recommended deployment surface; `Local`-only as the out-of-box default.
3. **W1 accepted?** Ship (a) shared/organic; defer (b) farm as a measurement-gated accelerator.
4. **D2 accepted?** T:-invariant with the four acceptance tests as the verification bar.
5. **Preferred network tier** to lead the deployment docs with: FileSystem `Shared` UNC (simplest) vs
   `ZenShared` / Unreal Cloud DDC (best for heavy Nanite) — studio's call, Theatre documents all.

> **Ratification record:** _pending._
