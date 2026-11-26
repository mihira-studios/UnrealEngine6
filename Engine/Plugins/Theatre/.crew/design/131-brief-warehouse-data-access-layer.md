# Brief 131: Warehouse as the single data access layer

Status: BRIEF (ideation converged 2026-11-25 with the lead). Supersedes the open recommendation in
`.crew/CHECKPOINT-2026-11-23-asset-reads-and-identity.md`. Outage context: Claude Doc "Asset library outage -
records API tables removed" (2026-11-24).

Every "lead:" line below is a ruling the lead gave in the 2026-11-25 ideation session. Anything not marked as a
lead ruling is a default chosen by the main agent (two-way door) and may be changed.

## Problem
- The asset browser has been empty for every artist since 2026-11-23: theatre_py (`assetlib/_records.py`)
  hardcodes the beta generic `/records` API (`v5djr21csh.../beta/records`) and its table names; a server-side
  allow-list change dropped `asset_types`, `asset_categories`, `assets_core`.
- The agents (`C:\dev\python\theatre-agents`) reach databases directly:
  - `mihira_agents/sources/*` -> `warehouse.mongo.metatron_reads.MetatronMongo` reads the legacy Metatron
    service's raw Mongo collections (`projects`, `artifacts`), bypassing the `Warehouse` API.
    `METATRON_MONGO_URI`, `METATRON_TITLE_MAP` (name-matching Theatre projects to Metatron titles),
    `DEFAULT_DB = "metatron-dev"` (silent env default).
  - `core/plan_store_mongo.py` (`MongoPlanStore`, `MIHIRA_MONGO_URL`): plan-mode proposals in a local Docker Mongo
    (`mihira_agents/deploy/mongo`, database `mihira`, collection `plans`).
  - `warehouse/imaginarium/rest_reads.py`: hardcoded Cognito client id / region + shared service login
    (`IMAGINARIUM_EMAIL` / `IMAGINARIUM_PASSWORD`).
  - `warehouse` (library, imported in-process) holds `WAREHOUSE_MONGO_*` and `WAREHOUSE_DSQL_*` settings.
- Three environments (dev / beta / prod) multiply every hardcoded endpoint.
- Placed catalog assets are absolute `T:` payload paths (`primlib/add_asset.py:271-272`, `:437`;
  `stagelib/apply_blockout_sweep.py:259-268`, `expect_relative=False`). They will not open at a second site once S3
  multi-site sync exists. Only `dprims` are copied locally (`assetlib/ensure_dprim.py`).

## Goals
- Theatre and the agents ask domain questions ("all assets for project X, with types and categories, in this
  shape"; "this scene's environment"; "this scene's shots"). They hold no endpoints, table names or credentials,
  except ONE warehouse address injected by the launcher; missing = loud failure, never a code default.
  Lead: "i do not want to keep the URLs or Endpoints or any other db related crap in my theatre_py or
  theatre-agents as much as i can avoid it".
- The existing `warehouse` package becomes a pipeline-owned SERVICE: plain HTTP for Theatre (synchronous
  game-thread calls), MCP for agents, same handlers. DSQL, Metatron's Mongo and the intelligence store are private
  to it.
- Every placed asset opens at any site with the project synced.
- Theatre's timeline edits reach the warehouse without ever blocking a save.

## Non-goals (v1)
- NO generic CRUD / table-shaped endpoints. Lead: "absolutely and vehemently" against a `/records`-style API.
  Tools are domain-shaped (like the existing `Warehouse` methods: `save_scene_breakdown`, `approve`, ...).
- No identity overhaul. Lead: "leave it hooked into whatever the launcher is doing". Prod has its own Cognito pool;
  dev and beta share one.
- No launcher feature for freehand sequences. Lead: build the warehouse tools (create sequence + update Metatron's
  scene record), do NOT enable in the launcher, do NOT formalize the contract yet.
- No enforced Imaginarium lock (see Authority).
- Shot split stays refused at scene format 3 (lead: fine for now).

## Operation kinds (lead: "separation of church and state")
| Kind | Path | Examples |
|---|---|---|
| Catalog read | Warehouse only | Asset browser list; Metatron's approved shot list |
| Scene read | USD only | "What's in my scene"; Shot Design after first entry |
| Bridge | Warehouse -> USD, stamping warehouse ids | Add an asset (copy-on-add); first Shot Design entry (seed shots, flip authority) |
| Agent bridge | Warehouse -> agent -> USD | "Build my environment": `get_scene_environment` -> set-design agent |
| Write-back | USD commit first, warehouse as a follow-on projection | Timeline shot add / duplicate / delete |

## Key decisions
1. **One warehouse deployment fronting three environment databases** (lead's call). Env is bound by token
   ISSUER via a fixed config table, never "any valid token": prod-pool token -> prod only (an `env=` arg is
   ignored); dev/beta-pool token -> dev or beta as the caller names, `prod` refused; anything else refused.
   Known limit: dev vs beta is caller-declared. Lead: the env safeguard is built in the warehouse.
2. **Lead owns DSQL** ("lord protector of that realm"). The warehouse is its only reader. Versioned migrations
   per env + a `schema_version` row; the service refuses to start on mismatch. (`schema_init` has drifted from the
   live clusters: see memory `imaginarium-generic-api-shadow-infra`.)
3. **Copy-on-add for catalog assets** (ONE-WAY DOOR; lead: "we don't have that currently, and need to build it
   in"). The bridge asks the warehouse for the asset's location (NAS or S3), copies it into
   `{proj}/publish/{type}/{category}/{asset}/...`, authors a RELATIVE payload. Generalizes `ensure_dprim`
   (incl. its "every dependency inside the copy opens" check). Staged copy + one rename (concurrent artists on a
   synced project). Async with progress + cancel (multi-GB S3 pulls cannot block the game thread). The copy records
   its source warehouse asset id + version (default chosen by main agent, enables "update available").
   The blockout sweep moves to the same rule, REVERSING the documented "absolute T:" ruling. Existing scenes:
   scene-format bump + upgrader + old-format fixture test (doc 105 rule).
4. **Sequences stamp their warehouse project id + scene id** in master `customLayerData` (beside
   `theatre:sceneFormat`). Bridges read ids from the stage; nothing is matched by name; `METATRON_TITLE_MAP` and
   `scene_from_stage` guessing go away. Unstamped sequences ask the user once to link (recorded), never guessed.
5. **Theatre mints shot ids** (UUIDs at creation, stored in USD; warehouse accepts them). Lead: agreed.
   ONE-WAY DOOR.
6. **USD is authoritative once a sequence is seeded** (lead: agreed). Timeline save commits USD first
   (`TheatreSceneDataSave`), then projects to the warehouse; failure = pending + retried, never blocks or rolls
   back the save. After first seed the warehouse never writes shots into an existing sequence.
7. **Planned vs edited shots are separate records**, linked by id. Metatron's approved shot list stays an immutable
   version; once authority = theatre, the scene's CURRENT shot list is derived from Theatre's records (lead:
   "converge the list to the truth"). Reason: the legacy DSQL reconcile deletes rows no longer in Mongo with their
   storyboard frames (`dsql_projection.py:285-353`, METATRON.md §0).
8. **Authority handover** (lead: Imaginarium may iterate until Theatre work starts; then Theatre is the truth).
   Each scene has `authority` (`imaginarium` | `theatre`); the first-seed bridge flips it atomically with the seed
   (trigger = main agent's default; lead did not object). Lead: WARNING ONLY, no hard control without the
   Imaginarium owners' buy-in. So: an Imaginarium write after handover is stored as a new version (never
   destroyed) + a conflict record; Theatre shows conflicts on sequence open and before a timeline save (keep
   Theatre's / view the change); resolution is recorded. Enforcement later = one switch.
9. **"Build my environment"** (lead: data must be looked up and fetched, brief handed to the set-design agent).
   One warehouse call (`get_scene_environment(project, scene)`) does the DSQL (which environment) + Mongo
   (description) join privately. Returns approved | draft (labelled) | not found (agent says so, offers to build
   from the user's description) | unreachable (says so). NEVER fabricates an environment.
10. **Intelligence store** = today's `deploy/mongo` `mihira` database. Becomes central, hosted MongoDB Atlas
    (Metatron already uses Atlas: `ImaginariumCDK/lib/metatron-infra-stack.ts`, URI in SSM
    `/imaginarium/metatron/mongo-uri/<env>`), POOLED across environments (lead: "Pooled of course"), on the prod
    cluster (only copy; needs prod backups). Holds the plan store and the planned->final shot change records
    (a warehouse projection; lead: record planned->final changes). Every record labelled with source env + actor
    class (artist / agent / batch). Written ONLY through the warehouse; dev/beta reach it only via fixed
    projections and plan tools. Mongo over DynamoDB: document-shaped, ad-hoc aggregation, code already on pymongo.
11. **Agents hold no credentials**: the agent host runs on artist machines. Agents pass the artist's token
    through; the `IMAGINARIUM_EMAIL`/`PASSWORD` login is removed; `MongoPlanStore` moves server-side behind
    warehouse plan tools (agent host keeps the `PlanStore` protocol + a client; in-memory store for tests);
    `sources/*` reads move to `Warehouse` read tools. Headless batch (Metatron "Generate all") keeps its current
    identity for now, recorded as its own actor class.
12. **theatre_py `assetlib` becomes a thin client**; `fetch_from_api` (G7: arbitrary POST/PUT/DELETE against the
    no-authorizer API via Theatre MCP) is deleted. `get_asset_path` (studio layout convention) stays.

## Risks & open questions
- Biggest risk: copy-on-add changes every scene Theatre authors; the upgrader must migrate existing absolute `T:`
  refs without breaking a stage.
- One service holds credentials to everything; a bug in the issuer->env table reaches prod. Needs cross-env
  negative tests.
- Conflicts only help if artists act on them; Imaginarium shows nothing without its owners' buy-in.
- The legacy Metatron service still writes the `projects`/`artifacts` shapes Imaginarium reads; the warehouse
  keeps reading them server-side (legacy-shape reader becomes a private backend) until those readers move.
- OPEN (lead): warehouse hosting (AWS account, region); a pipeline-owned domain for the launcher discovery
  document; batch-run identity.

## Acceptance criteria
- With `/records` blocked, the asset browser lists the same assets as before the outage.
- Grep of theatre_py and mihira_agents: no DB hostnames, table names, Mongo URIs, Cognito client ids.
- A dev/beta-pool token asking for prod is refused (test).
- An asset added at site A opens at site B with only the project folder synced.
- A timeline save with the warehouse unreachable succeeds; the change arrives once reachable.
- An Imaginarium edit after handover shows as a conflict in Theatre; its version is still in the warehouse.
- "Build my environment" on a scene with no environment says so and builds nothing.
- Plan-mode proposals survive an agent-host restart on any artist machine; no Mongo credentials on that machine.

## Suggested next step
Orchestrator -> architect: warehouse service design (tool list, issuer->env table, hosting, migration order,
slice plan). Disciplines: backend (AWS), data (migrations, projections, Atlas), Python (theatre_py + agent clients,
copy-on-add, upgrader), Unreal (conflict UI, copy progress), deployment.
