# 101 — P3: convoy follow-the-leader for choreoGRAPH prop takes (BUILT in Python + C++ code key, UNBUILT C++)

Status: 2026-11-03. Python built and tested headless (Python313 / pxr 0.26). C++: one code key + two automation tests, NOT compiled.
Nothing run in the editor. `theatre_py` paths relative to `C:\dev\python\theatre_py\python\`; plugin paths to the plugin root.
Every decision below is a **MAIN-AGENT default** (the brief delegated them; none is a lead ruling). Deadline Friday 2026-11-06.

## 0. Rulings this builds on (not re-opened)
- Vehicles are props animated by choreoGRAPH, no physics; Follow Ground opt-in, off by default (doc 100, built G1-G4).
- One animation source per prim; a prop take writes the existing `save_animation` take (doc 93). Validity, not edit blocks.
- The prop-twin of "Arrive with" mirrors doc 99's held props: dependency + fingerprint key + H5 batch pull.

## 1. What a follower is (MAIN-AGENT defaults)
| # | Decision | Why / alternative |
|---|---|---|
| F1 | **Storage = the hold pattern**: a child `fNNN` of the FOLLOWER's prop take (serial from `nextSerial`), listed in `theatre:route:followOrder` (TokenArray). Fields: `theatre:route:follow:leader` (String, the leader PROP's prim path), `follow:spacingCm` (Double, >= 0) XOR `follow:delaySeconds` (Double, > 0), `follow:lateralCm` (Double, unauthored = 0, 0 never authored). Additive, no schema bump; v1 at most ONE follow. | A list from day one (break-off / join segments later need no migration), same shape as `hNNN`. One-way door: the spellings. Units are named in the attribute (cm / seconds), independent of metersPerUnit. |
| F2 | **Leader = prim path**, not a take id: the follower tracks whichever Route take of the leader PLAYS. Leader must be a PROP (`FOLLOW_LEADER_NOT_PROP`); not the follower or its ancestor / descendant (`FOLLOW_SELF`); must exist (`FOLLOW_LEADER_MISSING`). Rename-rewritten. | Same reasoning as the hold's holder (doc 99 s3). |
| F3 | **Whole take**: a follower take has only its START (`FOLLOW_WITH_MARKS` = INVALID, first validity rule). Held + follow on one take = structural refusal (two drivers). Older readers that do not pass `follows` see "needs a START and one more mark" -> never recorded as a static prop. | v1 scope from the brief. |
| F4 | **Track** = the leader's ORIGIN per shot frame (UE cm) from its RECORDING (Record and the read-only preview: a masked, session-free side stage; the per-shot nudge in `edits` composes). The timeline bar's **Play** (`preview_route_kinematic_session`, `plan(follow_session=True)`) reads the composed stage WITH the session layer, so a follower tracks the leader's own Play preview. Consecutive frames < 1e-6 cm apart are one point; a centripetal Catmull-Rom (`Curve`) runs through them; station = arc length (3D: a ground leader's surface path). | Recording, not the leader's marks: chains (a leader that itself follows) have no marks path. |
| F5 | **Spacing** = station_leader(f) - spacing. **Delay** = station_leader(f - delay*fps), stations linearly interpolated between frames; before the shot start the leader's first-frame speed is extrapolated back. Spacing is measured along the LEADER's path, also with a lateral offset. | Spacing keeps the column apart when the leader stops; delay closes up on a stop (warned, < 1 cm gap). Spacing is the convoy default in the tool's docstring. |
| F6 | **Before the leader's start** (station < 0): straight back along the track's first tangent (the column lines up behind the leader at shot start); warned with the frame range. | Alternative: hold at the leader's start (stacks the column on the leader). |
| F7 | **Heading** = the track's spline-derivative tangent (`Curve.tangent`) at the follower's station, yaw-only with rest pitch / roll (faceTravel, D10). Quaternions sign-continuous frame to frame. **Lateral**: horizontal, + = right of travel (UE right = (-sin h, cos h, 0)). | No `fixed` orient for followers in v1. A lateral offset larger than the path's turn radius loops (not detected; risk 3). |
| F8 | **Ground**: START `heightMode 'ground'` = the follower is draped exactly as a Follow Ground take (`pose_on_ground` at (x, y, heading), its own footprint, env-only ground, same refusals); the plan's `ground` report has one row. Free = the leader's Z at that station. | One toggle, as doc 100 G5. |
| F9 | **Leader not recorded** (Record) = not bakeable, "the prop follows bench, which has no active Route recording - record bench first". A leader that never moves = refused ("does not move in the shot"). Cycles: the generic `dependency_cycles` (DEPENDENCY_CYCLE, both edges named). |  |
| F10 | **Out of date**: new dependency kind `follows` (`_route_islands.DEP_FOLLOWS`) on the leader prim -> generic edge + active-bake token (leader RE-RECORDED -> follower STALE; leader only edited -> FRESH, doc 66 rule). Appended token `{"follows": [f, leader, <leader's per-shot nudge time samples in edits> | null]}` (nudging the leader stales its followers at once). A ground follower also hashes `ground` + `footprint` (doc 100 G4). Takes with no follow: byte-identical (golden test). |  |
| F11 | **Fingerprint** `;face=route-face/1 ...;convoy=route-convoy/1 2026-11-03` (+ `;ground=` on a ground follower) on follower takes only; `convoy` added to C++ `CodeKeys` (`TheatreShotSimCommon.cpp`). KINEMATIC_CODE_VERSION not bumped. |  |
| F12 | **Batch**: NO new C++ code. H5's pull is generic: a FRESH prop whose `depends_on` names a queued prim is pulled (`IsPullableForRecheck`), ordered by `OrderCast` (dependency), kept in that order inside the props rank (`OrderForBatch`), and run only after a leader of THIS batch has new motion (`KinematicRecheck`: Written / Simulated). Chains pull transitively (`FollowersToRecheck` fixed point). Proven by a new pure C++ test. |  |
| F13 | **Agent**: `animlib.set_route_follow` / `remove_route_follow` are `write-stage` (so the choreoGRAPH agent's read+proposal filter keeps them out), no proposal mirror (R4, as holds). Record stays `THEATRE_AGENT_REFUSED`. A follower's own viewport nudge follows D12 (cleared + named at Record). |  |

## 2. As built
- `stagelib/_route_paths.py`: serial prefix `f` (`follow_name`, `is_follow_name`).
- `animlib/_route_take.py`: `A_FOLLOW_*`, `FOLLOW_FIELDS`, `follow_names`, `read_follows_raw`, `validate_follows`, `follow_with_marks_sentence`, `write_follow_fields`; `validity_problem(..., follows=None)`; `take_view` gains `follows` (UE view).
- New `animlib/_route_follows.py`: FOLLOW_* problems, `targets`, `tokens`, `follow_view`, `leads_props`, `Track`, `stations`, `samples` (the evaluator).
- `animlib/_route_kinematic.py`: `CONVOY_CODE_VERSION`; `fingerprint(..., follows=None)`, `structural_problem(..., follows=None)`, `take_fingerprint` reads follows; `plan(..., follow_session=False)` branches to `_route_follows.samples`, returns `convoy` (leader, mode, spacing / delay, lateral, leader path length, min / max gap). (`follow` / `camfollow` in the same file are doc 102's follow CAMERA, a different feature.)
- `animlib/_route_shot.py`: `TakeInfo.follows`; FOLLOW_* problems; `follows` target + token; `_env(follows=)` ground block for ground followers; `take_summary` gains `follows_leader`, `leads_props`.
- `animlib/_route_islands.py` `DEP_FOLLOWS`; `_route_rename_rewrite.py` rewrites `follow:leader`; `record_route_kinematic_take.py`, `querylib/get_route_take.py` pass follows (get_route_take also returns `leads_props`); `preview_route_kinematic_session.py` passes `follow_session=True`; `set_route_hold.py` refuses a follower take.
- New handlers `animlib/set_route_follow.py`, `animlib/remove_route_follow.py`. `theatre_tools.json` regenerated (both present, `write-stage`).
- C++: `TheatreShotSimCommon.cpp` CodeKeys += `convoy`; tests `Theatre.Route.Kinematic.FingerprintCodeKeys` (+ `convoy`), new `Theatre.Route.Buttons.LeaderPropPullsConvoy`.
- Tests: `tests/test_route_follow.py` (33), incl. goldens of every existing take type (hashes, islands, fingerprints, sample digests) captured by running the same calls against the pre-change code.
- Unattended check: `.crew/scripts/unattended/plans/plan_p3.json` + `e2e/p3_lib.py` / `p3_setup.py` / `p3_verify.py`.

## 3. Risks not closed
1. Not run in the editor: Play reading the leader's session preview, the batch pull of a prop behind a prop, and value-clip time mapping of three prop takes are believed, not seen.
2. Rendered box vs composed USD and terrain contact are checked by plan_p3 only.
3. ~~A lateral offset larger than the path's turn radius makes the parallel path loop back (cusps); not detected or warned.~~ Warned (`lateral_loop_warning`), then closed by the hairpin tuck (section 4).
4. Time-delay followers over a leader stop overlap the leader (warned, not prevented); spacing is the convoy mode.
5. Each follower costs one leader re-read + spline (~0.2 s for a 60 s leader) plus doc 100's ground cost and doc 93's re-flatten per Record.

## 4. As built (hairpin tuck), 2026-11-05

Lead (sc_05 sh002): the offset convoy "reads funny on screen ... allow the cars to either slow down a lot to execute the turn,
or cross over and then settle back into their formation". Main agent's pick: **tuck in**. Python only
(`theatre_py animlib/_route_follows.py`: `tuck_profile`, `offset_path`, `own_heading`, `tuck_warnings`).

- **Why**: the offset path's speed is v x (1 - L x k) (k signed curvature, + = right; L + = right). Inside a turn tighter
  than |L| it cusps and loops; outside it whips round at up to (1 + |L| k) x (4.5x on sc_05 sh002).
- **Rule**: per-station effective offset, capped by the leader's curvature at the follower's station: inside
  |L_eff| <= 0.6 / |k| (`TUCK_C_INSIDE`: >= 40% of the leader's speed), outside |L_eff| <= 1.0 / |k| (`TUCK_C_OUTSIDE`:
  <= 2x). Never 0, never the other side. On the inside this IS "slow down a lot"; nothing crosses over.
- **Curvature** over +-50 cm (`_TUCK_WINDOW_CM`), not the loop check's +-15 cm: recorded frames lie on the leader's own
  32-samples-per-leg polyline, and +-15 cm read a gentle curve's radius at 0.53x the spline's (644 vs 1223 cm), which would
  tuck every gentle curve. +-50 cm reads 0.91x there and 1.0x on a 90 deg corner, but a hairpin's tightest radius 1.16x
  too wide, so on recorded data the inside minimum is ~0.3x, not 0.4x (exact circles: 0.41x).
- **Smoothing** as ground clearance's lift: running MAX of the required tuck over +-2b grid steps (10 cm grid), then two
  box means (triangular kernel). Box width = max(200 cm, D / tan 15 deg), D = the take's largest tuck: the offset changes by
  at most tan 15 deg cm per cm of the leader's path. The ramp starts up to 2 x box before the bend: a 1200 -> 206 cm tuck
  ramps over ~75 m in and ~75 m out. On a short shot the follower can be tucked for the whole shot.
- **Heading** where tucked: the follower faces its OWN path, h + atan2(dL/ds, 1 - L k) (analytic; a finite difference of
  the offset points over a few cm read the track's polyline ripple x the offset and flipped 180 deg). Elsewhere the
  leader's tangent, exactly as before. Follow Ground's drape and banking's travel heading get the heading faced. Measured
  heading vs the leader's tangent on the ramps: <= 15 deg on smooth bends, up to ~20 deg where a ramp overlaps the curve
  (the 1 - L k factor).
- **Byte-identical** when the tuck never engages (no grid point needs it): positions, rotations unchanged (tested against
  the constant-offset formula on the very track `samples` evaluates). Preview and Record both reach it through
  `_route_kinematic.plan`.
- **Fingerprint**: `;tuck=route-tuck/1 2026-11-05` (`TUCK_CODE_VERSION`), C++ CODE key **`tuck`**. Carried by every
  follower with an AUTHORED non-zero lateral offset, not only the ones whose tuck engaged: the current fingerprint
  (`get_route_take.kinematic_fingerprint`) is read from the take spec alone and cannot see the leader's recording, so a
  key that depended on engagement would make every tucked take read out of date forever. Cost: every existing offset
  follower reads BAKE CODE CHANGED once, including ones that would evaluate identically. Followers with no offset: unchanged.
- **Warnings**: the loop warning is replaced, where the tuck engages, by one line per tucked span, e.g. "p3_follow_1 tucks
  in from 1200 cm to 206 cm right of p3_lead_1 at 4.6-4.9 s (p3_lead_1 turns at 343 cm radius)". The loop check still runs
  on the offsets actually used, with the tuck's window (defence in depth; it should never fire after a tuck).
- **Report** (`plan()["convoy"]`): `min_lateral_cm` (signed; = `lateral_cm` when untucked), `tucked_frames` [[first, last]].
- **Not built / open**: no per-take switch (always on); the ramp is one length per take (from its largest tuck); not
  seen in the editor.
