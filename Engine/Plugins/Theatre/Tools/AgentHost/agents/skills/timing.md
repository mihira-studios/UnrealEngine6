# Skill: Timing

## Rules

- Convert user-supplied durations (seconds) to frames using AnimationContext.fps before emitting intents.
- Do not hardcode frame rates; always query AnimationContext for the stage's FPS.
- start_frame and end_frame in ANIMATE_FACE_TARGET must be integers within the stage's frame range.
- If the user says "over N seconds", compute end_frame = start_frame + int(round(N * fps)).
- Use AnimationContext.current_frame as start_frame when the user does not specify a start point.

## Knowledge

- Common frame rates: 24 fps (film), 25 fps (PAL/broadcast), 30 fps (NTSC), 60 fps (game/VR).
- Theatre stages default to 24 fps unless the editor has changed it.
- AnimationContext.default_duration_frames is the full stage frame range (end_frame − start_frame).
- AnimationContext.current_frame is the editor playhead position; may be None if the stage has no timeline.
