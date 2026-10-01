---
name: exterior-brief
description: Ask for the brief before blocking out an exterior environment — a forest, desert, mountainside, grassland, coast, village edge, any open-air set. Invoke when asked to build, block out or rough in an outdoor area and the request does not already give its extent, the widest shots it must hold, where the action happens, what kind of environment it is and what grows there.
---

# Exterior brief — the extent is set by the widest shot

An exterior has no walls, so nothing says where the set ends except the camera. Build too
little and a wide shot sees the edge of the world. Build too much and you've spent hundreds
of placements on ground nobody frames. The flora decides what the camera can see through.
A forest of 30 m conifers at 4 m spacing and one of 8 m oaks at 15 m are different sets for
every shot in them.

So before building an exterior, collect the brief. Ask only for what the request doesn't say.

## When this fires

- Fires on a request to build a new outdoor area, or to extend one substantially.
- Does **not** fire on a specific edit: "add three trees along the road at 10 m spacing".
- The test is the one `design-proposal` uses: would you have to invent the extent, the
  environment or what grows in it?

## The brief

Work through these in order. Skip any the request answers.

1. **Extent.** How large an area, W × D in metres. Offer options scaled to the request,
   for example a 40 × 40 m clearing, a 200 × 200 m valley floor, 1 × 1 km.
2. **Shot scale.** Will there be wide or extremely wide shots that showcase the area?
   Which way do they look? The widest shot sets the extent, so offer:
   - no wides: build the action areas plus a margin;
   - wides looking one way: build a deep wedge in that direction;
   - extreme wides in all directions: massing out to the horizon.

   Ask what the far background will be: built masses, or matte/sky that isn't built at
   all. These answers are Niepce's input too, so put them in the report.
3. **Action sub-areas.**
   - Where within the set the action actually happens: a clearing, a road, a camp, a
     riverbank.
   - How many sub-areas, how big each is, and where they sit relative to each other.
   - Sub-areas get true dimensions and clear footing. Everything else is massing.
4. **Environment type.**
   - The kind of environment: forest, desert, mountains, grassland, coast, snowfield,
     wetland, or others.
   - The terrain's character: flat, rolling or steep. Slope changes every camera height.
5. **Flora.** Ask this after the type, with questions that fit that type. Ask in numbers
   the camera cares about: height, canopy width, density (spacing), and what grows below
   eye level.
   - **Forest.** Which tree types (broadleaf, conifer, palm, mixed), then:
     - height range;
     - canopy width;
     - trunk height to the first branches (a camera shoots under it);
     - spacing;
     - undergrowth height;
     - where the clearings are.
   - **Desert.**
     - Bare, scrub or cactus.
     - Their height and spacing.
     - Dune or rock heights.
   - **Mountains.**
     - Tree line height.
     - Scattered conifers, or bare rock.
     - Boulder sizes near the action.
   - **Grassland.**
     - Grass height. Anything over about 60 cm hides a low camera and seated actors.
     - Any isolated trees, and where.
   - **Coast / wetland.**
     - Waterline position.
     - Reeds or dune grass height.
     - Palms or mangroves.

   Offer concrete options with numbers. Name a species only when its size is what you're
   really asking about.

## How to ask

- **Director reachable mid-task:**
  - Use `ask_director`, one question per call.
  - Give concrete options, and mark the one you'd pick.
  - At most seven calls. The flora question depends on the environment type, so ask it
    last.
- **Director not reachable mid-task:** end with `report(status="needs_ruling")`, with every
  open question in one reply.
  - Put each question in `report.questions` as its own card: a short question, two to four
    concrete options (`label` and `value`), and your `recommended` value.
  - The plan and the reasoning go in `details`.
  - Cards can't depend on each other, so give the flora card for the likeliest environment
    type and say in its question that it assumes that type.
  - The director can only click an option or "let the agent decide". Never offer an option
    that needs typing ("you give the extent").
- **Answers of "you choose":** those become stated defaults, and each one goes in the
  report.

## Building it

- **Ground and terrain.** The kit has no terrain.
  - The ground is `plane` or `slab` parts.
  - Rolling ground, dunes and rocks are `wedge` and `hemisphere` masses.
  - Distant mountains are a few large `cone` / `wedge` masses. They need a silhouette, not
    detail. If the brief says matte, build nothing there.
- **Flora.** The kit has no trees either.
  - Build **two or three variants** per flora type as `asset_type="foliage"` drafts, from
    the answered sizes: a `cylinder` trunk with a `cone` or `sphere` canopy.
  - Place each variant many times with `place_draft`. Every placement is its own tagged
    prim.
  - Never build a forest as one assembly: the part limit is 250.
  - Count first. 1 ha at 6 m spacing is about 280 placements. Past about 100, put the count
    to the director before placing.
  - Dense detail belongs in and around the action sub-areas and inside the wide shots'
    view. Thin it out elsewhere.
- **Structures.** A building, hut or wall in the set is one asset, with a removable facade
  or roof as its own asset only when the brief asks for it (`set-asset-structure`).
- **Clearance.**
  - `check_layout` doesn't count one foliage placement overlapping another: canopies
    overlap in nature.
  - It still blocks foliage inside a structure or prop. Keep trunks out of the action
    sub-areas.
  - Anything that isn't `kit-ceiling`-expressible (a winding riverbed, an overhang) is a
    stop-and-ask, not an improvisation.

## Report

- The brief as received, in numbers: extent, shot scale and the direction wides look,
  sub-areas, environment, and flora sizes and spacing.
- The placement count.
- Every default taken.
