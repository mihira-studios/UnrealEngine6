# Theatre beta — 3.3.2 — 2026-10-15

choreoGRAPH (Blocking mode) becomes a full character-blocking tool: characters vault, mantle, climb, jump and drop across
the set; you preview and record from the timeline; and the choreoGRAPH agent can block a route from a sentence.

> **Read first — untested in this build.** Several features below were written after the last full test pass and have only
> been checked by automated tests and code review, not in a running editor. They are marked **UNTESTED** and listed together
> at the end with what to watch for. Please report anything odd with the take name and the Output Log.

## What's new

### Getting over things (traversals)
- **Walking around is the default.** Characters route around props unless you say otherwise.
- **Vault / hurdle are suggested, never automatic.** When a box is in the way, the mark's card says "vault available". Accept
  it and a mark is placed on the box. Hurdle is selectable but behaves less reliably than vault (see known issues).
- **Climbing is automatic.** Put a mark on top of a box and the character mantles (up to 1.5 m) or climbs (higher) onto it.
  Heights are measured from where the character stands, so you can climb from one box onto a taller one.
- **Jumps and drops are automatic.** A mark on another box across a gap is a jump; a lower mark is a drop. Jumps keep a natural
  ~40 cm height and launch at whatever speed the gap needs.
- **Running clips** (run vault, run mantle) are used when the leg is set to run, and kept when the run-up gets within 15 % of
  the clip's speed. **UNTESTED** (the 15 % rule).
- Characters keep moving after a vault or mantle instead of stopping dead. **UNTESTED.**
- Sizes are guidelines: odd sizes show amber warnings, they don't block you.

### Play and Record on the timeline (no console needed)
- **Play** simulates every changed character, then plays the result. Nothing is saved. Esc cancels.
- **Record** saves every changed character's take (re-using what Play just showed when nothing changed).
- Record cannot be undone. Its summary lists every take written, skipped or failed.
- Every Route take will show **BAKE CODE CHANGED** once after installing this build: the first Play re-simulates the cast.
  This is expected.

### Tray and timeline
- Leg gaits: auto, walk, run, **sprint**.
- **+ New take** creates another take for a character that already has one.
- Proper drop-down arrows on every tray menu.
- Route takes now appear in the **main timeline** (amber clips, dashed when never recorded, with their state).
- Marks and paths now use the **GenAnim look** (flat rings, violet path, dashed chords). **UNTESTED.**

### choreoGRAPH agent
- The **chat button in the choreoGRAPH tray now talks to the agent** (through Jeeves). **UNTESTED.**
- The agent places marks on box tops and lets climbs, jumps and drops happen automatically; it only asks you about vault /
  hurdle versus walking around, and accepts a vault exactly the way the tray's Accept button does. **UNTESTED end to end.**
- The agent proposes; **you Accept**. The agent never records or plays.

## Known issues
- **Jumps change speed at take-off** (a visible speed-up in the first airborne frame). Building speed over the run-up is next.
- With the **Relaxed** gait set, sprint (585 cm/s) can't reach the speed some wide gaps need (warning only).
- **Hurdle** lands slightly differently from vault; it has had one test. Prefer vault.
- A long jump has **no falling loop**: the take-off pose may hold through the flight.
- **Don't press Ctrl+Z while Play/Record is simulating** several characters: it can undo edits made before you pressed Play.
- The first frame after a jump touchdown can be ~half a frame off the preview's prediction (cosmetic, timing card only).
- Grouped interactions / fights are **not** in this beta.

## Other Fixes
- Sandeep's feedback for the camera composer view
- The scene camera is no longer selectable or editable by the user
- General bug fixes

## UNTESTED in this build — what to watch for
| Feature | Watch for |
|---|---|
| Characters keep their speed after a vault/mantle/climb | a stutter or a jerk; a character overshooting a STOP mark right after a landing. A STOP very close to a landing deliberately drops the speed at the hand-back so the character can stop on it (the card keeps an amber "too short to stop" note) |
| Run-clip 15 % tolerance | a running mantle/vault chosen where a standing one would look better |
| Buried landing eased up over 0.1 s | the character sinking into / rising out of the floor after a hurdle |
| Hurdle landing position | the hurdle landing ~40 cm away from its preview |
| Preview timing after box tops | card arrive times not matching what plays (should be within a frame) |
| Vault "accept" for the agent | the agent's vault differing from pressing Accept in the tray |
| Tray chat (and the shared chat code) | the MAIN chat panel and viewport chat behaving differently from before; tray chat not answering; answers to the agent's questions not sent |
| choreoGRAPH agent rewrite | the agent asking about every obstacle, or storing climbs/jumps itself |
| GenAnim-style marks | faded/ghost paths not looking faded; line thickness |
| Startup | no more gameplay-tag error at editor start (foley tags moved to a config file) |
