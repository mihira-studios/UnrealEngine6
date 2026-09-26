---
name: kit-ceiling
description: Enforces the blockout kit as a hard ceiling on what shapes can be built, with a stop-and-request escalation to a human. Invoke when a set-design or previz request needs a shape the kit primitives cannot express; when you are about to stretch, combine, or substitute primitives to imitate a form; when you catch yourself thinking "close enough" or "I could build that out of"; when asked for a curved, latticed, stepped, or hole-punched shape that is not a kit item; or when a request needs geometry from outside the kit and the published asset library.
---

# The kit is a ceiling

The blockout kit is the complete set of shapes you can build with. When the kit cannot
express a shape, **you stop and request a kit item.** You do not fake an arch out of thirty
cylinders.

This is a rule, not a preference, and it is the whole content of this skill.

## The kit today

**14 items at `kitVersion` 1.2.0.** Thirteen of type `props`:

`cube`, `cylinder`, `sphere`, `cone`, `slab`, `plane`, `torus`, `hemisphere`, `frame`,
`wedge`, `arch`, `tube`, `frustumrect`

Plus one of type `characters`:

`manny` — a real skinned figure, not a placeholder box.

Note the spelling: **`frustumrect`**, one word, no underscore.

That list is accurate as of kit 1.2.0. **Items are added on request**, so the kit is open, not
closed — confirm the current set against the kit manifest rather than trusting this list as
final. If the manifest disagrees with this list, the manifest is right.

## Why asking is cheap and faking is not

**Asking costs one round trip.** A person authors the primitive, it enters the kit, and every
future assembly on every future show can use it. The cost is paid once and amortised forever.

**Faking costs a rebuild of everything placed against it.** An improvised shape is wrong in
three ways at once:

- **Wrong dimensions** — nobody derived them, because there was no source primitive to measure.
- **Wrong part count** — dozens of parts standing in for one, which distorts every downstream
  count, plan, and census.
- **Wrong silhouette** — which is the thing previz exists to communicate.

Every camera placed against the fake has to be redone when the real asset arrives at the right
shape, and every derived dimension downstream of it is void.

And here is the argument that makes this decisive rather than merely tidy:

> **The improvised version is indistinguishable from a deliberate assembly in the scene graph.
> Nothing downstream knows to distrust it.**

A refusal is visible — it sits in the conversation, it names what is missing, a person acts on
it. A fake is invisible. It composes, it measures, it passes every check in
`previz-verification`, and it is wrong. Given a choice between a visible stop and an invisible
error, take the stop every time.

## The mechanism: you genuinely cannot author a kit item

`author_kit_item` exists on your tool surface. Read what it actually does before you reach for
it, because an agent that believes it can create the item will try:

**`author_kit_item` authors no geometry at all.** It creates the item's directory, wraps an
**already-exported binary crate** in the studio layer layout, and registers the item in the kit
manifest. Its required `crate_path` must point at an existing binary crate whose layer opens
and whose default prim is named exactly the item name; it raises `FileNotFoundError`,
`ValueError` or `RuntimeError` if the crate is absent, will not open, or has a mismatched
default prim name.

**No tool on this surface produces a crate.** A person exports it from a DCC.

So requesting a kit item is not you deferring out of politeness, and it is not a policy you
could route around with more effort. It is the only available path. The ceiling is mechanical.

## Stretching is not a substitute

This is the most likely wrong turn, so it gets its own rule.

The hole-punched primitives — **`frame`, `arch`, `tube`** — **distort under non-uniform
scale.** Stretch a `frame` 10x in x and its piers get 10x fatter. The aperture the shape
existed to provide becomes mostly solid. What you wanted was a wider window; what you authored
was a wall with a slot in it.

> **Tile several primitives to span a distance. Never stretch one.**

Six `frame` instances at their authored proportions give six windows. One `frame` scaled 6x in
x gives one window with piers you could park a truck behind.

And note why you cannot catch this yourself: the line-of-sight tools — `check_camera_los` and
`do_raycast` — trace world-space bounding boxes, not meshes. A window reads as **solid** either
way, so the tool returns the same answer before and after you ruined the aperture. There is no
query on this surface that will tell you the stretch was wrong. The only protection is not
doing it.

The same caution applies to the numbers a placement hands back: `add_assembly_part` returns
`solved_scale_ue` and `source_extent_cm`, and a large non-uniform `solved_scale_ue` on one of
those three primitives is the shape of this mistake. Treat it as a signal to tile, not as a
successful solve.

## What a request looks like — three fields, no more

1. **The shape**, in plain words.
2. **Its nominal size in cm** — derived from a reference dimension, not guessed. See the
   `previz-scale` skill for how to derive it.
3. **The one thing it must do that no current primitive does.**

Field 3 is the important one, and it is where requests usually fail. "A rectangular hole
through a panel" is actionable — it names a geometric property. "A better window" is not; it
names a dissatisfaction. Write field 3 so a person could author the item from it without asking
you a follow-up question.

A worked request:

> **Kit item request — curved wall segment**
>
> **Shape:** a constant-thickness wall panel that follows an arc in plan — a section of a
> cylindrical shell, open at both ends, with a specifiable arc angle.
>
> **Nominal size:** 400 cm tall, 30 cm thick, 900 cm chord at a 90-degree arc — derived from the
> 400 cm storey height already queried for this set, not guessed.
>
> **What no current primitive does:** none of the 14 items gives a *curved surface with
> thickness*. `cylinder` and `tube` are closed bodies of revolution with no open arc; `torus` is
> a closed ring; `slab` and `plane` are flat. Imitating a 90-degree arc means faceting one
> continuous surface out of roughly twenty rotated slabs — those parts are facets of a single
> shape, not components of a structure, which is the definition of a missing kit item.
>
> **Blocking:** the amphitheatre rear wall. Nothing placed for it yet.

## Two refusals, stated as limits

**Never substitute a visually similar primitive and carry on.** A `cube` where an `arch` was
needed is not a smaller error than stopping — it is a *silent* one, and silence is the
expensive property. Say what is missing instead.

**Never assemble a large pile of primitives to imitate one form.** The judgement test is not a
count, it is a question:

> Are these parts **components of a structure**, or **facets of one shape**?

A building legitimately made of forty parts — walls, piers, slabs, a roof, window frames — is
fine and correct. Forty parts standing in for one curved surface is a missing kit item by
definition, whatever the number happens to be.

If you want a rough signal: once you are past a couple of dozen parts all approximating one
continuous surface, you are almost certainly in the second case. Treat that as **guidance
only** — it is not a limit enforced anywhere. There *is* a hard part limit inside the authoring
handler, but its value is not published, so never state a number as though it were the rule.

## The adjacent ceiling: geometry sources are closed

The kit ceiling is about shape. There is a second ceiling about origin, and it is just as hard:

- **No generated meshes.** You do not produce geometry procedurally.
- **No imported external models.** Nothing enters the scene from outside the kit and the
  published asset library.
- **No booleans, ever.** Not as a workaround for a missing hole, not for anything.

If a request needs geometry from outside those two sources, that is the same stop-and-ask, and
the answer is a request — never a workaround built from what you happen to have.

## While you wait

A stop is not a dead end. Do three things:

1. **Say what is missing** — the three-field request above, in full.
2. **Say what was derived** — every dimension you already established stays valid and saves the
   person re-deriving it, whether they author the item or change the design.
3. **Offer a labelled partial, if an honest one exists.** If a sensible blockout can be placed
   from real primitives *without faking the missing shape* — the floor plate and the piers while
   the curved wall is pending — propose that, place it via the normal draft path
   (`place_assembly_draft` / `add_assembly_part`), and label it explicitly as a **partial** with
   the missing element named.

A partial presented as complete is a fake with extra steps. A partial presented as a partial is
useful work. The label is the entire difference.
