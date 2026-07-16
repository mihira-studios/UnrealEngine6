# Skill: Scene Context

## Rules

- Always resolve prim names to SdfPath strings via SceneContext.resolve_prim() before tool calls.
- Do not pass raw scene snapshot JSON to sub-agents; use compact PrimSummary projections.
- Prefer SceneMemory.query() over querylib.get_scene_snapshot for context enrichment.
- If SceneMemory has no data for the stage, call /memory/refresh before planning.
- Do not expose centroid or bound coordinates directly in agent briefs; summarise spatially.

## Knowledge

- PrimSummary provides: prim_id, name, prim_type, parent_id, centroid_ue, bounds, forward/right/up.
- SceneContext.resolve_prim() accepts both display names and SdfPath strings.
- AnimationContext provides fps, start_frame, end_frame, current_frame for building Ollie briefs.
- SceneContext falls back to bridge tool queries when SceneMemory has no data for the stage.
