# 131-A: agents + warehouse + mvl-api-common fact sheet (2026-11-25, read-only)

Roots used below:
- WH  = C:\dev\python\theatre-agents\warehouse\src\warehouse
- MA  = C:\dev\python\theatre-agents\mihira_agents\src\mihira_agents
- DOC = C:\dev\python\theatre-agents\mihira_agents\docs
- MAC = C:\dev\python\mvl-api-common\src\common
- V2  = C:\dev\rnd\new-imaginarium\warehouse  (the "Imaginarium v2 warehouse" DDL)
- LEG = C:\dev\rnd\new-imaginarium\_legacy  (ImaginariumLambdaFunctions, ImaginariumCDK)
No secret files opened. Env var NAMES only.

## 0. Surprises (read first)

1. `Warehouse` (service.py) is ONLY the Metatron breakdown store (scripts, scene_breakdown, registry, beat_sheet, shot_list). It has NO project / asset-type / asset-category / sequence / shot / asset-location reads. Those reads live elsewhere: Mongo reads in `mongo/metatron_reads.py`, image reads in `imaginarium/*`, SQL shape in mvl-api-common. A "single data access layer" for Theatre's project/asset/shot reads does not exist in the package yet.
2. NO HTTP server and NO MCP server code anywhere in `warehouse`. The docstring says "each public coroutine is one Imaginarium MCP tool ... in M-0 called in-process" (WH/service.py:1-3). The agent host only has an MCP CLIENT (MA/core/mcp_tools.py:25-27, `streamablehttp_client`, with `bearer_token` param at :61) and a FastMCP FAKE for tests (MA/testing/fake_theatre.py:65,512).
3. Two Mongo configs with DIFFERENT silent default DB names: writer `WAREHOUSE_MONGO_DB` default `metatron` (WH/mongo/connect.py:23,38) vs reader `METATRON_MONGO_DB` default `metatron-dev` (WH/mongo/metatron_reads.py:30,250). CDK says beta DB = `metatron`, dev DB = `metatron-dev`, prod = `metatron` (LEG/ImaginariumCDK/config/environment.ts:37,44,52). So the unset-env writer defaults to BETA's DB and the unset-env reader to DEV's. Different env var families too (WAREHOUSE_MONGO_URI vs METATRON_MONGO_URI vs MIHIRA_MONGO_URL).
4. dev and beta SHARE ONE Cognito pool + app client (LEG/ImaginariumCDK/lib/metatron-infra-stack.ts:24-27, comment "beta shares dev's Cognito pool"; WH/imaginarium/rest_reads.py:45-47 says same). "Env bound by token ISSUER" cannot distinguish dev from beta; only prod has its own pool (environment.ts:46-53, region ap-south-1; pool created by CognitoStack, id not literal in this repo). Brief 131's issuer->env rule needs a second discriminator (audience/client id, a claim, or a separate beta pool).
5. DSQL env naming mismatch: V2/envs.json lists `dev`, `prod`, `sandbox` (all us-east-1), no `beta`; Imaginarium CDK has dev/beta/prod (environment.ts:1). UNVERIFIED which DSQL cluster beta uses.
6. `/images` route (the Theatre image index) sends NO Authorization header (WH/imaginarium/images_api.py:96-97 only `Accept`); doc states "No authentication yet" (DOC/SOURCES.md:200).
7. mvl-api-common queries target a DIFFERENT shape than V0001: `products` cols `owner_kind, owner_id` (MAC/queries/catalog.py:70) vs V0001 `asset_id, shot_id` (V2/migrations/V0001:272-285); `projects` cols lack `org_id`/`origin` (MAC/queries/projects.py:7). README: "code generated for review; not executed" and runtime role `dsql:DbConnectAdmin`, DB_USER default `admin` (mvl-api-common/README.md). Treat as UNVERIFIED against the live schema; do not reuse its SQL blindly.
8. Plan-store doc/code drift: PLAN_MODE.md:65 says `schema_version` is 1; code is `PLAN_SCHEMA_VERSION = 2` (MA/core/plans.py:36).
9. Agent host receives NO token from the editor: no Authorization/bearer handling in `server/app.py` (grep of routes, below). `/chat` carries no identity (`record_plan_answers(..., actor=None)`, app.py record_plan_answers call in /chat runner (~:660); PLAN_MODE.md:66 "actor null until /chat carries identity"). `RunContext` has user_id/org_id/project_id fields (MA/core/context.py:71-73) but the server does not fill them from a token.
10. Silent default `MIHIRA_ENV` = "prod" (MA/core/config.py:33) - but it only gates DevDirectGateway (needs "dev"); it does NOT select a data environment.

## 1. `Warehouse` public API (WH/service.py; `class Warehouse` :59)

Ctor `(store: BreakdownStore, sources: SourceStore, projections=())` :60. All methods async. project_id is an argument (host injects, :29-31).
Store = Mongo collections via MongoBreakdownStore (prod) / file / memory. Projections: legacy Mongo (writes `artifacts`, `projects.approval_status`) and DSQL promoter.

READS (store only unless noted):
- get_source(sha256)->bytes :72 (sources store)
- list_scripts(pid) :97; get_script(pid, script_id, version=None) :108; script_version(pid, script_id) :114; get_script_outline :120; get_scene :138
- get_scene_breakdown(pid, script_id, version=None, scene_id=None) :166; scene_breakdown_head :183
- list_versions(pid, kind, key) :187; approved(pid, kind, key) :190
- registry_head :229; get_registry(pid, script_id, version, approved, asset_id, full) :233
- beat_sheet_head :292; get_beat_sheet :296; list_beat_sheets :307
- shot_list_head :348; get_shot_list :352; list_shot_lists :363
- get_scene_context(pid, script_id, scene_id, approved_registry=False) :375 (joins via `metatron.enrich.scene_context`)
- pending(pid) :422 (derived from projection marks; also a repair read)

WRITES (Mongo store commit + projections):
- save_source(bytes)->{sha256,bytes} :67 (CAS-free, content addressed)
- save_script(pid, script, actor, actor_class, expected_head=None) :80 (idempotent if same doc, :89-91)
- save_scene_breakdown(pid, breakdown, expected_head, actor, actor_class, meta) :147
- save_registry :210; save_beat_sheet :270 (needs approved registry, :281); save_shot_list :319 (needs approved beat sheet, :332)
- mint_ids(pid, scope, prefix, n) :198 (counter, never reused)
- approve(pid, kind, key, version, actor, actor_class, principal=None) :402 (human-only by design, MT6; runs "approved" projections incl. DSQL, which needs principal)
- resync(pid, kind, key, actor, actor_class, principal, only) :444; resync_pending(pid, ...) :465 (repair writes to projections)
All saves: validate with `metatron` validators first (ValidationFailed, nothing written), then `store.put` CAS on `expected_head`, then `_project` (service.py:16-27 docstring, :476-492).

Imports `metatron` (sibling package, unpublished; pyproject comment) - the service cannot run without it.

## 2. Store / Projection pattern (reusable)

Model (WH/model.py): artifact version immutable, `version = head+1` from 1 (:3-7); kinds script|scene_breakdown|registry|beat_sheet|shot_list; state draft|approved|superseded; events list {at,from,to,actor,actor_class}; `check_name` regex `^[A-Za-z0-9][A-Za-z0-9_.\-]{0,127}$` (:23). `Principal(external_id)` = Cognito sub, must be UUID (:55-69).

Protocol `BreakdownStore` (WH/store.py:42-60): put(art, expected_head), get, head, versions, keys, set_state(ref, expected_states, to, actor, actor_class)->bool, next_id, record_projection(ref, name, ok, error), projection_marks.
Semantics (store.py:5-16): put = version head+1 only if head==expected_head else `Conflict` (nothing written); new version is draft; set_state is CAS on one version's state and approving supersedes the previous approved in the same step; next_id from per-scope high-water mark; projection mark monotonic (older version never overwrites newer).

Mongo layout (WH/mongo/store.py:57-61,10-17): `breakdown_versions` (immutable docs, `_id="<pid>/<kind>/<key>/v000001"`, doc_json/meta_json as TEXT, doc_sha256), `breakdown_heads` (control doc `_id="<pid>/<kind>/<key>"`: rev, states{ver:state}, events, projections{name:mark}), `breakdown_counters`, `breakdown_sources` (<=15 MiB, :64). Indexes: `breakdown_versions_head` (project_id,kind,key,version-1), `breakdown_heads_by_kind` (:83-87).
- put CAS = `_id` duplicate key -> Conflict (:157-184); head read then insert (TOCTOU closed by _id).
- set_state = optimistic update on control doc guarded by `rev`, up to 25 attempts (:63,190-225), raises WarehouseError after.
- record_projection = guarded `$lte version` upsert (:241-254).
No multi-doc transactions anywhere (works on standalone dev Mongo).

Commit -> project flow (service.py:16-27,476-498): (1) validate, (2) store write = commit point, (3) for each projection with `follows(kind)` == "head" (on save) or "approved" (on approve): `project(event)`; failure is caught, mark recorded `{ok:false,error<=500}`, result `{"status":"pending","error"}` returned, NEVER raised after commit; success mark `{ok:true}`. Unrecorded mark still reads as pending.
`Warehouse.pending()` derives behind-ness from marks vs `target_version(follows, metas)` (WH/projection.py:177-182) so a crash between commit and projection is found; `resync` re-runs (every projection must be idempotent, projection.py:143-146).
Projection protocol (projection.py:169-174): `name` (lower_snake <=64, store.py:69), `follows(kind)->"head"|"approved"|None`, `async project(ProjectionEvent{ref,reason,actor,actor_class,principal})`. Projections never feed back into the store (projection.py:127-129).

Idempotency keys: there is NO client-supplied idempotency key on writes. Idempotency is (a) `save_script` same-doc compare (service.py:89-91), (b) `expected_head` CAS, (c) content-address sha256 for sources, (d) `source_ref` + uuid5 on DSQL rows (below), (e) legacy projection `replace_one` on identity (legacy_projection.py:116).

Legacy Mongo projections (WH/mongo/legacy_projection.py): `LegacyArtifacts` ("mongo_legacy_artifacts", follows head, only `script` rendered, :101-117, other kinds raise "no legacy rendering yet" :109-110) and `LegacyApprovals` ("mongo_legacy_approvals", follows approved of registry/beat_sheet/shot_list, `$set` into `projects.approval_status`, fails with `LegacyRecordMissing` if no project record exists - warehouse never creates a project, :120-148). Shapes: WH/mongo/legacy.py (FAMILY :32, APPROVAL_GATES :37, slug = project_id minus `proj_` :48, scene key `sc_%03d` from ORDER :54).

DSQL promotion (WH/dsql/promote.py): follows approved of scene_breakdown->`sequences`, registry->`assets` (parent per asset, child per variant), shot_list->`shots`+`asset_shot_links` (:1-30). Idempotent on `source_ref` = `metatron:<kind>:<project uuid>/<stable id>` (mapping.py:47-52), new row id = uuid5(PROMOTION_NAMESPACE, source_ref) (mapping.py:28,54-55). Chunks <=1000 rows / 8 MiB, one tx each; OCC SQLSTATE 40001 retried with jittered backoff (promote.py:61-62,259-277); org check inside every writing tx (`_Tx.write` refuses without it, :119-146); never older-over-newer by provenance (:87-94); removal is `status='removed'` flag, never DELETE except links the promotion itself recorded (sql.py:233-245); never writes shots.cut_in/cut_out/fps (Theatre owns them, promote.py:28-29). Failure mid-way leaves earlier chunks committed -> mark pending -> resync (promote.py:21-24).

Errors (WH/errors.py:8-47): WarehouseError base; `Conflict(what, expected, actual)`; `NotFound`; `ValidationFailed(what, issues[])`. DSQL: PromotionError > NotAuthorized, CrossTenant, MissingPrerequisite; DsqlConfigError (WH/dsql/errors.py). Mongo: MongoConfigError (mongo/connect.py:27), SourceUnavailable (metatron_reads.py:51), ImagesUnavailable (rest_reads.py:72), ConfigError (config.py:29), LegacyRecordMissing. ValueError/TypeError for bad input (check_name etc.).

Reusability note: the pattern (version rows + control doc + CAS + marks) is generic over `kind`. Adding a new kind means: add to `metatron.vocab.ARTIFACT_KINDS` (external package, `check_kind` model.py:37), a validator branch, and a projection `follows`. Kinds are a closed vocabulary owned by the `metatron` package, not the warehouse.

## 3. config.py (WH/config.py, 61 lines)

`open_warehouse(environ=None, store_dir=None, mongo_db=None, dsql_connect=None)` :33.
- `WAREHOUSE_BACKEND` default `file` (silent default; "mongo" for prod) :23,37
- `METATRON_STORE_DIR` (required for file backend) :24,44
- `WAREHOUSE_LEGACY_VIEW` default `1` with mongo (`0` disables legacy projections) :25,54
- `WAREHOUSE_DSQL_ENABLED` must equal "1" else DSQL projection absent :56
Mongo (WH/mongo/connect.py:20-45): `WAREHOUSE_MONGO_URI` (required, mongodb:// or +srv://), `WAREHOUSE_MONGO_DB` default `metatron` (SILENT DEFAULT, == beta DB), `WAREHOUSE_MONGO_TIMEOUT_MS` default 3000. Client opts journal=True, tz_aware, appname `mihira-warehouse` :55.
DSQL (WH/dsql/connect.py:24-33,45-54): ENABLED, ENDPOINT, REGION, USER (required three), DATABASE default `postgres`, PORT 5432, SSLMODE verify-full, SSLROOTCERT `system`, TOKEN_TTL_S 900, ASSUME_ROLE_ARN optional.
Reader (separate!) `METATRON_MONGO_URI/_DB(default metatron-dev)/_TIMEOUT_MS(4000)/_TITLE_MAP/_PROJECT` (metatron_reads.py:27-36).
Images: `IMAGINARIUM_IMAGES_URL`, `IMAGINARIUM_API_BASE/_EMAIL/_PASSWORD/_COGNITO_CLIENT_ID/_COGNITO_REGION/_TIMEOUT_S` (rest_reads.py:38-49; images_api.py:33).
Env selection per environment: NONE in the package. A config is whatever process environment is passed; one process = one Mongo + one DSQL. No env-name concept, no per-request config, no multi-env map. `cli.py` re-reads the same env (cli.py:45,51,73).
Silent defaults to flag: WAREHOUSE_BACKEND=file; WAREHOUSE_MONGO_DB=metatron; METATRON_MONGO_DB=metatron-dev; IMAGINARIUM_COGNITO_REGION=ap-south-2 and client id (below); DSQL database=postgres.

## 4. DSQL connect / authz / sql

connect.py (WH/dsql/connect.py): auth = IAM token via boto3 `dsql` client; `generate_db_connect_auth_token` for a custom role, `generate_db_connect_admin_auth_token` iff user == "admin" (:110-115). AWS identity = AMBIENT boto3 chain (instance role / AWS_PROFILE), optionally STS-assumed `WAREHOUSE_DSQL_ASSUME_ROLE_ARN` with session name `mihira-warehouse-dsql-promoter` (:95-107). Token is generated per connection (new token + new connection per transaction, autocommit off; :118-134), TTL 900 s, never logged. psycopg with sslmode verify-full, connect_timeout 10. Token generation is local signing (no AWS call) :111. DSQL.md decision P9 prefers a custom role over admin; METATRON.md R10.0 says `metatron_promoter` role arrives as V0003 in the v2 repo (DOC/METATRON.md:168-169); V2/migrations only has V0001, V0002 (V0003 UNVERIFIED/absent here).
authz.py: `authorize_write(cur, principal, project_id, refs)` runs inside the write's own tx before first write (:186-221): (1) principal (Cognito sub = users.external_id) must be member of the org owning the project, via one query so "no such project" == "not your project" (sql.MEMBERSHIP, sql.py:251-255); (2) project origin must not be `legacy_import` (D2); (3) every uuid in payload: targets new-or-in-project, references exist and in project (asset_types global project_id NULL allowed), else CrossTenant/MissingPrerequisite. Refuses without principal (NotAuthorized :187-189). This is APPLICATION-level authz under ONE privileged DB identity (DSQL role is not per-user).
sql.py: all statements are module constants (`ALL` :346), values only as bound `%s` params, no string formatting of values; rows via `unnest(...)` parallel arrays; the "write surface exhaustively" comment :232-245. Only reads of projects/organizations/users/org_members/asset_types. Test fake recognises only these constants (tests/dsql_fake.py:1-9).
Reads of DSQL for Theatre: none in this package (promoter reads only what it needs).

## 5. Imaginarium REST/images (WH/imaginarium)

rest_reads.py (fallback reader, "kept for diagnostics", SOURCES.md:244): GET-only allowlist `READ_ROUTES` :61-67: `projects`, `projects/{uuid}`, `(characters|locations|props)/{uuid}`, `storyboard/{uuid}/scenes`, `storyboard/{uuid}/scenes/{uuid}`; only query `view=summary` :69 (_ALLOWED_QUERY). Bearer = Cognito IdToken. Login = Cognito `InitiateAuth` USER_PASSWORD_AUTH, then REFRESH_TOKEN_AUTH, plain HTTPS POST to `https://cognito-idp.{region}.amazonaws.com/` :132 (class CognitoLogin :116). Hardcoded: `DEFAULT_CLIENT_ID` rest_reads.py:45 (web app public client, no secret; value `5fdb1egc61fc3c2867ah4mmkm7`; same id appears in CDK metatron-infra-stack.ts:25-26), `DEFAULT_REGION = "ap-south-2"` :48. Creds from env NAMES `IMAGINARIUM_EMAIL`/`IMAGINARIUM_PASSWORD` :40-41 (a USER's password held by the host process - an interactive-user credential in env). API base `IMAGINARIUM_API_BASE` must be https (:182); SOURCES.md:255-258 notes beta base `https://qnumxqnkhe.execute-api.us-east-1.amazonaws.com/beta`. Deterministic ids: `ID_NAMESPACE` rest_reads.py:51; scene_row_id :80, shot_row_id :85 (uuid5 of "{pid}|scene|{n}" and "{pid}|shot|{shot_id}"); `assets.id` == Metatron variant uuid.
images_api.py (the used one): `GET {IMAGINARIUM_IMAGES_URL}?projectId=...` (beta: `.../beta/images`, SOURCES.md:198-199) with filters kind/asset/view/scene/shot/which/size/limit/cursor (:34); UNAUTHENTICATED (headers only Accept, :96-97); returns 15-min presigned URLs; `public()` strips URLs :43-53; downloads verified vs size/ETag, atomic, never overwritten (:19-22). TTL cache 120 s, max_items 500 (:81). Note: SOURCES.md:322 says IMAGINARIUM_PROJECT_ID can point at "a project in another Imaginarium environment" - i.e. env switching today = changing env vars.

## 6. Mongo reads (WH/mongo/metatron_reads.py, legacy.py, connect.py)

Collections read (find/find_one only; read-only user in prod): `projects` {_id, title, pipeline_status, archived, updated_at, approval_status} (:146-177) and `artifacts` {family, slug, scene_id, created_at, payload} (:181-207). Families: stage1_parse, stage2_registry, stage3_beatsheet, stage3_breakdown, stage3_scene (:221-235); newest by created_at (mirrors Imaginarium's reader, :10-12). 60 s in-process cache keyed per read (`ttl_s=60`, :124,130).
Theatre project -> Metatron project (`resolve_project`, :150-172): `METATRON_MONGO_PROJECT` (pin by projects._id) else newest `_completed` (all of stage_1_parsing/stage_2_entity_resolution/stage_3_beat_extraction state==completed, :40,92) unarchived project whose title STEM (extension stripped, lowercased, :84-89) equals the Theatre project name, optionally via `METATRON_TITLE_MAP` = "wts=Why.pdf; other=Other.pdf" (key lowercased, :75-81). Matching is by NAME STRING, ambiguity = newest wins, `others` counts ignored duplicates. Titles are file names, not unique (SOURCES.md:105). slug (= projects._id) == Imaginarium projectId (SOURCES.md:129).
`scene_from_stage(stage_path)` is at WH/mongo/metatron_reads.py:105-112 (and `scene_id` :97-102): regex `/sequences/(sc_?\d+)(/|$)` or `/(sc_?\d+)[^/]*\.usd[a-z]?$` -> `sc_NNN`. Theatre's sc01 == sc_001. It is path-regex derived, case-insensitive, stage_path-dependent (so a stage path is a trust-critical input).
legacy.py: pure rendering of breakdown artifacts into legacy Mongo shapes (see section 2).
connect.py: only the WRITER config (section 3).
Theatre never sees these: agent host's `mongo_script_lookups` connects with host env (MA/server/app.py:392-410; image_lookups :413), keyed on host-wide `THEATRE_PROJ_NAME` (MA/core/config.py:62), not per request.

## 7. mihira_agents/sources (MA/sources/*)

- `__init__.py`/`_siblings.py`: puts sibling `warehouse` + `metatron` `src` on sys.path if not importable (the launcher only puts mihira_agents/src; _siblings.py:38-56).
- `tools.py` (script tools, Jeeves, all kind="read"): get_project_overview, get_scene_context, get_asset, list_assets, get_shots, get_scene_text (:222-255). Reads Metatron Mongo via `warehouse.mongo.metatron_reads`. Project from `ScriptLookups.project()` = resolve_project(theatre_project name) (tools.py:66-76). Scene from arg or `scene_from_stage(ctx.stage_path)` (:98-104).
- `views.py` (500 lines): trims documents for the model (e.g. `_live` hides archived).
- `image_tools.py`: find_images, view_image (:277-296) over `ImageIndex` (images_api). MAX_VIEWS 4, MAX_LISTED 60 (:46-48). Downloads into `{THEATRE_PROJ_ROOT}/{THEATRE_PROJ_NAME}/refs/imaginarium/`. Project id = `IMAGINARIUM_PROJECT_ID` or the Metatron slug (:17-19,45).
Call sites: only MA/server/app.py: imports :73-77; `mongo_script_lookups` :392-410; `image_lookups` :413-432 (connect_index on host env); wired into turn runner :486-489. Metatron agent uses `open_warehouse()` in-process at MA/agents/metatron/batch.py:392-394 and `MetatronBackend(warehouse=...)` (tools.py:51-61; REQUIRED_OPS list :44-48 is the exact Warehouse surface the agent needs); other fallback `Warehouse(FileBreakdownStore(root), FileSourceStore(root))` app.py:389.
=> Today: agent host process holds Metatron Mongo URI, Imaginarium images URL, and (batch) full warehouse + DSQL env. These are what brief 131 removes.

## 8. Plan store (MA/core/plans.py, plan_store_mongo.py)

Protocol `PlanStore` (plans.py:342-360): insert(record), get(ref), transition(ref, expected_statuses, to, note, fields)->bool (CAS on status), open_plans(conversation_id, agent), latest_built(conversation_id, agent, stage_path).
`PlanStatus` (:56-67): invalid, validated, awaiting_confirmation, confirmed, declined, superseded, stale, executing, executed, failed, adopted. OPEN_STATUSES/RUNNABLE/BASE (:70-76).
Doc shape `PlanRecord.to_doc` (plans.py:315-325): `_id`=ref, schema_version(=2, :36), conversation_id, agent, actor, model, stage_path, format, plan_hash, plan, extras, summary, validation, needs_confirmation, status, decision, execution, parent_ref, edit, events[{at,status,note}], created_at, updated_at.
Mongo (MA/core/plan_store_mongo.py:14-62): collection `plans`, DB default `mihira` (config.py:72), `pymongo.AsyncMongoClient`, indexes (conversation_id,agent,created_at-1), plan_hash, (status,updated_at-1) :28-30; transition = `update_one({_id, status in expected}, {$set, $push events})`, returns modified_count :42-50; `connect()` pings and creates indexes, server REFUSES to start if unreachable (app.py:578-583; PLAN_MODE.md:62).
`MIHIRA_MONGO_URL` / `MIHIRA_MONGO_DB` (config.py:71-72). Unset -> `MemoryPlanStore` (plans.py:362-406), logged warning "IN MEMORY" (app.py:584).
PLAN_MODE.md:76-81 already ruled: sidecar must NOT get DB credentials; a `PlanStore` over an authenticated API replaces MongoPlanStore on the sidecar; PlanStore protocol is the seam. Known gap: process dying mid-build leaves `executing` (PLAN_MODE.md:82). Note `actor` is null until identity is carried (PLAN_MODE.md:66).
Domain-shaped tool names already implied by the protocol: propose/transition/open/latest_built; no generic CRUD needed.

## 9. Agent host server (MA/server/app.py, 778 lines)

FastAPI (+ uvicorn) (app.py:41,599; pyproject `server` extra: fastapi>=0.110, uvicorn>=0.29, pymongo>=4.13,<5, pillow). Routes: GET `/healthz` :601; POST `/set-stage` {stage_path} :605 (stores in process-global `app.state.stage_path`); POST `/chat/reset` :610; POST `/chat` :617 (NDJSON stream; per-conversation lock; trace files in logs dir). No auth middleware and no Authorization header read anywhere in app.py (grep for Authorization/bearer/token returned no route code). `app.state` holds history/locks/pending/stopped/stage_path (:589-596) - process-global state that TOPOLOGY.md "Request context" forbids for hosted (TOPOLOGY.md:90-96) - fine for sidecar, wrong for a multi-tenant service.
Agent host -> Theatre: via Theatre MCP at `THEATRE_MCP_URL` default `http://127.0.0.1:8090/mcp` (config.py:40), `McpConnection` per turn (app.py:470; timeout default 600 s, config.py:54). `get_current_usd_stage` via MCP resolves the stage (`current_stage`, app.py:541-543). `/exec` 7878 is NOT called by the host code (only referenced in comments, MA/agents/choreograph/binder.py:6, mcp_tools.py:70); the Theatre MCP server forwards to bridge /exec (CLAUDE.md of plugin; MEMORY: MCP 8090 -> bridge 7878).
Editor -> host: the C++ chat panel POSTs to ChatBackendUrl (plugin CLAUDE.md); no token is attached by the host code path read here. UNVERIFIED whether the C++ side sends any header (belongs to research B).
Hosted vs sidecar: TOPOLOGY.md T1 two profiles; T2 two MCP servers; Cognito bearer on every call to Imaginarium MCP (TOPOLOGY.md:104). `Settings.imaginarium_mcp_url` exists (config.py:44) but nothing in the host connects to it yet (UNVERIFIED by full grep of every agent; sources/ do not).

## 10. MCP / HTTP frameworks / Python

- MCP: `mcp>=1.27` is a hard dependency of mihira_agents (pyproject deps). Client: `McpConnection` over `streamablehttp_client` with optional bearer (MA/core/mcp_tools.py:25-27,59-61,104-111); `bind_tools` classifies read vs write tools and NEVER binds unclassified tools (mcp_tools.py:11-14). Server side: `mcp.server.fastmcp.FastMCP` used ONLY in tests (MA/testing/fake_theatre.py:65,512; theatre_wire.py:12,59). The real Theatre MCP server is in the Theatre repo/launcher (not in theatre-agents; UNVERIFIED location).
- HTTP: FastAPI+uvicorn (mihira_agents `server` extra); httpx in dev extra; warehouse core dependency only `pydantic>=2.7` (WH pyproject deps), extras `dsql` = psycopg[binary]>=3.2 + boto3>=1.35, `mongo` = pymongo>=4.6, dev = pytest+pytest-asyncio.
- `warehouse` uses stdlib urllib for HTTP (rest_reads/images_api), no requests/httpx.
- Python: `requires-python >=3.11` for both packages; the repo venv is 3.13.11 (C:\dev\python\theatre-agents\.venv\pyvenv.cfg). Theatre's embedded Python is a different matter (SOURCES.md:318-319: Theatre 3.3.3's Python lacks pymongo).
- Other: top-level `server/` and `mvl_agents/` (older generation; mvl_agents uses langchain-style streamable_http client, mvl_agents/core/mcp_client.py:43) are legacy; not analyzed.

## 11. Tests

- warehouse/tests: `test_contract.py` runs `BREAKDOWN_CHECKS` + `SOURCE_CHECKS` from `warehouse/contract.py` (8 store checks: CAS versions, copies, approval supersede, next_id never reuses, concurrent writers (8 racers one wins), key isolation, bad input, monotonic marks; contract.py:33-141) against memory + file stores (test_contract.py:12-33); `test_mongo_store.py` runs the same against `tests/mongo_fake.py` (in-memory pymongo stand-in, loud NotImplementedError for unmodelled ops, unique-index DuplicateKeyError; mongo_fake.py:1-15); `test_dsql_promote.py` against `tests/dsql_fake.py` (models V0001 constraints, recognises only sql.py constants, OCC fail injection; dsql_fake.py:1-18). Integration (skipped unless env): `test_dsql_integration.py` (`WAREHOUSE_TEST_PG_DSN`, needs V2 DDL), `test_mongo_integration.py` (`MIHIRA_TEST_MONGO_URL`), marker `integration` (pyproject). Also test_service.py, test_cli.py, test_imaginarium_*.py, test_static_extras.py (core imports no pymongo/boto3/psycopg: test_service.py:109 `test_warehouse_imports_nothing_forbidden`), test_registry_beats_service.py, test_shot_list_service.py, test_recording.py.
- mihira_agents/tests: unit/ + scenarios/ (offline FastMCP fake of Theatre, plan store tests with MemoryPlanStore). Plan store tests at unit/test_plan*.py.

## 12. Docs: decisions with citations

METATRON.md (DOC/METATRON.md):
- R10.0 rulings 2026-10-05 (:163-174): W1/W2 own `breakdown_*` collections next to legacy view; W6 Imaginarium creates the project record, not warehouse; P3 vehicles seed; P7 v2 readers filter status<>'removed'; P9 `metatron_promoter` role as V0003 in v2 repo; P10 promotion runs as the approving principal ("Generate all" = the user who started the job); T1 Theatre reads intent from Mongo (which also stores final approved intent); NO intent in DSQL ("i would honestly not like to put the intent in the dsql at all").
- R10.1: Imaginarium v2 warehouse IS the DSQL DB (:176-179). R10.2 Option A: drafts/versions/approvals in Mongo; only APPROVED entities promoted (:181-187). R10.3 flow: validate -> record in two DBs (:189-193). R10.4 working assumption (awaiting confirmation): Mongo keeps the EXISTING legacy shapes (:195-200); decision W1 is "1W" (:279).
- §0 branch findings (:1017-1096): Imaginarium reads Metatron Mongo directly with no API (:1019-1030); storyboard frames keyed on a `shot_id` string the branch re-mints; the DSQL reconcile deletes projected rows (and products/versions/S3 frames) no longer in Mongo (:1031-1042).
- CONFIRMED location of the reconcile: `C:\dev\rnd\new-imaginarium\_legacy\ImaginariumLambdaFunctions\src\shared\dsql_projection.py`, `_reconcile_scene_shots` defined at :285, `return keys` at :353 (file is 464 lines), so the doc's ":285-353" is exact. Behaviour: scene-scoped; deletes DSQL shots NOT in the just-written Mongo shot ids, but ONLY uuid5 ("projected") rows (`_is_projected` :277; DSQL-native uuid4 rows from `create_shot_beside` are spared, comment cites 463 such rows on beta); cascade DELETE of versions, "references", user_prompts, products, asset_shot_links, shots; returns S3 frame keys for post-commit deletion. NOTE: the NEW promoter (WH/dsql/promote.py) is deliberately different (flag-not-delete), but the LEGACY projection still lives Imaginarium-side (METATRON.md:1077) - UNVERIFIED whether both run on the same shots rows.
- MT24: ids minted once, never re-minted/reused (DOC/METATRON.md:1040-1042 area; implemented as `next_id`).
- Principal/actor: METATRON.md:409 (P10: every promotion needs a principal = Cognito sub supplied by the host); :635 "the actor from Cognito, never from an argument"; :966 project id source (Cognito org/project) not yet decided.
TOPOLOGY.md (DOC/TOPOLOGY.md): T2 two MCP servers (Theatre local 127.0.0.1; Imaginarium remote authenticated) :11; T5 harness clients go straight to MCP with no Jeeves :13; T6 validation, ID minting, domain enforcement behind MCP not in the host :14; "MCP servers are the product, Jeeves is one client" :17-19; tenant isolation/auth in Imaginarium MCP via ONE org access predicate :104; draft read tools `list_sequences, get_sequence, list_shots, get_shot, list_assets, get_asset, resolve_asset_for_theatre` (placeholder names, :107-110); write `set_shot_cut(shot_id, cut_in, cut_out)` with last-write-wins (:117-118); Rule: Theatre builds only on APPROVED warehouse data (:133-136); open O2: linking warehouse shots to stage cameras by UUID undefined (:142-143).
PLAN_MODE.md: store requirements above (section 8), esp :76-81 (sidecar gets no DB creds; PlanStore over authenticated API).
SOURCES.md: principles :29-49 (read-only by construction; §9 :325 safety); data map :104-126; joins :127-145 (Theatre scene via scene_from_stage; slug = projectId); `/images` route unauthenticated :200 and open items §14 (:419+, not read in detail); config table :306-318; "Writes to Metatron or Imaginarium are not possible through this code" :326.

## 13. mvl-api-common (C:\dev\python\mvl-api-common; package `common`)

Layout: src/common/{db (pg8000 IAM connection, `sql()` shim with named :params, OCC retry), http (proxy event, Cognito claims, router), aws/s3.py, queries/}. Runtime env `DB_ENDPOINT` (required), `AWS_REGION`, `DB_NAME` default postgres, `DB_USER` default `admin` (README). Ships as a Lambda layer. No tests folder seen; no `schema_init`, no migrations folder, no schema_version (grep of src: none). Migrations live in V2 (V0001, V0002 only; migration-tracking table name UNVERIFIED).
Queries (all unscoped by org; any authz is in the caller; `list_all` projects has no org filter):
- projects.py: COLS id,name,code,config,created_at,updated_at,description,type,status,archived,thumbnail,updated_by (:7-8); list_all :12; list_for_user(cognito_sub) joins users on `created_by` (NOT org membership) :17; get :27; create(upsert, ON CONFLICT id) :34; sequence_count, shot_count :53,59.
- catalog.py: asset_types cols id,name,created_at,default_thumbnail_path,project_id (:75); list_asset_types(project_id) = this project's OR global (project_id NULL) :101; asset_categories cols id,name,created_at,asset_type_id,default_thumbnail_path,project_id (:76-77); list_asset_categories(asset_type_id?) filters by TYPE, not project (:111-118) - NOT per-project filtering in this query (V0001 asset_categories has project_id, V2:109-112; legacy note in CLAUDE.md says categories are per-project: UNVERIFIED how callers scope); products (id,project_id,owner_kind,owner_id,product_type_id,status,created_by,created_at :70) list_products :81; versions cols id,product_id,version,status,notes,user_id,path,ext,meta,thumbnail_path,thumbnail_ext,thumbnail_metadata,tags,created_at (:72-74) list_versions(product_id) ORDER BY version :91; product_types id,name,family,scope :78.
- assets.py: COLS id,project_id,asset_category_id,asset_type_id,code,name,status,meta,created_at (:8-9); list_for_project(pid, asset_type_id?) :13; get :24; create(upsert) :31. No parent_id/source_ref/description in COLS.
- sequences.py: COLS id,project_id,code,name,status,meta,created_at,updated_at (:7); list_for_project, get, create. (No scene_number/location/source_ref; V0001 has them.)
- shots.py: COLS id,project_id,sequence_id,code,name,status,meta,description,cut_in,cut_out,cut_duration,head_in,head_out,head_duration,tail_in,tail_out,tail_duration,fps,cut_order,created_at,updated_at (:7-10); list_for_project(pid, sequence_id?) ORDER BY cut_order, created_at :14; get; create(code, status 'new'). "imaginarium leaves them null, theatre populates them" (docstring).
- users.py (31 lines, not read).
Specific answers:
- Asset storage LOCATION column: NOT on `assets`. It is on `versions`: `path`, `ext`, `thumbnail_path`, `thumbnail_ext` (MAC/queries/catalog.py:72-74) and, in V0001, also `nas_path` (V2/migrations/V0001:309-322; not in mvl-api-common's COLS) plus `representations.path/ext/size_bytes/source` (V0001:335-346). Path chain: assets -> products (asset_id) -> versions (product_id). `products.image_url` also exists (V0001:272-280). No bucket/S3-key column by that name; `path` semantics (NAS vs S3 key) UNVERIFIED. T: network drive root is `T:` per plugin CLAUDE.md (asset path = T:/... via get_asset_path).
- Asset VERSION: yes, `versions.version` integer + `versions.status` default 'approved' (V0001:309-312; MAC catalog.py:72). Versions hang off products, not assets directly.
- Scene/sequence `authority`: NO such column anywhere in mvl-api-common or V0001 (grep "authority" in V0001: none). The closest: `sequences.source_ref` (e.g. `metatron:sequence:<proj>/<scene_id>`), `projects.origin` in ('native','legacy_import') (V0001:54-75), and `sequences.meta.metatron` / `status`. Theatre-owned shot columns: cut_in, cut_out, fps, cut_order, head/tail (MAC shots.py). Which system is the authority for a sequence's content (Metatron vs Theatre USD) is therefore not representable in current schema.
- Shot ids: `shots.id` uuid (DB); `shots.code` text; Metatron shot_id string `sc_001_b2_s1` (DOC/SOURCES.md:149 images filter; METATRON.md:1033); DSQL id derivation: LEGACY projection uses uuid5 NS of "{project}|shot|{shot_id}" (rest_reads.py:81-85; dsql_projection.py:47-48 per METATRON.md:1033), NEW promoter uses uuid5(PROMOTION_NAMESPACE, "metatron:shot:<proj>/<shot uuid>") (mapping.py:47-55) - TWO different id schemes for the same Metatron shot. mint_ids counter ids like `sc_003_s1` (contract.py:82).
- schema_version/migrations: none in mvl-api-common; V2 has migrations V0001__core_schema.sql, V0002__roles_and_grants.sql, grants/roles.json (managed role `sync_writer` only), spec/schema.yaml, envs.json.

## 14. Environments / Cognito / regions in theatre-agents

- No dev/beta/prod selector exists in theatre-agents for DATA. Only `MIHIRA_ENV` ("prod" default; "dev" required by DevDirectGateway and run_niepce.py:69 / run_tandem.py:105) - MA/core/config.py:33, gateways/anthropic_gateway.py:265. Data env = whichever URLs/URIs the process env holds.
- Cognito literals in theatre-agents: only `DEFAULT_CLIENT_ID` (rest_reads.py:45) and `DEFAULT_REGION = "ap-south-2"` (:48); env overrides `IMAGINARIUM_COGNITO_CLIENT_ID`, `IMAGINARIUM_COGNITO_REGION` (:43-44). No user pool id, issuer URL or JWKS in theatre-agents (grep for VjrtysHOV/issuer/jwks: none).
- Literal pool/client ids (CDK, not secrets): dev AND beta: region ap-south-2, userPoolId `ap-south-2_VjrtysHOV`, clientId `5fdb1egc61fc3c2867ah4mmkm7` (LEG/ImaginariumCDK/lib/metatron-infra-stack.ts:24-27); machine client `3hghcf1ai9205qc9f7ilmgufij` and token URL `https://ap-south-2vjrtyshov.auth.ap-south-2.amazoncognito.com/oauth2/token` (:33-35). Prod pool: created by CognitoStack in ap-south-1 (environment.ts:46-53); id not literal. Issuer therefore = `https://cognito-idp.ap-south-2.amazonaws.com/ap-south-2_VjrtysHOV` for dev+beta (derived, not literal in files).
- Infra regions: dev/beta us-east-1, prod ap-south-1 (environment.ts:31,41,48); Cognito pool for dev/beta is in ap-south-2 and "CloudFormation can't create a pool client cross-region" (metatron-infra-stack.ts:29-31).
- Beta REST base `https://qnumxqnkhe.execute-api.us-east-1.amazonaws.com/beta` and beta generic/images API host `v5djr21csh...` (SOURCES.md:198-199,255; plugin CLAUDE.md for generic API); dev REST id unknown (SOURCES.md:257-258).

## 15. ImaginariumCDK

FOUND at C:\dev\rnd\new-imaginarium\_legacy\ImaginariumCDK (stacks: api, backend-pipeline, cognito, database, frontend, generic-api, github-oidc, lambda, metatron-infra, shared-db, storage). lib/metatron-infra-stack.ts:
- Mongo URI is NOT in CDK: read from SSM `/imaginarium/metatron/mongo-uri/${envName}` created out-of-band, injected to ECS as secret `MONGODB_URI` (:129-134,184-186); dev and beta share one Atlas cluster, DB name differs (`mongoDbName` from config/environment.ts; comment :93-95).
- Param read granted to the bulk-gen task role (`mongoUriParam.grantRead`, :383); Lambdas use `MONGO_URI_PARAM` + `boto3.client('ssm')` in breakdown_mongo.py (:346-361).
- Other SSM: `/imaginarium/claude-key`, `/imaginarium/metatron/bulkgen-client-secret` (:86,125,312). Atlas reached over public internet via IP+IGW (:103-104); Cognito JWT API with `METATRON_API_COGNITO` for dev/beta only (:23-27).
- Implication for 131: a central "intelligence" Mongo + one-service-three-DBs must source per-env URIs from SSM parameters named per env; the existing convention `/imaginarium/metatron/mongo-uri/<env>` is directly reusable.

## Open / UNVERIFIED list
- Live DSQL schema vs mvl-api-common queries vs V0001 (three shapes; section 0.7).
- Which DSQL cluster each of dev/beta/prod maps to (envs.json has dev/prod/sandbox).
- Whether the legacy Imaginarium DSQL projection (with the reconcile-delete) still runs on rows the new promoter writes.
- Whether the editor sends any auth header to ChatBackendUrl (research B).
- `versions.path` / `nas_path` semantics; `metatron_promoter` V0003 migration existence.
- migrate package's migration-tracking table (not located).
