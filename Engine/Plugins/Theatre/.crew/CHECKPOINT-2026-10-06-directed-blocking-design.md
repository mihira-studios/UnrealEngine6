# CHECKPOINT 2026-10-06 — Directed blocking + Route take: DESIGN PASS COMPLETE — RESUME HERE

Session: ideation → wireframes → brief → architect (design only). **No code, content, theatre_py or config was
changed.** Only design docs and the wireframe canvas were written. Nothing was committed.

## Where things are
| Artifact | Location | State |
|---|---|---|
| Wireframe canvas (4 pages) | https://claude.ai/artifact/QfXiZYyK2uw6VmdYE4jp3z | final for this pass |
| Brief | `.crew/design/65-brief-directed-blocking-and-route-take.md` | done (absorbs doc 64's planned 65-architecture) |
| Architecture | `.crew/design/66-architecture-directed-blocking-route-take.md` | done, rounds 5–6 folded in |
| ADR place-with-slots (sockets, moment spots, group marks) | `.crew/design/67-ADR-place-with-slots-schema.md` | **PROPOSED, awaiting lead ratification** |
| ADR moment storage (per-shot "direction file") | `.crew/design/68-ADR-moment-storage-direction-file.md` | **PROPOSED** |
| ADR route marks / beats / leg events | `.crew/design/69-ADR-route-marks-beats-leg-events-schema.md` | **PROPOSED** |
| ADR Route take data model + camera channels | `.crew/design/70-ADR-route-take-data-model-and-camera-channels.md` | **PROPOSED** |
| Spike plan | `.crew/design/71-spike-plan-directed-blocking.md` | done; S0-D first |
| build_camera_move change spec (the LEAD implements it) | `.crew/design/72-spec-build-camera-move-roll-and-up-rule.md` | done |
| Lead rulings rounds 5–6 | `.crew/design/73-addendum-lead-rulings-round5.md` | done; no open questions |

## Update 2026-10-07: the Blocking mode shell
- New canvas page 5 (boards M1–M6) + `.crew/design/74-addendum-blocking-mode-shell.md` (lead rulings B1–B6):
  - Blocking is a MODE (outliner hidden in-mode only).
  - The GenAnim card becomes a TRAY docked above the timeline.
  - Cast picker in the tray (islands stay derived).
  - The timeline reproduces the camera console's `SCameraConsoleTimelineBar`; Record = Bake.
  - Camera mode stays separate; animated cameras join the Blocking cast.
  - Viewport height acceptable.
- Folded into doc 66 (§9A, build phase U1). Timeline reuse proposal: promote `SCameraConsoleTimelineBar` + its lanes
  to Public and parameterise them.
- Round 2: Q14 no mode switch, only Close (Esc). Q12/Q13/Q15/Q16 ruled as recommended. **No open questions.**

## Canvas pages
1. Single actor: options A–H. Chosen **B** (beat stack) + **C** (leg events) + **F** (viewport targeting) +
   **E** (timeline as the read view).
2. Ensemble: **N1b** scene card (moments only) + **N1c** partner ribbon (replace N1), N2–N11, **N9 sit socket**,
   **N10 drag-to-meet**, **N11 ragdoll ruling**.
3. Route take: W1 prop route, W2 Body×Path + Waypoint deletion checklist, W3 prop in a moment.
4. Camera routes: **C1** only (plain marks; aim/roll/focal/focus channels; operator layer). The lead "likes the card".

## The model in one paragraph
**Beat** (one actor, ordered at a mark, hold derived) · **Leg event** (vault/hurdle/mantle on the leg) ·
**Moment** (multi-actor beat with roles + a spot; starts when all are in slot) · **Group** (shared marks with
slots) · **Route take** (one take for characters, props and cameras; Body from the prim, Path per leg:
navmesh/direct). Sockets, moment spots and group marks share ONE place-with-slots schema. Actors linked by
moments/groups form derived **solve islands**. Look-at props, moving-socket sitters and camera aim DEPEND on an
island, they never join it.

## Lead rulings this session (all in 65 / 73)
- Actions back in scope; gaits done (tweaks only). Root-motion hand-off spike first.
- Seats = dynamic per-shot sit sockets, right-click on any sittable surface; nothing written to the asset;
  moving anchors allowed (stationary until seated).
- Solve islands override 64-R2's whole-shot re-sim.
- Content stages: 1 shipped GASP → 2 bought packs → 3 Epic's generative plugin (unverified).
- Graph rejected as primary editor; drag-to-meet for moments.
- Fall endings = ragdoll baked once + get-up (an R3 exception).
- **Waypoint AND GenAnim takes deleted, no migration** (none on live shows).
- Cameras get marks (no special orbit/spiral leg).
- v1 interactions = **pure MMI**; moments store intent only, the MMI choice lives only in the bake record (keeps it reversible).
- Sim range `[first−5s, max(last+5s, settle)]`, cap +15 s; last mark **Stop / Walk on**; walk-on actors excluded from settle.
- `save: bool = True` flag on every authoring atomic. MMI pair-search timeout 2 s.

## Verified facts worth not re-deriving
- Every paired interaction (shove V, takedown V, tackle V **and A**) fires `BP_AnimNotify_TriggerRagdoll`, which
  casts to `SandboxCharacter_Mover_Ragdoll`. Get-up montages exist in `Animations/Ragdoll/`.
- Shove = stand only, tackle = run only, takedown = stand/walk/run (architect correction).
- Drop/rise at start/stop: the mark spheres are `ECR_Ignore` (`TheatreGenAnimMarkHandle.cpp:36-37`), but the
  ground probe is an object-type trace (`TheatreNavDriverComponent.cpp:676`) whose ignore list holds only the
  owner + characters (`:655-664`). Read from source, NOT yet observed running.
- Theatre.exe selects via hit proxies (`Programs/TheatreEditor/.../TheatreViewportClient.cpp:286-331`), so
  NoCollision handles stay selectable.
- `build_camera_move` has no roll; up is fixed toward +Z (flips up to 180° near vertical).
- Formation pathing refuses when authored marks exist (`TheatreNavGroup.cpp:2941-2953`), so group marks need real design.

## RESUME — next actions (all the lead's)
1. Ratify (or amend) ADRs **67–70**: the one-way doors.
2. Run spike **S0-D** (ground-probe diagnostic: log `Hit.GetActor()` on the settle trace), then S1+ per doc 71
   (montage hand-off, ragdoll in bake, coupled MMI, upper-body layers).
3. Implement the doc 72 camera spec in theatre_py.
4. After ratification + spikes: hand 66–73 to the orchestrator for a build plan.

## Process notes
- The lead's "try doing X" asides can be rhetorical (memory: feedback_lead_rhetorical_asides). This session's
  agent camera paper test was an over-literal read and was removed.
- Design-only instruction stands until the lead lifts it.
