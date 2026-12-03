# 132: Architecture - the warehouse as the single data access layer

Status: DESIGN, unratified. 2026-11-25. Architect.
Contract: `131-brief-warehouse-data-access-layer.md` (brief 131).
Verified facts: `.crew/research/131-A-agents-warehouse.md` (sheet A), `.crew/research/131-B-theatre-side.md` (sheet B).
Slice plan: `133-slice-plan-warehouse-data-access-layer.md`.

Rulings: the only lead rulings used are the lines marked "Lead:" in brief 131. Everything else here is labelled
**Default (architect)** or listed in section 20 (Lead decisions). Nothing in this document quotes the lead beyond brief 131.

---

## 0. In one page

- The `warehouse` package (theatre-agents repo) gets a server: ONE set of domain-shaped handlers, served as plain HTTPS
  for Theatre and as MCP for agents. Theatre and the agents hold one address (injected by the launcher) and the artist's
  Cognito token. No database address, table name, Mongo URI or Cognito client id stays in theatre_py or mihira_agents.
- The environment (dev / beta / prod) is part of the address (`.../v1/beta`). A middleware that runs before every handler
  verifies the token, looks the issuer up in a config table, and refuses an environment that issuer may not use. Handlers
  never see an environment parameter; they receive a request context holding that environment's backends and nothing else.
- v1 writes NOTHING to DSQL. Catalog and scene reads go to DSQL through a read-only role; everything the warehouse writes
  (plans, Theatre shot records, authority, conflicts, change records) goes to the pooled intelligence Mongo, each record
  labelled with environment and actor class. This keeps the lead's DSQL work to two things: a read role and a
  `schema_version` row per environment.
- Catalog assets are copied into the project's local tree on add, content-addressed like dprims
  (`publish/{type}/{category}/{asset}/{hash16}/`), payloaded RELATIVELY, recorded on the prim, and synced by a new
  show-sync unit kind `catalog`. Existing absolute `T:` refs are localised by a scene-format-4 upgrade step.
- Timeline edits reach the warehouse as full-state snapshots ordered by a new per-save generation counter, through a
  per-machine outbox drained asynchronously by C++. A save never waits on the network.
- Slice 1 (restore the asset browser) needs only: a read role + schema_version on the beta DSQL, a minimal deployment
  with the catalog tools and the dev/beta issuer only, and the theatre_py thin client. It does not wait for prod, Atlas,
  the format bump or any Theatre build.

---

## 1. Where this design disagrees with, or sharpens, brief 131

Each is a deliberate deviation or a fact the brief did not have. All are repeated in section 20 where a ruling is needed.

1. **A prod token naming a non-prod environment is REFUSED, not "ignored".** Brief decision 1 says the `env=` arg is
   ignored for a prod token. Ignoring silently routes a misconfigured launcher's traffic (and later its writes) into prod.
   A refusal is loud and costs nothing for a correctly configured launcher. Default (architect); lead decision LD-3.
2. **dev vs beta gets a partial second discriminator for free.** dev and beta share one pool and one app client
   (sheet A s0.4, `metatron-infra-stack.ts:24-27`), so the token cannot tell them apart. But every project-scoped call
   runs the existing membership predicate (`sql.MEMBERSHIP`, `authz.py:186-221`) against THAT environment's DSQL. A user
   who is not in beta's `users`/`org_members` cannot read beta projects whatever the address says. This narrows, not
   closes, the brief's known limit (UNVERIFIED whether beta's user table was cloned from dev).
3. **v1 projects Theatre's shot records to Mongo only, not DSQL `shots`.** Brief decision 7 wants planned and edited
   shots as separate records. Putting Theatre rows into the same `shots` table that Imaginarium reads makes Imaginarium
   show both lists, and leaves Theatre's rows one refactor away from the legacy reconcile's cascade delete
   (`dsql_projection.py:285-353` spares only non-uuid5 rows today). DSQL projection is a later, lead-owned decision.
4. **"Flip authority atomically with the seed" is atomic inside the warehouse only.** The flip and the seed record are
   one single-document Mongo write. The Theatre USD write that follows is a separate system; it is made idempotent on the
   seed id instead. There is no distributed transaction, and the design does not pretend there is.
5. **Conflicts from Imaginarium writes that bypass the warehouse can only be caught by a drift scan.** Writes that go
   through `Warehouse` methods (`save_shot_list`, `approve`) are caught at commit, versioned, never lost. Imaginarium UI
   writes straight to legacy Mongo `artifacts` or DSQL are invisible until the warehouse looks; the scan captures the
   state it finds, so an edit overwritten between two scans leaves no trace. This is the kill shot for the acceptance line
   "its version is still in the warehouse": it holds for warehouse-path writes, and only for scanned state otherwise.
6. **The "before a timeline save" conflict check must not block the save.** It reads a cached conflict list, never the
   network; the save proceeds whatever the warehouse's state.
7. **The asset browser's list rule cannot survive site B unchanged.** Today an asset is listed only if its usda exists on
   `T:` (`fetch_assets.py:79-83`). Slice 1 keeps that rule exactly (acceptance: same list). At a site without `T:` that
   rule lists nothing, so the multi-site slice must change the rule to "has a location this site can copy from". That
   is a visible list change and needs the lead's acceptance at that slice (LD-21).
8. **Ordering of write-backs needs a counter Theatre does not author today.** `theatre:sceneDataRevision` is a fresh
   uuid4 per save, not ordered (doc 112:152). A late outbox from an offline machine could overwrite newer state. Design:
   a monotonic `theatre:sceneDataGeneration` in the sidecar, part of scene format 4.
9. **`projects.code` is not unique in V0001** (`code varchar DEFAULT ''`, no constraint, `V0001__core_schema.sql:60`).
   Resolving `MVL_PROJECT` to a project is an exact code match that REFUSES on zero or several matches; it never picks one.
10. **Interim relief exists outside this design.** The outage is a server-side allow-list change. Asking the records API
    owners to re-add `asset_types`, `asset_categories`, `assets_core` restores the browser the same day, independently of
    slice 1. Brief acceptance requires the browser to work with `/records` blocked, so this is a stopgap only (LD-1).

---

## 2. Service shape

### 2.1 One handler layer, two surfaces

```
            launcher-injected address  https://<host>/v1/<env>
                         |
        +----------------+-----------------------------------+
        |  ASGI app (FastAPI + uvicorn)                      |
        |  1. TLS terminated upstream                         |
        |  2. EnvAuthMiddleware  (section 3)  -> RequestContext
        |  3a. /v1/<env>/http/<group>/<tool>   (Theatre)      |
        |  3b. /v1/<env>/mcp                   (agents, FastMCP stateless, JSON responses)
        +----------------+-----------------------------------+
                         |
              tool registry (one entry per domain tool)
                         |
              handlers: async def tool(ctx, req) -> resp     (pydantic models)
                         |
              ctx.backends  (that environment's DSQL reader, Metatron Mongo reader,
                             breakdown store, intelligence store) - built once at startup
```

- **Handlers** are plain async functions `async def get_asset_catalog(ctx: RequestContext, req: Model) -> Model`, with
  pydantic request/response models (pydantic is already the warehouse's only core dependency, sheet A s10). A handler
  never reads an environment variable, never opens a connection, never takes an environment argument.
- **Registry**: each tool declares `name`, `group`, `request_model`, `response_model`, `surfaces` (`http`, `mcp` or
  both), `mutation` (`read` | `write`), `allowed_actor_classes`, and `provisional` (bool). The HTTP routes and the MCP
  tool list are GENERATED from it. No route accepts a table name, a collection name, a column list or free-form filters.
- **HTTP** (Theatre): `POST /v1/{env}/http/{group}/{tool}` with a JSON body; `GET /v1/{env}/healthz` (no auth, returns
  only `{"ok": true, "env": ...}`). Errors are one envelope: `{"error": {"code", "message", "retryable"}}` with HTTP
  status 400 (validation), 401 (token), 403 (env or membership), 404 (not found, also "not your project" - one answer,
  as `authz.py` already does), 409 (conflict / stale), 503 (backend unreachable). 
- **MCP** (agents): one FastMCP app per environment mounted at `/v1/{env}/mcp`, `stateless_http=True`,
  `json_response=True`. Both settings exist in the SDK v1.x FastMCP `Settings` (checked against
  `mcp/server/fastmcp/server.py` on the v1.x branch, 2026-11-25); stateless means any task behind a load balancer can
  answer any call, no sticky sessions. When mounting inside FastAPI, the parent app's lifespan must run each FastMCP
  `session_manager.run()` (the SDK exposes `session_manager` for exactly this; to be confirmed by the implementer
  against the pinned version). The agent host already speaks this (`McpConnection` over `streamablehttp_client` with a
  bearer, `mcp_tools.py:25-27,59-61`).
- **Theatre-only tools are not on MCP.** Seed, write-back, conflict resolution and sequence linking are `surfaces=http`
  only: agents never write scene authority or shot records (consistent with "agents never accept / never bake").

### 2.2 Framework - grounded in what already exists

| Need | Choice | Already in use |
|---|---|---|
| HTTP server | FastAPI + uvicorn | mihira_agents `server` extra (`fastapi>=0.110`, `uvicorn>=0.29`, sheet A s9) |
| MCP server | `mcp` FastMCP (pin to the version mihira_agents pins, `mcp>=1.27`) | mihira_agents hard dep; FastMCP used in its tests (`testing/fake_theatre.py:65`) |
| Token verify | PyJWT with JWKS cache | showsync write service (`showsync_service/auth.py:27`, ID tokens, `iss`+`aud`+`token_use`) - copy its verifier, generalise to an issuer table |
| Models | pydantic v2 | warehouse core dep |
| DSQL | psycopg + IAM token (`warehouse/dsql/connect.py`) | warehouse `dsql` extra |
| Mongo | pymongo (async client) | warehouse `mongo` extra, mihira_agents `plan_store_mongo.py` |

New dependency: PyJWT[crypto] in a new `server` extra of the warehouse package (justified: RS256/JWKS verification must
not be hand-rolled; showsync already made the same choice). The `metatron` sibling package is required at runtime
(`service.py` imports its validators, sheet A s1): the image must vendor it; deployment concern, not a design change.

### 2.3 Actor class

Recorded on every write (existing `actor_class` field of the breakdown store) and on every intelligence record:

| Actor class | How it is assigned |
|---|---|
| `artist` | ID token from a human pool client, arrived on the HTTP surface (Theatre) |
| `agent` | ID token from a human pool client, arrived on the MCP surface; agent name from header `X-Mihira-Agent` (attribution only) |
| `batch` | access token from the machine client (`client_credentials`) - see LD-17 |

Honest limit: `artist` vs `agent` is attribution, not security. Both carry the same artist's token; an artist could call
MCP by hand. The security boundary is the token's subject and the environment, not the actor class.

---

## 3. Environments, issuers and the enforcement point

### 3.1 The issuer -> environment table (one config source)

The table lives in ONE config document, `warehouse-config.json`, loaded at startup from SSM Parameter Store
(`/mihira/warehouse/config`, a plain String, not a secret) - Default (architect). Nothing else in any repo carries a pool
id, region or client id. Shape:

```json
{
  "config_version": 1,
  "environments": {
    "dev":  {"dsql": {"endpoint": "<CONFIRM>", "region": "<CONFIRM>", "role_arn": "<optional>"},
             "metatron_mongo": {"uri_param": "/imaginarium/metatron/mongo-uri/dev",  "db": "metatron-dev"},
             "expected_schema_version": 1},
    "beta": {"dsql": {"endpoint": "<CONFIRM>", "region": "<CONFIRM>"},
             "metatron_mongo": {"uri_param": "/imaginarium/metatron/mongo-uri/beta", "db": "metatron"},
             "expected_schema_version": 1},
    "prod": {"...": "added in a later slice"}
  },
  "intelligence": {"uri_param": "/mihira/warehouse/intelligence-mongo-uri", "db": "mihira"},
  "issuers": [
    {"name": "imaginarium-devbeta",
     "issuer": "https://cognito-idp.ap-south-2.amazonaws.com/ap-south-2_VjrtysHOV",
     "audiences": ["5fdb1egc61fc3c2867ah4mmkm7"], "token_use": "id", "actor_class": "artist",
     "environments": ["dev", "beta"]},
    {"name": "imaginarium-prod",
     "issuer": "https://cognito-idp.<CONFIRM-region>.amazonaws.com/<CONFIRM-pool>",
     "audiences": ["<CONFIRM>"], "token_use": "id", "actor_class": "artist",
     "environments": ["prod"]}
  ]
}
```

Rules, all checked at startup; any failure = the process exits non-zero with the reason (it never serves with a partial
table):

1. `issuer` strings are compared EXACTLY (scheme, host, path, no trailing-slash normalisation). Each appears once.
2. An issuer whose `environments` contains `prod` must contain ONLY `prod`. No issuer may list `prod` with anything else.
3. Every environment named by an issuer exists in `environments`; every environment is reachable by at least one issuer.
4. `audiences` non-empty; `token_use` in {`id`, `access`}; `actor_class` in {`artist`, `batch`}.
5. No `default` environment exists anywhere. An address without an environment is a 404.
6. JWKS for every issuer is fetched once at startup (and cached, refreshed on an unknown `kid` at most once per minute).
7. Every environment's DSQL `schema_version` equals its `expected_schema_version`, AND that value is in the code's
   `SUPPORTED_SCHEMA_VERSIONS`. Brief decision 2 says the service refuses to start on a mismatch; this design keeps that
   literally (a mismatch in one environment stops the whole service). Two-way door; the alternative (disable only that
   environment) is noted in section 21.
8. Mongo (each environment's Metatron Mongo, the intelligence store) answers a ping; DSQL accepts a connection.

### 3.2 Enforcement - EnvAuthMiddleware, before any routing

For every request except `/healthz`:

1. Parse `env` from the path segment. Exact lowercase match against configured names; anything else (case variants,
   encoded characters, dot segments) = 404. The path is normalised by the server before matching, and a normalised path
   that differs from the raw path is refused rather than followed.
2. Require `Authorization: Bearer <JWT>`. Verify signature (RS256 only; `alg=none` and HS* refused), `exp`, `iss` (exact),
   `aud` (ID token) or `client_id` (access token) against the issuer row, `token_use` against the row, `sub` present.
3. Look up the issuer row; if `env` is not in its `environments`: 403 `env_not_allowed` naming the environment and the
   issuer row name. A prod token on a non-prod address: 403 as well (LD-3).
4. Build `RequestContext{env, principal=Principal(sub), actor_class, agent_name, backends=REGISTRY[env],
   request_id}` and bind it to a contextvar; the HTTP and MCP adapters both read it from there.
5. Handlers that touch a project call `authorize_project(ctx, project_id)` (membership in that environment's DSQL, the
   existing `sql.MEMBERSHIP`). Not-a-member and no-such-project return the same 404.

`REGISTRY` is an immutable mapping built at startup: `env -> Backends(dsql_reader, metatron_mongo_reader,
breakdown_store, intelligence(env_label=env))`. The intelligence client for an environment stamps that environment on
every write and filters on it on every read; there is no method that takes the label as an argument. A handler
therefore has no expression that can reach another environment's backend.

### 3.3 Cross-environment negative tests (must all pass before any deployment holds prod config)

Run against the real middleware with fake JWKS and tripwire backends (a backend object that fails the test if called):

1. dev/beta-issuer token -> `/v1/prod/...` on HTTP and on MCP: 403; prod tripwires untouched.
2. prod-issuer token -> `/v1/beta/...` and `/v1/dev/...`: 403 (LD-3 default); beta tripwires untouched.
3. Valid signature from an unknown issuer (a third test pool): 401.
4. Right issuer, wrong `aud` / `client_id`: 401. Access token where an ID token is required and vice versa: 401.
5. Expired, not-yet-valid, bad signature, `alg=none`, HS256-signed with the public key as secret: 401.
6. Issuer string variants (trailing slash, upper-case host, `http://`): 401.
7. Environment variants: `/v1/PROD`, `/v1/prod%2F`, `/v1/%70rod`, `/v1/beta/../prod`, `/v1//prod`, missing env: 404 or
   403, never served.
8. Startup refusals: an issuer listing `prod` and `beta`; a duplicate issuer; an issuer naming an undefined environment;
   empty audiences; an environment with no issuer; a schema_version mismatch.
9. Registry isolation: for every registered tool, assert its request model has no field named `env`, `environment`,
   `stage`, `cluster`, `database`, `table`, `collection`; call every tool under a beta context with prod (and dev)
   backends replaced by tripwires.
10. Intelligence label: a beta-context write produces a record labelled `beta`; a beta-context read never returns a
    record labelled `dev` or `prod` (seeded fixtures of all three).
11. Membership: beta request for a project whose org the subject is not a member of in beta: 404, identical body to a
    non-existent project.
12. Unknown `kid` triggers one JWKS refetch, then 401; a second unknown `kid` within the minute does not refetch.
13. A live smoke test after every deployment (slice plan): a dev/beta artist token against `/v1/prod/healthz-auth`
    (an authenticated no-op tool) returns 403.

### 3.4 Values that must be confirmed before they go into the table (research disagrees)

| Value | What the research found | Who confirms |
|---|---|---|
| dev+beta pool id and region | `ap-south-2_VjrtysHOV`, ap-south-2 (CDK `metatron-infra-stack.ts:24-27`; launcher `catalog_service.py:6`; theatre_py `_auth.py:47`) | lead / launcher owner |
| app client id the launcher signs artists in with | `5fdb1egc61fc3c2867ah4mmkm7` (CDK :25-26; `_auth.py:48`; `rest_reads.py:45`) | launcher owner |
| prod pool id and region | CDK: created by CognitoStack in ap-south-1, id not literal; doc 115:553 "Imaginarium-prod", id ending `9l2hfj`; doc 127 and showsync README: `cognito-idp.us-east-1` | lead (conflicting) |
| prod app client id | not found | lead |
| machine client for batch | `3hghcf1ai9205qc9f7ilmgufij`, token URL in ap-south-2 (CDK :33-35), dev/beta only | lead (LD-17) |
| DSQL endpoint per environment | `envs.json` lists dev, prod, sandbox (all us-east-1), no beta; CDK has dev/beta/prod | lead (owns DSQL) |
| Metatron Mongo DB names | dev `metatron-dev`, beta `metatron`, prod `metatron` (CDK `environment.ts:37,44,52`); dev+beta share one Atlas cluster | confirm against SSM |
| which pool the launcher uses for which artists | launcher names only the ap-south-2 pool | launcher owner |

The show-sync write service (doc 127) verifies Cognito tokens with its own `cognito_user_pool_id` /
`cognito_app_client_id` config. Both services should read the same issuer facts; converging them is noted, not designed.

---

## 4. Backends per environment

| Backend | v1 access | Identity | Notes |
|---|---|---|---|
| DSQL (per env) | READ ONLY | IAM DB token for a lead-created role `warehouse_reader` (SELECT on the catalog/scene tables the tools read, plus `warehouse_schema_version`); `connect.py` already supports a custom role and `ASSUME_ROLE_ARN` per cluster | No `admin`. No writes in v1 (the batch promoter keeps writing from its own process). Every read is a module-constant statement with bound parameters, as `dsql/sql.py` does. **mvl-api-common SQL is not reused** (its columns do not match V0001, sheet A s0.7). Columns are pinned from a live introspection of each cluster (slice 1a). |
| Metatron Mongo (per env) | READ ONLY | URI from SSM `/imaginarium/metatron/mongo-uri/<env>` (existing convention, `metatron-infra-stack.ts:129-134`) | The legacy-shape reader `mongo/metatron_reads.py` becomes a private backend; its env-var config and both silent DB-name defaults go (DB name comes from the config table). `resolve_project` by title and `scene_from_stage` are deleted. |
| Breakdown store (per env) | read + write (Metatron saves) | same Mongo | Existing `MongoBreakdownStore`; unchanged. |
| Intelligence store (pooled) | read + write | URI from SSM `/mihira/warehouse/intelligence-mongo-uri` | Brief decision 10: hosted Atlas, prod cluster, database `mihira`. Collections: `plans`, `scene_authority`, `theatre_scene_versions`, `theatre_scene_heads`, `conflicts`, `link_events`, `catalog_copy_events`. Every document carries `env`, `actor_class`, `actor` (sub), `at`. |

Schema version: no `schema_version` exists anywhere today (sheet A s13). The lead adds, per cluster, a table
`warehouse_schema_version(version integer PRIMARY KEY, applied_at timestamptz NOT NULL DEFAULT now(), note text NOT NULL)`
through the lead's own migrations: one row per applied migration (history, not one overwritten row, 2026-11-25); the
service reads `SELECT max(version)`.
v1 expects version 1 = "the live schema as introspected in slice 1a, plus this table and the reader role". The service
does not run migrations.

---

## 5. Tool list

Conventions: ids are opaque strings (DSQL uuids, Theatre uuids); `project` is always a project id except in
`resolve_project`. Every response carries `as_of` (server time) and, for lists, `complete: true` plus counts; a list that
cannot be returned whole is an error (`too_large`), never a truncated list. "Backends": D = env DSQL, M = env Metatron
Mongo (legacy shapes), B = env breakdown store, I = intelligence store.

### 5.1 Catalog reads (HTTP + MCP, read)

| Tool | Request | Response | Errors | Backends | Notes |
|---|---|---|---|---|---|
| `resolve_project` | `{code}` | `{project: {id, code, name, org_id}}` | 404 none; 409 `ambiguous_code` with the ids (never picks one) | D | Exact, case-sensitive match on `projects.code` (what `fetch_project.py:18-20` does). Membership checked on the result. |
| `get_asset_catalog` | `{project}` | `{project, types: [{id, name, scope: global|project}], categories: [{id, name, type_id}], assets: [{id, name, code, client_name, type_id, category_id, resolved: {type_name, category_name, by: link|legacy_meta}|null, status}], unmatched: int, complete, counts, as_of}` | 404; 503 `unreachable` | D | ONE call replaces >= 5 paged GETs (sheet B s13). Read in one transaction, so the three lists are one consistent snapshot. Grouping rule ported from `fetch_assets.py:58-67` (link first, legacy `meta.type/category` fallback) so the thin client does not repeat it. Types = global (project_id NULL) plus this project's. |
| `list_asset_types` | `{project}` | `{types, complete, as_of}` | as above | D | Same rows as the catalog; for agents. |
| `list_asset_categories` | `{project, type_id?}` | `{categories, complete, as_of}` | as above | D | Always project-scoped (categories are per project; unscoped returns `hero` sixteen times). |
| `list_assets` | `{project, type_id?, category_id?}` | `{assets, complete, as_of}` | as above | D | |
| `get_asset` | `{asset_id}` | `{asset, location: {kind: published_store|s3, path|bucket+prefix, entry, source: nas_path|path|layout_rule}, version: {ids: [...], numbers: {...}, approved: bool}, thumbnail: {kind, path|url}|null}` | 404; 409 `no_location` | D | Location comes from `versions` via `assets -> products -> versions` (V0001:272-330). Which column means what (`path` vs `nas_path`) is UNVERIFIED; slice 1a's census pins it and `source` says which rule produced the answer. `published_store` paths are RELATIVE to the site's published root (the client joins `PROJECTS_ROOT_DIR`); the warehouse never knows a drive letter. |
| `resolve_catalog_paths` | `{project, paths: [studio-layout relative paths]}` | `{results: [{path, asset_id|null, status: unique|ambiguous|not_found}]}` | | D | For the format-4 upgrader only: maps an existing absolute `T:` ref back to an asset. Records an id only on a UNIQUE match; never guesses. |

### 5.2 Scene and script reads (MCP; replaces `mihira_agents/sources/*`)

These are the existing `sources/tools.py` tools (`get_project_overview`, `get_scene_context`, `get_asset`, `list_assets`,
`get_shots`, `get_scene_text`, sheet A s7) re-homed, keyed by ids instead of names:

| Tool | Request | Response | Backends |
|---|---|---|---|
| `list_scenes` | `{project}` | `{scenes: [{scene_id, code, name, scene_number, metatron_scene_key}], complete}` | D (+M for keys) |
| `get_project_overview` | `{project}` | the trimmed overview `views.py` produces today | M, B |
| `get_scene_context` | `{project, scene_id, approved_registry?}` | as `Warehouse.get_scene_context` (`service.py:375`) | B |
| `get_scene_text` | `{project, scene_id}` | scene text | B / M |
| `get_planned_shots` | `{project, scene_id, version?}` | the approved (or named) shot_list version, immutable, each shot with its `planned_shot_id` | B |
| `get_scene_shots` | `{project, scene_id}` | the CURRENT list: Theatre's records when authority = theatre, else the planned list; `{authority, shots, source}` | I, B |
| `find_reference_images` | `{project, filters}` | metadata + 15-minute URLs (what `images_api.py` returns) | the images route, server-side |

The mapping from a warehouse project id to its Metatron project record is the warehouse's private business (via
`source_ref` / project config); it is never a title match. If no stored link exists for a project, the tool returns
`not_linked` and the admin link tool (`link_metatron_project`, HTTP, lead/admin group only) records one. That tool is in
scope because the alternative is the title map this brief removes.

### 5.3 Scene environment (MCP + HTTP, read)

`get_scene_environment {project, scene_id}` -> `{status: approved|draft|not_found|unreachable, environment: {asset_id,
name, description, source: {dsql: ..., mongo: ...}}|null, label?: "DRAFT - not approved", reason?}`.
- DSQL says WHICH environment the scene uses; Metatron Mongo / breakdown store supply the description. Which DSQL
  relation holds "the scene's environment" (`sequences.location`, an `environments`-type asset linked through
  `asset_shot_links`, or the registry) is pinned by the data engineer in its slice; the tool's contract does not change.
- `unreachable` if EITHER backend fails; never a half answer labelled complete. `not_found` only when both backends
  answered and neither names one. The tool never composes an environment from anything else.

### 5.4 Sequence link (HTTP only, write; Theatre)

| Tool | Request | Response | Backends |
|---|---|---|---|
| `get_link_candidates` | `{project}` | the project's scenes (as `list_scenes`) | D |
| `record_sequence_link` | `{project, scene_id, sequence_name, decision: linked|declined, theatre_link_id}` | `{recorded: true, at}` | I (`link_events`), idempotent on `theatre_link_id` |

### 5.5 Shot seed and write-back (HTTP only; Theatre)

| Tool | Request | Response | Errors | Backends |
|---|---|---|---|---|
| `begin_scene_seed` | `{project, scene_id, seed_id (client uuid4)}` | `{status: seeded|already_seeded, seed: {seed_id, planned_version, at, by}, planned_shots}` | 404; 409 `authority_theatre_no_seed` (flipped by a projection, section 12.3) | B (planned list), I (`scene_authority`) |
| `project_scene_shots` | `{project, scene_id, sequence_name, generation: int, revision: uuid, shots: [{theatre_shot_id, name, order, start_frame, end_frame, frame_convention, planned_shot_id|null}], seed_id|null}` | `{status: accepted|duplicate|superseded|diverged, head: {generation, revision}, warehouse_version}` | 404; 400 validation | I |
| `get_scene_projection_state` | `{project, scene_id}` | `{authority, head: {generation, revision}|null}` | | I |
| `list_conflicts` | `{project, scene_id, status: open|all}` | `{conflicts: [{conflict_id, kind, detected_at, source, summary}], scanned_at}` | 503 | I (+ drift scan reads B, M) |
| `get_conflict` | `{conflict_id}` | conflict + the captured Imaginarium version (for "view the change") | 404 | I |
| `resolve_conflict` | `{conflict_id, resolution: keep_theatre, note?}` | `{resolved_at, by}` | 409 already resolved | I |

Theatre ids are accepted as keys: `theatre_shot_id` is the sidecar's `theatre:shot:id` uuid4 (`scene_data.py:998-1023`),
the warehouse never mints or rewrites it. `planned_shot_id` is the Metatron shot's stable id from the approved shot
list; the warehouse maps it privately to BOTH existing DSQL id schemes (legacy uuid5 of `"{pid}|shot|{shot_id}"`,
`rest_reads.py:81-85`; promoter uuid5 of `metatron:shot:<proj>/<uuid>`, `mapping.py:47-55`). Theatre stores neither DSQL
id. `start_frame` / `end_frame` are Theatre's own numbers with their convention named in `frame_convention` (e.g.
`"sequence-timeline, end inclusive"`); v1 stores them as-is and converts nothing (DSQL `cut_in`/`cut_out` are
inclusive/exclusive per `V0001:213`; any conversion waits for a DSQL projection, LD-13).

### 5.6 Plan store (MCP; replaces `MongoPlanStore`)

One tool per `PlanStore` protocol method (`plans.py:342-360`), so the agent host keeps the protocol and swaps the class:

| Tool | Request | Response |
|---|---|---|
| `plan_insert` | `{record}` (the `PlanRecord.to_doc` shape, `plans.py:315-325`) | `{ref}`; 409 if `ref` exists with different content, idempotent if identical |
| `plan_get` | `{ref}` | `{record}` or 404 |
| `plan_transition` | `{ref, expected_statuses, to, note, fields}` | `{changed: bool}` (CAS on status, as `plan_store_mongo.py:42-50`) |
| `plan_list_open` | `{conversation_id, agent}` | `{records}` |
| `plan_latest_built` | `{conversation_id, agent, stage_path}` | `{record}|null` |

Scope: every plan document carries `env` and `owner_sub`; reads return only the caller's own plans in the caller's
environment (Default (architect)). `actor` is filled from the token (fixes "actor null until /chat carries identity",
PLAN_MODE.md:66). `schema_version` stays the code's `PLAN_SCHEMA_VERSION = 2`.

### 5.7 Launcher sequence tools - PROVISIONAL, DISABLED

`create_sequence {project, code, name, scene_number?}` and `update_metatron_scene_record {project, scene_id, ...}`.
Built with tests; `provisional=True` in the registry; NOT registered on either surface unless the per-environment config
flag `provisional_tools_enabled` is true, which no environment sets. No launcher change. No contract published (brief
non-goal). The request/response shapes are deliberately left out of this document so nobody builds against them.

### 5.8 Batch writes (existing `Warehouse` methods)

The Metatron batch keeps calling `Warehouse` in-process for now (brief decision 11). Target state: the same methods
(`save_*`, `approve`, `mint_ids`, `resync`) as MCP tools for actor class `batch` only. Not in v1.

---

## 6. Reuse of the Store / Projection pattern

Reused as-is (sheet A s2):
- **Version rows + control doc + CAS** for Theatre's scene records: `theatre_scene_versions` (immutable,
  `_id = "<env>/<project>/<scene>/v000001"`) and `theatre_scene_heads` (control doc: `rev`, head generation and revision,
  projection marks). Duplicate `_id` = conflict, optimistic `rev`-guarded control-doc updates, no multi-document
  transactions (works on any Mongo).
- **Commit, then project, never raise after commit**: `project_scene_shots` commits the version; follow-on projections
  (`planned_to_final_changes`, later possibly `dsql_theatre_shots`) run after; a failure records `{ok:false}` and the
  call still returns `accepted` with `pending` listed. `pending()` / `resync` semantics are copied.
- **Monotonic marks**: a projection mark never moves backwards (`$lte` guarded upsert, `mongo/store.py:241-254`).
- **Conflict detection as a projection**: a new projection `theatre_authority_conflicts` that `follows` the head of
  `shot_list` and `scene_breakdown` in the breakdown store. When Metatron saves or approves for a scene whose authority
  is `theatre`, the save commits as always (a new version, never destroyed) and this projection writes a conflict
  record. It cannot fail the save (projection rule).

Not reused:
- The breakdown store's **kind vocabulary** (`metatron.vocab.ARTIFACT_KINDS`). Theatre shot records are not a Metatron
  artifact; adding a kind there would couple Theatre's write-back to the `metatron` package's validators and release.
  The Theatre store is a sibling class with the same contract tests (`warehouse/contract.py` checks adapted).
- `expected_head` CAS from the client. Theatre does not know warehouse versions; ordering comes from Theatre's own
  `generation` (section 12.2).
- DSQL promotion. v1 does not write DSQL.

Per-environment backend set: `build_registry(config) -> Mapping[env, Backends]`, called once in the app lifespan;
`Backends` is a frozen dataclass; the intelligence store instance is constructed with its `env` label baked in.

---

## 7. Catalog reads for the asset browser

### 7.1 Existence rule (slice 1)

Unchanged and client-side: the thin client keeps `Path(get_asset_path(...)).exists()` on the site's published root
(`fetch_assets.py:79-83`, `fetch_assets_for_type.py:75-77`). Reason: "is this file on T: at this site" is a fact about the
artist's site, which a service in AWS cannot see. The warehouse returns every catalog row it holds; the client filters
exactly as before.

### 7.2 Thumbnails (slice 1)

Unchanged: the browser reads `dir/DisplayName.png` beside the usda on `T:` (`STheatreAssetLibrary.cpp:524-526`). No C++
change. At a site without `T:` this needs the warehouse thumbnail (`versions.thumbnail_path` via `get_asset.thumbnail`)
and a C++ loader; that is the "browser without T:" slice, together with the list-rule change (section 1 item 7, LD-21).

### 7.3 Proving "the same assets as before the outage"

There is no recorded pre-outage list, so the proof is an equivalence, not a memory:
1. **Golden unit test**: the old algorithm (the body of `fetch_assets` over raw rows, kept verbatim as a test oracle) and
   the new path (`get_asset_catalog` grouping + thin-client shaping) run over the same fixture rows: duplicate type names
   (the two `Sequences`), legacy `meta` as a JSON string and as a dict, empty `code`, rows matching no taxonomy,
   categories of other projects. Same output, or the only differences are the documented duplicate-type fix (LD-22).
2. **Live equivalence report** (slice 1c, server-side script run by the backend engineer with the read role): for each
   active project, the old algorithm over the beta DSQL rows as the records API's `assets_core` alias defined them
   (its column list and any row filter must be read from that Lambda's source first) vs `get_asset_catalog`; differences
   listed by asset id. Pass = no asset the old path showed is missing.
3. **Independent oracle on site A**: list `T:/{proj}/publish/*/*/*/*.usda` that match the layout; every one with a
   catalog row must appear in the browser; the report lists `T:` assets without rows (they were never shown before
   either).
4. **Artist check**: the lead opens the browser for two projects with `/records` blocked at the client (theatre_py has no
   records code left after slice 1e, which is the block).

### 7.4 Membership in slice 1

Before the outage the records API had no authorizer, so every artist saw every project. Enforcing org membership on day
one could empty the browser for an artist whose Cognito sub is missing from beta's `users`/`org_members`. Default
(architect): catalog tools run in AUDIT mode in slice 1 (authenticated token from an allowed issuer required; membership
evaluated and would-be denials logged, not enforced), switched to ENFORCE per environment by config once the log shows
no active artist would be denied (LD-6).

---

## 8. Copy-on-add (generalising `ensure_dprim`)

Generalised from what actually runs: `ensure_dprim`'s LEGACY flat path (`ensure_dprim.py:152-163`, staged
`copytree` + `_publish_tmp_dir` single rename + `_verify_local_dependencies`). The content-addressed path
(`_ensure_content_addressed`, `utils/content_digest.py`) is dormant (`PREVIZ_VERSIONED_LAYOUT_ON = False`) but its
digest code is tested (golden vector shared with showsync) and showsync's store already implements content-addressed
`dprim` units (`store/records.py:39`, `worktree/publish.py:77`). Copy-on-add uses the digest code and the dprim unit
model; it does NOT depend on the previz switch.

### 8.1 Layout (one-way door, LD-8)

```
{RootPath}/{proj}/publish/{type}/{category}/{asset}/{hash16}/          the copy, byte-identical to the source files
{RootPath}/{proj}/publish/{type}/{category}/{asset}/{hash16}/theatre_catalog.json   record (deterministic content)
```
- `{hash16}` = first 16 hex of `content_digest.digest_of_entries` over the copied files (record file included).
- `theatre_catalog.json` = `{"format":1, "asset_id", "version_ids":[...], "env", "source_entries_digest"}` - no time, no
  user, so two sites copying the same version produce the same bytes and the same directory name.
- Why not the flat `{asset}/` the brief's path also allows: two sites adding different versions of one asset would
  produce one directory name holding two contents, and show-sync would silently swap one for the other under a
  placed prim. Content addressing makes that impossible (a different content is a different directory). It is also
  exactly the dprim unit's model, so show-sync needs a new kind, not a new mechanism.
- The internal layout under `{hash16}/` mirrors the source asset directory, so the asset's own relative references keep
  working. The entry file is `{hash16}/{asset}.usda` (the studio layout's interface file, `get_asset_path.py`).
- Reserved: a catalog category named `previz` or `dprims` is refused (it would collide with `_classify_publish`,
  `sync_deps.py:77`). `environments` is excluded from catalog copy in v1: an environment category is already a show-sync
  unit (`environment`, one name segment) and a catalog unit inside it would break show-sync's "one unit's directory is
  never a sub-path of another's" invariant (`records.py:35-37`). Environments keep `ensure_env_assembly` (LD-10).

### 8.2 The flow

1. **Plan** (Python, game thread, bounded): `assetlib.plan_catalog_copy(asset_id)` calls `get_asset` (one HTTPS call,
   bounded timeout), lists the source file set (NAS: a directory walk under the published root with
   `content_digest.is_excluded`; S3: the object list the warehouse returns), checks existing `{asset}/*/theatre_catalog.json`
   for the same `asset_id` + `version_ids` (hit = place immediately, no copy), and runs the **closure check**: every
   composition and asset dependency of the source (`UsdUtils.ComputeAllDependencies`, which includes texture/asset-valued
   attributes, unlike `GetCompositionAssetDependencies`) must resolve INSIDE the asset directory. A dependency outside
   it is refused in v1 with the list (LD-9). Returns a transfer plan `{plan_id, files:[{src, rel, size}], staging_dir}`.
2. **Transfer** (C++, worker thread): `FTheatreCatalogTransfer` copies (NAS via `IPlatformFile`) or downloads (S3 via
   `FHttpModule` to a file, presigned URLs) into `{asset}/.tmp.{pid}.{uuid8}/`, computing sha256 + size of the bytes AS
   WRITTEN. Progress (bytes, files) in atomics; a game-thread ticker (0.1 s) updates an `SNotificationItem` with a
   progress bar and Cancel. Cancel sets a flag; the worker stops between chunks and deletes the staging directory.
   Expired presigned URLs (403) pause the task; the ticker asks Python for fresh URLs (one bounded call) and resumes.
3. **Finalize** (Python, game thread, short): `assetlib.finalize_catalog_copy(plan_id, entries)` writes
   `theatre_catalog.json`, computes the digest from the C++ entries plus the record file (no re-hash of GBs on the game
   thread), checks the entries match the plan (paths, sizes), opens the entry layer and runs
   `_verify_local_dependencies` (every dependency inside the copy exists and opens), then one `os.replace` of the staging
   directory to `{hash16}/`. Lost race (the directory exists): success if its record matches, staging deleted - the
   `_publish_tmp_dir` rule. Never overwrites.
4. **Place** (C++ `AddAssetToStage`, unchanged transaction model): Python `add_asset` with the local entry path:
   `author_payload_checked(..., expect_relative=True)` (the guard raises on a silent cross-drive absolute fallback,
   `_payload_authoring.py:218-262`) and stamps on the slot prim, in the same layer as the payload:
   `theatre:catalog:assetId`, `theatre:catalog:versionIds` (JSON string), `theatre:catalog:contentHash`,
   `theatre:catalog:env`. Undo removes the placement; the copy stays (content-addressed, harmless, reused).
5. **Record** (async, best effort): `catalog_copy_events` gets `{asset_id, version_ids, hash16, actor}` through the
   outbox (section 12.4); the copy never waits for it.

Why this split (Default (architect)): bytes move on a C++ worker because UE's embedded Python shares the game thread's
GIL and a multi-GB copy there freezes the editor; planning and finalizing stay in Python because the USD checks,
digest recipe and payload guard already live there and are tested. The C++ task holds no USD and no policy. Tests run
the same plan/finalize with a pure-Python transfer that has the same interface.

Concurrency: same machine, two editors - staging + one rename, lost race = success. Two sites, same version - same
`{hash16}`, show-sync de-duplicates. Two sites, different versions - two directories, both valid, each prim records which
one it uses. Interrupted copy (editor killed) - staging directories older than 24 h are removed at the next plan for that
asset (Default (architect)).

`AssetId` in the browser: `FTheatreAsset` has no id field (`TheatreAssetDefinition.h:46-98`). The copy-on-add release
adds `AssetId` to the struct and to `fetch_assets`' JSON (older C++ ignores the extra key). Slice 1 keeps the exact keys.

### 8.3 Show-sync change - a new unit kind `catalog` (REVERSES doc 111 line ~369)

Doc 111 says published finished assets "stay absolute, out of scope". Copy-on-add makes them local, so they must sync,
or acceptance "opens at site B" fails (sheet B s0.3).
- showsync `store/records.py`: `UNIT_KINDS["catalog"] = 4` (`{type}/{category}/{asset}/{hash16}`), hash segment validated
  like `dprim` (`_DPRIM_HASH`), materialising to `publish/{type}/{category}/{asset}/{hash16}`.
- showsync `worktree/deps.py` `UNIT_CLASSES` gains `catalog`; `worktree/publish.py` and `writes/service.py` publish a
  catalog unit the way they publish a dprim (content-addressed, immutable, no lock needed: a name can only ever hold one
  content).
- theatre_py `utils/sync_deps.py` `_classify_publish`: `publish/{type}/{category}/{asset}/{hash16}/...` with category not
  in {`previz`, `dprims`} and type not `environments` -> `{"class": "catalog", "unit": f"{proj}/catalog/{type}/{category}/{asset}/{hash16}"}`.
- Open question for the slice, not for the lead: whether adding a unit kind needs a showsync store-format bump (doc 111
  :855). The slice answers it first; if it does, the bump ships in the same slice.

### 8.4 Blockout sweep moves to the same rule (REVERSES the documented absolute-`T:` ruling)

`plan_blockout_sweep` gains the copy plan for each target asset (and measures size from the local copy once copied);
`apply_blockout_sweep` applies only rows whose copy is finalized, authoring `expect_relative=True` into master
(`apply_blockout_sweep.py:259-268` today passes `False` on the reasoning "published = network store"). The literal is
still passed by the caller, never derived from volumes - only its value changes. CLAUDE.md's "Blockout Kit" section
("the ref a sweep authors when swapping to a published asset is absolute") is rewritten in the same change.
This authors USD, so it ships inside scene format 4 (section 10).

---

## 9. Link stamp - project id + scene id on master

Keys in master `customLayerData`, beside `theatre:sceneFormat` (Default (architect) names):
`theatre:warehouse:linkVersion = 1`, `theatre:warehouse:env`, `theatre:warehouse:projectId`,
`theatre:warehouse:sceneId`, `theatre:warehouse:linkState` (`linked` | `declined`), `theatre:warehouse:linkedBy`,
`theatre:warehouse:linkedAt`.

- **Its own stamp, not the scene format** (the previz `theatre:previz:layoutVersion` precedent, doc 105's "or the file
  type's own"). Reason: an older build ignores unknown `customLayerData` keys and `stamp_scene_format` preserves other
  keys, so an older build can neither misread nor damage it; absent = unlinked, a valid state, so there is nothing to
  upgrade. This lets linking ship as a theatre_py change plus a small UI, without waiting for format 4.
- The environment is stamped because ids are per environment (dev and beta DSQL hold different uuids). Every bridge
  refuses, loudly, when the stamp's env differs from the launcher-injected address's env.
- **Ask once, never guess**: on opening an unlinked sequence with the warehouse reachable and the sequence writable,
  Theatre shows the project's scenes (`get_link_candidates`) and "Not linked". The answer (including "declined") is
  stamped and recorded (`record_sequence_link`). A declined sequence is not asked again; relinking is a menu action.
  Nothing is pre-selected by name. Agents never link (the handler is `write-stage` + `THEATRE_AGENT_REFUSED`).
- `create_scene_stage` stamps a new sequence when the caller passes ids (New Stage dialog, when the launcher knows them).
- Who may link: whoever can write the sequence (show-sync lock rules apply) (Default (architect)).

---

## 10. Scene format 4 and the upgrader

### 10.1 Pick: bump the scene format to 4 (one-way door, LD-7)

Format 4 contains exactly: (a) catalog payloads are relative local copies with prim records (section 8), including the
blockout sweep; (b) the sidecar carries `theatre:sceneDataGeneration` (section 12.2).

Why the scene format and not a catalog-refs stamp: the stamp's protection only works on builds that know it. During a
rollout, an artist on an older build would keep authoring absolute `T:` payloads into a localised sequence and a
generation-less sidecar; site B then breaks silently. The format bump is the one mechanism older builds already honour
(newer-than-current opens read-only, `TheatreSceneFormat.cpp:717-823`). The cost is a Theatre release
(`CurrentVersion = 4`, uplugin `Version`, `THEATRE_BUILD_MIN = THEATRE_BUILD_MAX = 4`) - but copy progress/cancel and the
conflict UI need a Theatre release anyway, so the format rides it. theatre_py can carry format-4 code dormant at
`SCENE_FORMAT_VERSION = 3` until the release (the `c1_enable_format3.py` precedent: `ActiveVersion()` = min of both).

### 10.2 Step 3 -> 4 in `stagelib.upgrade_scene_format`

Added as a third hard-wired step (`if previous < 4 <= target`), reusing the existing machinery (preflight before any
write, backups under `{seq}/.theatre_backup/<UTC>/`, master stamped LAST so a crash re-runs). Its work is delegated to a
new re-runnable handler `stagelib.localize_catalog_assets` (`write-stage`, `THEATRE_AGENT_REFUSED`), because a format-4
sequence must be able to localise more later.

1. **Inventory** (preflight, no writes): every payload/reference arc in master and every shot layer (the
   `sync_deps.compute` layer walk) whose asset path is under the published store and matches the catalog layout
   (not `dprims`, `previz`, `environments`).
2. **Copy phase** (no USD writes): for each distinct source directory, the section 8 plan/transfer/finalize with
   progress and Cancel. Cancel = the upgrade stops before any USD write; finished copies stay (harmless).
   **Source unreachable** (`T:` down, or a site without `T:`): that source is skipped, not fatal.
3. **Ids**: `resolve_catalog_paths` if the warehouse is reachable; an id is recorded only for a unique match; otherwise
   the prim gets `theatre:catalog:sourcePath` only and is listed as "unlinked copy".
4. **Rewrite phase** (fast, synchronous): back up every layer it will touch; replace each arc with the relative path to
   the local entry (same target prim path, `replace_payload_checked(..., expect_relative=True)`, which restores on
   failure); stamp the prim records.
5. **Self-verification** (the 1->2 precedent): compose every shot view and the scene view before and after, in memory;
   for each rewritten prim compare its descendant prim paths and types, its world bounds at the shot's first frame, and
   its composed transform; per copy, the file entries equal the source entries. Any mismatch: put that prim's original
   arc back and list it. Save only when the rest agree.
6. Stamp sidecar `theatre:sceneDataGeneration = 0` if absent, then master `theatre:sceneFormat = 4`.
7. Returns the existing fields plus `localized`, `left_absolute: [{prim, source, reason: unreachable|outward_dependency|
   ambiguous_id|verify_mismatch}]`. A non-empty `left_absolute` raises the persistent warning "N catalog assets still
   point at T: and will not open at another site - run Localise again where T: is reachable", the 1->2 "animated prims
   left as they are and listed" precedent. The sequence still reaches format 4: a network outage must not leave a
   sequence unwritable.

### 10.3 Old-format fixture tests (same slice as the bump)

`tests/test_upgrade_scene_format_4.py`, a synthetic format-3 sequence built by the real pipeline (like `sq77`/`sq78`)
with a fake published root in tmp (`PROJECTS_ROOT_DIR` pointed at it) holding: a clean catalog asset; one with an
outward texture dependency; one whose category is ambiguous for `resolve_catalog_paths` (fake warehouse).
Tests: the clean asset is localised and composes identically in every view; the outward one is left absolute and
listed; the backup holds the originals; a second run is `already` and changes no byte; a crash before the master stamp
re-runs into the same result; an unreachable source leaves the prim absolute, listed, format 4 stamped; a format-5
sequence is refused with nothing written; **site B**: copy the project folder (only `{RootPath}/{proj}`) to a second tmp
root with no fake `T:`, open the scene view, every localised prim composes with its geometry.

---

## 11. Authority

Stored in the intelligence store, `scene_authority`, one document per (`env`, `project`, `scene_id`):
`{authority: imaginarium|theatre, flipped_at, flipped_by, flip_reason: seed|first_projection, seed: {seed_id,
planned_version, planned_shot_list_hash}, enforcement: "warn"}` (LD-13; the DSQL alternative is in section 20).
- Absent document = `imaginarium`.
- The flip is one conditional single-document write (`authority != theatre` -> `theatre`): concurrent seeds, one wins;
  the loser gets `already_seeded` with the winner's seed.
- `enforcement: "warn"` is the brief's "one switch": the warehouse write paths for Metatron (`save_shot_list`,
  `approve`) read it; at `warn` they commit and record a conflict; a future `refuse` would reject. Imaginarium's own
  direct writes are outside this switch until its owners adopt it.
- Reverting a flip is an admin tool (`set_scene_authority`, HTTP, admin group), recorded; not in v1's Theatre UI.

---

## 12. Shots: seed, write-back, outbox, conflicts

### 12.1 First seed

On the first Shot Design entry of a LINKED sequence whose authority is `imaginarium` (Theatre asks
`get_scene_projection_state`, bounded): `begin_scene_seed` with a client-minted `seed_id`; the warehouse flips authority
and returns the planned shots; theatre_py creates the shots (each gets its `theatre:shot:id` uuid4 as today, plus
`theatre:shot:plannedId`, a new sidecar attribute in format 4) and saves; the normal write-back then projects them with
`seed_id`. If Theatre fails after the flip, re-entering repeats `begin_scene_seed` with the same `seed_id`, which returns
the same seed (idempotent); Theatre creates only shots whose `plannedId` it does not already hold. After the first seed
the warehouse never writes shots into the sequence (brief decision 6).

Additional trigger, Default (architect): the first `project_scene_shots` for a linked scene still in `imaginarium`
flips it with `flip_reason: first_projection` - Theatre work has started even without a seed (LD-14).

### 12.2 Ordering: the sidecar generation

`theatre:sceneDataGeneration` (int, sidecar `customLayerData`, format 4): set to previous + 1 by every sidecar write
(`utils/scene_data.write_shot_record(s)`, the save-through writer that also catches agent/Python writes such as
`register_camera_take`). Under show-sync's single-writer lock, generation strictly increases along a sequence's history
across machines (the next writer fetches the previous writer's file first).

Warehouse rule in `project_scene_shots`:
- `generation > head.generation` -> new version, becomes head (`accepted`).
- same generation and revision -> `duplicate` (no-op).
- `generation < head.generation` -> stored as a version, not head (`superseded`) - a late outbox from an offline machine.
- same generation, different revision -> stored, not head, conflict `theatre_divergence` (`diverged`) - two writers
  forked without a lock.

### 12.3 Hook points and the outbox

- **Snapshot (Python, inside the sidecar writer, after the USD write succeeds)**: write the scene's full shot state to
  the outbox file, atomically (temp + `os.replace`). Microseconds; no network; a failure to write the outbox is logged
  as an error and never fails the save (USD is already committed).
- **Outbox location** (Default (architect)): per machine and user, outside every synced unit:
  `%LOCALAPPDATA%\MihiraVisualLabs\Theatre\warehouse_outbox\{env}\{project_id}\{scene_id}.json`. One file per scene
  holding the LATEST state (coalescing by construction).
- **Drain (C++, `FTheatreWarehouseOutbox`, game-thread ticker + async `FHttpModule` requests)**: the plugin's first
  non-local HTTP client, following the chat request pattern (`TheatreAgentChatShared.h:81-91`). The token comes from
  Python `assetlib._auth.get_id_token` (cached; a refresh is a bounded call). Retry: exponential backoff from 5 s,
  doubling, capped at 5 min, with jitter, for as long as the editor runs; immediate attempt on editor start, on sequence
  open and after each save. On `accepted`/`duplicate`/`superseded`/`diverged` the file is deleted if unchanged since it
  was sent (compare its revision); on 4xx other than 401/409 it is moved to `failed/` and shown once in the log and the
  timeline status; 401 waits for a fresh token.
- **Self-healing from USD**: on sequence open, Theatre asks `get_scene_projection_state` (async); if the warehouse head
  generation is below the sidecar's, it enqueues the current state. A dead machine's lost outbox is therefore repaired
  by the next machine that opens the sequence - because the projection is state, not a stream of events.
- Unlinked or declined sequences write no outbox.
- Brief acceptance "a timeline save with the warehouse unreachable succeeds; the change arrives once reachable" is this
  path.

Hook choice: the Python sidecar writer rather than C++ `SaveShot` (`TheatreSceneDataSave.cpp:999`) or
`ApplySceneDraftToSceneData` (`TheatreTimeline.cpp:2478`), because it is the single place every shot-record write passes
through, including add/duplicate/delete/rename and Python-originated writes (sheet B s9). Default (architect).

### 12.4 Conflicts

Detection:
- **Warehouse-path writes** (Metatron save/approve for a theatre-authority scene): the `theatre_authority_conflicts`
  projection (section 6). Version kept by the breakdown store as always.
- **Drift scan** for writes that bypass the warehouse: `list_conflicts` compares, for a theatre-authority scene, the
  newest legacy `artifacts` shot data and the breakdown store head against the `planned_shot_list_hash` recorded at
  seed; a difference is captured (the found state stored in `conflicts.captured`) and recorded once. Run on
  `list_conflicts` and at most once per scene per 10 minutes (Default (architect)).
- **Theatre divergence** (section 12.2).

Theatre UI (C++, Theatre release):
- **On sequence open**: async `list_conflicts`; open conflicts shown as a non-modal banner on the timeline with
  "View the change" (`get_conflict`) and "Keep Theatre's" (`resolve_conflict`, recorded with who and when).
- **Before a timeline save**: uses the cached list only. If it holds conflicts not yet shown in this session, a dialog
  offers "Keep Theatre's" (saves and resolves) / "View the change" (saves after viewing) - the save proceeds either way;
  the network is never consulted. Unknown (warehouse unreachable) shows nothing.

---

## 13. Agent side (theatre-agents/mihira_agents)

| Remove | Replace with |
|---|---|
| `sources/tools.py`, `sources/image_tools.py`, `sources/_siblings.py` (sys.path hack), `server/app.py` `mongo_script_lookups` / `image_lookups` | the same tool names as thin MCP client tools against the warehouse (section 5.2), project id from `resolve_project(MVL_PROJECT)`, scene id from the sequence link stamp (read via Theatre MCP `querylib.get_sequence_link`); unlinked = the agent says so and asks the user to link in Theatre; never `scene_from_stage` |
| `core/plan_store_mongo.py`, `MIHIRA_MONGO_URL`/`MIHIRA_MONGO_DB` (`config.py:71-72`), server start refusal on Mongo | `core/plan_store_warehouse.py` NEW implementing `PlanStore` over the plan tools; `MemoryPlanStore` stays for tests; existing local Docker Mongo plans are not migrated (LD-19) |
| `IMAGINARIUM_EMAIL`/`IMAGINARIUM_PASSWORD`, `DEFAULT_CLIENT_ID`, `DEFAULT_REGION`, `METATRON_MONGO_*`, `METATRON_TITLE_MAP`, `IMAGINARIUM_IMAGES_URL`, `IMAGINARIUM_PROJECT_ID` reads in the host | nothing; server-side only |
| host-wide `THEATRE_PROJ_NAME` keying of lookups | per-request ids |

Token pass-through: the editor attaches `Authorization: Bearer <IdToken>` to every `/chat` POST
(`TheatreAgentChatShared::CreateChatRequest`, the one place all three chat panels share). The token is minted with at
least 15 minutes of life left (forcing a refresh otherwise), so a 600 s turn does not expire mid-turn. The agent host
reads it per request, puts it in the turn's `RunContext` (filling `user_id` from `sub`), uses it as the bearer on every
warehouse MCP call in that turn, never stores or logs it, and drops it when the turn ends. A 401 from the warehouse is a
tool error "sign-in expired - send again". `/chat` without a token still works for Theatre-only tools; warehouse tools
then return "not signed in".

Headless batch (Metatron "Generate all"): keeps its current in-process `open_warehouse()` and environment config for now
(brief decision 11), records `actor_class = "batch"` (already a field), and must run only on pipeline-owned hosts (ECS
task or a build machine), never an artist machine (LD-17). Target state: the same `Warehouse` methods as batch-only MCP
tools with a machine token.

---

## 14. Theatre side: theatre_py thin client

- `assetlib/_warehouse.py` NEW (non-dispatchable): `call(group, tool, body) -> dict`. Address from `MVL_WAREHOUSE_URL`
  (required; missing = `WarehouseConfigError` naming the variable, never a default). Token from `_auth.get_id_token`.
  `requests` with `timeout=(5, 20)` for catalog calls and `(5, 10)` otherwise, no automatic retries on the game thread,
  HTTPS only (an `http://` address is refused unless the host is `127.0.0.1`, for the local test server). Errors raise
  `WarehouseError(code, message)`; the dispatcher's caller sees one log line at error level naming the tool, the
  address host and the reason.
- `_auth.py`: the literal Cognito defaults go (`REGION`, `CLIENT_ID`); both come from `MVL_COGNITO_REGION` /
  `MVL_COGNITO_CLIENT_ID`, injected by the launcher (missing = `AuthError`). The token POST gets `timeout=(5, 10)` (today
  none, `_auth.py:173`). `_records._auth_header`'s "swallow AuthError and call unauthenticated" behaviour is gone with
  `_records.py`.
- `fetch_assets`, `fetch_assets_for_type`, `fetch_categories_for_type`, `fetch_asset_categories`, `fetch_types`,
  `fetch_project` keep their exact return shapes (sheet B s1), rebuilt on `get_asset_catalog` (one call; a 60 s
  in-process cache shared by the New Stage dialog's two calls; Refresh bypasses it). `get_asset_path`,
  `get_type_for_asset` unchanged. `fetch_from_api` deleted (slice 0). All get `THEATRE_MUTATION_SCOPE = "read"`.
- Synchronous on the game thread as today (accepted for now per the 2026-11-23 checkpoint context), now one call
  instead of >= 5 sequential paged GETs, bounded at 25 s worst case per call.
- Loud failure in slice 1 = the Output Log error plus an empty browser (C++ unchanged). An in-browser banner is a small
  C++ follow-up in the Theatre release.

---

## 15. Configuration

On artist machines (launcher-injected, nothing else):
- `MVL_WAREHOUSE_URL` = `https://<host>/v1/<env>` - the ONE warehouse address, environment included. Read by theatre_py
  and the agent host. Missing = loud failure.
- `MVL_COGNITO_REGION`, `MVL_COGNITO_CLIENT_ID` - identity settings the launcher already owns; not data endpoints
  (Default (architect): this is how brief acceptance "no Cognito client ids in theatre_py" is met without an identity
  overhaul, LD-4).
- Unchanged: `MVL_PROJECT`, `PROJECTS_ROOT_DIR`, show-sync variables.

Server-side: `warehouse-config.json` in SSM (section 3.1); secrets as SSM SecureString (Metatron Mongo URIs at the
existing `/imaginarium/metatron/mongo-uri/<env>`, intelligence URI at `/mihira/warehouse/intelligence-mongo-uri`); DSQL
through the task role (no secret). The three env-var families (`WAREHOUSE_MONGO_*`, `METATRON_MONGO_*`,
`MIHIRA_MONGO_*`) and both silent DB-name defaults are removed from the service path (`open_warehouse` stays for the
batch CLI until LD-17 moves it).

---

## 16. Hosting options

| | A. ECS Fargate (recommended) | B. Lambda + API Gateway HTTP API | C. On-prem Windows host (beside the show-sync write service) |
|---|---|---|---|
| Fit | Long-lived process: JWKS cache, Mongo pools, startup checks run once | Per-container startup checks and JWKS; Mongo connections per container (Atlas connection limits) | Long-lived |
| MCP | Stateless streamable HTTP works behind an ALB | Stateless + JSON responses only (settings exist); needs an ASGI adapter (new dependency); no streaming; 30 s integration limit (fine: copies are client-side) | Works |
| Atlas reach | NAT gateway with an Elastic IP on the Atlas access list (Metatron already reaches Atlas by IP, `metatron-infra-stack.ts:103-104`) | Must be in a VPC with NAT anyway (non-VPC Lambda egress IPs are not fixed), so no saving there | Studio IP on the access list |
| DSQL | Task role, per-cluster assume-role (supported by `connect.py`) | Same | Needs long-lived AWS credentials or IAM Roles Anywhere on a studio box - a privileged identity on-prem |
| TLS address | ALB needs an ACM certificate on a domain the lead owns; without one, put API Gateway (VPC link) in front to get an https host | https host out of the box | Studio CA / internal DNS; unreachable from another site without VPN |
| Could see `T:` | No | No | Yes (could own existence and thumbnails) |
| Rough cost | ~1 task 0.5 vCPU/1 GB + ALB + NAT: tens of USD per month | lowest compute; NAT still needed | hardware/IT time |
| Precedent | Metatron bulk-gen runs on ECS | Imaginarium API is Lambda | showsync write service (doc 127, not yet deployed) |

Recommended default: **A**, in the account and region holding the dev/beta DSQL clusters (research says us-east-1,
`envs.json`), one service, two tasks minimum once prod is attached. For slice 1, one task with dev+beta only and the
prod issuer row ABSENT (prod refused by construction). If the lead has no domain ready, API Gateway HTTP API with a VPC
link in front gives an https host immediately; the address is launcher-injected, so moving to the pipeline domain later
is a launcher config change (two-way door). Plus a **staging deployment** of the same image with ONLY the dev
environment and its own intelligence database, so service changes are not first tested in the deployment holding prod
credentials (LD-16).

---

## 17. Migration order

1. Close the agent hole (`fetch_from_api` deleted, `ensure_dprim` refused for agents) and bound the token POST. No
   warehouse needed.
2. Restore the asset browser: pin the live beta catalog schema + read role + `schema_version`; service core with the
   env middleware and negative tests; catalog tools + equivalence; minimal deployment (dev/beta); theatre_py thin client;
   launcher injects the address.
3. Agent reads behind the warehouse (scene/script reads, images), token pass-through from the editor, project id by
   code, scene id by link stamp (link stamp + link UI land here, theatre_py + a Theatre build).
4. Intelligence store on Atlas; plan store behind the warehouse; `MongoPlanStore` removed.
5. `get_scene_environment` and the set-design "build my environment" path.
6. Prod attached to the deployment (prod issuer row, prod DSQL read role, prod schema_version), negative tests re-run live.
7. Catalog census (location columns, outward dependencies, reserved names, S3 presence) -> `get_asset` location.
8. Copy-on-add engine (theatre_py), C++ transfer + progress + cancel, show-sync `catalog` unit.
9. Scene format 4 release: catalog localisation + sidecar generation + blockout sweep rule + upgrader + fixtures; flip.
10. Write-back: authority, seed, projection, outbox drain, conflicts UI (needs 9 for the generation).
11. Browser without `T:` (list rule + thumbnails from the warehouse) - needs LD-21.
12. Launcher sequence tools (provisional, disabled).
13. Final sweep: acceptance greps, delete `rest_reads.py` from the host path, docs (CLAUDE.md sections rewritten).

---

## 18. One-way doors

1. **Issuer -> environment table semantics** (auth model): which tokens reach prod. Mitigated by startup validation and
   the negative-test list; changing it later is cheap in code but a mistake reaches prod.
2. **Local catalog copy layout** `publish/{type}/{category}/{asset}/{hash16}/` and the record file format: every
   localised sequence references it, and show-sync stores it.
3. **Prim record attribute names** (`theatre:catalog:*`) and RELATIVE catalog payloads: authored into every scene.
4. **Scene format 4 contents** (catalog localisation, sidecar generation, `theatre:shot:plannedId`): older builds open
   format-4 sequences read-only from then on.
5. **Link stamp keys**, including the environment in the stamp.
6. **Generation semantics** (monotonic per sequence history) - the warehouse orders all Theatre write-backs by it.
7. **show-sync `catalog` unit kind** - store contents at every site.
8. **Theatre shot ids as warehouse keys** - already built and one-way (sheet B s0.1); this design only accepts them.
9. **Intelligence store pooled on the prod Atlas cluster with an `env` label** - dev/beta records live beside prod
   (brief decision 10); un-pooling later is a data migration.
10. **Authority flip semantics** (who flips, when, recorded) - once Theatre is the truth for a scene, going back is an
    admin act.
11. **HTTP tool paths `/v1/...`** once a Theatre release calls them; changes after that need `/v2` alongside.

---

## 19. Risks

- One service holds read access to all three environments and write access to the pooled store: a bug in the
  middleware reaches prod. Mitigations: section 3.3, the staging deployment, read-only DSQL in v1.
- Copy-on-add multiplies local disk use (every artist holds every asset their sequences use). Not sized; the census
  slice reports total bytes per project.
- The closure rule (refuse outward dependencies) may refuse many assets if shared material libraries exist; the census
  measures it before the rule ships.
- Drift-scan conflicts are best-effort (section 1 item 5).
- `versions.path` / `nas_path` semantics and S3 presence are unverified; `get_asset` location is blocked on the census.
- The `metatron` sibling package is unpublished; the service image must vendor it.

---

## 20. Lead decisions (numbered, each with my recommended default)

**Lead answers 2026-11-25 (values given by the lead in chat):**
- DSQL beta = `mbty7nn7hi567hhu4j4vijvxbu.dsql.us-east-1.on.aws`; dev = `2ntxy5val7gdkoqfcxob6q5dx4.dsql.us-east-1.on.aws`.
  Lead creates `warehouse_schema_version`; main agent supplies the `warehouse_reader` recipe.
- Dev/beta Cognito user pool = `ap-south-2_VjrtysHOV` (confirms section 3.4 row 1). Still open: launcher app client id
  (research: `5fdb1egc61fc3c2867ah4mmkm7`), prod pool id + region, prod app client id.
- Hosting (decision 2): lead asked what "pipeline-owned domain" means and what is hosted; answered in chat, not yet ruled.
- Lead: offer ALL THREE environments at launch (reverses "prod at slice 5"; v1 is read-only). Prod DSQL =
  `i5t5nlipwztz5fp2zwvhubpwry.dsql.ap-south-1.on.aws`, in ANOTHER AWS account `587769523443` (dev/beta:
  `143765648353`, us-east-1). Prod reader role = `arn:aws:iam::587769523443:role/warehouse-dsql-reader`
  (cross-account; policy/trust files in `C:\dev\python\rnd\warehouse\*-prod.json`). This reopens decision 2: the
  service holding prod access should live in the PROD account, near prod (ap-south-1), reaching dev/beta by
  cross-account role (main agent's recommendation, not ruled). Then (same day) main agent recommended TWO hosts, same
  image (prod host: prod account / ap-south-1 / prod pool / prod DSQL only; non-prod host: dev/beta account /
  us-east-1 / dev+beta pool / dev+beta DSQL). Reverses the brief's one-deployment ruling.
  **RULED 2026-11-25 (lead): "two hosts. i'll concede there".** Prod host = prod account 587769523443, ap-south-1,
  config rows: prod only. Non-prod host = account 143765648353, us-east-1, config rows: dev + beta. Same image. The
  non-prod host is the staging deployment (decision 16). Launcher picks the host address by environment.
- Lead 2026-11-25: artists HAVE accounts in `imaginarium-prod`.
- **RULED 2026-11-25 (lead): "fine, let's go with the id."** Every warehouse tool names a project by `project_id`
  (uuid). The code is accepted ONLY by `resolve_project`. The launcher resolves the code once and injects
  `MVL_PROJECT_ID`. Contract: doc 134.
- Lead 2026-11-25: environment = a launcher SETTING "like the update channel", a three-way switch (dev / beta / prod).
  Main agent's conditions (not ruled): switching signs the artist out (different pool), and the launcher shows the
  current environment whenever it is not prod.
- Prod Cognito pool (lead): `ap-south-1_axoAiJkBh` ("imaginarium-prod",
  `arn:aws:cognito-idp:ap-south-1:587769523443:userpool/ap-south-1_axoAiJkBh`). Prod launcher app client (lead,
  2026-11-25, public / no secret, `mvl-launcher`): `26naic77omaj6q778bh42legto`. Dev/beta launcher app client
  (lead, same day, in `ap-south-2_VjrtysHOV`): `lm59vqio77jhp9k4t9437kghs` (replaces the launcher's use of
  Imaginarium's `5fdb1egc61fc3c2867ah4mmkm7`; artists sign in again once on switch). Both clients were made in the
  console, outside ImaginariumCDK: move into the warehouse's own CDK stack when it exists.

  Per-environment table (complete 2026-11-25):
  | env | Cognito pool (region) | launcher client | DSQL endpoint | account |
  |---|---|---|---|---|
  | dev | `ap-south-2_VjrtysHOV` | `lm59vqio77jhp9k4t9437kghs` | `2ntxy5val7gdkoqfcxob6q5dx4.dsql.us-east-1.on.aws` | 143765648353 |
  | beta | `ap-south-2_VjrtysHOV` | `lm59vqio77jhp9k4t9437kghs` | `mbty7nn7hi567hhu4j4vijvxbu.dsql.us-east-1.on.aws` | 143765648353 |
  | prod | `ap-south-1_axoAiJkBh` | `26naic77omaj6q778bh42legto` | `i5t5nlipwztz5fp2zwvhubpwry.dsql.ap-south-1.on.aws` | 587769523443 |
- Lead: "the launcher doesn't sign people in to prod; we need to build that in." Verified in
  `mvl_launcher/src/mvl_launcher`: NO environment concept at all. `services/auth_service.py:24-25` USER_PASSWORD_AUTH
  against `ap-south-2` / client `5fdb1egc61fc3c2867ah4mmkm7` (confirms the dev/beta launcher client);
  `services/catalog_service.py:39` hardcodes `imaginarium-api-beta`; `services/code_resolver.py:46` still reads the
  `/records` API (`v5djr21csh .../beta`) - the launcher is a second records-API client the slice 0 cleanup did not cover.

1. **Stopgap**: ask the records API owners to re-add the three tables while slice 1 lands? Default: yes, ask; it is
   independent and does not change this design.
   **RULED 2026-11-25 (lead): "no stopgap. i want records gone. from step 0"** = DECLINED. Slice 0 removes every
   `/records` read and write from theatre_py (doc 133 slice 0); the browser stays empty until slice 1e.
2. **Hosting**: AWS account, region, platform. Default: ECS Fargate, dev/beta account, us-east-1, API Gateway in front
   until a pipeline domain exists. Blocks slice 1d.
3. **Prod token on a non-prod address**: refuse (default) or serve prod ("ignored", the brief's text).
4. **Cognito values** (section 3.4) and launcher injection of `MVL_WAREHOUSE_URL`, `MVL_COGNITO_REGION`,
   `MVL_COGNITO_CLIENT_ID`. Default: launcher injects all three. Blocks slice 1e.
5. **DSQL for slice 1**: which cluster serves beta; create `warehouse_reader` (SELECT only) and `warehouse_schema_version`
   (version 1) in dev and beta. Default: as stated. Blocks slice 1a.
6. **Membership on catalog reads**: audit first, enforce per environment after the log is clean (default) vs enforce now.
7. **Scene format 4** for catalog localisation + generation (default) vs a separate catalog stamp. One-way door.
8. **Copy layout**: content-addressed `{asset}/{hash16}/` (default) vs flat `{asset}/`. One-way door.
9. **Catalog assets with dependencies outside their directory**: refuse on add, listed (default for v1) vs copy the
   closure as extra units. Decide after the census.
10. **Environments** excluded from catalog copy in v1, keeping the environment unit (default).
11. **show-sync `catalog` unit kind**, reversing doc 111's "finished assets stay absolute". Default: approve.
    **RULED 2026-11-26 (lead): approved.** Same message: (a) "all scenes always need to have relative paths; this is to
    ensure forward compatibility when we become multisite with s3 support" (= decision 7's relative rule, for every
    scene); (b) "the latest available version gets copied; if the asset has an update the user gets a ping saying that
    hey, asset x has an update when the scene loads up again". Main agent's reading: "latest" = what the published
    interface layer resolves to (not max vNNN per department); the copy records its source version; the ping is a
    notice, accepting = new `{hash16}` copy + repoint under the scene lock, old copy kept.
    **Census finding 2026-11-26 (main agent, read-only): 235 of 236 gen63 assets on T: carry absolute drive paths inside
    their own layers** (e.g. hamtre: geo payload `@J:/gen63/publish/.../geo/v007/hamtre_geo_v007.usdc@`, outside the
    T: asset dir; 18 textures in `J:/gen63/work/.../lookdev/<artist>/houdini/tex/`). A copied asset would still read J:,
    so (a) needs the asset PUBLISHER to write relative, self-contained assets; until republished, decision 9's default
    (refuse + list on add) applies. Not ruled yet: lead asked.
    **RULED 2026-12-03 (lead): "leave those gen63 assets alone; they are what they are and shouldn't be touched. I will
    probably retire them at some point."** My reading: the existing gen63 assets are frozen legacy, never republished,
    rewritten or "fixed" by any tool or agent. They keep working as today (placed straight from T: by absolute path);
    copy-on-add never applies to them: it refuses them with the list (decision 9's default, now permanent for them),
    never a fallback that copies an asset still reading J:. The relative-paths rule binds NEW publishes only. Still open:
    who makes the publisher write relative, self-contained assets for new publishes.
12. **Blockout sweep authors relative local copies**, reversing the documented absolute-`T:` rule. Default: approve
    (brief decision 3 implies it; it is not marked as a lead line).
13. **Where authority, conflicts and Theatre shot records live**: intelligence Mongo, no DSQL writes in v1 (default) vs a
    DSQL migration (`scene_authority` table, Theatre rows in `shots` with an origin column). Default keeps Imaginarium's
    `shots` free of duplicates and away from the legacy reconcile.
    **RULED 2026-11-25 (lead): "fine with no SQL writes for now, but we defo need the reads. and not through the
    godforsaken records API."** = the default: no DSQL writes in v1; every DSQL read is the warehouse's own read-only
    role, never `/records`.
14. **Flip trigger** also on the first projection of an unseeded linked scene (default yes).
15. **Interim of the Imaginarium side**: accept that Imaginarium writes bypassing the warehouse are caught only by a
    drift scan (default) - or get the owners to route Metatron-shaped writes through the warehouse.
16. **Staging deployment** (dev-only, own intelligence DB) alongside the one production deployment. Default: yes.
17. **Batch identity**: keep in-process `open_warehouse` on pipeline hosts only, actor class `batch` (default);
    later the machine client against batch-only tools. Confirm where batch runs today.
18. **Intelligence Atlas**: provision database `mihira` on the prod cluster, a warehouse-only database user, backups.
    Default as brief decision 10. Blocks the plan-store slice.
19. **Existing local plan documents** are not migrated at cutover (default).
20. **Conflict prompt before save**: cached, non-blocking, shown once per new conflict (default).
21. **Browser list rule after copy-on-add**: "has a location this site can copy from" replaces "file exists on T:";
    thumbnails from the warehouse. Changes the visible list; needs the lead's acceptance at that slice.
22. **Duplicate type names**: the warehouse resolves types correctly, so the browser may show assets the old last-wins
    bug hid (no asset lost). Default: accept.
23. **Who may link / resolve conflicts**: whoever can write the sequence (default).
24. **S3**: v1 implements the NAS location only; S3 when the first S3-only catalog asset exists (default).

---

## 21. Assumptions (architect defaults, two-way doors)

- Config in SSM `/mihira/warehouse/config`; secrets at the paths in section 15.
- Error envelope and status codes (section 2.1); `not found` and `not yours` are one answer.
- Timeouts: catalog `(5, 20)` s, other calls `(5, 10)` s, token POST `(5, 10)` s; no retries on the game thread.
- 60 s thin-client catalog cache; Refresh bypasses it.
- Outbox path, backoff (5 s doubling to 5 min, jitter), staging cleanup after 24 h, drift scan at most every 10 min per
  scene, token minted with >= 15 min left.
- Schema mismatch in any environment stops the whole service (brief's literal rule); alternative is per-environment
  disable.
- `X-Mihira-Agent` header for agent attribution.
- Plan reads scoped to the caller's own `sub` and environment.
- `theatre_catalog.json` record inside the content-addressed directory, deterministic content only.
- Stamp and attribute key names in sections 8, 9, 12.
- `link_metatron_project` admin tool exists because there is no stored project mapping (UNVERIFIED; if one exists in
  `projects.config` or `source_ref`, the tool is unnecessary).
- The scene's environment relation in DSQL is pinned by the data engineer; the `get_scene_environment` contract does
  not depend on which.
- Interrupted outbox send and duplicate delivery are both safe (state projection, generation ordering).

## 22. Unverified facts this design leans on (each has a slice step that settles it)

- Live DSQL catalog columns per cluster and the records API's `assets_core` row set (slice 1a).
- Which DSQL cluster beta uses (slice 1a, lead).
- `versions.path` vs `nas_path` meaning; S3 presence; outward dependency counts (census slice).
- Whether adding a showsync unit kind needs a store-format bump (show-sync slice).
- Whether `FJsonObjectConverter` ignores the extra `AssetId` key in older builds (copy-on-add slice; if not, the key
  ships only with the C++ change).
- The prod Cognito pool and region (section 3.4).
- Whether an older build preserves unknown master `customLayerData` keys on every save path (link-stamp slice test).
