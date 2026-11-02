# Addendum to docs 65–73: the Blocking mode shell (UI layout), 2026-10-07

Status: RULINGS + UI design delta. **Design only, no code** (standing instruction for this track).
Wireframes: https://claude.ai/artifact/QfXiZYyK2uw6VmdYE4jp3z, **page 5 "Blocking mode (minimal shell)"**, boards M1–M6.
These supersede the floating-card layouts on pages 1–4 for placement. The CONTENT of those cards (beats, leg events,
moments, sockets, groups, partner ribbon, camera channels) is unchanged.
Provenance: **RULED** = the lead (verbatim where quoted). **CLAUDE** = Claude's proposal, not ruled.

## Problem (lead)
*"the on screen UX is getting extremely cluttered now. the outliner, the timeline, the genanim card itself, all of
them eat up significant screenspace."* Requested: a minimalist timeline with integrated play controls, no outliner,
cast picking from the card, and the card *"rests just above the timeline, always. this is a special mode, similar to
the camera mode we have."*

## Rulings
| # | Ruling | Source |
|---|---|---|
| B1 | **Blocking is a MODE.** Entering it hides the outliner and other panels; Exit/Esc restores the normal layout. *(CLAUDE: the outliner is hidden in-mode only, not removed from the app; set design, visibility and payload still need it. Not contested.)* | lead request + CLAUDE |
| B2 | **The GenAnim card becomes a TRAY docked directly above the timeline, never floating.** Accepted as mocked: *"i'm ok with the tray view"*. | RULED |
| B3 | **Cast picker lives in the tray** (`+ Add`: characters, groups and route props in the shot, plus click-to-pick in the viewport). It picks the CAST, the working set for the mode. **Islands stay derived (65-R4)**; the cast strip shows them as an ISLAND bracket. Lead: *"picking the cast is fine"*. | RULED |
| B4 | **The timeline matches the camera console's timeline bar.** Lead: *"the timeline bar (the frame numbers, the play control buttons) they need to be similar to the camera composer ui we have in the current branch"*. | RULED |
| B5 | **Camera mode stays SEPARATE and unchanged.** Lead: *"camera mode is more for framing, this is only for animating cameras in a few special scenarios"*. **An animated camera joins the Blocking CAST** and gets its own tray tab (marks, aim, roll, lens, operator layer) and timeline row (board M6). | RULED |
| B6 | **Viewport height is acceptable** (~700 px of 1150 with a 2-member cast). The timeline's Hide and the tray collapse give space back. Lead: *"yup acceptable"*. | RULED |

## Layout (boards M1–M6)
Top to bottom, fixed zones:
1. **Top bar (40 px):** mode badge, shot, a Layout / Blocking / Camera switch, Exit (Esc).
2. **Viewport:** everything left over.
3. **Tray (292 px, collapses to a 44 px header):**
   - **Header:** the cast strip (chips, ISLAND bracket, `+ Add`), tabs (**Scene** + one per cast member), status, `+ Mark`, Bake / Sim island, collapse.
   - **Actor tab:** the old card turned sideways. Mark cards in a row with beats stacked inside; legs and leg events (vault) as pills between mark cards; the last mark's Stop / Walk on as a pill; the selected item's details panel on the right (beat, socket checks, etc.).
   - **Scene tab:** moments only (doc 65 N1b), plus a "solo in this shot" summary.
   - **Partner ribbon (N1c)** sits inside the moment chip on an actor tab.
4. **Timeline:** a reproduction of `SCameraConsoleTimelineBar`, verified against source 2026-10-07:
   `Source/TheatreCameraConsole/Private/Widgets/SCameraConsoleTimelineBar.cpp` (+ `SCameraTimelineScrubLane`,
   `SCameraConsoleTakeClipLane`).
   - **Header (`STheatreHeader`):**
     - accent Timeline icon + "Timeline"
     - transport: Rewind, Play/Pause, Stop (24 px flat, radius 8), round red Record (`Theatre.Colours.Destructive`)
     - shot pill (`Theatre.Breadcrumb.CurrentPill`), `/`, take breadcrumb (accent, opens the take sheet above)
     - right side: timecode chip (`Theatre.Timeline.PlayheadChip`, `00:00:00:00`), Save, Hide/Show (expanded by default, `bExpanded = true`)
   - **TAKES band** (`Theatre.Timeline.RulerBand`): a 30% `STheatreSubHeaderStrip` "TAKES" label + a 70% ruler (4-digit frame labels, `RulerTick` / `RulerTickMinor`, white playhead with glow passes and a frame chip).
   - **Rows:** one per take, 30% `STheatreOutlineRow` label (`name/Route`) + 70% clip lane (`Theatre.Colours.SectionFill` #333C52 with the section rim).

**Blocking-mode additions to that bar (CLAUDE, accepted with the boards):**
- one take row per cast member
- pre/post-roll hatched outside the shot range on the ruler
- thin moment spans along the clips
- beat segments drawn inside the clips when the tray is collapsed (M5); this replaces the separate "lanes"/sync view
- **Record = Bake / Sim island** in this mode, keeping the console's "make a take" meaning

## Design asks for the architect
- **Reuse, don't fork.** The timeline should be the console's widget parameterised (rows from the cast, take breadcrumb from the selected tab, a Record action delegate), not a second copy. The console source itself warns against duplicated parallel paths (`MakeTakeSheetContent` reuses `FindTakesForPrim` for exactly that reason). Specify the seam.
- **Transport lock:** the console disables transport while recording or counting down (`CanInteractWithTransport`). Define the Blocking equivalent while a bake or island sim is running.
- **Mode state:** what is hidden or restored on enter/exit; what happens to selection, an open socket pick, or an in-progress drag-to-meet on Exit; and how it relates to the existing Camera mode toggle.
- **Camera in cast (B5):** a camera Route take's row and tab; Camera mode must not show or edit Route takes beyond switching takes like any other.
- **Viewport picking in-mode:** cast pick, socket placement and drag-to-meet all go through hit proxies (73 round 6, Q9).

## Round 2 (2026-10-07, after the architect's fold into 66)
- **Q14 RULED: no mode switch.** Lead: *"it does not. you can happily not implement that; all we need is the
  close/exit button to get out of this animation definition mode."* The top bar = mode badge + shot + **Close (Esc)**.
  The Layout / Blocking / Camera switch is removed from boards M1–M6. Blocking does not interact with the
  Set Design / Shot Design toggle.
- **Architect corrections to this doc, accepted:** the console bar draws ONE row for the active take (one row per
  cast member is an extension, not a copy); row labels are `camera/take` with take names rarely set; the bar has no
  scroll or row cap; the clip lane paints nothing for a take with no sections.
- **Verified by Claude:** `ITheatreViewportService::GetDropWorldLocation` falls back to "a default plane distance"
  when no surface is hit (`ITheatreViewportService.h:421-425`). Socket placement must not use it as-is (Q15).
- **Q12, Q13, Q15, Q16: RULED as Claude recommended** (lead, 2026-10-07: *"mark them ruled"*).
  - Q12: seed the cast from the selection on entry, else the shot's last cast; persist as per-user, per-shot
    editor state, not USD.
  - Q13: Record = Bake everywhere in Blocking; an operator pass gets its own record control inside the tray's
    operator-layer setting.
  - Q15: a strict surface pick that refuses when nothing is hit.
  - Q16: Camera mode shows Route takes switch-only (no delete, no edit).

## Still open
None. The design pass is complete pending ratification of ADRs 67–70.
