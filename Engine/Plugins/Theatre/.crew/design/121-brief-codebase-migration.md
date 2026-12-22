# 121 — Brief: Theatre platform stabilisation and module migration

Status: BRIEF (ideation converged 2026-11-19). PLAN ONLY — the lead's standing constraint for this track:
**no code changes in any repo (plugin, TheatreEditor program, theatre_py, theatre-agents, C:\deployments) until the lead
approves the plan.** Design docs / ADRs under `.crew/design/` are the only writes allowed.

Source: read-only QA of the Theatre plugin, the Theatre.exe program target (`Engine/Source/Programs/TheatreEditor`),
`C:\dev\python\theatre_py`, `theatre-agents`, and `C:\deployments` (2026-11-18/19).

## Problem
Weekly features land as 13k–57k-line commits (`acc83185` +57,635; `d1a66b30` +39,062 bundling three features). Every
feature cuts vertically through Python schema → C++ rule mirror → preview → tab widget → console twin → CLAUDE.md ruling,
with no seam to land behind.

- **Regressions with no automatic net.** No pre-merge pipeline. The only sim gate (GenAnim md5 `5bc2920f`) is run by hand by the lead.
- **choreoGRAPH overflowed its host on both sides.** `Theatre/Private/Blocking` is ~95k of the ~133k-line core module that
  every other module depends on. In theatre_py, `animlib` has 135 public handlers (46 `propose_*`) and 12k+ lines of route modules.
- **Module graph is inverted and cyclic** (measured 2026-11-19):
  - `TimelineObjects` ↔ `Blocking` two-way: Blocking includes TimelineObjects/Timeline headers 40×, TimelineObjects includes Blocking 14×.
  - `Systems/TheatreTimeline.cpp` includes `Blocking/TheatreGenAnimBaker.h`, `Blocking/TheatreGenAnimDispatch.h`, `TheatreVCamTake.h`, `Widgets/STheatreToast.h`.
  - `TimelineObjects/TheatreShots.cpp` names `UTheatreRouteTake` / `UTheatreGenAnimTake` / `UTheatreAnimTake` directly.
  - `Public/TimelineObjects/TheatreShots.h:7` includes `TheatreTimeline/Public/Widgets/STakeRow.h` (core → UI module, hidden).
  - The core module `Theatre` depends on `TheatreSlateStyle`; 26 files in it include Slate headers; `TheatreStatics.cpp` raises `STheatreToast`.
  - `TheatreTimeline` (UI) already depends on `TheatreCameraConsole` (UI).
- **Grab-bag statics.** `UTheatreStatics` (~2.25k lines): Python bridge + stage open/save + shot enter/exit + take lifecycle +
  camera helpers + asset lookups. Shot edit ops (split / duplicate / delete / move) live in `ATheatreTimeline`
  (`Theatre/Systems`, 3.8k lines), referenced by 8 modules (Theatre 195, TheatreTimeline 101, TheatreEditor 50,
  CameraConsole 47, GenAnimEditor 13, Waypoint 9, Mocap 4, RenderEditor 2). 80 raw Python command strings in C++
  (Theatre 57, Editor 20, Mocap 3).
- **theatre_py is split horizontally** (prim / stage / anim / query by kind of operation) while C++ is split by feature, so
  every feature touches every lib; libs import each other in cycles.
- **Cross-repo contract unchecked.** ~20 C++↔Python rules mirrored by comment; 10 hand-bumped version constants;
  `THEATRE_BUILD_MAX = 1` never moved; 90 of 270 tools unscoped; UI hardcodes 63 handler strings; `theatre_dispatch_agent`
  does not enforce mutation scope.
- **No shared rulebook.** 3 developers, two on vanilla Claude Code; the 84 KB CLAUDE.md is mostly dated rulings and
  contains false architecture claims (10 vs 15 modules, 94 vs 270 tools).
- **Release ships the legacy agent stack** (`release.spec.json` entrypoint `server.app:app` → `mvl_agents`/LangGraph) while
  development is in `mihira_agents`. The plugin already ships features (choreoGRAPH chat surface, Niepce take registration)
  that the shipped host cannot serve.

## Goals
- **G1** A merge that breaks a bake, a contract or a module build goes red before it lands, with no lead involvement.
- **G2** Any of the three developers (and vanilla Claude Code) can change any module safely: short per-module guide + tests at its edges.
- **G3** One generated, versioned contract shared by C++, theatre_py and theatre-agents, checked at build time and at startup.
- **G4** Dependencies point one way. Domain (model) modules contain no Slate; UI modules never own domain logic; choreoGRAPH lives in its own modules on both sides.
- **G5** The release ships what the team develops.

## Non-goals
- No monorepo (release pinning in `C:\deployments` stays).
- No rewrite of baker / solver logic — seams only, byte-identical against gates.
- No replacement of Theatre.exe with the stock editor.
- No new features during the freeze; bug fixes go through the verify lane.
- Python packages do NOT mirror C++ modules 1:1 (C++ has two axes, domain × model/UI; Python has only domain).

## Users & key scenarios
- Three developers with volatile ownership: pick up any module, read its guide, change it, get red/green from CI.
- The lead stops being the only regression gate.
- Artists get a release whose agent host serves every shipped feature.

## Constraints
- Long freeze acceptable: estimate phase 1 = 2–3 weeks, phase 2 = 3–4 weeks (re-estimate after phase 1).
- One Windows Jenkins box (`theatre-build-win`), shared with release builds, serial.
- Build deps: custom engine fork (4 logic edits + style edits), `\\nas01` (TheatreLocomotion), GASP content, cor test sequence.
- Backward compatibility of authored USD is mandatory (doc 105): no change to what is authored unless format bump + upgrader.
- Agents never build on developer machines; the verify box builds.

## Key decisions & rationale
1. **Safety net before surgery.** No structural move before headless golden gates exist. *(two-way door; wrong order costs weeks)*
2. **Boundaries follow contracts, not owners** (ownership is volatile). CODEOWNERS routes review only.
3. **Team rules live in the repo** (CI, tests, lint, contract checks), not in the lead's memory/hooks.
4. **`theatre_contract.json` is the centrepiece.** ⚠ ONE-WAY DOOR — architect designs the schema before anyone implements.
   Generated from theatre_py: per handler name, signature, scope, saves (none/layer/disk), agent-refused, domain package,
   aliases; plus the shared rules table (bakeable kinds, standing-take rules, fingerprint code keys, version constants) and the
   scene-format version. C++ consumes it via a generated header + typed per-domain wrappers (replacing the 80 raw strings);
   agent host does a startup handshake; build fails on a missing scope or unknown name.
5. **Scope enforcement in `theatre_dispatch_agent`** + MCP annotations; client-side filter kept as defence in depth.
6. **Delete the spikes** (six `*Spike.cpp` + `TheatreFightProbe.cpp`, ~14.6k lines; lead approved). Removes the fixed-step
   lock that can refuse production bakes. `TheatreNavGroup.cpp` (4.9k) assumed included — **lead to confirm**.
   NavHarness / RecomposeHarness move to a dev-only module.
7. **(AMENDED 2026-11-19) Model/view module layering, mirrored by domain in theatre_py.**

   Target C++ layering (dependencies point down only; same-level peers talk via interfaces):
   ```
   L3  TheatreEditor             shell only: startup, tab wiring
   L2  UI modules                TheatreTimeline, TheatreCameraConsole, TheatreBlockingEditor (from TheatreEditor/Blocking),
                                 GenAnimEditor, Mocap, Waypoint, RenderEditor, UsdOutliner(+VMs), AssetLibrary UI
   L1  Domain modules (no Slate) TheatreStage | TheatreSequence | TheatreCamera | TheatreSim
   L0  TheatreCore               Python bridge + TheatreJson, settings, scene format, generated contract header
   ```

   | Domain (model) module | Owns | UI on top | theatre_py package |
   |---|---|---|---|
   | TheatreCore | `TheatreExecutePythonCmd`, `TheatreJson`, settings, `TheatreSceneFormat`, contract header | – | `utils` / core (conversions, layer registry) |
   | TheatreStage | `Usd/`, stage open/save/refresh, shot-design mode, sky/env | UsdOutliner | `stagelib` + `primlib` (generic atomics) |
   | TheatreSequence | `ATheatreTimeline`, shots, scene, `UTheatreTakeBase`, split/dup/delete/move, clips | TheatreTimeline | `sequencelib` (new) |
   | TheatreCamera | camera / VCam takes, `UTheatreCameraTakeLibrary`, intrinsics | CameraConsole | `cameralib` (new) |
   | TheatreSim | `Blocking/` minus UI, Route / GenAnim takes, nav | BlockingEditor, GenAnimEditor | `routelib` (new) |
   | (existing) | asset catalog | AssetLibrary | `assetlib` |

   Rules:
   - Each domain module has ONE thin function library (BP/Python facade) over a subsystem holding the logic.
   - Console commands live in the UI/dev module that owns them, under `Theatre.<Domain>.*`.
   - `UTheatreStatics` shrinks to the bridge only; everything else moves to its domain.
   - Shot edit ops go to **TheatreSequence (model)**, NOT into the TheatreTimeline UI module — 8 modules use the model, and
     TheatreTimeline→CameraConsole already exists, so putting it in the UI module creates a cycle.
   - `querylib` keeps only generic scene queries (bounds, raycast, LOS); domain queries move to their domain package
     (scope comes from the contract, not the lib).
   - Python layering enforced by an import test: core/utils < primlib < stagelib < sequencelib < cameralib / routelib / assetlib.
   - Module count: merge tiny modules (`TheatreAgentBridge` 743 lines → Core; `TheatreRenderEditor` 867 → Render) to stay
     near today's 15. *(two-way door)*

   Prerequisites, done as "break the dependency, move no files" steps, each proven by full build + gates:
   - **Take-type registry + virtuals on `UTheatreTakeBase`** (extend the existing virtual `OnShotSplit` pattern) so
     TheatreShots / ATheatreTimeline stop naming concrete take types; the bake hook becomes an interface TheatreSim registers.
   - **Notification interface** replacing direct `STheatreToast` / Slate use from core; drop Theatre → TheatreSlateStyle.
   - **Fix `TheatreShots.h` → `STakeRow.h`.**

   ⚠ ONE-WAY DOOR: Python command names change (`animlib.x` → `routelib.x` / `sequencelib.x` / `cameralib.x`) and are the
   agents' tool names. Requires alias names for one release, recorded in the contract → waits for decision 4.
   Never do the C++ module split and the Python rename in the same PR.
8. **CLAUDE.md split:** short root (cross-cutting contracts, <~10 KB) + per-module CLAUDE.md + dated rulings to `.crew/history`; false claims fixed.
9. **Legacy agents get a deprecation date.** Archive `mvl_agents`, root `server/`, `ui.py` once `mihira_agents` passes verify;
   release spec entrypoint / lock / test path switch; `MIHIRA_ENV` default fails at startup not first turn. Lead to set the date.
10. **Permanent process rules, enforced by the verify lane:** one feature per PR; soft size cap with waiver; verify-green to
    merge (branch protection on all three repos); new console command → registered table; new mirrored rule → contract.

## Risks & open questions
- **Kill shot:** freeze ends, net exists, process doesn't change; big drops resume and the net is bypassed "just once".
  Mitigation: mechanical merge gate.
- Single build box contention. Trigger for a second box: verify queue > 2 h on > 20% of PRs.
- Headless sim gates may not be deterministic off the lead's machine (md5 gate has one environment). Prove early in phase 1;
  else tolerance diff.
- Contract schema and Python renames are the one-way doors.
- Take-registry refactor touches serialized UObjects (`UTheatreShots::CameraTakes`, take subclasses in shot packages):
  class/module moves need CoreRedirects so existing shot `.uasset`s load. Architect must cover this.
- Open: NavGroup in deletion?; mihira_agents cut-over date; should MCP/host require the bridge token (270 tools unauthenticated
  on loopback)?; `set_shot_instance_transform` save contradiction — code or docstring?
- Known issues to fold in: static maps in baker (`:6133`, `:9640`, `:9822`) make bake warnings session-history dependent;
  divergent chat-panel error handling (3 copies → one `FAgentConversation`); `StopAllListeners()` in bridge shutdown;
  `trust_env` on loopback clients; dead `BuildTheatreViewport` (~390 lines); engine patch manifest; doc drift.

## Acceptance criteria
- **Phase 1 exit:** `Jenkinsfile.verify` runs on PRs to all three repos against pinned partners (incremental editor build,
  automation tests, pytest for theatre_py + mihira_agents, contract check, headless GenAnim + Route goldens); a deliberately
  broken mirror rule, removed handler and changed sim output each go red in a test PR; every tool scoped; CLAUDE.md split.
- **Phase 2 exit:** spikes gone; no include cycles between modules (checked by a script in verify); `Blocking/` out of
  `Theatre`; core module < ~40k lines and Slate-free; domain modules contain no Slate; `UTheatreStatics` is bridge-only;
  no raw Python command strings in C++ outside generated wrappers; no file > ~3k lines in TheatreSim; Python import graph
  acyclic and layered (test-enforced); old command names resolve via aliases; one conversation class behind the chat
  panels; engine patch manifest exists; all gates byte-identical; existing shot assets load (redirects).
- **Release:** ships mihira_agents; liveness runs a real chat turn against the fake Theatre.
- **Process (8 weeks after freeze):** median PR < ~2k lines; zero merges bypassing verify.

## Phase 2 order (amended)
1. Break the cycles (take registry, notification interface, STakeRow include, Slate out of core) — no file moves.
2. Delete spikes; extract TheatreCore and the four domain modules (file moves + redirects).
3. Thin the statics into per-domain function libraries; generated typed wrappers replace raw strings.
4. Python domain packages (`sequencelib`, `cameralib`, `routelib`) behind aliases; layering import test.
5. Split the baker along its seams (only once goldens exist).

## Suggested next step
Orchestrator plans the build (PLAN ONLY, no code). Architect first: contract schema ADR (decision 4), module graph + take
registry + redirect strategy ADR (decision 7), Python package layering + alias ADR. Then slice plans per discipline:
cicd-engineer (verify pipeline on C:\deployments), python-engineer (contract gen, scope enforcement, packages), unreal-engineer
(cycle breaks, module extraction, spikes, baker seams), qa-engineer (headless goldens + determinism proof), docs-writer
(CLAUDE.md split). Disciplines: Unreal, Python, CI/CD, deployment.
