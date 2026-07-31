---
name: Theatre Plugin — Architecture & Context
description: Theatre plugin overview, USD layer operations, active tickets, and bb3/tg63 pipeline context
type: project
---

Theatre plugin lives in Engine/Plugins/Theatre. Dispatch system, USD layer ops.

Active tickets: TTR-125 (RemoveCameraTake), TTR-203 (referenced elsewhere).

**bb3 recomposition project (2026-04-02):**
- Source assets: J:/bb3/publish — 344 asset directories, 191 fully complete (usda + luk + geo)
- Template: J:/tg63/publish/characters/heroes/bhalla — 4-layer bhalla pattern
- Target: T:/bb3/publish (mirroring J: directory structure)
- Key finding: ~153 asset dirs are incomplete (geo-only or empty placeholders); only complete assets are in scope for recomposition
- bb3 uses a flat luk/vNNN versioning scheme; bhalla uses luk/base/vNNN with a separate mat/base/vNNN usdc layer
- See project_bb3_recomposition_plan for full plan details

**Why:** Recomposing bb3 assets to match tg63/bhalla's layered structure for pipeline consistency.
**How to apply:** When asked about bb3 recomposition or the bhalla template, use this as context.
