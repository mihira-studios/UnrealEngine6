# Nanite First-Cold-Build Tail — Pre-Warm DDC Posture & Config Surface

**Status:** Design for ratification. **DESIGN ONLY — no pipeline/config code is shipped by this
document.** The D1 config surface (ADR, `.crew/design/05-ADR-ddc-cache-posture.md`) is a **one-way
door** and must be ratified by the lead before anything ships.
**Charter:** make the artist's drop-time `FStaticMeshRenderData::Cache()` a DDC **hit**, so the cold
Nanite build is paid earlier/elsewhere (ideally once per studio), not on the artist's game thread at
drop time. Scoped to the **first cold build of each distinct asset**; repeat-drop reuse is assumed
working (separate spike).
**Hard thesis (inherited, non-negotiable):** UE produces **zero catalog artifacts**; the USD
composition is the single source of truth; the catalog root is `T:`. Offline-bake-and-reference is
**rejected** — it forks the source of truth.

All engine citations are relative to `C:\dev\UnrealEngine\Engine\`, read from source on disk
2026-07-24 against this **UE 5.8 / USD 26.03 source build** (version confirmed in
`.crew/design/01-usd-notice-diff-derisk.md`). Facts the brief supplied as *given* (cache already
content-hashed, `bShareAssetsForIdenticalPrims=true`, DDC-backed Nanite build, persistent
`UUsdAssetCache3`, placeholder/"cube-while-building" killed) are **not re-derived here**; the
citations below re-verify the *translation-path* facts that the residual-hitch verdict rests on,
because that verdict is the make-or-break finding.

---

## Decisions requiring ratification

| # | Decision | Door | Section / ADR |
|---|---|---|---|
| **D1** | **Cache posture = UE-native DDC, configured through UE 5.8's native DDC surface. Theatre mints ZERO new DDC config keys.** The studio wires its shared tier through the engine's own env-var/editor/command-line overrides (`UE-SharedDataCachePath`, `UE-CloudDataCacheHost`+OAuth, …). Default with nothing set = the always-present `Local` store = works out of the box for a solo/indie seat. | **One-way** (customer deployments bake in whatever keys we document as "the Theatre way") | **ADR (05), §4** |
| **D2** | **T:-invariant.** All warm/build output lands in the DDC store(s) named in `[DerivedDataCacheStores]`, whose paths are disjoint from `T:` by configuration; the warm path opens `T:` read-only and authors nothing. No UE artifact ever reaches `T:`. | Invariant (verifiable) | **ADR (05), §5** |
| **W1** | **Warm mechanism = (a) shared/network DDC + organic first-touch, as the baseline.** (b) active farm/commandlet pre-warm is deferred as an optional, measurement-gated accelerator that writes to the *same* shared DDC (a) reads from — **not** an alternative to it. | (a) is config-only & reversible; (b) is a later, scoped build | **§2** |
| **V1** | **Honest verdict: pre-warm is necessary but NOT sufficient for "editor stays fully responsive."** It converts a multi-minute freeze into a residual hitch it cannot remove (the `CompleteTasks` spin-loop is synchronous on the game thread by construction). The residual hitch on a warmed first-drop ≈ the hitch users already feel on a **repeat-drop today**. Ratify pre-warm only if that number is acceptable. | Finding (gates the whole pivot) | **§1** |

> **Ratification record:** _pending lead sign-off._

---

## §1 — Residual game-thread hitch on a HIT (the make-or-break analysis)

**Question the brief flagged as most likely to sink the design:** a DDC *hit* still runs
`CompleteTasks` on the game thread, and PreBuild/PostBuild resource-init + render-state recreate are
GT/RT-bound even on a hit. What freeze actually remains on a warmed hit for a heavy Nanite asset?

### The critical path, from source (this is where the build cannot be moved off the GT)

The USD notice is delivered synchronously on the authoring (game) thread; `OnUsdObjectsChanged`
drives translation inline, and a translator ends with `Context->CompleteTasks()`
(`Plugins/Importers/USDImporter/Source/USDSchemas/Private/USDGeomMeshTranslator.cpp:1980`;
same inline call in `USDGeomPrimitiveTranslator.cpp:181`). `CompleteTasks` is a **synchronous
spin-loop** that drives every task chain — *including the "Async" Build task* — to `Done` on the
calling thread before returning, itself wrapped in a `FScopedSlowTask`
(`Plugins/Runtime/USDCore/Source/USDUtilities/Private/Objects/USDSchemaTranslator.cpp:174-217`,
`while (!bFinished)` at :190, slow task at :178). So the game thread is blocked until the whole
chain finishes, hit or miss.

The static-mesh task chain (`USDGeomMeshTranslator.cpp:1531-1632`, `FBaseBuildStaticMeshTaskChain::SetupTasks`):

| Task | Launch policy | What it does on a **warmed HIT** | Cost paid at drop time regardless of DDC warmth? |
|---|---|---|---|
| **Commit mesh description** | Async (awaited by spin-loop) | `CommitMeshDescription` with `bUseHashAsGuid = true` (`:1541`) | **Yes.** The USD geometry must be parsed into an `FMeshDescription` and hashed — the hash *is* the DDC key. You cannot look up the key without building the mesh description. Not removed by pre-warm. |
| **PreBuild** | **Sync (main thread)** (`:1560-1570`) | `FStaticMeshComponentRecreateRenderStateContext` ctor (`:1564`, flushes rendering, recreates render state for all components using the mesh) + `ReleaseResources()` + **`ReleaseResourcesFence.Wait()`** (`:706-707`) | **Yes.** Render-thread fence wait / render-state flush. GT-blocked. Not removed by pre-warm. |
| **Build** | Async (awaited) | `RenderData->Cache(RunningPlatform, …)` (`:735`). On a HIT this **deserializes** the cached `FStaticMeshRenderData` incl. Nanite pages from the DDC store; on a MISS it runs the full cold cluster/DAG build (minutes). | The **build** is what pre-warm removes. The **deserialize** remains — and is network-bound on a shared/cloud tier. |
| **PostBuild** | **Sync (main thread)** (`:1621-1631`) | `InitResources()` (`:784`, enqueues GPU upload of vertex/index/Nanite root pages) + `RecreateRenderStateContextPtr.Reset()` (waits for render-state recreation) | **Yes.** GT enqueues + RT resource init. Not removed by pre-warm. |

### Verdict (honest)

Pre-warm removes exactly one term — the cold Nanite **cluster/DAG build** inside `RenderData->Cache()`
— which is the multi-minute term. It does **not** remove:

1. USD → `FMeshDescription` parse + hash (needed to compute the key — *inherent*, cannot be cached away);
2. the PreBuild render-state flush + `ReleaseResourcesFence.Wait()` (GT/RT-bound);
3. the DDC **deserialize** of the Nanite payload (local-disk fast; **network-bound on a shared/cloud hit** — tens-to-hundreds of MB for a heavy asset);
4. PostBuild `InitResources()` GPU upload + render-state recreate (GT/RT-bound).

**So: pre-warm turns a multi-minute freeze into a residual hitch of order hundreds-of-ms to a
couple of seconds for a heavy asset — not zero, and not guaranteed sub-frame.** The `CompleteTasks`
spin-loop is synchronous on the game thread *by construction* and pre-warm cannot move it off. The
brief already rules out fixing that through the translation path, and confirms it (PreBuild/PostBuild
are GT/RT-bound "regardless of cache hit or miss"). Therefore:

- Pre-warm **MEETS** the bar "the editor no longer freezes for minutes on the first drop of a
  distinct asset."
- Pre-warm does **NOT** meet a strict bar "the editor stays fully responsive / no perceptible
  hitch." It is **necessary but not sufficient** for full responsiveness. The remainder is a
  translation-path concern that is explicitly out of scope and, per the brief, not achievable
  through that path.

### The testable anchor (do this before ratifying the pivot)

The residual work on a **pre-warmed first-drop** is the *same* work already paid on a **repeat-drop
today** — repeat drops already hit the persistent `UUsdAssetCache3` + local DDC and skip only the
cold build. Therefore:

> **The hitch on a pre-warmed first-drop ≈ the hitch on a repeat-drop of the same asset today.**

This is measurable *right now* with no new code: drop a heavy asset twice, time the second drop.
That number is the post-pivot first-drop experience. **Ratify pre-warm only if that number is
acceptable.** If repeat-drops today still hitch unacceptably, pre-warm inherits that hitch and **no
DDC posture will fix it** — the responsiveness problem then lives in the translation path (GT-bound
`CompleteTasks` + resource init), which is out of scope here and, per the brief, not reachable by
caching. That would be an escalation, not a redesign of this document (see §Escalation).

---

## §2 — Warm mechanism + key match: (a) shared DDC organic vs (b) active farm

### The constraint both options share (the key-match reality)

The DDC key for a static mesh is **engine-version + target-platform + content-hash** specific. The
content hash is derived from the `FMeshDescription` + build settings, made **stable and shareable**
by `bUseHashAsGuid = true` (`USDGeomMeshTranslator.cpp:1541`) — a random GUID would make the key
per-instance and unshareable, so this one flag is what makes cross-machine/cross-session reuse
possible at all. Consequence: **for a warm output to be reused by the artist's drop, the warm
process must produce the identical `FMeshDescription` + build settings** — which means it must run
the **same USD→StaticMesh translation code path**, on the **same engine build**, against the **same
USD asset**, with the **same project translation settings** (Nanite enable, LOD interpretation,
render context, feature level, material settings that affect the mesh). Only then does
`RenderData->Cache()` compute the same key and land where the artist's identical computation will
find it. This constraint is the dividing line from the rejected offline approach (see §Steer).

### (a) Shared/network DDC + organic first-touch — RECOMMENDED baseline

Point every seat's shared DDC tier at a common studio backend. UE's read graph
(`Default=(ProjectPak, EnginePak, ZenLocal, Local, ZenShared, Shared, Cloud)`,
`Config/BaseEngine.ini:2771`) walks local tiers first, then the shared/cloud tiers; **writes
propagate to all writable stores**. So the first artist to drop asset X: local miss → shared miss →
cold build → `RenderData->Cache()` **write-through to local + shared**. Every subsequent artist on
any seat: local miss → **shared HIT** → deserialize. Every subsequent drop on the *same* seat: local
HIT.

- **Key match is automatic and risk-free** — it is *literally the artist translation path* producing
  the key, so there is no way for the warmed key to diverge from the consumed key.
- **Cost:** exactly one artist eats each distinct asset's cold build once, studio-wide (until an
  engine/settings change — §3). That build is a gift to everyone else.
- **Infra:** config-only. No new service, no new code. Composes with the content-hash cache and DDC
  the brief confirms already work.

### (b) Active farm / commandlet pre-warm — DEFERRED optional accelerator

A headless UE process (commandlet) enumerates the `T:` catalog, stages each asset, and drives the
**real editor translation** to force `RenderData->Cache()` cold, writing to the shared DDC — so no
artist ever eats a cold build.

- **Real hazard:** if the farm's translation settings/engine build drift from the artist editor's,
  the farm warms a key **nobody hits** — infra that silently does nothing while reporting success.
  A silent-DDC-miss storm behind a green farm job is a nasty failure mode. (b) is only safe run as
  "**drive the identical editor translation headlessly**," never as "produce assets."
- **When (b) earns its keep:** (i) a coordinated **engine upgrade** (§3) — warm the whole catalog on
  the farm against the new build *before* rolling it to artists, so no one eats the post-upgrade
  storm; (ii) very heavy hero assets where even one artist eating one cold build is intolerable;
  (iii) a large catalog going into production simultaneously.

### Recommendation (W1)

**Ship (a). Defer (b) as a measurement-gated accelerator that writes to the same shared DDC.** (a)
satisfies the charter ("pay the cold build ideally once per studio" → once-per-studio-per-asset),
is reversible config, and has zero key-match risk. (b) is an optimization *on top of* (a), not an
alternative — it fills the same store (a) reads. Do not build (b) until a measured need appears
(hero-asset intolerance, or an engine-upgrade storm the studio won't absorb organically). Leave a
clean seam: (b) is a `cicd-engineer`/`deployment-engineer` commandlet + schedule, gated on the
identical-translation-settings discipline above.

### The one config fork (a) forces — surface it

For (a), the shared tier must be **writable by artist seats** (UE stores honor `ReadOnly`/`WriteOnly`
flags). If a studio locks its shared tier read-only (farm-populate-only), it has *implicitly chosen
(b)* and must run the farm — organic first-touch cannot fill a read-only store. This is a deliberate
studio choice and belongs in the deployment docs, not a silent default.

### Which shared backend (tradeoff, studio's call)

| Tier | 5.8 store | Stand-up cost | Heavy-Nanite-blob suitability |
|---|---|---|---|
| **FileSystem `Shared` (UNC/SMB)** | `Shared=(Type=FileSystem, … Path=?EpicDDC, EnvPathOverride=UE-SharedDataCachePath)` (`BaseEngine.ini:2868`) | Lowest — a network share + one env var | Worst — SMB file-locking and large-blob transfer scale poorly for hundreds-of-MB Nanite payloads |
| **`ZenShared`** (Zen cache server) | `ZenShared=(Type=Zen, ServerID=Shared)` (`:2824`) → `[StorageServers] Shared=(Host=…, EnvHostOverride=UE-ZenSharedDataCacheHost)` (`:2741`) | Medium — run a Zen server | Good — dedup, structured large-blob transfer, cloud upstream |
| **Unreal Cloud DDC** | `Cloud=(Type=Cloud, ServerID=Cloud, EnvHostOverride=UE-CloudDataCacheHost, CommandLineHostOverride=CloudDataCacheHost)` (`:2849`) → `[StorageServers] Cloud=(Host=…, Namespace="ue.ddc")` (`:2742`) + OAuth | Highest — host + OAuth | Best for distributed/multi-site studios |

Recommend documenting **`ZenShared` or Unreal Cloud DDC** as the preferred network tier for heavy
Nanite payloads, with **FileSystem `Shared` UNC** as the simplest-to-stand-up entry point. Theatre
does not choose for the customer — it documents the native keys for each (D1).

---

## §3 — Engine-version / platform keying (the rebuild-storm reality)

DDC keys embed the engine version + the static-mesh/Nanite derived-data version GUIDs + the target
platform. **Any engine upgrade — or any change to a derived-data version GUID, or to the studio's
project translation settings — invalidates every existing key.** This is not a bug to design
around; it is inherent (the build output genuinely differs).

- **Under (a):** after an upgrade the shared DDC is cold for the new version. The first artist to
  drop each asset post-upgrade re-pays its cold build (a first-touch storm, *spread across artists
  and days* as they organically touch assets). Old-version entries remain (keyed differently) —
  dead weight until eviction.
- **Under (b):** the farm must re-warm the whole catalog against the new build *before* artists
  upgrade, or artists eat cold builds until it completes.

**How the design copes:** name it and accept it. The design does **not** attempt cross-version key
migration (impossible). Coping strategy:

1. Under (a), the storm is self-healing and spread out — "expect a slow week after an engine
   upgrade." Acceptable for infrequent, planned upgrades.
2. **This is the single clearest justification for keeping (b) available:** the one time (b) reliably
   pays off is a **coordinated engine upgrade** — run the farm warm against the new build before the
   rollout. Recorded as the primary trigger to build (b).
3. **DDC eviction must be configured** on the shared tier (UE FileSystem stores support age/size
   cleanup — `UnusedFileAge`/`FoldersToClean` on the `Shared` store, `BaseEngine.ini:2868`; Zen/Cloud
   have their own GC) so stale-version entries don't accumulate unboundedly. Studio ops item.
4. Settings changes invalidate keys the same way — studios change project settings more often than
   engine versions, so the deployment docs must warn that touching translation-affecting project
   settings triggers a (smaller) rebuild storm.

---

## §4 — D1 config surface (the one-way door — details in the ADR)

Full decision, key list, and layering semantics are in `.crew/design/05-ADR-ddc-cache-posture.md`.
Summary of the finding that shapes it:

**UE 5.8 changed the DDC config schema.** The pre-5.8 `[DerivedDataBackendGraph]` section with
inline `Local=(Type=…, Path=…)` node defs (and the `Boot=` node) **no longer exists as authored
config** in this build. The real 5.8 surface is three sections in `Config/BaseEngine.ini`:

- **`[StorageServers]`** (`:2739`) — Zen/Cloud endpoints (`Local`, `Shared`, `Cloud`; `Host`,
  `Namespace`, OAuth overrides).
- **`[DerivedDataCacheGraphs]`** (`:2770`) — named ordered store lists;
  `Default=(ProjectPak, EnginePak, ZenLocal, Local, ZenShared, Shared, Cloud)` (`:2771`). *This
  ordering **is** the local→shared→cloud layering the brief asks for — it is already native.*
- **`[DerivedDataCacheStores]`** (`:2810`) — per-store `Type=`/`Path=` + override keys.

The load-bearing keys a studio actually wires (all resolved in
`Source/Developer/DerivedDataCache/Private/FileSystemCacheStore.cpp:3020-3064`,
`HttpCacheStore.cpp:3434`, `ZenCacheStore.cpp:2352`; graph selection via `-DDC=` and the `DDC.Graph`
cvar in `DerivedDataBackends.cpp:698,705`):

| Tier | Env override | Editor setting | Command-line | Store def |
|---|---|---|---|---|
| Local (default, always present) | `UE-LocalDataCachePath` | `LocalDerivedDataCache` | `-LocalDataCachePath=` | `BaseEngine.ini:2866` |
| Shared (FileSystem) | `UE-SharedDataCachePath` | `SharedDerivedDataCache` | `-SharedDataCachePath=` | `:2868` |
| ZenShared | `UE-ZenSharedDataCacheHost` | — | `-ZenSharedDataCacheHost=` | `:2824` / `:2741` |
| Cloud | `UE-CloudDataCacheHost` (+OAuth overrides) | — | `-CloudDataCacheHost=` | `:2849` / `:2742` |

**Decision (D1):** Theatre adopts these UE-native keys **as its contract** and mints **zero** new
DDC config keys. The env-var overrides are the recommended deployment surface — they match Theatre's
existing environment-variable configuration idiom (`THEATRE_PY_API`, the MVL `Context` env vars) and
avoid per-seat engine-ini edits. **Default with nothing set = the `Local` store only** (`Path`
defaults to `%ENGINEDIR%DerivedDataCache`), which is why a solo/indie seat works out of the box with
no shared infra: its own local DDC warms after the first drop of each asset, and repeat drops /
repeat sessions are hits.

`bUseHashAsGuid` is **not** a config key — it is a per-call flag on `FCommitMeshDescriptionParams`
(`Source/Runtime/Engine/Classes/Engine/StaticMesh.h:1658`), already set `true` by the USD translator
(`:1541`). Do not expose it as a Theatre setting; it is load-bearing but not customer-tunable.

**No Theatre config for the (a) baseline.** Theatre-specific config appears only if/when (b) ships
(warm-pass enable + catalog scope), and that would live in a Theatre settings object alongside
`UTheatreAgentSettings`, deferred with (b).

---

## §5 — D2 T:-invariant proof (details in the ADR)

**Invariant (verifiable claim):** every byte the pre-warm/build path emits lands in a DDC store named
in `[DerivedDataCacheStores]`, whose resolved `Path`/`Host` is disjoint from `T:` by configuration;
the source USD on `T:` is opened read-only and the warm path authors nothing.

Supporting facts:

1. DDC write destinations are *only* the stores in the active graph — `Local`
   (`%ENGINEDIR%DerivedDataCache` or `UE-LocalDataCachePath`), `Shared`/`ZenShared`/`Cloud` (studio
   backend). None is `T:`. `T:` is the USD catalog (asset root `T:` per plugin CLAUDE.md), never a
   DDC store path.
2. `RenderData->Cache()` writes through the DDC interface, keyed by content hash — never to a path
   derived from the source asset. It cannot target `T:`.
3. The warm path (organic (a) or farm (b)) is the **read-only translation path**: it opens the USD
   stage, reads geometry, triggers `Cache()`. It authors no USD and holds no write edit-target on
   any `T:` layer.

**Verification (how to prove it, not just assert it):**
- Audit the active graph's store `Path`/`Host` values contain no `T:` reference.
- Filesystem/procmon audit of a warm run: zero writes under `T:`.
- Assert the persistent `UUsdAssetCache3` on-disk location is **not** on `T:` (defaults to a
  project/local path) — this is the one place to check, since it *is* an on-disk cache.
- For (b): the commandlet runs with no writable edit-target on catalog layers (authors nothing).

State these as the invariant's acceptance tests in the ADR.

---

## Steer + Escalation

**Steer honored:** this design is pre-warm, not offline-bake-and-reference. The rejected approach
(bake a `.uasset`/mesh and have USD reference the finished asset) forks the source of truth and is
HARD-REJECTED. Note the sharp boundary from §2: warm mechanism (b) done *wrong* ("produce assets")
collapses into the rejected approach; done *right* ("drive the identical editor translation
headlessly, output only to DDC") it does not. The guardrail is the identical-translation-path
discipline.

**Escalation (V1):** pre-warm genuinely **cannot** deliver full editor responsiveness — the residual
GT hitch (§1) is irreducible through the caching posture. If the lead's actual bar is "no perceptible
hitch" rather than "no multi-minute freeze," then **caching alone does not meet it**, and the only
remaining lever is the translation path (GT-bound `CompleteTasks` + resource init), which the brief
puts out of scope and calls not reachable. That is the escalation: *ratify the achievable bar
("kill the multi-minute tail") — measured against the repeat-drop-today anchor (§1) — or reopen the
out-of-scope translation-path question separately.* This document does **not** silently design the
rejected offline approach to close that gap.

**Scope note honored:** the sharing-identity spike (repeat-drop reuse) is a separate fix layered
under this pivot; it does not change this first-cold-build-tail design.
