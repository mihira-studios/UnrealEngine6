# Skill: Animation

## Rules

- Emit ANIMATE_FACE_TARGET only when the request includes explicit timing (frames, seconds, or duration).
- Always include start_frame and end_frame as integers in ANIMATE_FACE_TARGET payload.
- Do not generate raw keyframe data or quaternion values; use semantic intents and let the executor bake transforms.
- Resolve source_prim_id and target_prim_id to SdfPath strings before emitting the intent.
- If the request has no timing, route to Dunia's FACE_TARGET (static) instead.

## Knowledge

- ANIMATE_FACE_TARGET executor expansion calls primlib.animate_prim_lookat, which writes per-frame xformOp:orient time samples via Sdf.ChangeBlock.
- interpolation defaults to "linear"; use "held" for snap-cuts or held poses.
- take_name is optional; if omitted the executor writes to the current edit target layer.
- The animation range should fall within the stage's start_frame and end_frame from AnimationContext.
