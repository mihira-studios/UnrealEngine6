# ADR 59 — Render output path convention: `{shotDir}/render/v###/`, never overwrite

**Status:** **PROPOSED — awaiting lead ratification of the details.** The brief ratified the top-level rule
(`{shot}/render/v###/`, never overwrite). This ADR pins what that rule leaves open. Downstream tools (editorial
ingest, Nuke read nodes, future farm) will hard-code these paths and names, so this is a one-way door.
**Provenance:** no lead quote appears here. File names, padding and the claim protocol are the architect's.

## Context
- `{shot}` needs a concrete meaning. The shot directory is the parent of the shot root `{seq}_{shot}.usda`
  (`stagelib/update_master_clips.py:36-38`), i.e. `{RootPath}/{proj}/publish/sequences/{seq}/{shot}/`.
- Concurrency: `IPlatformFile::CreateDirectory` succeeds when the directory already exists
  (`Core/Private/Windows/WindowsPlatformFile.cpp:1796-1799`), so "create v###" is **not** an exclusive claim.
  `MoveFile` is a bare `MoveFileW` (`:1216-1219`). Win32 `MoveFileW` fails if the target exists and renames
  directories atomically on one volume. Those Win32 semantics are platform documentation, not UE source; spike S1b
  confirms them on the lead's drives.

## Decision

### Layout (per shot, per render)
```
{shotDir}/render/
  .claim-{renderId}/                  # transient staging dir; renamed into place, never left behind on success
  v001/
    render_manifest.json              # ADR 58, exactly as executed
    render_provenance.json            # child-written: resolved layers + SHA-256, engine build, GPU/driver
    render_status.json                # live progress, then final state: complete | failed | cancelled | killed
    render.log                        # child -abslog
    exr/{seq}_{shot}_v001.####.exr        # multi-layer: beauty (RGBA), worldNormal, sceneDepth
    crypto/{seq}_{shot}_v001_crypto.####.exr
    movie/{seq}_{shot}_v001.mp4           # optional (.mov for ProRes)
  v002/ ...
```
- `####` = **shot-local frame number**, 4-digit zero pad, 1001-based (`localRange`, ADR 58). Frames beyond 9999 widen
  naturally and are never wrapped.
- The version is **per shot**: `sh010` may be at `v004` while `sh020` is at `v001` within one render click.
- Version token: `v` + at least 3 digits, starting at `v001`. Beyond `v999` it grows to 4 digits and is never
  reused. Parsers must accept `^v\d{3,}$`.
- The version appears in the file names as well as the directory, so frames stay self-describing when copied out.

### Claim protocol (atomic, race-safe)
1. `N = 1 + max(existing ^v\d{3,}$ dirs)`, or 1 if there are none. Ignore anything else, including `.claim-*`.
2. Create `render/.claim-{renderId}/` and write `render_manifest.json` into it.
3. `MoveFile(render/v{N}, render/.claim-{renderId})`. On failure (target exists), increment `N` and retry (bounded,
   100). On any other failure, refuse the render and clean up the claim dir.
4. A claimed version is **never reused or overwritten**, including failed, cancelled and killed renders. Their
   `render_status.json` records why. Deleting junk versions is a human action; Theatre never does it.

### Child obligations
- Write only inside its manifest `outputDir`. Refuse any path that escapes `{shotDir}/render/`.
- Never delete files. MRQ must be configured not to overwrite. An existing file in a fresh version dir is itself a
  bug, so refuse.

## Options considered
| Option | Rejected because |
|---|---|
| `CreateDirectory` + check-then-write | Not exclusive (`WindowsPlatformFile.cpp:1798`); two concurrent renders share a version. |
| MRQ `{version}` token | MRQ resolves versions itself (`ResolveVersionForShot`, `MovieGraphPipeline.cpp:616`). That moves ownership of a one-way-door name into engine code we do not control. |
| Scene-time frame numbers in file names | Meaningless to editorial; they shift whenever a prior shot's duration changes (clip `+index` gaps, `add_shot_clip.py:114-116`). |
| Reuse the version of a failed render | Violates never-overwrite, and a partial frame set becomes indistinguishable from a complete one. |

## Consequences
- Renders land inside `publish/`. Anyone syncing `publish/` sees them. If that is unwanted, it is a lead call (doc 57
  Q9), but changing it later breaks every downstream path.
- Failed versions accumulate by design.
