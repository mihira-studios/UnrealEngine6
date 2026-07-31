---
name: bb3 Recomposition Pipeline — Key Findings
description: Structural findings from reading bb3 and tg63/bhalla USD files; critical differences for the recomposition pipeline script
type: project
---

bb3 structure: def Xform "<asset>" kind=component, prepend references to luk/vNNN/<asset>_mat_vNNN.usda, def Scope "geo" with prepend payload to geo/vNNN/<asset>_geo_vNNN.usdc. Material bindings authored as over prims inside the top-level usda. Mat USDA is a flat composed Houdini export with inline shader graphs. No separate mat usdc.

bhalla structure: 4-layer stack — bhalla.usda (variantSet wrapper, payload per variant), bhalla_base.usda (component, payload to luk layer, custom attrs), geo/base/v001/bhalla_base_gpl_v001.usda (thin gpl wrapper around geo usdc payload), luk/base/v001/bhalla_base_luk_v001.usda (subLayers: [gpl usda, mat usdc]). Mat is a binary usdc at mat/base/v001/bhalla_base_mat_v001.usdc. Textures are JPG under mat/base/v001/textures/.

Critical differences: bb3 uses reference arc for mat; bhalla uses payload arc. bb3 geo is inline payload on Scope; bhalla wraps geo usdc in a gpl usda and subLayers it into luk. bb3 has no variant wrapper; bhalla has charType variantSet. bb3 mat USDA is inline shader network (usda); bhalla mat is binary usdc. bb3 tex are RAT/EXR under luk/vNNN/tex/; bhalla tex are JPG under mat/base/v001/textures/. bb3 top-level USDA has material:binding overs authored directly; bhalla does not.

**Why:** Captured during full file audit for recomposition planning session 2026-04-02.
**How to apply:** Use as authoritative reference when writing the recomposition script.
