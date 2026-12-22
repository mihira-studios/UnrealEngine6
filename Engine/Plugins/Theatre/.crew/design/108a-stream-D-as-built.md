# 108a - Stream D as built: upper-body track + `perform` beat (data format + agent tools)

Status: BUILT in theatre_py, 2026-11-06 (stream D of doc 108). Python + tests + skill + `theatre_tools.json` + one plugin JSON
line (`direction_kinds.json`). No C++ touched (the lead's engine compile was running). Nothing committed.

## 1. Format decision: additive, NO route schema bump

Checked before writing anything:
- **Readers.** `open_take` matches `schemaVersion == 1` exactly, but every reader of a take's children selects by NAME pattern
  (`mark_names` = `mNNN`, `hold_names` = `hNNN`, `follow_names` = `fNNN`; `_route_bake_records.timing_rows` = `mNNN`;
  `_proposal_layers` copies / restores subtrees generically; the rename rewrite walks generically). An unknown child scope
  `UpperBody` is ignored by all of them. No C++ code reads route files (`theatre:route:` appears in no .cpp / .h: C++ reads
  takes through Python's JSON).
- **Input hash.** `_route_shot.spec_tree` walks the take spec generically (every attribute, every child), so an `UpperBody`
  subtree IS hashed with no code change, and a take without it hashes exactly as before.
- Proven by `tests/test_route_upper.py::test_a_schema_1_route_file_with_an_upper_body_child_loads` (the format-1 golden's own
  text with an UpperBody block appended loads through `get_route_take`, marks unchanged).

So no bump, no upgrader, no golden extension. `test_route_format1_golden.py` is untouched and still passes.

**Objection, for the record (not acted on).** Doc 105 rule 1 also says a file from a NEWER Theatre is refused loudly. Without a
bump, an older Theatre build reads a take with upper items as a plain take and would bake arms that ignore them. Mitigations in
this change: `UPPER_NOT_BAKED_YET` (below) makes today's C++ refuse such a take; and when stream C lands, a take recorded
without the `upper` fingerprint key reads BAKE CODE CHANGED. The pipeline rule (one sequence open on one machine) limits the
cross-version case. If the lead wants rule 1 literally, the cheap fix is a CONDITIONAL stamp (schemaVersion 2 written only on
takes that have items; the reader accepts 1 and 2) - it keeps every item-less take byte-identical. Not done: doc 108 and the
brief say "tolerated -> no bump", and holds / follows / sync / pair / bank all shipped the same way.

## 2. What is stored

### 2.1 Upper-body items (CHARACTER takes only)
`rt_xxxxxxxx/UpperBody/uNNN` - typeless `def` specs (like marks). `uNNN` serials come from the take's ONE `nextSerial` (shared
with m / b / e / h / f; `_route_paths` accepts the `u` prefix). Names are handles: there is NO order attribute; Python lists
items by name. The writers delete `UpperBody` with its last item.

Attributes, names exactly as doc 108 s3.2 (`_route_take.UPPER_FIELDS`):

| Attr `theatre:route:upper:*` | Sdf type | Rule |
|---|---|---|
| `kind` | token | `stance` / `action` / `gesture` (required) |
| `anchorMark` | string | a mark spec name; unauthored = shot start |
| `anchor` | token | `arrive` / `depart`; only with anchorMark; **`arrive` is the default and never authored** |
| `offsetSeconds` | double | finite; **0 never authored**; negative allowed |
| `durationSeconds` | double | > 0. Required: gesture, looped action. Unauthored: stance = to next stance / take end; action = its clip length |
| `stance` | token | `carry` / `hip` / `ads` (stance only, required) |
| `aimTarget` | string | prim path or `point:x,y,z` (UE WORLD cm); stance + action only; unauthored = straight ahead |
| `clip` | string | object path or `beat_clips.json` `upper` name (action only, required; no whitespace) |
| `loop` | bool | **authored only as true**; action only; needs durationSeconds |
| `gesture` | token | `fist` / `raise` / `point` / `wave` / `palm` / `pose` (gesture only, required) |
| `hand` | token | `left` / `right` / `both` (gesture only, **required** - no default was specified, so none is guessed) |
| `target` | string | prim path or `self:x,y,z` (character frame, UE cm: +X fwd, +Y right, +Z up); gesture only |
| `fingers` | double[] | exactly 10, each 0..1, thumb..pinky, left then right; gesture `pose` only |
| `blendInSeconds` / `blendOutSeconds` | double | >= 0; **0.25 is the default and never authored** |

Point spelling (one spelling, one hash): each number is Python `repr(float)` with -0.0 -> 0.0, e.g. `point:120.0,0.0,180.5`.
The reader refuses a non-canonical spelling. These strings are UE values IN the file, as doc 108 freezes them - a deliberate
exception to "USD-native inside" (stage-upAxis independent; the C++ driver must read them as UE).

Span semantics (the C++ must match): start = anchor + offset; anchor = 0 (shot start) or the anchor mark's arrive / depart
seconds; [start, end] is the item's WHOLE influence, blends INSIDE it; spans that only touch do not overlap; a stance with no
duration ends at the next stance start strictly after it, else at the take end (preview: the shot root's end, else the last
mark's predicted leave).

### 2.2 `perform` beat
- `direction_kinds.json` beats: `{"kind": "perform", "enabled": true, ...}` (authorable; bakeability is the separate table).
- `theatre:route:beat:loop` (bool, **authored only as true**) - allowed on `perform` only (`_BEAT_ALLOWED`). A looped perform needs
  durationSeconds, elastic or untilShotEnd (refused otherwise). Fields otherwise = lookAround's (`_BEAT_COMMON`).
- Posture (`_route_posture.POSTURE_RULES`): `perform` starts STANDING, leaves posture unchanged (in place, v1). F2 deaths that
  end down need their own row then (-> FALLEN, last beat).
- `add_route_beat` / `set_route_beat` gained `loop` (False clears; `clear: ["loop"]`). Beat views carry `loop` (bool) on every beat.
- Solve-preview payload: `loop: true` is sent ONLY when set (every other payload byte-identical).
- `_route_bakeable`: `perform` = NOT bakeable (C++ today times it "unknown beat kind" and BuildPlaySteps refuses it). Pinned in
  `test_route_bakeable.py`; stream C flips both in its change.

## 3. Hash rule
- **No items, no perform beat: byte-identical** file text and inputHash. Proven against goldens captured from the pre-stream-D
  code (`test_a_take_without_items_writes_and_hashes_byte_identically_to_pre_stream_d`, plus the existing pre-H1 hold goldens).
  Add then remove an item gives the hash back (only `nextSerial`, a non-solve attribute, moves).
- Items are hashed by the generic take-spec walk: any item edit stales the take.
- Appended dependency token, ONLY when the take has a `stance` or `action`: one `{"upperRifle": [propPrimPath, holdName, joint,
  <grip as rh.enc_value> | null]}` per prop take holding this character in `hand_r` / `hand_l` (sorted by prop path). Reason: the
  left-hand foregrip goal is computed from the held prop's grip. A gesture-only take appends nothing.
- NOT dependencies: item targets (aimTarget / target prims) and the rifle prop's recording. Two characters aiming at each other
  would otherwise stale each other forever (re-record loop), and the prop already depends on the character's recording (heldBy).
  Consequence: re-recording an aim target does not stale the aimer.

## 4. Validity codes (`_route_upper.py`; problems are `{code, item, detail, severity}`)
`severity`: `invalid` = not bakeable until fixed; `amber` = warning, still bakes. Never an edit block.

| Code | Severity | Where decided | Rule |
|---|---|---|---|
| `UPPER_ANCHOR_MISSING` | invalid | shot model | anchorMark is not a mark of the take (mark removed later). **Added by D** (not in doc 108's list; needed: removing a mark is never refused) |
| `UPPER_TARGET_MISSING` | invalid | shot model | aimTarget / target prim path does not resolve on the stage |
| `UPPER_NO_RIFLE` | invalid | shot model | a stance / action, and no prop take holds this character in `hand_r` / `hand_l` (doc 99 hold; `spine_05` = on the back = not held). Any held prop counts as "the rifle" - there is no rifle tag |
| `UPPER_HAND_BUSY` | invalid | shot model + preview | static: a gesture's hand (both = left + right) is a hand a prop is held in. Timed: any gesture overlapping a stance (both hands are on the rifle) |
| `UPPER_OVERLAP` | invalid | preview | same channel overlaps: stance/stance, action/action (an action with unknown end: only an equal start), gestures sharing a hand |
| `UPPER_ACTION_NO_STANCE` | invalid | preview | an action whose start is in no stance span ([start, end)). **Added by D** (doc 108: "action ... needs a stance") |
| `UPPER_IN_TRAVERSAL` | amber | preview | the span overlaps a USED traversal's [take_off, landing] |
| `UPPER_CLAMPED` | amber | C++ only | `_route_upper.clamped_problems(rows)` is the hook: the preview reads `result["upper_clamped"] = [{item, distance_cm}]` if the C++ ever returns it |
| `UPPER_NOT_BAKED_YET` | invalid | shot model | TEMPORARY, the PAIR_NOT_BAKED_YET pattern: every take with an item. Today's C++ bake reads `bakeable` / `problems` and refuses. **Stream C deletes it** (and the `_route_bakeable` TAKE_RULES row) in the change that lands the driver |

The shot model has no times, so the timed rules run in the solve preview (and must run in the C++ bake, which has times). The
static ones run on every read and block the bake.

## 5. Agent surface
- `animlib.add_route_upper_item` / `set_route_upper_item` (`clear: [...]`) / `remove_route_upper_item`: `write-stage`, in
  `_MANUAL_CMDS` (the tray's Upper body lane uses them via `apply_manual_route_edit`). Input checks: character take only, anchor
  mark must exist NOW, prim paths under `/world/{scope}/`. `aim_target` / `target` accept a prim path, the prefixed string, or
  `[x, y, z]`; `''` clears.
- Mirrors `propose_add/set/remove_route_upper_item` (`proposal`), whitelisted in `bp.WHITELIST`; the add mints handle
  `@upperN` (new handle kind; `item_name` and `anchor_mark` handles are resolved / normalised like marks). Proposal take entries
  get `upper` + `upper_changed` ONLY when either side has items (every other entry unchanged); no `changes[]` rows (the tray
  words item edits from `ops[]`, as for take settings).
- Views: `take_view` / `get_route_take` add `upper` (item views, defaults filled) on CHARACTER takes only.
- Solve preview: `preview_route_solve(..., upper=None)` and `preview_route_take_solve` (passes the take's items). The C++
  payload is unchanged; the result gains `upper` = [{name, kind, start_seconds, end_seconds, start_frame, end_frame, end_rule
  (duration | next_stance | take_end | clip | unresolved), problems}] and `upper_problems`. No items = no keys.
- Rename rewrite covers `upper:aimTarget` / `upper:target` (prim-path form).
- Skill `theatre_py/skills/choreograph-performance/SKILL.md`.
- `theatre_tools.json` regenerated with `gen_theatre_api.generate()` (250 -> 256 tools; changed: add/set_route_beat + their
  mirrors, preview_route_solve, preview_route_take_solve; no import errors).

## 6. What the C++ side must mirror (streams C / E)
1. **Read the item attributes exactly as section 2.1**, with the defaults that are never authored (anchor arrive, offset 0,
   blends 0.25, loop false, stance duration = to next stance / take end). The cleanest source is `get_route_take`'s `upper`
   (defaults already filled in).
2. **Timing**: section 2.1 span semantics; the bake uses its own arrive / leave per mark. Items never change the route timing.
3. **Validity mirror** in the bake: the timed rules of section 4 (OVERLAP, HAND_BUSY-in-stance, ACTION_NO_STANCE, amber
   IN_TRAVERSAL) plus UPPER_CLAMPED from the reach envelope. Emit `upper_clamped` rows in the preview result if you want the
   Python hook to surface them.
4. **Fingerprint**: CODE key `upper` (`;upper=route-upper/1 <date>`, + `upperclips=<md5 of the resolved clip list>`) ONLY on
   takes with upper items or perform beats; add to `CodeKeys` and the automation test's `FeatureKeys`.
5. **`beat_clips.json` - two hazards in today's C++ (`TheatreBeatClips.cpp`, `TheatreShotSimCommon.cpp`)**:
   a. `ParseClipList` REFUSES an unknown top-level key: adding `"upper"` to the file before C++ accepts it makes the whole clip
      list unreadable - every lookAround bake refuses and every clip-playing take's fingerprint reads `beat_clips.json=unreadable`
      (out of date). **Order: C++ accepts `upper` first, content second.** (Python's reader only reads `pairs` and accepts both
      new sections - tested.)
   b. `BeatClipListHash` hashes EVERY kind under `beats`. Adding `beats.perform` therefore flips every take that baked a
      lookAround clip to SOLVER CHANGED (beat_clips.json). The brief's assumption "the md5 rule is unchanged for takes that
      don't use them" is FALSE with today's code. Fix in stream C: exclude `perform` from BeatClipListHash (it belongs to
      `upperclips=` on the takes that use it). Python computes no such md5 (C++-only), so nothing to change here.
6. **Remove** `UPPER_NOT_BAKED_YET` (`_route_upper.static_problems`, `NOT_BAKED_YET_DETAIL`), flip the `_route_bakeable`
   `perform` row and the TAKE_RULES upper row, and update `test_route_bakeable.py` / `test_route_upper.py` in the same change.
7. Tray (E): items come from `get_route_take.upper`; writes through `apply_manual_route_edit` with the three cmds; resolved times
   from `preview_route_take_solve.upper`.

## 7. Defaults chosen by D (two-way doors, flag if wrong)
- `hand` required on gestures; `durationSeconds` required on gestures (no default was specified).
- `fingers` allowed only on `pose`; `target` optional on every gesture.
- "Rifle held" = any prop held in hand_r / hand_l (no rifle tag exists; doc 108 s2's `theatre:hold:foregrip` is stream C's).
- Take end for a duration-less stance = shot end (else last mark's predicted leave).
- Items listed by name (creation order), never by time.
