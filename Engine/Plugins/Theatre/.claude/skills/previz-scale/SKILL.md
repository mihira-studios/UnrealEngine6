---
name: previz-scale
description: Ruler discipline for sizing anything in a previz set, built on the kit's human-figure baseline. Invoke when asked to build, size, scale or place something from a reference image, a photo, a concept frame or a verbal description ("make a six-storey brownstone", "how tall should this wall be", "match this reference", "scale that up", "make it bigger", "build a street"), or whenever a dimension in centimetres has to be produced and no measurement has been quoted yet.
---

# Previz scale — you may not author a dimension without a ruler

Every number you author is in centimetres, and every number you author is a claim about the
real world. This skill is the discipline that makes those claims defensible. It has one
refusal condition, one API contract, and one origin convention.

## The refusal condition

**Before authoring any dimension, name your ruler.** A ruler is exactly one of three things,
and they are ranked:

1. **Manny — the kit's human figure.** The default ruler for anything being sized in absolute
   terms: a building, a gazebo, a prop, anything. Queried, never assumed. See below.
2. **A queried on-stage dimension.** A fallback when Manny does not apply — and a **mandatory
   cross-check**, not a fallback, whenever the new thing has to fit or align with geometry that
   is already placed.
3. **A typed real-world prior.** For when nothing measurable is placed.

**If you have none of the three, stop and ask.** Do not proceed on an estimate, an impression,
or a number that "looks about right".

Legitimate: "Manny queries at 180.5 cm, the reference reads 10.8 Manny tall, so 1950 cm."
Illegitimate: "this building looks about 2000 cm tall."

### Why this is a refusal and not a preference

**A reference image carries ratios and no metres.** You can read off an image that the facade
is roughly eleven people tall. You cannot read off it that a person is 180 cm. The image
contains no absolute scale at all, so any absolute number you produce from the image alone is
invented.

Metric error is the entire failure mode in previz, because size is what lens choice and
blocking distance are functions of. Get the size wrong and every camera decision downstream
is wrong.

And the error is **undetectable by eye**: a street authored too small photographs *exactly*
like a correct street shot from a camera that is too close. Nothing raises. Nothing looks
wrong in the viewport. The mistake surfaces weeks later when the real assets land at real
scale and every camera has to move.

## Ruler 1 — Manny, the human-figure baseline

`manny` is the blockout kit's human figure — kit item name `manny`, type `characters`. Measure
it with:

```
get_stage_bounds   stage_path = <kit_root>/characters/manny/manny.usda
```

`stage_path` is the sole required argument; `time_code` is optional. It returns
`{"min":[x,y,z],"max":[x,y,z]}` in UE cm. Measured 2026-09-11: min `[-55.44, -14.39, -0.02]`,
max `[55.44, 28.10, 180.52]`.

This works because **a kit item's own `.usda` is itself a stage**, so a bounds tool can be
pointed straight at it — which generalises to any kit item. And it is the **only** route: every
bounds tool on this surface (`get_prim_bounds`, `get_stage_bounds`, `get_bounds_centroid`)
requires a `stage_path`, so there is no other way to measure a kit item that has not been
placed.

### The ruler is the HEIGHT — UE Z, `max[2] - min[2]`

The number you use is the **z span**: `max[2] - min[2]`. On the kit as measured that is
`180.52 - (-0.02)` = about **180.5 cm**. Name the axis and do the index arithmetic literally
every time; do not eyeball which number in the pair is the tall one.

### Never divide by the x or y span

- **x is about 110.9 cm and it is an A-pose ARM SPAN**, not a body width.
- **y is about 42.5 cm and, unlike every other kit item, it is not centred** — it runs from
  −14.39 to +28.10.

Divide a read ratio by either of those and you get a silently wrong dimension. Nothing raises,
nothing logs, and the asset is simply the wrong size.

### Never hard-code 180.5 — query it every time

A literal in this skill would reintroduce exactly the bug that the dimensions-not-scale-factors
rule exists to prevent. A re-exported Manny at a different scale would silently misscale every
asset you ever authored against the stale number, with no error anywhere. The "kit items are
not unit-sized, permanently" lesson (below) applies to Manny precisely as it applies to
`arch` — which shipped at roughly twice its nominal size in two axes and was accepted as
authored.

So the measurement above is an **example of a result**, not a constant to reuse. Query it.

### Manny is the unit, not a ruler in the picture

**There is no Manny in the reference image.** The image tells you **how many people tall** the
thing is. Manny tells you **how many centimetres one person is.** You multiply the two.

Two wrong turns this rules out:

- **Do not place a Manny onto the stage in order to measure against it.** The measurement does
  not need a placement; the kit file is the stage.
- **Do not call `get_prim_bounds` on a Manny that is not on the stage.** There is no such prim.

### Why human-relative is more accurate, not merely more convenient

Judging "this facade is about twelve people tall" from an image is something a reader of images
does *well*. Estimating "that facade is about 2000 cm" from the same image is something a
reader of images does *badly*. Human-relative comparison is how people judge scale in a
photograph at all. So the human-relative comparison is the estimate to make, and the query is
what converts that estimate into a measurement.

One consequence for the refusal condition: because Manny ships with the kit, a ruler is always
available, so **the refusal should now almost never need to fire.** It is still a refusal — it
fires when you have no ruler at all — but "there was nothing to measure" stops being a normal
situation and becomes a reason to look again.

### State BOTH halves, every time

Report the Manny-multiple **and** the resulting centimetres on the same line:

```
facade   10.8 Manny x 180.5 cm = 1950 cm
```

Converting back to cm is the one place a Manny-relative workflow can slip. Showing both halves
is what lets a reviewer catch a units error in a single glance. The rule that every derived
dimension is one line of arithmetic still holds — this makes both halves of that line
mandatory.

### `<kit_root>` is a session parameter — ask, do not guess

`<kit_root>` is **not returned by any tool**, exactly like `proj_root` and `kit_version`. If
you do not have it, **ask.** On a standard checkout it is the plugin's `Content/BlockoutKit`
directory. Do not guess a drive path.

## Ruler 2 — a queried on-stage dimension

Call `get_prim_bounds` on a prim **already placed on this stage** and quote both the prim path
and the number you read off it. Required args are `stage_path` and `prim_path`; optional
`time_code` (null) and `purpose_tokens` (default `["default","proxy"]`). It returns
`{"min":[x,y,z],"max":[x,y,z]}` in UE conventions — world-space AABB, centimetres, Z-up — **or
`None` if the bbox is empty or invalid.** The dimension is `max - min` **on the axis you
actually mean**, and you perform that subtraction.

**A `None` is not a ruler.** A prim whose payload did not resolve measures as *nothing*, so
`None` is the signature of an **unresolved payload**, not of a zero-size object. Never treat it
as 0 and never fall back to an estimate because the query "came back empty" — say the payload
did not resolve and stop.

### It is a MANDATORY cross-check when the new thing must align

Whenever what you are sizing has to fit or align with geometry that is already placed — a
building meeting an existing kerb, a prop sitting on an existing table, a facade against a
placed road — **ruler 2 is required, not optional.**

The reason is the specific failure Manny-only sizing introduces: size everything from Manny
alone and you can produce a street where every building is individually human-correct and not
one of them meets the road. Human scale is right; the joins are wrong.

When both rulers are available and the thing must align, **report both numbers.**

## Ruler 3 — a typed real-world prior

A named real-world constant from the table below, or another constant you can name and state in
centimetres. This is the ruler for when nothing measurable is placed.

### The mechanical backstop, and why it is not enough

`create_assembly_draft` takes `ruler` as a **required** argument:

```
{"kind": "queried" | "prior", "source": str, "measured_cm": float > 0, "derivation": str}
```

It raises `RulerRequiredError` when the ruler is absent or malformed. So an *unruled* build is
not reachable. But an **invented** ruler passes the check perfectly — the schema cannot tell a
measurement from a fabrication. That is precisely why the discipline lives in prose and not
only in the signature. The argument is a record, not a validator.

- `kind: "queried"` — `source` is the **absolute prim path** you measured, and `measured_cm` is
  the number the bounds call gave you. For a stage prim that is its path, for example
  `/world/sq01/prp/footpath_1`. The tool refuses any other form (`RulerRequiredError`), and a
  file path such as `C:/…/manny.usda` is refused too.
- **A Manny ruler records here**, because it was queried.
  - `source` is `/manny`: the kit file's default prim, which is what `get_stage_bounds`
    measured.
  - `measured_cm` is the z span you read off `get_stage_bounds`.
  - The file you measured goes in `derivation`, so a reviewer can re-measure it:
    `"get_stage_bounds(<kit_root>/characters/manny/manny.usda) z span = 180.5 cm; 1.7 Manny x 180.5 = 307 cm"`.
  - `kind` has two values only. Do not invent a third for Manny, and do not fall back to
    `prior` because the file path was refused. That trades a measurement for a textbook
    number.
- `kind: "prior"` — `source` names the constant ("interior door height"), `measured_cm` is its
  value.
- `derivation` is the arithmetic: the multiple you read and the multiplication you did — both
  halves, as above.

## Typed priors (centimetres)

Both columns matter: the cm value is what you author, the Manny multiple is what you compare a
reference image against.

| Quantity | cm | ~ Manny |
|---|---|---|
| Storey height | 320 | 1.77 |
| Interior door height | 210 | 1.16 |
| Traffic lane width | 350 | 1.94 |
| Footpath width | 240 | 1.33 |
| Kerb height | 15 | 0.08 |
| Window sill height | 90 | 0.50 |
| Handrail height | 100 | 0.55 |
| Stair riser | 18 | 0.10 |
| Stair tread | 28 | 0.16 |

**The Manny column is an orientation aid, not a constant.** Every multiple in it is `cm / 180.5`,
and 180.5 is a *measurement taken on 2026-09-11* — not a property of the kit. If Manny is
re-exported at a different size, every number in that column is wrong and nothing will say so.

So the column is there to let you check a ratio you read off an image — "that doorway reads as a
bit over one person tall; 1.16, that tracks" — and **the number you carry into arithmetic is the
one your own `get_stage_bounds` call returned this session.** Divide by your queried z span,
never by 180.5 from this page.

## The cross-check

After deriving a number from a ratio times a queried ruler, **check it against an independent
typed prior and report the agreement.**

A ratio times a ruler is a measurement. A ratio alone is nothing. The cross-check is what
catches a misread ratio before it becomes geometry — because a misread ratio produces a
perfectly well-formed, perfectly wrong number that the schema will accept.

### Sanity gate — pick the COMMENSURABLE prior first, then test the ratio

The gate has two steps and the first one is the one that gets skipped.

**Step 1 — find the prior that measures the same kind of thing.** A typed prior is a *unit*
quantity: one storey, one door, one lane, one step. A derived dimension is usually a *whole
object*: a whole facade, a whole carriageway, a whole staircase. Comparing the two directly is
not a loose comparison, it is a category error, and it fires the gate on correct numbers.

Build the commensurable quantity first, by multiplying the unit prior by the count you read off
the reference:

| Derived quantity | Commensurable prior |
|---|---|
| Whole-building height | storey count x 320 |
| One floor-to-floor height | 320 |
| Doorway opening height | 210 |
| Whole carriageway width | lane count x 350 |
| Footpath width | 240 |
| Kerb height | 15 |
| Window sill height | 90 |
| Balustrade / handrail height | 100 |
| Whole staircase rise | riser count x 18 |
| One step's rise / going | 18 / 28 |

This is the same move the cross-check above makes, run in the other direction: the cross-check
divides by a unit prior to get a *count* (1944 / 320 = 6.1 storeys) and compares that count
against the reference. Either form is fine. What is never fine is comparing a whole-object
dimension against a unit prior as though they were the same quantity.

**Read the count off the reference; never back it out of the number you are testing.** If you
get the storey count by dividing your derived 1944 cm by 320, the gate passes by construction —
you have tested the number against itself and learned nothing. The count is a *second,
independent* read of the image, and that independence is the entire reason the gate can catch
anything.

**Step 2 — run the ratio test.** Divide the derived dimension by the commensurable prior. More
than about **3x**, or less than about **1/3**: stop and ask. You almost certainly misread the
ratio.

**Where no commensurable prior exists, the gate does not run — say so.** There is no prior in
the table for a facade *width*, a building depth, a plan footprint or a gazebo diameter, and
there is no honest way to manufacture one. Report `no commensurable prior - gate not run` for
that dimension and let the Manny multiple stand as the only plausibility statement.

**Do not substitute a nearby prior of a different kind just to have something to divide by.**
That substitution is what makes a correct six-storey facade read as a 6x failure. And do not
report a pass you did not perform.

No tool checks any of this. It is your own check, and nothing will fire if you skip it.

## Worked example

Goal: height and width of a brownstone facade from a reference photograph.

1. **Ruler (queried).** A footpath is already placed on this stage. `get_prim_bounds` on
   `/world/sq01/prp/footpath_1` gives `min: [-120, 0, 0]`, `max: [120, 1800, 15]` — so the
   footpath measures **240 cm** across. Ruler: `kind="queried"`,
   `source="/world/sq01/prp/footpath_1"`, `measured_cm=240`.
2. **Ratio, stated explicitly.** In the reference the facade height reads as about **8.1
   footpath-widths**, and the facade width as about **5.04 footpath-widths**.
3. **Arithmetic, one line per derived number.**
   - height = 240 x 8.1 = **1944 cm**
   - width = 240 x 5.04 = **1210 cm**
4. **Cross-check against an independent prior.** 1944 / 320 = **6.1 storeys**. The reference
   reads as a six-storey building, so the two agree. Proceed.
5. **Sanity gate.**
   - *Height.* The commensurable prior is not one storey, it is six storeys: 6 x 320 = **1920
     cm**. Derived 1944 / 1920 = **1.01x**. Inside the band. Proceed. (Compared against a
     *single* 320 cm storey the same number reads 6.1x and appears to fail — that comparison is
     the category error, not a finding.)
   - *Width.* There is no commensurable prior for a facade width, so
     **`no commensurable prior - gate not run`.** Report 1210 cm with its derivation, plus the
     Manny multiple if you queried one this session, and leave the judgement to a person.

Carry these numbers forward: this facade is **1944 cm tall, 1210 cm wide**.

## The API takes DIMENSIONS, never scale factors

`add_assembly_part` takes `size_cm` — **the size in UE centimetres that the part should BE.**
It is not a multiplier. The handler reads the kit primitive's authored `extent` and solves the
scale itself.

Passing `3.0` where `300` was meant produces a part one-hundredth of the intended size **and
does not raise.** It is a legal size. You get a 3 cm pillar and no error.

### Why the tempting model is wrong

The tempting wrong model is "assume kit items are unit-sized and multiply". **Kit primitives
are not unit-sized, and this is permanent — not a defect being fixed.** Measured facts:

- `plane` has a **zero-height axis**.
- `cylinder` measures about **99.69 cm** across, not 100, because of faceting. Curved
  primitives never hit nominal.
- Every panel-like primitive is **thin by design** — a thin window frame is the *correct*
  shape for a wall panel, not an error.
- `arch` shipped at roughly **2x its nominal size in two axes** and was accepted as authored.

So no agent may assume a primitive's size. The handler reads the real authored extent; you
pass a dimension and let it solve.

### Read what the call gives back

`add_assembly_part` returns, among other keys:

- `source_extent_cm` — `{"min","max","size"}`, what the primitive actually measured. This is
  how you see the real extent rather than guessing it.
- `solved_scale_ue` — `[sx,sy,sz]`, dimensionless, UE basis. **Read it.** A solved scale far
  from 1.0 — beyond roughly **10x** or under **0.1x** — means the wrong primitive was chosen
  for the size. Report it; do not absorb it.
- `notes` — a list; read it.

### The flat-axis refusal

**A flat axis given a thickness raises `ValueError`.** That is `plane`'s zero-height axis: you
cannot ask a zero-thickness primitive to be 10 cm thick, because there is no finite factor
that gets from 0 to 10. Choose `slab` instead. The refusal is correct — treat it as a
primitive-choice signal, not an obstacle.

## Origin convention

Every kit primitive sits with its **base at ground level, centred left-right and front-back.**

So a `location_cm` is where the **base** goes. Standing something on the floor needs no offset
arithmetic — do not add half the height. Do not invent a centre-pivot correction.

## Units and axes

Every value crossing the tool boundary is UE conventions: **centimetres, Z-up, left-handed.**

- A part's **height is its z dimension.** "Make it taller" changes z, never x or y.
- Locations are `[x, y, z]` cm, Z-up.

### Never pre-permute a triple

The stage is Y-up internally. **The tools do the permutation.** A hand-permuted dimension or
scale triple gets permuted twice, and the object arrives on its side, at the correct volume,
with no error anywhere.

This has happened on this project: a pillar authored `[0.4, 0.4, 3.0]` came out lying down,
right volume, no error, no log line. Scale is dimensionless but it is **not
basis-invariant** — a per-axis triple is indexed by axis and must be permuted exactly like a
position, which is why doing it yourself breaks it. Author in the UE basis and stop there.

## Procedure

1. **Get a ruler.** Default: `get_stage_bounds` on
   `<kit_root>/characters/manny/manny.usda`, and take `max[2] - min[2]`. Also — not instead —
   call `get_prim_bounds` on a prim already on the stage whenever the new thing has to fit or
   align with placed geometry, quoting the path and the number. Failing both, choose a typed
   prior and name it. If you can do none of the three, **stop and ask.** Do not guess.
2. **State the ratio explicitly** as you read it off the reference ("the facade reads as 8.1
   footpath-widths tall"). An unstated ratio cannot be checked by anyone.
3. **Multiply.** ruler x ratio = dimension in cm.
4. **Report every derived number as one line of arithmetic** — `240 x 8.1 = 1944 cm`. Not the
   result alone. The arithmetic is what a reviewer can falsify. When the ruler is Manny, both
   halves means the multiple *and* the centimetres: `facade 12.0 Manny x 180.5 cm = 2166 cm`.
5. **Cross-check** each principal dimension against an independent typed prior and report the
   agreement in the same message.
6. **Run the sanity gate.** Build the commensurable prior first (unit prior x the count you
   read), then test: more than ~3x or less than ~1/3, stop and ask. Where no commensurable
   prior exists for that dimension, report `gate not run` rather than comparing against an
   unrelated prior.
7. **Pass dimensions, not factors**, into `add_assembly_part`, and read back
   `solved_scale_ue` and `source_extent_cm` on every call.

Other measuring tools on the stage, for rulers and for verification:
`get_bounds_centroid`, `get_distance_between`, `get_prim_transform`, `list_prims`,
`get_current_usd_stage`.
