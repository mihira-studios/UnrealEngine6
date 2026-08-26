# Design record — index and status

**Purpose:** tell a reader which documents are live and which are historical *without reading them.*
Superseded ADRs are kept on disk deliberately — several hold the evidence base for decisions the
current design treats as settled fact. A banner at the top of each says so.

**Convention:** revisions supersede in place by number (25 → 28 → 29; 23 → 30 → 33). Superseded
documents are never deleted; they get a `⚠ SUPERSEDED` banner naming the successor and stating which
decisions, if any, survive.

Last updated: 2026-08-25.

---

## Agent-driven procedural character blocking (21 → 33)

The active initiative. Read in this order: **21** (scope) → **22** (spine) → **33** → **32** → **28**
+ **29**.

| # | Document | Status |
|---|---|---|
| 21 | Brief — agent-driven procedural animation | **LIVE** — approved. Amendments A3 (2026-08-21) and A5/A6 (2026-08-25) lead-ratified. **A6 changed an approved acceptance criterion** — read the amendments, not just the body. Amendment A2's "kill shot resolved" is a *pivot*, not a measurement; read it with ADR 30's evidence base. |
| 22 | Architecture — the spine | **LIVE with dead sections.** §1 (navmesh) superseded by 30 → 33. §5.1 (IK Retargeter) superseded by 28. §3/§3.1/§3.2/§4 amended by 33 D9 — **§3.1's `Rationale` comment is now actively wrong**, see 33 D9. §5.2 and §6 stand. |
| 23 | ADR — NavMesh scoped bake | ⚠ **SUPERSEDED** by 30, then 33. Only D1 survives (*never bake the whole stage*). **Retained for the `UNavigationSystemV1` failure-mode evidence** — the record behind "no nav mesh volumes, ever." Retention ruled 2026-08-25. |
| 24 | ADR — proxy rehearsal execution environment | **LIVE.** In-world simulator, no PIE, no synthetic preview world. Amended by 32 D2/D7. |
| 25 | ADR — skeleton retarget & layer placement | ⚠ **SUPERSEDED** in full by 28. **D2 (layer placement) survives via 28's inheritance and is still authoritative.** Retained for the asset-transience verification — the record behind "no built-in retargeting." Retention ruled 2026-08-25. |
| 26 | ADR — intent-preserving mark relocation | ⚠ **DEAD FOR v1** — ruled 2026-08-25, superseded in full by 33 D9 + brief A6. Infeasible marks are reported, never relocated. **Do not build** `GetReachableCandidatesNear`, `score_mark_candidates.py`, or `bUsedAlternative`. |
| 27 | ADR — action gap-filler interface | **LIVE**, untouched. The ARDY/MHA seam. One-way door, ratified as such. |
| 28 | ADR — bone-map FK transfer (rev 2 of 25) | **LIVE but not implementable as written.** D1 has an unresolved proposed amendment (32 D9) covering a rest-basis mismatch *and* a world-vs-local capture contradiction. Both are silently-wrong-output forks. D3 superseded by 29. |
| 29 | ADR — two-bone analytic IK correction | **LIVE.** Supersedes 28 D3 only. Lead forcing ruling 2026-08-17. |
| 30 | ADR — direct Recast/Detour corridor bake | **PARTLY SUPERSEDED** by 33. Live: D1, D2, D3 (with 33 T4's correction), D4, D7a, D10, D11, D12. Dead: D5–D9. **Retained for its evidence base** — the seven wrapper failure modes. |
| 31 | ADR — launcher-owned splash | **ACCEPTED** 2026-08-21. Unrelated to this initiative. |
| 32 | ADR — proxy skeleton, GAS scope, driving mechanism | **LIVE, pending ratification.** Primary open item is D3 (placement of the 2.73 GB animation library). D9 is a *proposal only* and needs four explicit answers. |
| 33 | ADR — bounded-AABB nav solve + spike-1 build plan | **LIVE, pending ratification.** Supersedes 30 on scoping and 26 in full. Carries the spike-1 build order and six verified implementation traps. Checklist items 7 and 8 already ruled. **Amendment A1 (2026-08-26) is LEAD-RATIFIED and binding** — nav area policy (D10) and coincident-surface merge (D11), plus the first real gather-run evidence base. Read A1 before touching sub-step 3; it retires the `__flipped`-count winding heuristic and forbids a mesh-simplification step. |

### Load-bearing state, 2026-08-26

- **Spike 1 sub-steps 1–2 are built and green: 14/14 automation tests, `Theatre.Blocking.*`.**
  `GatherNavGeometry` has now executed against a real set (bb3 `sq01`), which produced ADR 33
  Amendment A1's evidence base and three gather bug-fixes. Sub-steps 3–5 (Recast build → Detour init
  → findPath) are still unwritten. Everything in 21–32 remains uncompiled.
- **Two decisions are lead-ratified off that run** — ADR 33 D10 (nav area policy) and D11
  (coincident-surface merge). `theatre:navArea` is a one-way pipeline contract.
- Ratified so far: brief 21 and its amendments A3/A5/A6, ADR 30 D4, ADR 31, ADR 33 checklist items
  7–8, and six lead forcing rulings — IK Retargeter rejection and two-bone IK (2026-08-17), the
  Recast pivot (2026-08-20), `/Theatre/` over `/Game/` for proxy content, and FR1–FR3 + ADR 26's
  death (2026-08-25).
- Everything else reads **Proposed — awaiting lead ratification.**
- Two settled facts the whole design rests on, each evidenced in a *superseded* document:
  default nav mesh volumes do not work in a Theatre scene (23), and built-in retargeting cannot
  reach transient USD-generated skeletons (25). Those two files are why deletion was declined.

---

## Earlier clusters — topic groupings, statuses not re-verified in this pass

Listed for navigation only. No supersession claim is made about documents not read during this
index's authoring; check each file's own header before treating it as live.

| Range | Topic |
|---|---|
| 01–03, 10, 11 | Outliner MVVM redesign — notice-diff de-risk, architecture, migration plan, 3.1.0 merge brief, styling inventory |
| 04–09, 12 | USD recomposition cost, Nanite pre-warm / DDC posture, content-revision stamp (07 → 08 rev pair), content-keyed memo scoping |
| 13–20 | Camera promotion & DCC import, camera console (input context stack, native tracking, panel, HUD, sensor schema, worklist, take mode) |

---

## Run-state ledgers

`.crew/RUN-STATE*.md` are orchestrator run ledgers, not design records. `RUN-STATE.md` currently
tracks the ADR 32 authoring run (complete; awaiting the lead's checklist ruling). They are working
notes and go stale — prefer the design documents above as the record.
