# Task D — Camera/Sensor DB extraction (CameraSensorDB.json)

Status: DONE.

## What ran
- Script: `Content/Python/scripts/tools/extract_camera_sensor_db.py` (plain stdlib, no
  pxr/unreal deps — run directly with `python`, not through theatre_dispatch).
- Input: `C:\dev\rnd\theatre-genesis\ImaginariumCamera-ViewRig.jsx`, full `CAM_DB` array
  read and inspected line-by-line (lines 16–267), not just the sampled range.
- Output: `Content/Resources/CameraSensorDB.json` (new directory, created by the script).

## Final counts
- **23 bodies, 204 modes.**
- Header comment at line 13 claims "23 cameras · 198 modes" — **bodies match, modes do
  not.** 204 is the correct, verified count: cross-checked two independent ways —
  (1) the script's own parse/remap, (2) a raw-text `grep -o 'pv:"[a-z]*"' | wc -l` over
  the untouched `.jsx` source (bypasses the parser entirely) — both return 204. This is a
  stale doc comment in the mockup file, not an extraction bug. Per-body breakdown is in
  the script's own stdout if a re-run is needed; the largest single contributor to the
  gap is `fujifilm_gfx_eterna_55`, which has 32 modes, not a smaller number a quick skim
  might suggest.

## Structural surprises
None. All 23 bodies and all 204 modes matched the exact key sets given in the brief
(`id,mfr,mod,sns,mxw,mxh,nr,modes` / `n,gw,gh,ar,rw,rh,ct,pv`) — the script's own
extra/missing-key detector (which would print explicit warnings) fired zero times. No
body ever carries a `pv` key (checked programmatically, not just sampled) — confirmed
absent across all 23. One real JS-vs-JSON syntax issue had to be handled: the source has
a **trailing comma before the closing `]` of `CAM_DB`** (valid JS, invalid JSON) — the
script strips trailing commas before `]`/`}` as part of its JS-literal-to-JSON
conversion, this is not a data anomaly, just a syntax adaptation.

## Verification checks (step 3 of the brief)
1. **Body/mode counts vs header claim** — bodies match (23), modes do not (204 vs 198,
   confirmed real via independent grep, see above). Logged as a non-fatal warning, not a
   hard failure, exactly as instructed.
2. **`provenance:"mixed"` renders correctly** — confirmed. There is exactly **one** mixed
   row in the whole file: `sony_fx9` / `"FF 2K Scan"`. In the output JSON it renders with
   `"provenance": "mixed"` and, because that same mode also has `ar:""`/`rw:0`/`rh:0` in
   the source, its `aspectRatio`, `recordingWidthPx`, and `recordingHeightPx` are all
   correctly `null` — i.e. the mixed-provenance row is also the richest null-conversion
   example in the file.
3. **Null-conversion correctness** — confirmed, including the sharper case the brief
   flagged: `ar` and `rw`/`rh` are independent sentinels, not a package deal. Example:
   `sony_fx3_fx3a` / `"Full-frame 16:9 movie gate"` has `ar:"16:9"` (a real, non-empty
   aspect ratio) but `rw:0,rh:0` — so `aspectRatio` stays `"16:9"` while
   `recordingWidthPx`/`recordingHeightPx` both become `null`. The reverse case (empty
   `ar`, non-zero `rw`/`rh`) does not occur in this file, but the code checks each field
   independently regardless — see `sony_fx9`'s `"FFcrop 5K Scan"` for the all-three-null
   case (`ar:""`, `rw:0`, `rh:0`).
4. **Valid JSON** — confirmed. The script performs its own round-trip
   (`json.loads(written_text) == in_memory_doc`) after writing, and prints
   `Round-trip json.load() verification: OK`. Independently re-verified in this run via a
   second, separate `json.load()` + inspection pass (see below).

## Provenance value set (full file, not sampled) — for the parallel C++ task
Exactly three strings, no others, counted by an independent raw-text grep over the
entire `.jsx` (`pv:"[a-z]*"`, case-sensitive as authored):

| Value | Count |
|---|---|
| `"official"` | 150 |
| `"derived"` | 53 |
| `"mixed"` | 1 |

Treated as an open string set per the brief — the C++ side should not build a closed
enum against exactly these three; the extraction schema (`modes[].provenance`) is a
plain string field and would pass through any future value verbatim.

## Files touched
- `C:\dev\UnrealEngine\Engine\Plugins\Theatre\Content\Python\scripts\tools\extract_camera_sensor_db.py` (new)
- `C:\dev\UnrealEngine\Engine\Plugins\Theatre\Content\Resources\CameraSensorDB.json` (new, generated)
- `C:\dev\UnrealEngine\Engine\Plugins\Theatre\.crew\RUN-STATE-taskD.md` (this file)
