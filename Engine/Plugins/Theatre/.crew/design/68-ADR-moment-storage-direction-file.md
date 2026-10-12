# 68 — ADR: moments (and places, groups, island bake records) live in one per-shot direction file

Status: **RATIFIED with amendments R68-1 and R68-2** (lead, 2026-10-07: *"yes"*). Proposed by the Architect
2026-10-06 (revision 2 folds in doc 73 — A4 save flag, A5 pure MMI + intent-only door rule). One-way door.
Architecture: doc 66 §4, §6, §11. **Where the amendments conflict with the body, the amendments win.**

## Amendments (ratified with the ADR, 2026-10-07)
**R68-1: island bake records live in their own DERIVED file, not the authored direction file.** Authored data
(`places/`, `moments/`, `groups/`) stays in `{seq}_{shot}_direction.usda`. Bake records (`ib_*`, with their `mm_*`
children) go to a sibling derived file, **keyed per layout version** (proposal:
`{shot}/takes/_direction/bakes/{layoutVersion}/{seq}_{shot}_direction_bakes.usda`), written only by the bake.
Rationale: a bake no longer rewrites authored data; a bad bake save can't damage authored moments; two layout
versions baking the same island no longer overwrite each other's record (the direction file is shared across layout
versions, per the D17 consequence). Deleting the bakes file loses nothing authored; everything just goes STALE. The
architect decides whether the bakes file is referenced into the stage or read only via Sdf (it is read by the card
and the activation path, never composed for playback).

**R68-2: the four split-shot constraints in the FIX POINT section below are RATIFIED** (bake once and distribute
windows with source shot + time range; stable GUIDs; one authoring home per performance; explicit merge or replace,
never a silent overwrite, when splitting into an existing shot).
Rulings in force: D17/D19 (51) — take data in its own per-character file, REFERENCED into edits, written via Sdf
only, saved on every write (sole writer), the edits arc authored in memory and re-added by the loader. RULED 65-R4
(islands derived, never authored). The "shot-level moments file" is Claude's proposal in doc 65, not a ruling.

## Context
A moment (talk, shove, fight) belongs to no single actor, while D17 files are per character. Places (ADR 67),
groups and island bake records (doc 66 §6.5) have the same property. Each participant's beat stack must still show
the moment as a chip **in that actor's order** ("turn → moment → sit"), so the ordering is per actor while the
moment's membership and content are shared.

## Options considered
| | Option | Verdict |
|---|---|---|
| O1 | **Per-shot direction file** referenced into edits at `/world/{scope}/takes/_direction`; participants' route files hold only an ordered **chip** beat (`kind = "moment"`, `momentRef`) | **Chosen** |
| O2 | Duplicate the moment in every participant's file, linked by a shared id | Rejected: N writers of one truth; an edit to roles must touch N files and any partial write produces two different moments with nothing to say which is right |
| O3 | Store the moment in its initiator's file; others hold a chip | Rejected: asymmetric; deleting or re-targeting the initiator orphans everyone else; "initiator" has no meaning for a fight |
| O4 | Author moments in the edits layer | Rejected: edits is the viewport-drag target and often dirty (D17 rationale); a local opinion there shadows referenced data silently (doc 53 §4.4(i), tested) |
| O5 | Derive chip order (no chip prims; order moments by time) | Rejected: the director orders beats (board B); time is a solve output, not an input |

## Decision (proposed)
- File: `{shot}/takes/_direction/{seq}_{shot}_direction.usda`, defaultPrim `/_direction` (`def Scope`), referenced
  from edits by one in-memory arc `def "_direction" (prepend references = @../../../takes/_direction/…@)` under the
  existing `def Scope "takes"`. Same relative-path depth as the route arcs (doc 53 §4, `_gen_anim_paths`).
  `_direction` is a **reserved slot name**: `create_route_take` refuses a prim whose leaf name is `_direction`.
- Contents: `places/` (ADR 67), `moments/`, `groups/`, `bakes/` (island bake records).

**Door rule — authored moments store INTENT only** (73-A5, CLAUDE; the lead ruled pure MMI for v1). Kind, roles,
spot, preferred direction and preferred entry are authored. The asset/variant MMI actually chose, its alignment and
its timing are written **only** into the island bake record. Nothing MMI-specific may appear in an authored moment
(no PoseSearch asset path, no database name, no variant pin). A later switch to a hybrid or directed solver is then
a solver change, not a data migration.

```
mo_<8hex>                        def                                            (AUTHORED — intent only)
  token   theatre:moment:kind       = "talk" | "faceEachOther" | "shove" | "takedown" | "tackle" | "fight" | …
  string  theatre:moment:momentId   = GUID
  string  theatre:moment:placeRef   = placeId of the spot (ADR 67), required
  token   theatre:moment:preferredDirection = "auto" | "front" | "back" | "left" | "right"   (victim-relative; a preference)
  token   theatre:moment:preferredEntry     = "auto" | "stand" | "walk" | "run"              (a preference)
  double  theatre:moment:durationSeconds   (timing-only kinds such as talk; unauthored for MMI kinds)
  token[] theatre:moment:participantOrder ; token[] theatre:moment:exchangeOrder
  p0 … pN  def   string takeId ; string primPath ; token role ; int slot ; [string groupRef — a group filling a role]
  x001 …   def   token kind ; string[] roleMap ("participantName=role" pairs; swaps roles per exchange, N4) ;
                 [token preferredDirection ; token preferredEntry — per-exchange preferences]
gr_<8hex>                        def   string groupId ; string displayName ; m0…mN def { string takeId ; string primPath }
ib_<8hex>                        def                                            (DERIVED by the bake — never authored)
  string islandId ; string islandHash ; string solverFingerprint ; string bakedAt ; string layoutVersion
  string[] memberTakeIds ; asset[] memberArtifacts (parallel arrays)
  mm_<momentId 8hex> def   per moment (and per exchange x###):
      string solver = "mmi" ; asset chosenAsset (the PSIA MMI picked) ; string chosenVariant ;
      double eligibleSeconds ; double startSeconds ; double endSeconds ;
      double[] alignmentErrorCm / alignmentErrorDeg (per participant, at the interaction start) ;
      string[] fallRoles (roles that entered RAGDOLL)
```
The card shows the chosen variant from the bake record after a bake, next to the authored preference; a mismatch
(preferred front, MMI picked left) is displayed, not an error.
- **Chip** in a participant's route file: a beat (ADR 69) `kind = "moment"`, `momentRef = momentId`. The chip
  carries no moment data.
- **Link invariant** (checked on every read, loud): for every moment, each participant `(takeId)` has exactly one
  chip with that `momentRef`; every chip's `momentRef` names an existing moment listing that take. Violation =
  `LINK_BROKEN` on the moment and on each affected take; bake refused; `animlib.repair_moment_links` offers
  "re-add the missing chip at the end of the stack" or "remove the participant" — never chosen automatically.
- **Multi-file write order** (`create_moment`, `delete_moment`, participant changes): (1) direction file written +
  saved; (2) each participant's route file written + saved, in `takeId` order. A failure after (1) leaves
  `LINK_BROKEN`, which is visible — never a FRESH-looking half-moment. Single machine, single artist per sequence
  (pipeline rule cited in CLAUDE.md) — no cross-process locking is designed.
- **Save policy (RULED 73-A4):** every direction-file and route-file writer takes `save: bool = True`. Multi-file
  writers apply the flag to every file they touch; a bulk caller passes `save=False` and ends with one explicit save
  (safe: layers are pinned per process, `utils/layer_registry.py`). With `save=False`, a crash before the final save
  loses the whole unsaved batch together — no half-saved moment on disk. Sdf's save is temp-file + rename on both
  runtimes (verified and recorded in theatre_py's `_gen_anim.py` docstring; that helper moves into the route core).
- **Guards**: the shadow guard (`find_shadow`, `_gen_anim.py:433-463`) covers `/world/{scope}/takes/_direction`;
  a missing arc with a file on disk is UNREFERENCED and re-added by the loader (`ensure_gen_anim_arcs` pattern).
- Participants are identified by **takeId** (a specific take), not by prim: an actor with two alternative takes can be
  in a moment with only one of them. `primPath` is stored for display and cross-checked loudly against the take's
  own `primPath`.

## Consequences
- MMI's choices are bake output: re-baking may pick a different variant (accepted under D12/D14's "no reproducible
  rebakes"); the authored moment does not change, and nothing has to be migrated if the solver changes.
- Stage-2 packs only become usable once authored into PoseSearch interaction assets/databases (73-A5).
- One writer per truth: membership/roles/exchanges in one file; order per actor in that actor's file.
- Island derivation (doc 66 §6.1) reads one file plus the route files' takeIds — cheap, deterministic.
- Deleting a take that participates in a moment is refused until the moment is edited (participant removed or
  moment deleted), with the moment named.
- Layout versions share the direction file exactly as they share route files (doc 53 §13.2 consequence of D17):
  a layout version is not a snapshot of its direction. The "baked in another layout version" badge extends to
  island bake records via `layoutVersion`.

## FIX POINT — coverage across shots (lead, 2026-10-07)
Lead, on whether one moment's action is covered by several shots: *"short answer: yes."* Ideal is a sequence-level
performance (option B), but *"that would mean reworking the main scene timeline a lot. for the near future, we will
build a feature to split shots, and will allow the user to choose existing shots or new shots to split the shot into"*
— an editor module in Scene mode. Recorded as a fix point; per-shot scope stands for v1.

**Constraints this places on THIS ADR now (CLAUDE's proposal, RATIFIED as R68-2, 2026-10-07):**
1. **Bake once, distribute windows.** Baked artifacts record their sim time range and their **source shot**, so a
   shot produced by a split can reference a window of the source bake with a time offset (each shot starts at its
   own 1001) instead of re-simulating. Re-simulating per shot would give each shot a different MMI performance:
   the continuity error the split exists to avoid.
2. **Stable identities survive a split.** `momentId`, `placeId` and `takeId` GUIDs are never regenerated by a split;
   the child shots reference them.
3. **One authoring home per performance.** After a split, the performance is still edited in one place (the source
   shot, or later the sequence), and the split shots read it, much like value clips. Editing in two shots would fork the
   performance. Which shot owns editing after a split is the split feature's design question.
4. **Splitting into an EXISTING shot** that already has its own takes needs an explicit merge/replace rule; it must
   never silently overwrite. Also the split feature's design.

## What would make this wrong
- If MMI cannot honour preferences at all (S3 records which constraints `Update_MMIConstraints` accepts), the
  preference fields are display-only until a hybrid/directed solver lands — still no migration, which is the
  point of the door rule.
- Two artists editing one shot concurrently on two machines (the pipeline rule forbids it today). The direction file
  becomes a merge hotspot; a lock or per-moment files would then be needed.
- Shots with hundreds of moments (crowds): one `.usda` rewritten on every edit gets slow. Background crowds are a
  doc 64 non-goal; if they arrive, they should not be authored as moments anyway.
- If the lead wants moments to span shots (a fight continuing across a cut), a per-shot file is the wrong scope;
  the moment would need a sequence-level home and per-shot windows.
