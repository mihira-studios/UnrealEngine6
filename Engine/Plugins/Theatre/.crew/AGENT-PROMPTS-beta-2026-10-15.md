# Theatre beta — prompts to try with the agents

Vetted 2026-10-15 against the code in the matched set: plugin, theatre_py, and theatre-agents (`mihira_agents`). Every row
below was checked against what the agent can actually call, not against design docs.

## Read this first

- **Nothing in the agent host has been run on this build.** The choreoGRAPH agent was rewritten for this beta. No agent
  conversation of any kind has run against the frozen build: not the main chat after the shared-chat change, not the tray
  chat, not choreoGRAPH. SetDesg, Niepce, Dunia and Jeeves last ran live on 2026-10-10, on an older build. Treat this
  document as "what should work", and tell us what actually happens.
- **Agents propose, you decide.** choreoGRAPH puts its blocking in the tray as **ghost marks**. Nothing is written until you
  press **Accept**. Agents never Play, Record, bake, save, publish, or light. After Accept, press **Play** on the timeline to
  see the result, and **Record** to keep it. SetDesg and Dunia show a **plan card** (Build it / Don't build) before any
  large change.
- **Questions come as cards.** When an agent needs to know something, the turn ends with a card. Click an option, or type
  your answer as your next message. Don't restart the host while a card is open: the plan behind it is lost.
- **Use the names in the outliner.** The agents find things by prim name (`paler_1`, `block_2`). Places like "the doorway",
  "the yard", "the street" or "the corner" only work if a prim with that name exists. Otherwise you get a "can't find /
  which one?" card. Give sizes in cm or metres (choreoGRAPH also accepts ft and in).
- Examples use the `cor` test set: shot `sc_02`; characters `paler_1`, `scaler_1`, `trailer_1`; boxes `block_1`,
  `block_2`, `block_21`, `block_211`. Swap in your own names.

### Tags
| Tag | Meaning |
|---|---|
| 🟢 | Built and wired into the agent, but never run live on this build. This is what the beta tests. |
| 🔵 | The same capability ran live through the agent before 2026-10-10, on an older build. Likely to work. |
| 🟡 | Partly works. The note says which part doesn't. |
| 🚧 | The agent can propose it, but it **won't record** in this build (it previews only). |
| ⛔ | Not available in this build. The agent will refuse, or the turn will fail. Listed so you know not to rely on it. |

The **Editor** column under choreoGRAPH is separate. ✅ there means the tray and the bake do this correctly in this build,
tested in the editor by hand. The agent tag says whether the agent can set it up from your sentence.

---

## Where to type

| Panel | Goes to | Notes |
|---|---|---|
| **Main chat panel** | **Jeeves**, who hands the job to SetDesg (sets), Niepce (cameras), Dunia (scene questions, edits) or choreoGRAPH | Start a message with `@setdesg`, `@niepce`, `@dunia` or `@jeeves` to pick the agent yourself. Requests that span agents run one after another (build first, then camera). |
| **choreoGRAPH tray chat button** | choreoGRAPH, with the current shot and the selected character attached | 🟢 **UNTESTED.** This is the **only** way to reach choreoGRAPH. |

> ⚠️ **choreoGRAPH needs the tray chat.** From the main chat, choreoGRAPH refuses with "ask from the choreoGRAPH tray". The
> main chat doesn't send the shot. If the tray chat doesn't answer, choreoGRAPH can't be used in this beta: please report
> it, and block in the tray by hand.

Jeeves says "not available yet" plainly for lighting, baking, and publishing.

**Stop.** Pressing Stop (or closing the panel, or hitting the panel timeout) ends the turn, and the next turn is told what had
already run. A build already running inside the editor may still land after you press Stop. **UNTESTED** on the new panels.

---

## choreoGRAPH — character blocking (tray chat only)

### Walking, running, stopping
| Prompt | Editor | Agent | What to expect |
|---|---|---|---|
| "Walk paler_1 to the far end of block_2 and stop there." | ✅ | 🟢 | It picks a side of block_2 and stops about 60 cm off it. If "far end" is ambiguous it asks which side. |
| "Walk paler_1 forward 4 metres, turn left, then 3 metres and stop." | ✅ | 🟢 | Dead reckoning from where she stands or from a mark. Units: m, cm, ft, in. |
| "Run scaler_1 to block_1, then walk the last part to block_2 and stop facing block_21." | ✅ | 🟢 | Facing a prim works. **It can't face the camera**: choreoGRAPH can't see cameras, so don't ask for "facing the camera". |
| "Have trailer_1 sprint to block_211 and stop." | ✅ (sprint) | 🟢 | Gaits: auto, walk, run, sprint. The Neutral/Relaxed gait *set* can't be chosen by the agent; use the tray. |
| "Make paler_1 pass by block_1 on her way to block_2 without stopping." | ✅ (pass-through) | 🟢 | A mark with no beats is a pass-through. |
| "Start scaler_1 two seconds into the shot, then walk him to block_2." | ✅ | 🟡 | Possible (an idle on the start mark), but not taught to the agent. It may ask or refuse. |
| "Slow scaler_1 down: the walk to block_2 should take 6 seconds." | ✅ (travel time) | 🟢 | Amber warning if 6 s is outside the gait's speed band. |

### Waiting, turning, looking around
| Prompt | Editor | Agent | What to expect |
|---|---|---|---|
| "When paler_1 reaches block_2, have her wait 3 seconds, then turn to face block_1." | ✅ (idle + turn) | 🟢 | Turning toward a *named prim* works. "Turn to face the street" only works if a prim called that exists. |
| "At the end of the walk, have scaler_1 look around as if lost, then hold until the end of the shot." | ✅ (lookAround) | 🟢 | |
| "Turn trailer_1 to face scaler_1." | 🚧 | 🚧 | Turning toward another character previews but doesn't record. "*When he arrives*" is a cue between characters, which the agent will refuse. |
| "Have paler_1 sit on the bench, then stand up after 4 seconds." | 🚧 | 🚧 | sitOn / standUp preview only. It needs a bench prim. |

### Over, onto and off things (traversals)
| Prompt | Editor | Agent | What to expect |
|---|---|---|---|
| "Walk paler_1 up onto block_2." | ✅ | 🟢 | Automatic mantle ("Arrive by: mantle (auto …)"). The top must be at least 80 cm across or it's refused (`top_too_small`). |
| "Get trailer_1 onto block_21, starting from the top of block_2." | ✅ | 🟢 | Climb from a box top. Height is measured from where she stands. |
| "From the top of block_21, have trailer_1 jump across to block_211." | ✅ | 🟢 | Automatic jump. **Don't say "run to the edge"**: marks must sit at least 40 cm inside a top (`off_the_top`), and the agent never changes the gait for a jump: the leg into the take-off speeds up on its own (a run-up at sprint, up to sprint speed) and runs the speed off after the landing (about 3.4 m back to a walk). Too little top for the run-up shows an amber "even a sprint ... reaches only ..." note and a higher arc. |
| "Have trailer_1 jump down off block_211 to the floor and walk to block_1." | ✅ | 🟢 | Automatic drop. Big drops show an amber "heavy landing" note. |
| "Run trailer_1 at block_1 and vault over it, then keep going to block_2." | ✅ (vault) | 🟢 | Because you said "vault", it **won't ask**. It needs a "vault available" suggestion from the preview first, so it may propose twice. Without one it tells you to accept the vault on the mark's card in the tray. |
| "Run trailer_1 to block_2; block_1 is in the way." | ✅ | 🟢 | Here it **should ask**: "walk around it, vault it, or hurdle it?" Pick vault and it adds the mark on the box. |
| "Take trailer_1 the long way round block_1 rather than over it." | ✅ | 🟢 | Walking around is the default. |
| "Build me a parkour run for trailer_1: vault block_1, mantle onto block_2, climb block_21, jump to block_211, drop to the floor." | ✅ each piece | 🟡 | The whole chain from one sentence has never been planned by the agent. Expect the vault to take a second round. |
| "Make trailer_1 run into the mantle onto block_2." | ✅ (run mantle) | 🟢 | |

After a vault, mantle or climb, the character **keeps moving** into the next leg instead of stopping dead (UNTESTED, new in
this build). A STOP mark right after a landing deliberately slows the landing so she can stop on it.

### Several characters
| Prompt | Agent | What to expect |
|---|---|---|
| "Walk paler_1 to block_1 and scaler_1 to block_2." | 🟢 | Two independent routes. These record normally. |
| "Have paler_1 and scaler_1 walk to block_2 together and stop side by side." | 🚧 | Grouped movement previews only. |
| "scaler_1 waits at block_1 until paler_1 arrives, then they both walk out." | ⛔ | Cues between characters can't be expressed yet. The agent should say so. |

### Reading and fixing
| Prompt | Agent | What to expect |
|---|---|---|
| "Who is in this shot and what is each of them doing?" | ⛔ (bug) | The agent can read the cast and the takes, but a question-only turn **finishes as FAILED** (it can only finish by proposing, asking or refusing). The answer text may still show. Known bug. |
| "Why is trailer_1's take marked INVALID?" | ⛔ (bug) | Same bug. It reads Theatre's reason, which may be worded differently from the tray. |
| "Remove the last mark from scaler_1's route." | 🟢 | |
| "Move paler_1's second mark half a metre to the left." | 🟡 | Likely refused: the agent references the mark to itself, and the validator rejects that. "Left" is her left as she leaves the mark, not screen-left. Dragging the mark in the tray is the reliable way. |
| "Make a new take for paler_1 that starts where she stands and walks to block_1." | 🟢 | Uses + New take. Whether the tray switches to the new take is unknown. |
| "Actually, make that a run" (right after a proposal) | 🟢 | It revises the open proposal. If you edited the ghosts by hand in between, it re-reads them first. |

---

## setdesg — building the set from the blockout kit

SetDesg builds stand-in geometry from the blockout kit and from the building style packs, and places it on the stage. For
anything bigger than one object it **asks for a brief first** (size, openings, where the camera goes), then shows a **plan
card with a time estimate** before building.

> ⚠️ **Build sets with no shot entered.** Inside a shot, a new piece is defined on master, but its position goes only into
> that shot: in every other shot it sits at the origin. **Don't ask SetDesg (or Dunia) to delete things inside a shot**: in
> a shot the delete is silently ignored and the prim stays (known Theatre bug B-3). Edits and rebuilds there can leave
> duplicates. SetDesg's kit pieces are copied into your project's `publish/` folder permanently.

### Single pieces and stand-ins
| Prompt | Agent | What to expect |
|---|---|---|
| "Put a 2 m tall, 1 m wide wall stand-in 5 metres in front of paler_1." | 🟢 | Reads her facing. Measures against the kit's 1.8 m human figure. |
| "Add three 1 × 1 × 1 m crates next to block_2, spaced a metre apart." | 🔵 | The layout check refuses overlaps. Pieces closer than 90 cm only warn. A rotated crate can give a false overlap. |
| "Replace that cylinder with a streetlight pole." | 🟢 | Swaps are allowed. `streetlight_pole` and `bus_shelter` are real kit recipes. It says so if the kit can't make a shape. |
| "Make the wall next to block_2 50 cm taller." | 🟡 | It changes the wall **everywhere**, not just in this shot. Per-shot edits and the "this shot or everywhere?" question are not in this build. |

### Rooms and interiors
| Prompt | Agent | What to expect |
|---|---|---|
| "Block out a small kitchen for a two-person dialogue scene." | 🔵 | Question cards: room size, doors and windows, camera access and wild walls, the action zone, a furniture list to confirm. |
| "Rough in a 6 × 4 m office with one door, a window wall, a desk and two chairs; the camera shoots from the door side." | 🔵 | A full brief, so few questions. Expect a confirmation card before it builds. |
| "Block out a 5 × 4 m bedroom with the back wall wild so the camera can get behind it." | 🟢 | Wild walls work when asked for in the brief. Converting an already-built wall to wild is an untested rebuild. |

### Streets, blocks and exteriors
| Prompt | Agent | What to expect |
|---|---|---|
| "What building styles do you have?" | 🔵 | 18 packs: Amsterdam canal house, Bengaluru site house, Chennai house, Delhi builder floor, Georgian terrace, Haussmann Paris, Shekhawati haveli, Hyderabad independent house, 1970s Indian bungalow, Indian market shophouse, Indian society tower, Kolkata flat building, North Kolkata house, Kyoto machiya, NYC pre-war tower (8–20 storeys), Florentine palazzo, Marrakech riad, Beijing siheyuan. |
| "Block out a 40 m street of Kolkata flat buildings, two rows 8 m apart." | 🔵 | Builds styled buildings along both sides, plus the street ground. Name a style, or it asks. |
| "A 90 m Delhi market street with shophouses, poles, wires and vending carts." | 🔵 | Ran live on 10-07 in about 33 s. |
| "Give this street its ground; don't move anything." | 🔵 | |
| "Build a block of Georgian row houses, 120 by 80 m, with a back lane; keep it mid detail." | 🔵 | A whole block. **hero** = full detail, **mid** = one box per house, **far** = one mass per side. Mid and far build in seconds; hero takes minutes. |
| "Show that block in full detail" / "make the back block cheaper" | 🔵 | Switches the block's detail level. The layout stays the same. |
| "Give the houses a shared garden instead of yards." | 🟢 | Back-lane blocks now default to private yards running to the lane. The shared court is still available. |
| "Build a six-storey Haussmann apartment building." | 🔵 | Sizes come from the style pack's real-world references, and it says what it measured against. |
| "None of your styles fit. Interview me for a Bengali zamindar house." | 🔵 | A style interview (several cards; it can take your reference images) that ends with a preview image. Long. |
| "Rough in a forest clearing about 30 m across with a path through it; the widest shot is a wide from the path." | 🟢 | It asks extent, widest shot, sub-areas and what grows there. **Ground is flat only.** Trees are cylinder-and-cone or sphere stand-ins, and it asks before placing more than about 100. |

### Edits, review
| Prompt | Agent | What to expect |
|---|---|---|
| "Make the third house five storeys" / "drop the bus shelter" (on something SetDesg built) | 🟡 | An edit card with "Estimate for this change". Only some edit kinds have run live. |
| "Rebuild the apartment with the door on the other wall." | 🟢 | Replaces the old build in one card. |
| "Hide block_21 and move block_2 one metre left." (on hand-placed pieces) | 🟢 | SetDesg takes over the hand-built layout, then edits it. |
| "Assemble a bus-stop shelter from kit pieces and place it as one draft." | 🟢 | One tagged draft. |
| "Check the blockout: is the scale right?" | 🟢 | A numbers-first check. For "can the camera see X?", ask Niepce (below). |
| "List every blockout placeholder in this shot and what it's tagged as." | 🔵 | Read-only census. |
| "Make the street feel less static." | 🟢 | It **proposes options** rather than inventing numbers; pick one. Say "the set" or "the street", or Jeeves may send it to choreoGRAPH or Niepce. |

**Not in this build:** publishing a draft (refused: "not available yet"); per-shot set edits; neighbourhoods, towns or cities
(one block per plan at most); terrain or hills; scatter; stairs; polygonal lots.

**What to expect from SetDesg:**
- **Large builds are slow.** The layout check after a build took 58–201 s per turn in the last live run. A speed fix is in
  this build but hasn't run live.
- **Long plans are refused.** A plan estimated over 600 s (about three full-detail blocks) is refused: use mid/far detail or
  split it.
- **Some styles fail at full detail inside a block of joined lots:** Indian society tower, Marrakech riad, Beijing siheyuan,
  Shekhawati haveli. Kyoto machiya fails on perimeter blocks.
- **Reusing a hand-built draft's asset name** needs an editor restart first.

---

## Niepce — cameras (main chat)

| Prompt | Agent | What to expect |
|---|---|---|
| "Medium shot of paler_1, 50 mm." | 🔵 | Shot size means frame height. The distance follows from the size and the lens. |
| "Close-up of scaler_1 on a 125 mm." / "Wide of trailer_1 on a 24 mm." | 🔵 | Sizes: ECU, CU, MCU, MS, MLS, WS, EWS. |
| "Low-angle wide of trailer_1." / "High angle medium on paler_1." | 🟢 | Angles: eye, low, high, bird's-eye, worm's-eye, or a height you give. Wides with no angle are level. Bird's-eye frames loose (about 30–50 % wider than asked). |
| "Cover the conversation between paler_1 and scaler_1." | 🔵 | A coverage plan card (singles, two-shot, overs, keeping the 180° line), then several cameras. |
| "@niepce can cam_a see block_2 from where it is?" | 🟢 | A line-of-sight check. |
| "Put a 35 mm on cam_b." / "Push cam_a in a metre." | 🟢 | Adjusts a camera Niepce placed. **Don't adjust a camera that already has a move**: the move's take overrides the change and it silently does nothing. |
| "Push in from the medium to a close-up on paler_1 over 4 seconds." | 🟢 | A move card. **No camera move has ever run live.** Enter the shot first. |
| "Pull out from scaler_1 to a wide." / "Crane up 3 m on trailer_1." / "Orbit 90° clockwise around paler_1." / "Reveal the street behind paler_1." | 🟢 | Same as push-in. Orbits usually warn "too fast" (a placeholder limit). The fps check reads "not checked until the build". |

**Not in this build:** tracking, follow, lead and dolly-with moves; ready-made coverage packs; changing the scene camera
`cam_<scope>` (never touched, by design).

**Character scale guard:** a character measuring outside 0.5–3.0 m is refused as "subject scale suspect" (check the export
scale). A character measuring 0.5–3 cm is treated as exported ×100 and framed with a warning. Multi-camera plans that
partly fail report FAILED even when some cameras landed: check the outliner.

---

## Dunia — scene questions and simple edits (main chat)

| Prompt | Agent | What to expect |
|---|---|---|
| "What's on the stage?" / "How far is block_1 from block_2?" | 🔵 | On very large stages "list everything" may report failed but still give an overview. |
| "Move paler_1 50 cm to the left." / "Turn trailer_1 90 degrees." / "Scale block_1 up 20 %." | 🟢 | A single guarded edit. To make a character *walk* somewhere, ask choreoGRAPH in the tray. |
| "Delete everything under prp." | 🔵 | A plan card first. Several matches give a "which one?" card. **Deletes can't be undone**, and don't delete inside a shot (see the SetDesg warning). |
| "Undo that last edit plan." | 🟢 | Reverts a moves/edits plan (not deletes). |

Dunia never touches cameras (Niepce's), placeholders' build settings (SetDesg's), or saves layers. You save in the editor.

---

## What not to prompt (yet)

The agents work best on **one job, for one agent, with outliner names**. Whole-scene direction in a single sentence
mostly fails, or gets refused part by part.

### A worked example
> ❌ "Set up my scene to be a twilight scene. The hero moves towards the building while watching the heroine entering it."

Here's what happens to each part of that:

| Part | What happens |
|---|---|
| "a twilight scene" | ⛔ **Lighting, time of day and atmosphere aren't available** (there's no lighting agent in this beta). Jeeves says so. |
| "the hero", "the heroine", "the building" | Roles, not names. The agents only find prims by name, so you get "which one?" or "can't find" cards. |
| "moves towards the building" | choreoGRAPH can do this, but **only from the tray chat**. The main chat can't reach choreoGRAPH. |
| "while watching" | 🚧 Looking at another character (lookAt) previews but doesn't record. |
| "the heroine entering it" | ⛔ Going in or out of buildings, through doors and up stairs is not in this beta. |
| "while …" between two characters | ⛔ Cues between characters ("while", "when he arrives", "as soon as she…") can't be expressed yet. |

✅ What to do instead: light the scene yourself, then block each character separately from the tray chat.
1. In the tray, with `heroine_1` selected: "Walk heroine_1 to the front of building_1 and stop facing it."
2. In the tray, with `hero_1` selected: "Walk hero_1 towards building_1, taking about 6 seconds, and stop 3 metres short of
   it."
3. Line up the timing in the tray, then Play.

### Don't ask for these
| Don't ask for | Why | Instead |
|---|---|---|
| Lighting, time of day, weather, fog, mood ("make it twilight", "moody", "rainy") | No lighting agent in this beta | Do it by hand in the editor |
| A whole scene in one message ("set up scene 12", "block and shoot this page") | Script breakdown isn't in Theatre, and one message can't reach choreoGRAPH and the others together | One agent, one job per message |
| Roles instead of names ("the hero", "the villain", "the main building") | Agents find prims by outliner name | `hero_1`, `building_1` |
| Timing between characters ("while", "when he arrives", "as she turns", "after they meet") | Cues between characters aren't built | Block each character separately; set times ("2 seconds in", "take 6 seconds") |
| Looking at, watching, or eye contact with another character | lookAt is preview-only | "turn to face block_1" (a prim) works |
| Acting and emotion ("nervously", "angrily", "limping", gestures, talking) | No performance layer; only walk / run / sprint, idle, turn, look around | Pick a gait and a pause |
| Fights, shoves, tackles, carrying, holding hands | Grouped interactions aren't in this beta | — |
| Entering buildings, opening doors, climbing stairs or ladders | Not supported (SetDesg doesn't build stairs either) | Stop at the doorway; climb boxes |
| Moving cars, animals, or props ("a car drives past") | choreoGRAPH animates characters only | — |
| A camera that follows or tracks a character ("follow him with the camera") | Track, follow and lead moves aren't built | Push in, pull out, crane, orbit, reveal |
| A real asset ("add a Ferrari", "get me a proper oak tree") | SetDesg only builds stand-ins from the blockout kit | "a car-sized box", "a tree stand-in" |
| A whole city, town or neighbourhood | One block per plan at most | Build block by block, mid/far detail for the background |
| Hills, terrain, rivers with banks | Ground is flat only | — |
| Play, Record, bake, save, publish, render | Agents never do these | Use the timeline and editor buttons |
| Deleting or building while inside a shot | Deletes are silently ignored; new pieces sit at the origin in other shots | Exit the shot first |
| "Make it look good / cinematic" with no subject | It can't tell which agent should handle it | Say "the set", "the camera on paler_1", etc. |

---

## Known issues across agents
- **Read-only questions to choreoGRAPH finish as FAILED** (see above).
- **Deletes inside a shot do nothing and report success** (B-3). Build and delete with no shot entered.
- **Adjusting a camera that has a move does nothing**, because the move's take sits on top of the edit.
- **A card dies if the host restarts** (when no plan database is configured).
- **Stop** may let a build that's already running in the editor finish.
- Each agent run is capped at 40 model calls. Very long builds may stop partway with a note saying so.

---

## Reporting problems
Send:
- the **take or object name**;
- the **exact prompt**;
- what you expected and what happened;
- the **Output Log** (the agents' tool calls and the bake lines are in it);
- the host's turn log: `mihira_agents/logs/chat_<time>.ndjson` (its name is in the turn's final event).

For 🟢 rows, a short "worked / didn't" is already useful.
