# Brief: Light rig to USD (master)

Status: brief (design converged with the user 2026-10-14). **Nothing built.** Diagram: `66-lights-usd-export.drawio`.
Next: the open questions below, then a plan.

## Goal

Every light that lights a sequence lives as standard UsdLux in the sequence master, under `/world/{seq}/lightrig/`.
Theatre, Houdini, Maya, Nuke and Blender all read the same rig from the same place.

## Decisions made (user, 2026-10-14)

- **Scope:** the full rig, meaning Theatre's own lights plus Unreal-only lights.
- **Destination:** the master layer, not a separate `{seq}_lights.usda`. (A separate file was proposed first, then
  overruled: "we want to use to save it to master".)
- **The model:** a one-time move, not a repeated export. After the move, master is the only source of lighting, and
  lights are edited through Theatre.

## What goes in

| Source | Becomes | How |
|---|---|---|
| Theatre lights (Create Lights) | already in master | nothing to do |
| Point Light | SphereLight | Unreal's converter as is |
| Spot Light | SphereLight + cone (ShapingAPI) | Unreal's converter as is |
| Rect Light | RectLight | Unreal's converter as is |
| Directional Light (the sun) | DistantLight | Unreal's converter + **our brightness fix** |
| Sky Light | DomeLight + sky `.exr` in `master/lights/` | **our own step** |

**Unreal's converter** (`UnrealToUsd::Convert*LightComponent`, USDUtilities) handles light type, position, rotation,
Z-up → Y-up and cm → m. For point, spot and rect lights it also recomputes brightness into nits from size, shape and
cone angle.

## Findings in Unreal's converter (`Engine/Plugins/Runtime/USDCore/Source/USDUtilities/Private/USDLightConversion.cpp`)

1. **Sky, path only** (`ConvertSkyLightComponent`). It writes the HDRI's original import path
   (`AssetImportData->GetFirstFilename()`), never the pixels. A missing file becomes a dead path, with only a warning.
2. **Sky, rotation ignored.** `SourceCubemapAngle` isn't exported, so a rotated HDRI faces the wrong way.
3. **Sky, mode not checked.** `SourceType` isn't read: in captured-scene mode, a leftover cubemap is exported as the
   sky, with no warning.
4. **Sun, no normalize.** `ConvertLightComponent` writes the lux value as `intensity` (exposure 0) without
   `inputs:normalize`. Renderers that follow the standard read it as the radiance of the tiny sun disk, so the sun could
   come out thousands of times too dim. **Unverified in Houdini.**

## Our own steps

- **Sun:** set `normalize` on the DistantLight, or convert the value ourselves.
- **HDRI sky:**
  - export the cubemap's pixels to a lat-long `.exr` in `master/lights/`, referenced by a relative path;
  - carry the rotation over;
  - check the sky light's mode.
- **Procedural sky:** bake a 360° sky-only `.exr`, with the sun left out because it's already its own light. It's one
  snapshot per shot or per time-of-day change. Needed only if a show uses the procedural sky.

## Rules that come from using master

1. **Retire the originals.** After a light is written to master, remove or disable the Unreal light, or the scene is
   lit twice in the viewport and in renders.
2. **Lightless render level.** The render must start from a level with no sun or sky (today `UTheatreRenderSettings::
   RenderLevel` is `Template_Default`, which has both), so master is the render's only lighting.
3. **Edit in Theatre afterwards.** Theatre already writes light edits back to master (`TheatreDetailRegistry`, through
   `AUsdStageActor`). Per-shot tweaks go to the shot's edits layer, as transforms do.
4. **Re-run safely.** Each light is tagged with the Unreal light it came from, so running the move again updates that
   light rather than duplicating it.
5. **Write path:** through Theatre's Python handlers (`theatre_dispatch`, for example an extended
   `primlib.add_light`), keeping the rule that USD writes go through Python. Writing straight from Unreal's C++
   converter would need the lead's OK.

## What doesn't carry over

- **Sky atmosphere, fog and clouds:** these have no USD form. They stay in Unreal (render level), and master carries a
  note saying they exist.
- **Auto-exposure:** renders adjust exposure frame to frame, so there's no single number to match. Lock exposure in the
  render.
- **Renderer differences:** Karma, Arnold and RenderMan read the units a little differently. Expect one exposure
  adjustment per show, not one per light.
- **Light functions, IES profiles and shadow settings:** these come across partly or not at all.

## Prerequisites

1. Lock exposure in Theatre renders.
2. Run a 10-minute Houdini test of the sun's brightness, with and without `normalize`.
3. Decide which Unreal lighting counts: the render level's or the editor level's. Today they differ, and editor
   lights don't reach the render.

## Order of work

1. Lock exposure, and make the render level lightless.
2. Move point, spot, rect and sun lights into master, with source tags, and retire the originals.
3. Test in Houdini to confirm positions, colours and the sun's brightness.
4. Add the HDRI sky export.
5. Add the procedural sky bake, only if a show needs it.

**Effort:** step 2 is small, step 4 medium, step 5 the largest.

## Open questions

1. Is the "Unreal lighting" the render level's or the editor level's?
2. How is the move triggered: a button, automatically on render, or both?
3. Do shows use an HDRI sky, a procedural sky, or both?
4. The lead's sign-off is needed on the write path (Python handlers versus C++).

## Risks

- **Sun brightness** is unverified until the Houdini test.
- **Sky orientation:** Unreal's and USD's lat-long conventions may differ by a fixed rotation, which needs checking on
  one HDRI.
- **Double lighting** if the originals or the render level's lights aren't retired.
- **Time of day:** a procedural sky bake is static, so a sky that changes within a sequence needs per-shot handling.
