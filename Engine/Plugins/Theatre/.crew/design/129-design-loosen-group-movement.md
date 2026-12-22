# 129 - Design: Loosen a group (choreoGRAPH)

Status: RATIFIED by the lead 2026-11-23 and BUILT (unbuilt in the editor - awaiting the lead's build) the same day. Rulings: section 1 attributes and fingerprint as proposed; cap and hard clamp as proposed; pace below the stock walk allowed (the locomotion animation blueprint scales play rate and stride with speed), so the section 9.1 spike and the play-rate fallback (question 6) are DROPPED - the stride-drift acceptance check with its control run stays, default pace stays +/-5 %; leader untouched + absolute rule, Clear keeps "stops", starting ranges as proposed; test shot sh002. As built differences: a one-mark take's START never takes a delay; "more"/"less" remove stale delays instead of refusing; `target_seconds` includes the allowance; Python's cap counts applied delays only, as C++.
Brief: `128-brief-loosen-group-movement.md`. Prior design: doc 94 sections 4-6, 14, 16, 17a-d ("Arrive with", rows,
Play / Record leaders first).

---

## 0. What the lead needs to read (plain words)

- **Two new optional values, both visible and editable on each character's tab:**
  - **"leaves +0.25 s"** on a START or STOP card: the character stands that long after its beats before it walks off.
  - **"Pace -3 %"** on the take: the character walks that much slower (or faster) than the stock gait speed, never into
    another gait.
- **Loosen** (cast-view header, 2+ characters selected) writes those two values on every selected character **except the
  leader**, and switches the group's sync to "stops". **Loosen more / less** multiply / divide every value by 1.5.
  **Clear** removes them. Each press is one Ctrl+Z.
- **The leader is the group's clock.** Loosen never writes it: it leaves first from START and every stop, at stock pace. Each
  follower arrives at its synced stop **with the leader, plus however late its own values make it**, never more than a cap
  that is worked out from its own values (so a long walk gives a loose group, not stragglers).
- **Nothing changes for any existing take.** No value = byte-identical to today; older builds ignore the values.
- **The real risk is not timing, it is feet.** A start delay alone gives time-shifted clones. Pace is what breaks the
  "marching band", and nothing in the code proves that a 5 % slower walk changes the stride rhythm rather than just sliding
  the feet. Section 9 starts with a measurement the lead can run **today, before anything is built**, to answer that.

---

## 1. The attribute proposal (THE ratification item - a one-way door)

Precedent: "Arrive with" (`theatre:route:sync:*`), `startSeconds`, `alreadyDown`, `faceOffsetDeg`. Additive optional attributes,
no route-schema bump, no scene-format bump, absent = today's behaviour byte for byte, older builds ignore them, a fingerprint
key only on takes that carry a value, an old-take fixture test in the same change (doc 105).

| Attribute | On | Sdf type / unit | Allowed | Absent / never written | Fingerprint |
|---|---|---|---|---|---|
| `theatre:route:loose:departDelaySeconds` | a **mark spec** whose kind is START or STOP (literal route kinds) | `double`, seconds | `0 < v <= 3.0`, stored rounded to 0.01 | absent = leaves when its beats end (today). `0` is never written (writing 0 = remove). Never on PASS / GOAL / GOAL_PASS. | `;loose=<GRouteLooseCodeVersion>` |
| `theatre:route:loose:pacePercent` | the **take spec** | `double`, percent of the gait's stock cruise (+ = faster) | `-15 <= v <= 15`, `v != 0`, stored rounded to 0.1 | absent = stock speeds (today). `0` never written. | same key |

- **Fingerprint key** `loose`, value `GRouteLooseCodeVersion = "route-loose/1 2026-11-20"` (hand-bumped, `TheatreShotSimCommon.h`,
  beside `GRouteSyncCodeVersion`), registered as a **CODE key** in `TheatreGenAnim::CompareSolverFingerprints`'s `CodeKeys`
  (a bump reads only loosened takes BAKE CODE CHANGED). Appended by a `WithRouteLoosePart(Fingerprint, bLoose)` twin of
  `WithRouteSyncPart`, **only when the take carries at least one Loose attribute**. Unloosened Route takes and every GenAnim take
  never carry it.
- **Input hash.** Both attributes live on specs the route take walk already hashes (`_route_shot.spec_tree`: every authored
  attribute not in `_NON_SOLVE_ATTRS`), so they enter the take's `inputHash` with no new code and an absent attribute changes
  nothing. **No new dependency token.** (Why the leader's values need none: section 3, objection F.)
- **The cap is NOT stored.** See section 2.3: it is a pure function of the take's own two values, so it scales exactly with
  Loosen more / less without a stored "amount".

Rejected alternatives (MINE):
- *Separate `startDelaySeconds` on the take plus a per-stop attribute* - two spellings of one idea; the START is a mark like any
  stop. One attribute on the mark spec, read by the one departure rule.
- *Not namespaced (`theatre:route:departDelaySeconds`)* - "Clear" must remove exactly what Loosen owns; a `loose:` namespace makes
  that one prefix match and keeps it apart from the derived, unstored `departure_delay_seconds` the takedown approach already
  reports (doc 95).
- *Pace as a fraction* - the tray, the agent and a hand-read `.usda` all say percent; the unit is in the name (`faceOffsetDeg`,
  `spacingCm` precedent).
- *A stored group / amount / seed* - ruled out by the brief and by the earlier "no stored group" ruling.

Characters only (writers refuse a prop / camera body; a hand-authored value on one is ignored with a take warning).

---

## 2. Loose sync - the math, inside the ONE re-time function

### 2.1 Where it runs

Everything below lives in `TheatreRouteSync::RetimeForSyncs` (pure). The preview (`TheatreRouteSolvePreview::Run`) and the bake
(`UTheatreGenAnimBaker::StartRouteBake`) both reach it through `TheatreRouteSyncPlanner::Retime`, so preview and bake compute the
same allowance from the same inputs by the same code. Nothing about it is stored or passed in from Python except the two
attribute values. A take with no sync never calls `Retime` (unchanged precondition): a loosened solo take simply plays its delays
and pace.

### 2.2 How the values reach the solver (plain solve, before any re-time)

- **Departure delay** -> `TheatreRouteTiming::FMarkInput::DepartureHoldSeconds` (it exists: doc 95's "leaves later" for an early
  takedown attacker). It is added to the mark's hold AFTER its beats and AFTER any elastic slack, and played by the bake as one
  plain Hold step at the end of the mark's queue (`GDepartureHoldKind`), no clip, no beat row. It never changes a mark's kind: the
  kind is classified before the delay is added (a PASS with a stale delay is not turned into a STOP - the delay is ignored with a
  take warning `LOOSE_DELAY_IGNORED`). It adds to, never replaces, a takedown attacker's own computed departure delay.
- **Pace** -> a per-take copy of `FSolveParams::Gaits` whose three `NominalCruiseCmS` are scaled by `(1 + p/100)` and then clamped
  into the gait's own band so the gait index never changes: walk `<= RunFrom - GBandEdgeMarginCmS`; run in
  `[RunFrom, SprintFrom - margin]`; sprint in `[SprintFrom, stock sprint]` (a sprint is never faster than stock: "never fake
  timing"). Neutral numbers: walk 200 -> 190..210 at +/-5 %; run 500 -> 475..525; sprint 700 -> 665..700. Band edges
  (`RunFromCmS` 350 / `SprintFromCmS` 600) are NOT scaled - they are what motion matching's gait index reads.
- Consequences, stated so nobody is surprised:
  - **Authored travel time: pace has no effect on that leg** (the director's time wins; the solver derives the cruise from it). The
    delay before it still applies.
  - **Explicit gait:** paced inside that gait's band (clamped as above).
  - **Auto legs and `AutoGaitCarriesThroughPass`:** paced through the scaled table; the carried gait carries the paced speed.
  - **Clip pieces / run-ups / run-offs / corner speed limits:** unchanged; a clip's entry-speed floor still wins.
  - **The re-time's own speed limits follow the paced table** (`GaitSpeedLimits` reads `Params.Gaits`): a -5 % walker's floor is
    190, not 200, so the re-time never "corrects" a slow walker back to stock. (Lead question 3.)
- Not combinable in v1: a START delay on a take with a pre-shot start (`startSeconds < 0`) reads INVALID `LOOSE_DELAY_WITH_PRESHOT`
  (validity, never an edit refusal; Loosen never writes one there - the pre-shot start already staggers that character).

### 2.3 The allowance and the cap

For a follower F with its non-refused synced marks `S1 < S2 < ... ` (mark order, as `RetimeForSyncs` already walks them), `S0` = START:

1. `Loose` = F's plain solve (delays and pace applied) = the existing `Current`.
2. `Ref` = ONE extra pure `Solver.Run` of the same marks with every `DepartureHoldSeconds` contribution from Loose removed and the
   stock gait table. (Pure solver on the fixed path: no `SolveRouteTake`, so the preview's "at most 2 planner calls" budget is
   untouched; counted in `SolveCalls`.) Contract: `FFollowerSolve` gains `TArray<double> LooseDelaySeconds` (parallel to `Marks`,
   the part of each `HoldSeconds` that is the Loose delay; empty = none) and `TOptional<FGaitTable> StockGaits` (set only when the take
   is paced); `FollowerFromRoute` fills both. Both empty / unset = no reference solve, no allowance, today's code path.
3. Natural lateness at `Sk`: `N(k) = Loose.arrival(Sk) - Ref.arrival(Sk)`, `N(0) = 0`. Exact, from the plan, no formula (corners,
   accel ramps and clamped pace are all inside it).
4. **Cap** `C = max(F's departDelaySeconds over all its marks, 0) + H x |pacePercent| / 100`, with `H = GLoosePaceHorizonSeconds = 10 s`.
   Neutral starting point: a follower with a 0.5 s delay and 5 % pace has C = 1.0 s; a follower with only 5 % pace has 0.5 s (the
   brief's number). Pure function of the stored values, homogeneous of degree 1: Loosen more x1.5 scales C by exactly 1.5; less to
   zero makes C = 0. **This resolves the brief's "no stored amount" vs "the cap scales with Loosen" contradiction.**
5. **Allowance, carried and clamped (hard clamp):** `A(0) = 0`, `A(k) = clamp(A(k-1) + N(k) - N(k-1), -C, +C)`.
6. **Target:** `Target(Sk) = leader's arrival at its mark + offsetSeconds + A(k)` (the leader's number is exactly today's: its
   playing fresh recording, else its plan). Then the existing knobs run unchanged against that target: within one frame nothing
   changes; early -> elastic beat on the anchor -> slower -> amber; late -> faster inside the gaits -> amber.

Why carried, not per window (MINE): holds are durations from arrival, so a follower 0.3 s late at S1 also leaves S1 0.3 s late. A
per-window allowance would demand that 0.3 s back on the next stretch, the re-time would speed it up, and the group would re-lock
after every hold - exactly the failure the brief names. Carrying it means "arrive where your own looseness puts you"; the clamp
stops it growing without bound over many stops.

Why a hard clamp (MINE, two-way door): the card can say one honest number ("0.80 s behind, capped"); it is monotone, testable to the
bit, and a soft knee changes only how the last tenths approach the cap. Revisit after the lead's first look.

Composition rules (no double counting):
- **Explicit Arrive-with offset:** additive (`offset + A`). The director's offset is untouched; 0 is still never written.
- **Elastic beat on START / the previous STOP:** the delay is already IN the plain solve and IN the target, so `Delta = Target -
  plain` contains no delay; the elastic beat only ever absorbs the residual (e.g. a slower leader). Order on the mark: beats ->
  elastic slack (inside the elastic beats, ADR 69 split) -> Loose delay hold. The delay is never elastic and never grows.
- **PASS marks:** no delay (ignored + warning). A synced PASS still gets its allowance from pace (`N` includes it); a PASS cannot
  wait, so an early follower there is amber exactly as today.
- **A moving START** (pre-shot): no delay (above).
- **Two different leaders on one follower:** the recursion runs over all synced marks regardless of leader; each target uses its
  own leader's number. Accepted imprecision: `A` then means "own looseness since START", which is what it says.
- **Refused syncs:** skipped by the recursion (they are skipped by the re-time already).

### 2.4 Objection D - what the re-time does to pace beyond the cap (from the code)

`RetimeForSyncs` knob 3 (`TheatreRouteSync.cpp`, `SyncDistribute`): ONE pace factor `k` over the **walk time of every flexible leg in
the window** (`ClipSec + k x WalkSec`, projected onto each leg's gait limits), then each changed leg is fed an **authored travel time
with an explicit gait**. So:
- **Today (no allowance)** the whole pace difference is the target miss, and `k` scales every leg of the window back to the
  leader's arrival: **pace is erased across the whole window**, not trimmed at the end. That is the brief's kill shot and it is real.
- **With the allowance, below the cap:** `Delta` is within a frame -> knob 1 -> the plain paced solve stands. Pace survives exactly.
- **Beyond the cap:** only the excess `E` is the miss; `k` spreads it **uniformly** over the window's walk time `W`. The surviving
  pace is the original pace scaled by `(1 - E / lateness)`: e.g. a 10 s window, -5 % pace (0.5 s late), 0.3 s allowed -> the leg
  walks about -3 %, evenly, start to finish. That is the visually right distribution (no end-of-leg sprint). Acceptable.
- **Early beyond the cap with an elastic beat on the anchor:** the follower WAITS (knob 2) and walks at its full pace. Also fine.
- The re-timed legs' gait limits come from the paced table (2.2), so a re-time never pushes a slow walker back up to stock walk
  just because stock walk is the old floor.

---

## 3. The leader - objection A (the kill shot) and objection F

**The fork.** "Allowance" can be read two ways, and both produce plausible numbers with no error anywhere:
- *Absolute:* follower target = leader's ACTUAL arrival + offset + the follower's own lateness. If the leader is loosened too, its
  arrival already contains its lateness: equal 0.3 s delays arrive 0.3 s apart, and a follower with a smaller delay than its leader
  is forced to slow down / wait.
- *Relative:* allowance = follower's lateness - leader's lateness (signed), clamped. Equal delays arrive together. But the follower
  must know the leader's lateness at that mark, which the bake does not have: it reads the leader's RECORDING only. That needs either
  the leader's Loose values pulled into the follower's re-time (and a new hash token for them), or a new per-mark "loose seconds"
  record attribute on the leader's bake - a second one-way door - and a proxy for the leader's walk time.

**MY decision (lead question 1):**
- **Loosen never writes the leader** (the `GroupLeader` in shell state). The leader is the clock: it leaves first from START and
  every stop, at stock pace. For a star - the only shape "+ Row" and Loosen build - the leader's lateness is 0 and **the two
  readings give identical numbers**, so the kill shot cannot fire from a Loosen press.
- **The rule is absolute.** When a leader DOES carry values (hand-edited on its tab, a chain's middle character, or after "change
  leader" made a loosened follower the leader), the group moves with the leader as it actually moves, plus each follower's own
  looseness. Plain words for the card / cast header: "Manny3 leads and is loosened (leaves +0.30 s, pace -4 %): the group moves with
  it." Explicable, no new data, and it is exactly what "Arrive with" already means.
- Why not relative: it only differs from absolute in those three cases; for them it buys "equal delays arrive together" at the cost
  of a second record attribute or a cross-take attribute dependency plus a walk-time proxy. Not worth a second one-way door in v1.
  If the lead wants relative later, it is additive (a new fingerprint value `route-loose/2`, the leader term derived from the
  leader's own attributes); nothing in this proposal blocks it.
- "Loosen more / less" scale every existing value in the selection, **including a leader's hand-set values** (they are existing
  values; "less to zero" must be able to reach zero). Only the first-press derivation skips the leader.
- A hand-set leader delay cascades re-checks to every follower - through the leader's arrival, exactly as any leader edit does today
  (`LEADER_CHANGED` once the leader re-records). Nothing new.

**Objection F (does the follower's hash need the leader's values?):** No, under the absolute rule. The follower consumes exactly ONE
leader number per synced mark - the leader's recorded arrival - and that is already its `{"sync": [...]}` token. The leader's values
move the follower only by moving that arrival, so a leader Loose change re-checks followers when (and only when) the leader is
re-recorded with a different arrival, exactly as today. The follower's OWN values are in its take walk (section 1). The re-check path
(`querylib.get_route_take(sync_basis=...)` with the leaders' kept in-memory arrivals) and Record's reuse of Play's result are
unchanged. (Under the rejected relative reading the answer would have been "yes, a new token" - one more reason to reject it.)

---

## 4. Deriving the values (first press only) - objection E

The hash is consulted ONLY when a press writes a value where there is none. Once written, values are data: re-records, edits,
more / less never re-derive. C++ never derives anything; it reads the stored values from the take view JSON.

- **Hash input:** `sha256(utf-8("theatre-loose/1|" + kind + "|" + takeId + "|" + markSpecName))`, `kind` in `delay` / `pace`
  (`markSpecName` empty for pace). `u` = first 13 hex digits / 16^13, in `[0, 1)`. `hashlib`, never Python's `hash()` (salted per
  process). The prefix `theatre-loose/1` versions the derivation; a change to it bumps the prefix, never silently.
- **Why `takeId` (objection E):** `theatre:route:takeId` is a uuid4 written once by `create_route_take` (`_route_take.py` new take
  spec). It is stable across every edit and every re-record (records live on the same take spec). A shot duplicate copies the route
  files, so the copy derives the SAME numbers - deterministic, and harmless because values are stored. A new take for the same
  character gets new numbers - correct, it is a different performance. Rejected: the prim path (renames rewrite it) and display
  names (editable). Mark spec names are serials (`nextSerial`, never reused), so a stop keeps its delay seed when marks are
  inserted before it.
- **Spread, not independent draws (MINE).** Four independent uniform delays in `[0, 0.5]` land within one 24 fps frame of each
  other far too often to meet "departure steps all differ". So values are RANKED within the selection and jittered:
  - followers = selected members minus the leader, `M` of them; ranks by `u` (tie: `takeId`).
  - **delay** at departure ordinal `j` (START = 0, the k-th STOP = k), among the followers that have that ordinal:
    `delay = D x (rank + 0.5 + 0.5 x u) / M`, `D = 0.5 s`. Values lie in `(D/2M, D]`; any two differ by at least `D / 2M`
    (M = 3: 0.083 s = 2 frames at 24 fps); the leader (0) is at least `D / 2M` ahead of everyone. Per-stop delays use the stop's own
    `markSpecName`, so who leaves last changes from stop to stop.
  - **pace**: `p = P x (-1 + 2 x (rank' + 0.25 + 0.5 x u') / M)` with `P = 5 %` and its OWN ranking `rank'` (kind `pace`), so the
    last to leave is not always the slowest. Values in `[-P, +P]`; adjacent ranks differ by at least `P / M`.
  - M = 1 (two characters): delay `D x (0.5 + 0.5u)`, pace `P x (-0.5 + u)`.
  - Rounded: delay to 0.01 s, pace to 0.1 %; a pace that rounds to 0.0 is written as +/-0.1 (sign of the unrounded value) so the
    follower is not silently unloosened.
- Default ranges `D = 0.5 s`, `P = 5 %`, `H = 10 s`: two-way doors, tuned on the lead's first look (constants in one place,
  `_route_loose.py` + their C++ twins for `H` only).

---

## 5. Loosen / more / less / clear

| Press | Writes | Sync | Notes |
|---|---|---|---|
| **Loosen** | Derives and writes values ONLY where a follower has none (its pace, its START delay, each STOP's delay). Existing values - including hand edits - are kept. | Sets shell `SyncPolicy = stops` and re-applies the rows under "stops" through `apply_route_row_sync` as the batch's last step (the existing path and rule). | Idempotent: a second press writes nothing. Fills a newly added stop or a newly selected character at base level (D / P, not the current more/less level: there is no stored level - stated on the button's tooltip). |
| **Loosen more** | Every existing value on every selected take (leader included) x 1.5, clamped to the allowed range. With no value anywhere: acts as Loosen. | unchanged | |
| **Loosen less** | Every existing value / 1.5; a delay `< 0.15 s` or a pace `|v| < 1.5 %` after dividing is **removed**. | unchanged | The floors are `D / 1.5^3` and `P / 1.5^3`: three presses from the base level clear everything; "less to zero" is reachable. |
| **Clear** | Removes every `theatre:route:loose:*` attribute from every selected take. | unchanged | |

- **"Less to zero = byte-identical"**: every Loose attribute is gone, so each take's input hash is its pre-Loosen hash again (the
  pytest and the numbers check both assert this). **The sync switch is not reverted** (MINE): there is no stored "previous policy",
  and guessing would rewrite syncs the director may now want. If the group was not already at "stops", the files differ by the sync
  links Loosen re-applied. Ctrl+Z of the first Loosen reverts both; `Theatre.Blocking.Group.Sync every` reverts the sync.
- Each press = ONE `UTheatreRouteEditService::SubmitSteps` batch through the group service = one capture, one all-or-nothing write
  over every member's route file, one Ctrl+Z (doc 94 rule).

### Python surface (theatre_py)

| Module | Scope | Role |
|---|---|---|
| `animlib/_route_loose.py` (non-dispatchable) | - | attribute names, ranges, rounding, floors, `derive()` (section 4), `scale()`, `cap_seconds()`, validation, view block. |
| `animlib/set_route_loose.py` | `write-stage`, added to `_MANUAL_CMDS` | One take: `pace_percent` (None = leave, 0 = remove) and `depart_delays` `{mark_name: seconds}` (0 = remove). Shape refusals: non-character body, a delay on a mark that is not START / STOP, a START delay with a pre-shot start, out of range. The tray's per-tab edits. |
| `animlib/propose_set_route_loose.py` | `proposal` | `make_mirror("animlib.set_route_loose", ...)`. The agent's way to write values. |
| `querylib/plan_route_loosen.py` | `read` | `(stage_path, shot, take_paths, leader_take_path, action)` -> the per-take values `loosen` / `more` / `less` / `clear` would leave, and which marks. Pure derivation, nothing written. The agent calls it, then proposes the numbers. |
| `animlib/apply_route_loosen.py` | `write-stage`, `_MANUAL_CMDS`, **no proposal mirror** (as `apply_route_row_sync`) | `plan_route_loosen` + `set_route_loose` per take, in one capture. The tray / console step. Takes `leader_take_path` explicitly (the group service passes it; same rule as `apply_route_row_sync`: no `take_path` injection). |

- `get_route_take` view gains `loose: {pace_percent, depart_delays: {mark: s}, cap_seconds} | None` (None when no value - old
  views unchanged in content) and per-mark `depart_delay_seconds` on marks that carry one. Its `marks[].sync` block (and the preview
  JSON) gains `loose_natural_seconds`, `loose_allowance_seconds`, `loose_capped` - present only on loosened followers.
- `preview_blocking_proposal` / `preview_route_solve` must carry proposed Loose values into the solve request (the agent previews
  before Accept).
- Validity codes (`_route_shot` problems; mirrored by the C++ refusals; listed in `_route_bakeable` / `list_direction_kinds` as
  usual): `LOOSE_DELAY_WITH_PRESHOT` (INVALID), `LOOSE_VALUE_RANGE` (INVALID - a hand-edited file out of range), warnings
  `LOOSE_DELAY_IGNORED` (on a mark that is now a PASS / GOAL), `LOOSE_NOT_CHARACTER`.
- `theatre_tools.json` regenerated with `scripts.tools.gen_theatre_api.generate()` (new tools: `propose_set_route_loose`,
  `plan_route_loosen`; the write-stage ones are filtered from the choreoGRAPH agent by scope as usual). Do not trust the mtime check
  (CLAUDE.md: found five weeks stale).
- Skill note (`skills/choreograph-multi-character/SKILL.md`, section 1, new "Looser groups" paragraph): "make them less robotic" =
  `plan_route_loosen(action="loosen")`, then ONE `propose_ops` batch: a `set_route_loose` per follower with those numbers, then
  `set_route_mark_sync` on every follower STOP / GOAL row mark (stops). Never on the leader. Report the numbers ("Manny2 leaves
  0.18 s after Manny1 and walks 3 % slower ..."); the director may edit them. Never bake / record / accept.

---

## 6. Editor

- **Shell state** (`FTheatreBlockingShellState`): `bool bCastShowAll = false` (UI only, not persisted - same as `FocusedPrim`).
- **Cast view** (`STheatreBlockingCastView`): when `IsGroup() && !bCastShowAll`, lanes = `SelectedGroup` only (leader first, then
  selection order); otherwise the whole cast as today. `TheatreBlockingCast::ComputeColumns` is fed the filtered lanes (pure, unchanged).
  The 2+ header gains: **Loosen**, **more**, **less**, **clear**, a "Show all" toggle, and one summary line ("Loose: 3 of 4 - leader
  Manny1 is the clock" / the leader-is-loosened sentence from section 3). Each lane shows its pace chip and START delay chip.
- **Tray, per character tab** (`STheatreBlockingActorTab`): take row "Pace" pill (numeric %, blank = none); START and every STOP card
  a "leaves +x.xx s" field. Each edit = one `set_route_loose` step via `UTheatreRouteEditService` = one Ctrl+Z. The synced card's
  sentence gains the allowance: "keeps up with Manny1, 0.31 s behind (loose): arrives 4.51 s" / "... (loose, capped at 0.80 s)".
  **Do not touch** the unbuilt work in that file (the Arms row, the "Walk on (won't record yet)" label): new code goes in its own
  functions; the Unreal slice reads the file as it is on disk first.
- **Group service** (`UTheatreRouteGroupService`): `Loosen(EAction)` builds the batch with a pure `TheatreRouteGroup::PlanLoosen`
  (members' take paths, the leader's, the membership rows) -> `[animlib.apply_route_loosen, animlib.apply_route_row_sync(stops, every
  row of the membership)]` (the second step only for plain Loosen), via `SubmitPlanned`. Refused as a whole when not in group mode, a
  member is unread / unreadable / not a character, or a write is in flight (the existing `CanEditNow`).
- **Console twins** (`TheatreBlockingGroupConsole` family):
  - `Theatre.Blocking.Group.Loosen` (plain), `Theatre.Blocking.Group.Loosen more|less|clear`
  - `Theatre.Blocking.Group.ShowAll 0|1`
  - `Theatre.Blocking.Loose.Pace <name> <percent|off>`, `Theatre.Blocking.Loose.Delay <name> <mark> <seconds|off>` (hand-edit twins
    of the tray fields, on the tab's chosen take).
  - `Theatre.Route.Row.Dump` gains each member's pace / delays / cap.

---

## 7. Fingerprint, input hash, out of date, tests

- **No value:** no attribute -> identical walk -> identical input hash; no `;loose=` -> identical fingerprint; the solve takes
  exactly today's code path (gait table untouched when `pacePercent` is absent - do not multiply by 1.0; `DepartureHoldSeconds`
  untouched when no delay; `Retime` adds the reference solve and the allowance ONLY when the follower carries a value, so an
  unloosened follower's `SolveCalls`, knobs and outcome are bit-identical).
- **A value added / changed / removed:** INPUT_CHANGED on that take (its walk). A recorded take that gains its first value also
  shows the `loose` code key appearing (reported with it; harmless). Followers of a loosened leader go `LEADER_CHANGED` only when the
  leader re-records with a moved arrival.
- **GenAnim untouched:** no GenAnim code reads either attribute; gate sh001 md5 `5bc2920f` must stay.
- **Old-take fixtures (same change, both languages):**
  - Python `tests/test_route_loose.py`: (a) the existing sync / row goldens (`test_route_sync.py`, `test_route_row_sync.py`,
    `test_route_kinematic.py` hashes) unchanged; (b) a route file with no Loose attribute: view `loose is None`, hash = pinned golden;
    (c) add values -> hash moves; clear -> back to the golden; (d) `derive()` goldens on fixed takeIds (D/P spread, distinct
    departures, leader skipped, M = 1); (e) more / less / floors: base level clears in exactly 3 "less"; (f) refusals and validity
    codes; (g) `apply_route_loosen` + `apply_route_row_sync` batch is all-or-nothing; (h) mirror scope `proposal`, read scope on
    `plan_route_loosen`, `_MANUAL_CMDS` membership, regenerated `theatre_tools.json` contains the two agent tools.
    Run: `C:/Python/Python313/python -m pytest -q -p no:cacheprovider` from `C:/dev/python/theatre_py` (THEATRE_PY_API=C:\dev\python).
  - C++ automation: `Theatre.Route.Loose.OldTakeUnchanged` (a take JSON without the fields -> identical `FRouteSolveRequest` and
    fingerprint), `Theatre.Route.Loose.PaceBand` (clamps per gait, gait index never changes, sprint never above stock),
    `Theatre.Route.Loose.DelayHold` (hold after beats and elastic slack, kind unchanged, PASS ignored),
    `Theatre.Route.Sync.LooseAllowance.*` (none = bit-identical outcome on the existing sync fixtures; delay only -> target shifts by
    the delay; cap clamp both signs; carry across two syncs; elastic anchor absorbs only the residual; refused sync skipped),
    `Theatre.ShotSim.CompareFingerprints.LooseIsCodeKey`, `Theatre.Route.Loose.FingerprintOnlyWhenCarried`.

---

## 8. Objections B and C - what proves desync, and what is unknown

**B. "First footfalls differ by >= 2 frames" proves nothing** - a start delay alone passes it with time-shifted clones. Replaced by
**stride-phase drift**:
- Per character, left-foot plants `t0 < t1 < ...` from the recorded joints; stride phase `phi(t) = k + (t - tk) / (tk+1 - tk)`.
- Per pair, on a leg both walk at cruise: `dphi(t) = phi_i(t) - phi_j(t)` (circular, mod 1). **Drift** = circular distance between
  the mean `dphi` over the first 2 full cycles of the shared cruise window and over its last 2 full cycles.
- **Pass: drift >= 0.15 cycle for every pair whose pace values differ by >= 3 %**, on a leg with >= 6 shared cruise cycles.
- Why 0.15: a Neutral walk cycle is about 1 s, so 0.15 cycle is about 0.15 s = 3.6 frames at 24 fps - a visible change in who plants
  first, and more than twice the detector's noise (plant onset +/-1 frame = about 0.04 cycle per character, about 0.06 for a pair
  after averaging 2 cycles). Expected if pace fully changes cadence: 3.3 % x ~7 cycles = 0.23 (adjacent ranks), 0.5-0.7 for the
  extremes. Time-shifted clones give ~0. A half-cadence / half-slide response gives ~0.1 and FAILS - which is the point.
- Data source: **recorded** joints (Record writes the take's skeletal animation; Play writes nothing, so the check always measures
  after Record).

**C. Does 5 % of cruise change cadence?** What the code says: the bake drives `UTheatreNavDriverComponent::MaxSpeedCmS` from the
planned leg speed (`TheatreGenAnimBaker.cpp`, `Driver->MaxSpeedCmS = Plan.DrivenLegSpeedCmS[...]`); that sets the capsule velocity; the
gait index is classified from the same speed against fixed band edges (unchanged inside the band); motion matching then queries the
pose database with that trajectory. The walk loop's own speed is the measured 200 cm/s (`TheatreGaitProfile::GRows`). **Nothing in
Theatre's C++ scales locomotion play rate with speed**, and whether the ABP (a uasset) uses stride warping or play-rate matching is
not readable here. So the honest answer is: **unknown - it may be cadence, stride length, or foot slide.** The numbers check measures
cadence (steps/s), mean cruise and planted-foot slide per character, and a spike (9.1) answers it before any pace code is written.
If pace turns out to be mostly slide, the options are (lead question 6): a per-take locomotion play-rate scale in the bake, a larger
P, or Loosen = delays only.

---

## 9. Numbers check (the lead runs; agents never build / bake / record)

Shot: the doc says **cor sc_02 sh002**, but `.crew/scripts/test_target.py` currently says `SHOT = "sh003"` (lead question 7). The
scripts read `test_target.py`; the `Theatre.Shot.Load` lines below say sh002 and must match it. Each fenced block is one paste; a
block runs in ONE frame, so every wait is its own paste ("wait for ..." lines are instructions, not commands).

Scripts (written in the test slice; specified here): `.crew/scripts/loose_spike.py` and `.crew/scripts/loose_check.py`, each taking a
phase argument, reading `test_target.py`, printing a PASS / FAIL table and writing `.crew/scripts/out/loose_<phase>.json`.

**Shared measurement (`measure` phases):** for each of the 4 takes' ACTIVE recording, on the composed shot stage (UsdSkel joint world
transforms per frame over the shot range): `pelvis`, `foot_l`, `foot_r`, `ball_l`, `ball_r`.
- departure frame per START / STOP: first frame pelvis planar speed > 10 cm/s, held 3 frames;
- plants: a ball joint within 3 cm of its leg minimum height AND horizontal speed < 20 cm/s for >= 3 frames (onset frame);
- per leg: mean cruise (pelvis planar speed over frames >= 90 % of the leg's peak), cadence (plants / s in that window), planted-foot
  slide (mean horizontal speed of the planted ball, cm/s);
- stride-phase drift per pair (section 8);
- arrival frame per synced mark vs (leader arrival + offset + `loose_allowance_seconds` from `get_route_take`).

### 9.1 Spike - run BEFORE the pace code (needs nothing new; existing knobs only)

DROPPED by lead ruling 2026-11-23 - kept for the record only.

`loose_spike.py setup` resets the 4 characters' tray takes (the e2e_1_setup pattern) to: START side by side (100 cm apart, facing
+X), START idle beats of 0 / 0.17 / 0.33 / 0.50 s, one 18 m leg to the GOAL with AUTHORED travel times chosen so the solved cruise is
about 190 / 197 / 203 / 210 cm/s, no syncs. It refuses (prints why) if the shot has fewer than 4 characters.
```
Theatre.Shot.Load sh001
```
wait for the shot to finish loading, then:
```
Theatre.Stage.ApplyComplexAsSimple
Theatre.GenAnim.Settings.Reapply
Theatre.Nav.GroundProbeDiag 0
Theatre.Nav.DriverSpeedCmS -1
Theatre.Nav.DriverAccelCmS2 -1
Theatre.Nav.Group.MarkApproachDecelCmS2 -1
Theatre.Nav.AgentRadiusCm 34
Theatre.Nav.AgentHeightCm 180
Theatre.GenAnim.Bake.StopHeightDiagOffsetCm 0
Theatre.GenAnim.Bake.LegacyRange 0
Theatre.GenAnim.Bake.VerifyRootDeterminism 0
a.ParallelAnimUpdate 1
DDCVar.ThreadSafeAnimationUpdate.Enable 1
a.MotionWarping.Disable 0
a.animnode.offsetrootbone.enable 1
a.ParallelBlendPhysics 1
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_spike.py" setup
```
```
Theatre.Blocking.Enter
```
```
Theatre.Blocking.Record
```
wait for `=== Route.Batch END` in the log, then:
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_spike.py" measure
```
Reports per pair: cruise ratio, cadence ratio, **cadence share** = (cadence ratio - 1) / (cruise ratio - 1), slide, drift.
- **Pace changes cadence** (go ahead with pace as designed): cadence share >= 0.5 on every pair with cruise ratio >= 1.03, drift >=
  0.15 cycle on those pairs, slide no worse than the stock walker + 5 cm/s.
- **Pace is mostly slide** (cadence share < 0.3, or drift < 0.15): stop and take lead question 6 before the pace slice.

### 9.2 After the build - the full check

Setup (`loose_check.py setup`: 4 characters, START side by side, a STOP 18 m ahead with a 2 s idle, the GOAL 18 m beyond, no syncs,
no Loose values; selects the 4 actors for the cast):
```
Theatre.Shot.Load sh001
```
wait for the shot to finish loading, then:
```
Theatre.Stage.ApplyComplexAsSimple
Theatre.GenAnim.Settings.Reapply
Theatre.Nav.GroundProbeDiag 0
Theatre.Nav.DriverSpeedCmS -1
Theatre.Nav.DriverAccelCmS2 -1
Theatre.Nav.Group.MarkApproachDecelCmS2 -1
Theatre.Nav.AgentRadiusCm 34
Theatre.Nav.AgentHeightCm 180
Theatre.GenAnim.Bake.StopHeightDiagOffsetCm 0
Theatre.GenAnim.Bake.LegacyRange 0
Theatre.GenAnim.Bake.VerifyRootDeterminism 0
a.ParallelAnimUpdate 1
DDCVar.ThreadSafeAnimationUpdate.Enable 1
a.MotionWarping.Disable 0
a.animnode.offsetrootbone.enable 1
a.ParallelBlendPhysics 1
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" setup
```
```
Theatre.Blocking.Enter
```
(`group` issues `Theatre.Blocking.Group.Set <the 4 names, leader first>` and `Theatre.Blocking.Group.Sync stops` with the names it found.)
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" group
```
wait ~10 s (the group reads land), then - Loosen to write the stops syncs, then clear the values, so the baseline is "synced at stops,
not loose":
```
Theatre.Blocking.Group.Loosen
```
```
Theatre.Blocking.Group.Loosen clear
```
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" snapshot baseline
```
```
Theatre.Blocking.Record
```
wait for `=== Route.Batch END`, then:
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" measure baseline
```
```
Theatre.Blocking.Group.Loosen
```
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" snapshot loose
```
```
Theatre.Blocking.Play
```
wait for `=== Route.Batch END`, then:
```
Theatre.Blocking.Record
```
wait for `=== Route.Batch END`, then:
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" measure loose
```
```
Theatre.Blocking.Group.Loosen more
```
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" snapshot more
```
Paste this line on its own three times, a few seconds apart:
```
Theatre.Blocking.Group.Loosen less
```
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/loose_check.py" snapshot cleared
```

Pass thresholds (`loose_check.py` prints each):
1. `snapshot baseline`: no `theatre:route:loose:*` anywhere; follower STOP / GOAL marks synced to the leader; input hashes saved.
2. `snapshot loose`: the leader carries no value; every follower has a pace and a START + STOP delay; values equal
   `plan_route_loosen(action="loosen")` exactly; START delays pairwise >= 1 frame apart and every follower's >= 1 frame after the
   leader's departure; same at the STOP.
3. `measure loose`:
   - departures: all 4 departure frames differ at START and at the STOP;
   - pace survives: for every pair with |pace difference| >= 3 %, mean cruise differs by >= 2 % on BOTH legs, in the intended
     direction; each character's cruise within 1.5 % of stock x (1 + p) on legs with no re-time knob;
   - **desync: stride-phase drift >= 0.15 cycle** for every pair with |pace difference| >= 3 % on both legs (and the baseline run's
     drift for the same pairs < 0.05 - the control);
   - slide: planted-foot slide no worse than the baseline run + 5 cm/s;
   - arrival: each follower's synced arrival within 1 frame of leader + offset + `loose_allowance_seconds`, or reported amber with
     the card's sentence;
   - reuse: the Record log line for every member says Play's result was reused (exact log key read from
     `TheatreBlockingBakeController.cpp` when the script is written); all 4 FRESH after Record.
4. `snapshot more`: every value = the `loose` value x 1.5 (to rounding), cap x 1.5.
5. `snapshot cleared`: no `theatre:route:loose:*` anywhere; every input hash == the baseline's; the stops syncs still present.

GenAnim gate (must stay md5 `5bc2920f`):
```
Theatre.Shot.Load sh001
```
wait for the shot to finish loading, then:
```
Theatre.GenAnim.RagdollSpike.Cancel
Theatre.GenAnim.MontageSpike.Cancel
Theatre.GenAnim.Settings.Reapply
Theatre.Nav.GroundProbeDiag 0
Theatre.Nav.DriverSpeedCmS -1
Theatre.Nav.DriverAccelCmS2 -1
Theatre.Nav.Group.MarkApproachDecelCmS2 -1
Theatre.Nav.AgentRadiusCm 34
Theatre.Nav.AgentHeightCm 180
Theatre.GenAnim.Bake.StopHeightDiagOffsetCm 0
Theatre.GenAnim.Bake.VerifyRootDeterminism 1
a.ParallelAnimUpdate 1
DDCVar.ThreadSafeAnimationUpdate.Enable 1
a.MotionWarping.Disable 0
a.MotionWarping.Debug 0
a.MotionWarping.Debug.Target 0
a.animnode.offsetrootbone.enable 1
a.ParallelBlendPhysics 1
Theatre.GenAnim.Bake.LegacyRange 1
Theatre.GenAnim.Take.List
Theatre.GenAnim.Bake /world/sc_02/takes/scaler_1/genAnim_9d16accf verify
```
wait for `=== GenAnim.Bake END`, then:
```
py "C:/dev/UnrealEngine/Engine/Plugins/Theatre/.crew/scripts/ru_gate_diff.py"
```
And the automation tests:
```
Automation RunTests Theatre.Route+Theatre.Blocking+Theatre.GenAnim.Solver+Theatre.ShotSim.CompareFingerprints
```

---

## 10. Slice plan

All slices blocked on ratification of section 1, except S0 (existing knobs only).

| # | Slice | Who | Done when | Kind |
|---|---|---|---|---|
| S0 | **Cadence spike scripts** `loose_spike.py` (setup / measure) + lead runs 9.1 | python-engineer (scripts in `.crew/scripts` only) | Lead's 9.1 output says "cadence" or "slide"; decides question 6. | **subtle** (measurement) - can run now |
| P1 | **Storage**: `_route_loose.py` (names, ranges, rounding, validation, view), `set_route_loose`, `propose_set_route_loose`, `get_route_take` view fields, validity codes, `_MANUAL_CMDS` | python-engineer | pytest (a)(b)(c)(f)(h) green; every existing golden unchanged; full suite green | mechanical, with one subtle rule (absent = byte-identical) |
| P2 | **Derivation + group writer**: `derive` / `scale` / floors, `plan_route_loosen`, `apply_route_loosen`, proposal preview carries values, `theatre_tools.json` regenerated, skill note | python-engineer | pytest (d)(e)(g) green; tools.json diff = exactly the new tools | **subtle** (hash, ranking, floors) |
| U1 | **Solver + bake**: parse the view fields; delay -> `DepartureHoldSeconds`; pace -> per-take gait table with band clamp; `GRouteLooseCodeVersion`, `WithRouteLoosePart`, `loose` code key; validity refusals mirrored | unreal-engineer | `Theatre.Route.Loose.*`, `CompareFingerprints.LooseIsCodeKey` written; existing Route / GenAnim.Solver tests untouched; lead build + gate `5bc2920f` | **subtle** |
| U2 | **Loose sync**: reference solve, `N`, cap, carried clamp inside `RetimeForSyncs`; outcome fields + card sentence + preview JSON; paced re-time limits | unreal-engineer | `Theatre.Route.Sync.LooseAllowance.*` written; existing `Theatre.Route.Sync.*` bit-identical | **subtle** (the one function) |
| U3 | **Editor**: `PlanLoosen` (pure) + `UTheatreRouteGroupService::Loosen`, `bCastShowAll` + cast-view filter + header, tray fields, console twins | unreal-engineer | `Theatre.Route.Row.LoosenSteps.*` (pure batch tests); lead's visual pass; unbuilt Arms row / Walk-on label untouched | mechanical (UI), careful merge |
| T1 | **Check scripts** `loose_check.py` + run sheet for 9.2 | python-engineer | dry-run on the lead's machine prints a full table | mechanical, numerics subtle |
| D1 | CLAUDE.md "choreoGRAPH -> Several characters" paragraph + doc 129 "as built" | docs-writer | after the lead's 9.2 PASS | mechanical |

Order: S0 (now) -> ratification -> P1 -> {P2, U1} -> U2 -> U3 -> T1 -> lead's build + 9.2 + gate -> D1.

---

## 11. Decisions (MINE, one line each)

1. One `departDelaySeconds` on START / STOP mark specs + one take-level `pacePercent`, under `theatre:route:loose:` - one departure
   rule, one prefix for Clear.
2. The cap is derived (`max delay + 10 s x |pace|`), never stored - resolves "no stored amount" vs "scales with Loosen" exactly.
3. Hard clamp, two-way door - one honest number on the card.
4. Allowance from an exact reference solve, not a formula - corners, ramps and clamped pace are all in it.
5. Allowance carried across synced marks - otherwise the group re-locks after every hold.
6. Leader untouched by Loosen; absolute rule - identical to relative for every star Loosen builds, no second one-way door.
7. Delay played through the existing `DepartureHoldSeconds` after beats and elastic slack - no new bake mechanism, no double count.
8. Pace clamped inside each gait's band, sprint never above stock - never tips a gait, never fakes timing.
9. Ranked + jittered derivation, sha256 over takeId + mark name - distinct departures guaranteed, stable, unsalted.
10. Plain Loosen fills blanks only - idempotent, hand edits survive.
11. "Less" removes delays < 0.15 s and pace < 1.5 % - three presses from base reach zero.
12. Clear does not revert the "stops" switch - no stored previous policy; Ctrl+Z does it.
13. No record attribute for the allowance (preview + a bake log line only) - fewer one-way doors.
14. Atomic Python surface (`set_route_loose` + mirror, read-only `plan_route_loosen`, tray-only `apply_route_loosen`) - matches the
    atomic-first house rule and keeps the agent on read + proposal.

## 12. Questions for the lead (each with my recommendation)

1. **Ratify the two attributes, their placement, units and the `loose` fingerprint key** (section 1). Recommend: as proposed.
2. **Leader: untouched by Loosen, and a loosened leader moves the group with it (absolute)?** Recommend yes. Alternative: relative
   (equal delays arrive together even on a loosened leader) - costs a second record attribute or a cross-take dependency.
3. **May pace take a walk below the stock walk speed (190 cm/s at -5 %), with the re-time's floor following it?** Recommend yes: it
   is a visible director value and still a walk to motion matching; "never below a natural walk" was about the re-time inventing
   slowness. Alternative: walkers only ever speed up (halves the variation).
4. **Cap = biggest delay + 10 s worth of pace, hard clamp.** Recommend yes; tune `H` / soft knee after the first look.
5. **Clear / less-to-zero leaves the "stops" sync in place.** Recommend yes (Ctrl+Z of the first Loosen reverts both).
6. **If the spike says pace is mostly foot slide:** recommend adding a per-take locomotion play-rate scale in the bake (pace then
   changes cadence by construction); alternatives: larger default pace, or ship Loosen as delays only.
7. **Test shot:** `test_target.py` says sh003, the house rule says sh002. Recommend setting `SHOT = "sh002"` (one line, the lead's
   or the orchestrator's call - not changed by this design).
8. **Starting ranges** delay 0-0.5 s, pace +/-5 %, horizon 10 s. Recommend as is; tune on the first look.

## Amendment 2026-11-23 (after the first sh008 run): STOP delays count from the leader's departure

Measured: each STOP's delay added to a follower's lateness while the cap counts only the biggest delay, so from the second leg on the
allowance was capped and the leg re-timed faster (Bro_1, pace -3.9 %, walked leg 2 at 207 cm/s vs the leader's 201). Lead chose "leader
departure": at a synced STOP the follower keeps clamp(d - A, 0, d) of its delay d (A = its allowance there), i.e. it leaves d after the
leader leaves, or straight after its beats when it arrived later than that; never longer than d. The carry becomes
A(k) = A(k-1) + N(k) - N(k-1) + cut(k-1). Cap unchanged. `route-loose/2`. Also: the cap clamps only beyond 1 us (rounding read "capped").
Test `Theatre.Route.Sync.LooseAllowance.StopDelayCountsFromLeaderDeparture`.
