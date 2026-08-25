# ADR — Skeleton Retarget Mechanism & Layer Placement of Retargeted Takes

> ## ⚠ SUPERSEDED — HISTORICAL RECORD ONLY. DO NOT BUILD AGAINST THIS DOCUMENT.
>
> **Superseded in full by** `28-ADR-skeleton-retarget-and-layer-placement-rev2-bone-map-fk-transfer.md`,
> whose D3 was in turn superseded by `29-ADR-two-bone-ik-end-effector-correction.md`.
>
> **D2 (layer placement) is the one decision that survives** — retargeted output lands in `lay` as a
> payload-only `over "Animation"`, master keeps the static binding, `scene_clips` never carries skel
> content. ADR 28 inherits D2 verbatim rather than restating it, so **D2 is still live and still
> authoritative through that inheritance.** Do not read "superseded" as "D2 is open."
>
> **Retained deliberately.** This document holds the verification that Theatre characters have no
> stable `.uasset` attachment point — skeletal meshes arrive via `GetGeneratedComponent` and are
> reallocated on every stage recomposition. That is the *reason* UE's IK Rig / IK Retargeter is
> unusable here, and the reason the bone-map JSON approach exists at all. Deleting it would strip the
> justification from a decision the whole retarget pipeline is built on.
>
> Its two open items (IKRig plugin allowlist membership; `FIKRetargetProcessor` execution-path
> reachability) are **moot**, closed by ADR 28's Verification section.

**Status:** SUPERSEDED (was: Proposed — awaiting lead ratification). **One-way-ish door** on the layer-placement half
(D2 — touches Theatre's hard skel-binding split, "do not remix" per CLAUDE.md); the execution-path
half (D3) is explicitly named as unresolved and gated on a build spike, not ratified as fact here.
**Companion doc:** `.crew/design/22-architecture-agent-driven-procedural-animation.md` §5.
**Context version:** UE 5.8.0 exact, this checkout. `Engine\Plugins\Animation\IKRig` read directly
this session by `unreal-engineer`; Theatre's skel-binding convention read from
`C:\dev\python\theatre_py\python\{stagelib\bind_skel_topology_to_master.py,animlib\load_skel_anim_to_layer.py,animlib\{create_anim_take,next_take_version,activate_take}.py}`.

---

## Context

The brief names UE's IK Rig/IK Retargeter as "the obvious existing building block, unconfirmed
whether it's sufficient." Separately, Theatre has a **hard, already-ratified rule** (CLAUDE.md,
"do not remix") for where skel content lives: `master` owns static binding
(`rel skel:animationSource` + `def SkelAnimation "Animation"` with `joints`/`scales`, authored by
`stagelib.bind_skel_topology_to_master`); `lay` is payload-only (`over "Animation" (prepend payload
= @cache@</Animation>)`, authored by `animlib.load_skel_anim_to_layer`); `scene_clips` never carries
skel content. This feature produces *new* animation data for the *production* character, driven by a
*solved proxy take* — where that data lands, and how the proxy-to-production skeleton mapping
actually executes, both needed a real answer grounded in this repo's shipped code, not an assumption.

**IK Rig/Retargeter sufficiency — verified against this checkout's actual plugin structure** (not
the brief's guessed "separate retargeter plugin" — it's one plugin, `IKRig`, split into runtime
`IKRig` + `IKRigEditor` + `IKRigUAF` modules):

- `FIKRetargetProcessor::RunRetargeter` (`IKRig/Public/Retargeter/IKRetargetProcessor.h:406,413`) is
  the runtime retarget math, consumed today by the shipped `AnimNode_RetargetPoseFromMesh` anim-graph
  node.
- `UIKRetargeterController` (`IKRigEditor/Public/RetargetEditor/IKRetargeterController.h:38-41`) is
  `BlueprintType`/`BlueprintCallable`, and is **proven Python-reachable by a shipped engine example**:
  `Engine\Plugins\Animation\IKRig\Content\Python\ik_rig_asset_query.py`.
- `UIKRigDefinition` (per-skeleton: bones, goals, solver stack, retarget chains) and `UIKRetargeter`
  (source↔target chain mapping + retarget poses) are ordinary `UObject` assets — pre-authorable once
  per character pair (Manny ↔ this production character), not requiring live interaction per solve.
- **Named limitation, not a blocker:** `UIKRetargeterController` lives in the editor-only `IKRigEditor`
  module — irrelevant here since Theatre.exe is `TargetType.Editor` end to end, but confirms this
  cannot run in a packaged/shipping build (not a Theatre concern).
- **Two genuinely unresolved items, named rather than guessed at:**
  1. Whether `IKRig`'s `.uplugin` is actually compiled into Theatre.exe's explicit `EnablePlugins`
     allowlist (`TheatreEditor.Target.cs:65-183`) — not verified this session.
  2. Whether running `FIKRetargetProcessor::RunRetargeter` is reachable *outside* the anim-graph node,
     or whether retargeting must be executed by ticking an AnimBP containing
     `AnimNode_RetargetPoseFromMesh` and capturing its output per frame — not verified this session
     (the spike confirmed asset *authoring* is Python-reachable; it did not confirm the *execution*
     path's callable surface).

---

## Decision

**D1. IK Retargeter is sufficient for this use case.** Verdict: **CONFIRMED**, with items 1–2 above
carried forward as named pre-implementation spikes (§ "Open items," not silently assumed resolved).
No alternative retarget mechanism is proposed — nothing else in the engine is a better fit for
biped-to-biped skeleton retargeting, and the sufficiency gaps found are execution-path plumbing
questions, not capability gaps.

**D2. Retargeted output is authored as an ordinary animation take — no new layer-authoring pattern.**
- The **scratch, proxy-space (Manny rig) pose track — captured during rehearsal, before retarget —
  is never sublayered into `master`, `lay`, or `scene_clips`.** It exists only as in-session/scratch
  data (an in-memory array or a throwaway temp file) until retarget produces production-skeleton
  data. This is non-negotiable given Theatre's zero-tolerance skel-binding split — a stray Manny-rig
  skeleton reference in any composed layer would be exactly the kind of remix CLAUDE.md forbids.
- **After retarget, the output is just another take.** `master` is untouched — the production
  character's static binding already exists from `stagelib.bind_skel_topology_to_master` (authored
  when the character was originally added via `primlib.add_asset`; this feature adds no new master
  authoring). `lay` receives the new take through the **existing, unmodified** pipeline:
  `animlib.create_anim_take` → `animlib.load_skel_anim_to_layer` (payload-only, no `rel`/`def`) →
  `animlib.activate_take` (sublayer at index 0, save, `flatten_stage_for_clip`). `scene_clips` stays
  untouched, as always.
- **Immutability/versioning falls out for free.** `animlib.next_take_version`'s `take_vNNN` folder
  scheme and `activate_take`'s "swap the active sublayer" semantics already implement exactly
  "immutable once solved, edits create a new take" — a re-solve after approval is simply a new
  `take_vNNN` and a new `activate_take` call. No new versioning concept needed, satisfying the
  brief's closed decision (mirrors the camera-take pattern) without new mechanism.

**D3. Joint-order correctness is a hard, checked requirement, not an assumption.** The new
`UTheatreStatics::WriteSkelAnimCache` C++ helper (modeled on `UTheatreWaypointTake::WriteToUsd`'s
existing `UsdSkelAnimation`-authoring code, `TheatreWaypointTake.cpp:458-525`, retargeted to emit a
standalone cache file rather than inline take data) **must** read back the `joints` token array
already authored in `master` by `bind_skel_topology_to_master` (the same lookup
`animlib._resolve_skel_anim_leaf`/`_read_cached_skel_leaf` already perform) and emit
translations/rotations/scales in that exact order. This is called out explicitly because a silent
joint-order mismatch would be exactly the kind of plausible-looking-but-wrong output the
over-engineering-guard exists to catch — the mitigation here is structural (read-back-and-match),
not a code-review reminder.

### Why one-way(-ish)

D2 touches Theatre's already-ratified, hard skel-binding split. Getting it wrong (e.g., authoring
retarget output as a new `def SkelAnimation` in `lay`, or leaking scratch proxy-rig data into a
composed layer) would violate a rule other systems (value-clip manifest filtering, master/lay/clip
composition) depend on being absolute. Reversing a wrong choice here means touching every already-
authored take produced under it, not a config flip — hence one-way-ish. D3's open items are
explicitly **not** ratified as fact; they're named prerequisites, kept out of the one-way
classification because they're pure implementation-path questions with no schema commitment either
way.

### Rejected alternatives

- **Author retarget output directly as new master-layer skel content** (bypassing the existing
  `lay`-payload pipeline). Rejected: violates the hard "master = static binding only, lay = payload
  only" split for no benefit — the existing pipeline already does exactly what's needed.
- **A bespoke retarget-output versioning scheme** (separate from `take_vNNN`/`activate_take`).
  Rejected: reinvents a solved problem; the existing camera-take/anim-take versioning precedent the
  brief explicitly asks to reuse already covers this exactly.
- **Guessing the `FIKRetargetProcessor` execution path** (asserting either "direct C++ call" or
  "must go through an AnimBP node" as settled fact) to avoid leaving an open item. Rejected under
  hard-tier discipline: the spike confirmed asset authoring, not execution-path reachability;
  presenting a guess as verified would be exactly the plausible-but-wrong failure mode this process
  exists to prevent. Named as an open pre-implementation spike instead (main design doc §7 item 4),
  with a stated *recommended default* (AnimBP-node capture, reusing `FWaypointCaptureWorker`'s
  existing per-frame bone-transform capture pattern) that is explicitly not yet build-verified.

---

## Consequences

- **Positive:** zero new USD-authoring mechanism — 100% reuse of `animlib`'s existing take pipeline;
  immutability/versioning is free; the skel-binding split is preserved exactly as ratified; IK
  Retargeter's asset-authoring side is proven scriptable by a real shipped engine example, not
  assumed.
- **Negative / accepted:** two real open items (`IKRig` plugin inclusion in Theatre.exe;
  `FIKRetargetProcessor` execution-path reachability) must be closed by a build spike before
  `WriteSkelAnimCache`'s exact input contract is finalized — this ADR ratifies the *strategy*, not a
  fully-proven implementation path.
- **Deferred:** if the AnimBP-node capture approach (the recommended default) turns out to be
  infeasible or too costly per-frame, a direct `FIKRetargetProcessor::RunRetargeter` C++ call against
  a recorded pose array is the fallback — not designed here, named as the next thing to try if the
  default fails its spike.

---

## Ratification checklist for the lead

1. **D1 accepted?** IK Retargeter is sufficient; the two named gaps are pre-implementation spikes,
   not blockers to committing to this mechanism.
2. **D2 accepted?** Scratch proxy-space pose track never composed into master/lay/clip; retarget
   output lands as an ordinary take through the existing, unmodified `animlib` pipeline; master
   untouched.
3. **D3 accepted?** Joint-order read-back-and-match against master's authored `joints` array is a
   hard requirement on `WriteSkelAnimCache`, not left to convention.
4. **Open items acknowledged** as required pre-implementation confirmations (IKRig plugin inclusion;
   retarget execution path) before `WriteSkelAnimCache`'s contract is frozen?

> **Ratification record:** _pending._

---

## Amendment (ADR 32, 2026-08-24)

**The proxy rig this ADR calls "Manny" is formally `UEFN_Mannequin`** — `SK_UEFN_Mannequin` /
`SKM_UEFN_Mannequin`, from the Game Animation Sample
(`C:\Unreal Projects\GameAnimationSample\Content\Characters\UEFN_Mannequin\Meshes\`) — per ADR 32 D1.

**Record the nature of the gap accurately.** This ADR **never listed the proxy skeleton's identity as
an open item.** Its two open items were (a) whether `IKRig`'s `.uplugin` is in `Theatre.exe`'s
`EnablePlugins` allowlist and (b) whether `FIKRetargetProcessor::RunRetargeter` is reachable outside
the anim-graph node — both declared moot by ADR 28's Verification section when it dropped the IK
Retargeter entirely. The skeleton's identity was therefore an **unstated assumption**, now closed for
the first time by ADR 32 — not a tracked gap that has been answered. Do not restate it as the latter.

**"Manny" is a misleading nickname in this context.** GAS also ships an actual `SK_Mannequin` (the
UE5_Mannequins skeleton shared by Manny and Quinn), plus `SK_UE4_Mannequin`. Neither is the choice.
The Motion Matching data the proxy exists to drive — ~150 `PSD_*` PoseSearchDatabase assets and the
~2.73 GB source animation library behind them — is authored against `UEFN_Mannequin`. Anyone reading
this ADR and reaching for the asset that matches the nickname would pick the wrong skeleton.

**D2 is unaffected.** The layer-placement decision does not depend on which skeleton the proxy uses:
the scratch proxy-space pose track still never enters `master`, `lay` or `scene_clips`, and retarget
output still lands as an ordinary take through the existing, unmodified `animlib` pipeline.

**Open item (a) is doubly moot.** Beyond ADR 28 dropping the IK Retargeter, `IKRig.uplugin` is in any
case `"EnabledByDefault": true`, so the allowlist question never had a negative answer available.

**Mechanism remains superseded by ADR 28**, which is itself still `Proposed`, and which ADR 32 D9
proposes to amend further (rest-basis alignment; capture space). See
`32-ADR-proxy-skeleton-gas-scope-and-driving-mechanism.md`.
