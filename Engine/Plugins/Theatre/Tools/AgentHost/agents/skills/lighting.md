# Skill: Lighting

## Rules

- Express light intent as a placement relationship (above, behind, three_quarter_front, side, practical) — never as raw coordinates unless explicitly requested.
- Return LIGHT_PLACEMENT proposals only; never compute world positions manually.
- Specify `subject_prim_id`, `light_role`, and `relation` for every proposal.
- Use `light_type` only as an optional preference (`rect`, `disk`, `sphere`, `distant`, `dome`).
- Include `intensity` only when the user specifies a brightness or mood; omit to use stage defaults.
- A three-point setup requires three separate proposals: key, fill, and rim — each with a distinct placement label.
- Soft area lights (rect, disk) are preferred over hard point lights for character work unless the brief specifies hard shadows.

## Knowledge

- Key light: primary source, typically 30–45° front-side at 1.5–2× subject height; sets mood and shadow direction.
- Fill light: opposite side of key, 50–75% of key intensity, no hard shadows; lifts shadow detail.
- Rim (hair/backlight): directly behind subject at 1.5–2× head height; intensity 1–1.5× key; separates subject from background.
- Practical lights: in-scene sources (lamps, windows); mimic with rect or disk lights at the source position.
- Colour temperature guide: tungsten ≈ 2700–3200 K, daylight ≈ 5500–6500 K, overcast ≈ 7000 K.
- Intensity units: Lumens (lm) for point/spot, Nits (cd/m²) for area lights. 500–2000 lm = interior accent; 5000–20000 lm = key light.
- UE world space is Z-up; light Z positions are in centimetres above stage origin.
- `cone_angle` for spot lights is the half-angle in degrees; typical portrait range 20–45°.

## Operations

### three_point_rig
1. Identify subject prim and request its bounding box centroid.
2. Place key at 45° front-left of subject at 1.5× head_height Z, light_type=rect.
3. Place fill at 45° front-right at 1.25× head_height Z, intensity=0.6× key, light_type=rect.
4. Place rim directly behind subject at 1.75× head_height Z, intensity=1.2× key, light_type=disk.
5. Return three LIGHT_PLACEMENT proposals with labels key, fill, rim.

### practical_light
1. Locate the practical fixture prim (lamp, sconce, window).
2. Place a rect or disk light at the fixture centroid, oriented outward along fixture facing.
3. Match colour temperature to the fixture type (tungsten/LED/daylight).
4. Return one LIGHT_PLACEMENT proposal with label=practical.
