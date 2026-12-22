# Brief: Loosen a group (choreoGRAPH) - natural variation for characters moving together

Status: BRIEF (ideation 2026-11-20, lead). Not designed, not built. Next: architect.

## Problem
A group of characters sent from A to B in choreoGRAPH moves in lock-step and reads as one animation copied N times. Measured cause, from
code (2026-11-20): the Route path has NO source of variation (no jitter / seed / stagger outside the group-nav corridor stagger). Every
character leaves START on the same step, cruises at the same speed in the same gait, and motion-matches against the same database from the
same idle, so the strides are in phase too; followers are re-timed to land within one frame of the leader at every synced mark.
Lead's pain points: (1) all set off on the same frame, (2) strides in phase ("marching band"), (3) all arrive on the same frame.
(3) stays the director's job via the existing settings (sync choice, Arrive-with offsets) - out of scope here.

## Goals
- One action ("Loosen") makes N selected characters read as individuals: staggered departures and visibly different walking speed /
  cadence, without the director placing anything by hand.
- Loosen more / Loosen less to dial it; Loosen less to zero = exactly the take as before (attributes cleared, byte-identical).
- Every value Loosen writes is VISIBLE and EDITABLE per character (the director's word is gospel - Loosen suggests numbers, never hides them).
- Deterministic: Play and Record give the same result; the same press on the same takes gives the same numbers.
- Cast view: with 2+ characters selected together, show only their lanes (with a "show all" toggle); the Loosen controls live in that header.

## Non-goals
- A separate arrival-variation control (arrival moves only as the consequence of Loosen - see Loose sync).
- Random / emergent behaviour, a hidden seed, a re-roll button.
- A STORED group. Groups stay the selection (shell state), per the earlier ruling; nothing about "who is together" is saved.
- Path variation (lateral wander, uneven spacing), avoidance, contact.
- New locomotion clips or gait sets; a "walk on" last mark (separate: the bake refuses it today, see below).

## Users & key scenarios
- Director in the tray: select 4 Mannys (cast view collapses to their 4 lanes) -> Loosen -> Play: they leave over ~0.5 s, walk at slightly
  different paces, still meet at the stop. Loosen more twice -> more spread. Edit Manny3's start delay by hand -> kept.
- choreoGRAPH agent: "make the squad look less robotic" -> proposes the same values (proposal mirror; never bakes / records / accepts).

## Constraints
- USD backward compatibility (doc 105): the new values are authored USD. Precedent "Arrive with" / `alreadyDown`: additive optional
  attributes, absent = today's behaviour, older builds ignore them; fingerprint key ONLY on takes that carry a value (`;loose=...`), so no
  existing take reads out of date. Old-format fixture test in the same change.
- One fingerprint rule (`CompareSolverFingerprints`); preview and bake run the same function (as the sync re-time does).
- Tray edits through `UTheatreRouteEditService` / group service; one press = one Ctrl+Z across all selected takes.
- Pace must stay inside the character's gait band (never tips a walk into a jog in motion matching's eyes).
- Lead builds; agents never bake / record / accept.

## Key decisions & rationale
- **Values per take, not per group** (lead 2026-11-20, "loosen thing is fine"): each character's take carries `start delay` (s, leaves
  after the others; on START) and `pace` (± % on its cruise speeds). One-way door: names / placement of the attributes - architect to
  propose, lead to ratify before any write.
- **Loosen more / less scale the existing values** (×1.5 / ÷1.5); no stored "amount". The first Loosen from zero derives values from a
  stable hash of each take id (who leaves last / walks slowest is stable while dialling). Two-way door: the ranges (starting point
  0-0.5 s delay, ±5 % pace) are tuned on the lead's first look.
- **Loosen also sets the selected group's sync to "stops"** (lead: "b") - re-applied through `apply_route_row_sync`, the existing path.
- **Cast view filters to the selection** when 2+ are selected together; "show all" toggles back. Shell state only.

## Loose sync (lead 2026-11-20: "if i loosen the start, it should affect the arrival too ... build an override")
- A loosened follower's sync target ALLOWS FOR the lateness its own Loosen values cause: target = leader's arrive + its explicit
  Arrive-with offset + the lateness its start delay and pace produce on that stretch (computed from the plan, never stored - one source of
  truth; a hand-edited delay moves the arrival with it). The re-time corrects only drift beyond that (path length, turns).
- Allowance CAPPED (starting point 0.5 s; scales with Loosen more / less) so a long walk gives a loose group, not stragglers.
- Every DEPARTURE from a STOP is loosened too, not only START (otherwise the group re-locks after every hold): per-stop delay from the same
  stable hash (varies who leaves last), allowed for at the next synced arrival the same way.
- This resolves the earlier kill shot (sync re-time erasing pace): pace now survives up to the cap. Arrival variation is therefore IN
  scope, but only as the consequence of loosened starts / pace - not as a separate control.

## Risks & open questions
- The allowance must be computed identically in preview and bake (the one re-time function) and enter the follower's input hash, so a
  leader's arrival change and a Loosen change both re-check followers exactly as today.
- Cap behaviour: hard clamp vs soft (a smooth knee) - two-way door, tune on the lead's first look.
- Stride phase is the real tell; a start delay alone gives TIME-SHIFTED clones (same sway, shifted). Must be measured, not assumed.
- Start delay vs the elastic beat on START that already absorbs early followers - ordering / double-counting.
- Pace near a gait boundary; pace on a leg with an explicit gait or authored travel time (authored time never flexes - leave it alone?).
- Leaders: does Loosen touch the leader (delay / pace) or only followers? Leader changes cascade re-checks to every follower.
- Agent surface: proposal mirror + skill note (`choreograph-multi-character`).

## Acceptance criteria
- Old takes (no attributes) bake byte-identical; GenAnim gate sh001 md5 `5bc2920f` unchanged; fixture test for an old take.
- 4 characters, one Loosen, Play: departure steps all differ; per-character mean cruise speed differs between characters on at least the
  legs (pace survives up to the cap); first-footfall times differ pairwise by >= 2 frames; each follower arrives at its synced stop at
  leader + offset + its capped Loose allowance, within the existing one-frame tolerance (or amber as today); departures from every
  STOP differ too.
- Play then Record reuse Play's result (same input hash); Loosen less to zero clears every attribute and returns the original hashes.
- Loosen / more / less are each one Ctrl+Z; values visible + editable on each tab; cast view shows only the selected lanes.
- Console twin (`Theatre.Blocking.Group.Loosen more|less|clear`) for unattended verification.

## Related findings from the same session (not this feature)
- Fixed (unbuilt): a stance from the shot start / to the take end no longer blends to the plain walk on the shot's first / last 0.25 s
  (`TheatreUpperBody::HoldOpenStanceEdges`, `route-upper/6`).
- An artist's "walk on" last mark refused the bake for every character (by design today: the solver always stops on the last mark).
  The tray now labels it "Walk on (won't record yet)". Baking walk-on is a separate feature if wanted.

## Suggested next step
Hand to orchestrator -> architect: resolve the kill shot with a numbers spike (re-time vs pace on cor sc_02 sh002, 4 characters), propose
the attribute names / placement for lead ratification, then slices: Python (take attrs, `apply_route_loosen`, proposal mirror, preview
re-time), Unreal (solver / bake, fingerprint, group service + tray header + cast-view filter, console twin), tests.
