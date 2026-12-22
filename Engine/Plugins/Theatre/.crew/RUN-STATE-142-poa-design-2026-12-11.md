# RUN-STATE 142 — Principled Animation Pass (POA) design — 2026-12-11

Owner: architect (hard tier). Source: `.crew/design/141-brief-principled-animation-pass.md`.
Scope: design only. Writes ONLY doc 142, ADRs 143–147, and this ledger.

## Pass 1 (initial design) — DONE
Doc 142 (18 slices, 14 open questions, 8 brief risks) + ADRs 143–147 PROPOSED. Handed back.

## Pass 2 — apply lead rulings 2026-12-11 (nine rulings, orchestrator conflicts a–g)

| Step | Status |
|---|---|
| Doc 142: section R (9 rulings), section C (conflicts a–l), slices renumbered to 17, Q1–Q14 statuses, risks fixed | DONE |
| ADR 143 rewrite (USD default / FBX backup; scale rule not ratified; mid-chain test) | DONE |
| ADR 144 (authority record, can't tell ruled, mirror/npz refs removed) | DONE |
| ADR 145 (authority-only taste model; per-lead offset only under conflict c iii) | DONE |
| ADR 146 rewrite (no rig copy; measure UE first; fast enough >= 10 eval/s) | DONE |
| ADR 147 (deliverable USD vs scene format kept distinct; slice 18 -> 17) | DONE |
| Cross-reference sweep (grep mirror / importer / canonical / old slice numbers across 142–147) | DONE — only intentional "superseded" mentions remain |
| Hand-back | DONE |

What's left: the lead answers doc 142 section C (a–l); a, b, c (+ naming the authority) and i must be
answered before slice 1's first session (pre-registration). Deferred Qs (7, 8, 10, 11, 13, 14) wait for
slices 1–2. Nothing built. Next executable steps: slices 1, 2, 3 in parallel.

Facts gathered this pass: binomial gate numbers hand-computed (n=10 >=8: p.65 -> 0.2616, p.85 -> 0.820,
p.5 -> 0.0547; n=30 >=23: p.65 -> 0.124, p.85 -> 0.930, p.5 -> 0.0026); UsdSkel composes by matrix product
(openusd.org UsdSkel intro); stand-in rig found at
`Templates/TemplateResources/High/Characters/Content/Mannequins/Rigs/CR_Mannequin_Body.uasset`.
Slice map old -> new: 1,2 same; new 3 = UE throughput; 3->4, 4->5, 5->6, 6->7, 8, 9 same; 7 and 10 deleted;
11->10 ... 18->17.
