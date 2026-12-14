# 146 — ADR: Where POA generation and evaluation run — no Python rig copy; measure UE Control Rig first

Status (revised 2026-12-11):
- **Ruled 2026-12-11:** there is **no Python copy of the rig** (lead ruling 2026-12-11: "no python rig
  copy"); UE Control Rig throughput is **measured first** ("measure UE first"); if UE is fast enough the
  search runs in UE; only if it is too slow, the search runs in **joint space** with a **joint-limits
  table** standing in for rig reachability, and the Control Rig is used only to bake what people see.
- **PROPOSED:** the "fast enough" threshold (mine, below), the measurement method, the stand-in rig, and
  how the fallback bakes through the Control Rig.
- **Pending measurement:** which branch is taken — provisional after doc 142 slice 3, final after slice 6.

Design: `142-architecture-principled-animation-pass.md` sections R, C (d, e), 2, 6. Door: **one-way-ish**:
it decides whether the generator works in control space or joint space, and therefore the testability of
the search and whether rig reachability is guaranteed.

Superseded 2026-12-11: option "portable core + UE truth" (a Python rig mirror R' built from the rig spec,
a ~200-clip conformance suite, nightly mirror-vs-UE checks). Deleted, not kept as an option.

## Context
- Lead, brief 141: generation in UE on a UE Control Rig rebuilding the studio rig's controls, as the
  working space; the deliverable is baked bound-skeleton joints.
- The overnight search needs ~150,000 evaluations/night (≈ 50 clips x ~3,000 CMA-ES evaluations; mine).
- Critics need world-space joints. In control space that needs the rig solve (IK, stretch, bend, twist);
  in joint space it needs only skeleton forward kinematics.
- Agents never build or run the editor in development (project rule).

## What "fast enough" means (PROPOSED — my number, from my own evaluation-count estimate)
- One evaluation = one candidate take of a 5 s clip (120 frames at 24 fps): generator -> Control Rig
  evaluation of 120 frames -> bound-skeleton world joints -> critics + K + taste score.
- Night = 8 h, of which 2 h are reserved for the shortlist's bakes, review renders and the retrain (mine)
  -> 21,600 s of search -> 150,000 / 21,600 ≈ 6.9 evaluations/s needed.
- **Fast enough = ≥ 10 full evaluations/s sustained on the overnight machine = ≥ 36,000 takes/hour of a
  5 s clip** (~1.5x headroom over 6.9/s). Below that = too slow -> fallback. (An alternative the lead may
  prefer between ~5 and 10/s — halve the night set to ~25 clips and stay in UE — is listed in doc 142
  section 6.2, not decided.)
- The 3,000 evaluations per clip and 50 clips per night are themselves my estimates; if the fallback's
  search space differs, the threshold is recomputed with them.

## The measurement (doc 142 slice 3, re-run in slice 6) — PROPOSED
- **Stand-in rig:** `CR_Mannequin_Body`
  (`Templates/TemplateResources/High/Characters/Content/Mannequins/Rigs/CR_Mannequin_Body.uasset`, present
  in this engine checkout, 2026-12-11), because the studio rig's rebuild (slice 6) is not early. Whether its
  solve cost is comparable to the studio rig's is `[unverified]`; the verdict is provisional until slice 6
  re-measures on the rebuild (doc 142 conflict d).
- **Machine:** the lead's workstation until the overnight machine exists (doc 142 Q7, DEFERRED); report per
  process and how throughput scales with the number of UE processes, so the number can be projected onto a
  machine of known cores — then re-measured on that machine.
- **Two costs reported separately:** the Control Rig's own evaluation and the handoff of joints to Python.
  A frame-by-frame Python loop may measure call overhead, not the rig; a slow handoff is fixable (a small
  batch-evaluate function), a slow rig is not.
- **Not measured yet:** generator + critics + taste cost per evaluation (they do not exist); estimated
  10–20 ms `[unverified, mine]`, re-measured in slice 15.
- Run by the lead (agents never run the editor); command blocks are written when the slice is built.

## Decision
**UE branch (if fast enough):**
- The generator writes **control curves** on the rebuilt studio Control Rig; every candidate is evaluated
  by the real Control Rig in UE headless; generator, critics and taste scoring run in UE's Python. What is
  searched is what is baked; rig reachability is guaranteed by the rig itself.

**Fallback (if too slow) — ruled 2026-12-11 in principle:**
- The generator writes **joint curves**; the search runs in plain Python using skeleton forward kinematics
  (no controls, IK, stretch or drivers — not a rig copy; my reading of the ruling, since scoring needs world
  joints); a **joint-limits table** (derived from the rig spec, doc 142 slice 5) clamps values and a
  violation is a defect.
- The **Control Rig bakes only what people see** (the night's shortlist). How: joints -> controls via the
  Control Rig's backwards-solve event, then the forward solve produces the bound skeleton. Whether the
  rebuilt rig has a backwards solve is `[unverified]`; without one, the Control Rig adds nothing and the
  deliverable is the searched joints (doc 142 conflict e). Everything shown is scored from UE's joints.
- **Known gap:** per-joint limits do not capture coupled drivers (twist from a parent's rotation, bend
  from a joint angle, stretch from IK distance), so the fallback can produce poses the real rig cannot
  reach (doc 142 conflict e).

**Both branches:**
- **The generator is host-agnostic Python** (same code in UE's Python and a normal Python); only its
  working space (control vs joint curves) depends on the branch.
- **One rig spec** (doc 142 slice 5) describes the studio rig; the Control Rig is built from it (by a
  builder where the Control Rig scripting API allows `[unverified depth]`, hand-built otherwise); in the
  fallback the joint-limits table is derived from it.
- **Leads only see UE bakes; only UE bakes ship.**
- **The product's overnight job runs UE headless** (search in the UE branch; bake + renders in both) on a
  dedicated studio machine (doc 142 Q7, DEFERRED until slices 1–2 report). This is the shipped product,
  not agent development.

## Consequences
- One rig implementation (the Control Rig); no mirror to keep in step, no conformance suite.
- Critics, the taste model and the generator's curve operators are unit-testable in plain Python on
  recorded joint / curve arrays (theatre_py tests use the Python313 interpreter per the project's notes).
  In the UE branch, **any end-to-end search change needs a lead-run UE session** (agents never run the
  editor) — a development-speed cost accepted by the ruling.
- The generator's working space is not fixed until slice 6; slice 8 builds against the verdict.

## Revisit when
Slice 3 reports (provisional branch); slice 6 re-measures on the rebuilt rig (final branch); slice 15
measures the full evaluation cost; the overnight machine (Q7) exists and is re-measured; the Control Rig
gains a feature the spec can't express.
