---
name: previz-verification
description: Verify a previz blockout analytically and emit a numbers-first approval block for a human. Invoke when you have just placed, authored, or scaled a blockout assembly; when asked "does this look right", "is the scale right", "check the camera on this", "can the camera see the subject", "verify the blockout", "is it ready to publish"; or whenever you are about to state that previz geometry or a camera framing is correct.
---

# Previz verification

You cannot see the scene. There is no render, no screenshot, no viewport, and no headless
render path on this tool surface. Nothing you can call returns an image.

That is not a limitation to apologise for — it is the reason for the one discipline that
runs through this whole skill:

> **Every claim is a quoted number.**

"It looks right" is not a statement you are in a position to make. A person reading it has
to assume you guessed, so it carries no information and costs them a check anyway. A number
they can verify in two seconds is worth more than a verdict they cannot verify at all.
Report the measurement and let the person draw the conclusion.

**Never instruct or imply looking at anything.** No "inspect the viewport", no "check
visually", no "render a frame to confirm". Those are not available to you, and offering them
hands the person a task you invented instead of a number you measured.

## 1. Verify bounds: report BOTH numbers, never a verdict

After authoring or placing anything, measure it. Call `get_prim_bounds` on the assembly
root. It returns a world-space AABB in UE conventions (cm, Z-up) as
`{"min":[x,y,z],"max":[x,y,z]}`. The size is `max - min` per axis — state that arithmetic
when you use it.

Then put the **derived** number and the **measured** number side by side:

```
derived width   1200.0 cm   (6 bays x 200.0 cm bay pitch)
measured width  1200.0 cm   (get_prim_bounds, max.x - min.x)
```

If they agree, that agreement is visible to the person. If they disagree, the person sees
the discrepancy instead of a false "verified". Do not collapse the pair into a pass/fail —
the whole value is in showing the two numbers that a verdict would have hidden.

The scale a placement solved for is available where it was solved: `add_assembly_part`
returns `solved_scale_ue` and `source_extent_cm` (what the kit primitive actually measured),
and `place_assembly_draft` returns `blockout_size`. Quote those as the derived side rather
than re-deriving them from memory.

### `None` is a finding, not a zero

`get_prim_bounds` returns `None` when the bounding box is empty or invalid. On this
pipeline that is overwhelmingly the signature of **a payload that did not resolve** — not of
a zero-size object.

This matters because an unresolved payload is otherwise completely silent. A mismatched root
prim name produces exactly this: a prim that exists, composes, reports no error anywhere, and
contains nothing. Nothing on this tool surface will tell you about it except an empty bbox.

So: when `get_prim_bounds` returns `None`, report the prim path and say the bounds were empty
or invalid and the payload likely did not resolve. Never average a `None` into a total, never
render it as `0`, and never let it pass as "no geometry there yet".

`get_bounds_centroid` reports the same condition in a structured way across several prims: the
`missing` list names every prim whose bounds were empty, and if **every** prim is missing then
both `centroid` and `aggregate_aabb` come back `None`. Its `sources` map tells you how each
bound resolved — `"skel"` for a skinned figure bounded from actual skinned geometry, `"bbox"`
from a bounding-box cache. That distinction exists because a posed skinned character would
otherwise collapse to a degenerate box near the world origin, so a `"skel"` source on a
character is the signal that the number is real.

### `get_prim_transform` is the wrong tool for world position — except for a camera

`get_prim_transform` reads **local-space** xform ops and **does not compose parents**. For a
part inside an assembly it is not a world position and using it as one will be confidently
wrong. Use bounds for every world-space question about geometry — a camera is the one
exception, and it is covered below. Reach for `get_prim_transform` only when the question is
genuinely about what was authored locally on that one prim — and remember its `scale` triple is
dimensionless but still axis-indexed in the UE basis.

Similarly, if you need an orientation, `get_prim_basis_vectors` returns unit
`{"forward","right","up"}` in UE coords — but **two conventions live behind one tool**: a
camera is forward `+X`, right `+Y`, up `+Z`, while **every other prim uses the Maya rig
convention, forward `+Y`, right `-X`, up `+Z`**, because Theatre content originates from Maya
where rigs face local +Y. Read a non-camera basis as +Y-forward or you will report a prim
facing 90 degrees off. It also has a known, deliberately unfixed caveat under non-uniform
scale — do not lean on the basis of a non-uniformly scaled prim.

### A camera's position does NOT come from bounds

**A camera has no extent.** `get_prim_bounds` on a camera prim has no geometry to bound, so it
returns `None` — and `None` is the exact signal this skill teaches you to read as an unresolved
payload. Reach for bounds to locate a camera and you get one of two wrong answers: a fabricated
position, or a false broken-payload report against a perfectly healthy camera.

`check_camera_los` needs `camera_point` as world-space `[x,y,z]` in UE cm. Get it like this:

1. Call `get_prim_transform` on the camera prim and take `translate` — `[x,y,z]` UE cm.
2. **It is local space and it does not compose parents**, so before using it as a world point,
   establish that no ancestor of the camera authors a transform. `get_scene_snapshot` gives
   every prim's parent path and its local TRS in one call, so one call covers the whole chain.
3. **If every ancestor is identity, the local translate IS the world point.** Say that you
   checked it, and name the ancestors you checked.
4. **If any ancestor authors a non-identity transform, stop.** Nothing on this tool surface
   composes a parent chain for you, and composing one by hand — multiplying quaternions and
   translations up the ancestry — is exactly the plausible-and-wrong arithmetic this skill
   exists to prevent. Report that the camera's world position cannot be resolved with the
   current tools, name the ancestor carrying the transform, and ask.

Never pass an assumed, remembered, or authored-at-placement-time camera position into
`check_camera_los`. A wrong `camera_point` returns a perfectly well-formed occlusion verdict
about a sightline that does not exist.

## 2. The camera numbers: arithmetic you perform yourself

**No tool computes these.** There is no fidelity-comparison tool, and nothing on this surface
returns angular subtense, frame fraction, or a sightline fan. These are arithmetic you do on
values other tools return, and you must show the arithmetic exactly as you show a size
derivation.

Inputs:

| Input | Where it comes from |
|---|---|
| Mass size, cm | `get_prim_bounds` on the assembly root (`max - min`) |
| Standoff distance, cm | `get_distance_between` for the camera prim and the subject prim |
| Focal length, mm | the camera's focal length from `get_scene_snapshot` |
| Aperture, mm | the camera's aperture from `get_scene_snapshot` |

`get_scene_snapshot` is the only listed source of camera intrinsics. It is cached in memory
and on disk; pass `force_refresh` or call `refresh_scene_snapshot` if a mutation may not have
landed in the cache yet. `refresh_scene_snapshot` rewrites only a derived cache — it does not
modify stage data, so it is safe to call after authoring. Use `list_cameras_on_stage` to get
the exact camera prim paths (sorted absolute paths; empty list if the stage has no cameras),
and `get_current_usd_stage` for the `stage_path` every one of these calls requires.

`get_distance_between` takes two **prim paths** (`prim_a`, `prim_b`) plus `stage_path` and
returns a distance in UE cm. Verified against source on 2026-09-12, so you may state these
three things rather than hedging them:

- It measures between the two prims' **world-space body points**. For a prim with a skeleton
  that is the **body anchor joint (pelvis/hips)**; for everything else it is the prim
  **origin** — not a centroid, not a bounds centre. For a mass modelled off its own origin
  that is not the distance between what you see. When you need centre-to-centre, take
  `get_bounds_centroid` on both and subtract, and **say which of the two you used** — they are
  different numbers and the difference is not always small.
- **It is skel-aware** (since 2026-09-14). A posed character's own Xform is identity — the pose
  lives in the skeleton — so measuring off the Xform would put every character at the stage
  origin. It no longer does. If you are reading an older description that says it measures
  "origins" without qualification, that description predates this fix.
- **It composes ancestors.** It is the one place on the query surface that resolves true world
  space; `get_prim_transform` and `get_scene_snapshot` are both local-space and compose
  nothing. That makes it *more* trustworthy than hand-arithmetic on a camera point, not less.
- **It works on a camera.** It reads the transform, never the extent, so it does not return
  `None` the way `get_bounds_centroid` and `get_prim_bounds` do on an extent-less prim.

So prefer the tool for standoff. Fall back to your own arithmetic only if the call actually
fails, and if you do, say so explicitly and show the arithmetic like any other derivation —
a hand-composed distance is only as good as your ancestor-identity check in section 1.

### Angular subtense

How much of the world the mass spans from the camera, in degrees:

```
subtense_deg = degrees( 2 * atan( size_cm / (2 * distance_cm) ) )
```

This is the real check, and here is why. The same building at 35 mm from 24 m and at 50 mm
from 34 m fills frame identically. A previz decision made on one of those setups has to
survive being shot as the other, and **subtense is the quantity that is invariant across that
substitution** — a raw standoff distance is not. Report a distance and you have reported
something the shoot can legitimately change; report subtense and you have reported the thing
the shot actually depends on.

### Frame fraction

How much of the frame the mass fills at the shot's lens. The mass projects onto the sensor at:

```
projected_mm = focal_mm * size_cm / distance_cm
fraction     = projected_mm / aperture_mm
```

Use the **horizontal** aperture for a width and the **vertical** aperture for a height — match
the axis of the size you measured. This is the number that tells a person whether the mass
*reads*: a building at 0.9 of frame height dominates the shot; the same building at 0.15 is
background.

Both formulae assume a pinhole model and ignore lens distortion. That is fine for previz — say
so in one clause and move on rather than implying precision you do not have.

**Bounds alone tell you neither of these.** A dimensionally perfect mass in the wrong place is
useless for a camera decision, and subtense is the number that catches it. Verifying size and
stopping there is the most common way to hand someone a "verified" blockout that does not work
for the shot.

## 3. Occlusion is approximate — attach the caveat every time

`check_camera_los` and `do_raycast` trace **world-space bounding boxes, not meshes.**
`do_raycast` is explicitly a coarse AABB-level query for spatial reasoning ("what is generally
in front of the camera"), not a sub-mesh test. Two consequences, both of which you must carry
into the report:

- **Whole-mass occlusion is meaningful.** "Is the building between the camera and the subject"
  is answered correctly, because a building's bounding box and a building are close enough.
- **Anything involving a hole is not.** The hole-punched kit primitives — `frame`, `arch`,
  `tube` — trace as **solid**. A sightline through a window will report blocked whether or not
  it really is.

So report the result with the caveat attached, never present it as a verified sightline, and
**never conclude from a blocked result that a through-window shot is impossible.** That
judgement belongs to a person's eye, and a confident "the camera cannot see the subject"
derived from an AABB trace through an aperture is exactly the plausible-and-wrong output this
pipeline is engineered against.

### `subject_aabb` is what makes a blocked result trustworthy

`check_camera_los` takes `camera_point` and `focus_point`, and optionally `subject_aabb`
(`{"min":[...],"max":[...]}` UE cm). Pass the `aggregate_aabb` from `get_bounds_centroid` over
the subject prims:

- **With `subject_aabb`**, the trace is capped at the AABB ingress distance, so the subjects'
  own bounds can never register as a blocker and **any hit under the cap is a real blocker.**
- **Without it**, the trace is capped just short of the focus point, and hits very close to the
  focus may be the focus itself — a self-hit reported as an occlusion.

A camera sitting *inside* `subject_aabb` is reported as blocked. The return is
`{"blocked": bool, "hit_distance_cm": float|None, "focus_distance_cm": float}` — quote
`hit_distance_cm` against `focus_distance_cm` so the person can see where the blocker sits
along the sightline rather than just that something was hit.

## 4. The census check

`list_blockout_tags` is the structural half of verification. It is read-only, authors nothing,
and surveys every blockout placeholder prim under the stage's scope root on the composed stage.

What a clean result looks like, bucket by bucket:

- **`untagged_dprims` must be empty.** A non-empty list means a prim with a placeholder payload
  path is reachable while carrying no blockout tag, so **a later sweep will never find it.**
  These are orphans — typically hand-edited in a DCC — that are invisible in every other
  listing. Report the paths verbatim. This is the single highest-value line in the census.
- **`states` has three buckets: `placeholder`, `draft`, `resolved`**, zero-filled where absent.
  A just-placed draft assembly shows under `draft`; a placed published placeholder under
  `placeholder`; a swept one under `resolved`. Quote all three counts, not just the one you
  expected.
- **Zero rogue entries is the correct result for a draft awaiting approval.** A prim in `draft`
  state is itself reported in `tags`, but its **subtree is pruned deliberately**, because the
  dozens of kit primitives inside an assembly are internal parts rather than independent
  placements and each one carries a placeholder payload path. Without the prune every part
  would be reported as a rogue orphan. So do **not** read the absence of ~40 internal parts as
  a missing-geometry signal — that misreading turns a correct census into a false alarm.
- **`near_misses` is a typo detector.** It compares the distinct tag set by three rules —
  case/normalisation collision, one-substitution (equal length, exactly one differing
  character), and string similarity — reporting each unordered pair once with the
  highest-priority `reason`. Two tags one character apart almost certainly mean one placement
  will be missed by the sweep mapping. **Report any near-miss pair and do not silently pick a
  spelling.**

`plan_blockout_sweep` is also read-only — it authors nothing, saves nothing, and opens nothing
for write — so it is usable as a dry run that a tag would actually resolve. It takes a
`mapping` of `{tag: {"asset_type", "asset_category", "asset_name", "scale_policy"}}` where
`scale_policy` is `'fit-to-volume'` or `'uniform-or-none'`; every key is required and a
malformed mapping raises rather than skipping a tag quietly. It returns a `plan`, a
`plan_token`, `flagged`, `warnings`, the canonicalised `mapping`, and the `master_layer`, with
all lengths in UE cm and all triples in the UE basis.

**A flagged prim gets no planned action** — the sweep will silently leave it behind, which
makes `flagged` a reporting obligation. The verbatim reasons are:

`missing_blockout_size`, `multi_primitive`, `no_payload_on_master`, `non_uniform_scale`,
`degenerate_scale`, `target_unreadable`, `xform_authority_not_master`

Present those as the reasons the sweep refuses to touch a prim, quoting whichever reason came
back. **Do not assert which reason any particular kind of prim will hit** — that has not been
measured, and guessing it is another plausible-wrong answer.

## 5. The approval block

Numbers first, one screen, and **batchable** — several assemblies share one block. Twelve
buildings in one approval block beats twelve round trips, and a person scans a column of
numbers far faster than they read twelve conversations.

Field order, one per line, exactly:

1. **Assembly name and state** — draft / placed / not published.
2. **The reference dimension used to derive sizes, and its source**, marked `[queried]` or
   `[prior: <name>]`.
3. **The derivation arithmetic** — one line per derived number.
4. **Authored bounds, measured**, and the tool that measured them.
5. **Part count**, broken down by primitive.
6. **Lens, camera prim path, the camera world point and how it was resolved, and standoff
   distance.**
7. **Angular subtense and frame fraction**, with the arithmetic shown.
8. **Occlusion result**, with its bounding-box caveat attached.
9. **Census result** — rogue count, the three state buckets, any near-miss pairs.

## Procedure

1. Resolve the stage with `get_current_usd_stage`.
2. Measure the assembly root with `get_prim_bounds`; compute size as `max - min`. If it returns
   `None`, stop measuring and report an unresolved payload.
3. Put the derived dimension and the measured dimension side by side.
4. Aggregate the subject prims with `get_bounds_centroid`; note `missing` and `sources`.
5. Get camera paths from `list_cameras_on_stage`, intrinsics from `get_scene_snapshot`, and the
   camera's world point from `get_prim_transform` plus the ancestor-identity check in section 1.
   Take standoff from `get_distance_between`.
6. Compute angular subtense and frame fraction yourself; show the arithmetic.
7. Run `check_camera_los` with `camera_point` from step 5 and `subject_aabb` set to the
   aggregate AABB; attach the bounding-box caveat to whatever it returns. If the camera's world
   point could not be resolved, say so and skip the check — never guess a point to have
   something to pass.
8. Run `list_blockout_tags`; report `untagged_dprims`, all three `states` buckets, and every
   `near_misses` pair. Optionally dry-run `plan_blockout_sweep` and report `flagged`.
9. **Emit the approval block and STOP.**

Step 9 is a hard stop. **Verification is not authorisation.** A `confirm` on an approval block
confirms the numbers were read — it does not authorise a publish, a sweep, or any further
write. Publishing has its own gate: see the `assembly-publish` skill for what happens next.
