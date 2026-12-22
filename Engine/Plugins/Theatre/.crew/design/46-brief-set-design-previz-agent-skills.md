# Brief: Set-Design & Previz Agent Skill Set

> Status: **ideation complete 2026-09-10.** Handoff artifact for `orchestrator`.
> Nothing designed, nothing built.
>
> **Provenance discipline.** Every decision below is tagged **RULED** (the lead
> said it, in the 2026-09-10 ideation session) or **PROPOSED** (raised by the
> ideation agent, *not* yet ruled). No ruling here is a paraphrase dressed as a
> quote. Cf. the fabricated-lead-ruling incident recorded in `.crew/RUN-STATE.md`
> and the integrity notes on docs 43-45.

---

## Problem

Layout and previz cannot start until published assets exist, and doc 42's
blockout kit only partly fixes that: it gives a shelf of eight primitives that a
human places by hand, one at a time. A Manhattan street where the library has
roads and footpaths but no buildings still stalls, because "a building" is not a
primitive and nobody wants to hand-assemble forty of them.

The second half is transferability. The same knowledge has to drive the in-editor
agent host today and a Claude Code -> Theatre MCP session tomorrow, and survive
the Python-server -> native-C++-server swap (doc 41) without a rewrite. That
argues for the deliverable being **skills over a stable tool surface**, not agent
code.

## Goals

- A skill set that lets an agent do set design and previz against Theatre, from
  a text description or a reference image.
- **Closed geometry sources.** Published library assets first; where the library
  has a hole, an assembly of blockout-kit dprims. Nothing else, ever. No
  generated meshes, no external models, no procedural geometry.
- Assemblies persist as reusable, studio-shaped assets, so the second street is
  cheaper than the first.
- Skills bind to tool *names and signatures*, so the Python->C++ MCP transport
  swap is invisible to them.

## Non-goals (explicitly out of scope)

- Mesh generation or booleans of any kind. The kit is the geometry vocabulary.
- A catalog write path. The existing ingest app promotes an assembly to a proper
  pipeline asset; this project never POSTs to the catalog. **RULED.**
- Agent-driven version bumps. `v000` only. **RULED.**
- Renderer-based self-verification. There is no headless render path available to
  the agent (`usdrecord` needs the rez env; Storm ignores scene `UsdLux` lights
  entirely). Verification is analytic plus the lead's eye.
- Authoring geometry into shot layers. Structural change belongs in the asset.
- Stairs as a kit primitive. **PROPOSED** — build it as the first assembly instead.

## Users & key scenarios

Primary user: the lead / a layout artist driving the agent from the in-editor
chat panel or a Claude Code MCP session.

1. **Library hit.** "Lay out a Manhattan street." Roads and footpaths exist; the
   agent places them from the library.
2. **Library miss -> assemble.** No building assets. The agent derives metric
   dimensions from a ruler, assembles a brownstone from dprims off-stage, places
   it for review, and on approval flattens and publishes it as `v000`.
3. **Instance edit.** "Make that one taller." A transform `over` in the shot's
   `lay` layer. No asset write, no gate.
4. **Asset regeneration.** "The brownstone needs a setback on the top three
   floors." A composition change -> `v000` overwrite, gated.
5. **Kit insufficient.** The agent needs an arch the kit lacks. It stops and
   asks for a kit item rather than faking one.

## Key decisions & rationale

### Assembly identity and authoring

- **D1. An assembly is a first-class asset** — not a new `dassemblies` class, not
  a replayable macro. **RULED.**
- **D2. Assemblies are authored OFF-STAGE.** The agent payloads dprims directly
  into the assembly's own layer and never `add_asset`s them onto the shot stage.
  **RULED.** This is what preserves the sweep's one-tag-one-placeholder
  invariant: `list_blockout_tags` walks `Usd.PrimRange(scope_root)` and flags any
  prim with a `/dprims/` payload as a rogue `untagged_dprims` entry, so internal
  dprims must never be reachable from the scope root. The tag is authored once,
  on the placed assembly instance.
- **D3. Flatten is scoped to the assembly's own stage**, never the shot layout,
  and it is a **new handler**. **RULED.** Do *not* reuse
  `stagelib.flatten_stage_for_clip`: it is hard-wired to the clip path convention
  (`stg_pth.parents[3]`, output forced to `{shot}/clip/{seq}_{shot}_clip.usda`)
  and stamps `theatre_manifestOverride` markers on the way out. `stage.Flatten()`
  is the right mechanism — `Usd.Stage.Open` loads payloads by default, so the
  dprim payloads bake.
- **D4. Draft-state hazard — stamp `theatre:blockoutState = "draft"` and prune.
  RULED 2026-09-10.** Scope is narrower than first stated, and the lead is right
  about why: **once an assembly is flattened, this is moot.** Flatten bakes the
  dprim payloads into geometry, so no `/dprims/` payload spec survives anywhere
  in the composition and a placed published assembly yields zero detections. The
  hazard exists **only in the pre-flatten review window**, where the draft
  assembly layer is referenced onto the stage with its dprim payloads live —
  and there it is real, because `_has_dprims_payload` inspects
  `prim.GetPrimStack()`, which by its own docstring "walks every spec that
  contributes an opinion to this prim across the full composition (not just the
  root layer stack)." The draft layer is a contributing layer, so all ~40
  internal parts are found.

  **Implementation note, verified and easy to get wrong:**
  `list_blockout_tags` currently traverses with a plain
  `for prim in Usd.PrimRange(scope_root):` (`list_blockout_tags.py:63`), which
  **cannot prune**. Adding an `if state == "draft": continue` skips the draft
  *root* and still visits every child. Pruning requires the explicit iterator
  form with `PruneChildren()`.

  **Corollary:** the approval gate needs a *reject* path that removes the draft
  from the stage, not merely one that declines to publish. Otherwise unflattened
  drafts accumulate and D4's prune becomes load-bearing indefinitely rather than
  transiently.

### Scale and the ruler

- **D5. Ruler-first is a hard refusal condition. RULED.** Before authoring
  anything the agent must name a ruler that is either a *queried* dimension
  (`get_prim_bounds` on a placed library asset) or a typed real-world prior
  (storey ~3.2 m, door ~2.1 m, traffic lane ~3.5 m), and show its arithmetic.
  No ruler, no build — it asks. A single image carries ratios and no metres, and
  metric error is the whole failure in previz because it moves lens choice and
  blocking distance. A too-small street photographs exactly like a correct one
  from a too-close camera, so this cannot be caught by eye.
- **D6. The agent-facing API takes dimensions in cm, never scale factors.
  RULED 2026-09-10.** The handler reads the item's authored `extent` and solves for the
  scale. Measured evidence that assuming unit prims is unsafe:

  | item | authored size (m) | note |
  |---|---|---|
  | cube | 1 x 1 x 1 | |
  | slab | 2 x 0.2 x 1 -> **being re-authored to 1 x 0.1 x 1** | lead, 2026-09-10 |
  | cylinder | **0.9969** x 1 x 0.9969 | faceting; never exactly nominal |
  | plane | 1 x **0** x 1 | |

  All base at Y=0, X/Z centred. The original form of this argument leaned on
  `slab`'s 2 x 0.2 x 1 being *inconsistent*; the lead is normalizing it, so that
  leg is withdrawn. **Two legs remain, and neither ever goes away:**

  1. **Every panel-like prim is non-unit by design, permanently.** Normalized
     `slab` is still 0.1 in Y; `frame` is 0.1 deep, `arch` 0.2 deep, `tube`'s
     wall 0.1, `plane` 0 tall. "Scale is metres" hands the agent a 1-metre-thick
     window frame. That is the *correct* shape of a wall panel, not a defect to
     normalize away.
  2. **Curved prims are never exactly nominal.** `cylinder` is 0.9969 from
     faceting, and `arch` and `tube` will behave the same.

  Doc 42's D5 and CLAUDE.md already require reading the copied dprim's extent
  rather than the kit's. Keeping units in cm end to end also removes the one
  division the agent would otherwise perform.
- **D7. Origin convention is locked:** base at Y=0, centred in X/Z (consistent
  across all four measured items, and doc 42 D5). Ground placement is then a
  no-op rather than an offset calculation.

### Versioning and edit classification

- **D8. `v000` only, overwritten in place on regenerate. RULED.** Never `v001`
  or beyond. `v000` *is* the provenance flag — real publishes on `T:` start at
  `v001`, so a `v000` asset is self-evidently pre-publish previz-grade, which
  solves "how does anyone know this library asset is actually blockout" for free.
- **D9. Overwrite updating every instance is correct, not a hazard. RULED**
  (the lead's correction to the ideation agent). ADR 44 froze dprim *copies* so a
  newer kit could not retroactively change an already-placed placeholder nobody
  asked about; here the user is asking, and one edit propagating to all forty
  brownstones is the reason to reference rather than copy.
- **D10. Two edit classes, and the agent must NOT infer between them — it is an
  HITL question. RULED 2026-09-10.** *Instance-scoped* (transform -> `over` in the shot's `lay` layer via
  `set_prim_transform_on_layer`) is the default and needs no gate. *Asset-scoped*
  (a change to which dprims exist and where -> `v000` overwrite, project-scoped)
  must be named as a regeneration and explicitly approved. "Make the brownstone
  taller" maps to either; a layout artist disambiguates without noticing, an LLM
  will follow the phrasing, and the costs are asymmetric — choosing instance when
  the user meant asset yields a visibly stretched box in one shot, while choosing
  asset when they meant instance rewrites project-wide geometry that looks correct
  to whoever is reviewing the current shot.

  The ideation agent proposed a mechanical criterion for the agent to apply
  (*would a non-uniform root scale visibly distort the parts?*). **The lead
  ruled that out in favour of an HITL question**, which is stronger: it removes
  the inference entirely rather than making it cheaper to get wrong, consistent
  with this project's atomic-first, no-inference doctrine.

  **Two consequences of that ruling:**

  1. **Instance-edit and asset-regeneration must be SEPARATE handlers**, not one
     handler with a mode flag. Doc 41's read/write HITL classification gates at
     the tool level; a single handler forces the gate to inspect arguments to
     decide whether a call is project-mutating, which is exactly the kind of
     implicit classification the ruling exists to prevent.
  2. **The question should propose a reading, not ask an open one** — "I read
     this as an instance edit: transform only, shot_010. Confirm, or say
     *regenerate* to change the asset." One keystroke in the common case. An
     open-ended prompt on every ambiguous edit invites rubber-stamping from
     fatigue, which converts the gate into a formality.
- **D11. The regeneration path owes the gate a back-reference report. PROPOSED** —
  "this overwrites `brownstone/v000`, referenced by 12 prims in shot_010 and 30
  in shot_040." Cheap (a payload-spec scan, same shape as `list_blockout_tags`'
  `_has_dprims_payload`) and only needed on the rare path, since most edits
  resolve to overs.
- **D12. Overwrite mechanics. PROPOSED,** both with precedent in this codebase:
  after `Export()`, `Sdf.Layer.Find` + `Reload(force=True)` or a live UE stage
  keeps showing the *old* geometry while the lead approves the new one (the same
  bug already fixed in `flatten_stage_for_clip`); and write via `ensure_dprim`'s
  tmp-dir-then-rename pattern with its measured retry budget rather than in
  place, because the target file is open.
- **D13. Stamp the recipe as `customData` on the assembly root. PROPOSED** —
  ruler, derived dimensions, ordered dprim placement list. Destructive overwrite
  otherwise erases the only record of what the agent did, making a bad
  regeneration unrecoverable. Ruler-first already forces the agent to produce
  this arithmetic, so stamping it is free, and it makes `v000` self-describing
  and re-derivable.

### Published layout

- **D14. The ingest app consumes the full asset *composition* layout. RULED** —
  interface `{asset}.usda` -> `{asset}_{variant}.usda` -> `{dept}/{variant}/{ver}/...`,
  not a monolith, and not the shot's lay layer.
- **D15. The kit's current layout is missing the variant and version segments,
  and must gain them. RULED.** Verified shape on `T:` (`characters/heroes/baahu`,
  `props/cave/grrka`):

  ```
  {type}/{category}/{asset}/
    {asset}.usda              variantSet stub -> payload @./{asset}_{variant}.usda@
    {asset}_{variant}.usda    -> payload @./luk/{variant}/{ver}/{asset}_{variant}_luk_{ver}.usda@
                              custom token[] ldv:publishedVersions = ["v001"]
                              custom asset rig:relAsset = @P:/...@
    {asset}.png
    geo/{variant}/{ver}/{asset}_{variant}_gpl_{ver}.usda
    luk/{variant}/{ver}/{asset}_{variant}_luk_{ver}.usda
  ```

  **`_gpl.usda` is a thin wrapper that payloads a binary `_geo.usd` crate file**
  (`def Xform "{n}" { def Mesh "{n}" (payload = @{n}_geo.usd@</{n}>) {} }`), and
  `_gpl_` — not `_geo_` — is the layer token. **RULED 2026-09-10.** The crate is
  lead-authored for kit prims and **is the flatten output** for assemblies (D3).
  Crate is the right format for agent output: it lives in the project tree, not
  git, and is destructively regenerated, so undiffability costs nothing. That
  reasoning does **not** transfer to the kit, which is in git.

  Agent output uses `v000` per D8. **`get_asset_path` is unaffected** — it returns
  the interface layer, so the interior re-layout is a two-way door at the boundary
  and a one-way door inside. Every existing caller stays byte-identical.
- **D16. `mat/` is retained as a department. RULED.** `T:`'s `bb3` assets show
  only `geo`/`luk`/`arg`, but they are not the arbiter of the convention; the
  ingest app is, and the lead owns it. The binding constraint is only that the
  kit and the assembly emitter agree.
- **D17. The kit-authoring util becomes a formal tool. RULED.** `author_kit.py`
  (recovered from scratchpad session `69a920a5`; 130 lines of string templates
  with `ROOT` hard-coded and `ITEMS` whittled to one entry per run) is a
  *specification* of the layout, not a reusable generator. It has two callers
  from day one — kit authoring (Maya `.usd` -> published layout, lead-run) and
  assembly emit (flattened assembly -> published layout, agent-run) — so build one
  handler with two entry points rather than discovering the duplication later.
  Its MaterialX + `UsdPreviewSurface` double-authoring must survive: that is the
  fix for USD materials rendering black in UE.

### The kit ceiling

- **D18. The kit is a hard ceiling with a human escalation exit. RULED.** When
  the kit is insufficient the agent stops and requests an item; it does not fake
  an arch from thirty cylinders. The lead will author items on request.
- **D19. Five new architectural prims. RULED 2026-09-10** — approved as specified;
  the lead is authoring them. All base-at-Y=0, X/Z centred, nominal ~1 m, authored
  via the existing cm-points + 0.01-scale-op recipe:

  | prim | authored size | why it cannot be faked |
  |---|---|---|
  | `frame` | 1 w x 1 h x 0.1 d, opening 0.6 x 0.6 centred (0.2 border) | Facades are mostly holes, and previz needs to shoot *through* windows. Nothing in the kit punches a hole. Highest value in the list. |
  | `wedge` | 1 x 1 x 1, apex edge at +X, slope falling to -X | Pitched roofs, ramps, awnings, berms. Unfakeable from a cube. |
  | `frustum_rect` | 1 x 1 base, 1 tall, 0.6 x 0.6 top | Setbacks and spires — the defining silhouette of pre-war Manhattan towers. The cone only does round tapers. |
  | `arch` | 1 w x 1 h x 0.2 d; opening 0.6 wide, springing at 0.4, radius 0.3, crown at 0.7, 0.2 piers | Colonnades, bridge spans, tunnel mouths, doorways. The one the lead named. |
  | `tube` | outer 1, wall 0.1, height 1 | Railings, pipes, culverts, tunnel sections. |

  **AUTHORED 2026-09-10 — these numbers are NOMINAL, not a contract.** Four of the
  five shipped (`frame`, `wedge`, `arch`, `tube`); `kit.json` is at `kitVersion
  1.1.0` with 12 items. Measured world sizes: `frame` 1.0 x 1.0 x 0.0996 and
  `tube` 0.9878 x 1 x 0.9878 match; **`wedge` 0.854 x 1.0 x 0.982 and `arch`
  1.956 x 0.968 x 0.383 do NOT, and the lead ACCEPTED both as authored (2026-09-10).**
  `frustumrect` (spelled without the underscore on disk) **fails to open** in USD
  and is absent from `kit.json` — 13 directories against 12 entries; **the lead is
  fixing it 2026-09-11.** Until then `1.1.0` is live with one orphaned broken item.

  This is the strongest available argument for **D6**: `arch` shipped at roughly
  2x nominal in two axes and was accepted, so no skill and no handler may assume a
  kit item's size. Read the authored `extent`.

  **Caveat that must be written into the skill:** the hole-punched three
  (`frame`, `arch`, `tube`) distort under non-uniform scale — stretch a frame 10x
  in X and the piers get 10x fatter. Tolerable for blockout, but the agent must
  *tile several frames* rather than stretch one, and that rule has to be explicit
  or it will stretch. This is also the concrete reason D18's escalation exit is
  needed rather than a "make do" instruction.

### Emitter constraints

- **D20. The assembly must be authored under a SINGLE root Xform named for the
  asset. PROPOSED.** `_gpl.usda` payloads a specific prim path
  (`@{n}_geo.usd@</{n}>`), so the flattened layer's `defaultPrim` and root prim
  name must match the asset name. Parts authored at stage root with no common
  parent produce an **unresolvable payload** — an empty prim in the viewport, no
  error anywhere. Pin it in the handler; do not rely on the agent remembering.
- **D21. Materials in the flatten: STRIP them, author ONE blockout material in
  `mat`. RULED 2026-09-10** (option 2 of the three the ideation agent offered).
  `stage.Flatten()` bakes each dprim's material subtree along with its geometry,
  so the flatten output must be reduced to pure geometry before it becomes the
  `_geo.usd` crate, and the emitter authors a single blockout material in the
  `mat` department.

  The ideation agent argued *against* this and was **wrong**, for the record:
  it cited `author_kit.py`'s per-type palette comment, which scopes itself to
  "at kit level" — an asset-browser concern (telling a cone from a cylinder on
  the shelf), not an assembly concern. Once parts are assembled, which part was
  a cube is irrelevant, and a multi-coloured kitbash reads as noise rather than
  as mass. Uniform grey is the previz convention because form reads better
  without colour, which is consistent with this brief's own camera-relevant
  acceptance criterion (silhouette and occlusion, not "looks like a building").

  **Three implementation constraints, one of which is a landmine:**

  1. **A naive strip renders the assembly BLACK in UE, not grey.** Each dprim's
     `mat` layer contributes a `Scope "{n}"` with
     `prepend apiSchemas = ["MaterialBindingAPI"]` and a `rel material:binding`,
     plus the `NodeGraph`/`Shader` subtree. Removing only the `Material` prims
     leaves dangling bindings, and an unresolved binding in UE's USD path
     resolves to `FLinearColor::Black`. The strip must remove **material prims,
     bindings, AND the `MaterialBindingAPI` apiSchemas**. Assert that zero
     `material:binding` rels survive — the symptom is a black building with no
     error anywhere.
  2. **Author both shaders**, exactly as the kit does: MaterialX
     `ND_standard_surface_surfaceshader` wired to `outputs:mtlx:surface` *and* a
     `UsdPreviewSurface` wired to `outputs:surface`. UE reads the preview
     surface; MaterialX-only is the other half of the black-render bug.
  3. **Bind once at the assembly root.** `material:binding` inherits down
     namespace, so one binding on the root prim covers every part. Reuse the
     kit's `roughness = 0.8`, `metallic = 0` — already tuned, and a flat
     0.5-roughness grey reads worse under a default rig.

## Constraints

- Agent surface is **UE conventions throughout** — cm, Z-up, left-handed; see
  CLAUDE.md's coords contract and ADR 45. Conversion happens at handler
  boundaries, never in the skill.
- MCP transport is Python stdio now, native C++ later (doc 41). Skills bind to
  tool names/signatures only.
- HITL before stage-mutating calls is standing doctrine on this project.
- No headless renderer available to the agent.
- Kit stays in the engine fork's git (~600 KB, three orders of magnitude under
  the 500 MB externalization trigger).

## Risks & open questions

- **Kill shot: "an approximate mass assembled from primitives is good enough to
  make camera and blocking decisions that survive contact with the final asset"
  is unproven.** If previz decisions made against blockout get redone once real
  assets land, the agent has produced dead work — precisely the problem doc 42
  exists to kill, reintroduced one level up. Mitigation: the acceptance criterion
  must be camera-relevant (silhouette, occlusion, scale at the shot's lens), not
  "looks like a building"; and prove the pipeline on stairs before betting a
  street on it.
- **The agent is blind.** No render path, so every skill must be written for
  analytic verification (`get_prim_bounds` against the stated derived dimension)
  plus the lead's eye. Design the approval prompt around *numbers* — "ruler =
  placed footpath, queried width 240 cm; image ratio 8.1; derived facade 1944 cm;
  6 storeys x 320 cm = 1920 cm tall" — which is a two-second read and lets twelve
  building types batch into one approval instead of twelve serial round-trips.
- **ADR 45's non-uniform-scale path is load-bearing for the single most frequent
  operation in this system** ("make it taller" is a non-uniform scale on the up
  axis — the exact case where `[0.4, 0.4, 3.0]` produced a pillar lying on its
  side at the right volume with no error anywhere). It needs a pinned regression
  test asserting against raw `pxr` ground truth, not just a corrected code path.
- **CLOSED 2026-09-10: the layer token is `_gpl_`,** wrapping a binary
  `_geo.usd`. See D15.
- **Open: keep the new curved prims lightly tessellated.** `torus_geo.usd` is
  217 KB — a third of the entire kit. If `arch` and `tube` land at that
  subdivision the kit roughly doubles. Trivial in absolute terms, but it is the
  kind of thing nobody notices until the fork's history carries it.
- **Open: sequencing.** The five new prims should be authored *after* D17's
  generator is a real tool, or five more items get hand-built in the old shape
  and redone.
- **Open (inherited):** doc 41's read/write HITL classification is unbuilt, and
  every write in this project must be classified there.

## Acceptance criteria

1. A `stairs` assembly round-trips end to end: recipe -> off-stage assembly layer
   -> flatten -> published `v000` layout -> the ingest app accepts it.
2. With an assembly placed on a stage, `list_blockout_tags` reports **zero** rogue
   `untagged_dprims`, and the placed instance carries **exactly one** tag that
   `plan_blockout_sweep` plans as one entry.
3. A draft assembly awaiting approval also reports zero rogue entries (D4).
4. Authored assembly bounds are within tolerance of the agent's stated derived
   dimension, checked via `get_prim_bounds`.
5. The agent refuses to author when it has neither a queried ruler nor a typed
   prior, and says so (D5).
6. Regenerating overwrites `v000`, the live UE stage shows the new geometry
   without a manual reload, and the gate saw the back-reference report first.
7. "Make it taller" produces an `over` in the shot's `lay` layer and **no** asset
   write (D10).
8. The same skill drives both the Python MCP server and a Claude Code MCP session
   with no edits.

## Suggested next step

Hand to `orchestrator` -> `architect`. Note that this is **not a skills-only
project**: the composition-authoring handler, the flatten/publish emitter, and
the formalized `author_kit` tool are the critical path, and the skills should be
drafted against their real signatures rather than a guess. Disciplines:
**python-engineer** (handlers, emitter, MCP server), **unreal-engineer** (native
C++ server later, and the in-editor review path), **qa-engineer** (the ADR 45
regression test and the census assertions), lead-owned kit authoring.
