# 63 — S4 Cryptomatte by prim path: DEFERRED

**Status: DEFERRED (lead, 2026-10-01): "S4: we'll do it later; record it as a separate document, given its
complications."**
This document is the resume point for S4. It is the single place for everything known about it, so the shot-render
plan (61) can move on without carrying S4.

## What S4 has to prove
AC2 (brief 56): the compositor picks a character or prop matte in Nuke **by its USD prim path**, for example
`/world/sc_01/chr/char01`. ADR 60 (PROPOSED) fixes the naming as the component's source prim path, truncated to its
Theatre slot `/world/{scope}/{chr|prp|fol|env}/{slot}`. Every component and material section of a slot is one matte.

S4 passes when a Cryptomatte EXR from the render child:
1. carries non-`default` hashes for every rendered slot;
2. has a manifest whose names are exactly the slot paths, with no suffixes and no duplicates;
3. lets the lead pick a character in stock Nuke Cryptomatte **by typing its path**.

## Why it is complicated (all source-verified unless marked)
1. **The stock node can't be extended.** `UMovieGraphObjectIdNode` is `final`
   (`MoviePipelineMaskRenderPass/Public/Graph/MovieGraphObjectIdNode.h:16`), and the naming helper
   `MoviePipelineObjectIdUtils.h` is **Private** (`:113-205`). The work is therefore a new Theatre node on
   `UMovieGraphImagePassBaseNode` **plus** a forked Object-ID pass. Both must be re-diffed against Epic's source on
   every engine upgrade.
2. **MRQ names by UE object, not by USD.**
   - In `Actor` mode the whole stage is one `AUsdStageActor`, so everything gets one matte.
   - In `Full` mode the names are sanitized prim **names** made unique with creation-order suffixes
     (`USDGeomXformableTranslator.cpp:538-543`), with one ID per material section. They're unstable, they aren't
     paths, and they fail AC2.
3. **The prim path is recoverable** per component via `AUsdStageActor::GetSourcePrimPath(const UObject*)`
   (`USDStageActor.h:313`, exported). This is the hook the fork's naming function uses.
4. **Merging comes from hashing.** The ID string is hashed (`MurmurHash3_32`) into the manifest
   (`MoviePipelineObjectIdUtils.h:274-288, 348-354`). Components that share a name string share an ID, which is how one
   slot becomes one matte. Rewriting manifest names after the fact can't merge, because it creates duplicate JSON keys.
5. **One-way door (ADR 60).** Matte names are typed into Nuke and saved in comp scripts. Changing the scheme later
   silently breaks every saved comp script. ADR 60 must be ratified before S4 output is relied on.
6. **UNVERIFIED:** whether stock Nuke Cryptomatte re-hashes a typed name with the same MurmurHash3 seed, which
   determines whether typing the path selects the matte. S4 must test it in Nuke itself.
7. **UNVERIFIED:** how the Object-ID pass coexists with the code-built multi-layer EXR. S5 proved per-part pixel
   types (half beauty, float depth/normal), and Cryptomatte wants float32 ID/coverage channels plus manifest metadata.

## What already exists that S4 builds on (2026-10-01)
- **The code-built graph** (`render_spike/.../TheatreRenderSpikeGraph.cpp`). Adding a pass node is one more
  `ConstructRuntimeNode` plus an edge on the beauty branch.
  - **WARNING:** `AddLabeledEdge`'s return value is wrong (it returns `bConnectionBrokeOtherEdges`). Verify edges with
    `GetAllConnectedPins().Contains`.
- **The editor-mode PIE child.** The old `-game` hit-proxy risk is moot, because this is the configuration MRQ's
  in-editor Object-ID pass normally runs in.
- **A stdlib EXR header reader and decoder** (`scratchpad/exr_header.py`, `exr_to_png.py`) for agent-side checks.
- **A per-shot render path,** proven on sc_01 shot 361–601.

## Fallbacks, if S4 fails
- **F-C:** ship v1 with stock `Full`-mode Cryptomatte plus a sidecar `{hash → prim path}` map. This relaxes AC2 and
  needs **Q10** (plan 61) ruled by the lead. Q10 is still OPEN.
- Ship v1 with no Cryptomatte at all, also under Q10.

## What depends on S4
- AC2, Q10, the ratification of ADR 60, and the Cryptomatte half of P3.3 (plan 61).
- **S4 does NOT gate GO** (plan 61, "S4 and S6 do not gate GO"). Phases 1–6 can proceed without it, with Cryptomatte
  added as a later layer. ADR 60 decision 4 already reserves additional, separately named layers.

## How to resume (per the "scope research-heavy agents" lesson)
1. **Research pass first,** writing to disk incrementally, with no code:
   - the Object-ID pass's real structure (`Private/Graph/MovieGraphObjectIdPass.cpp`);
   - what exactly must be forked;
   - the Cryptomatte EXR channel and metadata layout UE writes;
   - how Nuke's Cryptomatte hashes typed names.
2. **Slice A:** the stock `UMovieGraphObjectIdNode` in `Full` mode added to the code-built graph. This proves
   hit proxies, the EXR layout, and coexistence with beauty/depth/normal.
3. **Slice B:** the forked node and pass with slot-path naming.
4. **Lead test in Nuke:** type `/world/sc_01/chr/<char>` and get the matte.
