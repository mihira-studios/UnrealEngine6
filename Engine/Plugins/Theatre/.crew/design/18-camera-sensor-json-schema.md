# Schema Spec — Camera / Sensor JSON Resource

**Status:** Design for ratification. Precise enough to hand to a python-engineer with no further
design input, per the brief's ask.
**Verified against the actual source**, not the brief's excerpt alone:
`C:\dev\rnd\theatre-genesis\ImaginariumCamera-ViewRig.jsx`, lines 1-250 read directly (23 bodies,
header comment claims 198 modes across the full file — not all read, but enough bodies of enough
variety to establish every structural edge case that matters for the schema).

---

## 1. Findings from reading the actual source (not assumed)

1. **`pv` (provenance) is mode-level only.** Every body object in the read range (`arri_alexa_lf`
   through `fujifilm_x_t5`, 23 bodies) has exactly the fields `id, mfr, mod, sns, mxw, mxh, nr, modes`
   — **no body ever carries a `pv` key.** The brief's instruction to "check the source data for this
   rather than assuming" is answered: **no body-level provenance field exists.** The schema below
   has no body-level `provenance`.
2. **Observed `pv` value set: `"official"`, `"derived"`, `"mixed"`** (the third value appears at
   line 194, `sony_fx9`'s `"FF 2K Scan"` mode) — confirming the brief's own header-comment claim that
   a third tag exists. **Treat `provenance` as an open string, not a closed enum** — the brief warns
   the full 198-mode array may contain values beyond these three, and nothing here re-scans the whole
   file to prove closure. The extraction script must pass whatever string is present through
   verbatim; the C++ consumer must render an unrecognized value as plain text rather than defaulting
   or erroring.
3. **Sentinel values for "not documented," not real data — the schema's actual one-way-door risk.**
   Multiple modes carry `ar:""` (empty string) and `rw:0, rh:0` (`sony_fx9` line 192 `"FFcrop 5K
   Scan"`; line 194, 200, 203-204, 208, 211-212, 215) where the source genuinely doesn't have the
   aspect-ratio label or recording resolution for that mode. **A naive extraction that preserves these
   literally (`"aspectRatio": ""`, `"recordingWidthPx": 0`) ships exactly the silently-wrong-data shape
   `over-engineering-guard` exists to catch**: a consumer computing an aspect ratio or dividing by
   resolution would get plausible-looking JSON that is actually a null wearing a value's clothes, with
   no crash to announce it. **The extraction script MUST convert `ar:""` → JSON `null` and
   `rw:0`/`rh:0` → JSON `null` (independently — `rw`/`rh` can be individually absent from meaning
   without both being zero in principle, though in every case observed they're zero together).**
   This is stated explicitly here, in the manifest sense the guard requires, rather than left for the
   script author to notice or miss.

---

## 2. JSON shape — array-of-bodies (my call)

**Array-of-bodies, not manufacturer-keyed.** Every body already carries its own `mfr` field, so a
manufacturer-keyed top level (`{"ARRI": [...], "RED": [...]}`) would either duplicate that field
redundantly under each key or drop it and force the C++ consumer to reconstruct it from the parent
key — worse either way, and it buys nothing the source's own flat 23-body array didn't already have
for free. Array-of-bodies preserves the source's own iteration order and shape 1:1, and any
manufacturer-grouped UI tree (Doc 16 §3.1's Body list) is a trivial `GroupBy(mfr)` at load time in
C++, not a schema concern.

```json
{
  "schemaVersion": 1,
  "bodies": [
    {
      "id": "arri_alexa_lf",
      "manufacturer": "ARRI",
      "model": "ALEXA LF",
      "sensorName": "ALEV III A2X",
      "maxSensorWidthMm": 36.7,
      "maxSensorHeightMm": 25.54,
      "nativeAspectRatio": "1.44:1",
      "modes": [
        {
          "name": "LF Open Gate",
          "gateWidthMm": 36.7,
          "gateHeightMm": 25.54,
          "aspectRatio": "1.44:1",
          "recordingWidthPx": 4448,
          "recordingHeightPx": 3096,
          "codecs": ["ARRIRAW 4448x3096", "ProRes 4.5K container 4480x3096"],
          "provenance": "official"
        }
      ]
    }
  ]
}
```

`schemaVersion` (integer, starts at `1`) is new — not in the JS source — added so the C++ loader can
refuse or migrate a future shape change explicitly rather than guessing from field presence.

### 2.1 Field mapping table (JS shorthand → JSON key), exact, for the extraction script

| JS key | JSON key | Type | Notes |
|---|---|---|---|
| `id` | `id` | string | unchanged, already a stable slug |
| `mfr` | `manufacturer` | string | renamed for clarity — new schema, no compatibility burden |
| `mod` | `model` | string | renamed |
| `sns` | `sensorName` | string | renamed |
| `mxw` | `maxSensorWidthMm` | number | renamed, unit made explicit |
| `mxh` | `maxSensorHeightMm` | number | renamed, unit made explicit |
| `nr` | `nativeAspectRatio` | string | renamed |
| *(none — verified absent, §1.1)* | *(no body-level `provenance` field emitted)* | — | do not invent one |
| `modes[].n` | `modes[].name` | string | renamed |
| `modes[].gw` | `modes[].gateWidthMm` | number | renamed |
| `modes[].gh` | `modes[].gateHeightMm` | number | renamed |
| `modes[].ar` | `modes[].aspectRatio` | string \| null | **`""` → `null`** (§1.3) |
| `modes[].rw` | `modes[].recordingWidthPx` | integer \| null | **`0` → `null`** (§1.3) |
| `modes[].rh` | `modes[].recordingHeightPx` | integer \| null | **`0` → `null`** (§1.3) |
| `modes[].ct` | `modes[].codecs` | string[] | renamed, array preserved as-is (informational only, §3) |
| `modes[].pv` | `modes[].provenance` | string | renamed, **open string, not enum** (§1.2) |

No other transformation. Field order in the output is not meaningful; the table above is the complete
mapping — the extraction script does not need to invent, drop, or infer any field beyond it.

---

## 3. What the C++ consumer does and does not use each field for

| Field | Drives | Live UE property (if any) |
|---|---|---|
| `manufacturer`/`model`/`sensorName` | Body picker display (Doc 16 §3, Body section) | — |
| `maxSensorWidthMm`/`maxSensorHeightMm` | Informational only — the body's largest-mode gate size, shown as context in the Body picker | — |
| `nativeAspectRatio` | Informational only | — |
| `modes[].name` | Sensor/Mode picker display | — |
| `modes[].gateWidthMm`/`gateHeightMm` | **Committed** on mode selection (Doc 16 §3.2) | `UCineCameraComponent::Filmback.SensorWidth`/`SensorHeight` (mm, verified live property, `CineCameraSettings.h:20-25`) |
| `modes[].aspectRatio` | Aspect-mattes guide preview (Doc 17 §2) when non-null; hidden/greyed when `null` | — (guide overlay only, never commits to the camera's native `bConstrainAspectRatio`) |
| `modes[].recordingWidthPx`/`recordingHeightPx` | Informational label only (e.g. "4448×3096") | none — **UE has no live property this maps to**; do not attempt to drive render-target/viewport resolution from it |
| `modes[].codecs` | Informational list, shown as a tooltip/expandable line under the mode name | none |
| `modes[].provenance` | Small badge next to every body and mode entry (§1.2, verbatim string) | none |

A `null` in `aspectRatio`/`recordingWidthPx`/`recordingHeightPx` renders as an em-dash or "—" in the
UI, never as `0`/`""`/`"0:0"` — this is the direct payoff of §1.3's conversion: the C++ side never has
to guess whether a zero is real.

---

## 4. Target file path and load mechanism

**`Content/Resources/CameraSensorDB.json`** (new directory — verified via `Content/**/*` glob that no
`Resources/` directory exists yet in this plugin; `Content/Python/` is the only populated subtree
today). Loaded at runtime by the console module (`TheatreCameraConsole`, Doc 16 §4) via
`IPluginManager::Get().FindPlugin(TEXT("Theatre"))->GetBaseDir() / TEXT("Content/Resources/CameraSensorDB.json")`
+ `FFileHelper::LoadFileToString` + `FJsonSerializer::Deserialize` — plain `FJsonValue` tree, parsed
once at module startup and cached in a flat `TArray<FCameraBodyEntry>` (a plain, non-`UPROPERTY`
C++ struct mirroring §2's shape 1:1; no USTRUCT/reflection needed since this is never exposed to
Blueprint or serialized back out).

**Independent of the `TheatreJson::Val`/`__type__` dispatch convention (my call, with rationale).**
That convention (`TheatreStatics.h`, `Gf.Vec3f`/`Gf.Quatf`/`FTransform` discriminated encoding) exists
specifically because values crossing the `theatre_dispatch` C++↔Python boundary need a shared
reconstruction contract on both sides (CLAUDE.md's "Type encoding" section). This JSON resource
**never crosses that boundary** — it's parsed once, in C++, from a static file, and consumed entirely
within `TheatreCameraConsole`. Reusing the `__type__` convention here would be structurally imitating
a contract designed for a different problem (cross-language reconstruction) to solve a problem that
doesn't have that shape (plain UI reference data). A flat, ordinary JSON object with plain scalar/array
fields is simpler and loses nothing.

---

## 5. Extraction script spec (handed to python-engineer)

**Input:** the JS file at `C:\dev\rnd\theatre-genesis\ImaginariumCamera-ViewRig.jsx`. The script
should locate the `const CAM_DB=[...]` array by regex/text-scan (it is not valid JSON — bare
unquoted keys, JS array/object literal syntax) — **do not attempt a generic JS parser**; a targeted
regex-based token extraction (or, more robustly, `json5`/a minimal hand-rolled tokenizer treating
`{id:` / `mod:` / etc. as literal anchors) is sufficient given the fixed, regular shape shown in every
body/mode object read above. Confirm the extracted body count matches the file's own header comment
count ("23 cameras · 198 modes") as a self-check; log a warning (not a hard failure — the header
comment could itself be stale) if it doesn't match.

**Transform:** apply §2.1's table exactly, applying the `""`/`0` → `null` conversion from §1.3 for
`aspectRatio`/`recordingWidthPx`/`recordingHeightPx` only (no other field gets sentinel-to-null
treatment — e.g. a genuine `mxw`/`gw`/`gh` of exactly `0` has not been observed and should NOT be
nulled defensively; only the three fields with observed sentinel usage get the conversion). Do not
validate `provenance` against a closed set — pass through verbatim (§1.2).

**Output:** write `Content/Resources/CameraSensorDB.json` (§4), pretty-printed (2-space indent, for
human diffability on future re-extraction — this file will be committed to git like
`theatre_tools.json` already is per CLAUDE.md's "Generated artifacts" convention), with
`"schemaVersion": 1` at the top.

**Out of scope for the script (explicitly, so it isn't scope-crept):** no C++ struct generation, no
`.pyi` stub, no dispatch registration — this file is not a `theatre_dispatch` handler and does not go
through `theatre_py`'s lib auto-discovery at all. It is a one-off, rerunnable-on-demand transform, not
a pipeline stage.
