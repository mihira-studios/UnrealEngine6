# Doc 139 - Architecture: SetDesg dresses the scene (site root, adopt-then-match, registration, research list, Generate It host)

Status: DESIGN, 2026-11-28, architect (TIER=hard). Builds on brief 138, doc 137 (environment one-shot), doc 135 (Generate
It), doc 132/133 (warehouse). Nothing here is built. No lead ruling is invented: every decision is tagged
**(lead ruling 2026-11-2x)**, **(main agent)** or **(architect)**. Anything not checked in code is `[unverified]`.

Abbreviations: TP = `C:\dev\python\theatre_py\python`, AG = `...\theatre-agents\mihira_agents\src\mihira_agents`,
WH = `...\theatre-agents\warehouse\src\warehouse`, MT = `...\theatre-agents\metatron\src\metatron`,
LAUNCHER = `C:\dev\python\mvl_launcher\src\mvl_launcher`, SRC = plugin `Source`, RND = `C:\dev\python\rnd\warehouse`.

---

## 0. Read this first - three places where the brief does not match the code, plus live schema facts (finding 4)

These are not nits. Each one, built as written, ships plausible output that is wrong.

1. **"The warehouse's existing `DsqlPromoter` writes the DSQL rows" (brief decision 9) cannot run against any deployed
   cluster.** `DsqlPromoter` writes the Imaginarium **v2** schema (`WH\dsql\sql.py:1-2`: "The columns are V0001's",
   `C:\dev\rnd\new-imaginarium\warehouse\migrations\V0001__core_schema.sql`). `WH\..\DSQL.md:4-6`: "**Never connected to
   any cluster**", and `:262-263` "never the legacy beta or dev clusters". The deployed beta / prod / dev clusters are the
   LEGACY schema: `assets` has no `source_ref` (`RND\beta_catalog_columns.json`, `assets` = 13 columns, none is
   `source_ref`), `projects` has no `org_id` / `origin` (same file), `sequences` / `shots` have no `code`, `meta`,
   `cut_order`, `source_ref` (`RND\beta_shot_tables.json:4-180`). Every promoter statement (`ON CONFLICT (source_ref)`,
   `authz.MEMBERSHIP` joining `p.org_id`) fails there. `WH\dsql\catalog_sql.py:54-55` already says so: "NOT from
   dsql/mapping.py / sql.py (a different, never-live shape)". And V0001 puts an FK on `assets.parent_id`
   (`V0001__core_schema.sql:173`), which the hem rows - look rows whose parents are absent (`WH\mongo\asset_description.py:133-135`)
   - would violate. So "promoter match mode" is not a mode of `DsqlPromoter`: it is a **new writer for the deployed
   schema** (section 6). Open question 1.
2. **"A project born in our Metatron uses our promoter's own shape" has no deployed target.** On the deployed schema
   nothing writes a born-in-ours project's sequences, shots or links at all (the old Metatron's `dsql_sink` writes only
   for old-Metatron projects; our promoter writes only V0001). And a parent + child shape on the deployed schema would
   list every asset twice in the browser: `ASSETS_FOR_PROJECT` reads every row of the project with no `parent_id`
   filter (`WH\dsql\catalog_sql.py:39-43`). Open questions 2 and 8.
3. **Adoption with today's wiring modifies the old documents.** Our store defaults to the legacy database
   (`WH\mongo\connect.py:23` `DEFAULT_DB = "metatron"`), and with `WAREHOUSE_BACKEND=mongo` the legacy projections run
   unless `WAREHOUSE_LEGACY_VIEW=0` (`WH\config.py:54-55`): `LegacyApprovals` does `projects.update_one({_id: slug},
   {$set: approval_status...})` (`WH\mongo\legacy_projection.py:86`) and `LegacyArtifacts` upserts `stage1_parse` into
   `artifacts` (`:59`), which Imaginarium's and the warehouse's legacy readers then read as NEWEST
   (`WH\mongo\metatron_reads.py:201-213`, newest by `created_at`). Ruling 2 says "the old documents are never
   modified". Section 5.6 makes the skip code-enforced, not a config flag.

4. **Live schema facts from the 2026-11-28 beta dumps** (`C:\dev\python\rnd\warehouse\dumps\beta_asset_rows.json`,
   `beta_registry_shape.json`; being re-verified in slice 0.2) (updated 2026-11-28):
   - Only PRIMARY KEY constraints exist: `assets (id)`, `asset_shot_links (asset_id, shot_id)`, `asset_categories (id)`,
     `asset_types (id)`. No FK, no UNIQUE, no CHECK, so the writer enforces integrity in code.
   - `assets` column defaults: `id` gen_random_uuid(), `status` 'active', `meta` '{}', `created_at` / `updated_at` now().
   - One row per LOOK, including non-default looks (gen63: 20 rows / 19 parents, one parent has a second row for a
     `state` look with `is_default` false; hem: 102 rows / 102 parents against 106 registry assets). Parent rows are
     never present. `status` always 'active'; `code` null; `created_by` null.
   - `meta` is a JSON string like `{"label":"Default","is_default":true,"discriminator":{"kind":"base"}}`; `name` =
     the asset name plus a lower-cased look label suffix: in gen63's multi-look parent BOTH rows carry it ("The dune
     dune with exposed weapon structure", "The dune intact dune"), the default look included (updated 2026-11-28, orchestrator #3; name rule re-checked 2026-11-30: the earlier "label only for non-default looks" wording is gone, corrected 2026-11-30). The writer itself writes the plain human name for its single-look rows (see "As built 2026-11-30" at the end).
   - Discriminator facts from `C:\dev\python\rnd\warehouse\dumps\beta_asset_rows.json` (updated 2026-11-28, orchestrator #3): hem's default rows carry
     `"discriminator":null`; gen63's rows mix `{"kind":"base"}` (no `value`), `{"kind":"default","value":"baseline"}` and
     `state` with values (e.g. `{"kind":"state","value":"sand slid away, buried structure revealed"}`).
   - gen63 links: 205 over 19 assets, link `status` null, shot ids uuid5-shaped.
   - Old registry (database `metatron`): descriptors are flat (`category`, `descriptor_id`, `epistemic_status`, `quote`,
     `reasoning`, `scene_id`, `value`, `visual_type`; no evidence object, no element index). Values our Metatron's
     formats do not accept today: `character_fields.kind` "object"; and a discriminator with no `value` (11 gen63 looks
     carry `{"kind":"base"}`). `Discriminator.kind` is an open string, so kinds default / base / state are NOT rejected;
     what fails is the REQUIRED `value` (updated 2026-11-28, orchestrator #3; corrected 2026-11-30 against `MT\formats\registry.py`, `Discriminator.kind` is a free string 1..40 chars, `value` is required 1..120).
     Adoption is a mapping with recorded losses, not a copy.

Also found: the site root already has a name. The launcher injects `PROJECTS_ROOT_DIR = "T:"`
(`LAUNCHER\core\config.py:171`), and `TP\utils\sync_deps.py:81-83` reads the publish store from it. The lead ruled that
this IS the site root (answer 9, section 3). (updated 2026-11-28 per lead answer 9)

---

## 1. Lead rulings this design builds to

From brief 138 "RULINGS 2026-11-28" (supersede everything else):
- R1 Our Metatron only; set-dressing data goes into Mongo through OUR Metatron's store **(lead ruling 2026-11-28)**.
- R2 Adopt, then match; keep every original uuid; adopted assets never get their rows written by us; new rows in the
  project's existing shape; warehouse reads our store too; gen63 / hem get dressing only through adoption
  **(lead ruling 2026-11-28)**, one-way door, lead: "yes, adopt-then-match".
- R3 No hard-coded `T:`; one site-root variable, launcher-injected per environment, ONE helper in theatre_py and ONE in
  C++, no default **(lead ruling 2026-11-28)**. The variable is `PROJECTS_ROOT_DIR`, not `MVL_SITE_ROOT` (updated
  2026-11-28 per lead answer 9).
- R4 Sandbox: `subst M:`, Postgres + Mongo in Docker, fresh + adopted fixture projects, logged teardown, never touch T:
  **(lead ruling 2026-11-28)**.
- R5 The 2026-11-27 "update the old metatron" checkpoint is withdrawn **(lead ruling 2026-11-28)**.

From brief 138 "Key decisions" (lead, ideation 2026-11-27, unless marked):
- K1 per-asset ladder; K2 locked = design, unlocked = reference; K3 web photos references only, searches from
  `setting_context`; K4 Research "propose the rest of the place" mode; K5 the list gate and its bar; K6 script props
  built as v001 of a Generate It session, Approve is the only publish; K7 Generate It = one dockable host, tab per
  asset, one live preview world; K8 every agent data read through the warehouse MCP, no Mongo URI on artist machines;
  K9 registration on the room's Accept, provenance field, catalog-first reuse, links to every live shot, legal codes;
  K10 re-breakdown updates, never archives **(lead ruling 2026-11-27)**; the set-dressing sweep guard **(main agent)**.
- Constraints from brief 138 (agents never publish / approve / accept; publish paths from DSQL; T: write-once;
  warehouse DSQL reader SELECT-only; MT formats strict; Imaginarium `/images` unauthenticated) **(lead ruling 2026-11-27)**.

From doc 137 / 135 (already ruled there; restated only where 139 depends on them): proposal in the session layer
(doc 137 option A, pending S0), Accept = `stagelib.accept_env_proposal`, stand-ins first, Generate It's session format.

---

## 2. Decisions

| # | Decision | Door | Owner |
|---|---|---|---|
| D1 | One site-root helper per language; canonical form = a drive root `X:` (upper-case letter, colon, no separator); UNC refused in v1 | two-way (refusal is reversible); UNC acceptance would be one-way (authored strings) | lead R3 (helper, no default); architect (canonical form, UNC refusal) |
| D2 | `PROJECTS_ROOT_DIR` IS the site root: the launcher already injects it (`LAUNCHER\core\config.py:171`), it is the one configured value (not a fallback), no new launcher variable, no `MVL_SITE_ROOT`; every `"T:"` fallback removed, a missing value is an error naming the variable; `INTERIM_STORE_ROOT` derives from it (updated 2026-11-28 per lead answers 9, 14) | two-way | lead ruling 2026-11-28 (answer 9) |
| D3 | A new `LegacyCatalogWriter` writes the DEPLOYED schema; `DsqlPromoter` stays for V0001 and is not wired to deployed clusters | one-way (new write path into production DSQL) | AGREED (lead ruling 2026-11-28, answer 1) |
| D4 | On deployed clusters every project uses the look-row shape (hem's), incl. born-in-ours | one-way | AGREED (lead ruling 2026-11-28, answer 2) |
| D5 | DSQL / Mongo writes run in a separate "registrar" service (same image, own task role, own DB role, own Mongo user limited to `breakdown_*`), path-routed under the warehouse base URL; the read service stays SELECT-only | one-way (new IAM + DB role) | AGREED (lead ruling 2026-11-28, answer 3); Mongo user limited to `breakdown_*` |
| D6 | Write authorization: visibility = the Imaginarium project list for the caller's token, checked server-side; a client claim is never trusted | one-way (auth model) | AGREED (lead ruling 2026-11-28, answer 4) |
| D7 | Adoption = import the legacy `stage1_parse` as `script/1` and `stage2_registry` as `asset_registry/1` v1, uuids kept, adoption manifest in v1's `meta`, "first touch" decided by the store's version-`_id` CAS | one-way | lead R2 (what); architect (how) |
| D8 | Legacy evidence that cannot be placed on an element is kept verbatim in v1 `meta`, never re-labelled | one-way (what adopted data says) | AGREED (lead ruling 2026-11-28, answer 6) |
| D9 | DROPPED (lead ruling 2026-11-28, answer 12): no fingerprint guard, no re-adoption in v1. `meta.adoption.source` still records `{_id, ts, sha256, created_at}` as provenance only | - | lead ruling 2026-11-28 |
| D10 | Legacy Mongo projections skip any adopted project, in code | two-way | architect |
| D11 | Provenance: code-owned `origin` + `dressing` on `Asset` (not on `AssetIn`) | one-way (strict format) | lead K9 (field); architect (shape, code-owned) |
| D12 | Sweep guard in `validate_registry_edit` + backstop in `Warehouse.save_registry` | two-way | main agent (rule); architect (placement) |
| D13 | `register_assets`: HTTP only, artist only, idempotency key = proposal id + revision, base = the approved version, refused when an unapproved draft heads the registry | two-way | architect |
| D14 | Accept order: master first, registration second; a failed registration is recorded and retried, never rolls back master | two-way | architect |
| D15 | Agent host gets the user's ID token per request from Theatre (`Authorization` on `/chat`) | two-way | AGREED (lead ruling 2026-11-28, answer 13), with conditions (main agent): `register_assets` is never in any agent's tool set; the host has no generic HTTP tool; Theatre calls the write on the user's Accept, with the user's token |
| D16 | Images from Imaginarium: ON against today's `/images` (lead: "disagree, use as is for now. we'll implement the auth route and will update the code then"). Conditions (main agent): image tools need the caller's Cognito token; same project-visibility check as D6 before calling `/images`; links never reach a model; an Authorization header later is a one-line change | one-way (auth model) | lead ruling 2026-11-28 (answer 5) |
| D17 | Dressing items enter the plan as entries with a proposal-local `dressing_id` and a minted code; only the director's "go" (a user handler) adds them | two-way | architect |
| D18 | Codes for new dressing: `^[a-z][a-z0-9_]{0,62}$`; registry `asset_id` = `prop_` + code | two-way until first registration, then one-way per asset | architect |
| D19 | The C++ runner is the only writer of a room-built v001 (`generate_version_begin` / `_finish`); tabs learn readiness from an in-process delegate | two-way | architect (amends doc 135) |
| D20 | Generate It host: one dock tab per asset, one live preview world (the visible tab) | two-way | lead K7 (rule); architect (mechanics) |
| D21 | Approve before the room's Accept re-points the proposal entry; after Accept the existing sweep runs | two-way | architect |
| D22 | Research propose mode emits `place_proposal/1`; the gate is shown in the Set Design environment panel | two-way | architect |
| D23 | A missing DSQL category refuses the registration and names it (no `asset_categories` writes) | two-way | AGREED (lead ruling 2026-11-28, answer 7) |
| D24 | Sandbox DSQL = the deployed schema reconstructed from the live column dumps; a loopback-only `--sandbox` server flag | two-way | architect |
| D25 | Catalog-first reuse writes `asset_shot_links` only, never the reused asset's row | two-way | architect |
| D26 | v1 set dressing only for adopted projects: `register_assets` refuses a project with no adoption marker with 409 `not_adopted` | two-way | lead ruling 2026-11-28 (answer 8); the error name is main agent |
| D27 | DSQL rows written by the `LegacyCatalogWriter` match the project's existing rows exactly: one row per look; `meta` = only the keys the project's own rows carry (`label`, `is_default`, `discriminator`), no `metatron` key - provenance lives in our store's registry only; `status` 'active'; `created_by` NULL; `code` = the minted dressing code (the reader's DisplayName rule is code-else-name, `warehouse\dsql\catalog_sql.py:47-49`, so code is the path name); `name` = the human name. Idempotency rests on our store's registration key + insert-where-not-exists by uuid | one-way (rows in production DSQL) | main agent |
| D28 | Adoption is run only by the lead via the CLI; the registrar never reads legacy collections (its Mongo user cannot, answer 3) | two-way | main agent |

---

## 3. Site root (R3)

### 3.1 Inventory of literals (grep 2026-11-28, tests excluded)
In the brief's list, all confirmed:
- `TP\assetlib\get_asset_path.py:5` default `base_root="T:"`.
- `TP\assetlib\ensure_dprim.py:51` `_PUBLISHED_BASE_ROOT = "T:"`, used by `_assert_no_publish_root_collision` (`:294-330`,
  file-identity compare).
- `TP\querylib\report_asset_back_references.py:64` default `base_root="T:"`.
- `TP\stagelib\ensure_env_assembly.py:5` `CATALOG_DRIVE = "T:/"`.
- `TP\utils\sync_deps.py:83` `os.environ.get("PROJECTS_ROOT_DIR") or "T:"`.
- `SRC\TheatreEditor\Private\Generate\STheatreGenerateWindow.cpp:919` (`TEXT("T:")` fallback) and `:1682` (display text
  `"T: (path not reported)"`).

Found beyond the brief's list:
- Implicit default callers of `get_asset_path` (become helper reads): `TP\primlib\add_asset.py:400, 429`,
  `TP\querylib\plan_blockout_sweep.py:330`, `TP\assetlib\_warehouse.py:270` (the listing's `published` check,
  `asset_exists_on_site`), `TP\assetlib\_generate.py:197` (the site interface `publish_to_site` mirrors),
  `TP\assetlib\generate_approve.py:152-155` (message "is T: mounted?").
- `TP\utils\previz_golive.py:411` and `TP\utils\sync_readiness.py:326` via `sync_deps.published_store_root()`.
- LAUNCHER: `core\config.py:171` `"PROJECTS_ROOT_DIR": "T:"`; `services\sync\settings.py:38` `INTERIM_STORE_ROOT =
  "T:\\" + ...` and its check `:94-101`.
- theatre-agents: `service\app\atlas.py:66` `_SHARE_PREFIXES = (r"\\nas01\TheatreSandbox", ..., "T:")` (the atlas
  service; out of scope, answer 14).
- Docstrings and messages naming `T:` (e.g. `publish_assembly.py:163, 205`, `create_assembly_draft.py:20, 240`) are
  wording only; updated in the same slice so messages name `PROJECTS_ROOT_DIR`, no behaviour.
  (updated 2026-11-28 per lead answer 9)

### 3.2 The helper (theatre_py) **(architect)**
NEW `TP\utils\site_root.py` (non-dispatchable):
- `site_root() -> str`: reads `PROJECTS_ROOT_DIR` (updated 2026-11-28 per lead answer 9); missing / empty ->
  `SiteRootError("PROJECTS_ROOT_DIR is not set (the launcher injects it). ...")`. No `"T:"` fallback anywhere. Read at CALL time, never at import (an import-time read would break every module that merely
  imports `get_asset_path`).
- Accepted input: `^[A-Za-z]:[\\/]*$` (`T:`, `t:`, `T:/`, `T:\`, `T://`). Returned canonical form: `T:` (letter
  upper-cased, no separator). Anything else, including UNC (`\\nas01\TheatreSandbox`, `//nas01/...`) and a sub-folder
  (`T:/x`), raises naming the value's FORM, not echoing it.
  - UNC refused in v1 (lead answer 10). Why drive root only: `get_asset_path` builds `f"{root}/{proj}/publish/..."` (`get_asset_path.py:34-36`), so `T:`
    yields today's `T:/proj/publish/...` byte for byte (pinned already for `T:`, `T:/`, `T:\`, `T://` in
    `TP\..\tests\test_ensure_dprim.py:162-164`). A UNC root would author `//nas01/TheatreSandbox/...` refs; existing
    USD carries `T:/...`; the sweep planner and the back-reference census then compare two spellings of one file.
    That is a scene-format question under doc 105, so v1 refuses it (answer 10).
- `same_site_path(a, b) -> bool` and `under_site_root(path) -> bool`: THE comparison, used by every caller. Both
  compare the union of `{as written, realpath}` spellings, lower-cased, `/`-separated (exactly
  `sync_deps._spellings`, `sync_deps.py:91-108`, moved here; `"T:"` alone is drive-relative, so the root gets a `/`
  appended before realpath, `:95-96`).
- `get_asset_path(base_root=None)`: `None` -> `site_root()`. Existing callers that pass `base_root` are unchanged.
- `ensure_dprim`: `_PUBLISHED_BASE_ROOT` deleted; the collision check calls `site_root()`. Today an unreachable `T:` is
  not a collision (`ensure_dprim.py:303`); unchanged. An UNSET variable now raises (R3: no default). Consequence: kit
  placement outside the launcher fails until the variable is set.
- `ensure_env_assembly`: `CATALOG_DRIVE` replaced by `f"{site_root()}/"`.
- `sync_deps.published_store_root()`: `site_root()`; it no longer reads `PROJECTS_ROOT_DIR` directly or falls back to
  `"T:"` (updated 2026-11-28 per lead answer 9).

### 3.3 The helper (C++) **(architect)**
NEW `SRC\Theatre\Public\TheatreSiteRoot.h` / `Private\TheatreSiteRoot.cpp`, namespace `TheatreSiteRoot` (named, per
house rule): `bool Get(FString& OutRoot, FText& OutError)`, same regex, same canonical form, reads
`FPlatformMisc::GetEnvironmentVariable(TEXT("PROJECTS_ROOT_DIR"))` (updated 2026-11-28 per lead answer 9). `STheatreGenerateWindow.cpp:919` and `:1682`: when
`PublishDirSite` is empty, show the helper's error text, never a guessed `T:`; Approve stays disabled while it errors.

Shared golden vectors: NEW `TP\..\tests\data\site_root_vectors.json` (`[{in, out | error}]`), read by the pytest suite and
by a C++ automation test (`Theatre.SiteRoot.Vectors`) so the two helpers cannot drift.

### 3.4 Running outside the launcher
No variable = an error at the first call that needs the site, naming `PROJECTS_ROOT_DIR` (updated 2026-11-28 per lead
answer 9): browser listing
(`_warehouse.asset_exists_on_site`), any `add_asset` (published and dprim), `plan_blockout_sweep`,
`report_asset_back_references`, `ensure_env_assembly`, `generate_approve`, `sync_deps` (check-in readiness),
`plan_environment_from_catalog` (availability). Editor start, stage open, Shot Design, choreoGRAPH and renders do not
call it. The lead's shell and every `.crew\scripts` runsheet header gain `set PROJECTS_ROOT_DIR=T:` (full command blocks).

### 3.5 Launcher
(updated 2026-11-28 per lead answers 9, 14) The launcher already injects `PROJECTS_ROOT_DIR`
(`LAUNCHER\core\config.py:171`); that is the one configured value, not a fallback. No new launcher variable, no
`ENV_KEYS` / `_ENV_TABLE` / `WAREHOUSE_ENV_VARS` change, no mismatch warning. `INTERIM_STORE_ROOT`
(`services\sync\settings.py:38`) derives from it (answer 14); the atlas service's `_SHARE_PREFIXES` stays out of scope.
Ships in the same release as theatre_py. `[unverified that prod artists mount the store as T:]`.

### 3.6 Tests that prove "no behaviour change"
- `PROJECTS_ROOT_DIR=T:`: every existing `get_asset_path` / sweep / back-reference / dprim / env-assembly test passes
  unchanged, and a new parametrised test asserts the authored payload string from `add_asset` (published) and
  `apply_blockout_sweep` is byte-identical to a golden captured before the change.
- `PROJECTS_ROOT_DIR` unset: each call site in 3.4 raises `SiteRootError` naming the variable (one test per site).
- `T:/x` and `\\nas01\TheatreSandbox` refused; `t:\` -> `T:`.

---

## 4. Sandbox (R4)

### 4.1 Layout
- Scratch: `C:\scratch\theatre-sandbox-138\` (`site\` = the M: target, `local\` = RootPath, `pg\`, `mongo\` volumes
  as named Docker volumes, `logs\`). `subst M: C:\scratch\theatre-sandbox-138\site`. Never `subst` or write `T:`.
- Session env (a `sandbox_env.cmd`, full block): `PROJECTS_ROOT_DIR=M:` (the one site-root value; no `MVL_SITE_ROOT` line;
  updated 2026-11-28 per lead answer 9), `WAREHOUSE_BACKEND=mongo`, `WAREHOUSE_MONGO_URI=mongodb://127.0.0.1:57017`,
  `WAREHOUSE_MONGO_DB=metatron_sandbox`, `WAREHOUSE_LEGACY_VIEW=0`, `MVL_WAREHOUSE_URL=http://127.0.0.1:58080/v1/dev`,
  `MVL_PROJECT_ID=<fixture uuid>`, `MVL_SEQUENCE_ID=<fixture uuid>`. The throwaway Postgres password lives in the
  compose file (local, loopback, deleted at teardown) - not a secret by construction. No AWS profile is set in that
  shell.

### 4.2 `C:\dev\python\theatre-agents\sandbox\138\compose.yml` (outline) **(architect)**
- `pg`: `postgres:16`, `127.0.0.1:55432:5432`, volume `sbx138_pg`, init scripts mounted from `./pg-init/`:
  1. `01_legacy_schema.sql` - the DEPLOYED schema, generated (not hand-written) by NEW `sandbox\138\gen_legacy_schema.py`
     from `RND\beta_catalog_columns.json` (projects, asset_types, asset_categories, assets) and
     `RND\beta_shot_tables.json` (sequences, shots, asset_shot_links): column names, types, nullability exactly as
     dumped. `warehouse_schema_version(version int primary key, applied_at timestamptz not null default now(), note
     text not null)` with row 1 (doc 132 shape, `132-architecture...md:273`).
     **Constraints (updated 2026-11-28; replaces the `-- ASSUMED` constraints):** the generator emits exactly the dumped
     primary keys (section 0 finding 4: `assets (id)`, `asset_shot_links (asset_id, shot_id)`, `asset_categories (id)`,
     `asset_types (id)`) and the dumped column defaults, nothing else - no FK, no UNIQUE, no CHECK. Constraints of
     `projects` / `sequences` / `shots` stay `[unverified]` unless the dump has them (slice 0.2 re-verifies).
  2. `02_roles.sql` - `warehouse_reader` (SELECT on the read tables only, as `check_reader.py` proves on beta) and
     `catalog_writer` (the grants of section 6.4). Proves the grants, not just the SQL.
  3. `03_seed.sql` - global + per-project `asset_types` / `asset_categories` mirroring beta's naming (`Props`,
     `Environments`, ... and a `background` category per project) `[unverified exact names - from the dump]`.
- `mongo`: `mongo:7`, `127.0.0.1:57017:27017`, volume `sbx138_mongo`, single node (the store needs no transactions,
  `WH\mongo\store.py:19-28`).

The NOT V0001 point: the warehouse service's reads are pinned to the deployed columns (`catalog_sql.py:3-8`) and the
writer under test targets them, so the sandbox must be the deployed shape. V0001 stays the target of
`test_dsql_integration.py` (unchanged, separate).

### 4.3 Pointing the services at the containers (config, not secrets)
- Warehouse server: NEW flag `python -m warehouse.server --config sandbox\138\warehouse-config.sandbox.json --sandbox`.
  `--sandbox` swaps `dsql_connect_for` for a libpq DSN read from `WAREHOUSE_SANDBOX_PG_DSN` and refuses to start unless
  the DSN host is `127.0.0.1` / `localhost`, the config holds no `prod`, and `WAREHOUSE_SANDBOX=1` is set.
  **Sandbox auth (main agent, 2026-11-28; replaces "real dev Cognito pool"):** a locally generated RSA key and a
  loopback JWKS (the config's issuer row points at it); agents never mint real Cognito tokens or read the lead's
  stored refresh token. The Imaginarium project list (6.4) is a loopback mock in the sandbox.
  `metatron_mongo.uri_env` names `WAREHOUSE_SANDBOX_MONGO_URI` (loopback).
- Registrar (section 6): same flag set, writer DSN `WAREHOUSE_SANDBOX_PG_WRITER_DSN` (role `catalog_writer`).
- Our Metatron (`AG\agents\metatron\batch.py:386-393` -> `open_warehouse()`): the env of 4.1. `WAREHOUSE_DSQL_ENABLED`
  unset (V0001 promoter OFF). The legacy writer projection is wired by `WAREHOUSE_LEGACY_DSQL_DSN` (sandbox) or the
  registrar's role (production).
- theatre_py / Theatre: `MVL_WAREHOUSE_URL` at the local server; in the sandbox the ID token is one signed by the local
  RSA key (above), never a real Cognito token (main agent, 2026-11-28).

### 4.4 Fixture projects
- **Fresh "rbx"** (`sandbox\138\fixtures\rons_bedroom.fountain`, ~2 pages: INT. RON'S BEDROOM - NIGHT, Ron at his
  computer table, sits on his bed). Our Metatron parses + breaks it down + builds the registry (`batch.py`, real LLM
  calls; no AWS). **Its registry is seeded approved with `actor_class` "system", actor "sandbox-seed", note "sandbox
  fixture"; agents never approve as a human (main agent, 2026-11-28; replaces "approved by a CLI as human").** Its DSQL `projects` / `sequences` / `shots` /
  `asset_shot_links` / script-asset rows are SEEDED by `sandbox\138\seed_fresh.py` in the look-row shape, because no
  deployed-schema writer of sequences / shots exists (finding 0.2, Q8). The seed is test-only and labelled so.
- **Adopted "adx"** - grounded, not invented:
  - Mongo: a legacy `projects` doc + `artifacts` `stage1_parse` / `stage2_registry` / `stage3_scene` documents in the
    `metatron_reads` shapes (`WH\mongo\metatron_reads.py:41-49, 201-256`; `WH\mongo\legacy.py:182-189` for the
    `artifacts` document envelope). The `stage2_registry` payload's field set must come from a real one: NEW read-only
    `RND\dump_registry_shape.py` (RAN 2026-11-28 by the main agent, read-only; see section 0 finding 4): field NAMES per
    asset / look / descriptor and value TYPES, plus 3 anonymised assets of hem with their uuids replaced by fresh v4s.
  - DSQL: look rows exactly as hem's are described - one row per default look, `id` = look uuid (v4), `parent_id` =
    asset uuid with no parent row, `meta` containing label "Default" (`asset_description.py:133-135`); links to
    uuid5-shaped shot ids (`beta_shot_tables.json:357-427`: asset ids v4, shot ids v5). Columns we have NOT seen and
    which the fixture must not guess: `assets.code`, `assets.meta` beyond the label, `asset_type_id` /
    `asset_category_id` on look rows, `status`, `created_by`, `description`, whether non-default looks have rows.
    NEW read-only `RND\dump_asset_rows.py` (RAN 2026-11-28 by the main agent on beta, read-only; output
    `beta_asset_rows.json`, `beta_registry_shape.json`): for hem and gen63, 10 sampled asset
    rows with every column except `description` text (length only), row counts per `parent_id`, distinct `status`
    values, and `pg_constraint` / `information_schema.table_constraints` for assets, asset_shot_links,
    asset_categories. **The adopted fixture is built only from the dumps** (they exist, 2026-11-28; slice 0.4 no longer blocks on them).

### 4.5 Teardown runsheet (`sandbox\138\TEARDOWN.md`; each step appends `DONE <UTC> <step>` to `logs\teardown.log`)
1. Stop the warehouse server + registrar (Ctrl+C) -> log.
2. `docker compose -f compose.yml down --volumes` -> log; `docker volume ls` shows no `sbx138_*` -> log.
3. `subst M: /d` -> log; `subst` lists no `M:` -> log.
4. Confirm no Theatre / agent process has a file open under the scratch folder, then `rmdir /s /q C:\scratch\theatre-sandbox-138` -> log
   (the log itself is copied first to `.crew\logs\sandbox-138-teardown.log`).
5. Confirm `T:` was never touched: the teardown script asserts no path under `T:` appears in any sandbox log.

---

## 5. Our Metatron: provenance, guard, adoption

### 5.1 Provenance (K9) **(lead ruling 2026-11-27: the field; architect: the shape)**
`MT\formats\registry.py`:
```
class Citation(BaseModel):   model_config = _STRICT
    title: str (1..200); url: str | None (<=2000, https only); kind: Literal["web", "imaginarium_locked",
    "imaginarium_unlocked", "director", "assumption"]; size_range_cm: list[float] | None   # [min, max], one dimension
    dimension: Literal["w", "d", "h"] | None
class DressingProvenance(BaseModel):   model_config = _STRICT
    accepted_by: str (Cognito sub); accepted_at: str (UTC ISO); proposal_id: str; registration_key: str
    sequence_ids: list[str] (DSQL sequence uuids the links target); reason: str (1..600)
    citations: list[Citation] (min 1)
class Asset(AssetIn):   + origin: Literal["script", "set_dressing"] = "script"
                        + dressing: DressingProvenance | None = None
    validator: origin == "set_dressing" <=> dressing is not None
```
- Code-owned, on `Asset` only, NOT on `AssetIn`: a model-written `add_asset` cannot claim `set_dressing`, exactly as it
  cannot write `uuid` (`registry.py:5-8`). The registrar stamps it after `apply_registry_edit` (5.3).
- Descriptors of a dressing asset: `epistemic_status="derived"`, `reasoning` = the research line with its source titles
  (valid today, `registry.py:66-72`); never `explicit`.
- `prop_fields.category`: from Metatron's own `PROP_CATEGORIES` (`MT\vocab.py`), `background` for dressing unless the
  director marked it hero.
- Ship together (everything that validates the strict model; grep of `AssetRegistry` / `validate_committed_registry`):
  `MT\formats\registry.py`, `MT\schema\` (re-export `asset_registry.1.json`), `MT\validate\registry.py`,
  `WH\service.py:220` (`save_registry`), plus the readers that must understand `origin` (dict readers, not strict, but
  wrong without it): `WH\mongo\asset_description.py` (render "Set dressing (accepted <date>): <reason>"),
  `WH\dsql\mapping.py` (V0001 only: carries `origin` into `meta.metatron`; the new `LegacyCatalogWriter` writes no `metatron` key, per D27) (updated 2026-11-28, orchestrator #3; corrected 2026-11-30: only the old `mapping.py` carries `origin`, the new writer does not), the new writer (6), `AG\sources\views.py` `[unverified it
  renders registry assets from our store - today it renders legacy]`. Every process running Metatron validation
  (agent-host Metatron batch, registrar) upgrades in the same release; an old package rejects a document carrying
  `origin` (`extra="forbid"`).

### 5.2 The set-dressing guard (K10) **(main agent: the rule; architect: where)**
Sweeps originate in `AG\agents\metatron\batch.py:141` (the per-chunk `registry_edit/1` prompt) -> `plan.py:398`
`validate_registry_edit(plan, script, head, referenced=...)` -> `plan.py:406, 422` `Warehouse.save_registry(...,
actor_class="system")`.
- `MT\validate\registry.py:270` `validate_registry_edit`: next to `destructive_downstream` (`:291-296`), a new error
  `protected_set_dressing`: a `delete` of, or a `merge` whose `source_id` is, an asset with `origin == "set_dressing"`
  in `base`. Computed from `base` inside the validator, so no caller can forget to pass it. New kwarg
  `allow_set_dressing_removal: bool = False`, which only the registrar's director-edit path sets.
- Backstop, `WH\service.py` `save_registry`: if `actor_class != "human"` and an asset with `origin == "set_dressing"` in
  the current head is absent from the new document, refuse `ValidationFailed("protected_set_dressing")`. The
  validator is the gate; this catches any caller that skipped it.
- v1 has no director-edit path that removes dressing (no UI). Stated, not hidden.
- A re-sweep that newly finds a dressing item named in the script must `add_alias` / `add_variant` on it
  (`add_asset` already refuses the duplicate id, `edits\registry.py:161-163`); its `origin` stays `set_dressing`.

### 5.3 Adoption (R2) **(lead ruling 2026-11-28: adopt; architect: mechanics)**
NEW `WH\adopt.py` (+ CLI `python -m warehouse.cli adopt --project <uuid> [--dry-run]`), run by the lead (D28; the registrar
never reads legacy collections). First real adoption: gen63 (answer 11). (updated 2026-11-28 per lead answers 11, D28)
1. Read the newest legacy `stage1_parse`, `stage2_registry`, `stage3_scene` (per scene) for the project slug
   (`metatron_reads.latest`, read-only).
2. `script/1`: store the exact legacy `stage1_parse` payload JSON as a source (`save_source`) and convert it to
   `script/1` with NEW `MT\import_legacy\script.py` (the inverse of `WH\mongo\legacy.py:99-153`: drop the leading
   `scene_heading` element, `scene_id = sc_NNN` from order = legacy's own keying, `legacy.py:54-58`). `script_id =
   "scr_" + sha256(source bytes)[:12]` (`MT\ids.py:31-34`'s rule, applied to the legacy payload bytes): deterministic,
   so two concurrent adoptions compute the SAME key.
3. `asset_registry/1` v1: NEW `MT\import_legacy\registry.py`, every asset `uuid` and look `uuid` copied verbatim
   (`finalize_registry_ids` never replaces an existing handle, `ids.py:98-116`); legacy-only fields (e.g. `edit_log`)
   dropped and listed; explicit descriptors whose quote is found in a scene element (`validate.scene._quote_in`) get
   `{scene_id, element, quote}`; those that are NOT found are removed from the document and kept VERBATIM in
   `meta.adoption.unplaced_descriptors` (D8 - re-labelling `explicit` as anything else would falsify provenance).
   `validate_committed_registry` must pass; if not, adoption refuses with every issue and writes nothing.
4. Writes, in order, each a CAS insert with `expected_head=None`: script v1, registry v1. The registry v1 `_id`
   (`<project>/registry/<script_id>/v000001`, `WH\mongo\store.py:79-80, 172-183`) is the atomic "first touch": the loser
   of a race gets `Conflict` and re-reads the winner's adoption (identical inputs -> identical result).
5. v1 `meta.adoption` (meta is free JSON, not the strict model): `{source: {db, slug, artifacts: [{family, _id, ts,
   sha256, created_at}]}, asset_uuids, look_uuids, row_shape, adopted_at, adopted_by, converter: "<version>",
   dropped_fields, unplaced_descriptors}`. `source` is provenance only; no guard reads it (D9 dropped, answer 12). This IS the adopted marker; no new artifact kind (a new kind changes the
   closed `Kind` literal, `WH\model.py:19`, and `ARTIFACT_KINDS`).
6. v1 is approved with `actor_class="system"`, event note `adopted`, and the dsql-legacy projection's mark recorded as
   `ok` at v1 (`record_projection`) so `pending` never lists it: "already promoted".
7. `row_shape` is DETECTED, not assumed: count EVERY DSQL asset row of the project (non-default look rows included);
   all rows with `id in look_uuids` and `parent_id in asset_uuids` -> `look_rows`; any other pattern (uuid5 of
   `asset_id` - the old `dsql_sink`'s code rule, `asset_description.py:98-111` - or a mix) -> adoption refuses with
   counts. hem is proven look-rows (2026-11-27); gen63 look rows incl. one non-default look (2026-11-28 dump).
   (updated 2026-11-28 per lead answer 11)
- **Dry run** (brief: first REAL adoption): `--dry-run` writes nothing and prints: the converted counts, dropped fields,
   unplaced descriptors, the detected shape, and the DSQL rows a registration WOULD write for a sample dressing list.
   The lead runs it (answer 11: gen63 first).
- **Old documents:** read only; section 5.6.

### 5.4 Staleness after adoption - DROPPED (lead answer 12)
Dropped: a script analysed on Imaginarium cannot be edited, so there is no drift to guard. No fingerprint guard and no
re-adoption in v1 (updated 2026-11-28 per lead answer 12). The earlier text is removed, not kept.

### 5.5 Promotion of what we add (adopted and fresh alike)
The legacy writer (section 6) writes rows ONLY for assets whose uuid is not in `meta.adoption.asset_uuids` and which
have no row yet. Adopted rows are never written, updated or flagged.

### 5.6 Legacy Mongo projections **(architect)**
`LegacyArtifacts` / `LegacyApprovals` (`WH\mongo\legacy_projection.py`) return `{"status": "skipped", "reason":
"adopted project"}` when the project has a registry whose v1 carries `meta.adoption`. Code, not `WAREHOUSE_LEGACY_VIEW`,
so a misconfigured host cannot modify the old documents. The registrar also runs with `WAREHOUSE_LEGACY_VIEW=0`.

---

## 6. DSQL writer and registrar (problems 1, 6)

### 6.1 Who writes today (from code)
- `DsqlPromoter` runs inside whatever process calls `Warehouse.approve` with `WAREHOUSE_DSQL_ENABLED=1`
  (`WH\config.py:56-60`): today the agent-host Metatron batch (`AG\agents\metatron\batch.py:392-393`) or a CLI. Its
  connection is `WAREHOUSE_DSQL_USER` with an IAM token, `admin` allowed (`WH\dsql\connect.py:8-10, 113-114`). It has
  never connected (DSQL.md:4-6).
- The Fargate service is read-only by construction: `config.py:178-180` refuses `admin`, default user
  `warehouse_reader` (`:44`), backends say "v1 READ ONLY" (`backends.py:7`).

### 6.2 `LegacyCatalogWriter` (D3) **(architect)**
NEW `WH\dsql\legacy_writer.py` + `legacy_sql.py` (statement constants, as `sql.py`), a projection following APPROVED
`registry` versions:
- Rows: one `assets` row per look (v1 dressing has one default look, so one row): `id` = look uuid, `parent_id` = asset
  uuid, `project_id`, `name` = the human name, `code` = the minted dressing code, `asset_type_id` / `asset_category_id`
  resolved from the project's types / categories (`TYPES_FOR_PROJECT`, `CATEGORIES_FOR_PROJECT`), `status` = 'active',
  `meta` per D27 (only the keys the project's own rows carry: `label`, `is_default`, `discriminator`; no `metatron`
  key - provenance lives in our store's registry only), `created_by` NULL (the writer cannot resolve `users` and must
  not: the reader role is denied `users`, `133-slice-plan...md:63-64`), `description` = `variant_description`.
  (updated 2026-11-28 per lead answers 1, 2; D27)
- Links: for each `dressing.sequence_ids`, the sequence's LIVE shots (the read rule of `get_sequence_shots`,
  `catalog.py:274-283`) -> `asset_shot_links(asset_id = look uuid, shot_id, status NULL, created_by NULL)`.
- Idempotent: ids are the registry's uuids; `INSERT ... SELECT ... WHERE NOT EXISTS (SELECT 1 FROM assets WHERE id = x.id)`
  - it does not rely on a PK we have not seen. Links likewise on `(asset_id, shot_id)`.
- Never: UPDATE or DELETE of any row it did not insert; any write to an adopted uuid; any `projects`,
  `asset_types`, `asset_categories`, `sequences`, `shots` write.
- Before writing: checks that every target uuid is absent, or already written by our store's registration for that
  key - a uuid that exists otherwise refuses. (There is no fingerprint re-check: dropped, lead answer 12.)
  (updated 2026-11-28 per lead answer 12)
- Chunked like the promoter (<= 1,000 rows / transaction, OCC retry on 40001) - mechanics reused, statements new.

### 6.3 Row shape for born-in-ours projects (D4) **(architect, Q2)**
Recommended: the same look-row shape on deployed clusters. Reason: the browser lists every row
(`catalog_sql.py:39-43`), so parent + child would show each asset twice; the description join already handles look ids
(`asset_description.py:128-157`). The shape is recorded per project in our store by adoption (`row_shape`); the writer records nothing: D27 fixes the
look-row shape, so there is nothing to detect or store on its first run (updated 2026-11-28, orchestrator #3; corrected 2026-11-30: the row shape is fixed, the writer never records it).

### 6.4 Registrar service (D5) **(architect, Q3)**
- Same WH image, a second Fargate service with its own task role. API Gateway routes `/v1/{env}/http/registry/*` to it;
  everything else stays on the read service. No new launcher variable (same `MVL_WAREHOUSE_URL`).
- Its config adds a `writer` block per environment: DSQL DB role `catalog_writer` (IAM role
  `warehouse-dsql-catalog-writer`, `dsql:DbConnect` on that cluster only), Mongo URI env name for a user limited to
  `breakdown_*` (no READ on `projects` / `artifacts`; answer 3, D28: the registrar never reads legacy collections).
  (updated 2026-11-28 per lead answer 3) The read service's config refuses a `writer`
  block (new config rule `R-writer`), so the internet-facing read process never holds write credentials.
- Proposed grants (the lead runs them; lead owns DSQL):
  `GRANT SELECT ON projects, asset_types, asset_categories, sequences, shots, warehouse_schema_version TO catalog_writer;`
  `GRANT SELECT, INSERT ON assets, asset_shot_links TO catalog_writer;` - no UPDATE, no DELETE.
- Authorization (D6, answer 4): live `projects` has no `org_id` (`133-slice-plan...md:158`), so `authz.authorize_write`
  cannot run. Lead: "any imaginarium user to whom the project is visible through the launcher can register into a
  project" **(lead ruling 2026-11-28)**. The registrar calls the Imaginarium project-list API (`imaginarium_api_url`,
  `LAUNCHER\core\config.py:229, 238`, Cognito-authorized) with the caller's own token, SERVER-SIDE, and refuses unless
  the project is in that user's list; a client claim is never trusted. `[unverified]` the list API's response shape.
  (updated 2026-11-28 per lead answer 4)

### 6.5 `register_assets` tool (contract)
`Tool("register_assets", group="registry", surfaces={"http"}, mutation="write", allowed_actor_classes={"artist"})` -
HTTP only because the middleware classes every MCP call as `agent` (`WH\server\middleware.py:133`).
```
Request  {project_id: uuid, sequence_id: uuid, registration_key: str (proposal_id + ":" + revision, <=128),
          proposal_id: str, accepted_at: UTC ISO,
          items: [{dressing_id, code, name, type: "props", category, reason, citations: [Citation...],
                   size_cm: {w,d,h} | null, reuse_asset_id: uuid | null}]  (1..60)}
Response {env, registration_key, status: "registered" | "already_registered",
          registry: {script_id, version}, assets: [{dressing_id, code, asset_uuid, look_uuid, catalog_id,
          reused: bool}], links_added: int, projection: {"status": "projected" | "pending", ...}}
Errors   409 not_adopted | registry_draft_pending | code_taken | ambiguous_reuse; 422 category_missing |
         invalid_code; 403 not_project_member; 503 unreachable
```
(updated 2026-11-28 per lead answers 8, 12: `stale_adoption` removed; `not_adopted` added - the error name is main agent)
Flow (one request): verify token -> membership (6.4) -> project adopted? else 409 `not_adopted` (D26) -> base = the APPROVED registry
version; refuse `registry_draft_pending` if the head is a newer unapproved draft (approving on top of it would either
drop or silently approve someone's unreviewed edit) -> idempotency: if a version's `meta.registration.key` equals the
key, return `already_registered` with its result -> build `registry_edit/1` (`add_asset` per new item, with ONE default
variant `<asset_id>__v_default`, descriptors `derived`) -> `validate_registry_edit` -> stamp `origin` / `dressing`
(code-owned) -> `save_registry(actor=<sub>, actor_class="human", meta={registration: {...}})` -> `approve(actor=<sub>,
actor_class="human", principal=Principal(sub))` -> the legacy writer projection runs. `accepted_by` comes from the
verified token's `sub`, never from the body. Reuse items add no registry asset; the registrar writes only their links
(D25).

---

## 7. Accept call chain and failure semantics (problem 6) **(architect)**
```
C++ STheatreEnvProposalPanel "Accept" (user click; doc 137 section 7)
 -> theatre_dispatch stagelib.accept_env_proposal(stage_path, proposal_id, expected_revision)  [write-stage, agent-refused]
    1-7 doc 137 section 4 (preconditions, publish built previz locally, backup, ONE master write, undo record, archive)
    8 NEW: if the proposal has dressing entries: write proposal_dir/registration.json
           {registration_key, items, state: "pending"} and call assetlib.register_dressing(registration_json_path)
 -> assetlib.register_dressing  [write-asset, agent-refused; theatre_py -> _warehouse client, _auth ID token]
 -> POST {MVL_WAREHOUSE_URL}/http/registry/register_assets  (registrar, section 6.5)
 -> MT validate_registry_edit -> WH Warehouse.save_registry + approve (Mongo) -> LegacyCatalogWriter (DSQL)
```
- Master first, registration second. Accept is the user's layout decision; it must not depend on a remote service
  being up. After a successful master write, a failed registration leaves `registration.json` `state: "pending"` (with
  the error) in the archived proposal folder, the panel says "Placed. 9 dressing items not yet in the catalog: Retry",
  and `theatre:catalogAssetId` on those slots stays empty until it succeeds (then a write-stage, agent-refused
  `stagelib.stamp_catalog_ids` sets them; additive attribute, no format bump - doc 137 section 4).
- Registration never runs before the master write: a registered-but-never-placed item would be a catalog asset the
  director rejected.
- Retry = the same `registration_key`; the registrar answers `already_registered` (6.5), and the writer's inserts are
  idempotent by uuid, so a retried Accept never mints duplicates. A `projection: pending` answer is repaired by the
  registrar's `resync` (WH `Warehouse.resync`), not by Theatre.
- Undo of Accept (doc 137 step 6) restores master; it does NOT unregister (the catalog is shared). The dialog says so.

---

## 8. Warehouse reads our store (R2) **(architect)**
- `WH\mongo\asset_description._registry_or_none` (`:169-179`): first our store's APPROVED registry for the project
  (read-only `MongoBreakdownStore`, new read-only helper `our_registry(db, project_id)`: the registry key with an
  approved version; more than one key -> the one whose approved version is newest, logged `[unverified against
  METATRON.md P11 "one lineage per project"]`), else the legacy `stage2_registry` as today. Matching by catalog id is
  unchanged (`registry_matches_by_catalog_id`), so look-uuid rows join for both. For an adopted project, unplaced
  descriptors from `meta.adoption` are appended under their look (D8).
- `metatron_reads.MetatronMongo` gains no writes. The read service's Mongo user needs `find` on `breakdown_versions` /
  `breakdown_heads` `[unverified: today's deployed user's grants]`.
- New MCP read tools (section 9) read the same way.

---

## 9. Warehouse MCP tools for agents (K8)

### 9.1 Script reads (MCP + HTTP, group `script`, read)
Each takes `project_id` (from the request context, never the model - the host fills it, as `RunContext.project_id`):
- `get_scene_context {project_id, sequence_id}` -> `{scene: {scene_id, heading, int_ext, time_of_day, synopsis, mood},
  setting_context: {...} | null, setting_source: "ours" | "legacy" | "none", assets: [{asset_uuid, look_uuid, name,
  type, origin, description}], beats: [...]}`. Maps DSQL `sequence_id` -> scene via the sequence row's `scene_number`
  `[unverified: scene_number is the join on legacy projects; it is text "65" on beta]`.
- `get_registry_summary {project_id}` -> the summary shape of `Warehouse.get_registry` (`service.py:258-266`).
- These replace AG `sources/tools.py` script tools.

### 9.2 Image reads (MCP only, group `images`, read) (updated 2026-11-28 per lead answer 5)
- `find_images {project_id, scope: "location"|"prop"|"frame", subject: str}` -> `{images: [{image_id, kind, locked:
  bool, created_at, width, height}]}` - no links (as `AG\sources\image_tools.py:4-8`).
- `view_image {project_id, image_id, max_px: 256..1568}` -> MCP `ImageContent` (base64, downscaled) + a text block with
  `{image_id, locked, kind}`. Needs `registry.py`'s MCP `call_tool` to pass through a content-list result (today it
  returns the dict `invoke` gives, `registry.py:187-200`); HTTP surface not offered.
- The tool returns `locked` per image; K2 is enforced by the prompts AND by Research's output validator (11.2): a size
  or count citing an unlocked image is refused.

### 9.3 `register_assets` - HTTP only, section 6.5. Not an agent tool.

### 9.4 Images and anonymous access (problem 3, Q5)
- A. Warehouse authorizes the user against the project (6.4), then calls `/images` with a SERVICE credential once
  Imaginarium adds an authorizer; until then the tools stay OFF behind a config flag `images.enabled=false`.
  Agents run without images (the ladder falls to web research).
- B. Same, but ON now against the anonymous route, with the user's token forwarded so it "is ready for an authorizer"
  (the brief's wording). This IS building on anonymous access: anyone can still call `/images` directly.
- C. Images stay in-process in the agent host (today) - contradicts K8.
**Decision (lead ruling 2026-11-28, answer 5):** "disagree, use as is for now. we'll implement the auth route and will
update the code then" - option B variant: images ON against today's `/images`. Conditions (main agent): the tools
require the caller's Cognito token; they run the same project-visibility check as 6.4 before calling `/images`; links
never reach a model; adding an Authorization header later is a one-line change. Option A (service credential) remains
the target once Imaginarium adds an authorizer. The `images.enabled=false` flag is not used. (updated 2026-11-28 per lead answer 5)

---

## 10. Agents onto the MCP (K8) and the token (problem 7) **(architect)**
- Token: Theatre sends the user's ID token on every `/chat` POST as `Authorization: Bearer <jwt>` (C++ obtains it from
  an agent-refused, never-logged theatre_py call into `assetlib._auth.get_id_token`, asking for >= 15 min remaining).
  The host keeps it for the turn only and opens `McpConnection(url=<MVL_WAREHOUSE_URL>/mcp, bearer_token=...)`
  (`AG\core\mcp_tools.py:61, 102` already supports it). No new DPAPI reader (the launcher and theatre_py already have
  one each). The launcher injects `MVL_WAREHOUSE_URL` into the agent env (`agent_env`, `LAUNCHER\core\config.py:984-1005`).
  Expiry mid-turn = a tool error "sign-in expired; send again"; the env runner sends one request per phase, each with a
  fresh token.
- `x-mihira-agent` header names the agent (`middleware.py:131`) for attribution.
- Removed from the host: `metatron_mongo.connect`, `image_lookups`, `script_lookups` (`AG\server\app.py:407-470`),
  the `warehouse` data imports in `AG\sources\`, and `METATRON_MONGO_URI` from the launcher's agent env. Kept: Metatron
  BATCH (breakdown runs) still uses the store in-process - it runs on a pipeline host, not artist machines (Q15 asks to
  confirm). Test: an import-graph test that `mihira_agents.server` imports neither `pymongo` nor `warehouse.mongo`.
- Risk stated in 13: the host holds a token that could also call HTTP routes. Accepted by the lead with conditions
  (updated 2026-11-28 per lead answer 13).

---

## 11. Research propose mode and the list gate (K4, K5)

### 11.1 Mode **(architect)**
`AG\agents\research\agent.py` today refuses without an archive (`:56-61`). New entry: `req.parameters["mode"] ==
"propose_place"`, which skips the archive and takes, via the MCP: `get_sequence_assets` (with descriptions),
`get_scene_context` (setting_context), and `find_images` / `view_image` for LOCKED location / prop
images. Tools: web search (cap stays `MAX_SEARCHES = 15`, `research\tools.py:18`), the MCP reads, `record_place_proposal`.
Prompt reuses the "kinds of thing such a room usually has" sweep text of `skills\inventory-interior\SKILL.md:33`
as the CANDIDATE generator, then requires sources per item.

### 11.2 Output `place_proposal/1` (validated in code; a refused record is a tool error the model must fix)
```
{format, sequence_id, setting: {era, place, means, age_of_occupant, from: "setting_context"|"assumption", note},
 core_functions: [{function: "sleep"|"storage"|"script_activity:<words>"|..., covered_by: [item_key], status:
                   "covered"|"unsure"}],
 items: [{item_key, name, kind: "furniture"|"fixture"|"decor"|"textile"|"lighting"|"clutter", count: int,
          reason (<=200), sources: [{title, url, kind, independent_group}], size_range_cm: {w|d|h: [min,max]},
          size_source: [source idx], plain: bool, unsure_why: str|null, ladder: "locked"|"web"|"director"|"assumed",
          matches_catalog: {asset_id, code}|null}],
 assumptions: [str]}
```
Code-checked bar (K5): `plain == true` iff >= 2 sources with distinct `independent_group` (domain) AND a cited
`size_range_cm`; an item claiming `ladder: "locked"` must cite an image with `locked: true` (else refused);
`core_functions` must include sleep + storage + the script's activity for a bedroom (a small room-type table in code,
extensible); a core function whose items are all unsure sets `status: "unsure"`. `setting.from == "assumption"` when
`setting_context` was missing (K3). The agent never declares the list final.

### 11.3 The gate **(architect)**
Shown in the Set Design environment panel (doc 137 `STheatreEnvProposalPanel`) as a new FIRST phase "Asset list",
before any geometry: the setting line + assumptions; one row per item (reason, source links, size range, plain / unsure
badge, catalog match "reuse <code>?"); unsure CORE functions are listed as questions at the top. Controls: strike, add
(free text -> a re-run of propose mode for that item only), "you decide" on an unsure core function (records an
assumption), Go. Go is a user act: C++ calls `stagelib.set_env_plan_dressing(proposal_id, expected_revision, items,
approved_by_sub)` - scope `proposal` (it writes only the work-area proposal, never the scene) and
`THEATRE_AGENT_REFUSED = "the director's go"`. Chat is not the gate (a chat reply cannot be pinned to a revision).

---

## 12. SetDesg's environment run (doc 137 + this), Generate It host, v001

### 12.1 Sequence (C++ `FTheatreEnvOneShotRunner`, doc 137 section 6.1 extended)
0. **List** (new): runner -> research propose mode (`surface: "environment"`, `context.phase: "list"`) -> panel gate
   (11.3) -> `set_env_plan_dressing` on Go.
1. **Plan**: `plan_environment_from_catalog` (built) + the dressing entries (12.2).
2. **Stand-ins up first**: every `build` and every dressing entry gets a sized kit stand-in in the proposal
   (doc 137 "stand-ins first"; size = catalog bounds, else the dressing item's size-range midpoint, else the kit
   default with an assumption logged).
3. **Layout**: `EnvironmentSetDesgAgent` with `propose_env_place|move|remove` (doc 137 6.2), entries = script assets +
   dressing entries.
4. **Builds in the background**: script props (`build` entries) one at a time as Generate It v001 (12.3). Dressing items
   stay stand-ins in v1 (K6 builds script props only).
5. **Review**: Accept / Reject (doc 137), registration (7).

### 12.2 Dressing entries in the plan (problem 8, D17) **(architect)**
Plan entry gains `source: "script" | "set_dressing"`, and for dressing: `asset_id: null`, `dressing_id: "dr_<n>"`
(proposal-local, minted by `set_env_plan_dressing`), `code` (D18, minted against the listing's codes + the proposal's,
so it is unique before registration), `size_range_cm`, `reason`, `citations`. `propose_env_place` takes `entry_key` =
an `asset_id` OR a `dressing_id` that is IN the plan; anything else refuses. Stand-in prims carry
`theatre:blockoutTag = <code>` and, after registration, `theatre:catalogAssetId`.
Skill: doc 137's `environment-one-shot` text "place only planned assets, never dress" becomes "place only planned
entries; dressing entries in the plan were researched and approved by the director; never add an entry". The
layout agent still cannot invent: the plan is written only by `plan_environment_from_catalog` and
`set_env_plan_dressing` (both agent-refused). `interior-brief` stays unloaded on this surface (doc 137 6.3).

### 12.3 v001 written by the room run (problem 10, D19; amends doc 135) **(architect)**
Agreed by the lead (answer 15); Metatron breakdown runs only on the cloud, never on artist machines (updated 2026-11-28
per lead answer 15).
- Writer: the C++ runner, through the EXISTING `generate_version_begin(direction=...)` / `generate_version_finish`
  (`TP\assetlib\generate_version_begin.py:10-11`, agent-refused). No second writer of `session.json`.
- `direction` for a room-built version: `"Built with the room (environment one-shot, <seq>, proposal <id>): <the
  asset's catalog description first line>."` - satisfies "direction recorded as built with the room". If the window
  already has a session for that code with a `building` version, the runner skips the build ("already building").
- Readiness: the runner raises `FTheatreGenerateEvents::OnVersionReady(Key, Version)` (new multicast in TheatreEditor)
  after `_finish(state=ready)`; the host (12.4) opens or refreshes the tab. Re-opening the editor rebuilds tabs from
  `session.json` (state `ready` versions without an approve).
- Approve stays the only publish (doc 135, `generate_approve`, T: + local, write-once).

### 12.4 Generate It dockable host (K7, D20) **(architect)**
- `STheatreGenerateHost` (TheatreEditor): a nomad dock tab spawner `TheatreGenerateHost`; one `SDockTab` per asset key
  `<type>/<category>/<code>`, each hosting today's `STheatreGenerateWindow` content refactored into
  `STheatreGenerateTab`.
- One live preview world: `FTheatreGeneratePreviewPool` owns at most ONE preview scene; a tab becoming foreground
  (`SDockTab::SetOnTabActivated`) takes it (the previous owner releases and drops its components); a hidden tab keeps
  only its state (session key, selected version, camera). Rebuild on return = reload the selected version's draft.
- The standalone window entry (asset library "Generate It") opens / focuses the host tab for that asset.

### 12.5 Approve vs the room's Accept (D21) **(architect)**
- Approve BEFORE Accept: the proposal entry for that code is re-rendered to the published catalog payload (new
  proposal op `swap_to_published`, written by the agent-refused approve path, not the agent); no sweep, master
  untouched.
- Approve AFTER Accept: the slot in master is a previz placeholder tagged with the code; the existing sweep swaps it
  (doc 137 section 4 "After Accept"; its "Sweep approved assets" helper).
- Approve paths come from DSQL: `get_asset_path(proj, <catalog category>, <type>, <code>)` with the site helper
  (`PROJECTS_ROOT_DIR`, updated 2026-11-28 per lead answer 9).
  A dressing item cannot be approved before registration (it has no catalog row, so no category): Generate It refuses
  with "register first (Accept the room)". v1 does not build dressing anyway.

### 12.6 Dependency on doc 137 S0
Everything in 11.3 and 12 that composes a proposal (stand-ins, layout, swap) depends on doc 137 S0's GO (written, not
run, `137-architecture...md:389`). Slice 0 below does not. If S0 is NO-GO, 12 moves with doc 137's fallback.

---

## 13. Risks (honest)
- **The deployed schema's constraints, defaults and row contents** (4.4): now taken from the 2026-11-28 beta dumps
  (section 0 finding 4), which slice 0.2 re-verifies; anything the dump does not show stays `[unverified]`. A fixture
  built from guesses passes every test and fails in production. (updated 2026-11-28; dumps done)
- **Adoption conversion is lossy** (D8). Legacy free-text evidence that cannot be found in an element becomes meta,
  not document. The dry run shows the count; a high count is a reason not to adopt.
- **Two Metatrons on one project at once.** Answer 12 (lead): a script analysed on Imaginarium cannot be edited, so
  there is no drift to guard; the fingerprint check is dropped (5.4). Script changes are a later open question (a).
  (updated 2026-11-28 per lead answer 12)
- **Born-in-ours projects have no deployed-schema writer for sequences / shots** (Q8). The fresh sandbox project is
  seeded; in production the acceptance scenario is reachable only for adopted projects (answer 8, D26); who writes
  born-in-ours sequences / shots is later open question (c).
- **Write authorization** rests on answer 4 (server-side check against the Imaginarium project list for the caller's
  token). Today's read service checks no membership (`133-slice-plan...md:112-113`); a write path must not copy that.
- **Token reach** (D15): an agent host holding the user's ID token could call any HTTP route that token can call,
  including `register_assets`. `actor_class` is attribution, not security (`middleware.py:46`). ACCEPTED by the lead
  (answer 13: the write goes via the user's logged-in Cognito token; no separate agent client). Conditions (main
  agent): `register_assets` is never in any agent's tool set; the host has no generic HTTP tool; Theatre calls the
  write on the user's Accept; register requires a `registration_key` naming a proposal. (updated 2026-11-28 per lead answer 13)
- **Strict format rollout**: any process with the old `metatron` package rejects a registry carrying `origin`. Every
  Metatron runner + registrar + read service upgrades together.
- **Research bar untested**: >= 2 independent sources by domain is a crude independence test (two blogs quoting one
  catalogue pass). Tune on Ron's Bedroom + one exterior (brief).
- **Cost**: 15 searches per propose call + images in context; the add-one-item re-run adds searches.
- **The `M:/` refs** authored in the sandbox are throwaway; the teardown deletes them; nothing from M: may be copied to
  a real project.

---

## 14. Slice plan

### Slice 0 (blocking, in this order where noted)
| # | What | Owner | Files | Depends | Tests (what proves it) |
|---|---|---|---|---|---|
| 0.1 | Site root | python + unreal + launcher | TP `utils\site_root.py` NEW, `assetlib\get_asset_path.py`, `ensure_dprim.py`, `querylib\report_asset_back_references.py`, `stagelib\ensure_env_assembly.py`, `utils\sync_deps.py`, messages in 3.1; SRC `Theatre\...\TheatreSiteRoot.{h,cpp}` NEW, `STheatreGenerateWindow.cpp`; LAUNCHER `services\sync\settings.py` (derive `INTERIM_STORE_ROOT`; no new launcher variable); shared `tests\data\site_root_vectors.json` | - | 3.6 (byte-identical goldens with `PROJECTS_ROOT_DIR=T:`; each call site raises unset; vectors in both languages). C++ test waits for the lead's build. (updated 2026-11-28 per lead answers 9, 14) |
| 0.2 | Sandbox | qa + data | `theatre-agents\sandbox\138\` (`compose.yml`, `gen_legacy_schema.py`, `pg-init\`, `sandbox_env.cmd`, `TEARDOWN.md`); WH `server\__main__.py` `--sandbox` | dumps already on disk (RND) | server starts in sandbox and refuses a non-loopback DSN / a prod config; `check_schema` passes on the generated schema; `warehouse_reader` INSERT fails; teardown leaves no volume / no M: |
| 0.3 | Provenance + guard | python (MT + WH) | MT `formats\registry.py`, `schema\`, `validate\registry.py`; WH `service.py`, `mongo\asset_description.py`, `dsql\mapping.py` | - | old documents (no `origin`) still validate; a model `AssetIn` with `origin` is refused; a sweep plan deleting / merging-from a dressing asset -> `protected_set_dressing`; `save_registry(actor_class="system")` dropping one -> refused; `human` path allowed only with the flag |
| 0.4 | Adoption | data + python | WH `adopt.py`, `cli.py`, `mongo\legacy_projection.py` (skip); MT `import_legacy\{script,registry}.py` NEW; RND `dump_registry_shape.py`, `dump_asset_rows.py`: dumps DONE 2026-11-28 (main agent ran them read-only on beta) | the two dumps (done); 0.2 | on the `adx` fixture: every asset + look uuid in v1 equals the legacy one; two concurrent adopts -> one v1, the loser re-reads; legacy `projects` / `artifacts` byte-identical before/after (hash of every doc); dry run writes nothing (store + PG row counts unchanged); a non-look-row DSQL pattern refuses |
| 0.5 | Legacy writer (the "match") | data + backend | WH `dsql\legacy_writer.py`, `legacy_sql.py`, `config.py` (wiring); registrar config + `register_assets` (`server\tools\registry.py` NEW, `server\config.py` `R-writer`) | 0.3, 0.4 | **adopt-then-match proof on `adx`:** register 9 items -> exactly 9 new `assets` rows, each `id` = its look uuid, `parent_id` = its asset uuid, no parent row, every adopted row byte-identical (row hash before/after), links only to live shots; `get_asset_browser_listing` lists 9 more, all `missing` in theatre_py's listing; `get_asset_detail` renders the dressing description; retry with the same key -> `already_registered`, row count unchanged; a non-adopted project -> 409 `not_adopted`, nothing written; a caller whose Imaginarium list lacks the project -> 403; a statement audit (pglast) shows no UPDATE / DELETE |
| 0.6 | Warehouse reads our store | backend | WH `mongo\asset_description.py`, `mongo\our_reads.py` NEW | 0.3 | fresh `rbx`: descriptions from our store; adopted `adx`: ours wins over legacy, unplaced descriptors rendered; legacy-only project (no store docs): unchanged output (golden) |

### Parallel slices (after slice 0; owners in brackets)
| Slice | What | Files | Depends | Tests |
|---|---|---|---|---|
| P1 [backend] | MCP script + image tools; content-list MCP results | WH `server\tools\script.py`, `images.py`, `server\registry.py` | 0.6; images ON with the visibility check (answer 5), not behind a flag | tool schemas; project scoping (404 on another project); `view_image` returns `ImageContent`; image tools refuse a caller whose Imaginarium list lacks the project (updated 2026-11-28 per lead answer 5) |
| P2 [python] | Agents onto the MCP; token per request | AG `server\app.py`, `sources\*`, `core\context.py`; SRC `TheatreAgentChatShared` (header); TP agent-refused token call; LAUNCHER agent env | P1 | import-graph test (no pymongo / warehouse.mongo in the host); a turn with no token refuses data tools with a clear message |
| P3 [python] | Research propose mode + `place_proposal/1` validator | AG `agents\research\*`, new skill text | P1 (reads) | validator unit tests for the bar, the locked rule, core functions; a scripted run on `rbx` yields >= 8 items with reason / source / size (sandbox, real searches) |
| P4 [python + unreal] | The gate + dressing plan entries + `set_env_plan_dressing` + `register_dressing` + Accept step 8 + Retry | TP `stagelib\set_env_plan_dressing.py`, `accept_env_proposal.py`, `assetlib\register_dressing.py`; SRC env panel "Asset list" phase | doc 137 S3/S4/S6; P3; 0.5 | proposal round trip; `propose_env_place` refuses a non-plan key; Accept with the registrar down -> master written, `registration.json` pending, Retry succeeds, no duplicate rows |
| P5 [unreal + python] | Generate It dock host, preview pool, `OnVersionReady`, room-built v001, `swap_to_published` | SRC `TheatreEditor\Private\Generate\*`; TP `assetlib\generate_*` (direction text only), proposal op | doc 137 S6 | automation: one preview world with 3 tabs; tab switch rebuilds; v001 row written once by the runner; waits for the lead's build |
| P6 [qa] | Ron's Bedroom end to end in the sandbox (Python half) + runsheet for the lead's editor half | `sandbox\138\e2e_*.py`, `.crew\RUNSHEET-138.md` | all | the acceptance list of brief 138, items that do not need the editor run unattended; the rest is a full pasteable block for the lead |
| P7 [qa] | Sandbox teardown | `TEARDOWN.md` | P6 | `teardown.log` has every step DONE |

---

## 15. Open questions for the lead

### Lead answers 2026-11-28
1. Agree: a narrow, insert-only `LegacyCatalogWriter` for the live schema; `DsqlPromoter` stays for v2 **(lead ruling 2026-11-28)**.
2. Agree: look-row shape for every project on the live clusters **(lead ruling 2026-11-28)**.
3. Agree: a separate registrar service with its own IAM role `warehouse-dsql-catalog-writer`; a DSQL role
   `catalog_writer` with INSERT on `assets` + `asset_shot_links` only (plus the SELECTs of 6.4); a Mongo user limited to
   `breakdown_*`. The lead runs the grants; agents only write the grant scripts and runbook **(lead ruling 2026-11-28)**.
4. Agree, with a caveat. Lead: "any imaginarium user to whom the project is visible through the launcher can register
   into a project". Implemented SERVER-SIDE against the Imaginarium project list visible to the caller's token (the list
   the launcher shows); a client claim is never trusted **(lead ruling 2026-11-28)**.
5. Lead: "disagree, use as is for now. we'll implement the auth route and will update the code then". Image tools are ON
   and call `/images` as it is today **(lead ruling 2026-11-28)**. Conditions **(main agent)**: the warehouse image tools
   require the caller's Cognito token; they run the same project-visibility check as item 4 before calling `/images`;
   links never reach a model; adding an Authorization header later is a one-line change.
6. Agree: keep unverifiable old descriptors word for word **(lead ruling 2026-11-28)**.
7. Agree: refuse an unknown category and name it **(lead ruling 2026-11-28)**.
8. Agree: v1 set dressing is for adopted projects only **(lead ruling 2026-11-28)**.
9. Agree: use `PROJECTS_ROOT_DIR` (no `MVL_SITE_ROOT`). Remove every `"T:"` fallback; a missing value is an error naming
   the variable. In the sandbox, `PROJECTS_ROOT_DIR=M:` **(lead ruling 2026-11-28)**.
10. Agree: refuse UNC site roots in v1 **(lead ruling 2026-11-28)**.
11. The first real adoption is gen63 (lead: "a full fledged project with a dcc built terrain and stuff") **(lead ruling 2026-11-28)**.
12. Not a valid scenario; dropped. Lead: "once a script is analyzed on imaginarium, no further edits can be made to it.
    if there is a script change, the user literally has to start a new project for it." No fingerprint guard and no
    re-adoption in v1. Recorded as a LATER open question (a, below) **(lead ruling 2026-11-28)**.
13. Lead: "let it be written via the user's logged in cognito token". No separate agent Cognito client **(lead ruling
    2026-11-28)**. Conditions **(main agent)**: `register_assets` is never in any agent's tool set; the agent host has no
    generic HTTP tool; Theatre calls the write on the user's Accept, with the user's token.
14. Agree: the launcher's `T:\.theatre-store` is in scope; the atlas service's share prefixes are not **(lead ruling 2026-11-28)**.
15. Agree with the doc 135 amendment. Lead: "metatron's breakdown only happens on the cloud for imaginarium" **(lead ruling 2026-11-28)**.

The original questions follow unchanged, for the record.

1. **DSQL writer for the deployed clusters.** `DsqlPromoter` targets the v2 (V0001) schema, which no deployed cluster
   has (no `source_ref`, no `org_id`); it has never connected. May we build a new, narrow writer for the deployed
   schema (`LegacyCatalogWriter`: INSERT-only of new look rows + links), leaving `DsqlPromoter` for a future v2 cluster?
2. **Row shape for projects born in our Metatron, on deployed clusters.** Your ruling says "our promoter's own shape"
   (parent row + child rows). On the deployed schema the browser lists every row, so each asset would appear twice.
   Recommended: the same look-row shape as hem for every project on deployed clusters. Agree?
3. **Writer identity.** A separate registrar service (same image, own Fargate task) with a new IAM role
   `warehouse-dsql-catalog-writer`, a new DSQL role `catalog_writer` (SELECT on projects / types / categories /
   sequences / shots / schema version; SELECT + INSERT on assets and asset_shot_links; no UPDATE / DELETE), and a Mongo
   user with write on `breakdown_*` only. You run the grants. Approve?
4. **Who may register into a project?** Deployed `projects` has no `org_id`. Proposed: the registrar checks the
   project is in the caller's Imaginarium project list (their own token). Or: any signed-in user of the environment,
   as reads are today?
5. **Imaginarium images** (`/images` has no auth): A) image tools OFF until Imaginarium has an authorizer, then the
   warehouse calls it with a service credential after its own project check (recommended); B) ON now, anonymous, user
   token forwarded; C) keep images in the agent host (contradicts "every agent read through the warehouse MCP").
6. **Adoption loss.** Old registry descriptors whose quoted text cannot be found in a script element: keep them
   verbatim beside the adopted registry and show them in descriptions (recommended), or refuse to adopt that project?
7. **A dressing item whose category does not exist in the project's DSQL categories:** refuse the registration and
   name it (recommended, no new grant), or let the writer create `asset_categories` rows (one more write grant)?
8. **Projects born in our Metatron have no writer for their sequences / shots / links on the deployed clusters.**
   Who writes them in production (extend the narrow writer, Imaginarium, or wait for v2)? Until then the sandbox seeds
   them and only adopted projects can get set dressing in production.
9. **`PROJECTS_ROOT_DIR` already holds "T:"** and is read as the publish store by show-sync's dependency check. Retire it
   in favour of `MVL_SITE_ROOT`, or keep both (launcher sets both; a mismatch warns)?
10. **UNC site roots.** v1 accepts only a drive root (`T:`), so authored references stay `T:/...` byte for byte. A site
    that mounts the store only as `\\server\share` would author new reference spellings: a scene-format change. Refuse
    in v1 (recommended)?
11. **The first real adoption** (hem or gen63): you run `python -m warehouse.cli adopt --project <id> --dry-run`, read
    the listing, then run it without `--dry-run`. Agree, and which project first?
12. **Old registry changes after adoption:** v1 refuses every registration on that project until re-adopted by you.
    Acceptable, or do you want an automatic merge later?
13. **Token reach.** The agent host will hold your ID token for a turn, which can call HTTP routes too (including
    registration). Accept that (attribution, as today), or set up a separate Cognito app client for agents so their
    tokens are refused on write routes?
14. **Other `T:` literals found** outside the brief's list: the launcher's show-sync interim store (`T:\.theatre-store`)
    and the theatre-agents atlas service's share prefixes. In scope for this change?
15. **Doc 135 amendment:** the room run creates v001 itself through the editor's existing begin / finish calls, with
    the direction "Built with the room (environment one-shot, <seq>, proposal <id>): ...". Agree? And confirm Metatron
    breakdown runs (which keep a Mongo connection) never run on artist machines.

Doc 137 question 1 is NOT open - the lead ruled "q1 yes" on 2026-11-26 (doc 137 section 0): previz may carry
environments and vehicles. Doc 137's S0 spike is still unrun and still blocks section 12's proposal work (P4, P5).

### Later open questions (raised 2026-11-28)
- (a) How do Theatre / our Metatron handle script changes and updates? (from answer 12: a script analysed on Imaginarium
  cannot be edited; a script change is a new project there.)
- (b) The theatre-agents headless harness (`C:\dev\python\theatre-agents\service\headless\session.py:48`) sets
  `PROJECTS_ROOT_DIR` to a LOCAL project root, so after answer 9 a headless session's site root would be that local
  path (a drive-root-only helper refuses `C:/projects`, so it fails loudly at catalog placement, not silently). Keep,
  fix or retire the harness? (main agent)
- (c) Who writes a born-in-ours project's sequences / shots / links on the live clusters? (deferred by answer 8)

---

## 16. As built 2026-11-30

What the code does now, checked against the files named. Where this section and an earlier section disagree, this
section wins. Tags: (lead ruling 2026-11-30), (main agent), (engineer, unruled).

### 16.1 Image ids
- `view_image` takes an `image_id` of the form `<product>@a:<look id>` for a concept image of an asset look, and
  `<product>@s:<shot id>` for a storyboard frame. The part after the `@` lets the server find the file with one narrow
  index query on any service task, with no per-run state. (main agent; the lead did not object)
  Code: `warehouse\server\tools\images.py` (module docstring).

### 16.2 Research place proposal: three additions
All in `mihira_agents\agents\research\place_proposal.py`. (main agent; the lead did not object)
- Optional `count_source` on an item: source indexes backing a count, so "a count citing an unlocked image" is checkable.
  An item without it is valid.
- `unsure_why` is required (non-empty) when `plain` is false, and must be null when `plain` is true.
- A kitchen room (food preparation + storage, plus a script activity) is a default row in `ROOM_TYPES`, next to bedroom.
  Rows can still be added at runtime.

### 16.3 Adoption of old projects
Code: `metatron\import_legacy\registry.py`, `__init__.py`, `warehouse\adopt.py`. Converter is now
`metatron.import_legacy@0.2.0`.
- A visual-profile factor that no descriptor backs (gen63's `age` factors; a factor whose appearance descriptor could not
  be placed) is set to null in the adopted registry and kept word for word in
  `meta.adoption.unbacked_profile_factors` as `{look_uuid, factor, value}`. The backing check itself is not relaxed: it
  still refuses an unbacked factor anywhere else, and runs again on the result. (lead ruling 2026-11-30)
- A character of kind "object" becomes `anthropomorphic_object` when `character_fields.speaking` is exactly true, and
  `unknown` otherwise (absent or any other value counts as not speaking). The original value stays in `dropped_fields`.
  (lead ruling 2026-11-30) Any other kind outside our closed list still refuses the whole import.
- Open: the carried factors are not rendered by the warehouse's asset description reader
  (`warehouse\mongo\asset_description.py` reads `visual_profile` and has no code for `unbacked_profile_factors`).
  (engineer, unruled)

### 16.4 Catalog writer (`warehouse\dsql\legacy_writer.py`, `server\registrar.py`, `server\errors.py`)
- Only set-dressing assets are written. A new asset from a sweep on an adopted project is reported under `skipped`.
  (lead ruling 2026-11-30)
- The row's `description` is the dressing reason (`asset.dressing.reason`) word for word, never the size line. A blank
  reason refuses with 422 `invalid_registration`. (lead ruling 2026-11-30 for "not the size line"; reading "research
  summary" as the dressing reason: engineer, unruled - waiting for the lead to confirm whether the sources belong in it.)
- A dressing asset with more than one look refuses the whole registration with 409 `multi_look_dressing`, naming each such
  asset. Nothing is written. (lead ruling 2026-11-30)
- The row name is the asset's plain human name. The rule for a second look's name is not ruled, which is why this refuses.
- The writer also refuses (`catalog_shape`) unless every existing row of the project has meta with exactly the keys
  `label, is_default, discriminator`, in that order, written compactly. (engineer, unruled)
- New rows' `meta.discriminator`: NOT YET DECIDED. The writer passes the look's discriminator through, and a v1 dressing
  look has none, so it writes null. The project data is mixed: gen63 rows by asset type are props / vehicles /
  environments `{"kind":"base"}`, two environment rows `{"kind":"state","value":...}`, characters
  `{"kind":"default","value":"baseline"}`; hem's rows are null. Waiting for a lead ruling. Recommended (main agent):
  match the discriminator the same asset type's default looks carry, and refuse when those disagree.
- Links are recomputed on each approval, from the sequence's live shots.

### 16.5 Script reads and project visibility
- `get_scene_context` and `get_registry_summary` now run the shared fail-closed project visibility check before reading:
  403 `not_project_member` if the caller's own project list lacks the project, 503 `unreachable` if the check cannot be
  made. (lead ruling 2026-11-30) Code: `warehouse\server\tools\script.py`.

### 16.6 Deploy
- Pillow is pinned in `warehouse\deploy\constraints.txt` (12.3.0) and smoke-imported in `deploy\Dockerfile`, so a missing
  Pillow fails the image build rather than the first `view_image`. Deploying is the lead's.

### 16.7 Corrections made to earlier sections (2026-11-30)
1. 5.1: only the old `mapping.py` carries `origin` into `meta.metatron`; the new writer writes no such key.
2. 6.3: the row shape is fixed (D27); the writer records nothing on first run.
3. Section 0 finding 4: `Discriminator.kind` is an open string; the failure is the required `value` missing on 11
   gen63 `{"kind":"base"}` looks.
4. Name rule: both rows of the multi-look parent carry a lower-cased label suffix, not only the non-default one.

Items 1-4 had already been reworded on 2026-11-28; this pass checked each against the code and tagged them.
