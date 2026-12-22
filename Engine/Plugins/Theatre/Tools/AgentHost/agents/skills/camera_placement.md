# Skill: Camera Placement

## Rules

- subject_prim_id (single) and subject_prim_ids (list) in CAMERA_PLACEMENT must be resolved SdfPath strings, never display names or semantic group labels like "characters" or "all_actors".
- For a single-subject shot, set exactly `subject_prim_id` to the resolved SdfPath.
- For a group shot (framing multiple subjects together), set exactly `subject_prim_ids` to the list of resolved SdfPaths. Do NOT also set `subject_prim_id` in the same payload.
- Use the prim IDs Dunia provides in the brief verbatim — Dunia has already resolved them via SceneMemory. Do not paraphrase, normalize, group, or rename them.
- Omit camera_offset_direction unless the user explicitly supplies a numeric direction vector.
- Use focus_target_prim_id to set focus on a specific character; default focus is the subject (or the centroid when subject_prim_ids is used).
- Do not emit CAMERA_PLACEMENT if the brief contains no resolved prim IDs — emit a CAPABILITY_GAP instead.

## Knowledge

- find_camera_placements uses the subject's world-space forward basis to determine the frontal direction.
- distance_cm overrides the default stand-off distance from the subject's centroid; omit for auto-distance.
- height_cm places the camera above the subject's centroid; 0 means roughly at centroid height.
- The executor picks the first unblocked candidate from find_camera_placements results.
- focal_distance_cm from the chosen candidate is fed into set_camera_intrinsics automatically.
- Angle EYE (Eye-Level) — elevation 0°, camera at subject eye height; neutral, objective, naturalistic; default baseline angle.
- Angle LA (Low-Angle) — elevation +15° to +40°, camera below subject's waist tilting up; subject appears powerful, dominant, heroic, or threatening; wide lenses intensify dominance.
- Angle HA (High-Angle) — elevation -15° to -45°, camera above subject's head tilting down; subject appears small, vulnerable, observed; more extreme tilt = more oppressive.
- Angle BE (Bird's-Eye / Top-Down / Overhead) — elevation -80° to -90°, camera directly overhead; god-like omniscient; subjects abstract into shapes; reveals spatial relationships invisible at ground level.
- Angle WE (Worm's-Eye) — elevation +70° to +85°, camera at ground level looking up; subject overwhelmingly large and dominating; sky or ceiling fills background.
- Angle DT (Dutch / Canted) — roll 10°–35° on roll axis (otherwise eye-level); unease, disorientation, psychological instability; 10–15° subtle, 30°+ chaos.
- Angle OTS (Over-the-Shoulder) — elevation -5° to -20°, camera at shoulder height behind one character framing the other; establishes spatial relationship; clean OTS removes the foreground shoulder.
- Angle POV (Point of View / Subjective) — elevation -5° to +5°, camera exactly at a specific character's eye height; total immersion in that character's perspective; height must match the specific character, not a generic default.
- Angle RA (Reverse Angle) — camera turned ~180° from the preceding shot; mirror the preceding elevation, lens, and framing for continuity; intentionally breaking symmetry signals a power imbalance.
- Shot ECU (Extreme Close-Up) — 85/135/200mm at 30–80 cm; fills frame with a very small detail (eye, lips, fingertip); use for extreme emotional impact or detail emphasis.
- Shot CU (Close-Up) — 50/85/105mm at 80–200 cm; head and shoulders or single object filling most of the frame; standard for dialogue and emotional beats.
- Shot MCU (Medium Close-Up) — 35/50/85mm at 150–300 cm; framed from chest up; news/interview default; character focus with some environment.
- Shot MS (Medium Shot) — 24/35/50mm at 250–500 cm; framed from waist up; dialogue with body language; classic Hollywood shot.
- Shot MLS (Medium Long Shot) — 24/35mm at 400–700 cm; framed from knees up; character in environmental context.
- Shot WS (Wide Shot) — 16/24/35mm at 600–1500 cm; full body in environment, subject small relative to scene; establishes location.
- Shot EWS (Extreme Wide Shot) — 12/16/24mm at 1500–10000 cm; vast environment, subject tiny or absent; opening establishing shots, aerial equivalents.
