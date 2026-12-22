# 107 - Character performance beats in choreoGRAPH (UAT requests) + the Lyra track (PLAN, not built)

Status: PLAN, 2026-11-04 evening. Nothing built. Main agent. Supersedes nothing; extends doc 95 (paired beats) and the gen63
character track (C1 perform/pose, C4 Lyra conversion, C5 rifle layer, C6 extras - deferred 2026-11-03).

## 0. The UAT list (lead, 2026-11-04, verbatim)
Hand and arm gestures (raise a hand, clench a fist, other gestures) / looking up and down / standing up and sitting down /
shoving and falling / slow walking / head turning side to side / pushing / turning around the subject / sliding (lead: "a character
slides back after being hit, comic-book style") / single-leg kick and single punch (lead: "only a kick and only a punch").
Lead: "this has to build with the lyra thing".

## 1. What the content actually has (TheatreLocomotion, inventoried 2026-11-04)
| Need | On disk | Verdict |
|---|---|---|
| Sit / stand | `Interactions/M_interaction_bench_*` (into from F, L/R 090, BL, BR, L/R foot; idle loop; montages), `BP_SmartBench`, `CHT_SmartObject_BenchAnim` | **Bench only.** Chair / ground / car seat: no clips. |
| Shove + fall | `AM_M_relaxed_ragdoll_shove_stand_{F,B,L,R}_{A,V}` (paired, ragdoll ending), `AM_M_ragdoll_getup_*` | **Yes** - same shape as the takedowns doc 95 already bakes. |
| Head turn / look | `BS_Neutral_AO_Stand` + `M_Neutral_AO_Stand_X*_Y*` (aim offset, yaw x pitch), `M_Relaxed_Stand_Pose_Head_Turn_{L,R,Base}`, `BS_Relaxed_Lean_Head`, `HeadMovementIK_Proc_CtrlRig` | **Yes, procedurally** (aim offset / head IK), no clips needed. |
| Slow walk | `M_Relaxed_Walk_Loop_*` (165 cm/s) vs Neutral walk 200 | **Partly**: Relaxed walk is ~18% slower. Slower than that has no clips (motion matching would shuffle). |
| "Sliding" | `Slide/M_Relaxed_Slide_*` = a run-into-slide (baseball slide) | **Not what UAT means.** Knock-back slide = no clip; build as a procedural root slide over a hit reaction. |
| Hit reactions | only the shove / takedown victim halves | **No standalone hit-react.** |
| Single punch / kick | none here; Combat template has `AM_ComboAttack` / `AM_ChargedAttack` (punch combos) per CLAUDE.md | **Punch: maybe (cut one from the combo). Kick: none.** |
| Gestures (raise hand, fist, wave, point) | none | **None.** |
| Lyra | not on disk | Lyra has rifle / pistol locomotion, aim offsets, hit reacts, deaths, weapon melee bash, a few emotes. **No kicks, punches or hand gestures.** |

## 2. Architecture - seven primitives cover the whole list
Every request maps onto a small set of beat mechanisms; content (clips) plugs into catalogues, never into code.

| # | Primitive | Covers | Notes |
|---|---|---|---|
| P0 | **Clip pipeline**: retarget UE5 Manny -> UEFN (new RTG; TheatreLocomotion only has UEFN->UE5), import, catalogue entry (`beat_clips.json` / pairs) | Lyra, Combat-template punches, any external pack, generated motion | = old C4, generalised. Every content-gated item below depends on it. |
| P1 | **Perform beat**: play a catalogued full-body clip at a mark (root motion honoured, blend in/out, warp to the mark) | stand up / sit down (bench), single punch, single kick, standing gestures | = old C1. Deterministic, bakeable like lookAround. |
| P2 | **Upper-body layer**: a clip on the spine-up over locomotion (per-bone mask) for a time window | gestures while walking, rifle hold/aim (C5) | One mechanism for gestures AND the Lyra rifle. |
| P3 | **Look beat**: procedural head / gaze aim at a target, a point or a direction sequence (aim offset + head IK), recorded into the take | look up / down, head turning side to side, look at the subject | Today `lookAt` is a kind but not bakeable; this makes it bake. |
| P4 | **Paired beat** (exists, doc 95: takedowns) extended | shove (+ fall, + optional get-up), punch -> hit, kick -> hit | Victim leads, attacker tied; catalogue entries per pair. |
| P5 | **Knock-back**: victim root driven kinematically along the hit direction (speed from the hit, friction decel, follows ground, stops at obstacles/navmesh edge) over a hit-react (or stagger) clip | "slides back after being hit" | Procedural so it is directable (distance, direction); needs a hit-react clip (Lyra has some). |
| P6 | **Gait / path options** | slow walk (Relaxed style per leg), turning around the subject (orbit arc around a target, keep distance, optionally keep facing it) | Slow walk = the director's per-leg "Relaxed" (lead 2026-10-23: Neutral until the director says Relaxed). Orbit builds on doc 103 (turn on arrival). |

## 3. Phasing
**Phase A - no new content (start now, after Friday):**
1. P3 look beat (head turn L/R, look up/down, look at subject) - 3 d.
2. P4 shove + fall (+ get-up) - reuse takedown machinery, 4 catalogue entries - 2 d.
3. P1 perform beat + sit/stand on a bench (bench clips, motion-warped into the seat) - 5-6 d (P1 is the bulk; it is reused by everything in phase C).
4. P6 slow walk (Relaxed per leg) + orbit around a subject - 3 d.
**Phase B - pipeline + Lyra (needs the Lyra download):**
5. P0 retarget pipeline (UE5 -> UEFN RTG, batch, catalogue) - 2-3 d.
6. P2 upper-body layer - 3-4 d; then C5 rifle hold / aim / fire on it - 5-7 d; C6 extras - 4-6 d.
**Phase C - content-gated:**
7. Single punch (cut from Combat combo or Lyra/external) + single kick (external) as P1 clips AND as P4 pair attackers - 2 d once clips exist.
8. P5 knock-back slide + hit reacts (Lyra has hit reacts) - 3-4 d.
9. Gestures (raise hand, fist, point, wave) as P1 (standing) and P2 (while walking) - 1 d per batch once clips exist.
10. "Pushing" - if an object (cart, door): props-in-hand (doc 99) + prop follows the hands - 3 d; if a person, it is the shove (2).

Rough total: phase A ~2.5 weeks of work, phase B ~2.5-3 weeks, phase C ~1.5 weeks + content lead time. Calendar adds the lead's
verification overhead (30% in the gen63 sheet).

## 4. Content sources for the gaps (lead to choose)
- Gestures, kick, single punch, hit reacts: (a) Lyra (hit reacts only), (b) Epic Combat template punches, (c) Fab / marketplace
  packs (retargeted through P0), (d) mocap, (e) generated motion (NVIDIA ARDY-style text-to-motion, see memory reference) -
  fastest for one-off gestures, quality unproven on this rig.

## 5. Open questions for the lead
1. "Pushing": a person (= shove) or an object (cart, door, car)?
2. "Turning around the subject": walk around them (orbit, keep facing them), or turn in place to face them?
3. Content source for gestures / kick / punch / hit reacts (section 4), and who owns getting Lyra on disk.
4. Sit/stand: bench only for now, or are chairs / ground / car seats needed (no clips for those)?
5. Slow walk: is Relaxed (~165 cm/s) slow enough, or is a genuinely slow walk (~100 cm/s) needed (needs clips)?

## 6. Lead answers 2026-11-04 (verbatim) + consequences
1. Pushing: "they mean a shove for now" -> folded into P4 shove; no object pushing.
2. Turning around the subject: "this we already iterated on, walking around some dude" -> DONE (doc 103: pre-shot START + turn on
   arrival). Dropped from this plan. (The remaining foot slide while turning on arrival is the ABP-strafe item, not new scope.)
3. Content: "i'll try and get a fab pack. i'll also add the lyra stuff" -> lead owns Lyra on disk + one Fab pack (kick, punch,
   hit reacts, gestures). P0 retargets both.
4. Sit/stand: "bench only is acceptable".
5. Slow walk: Relaxed (~165 cm/s) "is fine" -> P6 slow walk = per-leg Relaxed style, no new clips.
6. Addendum: "for the hand gestures, would it be possible to generate those procedurally, using tricks like IK rigs, etc? the
   balling up into a fist can also be triggered via animbps." -> YES for a core set (section 7); moves gestures into phase A.

## 7. Procedural gestures (P7, main agent's design - phase A)
- One `gesture` beat kind, parametric, evaluated in the character ABP as a post-locomotion layer (Control Rig: two-bone / FBIK arm
  IK + finger curls), driven per frame by the beat's parameters through anim-instance variables, blended in / out with eased
  weights. The Route bake records the skeleton every step, so the procedural layer bakes like everything else (deterministic:
  pure function of beat time + parameters).
- Hand pose: per-finger curl values (0 open .. 1 closed) per hand - fist = all 1, point = index 0 / rest 1, open palm = all 0 with
  slight spread. Authored once as numbers, not clips.
- Arm: IK target in the character's frame (or a world target / another character for "point at"), elbow pole, shoulder + upper
  spine follow (~20-30%) so it does not read as a robot arm; eased in / held / eased out; optional overshoot.
- Set v1: fist (L / R / both), raise hand (L / R, height), point at (target), wave (oscillating wrist / forearm target), stop / palm
  out. Anything with weight shift or acting (shrug, facepalm, arms crossed) stays clip-based (Fab pack via P1 / P2).
- Works standing AND while walking (it is a layer over locomotion; mask spine-up). Clips from the Fab pack later plug into the same
  beat kind as alternative `variant`s.
- Risks: self-intersection (hand into torso / face) - targets clamped to a reach envelope around the body; looks stiff without
  secondary motion - shoulder / spine follow + easing; ABP is lead-owned content - the main agent writes the Control Rig + ABP
  graph changes, lead verifies visually.
- Estimate: 4-5 d (Control Rig + ABP layer + beat kind + bake + tray card).

## 8. Revised phasing
A (no new content): P3 look beat; P4 shove + fall; P1 perform beat + bench sit/stand; P6 slow walk (Relaxed per leg); **P7
procedural gestures** - ~3.5 weeks. B (Lyra + Fab on disk): P0 pipeline; P2 upper-body layer -> rifle hold / aim / fire; extras.
C: punch / kick (Fab) as P1 + P4 attackers; P5 knock-back slide over Lyra / Fab hit reacts; clip gestures as P7 variants.

## 9. CORRECTED ESTIMATES (lead challenge 2026-11-04: "how the hell is A 3.5 weeks of work") - supersedes sections 3 and 8 numbers
My 3.5 weeks priced a generic perform-beat framework from scratch, treated shove as new work and padded each item. Wrong:
- Shove + fall: the TAKEDOWN machinery already models it (lead: "the shove fall part is already modelled kind of in the takedown
  part") - victim leads, attacker tied, clip-pair-derived attacker spot, ragdoll ending, get-up. Work = 4 shove entries in
  beat_clips.json "pairs" (+ contact timing) -> **hours**.
- Bench sit / stand: montage spike done (TheatreMontageSpike.cpp: bench into while walking, seat-point fix, pose-vs-clip); the bake
  only refuses sitOn / standUp because "places are not resolved for bakes yet" -> resolve the seat from the bench prim -> **~0.5 d**.
  (Lead: shove/fall + sit/stand = 1 day max.)
- Slow walk: per-leg Relaxed -> **~0.5 d** (risk: gait style is one global CVar today; per-character style may need an ABP input).
- Look beat: drive the existing head aim offset from a beat + record -> **1-1.5 d** (risk: whether the ABP exposes it).
- Procedural gestures: **4-5 d**.
**Phase A total ~7 working days** (+ lead verification).
