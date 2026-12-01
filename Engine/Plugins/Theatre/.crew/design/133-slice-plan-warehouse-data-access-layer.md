# 133: Slice plan - the warehouse as the single data access layer

Status: PLAN, unratified. 2026-11-25. Architect.
Design: `132-architecture-warehouse-data-access-layer.md` (doc 132). Contract: `131-brief-warehouse-data-access-layer.md`.
Lead decisions are numbered as in doc 132 section 20 ("decision 5" = doc 132 s20 item 5).

Rules for every slice: agents never build (the lead builds and runs Theatre); no slice deploys or touches AWS without the
lead's go; any slice that changes what Theatre authors in USD carries its version/stamp bump, upgrade step and old-format
fixture test in the SAME slice (doc 105). Repo roots:
TP = `C:\dev\python\theatre_py` (handlers in `python\`), PL = `C:\dev\UnrealEngine\Engine\Plugins\Theatre`,
TA = `C:\dev\python\theatre-agents` (WH = `TA\warehouse\src\warehouse`, MA = `TA\mihira_agents\src\mihira_agents`),
SS = `C:\dev\python\showsync\src`, LA = `C:\dev\python\mvl_launcher\src\mvl_launcher`. NEW = file does not exist yet.

---

## Slice 0 - Remove `/records` from theatre_py entirely (no warehouse needed)

DONE + LEAD-VERIFIED 2026-11-25 (lead: "yup, everything checks out"; browser = kit only, dprim add OK; theatre_py suite 3674 pass, 1 unrelated CRLF failure in test_blockout_style). REVISED 2026-11-25. Lead: "no stopgap. i want records gone. from step 0" (stopgap = lead decision 1, DECLINED). Was:
delete only `fetch_from_api`. Now every read and write of the records API leaves theatre_py in this slice; the asset
browser stays empty (as it is today) until slice 1e reimplements its three entry points as the warehouse thin client.

- Discipline: python, qa.
- DELETE (TP `python\assetlib\`): `_records.py`, `_auth.py` (only `_records` and `fetch_from_api` import it; 1e writes
  its own launcher-token client against the warehouse), `fetch_from_api.py`, `fetch_project.py`, `fetch_types.py`,
  `fetch_asset_categories.py`.
- STUB (TP `python\assetlib\`): `fetch_assets.py`, `fetch_categories_for_type.py`, `fetch_assets_for_type.py` keep
  their names and signatures ONLY because C++ calls them (`TheatreStatics.cpp:862`, `:906`, `:931`); each body raises
  `RuntimeError("asset catalog unavailable: the records API was removed; the warehouse catalog lands in slice 1")`,
  `THEATRE_MUTATION_SCOPE = "read"`, `THEATRE_AGENT_REFUSED = "asset catalog moves to the warehouse (slice 1/2a)"`.
  No URL, table name or Cognito value survives in them. Checked: C++ degrades to an empty browser on failure, no crash
  (`TheatreAssetLibrarySubsystem::RebuildAssetLibrary` logs the JSON parse error and returns; the two type/category
  calls return empty arrays).
- KEEP: `get_asset_path.py`, `get_type_for_asset.py` (pure studio convention, no network; `add_asset`,
  `place_assembly_draft`, `_placement_batch` import `get_type_for_asset`), all with `THEATRE_MUTATION_SCOPE = "read"`.
- `ensure_dprim.py`: `THEATRE_MUTATION_SCOPE = "write-asset"`, `THEATRE_AGENT_REFUSED = "copies into the project's local
  tree; placement goes through add_asset"` (unchanged from the first plan).
- `utils\write_guard.py:72-74`: drop the deleted names from the read list. `utils\shot_layout_shape.py:130`: docstring
  no longer names `fetch_project`.
- PL `Content\Python\scripts\theatre_tools.json`: regenerate deliberately (`gen_theatre_api.generate()`).
- PL `CLAUDE.md` "Key Patterns - Asset library" paragraph: replace the records API description with "catalog reads move
  to the warehouse (doc 132); none in theatre_py".
- TP `tests\test_assetlib_agent_surface.py` NEW.
- Depends on: nothing. Blocking lead decisions: none.
- Acceptance: (1) `grep -rniE "execute-api|/records|v5djr21csh|asset_types|asset_categories|assets_core|cognito-idp|
  MVL_IMAGINARIUM_RECORDS_API" python\assetlib` finds nothing; (2) each stub raises the message above and makes no
  network call (test patches `socket.socket` to fail); (3) `theatre_dispatch_agent` refuses `ensure_dprim` and the three
  stubs, writing nothing; (4) regenerated `theatre_tools.json` lists none of the deleted / refused tools and every
  assetlib entry carries `x-mutation-scope`; (5) `test_add_asset_blockout.py`, `test_ensure_dprim.py` and the full suite
  pass (`C:\Python\Python313\python -m pytest`); (6) the Theatre MCP server started fresh lists none of them;
  (7) lead: editor starts, asset browser opens empty with one clear log line, kit shelf + add_asset of a dprim work.
- Authored USD: no.

---

## Slice 1 - Restore the asset browser through the warehouse

Five sub-slices; 1a, 1b can run in parallel; 1c needs both; 1d needs 1b+1c; 1e can be written against a local server
from 1b and switched on after 1d.

### 1a - Pin the live beta catalog schema; read role; schema_version

- DONE 2026-11-25 (lead ran `C:\dev\python\rnd\warehouse\check_reader.py`, 9/9 on beta AND dev): IAM role
  `warehouse-dsql-reader` (DbConnect only) -> DB role `warehouse_reader`; SELECT on projects / asset_types /
  asset_categories / assets / warehouse_schema_version; `users` and writes denied; version = 1 on both. Column lists:
  `C:\dev\python\rnd\warehouse\{beta,dev}_catalog_columns.json`. Rows: beta 60 projects / 6 types / 281 categories /
  974 assets; dev 59 / 7 / 426 / 1864.
- FINDING: both clusters say version 1 but differ: beta has `created_by` on asset_types + asset_categories; dev has
  `assets.user_prompt` + `locked_{concept,topdown,turnaround}_version` (the drift memory
  `imaginarium-generic-api-shadow-infra` names). Reads use only columns common to both. The service must ALSO check at
  startup that every column it reads exists (not just the version number), refusing to start otherwise.
  RULED 2026-11-25 (lead): "none of the changes are life threatening. so proceed while ignoring the extra columns".
- FINDING: `asset_types` has a `project_id` column on both clusters - "types are global" (old CLAUDE.md) needs checking
  against the rows before the catalog read decides how to scope types.
  RULED 2026-11-25 (lead): "project_id is necessary as different projects may have different types" = asset TYPES are
  per-project, scoped by project_id exactly like categories.
- Oracle: the old `fetch_assets` / `fetch_categories_for_type` / `fetch_assets_for_type` bodies saved verbatim in
  `C:\dev\python\rnd\warehouse\oracle\` (deleted from theatre_py in slice 0); `fetch_types`, `fetch_project`,
  `fetch_asset_categories` are only in theatre_py git history.
- Discipline: data (the lead runs anything that touches DSQL - lead owns DSQL).
- Files: TA `warehouse\migrations_requests\0001_catalog_reader.md` NEW (the request to the lead: role, grants, table);
  TA `warehouse\tools\introspect_catalog.sql` NEW (read-only `information_schema` query for projects, asset_types,
  asset_categories, assets, products, versions, sequences, shots); TA `warehouse\docs\LIVE_SCHEMA_beta.md` NEW (the
  result, committed). Also: read the records API Lambda's `assets_core` alias definition (column list and any row
  filter) from its source - the lead or backend engineer fetches it; no agent AWS call.
- Depends on: nothing. Blocking: decision 5 (which cluster is beta; create `warehouse_reader` + `warehouse_schema_version`
  at version 1 in dev and beta).
- Acceptance: the committed schema file lists every column the catalog tools read, per cluster; `SELECT version FROM
  warehouse_schema_version` returns 1 on dev and beta under the `warehouse_reader` role; an `INSERT` under that role fails.
- Authored USD: no.

### 1b - Service core: one handler layer, HTTP + MCP, the environment middleware

- Found 2026-11-25 (`C:\dev\python\rnd\warehouse\check_reader.py`): `dsql/connect.py`'s default `sslrootcert="system"`
  fails `certificate verify failed` on Windows (psycopg-binary's libpq cannot read the OS store). Default to
  `certifi.where()` when "system" is not usable (keep verify-full; never drop to `require`), so local runs on dev
  machines work; the Linux container may keep "system".
- PROGRESS 1b 2026-11-25 (backend engineer; written and tested locally, NOT deployed, no AWS call made): WH
  `server\{__init__,__main__,app,config,auth,middleware,registry,backends,errors}.py`, `server\tools\catalog.py`
  (the 1c tool wrappers, so 1c's "not built: list_* wrappers" is done); `dsql\connect.py` (`resolve_sslrootcert`:
  "system" on Windows = certifi bundle, still verify-full; `connector(application_name=)`); TA `warehouse\config\
  warehouse-config.{nonprod,prod}.example.json` (lead 2026-11-25: TWO hosts, same image); `pyproject.toml` `server`
  extra, certifi in `dsql`; tests `tests\server\` (server_fakes, test_env_isolation, test_server_config_validation,
  test_catalog_tools, test_server_startup) + one test in `test_dsql_connect.py`. Suite: 234 passed, 4 skipped (was
  138/4). Run: `python -m warehouse.server --config <host config> [--offline]`.
  Deviations (each pinned by a test): config rule `R2-host` - a config holding prod holds nothing else; so doc 132
  3.3 items 1-2 now answer 401 (the other pool is an unknown issuer on this host) or 404 (the other host's env has no
  address), and 403 `env_not_allowed` stays for an in-host issuer row that does not list the env. MCP is the SDK's
  low-level `Server` + `StreamableHTTPSessionManager(stateless, json_response)`, not FastMCP (schemas from the
  registry's pydantic models; one validation path). Start-up checks run before uvicorn, not in the lifespan. Catalog
  tools take `project` (code, per the slice brief) XOR `project_id` (doc 132 section 5 convention) - lead to pick the
  canonical one before 1e. `resolve_project` returns {id, code, name, status, archived} (live has no `org_id`).
  Membership neither enforced nor audited (no `org_id`): every call logs sub + env + tool; items 10, 11 N/A until
  the intelligence store and a membership source exist. Browser JSON is under `listing`. Unknown filter ids = 404.
  Added `GET /v1/{env}/healthz-auth` (item 13 probe).
- PROGRESS 1b-2 2026-11-25 (backend engineer; local only, NOT deployed, no AWS call made): doc 134 section 4.
  Settles 1b's open "project XOR project_id" (lead: "fine, let's go with the id."): `get_asset_catalog`,
  `get_asset_browser_listing`, `list_asset_types`, `list_asset_categories`, `list_assets` take `project_id` (uuid)
  ONLY; a `project` code is now a 400 `invalid_request` before any DB call. `resolve_project {code}` unchanged (the
  one place a code becomes an id; 409 `ambiguous_code` stays there). NEW tool `get_project_codes {project_ids}` ->
  `{env, projects: [{id, code, name}]}`: 1..500 uuids (counted as submitted, before duplicates collapse),
  canonicalised, first-seen order kept; unknown ids omitted; a row not asked for is dropped. One bound statement
  `catalog_sql.PROJECT_CODES_BY_IDS` (`WHERE id = ANY(%s::uuid[])`, the `sql.ROWS_BY_ID` pattern), pure
  `catalog.canonical_project_ids` / `project_codes` + reader `read_project_codes` (one connection, rollback, close,
  never commit); `read_asset_catalog` keeps `project_code` (equivalence report). Same registry entry -> HTTP + MCP.
  Files: WH `dsql\catalog_sql.py`, `dsql\catalog.py`, `server\backends.py`, `server\tools\catalog.py`; tests
  `tests\server\{server_fakes,test_catalog_tools,test_env_isolation,test_server_startup}.py`, `tests\test_catalog.py`.
  Suite: 263 passed, 4 skipped (was 234/4). Not live-verified: the new statement has not run against a cluster, and
  its pglast parse test is skipped here (pglast not installed).
- Discipline: backend, qa.
- Files (all NEW under WH): `server\__init__.py`, `server\app.py` (FastAPI app, lifespan builds the registry, mounts one
  FastMCP per environment with `stateless_http=True, json_response=True`), `server\config.py` (load + validate
  `warehouse-config.json`, section 3.1 rules), `server\auth.py` (PyJWT + JWKS cache, generalised from
  `SS\showsync_service\auth.py`), `server\middleware.py` (`EnvAuthMiddleware`, `RequestContext` contextvar),
  `server\registry.py` (tool registry, route and MCP generation), `server\backends.py` (`build_registry`, frozen
  `Backends`, intelligence client with baked-in env label), `server\errors.py` (envelope); TA `warehouse\pyproject.toml`
  (new `server` extra: fastapi, uvicorn, mcp, PyJWT[crypto]); tests `TA\warehouse\tests\server\test_env_isolation.py`,
  `test_config_validation.py`, `test_auth.py` NEW.
- Depends on: nothing. Blocking: none to write and test locally (fake JWKS, tripwire backends).
- Acceptance: the full doc 132 section 3.3 list (items 1-12) passes in `pytest`; the server starts locally with a
  dev-only config and serves `healthz` and an authenticated no-op tool; it refuses to start for each malformed table in
  item 8 with a message naming the rule.
- Authored USD: no.

### 1c - Catalog read tools + the equivalence proof

- PROGRESS 2026-11-25 (main agent; lead: "yes" to start, "proceed while ignoring the extra columns", types
  per-project): the domain core is built, framework-free so 1b's handlers wrap it unchanged:
  WH `dsql\catalog_sql.py` (read-only SELECTs on columns common to beta + dev, `COLUMNS_READ`, `missing_columns`),
  WH `dsql\catalog.py` (`resolve_project`, `build_asset_catalog`, `browser_listing`, `read_asset_catalog` one
  transaction / never commits, `check_schema` = version + every column; lives in `dsql` because the core may not import
  the extra, `test_static_extras`). Oracle: TA `warehouse\tools\legacy_assetlib\` = the six old modules VERBATIM from
  theatre_py a759a38 + fakes for `_records` / `get_asset_path` / `config`. Live report:
  TA `warehouse\tools\catalog_equivalence_report.py {beta|dev}`. Tests: `test_catalog.py`, `test_catalog_equivalence.py`,
  `test_catalog_report.py` (26 + full warehouse suite 138 pass, pglast parse test skipped: not installed).
  Deliberate differences, each pinned by a test: duplicate type names keep both ids; another project's type with a
  global name no longer hijacks it; a repeated category name is listed once. RISK the live report decides: a project
  category whose type belongs to ANOTHER project resolved in the old code and does not now.
  Not built: membership audit (decision 6) - live `projects` has no `org_id`, so V0001's org check cannot run on
  beta; and the `list_*` tool wrappers (1b).
- LIVE EQUIVALENCE PASSED 2026-11-25 (lead ran the report on beta; `C:\dev\python\rnd\warehouse\catalog_equivalence_beta.json`): schema gate pass; 60/60 projects compared, 0 skipped; old 781 listed = new 781;
  lost 0, added 0 (none of the three deliberate differences occurs in beta's data, incl. no category pointing at
  another project's type). 193 assets in 13 projects match no type/category on EITHER path (atg 42, aje 41, ajv2 40,
  unp 18, ...): pre-existing data gaps, not a regression; `new_unmatched` per project in the report.
- PROD 2026-11-25 (lead, account 587769523443, ap-south-1, `AWS_PROFILE=prod`): check_reader 9/9; report PASS - 6 projects compared, old 111 = new 111, lost 0, added 0, 11 unmatched; 7 prod projects have NO code (skipped: the browser opens a project by code, so neither path can list them). Prod catalog columns = beta's exactly (`prod_catalog_columns.json`).
- Discipline: backend, data, qa.
- Files: WH `server\tools\catalog.py` NEW (`resolve_project`, `get_asset_catalog`, `list_asset_types`,
  `list_asset_categories`, `list_assets`); WH `dsql\catalog_sql.py` NEW (module-constant SELECTs pinned to 1a's schema;
  NOT copied from mvl-api-common); WH `dsql\fake_catalog.py` or an extension of `TA\warehouse\tests\dsql_fake.py`;
  tests `TA\warehouse\tests\server\test_catalog_tools.py` NEW and `test_catalog_equivalence.py` NEW (old `fetch_assets`
  algorithm vendored verbatim as the oracle, fixture rows covering duplicate type names, string/dict `meta`, empty
  `code`, unmatched rows, other projects' categories); TA `warehouse\tools\catalog_equivalence_report.py` NEW (live,
  read-only, run by the backend engineer under the read role).
- Depends on: 1a, 1b. Blocking: decision 5; decision 22 (duplicate-type fix may show more assets).
- Acceptance: golden test identical except the documented duplicate-type rows; `resolve_project` refuses an ambiguous
  code with all matching ids; live report over every active beta project shows zero assets lost versus the old
  algorithm on the same rows (additions listed with reasons); audit mode logs would-be membership denials (decision 6).
- Authored USD: no.

### 1d - Minimal hosting (dev + beta, catalog tools only)
- Discipline: deployment, qa.
- Files: TA `warehouse\deploy\Dockerfile` NEW (vendors the `metatron` sibling); TA `warehouse\deploy\cdk\` NEW (or the
  lead's chosen IaC): Fargate service, task role (`dsql:DbConnect` for `warehouse_reader` on dev + beta, SSM read of the
  config and the two Metatron Mongo URIs), NAT Elastic IP added to the Atlas access list, API Gateway HTTP API + VPC link
  (or ALB + certificate if a domain exists); SSM `/mihira/warehouse/config` holding ONLY dev + beta and the dev/beta
  issuer row (no prod row, so prod is refused by construction). Plus the staging deployment (decision 16) if approved.
- Depends on: 1b, 1c. Blocking: decision 2 (account, region, platform, domain), decision 4 (Cognito values), decision 5.
- Acceptance: post-deploy smoke run from a dev machine: `healthz` on `/v1/beta`; `get_asset_catalog` for one project
  with an artist token returns `complete: true`; the same token on `/v1/prod/...` is refused; a token from no
  configured issuer is refused; the task logs show the startup checks passed for dev and beta.
- Authored USD: no.

### 1e - theatre_py thin client; launcher injects the address
- Discipline: python, qa; launcher change by the launcher owner.
- Files: TP `python\assetlib\_warehouse.py` NEW; TP `python\assetlib\_records.py` (already deleted in slice 0); TP
  `python\assetlib\fetch_assets.py`, `fetch_assets_for_type.py`, `fetch_categories_for_type.py`,
  `fetch_asset_categories.py`, `fetch_types.py`, `fetch_project.py` (rebuilt on `get_asset_catalog`, exact return
  shapes, 60 s cache); TP `python\assetlib\_auth.py` (remove the literal region and client id; read
  `MVL_COGNITO_REGION`/`MVL_COGNITO_CLIENT_ID`, missing = `AuthError`); TP `tests\test_assetlib_warehouse_client.py`
  NEW (local fake HTTP server: shapes, `MVL_WAREHOUSE_URL` missing = loud error, timeout bound, 401/403/503 mapped,
  `http://` refused except loopback, the `T:` existence filter kept); LA `core\config.py` (inject `MVL_WAREHOUSE_URL`,
  `MVL_COGNITO_REGION`, `MVL_COGNITO_CLIENT_ID`); PL `Content\Python\scripts\theatre_tools.json` (regenerate).
  C++ unchanged.
- Depends on: 1b (local tests), 1d (live). Blocking: decision 4.
- Acceptance: with `/records` unreachable (no records code remains in theatre_py; also block the host in the hosts file
  for the check), the lead opens the asset browser for two active projects and sees every asset the 1c report lists for
  them, with thumbnails; the New Stage dialog's environments and characters lists populate; `grep -ri
  "execute-api\|records\|asset_types\|assets_core\|cognito-idp\|5fdb1egc" python\assetlib` finds nothing; editor start
  with the warehouse unreachable finishes within 30 s and the Output Log holds one error naming the address.
- Authored USD: no.

---

## Slice 2 - Agent reads go through the warehouse; the artist's token is passed through

### 2a - Scene and script read tools, reference images (server)
- Discipline: backend, qa.
- Files: WH `server\tools\scene_reads.py` NEW (`list_scenes`, `get_project_overview`, `get_scene_context`,
  `get_scene_text`, `get_planned_shots`, `find_reference_images`); WH `mongo\metatron_reads.py` (becomes a private
  backend: env-var config, `METATRON_TITLE_MAP`, `resolve_project` by title and `scene_from_stage` removed; DB name from
  config); WH `server\tools\admin.py` NEW (`link_metatron_project`, admin group only, only if 2a's first step finds no
  stored project mapping); tests NEW alongside.
- Depends on: 1b, 1d. Blocking: none beyond slice 1's.
- Acceptance: each tool returns the same content the old `sources/tools.py` tool returned for one fixture project
  (recorded fixtures from the Mongo fake); a project with no stored Metatron link returns `not_linked`, never a title
  guess; the images tool sends the images route request server-side and returns URLs.
- Authored USD: no.

### 2b - Sequence link stamp (its own stamp, not the scene format)
- Discipline: python, unreal, qa.
- Files: TP `python\utils\warehouse_link.py` NEW (keys, read/write helpers, layer-direct, no save); TP
  `python\stagelib\link_sequence.py` NEW (`write-stage`, `THEATRE_AGENT_REFUSED`); TP `python\querylib\get_sequence_link.py`
  NEW (`read`); TP `python\stagelib\create_scene_stage.py` (optional ids); WH `server\tools\link.py` NEW
  (`get_link_candidates`, `record_sequence_link`); PL `Source\Theatre\Private\Usd\TheatreSceneFormat.cpp` (or a new
  `TheatreWarehouseLink.cpp` NEW beside it, hooked on the same `OnStageChanged`) for the once-per-sequence "Link this
  sequence" prompt, plus a console twin `Theatre.Warehouse.Link <scene_id>|declined`; TP `tests\test_warehouse_link.py` NEW.
- Depends on: 2a (candidates). Blocking: decision 23.
- Acceptance: linking stamps the seven keys and records the event; a declined sequence is not asked again; the prompt
  never pre-selects a scene; a stamp with env `dev` opened under a `beta` address refuses every bridge with a message;
  fixture test: a master written by the current (format-3) save path keeps the link keys through `stamp_scene_format`
  and a sidecar save; an agent call to `link_sequence` is refused.
- Authored USD: yes, a NEW stamp (`theatre:warehouse:linkVersion = 1`, additive; absent = unlinked, nothing to
  upgrade). The fixture test above is the old-format test: an unstamped format-3 sequence opens, reads as unlinked, and
  is unchanged until the user answers.

### 2c - Agent host cutover; token pass-through from the editor
- Discipline: python, unreal, qa.
- Files: MA `sources\tools.py`, `sources\image_tools.py` (rewritten as warehouse MCP client tools), MA
  `sources\_siblings.py` (DELETE), MA `server\app.py` (read `Authorization`, fill `RunContext.user_id`, pass bearer to the
  warehouse `McpConnection`; remove `mongo_script_lookups` / `image_lookups`), MA `core\config.py` (remove
  `METATRON_*`, `IMAGINARIUM_*` reads; add `MVL_WAREHOUSE_URL`), MA `core\mcp_tools.py` (warehouse connection per turn);
  PL `Source\TheatreEditor\Private\TheatreAgentChatShared.h` (attach the IdToken, minted with >= 15 min left);
  tests under `TA\mihira_agents\tests\unit\` NEW (fake warehouse MCP server via FastMCP, as `testing\fake_theatre.py`).
- Depends on: 2a, 2b. Blocking: none new (a Theatre build for the header change).
- Acceptance: a scripted chat turn asking about the open scene answers from warehouse tools with the stamp's ids; on an
  unlinked sequence the agent says it is not linked and asks the user to link it; with no token the warehouse tools
  answer "not signed in"; grep of MA for `METATRON_MONGO`, `TITLE_MAP`, `IMAGINARIUM_EMAIL`, `IMAGINARIUM_PASSWORD`,
  `scene_from_stage`, `5fdb1egc`, `mongodb` finds nothing outside the batch CLI and tests.
- Authored USD: no.

---

## Slice 3 - Plan store behind the warehouse

- Discipline: backend, data (Atlas), python, qa.
- Files: WH `server\tools\plans.py` NEW (`plan_insert`, `plan_get`, `plan_transition`, `plan_list_open`,
  `plan_latest_built`); WH `intelligence\store.py` NEW (env-labelled client; indexes as `plan_store_mongo.py:28-30`
  plus `env`, `owner_sub`); MA `core\plan_store_warehouse.py` NEW (implements `PlanStore`); MA
  `core\plan_store_mongo.py` (DELETE); MA `core\config.py` (remove `MIHIRA_MONGO_URL`/`_DB`); MA `server\app.py` (no
  Mongo ping at start); MA `docs\PLAN_MODE.md` (store section); tests: the existing plan-store tests run against
  `MemoryPlanStore` AND the warehouse client over a fake server; intelligence-store contract tests NEW.
- Depends on: 2c (token). Blocking: decision 18 (Atlas database, user, backups), decision 19.
- Acceptance: create a plan on machine A, restart the agent host, `plan_list_open` returns it; sign in as the same
  artist on machine B, the plan is there; a different artist does not see it; a beta plan is not visible on `/v1/dev`;
  the artist machines hold no Mongo URI or credential (grep of the launcher-injected environment and of MA).
- Authored USD: no.

---

## Slice 4 - "Build my environment"

- Discipline: backend, data, python (agent), qa.
- Files: WH `server\tools\scene_environment.py` NEW (`get_scene_environment`); data engineer pins the DSQL relation in
  `TA\warehouse\docs\LIVE_SCHEMA_beta.md`; MA `agents\setdesg\tools.py` and prompt/skill text (call the tool first; on
  `not_found` say so and offer to build from the user's description; on `unreachable` say so; never invent one).
- Depends on: 2c. Blocking: none.
- Acceptance: three fixture scenes (approved environment, draft only, none) plus a backend-down case return
  `approved`, `draft` (labelled), `not_found`, `unreachable`; a scripted agent run on the `not_found` scene ends with the
  "no environment recorded" message and zero Theatre write calls in its trace.
- Authored USD: no.

---

## Slice 5 - Attach prod

- Discipline: deployment, data, qa.
- Files: SSM config gains the prod environment and the prod issuer row; task role gains prod DSQL connect (assume-role
  if another account); lead creates `warehouse_reader` + `warehouse_schema_version` on prod.
- Depends on: 1d (and every server tool slice that should reach prod). Blocking: decisions 2, 3, 4 (prod values), 5
  (prod cluster).
- Acceptance: the section 3.3 list re-run against the deployed config (tripwires replaced by read-only probes); live:
  dev/beta artist token -> `/v1/prod` refused; prod token -> `/v1/beta` refused (decision 3 default) ; prod token ->
  `/v1/prod` catalog complete.
- Authored USD: no.

---

## Slice 6 - Catalog census (read-only)

- Discipline: data, python, qa.
- Files: TA `warehouse\tools\catalog_census.py` NEW (server-side: `versions.path` / `nas_path` / `thumbnail_path`
  population and shape per project, S3-looking paths, reserved category names `previz`/`dprims`, environments count);
  TP `tools\catalog_closure_census.py` NEW (run at site A over `T:`: for each catalog asset directory, bytes, file count,
  and `UsdUtils.ComputeAllDependencies` targets outside the directory); results committed as
  `PL\.crew\research\133-catalog-census.md` NEW.
- Depends on: 1a. Blocking: none.
- Acceptance: the report answers, with counts per project: which column is the location; how many assets have outward
  dependencies and what they point at; total bytes; any S3-only asset. It feeds decisions 8, 9, 24.
- Authored USD: no.

---

## Slice 7 - Asset location tool

- Discipline: backend, qa.
- Files: WH `server\tools\catalog.py` (`get_asset`, `resolve_catalog_paths`); tests.
- Depends on: 6. Blocking: decision 24.
- Acceptance: `get_asset` for census sample assets returns a `published_store` relative path that, joined to `T:`,
  exists; `source` names the rule used; `resolve_catalog_paths` returns `unique` for a normal asset and `ambiguous` for
  a constructed duplicate, never an id for it.
- Authored USD: no.

---

## Slice 8 - Copy-on-add engine, transfer with progress and cancel, show-sync catalog unit (dormant)

### 8a - theatre_py plan / finalize (pure, testable without the editor)
- Discipline: python, qa.
- Files: TP `python\assetlib\catalog_copy.py` NEW (non-dispatchable core: plan, closure check, finalize, lost-race
  rule, staging cleanup); TP `python\assetlib\plan_catalog_copy.py`, `finalize_catalog_copy.py` NEW (dispatchable,
  `write-asset`, `THEATRE_AGENT_REFUSED`); TP `python\assetlib\_transfer_py.py` NEW (pure-Python transfer, same
  interface as the C++ task, for tests and headless runs); reuse `utils\content_digest.py` (`digest_of_entries`) and
  `ensure_dprim._verify_local_dependencies`; TP `tests\test_catalog_copy.py` NEW.
- Depends on: 7. Blocking: decisions 8, 9, 10.
- Acceptance (pytest): copies byte-identical; directory named by digest; record file deterministic (two runs, two tmp
  roots, same hash); never overwrites; lost race = success; half-copied staging rejected; outward dependency refused
  with the list; `previz`/`dprims` category refused; `environments` refused; a second add of the same version copies
  nothing.
- Authored USD: no (writes files, not scene layers).

### 8b - C++ transfer task with progress and cancel
- Discipline: unreal, qa.
- Files: PL `Source\TheatreAssetLibrary\Private\TheatreCatalogTransfer.h/.cpp` NEW (worker, per-file sha256 as written,
  atomics, cancel flag, 403 pause); PL `Source\TheatreAssetLibrary\Private\TheatreCatalogCopyFlow.cpp` NEW (Python plan ->
  task -> ticker + `SNotificationItem` with Cancel -> Python finalize -> `AddAssetToStage`); PL
  `Source\TheatreAssetLibrary\Public\TheatreAssetDefinition.h` (`AssetId`); automation tests
  `Theatre.CatalogCopy.*` NEW (copy a generated 200 MB tree, cancel mid-way leaves no final directory, hashes equal
  Python's).
- Depends on: 8a. Blocking: none. Ships dormant (no caller until slice 9 flips the format).
- Acceptance: the editor stays interactive (frame time logged) while copying a multi-GB directory; Cancel removes the
  staging directory within 2 s; the C++ entries' digest equals `content_digest.directory_digest` of the final directory.
- Authored USD: no.

### 8c - show-sync `catalog` unit kind
- Discipline: python (showsync), qa.
- Files: SS `showsync\store\records.py` (`UNIT_KINDS["catalog"] = 4`, hash segment check); SS `showsync\worktree\deps.py`,
  `worktree\publish.py`, `writes\service.py` (publish like `dprim`); TP `python\utils\sync_deps.py` (`_classify_publish`
  rule); tests in showsync (`tests\worktree\`) and TP `tests\test_sync_deps_catalog.py` NEW.
- Depends on: 8a. Blocking: decision 11. First task: answer whether a new unit kind needs a showsync store-format bump
  (doc 111 :855); if yes, the bump and its test ship here.
- Acceptance: a scene referencing a localised catalog copy checks in (no `outside_unit`); fetching the scene at a second
  worktree root materialises the catalog unit; two worktrees adding the same version check in once; different versions
  produce two units; a catalog path inside `environments/` is refused as before.
- Authored USD: no.
- **BUILT 2026-11-27 (main agent; lead: "go for the catalog unit kind"; decision 11 approved 2026-11-26), ahead of 8a**
  (8c needs only 8a's naming rule, `{type}/{cat}/{asset}/{hash16}` = showsync `content_digest`, which exists):
  - **No store format bump** (the slice's first question): record shapes are unchanged; kinds are listed one at a
    time, so an older client never walks `units/catalog/`; an older client that meets a catalog requirement in a scene
    manifest refuses it loudly (`InvalidKey` in `_validate_requires`), never mis-reads it.
  - showsync: `UNIT_KINDS["catalog"] = 4`, `CONTENT_ADDRESSED_KINDS = {dprim, catalog}` replaces every `== "dprim"`
    gate (unit validation, `commit` refusal, `commit_dprim`, `publish_dprim`, service client, write service
    `lock_gen: null`); `catalog_unit()`; `unit_local_dir` -> `{type}/{cat}/{asset}/{h}`; `deps.UNIT_CLASSES` +
    catalog; previz resolver / fetch take catalog rows (published lock-free, `catalog_publish_failed`).
    `published_dprims` still lists every content-addressed unit (name kept).
  - theatre_py `utils/sync_deps.py`: `publish/{type}/{cat}/{asset}/{16 hex}/...` (not previz / dprims /
    environments / sequences) -> `catalog` row with `content_digest` (`utils.content_digest`, once per unit); a
    directory whose digest is not its name -> `digest_mismatch`; a flat copy stays `outside_unit`.
  - Launcher notes: "Published local copy of {type}/{cat}/{asset} ({h8})", "Fetched local copy of ...".
  - Tests: showsync `tests/worktree/test_catalog.py` (7), theatre_py `tests/test_sync_deps_catalog.py` (4), launcher
    `tests/test_sync_catalog.py` (1, real fake-Theatre, two machines). Suites: showsync 733 passed / 129 skipped,
    launcher 489 passed.
  - **For 8a, found while testing:** renaming a just-written directory on Windows fails intermittently
    (`PermissionError` [WinError 5], a scanner holding a file): the copy's staging -> final rename must retry.
  - Dormant: nothing creates `{hash16}` copies until 8a; `add_asset` still payloads T: absolutely.

---

## Slice 9 - Scene format 4: catalog localisation, sidecar generation, sweep rule, upgrader (Theatre release)

- Discipline: python, unreal, qa.
- Files: TP `python\utils\scene_format.py` (`SCENE_FORMAT_VERSION = 4` at the flip; staged at 3 until then); TP
  `python\utils\theatre_compat.py` (`THEATRE_BUILD_MIN = THEATRE_BUILD_MAX = 4`); TP `python\primlib\add_asset.py`
  (catalog branch -> local copy, `expect_relative=True`, `theatre:catalog:*` records); TP
  `python\querylib\plan_blockout_sweep.py`, `python\stagelib\apply_blockout_sweep.py` (copy-first, `expect_relative=True`);
  TP `python\utils\scene_data.py` (`theatre:sceneDataGeneration` += 1 on every write; `theatre:shot:plannedId` read/write);
  TP `python\stagelib\localize_catalog_assets.py` NEW (`write-stage`, `THEATRE_AGENT_REFUSED`); TP
  `python\stagelib\upgrade_scene_format.py` (step 3 -> 4); PL `Source\Theatre\Private\Usd\TheatreSceneFormat.h`
  (`CurrentVersion = 4`), PL `Theatre.uplugin` (`Version`), PL upgrade-prompt flow driving the copy phase through 8b;
  TP `tests\test_upgrade_scene_format_4.py` NEW (doc 132 s10.3 list), TP `tests\test_add_asset_catalog_local.py` NEW,
  TP `tests\test_blockout_sweep_local.py` NEW, TP `tests\test_scene_data_generation.py` NEW; PL `CLAUDE.md` ("Blockout
  Kit", "Scene format", asset-library sections rewritten); a flip script like `.crew\scripts\c1_enable_format3.py` NEW
  for format 4.
- Depends on: 8a, 8b, 8c. Blocking: decisions 7, 8, 9, 10, 11, 12.
- Acceptance: all fixture tests in doc 132 s10.3 pass, including the "site B" test (project folder copied alone, no
  fake `T:`, scene composes); live at site A: upgrade a copy of a real format-3 sequence, compare every shot view before
  and after (the upgrader's own report shows zero moved prims), then copy only the project folder to a second machine
  (or show-sync fetch at a second worktree) and open it: every localised prim shows geometry; a format-3 Theatre build
  opens the upgraded sequence read-only; an unreachable `T:` during upgrade leaves those prims listed and the sequence
  at format 4.
- Authored USD: YES. Format bump 3 -> 4, upgrade step, old-format fixture tests, all in this slice.

---

## Slice 10 - Timeline write-back: authority, seed, projection, outbox, conflicts

### 10a - Server: authority, seed, Theatre scene store, conflict detection
- Discipline: backend, data, qa.
- Files: WH `intelligence\theatre_scenes.py` NEW (version rows + control doc, generation rule, contract tests adapted
  from `contract.py`); WH `intelligence\authority.py` NEW; WH `projections\theatre_authority_conflicts.py` NEW
  (follows `shot_list` / `scene_breakdown` head); WH `server\tools\shots.py` NEW (`begin_scene_seed`,
  `project_scene_shots`, `get_scene_projection_state`, `get_scene_shots`); WH `server\tools\conflicts.py` NEW
  (`list_conflicts` with drift scan, `get_conflict`, `resolve_conflict`); WH `service.py` (register the projection);
  tests NEW.
- Depends on: 3 (intelligence store), 2a. Blocking: decisions 13, 14, 15.
- Acceptance: concurrent `begin_scene_seed` x8, one flip; `project_scene_shots` generation rule table (accepted,
  duplicate, superseded, diverged) each tested; a Metatron `save_shot_list` on a theatre-authority scene commits a new
  version AND creates one conflict, never fails the save; a drift-scan fixture (legacy artifact changed after seed)
  creates one conflict with the captured state; resolving records who and when.
- Authored USD: no.

### 10b - theatre_py: seed handler, outbox snapshot
- Discipline: python, qa.
- Files: TP `python\stagelib\seed_shots_from_warehouse.py` NEW (`write-stage`, `THEATRE_AGENT_REFUSED`; idempotent on
  `seed_id` and `plannedId`); TP `python\utils\warehouse_outbox.py` NEW (atomic latest-state file per scene, path per
  doc 132 s12.3); TP `python\utils\scene_data.py` (call the outbox after a successful sidecar write; never raise into the
  save); TP `tests\test_warehouse_outbox.py`, `tests\test_seed_shots.py` NEW.
- Depends on: 9 (generation, `plannedId`), 10a. Blocking: decision 14.
- Acceptance: a save with the outbox directory read-only still succeeds and logs one error; two saves leave one file
  holding the second state; a re-run seed with the same `seed_id` creates no duplicate shots; duplicate/rename keep or
  copy `plannedId` as doc 132 s12.1 says.
- Authored USD: yes, through format 4 (slice 9 holds the bump and tests); nothing new here.

### 10c - C++: outbox drain, conflicts on open and before save
- Discipline: unreal, qa.
- Files: PL `Source\Theatre\Private\Warehouse\TheatreWarehouseOutbox.h/.cpp` NEW (ticker + async `FHttpModule`, backoff,
  token via Python); PL `Source\Theatre\Private\Warehouse\TheatreWarehouseConflicts.cpp` NEW (async list on open,
  timeline banner, cached pre-save dialog); PL `Source\Theatre\Private\Systems\TheatreTimeline.cpp` (pre-save hook reads
  the cache only); automation tests `Theatre.Warehouse.Outbox.*` (local test server: unreachable then reachable,
  backoff, 401 then fresh token).
- Depends on: 10a, 10b. Blocking: decision 20.
- Acceptance: with the warehouse blocked, a timeline shot add + save completes with no added delay (frame-time log);
  unblock: within 5 min (backoff cap) the warehouse head equals the sidecar's generation; with a conflict seeded on the
  server, opening the sequence shows the banner, "Keep Theatre's" resolves it and records the artist, the conflicting
  Imaginarium version is still returned by `get_conflict`; with the warehouse unreachable the pre-save path shows
  nothing and saves.
- Authored USD: no (reads the format-4 sidecar).

---

## Slice 11 - Browser at a site without T:

- Discipline: python, unreal, backend, qa.
- Files: TP `python\assetlib\fetch_assets.py` (list rule: "has a location this site can copy from", from
  `get_asset.location`; adds `AssetId`, thumbnail reference); WH catalog tool returns thumbnail references (presigned
  URL or published-store relative path); PL `Source\TheatreAssetLibrary\Private\Widgets\STheatreAssetLibrary.cpp`
  (thumbnail from the warehouse reference, cached under the project's local tree).
- Depends on: 9. Blocking: decision 21 (changes the visible list), decision 24 (S3).
- Acceptance: at a site with `T:` the list equals slice 1's; at a site without `T:` (or `PROJECTS_ROOT_DIR` pointed at
  an empty folder) assets with a copyable location are listed with thumbnails and can be added; the difference report
  is shown to the lead before the rule ships.
- Authored USD: no.

---

## Slice 12 - Launcher sequence tools (provisional, disabled)

- Discipline: backend, qa.
- Files: WH `server\tools\provisional_sequences.py` NEW (`create_sequence`, `update_metatron_scene_record`,
  `provisional=True`); tests.
- Depends on: 2a. Blocking: none (no launcher change; brief non-goal).
- Acceptance: tests pass against fakes; with the default config neither tool appears in the MCP tool list nor as an
  HTTP route (404); with `provisional_tools_enabled` set in a test config they register.
- Authored USD: no.

---

## Slice 13 - Final sweep

- Discipline: qa, docs.
- Files: grep scripts `TA\tools\check_no_db_config.py`, `TP\tools\check_no_db_config.py` NEW (run in CI where CI
  exists); `WH\imaginarium\rest_reads.py` (unused by the host after 2c: delete or keep server-side only, diagnostic);
  PL `CLAUDE.md`, MA `docs\SOURCES.md`, `docs\PLAN_MODE.md`, `docs\TOPOLOGY.md` updated.
- Depends on: 2c, 3, 9, 10c.
- Acceptance: the greps below find nothing in TP `python\` and MA (excluding tests and the batch CLI's documented
  environment): `execute-api`, `amazonaws.com`, `mongodb://`, `mongodb+srv://`, `cognito-idp`, the two known client ids,
  `asset_types`, `asset_categories`, `assets_core`, `/records`, `METATRON_TITLE_MAP`, `IMAGINARIUM_EMAIL`,
  `IMAGINARIUM_PASSWORD`, `MIHIRA_MONGO_URL`.

---

## Acceptance criteria of brief 131 -> the slice that proves it

| Brief 131 acceptance | Proved in |
|---|---|
| With `/records` blocked, the asset browser lists the same assets as before the outage | 1c (equivalence golden + live report) and 1e (lead's browser check with records unreachable) |
| Grep of theatre_py and mihira_agents: no DB hostnames, table names, Mongo URIs, Cognito client ids | 1e for `assetlib`, 2c for the agent host, 3 for the plan store, 13 for the whole tree |
| A dev/beta-pool token asking for prod is refused (test) | 1b (unit, all surfaces), 1d (live, prod absent), 5 (live, prod present) |
| An asset added at site A opens at site B with only the project folder synced | 8c (show-sync unit), 9 (site-B fixture test + live second-site open) |
| A timeline save with the warehouse unreachable succeeds; the change arrives once reachable | 10c |
| An Imaginarium edit after handover shows as a conflict in Theatre; its version is still in the warehouse | 10a (warehouse-path writes: version + conflict; drift scan for direct writes, best-effort per doc 132 s1 item 5) and 10c (shown in Theatre) |
| "Build my environment" on a scene with no environment says so and builds nothing | 4 |
| Plan-mode proposals survive an agent-host restart on any artist machine; no Mongo credentials on that machine | 3 |

## What the lead must decide before slice 1 can ship

Decision 2 (where it runs: account, region, platform, and whether a domain exists), decision 4 (confirm the dev/beta
pool, region and client id, and have the launcher inject the address plus the two Cognito settings), decision 5 (which
DSQL cluster is beta; create the read-only role and the version table on dev and beta). Decision 6 (audit vs enforce)
has a safe default. Decision 1 (ask the records API owners for the three tables back) is independent relief.
