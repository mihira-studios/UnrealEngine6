# ADR 60 — Cryptomatte ID naming = USD slot prim path

**Status:** **PROPOSED — awaiting lead ratification.** This is a one-way door that source investigation turned up; it
is not in the brief. Matte names get typed into Nuke Cryptomatte nodes and saved into comp scripts. If the naming
scheme changes later, every saved comp script loses its mattes, silently, one shot at a time.
**Mechanism is unproven and was revised 2026-09-30 (decision item 3):** spike S4 (plan 61). **Provenance:** no lead quote appears here.

## Context
- Brief AC2: the compositor picks `/world/{scope}/chr/<char>` **by USD prim path**.
- MRQ's naming is `static`, lives in a **Private** header, and keys on UE objects, not USD
  (`MoviePipelineMaskRenderPass/Private/MoviePipelineObjectIdUtils.h:113-205`):

  | Mode | Name source | Result for a Theatre stage |
  |---|---|---|
  | `Actor` / `ActorWithHierarchy` | actor label | The whole stage is one `AUsdStageActor`, so everything gets one matte. |
  | `Full` | `ActorLabel.ComponentName[mat.section]` | Component names are sanitized prim **names** made unique with suffixes (`USDGeomXformableTranslator.cpp:538-543`). They are not paths, they depend on creation order, and there is one ID per material section. |
  | `Folder`, `Layer`, `Material` | per-actor or per-material | Irrelevant here. |

- The prim path is recoverable per component: `AUsdStageActor::GetSourcePrimPath(const UObject*)`
  (`USDStageActor.h:313`, exported).
- The ID string is hashed (`MurmurHash3_32`) into the manifest (`MoviePipelineObjectIdUtils.h:274-288, 348-354`).
  Components that share a name string share an ID. That is how one character becomes one matte.

## Decision
1. **ID name = the component's source prim path, truncated to its Theatre slot**: `/world/{scope}/{category}/{slot}`
   with `category ∈ {chr, prp, fol, env}` (the hierarchy in CLAUDE.md "USD Stage Convention"). A prim outside those
   categories uses its own source prim path. A component with no source prim path uses `"default"`, the MRQ
   convention (`MoviePipelineObjectIdUtils.h:199-202`).
2. Names are exact USD path strings, case-preserved, with no suffixes. Every component and material section of a
   slot collapses to **one** ID.
3. ~~**Mechanism (PROPOSED, spike S4):** `UTheatreObjectIdNode : UMovieGraphObjectIdNode`, overriding the virtual
   `CreateInstance()` (`Public/Graph/MovieGraphObjectIdNode.h:49`). It returns a Theatre pass that differs from Epic's
   `Private/Graph/MovieGraphObjectIdPass.cpp` **only** in the naming function. That is a maintained fork of a private
   file, and the cost is re-diffing it on every engine upgrade.~~
   **[SUPERSEDED 2026-09-30 — source finding: `UMovieGraphObjectIdNode` is `final`
   (`MoviePipelineMaskRenderPass/Public/Graph/MovieGraphObjectIdNode.h:16`), and the naming helper
   `MoviePipelineObjectIdUtils.h` is Private. Deriving from it is impossible as written.]**
   **Revised mechanism (PROPOSED, spike S4):** a Theatre node deriving from `UMovieGraphImagePassBaseNode`, plus a
   forked pass that reproduces Epic's Object-ID behaviour with the slot-path naming function.
4. v1 has one Cryptomatte layer (slot granularity). Leaf-level mattes would be a second, separately named layer in a
   later version. They never replace this one.

## Options considered
| Option | Rejected because |
|---|---|
| Stock `Full` mode | Names are component names, not prim paths, and unstable (suffix order). Fails AC2. |
| Rewrite manifest names after writing (keep hashes) | Multiple components → duplicate JSON keys, so they cannot merge into one matte. Also depends on whether Nuke re-hashes typed names (UNVERIFIED). |
| Sidecar JSON prim-path map | The compositor cannot pick by prim path in stock Nuke Cryptomatte. Fails AC2 literally. |
| Leaf prim path (no slot truncation) | Dozens of mattes per character, and names change whenever asset internals change. |

## Consequences / risks
- ~~Whether hit proxies exist in `-game` is **UNVERIFIED**. The pass module is `UncookedOnly`
  (`MoviePipelineMaskRenderPass.uplugin:30-31`), which suggests uncooked `-game` is supported.~~ [SUPERSEDED
  2026-09-30 — child runs in editor mode + PIE (doc 57), the configuration MRQ's in-editor object-ID pass normally
  runs in; the `-game` hit-proxy risk is moot.] S4 must still show non-default hashes.
- If S4 shows the fork is infeasible, AC2 cannot be met in v1. The fallback (sidecar map) needs a lead ruling to relax
  AC2. **Q10 (ship v1 without prim-path mattes if S4 fails) is still OPEN.**
- **Larger fork (2026-09-30).** Because the stock node is `final`, the fork is now a new node **plus** a forked pass,
  not a pass alone. Both are re-diffed against Epic's source on every engine upgrade, and S4's scope grows to cover the
  node and the pass.
- Status remains **PROPOSED** after the 2026-09-30 fold-in.
