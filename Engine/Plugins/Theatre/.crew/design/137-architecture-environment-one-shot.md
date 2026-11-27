# Doc 137: Architecture - the environment one-shot (set design builds "the environment for this scene")

Status: DESIGN, 2026-11-26, architect. Nothing built. Sibling of doc 135 (Generate It) and doc 136 (shots from the
catalog); doc 136 section 7 names this as the next contract. Every decision marked **(architect)** is mine, not a
lead ruling. `[unverified]` marks a claim I could not check in code. Cites marked `(survey)` came from a read-only
sub-survey I ran over files I did not open myself; the file:line are as reported.

Abbreviations: TP = `C:\dev\python\theatre_py\python`, AG = `C:\dev\python\theatre-agents\mihira_agents\src\mihira_agents`,
WH = `C:\dev\python\theatre-agents\warehouse\src\warehouse`, SRC = `Source/` of this plugin.

## 0. Lead rulings this builds to (verbatim, 2026-11-26)

1. "users can still ask set desg to make the environment for this scene for them ... over there, i would ideally like the
   setdesg agent to figure out (either from warehouse, or from the environment) what assets constitute my environment,
   find them in the asset library, and one shot them. in case they're not found in the asset library, they stay as
   previz assemblies"
2. On "a proposal you review, Accept / Reject": "agree, but without the ghost material; ghost material will make it
   harder to see or estimate things".
3. A missing location may be built from its Metatron description without asking for a brief: "yes".
4. Doc 135 section 5: "for details like listing in the asset library, or figuring out its path, it will be dsql. for
   things like descriptions, we will need the mongo asset descriptions written by metatron." Join: "assets.id is the
   same as asset_id".
5. Doc 135 section 0.3: "creatures never sit under props. we should ideally only ever build anything in props,
   environments, foliage and vehicles."
6. Doc 135 section 0.2: "publish to T: too; but keep a copy on my local".

**RULED 2026-11-26 (lead, on section 9 + the main agent's review): "q1 yes, q2 skip, q3 agree, d3 agree, stand-ins
first".** So:
- Q1 / D4: previz may carry `environments` and `vehicles` (with the classifier audit in the same slice).
- Q2: local-only assets are SKIPPED, and listed in the proposal as skipped.
- Q3: the most-linked `environments` asset is the location; any other linked environment becomes a set piece.
- D3: Accept writes only what `add_asset` writes plus the additive `theatre:catalogAssetId`; no scene-format bump.
- **Stand-ins first (supersedes D5/D8's "one Generate It build per missing asset, up to 30, serially"):** the run builds
  the LOCATION for real (one generate build), puts a sized KIT STAND-IN (one kit primitive sized from the asset's
  description, tagged with its code exactly like a previz placeholder) for every other missing asset, runs the layout,
  and shows the proposal. Refining a stand-in into a proper assembly is a separate, later action (per asset, or a few in
  the background) - never on the critical path to the first proposal.

## 1. Decisions first (summary)

| # | Decision | Door | Recommendation |
|---|---|---|---|
| D1 | What "the environment" is | two-way | DSQL `asset_shot_links` over the sequence's LIVE shots, joined to the catalog; types `environments` = location, `props` / `foliage` / `vehicles` = set pieces; everything else excluded and listed. One new warehouse read `get_sequence_assets`. |
| D2 | Where an unaccepted proposal lives | **ONE-WAY** | An ON-DISK proposal layer in the LOCAL WORK AREA, sublayered into the live stage's SESSION layer while Set Design is open; source of truth is an op list (`proposal.json`) the layer is rendered from. Never in master, never under the sequence folder. |
| D3 | How Accept writes | **ONE-WAY** (what lands in master) | Re-author every entry through the SAME placement code `add_asset` uses, into master, in one change block, one write, backup first; additive `theatre:catalogAssetId`; missing assets land as tagged previz placeholders (tag = asset code), so the existing sweep swaps them once Generate It approves the real asset. No scene-format bump. |
| D4 | Missing environments / vehicles as previz | **ONE-WAY** (new payload path class) | Widen `PREVIZ_ASSET_TYPES` from `{props, foliage}` to Generate It's four types, with every consumer audited in the same slice. Needs a lead yes (section 9 Q1). |
| D5 | Who does the work | two-way | A C++ runner drives three phases: plan (Python, no agent) -> one Generate-It job per missing asset (existing `generate` surface) -> ONE layout run (new `environment` surface). Not one giant agent loop. |
| D6 | Layout inputs / brief override | two-way | New skill `environment-one-shot` replaces `interior-brief` / `exterior-brief` for this surface; the agent may place only planned assets; every placement carries a one-line reason citing the description. |
| D7 | UI | two-way | Set Design toolbar button + console twin; chat reaches the same runner through a proposal-scoped tool. Review panel lists entries; proposed prims draw with their REAL materials plus a line-box overlay; Accept = one undo step. |
| D8 | Caps | two-way | 60 assets per proposal, 30 builds per run, one build at a time; location first. |

## 2. D1 - which assets make up "the environment for this scene"

### 2.1 Facts
- DSQL `asset_shot_links` columns: `asset_id uuid NOT NULL, shot_id uuid NOT NULL, created_at, created_by, status
  varchar NULL`; 1157 rows on beta; every one of the 10 sampled rows has `status: null`
  (`C:\dev\python\rnd\warehouse\beta_shot_tables.json`, survey). The status value space is UNKNOWN.
- `shots` also carries `location_id` and `prop_ids` as TEXT (same file, survey). Not used here (D1 option C).
- Nothing in the warehouse reads `asset_shot_links` today: `catalog_sql.py:90` lists it in `OPTIONAL_COLUMNS_READ` with
  "not read yet (the environment one-shot)"; it is only written (`WH\dsql\sql.py:112-121`, `promote.py`) (survey).
- `get_sequence_shots` already filters archived / removed / deleted shots and orders by `sort_order`
  (`WH\dsql\catalog.py:281-293`, survey; doc 136 section 3).
- The browser listing carries NO asset id: records are `{Name, DisplayName, Tags, Bounds, Type, Category}`
  (`WH\dsql\catalog.py:177-179`). So the join to catalog rows must happen in the warehouse, and the theatre_py side keys
  on `(Type, Category, DisplayName)`, exactly as `_listing.build_site_listing` does (`TP\assetlib\_listing.py:62-70`).
- Availability is a client-side disk check: `published` = layer on T:, `local` = only under `local_root`, `missing` =
  neither (`_listing.py:31-38, 62-70`). The browser refuses a `local` drop "until it is published (lead decision
  pending)" (`_listing.py:33-35`).
- Descriptions: `get_asset_detail` renders Metatron's text, `description_source: "metatron" | "none"`, never errors on a
  Mongo failure (doc 135 section 5; `WH\server\tools\catalog.py:155-163`, survey).

### 2.2 Options
- A. **Warehouse joins links -> live shots -> assets in one read** (recommended).
- B. theatre_py calls `get_sequence_shots` then a per-shot / per-asset link call: N round trips, and the asset id has
  nowhere to join to client-side (the listing has no id).
- C. Use `shots.location_id` / `prop_ids` text columns: contradicts ruling 1's "from warehouse" as the lead framed it
  (links) and the columns are free text of unknown shape `[unverified]`. Kept as a cross-check only.

### 2.3 Warehouse tool `get_sequence_assets` (HTTP + MCP, catalog group, read-only; same `_Strict` request rules)
Request: `{project_id, sequence_id, describe: bool = true}`.
Response:
```
{env, sequence: {id, scene_number, location},
 project: {id, code},                 # added 2026-11-26 (as the listing's project); theatre_py cross-checks it vs MVL_PROJECT
 live_shot_count: int,
 assets: [{id, code, name, type, category, status, resolved: bool,
           shot_ids: [uuid, ...],          # live shots only, in shot order
           first_sort_order: int|null,
           description: str, description_source: "metatron"|"none"}],
 dropped_links: {not_in_project: int, unresolved: int}}
```
- SQL: `asset_shot_links JOIN shots` (same project, same sequence, same live-status filter as `get_sequence_shots`) `JOIN`
  the catalog's asset rows, resolved exactly as `build_asset_catalog` resolves type / category. Link rows whose
  `status` is `archived` / `removed` / `deleted` (any case) are dropped **(architect)** - the same vocabulary as shots,
  because the real value space is unknown; null = live.
- `code` = the browser's DisplayName rule (`a["code"] or a["name"]`, `catalog.py:172`).
- `describe=true` batches Metatron reads (one `$in` over the asset ids through `warehouse.mongo.metatron_reads`, same
  rendering as `get_asset_detail`). Any Mongo failure = every description `""` / `"none"`, never an error.
- Errors: 404 sequence not this project's; 503 `unreachable` naming the missing grant (reader needs SELECT on
  `asset_shot_links`), as `get_sequence_shots` does.

### 2.4 theatre_py `querylib.plan_environment_from_catalog(stage_path, proj_root)` (scope `read`; **agent-refused**: the "NOT agent-refused" wording is SUPERSEDED 2026-11-26 - the D5 runner plans without an agent and hands the finished plan to the layout agent as context, and doc 136's plan handler is agent-refused the same way)
Reads `MVL_WAREHOUSE_URL`, `MVL_PROJECT_ID`, `MVL_SEQUENCE_ID` (missing -> error naming it; doc 136 section 4 rule),
calls the tool through `assetlib/_warehouse.py`'s client, then classifies:
```
{"sequence": {...}, "location": Entry|null, "pieces": [Entry], "excluded": [{code, type, reason}],
 "already_placed": [{code, prim_path}], "counts": {...}, "caps": {"assets": 60, "builds": 30}}
Entry = {asset_id, code, name, type, category, availability: "published"|"local"|"missing",
         previz: {"exists": bool, "interface": path|null},
         action: "place"|"build"|"place_previz"|"skip", skip_reason: str|null,
         shot_ids, shot_count, first_sort_order, description, description_source}
```
Rules **(architect)**:
- Type gate = `assetlib/_generate.GENERATABLE_TYPES` (`_generate.py:37`, ruling 5). Characters and anything else ->
  `excluded` with the reason. One list, no copy.
- `environments` assets: the one with the most live shots (ties: lowest `first_sort_order`, then code) is the
  `location`; any further environment asset is `skip` "second location: not placed in v1".
- `published` -> `place`. `missing` with an existing local previz interface -> `place_previz` (reuse, never rebuild).
  `missing` otherwise -> `build`. `local` -> `skip` "local only: publish it first" (same rule as the browser,
  `_listing.py:33-35`; flips with the lead's pending browser decision).
- An asset code that is not a legal prim name -> `skip` with doc 135's message (`_generate.illegal_code_refusal`,
  `_generate.py:86`; lead: "don't handle spaces, instead put an error").
- `already_placed`: a prim under `/world/{scope}` whose `theatre:catalogAssetId` equals the id, or whose blockout tag
  equals the code, or whose payload resolves to the asset's interface -> not proposed again.
- `resolved: false` assets -> `excluded` "not typed in the catalog".

## 3. D2 - where an unaccepted proposal lives (the key one-way door)

### 3.1 What the code forces
- **Every save path writes every dirty, non-anonymous layer under the sequence folder.** `UTheatreStatics::SaveStage`
  (toolbar, autosave, timeline, SaveScene) saves the root, then every layer from `CollectUnsavedSequenceLayers`
  (`SRC\Theatre\Private\TheatreStatics.cpp:465-510`), which skips only anonymous layers, the session layer and layers
  outside the sequence folder (`TheatreStatics.cpp:429-443`). Autosave calls it on a timer
  (`SRC\TheatreEditor\Private\TheatreEditor.cpp:650-671`). So ANY proposal state reachable from master's own
  `subLayerPaths`, or any dirty file under `{seq}/`, is silently made durable by the next autosave.
- **The precedent for exactly this leak:** a shot `lay` inserted into the scene root in memory got saved there, and
  hygiene code now strips it (`TP\stagelib\_scene_sublayers.py:13-30`).
- **Session-layer authoring is proven to recompose in the stage actor** for payload arcs: the Route preview authors
  `over` + explicit payload in the session layer (`SRC\Theatre\Private\Blocking\TheatreRoutePreviewLayer.h:8-13`) and
  its GO / NO-GO probe read GO (`.crew\CHECKPOINT-2026-10-13-traversals-jumps.md:15`). NOT proven: `def` prims that
  exist ONLY in a session sublayer `[unverified]` - spike S0.
- **The render launcher refuses a non-empty session layer** (`SRC\TheatreRenderEditor\Private\TheatreRenderLauncher.cpp:331-367`):
  a render cannot run with a proposal attached. Correct behaviour, not a bug.
- `find_master_layer` picks the stack layer ending in `_master.usda` (`TP\utils\usd_utils.py:50-67`): a proposal file
  must never end with that suffix.
- `add_asset` hard-codes master for the prim + payload and the stage's EDIT TARGET for the translate
  (`TP\primlib\add_asset.py:329, 436-456`); `place_assembly_draft` likewise authors into master
  (`TP\primlib\place_assembly_draft.py:101-104, 166-193`). Neither can author a proposal today.
- choreoGRAPH's proposal is an op list in Python process memory, replayed and rolled back on every read, lost on a
  restart, drawn as transient ghost actors built from the component tree, never USD-composed
  (`TP\animlib\_blocking_proposal.py:5-6, 37-38, 173, 469, 530-566`; `TheatreBlockingProposal.cpp:1338-1360`) (survey).
  Ghosts need prims that already exist, and ruling 2 rules out their look - so it is the transaction model we reuse,
  not the drawing.

### 3.2 Options
- **A. Proposal file in the local work area, sublayered into the session layer (RECOMMENDED).**
  `{proj_root}/{proj}/work/envproposal/{seq}/` holds `proposal.json` (op list + revision, source of truth) and
  `proposal.usda` (rendered from the ops: `def Xform` slots under `/world/{scope}/{env|prp|fol|...}` with the REAL
  payloads - T: interface for published, the Generate-It work draft for built ones - and their transforms). Python
  inserts it at index 0 of `stage.GetSessionLayer().subLayerPaths` while Set Design is open.
  - Real materials: free - the prims compose like any placement.
  - Never saved into the scene: the session layer is skipped by every save (`TheatreStatics.cpp:434`), and the file is
    outside `{seq}/` anyway (`TheatreStatics.cpp:440`). Never synced: show sync covers the sequence folder (doc 115
    section 12, "Anim takes live inside the sequence folder, so the scene lock covers them").
  - Survives a crash: both files are on disk; on next Set Design entry, "An unfinished environment proposal for sc_02
    exists. Show it / Discard". Whether UE persists the session layer itself in the level is `[unverified]` (S0).
  - Cost: session opinions are the strongest in the stack. Harmless for NEW prims at new paths (all v1 does); v1 never
    proposes edits to an existing prim.
- **B. Proposal sublayer of master, on disk or anonymous.** Rejected: inserting into `master.subLayerPaths` dirties
  master; the next autosave writes master with a sublayer pointing at a work file (or an `anon:` id) - the exact
  `_scene_sublayers.py` leak, but now shipped to other machines by show sync with a path they do not have.
- **C. A copy of master swapped in on Accept.** Rejected: the user keeps working in Set Design during a long run, so
  the swap either loses their master edits or needs a three-way merge; it also swaps a layer under the stage actor and
  under the scene lock (doc 115) - the most expensive option on every axis.
- **D. choreoGRAPH-style transient actors.** Rejected: nothing to build them from without composing the payload, and
  ruling 2.

### 3.3 Lifecycle (option A)
- **Open** (`stagelib.open_env_proposal`, scope `proposal`): refuses unless Set Design (edit target == master, the same
  test as the sweep, `TP\stagelib\apply_blockout_sweep.py:130-151`), the scene is writable (`_previz_scene.scene_lock_state`,
  `TP\stagelib\_previz_scene.py:77-105`) and current-format. Proposal-scoped handlers skip the write guard
  (`TP\utils\write_guard.py:66, 106-110`, survey), so this check is the handler's own. One proposal per sequence.
- **Edit** (agent tools, section 5): each op appends to `proposal.json`, bumps `revision`, re-renders `proposal.usda`
  in one `Sdf.ChangeBlock`, saves both (work files, not scene files). No transaction open (the Route preview's rule,
  `TheatreRoutePreviewLayer.h:25-27`).
- **Detach / attach:** leaving Set Design (Shot Design, scene view, shot enter) removes the session sublayer entry;
  re-entering re-attaches from disk. Accept / Reject exist only in Set Design.
- **Reject:** detach, move the proposal folder to `work/envproposal/{seq}/.rejected/<UTC>/` (kept for diagnosis,
  outside the scene). The scene is byte-identical to before. Built drafts stay as Generate-It versions unless the user
  unticks "Keep the N built assets" (default ON **(architect)**: a rejected LAYOUT should not throw away good assets).
- **Accept:** section 4.

### 3.4 What else sees an attached proposal

| Code | Sees it? | Rule |
|---|---|---|
| Save / autosave | No | session + outside `{seq}/` (`TheatreStatics.cpp:429-443`). |
| Scene manifest / clips (`update_master_clips`, `_manifest_utils`) | No | they read master + clip layers, not the session layer `[unverified]` beyond the master-centric code read; S0 asserts a manifest regenerated with a proposal attached is byte-identical. |
| Flatten of a composed stage (`flatten_stage_for_clip`, `flatten_assembly`) | **Would** bake it in | Only runs in shot context, where the proposal is detached. S7 adds a hard refusal while attached. |
| Blockout sweep | Census would list proposal prims | Proposal prims carry `theatre:blockoutState = "proposed"`; the planner's allowlist skips any state not in `SWEEPABLE_STATES` (`TP\querylib\plan_blockout_sweep.py:69-79, 216-220`) and apply re-checks (`apply_blockout_sweep.py:167-192`). S7 also refuses the sweep while attached. |
| Outliner VM store | Shows them (composed) | Structural edits route to Python atomics that write master (CLAUDE.md "Outliner panels never touch USD directly"); on a session-only prim they would author orphan `over`s. S7: the VM marks nodes carrying `theatre:envProposal` and refuses structural edits with "Proposed - Accept or Reject first". Visibility toggles (session state) are allowed. |
| Viewport drag write-back | Would author an `over` in master | S7: `AUsdStageActor::TransformWriteBackOverride` (already a Theatre hook, CLAUDE.md "Take-Animated Prims") refuses drags of proposal prims in v1 (notification); a later slice redirects them into `propose_env_move`. |
| Render launcher | Refuses | Existing check, `TheatreRenderLauncher.cpp:367`. Correct. |
| Show sync / locks | No | not in the sequence folder; Accept is a `write-stage` handler, so the write guard and scene lock apply there. |
| Scene format 3 save (`TheatreSceneDataSave`) | No | it writes `{seq}_theatre.usda` shot records; the proposal adds no shot data. |

## 4. D3 - Accept: how it lands in master

`stagelib.accept_env_proposal(stage_path, proposal_id, expected_revision, keep_built=True)` - scope `write-stage`,
`THEATRE_AGENT_REFUSED` ("Accept is the user's decision; an agent proposes, it never accepts" - the choreoGRAPH rule,
`accept_blocking_proposal.py:5-7`, survey).

1. **Preconditions, nothing written:** proposal id + revision match (STALE otherwise); Set Design; scene writable +
   current format; every entry's source resolves; no prim-name collision with master (names were chosen against the
   composed stage, which includes master, so a collision means the user added one since: refuse naming it); no bake
   running (C++, as `TheatreBlockingProposal.cpp:1544-1550`, survey).
2. **Publish built assets FIRST (filesystem only):** for each `build` entry, flatten its work draft and publish it as a
   previz assembly (`publish_assembly`'s checks: every part resolved, non-degenerate). A failure stops here; master
   untouched; already-published previz stay (local, unreferenced, reused by the next run's `place_previz`).
   `[unverified]`: whether `publish_assembly` accepts a draft outside `previz/{asset}/draft/`; if not, S4 adds the
   explicit-draft form doc 135 section 4 already asks for.
3. **Backup:** master as it is in memory to `{seq}/.theatre_backup/<UTC>/` + JSON note (`_previz_scene.backup_layer`,
   `_previz_scene.py:217-240`).
4. **Author, one change block:** every entry through the placement code `add_asset` uses, with an explicit layer
   (S4 factors `add_asset`'s body into `_place_on_layer(layer, edit_layer, ...)`; `add_asset` stays a thin wrapper, its
   behaviour byte-identical):
   - published -> catalog payload, absolute T: ref (`add_asset.py:428-447`); environment aggregate via
     `ensure_env_assembly` (`add_asset.py:418-427`);
   - built / reused previz -> `asset_category="previz"`, `blockout_tag=<code>`, state `placeholder`, relative ref
     (`add_asset.py:373-417, 459-471`): the sweep's ordinary input.
   - Additive `custom string theatre:catalogAssetId` (lower-case uuid) on every accepted slot.
   - Transforms authored on master (Set Design's edit target): positions are scene-wide, like any Set Design placement.
   - One block, not N saves: `add_payload` saves master on every call (`TP\primlib\_placement_batch.py:5-9`), so S4
     extends the batch path (`_placement_batch.py`) to catalog / previz payloads, keeping its byte-parity test.
5. **One write:** master clean -> one `save_layer`. Master dirty (the light rig after open) -> the doc 112 5.2 pattern:
   apply the same edits to an anonymous copy of the file and export it, and in memory (`TP\stagelib\_scene_data_upgrade.py:726-747`);
   the user's unsaved work is never saved for them.
6. **Undo:** C++ records ONE `FCommandChange` with master's before / after text, opened AFTER the write (choreoGRAPH's
   pattern, `TheatreBlockingProposal.cpp:1582-1645`, survey); undo / redo restore master text through a write-stage,
   agent-refused restore handler that refuses if master changed since. Undo does not unpublish previz (filesystem;
   harmless, local, reusable) - stated in the Accept dialog.
7. **Detach + archive** the proposal folder to `.accepted/<UTC>/`.

**After Accept - the sweep path (ruling 1, "they stay as previz assemblies"):** a previz placeholder carries
`theatre:blockoutTag = <code>`. When Generate It approves `<code>` (doc 135 section 3, catalog layout on T: + local),
the user runs the existing sweep with `{<code>: {asset_type, asset_category: <catalog category>, asset_name: <code>,
scale_policy}}`; `plan_blockout_sweep` resolves the T: path (`plan_blockout_sweep.py:330-331`) and
`apply_blockout_sweep` swaps the payload, absolute (`apply_blockout_sweep.py:259-268`). S4 adds a "Sweep approved
assets" helper that builds that mapping from `theatre:catalogAssetId` + the listing, so nobody types it.

**Scene format (CLAUDE.md, doc 105):** what lands in master is what `add_asset` already authors, plus one additive,
optional string attribute that older builds ignore - the same additive rule doc 136 section 5.1 used for
`theatre:shot:catalogId` and the route attributes use. **No bump (architect).** D4 is the exception that needs the
lead's word (section 9 Q1).

## 5. D4 - missing environments and vehicles

`PREVIZ_ASSET_TYPES = {"props", "foliage"}` (`TP\utils\path_safety.py:61`) and the stage-mode `create_draft` refuses
other types (`AG\agents\setdesg\tools.py:437-438`, survey). Generate It accepts four types (`_generate.py:37`).
Ruling 3 requires a missing LOCATION (type `environments`) to be built, and ruling 1 says missing assets "stay as
previz assemblies". With the set as it is, the location cannot be a previz placeholder.

- **A. Widen `PREVIZ_ASSET_TYPES` to `GENERATABLE_TYPES` (RECOMMENDED).** Payload paths `{type}/previz/{code}` for two
  more types. Old readers compose them unchanged (it is just a payload), so no format bump; but every classifier of
  previz paths must learn them in the SAME slice: `utils/sync_deps.py`, `utils/previz_deps.py`, `_previz_scene`,
  `list_previz_pins`, `promote_draft_placements`, `upgrade_previz_layout` `[unverified list - S4 greps it]`.
  `add_asset`'s environment-aggregate branch is not hit (`asset_name == asset_category` is false for category
  `previz`, `add_asset.py:418`).
- B. Build the location as `props` previz: placed under `prp/`, swept into an environment asset under `prp/` - wrong
  scope directory forever. Rejected.
- C. Leave missing environments / vehicles unbuilt and say so: violates ruling 3. Fallback only if the lead says no to A.

Parts limit: an exterior assembly is capped at 250 parts (`exterior-brief`, survey); the location build inherits it.

## 6. D5 / D6 - who builds and lays out, and from what

### 6.1 Phases (C++ `FTheatreEnvOneShotRunner`, TheatreEditor)
1. **Plan** - `plan_environment_from_catalog` (no agent). Shows the plan: "Location: brownstone_street (missing, will
   be built). 14 pieces: 9 in the library, 5 to build. Excluded: 3 characters." Start / Cancel.
2. **Build** - one Generate-It job per `build` entry, sequential: `generate_version_begin(direction=<fixed text: "Environment
   one-shot for <seq>: build from the catalog description; no brief.">)`, then the EXISTING `generate` surface
   request (doc 135 section 4). Reuses the host's `check_generate` (`AG\agents\setdesg\generate.py:80-111`, survey) and
   Generate It's version rows, so each built asset can later be opened in Generate It and approved as is.
   Generate mode already never asks the director and records its reading in the report (`generate.py:53-70`, survey):
   ruling 3 is satisfied by the existing mode.
3. **Layout** - ONE request to a new surface `environment` (router: `AG\agents\jeeves\router.py:146-149` gains a third
   branch, survey) running `EnvironmentSetDesgAgent` (a sibling of `GenerateSetDesgAgent`) with
   `context = {"surface": "environment", "proposal_id", "revision", "plan": <the plan>, "built": [{code, bounds_cm}],
   "shots": <get_sequence_shots intents>}`.
4. **Review** - the panel (section 7).

Why not one agent loop: the stage-mode cap is 80 iterations (`AG\agents\setdesg\agent.py:23`, survey); 30 assemblies
of tens of parts each cannot fit, and a failure in asset 17 would kill the layout. Separate jobs fail one asset at a time.

### 6.2 The layout agent's tools (proposal-scoped only)
- Reads: the existing stage-bound reads (`tools.py:60-70`, survey) - they compose the session layer, so the agent
  measures proposed prims like placed ones.
- Writes (new, scope `proposal`, theatre_py `stagelib`): `propose_env_place(proposal_id, expected_revision, asset_id,
  location, yaw_deg, reason)`, `propose_env_move(..., entry_id, location, yaw_deg, reason)`, `propose_env_remove(...,
  entry_id)`. `asset_id` must be in the plan with action `place` / `place_previz` / a finished build: the agent cannot
  add anything the script did not link.
- NOT bound: `add_asset`, `place_assembly_draft`, `set_prim_transform`, `delete_prim`, publish, sweep, accept.
- `check_layout` + the gated `report` stay (`tools.py:608-650`, survey): no interpenetration unless named.

### 6.3 Inputs and the brief override
- Location extent first: the location is placed at the world origin, yaw 0 **(architect)**; it is the ruler for the
  rest (previz-scale's discipline).
- Each piece: its description (Metatron "Look" + "From the script" quotes), its size (published extent or `bounds_cm`),
  and the shots it appears in with their `action` / `shot_size` / `camera_angle` (doc 136's intents). Pieces that share
  shots cluster; a piece's "From the script" quote decides where it goes when it names a place ("by the window").
- `sub_location`: NOT found in the DSQL `sequences` / `shots` columns (`beta_shot_tables.json`, survey) `[unverified
  where it lives - possibly Metatron's setting_context]`. v1 uses `sequences.location` (the heading) only.
- Skills for this surface **(architect)**: `environment-one-shot` (new: states ruling 3, "place only planned assets,
  never dress", one-line reason per placement citing a quote, judgement calls go into `report.assumptions`),
  `previz-scale`, `layout-clearance`, `set-asset-structure`, `camera-conventions` (facing). **Not loaded:**
  `interior-brief`, `exterior-brief` (stage mode loads them always, `agent.py:47-52`, survey) and `design-proposal`
  (it stops for a ruling when a number is invented, which ruling 3 overrides here). Never `ask_director`.

## 7. D7 - the UI

- **Trigger:** Set Design toolbar "Build the environment from the script" (enabled: Set Design, `MVL_SEQUENCE_ID` set,
  scene writable, no proposal attached); console twin `Theatre.Env.OneShot`. Chat ("make the environment for this
  scene"): the stage-mode set-design agent gets a proposal-scoped tool `start_env_one_shot` (theatre_py -> `utils/ue_bridge.py`
  -> `UTheatreEnvOneShotLibrary::Start`, the same bridge `register_camera_take` uses) that returns at once ("started; see
  the Environment panel"); the runner is the only path, so the chat and the button cannot diverge.
- **Seeing it:** proposed prims are composed USD, so they render with their real materials (ruling 2). To tell proposed
  from placed without touching materials: a thin line-box + label per entry (line batch, the choreoGRAPH path technique,
  `TheatreBlockingProposal.cpp:1389-1408`, survey), toggleable.
- **Panel `STheatreEnvProposalPanel`:** header (sequence heading, phase, Stop); one row per entry: code, type, badge
  (in library / built vN / reused previz / failed / skipped + reason), shot count, the agent's reason; click = frame it.
  Footer: Reject (with "Keep the N built assets") and Accept (dialog: "Places N assets into master; M are previz
  placeholders the sweep will replace once approved in Generate It. Publishes M previz assemblies locally. One undo
  step."). Accept / Reject disabled while any phase runs or a bake runs.
- **C++ pieces:** runner (state machine, NDJSON via `TheatreAgentChatShared.h`), panel, session attach/detach on mode
  switch, Accept `FCommandChange`, crash-resume offer, guards of section 3.4.

## 8. D8 - scale (30 missing props)

- **Caps (architect, two-way):** 60 entries per proposal; 30 builds per run; one build at a time (the `/exec` bridge
  hops every call to the game thread, CLAUDE.md "Agent Stack"; parallel builds would contend for it). Over the cap: the
  plan lists the rest as `skip` "over this run's cap; run again after Accept" - a second run sees the accepted ones as
  `already_placed`.
- **Order:** location first (the ruler), then pieces by shot count desc, then `first_sort_order`, then code.
- **Time:** unmeasured. Each build is one agent run (the bridge timeout is 600 s per call, `AG\core\config.py:54`,
  survey). S6 logs per-build seconds; the plan screen shows "about N builds" only, never a guessed duration.
- **Failure:** a failed / stopped build marks its entry, the run continues; layout runs on what exists. Stop during
  builds -> "Lay out what is built / Discard".

## 9. Open questions for the lead (escalated, not assumed)

1. **D4:** may `previz` carry `environments` and `vehicles` (new payload path class `{type}/previz/{code}`)? Without it a
   missing location cannot "stay as a previz assembly" and ruling 3 cannot be met.
2. `local`-only assets: placed, or skipped like the browser does? (Tied to the browser decision `_listing.py:35` calls
   pending.) v1 skips.
3. A scene with more than one linked `environments` asset: v1 places the most-linked one only.

## 10. Risks (honest)

- **S0 is a go / no-go.** If `def` prims in a session sublayer do not build actors in the stage actor, option A falls
  back to the TODO already written for the Route preview: an anonymous sublayer at index 0 of the ROOT layer
  (`TheatreRoutePreviewLayer.h:22-23`) - with the save leak of section 3.1 to guard (the root is saved by
  `save_root_layer`), so it would need a pre-save strip like `_scene_sublayers.py`. Worse; decide only on evidence.
- Props on a published environment need ground heights; the raycast "can't find ground" defect from the 2026-09-14
  previz run (MEMORY.md) may bite. The layout agent places on the location's top surface by bounds until raycast is
  proven.
- `asset_shot_links.status` value space is unknown (10 of 1157 rows sampled).
- Generate-It approval of an `environments` asset: the catalog layout of an approved environment vs the aggregate /
  sections shape `ensure_env_assembly` expects (`TP\stagelib\ensure_env_assembly.py:50-54`) is `[unverified]`; the
  sweep of a previz location onto it needs a test in S4.
- Accept's previz publish cannot be undone by Ctrl+Z (filesystem). Stated in the dialog.

## 11. Slice plan

| Slice | What | Repo / discipline | Depends | Test |
|---|---|---|---|---|
| **S0 (first)** | Spike, editor: an on-disk layer with `def Xform` + T: payload + a work-draft payload, sublayered into the stage actor's session layer in Set Design: actors + real materials appear; `SaveStage` / autosave leave master and the file byte-identical; detach on Shot Design; level save does not persist it; scene manifest regen unchanged. Also: does generate mode build `environments` / `vehicles` today? | Theatre C++ + theatre_py / unreal-engineer | - | one console-driven runsheet, GO / NO-GO log line |
| S1 | **BUILT (unbuilt in UE), 2026-11-26** (`warehouse/.../tools/catalog.py`, `dsql/catalog.py`, 20 new tests; one registry read, not `$in`). Warehouse `get_sequence_assets` (SQL, batch Metatron render, 404 / 503) | warehouse / backend + data | - | unit tests on fixture rows incl. null / archived link status |
| S2 | **BUILT (unbuilt in UE), 2026-11-26** (`querylib/plan_environment_from_catalog.py`, agent-refused, adds `stand_in`; shared `_listing.classify_availability`; 38 tests). theatre_py `plan_environment_from_catalog` (classify, availability, already_placed, caps, order) | theatre_py / python | S1 contract (mockable) | offline tests with a fake warehouse + temp T: / local trees |
| S3 | theatre_py proposal store: open / attach / detach / `propose_env_place|move|remove` / reject; `proposal.json` + rendered `proposal.usda`; `blockoutState "proposed"` | theatre_py / python | S0 GO | pxr tests: render determinism, revision STALE, reject leaves master byte-identical |
| S4 | Accept: `_place_on_layer` refactor (byte-parity with `add_asset`), batch catalog / previz payloads, previz publish from a work draft, backup, one write / dirty-master export, `theatre:catalogAssetId`, restore handler; D4 widening + classifier audit (if Q1 = yes); "sweep approved assets" mapping | theatre_py / python | S3 | byte-parity test; accept -> sweep round trip on a fixture; old-reader fixture (format-2 Theatre composes the accepted master) |
| S5 | Agent host: `environment` surface + `EnvironmentSetDesgAgent`, tool binding, `environment-one-shot` skill; regenerate `theatre_tools.json` deliberately (CLAUDE.md: auto-regen is not trustworthy) | theatre-agents + theatre_py skills / python | S3 | router test, tool-surface test (no master writers bound), scripted mock run |
| S6 | C++ runner + panel + console twins (`Theatre.Env.OneShot`, `.Accept`, `.Reject`, `.Status`), Accept undo step, crash-resume offer | Theatre C++ / unreal-engineer | S2-S5 | automation tests for runner state machine + plan parsing; lead runsheet on cor sc_02 sh001 |
| S7 | Guards: outliner refusal on proposal nodes, drag refusal via `TransformWriteBackOverride`, sweep + flatten refusal while attached, line-box overlay | Theatre C++ + theatre_py / unreal-engineer | S6 | automation tests on the pure predicates |
| S8 | Chat trigger: `start_env_one_shot` via `ue_bridge` + stage-mode tool | theatre_py + theatre-agents | S6 | mock-host run |
| later | Drag-to-nudge redirected into the proposal; second location; per-shot visibility from `shot_ids` | - | - | - |

S1, S2 (against the contract), and S5's skill text can run in parallel with S0; S3 onwards waits for S0's GO.

## 12. S0 - the spike as written (2026-11-26, unreal-engineer; NOT run yet)

Script: `.crew/scripts/envproposal_spike.py` (Python only, no C++, nothing to build). Unattended on Slate ticks; prints a
table + `ENVSPIKE VERDICT GO | NO-GO | INCOMPLETE` and writes `.crew/scripts/envproposal_spike_result.json`.
Smoke-tested offline (pxr 0.26, `unreal` stubbed): the spike layer composes from a session sublayer, both kit payloads
load geometry with their bound material, master stays clean, cleanup restores the session sublayers and removes every
file / folder it made. The editor half (stage actor, components, packages, mode switch) is unverified until the lead runs it.

**Lead's block** - open a format-3 scene with a stage and at least one shot (cor sc_02 or hem sc01) in **Set Design**,
press **Save** once (so nothing is unsaved: check 2's save test refuses to save your work for you), then paste:
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/envproposal_spike.py"
```
Hands off until `ENVSPIKE VERDICT` (about a minute; the viewport jumps to Shot Design and back once in check 5).
`... envproposal_spike.py" noswitch` skips check 5.

| Row | PASS means |
|---|---|
| PRE | Set Design (edit target = master and no scene_clips / shot lay on the root), writable, format read, `/world/{scope}/prp` defined; every file under `{seq}/` hashed. WARN = not format 3 (still runs). |
| 1 | `work/envproposal/{seq}/spike_proposal.usda` DEFINES `envspike_kit` (kit cube payloaded in place, absolute: the T: stand-in) and `envspike_draft` (a kit-cube copy in the work area, relative: the Generate-It draft stand-in) under `/world/{scope}/prp`; sublayered at index 0 of the SESSION layer, the stage actor generated components with real materials (no override slot, no engine default, no ghost) and non-zero bounds. Class, material, mesh / material packages, bounds in the JSON. |
| 1c | Same, for a real catalog prop: the first master prop whose payload is outside the local tree and exists on disk. SKIP if master has none. Not part of the verdict. |
| 2 | The attach changed no sequence layer's dirty flag, master never mentions the proposal, then the save path ran with it attached (the `save_root_layer` handler C++ SaveStage dispatches + a mirror of `CollectUnsavedSequenceLayers`; SaveStage itself is not Python-callable) and every sequence file is byte-identical, master not even rewritten (mtime). PARTIAL = unsaved work at start, save skipped. |
| 3 | No new dirty content package; the generated actors are transient (absent from `EditorActorSubsystem.get_all_level_actors`); no generated mesh / material in a `/Game` package that existing placements do not also use. Also lists what the USD stage editor's PreSaveWorld hook would offer to save. |
| 4 | Detached: components, prims and actors gone, actor count and session sublayer list back to the start, no sequence layer newly dirty. The session layer's own dirty flag is reported, not judged (below). |
| 5 | INFO: SURVIVED or DROPPED across Set -> Shot -> Set Design. A CONTROL round trip runs first with no proposal; the files Theatre's own Shot Design entry writes must be byte-identical with the proposal attached. FAIL = could not switch, or the files differ. |
| SAFETY | Every sequence file byte-identical start vs end. FAILs loudly otherwise, naming the phase that changed each file. |
| CLEANUP | Session sublayers as at start, spike file + draft copy + created folders deleted, back in Set Design. |

VERDICT GO = 1, 2, 3, 4 PASS, CLEANUP PASS, and SAFETY clean (or changed only by the control round). INCOMPLETE = 2 PARTIAL.

**Found while writing it (source reads, not yet measured):**
- **Check 5 writes the scene, by Theatre's design, not the spike's.** On a writable scene `enter_shot_design` re-saves
  clips and re-exports the manifest (`TP\stagelib\enter_shot_design.py:66-70`, `_manifest_utils.py:451-454`). So
  "leave the scene exactly as found" and "switch to Shot Design" conflict whenever master changed since the manifest was
  last made. The spike runs the control round before attaching and attributes those writes; `noswitch` avoids them. The
  manifest itself cannot see the proposal: `apply_master_defaults` opens master on its own `Usd.Stage`, without the
  editor's session layer (`_manifest_utils.py:315-318`).
- **The level does not persist the session layer:** `AUsdStageActor::Serialize` writes its state only for PIE / transactions
  (`Engine\Plugins\Importers\USDImporter\Source\USDStage\Private\USDStageActor.cpp:3946-3969`), and generated components
  are `RF_Transient` when not importing (`USDSchemas\Private\USDGeomXformableTranslator.cpp:432-437`). That answers the
  `[unverified]` in section 3.2. **But** the USD stage editor's PreSaveWorld hook visits every DIRTY used layer
  (`USDStageEditor\Private\USDStageEditorModule.cpp:516-528, 106-205`): a non-anonymous one is force-saved, an anonymous
  one (the session layer) opens a Save-As browser, as `ShowSaveLayersDialogWhenSaving` allows. For S3: always save
  `proposal.usda` after each re-render, so a level save has nothing of it to write.
- **The session layer stays dirty after detach.** An anonymous layer only goes clean by Save or Reload, and Reload would wipe it.
  The Route preview already leaves it dirty the same way. Harmless to Theatre's save (it skips the session layer), but
  it shows up in the PreSaveWorld list above.
- **Undo hazard for S3 / S6:** a `subLayerPaths` change recorded by `UUsdTransactor` replays as `ClearMetadata("subLayers")`
  on undo (`TheatreStatics.cpp:1262-1285`, EnterShotDesign's comment). The spike runs outside any transaction. The C++
  attach / detach must null `GUndo` as EnterShotDesign does. Whether a SESSION-layer change is recorded is unmeasured;
  build it as if it is.
- New payloads load only if the stage's load rules cover them; the spike `Load`s any that compose unloaded and reports it
  (`payloads_needed_explicit_load`). If that list is non-empty, S3's attach must load its prims explicitly.

**S0 item: can generate mode build `environments` and `vehicles` today? Yes in code, with one exception. Not run.**
- theatre_py: generate mode is `create_assembly_draft`'s explicit-draft form (`draft_layer` given,
  `TP\stagelib\create_assembly_draft.py:287-291`). Its type check is `_generate.GENERATABLE_TYPES = {props,
  environments, foliage, vehicles}` (`_generate.py:37`, via `create_assembly_draft.py:314-327`). It is **not**
  `PREVIZ_ASSET_TYPES = {props, foliage}` (`utils\path_safety.py:61`), which only the previz form checks
  (`create_assembly_draft.py:300`). `generate_approve` publishes to the catalog layout `{type}/{category}/{code}`, local
  then T:, through `_write_layout_a`, and deliberately never calls `publish_assembly`, which is the step that checks
  previz types (`assetlib\generate_approve.py:1-20`).
- Agent host: in generate mode `create_draft` takes the type from the host request with no props / foliage check
  (`AG\agents\setdesg\tools.py:425-428`). That check applies only in stage mode (`tools.py:436-438`).
- Exception: an `environments` asset whose code equals its category is refused (`_generate.py:135-141`, the
  environment's own aggregate, built from its sections). Codes that are not legal prim names are refused too (`_generate.py:86`).
- Not shown: that a location-sized build fits the 80-iteration cap (`AG\agents\setdesg\agent.py:23`) and the kit ceiling.
  Also whether an approved environment has the shape `ensure_env_assembly` expects (section 10).
- What this means for D4: the stand-ins-first ruling builds the location through Generate It, which already accepts
  `environments`. Q1's widening is still needed on the ACCEPT side: section 4 step 2 publishes built drafts as previz
  (`{type}/previz/{code}`), and `publish_assembly` / `flatten_assembly` still check `PREVIZ_ASSET_TYPES`.
