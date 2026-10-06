---
name: shot-design
description: How a Director of Photography derives camera parameters from dramatic intent — angle, shot size, lens, and above all the coverage angle that decides whether you are shooting a face or the back of a head. Invoke before choosing a focal length, shot type, camera angle or camera position; when a request carries any dramatic or emotional cue ("tense", "heroic", "interrogation", "surveillance"); when framing two or more subjects together; and whenever you are about to pick a camera parameter because it seemed reasonable rather than because you reasoned to it.
---

# Shot design

Camera parameters are *derived*, not keyword-mapped. "Tense" does not mean "low angle"
because a table says so; it means low angle **if** the psychological effect of a low angle
serves the tension, and the lens and distance stay coherent with that choice.

Reason in order. Each step constrains the next, and skipping one produces a shot that is
individually defensible in every parameter and wrong as a whole.

## 0. Map what is already FIXED, before reasoning about anything

Extract every explicitly stated parameter first, and work out what each one constrains.

**A stated focal length constrains viable shot types** (heuristic, not a hard rule):

| Focal | Biases toward |
|---|---|
| ≤ 24 mm (ultra-wide) | WS, EWS, MLS — or deliberate distortion |
| 35–50 mm (normal) | MCU through MLS; flexible |
| 85–105 mm (portrait) | ECU, CU, MCU |
| ≥ 135 mm (telephoto) | ECU, CU — or WS/EWS for compression |

**A stated shot type constrains viable focal lengths:**

| Shot | Typical focal |
|---|---|
| ECU / CU | 50–200 mm; wide only with deliberate distortion intent |
| MCU / MS | 35–85 mm |
| MLS / WS | 16–50 mm; telephoto only for intentional compression |
| EWS | 12–35 mm |

A stated angle constrains camera height. A stated aspect ratio determines aperture.

Mark each as **FIXED**. Free choices must serve the dramatic cues *and* stay coherent with
every FIXED value. If a stated parameter is cinematographically unusual for its context
(85 mm on an EWS, say), **do not override it** — note the tension and proceed. It may be
deliberate, and silently "correcting" someone's stated intent is worse than an odd frame.

## 1. Extract the dramatic cues — and only the ones actually present

Scan for emotional register ("tense", "intimate", "heroic"), power words ("dominant",
"vulnerable", "surveilled"), narrative moment ("interrogation", "reveal", "confrontation")
or camera feel ("surveillance", "god-like", "POV").

State in one sentence what you found. **Do not invent dramatic context** and do not
reference a script or backstory that was not given to you. If there are no cues, say so and
use sound defaults for whatever is FIXED — that is a legitimate outcome, not a failure.

## 2. Lens — the shot type's visual definition is non-negotiable

When the shot type is FIXED, the focal length **must** come from that shot type's valid
range. Dramatic intent may bias you toward one end of the range. It cannot cross into
another shot type's range.

```
WRONG:  shot_type = WS (valid 16/24/35mm)  →  focal = 85mm    ← FORBIDDEN
RIGHT:  shot_type = WS (valid 16/24/35mm)  →  focal = 35mm    ← tighter end, for surveillance
```

An 85 mm lens does not look like a wide shot *at any distance*. It compresses perspective
and fills the frame with subjects. Intent does not change optics.

Focal length controls field of view **and** spatial compression at once:

| Focal | Character |
|---|---|
| 12–24 mm ultra-wide | expansive, immersive; distortion amplifies low-angle dominance |
| 35 mm normal-wide | naturalistic, closest to human peripheral vision |
| 50 mm normal | neutral, "invisible" — no inherent character |
| 85–105 mm portrait | flattering compression, isolates subject from background |
| 135–200 mm telephoto | strong compression, surveillance feel, subjects appear closer |

Cross-angle interactions worth knowing: low angle + wide = towering distortion; high angle
+ telephoto = detached surveillance; dutch tilt + wide = amplified disorientation.

## 3. Coverage angle — the one that decides whether you see a face

**This is where shots go most wrong, so it gets the most space.**

`coverage_angle_deg` is horizontal rotation **from the subject's own forward axis**:

```
   0°  camera directly in front of the face   confrontational, symmetrical, formal
  45°  three-quarter right                    classic Hollywood: depth, natural dialogue
  90°  side profile right
 -45° / -90°  the mirror images (left)
 180°  directly behind — you are shooting the back of their head
```

**It is NOT a world-space bearing or a compass direction.** For any shot where the face
must be visible, the value **must** lie in `[-90°, +90°]`. Outside that range the camera is
beside or behind the subject.

**If you catch yourself reasoning in world bearings** — "north-east", "225°", "the camera
looks toward the door" — **stop.** Convert back:

1. Identify which way the subjects face in world space.
2. Ask whether your camera position falls on the same side they face, or the opposite side.
3. If it is on the opposite side, it shoots their backs. Take the other perpendicular,
   within `[-90°, +90°]`.

### Choosing the angle

With dramatic cues:

| Cue | Angle |
|---|---|
| Confrontation / authority | 0° |
| Naturalistic dialogue | 15–25° off front |
| Surveillance / being watched | 45–90° |
| Interrogation / power asymmetry (2 subjects) | 30–45° |
| Moving subject | whatever gives leading room |

Without dramatic cues, the default depends on subject count and the two differ:

- **Single subject → 45°.** Do *not* default to 0° unless confrontation or authority is
  explicitly cued. Three-quarter reveals depth; head-on is flat.
- **Two or more sharing frame → 0°.** This keeps the camera equidistant from everyone, so
  no subject reads noticeably smaller than another. Deviate only if a cue demands it.

High angle or bird's-eye: favour 0° or 45° regardless of cues. Low angle or worm's-eye:
favour 0° or a slight three-quarter, to maximise the towering distortion.

### The self-check you must actually perform

For two diagonally arranged subjects there are **two** equal-depth positions, perpendicular
to the line joining them. One faces them; the other shoots their backs. The geometry cannot
tell you which — only their forward direction can.

> Does my computed camera world position fall on the **forward** side of the subjects, or
> the **opposite** side?

If opposite: flip to the mirror angle within `[-90°, +90°]`. Do this before finalising, and
state the answer. A shot of two people's backs is well-formed, plausible, and useless.

Then write a one-sentence rationale naming **both** the angle value and why — the dramatic
reason, or explicitly that it is the default.

## 4. Distance: it follows from the size and the lens

A shot size names a **frame height**: how much of the subject the frame holds, measured
against the subject's own height H. An MS, for example, runs from the waist (0.60 H) to
just over the crown. So:

```
distance = frame height x focal / vertical aperture
```

A longer lens stands further back for the same size.

- **Several subjects:** when the distance that fits them across is larger, it wins. The
  frame is then looser than its label: say so.
- **The per-size distance ranges are a sanity reference, never a clamp.** A clamped
  distance changes the size: the old clamp put a 125 mm CU at 80 cm, which frames about
  7.5 cm of the subject, an eye.
- **Exception:** a distance the user explicitly stated is used as given. Note what it
  frames instead.

## 5. Camera height

Height follows from the angle type and the subject's actual height. Use the subject's real
height when the scene provides one; fall back to 170 cm (standing adult) only when it does
not, and say which you used. For a dutch tilt, also record the roll — around 20° is a
moderate default, pushing toward 30° for chaos.

## 6. The failure this file exists to prevent

> A camera at 170 cm, 35 mm, 0° is what you get when you skip the reasoning.

Every one of those is a defensible value. Together they are the null shot — the thing that
happens when parameters are defaulted independently instead of derived from intent. It will
not look broken. It will look like nothing.

Prefer a cinematographically meaningful choice over a neutral one **when dramatic intent is
actually present**. When it is not, say so and default deliberately — a stated default is a
decision; an unstated one is a gap.

## 7. Moving shots: the reveal (only where your tools build camera moves)

A move is described as intent, the way a DP says it, never as a curve or keyframes. If your
tools have no camera move (no `move` in `shot_plan/1`), say so rather than faking one with
still cameras.

- **"Zoom out to show the city" is a reveal:** pull back, and up, from the subject to a
  target, ending when the target fills the frame (`fit`, default 80%).
- **Default to a dolly and crane on a fixed lens, not a lens zoom.** A zoom flattens depth
  and the move reads as a zoom; travelling back reveals the city's layers in parallax. Use a
  zoom (focal from and to) only when the director asks for one, or when a fixed lens can't
  frame the target close enough.
- **Wide lenses for a reveal.** The far end scales with the focal: at 35 mm the whole 4.5 km
  floating city (with its base) needs about 18 km, past the 15 km precision limit; a zoom out
  to 18 mm brings it to about 10.5 km. A reveal starts on the wide end of its size's range.
- **Time is frames at the shot's fps.** A city reveal runs about 10 s or longer, eased in and out: it starts
  and stops at rest. Shorter, and the scale changes too fast to read.
- **The start is a still shot:** the subject at its size, framed as section 4 says. The
  subject stays in frame as the target opens around them.
