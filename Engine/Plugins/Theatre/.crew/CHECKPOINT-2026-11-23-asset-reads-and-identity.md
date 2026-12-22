# Checkpoint 2026-11-23: theatre_py asset reads, agents, identity and environments (ideation, nothing built)

Status: ideation paused by the lead ("save this as a checkpoint and let's get back to the tests"). No code changed.
Resume here.

## The lead's plan
Rip the database dependencies out of theatre_py and have theatre-agents (via MCP) do the reads; then remove the
hardcoded database dependencies on the theatre-agents side too.

## Findings (verified from disk 2026-11-23)
- The database code is in **assetlib**, not querylib. querylib is all local USD/scene reads. assetlib: `_records.py`
  (paged `/records` client), `_auth.py` (launcher Cognito token), `fetch_types`, `fetch_asset_categories`,
  `fetch_categories_for_type`, `fetch_assets`, `fetch_assets_for_type`, `fetch_project`, `fetch_from_api` (~900 lines).
  C++ callers: `TheatreStatics.cpp:856-931` (asset browser: `fetch_assets`, `fetch_categories_for_type`,
  `fetch_assets_for_type`; plus `get_asset_path`). Synchronous on the game thread.
- theatre-agents reads Imaginarium's Lambda `/api/v1` (Cognito `ap-south-2`, hardcoded `DEFAULT_CLIENT_ID` /
  `DEFAULT_REGION` in `warehouse/imaginarium/rest_reads.py`, service login `IMAGINARIUM_EMAIL`/`PASSWORD`), the
  Metatron registry (Mongo) and DSQL promotion. theatre_py reads the generic `/records` API (`us-east-1`, no authorizer).
  Lead: same database behind both APIs.
- **The MCP route for exact reads is circular today.** The only MCP asset tools are Theatre MCP's `fetch_*` /
  `get_asset_path` / `get_type_for_asset`, generated from `theatre_tools.json` (`theatre_py/mcp_server/tools_generated.py`)
  and run in the editor over `/exec`, i.e. theatre_py's assetlib itself.
- **Imaginarium MCP does not exist.** Ratified as a design (`mihira_agents/docs/TOPOLOGY.md` T2, T5, T6); METATRON.md:
  tool names fixed, "until then everything runs in-process". Its planned surface (`warehouse/service.py`) is Metatron
  only: scripts, breakdowns, registry, beat sheets, shot lists, approvals, id minting. No catalog reads.
- Server-side half exists: `C:\dev\python\mvl-api-common` (Lambda layer) `queries/` has shared SQL for projects, assets,
  catalog, sequences, shots over the common DSQL.

## Gap list
| # | Gap | Fix lives in |
|---|---|---|
| G1 | No Imaginarium MCP server | new service next to the Imaginarium API |
| G2 | No catalog tools: `list_asset_types`, `list_asset_categories(project)`, `list_assets(project, type, category)` (paged to completion), `get_asset(id)`, `get_project` | Imaginarium MCP over `mvl-api-common` queries |
| G3 | A short list can't be told from a complete one (`/records` has no total). Catalog tools return `complete: true` or fail | tool contract |
| G4 | `get_asset_path` is studio convention (T: layout), not a DB dependency: stays in theatre_py | theatre_py, unchanged |
| G5 | Metatron variant `uuid` = `assets.id`: needs a contract test | warehouse contract suite |
| G6 | theatre_py keeps a thin MCP client for the asset browser; agents call the same tools; no LLM in an exact read | assetlib reduced to a client |
| G7 | **Live hole:** `fetch_from_api` takes any method (POST/PUT/DELETE) against the no-authorizer API, and Theatre MCP exposes it. Jeeves won't bind it (unscoped) but a harness client straight on Theatre MCP can | mark `THEATRE_AGENT_REFUSED` now (offered, lead not yet answered); delete with assetlib |

## Lead's answers to the strawman
1. Different APIs, same database: conceded.
2. Exact reads = deterministic MCP tools (agent or direct call): agreed, given G2.
3. Editor blocking on a synchronous call: fine for now.
4. Agent host as a hard dependency: fine.
5. Decouple the agents (and studio identity) from Imaginarium's login: the launcher's Cognito pool IS Imaginarium's.
6. Three databases (dev / beta / prod) on three separate AWS setups, endpoints hardcoded by web devs.

## Recommendation on 5 + 6 (proposed, not ruled)
- Keep the three environments separate (correct isolation); fix discovery, contract and identity ownership instead.
- **The environment name is the only input:** the launcher picks `MVL_ENV` (default prod) and injects the resolved
  endpoints; theatre_py and theatre-agents read the environment only, no URL defaults in code, missing = loud failure.
- **Discovery document per environment** on a pipeline-owned domain (API base, MCP URL, issuer, client id, region,
  minimum client version); the web deploy publishes into it; the launcher caches the last good copy. (SSM
  `/imaginarium/frontend/<env>/api-base-url` exists but artists have no AWS credentials.)
- **Identity belongs to people, not environments:** move the user pool into a pipeline-owned studio identity stack,
  ideally federated with MVLHQ AD / JumpCloud; Imaginarium, launcher, Theatre and every environment's APIs become
  clients / resource servers of that one issuer. Same issuer the write service (doc 127) should validate.
- **Agents act on the user's behalf** (pass the artist's token, T2); a machine client only for headless batch, recorded
  as its own actor class (MT6). Remove the `IMAGINARIUM_EMAIL`/`PASSWORD` login.
- **Contract tests** for the catalog tools run against each environment in the web team's CI and nightly.
- Risks: moving the pool is a one-way door (Cognito can't export password hashes; federation avoids resets); doc 127's
  write service currently validates the launcher pool - change the issuer BEFORE IT installs it; the discovery
  document needs the web team to keep publishing it.

## Open question for the lead
Federated studio identity (MVLHQ AD / JumpCloud) or a standalone studio pool? Ties to doc 127 open question 2.
