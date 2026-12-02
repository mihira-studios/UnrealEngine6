# Doc 140 - Plan: script props in Generate It, AI Genesis from SetDesg

Status: PLAN, 2026-12-01, main agent. Replaces doc 139 section 12 (written against doc 137's room runner, which was not
built). Builds on the BUILT dressing proposal (`theatre_py stagelib/_dressing_proposal.py`, C++ `TheatreEditor/Private/
SetDesign/`) and the BUILT Generate It window (doc 135). Brief 138 goal (d).

## 0. Lead rulings (2026-12-01)
1. A script prop publishes under its OWN catalog category ("the catalog's own"), never the room's.
2. Each script prop's v001 build starts ON SEED of the dressing proposal; one agent run at a time; its Generate It tab
   appears when ready.
3. "a, go ahead": Approve BEFORE the room's Accept changes no ghost (the panel row says "published vNNN"); Accept places
   approved script props straight from the published asset; unapproved ones go in as stand-ins. Approve AFTER Accept
   swaps the stand-in through the existing tag sweep. No `swap_to_published` op, no published-mesh ghost.
4. Generate It invocation the same "Jeeves -> SetDesg" way as the chat (lead: "agree. unless you feel that strictly
   speaking the jeeves -> setdesg is kinda pointless" - main agent's view in section 5, OPEN).
5. AI Genesis connected to the agent server; SetDesg in Generate It may fire an AI Genesis job ON THE USER'S REQUEST,
   with reference images: (c) both images the user adds in the window (local paths, uploaded to AI Genesis) and the
   scene's locked concept images from the warehouse. Result lands in that version's draft, never the shared kit (lead:
   "perfetto"). If AI Genesis cannot return USD, the GLB -> kit converter path is used.

## 1. Done
- Step 1 (theatre_py, 2026-12-01): seed records `Dressing.catalog_category` (view field `catalog_category`) from the
  cached listing's props row for the script prop's code; none / several / not path-safe -> None + a warning, and the
  prop is not offered for Generate It.

## 2. Build service (C++, TheatreEditor) - builds without the window
Today the window owns the agent request (`STheatreGenerateWindow::SendChatRequest` / `Mapper` / `CompleteBuild`) and
closing it stops the build. Extract that into `UTheatreGenerateBuildService` (editor subsystem):
- A FIFO queue of build jobs `{key(type, category, code), proj, proj_root, direction}`; ONE in flight.
- A job = `generate_version_begin` -> the chat request (unchanged wire format, doc 135 section 4) -> the stream mapper ->
  `generate_version_finish(ready|failed|stopped)` -> `OnVersionReady(Key, Version)` / `OnBuildStateChanged(Key)`.
- The window (or tab) for that key ATTACHES to a running job (shows its steps, Stop cancels it) instead of owning it.
  A user's own "Generate version vN+1" goes through the same queue.
- On seed: `UTheatreDressingProposalService::Seed` -> after `ApplyView`, enqueue v001 for every entry with
  `in_script && catalog_category` (once per code), direction = `"Built with the room (set dressing, <seq>, proposal
  <id>): <first line of the catalog description>."`. Skip a code whose session already has a version (any state but
  failed/stopped) - "already built"; no second v001.
- Engine exit: cancel, the row is marked stopped on next open (existing `FinishStaleBuildingRows`).

## 3. Generate It tab host (C++)
Doc 139 section 12.4 as written: `STheatreGenerateHost` = one nomad dock tab, one `SDockTab` per asset key hosting the
window's content refactored into `STheatreGenerateTab`; ONE shared preview viewport (`STheatreGeneratePreviewViewport`,
one `FAdvancedPreviewScene`) shown in the foreground tab, `ShowLayer` of that tab's selected version on activation.
The library's "Generate It" opens / focuses the tab. `OnVersionReady` opens the tab (not focused if the user is busy).
Reopening the editor rebuilds tabs from session.json (ready versions without an approve) for the open sequence's script
props.

## 4. Approve and the room
- Panel row for a script prop: `Generate It: building | v001 ready | published v001 | not offered (<why>)`, Open button.
- Accept (theatre_py `accept`): an entry whose dressing has `catalog_category` and whose published interface exists
  (`get_asset_path(proj, catalog_category, "props", code)` on the SITE root, T: via `utils.site_root`; else the local
  publish) is placed with `add_asset("props", catalog_category, code, ...)` (no blockout tag - a real catalog asset),
  at the stand-in's location / yaw, the asset's OWN size (no scale). Otherwise the dprim stand-in as today. One
  transaction either way. Registration unchanged (the item is in the script: reuse).
- Approve after Accept: after `generate_approve` succeeds, C++ runs `plan_blockout_sweep` with `{code: {asset_type:
  "props", asset_category: catalog_category, asset_name: code, scale_policy: "uniform-or-none"}}` on the open sequence;
  apply only when the plan has prims for that code (the user's Approve is the user action that writes master). The
  sweep's own refusals are shown, nothing forced.

## 5. Jeeves in the Generate It window (OPEN - lead's call)
Today generate (and dressing) turns are routed straight to SetDesg (`agents/jeeves/router.py:146-156`, explicit; one
synthetic delegate event). Main agent's view: on this surface Jeeves adds a model turn, latency and a way to fail (prose
instead of a build, a paraphrased intent) for one gain: answering questions without building. Recommend KEEP the direct
route and give the generate mode Jeeves's warehouse read tools for questions. If the lead still wants Jeeves: delegates
cut to `[setdesg]` on the generate surface + a forced-delegation rule for build requests (a Dunia / Niepce /
choreoGRAPH hand-off from this window would touch the live stage).

## 6. AI Genesis (agents host + generate mode + window)
- Host (`server/app.py`): build an `AIGenesis` client from the existing settings (`AIGENESIS_URLS` / `AIGENESIS_URL`,
  `studio/settings.py`), the user's Cognito ID token from `TurnIdentity` (verify it carries one; else the client's own
  token rule), only when configured; absent = the tool says "AI Genesis is not connected" (never a crash).
- Request: `GenerateSurface` gains `reference_images: [abs path]` (window strip) - the host reads them (the agents
  host runs on the artist's machine or the developer's), refuses a missing / non-image / > 20 MB file by name.
  Locked concept images: the scene's, via the existing warehouse image reads (`images` group).
- Tool `request_ai_mesh(what, images: [ids from the turn's references], views?)` in `build_generate_tools`: user
  request only (the skill forbids calling it unasked; the tool refuses when the turn's director text does not ask for
  it - same guard style as the one-draft rule). Upload each image (`POST /v1/uploads`), `POST /v1/jobs` kind
  `object3d` (or `usd` when the server advertises it), poll with progress events (`tool_progress` lines the window
  shows), cancel on the user's Stop. Timeout: the client's existing.
- Result: GLB -> converted UNDER the version's work folder (`work/generate/.../vNNN/aigenesis/`), never the project
  kit / kit.json; the draft gets ONE part referencing it (the `add_assembly_part` path), then `measure_draft` and the
  gated report as today, so Approve is unchanged. Provenance in session.json's version row: `{"source":
  "aigenesis", "job_id"}`.
- Window: a reference strip (add files / paste paths, thumbnails, remove), sent as `reference_images`.

## 7. Order and owners
1. (done) catalog category.
2. Build service + on-seed queue (unreal-engineer).
3. Tab host + shared preview + reference strip (unreal-engineer, after 2).
4. Accept from published + panel status + sweep after Approve (python-engineer for `accept`; unreal-engineer for panel
   and Approve hook).
5. AI Genesis host wiring + tool + converter-to-work-folder + skill text (python-engineer, theatre-agents).
6. Lead build + visual run on hem / Leon's Room (script props from the catalog), AI Genesis against the studio server.

## 8. Not in this plan
Dressing items built in Generate It (registered first); multi-part dressing at Accept; a generative refinement pass;
AI Genesis started by an agent without the user's request.
