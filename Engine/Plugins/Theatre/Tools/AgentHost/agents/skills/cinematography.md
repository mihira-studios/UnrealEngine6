# Skill: Cinematography

## Rules

- Express camera framing intent as a subject relation (front, behind, profile_left, profile_right, over_shoulder, aerial) — never as a coordinate vector unless explicitly requested.
- Do not set camera_offset_direction for ordinary frontal or profile shots.
- Return CAMERA_PLACEMENT proposals only; never compute camera world positions manually.
- Include focal_mm only if the user specifies a lens or shot style; omit it to use the stage default.

## Knowledge

- Wide angle: ≤ 35 mm. Normal: 40–60 mm. Telephoto: ≥ 85 mm. Portrait standard: 85–135 mm.
- f/1.4–2.8 gives shallow depth of field (portrait, close-up). f/5.6–11 gives deep depth of field (landscape, group).
- Over-shoulder shots: camera behind and slightly to one side of the near character, focused on the far character.
- Aerial shots require height_cm well above the subject's bound_max.z.
- Profile shots place the camera to the left or right at roughly head-height.
- Lens 12mm — ultra-wide; horizontal FOV 122°; f/2.8–22; extreme distortion, immersive, disorienting; use sparingly.
- Lens 16mm — ultra-wide; horizontal FOV 96°; f/2.8–22; wide immersive establishing shots; some barrel distortion.
- Lens 24mm — wide; horizontal FOV 74°; f/1.4–22; spacious cinematic wide; small edge distortion.
- Lens 35mm — normal-wide; horizontal FOV 54°; f/1.4–22; classic cinematic wide; close to human peripheral vision; very natural.
- Lens 50mm — normal; horizontal FOV 40°; f/1.4–22; closest to human eye; neutral, the "invisible" lens.
- Lens 85mm — portrait; horizontal FOV 24°; f/1.4–16; classic close-up lens; flattering compression, beautiful bokeh.
- Lens 135mm — telephoto; horizontal FOV 15°; f/2.0–16; strong compression, very shallow DOF, subject isolation.
- Lens 200mm — telephoto; horizontal FOV 10°; f/2.8–16; extreme compression, sports/wildlife style, very narrow FOV.
- Aspect 1.33:1 (4:3 Academy) — h_aperture 20.955mm, v_aperture 15.7163mm; classic Academy ratio, vintage film look.
- Aspect 1.78:1 (16:9 HD) — h_aperture 23.8mm, v_aperture 13.365mm; standard HD television and streaming.
- Aspect 1.85:1 (Flat widescreen) — h_aperture 23.8mm, v_aperture 12.865mm; standard US theatrical widescreen.
- Aspect 2.20:1 (70mm) — h_aperture 23.8mm, v_aperture 10.818mm; 70mm large-format cinema.
- Aspect 2.39:1 (Anamorphic Scope) — h_aperture 23.8mm, v_aperture 9.958mm; cinematic anamorphic widescreen; epic, theatrical.
