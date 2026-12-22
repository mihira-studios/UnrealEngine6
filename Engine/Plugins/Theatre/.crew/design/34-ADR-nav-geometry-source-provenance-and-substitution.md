# ADR 34 — Nav Geometry Source: USD Provenance Gate and Render-Geometry Substitution

**Status: BUILT AND MEASURED 2026-08-27. PENDING LEAD RATIFICATION.**

**Supersedes nothing. Amends the gather's contract, which ADR 30 D2/D3/D4 and ADR 33 D1 define.**
Read after ADR 33 and its Amendments A1 (D10/D11) and A2 (D12–D15). ADR 33 A2's closing section
points here.

Ratification checklist is at the end. **Item 8 needs a ruling before anything else in this ADR can be
called accepted** — it is a conflict with an approved constraint in brief 21, not an implementation
detail.

---

## The problem, in one line

**bb3's environment assets ship collision authored as placeholder planes, and a rock whose collision
is a plane is not an obstacle — Recast builds walkable floor straight across it, a path walks through
the rock, and every count in the bake report reads as success.**

This is the failure class this initiative keeps guarding against: not a crash, not an empty result, but
plausible-looking output that is wrong in a way no diagnostic surfaces.

**ADR 30 D4 does not cover it.** D4 handles collision that is *missing* — report it per component,
box small props conservatively, diagnose large environment meshes. It has nothing to say about
collision that *exists, passes every gate, and lies*. A 3-triangle plane standing in for a 1.2 km
cliff satisfies `ContainsPhysicsTriMeshData(true)`, produces a legal soup, rasterises cleanly, and
generates a navmesh. D4's diagnostics stay silent because nothing is absent.

---

## Evidence base — bb3 `sq01`, 2026-08-27

### E1 — The diagnostic that cracked it: a per-component census in cm² per triangle

**Totals could never answer this.** "3,220 triangles from 7 components across a 41 × 30 m box" is
unactionable; "this cliff contributed 4" is the whole diagnosis. `GatherNavGeometry` now logs every
gathered span, **sorted coarsest-first by ground area per triangle**, with the agent's footprint
printed alongside for scale:

| in-box tris | cm²/tri | component |
|---|---|---|
| 4 | **98,824,378** | `env/cliff1/tergnd` — a ~100 m square *per triangle* |
| 28 | **3,631,305** | `env/cliff1/cliffw` |
| 78 | **383,794** | `env/cliff1/clifwh` |
| 2915 | 1,343 | `fol/bantrc12` |
| 8842 | 38 | `prp/grocka1` |
| 6728 | 2 | `prp/medrka1` |

Counts reconcile exactly against the D10 areas line — 4 + 28 + 78 = 110 walkable candidates — which
is how you know the census measures the same set the solver sees. A census that cannot be reconciled
against the solver's own counts is a second opinion, not evidence.

### E2 — The population is BIMODAL, so the threshold is a separator and not a tuning knob

Everything legitimate sits at **≤ 1,343 cm²/tri**; everything broken at **≥ 292,086**. Two orders of
magnitude of empty space between the two clusters. The chosen threshold — 100× the agent footprint,
115,600 cm² — partitions the same set as anything from roughly 10× to 250× would. **Record this
explicitly:** the next reader will assume the constant was tuned and will try to tune it. It was
measured into a gap.

### E3 — The library is NOT uniformly bad, and that changes who owns the fix

`prp/` collision is excellent (2–38 cm²/tri). This is **three `env/cliff1/*` assets**, not a systemic
library problem. A systemic finding is a pipeline project; three assets is a ticket.

### E4 — `cliff_hero_rock_03` / `_04` were never being ignored; they have no representation

They appear in no census row at all, because they are **baked into the environment collision**. There
was no component to include or exclude. Recorded because "the solver is ignoring the hero rocks" is
the natural hypothesis and it is wrong — the correct statement is that the scene never offered them.

### E5 — `LODResources` is a dead end on Nanite assets

Measured: `LODResources` and complex collision hand back **identical** triangle counts (10,217 →
10,217; 736 → 736). On a Nanite asset `LODResources` holds only the generated coarse fallback, and
complex collision is cooked from that same fallback. Two names for one set of triangles.
`GetMeshDescription(0)` is the imported **source**: `cliffw` has **4,777,635** triangles.

---

## Decision

### D1 — Diagnosis of geometry quality is a PER-COMPONENT CENSUS, and it reconciles against the solver

Ground area per triangle, per component, sorted coarsest-first, with the agent footprint printed for
scale, and with counts that add up to the solver's own area totals. Per E1 this is not a nicety: the
aggregate form of the same measurement is unactionable, and an unreconciled form is unfalsifiable.

### D2 — Scene membership is decided by USD PROVENANCE, never by a class deny-list

`bRequireUsdPrimAttribution`, **on by default**. A component with no resolved USD prim path was never
scene geometry.

**Why a gate and not a deny-list.** The things being excluded are camera proxy meshes, draw frustums,
editor gizmo geometry — and every Unreal actor type added to this editor in future. **A deny-list
cannot name what does not exist yet.** Provenance can: the USD stage is the authority on what is in
the scene, and anything the stage does not claim is tooling.

Measured: killed 9,340 blocking triangles — 35% of one box — from `CameraProxyMeshComponent_0`.
Unattributed triangles went to 0.

**Distinct from `ETheatreNavCategory::Unknown`, and the distinction is load-bearing.** `Unknown` means
a prim path exists but does not match the `/world/{scope}/{category}/` convention; those components
correctly stay **BLOCKING** under D10. Provenance failure means no prim path at all, and those
components are **excluded entirely**. Collapsing the two would either blind the solver to
misconventioned scene geometry or turn every editor gizmo into an obstacle.

**The trap that ships with this gate, closed in the same change: a missing `AUsdStageActor` is now a
HARD REFUSAL.** Under D2, "no attribution available" means "exclude the entire world." Without the
refusal, a probe run before the stage actor exists reports an empty scene as a clean success — the
exact silently-wrong-output shape this ADR exists to eliminate, reintroduced by its own fix.

### D3 — Coarseness is detected on GROUND AREA PER TRIANGLE, not on flatness

The detector asks *how much ground one triangle stands in for*: triangle area scaled to world, taken
as an XY footprint, compared against the agent footprint (E2's threshold).

A separate height-ratio test covers the different failure of a tall object represented by a flat slab.
bb3 does not exhibit it; the test exists because the two defects are independent and only one of them
is visible in this set.

**Why not bounds-Z, which was tried first and fired zero times:** bounds-Z measures **flatness**, and
the defect is **resolution**. `tergnd`'s collision *is* the ground — not a slab standing in for a tall
object — so its Z ratio sits near 1 and it sails through. A correct-looking test that never fires is
worse than no test, because its silence reads as absence of the defect.

### D4 — When collision is coarse, substitute RENDER geometry via `GetMeshDescription(0)`

`UStaticMesh::GetMeshDescription(0)` — the imported source mesh. Per E5, `LODResources` is not an
alternative; it is the same triangles under another name. Modules added: `MeshDescription`,
`StaticMeshDescription`.

**Constraint this creates, and it binds permanently:** `GetMeshDescription` is editor-only data.
Theatre is an editor-only plugin (`Type: "Editor"`), so the mechanism is sound as built — but **it
forecloses any future runtime or cooked-build nav bake.** If a nav solve is ever wanted outside the
editor, this decision has to be revisited from scratch, not ported.

**Measured result:**

| | before | after |
|---|---|---|
| `cliffw` in-box triangles | 28 | **10,933** (390×) |
| `cliffw` cm²/tri | 3,631,305 | **3,627** |
| `tergnd` in-box triangles | 4 | 30 (8×) |
| walkable-candidate tris | 110 | 11,041 |
| walkable tris | 49 | 10,686 |
| walkable components | 7 | 13 (coherent) |
| path detour | 11,245 / 8,919 = **26.1%** | 10,530 / 8,919 = **18.1%** |

### D5 — Cull to the clip box FIRST, budget second

Never the reverse. Budgeting by index order on a 4.78 M-triangle source keeps an arbitrary,
**spatially incoherent** 1%: in one box all 50,000 kept triangles fell outside it after a 6.8 s read;
in another the walkable field went from 7 to **463** components.

**It also poisons its own acceptance test.** An index-order slice keeps the asset's full extent while
dropping 99% of its density, so the replacement geometry gets condemned as coarse *by the truncation
that made it coarse*. A wrong answer that discredits the right mechanism is worse than a wrong answer
that fails loudly.

### D6 — `bFlipNormals` is carried THROUGH the substitution

A static mesh's complex collision *is* its render mesh, so the flag describes the same triangles.
Dropping it inverted two ground surfaces: walkable spans 475,902 → 93,714, anchors 2/2 → 1/2, and the
probe reported a mark's own ground as "6457 cm away." **It presented as a scene problem, and the tell
was one line: `winding-flipped 7 → 5`** — exactly the two substituted components.

### D7 — Acceptance is on IMPROVEMENT over the SAME region, never against an absolute bar

Both sides measured over the same in-box region, accepted at **> 2× in-box density**.

**Why not an absolute quality bar.** The height test initially refused `cliffw`'s 390× improvement,
because a 772 cm box across a 1.2 km cliff is always ~4% of its height whatever the geometry. The
comparison was box-culled replacement against whole asset — two different regions.

**The alternative to an imperfect replacement is the collision already condemned, not perfect
geometry.** An absolute bar rejects a 390× improvement for failing to be good enough, and keeps the
placeholder plane.

### D8 — Two performance mitigations, one of them still unverified

- **Cull in MESH LOCAL space** — one inverse transform of the clip box, instead of ~14 M forward
  vertex transforms.
- **Short-circuit the source read entirely when no collision triangle falls in the box.** Sound
  because collision is *coarser*: a coarse triangle's AABB contains the region its finer counterparts
  occupy, so "no coarse triangle here" implies "no fine triangle here." **UNVERIFIED in the current
  build** — see open item 4.

---

## Cost, and what the lead ruled about it

Cold gather **7.78 s**, up from 0.15 s, reading the 4.78 M-triangle source.

**Ruled acceptable — brief 21 Amendment A9, 2026-08-27.** The per-asset soup cache is not scoped.

**The residue, because it changes what was accepted:** "initially" presumes the cost amortises across
a session, and amortisation is unconfirmed against the current build. The evidence is one earlier
7.14 s-then-0.15 s pair plus D8's unverified short-circuit. If it does *not* amortise, 7.78 s is a
**per-probe** cost rather than an initial one — a materially different thing to have accepted. Running
the same probe twice in one editor session, no rebuild, settles it at zero cost.

---

## Four mistakes on the way, and the pattern is the point

Each was caught by the next run's measurement, never by re-reading the code.

1. **Bounds-Z measured flatness when the defect was resolution** (D3). Detector fired zero times.
2. **Dropped `bFlipNormals` when substituting** (D6). Presented as a scene problem; one count gave it
   away.
3. **Budgeted by index order, culled afterwards** (D5). Produced a spatially incoherent slice that
   then discredited the substitution itself.
4. **Judged a box-culled replacement against the whole asset** (D7). **This asymmetry was predicted
   one message before it fired and called harmless.**

**The pattern:** every one of the four was a *reasoning* error sitting on top of correct measurements,
and every one was resolved by taking one more measurement rather than by thinking harder about the
existing ones. Item 4 is the sharpest: predicting a failure and dismissing it is worse than not
seeing it, because the prediction was the cheap warning.

---

## Why one-way / two-way

- **D2's provenance gate is a two-way toggle** (`bRequireUsdPrimAttribution`) but its *premise* is
  closer to a contract: it makes the USD stage the sole authority on scene membership. Anything the
  pipeline wants the solver to see must exist as a prim. That is consistent with D10's
  `theatre:navArea` contract and should be read as part of the same commitment.
- **D4 is a one-way door on execution context.** Editor-only source data means no runtime nav bake,
  ever, without redesign.
- **D3's threshold, D5, D6, D7 are two-way** — implementation choices with measured justifications.

---

## Open items

1. **`clifwh` IS NEVER TESTED FOR COARSENESS — the last known asymmetry, with a named victim.** It is
   `env/`, the census flags it at 383,794 cm²/tri, and there is no substitution log line for it at all:
   the detector returned false. **Detection measures the WHOLE asset's collision density; the census
   measures the IN-BOX slice.** For `clifwh` they disagree and **the census is right** — 78 triangles in
   that box is coarse whatever the asset averages elsewhere. Fix is the same discipline as the rest of
   this ADR: have `CountTrianglesInLocalBox` return the in-box footprint alongside the count, and detect
   on in-box density, so detector and census are **one measurement**. Small, contained, one rebuild.
2. **ISM/HISM components are not covered at all** — neither substituted nor **detected**. USD point
   instancers import as ISM, so scattered props go down that path silently. Substituting per instance
   could multiply triangles by instance count, which is why substitution was scoped out —
   **detection without substitution is the honest minimum and is missing.**
3. **`tergnd` (30 in-box tris) and `clifwh` (78) stay coarse even after substitution.** Their source
   geometry really is placeholder in that region. These are genuine **asset findings** to hand to the
   library, with per-prim cm²/tri evidence from the census. Not solvable here.
4. **D8's short-circuit is unverified**, and with it the amortisation claim underpinning A9.
5. **`StaticMeshComponent0`, extent 1,638,400 cm (16.4 km), no prim path.** ADR 33 A1 open item 3
   listed it as an anomaly dropped every run. **D2 converts it from an anomaly into a policy
   decision** — it is now deliberately excluded, on the grounds that it has no provenance. That is only
   correct if it is not a landscape. **If it is a landscape, real ground is being silently lost, and
   D2 now makes that loss principled rather than accidental — which is worse, because it stops looking
   like a bug.** Identify it.
6. **`delaunayHull: Removing dangling face` warnings went 9 → 33** with the denser input. Known ADR 33
   A2 E5 sliver noise, cause upstream in asset collision scale. Report pollution; worth aggregating to
   a count.

---

## Ratification checklist for the lead

1. [ ] **D1** — per-component census in cm²/tri, reconciling against the solver's own area counts.
2. [ ] **D2** — USD provenance gate as the membership rule, on by default; `Unknown` category kept
       distinct and still blocking; missing `AUsdStageActor` a hard refusal. Accepts the USD stage as
       sole authority on scene membership.
3. [ ] **D3** — coarseness detected on ground area per triangle against the agent footprint, threshold
       100× (E2: a separator, not a tunable); separate height-ratio test retained though bb3 does not
       exercise it.
4. [ ] **D4** — render-geometry substitution via `GetMeshDescription(0)`. **Accepts that nav baking is
       permanently editor-only.**
5. [ ] **D5/D6/D7** — cull before budget; carry `bFlipNormals`; accept on > 2× in-box improvement
       measured over the same region rather than an absolute bar.
6. [ ] **D8** — local-space culling and the collision-AABB short-circuit, the latter unverified.
7. [ ] **Open item 5** — identify `StaticMeshComponent0`. Ruling needed on whether a 16.4 km
       unattributed component may be excluded by policy.
8. [ ] **CONFLICT WITH AN APPROVED CONSTRAINT — needs an explicit ruling before this ADR is accepted.**
       Brief 21 §Constraints reads: *"Pathfinding must run against the actual authored scene's
       collision geometry, not a stand-in."* D4 substitutes **render** geometry when the authored
       collision is a placeholder, so it is literally a departure from that constraint. The argument
       that it satisfies the constraint's *intent* — render geometry is the actual authored scene,
       and the placeholder plane is the stand-in — is a good one, and it is not mine to make. This
       wants a brief amendment (A10) either restating the constraint in terms of the scene rather than
       the collision proxy, or rejecting the substitution. **No brief text has been edited pending
       that ruling.**

> **Ratification record:** _pending._
