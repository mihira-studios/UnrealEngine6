# ADR 124: theatre_py package layering and the command-name alias period

- **Status:** PROPOSED (2026-11-19). Nothing here is ratified. Every item in "Open questions" is still undecided.
- **Brief:** doc 121 (codebase migration), Phase 2. **Sibling:** ADR 122 (`theatre_contract.json` schema, not yet written). This ADR states what alias data 122 must carry and does not design the contract.
- **One-way doors:** (1) the `lib.cmd` names that C++, skills and scripts hard-code; (2) dropping old theatre_py support for older Theatre builds (`THEATRE_BUILD_MIN`). Bare MCP tool names are **not** a door this ADR opens. See section 1.3.
- **How this was measured:** read-only Grep/Glob on 2026-11-19. Line counts are Grep `^` counts, so they include blank lines. "theatre_py" means `C:\dev\python\theatre_py`. "Plugin" means `C:\dev\UnrealEngine\Engine\Plugins\Theatre`.

---

## 1. Context

### 1.1 Measured surface

| Package | Public handler modules | Private `_*.py` | Unscoped (no `THEATRE_MUTATION_SCOPE`) | `THEATRE_AGENT_REFUSED` |
|---|---|---|---|---|
| animlib | **136** (46 `propose_*`) | 39 | 8 | 13 |
| querylib | 67 | 3 | 19 | 2 |
| stagelib | 48 | 13 | 29 | 6 |
| primlib | 29 | 7 | 24 | 0 |
| assetlib | 14 | 2 | 10 | 0 |
| **Total** | **294** | 64 | **90** | 21 |

- **Tool spec.** `theatre_tools.json` has 272 tools: animlib 123, querylib 64, stagelib 42, primlib 29, assetlib 14. That is 294 − 21 refused = 273, minus one: `querylib.get_scene_format_version` is missing. So the committed spec is stale by one tool, the same failure mode CLAUDE.md warns about.
- **Stale docstring.** `utils/write_guard.py:20` still says "87 handlers declare no scope". The measured number is 90.
- **animlib size.** About 27.0k lines: 8,869 in public modules and 18,090 in private ones. `animlib/_route_*.py` (20 files) is **11,125** lines. The whole choreoGRAPH private set (route + `_direction*` 2,479 + `_blocking_proposal` 1,596 + proposal/pair/face helpers) is about 15.9k. The largest files are `_route_take.py` 1,942, `_blocking_proposal.py` 1,596, `_route_kinematic.py` 1,437, `_route_shot.py` 1,278 and `_route_bake_records.py` 1,069.

### 1.2 Where the lib list is hard-coded

The same five-lib list is copied into five places, and they must change together:

| Site | Effect if a new package is missing from it |
|---|---|
| `Content/Python/scripts/theatre_dispatch.py:170` `_LIBS` | Not dispatchable. Loud. |
| `Content/Python/scripts/tools/gen_theatre_api.py:36` `_LIBS` | Not in the tool spec. Silent. |
| `utils/write_guard.py:44` `LIBS`, and `:74` (querylib exempt by name) | **Its writers bypass the newer-scene-format write guard. Silent safety regression.** |
| `utils/scene_camera.py:29-30` `READ_LIBS = {"querylib"}`, `READ_COMMANDS`; imported by `mcp_server/scene_camera_guard.py:29-30` | Moved reads are judged as writes. Fails closed: reads that name `cam_<scope>` get refused. |
| `utils/write_guard.py:47-61` `_UNSCOPED_READS` / `_VIEWING` (by `lib.name`) | Moved unscoped reads (e.g. `animlib.next_take_version`) become guarded. Fails closed. |

theatre_py also has **name-keyed tables** that use exact `lib.cmd` strings. 121 string literals in 49 files:

- `animlib/_blocking_proposal.py:57-115`: `WHITELIST`, 40 `animlib.*` + 4 `stagelib.*` (places). Also `:280-285`, where `real_atomic` does `importlib.import_module(f"..{lib}.{name}")`.
- `:949`: `OP_NAMES`, which strips the lib, so propose_ops op names are bare.
- `animlib/apply_manual_route_edit.py:10-41`: `_MANUAL_CMDS` (33) and `_SOLO_CMDS`. Membership is exact-match on a `cmd` that **C++ passes as an argument**. Dynamic import at `:128-129`.
- `animlib/propose_*.py`: 44 `make_mirror("animlib.x", ...)` targets (e.g. `propose_add_route_mark.py:8`). 4 of these target `stagelib.*_place`.
- Agent-facing error text names tools, e.g. `_blocking_proposal.py:272` and `:960`.

### 1.3 Who calls command names, and in which form (orchestrator pushback 1)

| Caller | `lib.cmd` form | Bare form | Evidence |
|---|---|---|---|
| Plugin C++ (`Source/`) | **170 literals, 77 distinct**: animlib 130/54, querylib 32/16, stagelib 8/7, primlib 0, assetlib 0. 151 are production and 19 are in `TheatreRouteGroupTest.cpp` | **52 call sites, 45 distinct** (TheatreStatics, Timeline, VM structural ops, camera console) | e.g. `TheatreRouteEdit.cpp:3167` `animlib.apply_manual_route_edit`; `TheatreStatics.cpp:279` `add_asset` |
| C++ string *comparisons* on its own `Cmd` | `TheatreRouteEdit.cpp:3240,3281`, `TheatreRouteGroup.cpp:2928`, plus test asserts | — | A rename that misses one compiles and fails silently (the tab no longer switches on create) |
| C++ kwargs that carry a command name | `TheatreBlockingProposal.cpp:1504` (`cmd` for `propose_blocking_op`), every `apply_manual_route_edit` step | — | Nested names, which the dispatcher alias cannot see |
| Program target `Source/Programs/TheatreEditor` | 0 | 0 | — |
| MCP server (`theatre_py/mcp_server`) | Wire command built as `f"{x-lib}.{name}"` (`tools_generated.py:135`); 5 hard-coded `querylib.*` | **Tool names are bare** (`tools_generated.py:178`) | — |
| mihira_agents (current host) | 0 in src. Test fixtures `_choreograph_fixtures.py:179,419` | Binds by bare name (`mcp_tools.py:118`); bare lists in `choreograph/binder.py:42-96` | — |
| mvl_agents (legacy, `/exec`) | About 30, all primlib / stagelib.save_root_layer / querylib generic reads | — | `dunia/nodes/execute_ops.py:33-39`. **None of these names move.** |
| theatre-agents tests importing handler modules | 9 imports, `test_setdesg_style_author.py:50-56`, 1 in `dunia/tools/coordinate_tools.py` | — | All are querylib/assetlib style reads that this ADR does **not** move |
| Skills (`theatre_py/skills`, 23 SKILL.md) | 16 mentions in 4 choreograph-* files, 11 distinct (9 querylib, 2 animlib) | 461 backticked tokens (upper bound) | e.g. `choreograph-multi-character/SKILL.md:47` |
| `.crew/scripts` (124 .py) | 51 files, 289 lines | — | Plus 19 files that import `theatre_py.python.<lib>` directly |
| `Tools/AgentHost/agents/allowlists/*.json` (deprecated host) | 48 entries in 5 files | — | — |
| theatre_py tests | 905 `theatre_py.python.<lib>` references in 129 files | — | 0 string-target monkeypatches |

**Conclusion for pushback 1.** The brief says the renamed command names "are the agents' tool names". For the live host that is **false**:

- MCP tool names, the mihira binder, the propose_ops op vocabulary (`OP_NAMES`, `_blocking_proposal.py:949`) and the bare-name C++ calls all use **stems**. Stems do not change under this ADR.
- The move changes only the `x-lib` field and every `lib.cmd` string.

The real alias surface is:

- the plugin's **142 C++ literals of names that move** (all 130 animlib, 12 of 32 querylib; 6 of 8 stagelib literals also move),
- theatre_py's internal name tables,
- 16 skill mentions,
- `.crew` scripts,
- an old `theatre_tools.json` whose `x-lib` drives the MCP wire command.

That is smaller than "every agent tool" and larger than the brief's "~80 C++ strings".

### 1.4 Version skew is real, and it determines the alias mechanism

- theatre_py ships separately from the plugin:
  - `write_guard.py:8-12` and `theatre_compat.py:3-11` (lead ruling cited there, doc 115 section 9 ruling 6).
  - `C:\deployments\packaging\release.spec.json:47` pins `api` by `"rev": "theatre_py@a759a38"`, separately from `:18` `"theatrePlugin"`.
- An **older plugin's** dispatcher hard-codes the five old libs (`theatre_dispatch.py:170`). It cannot index `routelib` at all.
- So aliases that live only in a new dispatcher protect nothing on an old build. The choice is between:
  - physical shim modules at the old paths, or
  - refusing old builds via `THEATRE_BUILD_MIN` (`theatre_compat.py:18`; enforced at `theatre_dispatch.py:196-207`).
- Section 2.4 chooses the second.

### 1.5 Import graph today (orchestrator pushback 2)

Cross-lib imports: 232 import lines in 108 files reference a lib, intra-lib ones included. Most cross-lib edges are **lazy** (inside functions), so nothing fails at import time; the cycles are logical. These are the measured package-level 2-cycles:

| Cycle | A → B (examples) | B → A (examples) |
|---|---|---|
| primlib ↔ stagelib | `add_camera.py:6`, `add_light.py:6`, `add_asset.py:6`, `duplicate_prim.py:2`, `place_assembly_draft.py:35` → `stagelib.gen_unique_asset_name`; `set_camera_intrinsics.py:6`, `set_static_xform_on_layer.py:6` → `_manifest_utils`; `set_shot_instance_transform.py:101` → `_shot_layer_paths`; `_skel_authoring.py:44,80` → bind/unbind_skel; `add_asset.py:196,426` → `_wrapper_layers`, `ensure_env_assembly` | `apply_prim_edits.py:39-42`, `build_blockout_plan.py:116-122`, `apply_blockout_sweep.py:36-39`, `bind_skel_topology_to_master.py:12`, `create_scene_stage.py:13,71`, `_wrapper_layers.py:539` |
| primlib ↔ assetlib | `add_asset.py:7-9`, `add_assembly_part.py:48`, `place_assembly_draft.py:30`, `_placement_batch.py:57` | `ensure_dprim.py:493` → `primlib.set_custom_string_attr` |
| stagelib ↔ assetlib | `create_assembly_draft.py:34`, `_wrapper_layers.py:211,751` | `author_kit_item.py:22`, `ensure_dprim.py:151`, `publish_assembly.py:47` → `stagelib._wrapper_layers` |
| primlib ↔ querylib | `set_prim_lookat.py:10` (top level) → `get_prim_basis_vectors`; `place_assembly_draft.py:34`, `_placement_batch.py:58` → `BLOCKOUT_STATE_DRAFT`; `_skel_authoring.py:43` → `find_skel_root_in_asset` | `plan_blockout_sweep.py:44` → `primlib._payload_authoring` |
| stagelib ↔ querylib | `apply_blockout_sweep.py:40-41`, `build_blockout_plan.py:26`, `annotate_blockout_interiors.py:63`, `update_previz_pin.py:76,229` | `get_shot_layer_context.py:65`, `list_gen_anim_takes.py:30-31`, `list_assembly_versions.py:44`, `list_previz_pins.py:63`, `report_asset_back_references.py:366`, `_previz_pin_scan.py:47` |
| primlib ↔ animlib | `_skel_authoring.py:46` → `load_skel_anim_to_layer.SKEL_ROOT_SUFFIX_KEY` | 20+ lines, e.g. `save_animation.py:12-17`, `build_camera_move.py:38` |
| stagelib ↔ animlib | `add_shot_clip.py:9` → `animlib._bake_active_camera_to_clip`; `create_place/move_place/delete_place/set_place_slots` → `_direction_places`, `_route_take`; `ensure_{direction,route,gen_anim}_arc*` → `_direction`, `_route_take`, `_gen_anim`; `apply_blockout_sweep.py:322`, `unbind_skel_topology_from_master.py:55` → `SKEL_ROOT_SUFFIX_KEY` | about 45 lines, mostly `_route_paths` / `_gen_anim_paths` |
| animlib ↔ querylib | `import_camera_take.py:16`, `_bake_active_camera_to_clip.py:36`, `_gen_anim.py:713`, `_route_kinematic.py:518`, `_blocking_proposal.py:1353-1354` | 60 lines; `_route_solve_preview.py` alone has 13 |
| utils ↔ primlib / stagelib | `scene_snapshot.py:32` → `primlib.get_prim_transform.encode_local_trs`; `scene_data.py:1026,1149` → `stagelib._route_paths.sanitise_leaf`, `_scene_data_upgrade.take_id` | everything imports utils |

- Every pair of libs is cyclic except animlib/assetlib and querylib→assetlib, which is one-way.
- Precedent for the fix used below: `utils/_route_core.py:1-6` already pulled neutral helpers out of `animlib/_gen_anim.py` verbatim.

**Peer edge cameralib ↔ routelib (orchestrator pushback 4)**, measured:

- routelib → cameralib:
  - `record_route_kinematic_take.py:218-219` (`author_camera_move_take._author`, `register_camera_take`)
  - `build_follow_camera.py:76-77` (`_camera_move_samples`, `build_camera_move._check_existing_camera`)
- cameralib → routelib, **one site only**: `author_camera_move_take.py:76-83`. It reads a Route file's `primPath` to refuse a choreoGRAPH camera, via `rp.scan_route_files` and `rt.read_prim_path`.

### 1.6 Existing byte-identity evidence (orchestrator pushback 6)

- `tests/test_route_format1_golden.py:84-104` is a **reader** test. It loads a schema-1 Route file and asserts the view. It proves nothing about what moved writers author.
- Other goldens are domain-specific (`test_face_offset_goldens.py`, characterisation tests such as `test_shot_layer_path_shape_characterisation.py`).
- No existing test snapshots authored layer text across a code move.
- The C++ GenAnim gate (sh001 root CSV md5 `5bc2920f`, CLAUDE.md "Test conventions") is editor-only and lead-run.

### 1.7 Persisted command names (orchestrator pushback 5)

- **Blocking proposals and their history: in memory only.** `_blocking_proposal.py:36-38` (and no `json.dump` or `write_text` in the file). Accept/undo stores layer *text* snapshots in a C++ `FCommandChange`, not names (`:28-30`).
- **Agent host:**
  - `server/session_store.py:12-14` is in memory: a 20-message window, text only.
  - `core/plans.py:342-362` `PlanStore` is in memory by default, or Mongo when `MIHIRA_MONGO_URL` is set. It holds plans in the bare / `propose_<op>` vocabulary, which is unchanged by this ADR. The stored shape was not verified.
  - I found no LangGraph checkpointer.
- **Authored USD:** none of the 49 theatre_py files that carry `lib.cmd` literals writes them into a layer.
- **Design mocks:** `.crew/design/53-mock-usd/*.usda` mention names. These are design mocks, not shipped data.
- **Conclusion:** a replayed old conversation can only replay **bare** names, so it is unaffected. No persisted data needs migrating.

### 1.8 Incidental finding (not in scope, flagged)

C++ dispatches two bare names that have **no `def` anywhere under `theatre_py/python`**. Both raise "unknown command" at runtime, which is evidence for a contract check (ADR 122):

- `delete_asset`: `TheatreStatics.cpp:395`, `TheatreEditor.cpp:3115`.
- `split_shot_files`: `TheatreTimeline.cpp:1568`. That file is modified in the working tree, so this may be work in progress.

---

## 2. Decision

### 2.1 Packages and ranks: a strict total order, no peers

The rule: a module may import core, its own package, or any **lower-ranked** package. Nothing else.

| Rank | Package | Owns |
|---|---|---|
| 0 | **core**: `utils/*`, `config.py` | Conversions, layer registry/save, scene format, path shapes, neutral pxr-free or pxr-lazy helpers. Imports no package. |
| 1 | **assetlib** | HTTP catalog, dprims, previz publish layout (`_wrapper_layers` moves here), kit authoring, style packs. Public names unchanged. |
| 2 | **primlib** | Per-prim atomics, payload/skel/xform authoring helpers, `_manifest_utils` (moves down from stagelib). |
| 3 | **stagelib** | Layer/stage atomics; set-design/blockout writers (`apply_blockout_sweep`, `build_blockout_plan`, assembly drafts, previz pins); master skel bind. |
| 4 | **querylib** | Generic scene reads (bounds, raycast, LOS, snapshot, camera placement), set-design/asset reads. |
| 5 | **sequencelib** (new) | Shots, scene stage, clips, scene data/format upgrade, generic takes (`save_animation`, activate/deactivate), skel anim payloads, mocap takes. |
| 6 | **cameralib** (new) | Camera takes, Niepce camera moves, camera DCC import. |
| 7 | **routelib** (new) | choreoGRAPH: Route + GenAnim takes, marks/beats/events, moments/groups/places, direction, proposals, kinematic previews, follow camera. |

**Deviations from the brief.** These are argued here, not assumed; each is also listed as an open question.

- **assetlib is rank 1, not a top-level peer.**
  - `primlib.add_asset` (C++ bare-calls it at `TheatreStatics.cpp:279`) needs `get_asset_path`, `get_type_for_asset` and `ensure_dprim`.
  - Putting assetlib on top forces either moving `add_asset`, `add_assembly_part` and `place_assembly_draft` out of primlib (changing their `x-lib`), or extracting a writer (`ensure_dprim`) into core.
  - At rank 1 the only fixes are private:
    - `_wrapper_layers` → `assetlib/_wrapper_layers`;
    - its four stage/prim calls (`_wrapper_layers.py:493-495,538-540,571-572,635-636`) and `ensure_dprim.py:493` switch to core layer/attr helpers extracted verbatim.
  - **Zero public names move.** "assetlib unchanged" (brief) holds; the brief's rank does not.
- **querylib gets a rank (4).** The brief's chain omits it. It sits above stagelib because its blockout/asset reads import stage/prim/asset helpers. Lower packages that need query logic get it from core (see 2.3).
- **cameralib < routelib, not peers.** The measured edge is almost one-way (1.5). The import test needs no peer exception.
- **No setlib.** Blockout/previz handlers keep their current libs. Their shared helpers (`_load_kit`, `_get_authored_string`, `BLOCKOUT_STATE_DRAFT`, sweep-plan evaluation) move to `utils/blockout_*`, or to a `stagelib/_blockout_sweep_plan.py` that `querylib.plan_blockout_sweep` imports downward.

### 2.2 Mapping rules (deterministic, applied in order)

- **M1, domain table.** An animlib public module goes to:
  - sequencelib if it is take-generic (no Route/GenAnim/proposal/camera-move semantics);
  - cameralib if it creates, imports or registers a camera take;
  - routelib otherwise.
  - stagelib modules named in 2.3.3 go to sequencelib or routelib.
- **M2, follow the import.** A querylib or stagelib module that imports (transitively, inside its own package) a module that moves to package P moves to P. Example: `resolve_landmark` → `list_landmarks` → animlib `_direction` → routelib.
- **M3, neutral helpers sink instead of dragging.** If the import in M2 is only a neutral helper, the helper moves to core and the importer stays put. A neutral helper is a pure path or format function with no domain state, e.g. `gp.fwd` at `get_shot_layer_context.py:65,71`.
- **M4, a module importing both cameralib and routelib goes to routelib** (e.g. `build_follow_camera`).
- **M5, back-edge fixes never move a public module down.** A lower package that needs a higher one's logic gets the logic as a private module in its own package, or in core. The public module stays as a facade over it. This keeps `x-lib` stable.
  - Examples: `gen_unique_asset_name` body → core; `bind/unbind_skel_topology_from_master` bodies → `primlib/_skel_authoring`; `ensure_env_assembly` body → primlib private; `SKEL_ROOT_SUFFIX_KEY` → core.
- **M6, private modules follow their importers.** A private module goes to the lowest package that imports it. If importers span packages with no common lower home, the shared part goes to core.
- **M7, stems are never renamed in Phase 2.** Every move keeps its stem, so the bare index stays collision-free.
  - Today's 294 stems are pairwise distinct (checked by listing comparison). The import test (2.5) asserts this from now on.
  - **No move in this ADR produces a stem collision.**

### 2.3 Mapping

#### 2.3.1 animlib (136 public → sequencelib 12, cameralib 8, routelib 116)

| Target | Public modules |
|---|---|
| **sequencelib** (12) | `next_take_version`, `create_anim_take`, `activate_take`, `deactivate_take`, `get_active_take`, `list_takes_for_prim`, `save_animation`, `load_skel_anim_to_layer`, `unload_skel_anim_from_layer`, `convert_mocap_take`*, `write_mocap_take`*, `set_mocap_preview`* |
| **cameralib** (8) | `create_camera_anim_take`, `import_camera_take`, `import_camera_animation`, `register_camera_take`, `set_camera_take_active`, `remove_camera_take_sublayer`, `author_camera_move_take`, `build_camera_move` |
| **routelib**, Route atomics (38) | `create_route_take`; `add/set/remove_route_mark`, `reorder_route_marks`; `add/set/remove_route_beat`, `reorder_route_beats`; `add/set/remove_route_event`, `reorder_route_events`; `set_route_mark_sync`, `apply_route_row_sync`; `set_route_beat_pair`, `place_route_pair_attacker`; `add_route_sit`; `add/set/remove_route_upper_item`; `set/remove_route_hold`, `set_route_hold_weapon`, `capture_route_hold_grip`, `copy_route_hold_grip`, `discard_route_hold_nudge`; `set/remove_route_follow`; `set_route_bank`; `set_route_camera_aim`, `set_route_camera_follow`, `set_route_camera_clearance`, `capture_route_camera_follow_offset`; `apply_manual_route_edit`; `record_route_bake`, `new_route_artifact_path`; `build_follow_camera` (M4) |
| **routelib**, kinematic (4) | `activate_route_kinematic_take`, `clear_route_kinematic_preview`, `preview_route_kinematic_session`, `record_route_kinematic_take` |
| **routelib**, moments/groups (12) | `create_moment`, `set_moment`, `delete_moment`, `add/remove_moment_participant`, `add/remove_moment_exchange`, `reorder_moment_exchanges`, `repair_moment_links`, `create_group`, `set_group_members`, `delete_group` |
| **routelib**, proposals (5 + 46) | `open_blocking_proposal`, `accept_blocking_proposal`, `reject_blocking_proposal`, `drop_blocking_proposal_ops`, `restore_blocking_layers`; all 46 `propose_*` |
| **routelib**, GenAnim (11) | `create_gen_anim_take`, `delete_gen_anim_take`, `set_gen_anim_take_info`, `add/set/remove_gen_anim_mark`, `reorder_gen_anim_marks`, `restore_gen_anim_marks`, `new_gen_anim_cache_path`, `record_gen_anim_bake`, `prune_gen_anim_caches` |

\* Mocap placement is a human call (Q4).

Count check: 38 + 4 + 12 + 51 + 11 = **116** = 136 − 12 − 8.

**animlib private (39):**

| Target | Private modules |
|---|---|
| sequencelib | `_skel_payload`; `_bake_active_camera_to_clip` and `_camera_xform_classify` (forced by `stagelib.add_shot_clip.py:9` → sequencelib and by `import_camera_animation`, M6) |
| cameralib | `_camera_move_samples`, `_validate_camera_anim_source` |
| routelib | all `_route_*` (20), `_direction*` (6), `_blocking_proposal`, `_proposal_layers`, `_proposal_mirrors`, `_pair_catalogue`, `_face_offset`, `_gen_anim`, `_gen_anim_hash`, `_gen_anim_snapshot` |
| core | `rt.read_prim_path` plus `rp.scan_route_files`/`fwd`: copied verbatim into `utils/_route_core.py`, which removes the single cameralib → routelib edge (`author_camera_move_take.py:76-78`) |

#### 2.3.2 querylib (67 public → stay 45, routelib 19, sequencelib 3, ambiguous flagged)

| Target | Modules |
|---|---|
| **routelib** (19) by M2 | `get_route_take`, `get_route_trajectory`, `list_route_takes`, `preview_route_solve`, `preview_route_take_solve`, `preview_route_kinematic`, `get_shot_direction`, `list_direction_kinds`, `list_pair_catalogue`, `list_blocking_cast`, `get_blocking_proposal`, `get_blocking_proposal_history`, `preview_blocking_proposal`, `get_gen_anim_take`, `get_gen_anim_root_trajectory`, `get_gen_anim_marks_snapshot`, `list_gen_anim_takes`, `list_landmarks`, `resolve_landmark`; private `_route_solve_preview`, `_route_sync_preview` |
| **sequencelib** (3) by M1, not forced | `list_sublayered_takes_for_prim`, `get_scene_data`, `get_scene_format_version` (Q3) |
| **assetlib** (private) | `_previz_pin_scan` (imports only `_wrapper_layers`, which moves to assetlib) |
| **stay querylib** (45 incl. ambiguous) | generic: `list_prims`, `find_prims_by_name`, `get_current_usd_stage`, `get_composition_errors`, `get_scene_snapshot`, `refresh_scene_snapshot`, `scene_index`, `get_stage_bounds`, `get_bounds_centroid`, `get_prim_world_transform`, `get_prim_basis_vectors`, `get_distance_between`, `is_facing`, `get_look_at_angle`, `get_lookat_quat_sequence`, `do_raycast`, `check_camera_los`, `enforce_ground_clearance`, `get_walk_paths`, `list_tag_colors`, `find_skel_root_in_asset`, `list_cameras_in_file`, `list_cameras_on_stage`; set-design: `validate_blockout_plan`, `list_blockout_tags`, `plan_blockout_sweep`, `draft_style_pack`, `preview_style_pack`, `get_building_style`, `list_building_styles`, `get_style_questions`, `get_district`, `list_districts`, `get_recipe`, `list_recipes`; asset: `list_assembly_versions`, `list_previz_pins`, `report_asset_back_references`; camera design: `score_camera_candidates`, `find_camera_placements`, `get_coverage_pack`, `list_coverage_packs`; plus `get_shot_layer_context` (M3: `gp.fwd` → core), `list_mocap_targets`*, `get_anim_file_length`* |

\* Mocap, Q4.

Count: 19 + 3 + 45 = 67.

#### 2.3.3 stagelib (named moves only; everything else stays)

| Target | Modules |
|---|---|
| routelib | `create_place`, `move_place`, `delete_place`, `set_place_slots`, `ensure_direction_arc`, `ensure_route_arcs`, `ensure_gen_anim_arcs`; private `_route_paths`, `_gen_anim_paths`. Their neutral pieces go to core first: `sanitise_leaf` (needed by `utils/scene_data.py:1026`), `fwd`. |
| sequencelib | `create_shot`, `enter_shot`, `exit_shot`, `enter_shot_design`, `exit_shot_design`, `add_shot_clip`, `rebuild_scene_clips`, `update_master_clips`, `delete_shot_files`, `duplicate_shot_files`, `flatten_stage_for_clip`, `create_clip_layer`, `create_scene_stage`, `write_shot_data`, `save_shot_data`, `import_scene_data`, `diff_uasset_export`, `upgrade_scene_format`; private `_clip_layout`, `_clip_trim`, `_scene_sublayers`, `_shot_clip_overrides`, `_shot_root_guard`, `_scene_data_upgrade` (its `take_id` → core for `utils/scene_data.py:1149`) |
| core | `_shot_layer_paths` (into `utils/shot_layout_shape`), `gen_unique_asset_name` body |
| primlib (private) | `_manifest_utils` (imported by primlib, stagelib and animlib; it composes `primlib.build_prim_hierarchy_over`) |
| assetlib (private) | `_wrapper_layers` |

#### 2.3.4 primlib / utils back-edges (fixes, no moves of public names)

- `primlib/set_prim_lookat.py:10` and the basis math (`get_prim_basis_vectors`, `_rotate_quat_vec` used by `_gen_anim.py:713`, `_route_kinematic.py:518`) → core `utils/prim_basis.py`. `querylib.get_prim_basis_vectors` becomes a facade.
- `primlib/_skel_authoring.py:43` → `find_skel_root_in_asset` core.
- `utils/scene_snapshot.py:32` → `encode_local_trs` moves to core (`utils/xform_trs.py`).

#### 2.3.5 Ambiguous: need a human call (defaults in brackets)

- Mocap takes and reads [sequencelib / querylib].
- `get_scene_data` and `get_scene_format_version` [sequencelib].
- `list_sublayered_takes_for_prim` [sequencelib].
- Camera-design reads `score_camera_candidates`, `find_camera_placements`, coverage packs [stay querylib].
- `add_camera`, `set_camera_intrinsics*`, `set_camera_console_settings` [stay primlib; the brief's "cameralib = intrinsics" would move 4 bare-called C++ names for no layering gain].
- `build_follow_camera` [routelib by M4].
- `get_shot_layer_context` [stay querylib].

### 2.4 Alias mechanism

**A1, no shim modules.** Rejected because:

- A stub `animlib/add_route_mark.py` makes the stem exist in two libs. `_build_index` (`theatre_dispatch.py:244-251`) then marks it ambiguous, and every bare caller of a moved stem raises. That includes C++ bare calls such as `activate_take`, `save_animation`, `create_shot`, `add_shot_clip`.
- Stubs also duplicate tools in the generator.
- Stubs make tests that patch the old path silently vacuous.

**A2, old builds refused loudly instead of silently half-working.**

- The first theatre_py release that moves any handler sets `THEATRE_BUILD_MIN = N`.
- N is the first plugin build whose dispatcher, generator and guards read the package list and aliases from theatre_py, not from their own tuples.
- An older plugin then refuses this theatre_py at load (`theatre_dispatch.py:196-207`) with the existing "Install the theatre_py that ships with this build" message.
- This is a one-way door: after it, a theatre_py patch cannot reach builds < N.

**A3, one source of truth for packages.**

- theatre_py exports the ordered package list and the alias table; ADR 122 decides whether these live in `theatre_contract.json` or alongside it.
- `theatre_dispatch._LIBS`, `gen_theatre_api._LIBS`, `write_guard.LIBS` and `scene_camera.READ_LIBS` all derive from it.
- Read classification moves from lib name to scope (`THEATRE_MUTATION_SCOPE == "read"` via the contract). This needs the scope backfill of the 19 unscoped querylib reads and the `_UNSCOPED_READS` set **before** any read leaves querylib.
- Otherwise moved reads fail closed in both the scene-camera guard and the write guard (1.2).

**A4, resolution.**

- `_resolve` maps an alias to its canonical name before lookup. The dispatcher entry points canonicalize first, so refusal, scene-camera and write-guard checks all see the canonical name.
- **Nested command names** must use the same canonicalizer:
  - `apply_manual_route_edit` (`cmd`, `steps[].cmd`), checked at `:97`, `:124-129`, `:136`;
  - `propose_blocking_op`'s `cmd` (C++ `TheatreBlockingProposal.cpp:1504`);
  - `real_atomic` (`_blocking_proposal.py:280-285`).
- **Echo rule:** a result field that echoes a caller's command (`apply_manual_route_edit` returns `"cmd": cmd`, `:111`) returns the string **as sent**, never the canonical one. Proposal op views (`Op.public`, `:150-152`) return canonical. This needs a check that no C++ compares a view's op `cmd` to a literal; none was found (the three comparisons in 1.3 compare C++'s own `Cmd`).

**A5, what agents see.**

- The tool spec lists **canonical entries only**. Names stay bare and `x-lib` becomes the new package.
- Aliases are not tools. Listing them would duplicate bare MCP names.
- An MCP server reading a stale `theatre_tools.json` still sends `animlib.x` (`tools_generated.py:135`), and the alias resolves it.
- Skills switch their 16 `lib.cmd` mentions to bare names, or the new lib, in the R2 release (A7).

**A6, deprecation logging.**

- Once per process per alias, the dispatcher prints `[theatre_dispatch] DEPRECATED animlib.add_route_mark -> routelib.add_route_mark (alias removed when THEATRE_BUILD_MIN reaches <until>)` and increments an in-memory counter.
- A read-only handler (or a `.crew` script) can dump the counter after a lead test session to prove no live caller remains.

**A7, "one release", concretely.** This is in plugin builds, because that is the axis theatre_py already declares (`theatre_compat.py:7-11`):

- **R1, build N:** theatre_py moves packages and carries the aliases; MIN = N. The plugin C++ still sends old names, which proves the aliases under real use.
- **R2, build N+1:** the C++ literals, skills, `.crew` scripts and theatre-agents tests switch to canonical names, in a separate PR from any Python move. The aliases stay, because a theatre_py patch for build N still needs them.
- **R3:** theatre_py sets MIN = N+1 and deletes the aliases.
- So "one release" means **one plugin build after the last in-repo old-name caller is gone**.
- On disk there is only one published release (`release-mock/1.0.0`, 2026-06-12), so the wall-clock length is unknown (Q2).

**A8, CI removal checks.** Both are pytest checks in theatre_py and run under Python313 like all theatre_py tests:

- (a) Fail when `THEATRE_BUILD_MIN >= alias.until`, so stale aliases cannot linger.
- (b) From R2 on, a static scan of plugin `Source/`, `theatre_py/skills`, `mcp_server` and `.crew/scripts` fails on any alias string. The scan reads plugin files by path; it does not build anything.

**Data ADR 122 must carry for aliases:**

1. The ordered package list with ranks, plus allowed peer edges (none, per 2.1). One list, read by the dispatcher, generator, write guard, scene-camera guard and import test.
2. Per command:
   - canonical `lib.cmd`;
   - `scope` (required, no unscoped);
   - `agent_refused`;
   - `aliases`: a list of old qualified names, each with `since_build` and `until_build`, both integer Theatre.uplugin `Version` values.
3. A per-command list of **parameters that carry command names** (`apply_manual_route_edit.cmd`, `.steps[].cmd`, `propose_blocking_op.cmd`), so canonicalization of nested names is data-driven rather than per-handler code.
4. Uniqueness invariants for 122's validator:
   - stems are globally unique;
   - no alias equals any canonical name;
   - an alias's stem equals its target's stem (Phase 2 never renames stems).

### 2.5 Import-layer test (pushback 6)

- **Static AST, never a runtime import:**
  - `ast.parse` every `.py` under `theatre_py/python`;
  - collect every `Import`/`ImportFrom` node **at any depth** (lazy imports are most cross-lib edges);
  - resolve relative levels against the file's package.
  - It needs no `pxr`, no USD and no `unreal`, and runs in plain Python313.
- **Assertions:**
  1. rank(src) ≥ rank(dst), and a same-rank import only within the same package (no peers, 2.1);
  2. core imports no package;
  3. `importlib.import_module` with a non-literal argument only in the allowlisted two sites (`_blocking_proposal.py:284`, `apply_manual_route_edit.py:129`) until A4 replaces them with contract lookups;
  4. stems are unique across packages;
  5. every public module defines a function of its stem's name;
  6. every public module has `THEATRE_MUTATION_SCOPE` (enabled after 122's scope backfill);
  7. the package set equals the contract's.
- **Ratchet:**
  - PR0 lands the test with an explicit allowlist of today's violating import lines (section 1.5, re-measured by the test itself).
  - Every later PR may only delete allowlist entries.
  - Phase-2 exit = an empty allowlist.

### 2.6 Byte-identical proof (pushback 6)

USD backward compatibility (doc 105): moves must author byte-identical USD, with no format bump.

1. **Diff discipline.**
   - A move PR contains only `git mv`, import-path edits and name-table edits.
   - The reviewer checks that each moved file's content, with import lines stripped, is identical to its source.
   - Core extractions are verbatim cut and paste, the same way `utils/_route_core.py:3-6` was done.
2. **Authoring-parity goldens (new, captured once in PR0, before any move).**
   - A pytest builds a fixture sequence in `tmp_path` and runs a fixed writer set.
   - Each touched layer is exported with `Sdf.Layer.ExportToString()` and compared to the stored text.
   - Writer set: `save_animation`; `create_route_take` + `add/set_route_mark` + `add_route_beat` (Route file text, input hashes included); `record_ops` through `propose_ops` + `accept`; `add_shot_clip`/`update_master_clips`; `author_camera_move_take`; `build_blockout_plan`; `add_asset` (dprim).
   - Captured and compared under Python313 / USD 0.26 only: rez USD 25 changes Route hashes (memory: reference_theatre_py_test_python).
   - UE-bound writers (`register_camera_take`) are excluded and covered by step 4.
3. **Existing suite.** All 129 test files that reference package paths are rewritten in the same PR and must pass. String-target monkeypatches: 0 found, so attribute patches follow the move automatically.
4. **Lead-run editor gates after each Python PR** (agents never build or run the editor): the GenAnim gate md5 `5bc2920f`, and one choreoGRAPH Play/Record on the test shot from `.crew/scripts/test_target.py`.

### 2.7 Sequencing (pushback 7)

**Size assumption.** A `git mv` with only import edits counts as its changed import lines, not the file size, as long as git detects the rename (≥ 50% similarity). Where possible each PR stays under about 2k changed lines.

| PR | Repo | Content | Est. changed lines |
|---|---|---|---|
| P0 | theatre_py + plugin `Content/Python` | Single package list (A3); write_guard / scene_camera / generator derive from it; alias-aware `_resolve` and nested-name canonicalizer (empty alias table); import test in ratchet mode; parity goldens captured. Needs plugin build N (dispatcher change). | ~800 |
| P1 | theatre_py | Core extractions (2.3.3/2.3.4, `_route_core` additions); `_wrapper_layers` → assetlib; `_manifest_utils` → primlib; facades. No public moves. Generic-lib allowlist → 0. | ~1,200 |
| P2 | theatre_py | **sequencelib**: 12 animlib + 18 stagelib + 3 querylib public, 9 private. Moved lowest-first so later PRs import final locations. MIN = N. | ~1,000 |
| P3 | theatre_py | **cameralib**: 8 public, 2 private. | ~300 |
| P4a | theatre_py | **routelib, GenAnim slice**: 11 animlib + 4 querylib + `ensure_gen_anim_arcs` + `_gen_anim*`, `_gen_anim_paths`. | ~600 |
| P4b | theatre_py | **routelib, the rest**: about 105 animlib public + about 30 private + 15 querylib + 6 stagelib; WHITELIST / `_MANUAL_CMDS` / 44 mirrors rekeyed; aliases for every moved name. Largest PR; rename-dominated. | ~1,800 |
| P5 | plugin C++ (separate, build N+1) | 142 moved-name literals behind one constants header, so calls and comparisons share a symbol; skills, `.crew` scripts, theatre-agents test imports. **Never in the same PR as P0–P4.** | ~600 |
| P6 | theatre_py | Delete aliases, MIN = N+1, scan check (A8b) on. | ~200 |

Order rationale: generic layers are fixed first (P1), then packages from lowest to highest rank, because every higher package imports the lower ones. routelib goes last even though it is the headline, since it depends on everything.

---

## 3. Consequences

- **Good.**
  - The import graph becomes acyclic and test-enforced.
  - Bare names, MCP tool names, the propose_ops op vocabulary, mihira binder lists, legacy mvl_agents calls and persisted agent plans are all **untouched**.
  - The write-guard and scene-camera classifications stop depending on lib names (1.2), which closes a silent hole that any new lib would otherwise open.
- **Cost.**
  - About 900 test path references and 19 `.crew` scripts are rewritten.
  - 142 C++ literals change in P5.
  - One `THEATRE_BUILD_MIN` raise ends theatre_py-only patches for builds < N.
  - P4b is large even as renames.
- **Risk (silent).** Missing a nested command-name site. A4 makes this data-driven, and the P5 constants header removes the C++ comparison class (1.3). Missing a lib-list copy is covered by A3 plus import-test assertion 7.
- **Not achieved.** Set-design/blockout remains spread across assetlib, primlib, stagelib and querylib (no setlib). This ADR makes it acyclic, not cohesive.

## 4. Alternatives rejected

1. **Shim modules at old paths for the alias period.** Bare-name ambiguity breaks C++ bare calls, it duplicates tools, and it makes tests vacuous (A1).
2. **Aliases only in the new dispatcher, MIN unchanged.** An old plugin's dispatcher cannot see new packages, so a skewed install fails on every moved name at first use instead of at load.
3. **The brief's rank (assetlib as a top peer).** Forces public moves of `add_asset`, `add_assembly_part` and `place_assembly_draft`, or a writer in core (2.1).
4. **Peers with an allowed cameralib ↔ routelib edge.** Unnecessary: one cameralib → routelib site, removed by a verbatim core helper.
5. **Moving every domain read out of querylib in Phase 2.** Pure cohesion moves change `x-lib` and C++ literals with no layering gain. Offered as Q3 instead.
6. **One big rename PR.** Unreviewable for byte identity, and mixes lowest-first dependencies.
7. **Renaming stems while moving** (e.g. dropping `route_` prefixes). That would change bare MCP tool names, the one door this ADR keeps shut.

## 5. Open questions for the lead

1. **assetlib rank.** Accept rank 1 (below primlib; zero public moves), or the brief's top-peer rank (moves `add_asset` and the two assembly placers out of primlib)?
2. **Alias window in wall-clock terms.** A7 defines it as builds N → N+2. How often do Theatre builds ship? Only one release is on disk (`release-mock/1.0.0`, 2026-06-12).
3. **Cohesion moves of reads with no layering need:** `get_scene_data`, `get_scene_format_version`, `list_sublayered_takes_for_prim` → sequencelib; camera-design reads → cameralib. Do them in Phase 2 or leave them in querylib?
4. **Mocap** (`write_mocap_take`, `convert_mocap_take`, `set_mocap_preview`, `list_mocap_targets`, `get_anim_file_length`): sequencelib (take-generic), routelib (character animation), or its own package?
5. **Camera prim atomics** (`add_camera`, `set_camera_intrinsics`, `set_camera_intrinsics_on_layer`, `set_camera_console_settings`): the brief puts intrinsics in cameralib; this ADR keeps them in primlib. Which?
6. **setlib.** Should a later phase give blockout/previz its own package, or is "acyclic but spread" acceptable?
7. **Legacy hosts.** Is `mvl_agents` still shipped (release `agents` entrypoint `server.app:app`), and is `Tools/AgentHost` (48 allowlist entries) dead? Neither uses a moved name today, but P6's scan scope depends on the answer.
8. **Dangling C++ names** `delete_asset` and `split_shot_files` (1.8): bugs, or work in progress?
9. **Raising `THEATRE_BUILD_MIN` at P2** ends theatre_py-only patches for older builds. Acceptable, given that format-3 already plans a MIN raise (`theatre_compat.py:19-23`)? Should both raises be coordinated into one build?
