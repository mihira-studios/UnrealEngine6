---
name: camera-conventions
description: The coordinate, orientation and aiming conventions every camera operation on a Theatre stage depends on. Invoke before placing, aiming, moving or re-framing a camera; before computing a camera position from a subject's facing direction; whenever a rotation, quaternion or "look at" is involved; and whenever you are about to reason about which way a character or prop is facing. Getting these wrong produces a camera that is confidently, silently pointed at nothing.
---

# Camera conventions

Every failure this file prevents has the same shape: the operation succeeds, the
numbers look reasonable, and the camera is aimed somewhere else. Nothing raises.

## 1. Space — UE Z-up, centimetres

Everything crossing the Theatre tool boundary is in **Unreal** conventions:

- **X** = right, **Y** = forward, **Z** = up (world up)
- **centimetres**, left-handed

Every position and rotation a Theatre tool returns is already in this space, and every
value you pass back must be. Theatre owns the USD↔UE conversion internally — you never
handle USD-native coordinates, and you never pre-convert. A hand-conversion is applied
twice and lands the object at the right size in the wrong orientation, with no error.

## 2. Aiming — never compute the quaternion yourself

Two tools, and which one you use depends only on whether the camera exists yet:

| Situation | Call |
|---|---|
| Both camera and target are prims on the stage | `get_look_at_angle(stage, from_prim, to_prim)` |
| The camera is NEW and not yet placed | `compute_camera_look_at_ue(from_x,from_y,from_z, to_x,to_y,to_z)` |

Both return `{w, x, y, z}` in the UE camera convention. **Copy it verbatim.** Do not
round it, do not reorder it, do not "simplify" it.

**Never author an identity rotation** — `{w:1, x:0, y:0, z:0}` — unless a tool actually
returned that. Identity points the camera down its default axis, so the subject is
off-frame entirely. It is the single most common way a camera ends up aimed at nothing,
because identity is what you get by leaving the field alone and it looks deliberate.

Do not compute camera quaternions by hand. Reading four numbers and judging where they
point is something people do badly and tools do exactly.

## 3. Facing — TWO conventions live behind one tool

`get_prim_basis_vectors` returns unit `{forward, right, up}` in UE coordinates. What
those axes ARE depends on the prim type:

| Prim | forward | right | up |
|---|---|---|---|
| `UsdGeomCamera` | **+X** | +Y | +Z |
| **Everything else** — characters, props, environment | **+Y** | **−X** | +Z |

The second row is the **Maya rig convention**: Theatre content originates in Maya, where
rigs are authored facing local +Y. Read a character's basis as +X-forward and you report
it 90° out — and a camera placed from that reading is 90° out with it.

So: **query the facing, never assume it.**

1. Call `get_prim_basis_vectors(stage_path, prim_path)` for any named subject.
2. Pass `forward[0]` and `forward[1]` into whatever consumes a facing direction.
3. **Do not assume a subject faces +Y.** It is the convention the rig was authored in,
   not the direction the prim is pointing after placement — those are different things,
   and a scene where every character happens to face +Y is a coincidence, not a rule.

If the basis query fails or the prim path is unknown, fall back to `forward = (0, 1)` and
**say so in your notes**. A silent fallback is the failure this section exists to stop.

## 4. Height and angle type

Camera height is a Z coordinate in UE cm, and it is supplied, not guessed.

- When a height is given, use it **exactly**. Do not round it to a "sensible" number and
  do not default to eye height (~170 cm) because the given value looks unusual.
- **High angle / bird's eye:** camera Z must sit above the primary subject's Z. If the
  supplied height does not, use it anyway and record the discrepancy — the supplied value
  is someone's decision, and quietly overriding it hides theirs behind yours.
- **Low angle / worm's eye:** expect a camera Z below roughly 100 cm.

## 5. What goes wrong silently

Everything in this file, which is why it is a file:

- an identity rotation — subject off-frame, no error
- a hand-converted coordinate — double-converted, right size, wrong orientation
- a `+Y`-forward assumption on a camera, or `+X` on a character — 90° out
- a rounded or defaulted height — a shot that reads as nearly right
- a basis-query failure swallowed — the fallback becomes the answer

None of these raise. None are visible in a returned value. The only defence is doing the
query rather than the estimate, and stating the number you used.
