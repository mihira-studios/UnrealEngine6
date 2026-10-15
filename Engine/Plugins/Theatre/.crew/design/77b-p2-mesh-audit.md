# 77b — P2 "which mesh" audit (doc 77 §P2)

Status: AUDIT + P2 C++ DONE, unbuilt (unreal-engineer, 2026-10-10). Engine 5.8. Nothing built, no .uasset touched.

**SIM** = `SkelComp`, hidden SKM_UEFN_Mannequin: the locomotion ABP, montages, MotionWarping, root motion, pose search,
and the trajectory frame (-90 yaw, Z offset). **VISIBLE** = child `VisibleManny`, SKM_Manny on ABP_GenericRetarget:
render, capture, measurement, bounds, stage-skeleton match.
Accessors (new): `ATheatreCharacterProxy::GetSimMesh()` (== `SkelComp` == the old `GetSkeletalMesh()`) and
`GetVisibleMesh()` (`VisibleManny` if present, else `SkelComp`).
**Today's BP (no `VisibleManny`):** both accessors return `SkelComp`, so every row below behaves exactly as before.

Search: `FindComponentByClass<USkeletalMeshComponent>`, `GetComponents<USkeletalMeshComponent>`, `GetSkeletalMesh()`,
`GetMesh()`, `SkelComp`, `MakeCharacter(`, `GetComponentSpaceTransforms`, `GetBone*`/`GetSocket*`, `SetForcedLOD`,
ragdoll / physics / MMI, across every module in `Source/` (TheatreMontageSpike.cpp read only; P4 owns it).

## Table

| # | Site (file:line, current) | Reads | After P2 | Changes in |
|---|---|---|---|---|
| 1 | `Animation/TheatreTrajectoryPredictor.cpp:45-49` `GetMeshFrameOffset` | the mesh's relative rotation (the -90 rig yaw) + its Z offset from the root | **SIM**, explicit `Proxy->GetSimMesh()`. Was the FIRST skeletal mesh found. `VisibleManny`'s relative rotation is identity, so finding it first = every forecast a quarter-turn off, silently. Non-proxy owners keep the first-found lookup. | **P2 (done)** |
| 2 | `Actors/TheatreCharacterProxy.cpp` `PostInitializeComponents` | SkelComp: editor update, tick after the driver | SIM; + `SetupDualRig()` (row 3) | **P2 (done)** |
| 3 | proxy `SetupDualRig` (new) | finds `VisibleManny` by exact name; tick prereq on sim; editor update; VBATO; URO; LOD 0 on both; collision off; RIG lines | both | **P2 (new)** |
| 4 | proxy `MakeCharacter` (:120-136, :186-191) | sets the mesh/anim on SkelComp; re-inits anim | SIM. New: a Warning if an override mesh replaces the sim mesh on a dual proxy; the visible mesh is re-initialised after the sim (BuildDualRig's order) | **P2 (done)** |
| 5 | proxy `SeatMeshOnFeet` | SkelComp relative location | SIM (the visible mesh follows by attachment) | none |
| 6 | `TheatreGenAnimBakeCommon.cpp:148-149` `SpawnConfiguredProxy` | `MakeCharacter(SimulationSkeletalMesh)`; non-null check | SIM. The ini override is commented out today (`DefaultTheatre.ini:6`). If set to SKM_Manny it would land Manny on the SIM mesh (row 4 warns) | none |
| 7 | `TheatreGenAnimBakeCommon.cpp:272` `DescribeAbpVars` | the locomotion ABP's variables | SIM | none |
| 8 | `TheatreGenAnimBakeCommon.cpp:295` `CaptureSourceFrame(Skel)` | component- and bone-space pose | the caller decides; must be VISIBLE | P3 |
| 9 | `TheatreGenAnimBaker.cpp:824-833` | calibration `SourceMesh` = settings, else the **CDO's** SkelComp asset | **VISIBLE** asset. **P3 trap:** a BP CDO does NOT own SCS components, so `GetVisibleMesh()` on the CDO returns SkelComp. Resolve via the BP class's SCS node template, or calibrate after spawn | P3 |
| 10 | `TheatreGenAnimBaker.cpp:850` start yaw `CdoMesh->GetRelativeRotation()` | the -90 rig yaw | **stays SIM.** **P3 trap:** if this switches to the visible mesh with the rest, its relative rotation is identity, and the start yaw is off by 90 deg | P3 (keep SIM) |
| 11 | `TheatreGenAnimBaker.cpp:1356` -> 1397 capture, 1400 `RecordedMesh`, 1416 t=0 transform | pose + asset + component transform | VISIBLE (same world transform: identity attach) | P3 |
| 12 | `TheatreGenAnimBaker.cpp:1410` (new) | `ProbeVisibleRetarget` at record step 0, log only | both | **P2 (done)** |
| 13 | `TheatreGenAnimBaker.cpp:1419-1427` AnimClass / ABP log | the ABP | SIM | none |
| 14 | `TheatreGenAnimBaker.cpp:~1942` `SetForcedLOD(1)` | sim LOD | SIM. `SetupDualRig` already forces LOD 0 on both meshes | none |
| 15 | baker root CSV `Driver->GetFeetLocation()` (:1384), P0b `CheckStopMarkHeights` (:1686) | driver feet + stage trace | n/a (mesh-independent) | none |
| 16 | `TheatreGenAnimReadbackSpike.cpp:770-775` | calibration source, same resolution as row 9 | VISIBLE | P3 |
| 17 | `TheatreGenAnimReadbackSpike.cpp:857-859` `OnSpawned` | `SetForcedLOD` | SIM | none |
| 18 | `TheatreGenAnimReadbackSpike.cpp:864-877` `OnSample` | capture, `RecordedMesh`, first-sample transform (+ new step-0 probe, :871) | VISIBLE | P3 (the probe is P2) |
| 19 | `TheatreGenAnimReadbackSpike.cpp:436-441` | refuses when `RecordedMesh` != `Calibration.SourceMesh` | follows rows 16 + 18. Both must switch together | P3 |
| 20 | `TheatreGenAnimCacheWriter.cpp` `Calibrate` / `WriteCache` | the meshes and frames it is handed | mesh-agnostic. The `BONE COVERAGE` line is the tell for which mesh was captured | none |
| 21 | `TheatreShotSimCommon.cpp:124-133` solver fingerprint `mesh=` / `abp=` | the CDO's SkelComp asset and anim class | today: SIM. **Consequence in P2:** the lead's BP edit changes `mesh=` from SKM_Manny to SKM_UEFN_Mannequin, so **every take goes SOLVER_DRIFT at P2, not P3.** No code change (as instructed); P3 adds the rig identity | P3 |
| 22 | `TimelineObjects/TheatreGenAnimTake.cpp:514-516` | the CDO driver only | n/a | none |
| 23 | `TheatreGenAnimBakeSpike.cpp:249, 262, 733-735, 753, 1226` | ABP state / logs | SIM (spike) | none |
| 24 | `TheatreNavGroup.cpp:1893-1903` | `MakeCharacter` + the "spawned mesh=… anim=…" report | SIM (the report names the sim mesh; adding the visible mesh is optional) | none |
| 25 | `TheatreNavDrive.cpp:586` | `MakeCharacter` | SIM | none |
| 26 | `TheatreNavDriverComponent.cpp:669` ground probe `AddIgnoredActor(GetOwner())` | n/a | both meshes ignored (owner). `VisibleManny` is also NoCollision | none |
| 27 | `TheatreGround.cpp:23` | hit-actor class (pawn = not ground) | mesh-agnostic | none |
| 28 | `TheatreGenAnimBakeCommon.cpp:89`, `TheatreNavGroup.cpp:2187`, `TheatreNavGeometry.cpp:888` | stage `/chr/` components (prim-attributed) | n/a (stage). Proxy components have no prim | none |
| 29 | `TheatreGenAnimConsole.cpp:327-333` | the stage character's root bone | n/a (stage) | none |
| 30 | `TheatreEditor/TheatreOutliner.cpp:444` | USD actors | n/a | none |
| 31 | `TheatreWaypointEditor/TheatreWaypointGhost.cpp:55-80` | copies EVERY mesh component of the source actor, in its ref pose | n/a today (the source is a USD/ATheatreActor). **If ever pointed at a proxy it ghosts BOTH meshes**, including the hidden sim mesh | none (flag) |
| 32 | `Actors/TheatreActor.cpp:131-155` | ATheatreActor, a single mesh | n/a | none |
| 33 | `TheatreMontageSpike.cpp` (`MeasureMesh`, `BuildDualRig`, the P7 capture, the warp adapter `GetMesh`, the bench attach) | see the spike follow-ups below | SIM for warp/RM; VISIBLE for measurements | after P4 |
| 34 | camera-focus / skel-aware queries, PiP, Take UI, GenAnim editor, TheatreRender, camera console | none of them touches the proxy's skeletal mesh (the queries are Python on the USD stage) | n/a | none |
| 35 | MMI / ragdoll | no C++ exists yet | SP2: physics on the SIM mesh (GASP ragdolls UEFN; the visible mesh follows the retarget). UNVERIFIED | SP2 |

**Counts:**
- SIM: 13 rows (1, 2, 4-7, 13, 14, 17, 23-25, + the SIM half of 3). 1 changed (the predictor).
- VISIBLE: 7 (8, 9, 11, 16, 18, 19, + the capture half of 21's successor). All P3.
- Fingerprint: 1 (21, P3).
- n/a: 12.
- New P2 plumbing: 3 (3, 4, 12).

## Between P2 (the BP edit) and P3 — what breaks

- **The bake captures the UEFN sim mesh onto the 161-joint Manny stage skeleton.**
  - Calibrate maps by name against the CDO's mesh (now UEFN). Two outcomes, and I can't say which without a run:
    - it passes, writes UEFN proportions, and leaves the Manny-only joints at USD rest ("REST PROPORTIONS DIFFER", fewer
      `mapped` in BONE COVERAGE): silently degraded;
    - it refuses (rest rotations fail the 95%-within-1 deg convention gate).
  - Neither crashes. **Don't treat a P2-window bake as a baseline.**
- SOLVER_DRIFT on every take (row 21).
- Spike `rig=direct` on the new BP measures the sim mesh (below).

## Spike follow-ups (TheatreMontageSpike.cpp, after P4 lands)

1. `MeasureMesh`: `bDualRig ? G.Vis : Actor->GetVisibleMesh()`. Every "the character" line (pelvis/feet/hands, S1V-P2,
   S1-P3 seat, the P7 capture) currently reads the SIM mesh under `rig=direct` on the new BP.
2. `BuildDualRig`: REFUSE when `Actor->HasDualRig()` (it would add a second Manny on top of `VisibleManny`).
3. The bench attach fix (`bBenchAttach`) and the `rig=dual`-only branches should key on "the sim mesh has the warp bone /
   the proxy is dual", not on `G.Cfg.bDualRig`.
4. Replace `ProbeDualRig` with `Actor->ProbeVisibleRetarget(RL)` (keep the abort on false).
5. The P7 calibration check (`CalSource != Manny`) must read the visible asset.
6. Then delete `rig=dual` (doc 77 §P2 verify).
