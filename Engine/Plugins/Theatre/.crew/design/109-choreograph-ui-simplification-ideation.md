# 109 - choreoGRAPH UI simplification (IDEATION, nothing built)

Status: ideation, 2026-11-10. Read-only research; no code changed. Lead's challenge: *"make it simple enough for a 5 year old
to use"*. Scope: the choreoGRAPH tray (character / prop / camera tabs, Cast view), its mark cards, the problems it shows, and
where the new arms controls go. The backend (theatre_py handlers, the route file) stays as it is unless a section says
**BACKEND CHANGE**.

Reading time: sections 1-8 are about 15 minutes. The full control inventory is the appendix.

---

## 0. The short version

- **The tray shows the data model, one control per stored field.** Mark, leg, beat, event, sync, pair, hold, follow, upper item:
  each one has its own pill, menu or text box on the card. A 5-year-old does not need fewer *features*; they need fewer
  *nouns*. The fix is a **verb layer**: "Point at...", "Hold...", "Follow...", "Arrive with..." each makes the one-to-four writes the
  director means, as **one** Ctrl+Z. The edit path already supports this: `animlib.apply_manual_route_edit` takes a `steps`
  batch that is all-or-nothing and one undo step, and its allowed list already includes the upper-body, hold, weapon and follow
  writers (`theatre_py/python/animlib/apply_manual_route_edit.py:10-36`). **No backend change is needed for the verbs.**
- **Recommendation: Concept A, "sentence cards"** (section 4). Each mark card collapses to one plain sentence ("walks to Mark 2 ·
  stops · points at Lamp"); only the selected card opens. One **+ Do** button per card replaces + Beat, the traversal pill, End,
  Leaves, Arrive with and the takedown items. Arms are a **band under the strip**, lined up with the cards. Expert settings move
  behind **More**, each with a dot when it is not the default. Nothing is removed.
- **Problems become one sentence plus one Fix button**, written by a tray-side wording table keyed by the problem code. The
  sentences from Python and C++ stay as they are, because the agent, the log and about 40 automation tests read them.
- **Pushback, plainly:**
  1. "5 years old" is the wrong test. The right test: a director who has never seen choreoGRAPH does the four scenarios in
     section 4 **without reading a tooltip**. I designed for that test.
  2. The lead's second scenario ("A aims the rifle at B's head while B kneels") **cannot be delivered by any UI today**. There is
     no kneel or cower clip in `Content/Direction/beat_clips.json` (`beats.perform` has two idle breaks, a pistol scan and 13 hit
     reacts). Aiming at a character aims at the **centre of its bounds**, read **once when recording starts**, not at the head and
     not following it (`.crew/design/108b-stream-C-as-built.md` decision 7). This needs content plus a small **BACKEND CHANGE**
     (question 3).
  3. I agree with the lead's ruling that arms are added **from the mark card, next to + Beat**. I disagree with drawing the arm
     items **inside** the card. A stance spans several cards, and the cards already scroll inside themselves because they
     overflow (`STheatreBlockingActorTab.cpp:1380-1383`, the "leaking all over the place" fix). Add from the card; draw the arms in
     a band under the strip. This matches his own "a stance is a band spanning cards".

---

## 1. Inventory (summary; full table in the appendix)

I counted about **150 distinct visible controls, labels, badges and messages** on the tray's four surfaces. They come from about
330 `LOCTEXT` strings in `STheatreBlockingActorTab.cpp` alone, plus `STheatreBlockingCastView.cpp`, `STheatreBlockingTray.cpp`,
`STheatreBlockingProposalPanel.cpp`, `STheatreBlockingChatLine.cpp`, the timeline bar and the viewport tie labels.

| Surface | Controls | Needed every shot | Sometimes | Rarely / expert |
|---|---|---|---|---|
| Tray chrome + cast chips | 9 | 4 | 3 | 2 |
| Cast view (lanes, Together, rows) | 22 | 3 | 9 | 10 |
| Character tab toolbar + banners | 10 | 3 | 3 | 4 |
| Character mark card + leg + beats | 45 | 5 | 14 | 26 |
| Traversal on a card | 14 | 0 | 5 | 9 |
| Takedown / attack | 18 | 0 | 6 | 12 |
| Prop tab (take row + kinematic cards) | 24 | 2 | 8 | 14 |
| Camera tab (take row + kinematic cards) | 17 | 2 | 6 | 9 |
| Proposal panel, chat, timeline bar | 14 | 3 | 6 | 5 |

**About 25 controls are needed on every shot. The other ~125 are shown at the same visual weight.**

The every-shot set: pick a character; Add Marks; drag a mark in the viewport; + Beat > idle / turn; gait; Play; Record; Accept /
Reject; ask the agent.

---

## 2. What makes it hard (top problems, with evidence)

**P1. One card shows everything at once.** A character mark card stacks, in this order: name, kind, a headline; Delete; + Beat
(9 kinds plus Takedown... and Attack...); the traversal pill; End (last mark); Leaves (START); Arrive with plus its status; the
Arrive-with form; traversal notes; jump / drop notes; clearance warnings; the draft form; the takedown form; the tie form; the
obstacle-pick prompt; then the beat stack. Each beat row has length, Delete, a timing line, a verdict line, Advanced (provider,
variant, elastic, until shot end), and turn modes ("degrees (+ = right)" / "face direction" / "face a target")
(`STheatreBlockingActorTab.cpp:1149-1500, 2241-2630`). The card got its own scroll box because it no longer fits (`:1380`).

**P2. Engine words and storage words.** Beat kinds are listed by their identifiers: `idle`, `turn`, `lookAround`, `sitOn`,
`standUp`, `lookAt`, `fall` (`:1165-1172`). Text boxes ask for `prim path or place:<id>`, `place id`, `slot`, `x y`,
`x, y, z cm` (`:1638-1652, 2520-2525, 3210`). The take picker shows the raw state: `[NEVER_BAKED]`, `[MISSING_ARTIFACT]`,
`BAKE CODE CHANGED`, `SOLVER CHANGED` (`TheatreRouteEdit.cpp:2027`, `TheatreRouteTake.cpp:384-391`). Mark names are storage
handles: `m003`, beat `b002`, upper item `u003`. Tooltips cite design docs and development plans: "(doc 95)", "not recorded in
v1 (doc 93)", "not baked until the S4 spike" (`:1171, 1711, 3169`). Other words a director should never meet: "Route take",
"bake", "pin", "re-pins the crossing", "provider", "variant", "elastic", "nudge", "joint", "the direction registry".

**P3. The UI asks for the system's terms, not the director's intent.** Today the director says "stop here" by adding an
`idle` beat, because a mark with no beats is passed through: "no beats - doesn't wait here" (`:1744`). To get "points at the lamp",
the director would add a stance or gesture item, anchor it to a mark, set an offset, and separately add an idle so the legs
wait. The lead's own words, "the agent needs to interpret this as A is idling and then raises their hand to point", describe a
composite verb. The UI should make that same composition.

**P4. Hidden state and modes.** Add Marks is a sticky mode (Esc to leave), and so are the obstacle pick, the aim pick and the cast
pick. Three inline forms open inside a card (Arrive with, takedown, tie). "Move together while selected" changes what dragging
one mark does, based on the cast-view tick boxes. The prediction can be stale (`~`, "(stale)"). None of this is visible at the
point where the director acts.

**P5. Problems are paragraphs with no button.** Examples, verbatim:
- "mark m004: the character is still seated when it leaves this mark for m005; a seated character may not leave its mark - add a
  standUp beat after its sitOn" (`_route_posture.py:118-120`)
- "Manny's takedown (m003/b001) follows nobody - tie it to the victim's takedown beat (Place attacker)" (`_route_pairs.py:252`).
  Manny is the **attacker**, but the sentence calls it Manny's takedown.
- "the approach meets Crate's face 52.0 deg off square-on (at most 45 deg) - move the mark before it so the character comes at
  the obstacle straight" (`TheatreRouteCrossing.cpp:240`)
- "takedown m003/b001: record Guard first (Record does both, Guard first) - Guard's takedown has no recording playing (state
  STALE) to aim Manny at. Nothing simulated." (`TheatreGenAnimBaker.cpp:2513`)
- The banner prefix "INVALID: ..." (`STheatreBlockingActorTab.cpp:587`), shown in red, for a take the director may be halfway
  through building.

Most of these have a **mechanical fix the UI could do**: add Stand up; Re-place; Record (which already orders leaders first:
`TheatreRouteButtons.cpp:88-140`, using the take's dependencies including `follows` and `heldBy`, `_route_islands.py:37-53`).
Instead the text tells the director to do it by hand. Prop and camera tooltips even say "Record jeep1 first, then jeep2"
(`:5292, 5450`). Record already does that by itself.

**P6. Tooltip noise.** "One Ctrl+Z" / "Ctrl+Z brings it back" appears in more than 40 tooltips. When every tooltip says it,
nobody reads it. Say it once, in the tray's empty state and in the Edit menu.

**P7. Three places for "who goes with whom".** "Arrive with" on a card, Together / Leader / Sync / Spacing / + Row in the Cast
view, and Follows / Held by on prop and camera tabs. They are the same idea, one thing tied to another, behind three different
UIs. The viewport already draws tie lines labelled "with" / "takedown" (`TheatreBlockingTieService.cpp:655-667`). That is the
one place where these links are easy to see.

---

## 3. Principles

1. **One sentence per card.** A collapsed card reads like a line of a script: *"walks to Mark 2 · stops 2 s · points at Lamp"*.
   The sentence is built from the take view the tray already reads; no new data is needed.
2. **Verbs, not nouns.** One **+ Do** menu. Its entries are things a person does: Wait, Turn, Look around, Sit, Stand up, Point
   at..., Wave, Raise hand, Hold..., Aim at..., Fire, Reload, Take down..., Arrive with..., Vault over..., Keep walking. Each verb
   writes whatever it takes, as one Ctrl+Z, through `apply_manual_route_edit` `steps`.
3. **Pick in the viewport, never type a path.** Every "target" field becomes "click it". The camera aim and the obstacle pick
   already work this way (`:3475, 2860`); the rest should too.
4. **Defaults are right and invisible.** Gait auto, natural time, stop at the end, walk around, leave at frame 1, follow ground
   off, bank off, clearance 50 cm: when a setting is at its default, it is not drawn. A setting the director changed shows as a
   word in the sentence ("runs", "already walking", "leans into turns").
5. **Progressive disclosure, one level deep.** Collapsed card, then the selected card's details, then **More**. Nothing is nested
   deeper than that. A dot on More means "something in here is not the default".
6. **One problem per card, worst first, with a Fix button** whenever the fix is mechanical. The full sentence and the code go in
   the tooltip and the log.
7. **The viewport is the main surface.** Marks carry their number and sentence as a label. Clicking a mark selects its card.
   Ties are lines. The tray is the script; the viewport is the stage.
8. **The agent is the expert path, and it is visible.** "Ask" sits in the tray header (it already does, `STheatreBlockingTray.cpp:340`),
   and every problem tooltip offers "Ask the agent to fix this". The agent's edits arrive as a proposal (house rule); the
   proposal panel reads in the same sentences as the cards.
9. **Plain names.** "Mark 3", not `m003`. "Anna", not a prim path. "Recorded", "Not recorded yet" and "Needs recording again",
   not `NEVER_BAKED` / `STALE` / `SOLVER CHANGED`. No storage words, no doc numbers, no "v1" / "beta" / "spike".

---

## 4. Three concepts

### Concept A - Sentence cards (evolve the strip)

The horizontal strip stays. Cards shrink to a sentence. The selected card opens downward into a details area. Arms are a band.

```
 choreoGRAPH  [Cast] [Anna*] [Ben] [Rifle] [Cam_A]  [+ Add]                    [Ask...]  [v]
 ┌ Anna ─ take 2 · Recorded ✓ ─────────────────────────────── [+ Add mark]  ends 9.4 s ┐
 │                                                                                      │
 │  ┌Start──────────┐  walks 3.1s  ┌Mark 1─────────┐  runs 2.0s  ┌Mark 2──────────────┐ │
 │  │ by the door   │ ───────────▶ │ passes the    │ ──────────▶ │ stops 2 s ·        │ │
 │  │               │              │ crate (vault) │             │ points at Lamp     │ │
 │  └───────────────┘              └───────────────┘             └────────[+ Do]──────┘ │
 │  ARMS ··························· ▕████ aims at Ben ██████████████████████████▏      │
 │                                                               ▕▓ point ▓▏          │
 │  ── Mark 2 ───────────────────────────────────────────────────────────────────────── │
 │  Gets there:  [walking ▾]  pace [run ▾]  time [natural 2.0s]                         │
 │  Does here:   1. Wait 2 s            [x]                                             │
 │               2. Point at Lamp (R)   [x]                                             │
 │  Ends:        [stops ▾]                                    [More •]   [Delete mark]  │
 └──────────────────────────────────────────────────────────────────────────────────────┘
```

**+ Do** (the same menu on every card; items that do not apply are greyed with a one-line reason, never hidden):

```
 + Do
 ─ Stay ──────────  Wait · Turn... · Look around · Sit on... · Stand up · Fall (not recorded yet)
 ─ Hands ─────────  Point at... · Wave · Raise hand · Hands up · Show palm
 ─ Weapon ────────  Hold... · Aim at... · Fire · Reload · Lower weapon
 ─ With others ───  Arrive with... · Take down... · Attack...
 ─ Getting here ──  Vault over... · Keep walking past
```

**Problem state** (one line, worst first, Fix button; the tooltip has the full sentence, an "Ask the agent" link, and the code
in small grey text):

```
 ┌Mark 2──────────────────────┐
 │ stops 2 s · fires          │
 │ ! Fires before aiming      │
 │   [Start aiming earlier]   │
 └────────────────────────────┘
```

### Concept B - The script page

The tray becomes a vertical list of sentences for the whole shot, with all characters interleaved in predicted time order, like
a screenplay. Click a sentence to select its mark in the viewport. An inline **+ then...** after any line adds the next action.

```
 SHOT sh002                                                  [Play] [Record]   [Ask...]
  0.0s  Anna      starts by the door.
  0.0s  Ben       starts at the bench.                                   ← together ─┐
  3.1s  Anna      walks to Mark 1 and vaults the crate.                              │
  5.1s  Anna      runs to Mark 2, stops 2 s, points at the Lamp.   + then...         │
  5.1s  Ben       arrives at Mark 2 with Anna.                     ! 0.4 s late  [Fix]┘
  6.0s  Anna      aims the rifle at Ben ─────────────────────── until the end.
```

### Concept C - Stage first, time lanes

Everything is created in the viewport. Select a character, click to place marks, and a small floating **+ Do** bubble appears
next to the selected mark (a Slate overlay at the mark's screen position). The tray becomes a thin lane per cast member drawn
**to time scale**, like an editing timeline: leg segments, stop blocks with action chips, an arms band above.

```
 viewport:      (Mark 2)●──[+ Do][Wait][Point...]          tray:
                                                       Anna │▬▬walk▬▬▬|vault|▬run▬▬[stop·point]██aim██████│
                                                       Ben  │▬▬▬▬walk▬▬▬▬▬▬▬▬▬▬▬▬▬▬[with Anna ✓]──────────│
                                                       Rifle│ held by Anna ································│
                                                            0s        2s        4s        6s        8s
```

### Walkthroughs and click counts

A click is a mouse press, a menu choice or a viewport pick. Typing a number counts as 1. Esc is not counted.

**S1. "A walks to the window, stops, points at the lamp."**

| | Steps | Clicks |
|---|---|---|
| Today | Anna chip; Add Marks; click the window; Esc; + Beat > idle (a mark with no beats is walked through); type a length. **Point: not in the tray today**, only through the agent (`add_route_upper_item`). | 6 + agent |
| A | Anna chip; + Add mark; click the window (the new card is selected); + Do > **Point at...**; click the lamp. *Point at* writes a gesture item timed from the arrival **plus** a Wait as long as the gesture when the mark has no beats, in one batch: the lead's "idling, then raises their hand to point". | **6** |
| B | Anna line + then... > walks to... > click the window; + then... > points at... > click the lamp | 6 |
| C | click Anna; click the window; bubble Point...; click the lamp | **4** |

**S2. "A aims the rifle at B's head while B kneels."** Assumes a Lyra rifle kit prop placed in the shot that carries its own grip
and foregrip (lead, today).

| | Steps | Clicks |
|---|---|---|
| Today | + Add > rifle; Rifle tab; Create Route take; Held by > Anna; Weapon > rifle; (joint default). **Aim: agent only.** **Kneel: no clip exists.** | 6 + agent + impossible |
| A | Anna's Mark 2 + Do > **Hold...** > click the rifle (one batch: `create_route_take` for the rifle if it has none, then `set_route_hold`, then `set_route_hold_weapon` from the kit prop's own type); + Do > **Aim at...** > click Ben (a stance band from this mark to the next stance or the end). Ben's mark + Do > **Kneel** (needs the clip). | 4 + 3 + 2 = **9** |
| B | Anna line + then... holds... rifle; + then... aims at... Ben; Ben line + then... kneels | 9 |
| C | the same as A, from the bubble | 8 |

**"At B's head" is not deliverable today in any concept**, because the aim target is a bounds centre read once (section 0,
pushback 2). Options are in question 3.

**S3. "Two characters arrive together."**

| | Steps | Clicks |
|---|---|---|
| Today (row) | Cast chip; tick Anna; tick Ben; + Row; click | **5** |
| Today (one mark) | Ben's card Arrive with...; Anna; Mark 2; Set | 4 |
| A | the row path stays as it is (it already works); on a card, + Do > **Arrive with...** > click Anna's mark **in the viewport** (no list to scan) | **3** |
| B | Ben line + then... arrives with... click Anna's line | 3 |
| C | select Ben's mark; bubble Arrive with...; click Anna's mark | 3 |

**S4. "Jeep convoy and a follow camera."** Jeep1 drives N marks; Jeep2 follows; Cam_A rides with Jeep1.

| | Steps | Clicks |
|---|---|---|
| Today | + Add (Jeep1, Jeep2, Cam_A via the picker, about 4); Jeep1: Create Route take, Add Marks, N clicks; Jeep2: Create Route take, Follows > Jeep1; Cam_A: Create Route take, Follows > Jeep1, frame the camera, Capture offset; Record | **~13 + N** |
| A | + Add (about 4); Jeep1: + Add mark (creates the take with START), N clicks; Jeep2: **Follow...** > click Jeep1 (creates the take in the same batch); Cam_A: **Ride with...** > click Jeep1, frame it, **Keep this framing**; Record | **~10 + N** |
| C | the same picks, from the viewport | ~9 + N |

### How the concepts compare

| | A Sentence cards | B Script page | C Stage first + time lanes |
|---|---|---|---|
| Reads like the lead's sentences | good (per card) | best | fair |
| Shows where things are | through the viewport labels | weak | best |
| Shows timing and together | prediction numbers | interleaved by time | best (to scale) |
| Build cost | **small slices, mostly existing widgets** | rewrite of the tray body | rewrite + viewport overlay in Theatre.exe (risky: it skips EditorInit) |
| Risk to Friday | low | medium | high |
| Agent fit | sentence = proposal text | best | fair |

---

## 5. Recommendation: A now, with B's sentence engine, and C's bubble later

**Pick A.** It reuses the strip, the edit service, the batch path and the existing pickers. It can ship in slices that are each
safe on their own. It fixes the lead's complaint about the cards directly.

Take two parts from the other concepts:
- **B's sentence engine**: one pure function (`take view -> sentences`) used by the card header, the proposal panel ("The agent
  wants to: Anna runs to Mark 2 and points at the Lamp") and the viewport mark labels. Built in slice 2 and unit-testable.
- **C's + Do bubble** in the viewport: last, after the Theatre.exe overlay is spiked.

### Where every capability goes (nothing lost)

| Today | After (A) |
|---|---|
| Cast chips, + Add, Pick in viewport, Remove, Ask agent, collapse | **unchanged** (Ask gets the label "Ask") |
| Take picker `name [STATE]` | `take 2 · Recorded ✓` / `Not recorded yet` / `Needs recording again`; "SOLVER / BAKE CODE CHANGED" becomes "Made with an older version: still plays; Record to update" |
| + New take | take picker menu > **New take** |
| Create Route take (no-take panel) | folded into the first verb (+ Add mark / Follow... / Ride with... / Hold...); the empty tab says "Click **+ Add mark**, then click where Anna goes" |
| Add Marks toggle | **+ Add mark**; still sticky with Esc, and the header says "Click where Anna goes next · Esc to stop" |
| "ends 9.4 s" (~ when stale) | kept; "~" becomes a muted "(updating)" |
| Card: name, kind, headline | sentence + one problem line |
| Card: Delete | details > Delete mark |
| + Beat kinds (idle, turn, lookAround, sitOn, standUp, lookAt, fall) | + Do > Stay (plain names) |
| Draft form (place id / slot / prim path) | the verb asks for a **click** (seat / target); typed fields go to More |
| Beat row: length, Delete, timing line, verdict | details > "Does here" list: `Wait 2 s [x]`; timing in the tooltip |
| Beat Advanced: provider, variant, elastic, until shot end | **More** (variant shown as "clip"; elastic as "waits as long as needed"; until shot end as "keeps going to the end") |
| Turn modes: degrees / face direction / face a target | Turn... > `Left 90 · Right 90 · Turn around · Face...(click)`; typed degrees and x y go to More |
| On arrival | Turn's own option "while arriving" (default off) |
| Leg: gait pill, time box | details > "Gets there: pace / time"; the sentence says "runs 2.0 s" only when changed |
| "auto (carries run)" | the sentence says "keeps running" |
| End: stop / walk on | details > Ends: `stops / keeps walking` (last mark only) |
| Leaves: at frame 1 / before | START details > "Already walking when the shot starts" (More: how long before) |
| Traversal pill: walk / vault / hurdle / mantle / climb, back to auto, re-pick, remove old | + Do > Getting here > **Vault over...** (click the obstacle); climb and jump stay automatic and appear as words in the sentence ("climbs onto the wall"); More > "Change how" / "Back to walking around" / "Pick another obstacle" |
| "vault available ... Accept / Hurdle" suggestion | one chip in the sentence: `[vault the crate?]` (click = accept, one Ctrl+Z) |
| Traversal status (Crossing OK, INVALID code, height, not checked) | problem line only when something is wrong; "Crossing OK" disappears |
| Obstacle missing / unpinned (from the old Event menu) | problem line + Fix "Pick the obstacle again" |
| Landing-carried / jump-drop notes | sentence word ("jumps down") + a problem line if it lands off the mark |
| Arrive with... form (character, mark, offset, after / before, Set / Clear / Cancel) | + Do > Arrive with... > **click the other character's mark**; offset and clear in the details row "arrives with Anna [+0.0 s] [x]" |
| Sync status (late / early / not playing / keeps up) | problem line with a Fix (see section 6) |
| Takedown... / Attack... / Change takedown / Tie / Untie / Attack from / Place / Re-place / after: gets up | + Do > With others > **Take down...** (victim side: pick the side, then the clip) / **Attack...** (click the victim; Place runs in the same batch). The details hold side, clip, "gets up / stays down" and Untie. The Re-place banner becomes the problem line's Fix |
| Clearance warnings (too close) | amber problem line: "may bump into Ben near Mark 3" |
| "Holds:" line on a character | sentence word "holding Rifle"; + Do > Hold... |
| Prop: Held by, at joint, Other joint, Capture grip, Copy grip from, Discard nudge, **Weapon (new)** | prop tab top line: `Held by [Anna ▾]  Weapon [rifle ▾]`; More: joint, Keep it in the hand like this (capture), Copy grip from, Snap back to the hand (discard) |
| Prop: Follow ground | top line toggle "Drives on the ground" |
| Prop: Follows, gap spacing / delay, cm right | top line `Follows [Jeep1 ▾]`; More: "how far behind (m or s)", "to the side" |
| Prop: Bank into turns, strength | top line toggle "Leans into turns"; More: strength |
| Prop cards: Faces, ease, hold, End | details on the selected card; defaults hidden |
| Camera: Look at / Rotation as now / Hold earlier aim / point | card verb **Look at...** (click) / **Keep this angle**; point x,y,z goes to More |
| Camera: Follows, Capture offset, lag, Pitch / roll, Clear | top line `Rides with [Jeep1 ▾]  [Keep this framing]`; More: lag ("smoothing"), "Ride the bumps", Clear |
| Camera: Ground clearance + cm | top line "Stays above the ground" (on by default, so drawn only when off); More: height |
| Cast view: lanes, ticks, Together, Leader, Sync every / stops, Spacing, + Row, row tools (gait, travel, + Beat, elastic on followers, Accept vault, Re-lay, Delete row) | **unchanged in slice 1-6** (it is already the clearest part); words only: "Sync: every mark / stops only", "elastic on followers" becomes "the others wait for the leader" |
| Ties list (TIES n) | unchanged; it is the viewport legend |
| Proposal panel: changes, BROKEN, Accept, Reject | changes listed as sentences; BROKEN becomes "This change no longer fits: ... Ask the agent to redo it, or Reject" |
| Chat window (Send / Stop / Submit, clarification picks) | unchanged |
| Timeline bar Play / Record, per-cast rows, status, progress | unchanged; row badges in words |
| Refusal banner (verbatim, Dismiss) | kept, but the first line is the wording-table sentence; "Show details" expands the verbatim text |
| "A choreoGRAPH proposal is open..." | "The agent's suggestion may need a fresh look after your change." |
| Console twins (`Theatre.Blocking.*`, `Theatre.Route.*`) | unchanged (expert / test path) |

---

## 6. Error messages

### Style guide
1. **Who, what, how to fix.** At most one sentence, then one **Fix** button. *"Anna fires before she raises the rifle. [Start aiming earlier]"*
2. **Names, not handles.** "Mark 4", "Anna", "the crate". Never `m004`, `b002`, `u003`, `/world/...`, `rt_1a2b`.
3. **No codes, states or system words in the sentence.** Not INVALID, STALE, SOLVER_DRIFT, op, prim, Route take, bake, pin,
   island, provider, joint, doc N, v1, beta, spike. The code goes in the tooltip footer (small, grey) and in the log.
4. **Colour means one thing.** Red = "won't record until fixed". Amber = "records, but look at it". Grey = information.
5. **Round the numbers.** Seconds to one decimal. Use cm only when the director will act on the number. Angles only in More.
6. **Don't tell the user to do what Record does.** Record already orders leaders first and re-places takedown marks.
7. **Mention undo once**, not in every tooltip.

**Where the wording lives (no backend change):** a tray-side table, **problem code + fields -> sentence + Fix action**, used by
the card, the banner and the proposal panel. The Python and C++ sentences stay as they are, because the agent reads them, they
are logged, and tests assert them word for word (for example, `TheatreRouteSyncTest.cpp:315-690`). When a code has no entry in
the table, the tray shows the source sentence, so nothing is ever blank.
**BACKEND CHANGE (small):** posture problems (`_route_posture.py`) are raised as plain `ValueError` text with **no code**, so the
table cannot key on them. Add codes (for example `POSTURE_SEATED_LEAVES`, `POSTURE_FALL_NOT_LAST`) next to the existing text.

### Before -> after (real messages)

| # | Before (verbatim) | After | Fix button |
|---|---|---|---|
| 1 | `INVALID: <reason>` banner (`STheatreBlockingActorTab.cpp:587`) | **Won't record yet:** <after-sentence> | the row's Fix |
| 2 | take picker `[NEVER_BAKED]` / `[MISSING_ARTIFACT]` / `[STALE]` | Not recorded yet / Recording missing / Changed since recording | Record |
| 3 | `SOLVER CHANGED` / `BAKE CODE CHANGED` | Made with an older version: still plays. Record to update. | Record |
| 4 | "mark m004: the character is still seated when it leaves this mark for m005; a seated character may not leave its mark - add a standUp beat after its sitOn" | Anna is still sitting when she leaves Mark 4. | Add Stand up |
| 5 | "Fall must be the last beat: the character can't carry on after a fall yet (an idle beat follows the fall)" | Nothing can happen after Anna falls. | Move the fall to the end |
| 6 | "Guard's takedown (m003/b002) must be the last beat of the last mark: nothing plays after it yet, and m004 is the last mark" | The takedown must be the last thing Guard does. | Delete Mark 4 |
| 7 | "Manny's takedown (m003/b001) follows nobody - tie it to the victim's takedown beat (Place attacker)" | Manny's attack has no victim yet. | Pick who Manny takes down |
| 8 | "... is a walk takedown; only standing takedowns bake in this beta - walk and run takedowns need the attacker moving into the clip" | Only standing takedowns work for now. | Use a standing one |
| 9 | "Guard and Manny are in one moment or group, which is the multi-character simulation; that is not built - take them out of it..." | Guard and Manny are in a group that can't be recorded yet. The takedown already links them. | Take them out of the group |
| 10 | "0.40 s late at m005 even at a sprint" | Ben reaches Mark 5 0.4 s after Anna, even at a sprint. | Give Anna more time |
| 11 | "2.00 s early at m002 even at a walk - nowhere to wait" | Ben reaches Mark 2 2 s before Anna and has nowhere to wait. | Add a wait before Mark 2 |
| 12 | "takedown m003/b001: record Guard first (Record does both, Guard first) - Guard's takedown has no recording playing (state STALE) to aim Manny at. Nothing simulated." | Manny needs Guard's recording first. Record does both, in order. | Record |
| 13 | "the approach meets Crate's face 52.0 deg off square-on (at most 45 deg) - move the mark before it so the character comes at the obstacle straight" | Anna comes at the crate too much from the side to vault it. Move the mark before it so she comes straight on. | Show me (highlights that mark) |
| 14 | "the event's stored crossing (...) no longer matches its mark (12.3 cm away, 4.0 deg off) - the marks or Crate moved; re-place the mark" | The vault no longer lines up: the crate or a mark moved. | Line it up again |
| 15 | "a vault mark is passed through: add a mark past Crate for the character to land toward" | Add a mark past the crate so Anna knows where to land. | + Add mark (armed) |
| 16 | "upper-body item u002 is a weapon stance, but Anna holds no prop in a hand - hold a weapon (a prop take's hold, hand_r / hand_l) or remove the item" | Anna can't aim: she isn't holding a weapon. | Hold... |
| 17 | "action u003 starts at 4.20 s, outside every rifle stance - an action plays from a stance (add one that covers it)" | Anna fires before she raises the rifle. | Start aiming earlier |
| 18 | "gesture u004 uses the right hand, which holds Rifle - gesture with the other hand" | Anna's right hand is holding the rifle. | Use the left hand |
| 19 | "Rifle is held at joint 'weapon_r', and Anna's skeleton has 0 joints named that (needs exactly one) - pick another joint" | Anna has no "weapon_r" to hold the rifle with. | Hold it in the right hand |
| 20 | clearance tooltip "Centre to centre, from the takes that play. A warning only: recording is never refused. The distance is a setting (Project Settings, ...)" | Anna and Ben pass within 40 cm near Mark 3; they may bump. (A heads-up only: it still records.) | Show me |
| 21 | "BROKEN - {0}. Ask the agent to drop that op." (`STheatreBlockingProposalPanel.cpp:178`) | One of the agent's changes no longer fits: <plain>. | Ask the agent to redo it |
| 22 | "Record is unavailable: choreoGRAPH's bar controller is not running." (`STheatreBlockingDock.cpp:62`) | Record isn't ready. Close choreoGRAPH and open it again. | none |
| 23 | beat menu "lookAt: Look at a prim: asks for the target (stored; not baked until the S4 spike)" | Look at... (coming soon: not in recordings yet) | none |

---

## 7. Build slices (ordered, each ships alone)

All slices are presentation only unless marked otherwise. Sizes are rough C++ line counts. **Coordination:** the main agent is
editing the tray's error wording and a Weapon pill right now. Slice 1 should land **after** that work merges, or be done by the
same person, to avoid two people editing `STheatreBlockingActorTab.cpp` at once.

| # | Slice | Files | Size | Risk | Target |
|---|---|---|---|---|---|
| 1 | **Words pass.** Beat-kind labels, take-state badges in words, the INVALID banner becomes "Won't record yet", typed-path hints removed, doc numbers / spike / v1 removed from tooltips, the Ctrl+Z sentence dropped from tooltips. Add a wording table (new `TheatreBlockingPlainWords.h/.cpp`) with the ~25 most common codes (sync, pair, crossing, upper, hold, follow) and a fallback to the source sentence. | ActorTab, PairText, CastLayout, ProposalPanel, Dock, new PlainWords | M (~450) | low; strings only, but tests that assert tray strings must be updated | **Fri 2026-11-13** |
| 2 | **Sentence engine + collapsed cards.** A pure `take view -> sentence` function (with an automation test); unselected cards show the sentence and the worst problem; the selected card opens the details. | ActorTab, new TheatreBlockingSentence | M (~500) | medium (layout); lead visual check | next week |
| 3 | **+ Do menu with composite verbs** through `steps` batches: Point / Wave / Raise hand (gesture + a Wait when the mark has none), Hold... (prop take + hold + weapon), Aim at... (stance), Fire / Reload (action + stance check), Arrive with... (viewport pick), Vault over..., Keep walking. **Check first:** can a later step use the take path of a take created earlier in the same batch? Mark names can already be predicted from the take's serial counter (`TheatreRouteEdit.h:393`). If the take path cannot be referenced, Hold... is two Ctrl+Z steps, or needs a small backend change. | ActorTab, RouteEdit service | L (~700) | medium | next week |
| 4 | **Arms band** under the strip: chips placed at their anchor card, stance bars spanning cards, click = details, drag the edges = set anchor and offset (the arms band from doc 108, section 4) | ActorTab (new band widget) | L (~600) | medium; depends on the solve preview's per-item times | with the arms release |
| 5 | **Problem line + Fix actions** wired to the wording table (Stand up, Re-place, Record, Start aiming earlier, Use the left hand, Line it up again, Show me) | PlainWords, ActorTab | M (~350) | low | after 2 |
| 6 | **Prop / camera top line + More drawer** with non-default dots | ActorTab prop / camera rows | M (~400) | low | after 2 |
| 7 | **Viewport mark labels** ("2 · stops · points at Lamp") reusing the tie service's text-label technique (`TheatreBlockingTieService.cpp:655`); click a label = select its card | GenAnim mark handle / tie service | S-M | medium (clutter in crowds: bright for the focused character only) | after 2 |
| 8 | **Creating the take inside the first verb** (+ Add mark / Follow / Ride with), and a friendly empty state | ActorTab | S | low | after 3 |
| 9 | **Spike, then build: the viewport + Do bubble** (Concept C) | Blocking mode, new overlay | L | **high** (Theatre.exe overlay, input routing next to the gizmo) | later |

---

## 8. Open questions for the lead (each with my recommendation)

**Lead rulings, 2026-11-10** (answers to the six below; the UI pass is NOT for Friday):
1. Arms added from the card, drawn in a band under the strip: "for now, yes".
2. "Point at..." on a mark with nothing to do also adds a Wait as long as the gesture: "for now, yes".
3. No kneel / cower clip exists: **use the GASP crouch as the stand-in for any kneeling pose**. Agreed to the rest: aim at a
   character's head joint, followed through its recording (bake change), with the fixed-point "at the head" stopgap meanwhile.
4. Rewording in a tray-side table keyed by problem code; backend sentences unchanged; codes added to posture problems: agreed.
5. Expert settings behind More with a not-default dot: yes.
6. "Mark 3" plus a display-only "by the Window": "yes, for now".

1. **Arms: add them from the card, draw them in a band under the strip?** *Recommend yes.* One + Do on the card (your ruling),
   with the items drawn in a band that spans cards (your "stance is a band"). Drawing them inside the card brings back the
   overflow you complained about.
2. **Does "Point at..." on a mark with nothing to do there also make the character stop and wait?** *Recommend yes*, with the
   wait as long as the gesture. That is your own reading ("A is idling and then raises their hand to point"). Without it,
   pointing at a pass-through mark happens mid-walk, which is right only for "points as he walks by"; that stays reachable by
   deleting the Wait.
3. **"B's head" and "B kneels" have nothing behind them today.** *Recommend:* (a) add a kneel / cower clip to `beats.perform`
   (content, no code); (b) **BACKEND CHANGE**: when the aim target is a character, aim at its head joint and follow it through
   its recording. This is a bake change, so the takes that use it read as needing recording again. Fallback for Friday:
   **Aim at... > click B > "at the head"** stores B's head position as a fixed point (`point:x,y,z`, already supported). That
   works only while B stands still.
4. **Rewrite messages in the tray, keyed by code, and leave the Python / C++ sentences alone?** *Recommend yes*: the agent and
   the tests keep their sentences. Plus the small backend change of adding codes to the posture problems.
5. **Move expert settings behind More** (bank strength, camera lag, convoy side offset, clearance height, clip choice, waits as
   long as needed, until shot end, already-walking seconds, joint, grip copy, typed degrees and coordinates)? *Recommend yes*,
   with a dot on More whenever something inside is not the default, so nothing hides silently.
6. **Mark names: "Mark 3" now; let directors name marks ("Window") later?** *Recommend* "Mark 3" plus an automatic, display-only
   "by the Window" taken from the nearest cast or set prop (no storage). A name the director types needs a new stored
   attribute, which falls under the scene-format rule (version bump, upgrade step and old-format test in the same change), so not
   this week.

---

## Appendix - Full inventory

Frequency: **E** = every shot, **S** = sometimes, **R** = rarely, **X** = expert only. File = `Source/TheatreEditor/Private/Blocking/`
unless a path is given. ActorTab = `STheatreBlockingActorTab.cpp`.

### Tray chrome (`STheatreBlockingTray.cpp`, `STheatreBlockingTopBar.cpp`)
| Control | What it does | Freq | Where |
|---|---|---|---|
| choreoGRAPH badge, Close (Esc) | mode title; leave and restore the layout | E | TopBar:53, 103 |
| Cast chip | open the Cast view | S | Tray:568 |
| One chip per cast member | open that member's tab | E | Tray:564-650 |
| Remove from the cast (on a chip) | drop a member | R | Tray:624 |
| + Add / ADD TO CAST picker / Pick in viewport | add characters, props, cameras | S | Tray:677-784 |
| Ask (chat icon) | open the agent's window | S | Tray:340 |
| Collapse / expand; resize grip | tray height | S | Tray:257, 364 |

### Cast view (`STheatreBlockingCastView.cpp`)
| Control | What it does | Freq | Where |
|---|---|---|---|
| Lane tick box; name click / Ctrl / Shift | select characters to direct together; open a tab | S | 1065, 1082 |
| Hint "tick two or more..." | guidance | S | 305-309 |
| Columns START / Row n / on its own / out of row order | row layout | S | 1122-1134 |
| Together: names; Leader pill + menu | who leads | S | 589-599, 544-572 |
| Sync every mark / stops and goal | sync policy | R | 613-623 |
| Spacing field | row spacing (cm) | R | 634 |
| + Row (armed) | place a side-by-side row | S | 641 |
| Row n: gait, travel, + Beat (idle 1 s), elastic on followers | row-wide edits | R | 792-867 |
| Accept vault, Re-lay row, Delete row | row-wide edits | R | 876-901 |
| TIES (n) list, tie rows | legend of with / takedown links | R | 374-408 |

### Character tab: toolbar and banners (ActorTab)
| Control | What it does | Freq | Where |
|---|---|---|---|
| ROUTE label; take picker `name [STATE]` | pick which take to edit | S | 838-847, 813 |
| + New take | another take | R | 876 |
| "ends 9.4 s" / "~" / working... / adding marks... | prediction and status | E | 883-915 |
| Add Marks toggle | click to add marks | E | 931-938 |
| INVALID banner | the take won't record | S | 587-588 |
| Refusal banner + Dismiss | verbatim refusal of the last edit | S | 972-998 |
| "A choreoGRAPH proposal is open..." | warning | R | 1009 |
| Clearance warning (no mark) | too close to another character | R | 1026 |
| Preview message | solver note | R | 1036-1052 |
| No-take panel: Create Route take | first take | S | 1072-1088 |
| "Holds:" line | props this character carries | S | 4989 |

### Character mark card (ActorTab:1149-1500)
| Control | What it does | Freq | Where |
|---|---|---|---|
| Name (m003), kind (STOP / PASS / GOAL) | identity | E | 1335-1346 |
| Headline (arrive time + worst status) | summary | E | 1351-1370 |
| Delete | remove the mark | S | 1375 |
| + Beat menu: idle, turn, lookAround, sitOn, standUp, lookAt, fall | add an action | E (idle, turn), S, R | 1165-1215 |
| + Beat: Takedown..., Attack (tie to a takedown)... | fights | R | 1192-1206 |
| End: stop / walk on (last mark) | end behaviour | S | 1235-1250 |
| Leaves: at frame 1 / n s before (START) | pre-shot start | R | 1261-1290 |
| Arrive with... pill + status + form (character, mark, offset, after / before, Set / Clear / Cancel) | sync | S | 3549-3918 |
| Clearance warnings | too close | R | 1408-1419 |
| Picking prompt "click the obstacle (Esc cancels)" | mode hint | R | 1446 |
| Re-place banner "n cm off" | takedown contact mark | R | 1545-1566 |
| Leg pill: gait auto / walk / run / sprint, "auto (carries run)" | pace | S | 1573-1602 |
| Leg time field "natural 3.1s" | travel time | S | 1606-1618 |

### Beat rows (ActorTab:2241-2630)
| Control | What it does | Freq | Where |
|---|---|---|---|
| BEATS (n) header; "no beats - doesn't wait here" | list | E | 1734-1745 |
| Grip (drag to reorder) | order | R | 313 |
| kind + name (b002), length field, Delete | edit | E | 2255-2287 |
| Timing line "starts +1.2s, lasts 2.0s (stale)" | prediction | S | 2318-2358 |
| Verdict "timing estimated / not timed / not baked: ..." | warning | R | 2363-2417 |
| Turn: mode (degrees / face dir / target), value, on arrival | turn details | S | 2500-2541 |
| lookAt / sitOn target, place, slot fields | typed targets | R | 1638-1652, 2579 |
| Advanced: provider, variant, elastic, until shot end | expert | X | 2433, 2605-2622 |
| Draft form (New X beat on m, Add / Cancel) | typed beat creation | R | 1664-1681 |

### Traversal on a card (ActorTab:1880-2240)
| Control | What it does | Freq | Where |
|---|---|---|---|
| Pill "Pass by / Arrive by: walk / vault / hurdle / mantle / climb", "(set)", "(auto)" | how the leg crosses | S | 1893-2011 |
| back to auto; Pick another obstacle...; (won't bake yet) | edit | R | 1916-2003 |
| "vault available: crate in the way (walk-around +n m)" + Accept / Hurdle | suggestion | S | 2071-2099 |
| Crossing OK / INVALID code: reason / obstacle height / not checked / won't bake yet | status | R | 2200-2227 |
| Obstacle missing; Read-only: not pinned; n traversals (old) + Remove | legacy and broken states | X | 2146-2195 |
| Landing-carried / jump / drop notes | warnings | R | 2054-2062 |

### Takedown / attack (ActorTab:4106-4900, `TheatreBlockingPairText.cpp`)
| Control | What it does | Freq | Where |
|---|---|---|---|
| TAKEDOWN / ATTACK block, title, hits, checking... | summary | R | 1710, PairText:469-833 |
| Takedown form: side, entries, standing only, Cancel | pick the clip | R | 4441-4544 |
| Change takedown... | re-pick | R | 4211 |
| Tie form: candidates, Untie, Cancel; Change tie... | attacker tie | R | 4683-4810, 4250 |
| Attack from: side list | re-side | X | 4365-4382 |
| Place / Re-place attacker | contact mark | R | 4886-4899 |
| after: gets up / stays down; face <attacker> | get-up | X | 3001-3002, 2568 |
| not recordable yet | status | R | 4186 |

### Prop tab (ActorTab:4995-5250, 5264-5415, 5621-5670, 3121-3510)
| Control | What it does | Freq | Where |
|---|---|---|---|
| Follow ground toggle (on / off / mixed) | rests on the terrain | S | 5014-5017 |
| Held by menu / Not held | holder | S | 5031-5064 |
| at: joint, Other joint... | hold joint | X | 5100-5111 |
| Capture grip, Copy grip from, Discard nudge | grip | R / X | 5124-5156 |
| **Weapon pill (being added today)** | none / rifle / pistol / shotgun | S | in progress |
| Follows menu / Not following | convoy leader | S | 5274-5315 |
| gap: spacing / delay, value, cm right | convoy spacing | R / X | 5330-5404 |
| Bank into turns, strength | lean | R / X | 5627-5668 |
| Kinematic card: arrive -, Delete, Faces, End (walk on won't record), hold, ease, time | per mark | S / R | 3156-3175, 3132, 3262-3372 |

### Camera tab (ActorTab:5416-5620, 3185-3510)
| Control | What it does | Freq | Where |
|---|---|---|---|
| Look at... / Rotation: as the camera looks now / Hold the earlier aim / look at point | aim per mark | S | 3185-3210 |
| Follows / Not following | ride with a vehicle | S | 5429-5466 |
| Capture offset | keep the framing | S | 5480 |
| lag s | smoothing | X | 5496-5499 |
| Pitch / roll on / off | ride the bumps | X | 5522-5525 |
| Clear | stop following | R | 5538 |
| Ground clearance on / off, cm | stay above the ground | R / X | 5573-5598 |

### Proposal panel, chat, timeline bar, viewport
| Control | What it does | Freq | Where |
|---|---|---|---|
| PROPOSAL list, No changes yet, BROKEN, Accept, Reject | agent proposal | E when the agent is used | ProposalPanel:133-284 |
| Chat: Direct the cast..., Send / Stop / Submit, clarification picks, Let the agent decide, Thinking... / Still working | agent | S | ChatLine:523-1113 |
| Timeline bar: Play, Record, per-cast rows with state, status text, progress, transport lock | simulate / record | E | `STheatreBlockingDock.cpp` |
| Toasts: Not simulated..., Nothing recorded..., Re-placed n takedown mark(s)... | results | S | `TheatreBlockingBakeController.cpp:261-546` |
| Viewport: mark handles (drag), path lines, proximity lines, tie lines labelled "with" / "takedown", ghost marks + path | the stage | E | `TheatreGenAnimMarkHandle.h`, `TheatreGenAnimPathComponent.cpp`, `TheatreBlockingTieService.cpp:655` |
| Console only: `Theatre.Blocking.*`, `Theatre.Route.*` | tests / diagnostics | X | CLAUDE.md |
