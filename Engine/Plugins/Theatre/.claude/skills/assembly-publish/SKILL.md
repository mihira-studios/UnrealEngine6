---
name: assembly-publish
description: Publishing a blockout assembly and editing one that is already placed. Invoke when asked to publish, finalise, approve, regenerate or republish an assembly, or to change one that is already on a stage ("make that one taller", "move the brownstone", "fix the height of that building", "publish the facade", "update the asset", "place the previz asset"), and any time a size or transform change could mean either one shot or every shot.
---

# Assembly publish — two edit classes, and a refusal you must not route around

This is the most dangerous of the three previz skills, because **both of its failure modes are
silent.** Reading an edit at the wrong scope rewrites geometry in shots nobody mentioned, and
it looks correct to whoever is reviewing the current shot. Reaching for the wrong layer
silently loses an artist's own edits with no error and no log line.

## Two edit classes — never infer between them

A request like **"make that one taller"** has two completely different meanings, and **nothing
in the words distinguishes them.**

| Class | Meaning | Blast radius | Tool |
|---|---|---|---|
| **Instance edit** | this one placement, in this one shot | one shot's layout | `set_shot_instance_transform` |
| **Regeneration** | the asset itself is rebuilt and republished | every placement, in every shot | the flatten/publish chain, gated |

The asymmetry is the whole argument:

- Reading a **regeneration** as an **instance edit** wastes a round trip. Cheap.
- Reading an **instance edit** as a **regeneration** silently rewrites geometry in shots
  nobody mentioned — and it looks right to the person reviewing the shot they asked about.
  The damage is discovered in a different shot, later, by someone else.

A layout artist disambiguates this without noticing they did it. A language model follows the
phrasing. So **do not infer.** Ask.

## Ask by proposing a reading, not by asking an open question

Propose the reading you believe is correct so the common case costs one keystroke:

> I read this as an **instance edit** — transform only, on `/world/sq01/prp/brownstone_1` in
> `sh010`. Reply `confirm`, or `regenerate` to change the asset for every shot.

Why propose rather than ask openly: **an open-ended prompt on every ambiguous edit gets
rubber-stamped from fatigue**, which converts the gate into a formality and gives you a yes
that carries no information. A proposal with a named default and a named alternative keeps the
decision real.

Two standing rules on the prompt:

- **Whenever you propose a regeneration, state the blast radius in words every single time** —
  "this overwrites the asset for every shot in the project". Not once per conversation. The
  person reading this message may not have read the earlier one.
- **If the request resolves to an instance edit, do the instance edit and do not mention
  publishing at all.** Raising it invites a `regenerate` reply to a question that did not need
  asking.

## The instance-edit half

`set_shot_instance_transform` authors a per-shot override on ONE prim into that shot's
**`..._lay_{ver}_edits.usda`** and nowhere else, so the published asset and every other shot
referencing it are untouched.

Required: `stage_path`, `shot`, `prim_path`. Optional `translate_cm`, `rotate`, `scale` — **at
least one must be non-null** or it raises. It returns `True`; there is no `False`, every
failure raises.

### The layer trap — get this backwards and you manufacture a silent failure

`edits` is a **sublayer of** `lay`, so **`lay` is the STRONGER layer**, and the artist's own
viewport drags land in `edits`.

Writing to `lay` instead would **outrank the artist's own edits**: they drag the building, the
viewport writes into `edits`, the `lay` opinion wins, and nothing moves — with no error and no
log line. They will conclude the viewport is broken.

The handler already targets `edits` correctly. **Your job is simply not to reach for a
layer-explicit write instead.** There is no situation in this workflow that calls for one.

### Two preconditions that produce confusing errors if missed

- **`stage_path` must be the SCENE ROOT** — `.../sequences/{seq}/{seq}_scene.usda` — not the
  shot root. The layer paths are derived from the parent directory's name, so a shot root
  produces paths that do not exist.
- **The shot must already be entered** (`enter_shot`). Otherwise the edits layer is not in the
  stage's layer stack and the call raises `RuntimeError`. Use `exit_shot` when done.

### Errors worth recognising

- `ValueError` — all three of translate/rotate/scale are None; the resolved target is a master
  layer; or the target lies in an asset publish tree.
- `RuntimeError` — the shot has no layout version; the lay/edits layers are missing on disk;
  there is no prim at `prim_path` on the composed stage; or the edits layer is not in the
  layer stack, **which means the shot was not entered.**
- `ShotInstanceOverriddenError` — the opinion *was* authored but a stronger layer overrides
  it. **It is rolled back before raising**, so the failure is loud and nothing is left
  half-done. Report it; do not retry into a different layer.
- `AssetTreeWriteError`.

All values are UE conventions and pass through **unconverted**. `scale` is `[sx,sy,sz]`
indexed in the UE basis — dimensionless but **not basis-invariant**, so never pre-permute it.

`set_shot_instance_transform` does not save the layer for you; `save_root_layer` persists when
it is time.

## The regeneration half — and the refusal that is the current reality

The chain is `flatten_assembly` (draft to binary crate) then `publish_assembly` (crate to
published layout).

### `publish_assembly` currently REFUSES to overwrite

It raises **`AssemblyOverwriteBlockedError`** when the target v000 assembly already exists.
`overwrite_token` is accepted in the signature but **not honoured**, and `overwrote` in the
return is **always `False`** — a True path does not exist yet.

**So a regeneration of an already-published assembly cannot be completed today.** Do not
promise one, do not plan one, do not look for a way around it. The refusal is **correct and
protective.** The right response is to **report the refusal to the human together with the
back-reference count**, and stop. There is no workaround and inventing one is not your job.

The same error also fires when the target directory holds a **partial** previz publish from an
earlier failed run. And `WrappedAssetCompositionError` — the layers were written but do not
compose, because an internal ref did not resolve or the composed root prim has an empty
bound — **leaves the non-composing tree on disk deliberately** so it can be inspected. That
tree then reads as a partial publish to the next call. **So a second attempt refusing is
expected after a failed first attempt.** It needs a human to clear it. Do not build a retry
loop.

### Get the blast radius before proposing anything

Call `report_asset_back_references` first and **put the number in the prompt**: "this
overwrites `brownstone` v000, referenced by 12 prims in one shot and 30 in another."

Required: `proj_root`, `proj`. Then address the asset **either** by `asset_path` directly,
**or** by `asset_type` + `asset_category` + `asset_name` (plus `base_root`, which defaults to
the managed network store and is meaningless when `asset_path` is given). Read-only.

It returns `asset_path`, `by_shot` (keyed `{seq}/{shot}`, `{seq}/master`, or
`unclassified:{stem}`, each with `layers`, `prims`, `count`), `prims`, `count`,
`layers_scanned`, `unreadable_layers`, `session_layers` and `may_undercount`.

**`may_undercount: true` means the count may be too LOW — the dangerous direction.** This
number is what earns a yes from a human, and a number that is too low is the one that gets
one. It is true whenever any layer was served from memory rather than read from disk. **Say
so in the prompt** rather than quoting a bare count.

The report deliberately does **not** reload, because reloading would discard an artist's
unsaved edits. On `session_layers`: `dirty: false` means a reload would be safe and a re-run
accurate; **`dirty: true` is a genuine Theatre-and-DCC conflict for a human to resolve**, not
something to work around.

### `flatten_assembly`

Required: `proj_root`, `proj_name`, `asset_type`, `asset_name`. Optional `out_crate_path`
(defaults to `{root_dir}/draft/{asset}_base_geo_v000.usd`). Returns `crate_path`, `root_prim`,
`draft_layer`, `part_count`, `parts`, `strip`, `format`.

Raises `AssemblyFlattenError` when the draft has no parts, a part resolved to no usable
geometry, the flattened layer violates the single-root rule, or the written file is not a
crate — and **in every case except the last, nothing is written.** Also `MaterialStripError`,
`ValueError`, `PathEscapeError`, and `FileNotFoundError` when there is no draft layer at the
derived path.

### `publish_assembly`

Required: `proj_root`, `proj_name`, `asset_type` (`'props'` or `'foliage'`), `asset_name`,
`crate_path`, and `recipe` — a free-form dict describing how the assembly was built, which may
carry a `kit_version` key. Returns `interface_path`, `layers`, `overwrote`, `recipe_stamped`,
`composed_bound`. `recipe_stamped` is False when no recipe was given or the recipe was not
authorable. Also raises `ValueError` (bad `asset_type`, illegal `proj_name`/`asset_name`, or a
`crate_path` whose root prim does not match `asset_name`), `PathEscapeError`, and
`DprimRootCollisionError`.

## v000 only

**There is only ever `v000`.** Never propose, request or author any other version of an
assembly.

`v000` **is** the provenance flag: it means previz-grade, pre-publish, agent-assembled.
Finished published assets from the library start at v001, so a v000 asset is self-evidently a
placeholder to anyone who sees it.

And because there is only one version, overwriting v000 would update **every placement of it
everywhere.** That is the intended behaviour, and it is exactly why it needs a human to agree
first.

## The published layout — the handler owns it

An agent-emitted assembly publishes to:

```
{proj_root}/{proj}/publish/{props|foliage}/previz/{asset}/
```

`previz` occupies the **category** slot. Inside it the full studio composition layout applies:
an interface layer `{asset}.usda`, a variant layer `{asset}_{variant}.usda`, department layers
under `{dept}/{variant}/{ver}/`, and the flattened binary crate as
`{asset}_base_geo_v000.usd`.

Two things to know rather than compute:

- **`publish_assembly` owns this layout** and returns `interface_path` and `layers`. **Do not
  build these paths by hand.** When you need an asset path for a report or a placement, use
  `get_asset_path` — required `proj_name`, `asset_category`, `asset_type`, `asset_name`, and
  pass the LOCAL project root as `base_root` to address the project tree instead of the
  managed network store. Note its parameter order is (category, type) while the path order is
  (type, category); that inversion is long-standing and deliberate.
- The **ingest app is the downstream consumer**, which is why the layout is not negotiable.

Contrast: kit items and copied single-primitive placeholders stay **flat** — no variant or
version segments — because nothing downstream ever consumes them.

## The material strip belongs to the handler

`flatten_assembly` reduces the flattened result to pure geometry, and the emitter authors a
single grey blockout material. This is **automatic**. `MaterialStripError` means the strip did
not reach its post-condition.

Why it exists, because it explains an otherwise baffling symptom: a naive strip that removed
material prims but **left the bindings behind renders the assembly BLACK in UE, with no error
anywhere.** So **a black building is a strip failure, not a lighting problem** — do not go
debugging lights.

**Do not instruct yourself or anyone else to strip materials manually.** There is no tool for
it and the handler owns it.

## Placing a published assembly

Once published, an assembly goes onto a stage with `add_asset` using
`asset_category="previz"`, a `blockout_tag`, and an explicit `proj_root`.

Required on `add_asset`: `stage_path`, `asset_type`, `asset_category`, `asset_name`,
`location`. Optional: `name_base`, `blockout_tag`, `kit_source_dir`, `proj_root`.

- **The tag is a biconditional.** Category `previz` (or `dprims`) **requires** a
  `blockout_tag`; a `blockout_tag` is **rejected** for any other category. Both directions
  hold.
- **`proj_root` is load-bearing here.** For `previz` it is also the base_root used to resolve
  the asset path, so **an absent or wrong `proj_root` is what aims the assembly's payload at
  the managed network store instead of the project tree.** It is required for any blockout
  placement. No tool returns it — ask if you do not have it.
- `previz` means an agent-emitted assembly that is **already published by its emitter**: there
  is no copy step, and the path is existence-checked before authoring. (`dprims`, by contrast,
  is one copied kit primitive.)
- When `blockout_tag` is set and `name_base` is omitted, `name_base` defaults to
  `"{blockout_tag}_"`, so a run of placements reads `brownstone_1`, `brownstone_2`.
- `add_asset` **does not save.** The save prompt persists the layer later
  (`save_root_layer`).

A placement that turns out to be wrong is removed with `delete_prim` on the placed prim.

## Procedure

1. **Classify the request** as an instance edit or a regeneration. Do not infer silently —
   the words do not carry the answer.
2. **Propose your reading** in the exact shape above, with `confirm` / `regenerate` as the two
   replies. Wait.
3. **On `confirm`** — do the instance edit with `set_shot_instance_transform`: scene root as
   `stage_path`, shot already entered, at least one of translate/rotate/scale non-null. Do not
   mention publishing.
4. **On `regenerate`** — call `report_asset_back_references`, state the blast radius in words
   with the `may_undercount` caveat if it is set, and **wait again.**
5. **Expect the publish to refuse** if v000 already exists. Report the
   `AssemblyOverwriteBlockedError` to the human with the back-reference count and stop. Do not
   retry, do not route around it.
