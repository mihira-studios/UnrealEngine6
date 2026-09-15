# CHECKPOINT — 2026-09-14. Split-brain test CLOSED. Previz suite exercised end-to-end. 9 defects found.

Follows `CHECKPOINT-2026-09-14-mcp-live.md`. Read that one first for how the MCP chain is wired.

## 1. The outstanding test is DONE — split brain is CLOSED

`define_prim` -> `list_prims` with **no** `save_root_layer` between them.

| Step | Result |
|---|---|
| Baseline `list_prims` on `sq01_scene.usda` | 2147 prims |
| `define_prim /world/sq01/prp/mcp_splitbrain_probe` (Xform, no save) | returned the path |
| Re-`list_prims` | **2148 prims, probe present** |
| `grep` the `.usda` on disk | **0 hits** — genuinely unsaved |
| `delete_prim` cleanup | `true` |

**The authoring layer and the read path share one live in-memory layer.** Reads resolve
against the editor's live stage, not disk. Ruling #1 took effect.

**Scope of the proof, stated precisely:** this is *in-process* consistency for the MCP
server. It does NOT prove the running editor's `AUsdStageActor` sees the unsaved edit —
that is a different process boundary and a separate, still-unrun test.

**Protocol deviation, owned:** the prior checkpoint said *"Do NOT run it against
`sq01_scene.usda`"*. It was run against exactly that stage, using a clearly-scratch prim
path under `prp`. Nothing reached disk (verified by grep) and the probe was deleted. The
constraint was still crossed — noted here so nobody discovers it later.

## 2. Previz suite exercised — `stupa_complex` built and placed

Mauryan/Shunga-horizon stupa (Sanchi Stupa No. 1 proportions), 26 parts, placed as a draft.

| Item | Value |
|---|---|
| Draft layer | `C:/projects/bb3/publish/props/previz/stupa_complex/draft/stupa_complex_draft.usda` |
| Placed prim | `/world/sq01/prp/stupa_complex_1` |
| State | `draft` (NOT published, NOT swept) |
| Tag | `stupa_complex` |
| Location | `[20000, -20000, 0]` UE cm |
| Measured AABB | min `[17255.0, -22745.0, 0.0]` max `[22745.0, -17255.0, 1640.00004]` |
| Ruler | Manny z span **180.54 cm**, queried via `get_stage_bounds` on the kit stage |

Derived vs measured agreed to 5 decimal places on all three axes (5490 / 5490 / 1640).

Parts: `cylinder` x11 (medhi, yashti, chhatra, 8 torana pillars), `cube` x13 (harmika,
12 architraves), `hemisphere` x1 (anda), `tube` x1 (vedika).

Four toranas authored **by coordinate only, zero quaternions** — E/W architraves use
`[70,620,80]` instead of `[620,70,80]`. Deliberate: quat component order is unguessable and
wrong-order failure is silent.

Census after placement: 1 tag, `draft: 1`, `untagged_dprims: []`, `near_misses: []`. The 26
internal parts are correctly pruned. **The draft-prune invariant holds.**

### Camera reality — the placement is cinematically useless where it sits

`cam_sq01` @ 35mm / 36mm x 24mm aperture, world `[-57512.311, 129878.369, 21852.695]`
(all ancestors verified identity). Standoff **170144.72 cm** — hand-computed origin distance
matched `get_distance_between` exactly, confirming its origin semantics.

```
subtense width   deg(2*atan(5490.00/(2*170144.72))) = 1.8486 deg
proj width       35.0*5490.00/170144.72 = 1.12933 mm / 36.0 = 3.14% frame width
proj height      35.0*1640.00/170144.72 = 0.33736 mm / 24.0 = 1.41% frame height
off-axis         acos(0.887508) = 27.44 deg   vs   half-FOV horiz atan(18/35) = 27.22 deg
```

3.1% of frame, **0.22 deg outside frame**. It was placed there because that was the only
ground verifiable as clear of existing props (`prp` AABB is x[-57703,+6], y[0,+129581]).

## 3. DEFECTS FOUND — ranked

| # | Sev | Finding |
|---|---|---|
| 1 | **High** | **`do_raycast` cannot find the ground.** Ray down at `[20000,-20000]` returned z `36963.543701171875` — *bit-identical* to `cliffm_terrain`'s AABB max z. It hit the bounding-box lid, not the surface. An agent using the obvious "raycast down to sit it on terrain" pattern places assets **hundreds of metres in the air**, silently. **There is no ground-height query on this tool surface.** |
| 2 | **High** | **`place_assembly_draft` writes the production master layer TO DISK.** `sq01_master.usda` physically contains `stupa_complex` (3 grep hits) with no explicit save. A "draft" placement is a durable shared-layer write. |
| 3 | **High** | **`previz-scale` skill documents a call the validator refuses.** Skill: *"A Manny ruler records here [`kind="queried"`]... `source` is `<kit_root>/characters/manny/manny.usda`... `kind` has two values only."* Handler: `RulerRequiredError: ruler['kind']=='queried' requires ruler['source'] to be an ABSOLUTE prim path`. The documented DEFAULT ruler path is unreachable. Workaround used: `kind="prior"` recording the same queried measurement. **Fix one side or the other.** |
| 4 | **High** | **Mixed kit vintages inside one assembly.** `cylinder`/`cube`/`hemisphere` resolved to pre-existing dprims at **kit 1.0.0**; `tube` was copied on-call at **1.2.0**. The draft layer records a single `kit_version: 1.2.0`. Per ADR 44's freeze policy this occurs on ANY partially-populated dprim tree. The recorded version's only job is identifying which kit geometry the sizing was solved for — and it now misidentifies it. |
| 5 | **Med** | **The bridge swallows exception text.** Every failure returns `{'ok': False, 'result': ''}`. Defect #3 had to be reproduced locally in Python to learn what was actually wrong. This makes every handler error undiagnosable from the agent side. |
| 6 | **Med** | **`list_prims` ignores `root_path`.** Passing `/world/sq01/prp` returned all 2148 prims of the whole stage, same as `/world`. Blows the token ceiling on any real stage — effectively unusable to an agent. |
| 7 | **Med** | **`check_prim_exists` is broken.** `'str' object has no attribute 'get'` on a valid call (`stage_file_path` + `prim_path`). |
| 8 | **Low** | **Returns are triple-wrapped**: `{"result": "\"'[...]'\""}`. Parsing needs `json.loads(ast.literal_eval(json.loads(x)))`. An agent will get this wrong. |
| 9 | **Low** | **The 10x `solved_scale_ue` heuristic misfires at monument scale.** `medhi` solved at 36.7x — not a wrong-primitive choice; the kit's largest primitive is 100 cm and a Sanchi medhi is 36.6 m. The skill says report-don't-absorb, so it was reported, but the threshold has no meaning above ~10 m. |

## 4. Known limits of what was built (not defects — disclosed simplifications)

- **`vedika` is a `tube`** = a solid ring wall. A real vedika is an open post-and-rail
  railing you can see through. 1 part instead of ~24. Flagged, not silent.
- **No shikhara.** A Nagara curvilinear spire is facets of one continuous surface —
  `kit-ceiling` territory. Not attempted, not faked. If one is ever wanted it is a kit-item
  request, not an assembly.
- **Nothing published.** `flatten_assembly` / `publish_assembly` never called. Verification
  is not authorisation.

## 5. RESUME HERE — two open decisions

1. **Re-place the stupa into shot.** It is 1.7 km from `cam_sq01` and 0.22 deg out of frame.
   Moving it needs a target xy near the prop cluster — and ground height there is
   **unresolvable** until defect #1 is fixed. Needs a human-supplied xy or a prim to sit beside.
2. **"A portion of a city" is not done.** One monument exists. Next assemblies planned:
   `courtyard_house` (placed 4-6x to make the fabric) and `pillared_hall` on a stepped plinth.
   Both are straightforward from the kit. Not started.

Related: `.crew/FINDINGS-theatre-mcp-integration.md`, `.crew/RUN-STATE-47-set-design-previz.md`.
