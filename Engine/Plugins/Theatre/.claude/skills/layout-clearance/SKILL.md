---
name: layout-clearance
description: Placed masses occupy space exclusively and may not interpenetrate. Invoke before laying out more than one building, before jittering, clustering, rotating or re-spacing anything already placed, before choosing a spacing value, and whenever a request asks for variety, randomness, organic irregularity or a tighter pack. Two buildings inside each other is the one previz error a human set designer would never make, and nothing in this pipeline raises on it.
---

# Layout clearance

Buildings occupy space exclusively. Two masses overlapping is not a near-miss or a polish
note — it is the single error that marks a layout as machine-made, and a set designer would
never ship it.

Nothing stops you. `set_prim_transform` will happily move a house inside its neighbour.
The census still reports a clean stage, the bounds still return, every call succeeds. The
only thing that catches it is arithmetic you do BEFORE you author.

## The refusal

**Do not author a placement until you have shown its footprint cannot reach a neighbour's.**
Not "probably won't" — cannot, at the worst case of every variation you are applying.

If you cannot show it, reduce the variation until you can, and say what you reduced.

## Rotation grows the footprint — this is the step that gets skipped

An axis-aligned box `w x d` yawed by `θ` no longer occupies `w x d`. Its axis-aligned
extent becomes:

```
extent_x = w·cos θ + d·sin θ
extent_y = w·sin θ + d·cos θ
```

Worked, with the real kit house:

```
house_small = 880 x 780, yawed 15°
  extent_x = 880(0.966) + 780(0.259) = 1052     (+172, about 20% wider)
  extent_y = 880(0.259) + 780(0.966) =  981
```

**A 15° yaw costs you 172 cm of clearance in x.** Apply rotation to a layout spaced for
unrotated boxes and you have already eaten the gap before any jitter.

## The spacing budget

Every spacing decision is this one inequality:

```
spacing  >=  extent  +  2 × jitter  +  min_gap
```

- `extent` — the ROTATED extent above, not the authored footprint.
- `2 × jitter` — two neighbours can move TOWARD each other, so the range counts twice.
  A ±400 jitter closes 800 cm between a pair, not 400.
- `min_gap` — see below. Never zero.

Worked failure, from a real run:

```
extent (rotated)  1052
2 × jitter         800
min_gap             90
                  ----
need              1942 cm
chosen            1100 cm   -> overlap guaranteed by 752 cm, worst case
```

That layout was authored, succeeded, and produced buildings sitting inside each other.
Every individual call returned fine.

## min_gap is a real-world quantity — derive it, do not pick it

A gap between buildings is a thing a person walks down. So it is ruler work, not taste:
express it in Manny multiples like any other dimension (see `previz-scale`).

- **~0.5 Manny (about 90 cm)** — a squeeze between walls; the practical floor.
- **~1.3 Manny (about 240 cm)** — the footpath prior; a real lane between compounds.
- **Zero is not a value.** Touching walls are terraced housing, which is a deliberate
  architectural choice, not the residue of a spacing calculation. If you want terraces,
  say so and set the gap to zero ON PURPOSE.

## Derive BEFORE, never verify after

It is tempting to place everything and then check for overlaps. Do not.

- Checking `n` placements pairwise is `n²` bounds calls — 30 houses is 435 pairs, which
  will exhaust an iteration budget before it finds anything.
- More importantly, by then you have authored 30 wrong placements and the fix is another
  30 writes.

Solve the inequality first, then author. The check afterwards is a **spot check on a
sample**, confirming the arithmetic held — not the mechanism that finds the problem.

## Corridors and keep-outs are clearance too

A street is a keep-out volume, not empty space that happens to be there. When a corridor
has been stated — "keep the street clear", "nothing crosses y=±1700" — the same worst case
applies: `position + extent/2 + jitter` must stay outside it, using the ROTATED extent.

A house that keeps its centre outside the corridor but swings a rotated corner into it has
broken the corridor. The centre is not the thing that has to clear.

## Variety without collision

When asked for irregularity, spend it where it is free before spending it where it costs
clearance:

1. **Vary the spacing itself** (gaps of different sizes between groups) — costs nothing,
   reads as lanes and compounds, and is the single most effective move.
2. **Vary the setback** — move houses perpendicular to the row, toward and away from the
   street. Ample room usually exists there, and a ragged frontage reads far more organic
   than a jittered row.
3. **Vary the silhouette** — more building TYPES beats more randomness on two types.
   Repetition of form is what actually reads as machine-made.
4. **Then rotation**, last, with the extent growth budgeted.

Randomness is the weakest of these and the only one that can put two buildings in the same
place. Reach for it last, not first.

## What to report

State the inequality you solved, with the numbers:

```
spacing 2400 >= extent 1052 (880x780 @ 15°) + jitter 2×300 + gap 240   [2400 >= 1892 OK]
```

A reader can falsify that in one glance. "Spaced them out a bit" cannot be checked by
anyone, including you.
