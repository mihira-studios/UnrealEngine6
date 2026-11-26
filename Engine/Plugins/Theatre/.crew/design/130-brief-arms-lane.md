# Brief: the Arms lane - timing a character's upper body on the choreoGRAPH timeline

Status: BRIEF (ideation 2026-11-23, lead). Not designed, not built. Next: architect. Order (lead): this lane FIRST, a signed-off
low-ready stance AFTER. A tool to pose a whole character intuitively is DEFERRED ("record this for later").

## Problem
Upper-body direction (stances, actions, gestures, posed hands) is authored on the mark cards / the tray's Arms row (2026-11-19),
which the lead calls "horribly clunky": these items play as a LAYER over whatever the body does, but the UI makes them look like
beats on a mark. Driving script (live): the hero stands over a kneeling thug, looks down, slowly raises the gun to his head, fires.
Nobody moves - so the layer is ordered by TIME, not by marks or position along a path.

What exists (code, 2026-11-23): upper-body items are already a separate list on the take (not beats), timed from the shot start or a
mark's arrive / leave + an offset, with blend-in / blend-out; kinds stance (hip / ads; carry held back), action (per-weapon clips),
gesture incl. `pose` (hand left / right / both, target `self:x,y,z` body-relative or `point:x,y,z` world-pinned or a prim, ten finger
curls). Evaluated ONLY inside the bake (`TheatreUpperBody::Evaluate`, Control Rig `CR_Theatre_UpperBody` hand goals, straight wrist,
reach clamp). No elbow / wrist control. Gestures are agent-only. A prim target is read ONCE at bake start (its centre).

## Goals
- One lane per cast character on the choreoGRAPH timeline (under the bar with Play / Record): every upper-body item is a block.
- Add at the playhead (+ Stance / + Action / + Pose ...); drag to move, drag edges to resize, drag fade handles ("slowly raises" =
  a long fade-in); snap to a mark's arrive / leave (stores "from m003 arrive + 0.2 s", follows a re-timed route); off a mark =
  seconds from the shot start. Both anchors already exist in the data - no new timing storage.
- Every edit = one Ctrl+Z through `UTheatreRouteEditService` (`add/set/remove_route_upper_item`, as the Arms row does).
- Pose anchors the lead asked for: hand placed in 3D, then (a) kept relative to the body, (b) pinned in world, (c) attached to another
  character's bone (hand on a buddy's shoulder while both walk markN -> markN+1).
- Aim at a BONE (the thug's head), not a prim centre.
- Mark cards (and the 2026-11-19 Arms row) stop editing upper-body items; the lane replaces them.

## Non-goals (v1)
- Full-body posing (deferred by the lead). Elbow / wrist / spine control. Keyed arm animation (X at 2 s -> Y at 3.5 s interpolated):
  a pose is a held span with fades.
- The low-ready stance itself (next, separate: needs a real clip + sign-off). Head look-at (`lookAt` beat is not bakeable today) -
  the lane should be able to show it later, not build it now.
- A "pose mark" in the route (rejected: a mark at the same spot breaks legs, row matching by mark order, sync, traversal pins).

## Users & key scenarios
- The execution script: one-mark standing take; lane: hip from the start, ads from 1.0 s with a 2 s fade aimed at `thug#head`,
  fire at 3.2 s. Play shows it.
- Hand on a buddy: pose block from m003 leave to m004 arrive, right hand on `manny2#clavicle_l`; both characters walk together.
- Hand trailing a wall while passing: world-pinned pose, short span; the tool warns when the reach clamps.

## Constraints
- USD backward compatibility (doc 105): the new target type (a bone on another character) is authored USD - additive (absent =
  today), old takes byte-identical, fixture test; fingerprint key only on takes that use it; the architect proposes the exact
  string form (e.g. `char:<prim>#<bone>`) for lead ratification BEFORE any write (one-way door).
- A bone target on another character = a take dependency like "Arrive with" / takedowns: the touched / aimed-at character records
  first, Play / Record order it first, the bake refuses when it has no playing recording ("record Thug1 first"), its recording enters
  the dependent take's input hash. One-way: the touched body does not react.
- The lead builds; agents never build / bake / record / accept. Full pasteable command blocks for anything in the editor.

## Key decisions & rationale
- Time-based lane, not path pins or pose marks (lead's script has no movement).
- Snapping to marks is an anchor choice, stored with the existing fields.
- The 2026-11-19 Arms row is superseded (my call, lead's direction: "putting these up as beats on a mark is extremely cumbersome").

## Risks & open questions
- **KILL SHOT - no live preview.** The arm result exists only after a bake (Play simulates, ~seconds). Dragging hand handles blind
  is useless. Architect must choose: (1) run `Evaluate` + the rig live on the DISPLAYED character over its recording at the scrubbed
  frame (honest; the displayed mesh is USD-driven, not the sim proxy - risky), or (2) a ghost arm / ghost character solved live,
  the real one updating after Play (cheaper). Recommendation to test first: whether (1) is feasible; if not, ship the lane with
  blocks + a visible hand-target marker and live ghost in a second step. Decide before building pose handles.
- World-pinned poses over-reach as the body walks; show the reach while dragging; amber when it clamps.
- Hand-on-buddy needs the two to walk side by side: the tool should offer to tie them (Arrive with at both ends + matched pace,
  one Ctrl+Z, reported) - lead's call, default ON was proposed and not yet answered.
- Lane on the existing timeline bar vs a panel in the tray: where the timeline widget can host per-character lanes.
- Agent surface: the choreoGRAPH agent keeps authoring the same items (proposal mirrors); the lane must render agent ghosts.

## Acceptance criteria
- The execution script authored entirely on the lane (no mark card), Play shows the slow raise aimed at the head and the shot.
- Every lane edit is one Ctrl+Z; snapping stores a mark anchor that follows a re-timed route.
- Old takes and takes without the new target bake byte-identical; GenAnim gate sh001 md5 `5bc2920f` unchanged.
- Bone target: the hand / aim follows the other character's recorded bone on every frame (measured from Record, < 2 cm at the hand
  when in reach), refused with a plain reason when that character is not recorded.

## Suggested next step
Hand to orchestrator -> architect: answer the preview kill shot first (a short feasibility read of driving the displayed character's
arms live), propose the bone-target string for ratification, then slices: Python (target parsing, dependency + hash, problems),
Unreal (bake per-step bone sampling, Play / Record ordering, the lane widget, viewport hand handles, retire the Arms row), tests.
