# 125 — Slice plan: codebase migration (safety net, module split, contract, Python packages)

- **Status:** PLAN (2026-11-19). Nothing here is built, and nothing here is a lead ruling. Every ordering choice in this
  document is either (a) one of the orchestrator's eight reconciliations, recorded below as **orchestrator decisions**, or
  (b) an architect default, marked as such. Open questions, deviations from the brief and risks are in doc 126.
- **Inputs:** doc 121 (brief, "Phase 2 order (amended)", "Acceptance criteria"), ADR 122 (contract), ADR 123 (C++ module
  graph, take registry, redirects), ADR 124 (Python packages and aliases). CI facts from `C:\deployments\packaging\ci\` and
  `release.spec.json`; headless tooling from `.crew/scripts/unattended/`, `ru_gate_diff.py`, `test_target.py`.
- **Constraint this plan was written under:** plan only. No code, no builds, no git. The slices below are what a specialist
  does *after the lead approves this plan*.

---

## 0. Orchestrator decisions recorded here (not lead rulings)

| # | Decision | Effect on the plan |
|---|---|---|
| OD1 | Alias lifetime uses ADR 124's per-alias `since_build` / `until_build` (integer `Theatre.uplugin` `"Version"`); enforcement is ADR 122's startup handshake plus the `THEATRE_BUILD_MIN` raise. Where 122 and 124 disagree on anything else, the plan picks the side with stronger code evidence and doc 126 lists the disagreement. | Contract schema v1 carries 124's alias fields, package ranks and command-name parameters (S1.06). Mapping from 122's fields: `until_build = last_caller_build + 1`; an alias is deleted when `THEATRE_BUILD_MIN >= until_build`. |
| OD2 | `UTheatreStatics` is split by domain **in place** (no file moves) in phase-2 step 1 as a cycle break; moving the pieces into per-domain function libraries and generated wrappers stays in step 3. Flagged in 126 as a deviation needing the lead's OK. | S2.1.09 (in place), carried by the step-2 moves, reshaped in S2.3.02. |
| OD3 | Scope enforcement in `theatre_dispatch_agent` ships only after all 90 unscoped handlers are scoped. | S1.17 depends on S1.07. |
| OD4 | Module merges: default is ADR 123's "no merge"; plan does not depend on the answer. | Merges are optional slices at the very end (OPT.*), off the critical path. |
| OD5 | In-flight format-3 / show-sync work collides with the take registry and the `TheatreSceneFormat` split. Explicit entry gate: "format-3 save work merged or parked before phase 2 starts"; the choice is the lead's. | Gate S2.0. |
| OD6 | Determinism of headless goldens off the lead's machine is proven in the first phase-1 slices, before anything depends on it. Fallback is a tolerance diff, decided by the lead if md5 fails. | S1.03 / S1.04 sit on the critical path right after the box exists. S1.03b only if needed. |
| OD7 | The redirect fixture is captured on the last pre-move build; hard prerequisite before any reflected type leaves `/Script/Theatre`. | S2.2.05 gates S2.2.06-S2.2.09. An earlier insurance snapshot (S1.21) is taken too, but it is not the gate. |
| OD8 | Known silent-failure items get their own small slices or fold into the nearest one. | Mapping in section 6. |

## 1. Conventions

### 1.1 Gates (proof that behaviour did not move)

| Code | Gate | How it runs | Proves |
|---|---|---|---|
| **G-GA** | GenAnim gate, cor `sc_02` sh001, take `/world/sc_02/takes/scaler_1/genAnim_9d16accf`, per-step root CSV md5 **`5bc2920f`** plus `ru_gate_diff.py`'s log checks (state FRESH, no out-of-date line, root determinism PASS, READBACK PASS, END OK) | verify box, `plan_gate.json` through the Jenkins-safe runner (S1.02), on a fresh copy of the fixture sequence | sim output byte-identical |
| **G-RT** | Route golden (created in S1.04): per-step root CSV md5 of one frozen Route take | same runner | Route bake byte-identical |
| **G-PY** | Python authoring-parity goldens (S1.05): `Sdf.Layer.ExportToString()` of every layer a fixed writer set touches | pytest, Python 3.13 + USD 0.26 only | authored USD byte-identical (doc 105) |
| **G-RD** | `Theatre.Migration.LegacyAssetsLoad` against the redirect fixture (S2.2.05) | automation test on the box | old shot/scene/Blueprint assets still load, exporter JSON byte-identical |
| **G-CT** | Contract regen-and-diff (ADR 122 C1) + strictness (C2) + semver (C3) + `cpp_calls` (C4) + rules (C7) | theatre_py CI and plugin verify | the contract and every generated file are current |
| **G-IC** | Module-graph script (ADR 123 §2.10) | plugin verify | no new include cycle / layer violation / unredirected type |
| **G-IL** | Python import-layer test (ADR 124 §2.5), ratchet | theatre_py pytest | import graph only gets cleaner |

"Full gates" below = build + automation tests + G-GA + G-RT + G-CT + G-IC (plugin PRs) or G-PY + G-IL + G-CT + G-GA + G-RT
(theatre_py PRs that touch an animlib / route / bake path). Agents-repo PRs run pytest + contract consumer tests only.

### 1.2 How changed lines are counted (the ~2k cap)

- **File moves:** `git diff -M50% --numstat` with `diff.renameLimit` raised to 10000. A renamed file counts as its changed
  lines only. Do not use GitHub's PR statistics: GitHub drops rename detection on large PRs and would report the Sim move as
  ~100k added + ~100k deleted.
- **Code moved between files** (statics split, baker split) is not a git rename. It is counted with
  `git diff --color-moved=plain --color-moved-ws=no`: moved blocks that are byte-identical after whitespace are exempt; every
  other line counts. The size-check script (S1.15) implements exactly this rule.
- **Pure deletions** (spikes, dead viewport code) count, and are auto-waived when a grep proves no remaining reference.
- **Generated files** (`theatre_contract.json`, `theatre_tools.json`, `Generated/*`, `golden/*`) are exempt from the cap
  and must pass G-CT. Binary fixtures are exempt and listed by hash.

### 1.3 Repos

`plugin` = `Engine/Plugins/Theatre` (its own repo). `engine` = the UE fork (program target `Engine/Source/Programs/TheatreEditor`,
USD patches) — **has no verify lane in this plan**; its two slices are lead-built and manually checked. `theatre_py`,
`agents` (= `theatre-agents`), `deploy` (= `C:\deployments`).

---

## 2. Phase 1 — safety net (no structural change anywhere)

Lanes: **A** box + CI (critical path), **B** contract (theatre_py), **C** docs, **D** agents repo, **E** small fixes through
the new lane. Lanes B-D start the day the plan is approved; they do not need the box.

| ID | Title | Repo | Owner | Prereqs | Est. lines | Acceptance check (done =) | Byte-identical gate | Lane |
|---|---|---|---|---|---|---|---|---|
| S1.01 | Provision the verify box: a **separate** engine workspace (not `C:\dev\UnrealEngine`, which `Jenkinsfile.platform:61` pulls in place for releases), warm intermediates, a cached binary build of the pinned plugin rev, Python 3.13 + USD 0.26, a frozen copy of the cor `sc_02` sequence, TheatreLocomotion + GASP content, whatever `T:` content the gate shots resolve, an interactive desktop session for Theatre.exe | deploy | deployment-engineer | plan approved; box questions answered (doc 126 a/b) | ~350 (PowerShell + README) | manual job `verify-smoke` builds TheatreEditor Development from a given plugin rev in the verify workspace, boots Theatre.exe on the fixture copy to the `mounted mode switch overlay` log line, exits on sentinel; `git rev-parse HEAD` of `C:\dev\UnrealEngine` identical before/after; build minutes recorded (replaces the assumptions in §8) | — | A |
| S1.02 | Jenkins-safe headless runner: parameterised `run_plan.ps1` (no lead env literals, no hard-coded `cor.uproject`), per-run fresh copy of the fixture sequence into scratch, kill on `AGENT DRIVER DONE` instead of trusting shutdown (box hangs on shutdown-after-quit, `Jenkinsfile.platform:109`; locally Theatre.exe faults on exit), hard timeout, JUnit XML from `ru_gate_diff.py` verdicts | plugin (`Tools/verify/`, new) | qa-engineer | S1.01 | ~500 | three consecutive `plan_gate.json` runs on the box free the executor and emit JUnit; a plan without `quit` is killed at timeout and reported FAIL | — | A |
| S1.03 | **Determinism proof, GenAnim gate off the lead's machine** (OD6) | — (results in the verify job log) | qa-engineer | S1.02 | ~0-50 | md5 `5bc2920f` on 3/3 box runs, each from a fresh fixture copy, all log checks PASS; one run on the lead's machine at the same rev also PASS; record whether the gate bake writes into the fixture (directory hash before/after) | G-GA (being proven) | A |
| S1.03b | *Only if S1.03 fails:* tolerance differ (max per-step root position / yaw deviation vs the reference CSV; epsilon chosen by the lead) | plugin `Tools/verify/` | qa-engineer | S1.03 red + lead decision | ~250 | differ passes 3/3 on box, fails on a deliberately perturbed CSV | G-GA (tolerance form) | A |
| S1.04 | **Route golden** + its determinism: pick a frozen Route take (walk legs, one vault, a STOP and a GOAL, one beat) on the fixture copy — **not** the live test shot (`test_target.py` says sh003 while CLAUDE.md says sh002) — bake with `Theatre.Route.Bake <take> verify`, md5 the per-step root CSV. If Route bakes do not already emit that CSV, add a dump behind a CVar defaulting off | plugin (`Tools/verify/`, maybe one CVar in the baker) | qa-engineer (+ unreal-engineer for the dump) | S1.03 | ~400 | md5 identical 3/3 on box and once on the lead's machine | G-RT (created) | A |
| S1.05 | Python authoring-parity goldens (ADR 124 §2.6.2): fixture sequence in `tmp_path`; writer set `save_animation`, Route take + mark + beat, `propose_ops` + accept, `add_shot_clip` / `update_master_clips`, `author_camera_move_take`, `build_blockout_plan`, `add_asset` (dprim) | theatre_py | python-engineer | — | ~700 | pytest green twice on a dev machine and once on the box's Python; changing one authored default makes it red | G-PY (created) | B |
| S1.06 | AST contract generator `tools/gen_contract.py`; schema v1 per ADR 122 **plus** ADR 124's package list with ranks, alias `since_build/until_build`, per-command `command_name_params`, uniqueness invariants (OD1) | theatre_py | python-engineer | lead ratifies the schema (one-way door, doc 126) | ~1,000 | derived `theatre_tools.json` equals the import-based generator's output for all agent-visible tools except additive keys (diff exit 0); generator runs with `pxr` unimportable | G-CT (bootstrapped) | B |
| S1.07 | Scope + `THEATRE_SAVES` backfill for all 294 handler modules, one reviewable table; fold in the false `add_light.py:23` docstring; `set_shot_instance_transform` declared from what the code does and flagged | theatre_py | python-engineer | S1.06; lead answers on the fifth scope and on who signs the table | ~900 | generator strict mode: 0 handlers without scope or saves; saves-honesty static check (C9): 0 violations; signed table attached | G-PY | B |
| S1.08 | Guards keyed on declared scope, not lib names (OD8, must precede any Python move): `write_guard.is_guarded` = scope in {write-stage, write-asset}; `scene_camera.is_read` = scope == read; delete `_UNSCOPED_READS` / `_VIEWING`; `_shot_root_guard.py:121-122` logs a Warning once when `show_user_notice` is missing instead of silently not toasting | theatre_py | python-engineer | S1.07 | ~300 | classification-equivalence test over all 294: old lib-keyed answer == new scope-keyed answer, except a listed diff set the lead reviewed; G-PY unchanged | G-PY | B |
| S1.09 | Commit `theatre_contract.json` + derived `theatre_tools.json` (fixes today's stale spec: adds `querylib.get_scene_format_version`, 272 → 273) in the plugin; delete runtime regeneration (`theatre_dispatch.py:283-290`); retire `gen_theatre_api.py`; fix the `.pyi` comment | plugin (`Content/Python`, `Content/Contract`) | python-engineer | S1.07 | ~150 + generated | C1 regen-diff at `surface.theatre_py_rev` exits 0; editor import of `theatre_dispatch` writes no file in the install tree; mihira binder unit tests pass on the new spec | G-CT | B |
| S1.10 | Contract checks wired: theatre_py CI runs C2, C3, C5 (stub until first alias), C9, C10; plugin verify runs C1, C8 | theatre_py, plugin | cicd-engineer | S1.09 | ~500 | each check has a committed negative fixture that turns it red | G-CT | B |
| S1.11a | Shared rules data: `utils/contract_rules.py` (20 fingerprint code keys, offset op name, refusal prefix), golden vectors under `Content/Contract/golden/`, pytest | theatre_py, plugin (golden files) | python-engineer | S1.09 | ~800 | pytest green; every key the Python fingerprint builders emit for the fixtures is in the declared set | G-CT | B |
| S1.11b | Generated **constants-only** header (no wrappers yet) + automation test `Theatre.Contract.Rules` (R1-R7, R19; golden-vector tests for R13-R18 where no world is needed, others marked `world_required`) | plugin | unreal-engineer | S1.11a | ~600 | test green; changing `STANDING_BEAT_KINDS` in Python only and regenerating makes it red | G-CT, full gates | B |
| S1.12 | C++ call-name scanner → `cpp_calls/build_<N>.json` (C4) and raw-string lint (C6) in **report** mode. Scanner catches `"lib.cmd"` literals anywhere and `TEXT("<known stem>")` in any position (the ternary at `TheatreTimeline.cpp:1568` defeats a first-argument-only regex). Known-missing allowlist = exactly `delete_asset`, `split_shot_files`, each linked to the lead question (report, do not fix) | plugin `Tools/`, theatre_py CI | python-engineer | S1.09 | ~500 | scanner reports both dangling names; removing a C++-called handler in a theatre_py branch turns C4 red | G-CT | B |
| S1.13 | Module-graph script (ADR 123 §2.10) in **report** mode, `module_layers.json` for today's 15 modules | plugin `Tools/` | unreal-engineer | — | ~600 | reports exactly today's known violations (`TheatreShots.h:7` → `STakeRow.h` cycle; `Theatre` → `TheatreSlateStyle`); JSON report byte-stable across two runs | G-IC (created) | B |
| S1.14 | **`Jenkinsfile.verify`**: PR triggers on plugin, theatre_py, agents; partner pins in `deploy/packaging/ci/verify.pins.json` (last-green triple; the plugin's theatre_py pin must equal the contract's `surface.theatre_py_rev`); stages: checkout pinned partners → incremental editor build (plugin PRs; theatre_py PRs reuse the cached pinned binaries) → automation tests → pytest theatre_py (3.13) + mihira_agents + legacy `mvl_agents` unit → contract checks → G-GA + G-RT (plugin PRs, and theatre_py PRs touching animlib/route/bake paths); one executor on `theatre-build-win` so verify and release never overlap; records queue time per PR | deploy | cicd-engineer | S1.01-S1.04, S1.10, S1.12, S1.13 | ~600 | a no-op PR in each of the three repos goes green end to end; a release job queued behind verify waits, then runs unaffected | all | A |
| S1.15 | Merge rules: branch protection (verify green required) on the three repos; CODEOWNERS (routing only); PR size check per §1.2 with waiver label; console-command registry check (new `RegisterConsoleCommand` / `FAutoConsoleCommand` name must be in a committed table) | GitHub settings + small scripts in each repo | deployment-engineer | S1.14 | ~300 | an unverified PR cannot merge (attempt logged); an over-cap PR is red without the waiver label; an unregistered console command is red | — | A |
| S1.16 | **The three red-test PRs** (throwaway branches, never merged): (1) broken mirror rule — Python-only change to a rule set → C7 red; (2) removed handler — delete a C++-called handler in theatre_py → C4 red; (3) changed sim output — perturb one baker constant in a plugin branch → G-GA red | plugin, theatre_py | qa-engineer | S1.14, S1.11b, S1.12, S1.03 | ~10 each | each verify run is red at exactly the expected check and green everywhere else | — | A |
| S1.17a | Scope enforcement in `theatre_dispatch_agent` (ADR 122 §9: canonicalise → refused → unscoped refused → payload `scopes` narrowing → scene camera) | plugin `Content/Python` | python-engineer | S1.07, S1.09 (OD3) | ~200 | pytest: unscoped → `THEATRE_REFUSED`; `scopes: ["read","proposal"]` blocks a write-stage call; every name in legacy `mvl_agents/agents/dunia/nodes/execute_ops.py:32-40` still dispatches | G-CT | B |
| S1.17b | Host side: choreoGRAPH binder reads `agent_refused` from the contract (replacing the hand-kept 11-name set) and sends `scopes` | agents | python-engineer | S1.17a | ~200 | binder unit tests; starting with a contract that marks a bound tool refused fails closed | — | D |
| S1.18 | Handshake: `querylib.get_theatre_contract` (live index) + per-agent `requires` blocks in mihira_agents (legacy untouched) | theatre_py, agents | python-engineer | S1.09 | ~500 | host refuses an agent whose required tool's scope differs; warns and continues against an older theatre_py with no handshake tool | G-CT | D |
| S1.19 | Engine patch manifest: every THEATRE edit in the fork (USD stage actor hook, prim conversion helper, mesh translator CVar, style edits) listed with file, purpose, and a checker that greps the pinned engine ref for THEATRE markers | plugin (new doc + `Tools/`) | docs-writer + unreal-engineer | — | ~250 | checker run from plugin verify: every marker listed; an unlisted marker is red | — | C |
| S1.20 | CLAUDE.md split: root < ~10 KB (cross-cutting contracts), one guide per module, dated rulings to `.crew/history/`; fix false claims (15 modules, tool count read from the contract) | plugin | docs-writer | plan approved (new files only until code work is approved) | docs | root under 10 KB; every module has a guide; a heading-inventory diff proves no ruling was dropped; link check green | — | C |
| S1.21 | Early **insurance** snapshot (not the gate fixture): copies of `cor/sc_02` master + sh001-sh008, `cor/sc_05/sh001`, `bb3/sq02/sq02_sh001`, `MvlTakeRecorderModifier.uasset`; exporter JSON + reflection dump on today's build; stored outside any mounted `Content/` (e.g. `Tests/Fixtures/LegacyAssets/early/`) | plugin | qa-engineer | S1.01 | ~100 + binaries | manifest of hashes committed; reflection dump lists every export's class path | — | A |
| S1.22 | Bridge shutdown stops only its own listener (`TheatreAgentBridge.cpp:689` calls `StopAllListeners()`, which stops every HTTP listener in the process) | plugin | unreal-engineer | S1.14 | ~30 | test: a second router on another port keeps serving after the bridge module shuts down | full gates | E |
| S1.23 | `trust_env=False` on loopback HTTP clients (host → MCP / `/exec`) | agents (+ theatre_py `mcp_server` if it has one) | python-engineer | S1.14 | ~40 | test with `HTTP_PROXY` pointing at a dead proxy: loopback call still succeeds | — | E |
| S1.24 | Delete dead `BuildTheatreViewport` (`TheatreEditor.h:455`, `TheatreEditor.cpp:2685`, ~390 lines) | plugin | unreal-engineer | S1.14 | ~400 deleted (auto-waived) | zero references; Theatre.exe smoke boot via runner | full gates | E |
| S1.EXIT | Phase-1 exit review against doc 121: verify on PRs to all three repos against pinned partners; three red PRs linked; every tool scoped; CLAUDE.md split | — | qa-engineer | S1.14-S1.20 | — | checklist signed by the lead | — | — |

**Phase-1 critical path:** S1.01 → S1.02 → S1.03 (→ S1.03b) → S1.04 → S1.14 → S1.16 → S1.EXIT.
Lane B (S1.05-S1.13, S1.17a) must be done before S1.14/S1.16 need it; its own long pole is the lead's review of the S1.07
table.

---

## 3. Phase 2 entry gate

| ID | Gate | Owner | Done = |
|---|---|---|---|
| S2.0 | (1) phase-1 exit met; (2) **format-3 save work merged or parked** (OD5, lead's choice) — if merged, its tests are green under verify; if parked, it is on a branch and the working tree no longer carries `TheatreSceneData*` / `TheatreSceneFormat` / four take-type-map edits; (3) lead OK on the statics deviation (OD2) and the step-1 file-move deviations (doc 126 c); (4) lead keeps or renames the bottom module `Theatre`; (5) phase-2 estimate re-done with measured verify times from S1.14 | orchestrator | all five recorded |

---

## 4. Phase 2

### Step 1 — break the cycles, no reflected type changes module

| ID | Title | Repo | Owner | Prereqs | Est. lines | Acceptance check | Gate | Parallel |
|---|---|---|---|---|---|---|---|---|
| S2.1.01 | `TheatreGenAnim::CallPython` → L0 `TheatrePython::CallPython`, inline forwarder kept (59 call sites untouched) | plugin | unreal-engineer | S2.0 | ~300 | builds; no call site edited | full gates | — |
| S2.1.02 | Delete `TheatreShots.h:7` (`STakeRow.h`); add the includes it was silently supplying | plugin | unreal-engineer | S2.0 | ~100 | G-IC reports the cycle gone | full gates | with .01 |
| S2.1.03 | `TheatreNotify` + `ITheatreNotifier` + `ITheatreInputState` (L0, no Slate); replace the 16 notification sites and 3 pointer queries; guards keep exactly the subset they checked | plugin | unreal-engineer | S2.1.01 | ~900 | headless automation run: no new Warning/Error lines vs the previous run (log diff) | full gates | — |
| S2.1.04 | Take style keys replace `GetIcon/GetIconColor`; `STheatreToast`, `SViewportStatusMessage`, transport helpers (non-reflected Slate files) move to `TheatreSlateStyle`; `FTheatreSlateNotifier` registered; drop `Theatre` → `TheatreSlateStyle` **except** what `UTheatreInputSubsystem` / viewport click still need (they are reflected and move in S2.2.06) | plugin | unreal-engineer | S2.1.03 | ~800 | lead visual check: take icons/colours, toasts, status line unchanged | full gates | — |
| S2.1.05 | Take virtuals + `TheatreTakeTypes` (ADR 123 §2.5 #3-#7) replacing the four format-3 type maps | plugin | unreal-engineer | S2.1.04; S2.0(2) | ~1,200 | SceneData / UassetExport tests unchanged; exporter JSON on the S1.21 snapshot byte-identical | full gates | — |
| S2.1.06a | `FTheatreSequenceHooks`: shot loaded/unloaded, leave-shot guards, evaluation shield, pilot arbiter, bake probe (#2, #9-#11, #13); hook-completeness check at `TheatreEditor` startup + automation test | plugin | unreal-engineer | S2.1.05 | ~700 | hook test green; Route rows present after shot load | full gates | — |
| S2.1.06b | Projection holder replaces the two typed maps on `UTheatreShots`; 91 call sites through Sim-owned typed accessors | plugin | unreal-engineer | S2.1.06a | ~1,100 | G-RT (Route rows are rebuilt from the projection) | full gates | — |
| S2.1.06c | `ATheatreActor` spawn/track moves into Sim's shot-loaded handler; `ShotActors` → `TArray<TObjectPtr<AActor>>`; verify order against `TheatreTimeline.cpp:2402` | plugin | unreal-engineer | S2.1.06b | ~400 | G-GA, G-RT; shot enter/leave log order unchanged | full gates | — |
| S2.1.07 | `SimulationProxyClass` → `TSubclassOf<APawn>` + Sim-side `IsChildOf` check | plugin | unreal-engineer | S2.0 | ~60 | config test: the ini value still loads; `BP_TheatreCharacter` resolves | full gates | yes |
| S2.1.08 | Placement input processors and the AnimTake file picker split out of model code **into separate files inside today's modules** (module move happens in S2.2.10) | plugin | unreal-engineer | S2.1.04 | ~600 | lead visual check: mark placement, row placement, AnimTake "add from file" | full gates | yes |
| S2.1.09 | **Split `UTheatreStatics` by domain in place** (OD2): per-domain C++ static classes inside `Theatre`; `ShowUserNotice` (the only UFUNCTION) stays on `UTheatreStatics`; no reflected change | plugin | unreal-engineer | S2.1.06c | ~1,800 non-moved (moved blocks exempt) | reflection dump of `UTheatreStatics` unchanged; Python smoke `unreal.TheatreStatics.show_user_notice` exists | full gates | — |
| S2.1.10 | Split `TheatreSceneFormat` into pure / stage / upgrade parts in place (upgrade behind `ITheatreSceneUpgrader`) | plugin | unreal-engineer | S2.1.09; S2.0(2) | ~900 | SceneFormat tests incl. `Theatre.SceneFormat.MasterResolution` | full gates | — |
| S2.1.11 | Launcher class lookup survives a move (`TheatreEditorRun.cpp:328` via `FCoreRedirects::GetRedirectedName`, Warning on miss) — OD8 | **engine** | unreal-engineer | S2.0 | ~30 | lead build; quitting with a shot open still leaves the shot; a forced miss logs Warning | manual (no engine lane) | yes |
| S2.1.12 | One `FAgentConversation` behind the three chat panels (docked, viewport, choreoGRAPH line) | plugin | unreal-engineer | S2.0 | ~1,200 | lead visual check with `mock_agent_server.py` scripted normal / tool-call / clarification / error turns in all three panels | full gates | yes (UI only) |

### Step 2 — delete spikes, extract the domain modules (file moves + redirects)

All of S2.2.06-S2.2.10 are **serial** (each edits the uplugin and `Config/DefaultTheatre.ini`). A move PR without its redirect
lines never merges.

| ID | Title | Repo | Owner | Prereqs | Est. lines | Acceptance check | Gate | Parallel |
|---|---|---|---|---|---|---|---|---|
| S2.2.01 | Delete six `*Spike.*` + `TheatreFightProbe.cpp` (14,723 lines) and their console registrations; **edit `plan_gate.json`** (it issues `Theatre.GenAnim.{Jump,Ragdoll,Montage}Spike.Cancel` before the bake); re-check whether `Chaos` is still needed | plugin | unreal-engineer | step 1 done | ~200 non-deletion | no reference to any deleted symbol; G-GA from the edited plan | full gates | — |
| S2.2.02 | Create empty `TheatreStage/Sequence/Camera/Sim/BlockingEditor/Dev` modules, uplugin order (Theatre, Stage, Sequence, Camera, Sim, then UI), `Config/DefaultTheatre.ini` with empty `[CoreRedirects]`, layer config for G-IC in warn mode | plugin | unreal-engineer | S2.2.01 | ~400 | Theatre.exe boots and logs the six new modules loading | full gates | — |
| S2.2.03 | NavHarness / RecomposeHarness → TheatreDev; NavGroup deleted **or** moved to TheatreDev per the lead (must be answered before S2.2.09) | plugin | unreal-engineer | S2.2.02 | ~200 | the two harness consoles still register (or are gone, per answer) | full gates | — |
| S2.2.04 | *(reserved: optional `UFoleyDataBank` deletion after confirming no data asset of that class exists)* | plugin | unreal-engineer | S2.2.02 | ~150 | asset registry search for the class returns 0 | full gates | yes |
| **S2.2.05** | **FINAL redirect fixture + reflected baseline on the last pre-move build** (OD7): ADR 123 §2.8 fixture set, including one shot saved before and one after format-3 save work if it merged; write `Theatre.Migration.LegacyAssetsLoad` and the Python smoke | plugin | qa-engineer | S2.2.03 | ~600 + binaries | the new test passes against the pre-move build itself; baseline `Tools/reflected_baseline_theatre.json` committed | G-RD (created) | — |
| S2.2.06 | Move Stage files + Stage statics class + `UTheatreInputSubsystem` / viewport click → TheatreSlateStyle, with redirects | plugin | unreal-engineer | S2.2.05 | ~900 | G-RD; G-IC shows Stage clean | full gates + G-RD | — |
| S2.2.07 | Move Sequence files + Sequence statics class + redirects (**the move that touches shot assets**) | plugin | unreal-engineer | S2.2.06; S2.1.11 merged in engine | ~1,500 | G-RD; lead opens a **copy** of cor sc_02 and sc_05 in Theatre.exe, never the working data | full gates + G-RD | — |
| S2.2.08 | Move Camera files + Camera statics class + redirects; VCam Slate waiver per lead | plugin | unreal-engineer | S2.2.07 | ~800 | G-RD; `MvlTakeRecorderModifier` compiles with zero errors | full gates + G-RD | — |
| S2.2.09 | Move Sim model files (directory structure preserved so include paths do not change) + redirects; G-IC to **fail** mode for cycles / layers / Slate / redirects (file-size rule stays warn) | plugin | unreal-engineer | S2.2.08; NavGroup answered | ~1,500 (≈97k renamed) | G-RD incl. `BP_TheatreCharacter` parent `IsChildOf<ATheatreCharacterProxy>()`; `TheatreLocomotion` BP hash unchanged on the share | full gates + G-RD | — |
| S2.2.10 | `TheatreEditor/*/Blocking` → `TheatreBlockingEditor` (no reflected types there, checked); placement processors from S2.1.08 join it; shared chat files → `TheatreAgentBridge` | plugin | unreal-engineer | S2.2.09 | ~1,000 | lead visual check: choreoGRAPH tray, cast view, chat window | full gates | — |

### Step 3 — thin statics into function libraries; generated typed wrappers replace raw strings

| ID | Title | Repo | Owner | Prereqs | Est. lines | Acceptance check | Gate | Parallel |
|---|---|---|---|---|---|---|---|---|
| S2.3.01 | Generated wrappers + `TheatreContract::Call` + name constants + typed manual-edit step builders; the three C++ comparisons on its own `Cmd` (`TheatreRouteEdit.cpp:3240,3281`, `TheatreRouteGroup.cpp:2928`) switch to the constants (OD8) | plugin (+ theatre_py generator) | unreal-engineer + python-engineer | S2.2.10 | ~1,500 hand + generated | G-CT; comparisons reference constants only | full gates | — |
| S2.3.02a/b/c | Reshape the Stage / Sequence / Camera statics classes into each domain's one thin function library over its subsystem (no UFUNCTION moves) | plugin | unreal-engineer | S2.3.01 | ~600 each | reflection dump unchanged except added library classes | full gates | a, b, c serial |
| S2.3.03 | Stage + Sequence call sites → wrappers (behaviour change: Python errors reported, not swallowed; lead answers first) | plugin | unreal-engineer | S2.3.02c | ~800 | C6 count drops by the migrated number; every migrated site handles `bOk == false` | full gates | with .04/.05 |
| S2.3.04 | Camera, CameraConsole, Mocap, GenAnimEditor call sites | plugin | unreal-engineer | S2.3.02c | ~400 | as above | full gates | with .03/.05 |
| S2.3.05 | BlockingEditor call sites via step builders (`STheatreBlockingActorTab` 40, tie service 5, traversal console 2) | plugin | unreal-engineer | S2.3.01 | ~900 | as above; lead visual check of tray edits | full gates | with .03/.04 |
| S2.3.06 | TheatreSim bake callers last + `TheatreRouteGroupTest.cpp` (19 literals) | plugin | unreal-engineer | S2.3.03-.05 | ~1,200 | ADR 122 §8 out-of-date census identical before/after | full gates | — |
| S2.3.07 | C6 to fail mode; `TheatreExecutePythonCmd[Json]` `UE_DEPRECATED`, then private; `cpp_calls` now computed from `TheatreCmd::` usages | plugin | unreal-engineer | S2.3.06 | ~150 | a new raw call fails lint and compile | full gates | — |

### Step 4 — Python domain packages behind aliases (never in the same PR as any C++ module change)

Theatre_py-only prep (S2.4.01, S2.4.03) moves no public name and may start once S2.0 passes; public moves wait for S2.3.01 so
the later switch of C++ to canonical names is a regeneration, not hand edits.

| ID | Title | Repo | Owner | Prereqs | Est. lines | Acceptance check | Gate | Parallel |
|---|---|---|---|---|---|---|---|---|
| S2.4.01 | One ranked package list in the contract; dispatcher, guards, scene-camera rule derive from it; alias-aware resolve + data-driven nested-name canonicaliser (empty alias table); import-layer test in ratchet mode (ADR 124 P0, theatre_py half) | theatre_py | python-engineer | S2.0 | ~600 | G-IL allowlist = today's measured violations; nested `cmd` in `apply_manual_route_edit` / `propose_blocking_op` canonicalised by test | G-PY, G-IL, G-CT | yes |
| S2.4.02 | Plugin dispatcher reads the package list and aliases from the contract; `Theatre.uplugin` `"Version"` → N (number coordinated with the format-3 MIN raise, lead) | plugin `Content/Python` | python-engineer | S2.4.01 | ~200 | an older theatre_py is refused with the existing message; G-GA, G-RT | full gates | yes (no C++) |
| S2.4.03 | Core extractions, `_wrapper_layers` → assetlib, `_manifest_utils` → primlib, facades; generic-lib allowlist → 0 (ADR 124 P1) | theatre_py | python-engineer | S2.4.01 | ~1,200 | G-IL shrinks; G-PY identical | G-PY, G-IL, G-CT | yes |
| S2.4.04 | `sequencelib` (12 + 18 + 3 public, 9 private) with alias records; MIN = N (ADR 124 P2) | theatre_py | python-engineer | S2.4.02, S2.4.03, S2.3.01; lead answers on cohesion / mocap / camera atomics | ~1,000 | C4 green through aliases; deprecation counter dump after a lead session lists only expected names | G-PY, G-IL, G-CT, G-GA, G-RT | — |
| S2.4.05 | `cameralib` (8 public, 2 private) | theatre_py | python-engineer | S2.4.04 | ~300 | as above | same | — |
| S2.4.06 | `routelib`, GenAnim slice | theatre_py | python-engineer | S2.4.05 | ~600 | as above | same | — |
| S2.4.07 | `routelib`, the rest; proposal allowlist, `_MANUAL_CMDS`, 44 mirrors rekeyed | theatre_py | python-engineer | S2.4.06 | ~1,800 | as above; G-IL allowlist empty | same | — |
| S2.4.08 | Switch callers to canonical names at build N+1: regenerate contract + wrappers in the plugin; 16 skill mentions; `.crew` scripts; theatre-agents test imports. Separate PR per repo | plugin, theatre_py, agents | python-engineer | S2.4.07, S2.3.07 | ~400 + generated | alias-string scan (ADR 124 A8b) reports 0 outside the alias records | full gates | — |

### Step 5 — split the baker along its seams

| ID | Title | Repo | Owner | Prereqs | Est. lines | Acceptance check | Gate | Parallel |
|---|---|---|---|---|---|---|---|---|
| S2.5.01 | Baker static maps keyed per bake run instead of per process: `GPairLastGetUp` (`TheatreGenAnimBaker.cpp:6133`), `GPairLastPelvis` (`:9640`), `GFallLastPelvis` (`:9822`) — line numbers re-verified 2026-11-19 | plugin | unreal-engineer | S2.3.07 | ~150 | the same Route golden baked twice in one session logs identical warnings both times; G-GA, G-RT | full gates | — |
| S2.5.02-.07 | Split `TheatreGenAnimBaker.cpp` (11,434) into six move-only files: route traversal prep, pair/fall/sit/upper step functions, mark queue/arrival, measurement/readback, record, run orchestration; shared statics via one private header | plugin | unreal-engineer | S2.5.01, serial | ~300 non-moved each | every resulting file < 3,000; moved blocks byte-identical (§1.2) | full gates | serial |
| S2.5.08 | Split `TheatreRouteEdit.cpp` (4,011) | plugin | unreal-engineer | S2.5.01 | ~200 non-moved | < 3,000 | full gates | with .02-.07 |
| S2.5.09 | Split `TheatreRouteGroup.cpp` (3,626) | plugin | unreal-engineer | S2.5.01 | ~200 non-moved | < 3,000 | full gates | with .02-.07 |
| S2.5.10 | G-IC file-size rule to fail mode for TheatreSim | plugin | unreal-engineer | S2.5.07-.09 | ~10 | no Sim file > 3,000 | G-IC | — |
| S2.EXIT | Phase-2 exit review (doc 121 list) | — | qa-engineer | all above | — | checklist signed | all | — |

### Optional, end of phase 2, off the critical path (OD4)

| ID | Title | Prereq | Note |
|---|---|---|---|
| OPT.01 | Fold `TheatreAgentBridge` into the bottom module | lead says yes | orphans saved `[/Script/TheatreAgentBridge.TheatreAgentSettings]`; needs a settings migration slice first |
| OPT.02 | Fold `TheatreRenderEditor` into `TheatreRender` | lead says yes | puts the editor model into the render child; not recommended by ADR 123 |
| OPT.03 | Delete `TheatreDev` (module count 21 → 20) | lead says yes | harnesses deleted |

---

## 5. Release (gated on the lead's cut-over date)

| ID | Title | Repo | Owner | Prereqs | Est. lines | Acceptance check |
|---|---|---|---|---|---|---|
| R.01 | Fake Theatre for host tests: `/exec` stub serving canned replies keyed by contract names | agents | python-engineer | S1.09 | ~500 | a mihira chat turn completes against it on the box |
| R.02 | mihira_agents in verify + liveness with a **real chat turn** against the fake Theatre (`anthropic-api-key` credential exists) | deploy | cicd-engineer | R.01, S1.14 | ~200 | liveness red when the host cannot complete a turn |
| R.03 | `MIHIRA_ENV` default fails at startup, not at first turn | agents | python-engineer | — | ~50 | unit test |
| R.04 | Cut-over: `release.spec.json` agents entrypoint (today `server.app:app`), **and** `Jenkinsfile.platform`'s python bundle lock (`mvl_agents\requirements.lock`, line 88) and unit-test path (line 165) | deploy | deployment-engineer | R.02; lead's date | ~60 | platform dry run on channel `dev` ships mihira and passes liveness |
| R.05 | Archive `mvl_agents`, root `server/`, `ui.py` (and `Tools/AgentHost` per lead) | agents, plugin | python-engineer | one release on mihira | deletions | verify green; no import of archived paths |
| R.06 | Delete aliases, MIN = N+1, alias scan on (ADR 124 P6) | theatre_py | python-engineer | build N+1 shipped | ~200 | C5 green; old names refused loudly |
| R.07 | Process audit 8 weeks after the freeze: median PR size, merges bypassing verify | — | qa-engineer | — | — | median < ~2k; zero bypasses |

---

## 6. Where the known silent-failure items landed (OD8)

| Item | Slice |
|---|---|
| `TheatreEditorRun.cpp:328` `FindObject` ignores redirects | S2.1.11 (engine, before the Sequence move S2.2.07) |
| `_shot_root_guard.py:121-122` `getattr(..., None)` silently stops toasting | S1.08 |
| `write_guard.LIBS` / `scene_camera.READ_LIBS` keyed on lib names | S1.08 (before any Python move) |
| C++ comparisons on its own command strings | S2.3.01 (constants) — before S2.4.04 renames anything |
| `delete_asset`, `split_shot_files` called from C++ with no theatre_py `def` | S1.12 reports them in a two-name allowlist; **not fixed**; lead decides |
| Stale `theatre_tools.json` (no `get_scene_format_version`) | S1.09 |
| False `add_light.py:23` docstring | S1.07 |
| Baker static maps | S2.5.01 |
| `StopAllListeners` in bridge shutdown | S1.22 |
| `trust_env` on loopback | S1.23 |
| Dead `BuildTheatreViewport` | S1.24 |
| Three chat-panel copies | S2.1.12 |
| Engine patch manifest | S1.19 |
| Gate plan calls spike consoles | S2.2.01 |

---

## 7. Critical path

```
S1.01 box -> S1.02 runner -> S1.03 determinism (-> S1.03b) -> S1.04 Route golden -> S1.14 verify -> S1.16 red PRs -> S1.EXIT
  -> S2.0 entry gate (format-3 merged/parked, statics deviation OK)
  -> S2.1.01 -> .03 -> .04 -> .05 -> .06a -> .06b -> .06c -> .09 -> .10
  -> S2.2.01 -> .02 -> .03 -> .05 FIXTURE -> .06 -> .07 -> .08 -> .09 -> .10
  -> S2.3.01 -> .02a -> .02b -> .02c -> .06 -> .07
  -> S2.5.01 -> .02 -> .03 -> .04 -> .05 -> .06 -> .07 -> .10 -> S2.EXIT
Off the path: lane B/C/D/E in phase 1; S2.1.02/.07/.08/.11/.12; S2.2.04; S2.3.03-.05; all of step 4 (runs beside steps 3 and 5);
S2.5.08/.09; OPT.*; release.
```

Option the lead may take (not assumed): run step 5 beside step 3 (different files except the bake callers in S2.3.06); saves
about two weeks at the cost of rebase conflicts in the baker.

---

## 8. Duration re-estimate (honest, with the arithmetic)

### 8.1 Assumed verify times — replace with S1.01 / S1.14 measurements

| Item | Assumed | Basis |
|---|---|---|
| Incremental editor build, leaf change | 30 min | `Theatre` is 147k lines and everything depends on it; any core header change is far from leaf |
| Incremental build, core header / module creation / move | 75 min | same |
| Automation tests | 15 min | — |
| G-GA + G-RT (two Theatre.exe boots, stage + shot load, two bakes) | 60 min | `plan_gate.json` budgets 900 s stage, 900 s shot, 2,400 s bake as *timeouts*; typical assumed ~half |
| pytest theatre_py + mihira + legacy unit + contract checks | 20 min | — |
| **Plugin PR, core change** | **≈ 2.8 h** | 75 + 15 + 60 + 20 = 170 min |
| **Plugin PR, leaf change** | **≈ 2.1 h** | 30 + 15 + 60 + 20 = 125 min |
| theatre_py PR touching bake paths (cached pinned binaries) | ≈ 1.3 h | 60 + 20 = 80 min; 2.8 h if the cache is cold |
| agents PR | ≈ 0.3 h | — |
| Verify runs per merged slice | 1.6 | first-run failures + reruns after rebase |

### 8.2 Box capacity is not the binding constraint; the serial chain is

Phase-2 box hours: step 1 ~14 slices × 2.8 h × 1.6 ≈ 63 h; step 2 ~9 × (2.8 + 0.5 fixture) × 1.6 ≈ 48 h; step 3 ~9 × 2.8 × 1.6
≈ 40 h; step 4 ~8 × 1.3 × 1.6 + 2 plugin × 4.5 ≈ 26 h; step 5 ~10 × 2.8 × 1.6 ≈ 45 h. **Total ≈ 220 box-hours.** At ~14
usable hours/day (one platform release a week takes the box for most of a day; releases are serial with verify) that is
~16 box-days spread over the phase — fine on average, but **every serial slice waits 2.8 h + queue for its own verify**, and a
platform release in the queue adds up to a day to whichever slice is behind it.

Critical-path slices: phase 1 = 6 (+1 if determinism fails); phase 2 = 10 (step 1) + 9 (step 2) + 6 (step 3) + 8 (step 5) = **33**.

Per serial slice, realistic elapsed time = authoring (agent, hours) + one or two verify runs (3-6 h incl. queue) + lead review
+ lead visual QA where listed (the lead is often away) ≈ **1.0 to 1.5 working days**.

| Phase | Brief | Arithmetic | Re-estimate |
|---|---|---|---|
| 1 | 2-3 weeks | S1.01 5 d + S1.02 2 d + S1.03 2 d (+4 d with tolerance fallback and the lead's decision) + S1.04 3 d + S1.14 4 d + S1.16 1 d = 17 d (21 d) | **3.5-4.5 weeks**; lane B finishes inside that only if the lead reviews the 294-row scope table within the first two weeks |
| 2 | 3-4 weeks | 33 serial slices × 1.0-1.5 d = 33-50 d | **7-10 weeks**, plus however long the format-3 entry gate takes |
| Total freeze | 5-7 weeks | | **10.5-14.5 weeks** |

The brief's 3-4 weeks for phase 2 needs ~0.5 day per serial slice: every slice green on the first run, reviewed the same day,
no release in the queue. There is no measured verify history yet that would justify planning on it. The phase-2 number must be redone
at S2.0 with measured times (doc 121 already asks for a re-estimate after phase 1).
