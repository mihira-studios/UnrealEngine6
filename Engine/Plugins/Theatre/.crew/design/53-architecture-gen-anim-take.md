# 53 — Architecture: TheatreGenAnimTake

Status: **DRAFT, UNREVIEWED — PHASE 1 (design only).** Architect, 2026-09-25, TIER=hard.
Brief: `51-brief-gen-anim-take.md` (D1–D15 treated as settled; D16 and D17 are later lead rulings applied per the changelog).
Research input: `52-research-waypoint-take-for-genanimtake.md` (its Part B is an agent proposal, not rulings).
Mocks: `53-mock-usd/` (hand-written `.usda` + `README.md` with mechanical validation expectations).

**Labelling rule for this document.** Every recommendation below is an **Architect proposal** unless it cites a
doc 51 decision number (D1–D17), in which case it restates that decision. Nothing here is a lead ruling. Claims I
could not verify from source are marked **UNVERIFIED** inline and collected in §17.

**Changelog**
- **2026-09-25 — updated to doc 51 D18 (as actually landed) and D19; Phase 3 build started (A, B, D).**
- **2026-09-25 — updated to doc 51 D16.** The lead ruled on all 12 open questions (§16 Q1–Q12) plus the root-motion
  door (OW4) and the auto-gait reading (§11.3/§18). Each resolved item below is tagged `RESOLVED — doc 51 D16(n)`
  with a one-line statement of the resolution; text that contradicted the ruling has been rewritten, not just
  annotated. Two items remain open in spirit, not in ruling: D16(1)'s root-motion door is **PROVISIONAL** pending
  the §12 read-back test (nothing further builds on it until that test passes), and D16(11)'s 72 Hz bake rate is
  **ratified pending re-validation** (the spike only proved 60 Hz). Everything else below is a closed decision.
- **2026-09-25 — updated to doc 51 D17** (take + mark data move out of edits into a per-character file,
  REFERENCED into edits). Touches §0, §3, §4 (new §4.1–§4.5, incl. the HARD RULE and four OPEN risks), §5, §6,
  §8.2, §9, §10.2, §13.2, §13.3, §13.6, §14 (OW1, OW2, OW5), §17. Two things D17 did not settle and this pass had
  to: **(a)** the character `rel` does **not survive** the move — tested, USD drops the target (§4.2); replaced by
  an **Architect proposal** `string theatre:genAnim:characterPath` (**change to OW2**); **(b)** D17's text writes
  `over "takes"`, which would hide every take from default traversal — tested; the arc's parent is authored
  `def Scope "takes"` (§4.3). The `inputHash` value is **unchanged** by the move (§8.2).

---

## 0. The design on one screen

```
EDITS layer (..._lay_v001_edits.usda) — ONE reference arc per character, authored ONCE, nothing else (doc 51 D17):
/world/sq02/
  takes/                    def Scope          (NOT `over` — §4.3) one sibling scope per sequence scope, for all takes moved to USD
    hero1_1/                def (typeless here) ( prepend references = @../../../takes/hero1_1/sq02_sh001_hero1_1_genanim.usda@ )

GENANIM file ({shot}/takes/hero1_1/sq02_sh001_hero1_1_genanim.usda, defaultPrim "hero1_1") — ALL of hero1_1's
GenAnimTakes + marks for this shot; the ONLY layer any GenAnimTake writer touches (HARD RULE §4.1).
Composed under /world/sq02/takes/hero1_1/…; file-local namespace /hero1_1/….
/hero1_1                    def Scope          per-character container (the file's defaultPrim)
  string  theatre:genAnim:characterPath = "/world/sq02/chr/hero1_1"      (Architect proposal §4.2 — replaces the rel; OW2 change)
  genAnim_7c1e4a90/         def (typeless)     one GenAnimTake    → composed /world/sq02/takes/hero1_1/genAnim_7c1e4a90
      token   theatre:takeType              = "TheatreGenAnimTake"        (D1 — one-way)
      int     theatre:genAnim:schemaVersion = 1
      string  theatre:genAnim:takeId        = "7c1e4a90-3b2d-4f6e-9a0c-5b1d2e3f4a5b"
      string  theatre:genAnim:displayName   = "Take 1"
      token[] theatre:genAnim:markOrder     = ["m001","m002","m003","m004"]
      int     theatre:genAnim:nextMarkSerial= 5
      -- bake record (absent until first Record) --
      asset   theatre:genAnim:bake:cache             = @./genanim_7c1e4a90/genanim_7c1e4a90_v001/sq02_sh001_hero1_1_genanim_7c1e4a90_v001.usda@   (anchored to THIS file)
      string  theatre:genAnim:bake:inputHash         = "sha256:…"   (Python-computed, §8)
      string  theatre:genAnim:bake:solverFingerprint = "sha256:…"   (C++-computed, §8)
      int     theatre:genAnim:bake:startFrame / endFrame / substeps
      string[] theatre:genAnim:bake:warnings
      string  theatre:genAnim:bake:bakedAt
      m001/ m002/ m003/ m004/  def (typeless)  one mark each
        point3f theatre:genAnim:position      (USD stage units, stage WORLD space, via ue_loc_to_usd)
        double  theatre:genAnim:holdSeconds    (>= 0)
        double  theatre:genAnim:travelSeconds  (UNAUTHORED = blank = natural pace, D15)
        token   theatre:genAnim:gait           ("auto"|"walk"|"run"|"sprint")
        double  theatre:genAnim:turnDegrees    (signed; + = turn to the character's RIGHT)
        double  theatre:genAnim:bake:arriveSeconds / bake:leaveSeconds   (solve results, absent until Record)

/world/sq02/chr/hero1_1/manny/Animation        (lay layer: ..._lay_v001.usda — payload ONLY, D8 + hard rule)
  over "Animation" (prepend payload = @../../../takes/…/…_v001.usda@</Animation>)

/world/sq02/chr/hero1_1/manny/Animation        (master layer — UNCHANGED by this feature)
  def SkelAnimation "Animation" { uniform token[] joints; [half3[] scales] }  + rel skel:animationSource on SkelRoot

{shot}/takes/hero1_1/genanim_7c1e4a90/genanim_7c1e4a90_vNNN/sq02_sh001_hero1_1_genanim_7c1e4a90_vNNN.usd[a|c]
  def SkelAnimation "Animation" { joints (== master's, same order); translations/rotations time-sampled;
                                  scales static }   ROOT MOTION LIVES IN THE `root` JOINT (§13.1)
```

---

## 1. Scope

In: USD schema for takes/marks/bake record; layer ownership; cache file location + activation (D8); staleness;
mark-kind derivation (D13/D15); dispatch handler surface (UE units); C++ module placement; FTheatreNavAction reuse;
solver timing contract (D3/D4/D5/D13/D15); bake pipeline (D6/D7/D11/D12/D14); build plan.

Out: the solver's internal algorithm beyond its contract; Slate layout (D15 is authoritative for card vocabulary);
the corner-rounding re-architecture (doc 51 addendum: prototype for v1, re-architect after).

---

## 2. Schema form — typeless `def` + namespaced custom attributes (Architect proposal)

Chosen: **typeless `def` prims with `theatre:genAnim:*` custom attributes; one `theatre:takeType` token.**
Rejected: a codeless typed schema (`def TheatreGenAnimTake`) or applied API schema (`TheatreGenAnimTakeAPI`).

Why (the kill argument is the second bullet):
- Theatre runs **two USD runtimes** against the same files: UE's bundled USD (the stage actor) and theatre_py's pxr
  (rez `OpenUSD-25.05` / usd-core). A codeless schema must be registered (plugInfo + generatedSchema) in **both**.
- **A schema changes what `Get()` returns.** Schema attributes have fallback values; an unauthored attribute
  resolves to the fallback in a runtime that has the plugin and to `None` in one that doesn't. The staleness hash (§8)
  and the solver's inputs would then silently differ between the two runtimes. Typeless prims have no fallbacks:
  absent means absent everywhere.
- UE: a prim with an unregistered type is treated like a typeless prim anyway; a registered typed schema buys UE
  nothing (no translator would exist for it).
- Reversible direction: a typeless-with-attrs prim can later be given a `typeName` (migration = set one field) if a
  schema is ever wanted. The reverse is harder. The attribute names are the actual one-way door, not the prim type.

Takes and marks are **not Xformable**, and mark positions are **raw attributes, not xformOps**: they must not inherit
an ancestor transform and must not become UE scene components (see §13.3).

---

## 3. Namespace and prim naming

| Thing | Path / name | Rule |
|---|---|---|
| Takes scope | `/world/{scope}/takes` (`def Scope`, authored in edits) | Sibling of `chr`/`prp`/`cameras` (CLAUDE.md stage convention). Named generically on purpose: D2 records the lead's direction to move all shot uasset data to USD; other take types can land here later with their own `theatre:takeType`. |
| Per-character arc prim | `/world/{scope}/takes/{slot}` — `{slot}` = the character slot's prim name (`hero1_1`) | doc 51 D17. Typeless `def` + one `prepend references` in edits; `def Scope "{slot}"` (+ `characterPath`) in the genanim file. One per character per shot; authored once by the first `create_gen_anim_take` for that character. |
| Take prim | `/world/{scope}/takes/{slot}/genAnim_<first 8 hex of takeId>` (file-local `/{slot}/genAnim_…`) | Created once, **never renamed**. Collision (1 in 4.3e9 within one character file) → creation retries with a new GUID. |
| Mark prim | `m001`, `m002`, … from `nextMarkSerial` | Monotonic, **never reused** after delete, **never renamed** on reorder. Readable for agents ("move m003"). |
| Take identity | `theatre:genAnim:takeId` = RFC-4122 GUID string, lowercase, hyphenated | Survives a lay-version carry (§13.2) and names the cache folder. |

`{scope}` is the sequence scope (`MVL_SCOPE`, e.g. `sq02`), matching `/world/sq02/chr/hero1_1`.

---

## 4. Which layer holds what

| Layer | GenAnimTake content | Written by | Hard-rule check |
|---|---|---|---|
| `{shot}/lay/layout/{ver}/..._lay_{ver}_edits.usda` | **one** `def "{slot}" (prepend references = @../../../takes/{slot}/{seq}_{shot}_{slot}_genanim.usda@)` per character under `def Scope "takes"` — **nothing else, ever** (no take/mark prims, no properties) | `animlib.create_gen_anim_take`, once per character per shot (the only GenAnimTake write edits ever receives) | doc 51 D17. D2's "in the shot's edits layer" is **superseded by D17** for storage: the data *composes* through edits, it is not *authored* there. |
| `{shot}/takes/{slot}/{seq}_{shot}_{slot}_genanim.usda` — **the genanim file** | defaultPrim `def Scope "{slot}"` + `characterPath`; every take prim, mark prim and bake record for that character in that shot | every GenAnimTake writer (§9), via Sdf, **only** here (§4.1) | doc 51 D17. Referenced, **not** payloaded (D17: payloads unload and takes would vanish). **Not** in the stage's layer stack. |
| `..._lay_{ver}.usda` | `over "Animation" (prepend payload = @cache@</Animation>)` on the character's skel-root leaf — nothing else | **existing** `animlib.load_skel_anim_to_layer` via `UTheatreStatics::AddAnimationToLayer` (D8) | lay = payload only. Activation (D8) is not "take data" — this write is unchanged by D17. |
| `master/{seq}_master.usda` | **nothing new.** Static binding (`joints`, `[scales]`, `skel:animationSource`) stays as authored by `bind_skel_topology_to_master` | — | master = static skel binding. |
| `{seq}_scene_clips.usda` | **nothing.** | — | pure ClipsAPI. |
| cache file (own layer) | `def SkelAnimation "Animation"` with time-sampled `translations`/`rotations` incl. root motion; static `joints` (== master's); `scales` TIME-SAMPLED whenever any joint's scale drifts (GASP correctives do — §12.9) | C++ baker (§12) | Composes via the lay payload only. `joints` in the cache is **shadowed** by master's local opinion (L beats P) — see §12 step 7 for why it is still authored. |

The take never writes the character's slot xform, never writes to master, never writes skel topology outside master,
and never writes the stage edit target (§4.1).

### 4.1 HARD RULE — GenAnimTake authoring writes ONLY the per-character genanim file (doc 51 D17)

**All GenAnimTake authoring — add / drag / reorder / remove marks, every param edit (hold, travel, gait, turn,
displayName), and Record's bake record — writes ONLY the per-character genanim file, via Sdf
(`Sdf.Layer` + `Sdf.ChangeBlock` on that layer's specs), never through the stage edit target.** Source: doc 51 D17
("never the stage edit target (edits is UE's viewport-drag target and often dirty)").

Concretely:
- Writers resolve the file from `(stage_path, shot, slot)` (a new `_gen_anim_paths` helper next to
  `stagelib/_shot_layer_paths.py`) and author **file-local** paths (`/{slot}/genAnim_…/m003`), never composed stage
  paths. They never call `stage.SetEditTarget`, `UsdAttribute.Set` on the composed stage, `primlib.define_prim`,
  `set_custom_string_attr`, `set_prim_transform*`, or `build_prim_hierarchy_over` — all of those author into
  whatever the edit target is.
- **The viewport mark-drag handler obeys this rule.** A mark is a typeless prim with a raw `position` attribute,
  not an xformOp, so it has no UE scene component to drag (§2, §13.3). The handle is a `TheatreGenAnimEditor`
  widget: during the drag it previews in C++ only; on **mouse-up** it dispatches **one**
  `animlib.set_gen_anim_mark(…, location=[x,y,z])`, which writes `position` into the genanim layer. It must **not**
  be implemented as a UE transform edit on the stage (no `UUsdPrimTwin`/component transform write, no
  `set_prim_transform`), which would land in edits. Per-mouse-move dispatch is also forbidden (it would make every
  frame of a drag a file write — §4.4 (iii)).
- The only GenAnimTake write edits ever receives is the one-time arc (`create_gen_anim_take`, first take for that
  character). The only GenAnimTake write lay receives is D8's activation payload swap (unchanged).
- Reads of take data for the solver and the hash come **from the genanim layer** (Sdf), not the composed stage,
  and are preceded by the shadow guard (§4.4 (i)). The composed stage is still read for everything that is *not*
  take data: stage metadata, the character's world transform, composed `joints`.

### 4.2 The character `rel` does not survive the move — tested; Architect proposal: `string characterPath` (OW2 change)

**What happens (usd-core 0.26.8, tested, not assumed).** A relationship authored inside the referenced genanim file
has its targets path-mapped through the reference (`/hero1_1` → `/world/sq02/takes/hero1_1`). The target
`</world/sq02/chr/hero1_1>` is **outside** the reference's source namespace, so it cannot be mapped and USD **drops
it**:
- `rel.HasAuthoredTargets() == True`, `rel.GetTargets() == []`.
- `stage.GetCompositionErrors() == []` — **the composition-error check does not see it.** The only signal is a TF
  *warning* emitted at query time ("refers to a path outside the scope of the reference … Ignoring.").
- So a plain "no composition errors" gate would pass a take whose character had silently vanished. Mock validation
  V29 reproduces this as a negative control; V27 scans every stage rel for authored-but-dropped targets.
- Moving the rel into edits would fix composition but violate §4.1 — rejected, as instructed.

**Other path-typed data checked:** `markOrder` is `token[]` (names, not paths — not remapped, verified V7);
`bake:cache` is an `asset` path — asset paths are **anchored to the layer that authors them**, so it now anchors to
the genanim file (fixed in the mock: `@./genanim_<8hex>/…@`, verified V18/V26); no other `rel` or `SdfPath`-valued
data exists on takes or marks. `skel:animationSource` lives in master and is unaffected.

**Chosen (Architect proposal): `custom string theatre:genAnim:characterPath`, an absolute stage path, authored ONCE on
the file's per-character root prim `/{slot}`** (not per take — the file is per character, so one value cannot
disagree with another). Validated **loudly on every load** (`list_gen_anim_takes`, `get_gen_anim_take`, the C++
projection): it must (1) name a valid prim on the composed stage, (2) whose name equals the file's slot directory
segment, (3) equals the referencing arc prim's name. Any failure is a hard error — take state **ORPHANED**, card
shows it, bake refused — never a silent pick.

Rejected alternative: **derive the character from the file's slot + convention** (`/world/{scope}/chr/{slot}`).
It hard-codes the `chr` category and the scope into the resolution rule; the first prop-driven or re-scoped
character composes a *plausible wrong* path with nothing authored to contradict it. Explicit data plus a
convention cross-check (the three assertions above) fails loudly in both directions; convention alone fails
silently in one. The cost of the string: it does not follow a namespace edit of the slot — but neither did the
rel across files, and a dangling string is caught by assertion (1) exactly as a dangling rel was (§13.3).

**Hash recipe (§8.2):** the `"character"` input was already the target path *as a string*; it is now read from
`characterPath` instead of the rel target. Same form, same value → **`inputHash` is byte-identical** (validator
V21: `sha256:fa1252565b172d2aaa81e2bbfff6faa08f66ba0309815b5f2fa8c4973257cf83`, before and after). This is still a
**change to OW2** (attribute name + type + placement: `rel` on the take → `string` on the per-character root).

**RESOLVED — doc 51 D19:** `string theatre:genAnim:characterPath` checked on every load, loud ORPHANED error.

### 4.3 `def Scope "takes"`, not D17's literal `over "takes"` — tested

D17's text writes `over "takes" { def "{slot}" (…) }`. Nothing else defines `/world/{scope}/takes`, and an
`over`-only parent is **undefined**: `UsdPrimDefaultPredicate` traversal skips it and its entire subtree (tested:
with `over "takes"`, `IsDefined() == False` and `stage.Traverse()` returns nothing under it — V30). Anything that
traverses (outliner VM, `list_gen_anim_takes` if written with `Traverse`, UE's stage actor — UNVERIFIED for UE) would
see no takes, silently. The first `create_gen_anim_take` in a shot therefore authors `def Scope "takes"` (idempotent),
and each character arc is a typeless `def "{slot}"` beneath it; the prim type (`Scope`) of the arc prim is authored
**once**, in the genanim file. Read D17's `over` as "don't clobber an existing scope", which `def` in edits also
satisfies.

### 4.4 OPEN / UNVERIFIED risks — orchestrator's challenges (NOT resolved)

These were raised by the orchestrator; they are stated here as open, not answered. Where I tested something, the
test is cited; the risk itself remains open.

**(i) A local opinion under the arc silently shadows the file.** Any spec authored in edits (or lay, master, the
session layer — anything in the root layer stack) at or below `/world/{scope}/takes/{slot}/…` is **stronger than the
reference** (L beats R) and would silently outrank every later write to the genanim file. Reproduced in usd-core
(scratch probe, in memory, never saved): a composed-stage `Set` on `m002.position` with edits as edit target
authored an `over` chain in edits; a subsequent correct Sdf write to the genanim file changed the file but the
composed stage kept showing the edits value — no error, no warning. Sources that could author there: a viewport
handle implemented as a transform edit, the outliner's `Request*` mutations (the takes scope is hidden per D16(9),
which reduces but does not remove this), an agent calling generic `primlib`/`set_custom_string_attr` on a composed
take path. **Proposed guard (Architect proposal):** every GenAnimTake reader and writer first runs
`assert_no_shadow(stage, slot)` — walk every layer of `stage.GetLayerStack(includeSessionLayers=True)` and fail
**loudly** (state `SHADOWED`, listing layer + spec paths) if any spec exists strictly below the arc prim, or any
property spec on the arc prim itself; and take data is read from the genanim layer, not the composed stage, so the
solver can never quietly consume a shadowed value. Mock check V25 runs exactly this guard. Whether a SHADOWED take
offers a "clear local overrides" action is a later UI call.

**RESOLVED — doc 51 D19:** read take data from the genanim layer itself and error loudly (SHADOWED) if edits holds an override. The implemented guard scans the whole root layer stack incl. session layers (a superset of D19's 'edits').

**(ii) Do UE's USD runtime and theatre_py's `pxr` share one Sdf layer registry in-process? — UNVERIFIED.** If yes, a
Python Sdf write to the genanim layer is the same `SdfLayer` object the stage actor's stage composes, change
notices fire, and the stage actor resyncs `/world/{scope}/takes`. If no, the Python write is invisible to the open
stage until a reload, and a UE-side save could write the stale copy over it. Evidence either way, none conclusive:
UE ships its own `pxr` bindings (`Engine/Plugins/Runtime/USDCore/Content/Python/Lib/Win64/site-packages/pxr`) and the
Theatre plugin bundles no separate USD in `Content/Python/Lib/site-packages` — suggestive of one shared runtime, but
which `pxr` wins on `sys.path` at dispatch time was not checked. The 2026-09-14 split-brain test proved in-process
consistency for the MCP server only; "whether the editor's `AUsdStageActor` sees an unsaved edit" is recorded as
still unproven. **Needed test (phase 2, lead-run):** in Shot mode, Sdf-write a mark `position` into the genanim
layer via dispatch **without saving**, then read the same attribute through the stage actor's C++ stage; and check
the stage actor received a change notice for `/world/{scope}/takes`.

**(iii) Save ownership of the genanim file, including an interrupted Record — OPEN.** The file is **not** in the
stage's layer stack: `exit_shot` saves edits only (`exit_shot.py:72-73`), and "save the edits layer on card close"
(the pre-D17 plan) no longer covers take data. Tested in usd-core: `Usd.Stage.Save()` **does** save a dirty
*referenced* layer (the genanim file was written by `stage.Save()` in a scratch copy) — so any UE path that calls
`UsdStage::Save` would save it too (UNVERIFIED which save UE's stage actor calls). Architect proposal, pending lead
ratification because it departs from the house no-save contract (CLAUDE.md): **genanim writers are write-through**
— each atomic authors in one `Sdf.ChangeBlock` and then `Save()`s the genanim layer before returning. The file is
small (marks + one bake record), and write-through removes the "who saves it, when" question and any dirty state a
UE-side save could race. This is only tolerable because §4.1 forbids per-mouse-move dispatch.
**Interrupted Record**, with the §12 order (cache written → `record_gen_anim_bake` writes + saves the genanim file →
D8 activation writes + saves lay): killed before the record → an orphan immutable cache file, take unchanged (still
STALE/NEVER_BAKED — correct); killed after the record, before activation → take FRESH but inactive (derived §5 —
visible, re-activate fixes it); killed mid-`Save()` → depends on whether Sdf's file writer is temp-file + rename
(UNVERIFIED for both usd-core and UE's build); a torn genanim file would lose **every** take for that character, which
is D17's own "write errors" concern turned into a blast radius. Needs a verified answer before Phase A ships.
**Arc persistence** (same risk, creation side): the one-time edits arc must be saved or the genanim file composes
nowhere after a reopen (no error — the file simply is not referenced). Saving edits to persist it also persists every
unsaved artist edit in edits. Candidate mitigations, undecided: author the arc at shot creation for every
character slot (when edits is clean), or have `list_gen_anim_takes` flag any `{shot}/takes/{slot}/*_genanim.usda`
on disk with no arc as UNREFERENCED (loud) (superseded by D19: in-memory arc + loader re-add).

**RESOLVED — doc 51 D19 (save policy):** the genanim file is saved on every write (sole writer; deliberate exception to the house no-save rule, for this file only). The one edits arc is authored IN MEMORY and saved with the artist's normal save — never force-saved; the shot loader re-adds a missing arc from the genanim files it finds under takes/. Whether Sdf Save is temp-file + rename is being verified in Phase A (P3.A); result to be recorded here.

**(iv) Takes shared across layout versions break "active is derived" — Python-engineer finding, OPEN.** D17's
consequence: a layout-version copy carries the arc, so `edits_v001` and `edits_v002` reference the **same** genanim
file (the arc's `../../../takes/…` resolves identically from every `lay/layout/{ver}/`). The lay payload, however,
is per version. After a re-Record in v002 (take's `bake:cache` → cache v002, `lay_v002` payload → v002), v001's
`lay_v001` still plays cache v001 while the shared take record says v002 — so in v001 the take is **derived
INACTIVE** although its own earlier bake is what plays. Nothing errors. And any mark edit made "in v002" is equally
an edit to v001's take. Either accept "a layout version is not a snapshot of its takes" explicitly (and make the
card say which cache the lay is playing, not just active/inactive), or version-qualify the bake record. Not decided
here; D16(12) put layout-version ownership out of scope, but this consequence is D17's, not the pre-existing hazard.

**RESOLVED (display) — doc 51 D19:** a bake made in another layout version shows a 'baked in another layout version' badge. Orchestrator decision (not a lead ruling): `record_gen_anim_bake` additionally authors `string theatre:genAnim:bake:layoutVersion` (e.g. "v001", the layout version whose lay received the activation), NOT an inputHash input; `get_gen_anim_take` reports `baked_in_other_layout_version` = (bake:layoutVersion is authored and != current layout version).

### 4.5 The file name is provisional on a one-way door

D17: "name's fine for now". But the name is written into every edits layer's arc (and every carried layout
version). Renaming later = rewriting the arc in every edits file of every shot plus moving files — a migration, not
a rename. Recommend fixing the name before Phase A authors a real one.

**RESOLVED — doc 51 D19:** the file name `{seq}_{shot}_{slot}_genanim.usda` is FINAL.

---

## 5. Cache file: location, format, payload, activation (D8)

**Location** (Architect proposal — mirrors `animlib/save_animation.py:237-244` exactly, with prefix `genanim_<8hex>`):
```
{shot_dir}/takes/{slot_name}/genanim_<8hex>/genanim_<8hex>_v{NNN}/{seq}_{shot}_{slot_name}_genanim_<8hex>_v{NNN}.usd[c|a]
```
`{shot_dir}/takes/` is outside the versioned `lay/layout/{ver}/` directory, so a lay-version carry keeps every
relative asset path valid (both `lay/layout/v001/` and `lay/layout/v002/` resolve `../../../takes/…` to the same
file — §13.2). Version numbers come from the existing `animlib.next_take_version` scan.

**The genanim file sits next to its caches (doc 51 D17):**
```
{shot_dir}/takes/{slot_name}/{seq}_{shot}_{slot_name}_genanim.usda          ← takes + marks (referenced from edits)
{shot_dir}/takes/{slot_name}/genanim_<8hex>/genanim_<8hex>_v{NNN}/…usd[c]   ← caches (payloaded from lay)
```
`.usda` per D17's text (small, diffable, frequently rewritten — two-way door). **Relative asset paths authored in the
genanim file anchor to the genanim file**, so `bake:cache` is `@./genanim_<8hex>/genanim_<8hex>_v{NNN}/…@`. The
leading `./` is deliberate (Architect proposal): an anchored-relative path, never an `ArDefaultResolver` search-path
lookup — `os.path.relpath` (as used by `add_payload.py:37`) emits no `./`, so the writer must prefix it. The lay
payload's own path (`../../../takes/…`, authored by `add_payload(make_relative=True)`) is unchanged and still anchors
to lay. V18/V26 verify both resolve to the same file.

**Immutability** (Architect proposal): a cache file is written once and never modified. A re-Record writes `v{NNN+1}`
and repoints the payload. Rationale: UE's USD asset cache keys AnimSequences by content hash
(`USDSkelSkeletonTranslator.cpp:1825-1837`), `Sdf` layers are pinned per process (`utils/layer_registry.py`,
CLAUDE.md), and a carried lay version may reference the same file — overwrite-in-place would make all three stale
silently. Old versions are retained (disk is cheap; D12 says each bake is its own result). Garbage collection is a
later tool.

**Format**: `.usdc` in production (a 161-joint × ~400-frame bake is ~4–5 MB as text; it is also re-flattened into the
shot clip). Mocks use `.usda` for readability. Two-way door: readers take any extension.

**Payload + activation (D8)**: activation is **the existing `TheatreAnimTake` path**, unchanged:
`UTheatreShots::ActivateTakeForPrim` (`TheatreShots.cpp:193-204`, one active take per prim, deactivates the
current one) → `UTheatreGenAnimTake::SetTakeActiveState(true)` → `UTheatreStatics::AddAnimationToLayer`
(`TheatreStatics.cpp:382-423`) → `load_skel_anim_to_layer(lay, slot, cache)` (swap-in: `remove_payload` +
`add_payload(target_prim_path="/Animation", make_relative=True)`, `load_skel_anim_to_layer.py:122-131`).
Deactivation → `unload_skel_anim_from_layer`. No GenAnimTake-specific activation code.

**"Which take is active" is derived, not stored** (Architect proposal): a GenAnimTake is active iff the composed
lay payload on its character's `Animation` leaf resolves to the same file as its `theatre:genAnim:bake:cache`.
No `active` attribute — a second copy of that truth could disagree with the payload, and the payload is what UE
actually plays.

---

## 6. Take identity and selection matching

- **USD identity** = `theatre:genAnim:takeId` (GUID). Prim path is the address; GUID is the identity.
- **UObject projection** (`UTheatreGenAnimTake`): rebuilt from `querylib.list_gen_anim_takes` on shot load and
  refreshed on USD change under `/world/{scope}/takes`. It holds `TakePrimPath` (composed,
  `/world/{scope}/takes/{slot}/genAnim_…`) + `TakeId` as transient caches; `ParentPrimPath` comes from the
  per-character `characterPath` string (§4.2), validated.
- **Selection** (Architect proposal): the take exposes one timeline section whose `FTheatreSectionBase::SectionId`
  is **set to the take's GUID** (parsed from USD). The editor subsystem resolves a selected section by GUID
  (`GetSectionIndexById`-style, `TheatreWaypointTake.h:47`), not by `FStructView` pointer equality
  (`TheatreWaypointEditorSubsystem.cpp:410-428` — which cannot work when the section is rebuilt from USD).
- **Integration risk — the biggest C++ one** (see §10, §16 Q12 — **RESOLVED — doc 51 D16(14)**: GenAnimTakes are
  kept out of the shot uasset; a phase-2 `unreal-engineer` feasibility read of every `ActorTakes` consumer is the
  first phase-2 task, gating the mechanism, not the decision): `UTheatreTakeBase` persists `Name`,
  `ParentPrimPath`, `bIsBaked`, `bIsTakeActive`, `TakeFilePath`, `TakeUsdPath` as UPROPERTYs
  (`TheatreTakeBase.h:44-124`), and `UTheatreShots::SaveShot` writes `ActorTakes` to the shot uasset. D2 says the
  projection holds nothing USD doesn't. Every one of those fields must be *projected* for GenAnimTake, and a
  GenAnimTake must never be resurrected from the uasset over what USD says.

---

## 7. Mark kinds (D13, D15) — derived, never stored

Given `markOrder = [m_0 … m_n]`:

| Kind | Rule | Trajectory (D13) |
|---|---|---|
| START | index 0 | take t=0 is here; Hold/Turn editable; Travel/Gait **must be unauthored** (validated) |
| GOAL | index n, n ≥ 1 | always a stop (velocity 0 at end); Hold/Turn apply after arrival |
| STOP | interior, `holdSeconds > 0` **or** `turnDegrees != 0` | exact: velocity 0 within 5.0 cm, legs split, standing turn |
| PASS | interior, otherwise | route hint; corner rounded; timing at closest approach |

This is exactly `FTheatreNavAction::IsNoOp()` (`TheatreNavAction.h:108-111`) under the mapping in §10.3, as D13
requires. A take with one mark (START only) is valid but not bakeable. D15 "Add Marks APPENDS": a new mark gets the
next serial and is appended to `markOrder`, so it becomes GOAL and the old GOAL becomes interior (PASS or STOP by
its own hold/turn). Reorder keeps START at index 0 (D15 "START row fixed"; validated).

---

## 8. Staleness

### 8.1 Two fingerprints, each computed by exactly one language (Architect proposal)

A byte-identical canonicalisation implemented twice (C++ and Python) is a classic silent-divergence bug, especially
for floats. So:

| Fingerprint | Computed by | Covers | Mismatch means |
|---|---|---|---|
| `bake:inputHash` | **Python only** (`querylib.get_gen_anim_take`) | everything authored on the stage that the solve reads | **STALE** (hard): Record needed; D15 "dirty" |
| `bake:solverFingerprint` | **C++ only** (baker) | solver/baker code version + every tunable it read | **SOLVER DRIFT** (soft): badge, still playable — **RESOLVED — doc 51 D16(6)**: soft badge confirmed, not hard STALE |

**No TOCTOU**: the baker obtains `input_hash` from the same `get_gen_anim_take` response it solves from, and
`record_gen_anim_bake` writes *that* value — it never recomputes. An edit made during a bake therefore leaves the
take correctly STALE afterwards.

### 8.2 `inputHash` canonical serialisation (exact)

```python
def _h(x: float) -> str:            # exact, locale-free, no repr() ambiguity
    x = float(x)
    if x == 0.0: x = 0.0            # normalise -0.0
    return x.hex()

canonical = {
  "schema": 1,
  "takeType": "TheatreGenAnimTake",
  "upAxis": UsdGeom.GetStageUpAxis(stage),                   # "Y"
  "metersPerUnit": _h(UsdGeom.GetStageMetersPerUnit(stage)),
  "timeCodesPerSecond": _h(stage.GetTimeCodesPerSecond()),
  "startTimeCode": _h(shot_start),                            # §11.4
  "character": characterPath,                                 # "/world/sq02/chr/hero1_1" — the per-character root's
                                                              # string (§4.2), validated; was the rel target as a
                                                              # string pre-D17: same form, same value, same hash
  "characterXform": [_h(v) for row in M for v in row],        # UsdGeom.Xformable(slot).ComputeLocalToWorldTransform(shot_start), row-major, 16
  "skelJoints": sha256("\n".join(composed Animation.joints)).hexdigest(),
  "marks": [ {                                                # in markOrder
      "p": [_h(c) for c in position],                         # float(Gf.Vec3f component) — the authored float32, exactly
      "hold": _h(holdSeconds or 0.0),
      "travel": None if travelSeconds unauthored else _h(travelSeconds),
      "gait": gait or "auto",
      "turn": _h(turnDegrees or 0.0) } ... ]
}
blob = json.dumps(canonical, sort_keys=True, separators=(",", ":"), ensure_ascii=True, allow_nan=False).encode("utf-8")
input_hash = "sha256:" + hashlib.sha256(blob).hexdigest()
```
Take/mark values are read from the **genanim layer's specs** (`Sdf.AttributeSpec.default`) after the §4.4 (i) shadow
guard passes — with no shadowing opinion this equals `Usd.Attribute.Get(Usd.TimeCode.Default())` on the composed
stage (the mock's V21 computes it from the composed stage and gets the same hash); stage metadata, `characterXform`
and `skelJoints` still come from the composed stage. A time-sampled mark attribute is rejected (raise), never hashed. Mark **names are excluded** (a delete + identical re-add solves identically, so it must not be stale);
**order is included** (it is the list order).

### 8.3 What is deliberately excluded, and what each exclusion costs

| Excluded input | Consequence (a bake that looks fresh but isn't) | Mitigation |
|---|---|---|
| **Navmesh / collision / set geometry** | Set dressing moved after the bake: the baked path may cross it; take shows FRESH. **This is the one real silent-wrongness hole.** | Not hashable cheaply or stably. **RESOLVED — doc 51 D16(7)**: accepted, not detected in v1; no on-demand route-clearance check funded. |
| Other characters' takes | By construction (D11). Two takes may collide; neither goes stale. | D10 proximity warning + ghosts. |
| ABP, motion-matching DB, Chooser, anim content | Poses come from older content; **root trajectory and every mark time are unaffected** because root motion is off and C++ owns the transform (doc 51 Goals, ruling 2026-09-22). Cosmetic only. | None needed; re-Record refreshes. |
| Chooser randomness | Accepted (D14). | — |
| Mark names, displayName, bake results | Do not affect the solve. | — |
| Character rest pose / proportions | Cosmetic (same skeleton, D-constraints: Manny only). | `skelJoints` catches a skeleton swap. |

In `solverFingerprint` (C++), not `inputHash`: solver+baker code version constant (hand-bumped when solve semantics
change), engine version string, SHA-256 of the gait-profile asset content (D9; today `Saved/TheatreGaitProfile.json`),
sorted `name=value` of every `Theatre.Nav.*` / `Theatre.GenAnim.*` CVar the solve/bake reads (corner rounding
`Round`/`LatAccelCmS2`/`MinRadiusCm`, `MarkApproachDecelCmS2`, gait bands, …), substeps, settle parameters, proxy
mesh + ABP asset paths. Exclusion consequence if this fingerprint were dropped: a CVar or code change between bakes
leaves old bakes looking fresh.

### 8.4 States (reported by `get_gen_anim_take` / projected in C++)

`NEVER_BAKED` (no `bake:inputHash`) → `MISSING_CACHE` (cache asset doesn't resolve on disk) → `STALE`
(input hash differs) → `SOLVER_DRIFT` (C++ only) → `FRESH`. First match wins. D15 behaviour: Play/Record on
NEVER_BAKED/STALE/MISSING_CACHE → solve + bake; FRESH/SOLVER_DRIFT → play/scrub.

**Post-D17, checked before all of the above (Architect proposal):** `SHADOWED` (a root-layer-stack spec exists below
the arc, §4.4 (i)) and `ORPHANED` (`characterPath` fails any §4.2 assertion). Both are hard errors: no solve, no
bake, card shows the state and the offending paths.

---

## 9. Dispatch handlers — UE-coords contract on every one

All values across the boundary are UE: locations `[x, y, z]` cm Z-up; angles degrees, **+ = right turn** (UE yaw
sign, `TheatreNavAction.h:52-54`); times seconds. Conversion at handler entry/exit only, through
`utils/usd_conversion_utils.py` (`ue_loc_to_usd` / `usd_loc_to_ue`). `stage_path` is the **scene root** and
`shot` the shot id, resolved through `stagelib/_shot_layer_paths.shot_layer_paths` (same as
`set_shot_instance_transform`). **Post-D17:** every writer authors the per-character **genanim file** only, via
Sdf, on file-local paths (§4.1), after the shadow guard (§4.4 (i)); the file is pinned via
`utils/layer_registry.py` like any other authored layer. Save policy is **RESOLVED by doc 51 D19:** write-through for the genanim file; edits arc in memory, never force-saved. The pre-D17 text ("no-save atomics on the pinned edits layer; C++ saves
edits on card close and on Record") no longer holds: saving edits does not save the genanim file.
`take_path` arguments are **composed** stage paths (`/world/{scope}/takes/{slot}/genAnim_…`); writers map them to
file-local paths by stripping `/world/{scope}/takes` (and refuse any path not of that shape).
Per the "no raw quaternions to agents" rule, any returned orientation is `yaw_degrees` + `{forward, right, up}`.

**Mark dict** (returned everywhere):
`{"name": "m003", "index": 2, "kind": "START|PASS|STOP|GOAL", "location": [x,y,z] /*cm*/, "hold_seconds": float,
"travel_seconds": float|None, "gait": "auto|walk|run|sprint", "turn_degrees": float,
"baked": {"arrive_seconds": float, "leave_seconds": float} | None}`

| Handler | Signature | Notes |
|---|---|---|
| `animlib.create_gen_anim_take` | `(stage_path, shot, character_prim_path, start_location: list[float]\|None = None, display_name: str = "") -> dict` | If the character has no genanim file yet: creates it (defaultPrim `def Scope "{slot}"` + `characterPath`), then authors — **once** — `def Scope "takes"` + `def "{slot}" (prepend references = …)` in edits (the only edits write in this design, §4.1). Order: genanim file created + saved first, then the arc. The arc must reach disk or a saved genanim file composes nowhere on reopen — but saving edits also persists the artist's other unsaved edits in it (OPEN, §4.4 (iii)). Then creates the take + START (`m001`) **in the genanim file**. `start_location` None = slot's composed world location. Refuses non-Manny characters (skelJoints check, doc 51 v1 constraint). Returns take dict. **D19:** the arc is authored in memory only (not saved); `stagelib.ensure_gen_anim_arcs` (Orchestrator decision, new handler) re-adds missing arcs in memory for the shot loader; `list_gen_anim_takes` reports on-disk genanim files with no arc as UNREFERENCED. |
| `animlib.add_gen_anim_mark` | `(stage_path, shot, take_path, location: list[float]) -> dict` | Appends (D15). New mark: hold 0, travel unauthored, gait "auto", turn 0. |
| `animlib.set_gen_anim_mark` | `(stage_path, shot, take_path, mark_name, location=None, hold_seconds=None, travel_seconds=None, clear_travel: bool = False, gait=None, turn_degrees=None) -> dict` | `None` = unchanged. `clear_travel=True` removes the attribute spec (blank). Validates hold ≥ 0, travel > 0, gait token, turn ∈ [-180, 180], START has no travel/gait. |
| `animlib.remove_gen_anim_mark` | `(stage_path, shot, take_path, mark_name) -> dict` | Refuses START. Removes prim + `markOrder` entry in one `Sdf.ChangeBlock`. |
| `animlib.reorder_gen_anim_marks` | `(stage_path, shot, take_path, mark_order: list[str]) -> dict` | Must be a permutation with START first. |
| `animlib.set_gen_anim_take_info` | `(stage_path, shot, take_path, display_name: str) -> dict` | |
| `animlib.delete_gen_anim_take` | `(stage_path, shot, take_path) -> dict` | If active, unloads the payload first (`unload_skel_anim_from_layer`). Cache files are kept. |
| `animlib.new_gen_anim_cache_path` | `(stage_path, shot, take_path) -> str` | Next `_v{NNN}` path; creates the directory. Called by the baker before writing. |
| `animlib.record_gen_anim_bake` | `(stage_path, shot, take_path, cache_path, input_hash, solver_fingerprint, start_frame: int, end_frame: int, substeps: int, mark_results: list[dict], warnings: list[str], activate: bool = True) -> dict` | The only bake-record writer. Refuses unless the cache has `/Animation` with `joints` **identical, in order,** to the composed master `joints`. Writes all `bake:*` attrs in one `Sdf.ChangeBlock` **into the genanim file**, saves the genanim file (not edits). Activation itself is done by C++ through D8's path, not here — `activate` only tells C++ what the caller wants (Architect proposal: keep the one activation path in one place). |
| `querylib.list_gen_anim_takes` | `(stage_path, shot, character_prim_path: str\|None = None) -> list[dict]` | `{take_path, take_id, display_name, character, mark_count, state, is_active}` |
| `querylib.get_gen_anim_take` | `(stage_path, shot, take_path) -> dict` | Full take: marks (UE), `input_hash` (current), `state`, `is_active`, `bake` record, `character` `{prim_path, location, yaw_degrees, forward, right, up}`, `shot_start_frame`, `fps`. |
| `querylib.get_gen_anim_root_trajectory` | `(stage_path, shot, take_path, frame_step: int = 1) -> dict` | From the take's cache (active or not) via `UsdSkel.AnimQuery` × the Skeleton's world transform on the shot stage, then `usd_loc_to_ue`. `{frames, locations: [[x,y,z]], yaw_degrees, forward}`. Feeds ghosts, D10 proximity and agents (the slot's own transform no longer tells you where she is — §13.1). |
| *(existing)* `animlib.load_skel_anim_to_layer` / `unload_skel_anim_from_layer` | unchanged | D8. |

All new writers regenerate `theatre_tools.json`; per CLAUDE.md, re-run `generate()` deliberately — do not trust
the mtime check.

---

## 10. C++ architecture

### 10.1 Placement (Architect proposal — **recommend, not decide**)

| Piece | Module | Why |
|---|---|---|
| `UTheatreGenAnimTake`, `ETheatreTakeType::GenAnimTake` (append at the END of the enum) | `Theatre` (`TimelineObjects/`) | Same home as every take type (doc 52 §1). |
| Timing solver `FTheatreGenAnimSolver` | `Theatre` (`Blocking/`) | Next to `TheatreNavGroup`, corner rounding, driver. |
| Baker `UTheatreGenAnimBaker` + cache writer | `Theatre` (`Blocking/`, cache writer `Private/`) | Needs the proxy, driver, PathFollowing, USDUtilities. |
| Card, handles, ghosts, editor subsystem | **new module `TheatreGenAnimEditor`** | Mirrors `TheatreWaypointEditor` (doc 52 §1). Keeps Slate/actor-authoring out of core. |

**Recommendation**: new `TheatreGenAnimEditor` module, and as part of it **extract** the placement
`IInputProcessor` (today file-local in `TheatreWaypointEditorSubsystem.cpp:45-179`) and `UTheatreWaypointPathComponent`
into a shared public location rather than copying them. Alternative (extend `TheatreWaypointEditor`): fewer modules,
but couples a take that authors USD to one that authors uasset, and its subsystem's singular
`ActiveTake`/`ActiveSectionIndex` state (doc 52 §6) would need generalising anyway. Lead/orchestrator call.
Either way: add `TheatreWaypointEditor` (and the new module) to CLAUDE.md's module table — doc 52 found it missing.

### 10.2 Projection lifecycle

- **Shot load**: `list_gen_anim_takes` → create/refresh one `UTheatreGenAnimTake` per USD take; set
  `ParentPrimPath` from the per-character `characterPath` string (§4.2; ORPHANED/SHADOWED takes are projected with
  that state, never silently dropped); set `bIsTakeActive` from §5's derivation; set `bIsBaked` =
  state ≠ NEVER_BAKED; `TakeUsdPath` = resolved cache path. Any GenAnimTake instance in `ActorTakes` with no USD
  prim is dropped (USD wins). If a `TheatreAnimTake` on the same prim also claims active while the lay payload says a
  GenAnimTake is live, USD wins and a warning is logged (cross-type flag drift — pre-existing hazard).
- **Serialisation** (Architect proposal): GenAnimTake projections are **not** saved into the shot uasset (transient
  list, or `ActorTakes` filtered at save). The exact mechanism touches every `GetTakesForPrim` consumer — needs an
  `unreal-engineer` feasibility pass before build (§16 Q12).
- **Refresh**: subscribe to the stage actor's prim-changed delegate filtered to `/world/{scope}/takes` (or the
  outliner VM store's batch delegate), re-query, rebuild. An agent's `set_gen_anim_mark` therefore shows STALE in the
  card without polling (doc 51 acceptance).
- **Mutations** from the card/handles call the §9 atomics; nothing is cached as authoritative in C++. No card or
  handle gesture may author through the stage actor / edit target (§4.1 HARD RULE); mark drags dispatch once, on
  mouse-up.
- **Undo** (UNVERIFIED): wrap each gesture in `FScopedTransaction`; whether `AUsdStageActor`'s transactor captures
  layer edits made from Python inside it must be tested in QA.

### 10.3 FTheatreNavAction reuse — verbatim, as solver input only

Mark → `FTheatreNavAction{ HoldSeconds = holdSeconds; Facing = turnDegrees != 0 ? RelativeDelta :
KeepTravelDirection; TurnDeltaDeg = turnDegrees; bTurnBeforeHold = false; bAuthored = true; }`.
`IsNoOp()` then *is* the PASS/STOP split (D13). `FacingYawDeg`/`bAuthored` are transient solver state and are
**not** persisted — the USD schema is not a serialisation of the struct. `UseMarkArrow` is unused in v1.
Sign convention matches with **no conversion**: the USD `turnDegrees` is defined semantically (+ = the character's
right), which is `TurnDeltaDeg`'s definition. No coordinate transform is applied to a turn anywhere in this design.

---

## 11. Solver timing contract

Inputs: ordered marks (UE), the character's start transform, gait profile (D9), navmesh. Output: a driven polyline
(corners rounded at PASS marks), a per-leg cruise/gait schedule, predicted arrive/leave per mark, warnings.

1. **Legs.** Leg *i* runs from mark *i-1*'s **departure** to mark *i*'s **arrival** (D3). **RESOLVED — doc 51
   D16(5)**: the standing turn happens INSIDE the hold, not additional to it. Departure = arrival + `max(hold,
   turnDuration)`; a turn longer than the hold **extends the hold and warns** (turn cannot be clipped). This
   replaces the earlier Architect proposal that treated hold and turn as separately-additive durations. First leg
   counts from take t=0 (D3).
2. **Travel optional** (D15). Blank → the leg's gait at its natural cruise (walk = 200 cm/s measured, doc 51
   addendum). Given → required average speed = leg path length / travel.
3. **Gait on the leg INTO the mark** (D5). **`auto` reading — RESOLVED — doc 51 D16(2)** (amends D15, confirming
   the Architect's reading raised at §18): `auto` + blank travel = walk (D15 "auto = walk" stands for the blank
   case); `auto` + authored travel = derived from the required speed, staging up through measured bands (doc 51
   Goals). The acceptance criterion "no walk cycle above the walk band's measured max" rules out walking at
   460 cm/s, so `auto` cannot mean walk when travel demands more. An explicit override (e.g. `walk` with a short
   travel) is honoured and still gets the D4 warning.
4. **Time origin.** Take t=0 = the shot's start time code. Source (Architect proposal): `startTimeCode` of the shot
   root layer `{seq}_{shot}.usda` (authored by `create_shot` → `set_stage_timecodes`, `create_shot.py:76`). C++
   `UTheatreShots::ShotStartFrame` must agree; disagreement is a load-time error, not a silent pick (UNVERIFIED that
   they are always equal today).
5. **Infeasible → warn and solve** (D4). Warnings are stored in `bake:warnings`, text like doc 51's example.
6. **STOP marks** split the path into independently solved runs; velocity 0 within 5.0 cm (D13, doc 51 acceptance);
   approach decel **per gait** from the gait profile (doc 51 addendum — not the shipped single 400 cm/s²).
7. **PASS marks**: corner rounded (prototype `TheatreNavCornerRounding`, v1 per doc 51); timing measured at closest
   approach. **Debt (3) is now payable**: this solver owns timing, so the fillet radius must use the *solved* speed at
   the corner, not cruise; radius changes path length, which changes speed — iterate to a fixed point (2–3 passes).
8. **No arrive-together pacing** (D11b). Per-character approach shaping only.
9. **Frame mapping.** Times are continuous seconds. Frame = `startTimeCode + round(t · timeCodesPerSecond)` only at
   sampling/display. Travel 1.2 s at 24 fps = 28.8 frames: arrival lands between frames; acceptance is ±1 frame.
10. **Initial facing — RESOLVED — doc 51 D16(3)**: START facing = the slot's placed (composed) yaw at
    `startTimeCode`; START's Turn is relative to that facing. The group-drive pump's alternative (measuring a
    START relative turn against the first leg, `TheatreNavGroup.cpp:1496-1509`) is **not** used here.

---

## 12. Bake pipeline

One bake at a time, process-wide (FApp's fixed step is global). A shot's first bake of N characters is N sequential
solves (D11a). Owner: `UTheatreGenAnimBaker` (editor subsystem).

1. **Snapshot.** `get_gen_anim_take` → marks, character, `input_hash`, shot start, fps. The card is locked
   (progress + Cancel) for the bake's duration (the whole editor runs on fake time — doc 51 addendum).
2. **Solve** (§11) on the navmesh. Ground/visibility traces must ignore the USD character components (checkpoint
   2026-09-24 run-review: a ground trace hit hero1_1's own USD Manny and popped the proxy +180.5 cm).
3. **Own the clock.** Save `FApp::UseFixedTimeStep()` + `GetFixedDeltaTime()`; set dt = 1 / (fps · k). **k = 3 → 72 Hz
   — RESOLVED — doc 51 D16(11)**: 72 Hz ratified, an integer multiple of 24 so samples land exactly on stage frames
   (D7); the spike only validated 60 Hz, which is *not* a multiple of 24, so **72 Hz must be re-validated** (phase-2
   task P2.c, read-only console block, gates Phase E) for the off-dt-frame count (must be 0) and root determinism
   before the baker is built against it. Restore on finish, cancel, timeout, error, shot change, and module shutdown
   (RAII guard + ticker fallback, as `FinishRecord` does, spike `:742-743`).
4. **One proxy** (D11a): spawn `ATheatreCharacterProxy` (SKM_Manny + locomotion ABP) at START with §11.10 facing.
   Pre-roll (Architect proposal): 0.5 s held in place before t=0 so the ABP reaches idle; not recorded. UNVERIFIED
   that 0.5 s suffices.
5. **Record** on `FWorldDelegates::OnWorldPostActorTick` (spike `:850-931`): every step, driver state + mesh
   component world transform; every k-th step, all bone local transforms. Replace the spike's GFrameCounter
   freshness with a step counter the baker owns (spike header `:18-22`).
6. **Settle / end.** After the GOAL action completes: ground speed < 0.5 cm/s for **0.5 s** (spike: 30 frames at
   60 Hz, re-expressed in seconds). Last sample = end of that window. Hard cap (Architect proposal): simulated time >
   2 × predicted duration + 10 s → abort with an error, write nothing.
7. **Write the cache** (C++, own layer, via `new_gen_anim_cache_path`):
   - Root motion into the `root` joint (§13.1): in UE space, root bone component transform
     `B_root(t) = W_c⁻¹ · W_p(t) · B_p,root(t)`, where `W_p(t)` is the proxy mesh component's world transform and
     `W_c` the stage actor's generated skeletal-mesh component for the character (static, from the slot). Child bones
     keep their local transforms.
   - Convert with UE's own exporter, **not hand math**: build a transient `UAnimSequence` on the Manny skeleton and
     call `UnrealToUsd::ConvertAnimSequence` (`USDSkeletalDataConversion.h:402`), which is the importer's inverse. The
     theatre_py helpers cover world locations/rotations only — there is no helper for joint-local skeleton space, and
     inventing one is exactly the silent-wrong transform class.
   - **Joint order — REQUIREMENT (orchestrator, added for Phase B):** the baker writes every array (`joints`, `translations`, `rotations`, `scales`) in the **bound Skeleton's `joints` order** (the Skeleton UsdSkel binds for the character — post-D18 `…/manny/root`), reordering by joint name from whatever order `ConvertAnimSequence` emits (UE ref-skeleton order). Refuse if the name sets differ. Because master's local `joints` opinion on the Animation leaf beats the cache (L beats P), the baker and `record_gen_anim_bake` must ALSO assert composed `Animation.joints` == bound `Skeleton.joints`, identical in order, and refuse otherwise — if the two ever differ, writing in either order scrambles silently. Author `joints` in the cache too (identical) so the assertion is mechanical.
   - Samples at absolute stage frames `startTimeCode + n` (UNVERIFIED what time origin `ConvertAnimSequence` uses —
     offset afterwards if needed). Metadata: `upAxis`, `metersPerUnit`, `timeCodesPerSecond` copied from the stage;
     `defaultPrim = "Animation"`; `startTimeCode`/`endTimeCode`.
   - `scales`: static. Master's local `scales` (if any) shadow it; if master has none the cache's are used — UsdSkel
     needs all three arrays.
8. **Determinism diagnostic** (D12/D14): opt-in CVar `Theatre.GenAnim.Bake.VerifyRootDeterminism` runs a second
   solve with a fresh proxy and compares the **root trajectory only**, ≤ 0.001 cm (doc 51 acceptance). Off by default
   (doubles bake time); on in QA.
9. **Record + activate**: `record_gen_anim_bake(…, input_hash from step 1, …)`, then
   `UTheatreShots::ActivateTakeForPrim` (D8). Destroy the proxy, restore the clock.

**Verification item that gates the baker build** (Architect proposal, first C++ task): bake 2 s of walking →
activate → read back through the stage actor → per-bone component-space positions vs the proxy's recorded pose,
≤ 0.1 cm at every frame, including root. This proves the `W_c⁻¹ · W_p` frame, the exporter's axis handling, joint
order and time origin in one test.

---

### 12.9 Requirements proven by the phase-2 gates (2026-09-25, lead-run) — binding on the baker
Each was found by a failing gate run, fixed, and re-verified; details in `.crew/RUN-STATE.md` (OW4 / §4.4(ii) / 72 Hz blocks).
1. **Spawn the proxy one core tick AFTER enabling the fixed step.** A proxy spawned inside the command is first simulated
   with the pre-switch delta (1/60) and diverges from a later run (7.5 cm at 72 Hz). 60 Hz only passed because 1/60 is its step.
   Off-dt frames are then counted strictly — never discarded (the simulation already advanced).
2. **Read the time range from the SHOT ROOT layer** (`{shot}/{seq}_{shot}.usda`, 1001..). In Shot mode the stage actor's root is
   the scene layer, which reports 0..0; authoring from it puts the cache 1001 frames early.
3. **Write `scales` time-sampled** when any joint drifts > 1e-3 (GASP correctives animate scale up to 0.26). Refuse if master
   authors a local static `scales` — L beats P at every time and would freeze the correctives.
4. **Exclude ATheatreActor stand-ins linked to /chr/ prims from the ground trace.** The bake spawns on the slot, and the
   stand-in's Collider box put the first ground hit 84 cm up.
5. **Joints in the bound Skeleton's order** (§12 step 7), asserted before writing.
6. **Importer round-trip gate:** no translation error > 0.002 cm, no joint > 1 deg, at most 8 joints > 0.01 deg (a convention
   error moves every joint by degrees). Main-session decision, lead may veto. Known residue: ball_l/ball_r written as exactly 90 deg
   while planted (0.08 deg toe roll lost at idle) — cosmetic, cause unknown.
7. **Kit Manny's bind pose** carried a baked -90X in bindTransforms + geomBindTransform (UE builds its ref pose from bind → lying
   down). Fixed by overs in `manny_rig.usda`; the real fix belongs in the Maya export.
Measured result with all of the above: read-back max 0.0026 cm / 0.199 deg (compressed), time origin 1001.000; root determinism
0.0000 cm at 72 Hz, k=3.

## 13. Orchestrator challenges

### 13.1 Root motion vs LIVRPS — **PROVISIONAL — doc 51 D16(1): bake root motion into the SkelAnimation `root` joint**

**RESOLVED — doc 51 D16(1), but provisionally**: accepted as the design, gated by a phase-2 read-back test (stub
cache with real Manny joints, root walking tens of metres, loaded through the `TheatreAnimTake` path, visible and
correctly placed for the whole path) — nothing in phase 2 builds on this door until that test passes (this is
exactly the §12 build-gating verification item below). Evidence for the design as proposed:
- The lay payload is `over "Animation" (prepend payload = @cache@</Animation>)`. A payload contributes opinions
  **only to the prim it sits on and its descendants** — it cannot author the slot's xformOps at all, whatever their
  strength. "Time-sampled xformOp via the payload" is not an option that exists.
- UE plays joint time samples, root included: `USDSkelSkeletonTranslator.cpp:1793-1800` requires joint time
  samples; `RootMotionHandling` defaults to `NoAdditionalRootMotion` (`USDStageImportOptions.h:140`,
  `USDLevelSequenceHelper.cpp:1027`), in which case no prim xform is folded in (`USDSkelSkeletonTranslator.cpp:1802-1823`)
  and the root joint's motion is used as authored.
- A local static xformOp in `edits` (a viewport drag, `set_shot_instance_transform`) no longer *fights* the take:
  it **composes multiplicatively** (slot world × skeleton-space root). The drag moves the whole performance rigidly;
  `characterXform` in `inputHash` flips the take to STALE — visible, not silent.
- The camera anim-take lesson (memory: payload/reference can never override `edits`) is honoured by construction:
  nothing here needs to beat a local opinion.

Rejected — take sublayer with time-sampled slot xformOps (the `save_animation` pattern, `save_animation.py:313-318`,
sublayered at lay index 0): LIVRPS-correct (stronger than edits), but (a) a second artifact and a second activation
step — breaks D8's one path; (b) it inverts the silent failure: while the take is active every artist drag in edits
is silently outranked (the exact hazard CLAUDE.md documents for writing into `lay`).

Costs of the decision, stated plainly:
- The slot prim's transform, gizmo pivot, outliner and `get_prim_transform` report the **static placement**, not
  the walking character. Agents must use `get_gen_anim_root_trajectory` (§9).
- Skeletal-mesh bounds/culling while the root joint walks far from the component origin: UNVERIFIED (physics-asset
  bounds normally follow bones). QA item.
- Mocks show it: the cache's `root` joint translations change across frames; the slot's xform is static
  (`53-mock-usd/README.md`).

### 13.2 Lay version bump — **carried, by whoever creates the version; caches survive by location**

Source facts: nothing in theatre_py or the plugin creates a new layout version. `increment_version` is defined
(`utils/version_utils.py:37`) with **zero callers**; `create_shot` reuses the latest version or `v001`
(`create_shot.py:39`); `enter_shot`, `exit_shot`, `add_shot_clip`, `update_master_clips` and `_shot_layer_paths` all
pick `get_latest_version`. Version bumps are out-of-band today.

Design (**post-D17**): marks/takes live in the per-character genanim file under `{shot}/takes/{slot}/`, outside the
version directory; `edits_{ver}` holds only the arc. A layout-version copy of edits **carries the arc**, which
resolves to the **same** genanim file from every `lay/layout/{ver}/` — so takes are **shared across layout versions**,
not copied (doc 51 D17, "Consequence (Claude)"). Nothing is lost on a bump, but a layout version is no longer a
snapshot of its takes: a mark edit made while v002 is open is an edit to v001's take too, and after a re-Record in
one version the other version's take derives as inactive (§4.4 (iv), OPEN). Caches stay immutable (§5), so versions
sharing one cache remains safe. A future `stagelib.create_layout_version` should own the bump (not in scope).

**Pre-existing hazard found (independent of GenAnimTake):** a copy-and-rename bump leaves `lay_v002`'s sublayer
entry pointing at `sq02_sh001_lay_v001_edits.usda` by filename (`add_sublayer` relativises, `add_sublayer.py:20`),
while `enter_shot` sets the edit target to `edits_v002` (`enter_shot.py:56,81`) — a layer not in the stack. Edits
would then go nowhere visible. **RESOLVED — doc 51 D16(12)**: layout-version ownership and this filename hazard
are a separate ticket, out of scope for GenAnimTake — flagged to the pipeline owner, not fixed here.

### 13.3 Where the take prim sits — **sibling scope `/world/{scope}/takes/{slot}` (doc 51 D17), character named by `characterPath` string (§4.2)**

(Pre-D17 this section argued for a `rel` to the character; the rel does not survive the reference — §4.2. The
arguments below for the *sibling scope* stand unchanged; the "Rename" bullet now applies to the string.)

- **Payload unload**: under the slot, an unloaded character hides its own takes (USD does not populate descendants
  of an unloaded payloaded prim — standard load semantics, not tested here). A sibling scope is unaffected.
- **UE translation**: only `UsdGeomXformable` has a base translator (`USDSchemasModule.cpp:57`); a typeless or
  `Scope` prim gets a `UUsdPrimTwin` and **no component** (`USDStageActor.cpp:2083, 2100-2131`). Cost of the sibling
  scope in UE: twins only.
- **Collapsing**: the slot is a component-kind Xform inside a subtree Theatre collapses (memory: collapse-root memo,
  26 collapsed subtrees re-converting). A mark-drag notice under the slot risks re-translating the character's
  skeletal mesh on every drag (UNVERIFIED for this case, but the risk is asymmetric: the sibling scope cannot hit it).
- **Rename**: `characterPath` does not auto-follow a rename (nor would a rel have, across files), but a dangling
  path is **loud** by assertion (§4.2 — resolves to no prim → take state ORPHANED, card shows it); a child under the
  old slot path would have become a silent `over` that composes to nothing. A slot rename also breaks the
  arc-name/slot-dir/characterPath equality — also loud (§4.2 assertions 2–3).
- **Payload unload (D17)**: the arc is a **reference**, so `SetPayloadLoaded(false)` / load-none on the stage never
  hides takes. Unloading the *character's* payload does not affect the sibling `takes/{slot}` either.
- Cost: the outliner will list `/world/sq02/takes` unless filtered (§16 Q7).

### 13.4 Staleness hash inputs — see §8.2/§8.3. Summary: marks+params **plus** character rel path, character world
transform at shot start, skeleton joints digest, fps, shot start, upAxis, metersPerUnit (Python `inputHash`); solver
code version, engine version, gait-profile content hash, every read CVar, substeps, settle params, proxy assets
(C++ `solverFingerprint`). Deliberately excluded: navmesh/set geometry (**silent-fresh hole, accepted for v1 —
RESOLVED, doc 51 D16(7)**), other takes (D11), animation content/Chooser (cosmetic — root is C++-owned), names/results.

### 13.5 Mark ordering & identity — `token[] theatre:genAnim:markOrder` + serial prim names never reused

Rejected child-prim order (`reorder nameChildren` is per-layer list-op metadata, easily lost by tools and flattening)
and a per-mark `order` attribute (a reorder rewrites N prims and two marks can transiently share an index). Reorder
= one attribute write; delete = remove prim + list entry in one change block; no prim is ever renamed, so nothing
another layer or an agent holds by name is invalidated.

### 13.6 Two takes on one character — the existing one-payload activation; inactive caches are inert files

Exactly one `Animation` payload per character per shot, swapped by `load_skel_anim_to_layer`
(`UTheatreShots::ActivateTakeForPrim` enforces one active take per prim across **all** take types). Active is
derived (§5). The inactive take's cache is an ordinary file under its own `genanim_<8hex>/` folder, referenced only
by its take's `bake:cache` attr, composed nowhere; ghosts read it directly (`get_gen_anim_root_trajectory`). A
second take adds one take prim + its marks **to the same character's genanim file** (post-D17; edits unchanged — the
arc already exists) and, after its first Record, one cache folder on disk — and nothing to lay unless activated. A
second *character* adds one new genanim file and one new arc in edits. See the README per-action table.

### 13.7 Units of time — seconds, `double`, fps read from the stage

Hold/Travel are seconds (the director's language, D3/D15; the waypoint take precedent is also seconds). 24 fps enters
only via `stage.GetTimeCodesPerSecond()` at solve/sample time (and it is hashed); nothing hard-codes 24. Frames exist
only at sampling and display (§11.9). "arrives X · leaves Y": before any bake, computed from authored times where
every upstream Travel is set (`arrive_i = leave_{i-1} + travel_i`, `leave_i = arrive_i + hold_i`), else shown as "—";
after a bake, the solved `bake:arriveSeconds`/`bake:leaveSeconds` (leave includes the standing-turn time), greyed
when STALE. Display to 0.01 s, frame number on hover (two-way).

### 13.8 Schema form — typeless + `theatre:genAnim:*` (§2). The take-type token `theatre:takeType =
"TheatreGenAnimTake"` is the D1 migration point: fixed now, before anything ships.

---

## 14. One-way doors

| # | Door | Why one-way | Scrutiny applied |
|---|---|---|---|
| OW1 | Namespace — composed `/world/{scope}/takes/{slot}/<take>/<mark>`, file-local `/{slot}/<take>/<mark>` (doc 51 D17 inserts the `{slot}` level) — and naming (`genAnim_<8hex>`, `m###`) | Every genanim file, every edits arc, agent prompt and ghost/query path depends on it | §13.3 evidence; generic `takes` name so later take types don't force a second scope; `takes` is `def Scope`, not `over` (§4.3) |
| OW2 | Attribute names, types, units and sign conventions (`theatre:genAnim:*`; positions stage-unit world `point3f`; seconds `double`; `turnDegrees` + = right; travel blank = unauthored). **CHANGED by D17 (Architect proposal, §4.2):** `rel theatre:genAnim:character` on each take → `string theatre:genAnim:characterPath` once on the per-character root prim, validated loudly | Data on disk; D2 | Units chosen to need **no invented conversion**: positions go through `ue_loc_to_usd` only; turn is semantic. The rel was **tested** to drop across the reference with no composition error (§4.2) |
| OW3 | `theatre:takeType = "TheatreGenAnimTake"` | D1: rename after ship = migration | Token equals the class name minus prefix |
| OW4 | **Root motion in the `root` joint, skeleton space relative to the slot's static placement** — **PROVISIONAL, doc 51 D16(1)** | Every cache on disk encodes it; changing = rebake everything or migrate caches | §13.1; the §12 read-back test gates every phase-2 task built on this door, per D16(1) |
| OW5 | File layout: **genanim file `{shot}/takes/{slot}/{seq}_{shot}_{slot}_genanim.usda` (doc 51 D17, name provisional)**, referenced (not payloaded) from edits by relative path; caches `{shot}/takes/{slot}/genanim_<8hex>/…_vNNN` + immutability, referenced from the genanim file by `./`-relative path and payloaded from lay | Edits arcs and lay payloads reference both by relative path; carried layout versions share both (takes are shared across layout versions — §13.2, §4.4 (iv)) | Mirrors `save_animation`; outside the version dir by design. The provisional name is itself one-way once shipped (§4.5) |
| OW6 | `inputHash` canonical spec | Changing it marks every existing take STALE (recoverable by re-Record, no data loss — a "soft" one-way door) | Single implementation (Python), exact float encoding, `schema` field allows a versioned change |
| OW7 | Typeless (no codeless schema) | Moving later to a typed schema is a migration, though a cheap one | §2 |

Two-way (defaults chosen, change freely): module placement, substeps k, pre-roll, settle and cap thresholds,
proximity threshold, `.usdc` vs `.usda`, card UI, handler names (tool surface, regenerate `theatre_tools.json`),
solver internals.

---

## 15. Build plan (for the orchestrator)

Gate 0 — **this phase**: mocks validated with usd-core (step 2). Lead reviews OW1–OW7 and §16.
**Gate 0 CLEARED 2026-09-25**: lead ruled on §16 Q1–Q12 (doc 51 D16(3)–(14)) plus OW4/root-motion (D16(1),
PROVISIONAL) and the auto-gait reading (D16(2)). Phase A–G below may proceed subject to the phase-2 de-risk work
(RUN-STATE) and the hard gate (design/mocks only in this session; no Source/theatre_py edits, no builds, no git).

| Phase | Work | Owner | Depends on |
|---|---|---|---|
| A | Python: §9 handlers, canonical hash, validation, tests (hash stability incl. -0.0/None/order; permutation rules; START rules; float32 round trip through `ue_loc_to_usd`/`usd_loc_to_ue`) | python-engineer | Gate 0 |
| B | C++ verification spike: cache writer via `ConvertAnimSequence`, root frame `W_c⁻¹·W_p`, joint reorder, time origin — the §12 read-back test | unreal-engineer | Gate 0 (can run parallel to A with a hand-made take) |
| C | C++: `UTheatreGenAnimTake` projection, enum, shot-load reconcile, serialisation exclusion, activation via D8 | unreal-engineer | A, feasibility answer to §16 Q12 |
| D | C++: timing solver (§11) incl. solved-speed corner radius | unreal-engineer | A |
| E | C++: baker (§12) at 72 Hz, re-validating determinism + off-dt frames | unreal-engineer | B, D |
| F | UI module: card (D15), handles, ghosts, D10 proximity | unreal-engineer | C, E |
| G | QA against doc 51 acceptance + §12 read-back + undo test | qa-engineer | F |

Every C++ phase ends with a lead build + targeted visual checks (lead owns builds).

---

## 16. Open questions for the lead — ALL RESOLVED, doc 51 D16

1. **START facing** — **RESOLVED — doc 51 D16(3)**: initial facing = the slot's placed yaw; START's Turn is
   relative to that facing. The group drive's alternative (relative to the first leg) was not chosen.
2. **"Scrubbing a dirty take does nothing" (D15)** — **RESOLVED — doc 51 D16(4)**: per D15, scrub does nothing; the
   old cache stays on disk, untouched, until a re-Record. (The "unload the payload on first edit" alternative was
   not chosen.)
3. **Turn time vs Hold** — **RESOLVED — doc 51 D16(5)**: the standing turn happens INSIDE the hold, not additional
   to it. Departure = arrival + `max(hold, turnDuration)`; a turn longer than the hold extends it and warns. See §11.1.
4. **Solver drift** — **RESOLVED — doc 51 D16(6)**: soft badge, still playable. Not hard STALE.
5. **Navmesh/set changes are not in the hash** — **RESOLVED — doc 51 D16(7)**: accepted; not detected in v1. No
   on-demand route-clearance check funded.
6. **Cache retention** — **RESOLVED — doc 51 D16(8)**: keep all cache versions for now.
7. **Outliner** — **RESOLVED — doc 51 D16(9)**: hide `/world/{scope}/takes`.
8. **Flying start** — **RESOLVED — doc 51 D16(10)**: later; not in the v1 schema.
9. **Sim rate** — **RESOLVED — doc 51 D16(11)**: 72 Hz (3 substeps/frame), ratified pending re-validation — the
   spike only passed at 60 Hz; 72 Hz determinism/off-dt-frame check is a phase-2 task (P2.c) before the baker (Phase E) is built against it.
10. **Layout version creation** (§13.2) — **RESOLVED — doc 51 D16(12)**: ownership and the edits-sublayer-by-filename
    hazard are a separate ticket, out of scope here.
11. **Scene-mode playback** — **RESOLVED — doc 51 D16(13)**: accepted for v1 — activation writes lay but scene mode
    only refreshes at `exit_shot`, same as `TheatreAnimTake` today.
12. **Projection vs uasset** — **RESOLVED — doc 51 D16(14)**: GenAnimTakes are excluded from shot-uasset
    serialisation. An unreal-engineer feasibility read of every `ActorTakes` consumer is phase 2's first step,
    gating Phase C's mechanism (not the decision itself).

---

## 17. UNVERIFIED claims (also marked inline)

- Stage Manny skel-root suffix = `/manny` (so the leaf is `/world/sq02/chr/hero1_1/manny/Animation`): **inferred** from
  `Content/BlockoutKit/characters/manny/{manny,luk/manny_luk,arg/manny_rig}.usda` + checkpoint 09-24 run-review
  line 90 ("UsdSkel `/manny/manny/root`"). Not read from a live stage. **SUPERSEDED by D18 as landed:** the cached suffix is `/manny/root` (Skeleton), leaf `/world/sq02/chr/hero1_1/manny/root/Animation`; 161 joints, first `root`, last `root/center_of_mass` (read with pxr, spike 53 RUN.md).
- Manny joint names/order: no plaintext Manny UsdSkel joint list was found on disk (`manny_arg.usd` is crate; `grep`
  for `spine_01`/`root/pelvis` in `.usda` found none). Mock names are ASSUMED (README cites the partial sources).
- `UnrealToUsd::ConvertAnimSequence` time origin, joint order (UE ref-skeleton order), and axis handling for Y-up.
- Skeletal-mesh bounds following a root joint far from the component (§13.1).
- USD notice under a collapsed slot re-translating the character (§13.3).
- Descendants of an unloaded payload are not populated (standard USD; not re-tested here).
- `AUsdStageActor` transactor capturing Python-side layer edits for undo (§10.2).
- `UTheatreShots::ShotStartFrame` == shot root `startTimeCode` (§11.4).
- 72 Hz fixed step: determinism and zero off-dt frames (§12.3); 0.5 s pre-roll sufficiency (§12.4).
- Whether current `TheatreAnimTake` mocap caches carry root motion in the root joint (consistency argument in
  §13.1 is not relied on).
- **D17 additions (§4.4):** whether UE's USD runtime and theatre_py's `pxr` share one Sdf layer registry in the
  editor process; whether UE's stage actor resyncs on a notice from a *referenced* (not layer-stack) layer; which
  save call UE's stage actor makes (tested only that usd-core's `Usd.Stage.Save()` saves dirty referenced layers);
  whether `SdfLayer::Save` writes temp-file + rename (torn-file risk on an interrupted save); whether UE's stage actor
  traversal would also skip an `over`-only `takes` (tested in usd-core only, §4.3).
- **Tested (usd-core 0.26.8), no longer assumptions:** rel targets outside a reference's source namespace are
  dropped with `GetCompositionErrors() == []` (§4.2, mock V29); an `over`-only `takes` hides its subtree from
  `Traverse` (§4.3, V30); a local opinion in edits shadows a later Sdf write to the referenced file, silently (§4.4 (i),
  scratch probe); asset paths in the genanim file anchor to the genanim file (V18/V26).

---

## 18. Pushback on the brief (hard tier — raised, not overridden)

- **D15 "auto = walk" vs Goals "the system derives speed and gait" vs acceptance "no walk above the walk band".**
  Read literally, D15 makes `auto` + a 1.2 s travel walk at 460 cm/s — the banned slide-walk. §11.3 reads
  `auto = walk` as applying to blank travel only. **RESOLVED — doc 51 D16(2)**: that reading is confirmed correct
  (amends D15); `auto` derives speed/gait from the required speed whenever travel is authored.
- **D2 "the take UObject holds nothing USD doesn't"** collides with `UTheatreTakeBase`'s persisted fields and
  `SaveShot`. Not a reason to change D2 — a reason to budget Phase C properly (§6, §16 Q12 —
  **RESOLVED — doc 51 D16(14)**: excluded from the uasset, feasibility read is phase 2's first task).
- **D8 "one activation path"** inherits that path's gap: activation doesn't refresh scene clips (§16 Q11 —
  **RESOLVED — doc 51 D16(13)**: accepted for v1).
- **D14 text (≤ 0.0001 cm observed) vs acceptance (≤ 0.001 cm)**: this design uses the acceptance number.
- **D13 pass-through timing at closest approach** + rounded corners means a PASS mark's authored position is not
  on the trajectory (≈ 0.41 r). The ghost/label must show the closest-approach point, not the vertex, or directors
  will read a correct bake as a miss.
