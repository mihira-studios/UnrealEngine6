# 88 - F1 research: simulating several characters together ("islands")

Status: RESEARCH ONLY (unreal-engineer, 2026-10-13). Nothing was built, run or edited. No git. Line numbers were read on
2026-10-13 against the working tree while other agents were editing `TheatreGenAnimBaker.cpp`, `TheatreShotSimCommon.*` and
the camera-take library, so baker line numbers can drift by a few lines. Any engine claim is cited to
`C:\dev\UnrealEngine\Engine\Source\...` or marked UNVERIFIED. Nothing below is a lead ruling unless it is quoted with its file.

Inputs read: 75 (F1, F gate, F2a, H2, OQ7), 76 (+ addenda, section 6.3), 76b, 81, 82, 80 ("Multi-character v1"), 84, 85,
64 (R4-R6), 65 (acceptance), 66 sections 5-6, both 2026-10-12 checkpoints. Code: `TheatreShotSimSession.{h,cpp}`,
`TheatreShotSimCommon.h`, `TheatreGenAnimBaker.{h,cpp}`, `TheatreGenAnimBakeCommon.cpp`, `TheatreGenAnimSolveWorld.h`,
`TheatreNavGroup.cpp`, `TheatreRouteTake.cpp`, `TheatreCharacterActivation.{h,cpp}`, `TheatreNavDriverComponent.cpp`,
`TheatreGround.h`, `TheatreNavGeometry.cpp`, `TheatreRouteSolvePreview.cpp`, `TheatreRouteTiming.h`; theatre_py
`animlib/_route_islands.py`, `_route_bake_records.py`, `_direction_bakes.py`, `_route_shot.py`, `record_route_bake.py`,
`load_skel_anim_to_layer.py`, `create_moment.py`, `create_group.py`, `querylib/get_shot_direction.py`, `get_route_take.py`.

---

## Summary for the lead (plain language)

**What F1 is.** Today a Route bake simulates one character. F1 makes one bake simulate every character that belongs together
(an "island": characters joined by a shared moment or a group) on one clock, writes one file per character plus one shared
bake record, and switches them all on together.

**Good news - more is ready than the plan assumed.**
- The Python side already handles islands end to end: it works out which characters belong together, in what order islands must
  bake, refuses loops and deadlocks, has a bake-record writer for any number of characters, marks every member out of date when
  one is edited, and already computes the "PARTIAL" state (one member playing an older bake). None of that needs designing.
- Characters cannot physically interfere with each other in the simulation today: they do not collide, the ground probe ignores
  other characters, and characters are left out of the walkable-surface build. So two characters with no moment between them
  should come out of an island bake moving *exactly* as they do when baked alone. That gives F1 a very strong, cheap test.

**The real work is in C++:** the simulation session and the baker hold "one character" in about 30 places (table in section 1).

**Three things the plan gets wrong or leaves out.**
1. **F1 cannot be tested with a moment.** Moments are refused by the bake today and their timing (the early arriver waiting) is
   F2a. Recommendation: test F1 with a **group** of two characters (`animlib.create_group`) - that forms an island with no
   interaction - and pull the *simulation* half of F2a (waiting for the moment, holding it) into the F track straight after F1;
   leave F2a's authoring UI (drag-to-meet, Scene tab, ribbon) as its own slice.
2. **The bake must read the whole island in one go.** Today it asks Python about one take; asking once per member could record
   hashes from two different moments in time if anything is edited in between, and a stale bake would then show as fresh.
3. **F1's own acceptance test ("activate an older take for one member -> PARTIAL") needs a way to activate an older bake**, which
   does not exist (it was listed as optional, "pick older bake versions on activation"). F1 needs a small console command for it.

**Characters walking through each other.** Nothing stops it and nothing reports it today. This is already decided at the top
level - doc 64 R4: "Event-driven hero interactions; reactive avoidance only for background, later", RULED "agree" to the sim
detecting conflicts and proposing events (`64-brief-shot-simulation.md:68-70`). So F1 should *detect and warn* (a bake warning
naming both characters and the time), not steer around.

**Decisions you need to make (details in section 10):** what "bake one character of an island" means (recommend: it always
bakes the whole island); whether switching an island on is all-or-nothing (recommend: yes, with the previous bakes put back on
failure); keep one shared time range for every member's file (recommend: yes, no format change).

**Build order (section 9):** Python island snapshot + island record call -> session holds several characters (no behaviour
change) -> Route baker simulates an island (no writing) -> writing, recording, switching on as a unit, PARTIAL badge -> bake
every out-of-date island in order. Then moments (F2a simulation half), island preview, F2a UI.

---

## 1. Every N = 1 assumption, and what N needs

"Session" = `Source/Theatre/Private/Blocking/TheatreShotSimSession.{h,cpp}`; "Baker" = `Source/Theatre/Private/Blocking/TheatreGenAnimBaker.cpp`;
"BakerH" = `Source/Theatre/Public/Blocking/TheatreGenAnimBaker.h`.

| # | Where (file:line) | What assumes one character | What N needs |
|---|---|---|---|
| 1 | Session.h:130-134 `FShotSimRecording::Tracks[MaxTracks=2]`, comment "ISLAND TODO ... a re-run, not a member" | track index = run index (0 bake, 1 determinism re-run) | tracks indexed `[run][member]`; member 0 keeps today's layout |
| 2 | Session.cpp:58-61, 68 `FShotSimRun::RunIndex`, `ActiveTrack` | one active track stepped per post-tick | one active *run*, all its member tracks stepped per post-tick |
| 3 | Session.cpp:331-437 `OnWorldPostActorTick` | gate / off-dt / sample / capture / step for ONE track | same sequence per member in member order inside one post-tick; one shared step counter (one clock) |
| 4 | Session.cpp:545-637 `SpawnTrack` | one `Client->Spawn` per run, seed `0x7EA7` once before it (`:565-566`) | spawn every member on the same core tick; re-seed before EACH member's spawn (keeps each member's spawn state equal to its solo bake) |
| 5 | Session.cpp:594-611 `LiveProxies != 1` ("ISLAND TODO") | exactly one proxy alive | exactly (members spawned) alive; keep the N = 1 text for the solo path |
| 6 | Session.cpp:465-543 `TickSimulation` | run done = one track `bDone`; stall guard reads one track's `LastTickWall` | run done = every member's track done; one stall clock per run |
| 7 | Session.cpp:243-279 `StopSimulation`/`DestroyProxy` loop over `MaxTracks` | one proxy per track | destroy every member proxy of every run |
| 8 | Session.cpp:684-703 `WriteRootCsv` | Tracks[0] + Tracks[1] as `b_` columns | member 0's file byte-identical (the md5 gates read it); extra members write extra files only when N > 1 |
| 9 | Session.h:154-171 `FShotSimConfig` (`NumRuns`, `TakeKey`) | no member count | `NumMembers` (default 1); `TakeKey` = island label for logs |
| 10 | Session.h:197-250 `IShotSimClient` hooks | `(RunIndex, ...)` only | `(RunIndex, MemberIndex, ...)`; `Spawn` per member |
| 11 | Baker:396-509 `FTheatreGenAnimBakeRun` | one `CharacterPath`, `Binding`, `Cal`, `StartFeet`, `SolverMarks`, `MarkQueues`, `RoutePlan`, `RouteCacheFrames`, `CachePath`, `Sims[2]`, `Warnings` | a per-member struct (character, binding, calibration, start, marks, queues, plan, overlays, sims, artifact, timings, outcome); island-level fields stay (range, Dt, island id/hash, fingerprint) |
| 12 | Baker:1867-1883 StartRouteBake | refuses any island with > 1 member, any moment, any group | allow multi-member group islands; keep refusing moments until the moment simulation lands |
| 13 | Baker:1809-1837 snapshot | one `querylib.get_route_take` call (one model build, `get_route_take.py:50`) | ONE call returning every member + the island from ONE model build (section 6 risk) |
| 14 | Baker:1759-1774 stray-proxy refusal | 0 proxies before start | unchanged (still 0 before start) |
| 15 | Baker:2077-2112 `SolveOnce` lambda | writes `R->Sims[0]` | per member |
| 16 | Baker:2085-2088 navmesh | one build anchored on this take's START/GOAL (`TheatreGenAnimSolveWorld.h:52-55,93-94`) | one build per member (the build is anchored on that member's START/GOAL; a shared build cannot be anchored on N pairs) |
| 17 | Baker:872-917 `PrepareSimRun` | re-solve of one take on run 1 | re-solve every member before any member spawns |
| 18 | Baker:920-932 `SpawnSimProxy` | spawn params from the one take | per member |
| 19 | Baker:2903-2955 `OnPathFinished` | payload = RunIndex; reads `Sims[RunIndex]`, `SimTrack(R,RunIndex).Proxy` | payload = (RunIndex, MemberIndex) per binding |
| 20 | Baker:3365-3382 settle / end | `bOutDone` ends THE run | member's end step is decided per member; the run ends when every member's end is decided and reached (section 2) |
| 21 | Baker:3395-3433 hard cap / cut-off | one `bCutOff` | per member (record already supports per-member `outcome`, section 6) |
| 22 | Baker:3434-3446 progress | `BroadcastProgress(R.TakePath, ...)` | island label; same delegates |
| 23 | Baker:4237-4251, 3726-3732 determinism | `CompareRoots(Sims[0], Sims[1])` | compare every member's run 0 vs run 1 |
| 24 | Baker:4254-4282 pre-write checks | one `Target` skeletal component, one `W_c` check | per member |
| 25 | Baker:4498-4545 reserve + write | one `new_route_artifact_path`, one `WriteCache` | per member, takeId order |
| 26 | Baker:4547-4588 record | `animlib.record_route_bake` = solo wrapper; refuses non-solo (`record_route_bake.py:70-72`) | a new island wrapper over `record_island_bake` (already N-member, `_route_bake_records.py:419-548`) |
| 27 | Baker:4590-4610 activate | one `TheatreRoute::ActivateTake`; "Never rolled back" | activation of the island as a unit with restore (section 6) |
| 28 | Baker:3959-4053 verify | one `FReadbackVerifySetup` | per member, sequential (the verify has its own single ticker) |
| 29 | Baker:691-694 `GetActiveTakePath`; RouteTake.cpp:715-726 ActivateTake carve-out | "the baker may activate the take it is baking" compares ONE path | `IsBakingTake(path)` = member of the running island; keep `GetActiveTakePath` = the requested take (10 external callers, doc 76 section 6.1) |
| 30 | Baker:4450-4498 `Finish`; BakerH:89-95 `OnBakeFinished(TakePath, ...)` | one take path in END line and delegate | one END line naming every member; delegate keeps the requested path (GenAnim UI only binds it today) |
| 31 | Baker:720 `GetActiveSimSeconds` reads `Tracks[0]` | member 0 | fine (shared clock) |
| 32 | `TheatreRouteTake.cpp:492-568` projection | reads take summaries only; `IslandSize` (`:252-254`) read, coherence never read | read `islands[].coherence` so PARTIAL can be shown |
| 33 | `TheatreRouteSolvePreview.cpp:39-45` | "Per-character: a moment chip does not synchronise participants here." | unchanged for F1 (section 7) |
| 34 | `TheatreRouteTiming.h:46` | "moment: not timed ... (a multi-character sim, later)" | unchanged for F1; becomes the moment timing in the F2a simulation slice |

Cancel (Baker:2379-2417) and the bake lock (`TheatreGenAnimEdit.cpp:541-545`, `TheatreTimeline.cpp:1028-1034`) are run-level, not
character-level: they work for an island unchanged. The undo barrier and clock are session-level (Session.cpp:166-209).

---

## 2. Co-simulation

**One clock: already.** The session owns one `FFixedStepClock` per run (Session.cpp:73, 166) and FApp's fixed step is process-
global, so one island = one session run = one clock is the only shape that works (66 section 6.2: "One `UTheatreShotSimSession` per
island, sequential"). Members share the step counter; per-member `FShotSimTrack` keeps its own off-dt counter and arrays.

**Pre-roll per member.** The range is shot-relative (`TheatreShotSimCommon.h:117-170`, `Extended(LastSeconds)`), so every member
gets the same 5.5 s hold (0.5 s ABP warm-up + 5 s stored, Baker:2207, 2218-2219). All members spawn on the same core tick, so
their stored 5 s line up frame for frame. No per-member pre-roll length exists or is needed.

**Settle / end / hard cap.** Each member resolves its own end step exactly as today (`ResolveEndStep`,
`TheatreShotSimCommon.h:184-195`, member's own settle). The island ends when **every** member's end is decided and the step has
reached the **largest** of them. A member that finished earlier keeps being recorded, standing (its GOAL beat, or the implicit
hold). This is not a choice: the record format stores ONE frame range for the island (`_route_bake_records.py:518-519`) and writes
the same `startFrame`/`endFrame` onto every member (`:565-566`), so every member's artifact must span the same frames. The hard cap
is the same step for every member (shot-relative). At the cap, each member still short of its GOAL is cut off individually
(`outcome = cutOff`, per member - `_MEMBER_KEYS` already carries `outcome` / `cut_off_seconds`, `_route_bake_records.py:135`,
`:481-483`); members that finished are `complete`.

**Beat queues and the arrival rule** are per character already (`FSimRun::MarkArriveStep`, Baker:327-335; `MarkQueues` on the run,
Baker:435). They move into the per-member struct unchanged. No cross-member beat exists in F1 (moments are refused until F2a sim).

**Order within a step.** The engine broadcasts `OnWorldPostActorTick` after every tick group has run
(`Engine/Source/Runtime/Engine/Private/LevelTick.cpp:1886-1906`). So the session post-tick sees every member after its tick.
Design rule for F1 and later: **every cross-member decision (moment eligibility, conflict check) is made in the session post-tick,
in member order, never inside an actor tick or an `OnRequestFinished` callback**, so it never depends on the order the engine
ticks two proxies in (that order is not something Theatre controls - `TickTaskManager.cpp`; stability UNVERIFIED).

---

## 3. Determinism with N proxies

| Factor | Evidence | Assessment |
|---|---|---|
| Root comes from the driver, not animation | driver moves with `AddWorldOffset(..., bSweep=false)` (`TheatreNavDriverComponent.cpp:622`); D14 accepted chooser randomness and moved the gate to the root (`51-brief-gen-anim-take.md:68`) | worker-thread animation (`a.ParallelAnimUpdate` default 1, `Engine/Source/Runtime/Engine/Private/Components/SkeletalMeshComponent.cpp:77`) does not feed the root while no root-motion montage plays (lookAround clips have no root motion, route-bakes checkpoint). E4 sit/stand montages WILL feed the root: re-check then |
| Proxies do not collide | `bSweep=false` above; collider is a `UBoxComponent` (`TheatreCharacterProxy.cpp:58`) whose engine default profile is `OverlapAllDynamic` (`Engine/.../Components/ShapeComponent.cpp:48-49`) | no physical coupling |
| Ground probe ignores other proxies | object-type multi-trace filtered by `IsStageGround`, which rejects `ATheatreCharacterProxy` and any `APawn` (`TheatreGround.h:19-35`, used at `TheatreNavDriverComponent.cpp:688-693`) | the group drive had to add a sibling-ignore list (`TheatreNavGroup.cpp:2154-2241`, "let one agent climb another"); the baker does not need it because the predicate already excludes proxies. Keep it that way |
| Navmesh ignores characters | characters excluded from the gather (`TheatreNavGeometry.cpp:961-966`); builds happen before any proxy spawns (Baker:2085-2088; re-run in `PrepareSimRun` before spawn) | no coupling through paths |
| RNG | seeded `0x7EA7` immediately before each spawn (Session.cpp:562-566) | re-seed per member spawn (row 4) |
| Shared mutable state | `Theatre.Nav.*` CVars read at bake start; `R.Warnings` shared; `LastProgressFraction` | island-level only; no per-step shared state between members found |

**Consequence (the F1 transparency test).** With no moment between them, a member's root trajectory in an island bake should equal
its solo bake's root within the 0.001 cm gate (`TheatreShotSimCommon.h:40`). UNVERIFIED until run; it is the cheapest proof that
co-simulation adds nothing by accident.

**Root-determinism re-run** generalises as "re-run the whole island": rebuild every member's navmesh, re-solve every member, spawn
all, compare every member (doc 66 section 6.2). Wall time doubles as today. A failure in the re-run stays a warning
(`AbandonRerun`, Session.cpp:650-668).

**Risks.** (a) More proxies = more worker-thread animation contention; if a later feature reads anim state into the root (E4
montages, F2b MMI), member order and thread scheduling could leak into the root - not an F1 risk, flagged for CR4. (b) Wall time
scales ~N (x2 with the re-run): 3 characters ~ 3x today's Route bake.

---

## 4. Character-vs-character interaction

**Today:** none. No collision (section 3), no runtime avoidance in the baker, characters not in the navmesh. The live group drive
(`TheatreNavGroup.cpp`) also has **no runtime avoidance**: its separation is path-level (formation offsets + inter-agent
separation at planning stations, `:2337-2361`, `:3442-3462`), plus "arrive together" pacing that **rescales each character's
speed** by path length (`:1766-1805`, `:1964-1979`) on a wall-clock ticker, not the fixed step (`:2261-2266`). None of it should be
lifted into the baker: pacing silently overrides the solver's per-leg speeds, which breaks the preview = bake timing contract.

**Two paths crossing with no moment:** the characters walk through each other, no error. Lead ruling in force:
`64-brief-shot-simulation.md:68-70` - "R4 - Event-driven hero interactions; reactive avoidance only for background, later. RULED:
"agree" to the recommendation that the sim detects space-time conflicts and proposes events, and the director accepts or moves
them."

| Need | F1 | F2a |
|---|---|---|
| Co-simulate members, no interaction | required | - |
| Conflict DETECTION: after the sim, pairwise closest approach of member roots; below a threshold = a bake warning on both takes naming the other character and the time | required (two-way default: 2 x `Theatre.Nav.AgentRadiusCm` = 68 cm; a warning only, never changes motion) | - |
| Proposing events from a conflict (64-R4 second half) | no | no (later) |
| Moment gate: eligible when every participant is in slot (D13 5 cm), early arriver waits ("waiting" idle), timing-only hold for `durationSeconds` (66 section 6.4) | no (moments refused) | required |
| Drag-to-meet / "Moment here" / Scene tab / partner ribbon | no | required (UI) |

---

## 5. Islands: derivation, order, which island a bake runs

- **Derivation.** `derive_islands` = union-find over moment participants and group members (`_route_islands.py:107-128`);
  `islandId = sha256(sorted takeIds)` (`:10`). Look-at / turn targets, socket anchors and camera aims never join - they create
  dependency edges (`:6-17`).
- **Order.** `topo_order` (Kahn, sorted ties) gives targets before dependents; `None` on a cycle (`:228-248`); exposed as
  `get_shot_direction()["bake_order"]`. Cycles and moment deadlocks are reported per island and make it non-bakeable
  (`_route_shot.py:519-538`; `get_shot_direction.py:13-15`).
- **Which island a bake runs.** The bake record requires EVERY member of the island and checks the island id against them
  (`_route_bake_records.py:426-428`, `:495-498`). So "bake character A alone while it is in an island" cannot produce a valid record
  without a format change. Recommendation (decision D1): `Theatre.Route.Bake <any member's take>` bakes A's whole island; the BEGIN
  line lists every member. 66 proposed exactly this ("Bake / Sim island always bakes the whole island", `66:516-517`); it is still a
  proposal, not ruled (`66:802`).
- **Sequential islands.** A separate small slice: a queue that bakes every non-FRESH, bakeable island in `bake_order`, one session
  run each, cancel stops the queue. A dependent turns STALE after its target re-bakes because the target's active artifact identity
  is in the dependent's hash (`_route_shot.py:330-348`, doc 84:245), so the queue naturally picks it up.
- **A solo actor stays byte-identical.** The solo island hash contains only its own inputs plus dependency tokens
  (`_route_shot.py:506-516`); an island bake writes only its members' artifacts, its own `ib_` record and its members' route files.
  The shared bakes file is re-saved (one file per layout version, `_direction_bakes.py:5-15`), but the solo's `ib_` record content
  is untouched. Test = md5 of the solo's artifact and route file, and its `ib_` record attributes, before and after the island bake.

---

## 6. Record and activation as a unit

**Record - mostly done.** `record_island_bake` (`_route_bake_records.py:419-548`) already writes: island record first (saved), then
each member's take record in takeId order (each saved), one fresh `islandBakeId` on all, per-member outcome / timings / warnings,
moment rows for later. An interrupted write raises "PARTIAL -- island record ... written but the take record of ... failed"
(`:539-544`) and reads RECORD_MISMATCH / STALE (`_route_shot.py:591-602`). Missing: a dispatchable, agent-refused island wrapper
(the solo `record_route_bake.py` refuses non-solo islands at `:70-72`) carrying the Route range check (`:84-93`) once for the island.

**Snapshot consistency (risk, two-way, must be done right).** Doc 81 F8: the bake must record the `input_hash` and `island_hash` of
the SAME model build (`81:180-183`). One `get_route_take` per member = N builds (`get_route_take.py:50`); an edit between them would
record a member hash from one moment and an island hash from another, and the bake would read FRESH over a stale input or the
reverse. F1 needs one query (proposal: `querylib.get_route_island`) that builds the model once and returns the island view plus every
member's take view (marks, input hash, bake record, shot end frame).

**Out-of-date inside an island - done in Python.** The island hash includes every member's input hash (`_route_shot.py:506-516`), so
editing one member flips every member to STALE (ISLAND_CHANGED, `:598-599`). C++ adds only SOLVER_DRIFT per take
(`TheatreRouteTake.cpp:547-559`), which is the same value for every member. Nothing to build.

**PARTIAL - computed in Python, invisible in C++.** Coherence (`_route_shot.py:619-632`): COHERENT iff every member's active artifact
is the one this record lists under the same bake id; else PARTIAL (or INACTIVE if none active). The C++ projection never reads
`islands[]` (`TheatreRouteTake.cpp:492-568`), so no badge exists. F1 needs the projection to read the island coherence and show it.
F1's acceptance ("activating an older take for one member reads PARTIAL", 75 F1 row) also needs a way to activate an older bake -
today `ActivateTake` only activates the record's current artifact (`TheatreRouteTake.cpp:751`). Minimal: a console
`Theatre.Route.Take.ActivateArtifact <take> <artifact from authoredArtifacts>`.

**Activation as a unit, and the rollback gap.** The activation core rolls back only an ActorTakes take; it "cannot restore a
previously active GenAnim/Route payload -- the swap already removed it" (`TheatreCharacterActivation.cpp:71-74`), because
`load_skel_anim_to_layer` removes the old payload before adding the new one (`load_skel_anim_to_layer.py:124-129`). For an island,
member 2 failing after member 1 switched would leave a mixed island. What F1 needs from the backlog fix: the caller passes each
member's **previous active artifact** (the projection already has it: `active_artifact` in the take summary, `_route_shot.py:660`);
on failure the island activation re-activates those (same `AddAnimationToLayer` path) and reports any it could not restore. Note: the
lay layer is saved on every activation (`load_skel_anim_to_layer` calls `build_prim_hierarchy_over`, which saves - CLAUDE.md), so the
unit is not atomic on disk; a crash mid-activation leaves a PARTIAL state that the badge shows. Also: each `ActivateTake` runs a full
`RefreshProjection` before and after (`TheatreRouteTake.cpp:728`, `:774`), each of which calls Python once per baked take
(`:531-546`) - N members cost O(N x takes) Python builds. An island activation should refresh once before and once after.

After a rollback the island reads PARTIAL (new record, old artifacts active) - honest, but the label should say "baked, not
switched on" in the tray (two-way wording).

---

## 7. Preview

Today's preview is per character and says so (`TheatreRouteSolvePreview.cpp:39-45`); moments are "not timed"
(`TheatreRouteTiming.h:46`). For a **group-only island** (F1's test vehicle) nothing couples the members, so each member's existing
preview is already its island prediction - F1 can check that directly (member arrivals in the island bake vs its preview). An
island-level preview (BA1b) only adds value once a moment makes someone wait. So BA1b **follows** F1 and should be built **with** the
F2a simulation slice, sharing one moment-timing function in `TheatreRouteTiming` (the same "one timing semantic for preview and
bake" rule the Route timing already follows, Baker:2049-2050). Building BA1b first would time waits the bake cannot yet perform.

---

## 8. GenAnim stays byte-identical (gate md5 a0384c7a, sc_02 sh001)

The GenAnim path (`StartBake`) and the solo Route path are N = 1 islands of the new code. To keep the gate CSV identical:
1. Member count 1 is passed by both adapters; with one member the session executes the same statements in the same order (gate,
   off-dt, counter, pre-roll, sample, arrays, alignment, capture, step - Session.cpp:331-437), the same seed position
   (Session.cpp:565-566), the same LiveProxies count and text, the same CSV writer for member 0 (Session.cpp:684-703).
2. The new code paths (per-member loops, island end rule, conflict check, island record) branch on `NumMembers > 1` or are
   Route-only; the GenAnim adapter never sees them (as the Route-only pre-roll hook does today, Baker:3079-3085).
3. No fingerprint bump: `ComputeRouteSolverFingerprint` / the GenAnim fingerprint stay unchanged if the solo CSVs are identical
   (bumping the Route code version would mark every Route take BAKE CODE CHANGED for no behaviour change).
4. Proof the lead runs after every C++ slice: the gate bake on sh001 -> md5 a0384c7a (`rb_csv_md5.py`); plus a solo Route
   reference CSV captured on sc_02 sh002 BEFORE slice F1-1 and diffed after each slice (pattern of `ru_gate_diff.py` /
   `creep_gate_diff.py`).

---

## 9. Proposed slices (one agent each, in order)

Test shot for all: cor **sc_02 sh002** (`.crew/scripts/test_target.py`), characters scaler_1, paler_1, Bro_1. Each slice's handback
must end with a complete pasteable command block (house rule); the blocks below say what the lead runs, not the final text.

| # | Slice | Who / model | Acceptance (sc_02 sh002 unless noted) | Lead runs |
|---|---|---|---|---|
| F1-0 | **Python island I/O.** `querylib.get_route_island` (one model build: island view + every member's take view incl. marks, input hash, bake, shot end); `animlib.record_route_island_bake` (agent-refused; Route range check once; members list -> `record_island_bake`); take summaries gain `island_coherence` / `island_freshness`. `record_route_bake` untouched | python-engineer, sonnet | pytest: one build per call (mock counts builds); 2-member group island round trip; solo island through the new wrapper == old wrapper's record; refuses wrong members / wrong range; agent dispatch refuses | nothing (pytest) |
| F1-1 | **Session holds several characters, no behaviour change.** `Tracks[run][member]`, `NumMembers` in config, per-member hooks, spawn all members on one core tick with a re-seed per member, LiveProxies == spawned, run done when all members done, CSV for member 0 unchanged + extra files for N > 1 | unreal-engineer, **opus** (hot path of the md5 gate) | gate md5 a0384c7a; solo Route bake CSV identical to the pre-slice reference; cancel still clean | before the slice: capture the solo Route reference CSV (scaler_1 solo take). After: gate bake + solo Route bake + diff script + cancel |
| F1-2 | **Route baker simulates an island (no writing).** StartRouteBake resolves the take's island via F1-0's query; allows group islands, still refuses moments; per-member prep (binding, calibration, timing plan, navmesh, queues, overlays); per-member settle / cut-off; island end rule; per-member `OnPathFinished`; whole-island determinism re-run; conflict warning; `Theatre.Route.Bake <take> dryrun` stops after the measure step | unreal-engineer, **opus** | group {scaler_1, paler_1}: both measured, per-member arrive lines; determinism 0.0000 for both; **transparency: each member's root CSV == its solo bake CSV within 0.001 cm**; crossing paths -> conflict warning naming both | create the two takes + group (script), bake each solo first (reference), then the island dry run + compare script |
| F1-3 | **Write, record, switch on as a unit.** Per-member artifacts (takeId order), one island record, island activation with restore of previous artifacts (generalised `TheatreCharacterActivation`), one refresh before/after, `IsBakingTake` for the carve-out, per-member verify, END line naming members; projection reads island coherence -> PARTIAL badge; console `Theatre.Route.Take.ActivateArtifact` | unreal-engineer, **opus** (activation coherence) | island bake: 2 artifacts, 1 `ib_` record with 2 members, both FRESH, COHERENT, READBACK PASS each; activate an older artifact for paler_1 -> PARTIAL; forced failure on member 2 (test CVar) -> member 1 back on its previous artifact, message lists what was / was not restored; Bro_1 solo bake md5 + record unchanged across the island bake; editing paler_1 -> both STALE, Bro_1 FRESH; gate md5 | island bake + verify; activation-failure CVar run; older-artifact command; edit + refresh check; gate bake |
| F1-4 | **Bake every out-of-date island in order.** `Theatre.Route.Bake.Shot`: non-FRESH bakeable islands in `bake_order`, one session run each, cancel stops the queue, a refused island is reported and skipped | unreal-engineer, sonnet | island + solo both STALE -> both baked, FRESH ones skipped; cancel mid-queue leaves the finished island FRESH and the rest untouched | one queue run + one cancelled run |
| then | F2a-sim: moment gate in the session (eligibility, waiting idle, timing-only hold), moment timing in `TheatreRouteTiming`, moment rows in the record; BA1b island preview on the same timing function; F2a-UI (drag-to-meet, Scene tab, ribbon); H2 groups as groupMark places | sonnet / opus per 75 | 75 F2a row; F gate | - |

F1-2 is the largest; if the agent's research pass finds it does not fit, split it at "prep" / "sim".

---

## 10. Decisions for the lead

### One-way doors

**D1 - What "bake one character of an island" means.**
- (a) It bakes that character's whole island; the bake says which characters it included. **Recommended.**
- (b) It refuses and points at a "bake island" command.
- (c) It bakes that character alone, replaying the others from their existing bakes.
Why (a): the record format requires every member and checks the island id (`_route_bake_records.py:426-428, 495-498`), so (c) needs
a format change and would record a performance nobody co-simulated; (b) is (a) with an extra click. Architect proposal 66:516-517
already assumed (a).

**D2 - Switching an island on.**
- (a) All-or-nothing: if any member fails, the members already switched go back to their previous bakes; the tray says what could
  not be restored. **Recommended.** This is 66 section 6.5's design.
- (b) Best effort per member; failures leave a PARTIAL island (today's per-take policy: "Never rolled back", Baker:4590).
Why (a): a scrubbed shot should never show half of one performance against half of another without the director choosing it.
Cost: the rollback ticket (`TheatreCharacterActivation.cpp:73-74`) must be fixed as part of F1-3.

**D3 - Record format: one time range for the island.**
- (a) Keep: every member's file spans the island's range; a member that finishes early stands until the island ends. **Recommended,
  no format change** (`_route_bake_records.py:518-519, 565-566`).
- (b) Per-member ranges: change the island record and every reader.
Why (a): it is what is on disk and in every reader; the extra standing frames are the post-roll the lead already wanted
("reach the stop point at least 5 seconds post the last frame", `64-brief-shot-simulation.md:72-75`).

**D4 - Avoidance.** Already ruled (64 R4, quoted in section 4): detect, don't steer. Only confirm: in F1, "detect" = a bake warning
on both takes; no proposed events yet.

### Two-way defaults (taken unless you say otherwise)
- F1 is tested with a **group** island (no moment); moments stay refused until the F2a simulation slice; F2a is split into
  simulation and UI halves (answers OQ7: F1 then F2a-sim then F2a-UI).
- Conflict warning threshold 2 x agent radius (68 cm), warning only.
- Re-seed the RNG before each member's spawn; one navmesh build per member.
- Member 0's CSV unchanged; extra CSV files per member only when N > 1.
- No solver/Route fingerprint bump while the solo CSV stays identical.
- Activation order = takeId order (the record writer's order); readback verify per member, one after another.
- Rolled-back island label: "baked, not switched on" (it computes as PARTIAL).
- `GetActiveTakePath()` keeps returning the take that was asked for; a new `IsBakingTake(path)` covers members.
- BA1b island preview comes after F1, with F2a-sim.

### Not lead rulings (stated so nobody mistakes them)
The F gate wording ("two Mannys drag-to-meet ... a third solo actor's bake is byte-unchanged") is "Acceptance criteria (Claude's
proposal)" in `65-brief-directed-blocking-and-route-take.md:140-148`. "Bake always bakes the whole island" is an architect proposal
(`66:516-517`, `66:802`).
