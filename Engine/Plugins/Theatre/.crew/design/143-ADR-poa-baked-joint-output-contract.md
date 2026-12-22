# 143 — ADR: POA deliverable — USD (UsdSkel) by default, FBX as backup; skeleton, frame rate, root, units, scale

Status (revised 2026-12-11 after the lead's rulings):
- **Format: ruled 2026-12-11** — USD is the default deliverable, FBX the backup; no custom file format, no
  custom Maya / Blender importers (lead ruling 2026-12-11: "USD is default, FBX is a backup").
- **Scale rule: NOT ratified** — decided by the scale round-trip test, which must include mid-chain
  squash (lead ruling 2026-12-11: "let's do a test of this and determine what's happening").
- **Everything else (writer, joint list, frame rate, root, units, metadata): PROPOSED.** Frame rate, body
  joints only, root joint and negative-scale mirroring are open questions deferred until slices 1–2 report
  (doc 142 Q10, Q11, Q13; lead ruling 2026-12-11).

Design: `142-architecture-principled-animation-pass.md` sections R, C, 4, 9. Door: **one-way** (animator
habit and the phase-2 dataset read this file).

Superseded 2026-12-11: the canonical lossless take file (`<take_id>.poatake.npz`, float64 world + local
arrays) and the self-checking Maya / Blender importers. Deleted from this ADR, not kept as an option.

## Context
- The deliverable is baked bound-skeleton joint animation, bend joints included, imported into Maya and
  Blender as reference (lead, brief 141). No deformers, no vertex caches, no rig controls (lead, brief 141).
- UsdSkelAnimation stores `scales` as **`half3[]`**, translations `float3[]`, rotations `quatf[]`
  (verified, openusd.org API page, 2026-12-11). Half precision has 11 significant bits: for scales in
  [1, 2) the step is 2^-10 ≈ 9.8e-4, worst rounding error ≈ **4.9e-4 (0.05%)**; in [0.5, 1) ≈ 2.4e-4. A
  child 30 cm from a scaled parent moves ≤ ~0.015 cm per scaled ancestor; across a spine + arm chain worst
  case < ~0.1 cm at the hand (my arithmetic). Whether that is **visible** is what the test measures
  (ruling 2).
- **UsdSkel composes joint transforms by matrix product** (`jointSkelSpaceTransform =
  jointLocalSpaceTransform * parentJointSkelSpaceTransform`, openusd.org UsdSkel intro, read 2026-12-11).
  UE composes non-uniform scale **without shear** (`FTransform`); matrix products (UsdSkel itself, Maya
  with segment scale compensate off, Blender with full scale inheritance) **shear** when a non-uniformly
  scaled parent has a rotated child; Maya with segment scale compensate on drops the parent's scale from
  the child's scale but still scales its translation. So for scale on a **non-leaf** joint the USD file
  cannot express UE's result exactly, independent of precision (doc 142 conflict h). How large and how
  visible the difference is on the studio rig is `[unverified]` — slice 2 measures it.
- The studio skeleton (from a memory note, unverified): family S, 95 body joints, Advanced Skeleton
  names, Maya metres Y-up, a top group scaled 93x. Whether bend joints are leaves, whether negative scale
  is used for mirroring, and whether a ground root joint exists are unknown.

## Options considered
**Format** (ruled 2026-12-11)
1. **USD (UsdSkel) — chosen as the default** (lead ruling 2026-12-11). Theatre-native, opened by the stock
   importers in both DCCs. Costs: half-precision scales; matrix composition (above).
2. **FBX — the backup** (lead ruling 2026-12-11), used only where USD fails the scale test (per DCC is my
   reading, doc 142 conflict l). Note: FBX into Maya / Blender meets the same scale-inheritance semantics,
   so it is unlikely to fix a composition failure (conflict h) `[unverified]`.
3. *Custom lossless file + our own importers* — **dropped** (lead ruling 2026-12-11).

**Who writes the USD file** (PROPOSED; slice 2 compares both)
- (a) UE's stock USD animation export of the baked animation.
- (b) A small pxr writer run in UE's Python from the bake's joint transforms (we control units, joint
  order, time codes, rest / bind transforms, metadata).
Preferred: (a) if it passes slice 2 (less code to keep); else (b). (architect)

**Scale convention** (NOT ratified; slice 2 decides — lead ruling 2026-12-11)
- A. *Free non-uniform scale anywhere (UE semantics).* Chosen if slice 2 shows mid-chain squash (Cases 1,
  1b) does not visibly differ in the DCCs.
- B. *Fix one inheritance mode per DCC* (e.g. Maya segment scale compensate on everywhere; Blender one
  `inherit_scale` mode). Imposes a joint setting on the studio's rigs that may differ from theirs.
- C. *Scale-safe authoring.* Non-uniform scale **only on joints whose scale reaches no animated
  descendant** (leaf and bend/deform-only joints); stretch on chain joints as child **translation**; squash
  volume as scale on bend/leaf joints; every chain joint keeps scale 1. Then UE, UsdSkel, Maya and Blender
  compose the same world matrices with no shear, by construction. Costs: weaker squash where bend joints
  are not leaves.
If mid-chain squash visibly differs, the lead chooses between accepting the difference, B and C (doc 142
conflict h). The generator's squash operator waits on this verdict.

## Decision
1. **Format (ruled 2026-12-11):** one USD file per take, `<take_id>.usd(c)`: `SkelRoot` -> `Skeleton`
   (`joints`, `bindTransforms`, `restTransforms`) + `SkelAnimation` (`translations`, `rotations`,
   `scales` time-sampled **every frame**), bound via `skel:animationSource`. No mesh required (animators
   apply it to their own rig / skeleton); a grey review mesh may be included [PROPOSED]. FBX of the same
   take only where USD fails (above).
2. **Units / axes (PROPOSED, mine):** Theatre's USD stage convention — `upAxis = Y`, `metersPerUnit = 1.0`,
   `timeCodesPerSecond` = the shot's rate — which also matches the studio Maya rig per the memory note
   (metres, Y-up). Not UE convention: this file is not the agent surface. How each stock importer converts
   units / axis is checked in slice 2.
3. **Joint list (PROPOSED):** the studio bound skeleton as described by the rig spec (doc 142 slice 5),
   bend and twist joints included, joint order = the rig spec's; joints outside the animated set (face,
   cloth) written at rest (doc 142 Q10, DEFERRED).
4. **Frame rate (PROPOSED):** the shot's rate (Theatre default 24 fps); Kimodo's 30 Hz is resampled at
   ingest, never here (doc 142 Q11, DEFERRED).
5. **Root motion (PROPOSED):** where the studio skeleton keeps it; no in-place option in v1 (doc 142 Q13,
   DEFERRED).
6. **Scale:** per the scale-test verdict (above). Independent of that verdict: **no negative animated
   scale, ever.** If the studio rest pose uses negative scale for mirroring, it is carried verbatim in
   `restTransforms` and never animated; slice 2 case 4 checks whether the importers preserve it.
7. **Metadata (PROPOSED):** layer `customLayerData` keys `poa:contractVersion` (1), `poa:takeId`,
   `poa:styleId`, `poa:generatorVersion`, `poa:rigSpecHash`. Any change to the file's structure or keys
   bumps `poa:contractVersion`; readers read every older version (the rule Theatre applies to USD, by
   analogy). A copy of this file placed into a Theatre sequence is ADR 147's business, not this ADR's.
8. **No in-production import check** unless the lead asks for one (doc 142 conflict f). The world-space
   comparison tooling exists as slice-2 test scripts only.

## Consequences
- Animators use the stock USD importers ("File > Import") in Maya and Blender; no plugin to install.
- Precision: the file carries joint scales at half precision and translations / rotations at float; the
  POA store keeps the USD file as the take's record (phase 2 trains on it; half-scale error is immaterial
  for training). Nothing downstream needs float64 any more: the only consumer that did was the dropped
  importer self-check. (architect)
- An import done with wrong importer options is **silent** (no self-check). Known, stated.
- If the scale verdict is C, squash is weaker where bend joints are not leaves — measured, not hidden.

## Revisit when
Slice 2 reports (scale rule, writer choice, per-DCC FBX need); the lead provides the standard family-S
mesh; doc 142 Q10 / Q11 / Q13 are answered; an importer version changes UsdSkel handling.
