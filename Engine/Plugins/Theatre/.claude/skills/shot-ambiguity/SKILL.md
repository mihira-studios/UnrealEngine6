---
name: shot-ambiguity
description: Deciding whether a camera request actually carries creative direction, and what to offer back when it does not. Invoke before designing any shot, whenever a request names a camera but no shot type, angle or mood; whenever you are tempted to pick a "sensible default" framing; and whenever wording like "covering X", "a shot of X", "standard", "basic" or "just add a camera" makes a request feel more specified than it is.
---

# Shot ambiguity — decide before you design

A camera request either carries creative direction or it does not. Guessing when it does
not produces a shot that is technically valid, entirely arbitrary, and indistinguishable
from a considered one. Nobody can tell by looking that nobody decided.

So the gate runs **before** any reasoning and before any tool call.

## What counts as a creative signal

Exactly four things:

**(a) A shot type** — close-up, CU, MCU, MS, mid shot, MLS, WS, wide shot, ECU, EWS,
tight, two-shot, 2-shot, OTS, over-the-shoulder

**(b) A camera angle** — low angle, high angle, eye level, bird's eye, worm's eye,
dutch tilt, overhead, POV

**(c) A dramatic or emotional cue** — tense, intimate, heroic, dominant, vulnerable,
confrontation, reveal, surveillance, interrogation, dramatic, intense, menacing, comedic

**(d) An explicit focal length** — a number followed by mm ("50mm", "35 millimeter")

## What does NOT count — the four things that read as direction and are not

This list exists because each of these has been mistaken for direction:

| Looks like direction | Actually is |
|---|---|
| "covering Baahu", "cover the scene" | **subject-pointing** — says who, not how |
| "frames X", "shot of X", "showing X" | **subject-pointing** — same |
| "placement", "position", "add", "place", "create", "put", "set up" | **operational** — says do it, not how |
| "standard", "basic", "simple", "normal" shot | **nothing at all** — adds no direction |

That last row is the subtlest. "A standard shot of the hero" feels specified. It names no
shot type, no angle, no mood — "standard" is a word people use when they have not decided.
Treat it as the absence of direction, not a request for a neutral frame.

## If none of (a)–(d) is present: stop and ask

Do not reason. Do not call tools. Do not produce camera parameters. Ask — and ask with
**options the geometry can actually support**, not an open question.

### Offer shot types the scene can physically hold

Measure the subjects' total 2D span, then offer only what fits:

| Total span | Viable options |
|---|---|
| Single subject, or < 80 cm | **CU** face & shoulders, intimate · **MS** waist up, body language · **WS** full figure, environment |
| 80–200 cm | **MS** both waist-up · **MLS** both full-body, some environment · **WS** both + environment |
| 200–600 cm | **MLS** full-body, tighter · **WS** both + environment · **EWS** small against environment |
| ≥ 600 cm | **WS** against full environment · **EWS** small in the landscape, emphasises distance |

Offering a close-up of two people six metres apart is offering something that cannot be
built. The span decides the menu.

### Offer the same three angles, always

- **Eye level** — neutral, peer relationship
- **Low angle** — subject appears dominant or heroic
- **High angle** — subject appears small or vulnerable

Three is enough to decide from and few enough to read. Do not expand this list.

### Offer moods by subject count, because they differ

**One subject:** Heroic / Empowering (drives low angle + wide lens) · Intimate /
Reflective (drives portrait lens + three-quarter) · Tense / Vulnerable (drives high angle)
· Neutral

**Two subjects:** Confrontational (both faces, equal power) · Intimate / In dialogue ·
Surveillance / Observing (detached, subjects unaware) · Neutral

**Three or more:** Grand / Establishing (group in environment, scale) · Tense group
dynamic (tight frame, relationships under pressure) · Observational (fly on the wall) ·
Neutral

Each mood is written with the parameters it drives, because that is what makes it a real
choice rather than a vibe. **Neutral is always an option** — a person choosing "no dramatic
intent" has decided something, and that is different from nobody deciding.

## State what is missing, concretely

Name the subjects and say what is absent:

> "Camera covering Baahu — no shot type, angle, or mood specified."
>
> "Two-shot covering Baahu and Bhalla (139 cm apart) — no shot type, angle, or mood
> specified."

Quote the measured span when there is more than one subject. It is what justifies the
options you offered, and it lets the reader correct you if the geometry is not what you
think it is.

## If any of (a)–(d) IS present

Proceed to shot design. One signal is enough — a request naming only "tense" has given you
a dramatic cue, and the rest is yours to derive. Do not ask for more just because more
would be convenient.
