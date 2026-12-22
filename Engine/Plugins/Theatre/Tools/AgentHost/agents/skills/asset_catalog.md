# Skill: Asset Catalog

## Rules

- Reference assets by T:/ or content-browser path, not by display name.
- Do not guess asset paths; resolve via Marco (asset catalog agent) or find_prims_by_name.
- asset_category is sourced from assetlib metadata — treat it as authoritative.
- Never construct an asset path by string concatenation; paths are opaque content-browser references.

## Knowledge

- Theatre assets originate from Maya; character rigs follow the Maya +Y forward convention.
- Asset paths are of the form T:/Characters/HeroName or /Game/Props/PropName.
- AssetNode.asset_category values include: character, prop, vehicle, environment, vfx.
- Marco is the read-only catalog navigator; it resolves names to prim_ids without stage edits.
