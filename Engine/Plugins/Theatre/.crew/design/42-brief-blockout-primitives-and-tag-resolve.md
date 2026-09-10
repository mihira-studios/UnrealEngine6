# Brief: Blockout Primitives Kit & Tag-Resolve Sweep

> Status: ideation complete 2026-09-08; **all three gating questions ANSWERED
> 2026-09-09**. Handoff artifact for `orchestrator`.

---

## RESUME POINT — updated 2026-09-09

**State:** ideation CLOSED, gating questions CLOSED, **nothing designed or
built.** Ready for `orchestrator` -> `architect`.

### The three gates — resolved 2026-09-09

1. **D3 (kill shot) — ANSWERED: cross-DCC traffic DOES happen.** Resolved not by
   moving the kit but by changing *when* the file lands: kit ships in the plugin,
   and on first placement in a project the item is **copied into the project's
   own tree** and payloaded **relative**. See revised D2/D3 below. The
   `ArDefaultResolver` search-path design is **withdrawn in full** — no
   `SetDefaultSearchPath`, no bootstrap-ordering spike, no CWD-first trap, no
   thread-safety constraint, no read-and-append rule. All of that is dead.
2. **`add_asset` blast radius — ACKNOWLEDGED.** Sequencing stands: extract the
   skel-binding half first (see D8/D13).
3. **Manny UE-EULA — CLEARED by lead, 2026-09-09.** Manny is in v1.

### Settled during ideation — do not re-open

Manny is a swappable character placeholder (studio guarantees skel
compatibility; retarget toolset planned separately) - placeholders drop into
their destination slot as `<tag>_N`, no new `blk/` sibling - tags are free-form,
validated at sweep time - pivots are at origin for ALL pipeline assets -
rotation is accepted as meaningless on symmetric placeholders in v1.

### First action on resume

Hand to `orchestrator`. No spike is required before design any more — the
one-way door D2 named is closed by the relative-payload mechanism, which uses
`add_payload`'s **existing** `make_relative=True` path rather than any new
resolver machinery.

---

## Problem

Layout artists cannot block out a scene until published assets exist on `T:`.
There is no shelf of always-available stand-in geometry in Theatre, so blockout
either waits on the asset pipeline or happens outside USD and is thrown away.

The second half of the problem is that blockout done today is *dead work* — no
machine-readable link between "cube I placed here" and "the pillar that belongs
here", so resolving a blockout into real assets is manual.

## Goals

- A fixed kit of USD blockout primitives shipped with the plugin, available in
  every project with zero per-project setup and **with no network dependency**.
- Kit items appear in the existing Asset Library UI alongside published assets.
- Every placed placeholder carries a free-form `theatre:` tag naming what it
  stands in for.
- A sweep tool resolves all placeholders sharing a tag to a chosen published
  asset in one confirmed operation, preserving prim path, translate and rotate.
- The sweep is exposed as MCP tooling (owner: user; a given).

## Scope of the kit *(clarified by lead 2026-09-09)*

The kit is a **primitive vocabulary for agent assembly**, not a shelf of pre-made stand-ins.
**Types shipped: `props` and `characters` only.** There is no `foliage` item and no `environments` item.
Complex things — foliage, buildings, set dressing — are **composed by an agent from these primitives**
via a skill built on top of the kit. That skill is the point of the feature, not an afterthought.

**Consequence for the sweep (D16).** A multi-primitive assembly is not resolvable by the D1 payload
swap: 40 cubes tagged `building` would resolve to 40 buildings, and a tagged *group* prim has no payload
to swap — "resolving" it would mean deleting its children and adding a payload, the delete-and-redefine
D1 exists to avoid. **v1 sweeps single-primitive placeholders only.** Assemblies are valid blockout
geometry and are simply not swept. Collapse-group-to-payload is a deliberate v2 item.

## Non-goals (explicitly out of scope for v1)

- Reverse direction (real asset → placeholder).
- Automatic sweep on publish / any unattended resolve. Sweep is always
  human-confirmed.
- Meaningful rotation on symmetric placeholders — accepted as meaningless in v1.
- Variant/LOD placeholders.
- Sweeping agent-assembled multi-primitive compositions (see D16 above).
- Any `foliage` or `environments` kit item.
- Per-shot placeholder overrides (sweep is master-layer only).
- Skeleton retargeting itself — a separate, already-planned toolset.
- uassets or Blueprints anywhere in this feature.

## Users & key scenarios

**Primary: layout artist.**
1. Opens Asset Library → "Theatre Blockout" shelf → drags `cube` into the scene.
2. Sets the tag to `pillar`. Repeats ~40x, scaling and positioning each.
3. Later, when `stone_column_a` is published: runs the sweep, sees the distinct
   tags in the stage, maps `pillar → props/architecture/stone_column_a`, picks a
   scale policy, confirms. All 40 resolve in place.

**Secondary: the agent (Jeeves).** Reads tags from the scene snapshot to reason
about blockout semantics; drives the same sweep via MCP under human confirmation.

## Constraints

- Editor-only UE5 plugin; all modules load at `PostEngineInit`.
- OpenUSD **26.03** as bundled at
  `Engine/Plugins/Runtime/USDCore/Source/ThirdParty/USD/include/pxr`.
- Stage convention: **Y-up, metersPerUnit 1.0, 24fps**;
  `/world/{scope}/{chr|prp|fol|env|cameras|lightrig}`.
- Agent surface is **UE conventions** (cm, Z-up, left-handed) — conversion at the
  `theatre_dispatch` boundary, per the existing hard rule.
- Handler libs live in the external `theatre_py` repo, resolved via
  `THEATRE_PY_API`. Kit *binaries* live in the plugin.
- Layer split is a hard rule: master owns prop/char payloads + static skel
  binding; lay is per-shot payload-only; scene_clips is pure ClipsAPI.
- In-repo payload budget: **500MB** (established by the external-submodule
  pattern). Kit must stay well under; exceeding it moves the kit to a network
  store.

## Key decisions & rationale

### D1 — Placeholders are real USD files on disk, payloaded. *(one-way, settled)*

Not `UsdGeom` schema gprims. Rationale is the resolve step, not aesthetics:
payload swap is the only **surgical** edit — same prim path, same xformOps, same
tag, same outliner node ID, one resync notice. Delete-and-redefine would churn
prim paths and fire structural notices per prim.

### D2 — Copy-on-first-use into the project tree; payload authored **relative**. *(one-way, settled 2026-09-09)*

**Supersedes the withdrawn `ArDefaultResolver` search-path design.**

Kit *binaries* ship in the plugin. On first placement of a given kit item into a
project, the plugin copies that item into the project's own tree:

```
{PROJECTS_ROOT_DIR}/{proj}/publish/props/dprims/{name}/{name}.usda
                                    ^type    ^category
```

— i.e. `get_asset_path(proj, asset_category="dprims", asset_type="props", ...)`,
which reuses the **existing** path shape with zero changes to its f-string. The
category slot carries `dprims`; the type slot carries the D7 destination type,
so `get_type_for_asset("props") -> "prp"` still yields the right slot for free.

The payload is then authored with **`add_payload(..., make_relative=True)`**.
Sequence master layers live under `{PROJECTS_ROOT_DIR}` too, so layer and dprim
share a drive and `os.path.relpath` succeeds. The authored ref is a relative
path, therefore:

- independent of every machine's `PROJECTS_ROOT_DIR` value (an **env var**,
  `theatre_py/python/config.py:36` — explicitly per-machine);
- independent of drive letters and engine install paths;
- resolvable by any DCC, because a relative payload resolves against the layer,
  not the environment.

**No new code path in `add_payload`.** It already implements this exactly, with
the same-drive guard, at `primlib/add_payload.py:29-37`. `add_asset` merely
passes `True` for dprims instead of `False`.

> **Mandatory post-condition.** `add_payload` **silently falls back to absolute**
> when the drives differ. That fallback re-creates precisely the machine-local
> absolute path this decision exists to eliminate, and it would pass every test
> on a single-drive workstation. The dprim placement path MUST assert the
> authored `Sdf.Payload.assetPath` is relative and hard-fail otherwise. Do not
> rely on the fallback being unreachable.

**Rejected, and why:**

- **`T:/{proj}/publish/`** — pollutes a managed, versioned, catalog-indexed store
  whose sole writer is the publish tool.
- **Machine-local root with an absolute ref** — reproduces the exact failure D2
  was written to prevent; `C:/projects/...` is no more portable than
  `C:/dev/UnrealEngine/...`.
- **`ArDefaultResolver` search path** — unnecessary once the file is same-drive
  with the layer, and it carried a thread-safety constraint, a CWD-first
  namespace trap, and a read-and-append rule that a single mistaken assignment
  would silently break.

### D2a — The copy must be atomic and must never overwrite. *(settled)*

Two artists placing `cube` into the same project concurrently both test
"does it exist", both answer no, both copy — and one reads a half-written
`.usda` off the share. `if not exists: shutil.copy` is TOCTOU, and this
particular TOCTOU corrupts a payload every stage in the project depends on.

- Copy to `{name}.usda.tmp.{pid}` **on the same volume**, then `os.replace()`
  (atomic on same-volume NTFS/SMB).
- Treat already-present as **success**. Never re-copy, never overwrite.

**Never-overwrite means version drift is intentional:** a plugin kit update does
NOT retroactively mutate projects that already copied the old item. That is
correct — published projects must not change under anyone — but it must be
*diagnosable*. Stamp `custom string theatre:kitVersion` into the copied file at
copy time so "why is this project's cube different" has an answer.

### D3 — Cross-DCC traffic: CONFIRMED, and handled. *(closed 2026-09-09)*

Unswept blockout layers **do** reach Maya/Houdini/headless. They resolve because:

1. the payload ref is **relative**, so no machine-specific path is baked; and
2. the local project tree is a **working copy that syncs** — a dprim written
   into it propagates to other artists' trees like any other project file.

Both conditions are load-bearing. If either changes — the tree becomes a one-way
read cache, or stages move to a drive separate from the project tree — D2's
relative ref stops resolving and the mechanism must be revisited. Record this as
the standing trigger; it replaces the old D3 trigger.

### D4 — Asset Library gets a synthetic provider; `get_asset_path` gains a base-root parameter. *(one-way)*

The library is project-scoped to its bones (`fetch_types(proj_code)` ->
`fetch_project` -> `project_id`). "Always available" is project-agnostic, so kit
items cannot be normal catalog rows without per-project seeding. The shelf is
**synthetic**, always — before and after any copy has happened.

`get_asset_path` currently hardcodes `T:/{proj}/publish` (`assetlib/get_asset_path.py:2`).
Published assets stay on `T:`; dprims resolve under `{PROJECTS_ROOT_DIR}`. So the
one thing that must change is the **base root**, not the path shape — the four
path segments are identical. Add a base-root parameter (defaulting to `T:` so
every existing caller is unaffected) rather than a second hardcoded branch.
`add_asset` already carries one special case (the `environments` aggregate); a
second hardcoded branch starts the rot.

**The copy is filesystem-only — no catalog DB row.** A row would produce a
duplicate shelf entry (synthetic + catalogued) that differs per project, and
would put an artist-written file under the publish catalog's integrity rules.

Explicitly **rejected**: exploiting the known `asset-types`-ignores-`project_id`
bug for free cross-project visibility — building on a ticketed bug means the fix
breaks the feature.

### D5 — Placeholder pivots at origin, base-planted, USD-native units.

Confirmed studio-wide: all pipeline assets pivot at origin. Kit authored
base-at-Y=0, Y-up, metersPerUnit 1.0. **Guard:** if that is convention rather
than publish-enforced, the sweep reads the incoming asset's extent and warns
when min-Y is meaningfully below zero.

### D6 — Sweep keeps translate + rotate; scale policy is **per tag**. *(two-way)*

Scale discrepancy is acceptable (blockout only) — accepted. But "account for
scale" is two different algorithms:

- **fit-to-volume** → twelve pillars at twelve heights (wrong for architecture,
  right for scattered set-dress);
- **uniform-or-none** → identical instances, some under-filling.

Policy is a field in the tag→asset mapping step, chosen per tag.

**Hard rule regardless of policy:** non-uniform blockout scale (e.g.
`0.4, 0.4, 3.0`) has no correct corrective factor. Decompose; if non-uniform past
a threshold, **do not guess — flag the prim for human review.**

### D7 — Each kit item declares its destination asset_type.

Not a blanket `prp/`. `get_type_for_asset` maps `props→prp, characters→chr,
environments→env, foliage→fol` (unknown → `misc`, which is *not* in the
documented hierarchy — avoid). Cube → `props`; Manny → `characters`. Otherwise a
swapped-in character lands in the props tree. Placeholders drop straight into
their **destination** slot so the swap is a pure in-place edit and a half-swept
stage is never split across two trees.

### D8 — Manny is a swappable character placeholder.

Incoming characters are skel-compatible with Manny by studio policy, and a
retarget toolset is separately planned. **Residual, and it is not a retargeting
problem:** `add_asset` fires `find_skel_root_in_asset` →
`bind_skel_topology_to_master` for any non-`environments` payload containing a
`UsdSkelRoot`, baking **Manny's** `joints` array into master. Compatible ≠
identical ordering. ⇒ the sweep MUST **re-run `bind_skel_topology_to_master`
against the new payload** and refresh the cached `theatre:skelRootSuffix`, or
master holds stale topology — precisely the shadowing failure
`filter_manifest_to_animated` / `normalize_manifest` exist to prevent.

Manny is not shipped as USD by Epic; it requires a one-time export.
**UE-EULA position CLEARED by lead, 2026-09-09.** Manny is in v1.

### D9 — Tags are free-form; validation moves to sweep time.

The real asset usually does not exist at blockout time, so authoring-time
catalog binding would block the artist. Consequence: a
`list_blockout_tags(stage)` query is **mandatory, not optional** — it is the only
place typos (`pillar` / `Pillar` / `pilar`) become visible. Sweep is two-step:
**map tags → catalog assets + scale policy, confirm, then apply.** This is also
the human-in-the-loop gate for the agent path.

### D10 — Prim naming: tag is permanent in the path.

`gen_unique_asset_name` yields `pillar1`, `pillar2` — **no underscore, no
zero-pad**. Changing it is a studio-wide naming change across every `add_asset`
call: **do not touch it.** Either accept `pillar_1` (pass `f"{tag}_"` as the
base) or add a padded helper used only by blockout.

Post-swap the prim stays `/world/{scope}/prp/pillar_1` even as
`stone_column_a`. **Never rename** — renaming breaks value-clip manifests,
per-shot lay overrides, and the outliner's stable node IDs. Artists must be told
the tag is permanent.

### D11 — Sweep state is explicit.

`theatre:blockoutTag` (free string) + `theatre:blockoutState`
(`placeholder` | `resolved`). The tag survives the payload swap, so without a
state marker the next sweep re-processes resolved prims. Keep the tag for
traceability; gate on the state. Optionally `theatre:blockoutSize` at authoring
time to drive D6's delta report.

### D12 — Sweep pins its edit target to master, or refuses to run.

`add_asset` writes to `find_master_layer(stage)`. If the sweep runs while the
user is in shot-design, it authors payload overrides into **lay** — swapped in
one shot, cubes everywhere else — violating the layer split. Force the target or
hard-fail with a clear message.

### D13 — `swap_payload.py` cannot do this job as written.

It is skel-anim specific: `target_prim_path` is hardcoded to `"/"`, but blockout
resolve needs an explicit inner prim (`/{asset_name}` — section files carry no
`defaultPrim`, which `add_asset` already knows).

**Note the direction change in path mode.** The sweep swaps *from* a dprim
(same-drive, **relative** per D2) *to* a published asset on `T:` (cross-drive,
therefore **absolute**). `swap_payload` passes `make_relative=True`, which would
land on the right answer for the `T:` target only by falling through
`add_payload`'s silent cross-drive fallback. Per D2's post-condition rule, do not
build on that fallback — the sweep must pass the mode it actually intends and
assert the result, in both directions.

Combined with D8, the sweep is effectively **the second half of `add_asset`
applied to an existing prim** — factor that half out and share it rather than
duplicating.

### D14 — Per-shot transforms are the layer split working, not a hazard. *(corrected 2026-09-09)*

> **CORRECTION.** This decision originally framed "a placeholder scaled in Shot Design authors into
> `lay`" as a gap that a master-only sweep could not neutralise. **That framing was wrong.** It treated
> an intended behaviour as a leak.

`add_asset` deliberately splits a placement: `define_prim` and `add_payload` go to **master**, so the
prim is available to **every** shot; `set_prim_transform` goes to the **current edit target**, so a
placement made in Shot Design is positioned in that shot only. Per the lead, 2026-09-09: *"master always
contains the actual definition of the prim, plus the payload and only the override of the location
happens in layout … I need a prim added in layout to propagate via master so that the same prim is
available to other shots too."*

**This makes the sweep simpler.** Because per-shot layout lives in `lay` by construction, a
master-pinned sweep (D12) swaps the payload and leaves every shot's layout untouched automatically.
No detection is needed and none should be built.

**The one genuine residue** is a per-shot **scale** override: if the sweep applies a `uniform-or-none`
scale policy in master, a `lay`-level scale still wins in that shot. **Lead ruling: per-shot scaling of
blockout placeholders is discouraged by policy in v1; build no detection.**

Consequence to carry forward: acceptance criterion 8's scale guarantee is scoped to **"as composed from
master"**, not stage-wide. Do not write a test asserting a stage-wide guarantee.

*Available if this is ever revisited:* `prim.GetPrimStack()` enumerates opinions from every **composed**
layer at no cost; only an *unloaded* shot's `lay` is invisible, reachable by walking the sequence's lay
layers with `Sdf.Layer.FindOrOpen`. Both are v2 options, neither is in v1 scope.

### D15 — Prim naming reconfirmed.

`gen_unique_asset_name` yields `pillar1`, `pillar2` — **no underscore, no
zero-pad**. Changing it is a studio-wide naming change across every `add_asset`
call: **do not touch it.** Either accept `pillar_1` (pass `f"{tag}_"` as the
base) or add a padded helper used only by blockout. *(Carried from D10; restated
because it is the single most likely thing for an implementer to "fix".)*

## Risks & open questions

**Closed 2026-09-09:**

- ~~Kill shot D3~~ — cross-DCC confirmed, solved by relative payload + syncing
  working copy. See revised D2/D3.
- ~~`add_payload` grows a third path mode~~ — it already has the path needed
  (`make_relative=True`, same-drive guard). **No contract change, no existing
  consumer affected.**
- ~~Manny UE-EULA~~ — cleared by lead.
- ~~Resolver bootstrap ordering vs. auto-open-scene~~ — moot; the
  `ArDefaultResolver` design is withdrawn.

**Open:**

- **NOTE (2026-09-09):** the design pass corrected two things in this brief — D14 above (an intended
  behaviour was mis-framed as a gap), and the project-tree root, which is
  `UTheatreStageSettings::RootPath` (`C:/projects`, `DefaultTheatre.ini:2`), **not**
  `PROJECTS_ROOT_DIR` (which measures `J:/` and is a separate, still-unexplained thing). Every
  `{PROJECTS_ROOT_DIR}` in D2 above should read `{RootPath}`. Pending OD-B.

- **`add_payload`'s silent absolute fallback** (D2) — the one remaining way this
  design regresses to a machine-local path, and it is invisible on a single-drive
  test box. Post-condition assert is mandatory, not optional.
- **Blast radius on `add_asset`.** D4, D8 and D13 all converge on it — the
  function `add_camera`, `ensure_env_assembly` and the whole skel path sit on.
  Refactor deliberately, with the skel-binding half extracted first.
- **Load-bearing assumptions behind D3** — (a) the local project tree stays a
  two-way syncing working copy, (b) master layers stay on the same drive as the
  project tree. Either flipping breaks relative resolution.
- **Upstream pivot enforcement** (D5) — enforced at publish, or convention only?
- **Kit growth past the 500MB in-repo trigger** — the first "default tree" or
  "default vehicle" breaks it. Recorded deliberately.
- **Per-shot blockout scaling is unenforced policy** (D14) — no mechanism stops
  it; only a convention and documentation.

## Acceptance criteria

1. Kit primitives appear in the Asset Library in a project with **no** blockout
   rows in the catalog DB, and place successfully with `T:` disconnected.
2. Placing a kit item copies it to
   `{PROJECTS_ROOT_DIR}/{proj}/publish/props/dprims/{name}/{name}.usda` and
   authors a **relative** payload ref. Inspecting the master layer shows no
   absolute path and no drive letter. *(Direct test of D2.)*
3. A master layer authored on machine A opens with all payloads resolved on
   machine B with a **different `PROJECTS_ROOT_DIR` value**, after a sync.
   *(Direct test of D2 + D3.)*
4. Concurrent placement of the same kit item from two processes yields exactly
   one intact file; the loser is a no-op, not an overwrite and not a truncated
   read. *(D2a.)*
5. Re-placing an item whose dprim already exists does **not** re-copy, and the
   existing `theatre:kitVersion` is untouched. *(D2a.)*
6. Placed placeholder sits base-on-ground at its authored location;
   `blockoutTag` and `blockoutState=placeholder` are readable off the prim.
7. `list_blockout_tags(stage)` returns every distinct tag with counts, and
   surfaces near-miss variants so typos are visible.
8. Sweep resolves N placeholders of one tag: prim paths unchanged, translate and
   rotate preserved, scale per the chosen policy **as composed from master**,
   non-uniform-scale prims flagged rather than silently squashed. *(D6, D14.)*
9. Sweeping a Manny placeholder to a real character leaves master's
   `SkelAnimation.joints` matching the **new** character, and
   `theatre:skelRootSuffix` refreshed. *(D8.)*
10. Re-running the sweep immediately is a no-op (`blockoutState=resolved`).
11. Running the sweep from a shot-design edit target hard-fails with a clear
    message and authors nothing. *(D12.)*
12. No uasset or Blueprint is introduced by any part of the feature.

## Suggested next step

Hand to `orchestrator` -> `architect` for a system design. **No pre-design spike
is required** — the one-way door the old D2 named is closed by reusing
`add_payload`'s existing relative path mode.

Disciplines: **Python** (`theatre_py`: base-root parameter on `get_asset_path`,
copy-on-first-use with atomic replace, `make_relative` + post-condition assert in
`add_asset`, skel-binding extraction, `list_blockout_tags`, the sweep atomic),
**Unreal** (Asset Library synthetic provider, kit packaging in the plugin),
**MCP tooling** (user-owned), **content** (one-time Manny USD export + kit
authoring).

Recommended build order:

1. Extract the skel-binding half out of `add_asset` (de-risks D8 and D13 before
   anything else touches that function).
2. `get_asset_path` base-root parameter + copy-on-first-use + relative payload
   with the post-condition assert. This is D2 end-to-end and satisfies criteria
   2–5 on its own.
3. Synthetic Asset Library provider + kit authoring (criterion 1).
4. Tag attributes, `list_blockout_tags` (criteria 6–7).
5. The sweep atomic, master-pinned, with skel rebind (criteria 8–11).
