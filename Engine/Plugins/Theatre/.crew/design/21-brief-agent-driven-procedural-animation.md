# Brief: Agent-Driven Procedural Character Blocking (Theatre)

Status: Approved for architecture — produced via `/coding-crew:ideate`, 2026-08-17.

## Problem
Blocking a character's performance through a shot — walking it to specific points on cue, performing an action when it arrives — is currently manual keyframing. There's no way to author this at the level of intent ("be here by this time, then do this") and have the system solve the physical performance, review it, and commit it into the production pipeline.

## Goals
- Baseline: the pipeline works end-to-end — mark placement → pathfind → proxy rehearsal → human approval → retarget/bake onto the production character in USD.
- Validation target: reproduce the *intent* of an existing reference shot in bb3 (Kattappa walk-and-lift, shot0010) closely enough that a director would accept it as a substitute for the hand-authored take. This is a qualitative acceptance bar, not a frame-accurate match — motion-matched proxy output is not expected to reproduce bespoke keyframes exactly.

## Non-goals (explicitly out of v1)
- ARDY or any generative animation gap-filling — the dependency chain (research-grade model, SOMA skeleton with no existing UE retarget mapping, real-time-streaming interface that must be captured rather than called, on-prem deployment, unresolved commercial license) makes it its own initiative. v1 uses a curated, fixed action library instead; the gap-filler is built as a swappable interface so ARDY can slot in later.
- MetaHuman Animator's *engineering* integration beyond generic library ingestion — it's an offline, human-performed authoring technique for producing new library entries (batch/offline, not real-time, no agent involvement), not a runtime component.
- Live, drag-time reachability feedback while placing marks — deferred; v1 does a batch solve and, on failure, has the agent propose the closest reachable point that best preserves the mark's original intent (falling back to raw distance when intent can't be preserved) with an explained rationale.
- Quadrupeds / non-biped characters.
- Multi-character interaction, inter-character collision avoidance, group blocking.

## Users & key scenarios
- Primary user: director/animator authoring a shot in Theatre.
- Core flow: place marks with timing + action on a character → agent solves a path and rehearses it on a Manny proxy against the real scene geometry → human reviews and approves (or the agent flags/negotiates infeasible marks) → approved take is retargeted onto the production character's skeleton and baked into the existing USD skel-anim pipeline as an immutable take (edits create a new take, matching the existing camera-take versioning model).

## Constraints
- Bipeds only.
- Engine is UE 5.8.0 exactly — the minimum version for MetaHuman Animator, zero cushion against Epic changing that experimental feature.
- Pathfinding must run against the actual authored scene's collision geometry, not a stand-in.
- No manual per-asset settings exposed to end users (e.g., "mark this as ground") — classification must be automatic.
- ARDY, if adopted later, requires on-prem GPU hosting (repo exists, will be self-hosted).

## Key decisions & rationale
- **Batch solve-then-report, not live validation** (two-way door — cheap to upgrade later). Live reachability checking during mark placement requires an always-warm NavMesh and incremental cascading revalidation across a mark chain; that's a bigger bet than justified before NavMesh bake cost on a real production set is even known.
- **Silent exclusion of geometry without collision proxies** — Theatre is a filmmaking tool, not a simulator; visible clipping is a human-correctable authoring issue (move the prop for the shot), not a system failure to prevent.
- **No manual walkable/obstacle taxonomy** — standard Recast NavMesh generation classifies from raw collision geometry (slope/height), not scene-graph naming. Removes an assumed content-retrofit burden entirely.
- **Takes are immutable once solved; edits create a new take** — reuses the existing camera-take/version pattern rather than inventing new mutation semantics, and sidesteps the mark-chain cascading-invalidation problem entirely.
- **Speed plausibility gated through Metatron** (existing live project-style/continuity agent) — warn-and-allow on no data or explicit override; consistent with the project's existing human-in-the-loop pattern for agent-driven stage mutation.
- **ARDY and MetaHuman-Animator-authored content both feed the same proxy→retarget→bake pipeline** as the fixed library — no separate runtime path needed for either.

## Risks & open questions
- **Kill shot candidate:** NavMesh bake performance/behavior on a real, dense production set (bb3-scale, ~191 assets) is unvalidated — "it's worked before" was on a simpler test case. If bake cost is prohibitive, the whole pathfinding approach needs rework before anything else here matters.
- Coverage of purpose-built low-poly collision proxies across the existing asset library is unknown ("most," not "all") — gaps mean holes in obstacle avoidance, silently.
- Execution environment for the proxy rehearsal (non-PIE preview world vs. some other approach) is unresolved — Theatre's shell reportedly makes standard PIE costly; needs architect validation against the actual editor-init path before committing.
- ARDY's commercial license terms are unconfirmed even though it will be self-hosted — needs a legal/IP owner named before any future ARDY work starts, not after.
- "Closest reachable mark preserving intent" is a nontrivial reasoning problem (visibility/facing/functional purpose, not just distance) — scoping its actual solve complexity is architect/engineer work, not resolved here.
- Skeleton-mapping mechanism for proxy→production retarget still needs to be designed (UE's IK Rig/IK Retargeter is the obvious existing building block, unconfirmed whether it's sufficient here).

## Acceptance criteria
- End-to-end: a single biped character with a curated action library can be given marks + timing in a real authored scene, solved, rehearsed on the Manny proxy, approved, and baked as an immutable take onto the production character via USD, with correct skeleton retargeting.
- Infeasible marks are never silently dropped or silently succeeded — always either solved, or reported with an agent-proposed alternative and rationale.
- A director judges an agent-produced walk-and-lift sequence as an acceptable substitute for the bb3 Kattappa shot0010 reference.

## Suggested next step
Hand to `orchestrator` → `architect` for a system design. Disciplines clearly involved: Unreal (proxy world/rehearsal execution, NavMesh/collision, motion matching integration, IK retargeting), Python (USD skel-anim bake pipeline, Metatron/asset-library integration), and likely a dedicated pass on the pathfinding/mark-solving logic itself before implementation starts.

---

## Amendment — 2026-08-20 (pending ratification with ADR 30)

Appended, not edited into the body above. Sourced from `.crew/design/30-ADR-direct-recast-corridor-bake.md`,
which supersedes `23-ADR-navmesh-scoped-bake-strategy.md`.

**A1 — UX principle: the navigation layer is permanently invisible.** The filmmaker interacts only
with marks, characters, timing, and actions, plus one plain-language action to trigger a solve.
NavMesh, corridors, bounds, cell sizes, and agent parameters are never exposed in any UI — not behind
an "advanced" toggle, not as a debug view. The only visible output of a solve is each character's
solved path curve rendered in the viewport; the raw navmesh is never shown. Beyond being the right
product call, this means the product never depends on the `"show Navigation"` editor rendering path,
which was confirmed to be a no-op outside PIE everywhere in the engine.

**A2 — The kill-shot risk in §Risks has been resolved by pivoting away from it, not by measuring it.**
The risk as written ("NavMesh bake performance/behavior on a real, dense production set is
unvalidated") turned out to understate the problem: a live session found seven independent failure
modes in Epic's `UNavigationSystemV1`/`ANavigationData`/`ANavMeshBoundsVolume` wrapper, including a
non-reproducible one where identical inputs produced different outcomes across sessions. The
resolution is to bypass that wrapper entirely and drive Recast/Detour's own build pipeline directly,
scoped per character-hop corridor rather than per shot. See ADR 30.

**A3 — §Risks line 2 (collision-proxy coverage) is upgraded from an accepted silent gap to a reported
one. RATIFIED 2026-08-21.** ADR 30 D4: uncollided geometry is always reported per-component rather
than silently excluded, with a size-bounded conservative box obstacle for small props and an explicit
"missing collision" diagnostic for large environment meshes. This overturns and replaces the original
brief's "Silent exclusion of geometry without collision proxies" decision.

**A4 — New acceptance criterion implied by A1/A3, for consideration:** a solve that ran over a
corridor containing geometry it could not gather is reported as such, never as a clean success.

---

## Amendment — 2026-08-25 (lead rulings, ratified on the spot)

Appended, not edited into the body above. Sourced from
`.crew/design/33-ADR-bounded-aabb-nav-solve.md` forcing rulings FR1–FR3.

**A5 — Marks are bounded in separation by the shot. RATIFIED 2026-08-25.** Film shots run 3–5
seconds and characters begin within reasonable range of their marks; kilometre-scale hops are not a
v1 case. This retires the driving scenario ADR 30's corridor machinery was built for (ADR 30
D5–D9 deleted; see ADR 33) and supplies a hard geometric bound on nav-volume size: the volume can
never exceed `v_max × shot_duration` plus margin.

**A6 — Agent-proposed mark relocation is OUT of v1. RATIFIED 2026-08-25. This overturns two places
in the body above.** On an infeasible mark the system **reports the failure and stops** — it does not
propose a relocated point. The human resolves it by extending the mark's time, moving the mark, or
changing the set.

Specifically overturned:

- **§Non-goals, bullet 3** currently reads that v1 "on failure, has the agent propose the closest
  reachable point that best preserves the mark's original intent (falling back to raw distance when
  intent can't be preserved) with an explained rationale." The relocation half is withdrawn; the
  *rationale* half survives and is strengthened — the report must say why the mark is unreachable and
  which of the three human remedies apply.
- **§Acceptance criteria, bullet 2** currently reads "always either solved, or reported with an
  agent-proposed alternative and rationale." It now reads: **always either solved, or reported with a
  rationale naming the specific failure.** The no-silent-drop / no-silent-success invariant is
  unchanged and remains the load-bearing half of that criterion.
- **§Risks, final bullet** ("'closest reachable mark preserving intent' is a nontrivial reasoning
  problem... scoping its actual solve complexity is architect/engineer work") is **closed as moot**,
  not resolved. The problem is out of scope rather than solved.

`26-ADR-intent-preserving-mark-relocation-scope.md` is superseded in full by this ruling and carries
a banner to that effect. Its D3 ("full functional-purpose reasoning is out of v1") was already an
honest statement of a gap; that gap is now simply wider, and named.

---

## Amendment — 2026-08-27 (lead rulings, ratified on the spot)

Appended, not edited into the body above. Sourced from a live session review of the first solved
paths over bb3 `sq01`.

**A7 — The shot envelope extends to 10–15 seconds. RATIFIED 2026-08-27. This amends A5.**

A5 fixed the envelope at "film shots run 3–5 seconds." The lead's ruling widens it: **shots of 10–15
seconds in which characters walk around and talk are real production cases**, so a long hop is a
legitimate v1 target rather than a plumbing test. The specific pair that prompted this — an 8,919 cm
solve, 12× outside the 5,000 cm ceiling A5 implied — is accepted as a valid test case on those
grounds.

**What A5 said that still stands, unchanged:**

- The bound is still *supplied by the shot*, and the formula is unchanged: a nav volume can never
  exceed `v_max × shot_duration` plus margin. Only `duration` changes, and it roughly triples.
- Kilometre-scale hops remain out of v1.
- ADR 30 D5–D9 (the per-corridor chained-bake machinery) **stay dead.** A 3× envelope does not
  resurrect them: the bounded-AABB solve measured 0.163 s over a 4171 × 3016 × 772 cm box, so the
  approach A5 justified still holds at the wider envelope with room to spare. This is stated
  explicitly because "the envelope tripled" is exactly the kind of change a later reader would expect
  to reopen a superseded design, and it does not.

**Why this ruling matters beyond a number — it is what makes A8 affordable.** The budget available
for path naturalness is `(v_max × duration) − shortest_path_length`. At 3–5 seconds that budget is
near zero on any hop of interesting length, which would have made A8 undeliverable by construction.
At 10–15 seconds it is substantial. The lead's pushback was on exactly this point and it is correct.

**Two arithmetic consequences carried forward. Neither contradicts the ruling; both are things that
will otherwise be rediscovered as bugs.**

- **8,919 cm in 15 s is 5.9 m/s — a run, not a walk-and-talk.** A 15-second *walk* at ~1.4 m/s is
  ~2,100 cm; a jog is ~4,500 cm. The accepted pair therefore exercises the long-corridor and
  disconnected-island cases, which is real value, but it is **not** a walk-and-talk case. A
  walk-and-talk probe pair — roughly 1,500–2,500 cm, both marks on open navmesh, with the straight
  segment crossing a genuine obstacle — does not yet exist in the record and is the pair A8's work has
  to be tuned against. It is needed *in addition to* the 8,919 cm pair, not instead of it.
- **`Theatre.Nav.MaxHopDistanceCm = 5000` no longer follows from its own derivation.** It was
  `10 m/s × 5 s`. Under A7 the same derivation gives 15,000 cm, at which point the gate stops working
  as the fat-finger detector it earned its keep as — the 20,507 cm coordinate typo it would have
  caught is only 1.4× past 15,000. The honest fix is to derive the ceiling **per shot** from that
  shot's duration and locomotion mode, not from one global constant. Until marks carry a duration
  there is nothing to derive it from, so the cvar stays disabled (`-1`) per the standing ruling — but
  **do not restore a hard 5,000 in production without re-deriving it.** The gate and A8's naturalness
  budget share the same `v_max × duration` expression and must come from one number per shot, or the
  gate will pass hops the budget cannot afford.

**A8 — Solved paths must be plausible human paths, not shortest paths. Lead's ask, 2026-08-26;
recorded here as a v1 requirement.**

Two distinct defects, both observed on real solves and not to be conflated:

1. **Obstacle hugging.** `findStraightPath` string-pulls the polygon corridor into the shortest taut
   line, and a taut line around a convex obstacle lies *on* the navmesh boundary by construction. The
   boundary is already inset from the real obstacle by `rcErodeWalkableArea` (agent radius quantised
   to cells — 40 cm at radius 34 / cs 10), so the character grazes every obstacle at exactly one agent
   radius. Physically legal, visually wrong: people leave personal space.
2. **Long straight runs.** Humans rarely walk in long perfectly straight lines; a very long hop wants
   some low-frequency variation to read as a person rather than a path-follower.

**Two constraints on any solution to A8, both of which are requirements and not implementation
detail:**

- **The added length must be checked against the A7 budget.** A design that adds comfort margin or
  meander without measuring the result against `v_max × duration` produces a path the character
  cannot walk in the time available — silently wrong output, which is the failure class this
  initiative has repeatedly guarded against.
- **It must be deterministic.** Any variation must reproduce exactly between takes, or re-shoots
  break. Seed from stable identity — shot plus mark identity — never from wall-clock, call order, or
  frame number.

A8 does not reopen A6. Making a path *nicer* between two feasible marks is not relocating a mark; an
infeasible mark is still reported and never moved.

**A9 — Cold-gather cost is accepted as a non-blocker. RATIFIED 2026-08-27.** Render-geometry
substitution raised a cold gather from 0.15 s to 7.78 s on a 4.78 M-triangle source asset. The lead's
call: acceptable, not a concern at this stage, and the per-asset soup cache is **not** scoped.

**The residue, recorded because it changes what was ruled:** "initially" presumes the cost amortises
across a session, and amortisation is **unconfirmed** against the current build — the evidence is one
earlier 7.14 s-then-0.15 s pair, plus a short-circuit that skips the source read when no collision
triangle falls in the box, itself unverified. If it does *not* amortise, 7.78 s is not an initial cost
but a **per-probe** cost, which is a materially different thing to have accepted. Running the same
probe twice in one editor session, with no rebuild, settles it at zero cost.
