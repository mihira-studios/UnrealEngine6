---
name: interior-brief
description: Ask for the brief before blocking out an interior — a room, apartment, office, shop floor, cabin, corridor, any enclosed set. Invoke when asked to build, block out, rough in or dress an interior and the request does not already give the room's size, openings, camera access and a furniture list. Never infer what furniture a room holds, where it stands or how big it is from the room's name.
---

# Interior brief — ask, don't furnish from a stereotype

"Block out a kitchen" names a room, not a set. Whether there is an island, which wall the
sink is on, where the table stands and how big it is are all decisions, and the room's
name settles none of them. A kitchen furnished from a stereotype looks plausible, passes
every check, and puts the actors' table somewhere nobody chose.

So before building an interior, collect the brief. Ask only for what the request does not
already say.

## When this fires

- Fires on a request to build a new interior, or to furnish an empty one.
- Does **not** fire on a specific edit, such as "move the sofa 50 cm left" or "add a
  90 × 60 desk against the north wall". Those are specifications: act on them.
- The test is the one `design-proposal` uses. If you would have to invent the room's size,
  its openings or a single piece of furniture, ask.

## The brief

Work through these in order. Skip any the request answers.

1. **The space.**
   - What the room is for, and whether it is one room or several connected ones. If
     several, say how they connect.
   - Footprint W × D, and ceiling height. Offer typed priors as options (`previz-scale`),
     for example residential 250–270 cm, period 300–350 cm, commercial or warehouse
     400 cm and up. Never pick one silently.
2. **Openings.**
   - Which walls have doors and windows, how many, and roughly how big. Priors: interior
     door 203 × 82 cm, window sill at 90 cm.
   - These matter because actors enter through doors and cameras shoot through windows.
3. **Camera access.** This is the question a set designer always asks.
   - Which wall or walls the camera mostly shoots *from*.
   - Which walls may be **wild**: removable, so a camera can stand where the wall is.
   - Whether a ceiling is needed. Low angles and wides see it; most coverage doesn't.
   - **Always offer "no wild walls"**: the shell stays one asset, and cameras stand inside
     or shoot through the openings. Recommend it unless the request talks about shooting,
     coverage or camera placement; a request for "an apartment" wants the apartment, not
     a kit of walls (`set-asset-structure`).
4. **The action.**
   - Where in the room the action happens, and how many characters are in it.
   - That zone and the path into it stay clear of furniture.
5. **Furniture stand-ins.** For each piece: what it is, where it stands (which wall, or
   relative to what) and its rough size.
   - **Propose the list, don't invent it.** Offer your proposed pieces with sizes, for
     example "sofa 220 × 90 × 85 against the east wall, coffee table 120 × 60 × 45 in
     front of it".
   - Offer concrete alternatives, for example:
     - use the list;
     - the list minus the set dressing (hero pieces only);
     - the shell only, no furniture yet.

     The director answers by clicking an option and can't type a list of their own. A
     different list arrives as a later message.
   - Mark which pieces the action touches (hero pieces). Those need true dimensions; set
     dressing can be approximate.
   - **Never add a piece the director didn't confirm.**

## How to ask

- **Director reachable mid-task:**
  - Use `ask_director`, one question per call.
  - Give each question concrete options with numbers, and mark the one you'd pick.
  - At most six calls: combine what's left rather than interviewing.
- **Director not reachable mid-task:** end with `report(status="needs_ruling")`, with every
  open question in one reply.
  - Put each question in `report.questions` as its own card: a short question, two to four
    concrete options (`label` and `value`), and your `recommended` value.
  - The plan and the reasoning go in `details`.
  - The director can only click an option or "let the agent decide". Never offer an option
    that needs typing ("you give the size").
- **Answers that come back as "you choose":** those become stated defaults. Every default
  goes in the report, with its number.

## Building it

- **Shell.** Build the structure as **one asset** (`set-asset-structure`): the floor slab
  under everything, every wall (slab-shaped cubes, about 15 cm thick) and the ceiling, in
  one draft, placed once.
  - **Each wild wall is its own asset**, so it is one `remove_placeholder` away. Only the
    walls the brief named go wild; the rest stay in the shell.
  - `check_layout` measures a shell by its parts, so furniture is checked against the
    walls, not against the box around the room. Never `ignore` the shell.
  - Build a ceiling only if the brief asked for one. It is part of the shell, unless the
    brief made it wild.
- **Openings.**
  - A door is a gap between wall parts.
  - Windows are `frame` parts tiled into the wall, never stretched (`blockout-assembly`).
- **Furniture.** Make each piece its own small draft, placed on its own, so the director
  can move it later. Repeated pieces (chairs) share one draft, placed once each. Build
  them from axis-aligned cube and cylinder parts at the confirmed size.
- **Clearance.**
  - Furniture may stand against a wall or next to another piece, so run
    `check_layout(min_gap_cm=0)`: interpenetration still blocks the report.
  - Keep a walkway of at least 90 cm along the action path. Show that arithmetic in the
    report; the check doesn't know where the path runs.

## Report

- The brief as received, in numbers.
- Every default taken.
- The assets made: the shell, the wild walls (if any) and the furniture.
- The action zone.
