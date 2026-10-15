# Addendum to docs 65–72: lead rulings on the architect's open questions (2026-10-06)

Status: RULINGS + design deltas. **Design only, no code** (standing instruction for this track).
Provenance: **RULED** = the lead in this session (verbatim where quoted). **CLAUDE** = Claude's proposal or
derivation, not ruled. Architect: fold these into docs 66–71; where they conflict, this doc wins.

## A1 — Sim range: pre-roll, post-roll, settle (RULED: "accepted")
Lead, verbatim: *"the sim needs to start at start frame - 5 seconds and end at atleast end frame + 5 seconds (if
the animation simmming goes on for longer, then let it)"*. Reasons given: Mannys take time to start off (a
stop-start jerk in continuous shots), and the same at the end. Confirms doc 64 R5/R6.

- Sim range = `[first − 5 s, max(last + 5 s, settle)]`.
- **Settle** (CLAUDE, accepted under "1. accepted"): every actor in the island is below a speed threshold AND no
  montage, ragdoll or get-up is active. **Hard cap at last + 15 s**, with a warning on the take if it's hit, so an
  idle loop can never run forever.
- **Doc 64 Q1 is RESOLVED as a per-mark property of the LAST mark** (CLAUDE, accepted):
  - **Stop**: he arrives on the authored timing; the post-roll is idle.
  - **Walk on**: the last mark is a pass-through; the post-roll keeps walking along the last heading.
- Doc 64 R6 stands: the start mark is the position at the first frame; the solver works out the run-up in the
  pre-roll and reports when it has to shorten it.

## A2 — Drop/rise at start and stop: ground-probe fix (RULED: "accepted")
Lead reported characters drop a little at the start and rise a little at the stop, and suspected the mark
sphere vs the capsule.
**Mechanism (CLAUDE; read from source 2026-10-06, NOT yet observed running):** not a capsule collision.
- Mark handles are `QueryOnly` + `ECR_Ignore` on all channels (`TheatreGenAnimMarkHandle.cpp:36-37`,
  `TheatreWaypointHandle.cpp:30-31`).
- The driver's ground probe is `LineTraceSingleByObjectType` (`TheatreNavDriverComponent.cpp:676`). Object-type
  queries ignore channel responses, and its ignore list holds only the owner and characters (`:655-664`).
- So the probe stands the character on the ~15 cm sphere: raised at the start mark (then drops off it), rising
  onto the goal sphere at the stop. This is the same class of bug as the 2026-09-25 bake proxy standing on its
  own ATheatreActor Collider.

Design:
1. **Invert the rule:** the ground probe accepts ONLY stage geometry (components of the USD stage actor), not
   "everything minus an ignore list". Helpers can never leak in again.
2. **Mark/socket/spot handles get NoCollision.** Selection goes through editor hit proxies, not physics queries.
3. **Regression check in the bake:** at every stop mark and socket, the baked root height equals the ground under
   it within 1 cm. A failure is reported, never silently accepted.
4. **First diagnostic** (before any fix): log `Hit.GetActor()` on the settle trace. It confirms or kills the
   mechanism in one run.

## A3 — No GenAnim takes on live shows (RULED: "nope")
GenAnim takes are deleted along with Waypoint takes: **no migration, no compatibility layer.** The Route take is
greenfield. ADRs 67–70 owe no compatibility with doc 53's genanim schema.

## A4 — Saving: a flag (RULED)
Lead: *"just make it a flag so we can skip the save if we don't want to"*.
- Every route-file and direction-file authoring atomic takes `save: bool = True` (default matches D19's
  save-on-write).
- Bulk operations pass `save=False` and finish with one explicit save. This is safe because
  `create_or_open_layer` pins layers for the process (CLAUDE.md, layer_registry), so unsaved edits accumulate on
  one live layer.

## A5 — Interactions are pure Motion Matched Interactions in v1 (RULED)
Lead: *"for v1 i would like to go with pure MM"*. The "MM picks, directed plays" hybrid is deferred.
- **Door rule (CLAUDE; makes this reversible):** the moment format (ADRs 68/69) stores INTENT only: kind, roles,
  preferred direction and entry, spot. The variant MMI actually chose, its alignment and timing are stored ONLY
  in the island bake record. Then a later switch to hybrid or directed is a solver change, not a data migration.
  Nothing MMI-specific may appear in the authored moment.
- Consequences:
  - Direction and entry are PREFERENCES; the card shows the variant MMI actually picked after the bake.
  - Stage-2 packs must be authored into PoseSearch interaction assets/databases before they're usable.
  - Theatre still runs every ragdoll/get-up hand-off itself (doc 66 decision 5). GASP's notifies cast to
    `SandboxCharacter_Mover_*` classes, so they can't be relied on.
- **Spike S3 re-scope:** can MMI pair selection and its warping run for two Theatre pawns (not the GASP Mover
  pawn) inside the fixed-step editor-world bake, via the ABP's `Get_MMIResult` / `Update_MMIConstraints` BPI path?
  Pass = the same pair and alignment chosen in two same-process runs (root trajectory, per D14) and both roots
  within the clip's alignment tolerance.

## A6 — Sockets on moving props are allowed (RULED: "agree")
- v1 rule (CLAUDE, accepted): the anchor prop must be **stationary from the start of the sitter's approach until
  seated**; after that the sitter is attached and rides along. A seat that moves while he sits into it is later.
- The sitter's take DEPENDS on the anchor prop's bake (stale when it changes); props bake instantly, so the prop
  is solved first. This supersedes architect Q8's "refuse in v1".

## A7 — Questions answered from the existing record
- **Architect Q5 (staleness scope):** **65-R4 overrides 64-R2.** The lead accepted solve islands instead of
  whole-shot re-sim (2026-10-06, "2. OK"). An edit re-sims its island only.
- **Architect Q6 ("operator layer"):** from the C1 camera card the lead liked. Live controller/VCam offsets (aim,
  roll, zoom/focus) recorded ON TOP of a camera route. Re-recordable without touching marks; the route = rails.
  Storage is the architect's to design (proposal: a separate layer of offset channels keyed to the route take,
  composited at bake).
- **Architect Q4 (prop look-at):** CLAUDE accepts the architect's recommendation: the prop DEPENDS on the actor's
  island, it does not join it. Same rule as camera aim and moving-socket sitters. *Not ruled by the lead:* flag
  it if contested.
- **Architect Q2 (GenAnim takes):** see A3. **Q3:** see A4. **Q7:** see A5. **Q8:** see A6. **Q1:** see A1.

## A8 — Day-one Route feature checklist (board W2; the architect couldn't read it)
Everything the deleted Waypoint take did must work on a Route take:

| Waypoint today | Route take |
|---|---|
| Waypoint point | Mark: PASS, or STOP if it has a wait |
| TravelTime | Travel |
| WaitTime | Hold |
| Centripetal Catmull-Rom, arc-length constant speed | Path: Direct · smooth, with **Ease: None** reproducing constant speed |
| Full-3D point positions | Mark position + Height (free, not ground-snapped) |
| bAutoOrient (per take) | Orient: Face travel, per leg |
| RotationOffset (per take) | Face offset, per leg |
| Ghost-mesh preview | Kept: ghost at a selected mark or time |
| Works on any xform prim | Body = Prop (derived from the prim) |
| Shared stale-sublayer eviction | Keep (`remove_camera_take_sublayer`; the architect counted 2 take types using it, not 3) |

## A9 — Architect corrections to doc 65, acknowledged
Accepted as written in doc 66: shove = stand only, tackle = run only (takedown has stand/walk/run); formation
pathing is not reusable as-is (refuses when authored marks exist, `TheatreNavGroup.cpp:2941-2953`; verified),
so group marks need real design; camera look-at flips up to 180° near vertical rather than going singular; the
tackle montage carries two more GASP notifies to neutralise.

## Round 6 rulings (lead, 2026-10-06)
- **Q4 RULED: a look-at prop (and, by the same rule, a moving-socket sitter or camera aim) DEPENDS on the other
  actor's island; it does not join it.** Lead: *"q4 agree depend"*.
- **Q9 ANSWERED (from source, Claude):** Theatre.exe selects through hit proxies
  (`Programs/TheatreEditor/Source/TheatreEditorLauncher/Private/TheatreViewportClient.cpp:286-331`, `GetHitProxy` →
  `HActor`), not a collision trace. NoCollision handles stay selectable.
- **Q10 RULED: the MMI pair-search timeout is 2 s**, after which the moment fails loudly. Lead: *"q10 2s fine"*.
- **Q11 RULED: Walk on actors are excluded from the settle test.** They end at last + 5 s (the minimum).
  Lead: *"q11 yes"*.

## Still open
None. The design pass is complete pending ratification of ADRs 67–70 (still PROPOSED).
