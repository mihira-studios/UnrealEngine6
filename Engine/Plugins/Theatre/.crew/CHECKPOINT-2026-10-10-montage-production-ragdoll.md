# CHECKPOINT 2026-10-10 — montage production done, climb closed, ragdoll root-caused — RESUME HERE

Supersedes `CHECKPOINT-2026-10-09-montage-spikes-vault.md` (LATEST-3) as the resume point. Detail lives in
`.crew/RUN-STATE-directed-blocking.md`, entries "Tick-order fix written" through "SP2 ROOT CAUSE (BLENDTRACE)".
Nothing is committed (no git unless the lead asks). The lead builds and runs everything; agents never build.

## SP2 flip fix — CONFIRMED (2026-10-10, lead: "we did it bud")
- `forceblend=1`: `BlendInPhysics` + `ApplyEditedComponentSpaceTransforms()` in the post-actor tick, serial blend.
- Two identical runs, 8 s each:
  - pelvis bone vs body gap **0.00 cm** on every step;
  - pelvis rise above its start 0.00;
  - after the flip the pelvis CS is constant (0.69, 0.44, 92.10), i.e. consistent with the component following the root
    body.
- Lead visual: the UEFN mesh lies on the bodies.
- Note: "lowest body Z 6.53 vs ground 15" is body-AABB slack (spine_04 lying flat). The pelvis body rests at 30.0 and no
  body was seen through the floor.
- Block: `trials=manual steps=576 cubeup=200 freeze=1 showsim=1 hidevis=1 drawbodies=1 forceblend=1`.
- Still spike-shaped: blend + flip run after VisibleManny has already copied the sim pose (Manny one frame late), with
  manual solver stepping. See A.2 and A.3 below.

## Done + verified today
- **77 P2-P5 complete.**
  - P2: dual-mesh proxy (77c BP live); `MakeCharacter` calls `SetupDualRig()` because PostInitializeComponents never runs in
    the editor world.
  - P3: bake/read-back capture the visible Manny; the fingerprint carries the rig.
  - P4: vault landing.
  - Tick-order fix: SkelComp after NavDriver, re-added in `MakeCharacter`; logged on every spawn.
- **P5 baseline.**
  - Root CSV byte-identical across two launches (md5 `5ec6733d`): `bake-20261010-193351` / `-201534`.
  - Read-back 0.0122 cm.
  - Pose floor (pxr, v018 vs v019): 0.047 deg / 0 cm.
  - **B2 gate:** root byte-identical + pose <= 0.10 deg + translation <= 0.001 cm.
  - Script: `pose_floor.py` (scratchpad). It needs `usd-core` from pip (installed into the scratchpad); the rez OpenUSD env is
    broken on this machine.
- **G-S1C climb CLOSED.**
  - 1 m mantle: S1C-P1..P3 PASS.
  - 2.5 m `high_walk`: P1..P5 PASS (P4 0.000000, P5 0.0080 cm); it ends standing on the top.
  - The climb box is attached to the stage actor so it counts as ground (`TheatreGround::IsStageGround`).
- **Agent-bake lock and chat visibility gating:** built. The lock has not been exercised yet (the agent host was down).

## SP2 ragdoll — what we know (all measured)
1. The editor world gives the solver dt 0 (`PhysScene_Chaos.cpp:2279-2289`). The `manual` trial (Theatre advances the
   solver 1/72 per step inside OnPhysSceneStep) gives the RIGHT dt. It is deterministic run to run.
2. The physics BODIES fall and land correctly. The lead confirmed it visually with `drawbodies=1`.
3. The drawn mesh did not follow. Root cause: the editor-world branch in `RefreshBoneTransforms`
   (`SkeletalMeshComponent.cpp` ~:3351) flips the anim pose early, so the physics blend writes the unread buffer, and
   no flip follows. Meanwhile the scene sync moves the component after the pelvis body.
4. Falsified along the way:
   - floor collision (the stage floor has convex + QueryAndPhysics);
   - initial penetration;
   - the nav driver;
   - two anim writers;
   - the parallel blend;
   - attachment;
   - GASP's collision profile / component-level simulate;
   - the tick gate (`ShouldTickIfViewportsOnly` is true).
5. GASP reference (`SandboxCharacter_Mover_Ragdoll`):
   - Ragdoll profile always on; `PhysicsControlComponent` + `PCA_SandboxCharacter`.
   - Trigger: pose snapshot + pose-history override -> `SetSimulatePhysics(true)` -> PCC Ragdoll profile -> Mover mode Ragdoll.
   - The movement mode moves the CAPSULE to follow the ragdoll.

## What's left for the final system
### A. Ragdoll (SP2 -> production)
1. ~~Confirm the flip fix~~ DONE (gap 0.00 cm).
2. **Lead ruling: the time-step mechanism.**
   - (a) Keep Theatre's manual solver advance: no engine edit, but two solver steps per frame.
   - (b) THEATRE engine edit in `OnStartFrame`, gated by a run-scoped cvar.
   - Both step every simulating body in the editor world while on.
3. **Production pose path:** run blend + flip from a tick placed after EndPhysics and BEFORE VisibleManny's tick. The spike's
   post-actor tick makes Manny one frame late, and the bake captures Manny.
4. **Trigger + get-up.**
   - Trigger at the montage's notify time (GASP's notify only fires on GASP's class).
   - Pose snapshot + `OverridePoseHistoryFromOwningMesh` -> `CHT_GetUpMontages` -> play the get-up (R71-3b).
   - Needs the seam to report MovementMode Ragdoll: an `ETheatrePawnModeOverride` extension + a lead BP edit to
     `Get_PropertiesForAnimation`.
   - The actor must follow the ragdoll (GASP moves the capsule) so the get-up starts where the body lies.
5. **Optional:** the physics control component for GASP-style active ragdoll (strength curves).
6. **Gates S2-P1..P6:**
   - determinism needs a ruled tolerance (Chaos not proven bit-stable across launches);
   - read-back of the visible mesh;
   - S2-P6 restore on every exit path.
7. **Stage collision:** physics bodies need SIMPLE collision on stage assets. The cor floor has a convex hull. Other assets are
   unaudited (a CTF_UseComplexAsSimple policy at import may be needed; see the navmesh memory).

### B. Montage traversal -> production
1. The spikes are harnesses. Vault / climb / sit must become take-authored actions the baker plays:
   - mark/action schema;
   - chooser-based clip selection by obstacle height (`CHT_TraversalMontages_Mover`: Mantle 0-150, Climb 150-275);
   - obstacle = a stage prim (already stage ground, no attach hack).
2. **Replace the P4 `SetNativeFunc` hook:** the stopper BP reads a seam "airborne" state. Lead content edit.
3. **Climb "over"** (up, across, drop): seam Falling + Theatre-owned ballistic drop + GASP fall/land. Shares the seam/BP edit
   with A.4. Design first, awaiting the lead.
4. **Spike tool fix (held per the lead):** `CLIMB TOP` ignores the BlendOut early stop, which forces long boxes and x1 at
   1000 cm. The 1 m mantle's S1C-P4/P5 are unrun (low risk).

### C. Baker lift (B2, doc 76)
- S3 (clock lift) .. S6 under the new gate (root byte-identical + pose <= 0.10 deg).

### D. Not started
- SP3 MMI (motion-matching interaction).

### E. Open smalls / lead questions
- Retest the agent-bake lock with the agent host (or the mock server) up.
- Disable Send in the docked chat during a bake?
- Set-design tools run inside a shot: refuse or ask?
- Agent-side `cam_<scope>` refusals unconfirmed.
- C++ `LoadShot` fix for the tester's camera take.
- F-S0b: STOP +43 frames (`GOALTIMING`).
- Plugin + `theatre_py` ship together.
- Descent clamp up to 6.76 cm (box-height sensitivity).
- `vis.rtg` fingerprints the retargeter's name, not its contents.

## Session gotchas
- **A pasted console block runs in ONE frame.** Never put a "restore" line after an async command; the spike must own any
  cvar it needs. Today's crash was caused by exactly this.
- **Tooling:** Python and Bash hung intermittently late in the session; patches went through Edit.
- **Agents:** the SendMessage cold-cache hook blocks resuming idle agents; spawn fresh with the ledger instead.
