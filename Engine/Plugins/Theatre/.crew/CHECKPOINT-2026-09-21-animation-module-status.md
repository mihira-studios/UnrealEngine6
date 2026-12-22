# CHECKPOINT 2026-09-21 — Animation module (procedural character blocking): status audit

**Nothing was built or changed in this session.** This is a disk-state audit of the animation half,
taken because the working notes (memory `project_theatre_procedural_animation_design`, rev 8,
2026-09-08) had gone stale in both directions — they claimed blockers that were already cleared, and
missed a divergence between a ratified ADR and the shipped code.

**Audit dates:** first pass 2026-09-18, re-verified 2026-09-21. Every fact below was read off disk
(file mtimes, greps, log contents), not recalled. Between the two passes **nothing changed** — same
DLL, same objs, same zero-hit greps.

**Entry point remains** memory `project_theatre_procedural_animation_design`. Design record:
`.crew/design/21` (brief) → `22` (architecture) → ADRs `23`–`35` → `36` worklist → `37` brief →
`38` preflight → `39` GAS/ABP contract → `40` build order.

---

## Bottom line

The animation half has been **dormant since 2026-09-08 (~13 days)**. Everything committed since
2026-09-09 is a different track (blockout kit, previz agent skills, MCP server, assetlib→imaginarium).

The nav-solve + driver + predictor stack is **compiled and green**; its **behaviour has still never
been observed end-to-end**. The path post-process that ADR 35 calls safety-critical is **not written
at all**. C3 is still the single design blocker on trajectory reaching the ABP.

---

## Verified state — compiled, green, behaviour unobserved

Objs dated 2026-09-07 13:38 and source unchanged since, i.e. the Sep-7 green build still describes
the code on disk.

| Component | Where | State |
|---|---|---|
| Nav solve (Recast/Detour direct, ADR 30/33/34) | `Source/Theatre/{Public,Private}/Blocking/` | compiled; `findStraightPath` at `TheatreNavQuery.cpp:391` |
| `UTheatreNavDriverComponent` (Stage C1/C5) | `Private/Components/TheatreNavDriverComponent.cpp` | compiled; **observed running** — see below |
| `UTheatreTrajectoryPredictor` (Stage C2) | `{Public,Private}/Animation/TheatreTrajectoryPredictor.{h,cpp}` | compiled; never observed |
| A1 accel ramp + A5 exact-mark reach override | `PathFollowing` override | compiled; never observed |
| Mover removal (Stage C5) | `TheatreActor.cpp:16`, `TheatreWaypointTake.cpp:184` | done — no `UMoverComponent`, no `UNavMoverComponent` |

**Build artefacts:** `UnrealEditor-Theatre.dll` relinked 2026-09-17 15:19 (for the *other* track — the
animation objs were not rebuilt because nothing in them changed). Last UBT run 2026-09-18 10:53,
`Result: Succeeded`, 5.85s — a no-op. **The tree is clean and buildable.**

## Cleared since rev 8 — three blockers that rev 8 still listed as open

Rev 8's list was stale. Verified closed:

1. **`TheatreLocomotion.uplugin` EXISTS** (2026-09-08 09:37). The "missing .uplugin fails silently"
   item is closed. Payload deployed, 4486 MB, pin `0.9.0`.
2. **`EnablePlugins` is in place** — `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs:45`
   and `:122`, 16 entries incl. `TheatreLocomotion`, `AnimDatabase`, `MotionTrajectory`,
   `GameplayStateTree`, `Mover`, `MoverAnimNext`, `AnimationWarping`.
3. **The experimental-plugin fallout risk is RETIRED.** Rev 8 warned the next build would compile 15
   never-before-compiled Experimental/UAF plugins and to expect failure there first.
   `Engine/Plugins/Experimental/AnimNext/Binaries/Win64/UnrealEditor-AnimNext.dll` exists. They built.
   **Do not budget a build for this risk.**

> Note the target is at `Engine/Source/Programs/TheatreEditor/Source/TheatreEditor.Target.cs` — a
> `find -maxdepth 5` from the engine root misses it (the file is depth 6). It is an **Editor** target
> despite the `Programs/` location; see memory `project_theatre_program_target_input_plugins`.

## NOT built — zero source hits

| ADR 35 decision | Marker grepped | Hits |
|---|---|---|
| D2 comfort margin | `ComfortMargin` | **0** |
| D4 waypoint hygiene | `MinWaypointSeparation`, `MinWaypointTurnDeg` | **0** |
| D5 raycast re-validation of edits | — | not present |
| D6 terminal-vs-interior clearance reporting | — | not present |
| D9 duration as required solve argument | — | not present |
| C3 proxy BP wrapper | `TSubclassOf<ATheatreActor>`, `BPI_SandboxCharacter` | **0** |

`TheatreStageSettings.h:57` has `TSubclassOf<UAnimInstance> SimulationAnimBlueprintClass` (consumed at
`TheatreActor.cpp:143`) but **no proxy-actor class setting and no BPI implementer anywhere in Source**.
C++ cannot implement `BPI_SandboxCharacter_Pawn` (Blueprint interface) or assemble
`S_CharacterPropertiesForAnimation` (UserDefinedStruct) — doc 40 C3's premise is false and will not
become true. **C3 remains the single blocker on trajectory reaching the ABP.**

## NEW observation — the driver ran on 2026-09-18, partially

`Engine/Source/Programs/TheatreEditor/Saved/Logs/TheatreEditor.log:2659-2660`
(2026.09.18-05.37.11), the **only** two nav lines in the file:

```
[NavDriver] Ground acquired. feet=V(X=3759.77, Y=559.93, Z=-32.50) ground=V(...Z=-0.50)
            normal=V(Z=1.00) first correction=+32.0cm  <-- LARGE: the caller spawned this actor at the wrong height
[NavDriver] Ground acquired. feet=V(X=3359.77, Y=559.93, Z=45.77)  ground=V(...Z=-0.50)
            normal=V(Z=1.00) first correction=-46.3cm  <-- LARGE: the caller spawned this actor at the wrong height
```

Two things follow, and they point opposite ways:

- **Good:** the driver's ground-query path **works in the editor world** — two actors, both acquired,
  clean `normal=V(Z=1.00)`. That is a live regression check on the Phase-1 ground fixes.
- **Open:** **both proxies spawned at the wrong height**, by +32.0 cm and −46.3 cm, and the driver's
  own instrumentation flagged it `LARGE`. Whoever spawns these actors is not placing feet on ground.
  Not previously recorded anywhere. Low severity while the driver self-corrects, but it is a caller
  bug with a fingerprint, and the correction is large enough to matter to mark accuracy (A5's
  acceptance is **5.0 cm**).

**Run 3 is still uncaptured.** No `MARK (feet, 2D)`, no `<-- RAMPING`, no `ground query: N hit / 0 missed`
summary anywhere in the log — so no drive-to-mark was ever executed. A1 and A5 remain unobserved.

---

## Finding 1 — ADR 35 D7 shipped as the OPPOSITE of what was ratified, unrecorded

D7 is the **only ticked box** in ADR 35 (`.crew/design/35-ADR-path-generation-comfort-margin-and-waypoint-hygiene.md`).
It ratifies a **HYBRID** predictor: Epic's Mover prediction near-term, path-derived far-term, plus a
speed profile and a Theatre-owned AnimBP. Its stated reason: *"Pure path substitution without a speed
profile is worse than the default predictor."*

What shipped is **pure path prediction with no Mover at all**. `TheatreTrajectoryPredictor.h:15-20`,
verbatim: *"IT PREDICTS OFF THE PATH, NOT OFF A PHYSICS ROLLOUT… We have no simulation to roll."*
Stage C5 deleted the Mover component, so **D7's near-term anchor does not exist.**

**Assessment (mine, not a lead ruling): the shipped version is the better one, and the ADR is what
should change.** D7's objection was the missing speed profile — but the implementation integrates
`UMovementUtils::ComputeVelocity` with the same accel/decel/friction the driver reads, and mirrors
PathFollowing's own deceleration rule. That **is** a speed profile, and it is a better one than
Mover's would have been, because it is the same model that actually moves the character rather than a
second model that can silently disagree.

**Action: fix the record, do not re-litigate the code.** ADR 35 needs a rev note stating the hybrid
was superseded by C5's Mover removal, that the speed profile is satisfied by the shared
`ComputeVelocity` integration, and that D7's two "new, unratified" follow-ons (hybrid, speed profile)
are thereby closed. The remaining live half of D7 is the **Theatre-owned proxy AnimBP**, which is C3.

Left as-is, ADR 35's single ratified decision describes code that does not exist — in the one doc
family whose entire value is being ground truth.

## Finding 2 — the dangerous half is built and the safety half is not

ADR 35 D7 states why this specific pairing is wrong: motion matching turns toward the **inside** of a
corner, and at a taut-line corner **the obstacle IS the inside** — that is what made the corner.
Quoting the ADR: *"This is why D2 is safety-critical rather than cosmetic, and why 'motion matching
will smooth it' is not a substitute for D2."*

Current state is exactly the inversion it warns about:
- **D7 (built)** makes corner anticipation aggressive — the predictor now sees corners.
- **D2 (not built)** is what buys clearance to take them.
- **E1 (measured, ADR 35)**: every waypoint sits at **0.0 cm** boundary clearance — structural to
  taut-line string-pulling, not bad luck. On the cluttered probe, median clearance on the longest
  segment was **16 cm**.

**Predicted outcome of running the probe as-is: the character grazes or clips obstacles at corners** —
and it will read as a predictor bug, costing a debugging cycle in the wrong file.

D2's measured cost is not the obstacle: ADR 35 E3 puts a 60 cm margin at **+0.48%** length on open
paths and **+10.2%** on cluttered ones. The implementation trap is recorded there too — **the push
direction must be SEARCHED, not derived**; the analytic nearest-boundary normal is degenerate and
unsigned at a waypoint that sits *on* the boundary, and a prototype built on it made clearance get
*worse* as margin rose (median 34.7 → 26.5 cm at a 200 cm target) and inflated length up to 207%.
**Those symptoms were the bug, not the problem.**

---

## NEXT ACTIONS, in order

Rationale for the ordering: a probe run before D2/D4 produces a result whose explanation is already
known, so it buys nothing and costs an editor session plus a likely misattributed debugging cycle.

1. **Rule C3.** Recommended shape unchanged: a **BP child of `ATheatreActor`** implements
   `BPI_SandboxCharacter_Pawn`, assembles `S_CharacterPropertiesForAnimation` from C++ getters, and
   exposes a predictor getter returning the interface. Spawned class becomes configurable
   (`TSubclassOf<ATheatreActor>` in `TheatreStageSettings`, mirroring `SimulationAnimBlueprintClass`).
   Blocks everything downstream; no C++ route exists or will.
2. **Build D4, then D2** — hygiene before push, per ADR 35 D4 ("run the merge before D2's push"). Both
   behind cvars (`Theatre.Nav.ComfortMarginCm` default 60). **D5 raycast re-validation is mandatory on
   every edit**, failed drops are kept, failed pushes reduced then reverted. One build.
3. **Find every `Has Mover` read in the ABP.** B1 Edit 1 made `HasMover` TRUE while `Predictor` is
   NULL; that pair used to be consistent. Any consumer reading the bool as "predictor is ready" now
   dereferences null where it previously skipped. Not answerable from the name table.
4. **Then run the probe** — agent CVars radius 34 / height 144 / climb 35 / slope 44:
   ```
   Theatre.NavProbe -57650 129200 21655.5 -57350 128750 21650.4
   Theatre.NavDrive
   ```
   Read `MARK (feet, 2D): X.Xcm vs 5.0cm acceptance` (A5), `throttle=0.xxx <-- RAMPING` (A1),
   `speed=X/200` + `brakeDist=5.0cm` (A1 integrator), `ground query: N hit / 0 missed` + absence of
   `VERTICAL DRIFT` (Phase-1 regression).
5. **Chase the spawn-height bug** surfaced above (+32.0 / −46.3 cm) — the caller, not the driver.
6. **Ratify or reject ADR 35 D1–D6, D8, D9.** 8 of 9 boxes are open and code is being written past
   them. Also amend D7 per Finding 1.

**Standing constraints:** the lead owns all builds and visual QA — no agent builds, ever. Any ABP edit
goes in GAS, then cut `0.9.1` and bump `Theatre_Tools/locomotion.version`; editing the deployed copy is
scratch, the next `Theatre_Setup.bat` `/MIR`s the share over it without a word.

**Still unruled from rev 8:** **A2** (AC-4 tolerance), **A3** (D5 obstacle dimensions), **A6** (Mover's
4000 cm/s² decel is a 25 ms snap, wrong for camera — CVar-tunable without a build).

---

## What this audit did NOT verify

- **No behaviour was tested.** "Compiled and green" is a link result, not a working feature. A1, A5,
  C2 and the driver orientation remain unobserved apart from the two ground-acquisition lines above.
- **No ADR 35 claim was re-derived.** E1–E6, V1–V8 are quoted as the ADR records them; they were
  measured 2026-08-27 and not re-measured here.
- **The ABP's internals were not read.** `Has Mover` consumers (action 3) are a binary-asset question;
  the name table is readable (memory `feedback_uasset_name_table_readable`) but node-level logic is not.
- **No git operation was run** and no build was attempted.
