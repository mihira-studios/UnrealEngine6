# 126 — Risks and open questions: codebase migration

- **Status:** PLAN (2026-11-19). Companion to doc 125 (the slice plan). Nothing here is a lead ruling; every question below is
  open. Where the plan picks a default so work is not blocked, it says so and says what changes if the answer differs.
- **Written in plain words on purpose.** Each question says what the thing is, not which slice it belongs to. The "must be
  answered before" column names the piece of work in words.

---

## How to read the blocking column

- **Blocks start** = no implementation work can begin until it is answered.
- **Blocks <work>** = work can start; this question must be answered before the named piece of work starts (or merges, where
  it says so).
- **Later** = can wait; the plan's default holds until then.

---

## (a) The brief's four open questions

| Question | Plan's default meanwhile | Blocking |
|---|---|---|
| **Delete `TheatreNavGroup` with the spikes?** Production reaches it only through one console registration (`Theatre.cpp:9`). Options: delete it, or keep it in the new dev-only module for formation measurements. | none; both options cost about the same | **Blocks moving the simulation code into its new module** (it would otherwise be moved with it). Needed during phase 2, step 2. |
| **mihira_agents cut-over date.** | legacy stack keeps shipping; nothing in phases 1-2 breaks it (every handler it calls gets a scope before enforcement turns on) | **Blocks switching the release entrypoint.** Not on the freeze's critical path. Note: the cut-over is more than `release.spec.json`'s entrypoint — the platform pipeline builds the shipped Python from `mvl_agents\requirements.lock` and runs `mvl_agents\tests\unit` (`Jenkinsfile.platform:88,165`). |
| **Should the MCP server / agent host require the bridge token?** 294 dispatchable handlers sit on loopback; `/exec` has one shared token and no caller identity. | dispatcher-level scope enforcement plus self-declared narrowing ships in phase 1; it narrows, it does not authenticate | Later — but **before the first release after the freeze**. An auth model is a one-way door; see also "per-agent permissions" in (b). |
| **`set_shot_instance_transform`: does it save or not?** The code says it does not; its own top docstring and the composer's docstring say it does. | the declared `saves` value is taken from what the code does, and the contradiction is flagged in the review table | Later. If the answer is "it should save", that is a behaviour change and becomes its own small fix after the freeze. |

---

## (b) Open questions from the three ADRs, deduplicated and merged

| # | Question (merged) | Source | Plan's default | Blocking |
|---|---|---|---|---|
| 1 | **Ratify the contract file's shape** — the schema number, scope list, alias record, package ranks, the list of parameters that carry command names. This is the one-way door everything else builds on. | contract ADR (whole), package ADR "data the contract must carry" | schema v1 = contract ADR + the package ADR's fields, with the package ADR's alias fields (orchestrator decision) | **Blocks merging the contract generator.** The generator can be written first; it cannot merge. |
| 2 | **A fifth scope, `session`**, for the five handlers that only change what is loaded or targeted in memory (enter/leave shot, shot design, edit target, refresh). | contract ADR | add `session` | **Blocks the scope backfill** (all 294 handlers). Changing the scope list later is a one-way door for every reader. |
| 3 | **Who signs off the 90 new scopes and 294 `saves` values?** They decide what agents can reach and what the write guard protects. | contract ADR | one table in one review, the lead signs | **Blocks merging the scope backfill**, which in turn blocks scope enforcement, the guard switch and the phase-1 exit. The lead's review time is on the phase-1 critical path. |
| 4 | **Per-agent permissions on `/exec`** (separate tokens per agent), and should choreoGRAPH and Dunia keep sharing one MCP server? Merged with the brief's bridge-token question. | contract ADR; brief | self-declared narrowing only | Later (before the first post-freeze release). |
| 5 | **May any command's bare name change during the migration** (not just move to a new package)? | contract ADR; package ADR rule "stems never renamed" | no; every move keeps its bare name | Blocks the first Python package move only if the answer is yes. |
| 6 | **Do Theatre's C++ automation tests run on every plugin PR?** | contract ADR | yes — the verify job runs them; the "broken mirror goes red" acceptance needs it | Answered by the plan; lead to confirm before the verify job is built. |
| 7 | **Python-to-C++ calls** (Python calling `TheatreCameraTakeLibrary` etc.) — in this contract or a later one? | contract ADR | later | Later. |
| 8 | **Wrappers report Python errors that today are silently turned into an empty result.** Ship that with the call-site migration, knowing some panels will start showing errors that always happened? | contract ADR | yes, per migrated call site, each handling failure at least by logging | **Blocks migrating C++ call sites to the generated wrappers** (phase 2, step 3). The wrappers themselves can land first. |
| 9 | **Keep the name `Theatre` for the bottom module** (new names for the domain modules), because ini sections and the launcher's hard-coded strings cannot be redirected? | module ADR | keep `Theatre` | **Blocks phase 2** (entry gate). |
| 10 | **Module merges** (agent bridge into the bottom module; render editor into render). | brief; module ADR | no merges (21 modules); optional work at the very end | Later. The plan does not depend on it. |
| 11 | **Rollback after the move.** Once a moved build saves a shot, older builds cannot open its takes. Is "every hotfix build from the old branch carries reverse redirects" enough, or should the moved build back up each shot asset the first time it re-saves it? | module ADR | reverse redirects only | **Blocks moving the shot/timeline code** (the one move that touches shot assets). If the answer is "back up on first save", that backup code must merge before that move. |
| 12 | **Take-registry change vs. format-3 save work**: wait for format-3 to merge, or have format-3 adopt the new virtual? Merged with the orchestrator's entry gate "format-3 merged or parked before phase 2". | module ADR §5; orchestrator | wait | **Blocks phase 2** (entry gate). Parking has a cost: see risk "format-3 collision". |
| 13 | **Waypoint take** belongs with shots and the timeline, not with simulation? | module ADR | yes | Blocks moving the shot/timeline code. |
| 14 | **VCam exception**: the camera module keeps a Slate dependency for the VCam recording path until it has a test? | module ADR | yes, as a listed waiver | Blocks moving the camera code. |
| 15 | **What did "core under ~40k lines" mean?** The new bottom module is ~5k by construction; all model code outside simulation is ~31k; what is left of today's core after Blocking leaves is ~44.7k. | module ADR | the bottom module | Blocks the phase-2 exit sign-off only. |
| 16 | **assetlib's rank**: below primlib (zero public moves) or the brief's top-level peer (moves `add_asset` and two assembly placers)? | package ADR | below primlib | Blocks the first Python package move. |
| 17 | **Alias window in wall-clock time.** "One release" = one plugin build after the last in-repo caller of an old name is gone. How often do builds ship? Only one published release exists on disk (2026-06-12). | package ADR; orchestrator decision on alias fields | aliases live until `THEATRE_BUILD_MIN` passes their `until_build` | Later (before deleting any alias). |
| 18 | **Cohesion-only moves** of reads that have no layering need (`get_scene_data`, `get_scene_format_version`, `list_sublayered_takes_for_prim` to the sequence package; camera-design reads to the camera package). | package ADR | move the first three; leave camera-design reads in querylib | Blocks the sequence-package move. |
| 19 | **Mocap handlers**: sequence package, choreoGRAPH package, or their own? | package ADR | sequence package | Blocks the sequence-package move. |
| 20 | **Camera prim atomics** (`add_camera`, intrinsics, console settings): the brief puts intrinsics in the camera package; the package ADR keeps them in primlib (four names C++ calls bare would otherwise move for no layering gain). | brief vs package ADR | stay in primlib | Blocks the camera-package move. |
| 21 | **A separate set-design package later**, or is "acyclic but spread across four packages" acceptable? | package ADR | acceptable for now | Later. |
| 22 | **Legacy hosts**: is `mvl_agents` still shipped, and is `Tools/AgentHost` dead? | package ADR | yes / dead | Later; decides the scope of the final old-name scan. |
| 23 | **`delete_asset` and `split_shot_files`**: C++ calls them; no theatre_py `def` exists, so both fail at runtime with "unknown command". Bugs, or unfinished work? (`TheatreTimeline.cpp` is modified in the working tree.) | package ADR; orchestrator | report only; the C++ call-name check carries exactly these two in a known-missing list | **Blocks turning the removed-handler check from report to fail mode.** The plan does not fix them during the freeze. |
| 24 | **Raise `THEATRE_BUILD_MIN` when the first package moves**, ending theatre_py-only patches for older builds — and coordinate it with format-3's planned raise into one build? | package ADR; contract ADR alias rule | coordinate both into one build number | **Blocks the plugin dispatcher change that bumps the build number** (phase 2, step 4). |
| 25 | **Is the verify box the lead's workstation**, and can it hold a second engine workspace (release builds pull `C:\dev\UnrealEngine` in place), a frozen copy of the cor sequence, the `T:` content the gate shots resolve, TheatreLocomotion and GASP content, and an interactive desktop session so Theatre.exe can render? | new (found reading the CI files) | a dedicated engine workspace on the same box | **Blocks start.** It is the first slice. |
| 26 | **Determinism fallback**: if the GenAnim gate's md5 is not reproducible off the lead's machine, what tolerance on per-step root position and yaw is acceptable? | brief; orchestrator decision | md5 first; ask only if it fails | Blocks the verify job's gate stage, and only if md5 fails. |
| 27 | **Where do the binary fixture assets live?** Shot `.uasset` copies inside the plugin's `Content/` would be mounted as plugin content. | new | outside any mounted `Content/` (e.g. a `Tests/Fixtures/` folder copied to a temp mount by the test) | Blocks capturing the early insurance snapshot. Two-way door. |

---

## (c) Deviations from the brief this plan makes, and why

| Deviation | Why | Needs the lead's OK? |
|---|---|---|
| **Splitting the statics class happens in step 1, not step 3.** The brief's step 3 "thin the statics" comes after the module extraction. The statics source includes the timeline, section, scene and shot headers (`TheatreStatics.cpp:30,39,45-46`), so any statics left in the bottom module after extraction would make the bottom module depend on the shot module above it — a cycle. The plan splits the class by domain *in place* in step 1 (no file leaves its module, no reflected change; the one Blueprint/Python-visible function `ShowUserNotice` stays where it is), lets each piece travel with its domain in step 2, and keeps step 3 as "reshape into one function library per domain + generated wrappers". | code evidence above | **Yes** (orchestrator flagged it) |
| **Step 1 moves a few non-reflected Slate files** (`STheatreToast`, `SViewportStatusMessage`, the transport helpers) into the shared style module. The brief says step 1 moves no files; the module ADR's own text says the same and then moves these files in its step 1d. They carry no serialized name, so no redirect is needed; they are the only way to drop the core → style dependency in step 1. The reflected input subsystem and viewport click stay until step 2 (after the redirect fixture). | needed for "Slate out of core"; zero asset risk | **Yes.** If refused: they move in the first step-2 move instead, and "core is Slate-free" becomes true at the end of step 2 rather than step 1 (it is a phase-2 exit item either way). |
| **Placement input code is split into its own files in step 1 but changes module only in step 2.** The module ADR has it leave model code in step 1 for a module (the Blocking editor module) that does not exist until step 2. | ordering contradiction in the ADR | No (follows the brief's rule) |
| **Phase-1 "removed handler goes red" uses a source scanner, not the generated wrappers.** The contract ADR computes the list of names C++ calls from wrapper usages, which do not exist until phase 2 step 3. Phase 1 computes it from a scanner over raw strings (including names inside ternaries); it switches to wrapper usages when the raw strings are gone. | the acceptance criterion is in phase 1 | No |
| **The brief's phase-1 exit lists "every tool scoped" but not dispatcher enforcement**; the plan ships enforcement in phase 1 anyway, right after the backfill, because it is independent of structure and the legacy stack is safe once everything is scoped. | cheap, high value | No |
| **The import-time generator `gen_theatre_api.py` is retired**, not taught the new package list (the package ADR's first step assumed it lives on). | the contract ADR replaces it; it imports every handler and degrades to error rows | No |
| **Python prep (shared helpers, single package list) may start alongside C++ steps 2-3**; public package moves still wait until the C++ wrappers exist, so the later switch of C++ to new names is a regeneration. | shortens the calendar without breaking the "never in the same PR" rule | No — but the lead may prefer strict step order. |
| **Module count goes to 21**, not "near today's 15". The two merges the brief proposed lose saved agent settings (no redirect exists for ini sections) or put the editor model into the render child process. | module ADR evidence | Already an open question (merges) |
| **Duration: phase 1 ≈ 3.5-4.5 weeks, phase 2 ≈ 7-10 weeks** instead of 2-3 / 3-4. Arithmetic in doc 125 §8. | serial chain of ~33 slices, each waiting ~3 h for its own verify plus review | Informational; re-estimate at the phase-2 entry gate |
| **Size cap counting rule**: renames count only their changed lines (git `-M50%`, rename limit raised), code moved between files counts only non-moved lines (`--color-moved`), pure deletions are auto-waived, generated files exempt. | without it the simulation move (~97k renamed lines) and the baker split cannot exist as slices | No (process detail), but the lead should know |

---

## (d) The brief's numbers the ADRs found wrong

- Core module size: brief ~133k → **147,196** lines (298 files).
- Blocking inside it: ~95k → **102,496**.
- Files in core including Slate: 26 → **30** with a direct include, plus 7 public headers carrying Slate types by forward declaration.
- "`ATheatreTimeline`": it is **`UTheatreTimeline`, an editor subsystem**, 3,849 lines (the 8-module reach is right).
- Agent bridge module: 743 → **868**. Render editor module: 867 → **982**.
- `THEATRE_BUILD_MAX = 1, never moved` → **`THEATRE_BUILD_MAX = 2`** and `Theatre.uplugin` `"Version": 2` (the module's own docstring still says 1).
- Tools: "90 of 270 unscoped" → 90 unscoped is right; **294 dispatchable modules, 21 agent-refused, 273 agent-visible, 272 in the committed spec** (stale by one today).
- Raw command strings in C++: "80 (57 / 20 / 3)" → **~168-170 `lib.cmd` literals (77 distinct) plus 31-52 bare-name call sites**; the two ADRs measured the bare count differently and neither reproduces 80.
- "UI hardcodes 63 handler strings" → **50** in the editor module (40 in one tab file); 63 not reproduced.
- "10 hand-bumped version constants" → **22 hashed fingerprint version strings** (10 C++, 12 Python) **plus at least 8 schema-version integers**.
- animlib public handlers: 135 → **136** (46 `propose_*`).
- CLAUDE.md "ten modules" → **15**; CLAUDE.md "94 tools" → **272/273**.
- "Python renames change the agents' tool names" → **false for the live host**: MCP tool names, the choreoGRAPH binder and the proposal op vocabulary use bare names, which do not change.
- `write_guard.py` docstring "87 unscoped" → **90**.
- "Module count stays near 15" → **21** under the module ADR.
- (Holds) spikes ~14.6k → 14,600 + 123 header lines; NavGroup 4.9k → 4,882 + 116; statics ~2.25k → 2,254; ~20 rule mirrors → 21.

---

## (e) Top risks

| Risk | What it would look like | Trigger that tells us it is happening | Mitigation |
|---|---|---|---|
| **The kill shot: the freeze ends, the net exists, the process does not change.** Big drops resume and the net is bypassed "just once". | a 10k+ line PR merged with a waiver; a direct push; a red verify overridden | any merge without a green verify; any PR over the cap without a written waiver reason; median PR size above ~2k in any two-week window | branch protection on all three repos (mechanical, not a promise); size check with an explicit waiver label that shows in the audit; the 8-week audit is a scheduled task, not a hope |
| **One build box, shared with releases, serial.** | PR verify waits behind a platform release's multi-hour engine build; developers start merging on "it built locally" | verify queue > 2 h on > 20% of PRs over a week (brief's trigger for a second box) | one executor so runs never interleave; cached binaries of the pinned plugin rev so Python PRs skip the build; second box when the trigger fires |
| **Verify and release fight over one engine tree.** Release builds pull `C:\dev\UnrealEngine` in place (`Jenkinsfile.platform:61`); a verify job that checks out PR revisions of the plugin inside that tree would ship whatever PR ran last. | a release built with an unmerged plugin revision | `git rev-parse HEAD` of the release workspace differs before and after a verify run | separate verify workspace (first slice), checked by its acceptance test |
| **Headless goldens are not deterministic off the lead's machine.** The gate enables parallel animation update and physics; it has only ever been proven in one environment. | md5 differs on the box with no code change; or differs run to run | the determinism proof's three runs disagree with each other or with `5bc2920f` | prove it first, before anything depends on it; fallback is a tolerance diff, epsilon chosen by the lead; same question for the Python goldens, which depend on the exact USD build (a different USD build changes Route hashes) |
| **Theatre.exe hangs or faults on shutdown on the box.** Already seen: the platform pipeline dropped its editor open-test because the editor hangs on shutdown-after-quit; locally Theatre.exe faults on exit. | Jenkins executor stuck until the 12-hour timeout | a verify run exceeding its expected time with "AGENT DRIVER DONE" already in the log | the runner kills the process on the sentinel and never depends on a clean shutdown; hard timeout |
| **Theatre.exe needs a desktop to render.** A Jenkins agent running as a service may have none. | stage never mounts; empty viewport; GPU errors | the smoke boot never reaches "mounted mode switch overlay" | interactive logged-in session for the agent, decided in the first slice |
| **Lossy rollback after a moved build saves a shot.** The asset then names the new module; an older build drops the take subobjects on load and loses them if it saves again. | a take silently missing in an older build | any shot `.uasset` whose name table contains `/Script/TheatreSequence` being opened by a pre-move build | the moves ship in one release; hotfix builds from the old branch carry reverse redirects generated from the same table; during phase 2 the lead verifies moves on **copies**, never the working cor data; optional backup-on-first-save (open question) |
| **`BP_TheatreCharacter` in the content-only TheatreLocomotion plugin is parented to a class that moves.** It lives on a shared location, not in this repo. Load works through the class redirect, but if anyone's moved build re-saves that Blueprint, every older build — including whatever artists run — loses its parent class. | characters fail to spawn in an older build after someone's editor session | the Blueprint's file hash on the share changes during the freeze | treat the share as read-only during the freeze; the verify job checks the hash; redirects are permanent (format ≤ 2 sequences load `.uasset`s forever) |
| **Format-3 / show-sync work collides with the take registry and the scene-format split.** Four new take-type maps, the scene-format file and the uasset exporter are all both edited by that work and replaced by this plan. The redirect fixture's exporter output must be captured with the exporter version that will be compared later. | merge conflicts; or worse, a fixture captured with an old exporter whose later change makes the "byte-identical" comparison meaningless | format-3 edits still uncommitted at the phase-2 entry gate; any exporter change after the fixture capture | explicit entry gate (merged or parked, lead's choice); if parked, the later format-3 merge rebases onto the new virtuals and the fixture's reflection dump (class paths, property counts — exporter-independent) becomes the primary proof, the exporter JSON secondary |
| **A rename misses a nested command name.** Command names travel inside arguments (`apply_manual_route_edit` steps, `propose_blocking_op`) and in three C++ string comparisons. | an edit that compiles, dispatches, and silently does nothing (e.g. the tab no longer switches on create) | deprecation log lines naming an old name after the switch; the alias scan finding a string | data-driven canonicaliser over the contract's list of name-carrying parameters; C++ comparisons switched to generated constants before any rename |
| **Silent guard regression when a handler leaves `querylib`/the old libs.** Today's write guard and scene-camera rule key on library names. | a writer bypasses the newer-scene-format write guard | classification-equivalence test failing | guards switch to declared scope in phase 1, before any Python move |
| **Spike deletion changes the gate run.** The gate plan cancels three spikes before baking; the spikes and the production baker share a process-wide fixed-step clock. | gate fails or logs unknown-command lines after deletion | gate log after the deletion slice | edit the gate plan in the same slice; the production baker does not include any spike header (checked) |
| **Lead review is the real bottleneck.** The scope table (294 rows), visual checks on UI slices, and the entry-gate decisions all need the lead. | slices green but unmerged for days | a green PR waiting for lead review > 2 working days | batch reviews; the plan lists every lead-only check up front; agents decide two-way doors and record them |
| **Test scripts and docs disagree about which shot is the test shot.** `test_target.py` names sh003 while CLAUDE.md names sh002 and its comment still cites an old gate md5; the CI README says `D:\` where the pipelines use `C:\`. | a golden or gate run against the wrong shot | goldens referencing the live test shot | goldens use a frozen fixture copy, never the live test shot |

---

## Questions that block the start of implementation

1. Is the verify box the lead's workstation, and can it host a second engine workspace, the frozen cor data, the `T:` content,
   TheatreLocomotion/GASP, and an interactive desktop session?
2. The lead approves this plan (lifting "plan only" for the phase-1 slices).

Everything else blocks a named later piece of work (see the tables). The ones that block **phase 2 as a whole**: format-3
merged or parked; the statics-split and step-1 file-move deviations; keeping the name `Theatre` for the bottom module. The ones
on the **phase-1 critical path**: ratifying the contract shape; the fifth scope; who signs the 294-row table (and when).

---

## Contradictions and unsupported claims found in the ADRs

- **Contract ADR example puts `routelib.set_route_mark` in domain `sequence`** (§2.2). The package ADR puts routelib in the
  choreoGRAPH/simulation domain; wrappers generated from that example would land in the wrong C++ namespace.
- **Alias record fields differ** (`introduced_build` / `last_caller_build` vs `since_build` / `until_build`). Resolved by the
  orchestrator in favour of the package ADR's fields; mapping `until = last_caller + 1`.
- **The package ADR's first step updates `gen_theatre_api.py`'s lib list; the contract ADR retires that generator.** The plan
  follows the contract ADR (stronger evidence: it imports every handler and turns failures into error rows).
- **The package ADR expects the contract to hold the ranked package list and the name-carrying parameters; the contract ADR's
  schema has neither.** Added to schema v1 before it is ratified.
- **Raw-string counts disagree** (bare-name call sites: 31 vs 52) and neither reproduces the brief's 80.
- **The contract ADR's "removed handler" check depends on wrappers that only exist in phase 2**, while the brief needs that red
  test at phase-1 exit. Plan uses a scanner in phase 1.
- **The contract ADR says the sim gate is "run by the lead, not by this ADR"**; the brief's goal is that the verify lane runs it.
  The brief wins.
- **The module ADR says its step 1 moves no file, then moves the toast/status widgets in step 1d, and moves placement code in
  step 1h into a module created only in step 2b.** Its step 2a moves the harnesses into the dev module that step 2b creates.
  The plan reorders these (doc 125 step 1 / step 2).
- **The module ADR's fixture rule ("captured with the format-3 exporter") has no branch for the format-3 work being parked.**
- **No ADR mentions that the GenAnim gate plan issues spike console commands**, or that release builds share the engine tree a
  verify job would need, or that the verify box may not have a desktop session.
- **Unsupported, needs measuring:** every build/verify duration in doc 125 §8 is assumed; the Route bake's per-step CSV is
  assumed to exist (if not, a small dump is added).
