# Doc 138 - Brief: SetDesg dresses the scene (research, the full asset list, build, promote)

Status: BRIEF, 2026-11-27, from an ideation session with the lead. Extends doc 137 (environment one-shot) and doc 135
(Generate It). Every point under "Key decisions" is a lead ruling from that session unless marked **(main agent)**.

## RULINGS 2026-11-28 (lead) - these supersede anything below that disagrees
1. **Our Metatron only** (`theatre-agents/metatron`). The deployed (GitHub / Imaginarium) Metatron is NOT changed and
   NOT brought to parity: by the time a project reaches Theatre it has finished its work, it cannot re-edit or
   re-break-down a project, and it will be retired (ours becomes Imaginarium's source of truth later). Set-dressing
   data goes into Mongo through OUR Metatron's store.
2. **Adopt, then match** (one-way door, lead: "yes, adopt-then-match"):
   - Adopt: the first time our Metatron touches a project the old one wrote, it imports that registry READ-ONLY as its
     version 1, keeping every original uuid (asset and look). The old documents are never modified.
   - Adopted assets are marked already promoted: our promoter never writes their DSQL rows (no duplicates).
   - New (set-dressing) rows are written in the project's EXISTING row shape. Adopted project = the old sink's shape:
     look rows only, `id` = look uuid, `parent_id` = asset uuid, no parent row - so the proven join (`assets.id` = look
     uuid) and the asset library listing work unchanged. A project born in our Metatron uses our promoter's own shape.
   - The warehouse's description / registry reads must also read our Metatron's store (versions), not only the
     legacy `artifacts` / `stage2_registry` documents.
   - Projects written by the old Metatron (gen63, hem) stay readable as today; they get set dressing only through
     adoption.
3. **No hard-coded `T:` anywhere** (lead: "let it be a config/env var based update"): one site-root setting
   `MVL_SITE_ROOT`, injected by the launcher per environment, read through ONE helper in theatre_py and ONE in C++. No
   default: missing = an error naming the variable. Today's literals: theatre_py `assetlib/get_asset_path.py`,
   `assetlib/ensure_dprim.py` (`_PUBLISHED_BASE_ROOT`, and its same-volume identity check), `querylib/
   report_asset_back_references.py`, `stagelib/ensure_env_assembly.py`, `utils/sync_deps.py`; C++
   `TheatreEditor/Private/Generate/STheatreGenerateWindow.cpp` (two fallbacks). Test fixtures using `T:/` as data stay.
   The launcher (`mvl_launcher` `_ENV_TABLE`) ships the variable in the same release. Existing USD with absolute
   `T:/...` refs is data and is untouched.
4. **Test sandbox, no T: for ~46 h from 2026-11-28** (T: is a remembered, disconnected mapping to
   `\\nas01\TheatreSandbox`; never `subst` over it):
   - `subst M: <scratch folder>`, `MVL_SITE_ROOT=M:`; M: is TEST-ONLY (anything authored under M: carries absolute
     `M:/` refs that break when the root goes back to T:). Real publishes wait for T:.
   - Docker (installed) compose: Postgres standing in for DSQL (the warehouse schema loaded) + Mongo standing in for
     Atlas. Our Metatron, the promoter and the warehouse point at them. NOTHING in AWS is written.
   - A FRESH test project (a short script with a "Ron's Bedroom" scene: Ron's bed, Ron's computer table) broken down by
     our Metatron, plus one ADOPTED project: a fixture registry + DSQL rows in the old shape, to prove adopt-then-match.
   - Teardown when testing is done: containers + volumes removed, `subst M: /d`, scratch folder deleted, each step
     logged as done.
   - Agents test Python / warehouse / Metatron end to end there. The Generate It tab host and Set Design UI need the
     lead's editor build (agents never build); those tests wait for the lead.
5. Supersedes the 2026-11-27 checkpoint ("update the old metatron and roll from there"), which is withdrawn.

## Problem
A script names only the assets the story needs. "Ron's Bedroom" names Ron's bed and Ron's computer table; a real
bedroom has a wardrobe, a chair, shelves, a lamp, a rug, posters, a toy box. Today SetDesg either builds only what the
script names (an empty-looking room), or the director hand-lists the dressing. Studios do this as an asset breakdown
pass by a set dresser. Doc 137 builds "the environment for this scene" from the script's linked assets only, and its
`interior-brief` skill forbids inferring furniture from a room's name.

## Goals
- In Set Design, "build the environment for this scene" produces: (a) a researched picture of what this place holds,
  (b) the full asset list (script assets + proposed dressing), (c) a blockout of the room from dprims and previz
  assemblies, (d) every script prop built as a real assembly and opened for approval in Generate It.
- The dressing list fits the scene's setting (era, place, the household's means, the character's age), not a generic
  catalogue room.
- Accepted dressing becomes real catalog assets (DSQL + Metatron registry), so it can be promoted like any other asset.
- All agent data access goes through the warehouse MCP; no database credentials on artist machines.

## Non-goals (v1)
- Showing Imaginarium images inside Theatre (the Generate It tab's concept panel is later).
- Characters, creatures or anything outside props / environments / foliage / vehicles (doc 135 ruling 3).
- Publishing anything to T: without the director's Approve.
- Re-approval / versioning of an approved asset (doc 135 section 7).
- Running the deployed (GitHub) Metatron and the theatre-agents Metatron on the same project at once.

## Users & key scenarios
- **Director / set designer, Set Design mode, scene open:** asks SetDesg to build the environment. Reviews the asset
  list (strike / add / go), then the room proposal (Accept / Reject, real materials, no ghosting - doc 137 D2/D7), then
  approves each script prop in its Generate It tab.
- **Scene with locked Imaginarium art:** the location's locked concept / top-down images and the scene's locked
  storyboard frames are read as the design (Inventory -> Research -> Planning); props with locked concept images are
  built from them.
- **Scene with no art:** Research works from Metatron's setting context plus web references (open-licence photos,
  references only) and proposes the list.
- **Research can't reach the bar:** the core of the room is unsure -> SetDesg asks the director; "you decide" = SetDesg
  free-wheels, with every assumption stated in the list.

## Constraints
- Agents never publish, approve or accept (CLAUDE.md agent surface; SetDesg's generate mode already encodes it).
- Publish paths come from DSQL (`get_asset_path` with the catalog's category), never from the room name.
- T: is write-once until the versioning slice: refuse an existing target.
- Warehouse runs on Fargate (doc: `project_warehouse_deployed`); its DSQL user stays SELECT-only for reads.
- theatre-agents' Metatron (`theatre-agents/metatron`) becomes the main Metatron for this work (lead). Its formats are
  strict (`extra="forbid"`): every reader of a changed format ships in the same change.
- Imaginarium's generic API (`/images`, `/records`) has NO authentication on any route in beta and dev (verified
  2026-11-27, https://claude.ai/artifact/9a2TrcyNubpRxGeJqP8qpT). The lead is raising it with the Imaginarium team.

## Key decisions & rationale
1. **The ladder per asset:** locked Imaginarium image (= design) -> web research without pictures (= reference only)
   -> ask the director -> "you decide" (SetDesg free-wheels). Per asset, not all-or-nothing.
2. **Locked = design, unlocked = reference.** An unlocked render never drives layout, counts or sizes.
3. **Web photos are references, never the read.** They feed the list and size ranges; never Planning's camera solve,
   never layout. Searches are built from Metatron's setting context; a missing context is a stated assumption.
4. **Research gets a new mode: propose the rest of the place.** Input: the scene's catalog assets + descriptions +
   setting context (+ locked images when present). Output: the proposed list, each item with a one-line reason, a
   cited source and a cited size range. It extends the existing `agents/research` (archive-driven today; it refuses to
   run without a picture read), and the "kinds a room usually has" knowledge in `inventory-interior`'s sweep.
5. **The list is always shown once (gate), with a measurable bar inside it.** Plain items: in >= 2 independent sources
   that fit the setting, with a cited size range; the room's core functions covered (bedroom: sleep, storage, the
   script's own activity). Anything below the bar is flagged unsure; an unsure CORE function asks the director. The
   agent never self-declares convergence. A later per-project "don't ask, just build" switch is a two-way door.
6. **Script props:** built as real previz assemblies during the run, written as v001 of a Generate It session, and
   opened in Generate It for Approve. Approve is the only publish (T: + local, doc 135).
   - **Contract change to doc 135:** the room run may create v001 itself (`session.json` state `ready`, direction
     recorded as built with the room); the window opens onto it.
   - **Stand-ins first stays:** the room proposal goes up with sized stand-ins; each script prop's assembly builds in
     the background and its tab appears when ready; Approve swaps the stand-in through the existing tag sweep.
7. **Generate It becomes one dockable host with a tab per asset.** Only the visible tab holds a live preview world;
   hidden tabs drop theirs and rebuild on return.
8. **Every agent data read goes through the warehouse MCP** (script tools, image tools, catalog). The agent host stops
   importing `warehouse` for data, so `METATRON_MONGO_URI` and pymongo leave artist machines. Image tools return the
   downscaled image as MCP image content, never a link. Calls carry the user's Cognito token.
9. **Accepted dressing is registered in the catalog on the room's Accept** (lead: "push them into warehouse/metatron"):
   warehouse `register_assets` -> a Metatron `registry_edit/1` (`add_asset` ops) -> a new registry version -> approved
   by that Accept -> the warehouse's existing `DsqlPromoter` writes the DSQL rows. The warehouse never inserts asset
   rows on its own; Metatron stays the owner.
   - **Provenance (one-way door):** a new optional asset field, e.g. `origin: "script" | "set_dressing"` (default
     `script`) plus `{accepted_by, accepted_at, citations}`. Descriptors use `epistemic_status: "derived"` with the
     research as `reasoning` (already valid; `explicit` needs a script quote and is never used). Studios run the same
     two-pass breakdown (story assets, then set dressing).
   - **Check the catalog first:** an existing asset with the same name and type is offered for reuse (link it to this
     scene's shots) before a new one is minted.
   - **Shot links:** every live shot of the scene by default.
   - **Codes are legal USD prim names; categories follow Metatron's own rules.**
10. **Re-breakdown updates, never archives** (lead). Verified in theatre-agents' Metatron: the registry is a chain of
    `registry_edit/1` edits, never regenerated, UUIDs persist (`edits/registry.py`, L28). **(main agent)** add a guard:
    a sweep may not `delete` or `merge` a `set_dressing` asset; only an explicit director edit may (as
    `destructive_downstream` already guards assets named by a saved beat sheet).

## What the code says today (checked 2026-11-27)
- `theatre-agents/metatron/src/metatron/formats/registry.py`: every model `extra="forbid"`; `Epistemic` is a closed
  `Literal["explicit","implied","derived"]`. A new provenance field is a schema change; any reader on the old model
  rejects a document that carries it. So the field lands in Metatron, the warehouse readers and the promoter together.
- `edits/registry.py`: `add_asset` refuses a duplicate `asset_id`; `delete` / `merge` exist and are sweep-reachable.
- `warehouse/dsql/promote.py` + `mapping.py`: promotes APPROVED registries; a parent row per asset and a child row per
  variant; ids `uuid5(PROMOTION_NAMESPACE, source_ref)`; a dropped asset is flagged `removed`, never deleted.
- `warehouse/mongo/legacy.py`: the registry's legacy rendering (`stage2_registry`, what today's readers use, including
  the warehouse's own `metatron_reads` and Imaginarium) "hasn't landed".
- Beta's DSQL today was written by the DEPLOYED Metatron's `dsql_sink`: look rows only, parent rows absent, ids = the
  registry look uuids (proven 2026-11-27). The promoter writes a DIFFERENT shape (parent + child rows, uuid5 ids).
- `/images` client: `warehouse/imaginarium/images_api.py`; Jeeves already uses it in-process
  (`mihira_agents/sources/image_tools.py`); the deployed warehouse service exposes no image tool.

## Risks & open questions
- **Kill shot (RESOLVED 2026-11-28 by adopt-then-match, ruling 2):** two Metatrons writing two DSQL shapes into one
  project would duplicate catalog rows. Adoption keeps the old uuids and the project's row shape; the remaining risk
  is an adoption bug, so the adopted-project fixture in the sandbox is mandatory, and the first REAL adoption is run
  by the lead with a dry-run listing of the rows it would write.
- **Image coverage is unmeasured.** Locked images exist only where a project went through Imaginarium's look pass
  (hem's September registry had no briefs). Count gen63 / hem locked location, top-down, frame and prop images.
- **`/images` is unauthenticated** (and `/records` writes). Theatre must not build on the anonymous route: the
  warehouse's image tool sends the user's token and is ready for a Cognito authorizer.
- **The research bar** (>= 2 sources, core functions) is untested on real scenes; tune on Ron's Bedroom and one
  exterior (a market).
- **Unsure setting context:** Metatron's `setting_context` may be missing or thin; the list must say so, not guess.
- **Cost:** web searches ($10 / 1,000) + images in context; Research is capped at 15 searches a call today.

## Acceptance criteria
- Ron's Bedroom (script: the bed, the computer table): the director sees a list of >= 8 dressing items, each with a
  reason, a source and a size range, setting assumptions stated, before any geometry is built.
- After "go": a room proposal with stand-ins for the two script props; within the run, two Generate It tabs open on
  v001 assemblies; Approve on each publishes to the DSQL path on T: + local and the room's stand-ins swap.
- On the room's Accept: the accepted dressing exists in Metatron's registry (`origin: set_dressing`) and in DSQL,
  linked to the scene's live shots, and appears in the asset library as `missing`; a re-sweep of the script leaves it.
- A scene with locked concept art builds its layout from that art; one with only unlocked renders treats them as
  references.
- No agent process on an artist machine holds a Mongo URI; every agent read is a warehouse MCP call.

## Suggested next step
Hand to orchestrator -> architect. Slice 0 (blocking): `MVL_SITE_ROOT` (theatre_py + C++ + launcher) and the sandbox
(M: + compose); then our Metatron's provenance field + set-dressing guard, adoption (read-only import keeping uuids)
and the promoter's match-the-project-shape mode, with the warehouse reading our store. Then, in parallel: warehouse
MCP tools (script, images, `register_assets`), agents moved onto the MCP, Research's propose mode + the list gate,
Generate It's dockable tab host + pre-seeded v001 (doc 135 amendment), SetDesg's environment run (doc 137 + this).
Disciplines: Python (agents, warehouse, Metatron, theatre_py), Unreal (Generate It host, Set Design UI, site-root
helper), backend (warehouse tools), data (adoption, promoter shapes), QA (sandbox end-to-end).
