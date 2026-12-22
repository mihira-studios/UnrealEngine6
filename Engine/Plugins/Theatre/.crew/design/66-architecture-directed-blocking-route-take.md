# 66 — Architecture: directed blocking (beats, leg events, moments, sockets, groups) on one Route take

Status: **DRAFT, UNREVIEWED — design only.** Architect, 2026-10-06, TIER=hard. No code, config, content or
theatre_py file was touched (lead, 2026-10-06: *"hand it to the architect for just design, no code changes please"*).

Input: doc 65 (brief). Builds on 51 (GenAnim brief + rulings D1–D21), 53 (GenAnim architecture, as built), 52
(Waypoint research), 54/55 (GenAnim out-of-uasset, Phase F), 64 (shot-simulation brief + rulings R1–R7).
Companion docs: ADRs **67** (place-with-slots), **68** (moment storage), **69** (marks/beats/leg events),
**70** (Route take data model + camera channels); **71** spike plan; **72** `build_camera_move` change spec.

**Revision 2 (2026-10-06): folds in doc 73 (lead rulings, round 5).** Where this doc and 73 conflicted, 73 won.
Citations "RULED 73-An" are the lead's; "73-An (CLAUDE, accepted)" are Claude proposals the lead accepted;
"73-A7 Q4" was later RULED by the lead (depend, not join; 73 round 6).

**Revision 3 (2026-10-07): folds in doc 74 (the lead's UI-shell rulings B1–B6).** New §9A (the Blocking mode shell:
mode, tray, the reused timeline bar and its seam, camera-in-cast, viewport picking). 74 supersedes the floating-card
placement only; the CONTENT of the cards is unchanged, so "card" elsewhere in 66 and in ADRs 67–72 now reads "the
content of a tray tab" (actor tab = the old Route card, Scene tab = the old N1b scene card). Docs 67–72 were NOT
edited for this. Cited line numbers in §9A were read on 2026-10-07; 74's own source claims are checked in §9A.1,
including four small inaccuracies in its description of the camera console's bar.

**Revision 4 (2026-10-08): folds the ratified amendments of ADRs 67-70 (R67-1, R67-2, R68-1, R68-2, R69-1, R69-2, C69-1, R70-1, C70-1). Where this doc and an ADR amendment conflict, the amendment wins.** ADRs 67-70 were ratified by the lead on 2026-10-07 with those amendments. Each is marked "(R..)" where folded. **Verified contradiction, recorded not papered over (§4.1):** R67-2/R69-2/R70-1 assume a Theatre rename path; none exists today.

**Provenance.** "RULED 65-Rn" / "RULED 64-Rn" / "D-n (51)" cite the lead. Everything else is an **Architect
proposal**. Nothing here promotes a proposal to a ruling. Claims I verified carry `file:line`; claims I could not
verify are marked **UNVERIFIED**.

---

## 0. Doc 65 claims that are wrong or incomplete (evidence first — read before the design)

| # | Doc 65 says | Source says | Consequence for the design |
|---|---|---|---|
| E1 | Paired interactions: shove, tackle, takedown "each A/V × F/B/L/R × **stand/walk/run**" | **Shove = stand only** (`Interactions/Shoves/PSIA_M_relaxed_ragdoll_shove_stand_{F,B,L,R}` + `AM_..._shove_stand_{F,B,L,R}_{A,V}`). **Tackle = run only**: the montages are `AM_M_relaxed_ragdoll_tackle_run_{F,B,L,R}_{L,R}foot_{A,V}` although the PSIA assets are misnamed `..._tackle_stand_...`. **Takedown = stand/walk/run × F/B/L/R** (`Interactions/Takedowns/AM_M_relaxed_takedown_{stand,walk,run}_{F,B,L,R}_{A,V}`). | A director cannot walk into a shove (attacker must stop first) and cannot tackle from a walk. Provider availability (§8) must encode the gait column per kind; the card shows these as disabled-with-reason, not hidden. |
| E2 | Ragdoll notify casts to `SandboxCharacter_Mover_Ragdoll` | **Confirmed** from the asset's name table (`Blueprints/AnimNotifies/BP_AnimNotify_TriggerRagdoll.uasset`: `K2Node_DynamicCast_AsSandbox_Character_Mover_Ragdoll`, `TriggerRagdoll`, plus pins `Stop Active Montages`, `Montage Blend Out`, `Ragdoll Injury State`). **Not in doc 65:** the tackle-A montage also imports `BP_NotifyState_OverrideCapsuleCollision` and `BP_NotifyState_OverrideMovementMode` (name table of `AM_M_relaxed_ragdoll_tackle_run_F_Lfoot_A.uasset`) and `RootMotionModifier_SkewWarp` via `BP_NotifyState_MMI_MotionWarping`. | Two more notifies that are almost certainly Mover-coupled (UNVERIFIED cast targets) silently no-op on `ATheatreCharacterProxy` (an `APawn`, `TheatreCharacterProxy.h:53`). Spike S1/S3 (doc 71) must log every notify state's begin/end on our pawn. Design consequence: Theatre **reads trigger times from the montage notify tracks and acts itself** (§7.3); it never depends on a GASP notify executing. |
| E3 | "A group mark … reuses the BUILT formation pathing" | The formation pass is `BuildFormationPaths` in the **live group drive** (`TheatreNavGroup.cpp:2921`), off by default (`Theatre.Nav.Group.Formation` = 0, `:2359-2360`), rebuilds every route from a **centroid reference**, and **refuses when any agent carries an authored via mark** (`:2945-2968`). D11(b) (51) also bars group-drive pacing from the baker. | Group marks cannot reuse the pass. What is reusable is the station/offset arithmetic only. Design: a group mark is a **place with N slots** (ADR 67); each member solves its own leg to its own slot, inside its island (§6). No centroid rebuild. |
| E4 | `build_camera_move` orientation is "**singular** when aiming straight up or down" | Not singular: `ue_cam_quat_from_lookat` (`theatre_py/python/utils/usd_conversion_utils.py:267-290`) substitutes world +X/+Y when `|up × forward| < 1e-6` and always returns a defined quaternion. The real defect is **discontinuity**: the image rolls up to 180° in one frame when the aim crosses (or touches) the vertical, and the substitute axis is arbitrary. | Doc 72 specifies a continuity rule, not a singularity guard. |
| E5 | The stale-sublayer eviction is shared by "three take types" | Two C++ call paths reach `remove_camera_take_sublayer`: `UTheatreStatics::UnloadAnimationFromLayer` camera branch (`TheatreStatics.cpp:494`, called from `TheatreAnimTake.cpp:200,241`) and `UTheatreWaypointTake::EvictTakeSublayer` (`TheatreWaypointTake.cpp:1007`). The controller camera take uses `ActivateTake`/`DeactivateTake` instead (`TheatreCameraTake.cpp:632-634`). | Conclusion unchanged: it survives the Waypoint deletion because `UTheatreAnimTake` needs it, and the Route Prop body reuses it (§10). Side note: `remove_camera_take_sublayer.py:40` imports `pxr` at module level, against the lazy-pxr rule in CLAUDE.md. |
| E6 | Doc 65 "Carried, still in force: doc 64 … R2" | 64-R2 says the per-shot result is fingerprinted over **every** input and **any** change re-sims the **shot**. 65-R4 (later) says actors outside a moment/group keep **D11 isolation** and an edit re-sims **its island only** (65 key decision 5). These cannot both hold. | **RESOLVED (73-A7):** 65-R4 overrides 64-R2. An edit re-sims its island only; 64-R2's per-actor authoring + derived result stands. |
| E7 | — (not in 65) | `TheatreCharacterProxy.h:24-26` says the Waypoint take spawns an `ATheatreActor` via `MakeCharacter` (`TheatreWaypointTake.cpp:165`). It no longer does: no `MakeCharacter`/spawn exists in `TheatreWaypointTake.cpp` today. `TheatreNavDrive.cpp:475,491` cite stale Waypoint line numbers. | Waypoint is purely kinematic now — the deletion has no character-path dependency. Fix the stale comments when the file is deleted. |
| E8 | — (not in 65) | Doc 65 lists GenAnim as superseded but never says whether **GenAnim takes exist on live shows**. R9 rules only on Waypoint takes. GenAnim takes are real files (`_genanim.usda`, D19 name FINAL; e.g. `genAnim_ab484029` in doc 55 §7.1). | **RESOLVED (RULED 73-A3):** none on live shows; GenAnim takes are deleted with Waypoint takes — no migration, no compatibility layer. The Route take is greenfield. |
| E9 | (doc 73-A2, verified here) the drop at the start / rise at the stop | Mark handles are `QueryOnly` + `ECR_Ignore` (`TheatreGenAnimMarkHandle.cpp:36-37`), but the driver's ground probe is `LineTraceSingleByObjectType` (`TheatreNavDriverComponent.cpp:676`), which ignores channel responses; its ignore list is only the owner + characters (`:655-664`). Read from source, not yet observed running. | §7.5: the probe accepts only stage geometry; handles become NoCollision; bake regression check on root height. |

---

## 1. The design on one screen

```
AUTHORING (tray / viewport / agent)            USD (source of truth, D2/D17 pattern)                     SOLVE + BAKE (C++)                    ACTIVATION (existing paths, by Body)
┌────────────────────────────────┐ dispatch  ┌──────────────────────────────────────────────┐  snapshot ┌──────────────────────────────┐  ┌────────────────────────────────────────┐
│ Tray: actor tab (per take)     │──atomics─▶│ per-prim ROUTE FILE                          │──────────▶│ derive islands (union-find   │  │ Character → SkelAnimation cache,       │
│  marks / beats / leg events    │           │  {shot}/takes/{slot}/{seq}_{shot}_{slot}_    │           │  over moments + groups)      │  │   lay payload (D8, load_skel_anim_…)   │
│ Tray: Scene tab N1b (moments)  │           │  route.usda   takes, marks, beats, events,   │           │ one UTheatreShotSimSession   │─▶│ Prop → xform take file, lay sublayer 0 │
│ Partner ribbon N1c             │           │  camera channels, bake record                │           │  per island, fixed step      │  │   (save_animation + eviction trail)    │
│ Viewport: right-click socket,  │           │ per-shot DIRECTION FILE                      │           │  fps×3, [first−pre,last+post]│  │ Camera → camera take (post-sim pass,   │
│  drag-to-meet, "Moment here",  │           │  {shot}/takes/_direction/{seq}_{shot}_       │           │  drivers: Character (path /  │  │   author_camera_move_take +            │
│  "Interact with…"              │           │  direction.usda  places, moments, groups,    │           │  standing / montage / ragdoll│  │   AdoptCameraTake)                     │
│ Agent: theatre_dispatch (UE)   │           │  (authored only; bakes: derived sibling, R68-1)│           │  / reclaim), Kinematic       │  │ Island coherence: DERIVED from         │
└────────────────────────────────┘           │ EDITS: one arc per file, in memory (D19)     │           │ recorders observe only       │  │   per-take bake:islandBakeId           │
                                             └──────────────────────────────────────────────┘           └──────────────────────────────┘  └────────────────────────────────────────┘
                                                                                                         Camera Route takes solve AFTER the sim (RULED 64-R1), against baked trajectories.
```

Five load-bearing choices (each defended below):
1. **Two file kinds**: per-prim **route file** (one writer per actor, generalises the GenAnim file, D17) and a
   per-shot **direction file** for everything AUTHORED that belongs to no single actor (places, moments, groups) — ADR 68.
   (R68-1) Island bake records are DERIVED data and live in a third kind, a sibling **bakes file** keyed per layout
   version, written only by the bake; deleting it loses nothing authored, everything just goes STALE.
2. **One "place with slots" shape** for sit sockets, moment spots and group marks; occupancy lives with whoever
   references the place, never on the place — ADR 67.
3. **Islands are derived** (union-find over moment participants and group members), never authored
   (RULED 65-R4); each island bakes on one clock; non-island takes are single-node islands = today's baker (D11).
4. **No new activation machinery**: each Body reuses the activation path it already has; an island's coherence is
   *derived* from per-take bake ids (answers 64-Q4).
5. **Theatre drives every transition itself** (montage yield/reclaim, ragdoll start, get-up) from data it reads
   off the content; GASP notifies that cast to Mover classes are never relied on (E2). Moments themselves are
   **pure Motion Matched Interactions in v1** (RULED 73-A5): MMI picks the pair variant and alignment, Theatre
   gates *when* and handles every fall/get-up.
6. **Authored moments store intent only** (73-A5 door rule, CLAUDE): what MMI chose lives only in the island
   bake record, so a later move to hybrid/directed is a solver change, not a data migration.

---

## 2. Scope and non-scope

In: modules and boundaries; data flow; Route take data model; beats, leg events, moments, groups, places;
island derivation, clock, staleness, activation (64-Q4); content providers; socket validation data; Waypoint
deletion plan + day-one checklist; agent-surface outline. Out (per 65 non-goals): node graph, generative motion,
lipsync, physics beyond R8, vehicle dynamics, props on navmesh, director prompt, non-Manny skeletons. The solver's
internals and Slate layout are only specified to the contract level.

---

## 3. Modules and boundaries

| Module | Changes | Owns |
|---|---|---|
| `Theatre` (core) | **New** `UTheatreRouteTake` projection (generalises `UTheatreGenAnimTake`, same Transient GUID-keyed holder pattern as `UTheatreShots::GenAnimTakes`, `TheatreShots.h:71`); `ETheatreTakeType::RouteTake` **appended** (serialized enum, `TheatreTakeBase.h:20-30`). **New** `UTheatreShotSimSession` (editor subsystem) **lifted out of** `UTheatreGenAnimBaker` (`TheatreGenAnimBaker.h:59`): `FFixedStepClock` (`TheatreGenAnimBaker.cpp:328,1110`), pre-roll, step/sample alignment assert (`:1504-1510`), off-dt abort (`:1480-1486`), cancel bindings, ticker-deferred abort, commit guard (`:342`). **New** drivers: `FRouteCharacterSim` (wraps today's proxy + `UTheatreNavDriverComponent` + `UTheatrePathFollowingComponent`), `FRouteKinematicSim` (props; `FTheatreWaypointCurve` renamed `FTheatreRouteCurve`). **New** `FMomentExecutor` (MMI gate + bake-record writer of what MMI chose), `FTheatreRootMotionYield` (montage hand-off, gated by S1), `FTheatreRagdollCapture` (gated by S2), `UTheatreRouteWarpAdapter : UMotionWarpingBaseAdapter` (`MotionWarpingAdapter.h:16,53`) for beats/leg events, `FRouteCameraSolver` (post-sim, pure evaluation, composites the operator layer). **Changed**: `UTheatreNavDriverComponent` ground probe → stage-geometry-only (§7.5). **Deleted**: `UTheatreGenAnimTake` and the GenAnim schema handlers once Route reaches parity (RULED 73-A3). | Simulation, bake, activation calls, projection. |
| `TheatreGenAnimEditor` → **renamed `TheatreRouteEditor`** (two-way) | Blocking tray (generalises `STheatreGenAnimCard`, turned sideways into a docked tray, RULED 74-B2), mark/beat rows, handles (`TheatreGenAnimMarkHandle`), path/ghost components, **new**: the Blocking mode state + cast (§9A.2–9A.3), socket placement (right-click), drag-to-meet, "Moment here", "Interact with…", Scene tab (N1b), N1c partner ribbon (inside the moment chip), provider-availability menus, in-mode picking (§9A.6). **Depends on** `TheatreCameraConsole` for the shared timeline bar (§9A.4, new dependency). | All Slate + viewport authoring. Every gesture dispatches one atomic on commit (doc 53 §4.1 rule: never per mouse-move). |
| `TheatreCameraConsole` | **Changed (U1, behaviour-preserving):** `SCameraConsoleTimelineBar` + `SCameraTimelineScrubLane` + `SCameraConsoleTakeClipLane` move from `Private/` to `Public/`, exported, and are parameterised (§9A.4). Camera Console becomes the bar's first consumer with the arguments it hard-codes today. Camera mode itself is otherwise unchanged (RULED 74-B5). | The bar widgets. |
| `TheatreEditor` | **Changed:** `TickConsoleVisibilityCoordination` (`TheatreEditor.cpp:1018-1064`) generalised into a shell-mode coordinator (normal ↔ Blocking, and Camera as today) with snapshot/restore (§9A.2). No user-facing mode switch (Q14 ruled). | Dock open/closed state across modes. |
| `TheatreTimeline` | `STimelineGenAnimSection` → Route section on the main Shot Timeline (Layout mode). **No** separate moment/beat/lanes read view: moment spans and beat segments are drawn by the shared bar in Blocking mode (74: Claude proposal "accepted with the boards"; replaces the separate lanes/sync view, "board E"). The main Shot Timeline dock is closed while Blocking mode is active (§9A.2). | Display only. |
| `TheatreWaypointEditor` | **Deleted** (§10). GenAnim editor already holds copy-adapted handles, path component and placement input (`TheatreGenAnimMarkHandle.h:15`, `TheatreGenAnimPathComponent.h:53`, `TheatreGenAnimEditorSubsystem.cpp:43-44`). | — |
| `theatre_py` | GenAnim handlers (`animlib/*gen_anim*`, `querylib/*gen_anim*`, `stagelib/ensure_gen_anim_arcs.py`) deleted after parity (73-A3). **New** `animlib/_route.py` (core; reuses `_gen_anim.py`'s proven guard/save code by moving it, not by keeping its schema), `stagelib/_direction.py` (authored direction file + the R68-1 derived bakes-file writer), `stagelib/_route_paths.py` (slot key per R70-1, route/direction/bakes paths), a non-dispatchable stored-prim-path prefix-rewrite helper (§4.1; unwired, Q17); dispatchable atomics §11; `querylib` reads incl. derived islands. | Every USD write, both hashes' Python half, validation. |
| `Content/Direction/` (plugin) | **New** data: `direction_kinds.json` (beat/event/moment kinds, roles, providers) + `profiles/*.json` (measured: sit, traversal, paired spacing). | Single source for C++ and Python (the `kit.json` pattern). |
| `TheatreLocomotion` content | **No edits in v1.** Theatre never relies on GASP Mover-cast notifies (E2). If S1/S3 show the ABP lacks a usable montage slot, a Theatre-owned ABP variant is a spike outcome, not a pre-decision. | — |

Dependency direction: `TheatreRouteEditor` → `Theatre`, `TheatreTimeline` → `Theatre` as before; **new** `TheatreRouteEditor` → `TheatreCameraConsole` (legal: the console depends on neither `TheatreRouteEditor` nor `TheatreTimeline`; `TheatreTimeline` already depends on the console, `TheatreTimeline.Build.cs:35`). The rule that the console must never depend on `TheatreTimeline` (it would be a cycle) is unchanged.

---

## 4. USD layout (decided in ADRs 67–70; summarised)

```
EDITS ..._lay_{ver}_edits.usda — arcs only, authored IN MEMORY, ride the artist's save, re-added by the loader (D19 pattern)
/world/{scope}/takes                       def Scope   (never `over` — doc 53 §4.3, V30)
  {slotKey}                                def (prepend references = @../../../takes/{slotKey}/{seq}_{shot}_{slotKey}_route.usda@)
                                           (R70-1) slotKey = sanitised leaf name + "_" + first 8 hex of a hash of the prim's
                                           FULL path AT CREATION (e.g. bench_3fa91c02); fixed at create_route_take, never changed
  _direction                               def (prepend references = @../../../takes/_direction/{seq}_{shot}_direction.usda@)

ROUTE FILE (one per prim per shot; defaultPrim /{slotKey}; sole writer: route atomics; saved on write unless the
            atomic is called with save=False — RULED 73-A4)
/{slotKey}                    def Scope   string theatre:route:primPath  (validated like characterPath, doc 53 §4.2)
                                          (R70-1) primPath is the SINGLE SOURCE OF TRUTH for which prim the take drives; the
                                          file, its directory and the edits arc are named by slotKey and never renamed.
                                          One prim = at most one slotKey (create reuses by primPath); two slots claiming one
                                          primPath = loud DUPLICATE_SLOT. The old "leaf == slot dir == arc name" load check
                                          and the same-leaf-name refusal are REMOVED; on load validate that primPath resolves
                                          to a valid prim of the recorded body (ORPHANED / BODY_CHANGED otherwise).
  rt_<8hex>                   def         takeType "TheatreRouteTake", schemaVersion, takeId, displayName, body (assertion),
                                          markOrder, nextSerial, bake:* record (incl. R68-2 sourceShot + simStart/simEnd).
                                          Orientation is PER LEG on the destination mark (orient faceTravel|fixed, faceOffset
                                          quatd; ADR 69/70 per 73-A8) — there is NO per-take autoOrient/orientOffset any more.
    m001 … mNNN               def         position, heightMode, [leg INTO mark] legPath/travel/gait|ease/orient/faceOffset,
                                          [prop/cam] hold, [last mark] endBehavior stop|walkOn, placeRef/placeSlot,
                                          beatOrder, eventOrder, [camera] aim/roll/focal/focus channels
    operator/ol_<8hex>         def         [camera] operator layer: recorded offset channels keyed to the take (ADR 70)
      b001 …                  def         one beat (kind, duration, elastic, untilShotEnd, params, momentRef, placeRef)
      e001 …                  def         one leg event on the leg INTO this mark. AUTHORED (R69-1): kind, obstaclePath, optional
                                          provider/variant pin, optional director pin (theatre:route:event:pinned = true plus
                                          crossPoint/crossDirection). Unpinned (default): crossPoint/crossDirection are PLAN
                                          OUTPUTS recorded in the plan/bake, not in this file. If the leg stops crossing
                                          obstaclePath after an edit the event is INVALID with the reason; tray offers
                                          "remove" or "keep and re-route through the obstacle"; never kept at a stale point.
                                          (R69-2) beat target (prim-path form) is a stored prim-path string too, see §4.1.

DIRECTION FILE (one per shot; defaultPrim /_direction; same save policy)
/_direction                   def Scope   schemaVersion
  places/pl_<8hex>            def         kind sit|spot|groupMark, placeId, anchorPath, translate, facing; s0…sN slots
                                          (R67-1) sit: translate = the authored CLICK point; the seat height is NOT stored but
                                          re-found at plan time and at placement by a short vertical probe against the anchor
                                          prim only, within ±window (window from sit.json, proposal: the profile's warp
                                          tolerance). No anchor surface in the window = INVALID ("no seat surface under S1").
                                          spot/groupMark snap to ground/navmesh as the solver already does; no anchor probe.
  moments/mo_<8hex>           def         INTENT only: kind, momentId, placeRef, preferred direction/entry; p0…pN
                                          participants (role, slot); x001… exchanges. Nothing MMI-specific (73-A5).
  groups/gr_<8hex>            def         name, groupId; members
  (no bakes/ scope any more — R68-1)

BAKES FILE (DERIVED; R68-1; one per shot PER LAYOUT VERSION; written only by the bake; never composed for playback)
  {shot}/takes/_direction/bakes/{layoutVersion}/{seq}_{shot}_direction_bakes.usda        (Architect proposal path, per R68-1)
/_bakes                       def Scope   schemaVersion
  ib_<8hex>                   def         island bake record: islandId, islandHash, members, artifacts, solverFingerprint,
                                          sourceShot, simStart, simEnd (R68-2: the sim time range and the SOURCE SHOT, so a
                                          split shot can reference a window of the source bake with a time offset),
                                          per moment mm_* child: MMI-chosen asset/variant, alignment, start/end times
  Read by the tray card/bar and the activation path via Sdf; NOT referenced into the stage (Architect proposal, §4.1).

CACHES / ARTIFACTS (immutable, versioned; doc 53 §5 pattern)
  Character: {shot}/takes/{slotKey}/route_<8hex>/route_<8hex>_vNNN/…usdc   payloaded on lay (D8)
  Prop/Camera: save_animation's {shot}/takes/{prim}/route/route_vNNN/…  sublayered on lay index 0
```

Typeless prims + namespaced attributes, for doc 53 §2's reason (two USD runtimes; schema fallbacks would make
`Get()` differ between them). `/world/{scope}/takes` stays hidden in the outliner (D16(9)).

### 4.1 Amendment-driven rules (R67-2 / R69-2 / R70-1 / R68-1 / R68-2) and the verified rename contradiction

**Stored prim-path strings (R69-2, generalising R67-2).** The strings that name a stage prim are:
`theatre:place:anchorPath` (ADR 67), `theatre:route:event:obstaclePath`, `theatre:route:beat:target` (prim-path form),
moment participant `primPath` and group member `primPath` (ADR 68), and the take's own link `theatre:route:primPath`.
Ratified rule: the structural rename atomic prefix-rewrites every one of them across the shot's route files and
direction file, in the same undo step, honouring the `save` flag (73-A4); ORPHANED / LINK_BROKEN remain the loud
safety nets for deletions and for renames done outside Theatre. (R70-1: `primPath` unresolved on load =
ORPHANED / BODY_CHANGED.) Design consequence: the rewrite is ONE non-dispatchable helper
(`theatre_py` core module, "prefix-rewrite every stored prim-path string", unit-testable on its own), callable by a
rename atomic; it is not duplicated per field.

**VERIFIED CONTRADICTION — there is no rename path today.** `Source/TheatreUsdOutlinerViewModels/Private/TheatreUsdStageSync.cpp:472-476`
logs "Theatre VM: RequestRename is disabled — no 'rename_prim' atomic exists in theatre_py (RISK-4)";
`TheatreUsdStageSync.h:27` says the same; `TheatreVmStructuralOps.cpp:32-33,437` repeat it; no `rename_prim` /
`move_prim` module exists in `theatre_py` (grep-verified 2026-10-08). So R67-2 / R69-2 / R70-1's "the rename path keeps
it current" has nothing to hook into in v1. What this doc commits to, and no more: the helper is designed (above) and
built unwired; **until a rename atomic exists EVERY rename is "outside Theatre"**, i.e. it lands loudly as ORPHANED
(places), LINK_BROKEN (moment/group links, leg-event obstacle, beat target) or the R70-1 primPath-unresolved state
(takes). Nothing is silently kept. Whether building `rename_prim` is in this track's scope is **open question Q17 (§14)**;
it is not resolved here.

**Bakes file: referenced vs Sdf-only (R68-1 asked the architect to decide). Architect proposal: Sdf-only, NOT
referenced into the stage.** Reason: nothing composes it for playback, and a referenced arc would put derived data in
the edits layer's composition (shadow-guard and save-ordering surface for zero benefit); the card and the activation
path read it directly with Sdf, the same way they read bake records today. Two-way door.

**Split-shot constraints (R68-2, ratified; per-shot scope stands for v1).** (1) Bake once, distribute windows: artifacts
record sim range and SOURCE SHOT. (2) `momentId` / `placeId` / `takeId` GUIDs are never regenerated by a split.
(3) One authoring home per performance. (4) Splitting into an existing shot needs an explicit merge/replace, never a
silent overwrite. Lead context: on coverage across shots, "short answer: yes"; near term "we will build a feature to
split shots". The split feature itself is not designed here.

---

## 5. Data flow — authoring to activation

| Step | Who | What | Rule |
|---|---|---|---|
| 1 Author | tray / viewport / agent | One atomic per committed gesture (§11). Viewport previews in C++ during a drag; dispatch on mouse-up only. | Writes ONLY the route file(s) / direction file (authoring; the bake alone writes the bakes file, R68-1) via Sdf on file-local specs; never the edit target (doc 53 §4.1 HARD RULE, extended to both file kinds). Each atomic saves unless called with `save=False` (RULED 73-A4); bulk operations pass `save=False` and end with one explicit save — safe because layers are pinned per process (`utils/layer_registry.py`). |
| 2 Guard | every reader/writer | `assert_no_shadow` over every arc (`_gen_anim.py:433-463` pattern) incl. `_direction`; ORPHANED / BODY_CHANGED / LINK_BROKEN checks. | Loud states, never silent picks. |
| 3 Project | C++ `RefreshProjection` | Rebuild `UTheatreRouteTake`s + a derived island table from `querylib.get_shot_direction` (one call, §11). | USD wins over any UObject state (D2). |
| 4 Derive islands | Python (`querylib`), mirrored read-only in C++ | Union-find (§6.1). | Never authored (RULED 65-R4). |
| 5 Snapshot | session | One query returns every member's marks/beats/events, the island's moments/groups/places (resolved to UE world), and `inputHash` + `islandHash`. | No TOCTOU: the hashes recorded are the snapshot's (doc 53 §8.1). |
| 6 Plan | session (C++) | Per member: route solve (existing `TheatreGenAnimSolver` for Character navmesh legs; `FTheatreRouteCurve` for direct legs), beat schedule, moment precedence graph + **static deadlock check** (§6.4). | Infeasible → warn and solve (D4), except deadlock → refuse. |
| 7 Simulate | session | One fixed-step clock per island over `[first − 5 s, max(last + 5 s, settle)]`, hard cap `last + 15 s` (RULED 73-A1; §6.2), dt = 1/(fps·3) (D16(11)). Drivers step; moments gate on arrival, then MMI runs; recorders observe. | Recorders never drive (64 proposed shape). |
| 8 Write | session | Per member artifact by Body; island bake record (incl. every MMI choice, sourceShot + sim range per R68-2) into the DERIVED bakes file (R68-1, §4; the authored direction file is never touched by a bake); per-take bake record into each route file; root-height regression check results (§7.5) as warnings. | Order: artifacts → island record → take records → activation; an interrupted write leaves a detectable PARTIAL/STALE state, never a fresh-looking lie. |
| 9 Activate | session | By Body, existing paths (§6.5). | Coherence is derived, not stored. |
| 10 Camera pass | `FRouteCameraSolver` | After all islands a camera targets are FRESH: evaluate channels against baked trajectories, add the operator layer's offsets (ADR 70) → per-frame samples → `animlib.author_camera_move_take` (prefix `route`) → `UTheatreCameraTakeLibrary::AdoptCameraTake`. | RULED 64-R1: camera outside the sim. A camera never couples into an island. |

---

## 6. Islands, clock, staleness, activation (answers 64-Q4)

### 6.1 Derivation (Architect proposal, implements RULED 65-R4)
- Nodes: Route takes in the shot. Edges: every pair of takes listed as participants of one moment; every pair of
  members of one group. Nothing else joins an island.
- Island = connected component. A take with no edge is a **single-node island** and bakes exactly as today's
  `UTheatreGenAnimBaker` does (D11 preserved by construction).
- `islandId = sha256(sorted member takeIds)`. A membership change therefore yields a new id, and every old bake
  record stops matching (visible STALE, not silent reuse).
- **Dependent edges** (one-way: solved after, staled by, never co-simulated with the target) — three kinds:
  camera aim/focus target (RULED 64-R1); **prop look-at target** (73-A7 Q4: Claude accepted the architect's
  recommendation, *not ruled by the lead*; this narrows the literal 65-R4 text — flag it if contested); **sitter on
  a socket anchored to a Route-take prop** (73-A6, CLAUDE accepted; the prop is solved first — props bake
  instantly).
- Dependency order is a DAG over islands; a cycle (prop P looks at actor A while A sits on a socket on P) is refused
  at plan time with both edges named.

### 6.2 Clock
One `UTheatreShotSimSession` per island, sequential (FApp's fixed step is process-global — `TheatreGenAnimBaker.h:8`).
"Bake shot" = bake every non-FRESH island in dependency order (dependents last). Determinism diagnostic (D12/D14)
runs per island on the root trajectory of **every** member, excluding ragdoll windows (R8 accepts variance there).

**Range (RULED 73-A1):** `[first − 5 s, max(last + 5 s, settle)]`.
- **Settle** (73-A1, CLAUDE accepted): every island member below the settle speed (existing 0.5 cm/s for 0.5 s,
  `TheatreGenAnimBaker.cpp:108-109`) **and** no montage, ragdoll or get-up active.
- **Hard cap `last + 15 s`**: reaching it ends the sim, keeps the samples, and writes a warning on every member
  take (an idle loop can never run forever). Not an abort.
- **Doc 64 Q1 resolved** (73-A1, CLAUDE accepted) as a property of the **last mark**: `endBehavior = stop`
  (arrives on the authored timing; post-roll is idle) or `walkOn` (the last mark is a pass-through; the post-roll
  keeps walking along the last heading until the range ends). ADR 69.
- Start (RULED 64-R6, re-confirmed by 73-A1): the start mark is the position at `first`; the run-up is solved in
  the pre-roll and the card reports when it had to be shortened.
- **`untilShotEnd` (C69-1)** means "through the end of the SIM range", INCLUDING the post-roll (73-A1), so a seated or
  idle final beat never pops during the post-roll. Name unchanged.
- The extended range is stored in the artifacts (with the source shot, R68-2); value-clip windows must keep it invisible to neighbouring shots
  (doc 64 risk) — a Phase B verification item.

### 6.3 Staleness (Architect proposal)

| Fingerprint | Computed by | Inputs | Mismatch ⇒ |
|---|---|---|---|
| per-take `inputHash` | Python only | doc 53 §8.2 recipe generalised: body, marks, beats, leg events, camera channels, resolved place data incl. **anchor rigid world xform at shot start**, prim world xform, skel joints digest, stage metadata, shot start | take STALE |
| `islandHash` | Python only | sorted member `inputHash`es + canonical moments/groups of the island + pre/post + shot range | every member STALE |
| dependent inputs | Python only | identity (resolved artifact path) of each target's **active** artifact | dependent STALE (camera, look-at prop, sitter on a moving-prop socket) |
| `solverFingerprint` | C++ only | doc 53 §8.3 list + moment registry + measured profiles content hash | SOLVER_DRIFT (soft, D16(6)) |

An edit to A (island {A,B}) changes A's `inputHash` → `islandHash` → A and B STALE → re-bake {A,B} only. A third
solo take C is untouched, byte for byte (65 acceptance). Excluded, as in doc 53 §8.3: navmesh / set geometry
(D16(7) accepted hole) — **one new exception**: a place's anchor transform IS hashed, because a socket follows its
anchor and a moved wall would otherwise leave a sitter in mid-air with a FRESH badge.
**(R67-1 consequence, Architect proposal.)** A blockout sweep swaps the anchor's geometry at the SAME path and usually the
same transform, so the anchor-xform hash alone does not change while the real seat surface does. The resolved place data
that is hashed must therefore include the **probed seat height** (the validator's R67-1 output) for every sit slot, or a
swept bench leaves a seated take FRESH over a stale seat height.

### 6.4 Moment sync and deadlock
- **Sync (doc 65 model, accepted as UX basis):** a moment is *eligible* from the first step at which every
  participant reports *in slot* (stop-mark arrival within the 5.0 cm tolerance, D13). Under pure MMI (RULED 73-A5)
  the interaction itself then starts when MMI's pair selection succeeds; the gap between eligibility and MMI start
  is recorded in the island bake record and shown. If MMI finds no pair within the moment's eligibility window
  (proposal: 2.0 s, a named constant), the moment fails loudly for that bake (no silent fallback to a directed
  montage — the hybrid is deferred by 73-A5). Early arrivers run their **elastic** beats; with none, an implicit `idle` is inserted and shown as
  "waiting" on the tray and the timeline bar.
- **Static deadlock check before any simulation:** build a precedence graph whose nodes are moments and whose
  edges come from each participant's beat order (moment M1 before M2 in A's stack ⇒ edge M1→M2). A cycle (A: M1
  then M2; B: M2 then M1) is refused with both stacks named. Never discovered at bake time.
- A fight = one moment with an ordered exchange list (doc 65 N4); each exchange re-maps roles. Exchanges run
  back-to-back on the island clock; no inter-exchange re-sync is needed because all participants are already in
  the moment.

### 6.5 Activation (answers 64-Q4) — per-prim artifacts tied by an island bake record
- Each Body keeps the activation path it already has: Character → `TheatreGenAnim::ActivateTake`-style D8 path
  (`TheatreGenAnimTake.h:379-387`, `load_skel_anim_to_layer`); Prop → `save_animation` take sublayer + eviction
  trail through `remove_camera_take_sublayer`; Camera → `AdoptCameraTake` (`TheatreCameraTakeLibrary.h:39-48`).
- Each take's bake record carries `bake:islandBakeId`; the DERIVED bakes file (R68-1, §4; read via Sdf, not
  composed) holds `ib_<8hex>` with the island's members, their artifacts, `sourceShot` and the sim range (R68-2).
  Deleting the bakes file loses nothing authored: every take simply reads STALE.
- **Coherence is derived:** an island is COHERENT iff every member's *active* artifact equals the artifact that
  member's record lists under the same `islandBakeId`. Otherwise PARTIAL — loud on the card and in
  `get_island_state`. A director who activates an older take for one member sees PARTIAL, not a silent mismatch.
- Activation of an island is attempted as a unit; on any failure the session re-activates the previous artifacts
  and reports what it could not restore.

Rejected — one per-island artifact activated as a unit: it needs a fourth activation path (violates D8's spirit),
breaks per-actor deactivation (64-R2 per-actor authoring), and must be re-keyed on every membership change.

---

## 7. Simulation drivers

### 7.1 Character driver modes (Architect proposal; MONTAGE, RAGDOLL gated by spikes)

| Mode | Owner of the transform | Entered by | Left by |
|---|---|---|---|
| PATH | C++ driver (ruling 2026-09-22, D-goals 51) | leg start | arrival / leg event / moment |
| STANDING | C++ driver (existing standing hold/turn, `ETheatreStandingPhase`, `TheatreNavDriverComponent.h:94-99`) | idle / turn beats | beat end |
| MONTAGE (yield) | **montage root motion**, consumed by the driver each step (`ConsumeExtractedRootMotion`), warped through `UTheatreRouteWarpAdapter` to the socket/crossing transform | sit/stand beats, leg events | montage end or blend-out → RECLAIM |
| INTERACTION (yield) | the ABP's MMI path (`Get_MMIResult` / `Update_MMIConstraints` BPI, doc 65 facts) and its warping; the driver consumes the resulting root motion as in MONTAGE | moment eligible (§6.4) | MMI end → RAGDOLL (if the role falls) or RECLAIM. Gated by re-scoped S3. |
| RAGDOLL | physics bodies (RULED 65-R8, exception to 64-R3) | trigger time read off the montage notify track | rest detection → get-up montage (MONTAGE) |
| RECLAIM | C++ driver, re-seeded from the last root delta and the post-montage pose | end of MONTAGE | next mode |

RULED 65-R2 states MONTAGE contradicts the 2026-09-22 ruling for the montage's duration. Consequence (proposal):
**marks are exact only at PATH/STANDING boundaries**; inside a montage the warp target is the contract. Today
nothing in Theatre consumes montage root motion (no `ConsumeExtractedRootMotion`/`RootMotionMode` anywhere in
`Source/`), so an un-handled montage would play in place with no error — S1 measures exactly this.

### 7.2 Kinematic driver (props)
Centripetal Catmull-Rom with per-segment arc-length tables (`TheatreWaypointCurve.h:11-17`) through PASS marks on
direct legs; STOP marks split the curve (same rule as D13); per-leg ease on the arc-length parameter (default
`none` = today's constant speed, 73-A8); per-leg `orient` (face travel / fixed) + `faceOffset` (73-A8). A prop
that looks at an actor is a **dependent** (§6.1): it is solved after its target's island and reads the target's
baked trajectory; a prop with no dependency runs inside its own single-node island.

### 7.3 Content-coupled transitions — Theatre acts, content informs
At plan time the session reads each chosen montage's notify track (`UAnimMontage` notifies) for: ragdoll trigger
time (`BP_AnimNotify_TriggerRagdoll`), warp windows (`BP_NotifyState_MMI_MotionWarping`), capsule/movement
overrides. It schedules its own mode changes at those times. A GASP notify that runs and does nothing (E2) is then
harmless; one that runs and *does* something to our pawn is a defect the spikes must catch.

### 7.4 Ragdoll and get-up (RULED 65-R8; S2 gates it)
Physics enabled on the proxy's mesh for the fall window only; bones captured by the existing `CaptureSourceFrame`;
at rest, the actor is re-seated under the pelvis and a get-up montage chosen from the pelvis orientation
(`AM_M_ragdoll_getup_{roll_L,roll_R,stand_F,stand_B}`). The face-up/face-down → montage mapping is **read from
GASP's own selection logic in S2, not chosen** (UNVERIFIED which asset maps to which). Note E1: the **tackle
attacker also ragdolls** (doc 65 fact, tackle A montage imports the trigger — confirmed above); provider metadata
lists per role whether it ends in a fall, and the card shows it.

### 7.5 Ground probe: stage geometry only (RULED 73-A2; mechanism from source, E9)
1. **First, a diagnostic before any fix:** log `Hit.GetActor()` / `Hit.GetComponent()` on the driver's settle trace
   at the start and goal marks. One run confirms or kills the sphere mechanism. Doc 71 S0-D.
2. **Invert the rule:** `UTheatreNavDriverComponent`'s ground probe accepts a hit only if the component belongs to
   the USD stage actor's generated components (allow-list), not "everything minus an ignore list"
   (`TheatreNavDriverComponent.cpp:655-676`). Helpers (mark/socket/spot handles, ATheatreActor stand-ins, ghosts,
   path previews) can then never be stood on again. Same rule for the baker's own ground traces (doc 53 §12.9
   req 4 becomes a consequence instead of a special case).
3. **Handles get `NoCollision`** (mark, socket, spot, group-mark handles). Selection goes through editor hit
   proxies, not physics queries. **UNVERIFIED for the Theatre.exe shell's ITF gizmo/click path** — whether it
   selects via hit proxies or via a collision trace must be checked; if it traces, the handle needs a
   Theatre-only trace channel rather than physics collision. (New open question Q9.)
4. **Bake regression check:** at every stop mark, socket approach point and moment slot, the baked root height
   equals the stage ground under it within **1 cm** (73-A2, accepted; moment slots are my extension). A seated
pose is checked against the socket's seat height instead of the ground. (R67-1) That seat height is the
**probed** one: a short vertical probe against the anchor prim only, within ±window (from `sit.json`; proposal: the
profile's warp tolerance), run at plan time and at placement. A sit place with no anchor surface in the window is
INVALID ("no seat surface under S1"), never a floating or sunken seat. Rationale: blockout benches are sized by scale
and a blockout sweep swaps the anchor's geometry at the same path. spot and groupMark places do not use this probe. A failure is a bake warning naming the mark,
   never silently accepted.

---

## 8. Content providers (implements RULED 65-R5)

- A **kind** (beat, leg event, moment) = `{roles[], providers[]}` in `Content/Direction/direction_kinds.json`.
  A provider = `{id, stage: 1|2|3, selectors, clips|generator}`. Stages add providers, never UI (RULED 65-R5).
- **Selectors** for stage 1: approach direction (F/B/L/R from the participants' relative headings at the slot),
  entry gait (stand/walk/run, E1), lead foot (where the content has it). Resolution returns
  `available | unavailable(reason) | placeholder(reason)`.
- **Moments under pure MMI (RULED 73-A5):** the stage-1 moment provider is `gasp.mmi` — the PoseSearch
  interaction databases (e.g. `Interactions/Shoves/PSD_Interaction_Shove`, `Tackle/PSD_Interaction_Tackle`,
  `Takedowns/PSD_Interaction_takedown_Run`, chooser `Interactions/CHT_CharacterInteractionPSDs` — listing not
  exhaustive). The
  authored moment's direction and entry gait are **preferences** fed to MMI as constraints where its API allows
  (UNVERIFIED which constraints `Update_MMIConstraints` accepts — S3 records it); the card shows the variant MMI
  actually picked after the bake. Stage-2 packs must first be authored into PoseSearch interaction assets/databases
  (73-A5). E1's gait limits still apply: availability is computed from what the databases contain.
- **Placeholder semantics:** participants hold in slot for the moment's authored (or default) duration playing
  idle; the timeline chip is labelled PLACEHOLDER; render burn-in (UNVERIFIED that Shot Render has a burn-in
  hook — doc 57 not re-read for this).
- **Slot spacing from paired clips:** measured by an editor script (the D9 gait-profile pattern) from the A/V
  montages' root tracks at the interaction frame → `profiles/paired_spacing.json` (committed, two-way). Under MMI
  the spot's slots are **where the participants arrive**, initialised from this measurement; MMI's own warping
  closes the remaining gap, and the achieved alignment goes into the island bake record only.
- **Talk** (roles speaker/listener) ships as *timing-only* until spike S4 passes (65 non-goal: no gestures beyond
  look-at until the layer spike).
- **Stage 3**: a provider id + capability flags only. No contract designed (65 risk: "do not design to it").

### 8.1 Socket validation data (65 key decision 8) — measured, not chosen
A script measures from the bench content (`Interactions/Bench/M_interaction_bench_into_{F,BL,BR,L_090,R_090}_{L,R}foot`,
`..._idle_loop`, `..._out_to_stand`) and the warp windows: seat-height band (root→pelvis at seated idle vs
standing, ± the warp's vertical range), seat depth (root horizontal displacement into-sit), approach clearance per
entry direction (root path + agent radius), facing tolerance (warp rotation range). Output
`profiles/sit.json` (R67-1: also carries the **anchor-probe window**, proposal = the warp tolerance); the validator reads it. **There is no straight-back (B) entry clip** — a socket whose only
clear approach is from behind is INVALID with that reason. Traversal heights (`Traversal/{Vault,Hurdle,Mantle}/*_1_0_*`,
`Climb/*_2_5_*`) are measured the same way for leg-event offers.

---

## 9. Tray / viewport behaviours that touch the architecture (shell layout: §9A)

| UX (doc 65 boards) | Architectural consequence |
|---|---|
| B beat stack, elastic, "until shot end" | Beats are ordered child prims (ADR 69). Slack → elastic beats in proportion to their authored durations; none elastic → implicit "waiting" idle. `untilShotEnd` only on the final beat of the GOAL mark (validated). (C69-1) It runs through the end of the SIM range including the post-roll, so a seated/idle final beat never pops. |
| C leg events offered on a low obstacle | The planner reports `offers[]` per leg (obstacle prim, crossing point, measured height vs `profiles/traversal.json`). Accepting writes `e###` under the destination mark. (R69-1) The authored event stores kind + `obstaclePath` (+ optional provider/variant and an optional director pin with `crossPoint`/`crossDirection`); the unpinned crossing is a PLAN OUTPUT recorded in the plan/bake. If the leg no longer crosses `obstaclePath` the event is INVALID with the reason and the tray offers "remove" or "keep and re-route through the obstacle". |
| F viewport targeting | Targets are prim paths or place ids, stored as strings (a rel out of a referenced file is dropped — doc 53 §4.2, tested). |
| R3 sockets by right-click on any surface | C++ validator at placement (needs ground/navmesh traces); writes `stagelib.create_place(kind="sit", anchor=<hit prim>)`. Nothing written into the asset (RULED 65-R3). (R67-1) `translate` is the authored click point; the validator re-finds the seat height with an anchor-only vertical probe within ±window and adds a **surface-contact check** (no surface in the window = INVALID "no seat surface under S1"). Renaming the anchor: see §4.1 (no rename path exists today; the rename is loud ORPHANED). Anchor may be a Route-take prop (73-A6): it must be stationary from the sitter's approach start until seated (checked against the prop's bake; violation = the sitter's bake is refused, naming the frames — a seat moving during the sit-in is "later" per 73-A6), then the sitter rides along attached; the sitter's take depends on the prop's bake (§6.1). |
| R7 drag-to-meet / "Moment here" / "Interact with…" | One composite atomic `animlib.create_moment` writes the spot place, the moment and every participant's chip (ADR 68 write order). |
| R6 N1b Scene tab + N1c ribbon | Pure readers of the direction file + island table. |
| E timeline read view → bands on the shared bar (74) | Reads bake records; beat/moment segments from `bake:` results (arrive/leave per beat), drawn by the shared timeline bar (§9A.4). There is no separate lanes/sync view. Consequence: segments exist only after a bake (elastic beats have no clock position before one); an unbaked or STALE take draws no segments, or the last bake's segments tinted stale. |

---

## 9A. The Blocking mode shell (UI) — folds in doc 74

**Provenance.** RULED by the lead (doc 74): B1 Blocking is a mode (hides outliner/panels, Exit/Esc restores);
B2 the card becomes a tray docked directly above the timeline, never floating; B3 the cast picker lives in the tray
(islands stay derived, 65-R4); B4 the timeline matches the camera console's timeline bar; B5 Camera mode stays
separate and unchanged, an animated camera joins the cast; B6 the reduced viewport height is acceptable. Pixel sizes
in 74's boards (40 px top bar, 292 px tray, 44 px collapsed) are mock values, not rulings. **Everything below that is
not one of B1–B6 is an Architect proposal.**

### 9A.1 What the shell is built on (verified against source, 2026-10-07)

| Fact | Evidence |
|---|---|
| The shell is the launcher's chip dock. Timeline, Asset Library and Outliner are dock panels (`RegisterDockPanel`; ids `TheatreTimeline`, `TheatreAssetLibrary`, `TheatreOutliner`), all `bDisplaceViewport = false` today. | `TheatreEditor.cpp:181-218, 764-778`; `ITheatreViewportService.h:53-161` |
| The Camera Console is **not** a dock panel: it is a full-viewport overlay in the single `SetDockBlockingOverlay` slot, which swallows all mouse input. | `TheatreCameraConsoleModule.cpp:713`; `ITheatreViewportService.h:305-326` |
| Hiding panels on console open is **poll, snapshot, restore**: `TickConsoleVisibilityCoordination` records whether the Outliner and the bottom dock (Timeline or Asset Library) were open, closes both, and restores each to its snapshotted value on close (not unconditionally open). | `TheatreEditor.cpp:1018-1064` |
| The bar is `Private/` in `TheatreCameraConsole`; its only consumer is `SCameraConsoleViewfinder`. All data it reads lives in `Theatre`: `UTheatreTimeline` (one global playhead, `GetViewRange`, `GetStartFrame/EndFrame`, `SetCurrentTime`), `UTheatreShots` (`FindTakesForPrim`, `GetActiveTakeForPrim`, `ActivateTakeForPrim`, `AddTakeForPrim`). Chrome comes from `TheatreSlateStyle` (`STheatreHeader`, `STheatreOutlineRow`, `STheatreSubHeaderStrip`, `STheatreIconButton`); play/pause icon and timecode from `TheatreTimelineTransportHelpers` (in `Theatre`). | `SCameraConsoleTimelineBar.{h,cpp}`; `SCameraConsoleViewfinder.cpp:134-139`; `TheatreTimelineTransportHelpers.h:5-15` |
| The main Shot Timeline (`STheatreTimeline`, `TheatreTimeline`) and the bar are two views over the **same** `UTheatreTimeline`/`UTheatreShots` state and share the `TheatreSlateStyle` atoms and the transport helpers. The bar's ruler and playhead paint is a deliberate **duplicate** of `STimeSlider` ("duplicated here rather than made reusable across the module boundary"). So a third paint implementation must not be added; Blocking needs no playhead state of its own. | `SCameraTimelineScrubLane.cpp:159-161`, `.h:6-17`; `STheatreTimeline.cpp:13-17` |
| Module graph: `TheatreTimeline` → `TheatreCameraConsole`; the console must not depend on `TheatreTimeline` (cycle; stated in four header comments — the "Build.cs comment" they cite is not actually in `TheatreCameraConsole.Build.cs`); `Theatre` → `TheatreSlateStyle`, so `TheatreSlateStyle` cannot host anything that needs `UTheatreTimeline`; `TheatreGenAnimEditor` (to become `TheatreRouteEditor`) already depends on `TheatreTimeline` and `TheatreSlateStyle`, not on the console. | `TheatreTimeline.Build.cs:35`; `Theatre.Build.cs:54`; `TheatreGenAnimEditor.Build.cs:29-33` |

**Doc 74's description of the bar checks out** (transport 24 px flat / radius 8; round Record in `Theatre.Colours.Destructive`;
shot pill `Theatre.Breadcrumb.CurrentPill`; accent take crumb opening a sheet above; `PlayheadChip` timecode; Save; Hide/Show
with `bExpanded = true`; TAKES band 30/70 with `STheatreSubHeaderStrip`; 4-digit ruler labels; `SectionFill` + rim clip lane).
Four corrections that matter to the design:
1. **The bar has exactly one take row** (camera + active take merged "per explicit user request"), not "one per take". N rows is new.
2. **The row label is `[camera]/[take]`** and a take's name is almost never set (the bar's own comment says `SetTakeName` is never called, so it
   falls back to the literal "Take", as the outliner does; I did not re-grep that claim). A "name/Route" label must be supplied by the row, not read from the take.
3. **The bar does not scroll or cap.** Its height is header + ruler + rows × 24 px; with a large cast the timeline would eat the
   viewport B6 accepted at "2-member cast".
4. **The clip lane draws nothing for a take with no sections** (a fresh take). A Route take must therefore expose a section (§9A.4).

### 9A.2 Blocking as a mode

**Gate (proposal).** Enter only in Shot Design with a shot loaded — the same predicate that decides whether the console's own
bar exists (`bTimelineBarShown`, `SCameraConsoleViewfinder.cpp:260`). A Route take needs a shot; Set Design has none. **RULED (Q14, 2026-10-07): there is no Layout / Blocking / Camera
switch.** Blocking is entered by its own entry point and left with a single Close (Esc) button in its top bar. It does
not interact with the Set Design / Shot Design toggle, and Camera mode keeps its existing per-camera entry
(`OpenConsoleForCamera`).

**Owner (proposal).** Generalise `TickConsoleVisibilityCoordination` into a small shell-mode coordinator in `TheatreEditor`
holding `{Layout, Blocking, Camera}` and one snapshot struct. Camera keeps its existing polled path untouched (B5); Blocking
uses explicit `Enter()`/`Exit()` calls, because Blocking owns its state and polling exists today only because the blocking-overlay
slot has no change delegate.

| | Enter | Exit (button or Esc) |
|---|---|---|
| Panels | Snapshot open/closed of Outliner, the bottom dock (Timeline or Asset Library) and the Media Panel overlay; close them (same set the console closes). Register the Blocking bottom panel. | Unregister it; restore each panel to its **snapshotted** value (never unconditionally open). |
| Viewport | Snapshot the editor selection and the shared `UTheatreTimeline` view range. Widen the view range to cover the pre/post-roll hatch (§9A.4). | Restore selection and view range. |
| Outliner | Hidden in-mode only, not removed (74-B1 CLAUDE note: set design, visibility and payload still need it). | Back as it was. |
| Cast | Seeded per Q12. | Kept in editor-session memory for this shot (Q12), nothing written to USD. |

**Exit while something is in flight (proposal; gestures write only on commit, §5 step 1, so none of this has USD state):**
- **Esc precedence:** an active viewport gesture (drag-to-meet, socket placement, mark drag) is cancelled first; else an open popup
  or the take sheet closes; only then does Esc exit the mode. Without this, Esc during a drag would discard the whole mode.
- **Drag-to-meet / open socket pick on Exit button:** the preview is discarded; nothing was written.
- **Bake or island sim running:** Exit is **not** instant. It issues the session's existing cancel (`UTheatreShotSimSession`: cancel
  bindings, ticker-deferred abort, commit guard, §3) and completes when the abort lands, so no half-committed island is left.
- **Selection:** restored to the snapshot; no cast pick leaks into the editor selection after exit.

**Relation to Camera mode (B5).** Mutually exclusive, because Camera takes the single blocking-overlay slot and its coordinator
closes the same panels. Switching Blocking → Camera runs Blocking's Exit first (so the two snapshots never nest), and Camera's exit
returns to Layout, not back to Blocking. Blocking **never** uses `SetDockBlockingOverlay`: it swallows input (viewport picking would
die, §9A.6) and the slot is already contended (the slow-task scrim snapshots and restores it, `TheatreFeedbackContext.cpp:125-148`).

**Where the tray + bar mount (options, two-way).**
| Option | For | Against |
|---|---|---|
| **A. One bottom dock panel `TheatreBlocking`** (`RegisterDockPanel`, `PanelEdge = Bottom`, `bFullSpan`, self-sizing so collapse 292→44 follows) | Reuses the dock the Timeline already lives in; `GetDockEdgeChromeExtent(Bottom)` lets bottom-left chrome clear it; confined to the interior, so the viewport above stays hit-testable; no new overlay slot | Self-sizing, full-span, runtime-collapsing content is not yet exercised by any existing panel (**UNVERIFIED**) |
| B. `AddViewportOverlay` | No dock coupling | Overlay regions must be hand-made `SelfHitTestInvisible`; picking under the tray's footprint needs care; bottom-left chrome does not know to clear it |
| C. `SetDockBlockingOverlay` | What Camera does | Kills picking; single slot (above) |

**Recommendation: A.** `bDisplaceViewport` (shrink vs float) is a flag to try in the first build; B6 is satisfied either way.

### 9A.3 The tray

Header (top to bottom of the tray): cast strip (chips, ISLAND bracket, `+ Add`), tabs (**Scene** + one per cast member), status,
`+ Mark`, **Bake / Sim island**, collapse. Cast chips and tabs are one list, not two sources.

- **Actor tab** = the old Route card content (74). Mark cards in a row, beats stacked inside (ADR 69 ordered child prims), legs and
  leg events as pills between marks, the last mark's Stop / Walk on as a pill (`endBehavior`), details panel for the selected item.
- **Scene tab** = moments only (N1b, direction file, ADR 68) plus a "solo in this shot" summary (islands of size 1, derived §6.1).
  The N1c partner ribbon sits inside the moment chip on an actor tab.
- **Cast (B3).** The working set of the mode, picked from characters, groups and route props in the shot, or by clicking in the
  viewport (§9A.6). It is **UI state, not a data model**: islands are derived from moments/groups (65-R4), never from the cast.
  Consequence the boards do not show: an island's closure can include a prim the director never added. **Proposal:** the strip
  auto-adds every member of an island that contains a cast member, marked "pulled in by moment", and Bake / Sim island always
  bakes the whole island, never the cast subset (else the bake would disagree with the derived island and with `islandHash`, §6.3).
  Cameras are never in an island bracket (dependency, not join, 73 round 6 Q4).
- **State ownership (proposal).** One `FBlockingShellState {CastPrims[], SelectedTab, bTrayCollapsed}` owned by the Route editor
  subsystem. Tray and bar both read it (the bar through attributes, §9A.4); neither holds a reference to the other. The tray reads the
  route/direction projections and dispatches atomics; it never reads USD directly (same rule as the Outliner panels in CLAUDE.md).

### 9A.4 The timeline: one reused, parameterised bar (B4)

**Requirement (74 design ask):** reuse, do not fork; the console source itself warns against parallel paths (`MakeTakeSheetContent`
reuses `FindTakesForPrim` for that reason, `SCameraConsoleTimelineBar.cpp:308-310`).

**Options for the seam.**
| Option | What | Verdict |
|---|---|---|
| **A. Promote in place** | Move the three widgets to `TheatreCameraConsole/Public/`, add `THEATRECAMERACONSOLE_API`, parameterise; `TheatreRouteEditor` takes a new dependency on `TheatreCameraConsole` | **Recommended.** Smallest diff; no cycle (§3); `TheatreTimeline` already depends on the console, so the graph gains no new shape; the console is the proven, lead-tested consumer. Cost: the name and module say "camera" for a take-generic widget — rename the class `STheatreTakeTimelineBar` (and its two lanes) inside the same change if the lead wants, header-only churn |
| B. Extract a new `TheatreTimelineBar` module | Console and RouteEditor both depend on it | Cleaner graph, but a module + Build.cs + file-move refactor of the lead's tested camera UI for **zero feature value**. Revisit only if a third consumer appears or `TheatreCameraConsole`'s USD/CinematicCamera deps start to hurt. Cannot live in `TheatreSlateStyle` (cycle, §9A.1) |
| C. Copy into `TheatreRouteEditor` | Fork | **Rejected** (74 ask; the bar is already the second paint copy of `STimeSlider`; this would be the third) |

The placement is a two-way door. Do it as **U1, in two steps**, so Camera mode is never at risk twice: (1) promote + add the
arguments, console passes what it hard-codes today, lead verifies Camera mode unchanged; (2) Blocking supplies different values.

**The seam: what gets injected.** Existing arguments stay (`OnRecordClicked`, `bIsRecording`). New or changed:

| Argument | Camera Console passes (today's behaviour) | Blocking passes |
|---|---|---|
| `Rows` — attribute of `{PrimPath, Label, Decorations[], bSelected}` (replaces the single `CameraPrimPath`) | one row: the bound camera, label `[camera]/[take]` | one row per cast member, label supplied by the row (`name/Route`), `bSelected` = the selected tab |
| `CrumbPrimPath` — the prim whose active take drives the header crumb and the take sheet | the camera | the selected tab's prim; Scene tab → crumb reads "—" and the sheet is disabled |
| `AddTakeClass` (+ `bIsCamera`) — replaces the hard-coded `UTheatreCameraTake` in `OnAddTakeClicked` | `UTheatreCameraTake`, true | `UTheatreRouteTake`, per body (character, prop or camera) |
| `bTransportLocked` — replaces the four hard-coded `UTheatreCameraTake`/`UTheatreVCamTake` statics in `CanInteractWithTransport` | a lambda over those same four statics | `UTheatreShotSimSession::IsBaking()` (see lock below) |
| `OnRecordClicked` / `bIsRecording` | `StartOrStopRecording` / the four statics | the **same handler as the tray's Bake / Sim island** (one code path, not two buttons that can diverge); `bIsRecording` = session busy, which turns the existing red circle into the existing square = **Cancel** |
| `PrePostRoll` — optional frame range | none | the bake range `[first−5 s, max(last+5 s, settle)]`, cap +15 s (§6.2) |
| per-row `Decorations[]` — spans `{FrameRange, Kind: Moment\|Beat\|Wait, Label, ColourToken, bStale}` | none | from the bake record (§9) |
| `SaveEnabled` (default true) | true | false while baking |

Nothing else is injected: the header chrome, ruler, playhead, shot pill, timecode, Hide/Show, take-sheet popup, and the
`UTheatreTimeline` reads stay as they are. The bar keeps polling the shared timeline each paint (its existing, documented pattern).

**Blocking-only additions**, all paint-side, all off by default so the console is untouched:
- **Pre/post-roll hatch.** The scrub lane already draws the playback start/end markers (`SCameraTimelineScrubLane.cpp:107-117`)
  and clamps scrubbing to `[StartFrame, EndFrame]` while the *view* range is wider (`:211-215`). The hatch is drawn from
  `ViewMin→StartFrame` and `EndFrame→ViewMax` over the ruler and every lane, and **scrubbing into it stays refused** (the pre-roll is
  solved, not authored; §6.2 keeps it invisible to neighbouring shots). It only shows if the view range covers it, so Blocking's
  Enter widens `UTheatreTimeline::SetViewRange` (exists, `TheatreTimeline.h:123`) and Exit restores it (§9A.2). The view range is shared
  with the main Shot Timeline, which is closed while the mode is active.
- **Moment spans** (thin, along the clips) and **beat segments** (inside the clips; shown when the tray is collapsed, M5): painted by
  the clip lane from `Decorations[]`. Source is the bake record only (§9). Before a bake they do not exist; after an edit they are
  STALE-tinted, not recomputed.
- **Clip extent.** `UTheatreRouteTake::ForEachSection` must yield one section spanning the baked range (the clip lane unions
  sections and paints nothing without one, `SCameraConsoleTakeClipLane.cpp:38-63`); an unbaked Route take shows an empty lane.
- **Row cap.** Wrap the rows in a `SScrollBox` with a max height (proposal: 4 rows, a named constant), because the console's bar never
  needed to scroll and B6 was accepted at 2 members. Header and ruler stay pinned.

**Transport lock (proposal).** The console disables Rewind/Play/Stop and dims the ruler + TAKES section while a take records or
counts down, because `FCameraCaptureWorker` drives the same `UTheatreTimeline`. The Record button deliberately sits outside that
disabled region and has no `IsEnabled` of its own, so it stays clickable as the stop control (`SCameraConsoleTimelineBar.cpp:107-110,
646-657`). Blocking reuses exactly that shape: while `UTheatreShotSimSession::IsBaking()` (lifted from the existing
`UTheatreGenAnimBaker::IsBaking()`, `TheatreGenAnimBaker.h:75`) is true, transport, ruler and Save are disabled, Record stays live as
**Cancel**, and Exit follows §9A.2. **UNVERIFIED:** the session runs on its own `FFixedStepClock` and not on the shared playhead, so the
console's stated reason (playhead desync) may not apply; the lock is still wanted because a playing timeline would evaluate takes on the
actors the session is simulating. Phase B should confirm what the session touches and whether the lock can be narrower.

**Record means "make a take".** In the console it records a controller take; in Blocking it bakes. Same meaning, different producer.
A camera tab raises a second candidate action (operator pass) — Q13.

### 9A.5 A camera Route take as a cast member (B5)

- **Row and tab.** A camera chip and tab, and a row in the bar like any other (label `cam_x/Route`). The tab holds the camera content
  of ADR 70: marks, aim, roll, lens (focal, focus), operator layer. The row displays whatever take is *active* for that prim
  (`GetActiveTakeForPrim`), Route or not, so a camera whose active take is a controller take still draws a clip.
- **Not in an island.** The camera solves **after** the sim against baked trajectories (RULED 64-R1) and depends on, not joins, its
  targets (RULED 73 round 6 Q4). It never appears inside an ISLAND bracket; its chip shows "depends on A, B" and goes STALE when a
  target's active artifact changes (§6.3). Its Bake is the single post-sim camera pass, not an island sim.
- **Camera mode must not show or edit Route takes beyond switching takes like any other.** What the existing console code does with one:
  - **Take sheet** (`MakeTakeSheetContent`) lists every take of the camera via `FindTakesForPrim`, so a Route take appears; picking it
    calls `ActivateTakeForPrim`: fine, that *is* "switching". Its **delete button calls `RemoveTake`**, which would delete a Route take and
    its route file from Camera mode. **Proposal:** the sheet hides Delete (and Add) for a take that reports it is Blocking-owned, via one
    virtual on `UTheatreTakeBase`, not a `Cast<UTheatreRouteTake>` in the console (which has no dependency on the Route module).
  - **Record in Camera mode** (`StartOrStopRecording`) adds a Controller take through `AddTakeForPrim`, which deactivates the camera's
    previous active take. A Route take is therefore silently deactivated (not deleted; re-activating restores it). Same as any take
    today, but surprising when the Route take is hand-authored work — Q16.
  - Camera mode never gets a Route editor, handles, operator-layer controls or Bake.

### 9A.6 In-mode viewport picking via hit proxies (73 round 6 Q9)

**Verified:** Theatre.exe selects through hit proxies, not a collision trace — `Viewport->GetHitProxy`, then an `HActor` carries both
the actor and the exact `PrimComponent` (`Engine/Source/Programs/TheatreEditor/Source/TheatreEditorLauncher/Private/TheatreViewportClient.cpp:286-334`;
73 cites the path without `Source/`). So `NoCollision` handles stay selectable (§7.5 step 3), and a click on a USD-generated component
resolves to its exact prim, which is what cast pick and `anchor = <hit prim>` (R3) need.

| Gesture | Identity (which thing) | Position (where) |
|---|---|---|
| Cast pick | hit proxy → actor/component → owning slot prim via the existing prim-path resolution | not needed |
| Handle select / drag (marks, sockets, spots) | hit proxy → handle actor | drag plane/ground point |
| Socket placement (right-click) | hit proxy → anchor prim | **a real surface point + normal** |
| Drag-to-meet / "Moment here" | hit proxy → other actor | ground point under the cursor |

**The gap hit proxies do not close: they give identity, not a point.** The only position API on the bus is `GetDropWorldLocation`,
documented as "surface hit, else a default plane distance", returns true either way and cannot say which one it was
(`ITheatreViewportService.h:419-425`). For a socket (R3, validated for height and clearance) a silent plane fallback is a
plausible-looking wrong point (an over-engineering-guard case). **Proposal:** add to `ITheatreViewportService` a
`PickSurface(ScreenPos) → {bool bSurfaceHit, Actor, Component, Point, Normal}` implemented in the launcher from the same click, so
identity and point come from one query and a miss is explicit; the §7.5 stage-geometry allow-list is then applied to `Component`.
Alternative with no bus change: hit-proxy identity plus our own trace from a deprojected ray, which needs the ray (not exposed today).
Q15. The stock-editor fallback path in `TheatreGenAnimEditorSubsystem.cpp:133-160` keeps its own deprojection and does not apply
inside Theatre.exe.

**Input routing.** Picks must only fire when the cursor is over the 3D view and not the tray: reuse the existing pre-Slate-routing
pattern (`IsCursorOverViewport`, `TheatreGenAnimEditorSubsystem.cpp:107-122`, which tests the widget under the cursor is `SViewport`).
Because Blocking is a bottom dock panel (§9A.2 option A) the tray's footprint is not part of the viewport. Handles, ghosts and paths of
non-cast prims are not drawn in-mode, so a click can only land on a cast member's handle.

---

## 10. Waypoint deletion plan (RULED 65-R9: deleted, not migrated)

**Ordering proposal:** reach the day-one checklist (§10.3) on a Prop Route take first, then delete in one change.

### 10.1 Removed
| Item | Location |
|---|---|
| `UTheatreWaypointTake` | `Source/Theatre/{Public,Private}/TimelineObjects/TheatreWaypointTake.*` |
| `FTheatreWaypoint`, `FTheatreWaypointSection` | `TheatreSection.h:148-189` (check no other user first) |
| Module `TheatreWaypointEditor` (subsystem, panel, handle, ghost, path component) + its `.uplugin` entry | `Source/TheatreWaypointEditor/**` |
| "Waypoint" create-take menu entry | `STimelineOutliner.cpp:22, 289-295` |
| Dead `WriteToUsd` override | `TheatreWaypointTake.cpp` (doc 52 §4: no caller) |
| Stale comments (E7) | `TheatreCharacterProxy.h:24-26`, `TheatreNavDrive.cpp:475,491`, `TheatreNavDrive.h:60`, `TheatrePathFollowingComponent.cpp:69` |

### 10.2 Survives (shared)
| Item | Why |
|---|---|
| `ETheatreTakeType::WaypointTake` **enum value** | Serialized enum (`TheatreTakeBase.h:20-30`); removing it renumbers every later value in saved shots. Keep, mark deprecated, never construct. |
| `remove_camera_take_sublayer` (theatre_py) + `UTheatreStatics::UnloadAnimationFromLayer` camera branch | `UTheatreAnimTake` uses it (E5); Route Prop/Camera eviction trail reuses it. |
| `FTheatreWaypointCurve` → rename `FTheatreRouteCurve` | The Kinematic driver. |
| Ghost-mesh technique (`TheatreWaypointGhost.cpp:44-121`) | Moved into `TheatreRouteEditor` for the Prop/Camera orientation preview. |
| `Theatre.Icons.WaypointTake` brush | Also used as the Shot-Design toggle icon (`TheatreEditor.cpp:1986`). Rename the key, keep the brush. |
| `save_animation` / `SaveAnimationForPrim` | Prop/Camera artifact writer. |
| Shot-load guard | Dev/test shot uassets may still hold `UTheatreWaypointTake` objects; on load, drop `nullptr` `ActorTakes` entries with one log line (R9 says none on live shows; this costs one loop and prevents a crash on a dev file). |

### 10.2b GenAnim deletion (RULED 73-A3: deleted too, no migration, no compatibility layer)
Removed after Route parity: `UTheatreGenAnimTake` (+ `UTheatreShots::GenAnimTakes` holder → becomes the Route
holder), the `theatre:genAnim:*` handlers in theatre_py, `ensure_gen_anim_arcs`. `ETheatreTakeType::GenAnimTake`
stays as a deprecated enum value (same serialized-enum reason as Waypoint). **(C70-1: the explicit list of re-homed vs deleted pieces is §10.2c, and the re-homing happens BEFORE this removal.) Kept by moving, not by
compatibility:** the baker's machinery (into the session), the card/handles/path component (into
`TheatreRouteEditor`), the solver, the cache writer, the shadow/orphan guards and atomic save helper of
`_gen_anim.py`. Old `_genanim.usda` files and edits arcs on dev stages are left as inert files; the shot loader
logs any `takes/{slot}` arc that references a `_genanim.usda` once and ignores it.

### 10.2c Re-homed machinery (C70-1) — deleting GenAnim deletes the TAKE TYPE, not its machinery

Ratified rule (C70-1): the proven character activation path the Route take reuses (the SkelAnimation cache with root
motion in the root joint, the OW4 read-back gate, the D8 activation via `TheatreGenAnimTake.h:379-387`) **must be
re-homed into the Route take's character artifact writer and activation BEFORE the GenAnim take type is removed**.
Same rule as keeping Waypoint's shared `remove_camera_take_sublayer` eviction. Every path below was verified to exist on
2026-10-08. MOVED = survives under Route/session naming (code moves, behaviour must be regression-identical);
DELETED = goes with the GenAnim take type.

| Item (path) | Fate | Note |
|---|---|---|
| `Source/Theatre/Private/Blocking/TheatreGenAnimCacheWriter.{h,cpp}` | MOVED | The SkelAnimation cache writer; root motion in the root joint ("OW4 root-frame conversion", `.cpp:657`). |
| `Source/Theatre/Private/Blocking/TheatreGenAnimBakeCommon.{h,cpp}` | MOVED | `CaptureSourceFrame`, `FLogSink`, and the **OW4 read-back gate** (`StartReadbackVerify`, `CheckReadbackPreconditions`, `IsReadbackVerifyActive`, `CancelReadbackVerify`, `.h:152-211`). The read-back gate lives HERE, not in the baker. |
| `Source/Theatre/Public/Blocking/TheatreGenAnimBaker.{h}` + `Private/Blocking/TheatreGenAnimBaker.cpp` | MOVED into `UTheatreShotSimSession` (§3) | Fixed-step clock, pre-roll, assert, cancel, commit guard; the baker's call to `ActivateTake` (`.cpp:2262`) and verify wiring (`.cpp:2289-2345`) move with it. `UTheatreGenAnimBaker` becomes a thin adapter until deleted. |
| `Source/Theatre/Private/Blocking/TheatreGenAnimSolver.{h,cpp}`, `TheatreGenAnimSolveWorld.{h,cpp}` | MOVED | Character navmesh leg solve (§5 step 6). |
| `Source/Theatre/Private/Blocking/TheatreGenAnimDispatch.{h,cpp}` | MOVED (Route-named) | The C++-side dispatch helpers the baker/take use. UNVERIFIED how much of it is GenAnim-schema-specific; inspect at C2. |
| `TheatreGenAnim::ActivateTake` — declared `Source/Theatre/Public/TimelineObjects/TheatreGenAnimTake.h:379-387` (namespace at `:368`), defined in `Private/TimelineObjects/TheatreGenAnimTake.cpp` (namespace at `:616`) | MOVED | The D8 activation (a dedicated path, NOT `UTheatreShots::ActivateTakeForPrim`). Route's character activation calls the moved code; GenAnim calls it too until X2. |
| `Source/Theatre/{Public,Private}/Blocking/TheatreGenAnimEdit.{h,cpp}`, `TheatreGenAnimRecordHooks.h`, `TheatreGenAnimConsole.cpp`, `{Public,Private}/TheatreGenAnimSettings.*` | UNVERIFIED fate | Not named by C70-1. Edit/Settings are probably MOVED (the editor-side queue and the tunables); Console/RecordHooks are spike/diagnostic plumbing. Decide at C2/X2; do not delete blind. |
| `Source/Theatre/Private/Blocking/Tests/TheatreGenAnimSolverTest.cpp` | MOVED with the solver | Keeps the regression coverage. |
| `Source/Theatre/Private/Blocking/TheatreGenAnimBakeSpike.cpp`, `TheatreGenAnimSolveSpike.cpp`, `TheatreGenAnimReadbackSpike.cpp` | **OPEN ITEM** | The spike harness. `BakeCommon.h:7-9` and `Baker.cpp:742` still treat them as regression harnesses of the extraction, and doc 71's S1-S3 harnesses are GenAnim-based. Fate (port to the session vs delete) is unresolved; see doc 75 open questions. |
| `UTheatreGenAnimTake`, `UTheatreShots::GenAnimTakes` | DELETED / becomes the Route holder | Take type only. |
| theatre_py `animlib/_gen_anim.py` (guard `find_shadow` `:433`, `assert_no_shadow` `:455`, atomic `save_layer` `:223`, arc pattern `author_arc` `:572`) | MOVED to a neutral core module (doc 75 A1) | Behaviour-preserving extraction before any deletion. |
| theatre_py `animlib/_gen_anim_hash.py`, `animlib/_gen_anim_snapshot.py` | MOVED/ADAPTED | Hash recipe generalises to Route (§6.3). |
| theatre_py `stagelib/_gen_anim_paths.py`, `stagelib/ensure_gen_anim_arcs.py` | `_route_paths.py` replaces; DELETED once nothing imports them | Arc-ensure PATTERN moves (A1). |
| theatre_py `animlib/load_skel_anim_to_layer.py` | KEPT as is | The shared D8 payload authoring; not GenAnim-specific. |
| theatre_py `*_gen_anim_*` dispatchable handlers (`add/set/remove/reorder_gen_anim_mark(s)`, `create/delete_gen_anim_take`, `set_gen_anim_take_info`, `new_gen_anim_cache_path`, `prune_gen_anim_caches`, `record_gen_anim_bake`, `restore_gen_anim_marks`, `querylib/get_gen_anim_take`, `list_gen_anim_takes`, `get_gen_anim_root_trajectory`, `get_gen_anim_marks_snapshot`) | DELETED | Replaced by §11 route atomics. `new_gen_anim_cache_path` / `prune_gen_anim_caches` / `record_gen_anim_bake` have Route equivalents to design in the writer (UNVERIFIED which exist already in `_route.py`; none yet). |

### 10.3 Day-one Route checklist (W2) — from doc 73-A8 (the lead's board, transcribed there)
Everything the deleted Waypoint take did must work on a Route take.
| Waypoint today | Route take | Where specified |
|---|---|---|
| Waypoint point | Mark: PASS, or STOP if it has a wait | ADR 69 mark kind |
| TravelTime | Travel (`travelSeconds`, leg INTO the mark — note Waypoint's `TravelTimeToNext` sat on the source waypoint, D5 puts it on the destination; the card must present this so a director is not surprised) | ADR 69 |
| WaitTime | Hold (`holdSeconds`, Prop/Camera) | ADR 69 |
| Centripetal Catmull-Rom, arc-length constant speed | Path: Direct · smooth, with **Ease: None** reproducing constant speed | ADR 69 (`ease = none` default) |
| Full-3D point positions | Mark position + Height `free` (not ground-snapped) | ADR 69 |
| bAutoOrient (per take) | Orient: Face travel, **per leg** | ADR 69 `orient` |
| RotationOffset (per take) | Face offset, **per leg** | ADR 69 `faceOffset` |
| Ghost-mesh preview | Kept: ghost at a selected mark or time | `TheatreRouteEditor` (`TheatreWaypointGhost.cpp:44-121` technique) |
| Works on any xform prim | Body = Prop (derived from the prim) | ADR 70 |
| Shared stale-sublayer eviction | Keep (`remove_camera_take_sublayer`; 2 take types use it, not 3 — E5) | §10.2 |

---

## 11. Agent surface (theatre_dispatch atomics) — outline

UE conventions at every boundary (CLAUDE.md contract): locations `[x,y,z]` cm Z-up; directions UE basis; angles
degrees, turn `+` = right (doc 53 §10.3), roll `+` = clockwise as seen by the operator (doc 72); times seconds;
no raw quaternions out (memory rule) — orientations return `yaw_degrees` + `{forward, right, up}`. Every writer
declares `THEATRE_MUTATION_SCOPE = "write-stage"` (pattern: `build_camera_move.py:42`) and is HITL-confirmed by
agent hosts before it runs (memory). Regenerate `theatre_tools.json` deliberately (CLAUDE.md). **Every route-file
and direction-file writer takes `save: bool = True`** (RULED 73-A4); multi-file writers apply it to every file they
touch.

| Handler | Signature (abridged) | Writes |
|---|---|---|
| `animlib.create_route_take` | `(stage_path, shot, prim_path, display_name="")` — (R70-1) assigns the slot key (sanitised leaf + "_" + first 8 hex of a hash of the full prim path at creation); reuses the existing slot key if `prim_path` already has one; refuses nothing on same leaf name; two slots claiming one primPath = DUPLICATE_SLOT | route file (+ arc in memory) |
| `animlib.add_route_mark` / `set_route_mark` / `remove_route_mark` / `reorder_route_marks` | marks: `location`, `height_mode`, `leg_path`, `travel_seconds`/`clear_travel`, `gait`, `ease`, `orient`, `face_offset` (UE rotator in, never a quat out), `hold_seconds`, `end_behavior` (last mark: `stop`\|`walk_on`), `place_id`+`slot` | route file |
| `animlib.add_route_beat` / `set_route_beat` / `remove_route_beat` / `reorder_route_beats` | `kind`, `duration_seconds`, `elastic`, `until_shot_end`, `turn_degrees` \| `face_direction` \| `target`, `place_id`+`slot`, `provider`, `variant` | route file |
| `animlib.add_leg_event` / `remove_leg_event` | (R69-1) `(…, mark, kind, obstacle_prim_path, provider=None, variant=None, pin=None)` where `pin = {cross_point, cross_direction}` is optional (writes `pinned = true`); unpinned crossing is a plan output, never written | route file |
| `animlib.set_camera_channels` | `(…, mark, aim_point \| aim_target, roll_degrees, roll_ease, focal_mm, focal_ease, focus_distance_cm \| focus_target, focus_ease)` | route file |
| `stagelib.create_place` / `move_place` / `set_place_slots` / `delete_place` | `kind`, `location`, `facing` (UE dir), `anchor_prim_path`, slots `[{location, facing, role}]` | direction file |
| `animlib.create_moment` / `set_moment` / `add_moment_exchange` / `delete_moment` | intent only: `kind`, `place_id \| location`, `preferred_direction`, `preferred_entry`, `participants=[{take_path, role, slot, insert_before_beat}]` (no variant/asset argument — 73-A5) | direction + every participant's route file (ADR 68) |
| `animlib.record_operator_layer` / `clear_operator_layer` / `set_operator_layer_active` | camera take only; offsets `{frame: {aim_yaw, aim_pitch, roll_degrees, focal_mm, focus_distance_cm}}` (ADR 70) | route file |
| `animlib.create_group` / `set_group_members` / `delete_group` | members `[{take_path}]` | direction file |
| `querylib.list_route_takes` / `get_route_take` / `get_route_trajectory` | — | read |
| `querylib.get_shot_direction` | places, moments, groups, **derived islands** + states, offers | read |
| `querylib.list_direction_kinds` | kinds, roles, providers, availability | read |
| `querylib.validate_place` | editor-only (C++ validator via `utils/ue_bridge.py`) | read |
| `animlib.bake_islands` | editor-only, long-running, `(stage_path, shot, island_ids=None)` | via the session |

No GenAnim converter (RULED 73-A3).

No `rename_prim` atomic is in this table: none exists and building one is open question Q17. The prefix-rewrite
helper (§4.1) is non-dispatchable and unwired until Q17 is answered.

---

## 12. Build plan (for the orchestrator) — spikes gate, nothing builds on an unproven door

**Superseded as the build plan by doc 75 (2026-10-08); kept for history.**

| Phase | Work | Owner | Gate / depends |
|---|---|---|---|
| S0-D | **Ground-probe diagnostic first** (73-A2 step 4; doc 71 S0-D), then the §7.5 fix (allow-list probe, NoCollision handles, root-height regression check) | lead runs; unreal-engineer | — (independent of everything; fixes today's GenAnim too) |
| S0 | Spikes S1–S4 (doc 71) + measurement scripts (sit, traversal, paired spacing) | lead runs; unreal-engineer writes the console blocks | — |
| A | Python: route + direction schemas, atomics (all with `save` flag), hashes, guards; usd-core mocks (doc 53 `53-mock-usd` pattern) incl. a composition check of both arcs | python-engineer | ADRs 67–70 ratified |
| B | Session refactor: `UTheatreGenAnimBaker` → `UTheatreShotSimSession` with N = 1, new range/settle/cap (§6.2). **Regression gate, run before GenAnim is deleted:** with the range forced to the old behaviour, a GenAnim take baked through the session gives a root trajectory ≤ 0.001 cm from the old baker in-process (D12 diagnostic); then verify the extended range stays invisible to neighbouring shots' value-clip windows | unreal-engineer | S0-D (so the regression baseline is not built on the sphere bug) |
| U1 | **Timeline-bar extraction (§9A.4), behaviour-preserving:** promote the three bar widgets to `Public/`, add the arguments, Camera Console passes exactly what it hard-codes today. Lead verifies Camera mode is visually and behaviourally unchanged *before* anything consumes the bar | unreal-engineer | — (independent; touches only `TheatreCameraConsole`) |
| C | Route projection + tray (actor tab) for Character and Prop; Kinematic driver; W2 checklist (§10.3); mode coordinator + cast + tray shell + bar parameterisation (§9A.2–9A.4); **then delete Waypoint and GenAnim (§10, §10.2b)** | unreal-engineer | A, B, U1 |
| D | Beats idle/turn/lookAround (no spike dependency) | unreal-engineer | C |
| E | Places + sockets + validator; sit/stand beats | unreal-engineer | S1 pass, S0 sit profile |
| F | Islands, MMI moments (talk timing-only, shove/takedown/tackle), fall + get-up, dependent edges (camera, look-at prop, moving-socket sitter) | unreal-engineer | S1, S2, S3 (re-scoped, pure MMI) pass |
| G | Camera body + operator layer + camera cast member (§9A.5); lead implements doc 72 in parallel (RULED 65-R11) | unreal-engineer + lead | C, doc 72 landed, Q13 answered |
| H | Leg events; groups | unreal-engineer | S1; E |
| Q | QA against 65 acceptance + per-island determinism + "third solo actor byte-unchanged" | qa-engineer | each phase |

Lead owns builds and visual QA (memory); code-reviewer only after the lead has tested.

---

## 13. One-way doors

| # | Door | Where decided |
|---|---|---|
| OW-A | Place-with-slots schema, anchor frame definition, orphan rule | ADR 67 |
| OW-B | Direction file: location, name, arc path `/world/{scope}/takes/_direction`, write order. (R68-1) Authored data only; bakes live in the derived sibling file | ADR 68 |
| OW-C | Mark/beat/leg-event attribute names, ordering lists, units, the per-Body meaning of PASS | ADR 69 |
| OW-D | `theatre:route:*` namespace, file name `{seq}_{shot}_{slotKey}_route.usda` (slotKey fixed at creation, R70-1), `takeType = "TheatreRouteTake"`, body assertion, camera channel units/signs | ADR 70 |
| OW-E | Island bake record + derived coherence (vs a per-island artifact); the only home of MMI's choices (73-A5 door rule). (R68-1) Lives in the derived bakes file keyed per layout version; (R68-2) records sourceShot + sim range | §6.5, §4 (documented here; reversible only by re-baking) |

Two-way: module rename, providers JSON shape, tray UI and the whole §9A shell (incl. where the bar's code lives), handler names, cone/threshold constants, ease set. The one cross-boundary exception is a possible `ITheatreViewportService` addition (§9A.6, Q15): the interface is shared with the launcher exe, so it is cheap to add and awkward to remove.

---

## 14. Questions — resolved by doc 73, and what is still open

| Q | Resolution |
|---|---|
| Q1 stop-mark meaning | 73-A1 (CLAUDE, accepted): last-mark `endBehavior` stop / walkOn; range `[first−5 s, max(last+5 s, settle)]`, cap +15 s (RULED range) |
| Q2 GenAnim takes | RULED 73-A3: deleted, no migration |
| Q3 save policy | RULED 73-A4: `save: bool = True` on every authoring atomic |
| Q4 prop look-at | 73-A7: depend, not join — **RULED by the lead 2026-10-06 ("q4 agree depend"), see 73 round 6** |
| Q5 staleness scope | 73-A7: 65-R4 overrides 64-R2 |
| Q6 operator layer | 73-A7 defines it (live controller/VCam offsets on top of a camera route); storage designed in ADR 70 (proposal) |
| Q7 interactions | RULED 73-A5: pure MMI in v1; intent-only door rule |
| Q8 moving sockets | 73-A6 (CLAUDE, accepted): allowed; anchor stationary from approach until seated; sitter depends on the prop bake |

**Still open (new, not blocking ratification of ADRs 67–70):**
| Q | Question | Recommendation | Blocks |
|---|---|---|---|
| Q9 | Does the Theatre.exe shell select/drag handles via hit proxies, or via a collision trace? If a trace, `NoCollision` handles become unselectable there (73-A2 step 2). | **ANSWERED (73 round 6):** hit proxies (`Engine/Source/Programs/TheatreEditor/.../TheatreViewportClient.cpp:286-334`, re-verified 2026-10-07), so NoCollision handles stay selectable | closed |
| Q10 | MMI eligibility window: how long may MMI fail to find a pair after all participants are in slot before the moment fails the bake? | **RULED 2026-10-06:** 2.0 s named constant; fail loudly, no silent directed fallback (hybrid deferred by 73-A5) | closed |
| Q11 | Walk-on last mark + hard cap: a walk-on actor never settles, so every walk-on island runs to `last + 15 s` and always warns. | Exclude walk-on actors from the settle test (they walk until the range ends; the range is then `last + 5 s` unless another member is still busy), so the cap warning only fires for genuinely unsettled actors. **RULED 2026-10-06 ("q11 yes")** | closed |

**Opened by doc 74 / §9A (2026-10-07; all are Architect proposals awaiting the lead; none blocks ratifying ADRs 67–70):**
| Q | Question | Recommendation | Blocks |
|---|---|---|---|
| Q12 | **Cast seeding and persistence.** What is in the cast on entering Blocking, and does it survive Exit/re-Enter? Related: an island can contain a prim the director never added. | **RULED 2026-10-07 (74 round 2):** seed the cast from the selection on entry, else the shot's last cast; persist it as per-user, per-shot editor state, NOT in USD. (The architect's auto-add of island members as "pulled in by moment" and "Bake always bakes the whole island" stay as proposals consistent with this.) | closed |
| Q13 | **Camera tab: what does Record do, and where is an operator pass recorded?** ADR 70 says the operator pass uses "the existing live camera pass" (the console's capture, which is gated on the Camera Console being open, `TheatreCameraConsoleModule.cpp:426-430`). B5 says Camera mode stays separate and unchanged. Both cannot be fully true. | **RULED 2026-10-07 (74 round 2):** Record = Bake everywhere in Blocking, camera tab included. An operator pass gets its own record control inside the tray's operator-layer setting. | closed |
| Q14 | **Top-bar switch vs the existing toggles.** Does "Layout" mean the current Shot Design layout? How does the Layout / Blocking / Camera switch coexist with the Set Design / Shot Design toggle and the top-centre viewport toolbar (`TheatreEditor.cpp:1009`)? Camera is opened per camera today; which camera does the switch open? | **RULED 2026-10-07 (74 round 2): there is NO mode switch.** The top bar has only the mode badge, the shot and a Close (Esc) button to leave the mode. Blocking does not interact with the Set Design / Shot Design toggle. | closed |
| Q15 | **Surface pick on the viewport bus.** Hit proxies give identity, not a point; `GetDropWorldLocation` silently falls back to a plane (§9A.6). | **RULED 2026-10-07 (74 round 2):** socket placement uses a strict surface pick that REFUSES when nothing is hit (e.g. the proposed `PickSurface` on `ITheatreViewportService`); never `GetDropWorldLocation`'s plane fallback. | closed |
| Q16 | **Camera mode with a Route take active.** Record in Camera mode deactivates the camera's active take, so a hand-authored Route take is switched off (not deleted); the take sheet's Delete would delete a Route take (§9A.5). | **RULED 2026-10-07 (74 round 2):** Camera mode shows Route takes switch-only: no Delete, no edit (edit only in Blocking). Record in Camera mode deactivating a Route take is accepted as normal take switching. |

**Opened by the ADR 67-70 ratification (2026-10-08):**
| Q | Question | Recommendation | Blocks |
|---|---|---|---|
| Q17 | **Rename path.** R67-2 / R69-2 / R70-1 assume "the rename path keeps stored prim paths current", but NO rename path exists: `RequestRename` ships disabled (`TheatreUsdStageSync.cpp:472-476`, `TheatreUsdStageSync.h:27`, RISK-4) and no `rename_prim` / `move_prim` exists in `theatre_py` (grep-verified). Is building `rename_prim` (and enabling `RequestRename`) in this track's scope? | **OPEN — not resolved here.** Architect proposal / plan default: ship the prefix-rewrite helper (§4.1) unwired; until a rename atomic exists every rename is loud ORPHANED / LINK_BROKEN / primPath-unresolved. Nothing is silently kept. | Nothing in v1 (the loud states are the safety net); blocks the "renames carry places along" behaviour of the ratified amendments. | closed |
