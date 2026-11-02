# ADR 59 — Render output path convention: `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, never overwrite

**Status:** ~~**PROPOSED for the details; the root and the top-level layout are RULED (2026-09-30).**~~
**RATIFIED (lead, 2026-10-01): "adrs stand ratified".** The ratified text covers the whole ADR, including file names,
padding, the claim protocol, the child obligations and the 2026-10-01 EXR conventions added below. The claim protocol
is also **PROVEN** (S1b, below). ~~Two unreconciled child-behaviour conflicts with the child obligations are recorded under
"Implementation conflicts found 2026-10-01"; ratification did not resolve them.~~ Those conflicts are RESOLVED by the
ratified "files this run created" carve-out in the child obligations (lead, 2026-10-01: "yes").
Earlier status, kept for history:
- ~~The brief ratified the top-level rule (`{shot}/render/v###/`, never overwrite).~~ [SUPERSEDED 2026-09-30 by the Q9
  ruling below. The never-overwrite rule is unchanged; the location is not.]
- **Q9 RULED (lead, 2026-09-30):** "no, create a separate repo called renders under the project. for eg:
  C:\projects\cor\renders\sc_01\....." Renders are **not** under `publish/`.
- **Confirmed (lead, 2026-09-30):** "go with {shot}/v###, repo -> directory". So the final layout is
  `{RootPath}/{proj}/renders/{seq}/{shot}/v###/`, and `renders` is a **plain directory, not a git repository**.
- ~~Everything else in this ADR (file names, padding, claim protocol, child obligations) is still the architect's and
  still needs lead ratification.~~ [RATIFIED 2026-10-01, see above.] Downstream tools (editorial ingest, Nuke read nodes,
  future farm) will hard-code these paths and names, so this is a one-way door.

**Provenance:** the lead quotes in this ADR are the two Q9 strings above, "renders never gets backed up", "network-drive check:
not necessary", "adrs stand ratified", and "5. yes and yes" (EXR conventions). File names, padding and the claim
protocol are the architect's; the EXR rewrite mechanism is the main agent's decision.

## Context
- ~~`{shot}` needs a concrete meaning. The shot directory is the parent of the shot root `{seq}_{shot}.usda`
  (`stagelib/update_master_clips.py:36-38`), i.e. `{RootPath}/{proj}/publish/sequences/{seq}/{shot}/`.~~ [SUPERSEDED
  2026-09-30 — renders no longer live in the shot's `publish/` directory.]
- **Root.** `RootPath` is `UTheatreStageSettings::RootPath`, the project's local tree (the same root the dprims and
  previz categories use in CLAUDE.md; it is not `PROJECTS_ROOT_DIR` / `T:`). The lead's example
  `C:\projects\cor\renders\sc_01\...` is consistent with `RootPath = C:\projects` and `proj = cor`. **[UNVERIFIED]**:
  that reading of `RootPath` and `proj` was not checked against `UTheatreStageSettings` in this pass.
- `{seq}` and `{shot}` are the same tokens used in the sequence layout (`sequences/{seq}/{shot}/`, CLAUDE.md "Sequence
  Layer Layout"), e.g. `sc_01` and `sh001`. They now name directories under `renders/`, not `publish/`.
- Concurrency: `IPlatformFile::CreateDirectory` succeeds when the directory already exists
  (`Core/Private/Windows/WindowsPlatformFile.cpp:1796-1799`), so "create v###" is **not** an exclusive claim.
  `MoveFile` is a bare `MoveFileW` (`:1216-1219`). Win32 `MoveFileW` fails if the target exists and renames
  directories atomically on one volume. Those Win32 semantics are platform documentation, not UE source; ~~spike S1b
  confirms them on the lead's drives~~ **spike S1b PROVED them on `C:\projects\cor\renders` (2026-10-01,
  `render_spike/Tools/s1b_claim_race.py`):** a rename onto an existing `v001` is refused (`WinError 183`); 8 racing claimers
  got distinct `v002`..`v009` with retries 0..7, no leftovers and no merged contents. The renders root
  `C:\projects\cor\renders\` now exists (empty). Not yet exercised: a different volume or a network drive (not needed
  while the root is the local tree). **The claim staging dir and the final `v###` dir must be on the same volume**;
  both are under `{renderDir}`, so this holds by construction.

## Decision

### Definitions
- `{renderRoot}` = `{RootPath}/{proj}/renders/`. A plain directory. Not git, not `publish/`.
- `{renderDir}` = `{renderRoot}/{seq}/{shot}/`. ~~`{shotDir}/render/`~~ [SUPERSEDED 2026-09-30]
- The editor creates `{renderDir}` on demand (directory-tree creation is idempotent, so its non-exclusivity does not
  matter). Only the `v###` leaf needs the exclusive claim below.

### Layout (per shot, per render)
```
{RootPath}/{proj}/renders/{seq}/{shot}/
  .claim-{renderId}/                  # transient staging dir; renamed into place, never left behind on success
  v001/
    render_manifest.json              # ADR 58, exactly as executed
    render_provenance.json            # child-written: resolved layers + SHA-256, engine build, GPU/driver
    render_status.json                # live progress, then final state: complete | failed | cancelled | killed
    render_result.json                # [2026-10-01] child-written COMPLETION MARKER (see "Completion marker" below)
    render.log                        # child -abslog
    render.usda                       # [2026-10-13] colour tag of every chr/prp/env slot (ADR 65)
    exr/{seq}_{shot}_v001.####.exr        # multi-part: parts `beauty`, `depth`, `normal`, `beauty_ObjectID00..02`
                                          # [2026-10-13] plus one `<kind>_<NN>` RGBA matte layer per tag colour (ADR 65);
                                          # the Cryptomatte parts are NOT delivered; see below
    ~~crypto/{seq}_{shot}_v001_crypto.####.exr~~   # [SUPERSEDED 2026-10-13: one EXR, see below]
    movie/{seq}_{shot}_v001.mp4           # optional (.mov for ProRes)
  v002/ ...
```
~~`exr/...`: multi-layer: beauty (RGBA), worldNormal, sceneDepth~~ [SUPERSEDED 2026-10-01: part names and channel layouts
are now fixed by "EXR conventions" below; the spike's names were `FinalImage`, `depth`, `normal`.]
~~`{shotDir}/render/` with `.claim-*` and `v###` beneath it.~~ [SUPERSEDED 2026-09-30 — the intermediate `render/`
folder is gone; `v###` sits directly under `{seq}/{shot}/`, per the lead's "go with {shot}/v###".]

- `####` = **shot-local frame number**, 4-digit zero pad, 1001-based (`localRange`, ADR 58). Frames beyond 9999 widen
  naturally and are never wrapped. Under the n+1 ruling (Q4) a shot of duration n frames has files 1001..1001+n
  (a 5 s shot, n=120: 1001..1121, 121 files).
- The version is **per shot**: `sh010` may be at `v004` while `sh020` is at `v001` within one render click.
- Version token: `v` + at least 3 digits, starting at `v001`. Beyond `v999` it grows to 4 digits and is never
  reused. Parsers must accept `^v\d{3,}$`.
- The version appears in the file names as well as the directory, so frames stay self-describing when copied out.

### Claim protocol (atomic, race-safe)
1. `N = 1 + max(existing ^v\d{3,}$ dirs in {renderDir})`, or 1 if there are none. Ignore anything else, including
   `.claim-*`.
2. Create `{renderDir}/.claim-{renderId}/` and write `render_manifest.json` into it.
3. `MoveFile({renderDir}/v{N}, {renderDir}/.claim-{renderId})`. On failure (target exists), increment `N` and retry
   (bounded, 100). On any other failure, refuse the render and clean up the claim dir.
4. A claimed version is **never reused or overwritten**, including failed, cancelled and killed renders. Their
   `render_status.json` records why. Deleting junk versions is a human action; Theatre never does it.

### EXR conventions (2026-10-01; RATIFIED with this ADR; lead: "5. yes and yes")
Proven by S5 on cor `sc_01` (read with the stdlib header parser `render_spike/Tools/exr_header.py`) unless marked.
- **One multi-part EXR per frame.** The lead kept this: "you didn't have to do that, leave the setting at what it was
  previously please" (after the main agent briefly switched the spike to single-part for DJV 2.0.8, which shows only
  part 0; that was reverted). **Viewer caveat:** a viewer that shows only part 0 shows only the first part.
- **Parts and channels (the ratified layout; verified in the spike 2026-10-01, see below):**

  | Part | Pixel type | Channels | Spike (S5) actual |
  |---|---|---|---|
  | `beauty` | half | `beauty.R/G/B/A` | part named `FinalImage` |
  | `depth` | float32 | one channel, `depth.Z` | 4 float32 channels (RGBA) |
  | `normal` | float32 | RGB + A | as target |

- Compression **ZIP**. Display window = data window = the manifest's resolved resolution (S5: 1920x804).
- **Beauty is scene-linear** (tone curve disabled, ADR 58 `preset.toneCurve`; confirmed 2026-10-01: beauty max 2.6, 13-31% of
  pixels per channel above 1.0). It needs a tone-mapping view, e.g. ACES 2.0 SDR 100 nits Rec.709 (main agent's guidance); the
  old "Video (colorimetric)" view is wrong for it. Depth and normal are non-colour data (Raw).
- **Verified 2026-10-01** (spike shot 843-963, cor settings): the EXR header reads part `beauty` (`beauty.R/G/B/A`, half), part
  `depth` (single float32 channel `depth.Z`), part `normal` (float32 RGBA), ZIP, multi-part, 1920x804.
- S5's 4-channel depth cost about 3x the depth bytes (per the checkpoint) and the S5 total was roughly 24 MB per frame; the
  single-channel Z layout is the fix. A 241-frame shot is still several GB, and `renders/` is never backed up (Consequences).
- **Mechanism (the main agent's decision, NOT a lead ruling; BUILT and VERIFIED in the spike 2026-10-01).** MRQ cannot rename
  the beauty part or drop depth to one channel (the only `LayerNameOverride` setter is the burn-in widget node,
  `MovieGraphWidgetRendererBaseNode.cpp:266`, and the EXR writer writes every channel the pass provides,
  `MoviePipelineEXROutput.cpp:507-517`). The child therefore **rewrites each EXR after MRQ writes it** with UE's bundled
  OpenEXR: `FinalImage` -> `beauty` (channels renamed), `depth.R` -> `depth.Z` as the only depth channel, `normal`
  untouched, compression and metadata preserved. The rewrite runs in parallel across frames: 121 frames in 4.5 s (about
  37 ms/frame, against 540 ms/frame single-threaded). **Any rewrite failure fails the run** via `render_result.json`, which
  answers the "half-finished rewrite looks complete" worry in the conflicts below for the run as a whole (the marker is the
  success signal); the in-place overwrite question remains.
- **Compatibility consequence.** The rewritten file has no unnamed primary RGBA layer (MRQ keeps one for reader
  compatibility, `MovieGraphImageSequenceOutputNode.cpp:910-912`). A Nuke Read defaults to the first layer, or the artist
  picks `beauty`.
- **File names.** Target: `{seq}_{shot}_v001.####.exr` as in the layout above. The spike wrote per-frame
  `{job_name}.{frame_number}`-style names (the multi-part EXR node's default format is `{sequence_name}.{frame_number}`).
  Production must set `FileNameFormat` explicitly (with `bOverride_FileNameFormat`); that this yields the ADR name has **not**
  been exercised.
- ~~With the Cryptomatte file DEFERRED (ADR 60, doc 63), v1 writes only `exr/` (plus the optional movie) until S4 lands.~~
  [SUPERSEDED 2026-10-13] **One EXR (user ruling, 2026-10-13: "one EXR to rule them all").** There is no `crypto/`
  file. The Cryptomatte parts `beauty_ObjectID00..02` (float32, metadata `cryptomatte/<key>/*` on every part) and the
  `tagColour` part (HALF RGBA, ADR 65) are in the per-frame `exr/` file with beauty, depth and normal. Every part also
  carries a `theatre/tags` string attribute (ADR 65). Adding the Object ID node makes MRQ name the pass parts
  `Deferred_depth` / `Deferred_normal`; the rewrite strips the `Deferred_` prefix, so the convention names are unchanged.
  Proven on bb3 sq01 (2026-10-13, all 4 shots); see doc 63.

### Completion marker `render_result.json` (2026-10-01; proven in S5/S7)
  **Changed 2026-10-13 (user ruling, after reviewing the first renders in Nuke):** only tagged objects ship. Each tag colour in use gets ONE single-channel matte layer named `<kind>_<NN>` from its palette key (`chr.02` -> `chr_02`), channels `<layer>.R/G/B/A` (HALF; A = summed Cryptomatte coverage of every slot with that colour, so anti-aliased; RGB = the tag colour, scene-linear, premultiplied by A; slots sharing a colour share the layer. User asked for colour instead of the first single-alpha version the same day). Untagged objects get nothing. The `tagColour` RGBA part is gone, and the Cryptomatte parts (`beauty_ObjectID00..02`) and all `cryptomatte/*` metadata are REMOVED from the delivered EXR: the Object ID pass still renders, because the masks are built from it, and is dropped in the rewrite. `theatre/tags` maps `layer -> {key, hex, kind, members[]}` (no colour names); `render.usda` gives each tagged slot `theatre:matteLayer`.
- The child writes it **before quit**, on pipeline finish and as a fallback on EndPIE. Spike fields: `status` (`complete`),
  `reason`, frame counts, camera, `filesPerLayer`, `snaps` (count and times), `primingFrames`, `primingClamps`,
  `primingFilesDeleted`, `motionBlur`.
- **It is the success signal. The exit code is not.** A successful child still exits abnormally after the log closes
  ("Object subsystem successfully closed", then `EXCEPTION_ACCESS_VIOLATION 0x0`, observed exit 3 on 2026-10-01; earlier
  runs died `0xC0000005`). ACCEPTED KNOWN ISSUE (lead, "the rest of them, i'll live with the issues for now"): not fixed, the
  marker covers it.
- **Contradiction recorded.** The observed exit code 3 on a SUCCESSFUL run collides with the exit-code contract in doc 57 §10,
  where 3 means validation mismatch. The parent must read the marker before it interprets the code.
- Earlier plan text (S1c) suggested the marker could be a `status` in `render_manifest.json`. That does not fit: the manifest
  is strict, versioned and written once (byte-identical across shots, ADR 58). The separate file is the documented design.
  How `render_result.json` relates to the final state in `render_status.json` is **not yet specified** (implementer to settle).

### Child obligations
- Write only inside its manifest `outputDir`. Refuse any path that escapes `{renderDir}` (~~`{shotDir}/render/`~~
  [SUPERSEDED 2026-09-30]).
- Never delete files. MRQ must be configured not to overwrite. An existing file in a fresh version dir is itself a
  bug, so refuse.
  **CARVE-OUT (RATIFIED, lead 2026-10-01, answering "Shall I write that carve-out into ADR 59?": "yes").** The child
  may delete or replace **only files it created itself, inside its own claimed `v###`, during the current run, and only
  before it writes `render_result.json`.** It never touches any other version, any other shot, or any file it did not
  create in this run. This covers exactly two behaviours:
  1. deleting the priming frames' outputs (frame numbers below `localRange.first`);
  2. the in-place EXR convention rewrite (part `beauty`, `depth.Z`), done via a sibling temp file plus replace, so a
     frame is never half-written.

  `render_result.json`'s file counts are taken AFTER both steps. A failed rewrite fails the run: the marker status is
  `failed`, so the version is not complete, and a frame left in MRQ's raw layout can't be mistaken for a finished one.
  The spike's `bOverwriteExistingOutput = true` is NOT covered. Production sets it `false`; a fresh `v###` is never
  pre-populated.

**Implementation conflicts found 2026-10-01: RESOLVED by the carve-out above (2026-10-01).** Kept for history:
The rule above is ratified, and the spike/design behave differently in three places:
1. **Priming outputs are deleted.** The 2 priming frames per shot are real MRQ output frames numbered below `localRange.first`
   (ADR 58 child constants); the runner deletes them (`primingFilesDeleted`). That is a delete by the child.
2. **`bOverwriteExistingOutput` is true in the spike** (an implementer choice in the S5 driver, written into the reused
   `Saved/SpikeOut` dir). The rule requires MRQ not to overwrite, and production writes to a fresh `v###`, so production should
   set it false. The spike's value must not be copied.
3. **The EXR rewrite replaces MRQ's own output in place** (target conventions above). Whether that counts as overwriting
   is a reading question. (A failed rewrite fails the run via `render_result.json`, but the failed frame itself would stay
   in MRQ's raw layout (`FinalImage`, RGBA depth) next to files that look complete.)
Observation, not a ruling: the rule's purpose is to protect earlier versions and other shots, which 1 and 3 do not threaten
(they touch only files this child wrote in this run). A carve-out "files this run created" would match that purpose, but it
needs an explicit decision, and the `render_result.json` file counts should be taken after the rewrite.

## Options considered
| Option | Rejected because |
|---|---|
| ~~`{shotDir}/render/v###/` under `publish/` (the original ratified rule)~~ | [SUPERSEDED 2026-09-30 — Q9 ruled against it.] Anyone syncing `publish/` would pick up multi-GB frame sets, and renders are outputs, not published assets. |
| A separate git repository for renders | Lead said "repo", then confirmed "repo -> directory": a plain directory. EXR frame sequences are large binary output; version control is not wanted. |
| `renders/{seq}/{shot}/render/v###/` (keep the inner `render/` folder) | Redundant. The lead confirmed "go with {shot}/v###". |
| `CreateDirectory` + check-then-write | Not exclusive (`WindowsPlatformFile.cpp:1798`); two concurrent renders share a version. |
| MRQ `{version}` token | MRQ resolves versions itself (`ResolveVersionForShot`, `MovieGraphPipeline.cpp:616`). That moves ownership of a one-way-door name into engine code we do not control. |
| Scene-time frame numbers in file names | Meaningless to editorial; they shift whenever any earlier shot's duration changes, because each shot occupies n+1 contiguous stage frames. ~~(clip `+index` gaps, `add_shot_clip.py:114-116`)~~ [SUPERSEDED 2026-09-30 — there is no gap between shots; stage windows are contiguous.] |
| Reuse the version of a failed render | Violates never-overwrite, and a partial frame set becomes indistinguishable from a complete one. |

## Consequences
- ~~Renders land inside `publish/`. Anyone syncing `publish/` sees them. If that is unwanted, it is a lead call (doc 57
  Q9), but changing it later breaks every downstream path.~~ [SUPERSEDED 2026-09-30 — Q9 RULED.] Renders land in
  `{RootPath}/{proj}/renders/`, outside `publish/`, so nothing that syncs `publish/` sees them. Changing this later
  would still break every downstream path.
- ~~**Not covered by any existing sync or backup.** ... Whether and how it is backed up or synced is not decided here and
  is not ruled by the lead. **OPEN.**~~ [RULED 2026-09-30 — lead: "renders never gets backed up".] `renders/` is
  never backed up or synced. A lost disk loses its renders; recovery is re-rendering from the `render_manifest.json`
  (and the saved layers it names), which is why the manifest must stay sufficient to reproduce a render (Q3,
  pixel-identical). Nothing in the render path may assume a second copy exists.
- ~~**Local-tree guard is not ruled.** ... Whether the render claim should apply the same refusal has not been
  decided. **OPEN**, architect's call to propose.~~ [RULED 2026-09-30 — lead: "network-drive check: not
  necessary".] The render claim does **not** apply `ensure_dprim`'s `T:`-identity refusal. Recorded consequence: if
  `RootPath` were misconfigured to resolve to `T:`, renders would be written onto the network store without error.
- Failed versions accumulate by design.
- **Rollback of the frame-count rule (Q4).** If n+1 is later rolled back to `1001+n-1`, that is a data change
  (regenerate clips), not a render code change. Renders already made under n+1 persist in their never-overwritten
  `v###` folders, one frame longer than later renders of the same shot. The `render_manifest.json` beside each render
  records the ranges actually used.
- ~~**Status remains PROPOSED** for file names, padding and the claim protocol.~~ **RATIFIED 2026-10-01** ("adrs stand
  ratified"); **Q9 is RULED** (2026-09-30).
- ~~**Stale text elsewhere.** ADR 58 still shows `"outputDir": "cor/publish/sequences/sq01/sh010/render/v003"` (`:93`) and the
  rule "`outputDir` must lie under `{shotDir}/render/`" (`:121`).~~ [RESOLVED: ADR 58 now shows
  `cor/renders/sq01/sh010/v003` and the `renders/` rule. Its `shotDir` field is the *input* shot directory and stays.] ADR 60
  has no path references.
- **Accepted known issues touching the output tree (lead, 2026-10-01: "the rest of them, i'll live with the issues for
  now").** The child restoring and writing back the project's `EditorLayout.ini`; the un-audited `Saved/` writes; the
  post-success teardown crash. None changes this layout; see plan 61 "Accepted known issues".
