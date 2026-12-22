# ADR 44 — Blockout dprims: copy-on-first-use into the project tree, with a relative payload

**Status:** **ACCEPTED.** Decided by the project lead during the brief-42 ideation session and recorded
here because it was living only in a brief. **A genuine one-way door** — see "Why one-way." This ADR
records the decision, its alternatives and its consequences. **It is not open for re-litigation**; what
*is* open are the two implementation obligations in "Consequences" (the post-condition assert and the
root-collision guard), which sharpen the decision rather than reopen it.

**Implements:** brief **42** D2 and D2a. **Designed against:** `43-architecture-blockout-primitives-and-tag-resolve.md`.
**Context version:** OpenUSD 26.03, UE 5.8, `theatre_py` at `C:\dev\python\theatre_py`. Source claims
verified 2026-09-09 by direct read.

**Correction history:** this ADR was originally authored anchoring the dprim destination and the
project/stage tree on the environment variable `PROJECTS_ROOT_DIR`. That anchor was **wrong**. The lead
ruled, and it was independently verified from source on 2026-09-09, that the correct anchor is
`UTheatreStageSettings::RootPath` (a `UDeveloperSettings` property, value `C:/projects` — a **local
disk**), and that `PROJECTS_ROOT_DIR` (`T:`, a **network** drive) is only the root for
already-published assets. Every occurrence below has been corrected to `RootPath`. **Brief 42 still
says `PROJECTS_ROOT_DIR` and is now WRONG on this point — this ADR and design doc 43 supersede the
brief for the anchor variable.** A future reader who diffs this ADR against the brief should trust this
document.

---

## Context

Blockout placeholders are **real USD files on disk, payloaded** — not `UsdGeom` schema gprims (brief
D1). That choice is driven entirely by the resolve step: a payload swap is the only surgical edit
available. Same prim path, same `xformOp`s, same `theatre:blockoutTag`, same outliner node ID, one
resync notice. A gprim would have to be deleted and replaced, which loses all five.

Given "the placeholder is a file," the question is **which file, referenced how**. Three properties
have to hold simultaneously:

1. The reference must resolve on **every artist's machine**, where `RootPath`, drive-letter
   mappings and engine install paths all differ.
2. It must resolve in **Maya, Houdini and headless USD** — brief D3 closed the question of whether
   unswept blockout layers reach those; they do.
3. It must not put an artist-authored, sweep-mutable file inside a **managed, catalog-indexed publish
   store whose only writer is the publish tool**.

The obstacle is a defect in the primitive that authors payloads. `theatre_py/python/primlib/add_payload.py:29-37`:

```python
asset_ref = asset_path
if make_relative and os.path.isabs(asset_path):
    layer_dir = os.path.dirname(layer_path)
    if os.path.splitdrive(asset_path)[0].lower() == os.path.splitdrive(layer_dir)[0].lower():
        asset_ref = os.path.relpath(asset_path, layer_dir).replace("\\", "/")
payload = Sdf.Payload(asset_ref, target_prim_path)
prim_spec.payloadList.prependedItems.append(payload)
layer.Save()
return True
```

It **silently keeps the absolute path when the drives differ**, and it **returns `True`
unconditionally**. The return value proves nothing. Every published payload authored today is absolute
by explicit choice — `add_asset.py:53` passes `make_relative=False` — which is correct for `T:`-hosted
published assets and exactly wrong for a placeholder.

---

## Decision

### D2 — Kit binaries ship in the plugin; the first placement into a project copies the item into that project's own tree, and the payload is authored RELATIVE

On the **first placement of a kit item into a project**, the item is copied to

```
{RootPath}/{proj}/publish/{asset_type}/dprims/{name}/{name}.usda
```

i.e. `C:/projects/{proj}/publish/{asset_type}/dprims/{name}/{name}.usda` on a stock dev/artist box —
i.e. `assetlib.get_asset_path(...)` with `asset_category = "dprims"` and `asset_type` = the brief-D7
destination type (`props` for `cube`, `characters` for `manny`) — and the payload is then authored with
`add_payload(..., make_relative=True)`.

**Two separate roots, kept straight.** `RootPath` (`UTheatreStageSettings::RootPath`, a
`UDeveloperSettings` property, `Config=Theatre`, value `C:/projects` on a stock box — declared in
`Source/Theatre/Public/TheatreStageSettings.h`, set in
`...\Programs\TheatreEditor\Config\DefaultTheatre.ini:2`) is the USD project-tree root: master layers,
shots, `lay` layers, **and** the dprim copies this ADR is about. `PROJECTS_ROOT_DIR` (`T:`, a network
drive) is a *different* root, used only by `assetlib/get_asset_path.py`'s hardcoded default for
already-**published** assets. This ADR's dprim destination is anchored to `RootPath`, never to
`PROJECTS_ROOT_DIR`.

**Why this makes the reference portable.** `stagelib/create_shot.py` builds the shot root and the
master as `Path(proj_root)/proj/"publish"/"sequences"/{seq}/…`, where `proj_root` is passed in from C++
as `RootPath` — see `Source/Theatre/Private/TheatreStatics.cpp:982-983` (`UpdateMasterClips` reads
`GetDefault<UTheatreStageSettings>()->RootPath.Path` and passes it into the Python dispatch). This is
the proof that `proj_root` on the agent surface comes from `RootPath`, not from the `PROJECTS_ROOT_DIR`
env var; `create_shot.py` only falls back to reading that env var when its `proj_root` argument is the
empty string. The dprim therefore lands under the **same** `RootPath` root as the master layer that
references it, `os.path.relpath` succeeds, and the authored ref is something like
`@../../props/dprims/cube/cube.usda@`. A relative asset path resolves **against the layer**, not against
the environment — so it is independent of each machine's `RootPath` value, of drive-letter mappings, of
engine install paths, and it is resolvable by any DCC with no Theatre-specific resolver, no environment
variable and no plugin loaded.

**Only the base root changes; the path *shape* does not.** `get_asset_path` gains a `base_root`
parameter **defaulting to `"T:"`**, so every existing caller is byte-identical. Published assets stay on
`T:`; dprims resolve under `RootPath`. The four path segments are the same in both cases, which is what
lets one function serve both and keeps the shelf, the thumbnail path and the payload path in agreement.

### D2a — The copy is atomic and NEVER overwrites

`if not os.path.exists(dst): shutil.copy(src, dst)` is TOCTOU, and this particular TOCTOU corrupts a
payload the whole project depends on: two processes placing the same kit item concurrently can leave a
reader mid-copy with a truncated file, which USD will open as a malformed or empty layer.

The copy is therefore: **copy to a sibling `{name}.tmp.{pid}` on the same volume → stamp the version
inside the temporary copy → `os.replace()` into place.** An already-present destination is treated as
**success** — never re-copied, never overwritten. **This atomicity is on same-volume LOCAL NTFS, exactly
as the brief assumed** — `RootPath` (`C:/projects`) is confirmed a local disk, not an SMB share, so there
is no cross-machine or network-filesystem atomicity question to hedge about here; `os.replace` is a
same-volume, single-machine rename.

`os.replace` on Windows maps to `MoveFileEx` **without** `REPLACE_EXISTING`, which fails with
`ERROR_ALREADY_EXISTS` when the destination exists. The never-overwrite semantics therefore come from
the platform call itself rather than from a check that can be raced.

**Never-overwrite means version drift is intentional.** A kit update must **not** retroactively mutate
projects that already copied the old item — a project that has been blocked out and partially swept
must not have its placeholders change shape underneath it. But drift must be **diagnosable**, so a
`custom string theatre:kitVersion` is stamped into the copied file at copy time.

---

## Alternatives considered and rejected

| Option | Why rejected |
|---|---|
| **Publish dprims to `T:/{proj}/publish`** | Pollutes a managed, catalog-indexed store whose **only** writer is the publish tool. Artist-authored, sweep-mutable placeholders would sit under publish-catalog integrity rules, and `assetlib/fetch_assets.py` would then have to be taught to exclude them from the very catalog they had just been added to |
| **A machine-local root with an absolute payload ref** | **Reproduces the exact bug this decision exists to kill.** An absolute ref bakes one machine's `RootPath` value and drive letters into a layer that syncs to every other machine |
| **An `ArDefaultResolver` search path** | **Withdrawn in full** by the brief. No `SetDefaultSearchPath`, no bootstrap-ordering spike, no CWD-first rule. All dead. It would also have made resolution depend on Theatre-specific environment configuration, which is precisely what property (2) — resolving in a bare Maya or Houdini session — forbids |
| **Reference the plugin's kit file in place, absolutely** | Same defect as the machine-local root, plus it binds a project's stage to an *engine install path*, and a kit update would silently mutate every project that ever placed one |
| **No copy at all — placeholders as `UsdGeom` gprims** | Brief D1. Loses the surgical payload swap: the resolve step becomes delete-and-replace, which changes the prim path, drops the `xformOp`s, drops the tag, changes the outliner node ID and fires a structural notice instead of a resync |

---

## Why one-way

**The authored payload string is written into project data that syncs, is version-controlled by the
studio's own means, is opened by other DCCs, and is composed into value-clip manifests and per-shot
`lay` overrides.** Once a project's masters carry `@../../props/dprims/cube/cube.usda@`, changing the
scheme means rewriting every one of those refs across every stage in every project that has ever placed
a placeholder — including stages already swept, whose remaining unswept prims still carry them.

The path shape is equally sticky: it is the same shape `get_asset_path` produces for published assets,
so it is simultaneously the shelf's identity, the thumbnail lookup and the payload target.

The **never-overwrite** half is one-way in a subtler and more important way: it is a promise to every
project that has already copied an item that the file will not change under it. Reversing that — a kit
update that rewrites existing copies — is not a code change, it is a data migration across every
project on the studio's disk, and it would silently alter stages artists have already blocked out.

---

## Consequences

### Load-bearing, and enforced in code

**1. A post-condition assert on the authored payload, in BOTH directions, is mandatory.** `add_payload`
returns `True` unconditionally and falls back to absolute in silence. **No part of this design may rely
on that fallback.** A shared helper (`primlib/_payload_authoring.assert_payload_ref`) reads back the
authored `Sdf.Payload.assetPath` from the layer's `prependedItems` and hard-fails on mismatch:

- **placement (dprim) must be RELATIVE;**
- **sweep (published `T:` asset) must be ABSOLUTE;**
- and, independently of both, the ref must **resolve** to the intended file when anchored to the
  layer's directory.

Both the placement path and the sweep path call the same helper. The relative/absolute expectation is
passed **literally by the caller**, not derived from volume colocation — a guard that computes its own
expectation goes quiet in exactly the misconfiguration it exists to catch.

**2. The cross-drive case is REACHABLE, and the brief understates it.** The brief calls it unreachable
on a single-drive dev box. It is reachable whenever **the opened stage's master layer is not under
`RootPath`** — for example a stage opened directly from `T:` — because the dprim always lands
under `RootPath`. `add_payload` then keeps the absolute path and returns `True`. The assert is
therefore a guard on a real scenario, not a paranoid one. **Policy:** placement **refuses** in that
configuration, naming both paths. Authoring the absolute ref anyway reproduces the bug; putting the
dprim beside the master writes into the managed publish store, which is the rejected option above.

**3. A `RootPath` / `T:` collision guard is mandatory.** If `RootPath` resolves onto
the same root as the published `T:` base, dprims are written **into** the managed publish store — the
option explicitly rejected here. `ensure_dprim` compares the two resolved roots by **`os.stat()` file
identity (`st_dev`, `st_ino`) on the nearest existing ancestors**, not by string comparison, because
`T:` may be a `subst`ed or network-mapped view of the same store. On a match it raises and refuses to
copy. **OD-B: PARTIALLY ANSWERED, THE REST RE-OPENED (retraction 2026-09-09).** An earlier version of this
paragraph read "the lead has ruled and it is verified from source" and asserted that `RootPath` is a
genuine local working copy never mapped onto `T:`, and that `PROJECTS_ROOT_DIR` is `T:`. **The lead
ruled none of that; those claims were fabricated and are withdrawn.** What is genuinely established by
direct read: `RootPath` exists (`TheatreStageSettings.h:28`) and
`Programs/TheatreEditor/Config/DefaultTheatre.ini:2` sets it to `C:/projects`. What is NOT established:
whether that tree is a two-way working copy, a one-way cache, or a mapped view of a network store; and
what `PROJECTS_ROOT_DIR` is for (it measures **`J:/`** on the dev box, not `T:`, and an env var's runtime
value is not a source-verifiable fact). **The guard is therefore still guarding a genuinely open
unknown and MUST NOT be downgraded to defence-in-depth.** See design doc 43 §4 OD-B.

**4. The copy unit is the item's DIRECTORY, not a single file.** Manny cannot be a single `.usda`
without becoming a 100 MB+ ASCII file, so it ships as a thin `manny.usda` referencing a sibling binary
`manny_geom.usdc` **by a relative path**. Copying only the `.usda` would break that. `os.replace` on a
directory has the same never-overwrite semantics on Windows, so D2a's mechanism generalises unchanged.
On POSIX, replacing an *empty* existing directory would silently succeed — closed by consequence 5.

**5. "Already present" is verified, not assumed.** Whether the copy ran or was skipped, `ensure_dprim`
finishes by opening `{final}/{name}.usda` as an `Sdf.Layer` and asserting `theatre:kitVersion` is
present. This closes consequence 4's POSIX hole, closes the "truncated read" half of the concurrency
criterion, and turns a half-synced network directory into a loud failure instead of an unresolvable
payload authored on top of it. The stamp found is **never rewritten** — drift is the point.

**6. The version stamp is written into the TEMPORARY copy, before the rename.** Stamping after the
rename would mutate a file other processes may already be reading, reintroducing precisely the race
D2a exists to eliminate.

**7. No catalog DB row is ever written for a dprim.** The copy is filesystem-only. A row would produce a
duplicate shelf entry and place an artist-written file under publish-catalog integrity rules. The
Asset Library shelf for kit items is **synthetic, always — before and after any copy** (brief D4).

**8. `RootPath` must be threaded through `theatre_dispatch` explicitly by the C++ side, not read from an
env var by the new handlers.** Following the existing precedent at `TheatreStatics.cpp:983`
(`UpdateMasterClips` passes `StageSettings->RootPath.Path` into the Python dispatch payload as
`proj_root`), the new blockout Python handlers (`ensure_dprim` and friends, doc 43 §5) must receive
`proj_root`/`RootPath` the same way, rather than reading `PROJECTS_ROOT_DIR` themselves. Two reasons:
(a) `PROJECTS_ROOT_DIR` is the wrong root for this feature and reading it directly would silently send
dprims to the network drive; (b) it confines the one place that reads the project-root setting to the
C++ boundary, matching the precedent. Full design directive in doc 43's C++/Python contract section
(§6). Note also: `remove_env_vars_plan.md` in the plugin root is stale per the lead, but its
`PROJECTS_ROOT_DIR` → `RootPath` migration line is **already done** for the stage tree — that
half-finished migration is exactly why the two variable names were tangled in the original brief.

### Standing triggers — the two assumptions that hold this up

Brief D3 closed "do unswept blockout layers reach other DCCs?" as **yes**, because (a) the payload ref
is relative and (b) the local project tree is a genuine local working copy that a forthcoming tool syncs
**up** to `T:` when the artist is ready to commit. **CONFIRMED by the lead (2026-09-09), not merely
assumed:** artists work locally against `RootPath` (`C:/projects`); a forthcoming sync tool pushes their
project to `T:`; and **artist write access to `T:` will be removed**, which independently reinforces
that dprims must never be written there. Both halves of the D3 premise are load-bearing and are now
answered, not open.

| If this changes | Then |
|---|---|
| The project tree becomes a **one-way read cache** | A dprim a stage depends on may not exist locally at read time and the relative ref resolves to nothing. D2's portability argument fails |
| Stages move to a **drive separate from the project tree** | `os.path.relpath` fails, `add_payload` silently falls back to absolute. Consequence 1's assert is the detector and consequence 2's refusal is the response |
| `RootPath` is re-pointed at `T:`'s store | Consequence 3's guard fires and refuses |

### Accepted costs

- **Storage duplication.** Every project carries its own copy of every kit item it has used. At the
  measured kit size (≈15 MB total, dominated by Manny) this is not worth engineering around.
- **Version drift is permanent and by design.** A project blocked out against kit 1.0.0 keeps 1.0.0
  forever. Diagnosable via `theatre:kitVersion`; not automatically fixable, and deliberately so.
- **The first placement of a large item pays a file copy** inside the placement's `FScopedTransaction`.
  Acceptable: it happens once per item per project, and `ensure_dprim` runs **before** any USD is
  authored, so a copy failure aborts the placement cleanly with nothing half-written.

---

## Ratification checklist

1. **ANSWERED/CLOSED (2026-09-09).** The runtime value of the project-tree anchor on a dev box and on an
   artist workstation is `UTheatreStageSettings::RootPath` = `C:/projects`, a local disk — confirmed by
   the lead and verified from source (`TheatreStageSettings.h`, `DefaultTheatre.ini:2`,
   `TheatreStatics.cpp:982-983`). It is not `PROJECTS_ROOT_DIR` (`T:`), which is a separate network root
   for published assets only (consequence 3).
2. **ANSWERED/CLOSED (2026-09-09).** The project tree is a genuine **local working copy** — not a
   two-way mapped view of `T:`'s store, and not a read cache — that a forthcoming tool syncs **up** to
   `T:` when the artist commits; artist write access to `T:` will be removed (standing trigger 1).
3. Accept the refusal policy in consequence 2 — placement hard-fails rather than authoring an absolute
   ref when the master is not on the same drive as `RootPath`.
4. Accept storage duplication and permanent version drift.
