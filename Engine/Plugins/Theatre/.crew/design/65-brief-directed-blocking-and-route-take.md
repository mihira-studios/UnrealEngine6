# Brief: Directed blocking — beats, moments, sockets, groups — on one Route take

Ideation 2026-10-06, lead + Claude. Status: BRIEF. **Design only. No code changes** (lead, 2026-10-06:
*"hand it to the architect for just design, no code changes please"*).

Wireframes (the UX source of truth for this brief): https://claude.ai/artifact/QfXiZYyK2uw6VmdYE4jp3z
- Page 1 "Single actor": options A–H. Chosen: **B** (beat stack), **C** (leg events), **F** (viewport targeting),
  **E** (timeline as the read view). Rejected for v1: A (one action per mark), D/D2 (graph), G (prompt, later).
- Page 2 "Ensemble": N1b + N1c (replace N1), N2–N11.
- Page 3 "Route take": W1–W3.
- Page 4 "Camera routes": C1.

Provenance rule: **RULED** = the lead's decision in this session (verbatim where quoted). Everything else is
Claude's proposal, labelled as such, and is the architect's to validate or overturn.

Builds on and partly supersedes: doc 51 (GenAnim brief), 53 (GenAnim architecture), 52 (waypoint research),
**64 (shot simulation brief)**. Doc 64's planned "65-architecture" is subsumed by this brief; the architect's
output for both is 66+.

## Problem
A Manny on a mark can only stand, idle and turn. A director cannot say "turn, idle around, then sit on that
bench", "vault the low wall on the way", or have two characters talk, shove or fight. Every take solves alone,
so nothing can interact. Props and cameras move through a separate Waypoint take that shares none of this.

North star (lead): *"we would ideally like to sim a fight scene between two characters"*, including talking,
turning, looking at, fighting and waving. And the system *"should still ideally handle individuals"*.

## The model (Claude's proposal, accepted as the UX basis)
Three nouns plus one take type. No node graph.
1. **Beat**: an ordered step ONE actor does at a mark (turn, idle, look around, sit on…, stand up). Hold becomes
   derived (sum of beats). Elastic beats absorb slack, and a final beat may run "until shot end" (board B).
2. **Leg event**: something that happens ON the leg between marks (vault, hurdle, mantle), offered when the solve
   finds a low obstacle on the leg's line. Navmesh routing would go around it, so the director places it (board C).
3. **Moment**: a beat shared by 2+ actors (talk, face each other, shove, tackle, takedown, fight, vehicle vs
   pedestrian). It has **roles** (speaker/listener, attacker/victim, vehicle/pedestrian) and a **spot** with one
   slot per role. It appears as a linked chip in each participant's beats.
   **Sync rule: a moment starts when every participant is in its slot.** Early arrivers wait (fillable).
   A fight = one moment holding an ordered list of exchanges, roles swappable per exchange (N4).
4. **Group**: a named set of actors sharing marks. A group mark = a spot with N formation slots (reuses the BUILT
   formation pathing). Members can break out and rejoin. A group can fill a moment role ("onlookers watch") (N6).
5. **Route take**: the ONE take for anything that moves: characters, props, cameras (page 3–4).

Unifying idea (Claude): **sockets, moment spots and group marks are all "a place with slots"**: one schema.

## Rulings (lead, 2026-10-06)
| # | Ruling | Door |
|---|---|---|
| R1 | Actions on marks re-enter scope (doc 51 cut them). Gaits are *"done; they may possibly need tweaking and bug fixing but for most part they are done."* | — |
| R2 | **Root-motion hand-off spike FIRST**: the driver must yield the transform to a montage (sit, vault, paired interaction) and take it back. This contradicts the 2026-09-22 "C++ owns the transform, animation cosmetic" ruling for the montage's duration. | spike gate |
| R3 | **Seats are dynamic per-shot SIT SOCKETS**, placed by right-click on any surface of sittable height. Nothing is written into the asset. (Lead rejected Claude's "asset ships slots" reading: *"noooope. i probably imagined this to be a dynamic socket like thingy, which could be placed on any actor of sittable height by right clicking"*.) Example need: sitting on a wall. | **one-way (socket schema)** |
| R4 | **Solve islands accepted.** Actors linked by a moment or group (or a prop that looks at an actor) are co-simulated together. Everyone else keeps doc 51 D11 isolation. Islands are derived, never authored. | two-way |
| R5 | **Content stages**: 1 = shipped GASP content; 2 = bought animation packs; 3 = generative, preferably Epic's experimental generative animation plugin. Moment kinds = roles + a provider; stages add providers, not UI. | two-way |
| R6 | Graph rejected as the primary editor (lead: the mock *"is going to look complex"*). **N1b scene card (moments only) + N1c partner ribbon** replace N1. | two-way |
| R7 | Moment placement: **drag-to-meet** (drag one actor's mark onto another actor), plus right-click ground "Moment here", plus actor → "Interact with…" (N10). | two-way |
| R8 | **Fall endings = option A**: physics ragdoll for the fall only, baked once, then a shipped get-up montage. This is an explicit exception to doc 64 R3 (no physics); vehicles stay kinematic. Variance between rebakes is acceptable per doc 51 D12. | spike gate |
| R9 | **Waypoint + GenAnim merge into the Route take** (confirms doc 64 R7). **No Waypoint takes exist on live shows: the Waypoint take type is DELETED, not migrated.** | two-way (no migration) |
| R10 | **Cameras get marks** on the same Route take (Body = Camera). Plain marks and legs, no special camera leg types (the orbit/spiral leg was explicitly dropped). | two-way |
| R11 | Pushbacks on cameras accepted: the agent camera surface needs roll; define the up-vector rule near vertical. **The lead implements the `build_camera_move` changes himself after the architecture pass**; the architect specifies them, does not make them. | — |
| R12 | Lead *"like[s] the card"* (C1). | — |

Carried, still in force: doc 51 D2/D17 (USD is the source of truth, per-character genanim file referenced into
edits), D12/D14 (no reproducible rebakes; chooser randomness accepted), doc 64 R1 (camera solved after the sim),
R2 (per-actor authoring, derived per-shot result), R5/R6 (pre/post-roll, start mark = position at first frame).

## Verified facts (from asset name tables and source, 2026-10-06; architect: re-verify before relying on them)
- **Traversal content** (TheatreLocomotion): vault, hurdle, mantle (walk/run/stand, ~1.0 m class), climb, catches.
- **Bench sit** (SmartObjects/Bench): into-sit from F, BL, BR, L90, R90 × L/R foot; seated idle loop; out-to-stand.
  `BP_SmartBench` is a UE actor and never reaches the USD stage, so it is not usable as-is.
- **Paired interactions (MMI)**: shove, tackle, takedown, each A (attacker) / V (victim) × F/B/L/R ×
  stand/walk/run. `PSIA_*` interaction assets, `PSS_CharacterInteraction` schema, `BP_NotifyState_MMI_MotionWarping`
  / `_MMI_IK`. The ABP interface has `Get_MMIResult`, `Update_MMIConstraints`, `Get/Set_InteractionTransform`.
- **Every paired interaction ends in ragdoll.** `BP_AnimNotify_TriggerRagdoll` is on the shove V, takedown V,
  tackle V **and tackle A** montages. It casts to `SandboxCharacter_Mover_Ragdoll`. Theatre's pawn is a different
  class, so it is *inferred* (not run) that in our bake the notify silently does nothing and the body freezes
  mid-fall. Get-up montages exist: `Animations/Ragdoll/AM_M_ragdoll_getup_{roll_L,roll_R,stand_F,stand_B}`.
- **No content for**: punch, block, dodge, hit-react, wave, talk gestures, lean, pick-up.
- **`animlib.build_camera_move`** (theatre_py): per-frame samples `{frame, position, aim, focal_mm,
  focus_distance_cm}`. Orientation via `_camera_move_samples.ue_quats`: look-at with up biased to +Z. **No roll**;
  singular when aiming straight up or down.
- Waypoint take (doc 52): centripetal Catmull-Rom, arc-length constant speed, full-3D points, per-take auto-orient
  + rotation offset, ghost-mesh preview, any xform prim, data in the shot uasset. The stale-sublayer eviction it
  shares (`remove_camera_take_sublayer`, used by three take types) must survive the deletion.

## Goals
- A director can chain beats at a mark, place leg events, sit on a socket, and author 2-actor moments (talk, face,
  shove, takedown, tackle) and groups, without a node graph and without touching the console.
- One Route take moves characters, props and cameras: Body from the prim (Character / Prop / Camera), Path per leg
  (Navmesh / Direct curve).
- Islands co-simulate on one fixed-step clock; non-island actors stay isolated (D11).
- Everything authored lives in USD and is agent-addressable through `theatre_dispatch`.
- Missing content is visible (disabled entries with a reason, labelled placeholders with a render burn-in),
  never hidden.

## Non-goals (v1)
- A node-graph editor. Cross-character cues other than the moment sync rule (D2's "wait for cue" belongs to doc 64 events).
- Generating motion (stage 3). Lipsync / face. Upper-body gestures beyond look-at **until the layer spike passes**.
- Physics beyond the R8 fall exception. Vehicle dynamics. Props on navmesh (car on roads): the card allows it, not built.
- Director prompt (G), agent camera ambiguity UX, "Fit marks" from VCam recordings: later.
- Skeletons other than Manny.

## Constraints
- USD layer rules (CLAUDE.md): master = static skel binding; lay = payload only; scene_clips = pure ClipsAPI;
  interactive edits → `..._lay_{ver}_edits.usda`. Per-character genanim file referenced into edits (D17).
- UE conventions on the agent surface. HITL confirmation before stage-mutating agent calls (memory).
- Editor-world fixed-step bake (`UTheatreGenAnimBaker` is the seed per doc 64). Lead owns builds and visual QA.
- `cam_sc_01` (scene camera) is never edited. Camera moves are takes, never edit-target time samples.

## Key decisions the architect must make (one-way doors first)
1. **Place-with-slots schema (one-way).** One USD shape for sit sockets, moment spots and group marks: parent prim
   path + local offset, slots (transform, facing, role), validity data. Orphan behaviour (ORPHANED, loud, never
   re-attached). Where it lives: per shot, with the shot's takes.
2. **Moment storage (one-way).** Moments belong to no single actor (D17 files are per character). Proposal
   (Claude): a shot-level moments file, referenced into edits and addressed by participants via stable ids.
3. **Beat / leg-event schema (one-way)** inside the Route take file: ordered beats under marks, events under legs,
   mark format = 3D position + height mode (ground/free) + hold + face (answers doc 64 Q3).
4. **Route take data model**: Body derived from the prim; Path per leg; camera channels (aim, roll as a plain
   unwrapped angle with its own ease, focal, focus); operator layer storage.
5. **Island solve**: derivation rules, one clock per island, how a derived per-island result activates (doc 64 Q4),
   staleness propagation (an edit re-sims its island only; a camera aimed at an actor goes stale, never couples).
6. **Montage hand-off in the bake** (R2) and **ragdoll fall in the bake** (R8): mechanism, capture, and get-up
   selection (face up / face down). Both are spike gates before anything builds on them.
7. **Content providers**: a moment kind = roles + provider (clip set / pack / generator); availability and
   placeholder semantics; slot spacing taken from paired clips.
8. **Socket validation data**: the sittable height band, depth and approach clearance **measured** from the bench
   clips + warp limits (like the gait profile), not chosen.
9. **Waypoint deletion plan**: what is removed, what shared code survives, and the day-one Route feature checklist
   (board W2).
10. **`build_camera_move` change spec (deliverable for the lead, R11)**: the exact agent-surface changes (roll
    channel, up-vector rule, and anything else the Route camera needs) written as a spec the lead implements.

## Risks & open questions
- **KILL SHOT 1 — montage root-motion hand-off in the fixed-step editor-world bake** (R2). Sit, vault and every
  moment depend on it. Same unknown as doc 64 Q5.
- **KILL SHOT 2 — two coupled characters under Motion Matched Interactions on one faked clock**: determinism
  and stability are unmeasured. Keep the root-trajectory diagnostic per island (D12/D14).
- Ragdoll inside the bake (R8): physics on the editor-world fixed step is unproven.
- Upper-body layering (look-at, talk, watch) over the motion-matching ABP: unproven, and needed by N5/N6.
- Content: a real fight needs stage 2. A generator only helps fights if it does two characters (unverified).
- The generative plugin: name, contract and capabilities unverified. Do not design to it.
- Doc 64 Q1 (stop-mark meaning at shot end) is still open.

## Acceptance criteria (Claude's proposal)
- One Manny: turn → look around → sit on a socket placed on a wall → seated to end, baked and scrubbable; hold
  derived; socket validity shown; marks hit per doc 51 tolerances.
- A leg vault over a ~0.9 m obstacle the navmesh routes around.
- Two Mannys: drag-to-meet → Talk (timing only until the layer spike) → shove (paired clip) → fall (ragdoll, R8)
  → get-up; the early arriver waits; editing either re-sims that island only; a third solo actor's bake is
  byte-unchanged.
- A prop on a Route take with free height, easing and look-at an actor; a camera Route take (C1) that writes a
  registered camera take and goes stale when its aim target is re-baked.
- The Waypoint take is gone; every W2 checklist feature works on a Route take.

## Suggested next step
Hand to **architect** for design only: architecture doc + ADRs for decisions 1–4 (one-way doors), the spike plan
for R2/R8 and the layer spike, and the `build_camera_move` change spec for the lead. Disciplines: Unreal (Route
take, card, bake, islands, sockets), Python/USD (schemas, dispatch atomics, camera surface).
