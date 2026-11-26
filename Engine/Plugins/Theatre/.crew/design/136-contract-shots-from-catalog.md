# Doc 136: Contract for "create the scene's shots from the catalog" (launcher / warehouse / theatre_py / Theatre C++)

Status: CONTRACT, 2026-11-26, main agent. Every slice builds to THIS text. Sibling of doc 134 (launcher <-> Theatre <->
warehouse) and doc 135 (Generate It). The environment one-shot is a LATER contract (section 7).

## 0. Lead rulings (2026-11-26, verbatim where quoted)
1. "when we switch to shot design and we don't have any shots, i want to query warehouse for the shot info of the scene
   and create all relevant shots for them."
2. "i think the which shots for which scene data you can fetch from dsql"; "dsql has an order column".
3. Names: "go with the sh010 shot order; however, just store the uuids as that's what is shared between dsql and mongo".
4. Shot length: the main agent's proposal "Metatron's duration at 24 fps, 3 s when it has none" - lead: "agree".
5. Scenes: "from the launcher, we will only get a list of all valid scenes/sequences stored for hem, and we can only ever
   launch theatre with those valid scenes/sequences. so for those, we follow dsql by default". (`sc050` was a test.)

## 1. Live DSQL shape (beta, dumped 2026-11-26 by the lead's run of `rnd/warehouse/dump_shot_tables.py`)
- `sequences`: `id` uuid, `project_id`, `scene_number` int, `location` (the heading), `created_at`, `scene_script`,
  `created_by`. NO code. `scene_number` is NOT the heading's number (sample: 118 vs "... NIGHT 116"): never match on it.
- `shots`: `id` uuid (Metatron's shot uuid, shared with Mongo), `sequence_id`, `project_id`, `sort_order` int,
  `estimated_duration_s` real (mostly NULL on hem), `shot_type`, `shot_size`, `camera_angle`, `action`, `dialogue`,
  `description`, `status` (`pending` seen), `created_at`, `updated_at`, ... (full list in `beta_shot_tables.json`).
- `asset_shot_links`: `asset_id`, `shot_id`, `status`, ... (not used by this contract; the environment one-shot will).
The warehouse's own `dsql/mapping.py` / `sql.py` describe a DIFFERENT shape (code / cut_order); they are not the source.
Grants: `warehouse_reader` needs SELECT on `sequences`, `shots` (+ `asset_shot_links` for later), per cluster.

## 2. The launcher
Injects `MVL_SEQUENCE_ID` = the launched sequence's id (the DSQL `sequences.id`, the API's `sceneId`), beside
`MVL_SCOPE` (unchanged). Doc 134's variable table gains this row. Empty when the launch has no sequence.

## 3. Warehouse tool `get_sequence_shots {project_id, sequence_id}` (HTTP + MCP, catalog group, read-only)
-> `{env, sequence: {id, scene_number, location}, shots: [{id, sort_order, estimated_duration_s, shot_type, shot_size,
camera_angle, action, dialogue, status}]}`, shots ordered by `sort_order` (NULLs last), then `created_at`, then `id`;
shots whose status is `archived`, `removed` or `deleted` (any case) are left out. 404 for a sequence that is not this
project's. The three tables are OPTIONAL for start-up: a cluster where the reader lacks them still starts; this tool then
answers 503 `unreachable` with a message naming the missing grant (so dev / prod need not be granted first).

## 4. theatre_py: `stagelib.plan_shots_from_catalog()` (read-only, agent-refused, scope `read`)
Reads `MVL_WAREHOUSE_URL`, `MVL_PROJECT_ID`, `MVL_SEQUENCE_ID` (missing -> an error naming it), calls the tool (same
client / auth / retry rules as `assetlib/_warehouse.py`), returns JSON `{"sequence": {...}, "shots": [{"name": "sh010",
"uuid", "seconds", "frames", "seconds_source": "estimate"|"default", "intent": {shot_type, shot_size, camera_angle,
action, dialogue}}]}`. Names `sh010, sh020, ...` in order (`sh` + 3 digits, step 10). Frames = round(seconds x 24) at
the stage's own fps when it can read it, else 24; `estimated_duration_s` NULL or <= 0 -> 3.0 s ("default").
Theatre creates nothing from Python here: it is a plan.

## 5. Theatre C++ (Shot Design)
- Entering Shot Design on a scene with ZERO shots, and `MVL_SEQUENCE_ID` set: ask once per scene per session, "The
  script has N shots for this scene (about S s). Create them?" (Yes / Not now). Never silent; never when any shot exists.
- Yes: create the planned shots through the SAME path the timeline's own "add shot" uses (scene format 3:
  `ApplySceneDraftToSceneData`), back to back in plan order, each with its frames, all as ONE undo step.
- Each created shot stores its catalog uuid as an additive, optional attribute (absent = unchanged; older builds
  ignore it; no scene-format bump - the same additive rule the route attributes use, CLAUDE.md). Name it in the report.
- Failure (warehouse down, no shots, missing variable): a plain message; nothing created.

### 5.1 As built (2026-11-26, unbuilt at the time of writing; main agent's decisions in the same day's hand-off)
- **Attribute:** `theatre:shot:catalogId` (String, lower-case uuid) on the shot's record `/theatre/shots/<leaf>` in
  `{seq}_theatre.usda`, beside `theatre:shot:id`, which stays Theatre's own permanent identity (never the catalog's).
  theatre_py `utils/scene_data.py` `A_SHOT_CATALOG_ID`: read by `read_shot_spec` (key `catalog_shot_id` only when
  authored), kept by `normalise_shot_record`, authored by `_author_shot` only when set, written by
  `create_shot_record(..., catalog_shot_id=None)`, carried from the stored record by `merge_editor_shot_record` (the editor
  never sends it; `EDITOR_RECORD_KEYS` unchanged), kept on rename, DROPPED on duplicate (a copy is not the catalog shot).
  No `sceneDataVersion` / scene-format bump: absent = the record exactly as before; older builds' readers ignore it, but
  an OLDER theatre_py that rewrites the shot (any save of it) drops it.
- **Write path:** the timeline's own Add Shot. `UTheatreTimeline::DraftAddCatalogShot` (= `DraftAddShot` with seconds
  `(N - 1) / TargetFrameRate`, so the shot is N frames, both ends included: USD 1001..1000+N; refused off format 3 and
  below 2 frames) per planned shot in plan order, then ONE `ApplySceneDraft` -> `ApplySceneDraftToSceneData`; the uuid
  rides `FDraftShot` / `FShotStep::CatalogShotId` and only the shot's `CreateRecord` step sends `catalog_shot_id` (never
  for a manual Add Shot).
- **"One undo step" = one all-or-nothing apply.** Add Shot has no Ctrl+Z. A failure up to the playlist (its commit
  point) undoes every step and the draft is discarded: nothing created. A problem after the commit (e.g. the uasset copy
  for older builds) leaves the shots created and says what. Deleting a created shot later keeps its folder on disk, so
  its name (`sh010`, ...) stays taken (existing behaviour, unchanged).
- **Prompt:** `TheatreShotsFromCatalog::OfferOnShotDesignEnter`, called from the Set / Shot Design switch after
  `EnterSceneMode`; next tick, only with zero shots, no pending scene edit, no open shot, scene format 3 and
  `MVL_SEQUENCE_ID` set. Once per scene per session whatever the outcome (asked, no shots, failed). A non-blocking
  notification with Yes / Not now, as the "Upgrade it?" offer. The plan request is a background fetch (see Follow-up below).
- **Follow-up (2026-11-26, after the lead's live run: 32 shots; unbuilt at the time of writing):** (1) the plan request no longer
  blocks the game thread (it froze Shot Design entry for 3.45 s): theatre_py `plan_shots_from_catalog_begin(stage_path)` /
  `plan_shots_from_catalog_poll()` (one daemon thread, delivered once, agent-refused, scope `read`; the stage fps is read on the
  calling thread and passed in, so the worker never touches pxr), polled by C++ on the core ticker (0.25 s, 60 s watchdog); the
  prompt shows only if the editor is still in Shot Design on that scene with no shots at delivery. The console twin stays
  synchronous. (2) The 32 `list_prims` were not name checks but `DraftAddShot` -> `FindDefaultActiveCamera` (one whole-stage
  listing per shot); `CreateShots` now looks the default camera up once and passes it in (`KnownDefaultCamera`; manual Add Shot
  unchanged).
- **Console twin:** `Theatre.Shots.CreateFromCatalog` (no prompt; refused when the scene has any shot).
- **Tests:** `Theatre.Shots.FromCatalog.{ParsePlan, ParseRefusals, FrameLayout, PromptAndSceneKey, RecordStep, PollAnswer}`;
  theatre_py `tests/test_shot_records.py` (catalog id: save + rename keep it, duplicate drops it, bad id refused, manual
  create unchanged).

## 6. Not in this build
Cameras for the shots (Niepce later, from the stored intent); cast placement; re-sync of a scene that already has shots;
writing cut lengths back to DSQL / Mongo (no DSQL writes in v1).

## 7. Next contract: the environment one-shot (rulings already given, 2026-11-26)
Scene assets from `asset_shot_links` over the sequence's shots (catalog ids); published -> placed, missing -> previz
assembly built by the set-design agent, tagged with the asset code for the sweep; review = a proposal with Accept /
Reject drawn with REAL materials ("ghost material will make it harder to see or estimate things"); a missing location is
built from its Metatron description without asking for a brief ("yes").
