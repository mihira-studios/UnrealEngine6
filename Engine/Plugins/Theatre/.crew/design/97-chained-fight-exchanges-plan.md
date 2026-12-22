# 97 - Chained fight exchanges in one take (post-beta plan)

Status: **post-beta, not started.** Written 2026-10-26 by the main agent.

Lead, 2026-10-26 (verbatim): *"A comes to B and punches him; B falls down, get's up and kicks A down (something similar,
obviously). would this be possible in the next couple of hours?"* - then, after the main agent said no and proposed
cutting on the get-up: *"yes add it to post-beta, go with the cut"*.

For the beta the exchange is TWO shots with a cut on the get-up: shot 1 = A takes B down, B gets up (the victim
"gets up" option, doc 95 "As built (get-up)"); shot 2 = B starts where shot 1's recording left it and takes A down.
Everything below is what one continuous take needs. Design calls not quoted are MINE.

## 1. The four blockers (as of 2026-10-26)

| # | Blocker | Where it lives today |
|---|---|---|
| 1 | **One takedown per take, and it is the last beat of the last mark.** B is a victim then an attacker; A an attacker then a victim. | `PAIR_*` validity (theatre_py `animlib/_route_pairs.py`), C++ `TheatreFightPairs`, the paired timing in `TheatreRouteTiming` |
| 2 | **Take-level dependency loop.** Takedown 1: A ties to B (B leads). Takedown 2: B ties to A (A leads). Takes are baked whole, leaders first, so `DEPENDENCY_CYCLE` refuses it. | `TheatreRouteButtons::OrderCast` / `LeadersOf`, the integrity gate, `TickRouteBatch` |
| 3 | **Where (and when) B gets up is only known after the ragdoll lands.** Any mark after the get-up starts from a spot nobody can author in advance; the get-up start is the rest rule, not a directed time. | Route takes have no "continue from where the body ended" leg; get-up = rest-driven (doc 78 2.7) |
| 4 | **No standing kick takedown.** The catalogue's kicks are walk / run entries, which do not bake (`PAIR_ENTRY_NOT_STAND`). | `beat_clips.json` "pairs"; the lead's catalogue |

## 2. Proposed approach (MINE, to be challenged at the spike)

1. **Segments inside a take.** A take is split at each paired beat into segments; each segment is a dependency node
   (`<take>#<segment>`), so the order becomes A#1 -> B#1 (victim, falls, gets up) -> B#2 / A#2 ... with no cycle.
   The bake records segments in dependency order and stitches them into one take file (one recording per character, as
   today). The fingerprint / input hash becomes per segment; "out of date" stays one rule.
2. **"From where it got up" marks.** A mark kind whose position is DERIVED from the previous segment's recorded end
   pose (like the attacker's contact mark is derived from the victim). The card shows the recorded spot and reads stale
   when the previous segment re-records elsewhere. Before a recording exists, the preview uses a predicted rest spot
   (or refuses to time the segment - spike decides).
3. **Directable get-up time (optional).** "Gets up at N s" instead of "when it comes to rest": hold the ragdoll (or a
   blended lying pose) until N, then get up. Only if the lead asks; the rest-driven get-up may be enough.
4. **Kick content.** Either standing kick takedown clips (the lead's catalogue, as with the punches), or lifting the
   walk / run entry restriction (the attacker arriving at speed into the clip; doc 95 parked it).

## 3. Risks

- Segment stitching touches the one baker every bake goes through (doc 81 LD-6: never a second baker). The GenAnim gate
  (`a0384c7a`) and every single-segment Route take must stay byte-identical.
- Per-segment re-recording multiplies sim cost: a change in A#1 re-records B#1, then everything after it.
- The ragdoll's landing varies with tiny input changes, so everything after a get-up is fragile to upstream edits;
  the cut-on-get-up workflow does not have this problem, and may remain the better editorial default.

## 4. Spike (after the beta)

1 to 2 days: segments as dependency nodes in `OrderCast` + the integrity gate (pure, testable), and one stitched
two-segment take on a test shot (A takes B down, B gets up, holds, then a second paired beat), measured for
continuity at the seam (pelvis jump <= 5 cm, as doc 78 S2-P4).
