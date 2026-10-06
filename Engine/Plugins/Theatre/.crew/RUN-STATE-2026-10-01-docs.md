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
- **60 (ADR Cryptomatte)**: split status: naming RATIFIED (items 1, 2, 4), mechanism (item 3) DEFERRED with S4 -> doc 63;
  Nuke re-hash still UNVERIFIED; Q10 still OPEN; item 3 annotated with doc 63's coexistence point + ADR 59 rewrite
  interaction.
- **57 (architecture)**: header + provenance quotes; new "2026-10-01 rulings and findings" section (ruling table, 5 accepted
  known issues, S5/S6/S7/S1b/S1d/S3 findings, design changes: settings class to TheatreRender, new child obligations);
  inline annotations: editor-route items 2/3/4 + unresolved (i)-(iii), CurrentTimeInRoot item closed (bDiscardOutput), §6 step 4
  annotation, module table, §7 Q6 RULED, §8 rows (EXR/colour, resolution config + proven, graph proven, motion blur, priming),
  §9 AC3'' with S6 numbers + caveats, §10 exit-3 collision, §12 S7 cost, §13/§14 state, Q3/Q6/Q10 rows, F3 row, S4 deferred.
  Later mid-run: verified results folded (render level log, scene-linear max 2.6 / 13-31% >1.0, EXR header, rewrite 37 ms/frame).
- **61 (plan)**: status block + 2026-10-01 update; Phase 0 status table for every row (S1, S1b, S1c, S1d, S2, S3, S3b, S3c, S3d,
  S4, S5, S6, S7); gate section RULED GO ("GO") with evidence table (criteria 1,2 no result recorded; 3-6 partial) and an explicit
  note that the quote does not say which criteria were waived; Phase 1 marked next active; P1.6 reworked (TheatreRender,
  Config=Theatre, RenderLevel, bMotionBlur); P1.5/P3.1/P3.2/P3.3/P4.3 annotated; NEW P3.5 (EXR rewrite) and P3.6 (hardening);
  risks annotated + 13 new risk rows; "Accepted known issues" K1-K5; "Owed verification"; "Next decisions"; Q3/Q6/Q8/Q10/Q11
  rows; "Ratified 2026-10-01" assumptions block (which PROPOSED items the ADR ratification covers).
- **56 (brief)**: one 2026-10-01 status bullet + 3 one-line supersede pointers (line 3 "plan only", Q3 fallback OPEN, Q6 DEFERRED).

## Unresolved / contradictions (also in the final report)
1. GO ruled while gate criteria 1-2 have no recorded result and 3-6 are partial; the quote doesn't say what was waived.
2. ADR 59 "never delete / never overwrite" vs priming-file deletion, spike bOverwriteExistingOutput=true, EXR rewrite.
3. Exit 3 on successful (crashing) run collides with contract code 3 = validation mismatch.
4. Plan S1c wanted marker as `render_manifest.json` status; ADR 58/59 make manifest immutable; docs use `render_result.json`.
5. Beauty tolerance measured pre-scene-linear; S6 not re-run after first-frame fix.
6. P1.6 originally placed the settings class in TheatreRenderEditor / Config=Editor; now TheatreRender / Config=Theatre (coordinator).
7. Relationship of render_result.json to render_status.json final state not specified.
8. Q10 and AA method remain open.

## Status: COMPLETE (all six docs + ledger).
