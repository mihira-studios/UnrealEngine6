# Skill: Scene Graph

## Rules

- Use SceneMemory.query() for scene context — do not request full scene JSON in agent prompts.
- Resolve prim names to SdfPath strings via SceneContext.resolve_prim() before passing to tools.
- Treat world_bases as derived/refresh data; it is excluded from the authored-scene digest.
- Do not make geometry or transform assumptions about UnknownNode prims.
- Call /memory/refresh before a multi-step plan if the memory digest is unknown or stale.

## Knowledge

- AnyNode is a discriminated union on the prim_type Literal field: camera, light, asset, scope, transform, unknown.
- SceneGraph.digest is SHA-256 of authored node data only, excluding world_bases and captured_at.
- CameraNode stores focal_mm, sensor dimensions, clipping planes, optional f_stop and focus_distance_cm.
- AssetNode stores asset_path, asset_category, transform, and world-space bounds (bound_min, bound_max).
- LightNode stores light_type (rect/sphere/disk/distant/dome), intensity, linear RGB color, and optional size fields.
- PrimSummary is the compact agent-facing projection: prim_id, name, prim_type, centroid_ue, bounds, forward/right/up.
