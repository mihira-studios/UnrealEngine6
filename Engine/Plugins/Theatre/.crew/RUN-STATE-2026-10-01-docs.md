# RUN-STATE 2026-10-01 — shot-render docs fold-in (docs-writer)

Scope: docs 56–61 in `.crew/design/`. Docs only; no code, no git. Source of truth: `CHECKPOINT-2026-09-28-shot-render.md`
(2026-10-01 sections), `RESEARCH-S5-mrg-graph-api.md`, `design/63-deferred-S4-cryptomatte.md`, plus the lead's
2026-10-01 answers 1, 3, 4, 5, 6 and the "accepted known issues" line (relayed by the main agent).

Two further lead rulings arrived mid-run (coordinator message): "adrs stand ratified" (ADRs 58/59/60 RATIFIED
2026-10-01; 60 for naming only, mechanism DEFERRED with S4) and "GO" (Phase 0 gate RULED GO; Phase 1 is next active).
These REPLACE the earlier "GO gate is the next lead decision" wording.

Order: 58 -> 59 -> 60 -> 57 -> 61 -> 56. Appended after each file.

## Done
- **58 (ADR manifest)**: status PROPOSED -> RATIFIED ("adrs stand ratified"); example JSON gained `world.map`/`gameMode`
  semantics and `preset.{motionBlur,toneCurve,beautyLayerName,depthChannels}`; new semantics bullets (render level Q6,
  no-pawn game mode, motionBlur, toneCurve + viewing consequence, EXR conventions + rewrite mechanism as MAIN AGENT's
  decision, child constants incl. priming/flush/NeverSave, bDiscardOutput output check); consequences. Settings class
  corrected to TheatreRender module, `[/Script/TheatreRender.TheatreRenderSettings]`, `bMotionBlur`.
- **59 (ADR output path)**: PROPOSED -> RATIFIED; S1b PROVEN cited; layout gains `render_result.json`, crypto marked
  deferred; new "EXR conventions" (multi-part, parts beauty/depth Z/normal, ZIP, rewrite mechanism = main agent's
  decision, Nuke compat consequence, file-name caveat); new "Completion marker" section (exit-code 3 collision noted);
  "Implementation conflicts" (priming-file delete, spike bOverwriteExistingOutput=true, EXR rewrite vs never-delete/
  never-overwrite) left UNRESOLVED; stale ADR 58 note resolved; known-issues pointer.
