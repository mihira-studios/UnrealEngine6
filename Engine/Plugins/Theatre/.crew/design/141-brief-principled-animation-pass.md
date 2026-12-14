# Brief: Principled Animation Pass (POA) — classical-principles animation on top of Kimodo blocking

Status: ideation converged 2026-12-11 (lead + main agent, /coding-crew:ideate). Not designed, not built.
Revised the same day after the lead's final rulings (no studio animation data; output = baked joints).

## Problem
The studio's animated features need animation that follows the classical principles of animation (POA):
timing, spacing, arcs, anticipation, follow-through/overlap, squash & stretch, exaggeration, secondary
action, staging. The studio rigs support this (stretch/squash, overshoot, extra bend joints in the bound
skeleton). The motion sources don't: choreoGRAPH and the planned UE -> Kimodo integration are both trained
on mocap, so they produce mocap-looking motion. Any off-the-shelf generative model has the same problem:
lots of mocap data, almost none built on the principles.

**Data reality:** two current shows, no past shows we have legal rights to, low hundreds of blocking ->
final versions, ~100 corrected clips a month. Animator time is NOT available. **The lead has ruled that
studio animation data (archive, version pairs, corrected clips) will NOT be used.** The system learns by
itself, judged by its automatic checks and the leads' A/B picks, with Kimodo as the real-world reference.
"Complete tosh for the first N tries is fine, as long as it visibly improves" (lead). Legal has cleared
training on modified Kimodo output.

## Goals
- Turn Kimodo blocking into animation that follows the principles, and deliver it as **baked joint
  animation on the bound skeleton** (bend joints included). Maya / Blender take it in as a reference for
  pose corrections on the actual rigs.
- Learn the studio's taste (how much of each principle, in which context) from the leads' A/B picks only.
- Measurable improvement over iterations, judged by the leads, not just by rising check scores.
- Something animators can use even if the learned part never pays off.

## Non-goals (v1)
- Using studio animation data of any kind (lead ruling).
- Exporting deformers or vertex caches. The output is baked joints only.
- **Moving joint motion onto rig controls** so animators can layer edits on top. The studio's animators
  already have tooling for this (lead: "something they have, and we don't worry about"). We ship baked
  joints; how animators use them (layered or as onion skin) is up to them.
- A neural generator trained from scratch in v1 (it is phase 2; see decisions).
- Final-quality animation. v1 is a starting point for an animator.
- Any increase in lead time beyond about 1 h/week per lead.
- One model per show. ONE model, with a style label as an input; split it up later only if needed.

## Users & key scenarios
- **Layout / choreoGRAPH users:** take Kimodo or choreoGRAPH blocking -> run the POA pass -> get a baked
  joint take that follows the principles.
- **Animators:** import the baked joints into Maya / Blender next to the real rig, as a reference or onion
  skin, and pose the real rig to it.
- **Animation leads (2):** a daily 10–15 min A/B review: two playblasts, pick one, optional single tag
  (timing / pose / overlap / too much). No written notes.
- **Dev team:** defect gate only (pops, intersections, foot sliding, broken arcs). No taste calls.

## Constraints
- Generation in UE on a **UE Control Rig** that rebuilds the studio standard rig's controls (lead), used as
  the working space. The **deliverable is baked bound-skeleton joints**, not Control Rig values.
- Studio rigs are standard across characters. Bend joints are part of the bound skeleton (lead), so baked
  joints carry the bends.
- Expert budget fixed at about 2 leads x 1 h/week. Producers won't approve more.
- No studio animation data enters training.
- Kimodo provides what happens, where, contacts and balance. It does NOT own timing or how far a pose goes.

## Key decisions & rationale
1. **The architecture is a translation pass, not generation from scratch** (two-way door). Kimodo blocking
   goes in; out comes joint animation that follows the principles: choose key poses -> push the poses ->
   retime -> in-between with spacing, overlap, squash and stretch.
2. **The pass may re-choose and re-time key poses** (two-way door). Keeping Kimodo's timing keeps mocap
   timing.
3. **What Kimodo controls** (two-way door, but must be stated): Kimodo constrains contacts, balance, the
   root path and what happens. Timing and how far a pose goes are exempt. Penalising every departure from
   Kimodo would pull the output back to mocap and cancel the principle checks out.
4. **v1 build order** (two-way door):
   a. A **procedural generator** with settings for each principle, working on the Control Rig and baking to
      joints.
   b. **Measurable critics** for each principle: arc smoothness, ease profiles, anticipation before speed
      peaks, overlap/lag down each chain, volume kept under squash, how clearly the silhouette reads from the
      shot camera (staging; needs the camera and the cast as input).
   c. An **overnight search** over the generator's settings, scored by the critics plus the Kimodo
      constraints from decision 3 (the "self-learned" part).
   d. A **taste model** trained on the leads' A/B picks: how much of each principle is right. The critics
      alone WILL be gamed (every principle turned up to maximum). The picks are the only thing that tells
      rising scores apart from better animation, so they are not optional (lead confirmed: they stay).
5. **Phase 2: a joint generator** (lead's idea, accepted). A neural model that generates bound-skeleton
   joint animation directly, trained on the tuned pass's own baked output, which is cleaner because v1
   already outputs joints. Its quality is capped at the pass it learns from, and everyone should know that
   up front. Training on its own output is legitimate here because that output carries learned taste
   rather than just repeating the modification code.
6. **Feedback cadence:** same weekly budget, split into 5 short daily sessions. Pairs are chosen where the
   taste model is least sure. Daily for the first 6–8 weeks, then twice a week to check for drift, and daily
   again while a new show's style is added.
7. **Style is an input label from day one** (one-way door). Every comparison and every generated take is
   labelled with its show / style.
8. **Staging is in scope** (lead), so the shot camera and other cast members are model inputs. Theatre
   stores camera takes and cast positions per shot in USD.
9. **Output = baked bound-skeleton joints** (lead; one-way door for the pass's outward contract). No
   deformers, no vertex caches.

## Risks & open questions
- **Kill shot: the two leads disagree.** If their A/B picks don't agree reliably, the only judge of real
  improvement is noise. Test in week 1: 50 pairs to both leads, measure how often they agree.
- **The critics get gamed / "improvement" is illusory.** Check scores will rise in every case. Track the
  leads' preference rate over iterations as THE progress chart; check scores are diagnostics only.
- **Scale through the round trip.** Baked joint scale goes UE -> Maya / Blender. Maya's segment scale
  compensate reads a parent's scale differently from UE. Not yet tested: non-uniform scale on a parent with
  rotated children (UE has no shear). Negative scale "acts weirdly" (lead): if the rigs mirror left/right
  joints with negative scale, that affects every clip. Test: a 1.3/0.85/0.85 spine squash with the chest
  rotated 40° -> bake -> import into Maya AND Blender -> compare per frame against UE.
- **The Control Rig rebuild.** The working space has to reproduce the studio rig's stretch and bend
  behaviour closely enough that baked joints look right on the real rig. It is no longer a data-mapping
  problem (no studio data crosses in), but it is still rig work.
- **Pulling key poses out of Kimodo.** Kimodo output is continuous motion; the poses an animator keys are
  storytelling choices. Picking poses automatically can bring back mocap keys.
- **Adoption:** if animators won't start from the output, this is a demo, not a tool.

## Acceptance criteria
- Week 1: the agreement test passes at a threshold the architect sets.
- The scale round-trip test passes (or its failures are documented and handled) before the generator's
  output format is frozen.
- The procedural generator produces playable baked-joint takes from Kimodo blocking. It is useful on its
  own: the fallback if the learning goes nowhere.
- The leads' preference for the current pass over the previous one goes up across iterations (the progress
  chart).
- **v1 success (lead-approved):** on a blind A/B test, the leads prefer the POA pass over raw Kimodo in
  **>= 70%** of pairs, **AND** animators say they'd start a shot from it rather than from scratch.
- Lead time stays within about 1 h/week per lead.

## Suggested next step
Hand to orchestrator -> architect for the system design. Disciplines: Unreal (Control Rig rebuild of the
studio rig, the generator, baking to joints, scale round-trip test, review playblast tooling), Python/ML
(critics, search, taste model, Kimodo blocking -> key-pose pipeline, Kimodo-constraint term), data (store
for style-labelled takes and comparisons), frontend (a review app for the A/B picks, usable on a phone),
Maya/Blender (joint import as reference). First spikes: the scale round-trip test and lead agreement, both
cheap checks on decisions that are hard to reverse.
