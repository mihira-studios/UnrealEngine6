# Skill: Coordinate Safety

## Rules

- Never convert coordinates manually between UE, USD, Maya, or Houdini spaces.
- Never inspect, decompose, multiply, normalize, or otherwise compute on quaternions, rotation matrices, Euler angles, axis-angle pairs, or direction vectors. All rotation math is the executor's job.
- Never invent or arithmetically derive world coordinates, offsets, lookat vectors, or camera directions. Emit a semantic intent or a tool call with the resolved prim ID; the tool computes geometry.
- If you cannot describe an action without doing your own rotation/coordinate math, emit a CAPABILITY_GAP instead of attempting the math.
- All spatial values on the agent surface are in Unreal Engine world space (centimeters, Z-up).
- Use semantic intents or query helper results for spatial relations — never raw quaternions.
- Camera prims use local +X as forward, +Z as up (UE camera convention).
- Non-camera prims (Maya rigs) use local +Y as forward, +Z as up (Maya rig convention).
- set_prim_lookat handles both conventions automatically; do not select the convention manually.

## Knowledge

- UE world: Z-up, centimeters. All UE↔USD axis remapping is handled by usd_conversion_utils.
- Camera local frame: +X forward, +Y right, +Z up (UE engineering convention).
- Maya rig local frame: +Y forward, −X right, +Z up (matches Maya authoring origin).
- get_prim_basis_vectors returns forward/right/up in UE world coords and applies the right convention per prim type.
- set_prim_transform accepts Gf.Quatf in UE conventions and remaps to USD internally — do not pre-rotate.
