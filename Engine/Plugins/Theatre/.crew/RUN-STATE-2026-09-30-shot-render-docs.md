# RUN-STATE — shot-render docs fold-in

## Run
Shot-render docs fold-in, 2026-09-30, documentation only.

## Steps
1. architect: verify doc 57 and fold in rulings — DONE
2. docs-writer: fold rulings into docs 56, 58, 59, 60, 61 — DONE

## Files touched
- `.crew/design/57-architecture-shot-render.md` (edited in place)
- `.crew/design/56-brief-shot-render.md` (status block + inline supersessions)
- `.crew/design/58-ADR-render-manifest-schema-v1.md`
- `.crew/design/59-ADR-render-output-path-convention.md`
- `.crew/design/60-ADR-cryptomatte-id-naming.md`
- `.crew/design/61-plan-shot-render.md`
- `.crew/RUN-STATE-2026-09-30-shot-render-docs.md` (this ledger)

## Summary
Step 2: folded the 2026-09-30 rulings (Q1-Q8, n+1, Q6 deferred, sub-frame constraint) and doc 57's verified findings into
56/58/59/60/61. Superseded text annotated or struck through, not deleted; ADRs 58-60 stay PROPOSED. Plan 61 gained
S3b/S3c/S3d/S1c, F-D, new risks, Q11, a Status column, and a Ratified/Still-PROPOSED split.

## Step 1 summary
Step 1: 27 source-citation/behaviour corrections in doc 57, plus 8 new source findings (S-A..S-H). The biggest is
S-A: MRQ adds a sub-frame centering offset to every SyncDataSourceTime call, which conflicts with a literal
"reject non-integer" rule. The mechanism needs a lead ruling.

## Hand-off notes for step 2 (docs-writer)
- Only lead quotes allowed: the Q4, Q6 and sub-frame verbatim strings and the word "fine" (see doc 57, "2026-09-30 rulings and findings").
- ADR 58: `interpolationType` rationale ("sub-frame motion-blur sample") no longer applies to v1; the field stays.
- ADR 60: `UMovieGraphObjectIdNode` is `final` and `MoviePipelineObjectIdUtils.h` is Private (S-F).
- Plan 61: new phase-0 rows (cam_<scope> SetTime-only motion check, helper-sequence non-evaluation, exit-code delivery, skel-lag S3), Q4 unblocks P3.2, Q6 deferred to before P4, S-A new open question.

## Step 3 (docs-writer) — DONE
Folded two lead rulings from `CHECKPOINT-2026-09-28-shot-render.md` ("RESUME HERE") into 56, 57, 59, 61.
- **Q11 RULED ("agreed"):** temporal 1 + ShutterTiming FrameCenter, reversing the ratified FrameOpen. Every FrameOpen
  reference in 56/57/61 struck and annotated. Doc 57 finding S-A marked resolved, with a new "Q11 verification".
- **Q9 RULED** ("no, create a separate repo called renders under the project. for eg: C:\projects\cor\renders\sc_01\....."; confirmed
  "go with {shot}/v###, repo -> directory"): renders at `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, plain directory.
  ADR 59 rewritten; path text propagated to 56/57/61.
- **Open finding (source):** FrameCenter offsets cancel (`MovieGraphCoreTimeStep.cpp:462, 764, 775`) but the arithmetic is
  float (`FrameTime.h:224-245`); exact at motion-blur 0.5 / 1000 ticks per frame, not guaranteed otherwise. Spike S3d logs it.
- **Not touched (out of write scope), still stale:** ADR 58 `outputDir` example (`:93`) and rule (`:121`) still say
  `{shotDir}/render/`. ADR 58's stage-actor rationale is fine.
- **New unruled items:** backup/sync of `renders/`; whether the `T:`-identity refusal applies to the render root.

## Step 4 (docs-writer) — DONE
Folded the "SPIKE RESULT (2026-09-30 evening)" section of `CHECKPOINT-2026-09-28-shot-render.md` into 56, 57, 61.
- **Warm-up RULED (lead: "agreed"):** first-frame emulation ON; struck `bEmulateMotionBlur=false` in 57 (§4, §8) and 61 (P3.3,
  assumption 8, new 8b).
- **Whole-frame rule = MAIN AGENT'S DECISION (not a lead ruling):** snap to `round(time)`, log residual, hard-fail only on
  non-integer `CurrentTimeInRoot`. Closes S-A / Q11 float caveat. Open at build: `CurrentTimeInRoot` reachable from a
  `UMovieGraphDataSourceBase` subclass.
- **Scene assembly corrected** (57 §3 + §6 step 4, 61 P3.2 + risk): clips layer inserted at index 0 in memory, never saved.
- **Exit code (Finding C):** completion marker primary, exit code secondary (57 §6/§10, 61 S1c/P3.2/risk). Finding B risk
  row; Finding D one paragraph in 61 Phase 0. Phase 0 spike marked DONE with what it proved.
- **Unresolved / not touched:** CLAUDE.md "Sequence Layer Layout" carries the same false scene.usda claim (out of scope);
  ADR 58 `outputDir` still stale (Step 3); S4, S6, S7, numeric S3 parity and `-game` exe identity (S1) were not
  covered by the PIE spike and remain open for GO.

## Step 5 (docs-writer) — DONE
Folded two lead rulings into 56, 57, 61 (documentation only, no git, no builds).
- **Child route RULED (lead: "it will *have* to be the editor route."):** child = stock `UnrealEditor.exe`, editor mode + PIE, NOT
  `-game`. Marked SUPERSEDED: F1, S2, P1.4 (obsolete/closed, kept for history), S1 rewritten (exe + command line logged, boots with
  Theatre enabled and the render flag), S3 shrunk to child-editor vs lead-editor parity, Phase 0 title, GO gate item 5, F-A promoted
  from fallback to the ruled route, Q5 rationale, 57 §2.1 / §6 steps 3 / §11 / §12 / §13, brief 56 `-game` lines.
- **Four editor-route risks added (main agent's recommendations, NOT lead rulings):** (1) Theatre modules load in the child,
  bridge port 7878 contention, `-TheatreRenderManifest` flag per module (new Phase 0 row S1d); (2) two editors on one `.uproject`,
  child never saves, audit `Saved/`/Config/autosave; (3) Q6 pulled into Phase 0, rec unsaved `Template_Default` level, still
  DEFERRED; (4) ~1.5 min boot, accept for v1, measure in S7.
- **Shot-wise only RULED (lead: "i would prefer that, at all times, we are able to render only shot-wise"; interpretation and
  recommendation confirmed: "you got em all right"):** unit = exactly one clip window; no scene/multi-shot range; cross-boundary
  ranges refused (new plan P2.4, doc 57 V13 and §4 subsection); N shots = N independent MRQ shots, own warm-up and `v###`, run
  sequentially in one child, per-shot failure reporting; whole-sequence playblast = later concat, not a render mode. Scene
  1085-frame figure annotated as resolver sanity only. Spike evidence cited (frames 350..370 span the 361 cut; 361 ghosted).
- **Unresolved (not decided):** (i) editor-mode render trigger without Python (spike used `-ExecutePythonScript` + console cmd;
  doc 57 §6 assumes `-MoviePipelineLocalExecutorClass` + `?game=`; "no Python" claims in §1/§7 unverified); (ii) TheatreMeshTranslator
  now loads in the child, so Q2 "not shipped" no longer holds by construction; (iii) stock `UnrealEditor` target never built in
  this tree before the spike; (iv) Theatre card/mark/path helpers now load in the child, AC6 "no viewport UI" needs the S3 visual A/B.
- **Still stale, out of scope:** ADR 58/59/60 and CLAUDE.md may carry `-game` wording; not touched (write scope 56/57/61 + this ledger).

## Step 6 (docs-writer) — DONE
Folded the Q8 reversal (lead: "ok, do this, but see if you can make this configurable; pretty sure this is not a one way gate").
Docs only, no git, no builds. ADR 58 stays PROPOSED.
- **56:** Q8 status bullet struck and replaced. No acceptance criterion names a resolution; none changed.
- **57:** lead-rulings table (Q8 struck, Q8' added), new preflight rule V14, §8 Resolution row rewritten (settings, modes, evidence,
  rejected constrain-aspect-off alternative), §14 closed list.
- **58:** example JSON: `preset.resolution` removed, per-shot `output.resolution` + `output.resolutionPolicy` added; frozen-semantics
  bullet (child validates positive/even, never reads settings); rejected alternative and Consequences annotated.
- **61:** Q8 row RULED/REVERSED, new row P1.6 (`UTheatreRenderSettings`), P3.3, P4.1 (+V14 tests i-vi), P4.3, S5 acceptance
  (sc_01 = 1920x804, no bands), ratified item 7a, fourth-update note.
- **Judgment calls (mine, not lead words):** added `roundToEven` to `resolutionPolicy` (child needs it to enforce evenness);
  `output` object placed per shot beside `outputDir`; "round to even" defined as `round(H/2)*2` (gives 804 for sc_01);
  `anchor` recorded verbatim even in Explicit mode; V14 = number for the new rule.
- **Contradictions/risks found:** (1) ADR 58 Consequences said per-shot resolution = v2 bump; annotated (v1 unfrozen). (2) Plan P4.1 said
  "V1-V12" though V13 already existed; corrected to V1-V14. (3) Even rounding leaves ~0.13% aspect error (~1 px letterbox), so "no
  bands" means no visible bands. (4) Doc 57 §6 / other prose may still mention 1920x1080 elsewhere; grep found no other hits in 57.

## Constraint
Only `.crew/design/56-61` and this ledger may be written. (Step 3 scope: 56, 57, 59, 61 and this ledger.)
