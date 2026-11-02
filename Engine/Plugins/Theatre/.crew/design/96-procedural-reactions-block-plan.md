# 96 - Procedural reactions: a "block" without a block clip (post-beta plan)

Status: PLAN, 2026-10-25. Nothing built. Written by the main agent at the lead's request ("write it up as a plan for post-beta"),
after the lead asked (verbatim): "can we use Unreal's Character Rig Tools also to drive achievable animations? for example, let's say
attacker is punching victim, we know the velocity, direction and time of punch landing; can we build a system where if the director
says block punch, and we don't have a block animation, we could raise our arms at the right time?"

Every decision below not quoted from the lead is MINE and two-way unless marked.

---

## 0. Summary (plain words)

Yes, at previz quality. The director adds a **block** beat to the defender, tied to the striker's strike. Theatre knows where the
striker's fist will be at every moment (from the clip and the striker's recording), picks an intercept point just in front of the
body part it aims at, and full-body IK brings the defender's forearms there just before contact, with a small lean away. The
striker's fist is stopped at the block and eased out of the strike. Both are recorded like any other take; nothing is emergent - the
director says who strikes, who blocks and when.

Two honest limits: the result is mechanical next to captured motion (no wind-up, no weight shift), and the pack has no standalone
strike clips (every attacker clip is a full takedown).

---

## 1. What exists (VERIFIED in this engine build, 2026-10-25)

| Piece | Where |
|---|---|
| Control Rig, IK Rig, Full Body IK plugins | `Engine/Plugins/Animation/ControlRig`, `.../IKRig`, `Engine/Plugins/Experimental/FullBodyIK` |
| A full-body IK rig for our mannequin | TheatreLocomotion `CR_UEFN_Mannequin_FullBodyIK`, `IK_UEFN_Mannequin` |
| Post-process anim blueprints that already run a Control Rig layer after the main graph | TheatreLocomotion `ABP_Manny_PostProcess`, `ABP_Quinn_PostProcess` (name table carries `AnimGraphNode_ControlRig`) |
| The striker's hand path, read from the clip | `TheatreFightProbe.cpp` (`ComponentSpaceAt`; on stand_B the attacker's hand_l is 22 cm from the victim's spine_03 at clip 1.03 s) |
| Hit times | the lead's catalogue `beat_clips.json` `pairs.takedown[].hits` (attacker-clip seconds, montage rate 1.2) |
| Both characters' recorded poses / feet / facing per step, a tie between two characters' beats, leaders-first Play / Record | doc 95 C1-C5 as built |

INFERRED, to verify in the spike: that a Control Rig / FBIK solve can be run in the bake's own step (editor world, fixed dt) and its
result recorded, the same way GASP's graph already runs there.

---

## 2. Data model (MINE)

- New beat kind **`react`** (`reactKind: block`, later `flinch` / `duck`), on the DEFENDER's mark, tied to a STRIKE: a striker beat
  that plays a clip with catalogue hits. Same three tie attributes as a takedown (`pair*` on the beat) - reuse, do not invent a store.
- **Who leads: the STRIKER** (reversed from takedowns, where the victim leads). The defender's block is computed against the striker's
  RECORDING, so the striker records first. The dependency edge orders it (`reactBeat`, like `pairBeat`).
- **Which hit:** `hit` index into the strike's `hits` (default 0 = the first). One block per hit.
- **The striker reacts too:** a blocked strike gets `blocked: true` on the striker's beat (written by the same edit that ties the
  block), so the striker's bake stops the fist and eases out (section 4). Never silent.
- Catalogue additions (lead's content call, section 7 Q2): optional `hits[].bone` (`hand_l` / `hand_r` / `foot_l` / ...) and
  `hits[].target` (`head` / `torso`). When absent, Theatre detects them: the striking bone = the end bone with the highest speed
  nearest the victim at the hit time; the target = the defender bone closest to it then.

Validity (plain sentence, take INVALID, never an edit block): no strike to tie to; the tie names a hit the strike does not have; the
defender cannot face the strike (> 100 deg off at the hit); the intercept is out of arm's reach (section 3).

---

## 3. The block (defender) - one pure planner, preview and bake share it

1. **Fist path.** Sample the striking bone of the striker's clip in its own frame (`ComponentSpaceAt`), transform by the striker's
   recorded feet + facing at its clip start (the record already stores them for takedowns). Result: world position of the fist at
   every step over [hit - 0.5 s, hit].
2. **Intercept point.** Along that path, the point 0.08 s (MY call, tunable) before contact, pulled back toward the striker so it sits
   ~8 cm in front of the target body part. Reach check: shoulder-to-intercept <= 0.9 x arm length, else INVALID with numbers.
3. **Arms.** Two goals for the forearms (the near forearm on the intercept, the far one guarding the target), solved with full-body
   IK on the defender's recorded pose: ramp in over 0.25 s ending at the intercept time (ease-in-out), hold through contact + 0.1 s,
   release over 0.3 s. Spine / head lean of up to 10 deg away from the strike direction over the same envelope.
4. **Where it runs (MINE, to confirm in the spike):** inside the defender's bake as a post-step on the sim pose before the recorder
   samples it - deterministic, recorded, no edit to the GASP anim blueprint. Fallback if the in-step solve misbehaves: the same IK
   applied to the recorded skeleton after the sim (pure, offline), at the cost of no physics interaction.
5. **Preview:** the card shows "blocks <striker>'s jab at 3.86 s" and an amber line when the reach check is tight.

## 4. The stopped strike (striker)

- Play the strike clip until the block time; from there a full-body IK goal holds the striking bone at the block point for 0.1 s,
  then the clip blends out over 0.25 s to the striker's idle (or the next beat). Hits after the blocked one do not play.
- MINE: the striker's root does not move during the hold (no recoil) in v1.
- Recording a block re-records the striker? No - the striker records FIRST with `blocked: true` (it knows the block time from its
  own clip's hit), the defender then blocks against that recording. One order, no loop.

## 5. Content reality (the kill shot)

The pack has **no standalone strike clips**: every attacker clip is a full takedown that ends with the victim down
(`Interactions/Takedowns/AM_M_relaxed_takedown_*_A`). Blocking its first punch contradicts the rest of the clip. Options:
- (a) **Truncate a takedown at its first hit** (catalogue flag `strikeOnly: true` per entry, or a beat field): cheap, ends abruptly -
  section 4's blend-out hides some of it.
- (b) **Standalone strike clips**: the Combat template's `AM_ComboAttack` / `AM_ChargedAttack` are the only ones in this engine; more
  needs content (purchase / capture / retarget).
Recommendation: (a) for the spike and v1; (b) is the lead's content call.

## 6. Spike (1 day, after the beta)

Goal: answer the two questions paper cannot - does an IK block read believably, and does the held fist look acceptable.
- Setup: cor sc_02 sh003; paler_1 defends, trailer_1 strikes with the front entry ("Right jab and left hook"), truncated at hit 0.
- Build only: the fist-path sampler + intercept planner (pure, tested), the striker hold + blend-out, the defender's in-bake FBIK
  post-step. Console-authored (no tray UI).
- Measure and log: fist-to-forearm distance at contact (target < 5 cm), reach margin, the IK solve's effect on feet (must not slide
  > 1 cm), determinism across two Records (0.5 cm / 1 deg, the takedown gate). GenAnim gate a0384c7a unchanged.
- The lead judges it on screen. Go / no-go for the full slice plan below.

## 7. Questions for the lead (each with MY recommendation)

- **Q1. Quality bar:** previz only (mechanical is acceptable)? Recommend yes; a final-quality block needs captured motion.
- **Q2. Strike content:** truncate takedowns at the first hit for now (5a), or source standalone strikes (5b)? Recommend 5a now, 5b
  when fights grow beyond takedowns.
- **Q3. Beyond block:** flinch / duck / stagger reactions use the same planner (a target and an envelope). In scope for v1, or block
  only? Recommend block only, then flinch.

**Resolved 2026-10-25 (lead, verbatim): "agree with all three recommendations"** - Q1 previz quality is the bar (mechanical is
acceptable); Q2 truncate takedowns at their first hit for now (5a), standalone strikes later; Q3 block only in v1, flinch next.

## 8. Slices (if the spike is a go)

| # | Slice | Size |
|---|---|---|
| R1 | theatre_py: `react` kind, tie, `blocked` on the strike, validity codes, `reactBeat` edge, agent tools + proposal mirrors, `list_pair_catalogue` shows hit bones | 0.5 d |
| R2 | C++ pure: fist path, intercept, reach, envelope; bone / target detection | 0.5 d |
| R3 | Striker bake: truncate at the hit, hold, blend-out; record fields | 0.5 d |
| R4 | Defender bake: in-step FBIK post-step, recorded; determinism gate | 1 d |
| R5 | Tray + Cast view: "Block..." on a defender card (lists strikes tied to it), card lines, tie chip `trailer_1 → paler_1 · block` | 0.5 d |
| R6 | Agent skill: "B blocks A's punch" recipe | 0.25 d |

About 3.25 agent-days, about 2 days elapsed with two agents (R1 + R2 in parallel, then R3 -> R4, R5 alongside R4).

## 9. Risks

| # | Risk | Answer |
|---|---|---|
| K1 | Mechanical look | Previz bar (Q1); the envelope is tunable; captured blocks later swap in through the same tie |
| K2 | Arms clip through the body or each other | FBIK with the rig's limits; the reach check refuses out-of-reach intercepts |
| K3 | Feet slide when the IK pulls the upper body | Pin the feet as IK goals; measured in the spike (< 1 cm) |
| K4 | In-step solve not deterministic | Fall back to the offline post-solve on the recorded skeleton (3.4) |
| K5 | The striker's truncated clip reads abrupt | Hold + 0.25 s blend-out; standalone strikes later (5b) |
