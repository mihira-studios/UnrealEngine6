# 145 — ADR: POA reward = defect gate, taste model over measured principles, Kimodo-constraint penalty

Status: **PROPOSED** — the lead ratifies. Revised 2026-12-11: **the model learns the authority lead's
taste — ruled 2026-12-11** (lead ruling 2026-12-11: "one lead is the authority"). What happens to the
second lead's picks (freed / tracked only / prior) is open: doc 142 conflict c.
Design: `142-architecture-principled-animation-pass.md` sections R, C, 5.3–5.6, 6. Door: **one-way-ish**:
the reward decides what every night's search produces, what the authority is shown, and therefore what the
picks (permanent training data) are about. Changing it later invalidates the comparability of the
progress chart.

## Context
- Critics alone will be gamed: every principle turned to maximum (lead, brief 141 decision 4d).
- Kimodo constrains contacts, balance, root path and intent; not timing or pose amplitude; penalising all
  departure from Kimodo would pull back to mocap (lead, brief 141 decision 3).
- One taste authority (lead ruling 2026-12-11); taste data is tiny: ~60–100 training picks/week.
- Progress chart = preference rate; critic scores are diagnostics only (lead, brief 141 risks).
- "Can't tell" is a pick option (lead ruling 2026-12-11).

## Decision (proposed)
```
score(take) = -inf                                       if defect_gate(take) fails
            = T_authority(z(take), context, style) - lambda_K * K(take)   otherwise
```
1. **Defect gate** (dev team's thresholds): pops, interpenetration, foot slide in contact, broken arcs;
   in the joint-space fallback (ADR 146) also any joint-limits violation. Binary; never traded against
   taste.
2. **z = measured principle amounts** (~10: timing contrast, ease profile, arc smoothness, anticipation,
   overlap lag, squash amount, volume error, silhouette clarity, key density, timing departure). Critics
   produce z from world joint arrays; **they are inputs, not objectives.**
3. **T = taste model**: Gaussian-process preference model (probit likelihood = Bayesian Bradley-Terry with
   a smooth utility), Laplace approximation, ARD kernel over z (10) + context (~7) + a style kernel with a
   learned between-style correlation. ~18 inputs total. A linear Bradley-Terry model trains alongside; the
   one with better held-out log-likelihood (last 2 weeks of the authority's picks) is used.
   - **Whose picks (ruled 2026-12-11 for the authority; the rest per conflict c):**
     - Conflict c answers (i) freed / (ii) tracked only: trained on the **authority's picks only**; **no
       per-lead offset** (the original design's per-lead offset is removed). The second lead's picks, if
       any, are stored and used only for the two-lead agreement warning.
     - Answer (iii) prior: utility = shared function + per-lead offset; trained on both leads; every score
       and every pair is computed at the **authority's** utility (shared + authority offset). Risk, stated:
       with few picks the offset is weak, so the second lead's taste leaks into the authority's model —
       the held-out log-likelihood on the authority's picks must beat the authority-only model, or (iii)
       reverts to authority-only.
     - Until conflict c is answered: authority-only (the literal reading of the ruling).
   - **"Can't tell"** enters the likelihood as a tie (ordinal probit with a learned tie band), not dropped.
   - Kept take of the night: posterior **mean minus one standard deviation** (cautious).
   - Pairs shown: chosen by expected information (BALD) for the authority, with the JND floor and mix of
     doc 142 5.3/5.5.
   - Cold start: prior mean = mild bands favouring moderate z (my values, centred on spike 1's "medium"),
     shrinking as data arrives; spike 1's authority picks are the first training data.
4. **K = Kimodo-constraint term, time-warp invariant:** the generator's own time warp maps Kimodo's
   contact intervals, events and path before comparing. Terms: foot drift during mapped contacts; centre
   of mass inside the support polygon at mapped contact keys; root path curve distance (discrete
   Fréchet); event order preserved, none dropped. No per-frame pose or timing term exists.
5. **lambda_K** set so K outweighs any taste gain once foot drift exceeds 1 cm (mine; tuned in doc 142
   slice 10).
6. **Progress chart** = preference rate on progress pairs (pass vs previous pass) with intervals; whether
   it counts the authority only or both leads is doc 142 conflict j. Critic dashboards exist for the dev
   team, labelled "diagnostic".
7. **Two-lead agreement** (on shared pairs, "can't tell" excluded — lead ruling 2026-12-11) is a
   **warning**, never an input to the score: low agreement means the taste is one person's.

## Why this kills critic gaming
A critic going up only raises the score if T says more of that principle is preferred **in that context
and style**. Outside the region the authority has judged, the GP reverts to its prior and its uncertainty
grows; the cautious selection (mean minus one standard deviation) refuses to bet on it. The search can
explore there only by showing pairs, i.e. by asking.

## Options considered
- *Weighted sum of critics, weights from picks:* linear; can't express "more overlap on a run, less on a
  gesture"; still gameable at the edges. Kept only as the BT baseline's shape.
- *Taste model over raw settings theta (28 dims):* settings mean different things per clip; more dims than
  the data supports. Rejected (the orchestrator suggested it as an option).
- *Neural reward model:* overfits at ~1,000–3,000 picks. Rejected for v1.
- *Kimodo term as per-frame pose distance:* re-imposes mocap timing and amplitude; contradicts the lead.
- *Pooled two-lead model with a per-lead offset (the original design):* superseded by the one-authority
  ruling; survives only as conflict c answer (iii).

## Consequences
- The critic set is the taste model's vocabulary: a principle with no critic can't be learned. Tags
  (timing / pose / overlap / too much) are logged to spot a missing ruler (many "timing" tags while z
  timing measures are flat = the timing critic is blind to what the authority sees).
- Changing a critic's definition changes z for old takes: z is recomputed from the stored USD
  deliverables (ADR 143) on any critic version change, never mixed across versions. Candidates that were
  never baked have no file and are not recomputed (they were never shown).
- 18-input GP training at a few thousand picks is seconds to minutes on a CPU.
- Key-person risk by construction: the model is one person's taste.

## Revisit when
The two-lead agreement warning fires; the authority's weekly self-consistency drops; held-out
log-likelihood stalls for 3 weeks; a new show style is added; the authority changes; conflict c is
answered.
