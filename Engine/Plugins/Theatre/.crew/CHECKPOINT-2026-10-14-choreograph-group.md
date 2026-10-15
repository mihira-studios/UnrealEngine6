# CHECKPOINT 2026-10-14 (night) — RESUME HERE

## UPDATE 2026-10-15 (morning) — BETA FROZEN, deploying
- Shipped from `Theatre-3.3.0` @ `4d49afe` (PR #121 = TTR-561-Advanced-Animation merged in). Lead handles git. (A first build was
  made from Theatre-3.3.0 BEFORE the merge - no Route tests found; resolved by the PR merge + pull. Lesson: check the branch has
  the work - `Theatre.Route` tests present, no Foley ensure at start - before running the list.)
- Verified on the frozen build: automation 134 pass / 0 fail; GenAnim gate a0384c7a byte-identical; x5 mantle + vault OVERALL PASS
  (unchanged timings); rb_playback_check PASS; HurdleClipFacts: planner lands the hurdle 158.2 cm past the front ledge (was 123.7);
  vault walk-on CARRIES 177.5 cm/s (exit 385 -> legs 200 -> stop ramp for m003); Foley startup ensure gone.
- NOT run before the freeze (lead: "this is good enough"): x5_rb_identical with the forced reference
  (`py ".../x5_rb_identical.py" bake-20261014-135046.csv`); the course on the buttons with the route-baker/9 batch; the main chat
  after the chat refactor; the tray chat; any choreoGRAPH agent conversation on this build.
- Beta docs: `.crew/RELEASE-NOTES-beta-2026-10-15.md` (UNTESTED table), `.crew/BETA-2026-10-15.md` (cut + revert folders),
  `.crew/AGENT-PROMPTS-beta-2026-10-15.md` (prompts for users, tagged tested / untested / plans-only).
- Also landed after the night checkpoint: GenAnim-style marks (shared `TheatreMarkStyle.h`), review fixes (stop-ramp cap on the
  carried speed, kept-run-clip re-check, ease-up caps only the buried depth, chat sends keep the text/questions when no shot is open),
  media-panel click diag logs removed (3.3.0's mouse-enter/leave/tick diag logs remain), Foley tags -> `Config/Tags/TheatreFoley.ini`.
- Branding submodule pointer IS committed (160000); fresh clone: `git clone --recurse-submodules`, then Setup.bat.
- After the beta: collect beta feedback against the UNTESTED table; then grouped solves (DIRECTED) - punches/kicks: contact
  analysis of the paired takedown clips into a data file (lead's notifies as overrides), one-day spike first. Run-up acceleration
  for jumps still queued.

Supersedes CHECKPOINT-2026-10-13-traversals-jumps.md (its top UPDATE blocks are today's history). Nothing committed (no git
unless the lead asks). The lead builds and runs everything; agents never build. CLAUDE.md carries every ruling below.

## Standing rules (lead)
- Agents never build/run Unreal; reviewers report only (main agent triages + ASKS before applying). No git (agents slipped twice
  with read-only `git diff --stat` today - keep saying NO git at all in briefs).
- Full pasteable command blocks (CVar block + command), never deltas. Plain words, no slice codes. Never invent lead rulings.
- Test shot cor sc_02 sh002 (`.crew/scripts/test_target.py`); GenAnim gate sh001 md5 a0384c7a (`ru_gate_diff.py`). bb3 sq01 off-limits.
- Runsheet with full blocks: `.crew/RUNSHEET-2026-10-14.md` (gate, x5 mantle/vault, rb identical, buttons, course).
- Spawn gate hook: max 4 same-type spawns / 30 min; resuming an agent idle > 60 min is refused (spawn fresh); always pass model.

## Verified on lead builds today
- Held movement input through mantle/climb (top mark = PASS); legs from a top (climb height from the take-off surface); jumps +
  drops automatic, take-off BOOST (~40 cm apex), carry/flat fallback; Play/Record buttons (session-layer playback GO, kept-result
  reuse, Esc, batch); main-timeline Route rows; sprint gait; STheatreDropDownPill chevrons; "+ New take". Whole course plays on
  trailer_1 (sh002 blocks block_1/2/21/211): vault/hurdle, mantle walk+run, climb from a top, 300 cm gap jump, 350 cm drop, landing
  errors 0.000 cm. Gate a0384c7a, x5 vault/mantle, rb identical all PASS (before the route-baker/9 batch).

## UNBUILT — the next build (review running at checkpoint time; triage its findings, ASK the lead, then hand the build)
Route code version route-baker/9. Contents (backups under scratchpad\drift_base\ (+postfix8/9), chatwire_base, choreoagent_base):
1. Lead rulings ("Carry the speed", "Tolerate ~15%", "Ease it up now"): bake seeds the clip exit speed into the next walk
   (SeedPlanarVelocity); GRunClipEntryToleranceFrac 0.15; buried hand-back eased over 0.1 s (EaseUpOntoGround); hurdle landing
   from its last BackLedge/BackFloor window (LandingAlongCm); preview braking into a take-off follows the bake's cap curve
   (SolveCappedWalkTimeSec).
2. Vault suggestion `accept` payload = ComputeSuggestedPassAccept, shared by the tray and preview JSON.
3. Tray chat wired to Jeeves (context.surface "choreograph"); chat request/NDJSON code shared with docked + viewport chats.
4. One-line fixes earlier: ApexFlightSteps exact branch; run-mantle landing margin (GLandingFeetMarginCm 10); ignored automatic
   mantle/climb reports its own reason (not DT_PARTIAL_RESULT).
5. Agents repo (theatre-agents choreograph) rewritten to the traversal rulings (#top / suggestion: refs, vault_suggested warning
   - RATIFIED "Ratify all"); theatre_py skills rewritten, do_raycast + enforce_ground_clearance scope read, tools json regenerated.
Expected on rt_b27f14a4 (trailer_1): every traversal within ~0.5 fr of the preview (run 1 and all-run run 3); m003 hurdle
`CARRIES` + `HAND-BACK BURIED ... eased`; run mantle kept at ~500 cm/s; x5 vault GOAL arrives ~0.16 s earlier (expected).
First test: `Automation RunTests Theatre.Route.Clips.Traversal.HurdleClipFacts` (~161.5 cm past the front ledge = fix holds).

## Next (after the build): grouped solves / fights — lead: "will have to directed. the director's word is gospel."
- Content on hand: Shoves (stand x4 dirs, A/V + ragdoll), Tackle (run x4 x foot), Takedowns (stand/walk/run x4, _A_/_V_),
  Bench, PSIA_* pose-search interaction assets. NO punch/kick clips (only the Combat template's AM_ComboAttack/AM_ChargedAttack).
- Plan (estimates given to the lead): 1 shared multi-character sim (doc 88; 4-6 d) -> 2 timing between characters (3-4 d) ->
  3 directed contact with shove/tackle/takedown (1-1.5 wk) -> 4 strikes once paired strike clips exist. Start with a research +
  plan pass (doc 88 + GASP PSIA setup). Lead has not yet said where strike clips come from.

## Open / backlog
- Run-up acceleration for jumps (replaces the take-off boost; Relaxed sprint 585 < 616 needed for the 301 cm gap).
- Undo barrier for a whole Play/Record batch (Ctrl+Z between takes). Leg after a jump touchdown ~0.5-1 fr (no jump->walk slowdown
  model). Oblique traversals (spike 0/15/30/45 then allow ~30). Gait style Neutral vs Relaxed (changes the gate md5).
- Foley.Event.Jump native tag in an Editor module (startup ensure). Menu tick shown as "* ". Older backlog in the 10-13 checkpoint.
