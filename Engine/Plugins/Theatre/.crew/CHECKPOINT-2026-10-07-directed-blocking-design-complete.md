# CHECKPOINT 2026-10-07 — Directed blocking + Route take + Blocking mode: DESIGN COMPLETE — RESUME HERE

Supersedes `CHECKPOINT-2026-10-06-directed-blocking-design.md` (still valid for history, verified facts and the
model summary). **No code, content, theatre_py or config has been changed on this track. Nothing committed.**
Design-only instruction stands until the lead lifts it.

## Documents (all in `.crew/design/`)
| Doc | What | State |
|---|---|---|
| 65 | Brief | done |
| 66 | Architecture, incl. §9A Blocking-mode shell + build phase U1 | done; questions Q1–Q16 all closed |
| 67 | ADR place-with-slots (sockets / moment spots / group marks) | **PROPOSED, awaiting ratification** |
| 68 | ADR moment storage (per-shot direction file; intent only) | **PROPOSED** |
| 69 | ADR route marks / beats / leg events (endBehavior Stop/Walk on, per-leg orient) | **PROPOSED** |
| 70 | ADR Route take data model + camera channels + operator layer | **PROPOSED** |
| 71 | Spike plan (S0-D ground-probe diagnostic FIRST, then hand-off, ragdoll, coupled MMI, layers) | done |
| 72 | build_camera_move change spec (the LEAD implements it) | done |
| 73 | Lead rulings rounds 5–6 (sim range, ground probe, pure MMI, save flag, moving sockets, Q4/Q10/Q11) | done |
| 74 | Blocking-mode shell rulings B1–B6 + round 2 (Q12–Q16) | done |

Canvas: https://claude.ai/artifact/QfXiZYyK2uw6VmdYE4jp3z. **Page 5 (M1–M6) is the current UI.** Pages 1–4 hold the
card content and option history.

## Blocking-mode shell (rulings 2026-10-07)
- Blocking is a mode with **only a Close (Esc)** button. No Layout/Blocking/Camera switch, and no interaction with
  the Set Design / Shot Design toggle. The outliner is hidden in-mode.
- The GenAnim card becomes a **tray docked above the timeline** (cast strip + Scene / per-actor tabs, collapsible).
- **Cast picker** in the tray. The cast is seeded from the selection, else the shot's last cast, and persisted
  per-user per-shot (NOT USD). Islands stay derived (65-R4).
- **Timeline = the camera console's `SCameraConsoleTimelineBar`**, reused (proposal: promote it + its lanes to
  Public and parameterise them; don't copy). Additions: one row per cast member, pre/post-roll hatch, moment spans,
  beat segments when the tray is collapsed. **Record = Bake** (an operator pass has its own control).
- **Camera mode stays separate** (framing). Animated cameras join the Blocking cast. Camera mode shows Route takes
  switch-only.
- Sockets use a **strict surface pick**: `GetDropWorldLocation` silently falls back to a plane
  (`ITheatreViewportService.h:421-425`).

## ADRs RATIFIED (lead, 2026-10-07), each with amendments that override its body
| ADR | Amendments |
|---|---|
| 67 place-with-slots | R67-1 sit seats re-snap to the anchor's real surface + surface-contact check; R67-2 Theatre's rename path rewrites anchorPath |
| 68 moment storage | R68-1 island bake records in a separate DERIVED file per layout version; R68-2 split-shot constraints (FIX POINT: coverage across shots, near term = a split-shot feature in Scene mode) |
| 69 marks/beats/events | R69-1 leg-event crossing derived from leg × obstacle unless pinned; R69-2 rename rewrites ALL stored prim paths; C69-1 untilShotEnd = through the sim range |
| 70 Route data model | R70-1 stable slot key assigned at creation (no leaf-name coupling, no collision refusal); C70-1 re-home GenAnim's character activation machinery before deleting the take type |

Doc 66 has not been re-folded with these amendments. They live in the ADRs and win on conflict; a fresh architect
pass can fold them into 66 when the build plan is drawn up.

## RESUME — next actions
1. ~~Ratify ADRs 67–70~~ **DONE 2026-10-07.**
2. **Spike S0-D** (ground-probe diagnostic: log `Hit.GetActor()` on the settle trace), then S1+ per doc 71. This needs
   a small diagnostic code change, so the lead lifts design-only or makes it himself.
3. The lead implements doc 72 (camera spec) in theatre_py.
4. After 1 + 2: hand docs 65–74 to the orchestrator for a build plan (phases incl. U1 shell).
