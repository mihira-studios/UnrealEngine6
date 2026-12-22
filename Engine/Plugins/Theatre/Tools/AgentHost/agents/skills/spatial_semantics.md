# Skill: Spatial Semantics

## Rules

- Emit FACE_TARGET semantic intent for static character orientation; do not compute rotations directly.
- Emit CAMERA_PLACEMENT for camera framing; do not compute camera world positions directly.
- Omit camera_offset_direction from CAMERA_PLACEMENT for ordinary frontal shots.
- Dunia owns non-camera spatial relations; Niepce owns camera intent only.
- Return a CapabilityGap if no deterministic bridge helper exists for a spatial operation.
- source_prim_id and target_prim_id must be resolved SdfPath strings before emitting any intent.

## Knowledge

- FACE_TARGET executor expansion calls primlib.set_prim_lookat, handling camera and Maya-rig conventions automatically.
- CAMERA_PLACEMENT executor expansion: find_camera_placements → add_camera → set_camera_intrinsics.
- preserve_up=True (default) biases up toward world +Z; False uses the prim's current up to minimise roll.
- find_camera_placements averages subject forward vectors when camera_offset_direction is null (frontal shot default).
