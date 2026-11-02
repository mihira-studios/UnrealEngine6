# 81 - C2 design: the Route take's CHARACTER body

> **LEAD RULINGS 2026-10-12 (supersede the recommendations below where they differ):**
> - LD-1 AMENDED by the lead: "let's store keys pre 1001 (start frame of a shot) as well. that way it's symmetric at least."
>   The cache stores the 5 s pre-roll too: cache = sim range = [shot start - 5 s, max(shot end + 5 s, settle), capped at
>   shot end + 15 s]. startFrame/endFrame = the cache's first/last stored frame. Mark/beat times stay measured from the
>   SHOT's first frame (BA1's base), so they do not move. Main-agent default (two-way): only extended-range bakes store
>   pre-shot frames (all Route bakes; GenAnim only with LegacyRange 0) - the legacy GenAnim cache and its md5 5ec6733d
>   gate are untouched.
> - LD-2 ok. LD-3 yes. LD-4 yes. LD-6 accepted.
> - LD-5 REJECTED by the lead: "no stopgaps". The D1 beat schedule (stacked beats played in order) moves INTO C2; there is
>   no bake-time refusal of beat orders the one-action driver cannot play.


Status: **DESIGN ONLY** (unreal-engineer, opus, 2026-10-12). No production code written, nothing built. Read before
writing: doc 75 (C2 row, C gate, section 5, section 7a), 64 (R5/R6), 66 (sections 4, 5, 6.2, 6.5, 7.1, 10.2c, 11, 13), 69, 70 (+C70-1),
73-A1, 76 (sections 6.1-6.3 + addenda), 76b, 80 (R3), 80a, RUN-STATE tail (to the B3 entries). Source read on 2026-10-12;
every cite is file:line in the current working tree. **UNVERIFIED** marks a claim read from source but not observed running.

Scope (task brief): Character Route takes, N = 1. Islands / moments / multi-proxy (F1) are later and must not be blocked.
Route props (+Y facing, RULED 2026-10-12) are C3's; C2 touches no prop path.

---

## 0. Decisions at the top

### 0.1 One-way doors

| # | Door | Why one-way | Recommendation |
|---|---|---|---|
| OW-81-1 | **Route bake record: what `bake:startFrame`/`endFrame` mean and what time base `arriveSeconds`/`leaveSeconds` use** (`_route_bake_records.py:7-10` says "startFrame / endFrame = the sim range", timings "seconds from startFrame") | Every Route bake record, the C1 timeline section (`TheatreRouteTake.cpp:279`), the readback frame mapping and every future reader depend on it. No Route record exists on disk yet, so it is cheap NOW and expensive after the first C2 bake. | LD-1 (lead) |
| OW-81-2 | **"Not reached" representation** in the same record (needed by B3b; must exist in C2's format so B3b is not a second format change) | Same records; readers must be written to tolerate it from day one | LD-2 (lead) |
| OW-81-3 | **Route character artifact path layout**: `{shot}/takes/{slotKey}/route_<8hex>/route_<8hex>_vNNN/{seq}_{shot}_{slotKey}_route_<8hex>_vNNN.usdc` (doc 66 section 4, `66:171`, Architect proposal) | Lay payloads (absolute) and bake records (relative) point at it; versions are immutable (D16(8)) | Adopt as proposed (slotKey per R70-1). Mirrors `new_gen_anim_cache_path.py:14`. Two-way until the first bake. |
| OW-81-4 | **OW4 itself (root motion in the `root` joint, relative to the slot's static placement)** - NOT changed by C2 | Ruled PROVISIONAL (51 D16(1), `53:779`). C2 does not alter it; it multiplies the caches that depend on it. | No action. State it so nobody mistakes the re-home for a format change (section 1). The readback gate keeps gating it (section 2.2). |
| (soft) OW-81-5 | Route `solverFingerprint` composition | Only a soft SOLVER_DRIFT badge (D16(6)) | GenAnim's fingerprint string + `;range=ext/5/5/15` (always) + `;route=<RouteCodeVersion>` + C2e's run-up token. Never added to the GenAnim part (that would flip every GenAnim take to SOLVER_DRIFT, `TheatreShotSimCommon.h:8-11`). |

Not one-way (stated so they are not over-scrutinised): the code re-home (a move, section 1), where the shared timing
function lives (section 3), console command names, the slice split.

### 0.2 Lead decisions (each with my recommendation)

| # | Decision | Recommendation | Why |
|---|---|---|---|
| **LD-1** | Record frame range + time base (OW-81-1) | **`bake:startFrame`/`endFrame` = the frame range the ARTIFACT stores** (today `[shot start, shot start + frames - 1]`; the 5 s pre-roll is unrecorded per the B3 ruling). **`arriveSeconds`/`leaveSeconds` = seconds after the SHOT's first frame** (record step 0), never "after startFrame". Island record `simStart`/`simEnd` = the same artifact range for now; the unrecorded pre-roll is already pinned by `SIM_RULES` in every islandHash (`_route_shot.py:52`, `:501`). Fix the docstring at `_route_bake_records.py:7-10`. | The cache writer authors sample n at `StartTimeCode + n` with `StartTimeCode = ShotStartFrame` (`TheatreGenAnimBaker.cpp:2330`). If C2 passed the literal sim start (first - 5 s = 881 at 24 fps) as the docstring says, the C1 section would start 120 frames before the first sample and every reader doing `startFrame + s * fps` would be 5 s off - **with no error anywhere** (over-engineering-guard trigger: ambiguous spec + silently wrong output). Shot-relative timings are also BA1's time base (`80a:48`, `_route_solve_preview.py` `predicted_*_frame = shot_start_frame + s * fps`), so preview and bake share one clock (requirement 1). Alternative if the lead wants the literal sim range on record: add a separate `bake:simStartFrame` (additive). |
| **LD-2** | "Not reached" (B3b) representation | **Take-level `theatre:route:bake:outcome` token `complete` \| `cutOff`, always authored (C2 writes `complete`), plus `theatre:route:bake:cutOffSeconds` (shot-relative) only when `cutOff`. Per mark and per beat, `arriveSeconds` is authored iff reached and `leaveSeconds` iff left; the reached set is a prefix in `markOrder`/`beatOrder` (validated).** B3b relaxes `_check_timings` (`_route_bake_records.py:233-262`, today "every mark and beat exactly once, 0 <= arrive <= leave") only when `outcome == cutOff`. | Explicit token + absence. A sentinel (-1 / NaN) is exactly the silent-wrong shape: one reader doing arithmetic on it is wrong with no error. Absence alone is ambiguous with "malformed". `timing_rows` (`:157-169`) already lists only present rows, so the existing Python reader tolerates absence; the C++ projection reads only start/end frame (`TheatreRouteTake.cpp:279`). Rejected: a per-mark `reached` bool (two sources of truth with the timing attrs). |
| **LD-3** | Run-up start facing: **D16(3)** "START facing = slot's placed yaw" (`51:70`) and **D16(10)** "flying start: later" vs **64-R6** (run-up, RULED later, re-confirmed 73-A1) | **With a run-up the character faces the run-up heading (= travel); the placed yaw is ignored. D16(3) still governs a standing START (START has >= 1 beat, ADR 69: "the run-up is empty"). D16(10) is superseded by 64-R6 for Route.** | A character arriving at START at cruise cannot also be at an arbitrary placed yaw. Without a ruling the implementer picks one silently. |
| **LD-4** | Run-up length rule (a magic number) | `d = v^2 / (2 * StartAccel(gait))` (the measured profile, same numbers the solver ramps on) **+ a cruise lead-in of `GRunUpLeadSeconds = 1.0 s`**, capped so the run-up fits the pre-roll minus a 0.5 s ABP settle (`GPreRollSeconds`, `TheatreShotSimCommon.h:32`). Named constants, printed into the Route fingerprint. C2e measures whether 1.0 s gives a steady stride at frame 1001 (section 7, C2e test 2) and the lead re-rules if not. | The lead-in is not derivable from the spec. It is two-way only because it lives in the fingerprint (a change = SOLVER_DRIFT badge, re-bake fixes it). |
| **LD-5** | **Bake = strict preview.** Anything the shared timing function cannot model exactly is a bake REFUSAL in C2 v1, with the reason (list in section 4) | Yes. D1 / E / F / H lift the refusals. | Without it C2 bakes silently wrong performances. Hard example: the preview SUMS turn beats into one solver turn and one hold (`TheatreRouteSolvePreview.cpp:189-194, 410-411`) and the driver runs hold THEN turn (`TheatreGenAnimBaker.cpp:33-36, 1481`). Timing stays right, the pose does not: `[turn, idle]` plays idle-then-turn; `[turn +90, idle, turn -90]` nets 0 deg and the character never turns. The preview is entitled to that (it reports timing); a bake is not. |
| **LD-6** | **Structure: ONE character baker with two take adapters**, not a second baker subsystem | Yes. `UTheatreGenAnimBaker` (renamed at X3) keeps its sim code where it is; GenAnim and Route differ only in snapshot / reserve / record / activate (section 5). The single IShotSimClient (`FGenAnimBakeSimClient`, `TheatreGenAnimBaker.cpp:731-869`) IS the character body that doc 75 calls `FRouteCharacterSim`. | (a) GenAnim stays byte-identical **by construction**: no line of its per-step code moves (requirement 3). (b) The bake locks are keyed on this one baker: `TheatreGenAnim::Edit::IsLocked` (`TheatreGenAnimEdit.cpp:534-552`), `TheatreAgentActivity::IsGenAnimBakeRunning` (`TheatreAgentActivity.cpp:102-125`, read by the /exec bridge `TheatreAgentBridge.cpp:120`) and the ActivateTake mid-bake carve-out (`TheatreGenAnimTake.cpp:993-1004`). A second owner would bypass all three: agent writes and card edits during a Route bake, **silently**. (c) Mutual exclusion comes free (one `Run`). Deviation from doc 75's literal wording "`FRouteCharacterSim` on the session"; the lead should accept it knowingly. |

Two-way defaults I take without a ruling (recorded so they can be reversed): section 9.

---

## 1. What "C70-1 re-home of the cache writer (root motion in the root joint)" changes in the written cache

**Nothing.** The cache format is OW4 as built, and C2 writes Route caches with the same function:

- Root joint per frame = `T^-1 * B_p,root(t) * W_p(t) * W_c^-1` (`TheatreGenAnimCacheWriter.cpp:657-687`): proxy root in proxy
  component space -> world -> target (slot) component space; children are component-space-relative locals mapped through the measured
  basis `Phi` (`:689-693`); unmapped bones = USD rest locals (`:706`). `W_c` = the slot's static placement measured by Calibrate
  (`.cpp:592`). SkelAnimation leaf `/Animation`, joints asserted identical and in order to the bound Skeleton after the write
  (`TheatreGenAnimBaker.cpp:2117-2157`).
- C2 calls `TheatreGenAnim::ValidateBinding` / `Calibrate` / `WriteCache` / `ExpectedTargetWorld` unchanged
  (`TheatreGenAnimCacheWriter.h:121-146`). They take a slot path, a stage and frames; nothing in them knows the take type.

What DOES differ for a Route artifact: its path (OW-81-3); its length (Route bakes always run the extended range, section 5.4, so a
cache ends at `max(settle, last + 5 s)`, as B3's extended Cal_1 bake already did: 361 frames, READBACK 0.0272 cm, RUN-STATE B3); and,
after C2e, the content of frame 1001 (the character already moving).

**Is it one-way (old caches vs new readers)?** No data changes, so no reader/format mismatch exists: a GenAnim cache and a Route cache
are the same format, read by the same D8 payload (`load_skel_anim_to_layer.py:126-129`) and the same readback. Old GenAnim caches stay
inert files after X2 (`66:661-662`). The only one-way property involved is OW4 itself, decided provisionally at D16(1) and unchanged here.

**What the re-home actually is (C70-1 says "by MOVING the code").** Everything in `66:675-680` is already take-agnostic EXCEPT one
thing: the D8 activation lives in `TheatreGenAnimTake.cpp:974-1120`, a file X2 deletes, and is welded to the GenAnim projection
(`FindGenAnimTakeByPath`, `GetGenAnimState`, `RefreshProjectionInternal`). C2a extracts its take-agnostic core (section 2.1). The cache
writer, BakeCommon (readback), solver and session need no move for C2; their **renames** (`TheatreGenAnim*` -> character/route names)
are mechanical and belong to X3 (doc 75), where they cannot collide with the GenAnim-based spike harnesses SP1-SP4 that include
those headers today (`TheatreGenAnimBakeCommon.h:7-9`; doc 75 OQ2 RULED: deprecate, never delete).

---

## 2. D8 activation and the readback gate (OW4) for Route takes

### 2.1 D8: one core, two gates

Today `TheatreGenAnim::ActivateTake` = GenAnim gates (`TheatreGenAnimTake.cpp:993-1044`: bake-lock carve-out, refresh, projected
take, state FRESH/SOLVER_DRIFT, cache path, shot start frame) + a body-level core (`:1046-1118`: absolute + existing path, lay layer,
OD8 deactivate a prior ActorTakes take, `UTheatreStatics::AddAnimationToLayer(lay, prim, cache, ShotStartFrame)`, confirm "now
active" via refresh, rollback = `UnloadAnimationFromLayer` + re-activate the prior take).

C2a moves the core to a neutral home, `Source/Theatre/Private/Blocking/TheatreCharacterActivation.{h,cpp}`:

```
namespace TheatreCharacterActivation
{
    // Absolute+existing artifact, lay path, OD8, AddAnimationToLayer, Confirm(), rollback. Game thread.
    bool ActivateArtifact(UTheatreShots* Shot, const FString& CharacterPrimPath, const FString& ArtifactPath,
                          TFunctionRef<bool(FString& OutWhyNot)> ConfirmActive, FString& OutError);
}
```

- **GenAnim** `ActivateTake` = its existing gates, then `ActivateArtifact(..., Confirm = RefreshProjectionInternal +
  FindGenAnimTakeByPath->IsTakeActive)`. Error strings unchanged.
- **Route** `TheatreRoute::ActivateTake(Shot, TakePath, OutError)` (new, `TheatreRouteTake.cpp`) = Route gates, then the same core:
  1. bake-lock carve-out: refused while the baker runs unless `GetActiveTakePath() == TakePath` (same rule as `:993-1004`; works for
     Route because of LD-6);
  2. `TheatreRoute::RefreshProjection` BEFORE gating (the record just changed USD in this tick; the GenAnim lesson at `:983-990`);
  3. `FindTakeByPath`; body == Character (prop / camera = C3 / G); state FRESH (Python-derived; the Route projection has no
     SOLVER_DRIFT derivation yet - finding F10);
  4. artifact = `get_route_take.bake.artifact` (anchored absolute by `_route_bake_records.py:anchored`), must exist;
  5. the take's `shot_start_frame` == `Shot->ShotStartFrame` (doc 53 section 11.4);
  6. `ActivateArtifact(..., prim = GetRoutePrimPath(), Confirm = RefreshProjection + IsActiveDerived())`.
- `UTheatreRouteTake::SetTakeActiveState(true)` keeps refusing (`TheatreRouteTake.cpp:132-141`): generic shot code never reaches a
  Route take (not in ActorTakes, C1), and the explicit function is the only door. Console: `Theatre.Route.Take.Activate <take_path>`.

**Required Python fix before Route activation can confirm (finding F4, C2b).** Route derives `is_active` from
`stage.GetUsedLayers()` (`_route_shot.py:307-308, 396-405`); GenAnim from a payload composition query on the Animation leaf
(`_gen_anim.py:791-808`), which works whether or not the payload is loaded and only for THIS character. A false negative makes the
core's Confirm fail and roll the activation back. For `body == character`, Route must use the leaf composition query (moved into a
shared helper). **UNVERIFIED** whether GetUsedLayers would have worked in-editor; the fix removes the question.

One active take per character is enforced by USD, not by C++: `load_skel_anim_to_layer` removes the leaf's payload before adding
(`load_skel_anim_to_layer.py:126-129`), so activating a Route take deactivates a GenAnim take on the same prim and vice versa; both
projections re-derive `is_active` from USD.

### 2.2 The readback gate (OW4)

`StartReadbackVerify` / `CheckReadbackPreconditions` (`TheatreGenAnimBakeCommon.h:152-211`) take a stage actor, the generated
target component, the Animation path, the cache, start time code, fps, frame count, `W_c`, root bone and per-frame expected bone
poses from `Cal` + captured frames (`TheatreGenAnimBaker.cpp:2426-2516`). All character-generic. The Route path reuses the baker's
AwaitResync / Verifying phases verbatim with `Setup.Label = "Route.Bake verify"`; the verdict line is BakeCommon's own
`=== READBACK PASS/FAIL` (the 75 C2 acceptance line). As for GenAnim it runs only with `verify` (two-way; the C gate block always
passes it).

---

## 3. One timing semantic: preview and bake call one function (requirement 1)

**Where the mapping lives today.** Only in C++: `MapBeats` and the per-mark loop in an anonymous namespace of
`TheatreRouteSolvePreview.cpp:131-236` and `:324-421`. Python only validates and reshapes (`_route_solve_preview.py`, header
"the solver mapping lives in C++ because it needs the proxy driver's turn rate").

**C2c lifts it, unchanged, into `Source/Theatre/Private/Blocking/TheatreRouteTiming.{h,cpp}`** (pure: no UObject, no world, no CVar):

```
namespace TheatreRouteTiming
{
    enum class EMode : uint8 { Preview, Bake };
    struct FBeatPlan  { FString Name, Kind, Status /*modeled|partial|ignored|refused*/, Reason; double Seconds = 0, OffsetSeconds = 0; };
    struct FMarkPlan  { FString Name, RouteKind; double Hold = 0, TurnDeg = 0; bool bHoldEpsilon = false, bHeldUntilShotEnd = false,
                        bLosesTime = false, bHasChip = false; TArray<FBeatPlan> Beats; FString Refusal; };
    // JSON = the get_route_take mark view (UE cm); the preview's payload is a subset of it (_route_solve_preview.py _payload_marks).
    bool MapMarks(const TArray<TSharedPtr<FJsonValue>>& Marks, double TurnRateDegS, EMode Mode,
                  TArray<TheatreGenAnimSolver::FMarkInput>& OutSolver, TArray<FMarkPlan>& OutPlans, FString& OutError);
}
```

- **One arithmetic.** `Hold`, `TurnDeg`, mark kind and the 0.001 s STOP epsilon (`TheatreRouteSolvePreview.cpp:37, 403-408`) are
  computed by the same lines for both modes. Mode only decides what a non-`modeled` beat becomes: a caveat (Preview) or a
  `Refusal` naming the beat (Bake, LD-5). `OffsetSeconds` (beat start inside the mark's hold) is new and feeds the per-beat timings
  the record writer demands (`_route_bake_records.py:233-262`).
- **Turn rate**: both read `CdoDriver->StandingTurnRateDegS` of `UTheatreStageSettings::SimulationProxyClass` (baker
  `TheatreGenAnimBaker.cpp:1102-1125`, preview `TheatreRouteSolvePreview.cpp:305-317`): already the same source.
- **Start yaw**: the solver uses it only to fill output facing (`80a:42`, `FSolveParams::StartYawDeg` `TheatreGenAnimSolver.h:196`),
  so the preview's 0 and the bake's measured yaw give identical timing. After C2e the run-up is part of the shared plan (section 6),
  so it cannot split them either.
- **Proof obligation (C2c test):** BA1's live numbers reproduce exactly through the lifted function (m002 arrive 4.048 / leave 6.798 /
  hold 2.75 = idle 2.0 + 90/120; m003 9.799; RUN-STATE "BA1 PASSED"), plus a table test asserting
  `MapMarks(Preview).Hold/TurnDeg == MapMarks(Bake).Hold/TurnDeg` for every input Bake accepts.
- One label change, two-way (section 9 item 3): an elastic idle with no duration in a take with no moment chip is `modeled, 0 s`
  (a solo take has no slack to absorb) in BOTH modes; today the preview calls it `ignored` (`:179-183`). Same arithmetic (0 s).

---

## 4. What C2 v1 simulates, refuses, defers

The snapshot is **`querylib.get_route_take`** (Python), never the C++ projection: the projection holds summaries, not marks
(`TheatreRouteTake.h:119-126`), and the bake must record the `input_hash` and `island.island_hash` of the SAME model build it solved
(TOCTOU, doc 53 section 8.1; `get_route_take.py:40-55` returns both from one `rs.build`). Pass `settings=None`, as the projection
does (`TheatreRouteTake.cpp:357`): `settings` is hashed into every islandHash (`_route_shot.py:169-178`), and a mismatch reads
ISLAND_CHANGED -> STALE on the bake's own take (finding F8).

| Input | C2 v1 | Owner of the lift |
|---|---|---|
| Marks: `location`, `travel_seconds`, `gait` (auto/walk/run/sprint), `height_mode` ground, `leg_path` navmesh | **Simulated** (same solver inputs as GenAnim, `TheatreGenAnimBaker.cpp:1143-1153`) | - |
| `idle` with duration; elastic idle without duration (solo take: 0 s); `idle untilShotEnd` as the GOAL's final beat (stands through the sim range, C69-1) | **Simulated** | - |
| `turn` with `turn_degrees` (time = max(duration, abs(deg)/rate), D16(5)) as the **last timed beat** of its mark, at most one per mark | **Simulated** | - |
| START with beats | **Simulated** as a standing start (no run-up, ADR 69); START turn relative to the placed facing (D16(3)) | - |
| START without beats | Standing start in C2d; **run-up in C2e** (section 6) | C2e |
| `turn` not last, two turns on a mark | **Refused**: "beat order needs the D1 beat schedule" (LD-5) | D1 (per-beat standing-action queue) |
| `turn` by `face_direction` / `target` | **Refused**: angle needs the arrival heading (preview: partial, `:195-203`) | D1 (two-pass: solve, read arrival heading from DrivenPoints, re-solve) |
| `lookAround` | **Refused** (provider length unknown, `:205-218`) | D1 |
| `lookAt` | **Refused** (disabled until spike S4, `_route_take.py:725-726`) | G-S4 |
| `sitOn` / `standUp`, any mark with `place_ref` (location null) | **Refused** | E (places, validator, MONTAGE E4) |
| `moment` chip; island with > 1 member | **Refused** ("needs the island sim") | F1 / F2a |
| Leg events (vault / hurdle / mantle) | **Refused** (a montage replaces part of the leg) | H1 (needs G-S1, E4) |
| `leg_path direct` | **Refused** (the preview refuses it too, `:348-353`: a navmesh-routed polyline would be silently wrong) | later slice |
| Last mark `endBehavior walkOn` | **Refused** (solver's last mark is always a stop; preview solves-as-stop + flags, `:390-396`) | C2f (post C gate) |
| Body prop / camera | **Refused** | C3 / G |
| State not in {NEVER_BAKED, MISSING_ARTIFACT, STALE, FRESH}; hard states raise in `get_route_take` (`:44-45`) | **Refused** | - |
| Route file layer dirty (unsaved in-memory edits) | **Refused** (two-way default, section 9 item 6) | - |

Every refusal happens in StartRouteBake BEFORE the session begins: nothing written, no clock taken.

---

## 5. How the character body implements IShotSimClient

### 5.1 Shape (LD-6)

```
UTheatreGenAnimBaker  (editor subsystem; renamed UTheatreCharacterBaker at X3)
  Run: FTheatreGenAnimBakeRun  + ETakeKind {GenAnim, Route} + Route extras (FMarkPlan[], take/island ids+hashes, run-up plan)
  FGenAnimBakeSimClient : IShotSimClient      <- the character body = doc 75's FRouteCharacterSim (renamed at X3). UNCHANGED.
  StartBake(genAnim path)      -> GenAnim adapter: get_gen_anim_take, ReadMarks (:553-587), kind cross-check (:1172-1181)
  StartRouteBake(route path)   -> Route adapter:   get_route_take, TheatreRouteTiming::MapMarks(Bake), refusals (section 4)
  shared:  binding / calibrate / start placement (:1088-1140), solve (:1154-1170), range, fingerprint, Session->Begin (:1318-1350)
  finalize (OnCoreTick Finalize phase, :2185-2423): shared measure / CSV / write / joint assert; the three take calls go through
           the adapter: Reserve (:2304-2318), Record (:2353-2389), Activate (:2391-2411); verify (:2426-2516) shared.
```

Each adapter is a small struct of free functions (or an interface with two implementations) holding only the take-type I/O. The
sim code (`SimTickGate`/`SimSample`/`SimCaptureSample`/`SimStep`/`OnPathFinished`/`BeginMarkAction`/`MeasureMarks`/
`CheckStopMarkHeights`/`CompareRoots`, `TheatreGenAnimBaker.cpp:1471-2113`) does not move and does not branch on the take type in C2d.

### 5.2 Hook by hook (`TheatreShotSimSession.h:197-245`)

| Hook | GenAnim (today) | Route in C2d | Route after C2e (run-up) |
|---|---|---|---|
| OnCancel | `OnCancelEvent` phase-aware (`:1362-1390`) | same | same |
| TickGate | proxy parts resolve (`:1615-1631`) | same | same |
| Sample | step-0 capture gate + driver root (`:1633-1682`) | same | same |
| CaptureSample | `CaptureSourceFrame` every 3rd step, run 0 (`:1684-1701`) | same | same |
| Step | t=0 move request, standing actions, per-leg cruise/gait, approach shaping, settle, range end, cap (`:1703-1919`) | same code; the mark inputs come from `MapMarks` (Hold/TurnDeg per mark, epsilon STOPs), so the D16(5) mapping (`:1475-1503`) executes the v1 beat shape exactly | step 0 does NOT issue the move (already moving); it records leg state and START measurement |
| **PreRollStep** (new, optional, default no-op) | not overridden -> zero behaviour change | not overridden | issues the run-up move at pre-roll step `-N` (section 6) |
| PrepareRun | run 1 re-solves (`:662-681`) | same | same + same run-up plan |
| Spawn | at START feet, measured slot yaw, leg-1 gait forced (`:684-696`) | same | at the run-up origin, facing the run-up heading (LD-3) |
| OnTrackStarted / OnTrackDone / ReleaseProxy / Abort / OnSimulationComplete | progress, run-done line, delegate unbind, Abort, Finalize hand-off (`:800-847`) | same | same |
| TickAfterSimulation | Finalize -> write -> record -> activate -> verify (`:2161-2521`) | same, Route adapter's Reserve/Record/Activate | same |

The only session change in all of C2 is the optional `PreRollStep(RunIndex, Step /*< 0*/, OutAbortReason)` hook, called where
the post-tick returns for `Step < 0` today (`TheatreShotSimSession.cpp:375-379`). GenAnim does not override it, so its tick is the
same statement sequence plus one virtual no-op call. Lands in C2e, AFTER the session's final review.

### 5.3 Finalize for Route (the order is the baker's, doc 66 section 5 step 8)

1. Measure (`MeasureMarks`, `:1935-2029`): unchanged; per-beat timings are then derived from the plan: beat `i` arrives at
   `markArrive + OffsetSeconds(i)`, the mark's LAST timed beat leaves at the MEASURED `markLeave`, the others at
   `arrive + Seconds`; an `untilShotEnd` idle runs `[GOAL leave, sim end]`. (Measuring the idle -> turn boundary from the driver's
   standing phase, `TheatreNavDriverComponent.h:94-99`, is possible and two-way; planned offsets are within the D16(5) cross-check
   tolerance, `:1484-1490`.)
2. P0b heights, GOALTIMING, CSV (`:2276-2285`): unchanged.
3. Shot-still-loaded check, `MarkCommitted` (`:2290-2301`).
4. **Reserve**: `animlib.new_route_artifact_path(stage_path, shot, take_path)` (C2b) - creates the version dir only now.
5. `WriteCache` + `AssertCacheJoints` (`:2327-2350`): unchanged.
6. **Record**: `animlib.record_route_bake` (C2b) = `record_island_bake` (`_route_bake_records.py:285`) for the solo island:
   `island_id` / `island_hash` / `input_hash` from the snapshot, `artifact`, per-mark + per-beat timings (shot-relative, LD-1),
   `sim_start`/`sim_end` = the artifact frame range (LD-1), `substeps = 3`, `solver_fingerprint`, warnings, `outcome = complete`
   (LD-2). Write order is the writer's: island record saved, then the take record saved (`:353-394`). Failure = Finish(false),
   orphan immutable artifact, as GenAnim (`:2376-2381`).
7. `TheatreRoute::RefreshProjection`, then **Activate** via `TheatreRoute::ActivateTake` (section 2.1). Failure = "baked but not
   activated", never rolled back (`:2404-2410`).
8. Optional verify (section 2.2).

### 5.4 Range, fingerprint, logs

- **Route bakes always run `FShotSimRange::Extended(last)`** and ignore `Theatre.GenAnim.Bake.LegacyRange`. Forced, not chosen:
  `record_island_bake` refuses a sim range that does not cover the shot (`_route_bake_records.py:315-318`, test at `:316`), and the legacy range ends at
  the settle, which can be before the shot's last frame (finding F2). The extended range also gives 73-A1's semantics.
- Cap: B3's "goal not reached at the cap -> ABORT" stays until B3b (`TheatreGenAnimBaker.cpp:1884-1894`); `outcome` is always
  `complete` in C2.
- Fingerprint: `ComputeSolverFingerprint()` + `;range=ext/5/5/15` + `;route=route-baker/1 2026-10-xx` (+ C2e run-up token). New
  CVars for Route use the `Theatre.Route.*` prefix (not enumerated by the GenAnim fingerprint; their values go into the Route token
  explicitly). Never register a new `Theatre.GenAnim.*` / `Theatre.Nav.*` CVar without adding it to the inert list (76 risk 2).
- Logs: Route bakes print `=== Route.Bake BEGIN/END` on the same category. **Every GenAnim log text stays byte-identical**
  (the lead's grep keys, 76 section 5). READBACK is BakeCommon's line with label `Route.Bake verify`.

### 5.5 Trigger (console first; Record = Bake is C5; no agent path)

- C2d: `Theatre.Route.Bake <take_path> [verify]`, `Theatre.Route.Bake.Cancel` (= the baker's cancel), `Theatre.Route.Take.Activate`.
- C++: `THEATRE_API bool UTheatreGenAnimBaker::StartRouteBake(const FString& TakePath, const FTheatreGenAnimBakeOptions&, FString& OutError)`
  for C5's tray Record (Q13 RULED: Record = Bake in Blocking). Explicit method, not path sniffing in `StartBake`. Progress /
  finished on the existing delegates; transport lock = `IsBaking()`.
- **No dispatchable bake** (doc 80 R3: "the agent never starts a bake"). `new_route_artifact_path` and `record_route_bake` are
  dispatchable only because C++ reaches Python through `theatre_dispatch`; both declare `THEATRE_AGENT_REFUSED`
  (`theatre_dispatch.py:270-300`; `gen_theatre_api.py:378-379` then keeps them out of the tool spec). Finding F7: doc 66 section 11
  still lists `animlib.bake_islands` as a handler; do not build it as an agent tool.
- GenAnim-only accessors used by the GenAnim editor (`GetActiveDrivenPolyline`, read on every progress tick by
  `TheatreGenAnimEditorSubsystem.cpp:430-435` to draw the GenAnim path) return false for a Route run (finding F9); `IsBaking` /
  `GetActiveTakePath` stay kind-agnostic (locks, carve-out, timeline playback refusal).

---

## 6. Run-up (64-R6): designed for C2e

64-R6: "the start mark is where the character is at the shot's first frame; the solver works out the run-up behind it"; if there is
no room, shorten down to a rest start and report it on the card; never spawn inside geometry or off the navmesh (`64:125-133`).
B3 ruling: frames before the first frame stay UNRECORDED (RUN-STATE 2026-10-12). So the run-up lives entirely inside the 5 s pre-roll
and the cache begins at frame 1001 with the character already moving.

Mechanism (each piece is a gap in today's code):

| Piece | Today | C2e |
|---|---|---|
| Solver: leg 1 starts at speed `v0` | Leg 1 departs from rest; the solver already models per-leg carry-in speeds for PASS marks (`TheatreGenAnimSolver.h:140-147`) and the trapezoid helper takes `V0` (`:286-296`) | New `FSolveParams::StartSpeedCmS` (default 0 = byte-identical for GenAnim and every existing caller) seeds leg 1's carry-in; read back the solver's possibly-clamped `Legs[1].StartSpeedCmS` as the run-up's target speed |
| Run-up geometry | none | Heading = the first PATHED segment from START, extended backwards (64-R6 default). Length = LD-4. Back-probe on the SAME baked navmesh: the run-up origin must be on the navmesh with a straight, unobstructed segment to START; else shorten to the clear distance minus a margin; below a minimum, no run-up (rest start). Every shortening is a take warning ("run-up shortened to X cm; speed at frame N = Y of Z cm/s"). `TheatreNavQuery.h` has no raycast; use Detour's (`TheatreNavDetour.h`) or a FindPath straightness test - **UNVERIFIED, C2e-R**. The navmesh search box (`ComputeSearchBox`) grows by the run-up length for Route only (GenAnim's box unchanged). |
| Timing | t = 0 = move request at step 0 | `T_ru = SolveTrapezoidTimeSec(d, 0, v0, v0, accel, decel)`; the move is issued at pre-roll step `-round(T_ru / Dt)` through `PreRollStep`, polyline `[origin] + DrivenPoints` (collinear, so no corner). Residual <= Dt/2 x v0 (about 2.4 cm at 350 cm/s, 72 Hz), inside D13's 5 cm. Run-up must fit `PreRollSeconds - 0.5 s` (ABP settle) or it is shortened. |
| Spawn | START feet, measured slot yaw (`:688-689`) | Origin feet, run-up heading (LD-3) |
| Measurement | START: arrive = leave = step 0, rest distance (`:1964-1969`) | START passage at step 0 must be within 5 cm of START and within a speed band of `v0`; else a take warning naming the miss |
| Preview | timing from rest | The run-up is part of the shared plan (`TheatreRouteTiming` + the world half), so the preview's leg-1 times move with the bake's (requirement 1). BA1 numbers for a START with beats are unchanged; for a moving start they shift earlier, by design. |

Conditions: run-up only when START has no beats (ADR 69); no conflict detection with other run-ups (64-R6 asks for it; N = 1 has
nobody to conflict with, F1 owns it); a card override "enter from the left" (64-R6) is a later additive field. Determinism: run 1
re-solves the same plan, so the 0.001 cm diagnostic covers the run-up. Value clips: nothing before 1001 is stored, so B3's clip
proof holds unchanged.

**Why this is C2 and not later:** nothing in it needs a spike, places or islands. What it needs is a session hook (only after the
session's final review), one defaulted solver parameter, and the lead's LD-3 / LD-4. Sequence it last in C2 (C2e) so the Route
adapter is proven first against GenAnim parity (C2d test 1), which a run-up would make impossible.

---

## 7. Slice plan (one agent run each; the lead builds and runs every test)

Ordering respects the house rules (research first where there are unknowns; never research + implement in one agent) and the session's
final review: C2b and C2c touch neither the session nor the baker and can start now; C2a touches only `TheatreGenAnimTake.cpp` + a new
file; C2d (baker) and C2e (session hook) wait for the B gate (CR2 top-up of B3).

| Slice | Discipline / model | Scope | Depends | Runtime test (acceptance) |
|---|---|---|---|---|
| **C2a** D8 re-home | unreal-engineer, sonnet (pure extraction with a regression gate) | New `TheatreCharacterActivation.{h,cpp}`; `TheatreGenAnim::ActivateTake` = gates + core (section 2.1). No behaviour change, error texts unchanged. | none | **(1)** B gate block, LegacyRange 1: bake CSV md5 `5ec6733d`, root determinism 0.0000, READBACK 0.0122, pose floor 0.046939 deg, `activated (D8)`, take FRESH (no SOLVER_DRIFT). **(2)** Card / console activate an OLDER GenAnim bake of the gate take: payload swapped, take active. **(3)** Activate a STALE take: refused, the active payload untouched. |
| **C2b** Route bake I/O (Python) | python-engineer, sonnet | `animlib.new_route_artifact_path` (OW-81-3, version dir created here, never overwrites); `animlib.record_route_bake` (solo-island wrapper of `record_island_bake`; LD-1 frame range + shot-relative timings; LD-2 `outcome`/`cutOffSeconds` written `complete`, `_check_timings` unchanged until B3b; refuses non-solo / non-character); character `is_active` via the leaf composition query (F4); `THEATRE_AGENT_REFUSED` on both writers; docstring fix `_route_bake_records.py:7-10`. Blocked on LD-1, LD-2. | LD-1, LD-2 | pytest (usd-core mocks, `53-mock-usd` pattern) + ruff: path layout and version increments; refuses an existing version; record round-trip with marks AND beats; `get_route_take.bake.timings` shot-relative; `outcome == complete`; non-solo island / wrong `island_id` / prop body refused; `is_active` true only for a payload on THIS character's leaf (and false with the payload unloaded = still true, the GenAnim semantics); `theatre_dispatch_agent` refuses both writers with REFUSED. Live smoke (lead): none needed until C2d. |
| **C2c** Shared timing function | unreal-engineer, sonnet (spec fully pinned in section 3) | Lift `MapBeats` + the per-mark loop into `TheatreRouteTiming.{h,cpp}` with `EMode`, `OffsetSeconds`, Bake refusals (section 4); rewire the preview to it; elastic-idle label change (section 9 item 3). | none | Automation `Theatre.Route.Timing.*` (no world): BA1 vector (idle 2 + turn 90 @ 120 -> hold 2.75, turn 90); Preview == Bake arithmetic over a table; every section 4 refusal returns its reason in Bake mode and a caveat in Preview; epsilon STOP. Live: `.crew/scripts/ba1_preview_test.py` -> m002 arrive 4.048 leave 6.798 hold 2.75, m003 9.799 (unchanged). |
| **C2d** Route adapter on the character baker | unreal-engineer, **opus** (second take type on the proven bake path; one-way record write) | `StartRouteBake` + Route adapter (snapshot / refusals / MapMarks(Bake) / extended range / Route fingerprint / Route log lines) + finalize Reserve / Record / Activate through the adapter; `TheatreRoute::ActivateTake`; consoles (section 5.5); F9 accessor scoping. | C2a, C2b, C2c, B gate | **(1) Parity:** on one character, a GenAnim take and a Route take with equivalent marks (Route mark locations copied from `get_gen_anim_take`; GenAnim STOP hold h + turn t <-> Route `idle (h - abs(t)/rate)` + `turn t`), GenAnim baked with LegacyRange 0: root CSV columns <= 0.001 cm, same row count, same GOALTIMING. **(2)** Route bake + `verify`: `=== Route.Bake END OK`, `=== READBACK PASS`, take FRESH + active, C1 section `[1001, end]`, record `outcome complete`, timings for every mark and beat. **(3)** `Theatre.Route.Take.Activate` on the GenAnim take then the Route take: payload swaps, both projections agree. **(4)** GenAnim afterwards: the full B gate block (md5 `5ec6733d` under LegacyRange 1). **(5)** Each section 4 refusal on a test take: `REFUSED: <reason>`, nothing written, no clock taken. **(6)** Cancel at 0 s / run 0 / run 1: `END FAILED cancelled`, nothing written, clock restored. **(7)** Agent /exec during a Route bake is refused (lock covers Route, LD-6). |
| **C2e-R** Run-up research | unreal-engineer, sonnet, READ-ONLY | Navmesh back-probe API (Detour raycast vs FindPath straightness); leg-1 carry-in in `SolveInternal` (does seeding leg 1's carry-in reuse the PASS path cleanly? clamp behaviour); driver behaviour when a move is requested in the pre-roll (PathFollowing / approach shaping from step < 0); index bookkeeping of the prepended origin (`LegForPathedIndex`, `NextActionIndex`, `DrivenSourceIndex`). Findings only. | LD-3, LD-4 | Findings list with file:line; no code. |
| **C2e** Run-up | unreal-engineer, **opus** (session hook + solver param + shared plan) | Section 6. | C2d, C2e-R, B gate | **(1)** Open floor, START without beats: root at step 0 within 5 cm of START; ground speed at step 0 within 5% of leg 1's planned start speed; GOAL arrival measured vs preview within 1 frame. **(2)** Stride check for LD-4: step-0 gait / speed vs a steady-state sample of the same leg (lead visual: no visible accel at frame 1001). **(3)** Wall 50 cm behind START: run-up shortened, warning names it, never spawns inside geometry. **(4)** START with an idle beat: standing start, CSV identical to C2d's for the same take. **(5)** Determinism re-run 0.0000. **(6)** GenAnim B gate block unchanged (md5 `5ec6733d`). **(7)** sc_01 neighbour clip md5s unchanged (B3's `b3_clip_snapshot.py`). |
| C2f walkOn (not in the C gate) | later | Solver last mark as a pass-through + post-roll extension along the last heading; Q11 flag into `ResolveEndStep` (`TheatreShotSimCommon.h:171-182`, already implemented). | C gate | - |

**C gate share of C2** (doc 75): one Character Route take baked + activated through the re-homed path with `READBACK PASS` (C2d
test 2, after C2e so the gated take has its run-up), and a GenAnim take baked afterwards still works (C2d test 4). The W2 checklist
is C3's (props).

Islands (F1) are not blocked: the snapshot already carries `island.members`; the record call is island-shaped (members list);
the per-member state is `FSimRun`, which F1 turns into a per-member array (76 section 6.3 TODOs, unchanged by C2).

---

## 8. Findings (from source, while designing)

| # | Finding | Evidence | Disposition |
|---|---|---|---|
| F1 | Every bake lock is keyed on `UTheatreGenAnimBaker`; a Route bake through any other owner would bypass the card edit lock, the agent /exec refusal and the ActivateTake carve-out, silently | `TheatreGenAnimEdit.cpp:534-552`, `TheatreAgentActivity.cpp:102-125`, `TheatreAgentBridge.cpp:120`, `TheatreGenAnimTake.cpp:993-1004` | Dissolved by LD-6 |
| F2 | The record writer refuses a sim range that does not cover the shot; a legacy-range bake can end before the shot's last frame | `_route_bake_records.py:315-318`; legacy end = settle (`TheatreGenAnimBaker.cpp:1854-1871`) | Route bakes always extended (5.4) |
| F3 | "startFrame = the sim range" + "timings from startFrame" vs a cache whose sample 0 is the shot start frame: a 120-frame silent offset if taken literally | `_route_bake_records.py:7-10`, `TheatreGenAnimBaker.cpp:2330` | LD-1 |
| F4 | Route `is_active` = artifact in `stage.GetUsedLayers()`; GenAnim = payload composition query on the leaf | `_route_shot.py:307-308, 396-405`; `_gen_anim.py:791-808` | C2b |
| F5 | The preview's beat mapping is timing-right but pose-wrong if executed (sums turns, one hold; driver holds then turns) | `TheatreRouteSolvePreview.cpp:185-194, 410-411`; `TheatreGenAnimBaker.cpp:33-36, 1481` | LD-5 |
| F6 | ActivateTake's rollback cannot restore a previously active GenAnim / Route payload (the payload swap removed it; rollback only restores ActorTakes takes) - loud, not silent | `load_skel_anim_to_layer.py:126-129`; `TheatreGenAnimTake.cpp:1104-1117` | Pre-existing; ticket. C2a keeps GenAnim's behaviour identical |
| F7 | Doc 66 section 11 lists `animlib.bake_islands`; doc 80 R3 forbids agent bakes | `66:733`; `80:13` | Do not build it as an agent tool |
| F8 | `settings` is hashed into every islandHash; snapshot and projection must pass the same value | `_route_shot.py:169-178`; `get_shot_direction.py:21` | `settings=None` everywhere in C2 |
| F9 | The GenAnim editor redraws its path from `GetActiveDrivenPolyline` on every bake progress | `TheatreGenAnimEditorSubsystem.cpp:430-435` | Scope the accessor to GenAnim runs (C2d) |
| F10 | The Route projection derives no SOLVER_DRIFT (GenAnim's does, `TheatreGenAnimTake.cpp:924`) | C1 (`TheatreRouteTake.cpp`) | Route activation gate = FRESH only; drift badge with C5 |

---

## 9. Two-way defaults taken in this design (assumptions; reversible)

1. Renames (`TheatreGenAnim*` -> character / route) deferred to X3; C2 only extracts what X2 would delete (the D8 core).
2. `StartRouteBake` is a separate method on the existing baker, not path sniffing inside `StartBake`.
3. Elastic idle with no duration in a chip-free take = `modeled, 0 s` in BOTH preview and bake (preview label changes; arithmetic unchanged).
4. Per-beat timings from planned offsets, last timed beat closed by the measured mark leave (5.3 item 1).
5. Verify stays opt-in (`verify`), as for GenAnim.
6. A Route bake is refused while its route file layer is dirty: the snapshot hash would include unsaved edits and `record_route_bake`'s save would persist them (`rt.commit(t.layer, who, save)` at `_route_bake_records.py:386`).
7. Run-up only for a beat-less START; minimum run-up and the back-probe margin are named constants in the Route fingerprint.
8. `TheatreRoute::ActivateTake` gate = Python state FRESH (no drift tier until F10).
9. C2e before the C gate (so the gated character take has its 64-R6 behaviour); the lead may move it after.
10. Route artifacts kept forever (D16(8)); pruning is not in C2.

## 10. Not verified (read only)

- Whether `stage.GetUsedLayers()` would see a payloaded cache in-editor (F4; fixed either way by C2b).
- A navmesh raycast API for the run-up back-probe (`TheatreNavQuery.h` has none; Detour's in `TheatreNavDetour.h` not inspected).
- That `ensure_bakes` creates `takes/_direction/bakes/{ver}/` when the shot has no direction file (C2b's pytest checks it).
- `UTheatreShotSimSession::IsRunning()` is `Run.IsValid()` (`TheatreShotSimSession.cpp:213-216`) and the baker's lock is `Run` on the
  baker; both span the verify phase by reading (`TheatreGenAnimBaker.cpp:2483-2516`, End only in Finish `:1444-1448`), not observed.
- Every call site of the baker's GenAnim-only accessors beyond the two cited (11 files reference the baker; listed by grep, not all read).
