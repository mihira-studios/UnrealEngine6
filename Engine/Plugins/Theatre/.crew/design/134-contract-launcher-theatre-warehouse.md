# Doc 134: Contract between the launcher, Theatre (theatre_py) and the warehouse service

Status: CONTRACT, 2026-11-25. Written by the main agent from the lead's rulings in docs 132 (section 20) and 133.
Every slice that touches the launcher, theatre_py's asset client or the warehouse server builds to THIS text. A change
here is a change to all three; never change one side alone.

## 1. Hosts and environments (lead: "two hosts. i'll concede there")
| env | warehouse host | Cognito pool (region) | launcher app client (public, no secret) |
|---|---|---|---|
| dev | non-prod host (account 143765648353, us-east-1) | `ap-south-2_VjrtysHOV` (ap-south-2) | `lm59vqio77jhp9k4t9437kghs` |
| beta | non-prod host | `ap-south-2_VjrtysHOV` (ap-south-2) | `lm59vqio77jhp9k4t9437kghs` |
| prod | prod host (account 587769523443, ap-south-1) | `ap-south-1_axoAiJkBh` (ap-south-1) | `26naic77omaj6q778bh42legto` |

Host base URLs are NOT known until deploy (API Gateway gives them). Until then every consumer treats a missing URL as
a loud configuration error ("warehouse address not configured for <env>"), never a default.

## 2. The launcher
- **Environment setting**: a three-way switch dev / beta / prod in Settings, like the update channel (lead). Default
  `beta` until prod sign-in is verified end to end, then `prod` (main agent's default; one-line change).
- **Switching environment signs the artist out** (another pool; the stored refresh token belongs to the old one).
- **The launcher shows the environment whenever it is not prod** (a visible tag on the main window).
- **Per-environment table** in the launcher config: `cognito_region`, `cognito_pool_id`, `cognito_client_id`,
  `warehouse_url` (host base, e.g. `https://abc.execute-api.ap-south-1.amazonaws.com`), `imaginarium_api_url` (the
  Cognito-authorized Imaginarium API that lists the artist's projects). A missing value for the selected env = an
  error naming the env and key.
- **Sign-in** uses the selected env's pool + client (USER_PASSWORD_AUTH, REFRESH_TOKEN_AUTH, unchanged flows).
- **Project codes** come from the warehouse (`get_project_codes`, section 4), replacing `services/code_resolver.py`'s
  `/records` read. Same "enrich only, never enumerate" rule: codes are looked up only for the project ids the
  authorized Imaginarium API returned.
- **Launching Theatre** injects, in addition to what it injects today (`MVL_PROJECT` = code, `MVL_SCOPE`, ...):

| variable | value |
|---|---|
| `MVL_ENV` | `dev` / `beta` / `prod`. INFORMATIONAL (logs, UI). theatre_py never branches on it. |
| `MVL_WAREHOUSE_URL` | `<host base>/v1/<env>`, no trailing slash, e.g. `https://abc.execute-api.ap-south-1.amazonaws.com/v1/prod` |
| `MVL_PROJECT_ID` | the project's uuid (from the authorized Imaginarium API row, cross-checked by `resolve_project`) |
| `MVL_SEQUENCE_ID` | the launched sequence's id (the API's `sceneId` = DSQL `sequences.id`; doc 136 section 2). Absent when the launch has no sequence; never inherited from another launch. `MVL_SCOPE` is unchanged. |
| `MVL_COGNITO_REGION` | the env's pool region |
| `MVL_COGNITO_CLIENT_ID` | the env's launcher client id |

- **Token hand-off** (unchanged mechanism, proven by the old theatre_py `_auth.py`): the launcher keeps the refresh
  token in its DPAPI user-scoped store (`%APPDATA%\MihiraLauncher\secrets.dat`, service `MihiraLauncher`), and
  theatre_py mints ID tokens from it with REFRESH_TOKEN_AUTH against `MVL_COGNITO_REGION` / `MVL_COGNITO_CLIENT_ID`.
  CHANGE: the launcher stores the refresh token for the whole signed-in session, not only when "remember me" is
  ticked; "remember me" now only controls auto sign-in at the next launcher start; sign-out and env switch delete it.
  (Main agent's default; before, an artist who did not tick "remember me" had an asset browser with no login.)

## 3. theatre_py (the thin client)
- Reads `MVL_WAREHOUSE_URL`, `MVL_PROJECT_ID`, `MVL_COGNITO_REGION`, `MVL_COGNITO_CLIENT_ID`. Any missing = a clear
  error naming it; NO code defaults, NO hostnames, pool ids, client ids, table names in theatre_py.
- Calls `POST {MVL_WAREHOUSE_URL}/http/catalog/get_asset_browser_listing` with `{"project_id": MVL_PROJECT_ID}` and
  `Authorization: Bearer <ID token>`. Response: `{env, project, listing, complete, as_of}`; `listing` is the old
  `fetch_assets` JSON exactly. Applies the site's `T:` existence check client-side (`get_asset_path(...).exists()`)
  exactly as the old code did. `fetch_categories_for_type` / `fetch_assets_for_type` derive from the same listing
  (one HTTP call, cached briefly per process).
- On 401: refresh the ID token once and retry once. Timeouts: connect 5 s, read 20 s.

## 4. Warehouse tools this contract relies on (HTTP `POST /v1/{env}/http/catalog/<tool>`, same on MCP)
- `resolve_project {code}` -> `{id, code, name, status, archived}`; 404 none; 409 `ambiguous_code` with ids.
- `get_project_codes {project_ids: [uuid, ...]}` -> `{env, projects: [{id, code, name}]}` for the ids that exist, in
  the order asked (1..500 ids as sent; unknown ids omitted, never an error; never lists a project not asked for).
  Every tool response carries `env`.
- `get_asset_catalog {project_id}`, `get_asset_browser_listing {project_id}`, `list_asset_types {project_id}`,
  `list_asset_categories {project_id, type_id?}`, `list_assets {project_id, type_id?, category_id?}`.
- Every tool except `resolve_project` takes `project_id` ONLY (lead: "let's go with the id").
