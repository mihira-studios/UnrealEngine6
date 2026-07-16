# Skill: USD Conventions

## Rules

- Use SdfPath strings as prim identifiers — never integer IDs.
- Do not assume a fixed stage up-axis; all tools handle both Y-up and Z-up stages.
- Always obtain the live stage via get_stage() — do not cache the stage object across calls.
- Write to the edit target layer unless explicitly authoring a specific layer.
- Use Sdf.ChangeBlock() when writing multiple time samples to batch USD change notifications.

## Knowledge

- Theatre stages are Z-up with centimeter units by default.
- Prim renames in the UE outliner are common; SdfPath strings remain the stable identity.
- Standard xform op order is Translate, Orient, Scale (TOS); SetXformOpOrder enforces this.
- xformOp:orient stores rotation as a Quatf in the prim's local frame.
- stage.GetEditTarget().GetLayer() gives the current edit target layer for Sdf-level writes.
