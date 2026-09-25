# RUN-STATE — Blockout Primitives Kit & Tag-Resolve Sweep

Orchestrator run ledger. Tier: HARD. Rewritten after each completed step.
Last updated: 2026-09-09 (session 1).
Target repos: plugin `C:\dev\UnrealEngine\Engine\Plugins\Theatre` (branch Theatre-3.2.0) +
handler libs `C:\dev\python\theatre_py` (subpackages under `python/`).
Brief: `.crew/design/42-brief-blockout-primitives-and-tag-resolve.md` (ideation CLOSED, 3 gates answered 2026-09-09).

**Previous occupant of this slot archived to `.crew/RUN-STATE-adr32-gas-synthesis.md`.**

## Dispatch scope — THIS RUN STOPS AT DESIGN
Lead instruction: produce system design + ADRs only. NO implementation. Report at the design
checkpoint and wait. No builds by any agent, ever — lead owns all builds and visual QA. No git ops.

## Numbering
Next free design-doc number is **43**. Confirmed by directory listing: `.crew/design/` runs 00-42 with
42 = the brief. 43 = system design; 44+ = ADRs.

## Phase status
| # | Step | Owner | Status |
|---|---|---|---|
| 0 | Ingest brief; verify the 3 landmines against real source | orchestrator | **DONE** |
| 1 | Recon `TheatreAssetLibrary` UE module for the synthetic-provider seam | subagent (Explore, sonnet) | IN FLIGHT |
| 2 | Author system design 43 + ADRs 44+ | subagent (architect, opus) | PENDING step 1 |
| 3 | Report to lead at design checkpoint; STOP | orchestrator | PENDING |

## VERIFIED GROUND TRUTH (orchestrator, direct source reads — do not re-derive)

1. **`add_payload` silent absolute fallback CONFIRMED.**
   