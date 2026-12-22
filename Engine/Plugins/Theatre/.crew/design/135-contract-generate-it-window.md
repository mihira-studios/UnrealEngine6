# Doc 135: Contract for the "Generate It" window (Theatre C++ / theatre_py / agent host / warehouse)

Status: CONTRACT, 2026-11-26, written by the main agent. Every slice builds to THIS text; a change here is a change to
all sides. Design (lead approved the layout: "like the layout; build it"): canvas
https://claude.ai/artifact/DvpXdg8AmPQgQwC6Y7AYvv (Main = iterating, Generating, Approve, Refused).

## 0. Lead rulings (2026-11-26, verbatim where quoted)
1. An approved generation is FINAL: "generated asset, when approved will be final. the idea is the blockout gives you a
   cheap preview, you can then use the blockout as a base mesh and use some generative model on that to generate a
   final-ish asset. or just promote this as your final asset."
2. "publish to T: too; but keep a copy on my local, as it's just faster to do this for the local worker."
3. "creatures never sit under props. we should ideally only ever build anything in props, environments, foliage and
   vehicles."
4. (NOT in this build) the set-design agent building a whole environment from its constituent assets: later slice.
Earlier the same day: the library shows every catalogued asset with `Availability` published / local / missing
(built, lead tested); "Generate It" invokes the set-design agent for non-living assets.

## 1. Who may generate
Asset types `props`, `environments`, `foliage`, `vehicles` (case-insensitive, the listing's `Type`). Anything else
(characters, creatures, ...): the library's menu shows "Generate It" DISABLED with the reason (canvas "Refused").
One rule, in theatre_py: `assetlib/_generate.GENERATABLE_TYPES`; C++ asks `generate_session_open` (`allowed`,
`refusal`) and never keeps its own list.

## 2. Where things live (local root = `UTheatreStageSettings::RootPath`, passed by C++ as `proj_root`)
- Work area, LOCAL ONLY, never T:: `{proj_root}/{proj}/work/generate/{asset_type}/{category}/{asset_code}/`
  - `session.json`: `{"schema": 1, "versions": [{"version": 1, "direction": "...", "state":
    "building|ready|failed|stopped", "created": "<UTC ISO>", "bounds_cm": [w, d, h] | null}]}`
  - `v001/draft.usda` (+ whatever the draft references). Versions are 1-based, folder `v{NNN}`.
- Approve publishes the chosen version in the STUDIO CATALOG LAYOUT that `assetlib.get_asset_path` resolves:
  - local: `get_asset_path(proj, category, asset_type, asset_code, base_root=proj_root)` and its folder,
  - site: the same with the default base root (T:).
  Written local first, then mirrored to T: by a staged copy (`<dir>/.tmp.<asset>.<uuid>` then one rename). It
  REFUSES when the T: target already exists (no overwrite; re-approval = a later versioning slice). The T: write sits
  behind ONE function (`_generate.publish_to_site`) so it can later move to the launcher's store commit.
- Payload references in shots keep pointing at T: (catalog rule, CLAUDE.md "Blockout Kit": absolute T: refs); the local
  copy is a cache for the local worker. After approval the listing reports `published` (T: wins).

## 3. theatre_py handlers (assetlib, editor only: every module `THEATRE_AGENT_REFUSED`; writers `write-asset`)
All return a JSON STRING (C++ reads them with `UTheatreStatics::TheatreExecutePythonCmdString(cmd, kwargs, ...)`).
All take `asset_type, category, asset_code, proj_root` kwargs (code = the listing's `DisplayName`).
- `generate_session_open(...)` -> `{"asset": {"name", "code", "prim_name", "type", "category", "description",
  "description_source": "metatron"|"none"}, "allowed": bool,` (`prim_name` == `code`, kept for the agent host. Lead
  2026-11-26: "don't handle spaces, instead put an error saying that this isn't a legal asset code" - a code that is not
  a USD prim name (hem "Chew s work table") is REFUSED with that message, never sanitised and never an exception;
  every writer raises the same message.)
  `{... "allowed": bool, "refusal": str|null, "versions": [...as session.json,
  plus "draft_layer": abs path, "preview_layer": abs path|null], "work_dir", "publish_dir_local", "publish_dir_site"}`.
  Never creates anything. Description via the warehouse (section 5); a warehouse failure = `description: ""`,
  `description_source: "none"`, never an exception (the window still opens). Keyword-only `describe: bool = True`
  (added 2026-11-26): `describe=False` skips the warehouse entirely - the library's menu gate passes it, because the
  gate runs on the game thread at right-click and must not wait on the network.
- `generate_version_begin(..., direction)` -> `{"version": N, "draft_layer": abs path}`: makes `vNNN/`, an empty draft
  layer (defaultPrim, metersPerUnit / upAxis as the blockout drafts use), records state `building`.
- `generate_version_finish(..., version, state)` -> the version row: state `ready|failed|stopped`; for `ready`
  computes `bounds_cm` (UE cm, W/D/H in the UE basis) from the draft.
- `generate_discard_all(...)` -> `{"removed": [versions]}`: deletes the WORK AREA versions only.
- `generate_approve(..., version)` -> `{"local_interface", "site_interface"}`: flatten the version (reuse
  `stagelib.flatten_assembly`'s checks: every part resolved, non-degenerate), publish it locally in the catalog layout
  (reuse `publish_assembly`'s wrapper shape where it fits the catalog layout; if it does not, say so in the report
  rather than inventing a layout), then `publish_to_site`. Refuses (raises, message names the path) if either target
  exists.

## 4. The agent (set-design agent, via the agent host; Theatre never calls an agent directly)
- C++ POSTs the existing chat request (`UTheatreAgentSettings::ChatBackendUrl`, shared request / NDJSON code in
  `TheatreAgentChatShared.h`) with the user's direction as the message, `conversation_id` =
  `generate:<proj>:<type>/<category>/<code>`, and `context` = `{"surface": "generate", "asset": {...as
  generate_session_open}, "version": N, "draft_layer": abs path, "proj_root": ...}`.
- The host routes `surface == "generate"` to the set-design agent with a "generate-asset" skill: build ONE assembly
  into `draft_layer` from kit primitives, sized against a ruler (the existing previz-scale discipline), from the
  description + direction (+ the previous version, if any). It never places anything on the open stage, never
  publishes, never approves.
- The existing assembly tools write to a fixed `previz/{asset}/draft` location; this build adds an explicit-draft-layer
  form (agent-scoped `proposal`/`write-asset` as the existing tools are) rather than a second authoring path.
- C++ maps the stream's `final` (`status: ok`) -> `generate_version_finish(state="ready")`, `error` -> `failed`, the
  user's Stop -> cancel the request + `stopped`.

## 5. Warehouse

**RULED 2026-11-26 (lead): "for details like listing in the asset library, or figuring out its path, it will be dsql. for
things like descriptions, we will need the mongo asset descriptions written by metatron."** So the description below
moves to Metatron's Mongo. **BUILT 2026-11-26** (warehouse `get_asset_detail`; theatre_py passes the source through):
the join is "assets.id is the same as asset_id" (lead). **Corrected 2026-11-27 (proven on gen63 beta by
`rnd/warehouse/compare_registry_ids.py`): the catalog rows are LOOK rows; `assets.id` = the registry LOOK's `uuid` and
`assets.parent_id` = the registry ASSET's `uuid` (the parent rows are not in the table). The registry `asset_id` is a slug
(`prop_binoculars`) and matches nothing.** The warehouse matches look uuid, then asset uuid (then two uuid5 rules and
`asset_id` as fallbacks) and renders the matched look. Read through the existing read-only `warehouse.mongo.metatron_reads`; the DSQL `assets.description` column is
no longer read. Rendering, lead: "go with your default, keep the quotes": `character_description` when the asset has one;
otherwise the DEFAULT live look only, as plain text for the set-design agent's prompt (`context.asset.description`):
`Look (default): <label>` + its visual-profile `key: value` lines, then `From the script:` + the descriptors as
`category: value (epistemic_status, scene_id) - "quote"` lines (empty parts omitted). Per-environment config
`metatron_mongo {uri_env, database, timeout_ms}` (the URI itself is an environment variable, never in the config).

`get_asset_detail {project_id, asset_code, asset_type?, category?}` -> `{env, asset: {id, code, name, description,
description_source, type, category, status}}`; `description_source` is `"metatron"` when the text came from Mongo, else
`"none"` (no Mongo configured for the environment, no registry, the asset not in it, nothing to render, or ANY Mongo
failure: `description: ""`, never an error). 404 when none; 409 when the code is ambiguous without type / category.

## 6. The window (C++, TheatreAssetLibrary or TheatreEditor - the implementer decides and says why)
Layout = the canvas's Main board: viewport LEFT (Lit / Unlit / Wireframe, scale figure 180 cm, Frame, "Showing vN",
size readout), panel RIGHT (asset + badge, catalog description read-only, "Your direction", "Generate version vN+1",
then "Discard all" + "Approve vN" side by side with the publish path under them, then the version list). Generating
state per the canvas's Generating board (steps from the NDJSON stream, Stop; Approve / Discard disabled). Approve opens
the confirm dialog (canvas Approve board, the open question replaced by "publishes to T: and keeps a local copy").
The viewport shows the selected version's draft layer in its OWN preview world: it must never open, modify or
sublayer the user's open stage.

## 7. Not in this build
Environment one-shot (ruling 4); re-approval / versioning of an approved asset; the generative-model refinement pass;
launcher-side store commit for T:.
