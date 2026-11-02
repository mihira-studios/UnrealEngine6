# ADR 65 — Colour tags: a palette key on the slot prim in master; mattes stay named by prim path

**Status:** **PROPOSED — awaiting lead ratification.** Nothing is built. Phase 0 (this ADR and the palette file) is the
only work done.

**Provenance:** the scope decisions below come from the feature owner (2026-10-12): "we will extend this to foliages
later", "we can add a clear tag button on the header of the color grid", "there is no renaming - one cant", and
"we donot want to handle undo". No lead words are quoted here. Everything else is the main agent's proposal.

## Context
- Artists want to tell characters, props and environment apart at a glance, in the viewport and in the render.
  Prim paths (`/world/sc_01/chr/char01`) are exact but don't say which figure on screen is which.
- ADR 60 (RATIFIED) names each Cryptomatte matte by its slot prim path, one ID per slot. It is a one-way door, because
  matte names are typed into Nuke and saved in comp scripts. This ADR must not change that.
- Theatre already stores per-slot bookkeeping as `custom string theatre:*` attributes on the slot prim in master:
  `primlib.add_asset` writes `theatre:blockoutTag` through `find_master_layer` + `set_custom_string_attr`
  (`theatre_py/python/primlib/add_asset.py:243, 374`), and `theatre:skelRootSuffix` the same way.
- Unreal draws per-object selection outline colours from 6 spare slots (`r.Viewport.EnableSelectionOutlineColors`,
  `UPrimitiveComponent::SetSelectionOutlineColorIndex`, `PostProcessSelectionOutline.cpp:51, 368-382`).

## Decision
1. **Palette.** 22 assignable colours in `Content/Resources/ColourTagPalette.json` (same folder and loading pattern as
   `CameraSensorDB.json`): 10 for `chr/`, 10 for `prp/`, 2 for `env/`. Each colour has a stable **key**
   (`chr.01`…`chr.10`, `prp.01`…`prp.10`, `env.01`, `env.02`), a name and an sRGB hex. Every pair differs by
   ΔE2000 ≥ 16.9, checked against Theatre's dark UI and Unreal's default selection orange. The file is the only place
   colours are defined. Python validates keys only and never reads hex values.
2. **Storage.** `custom string theatre:tagColor = "<key>"` on the **slot prim** (`/world/{scope}/{chr|prp|env}/{slot}`),
   authored in the sequence **master** layer, default value only (no time samples). Value clips carry only animated
   attributes, so the tag always resolves from master and holds in every shot. The key is stored, not the hex, so the
   palette can be retuned without re-tagging. Clearing a tag removes the attribute.
3. **Kind matches folder.** A `chr.*` key is valid only under `chr/`, `prp.*` only under `prp/`, `env.*` only under
   `env/`. Anything else is refused. `fol/` is out of scope for now.
4. **Writes go through `theatre_dispatch`.** New handlers `primlib.set_tag_color` and `querylib.list_tag_colors` in
   `theatre_py` (new files only). The Outliner calls them through a new `RequestSetTagColor` on the Outliner store,
   following `RequestSetTransform`. The UI updates only when USD confirms the change, never optimistically. Agents get
   the same tools.
5. **Mattes stay named by prim path (ADR 60 unchanged).** The colour is metadata, never a matte name. Re-colouring
   changes how a slot looks and never what its matte is called, so saved comp scripts keep working.
6. **The colour drives:**
   - **Selection outline:** tagged slots use their colour in outline slots 2–7. Untagged slots use Theatre purple
     `#8B5CF6`, so the default orange never mixes with Ochre or Olive.
   - **Matte View:** a viewport toggle, using custom-depth stencil = palette index plus one post-process material.
     Untagged slots show as dim grey.
   - ~~**Render:** a `tagColour` EXR part (HALF RGBA, scene-linear; each pixel = Σ coverage × the slot's tag colour, built
     from the Cryptomatte data in the existing per-frame EXR rewrite; untagged chr/prp/env slots in the palette grey
     × opacity, as in Matte View; alpha = slot coverage), a `theatre/tags` EXR header on every part mapping
     `prim path → {key, name, hex, kind}`, and the same map in `{v###}/render.usda` (one prim per slot at its stage path,
     empty `theatre:tagColor` = untagged). Built 2026-10-13 in the render child (`TheatreRenderTags.*`), which reads
     the tags from its own stage (the launcher saves dirty layers first, V4) and the palette file directly.~~
     **Changed 2026-10-13 (user ruling, after reviewing the first renders in Nuke):** only tagged objects ship. Each tag colour in use gets ONE single-channel matte layer named `<kind>_<NN>` from its palette key (`chr.02` -> `chr_02`), channels `<layer>.R/G/B/A` (HALF; A = summed Cryptomatte coverage of every slot with that colour, so anti-aliased; RGB = the tag colour, scene-linear, premultiplied by A; slots sharing a colour share the layer. User asked for colour instead of the first single-alpha version the same day). Untagged objects get nothing. The `tagColour` RGBA part is gone, and the Cryptomatte parts (`beauty_ObjectID00..02`) and all `cryptomatte/*` metadata are REMOVED from the delivered EXR: the Object ID pass still renders, because the masks are built from it, and is dropped in the rewrite. `theatre/tags` maps `layer -> {key, hex, kind, members[]}` (no colour names); `render.usda` gives each tagged slot `theatre:matteLayer`.
7. **UI.** A colour chip on `chr/`, `prp/` and `env/` Outliner rows (`+ tag` when there is no tag) opens a picker with
   only that kind's grid. The picker header has the title, a **Clear tag** button and ✕.
8. **Out of scope:** undo (re-picking a colour or Clear tag reverts), foliage, per-shot overrides, and renaming (prims
   cannot be renamed in Theatre).

## Alternatives rejected
- **Mattes named by colour** (`chr_apricot`): re-colouring would rename mattes and silently break saved comp scripts.
  Breaks ADR 60.
- **A second Cryptomatte layer named by tag:** the same problem in one layer. Grouping by colour is done instead by a
  Nuke helper that reads `theatre/tags` and enters the member prim paths.
- **A free colour picker:** it allows near-identical colours and loses the warm / cool / earth reading by kind.
- **Storing the hex:** it would freeze today's colour into every scene file.
- **`customData` instead of an attribute:** the existing `theatre:*` tags are attributes so any reader can query them.
  This ADR keeps that precedent.

## Consequences
- New code only: two Python handlers, one store request, one snapshot field, a registry subsystem, a picker widget,
  an outline helper, Matte View, and (with S4) the TagColour part and header. No engine changes, and no edits to
  existing Python handlers.
- Up to 6 distinct tag colours can be outlined at once. A 7th falls back to Theatre purple. This is an engine limit:
  3-bit outline index, slots 0 and 1 are reserved.
- Props keep the default outline colour (decided 2026-10-13). USD props render as Nanite, and the engine's Nanite
  selection pass has only two outline groups (selected and subdued) and ignores the per-primitive colour index.
  Characters are skeletal (not Nanite), so their outline shows the tag colour. Matte View and the render layer are
  unaffected, because neither uses the selection outline.
- Nuke's Cryptomatte keyer previews mattes in colours computed from the ID hash, which cannot be set. The TagColour
  part is where Theatre's exact colours appear in the render.
- The render half depends on S4 (doc 63) and inherits its open risks (forked Object-ID pass, Nuke re-hash, Cryptomatte
  metadata surviving the EXR rewrite).

## Open
- ~~**ADR 59 ruling:** Cryptomatte in the main per-frame EXR, or in a separate `crypto/` file as ADR 59 lays out.~~
  **RULED 2026-10-13: one EXR.** Beauty, depth, normal, the Cryptomatte layers and the TagColour part all go in the one
  per-frame EXR, so there is no `crypto/` file. ADR 59's `crypto/` line (and its v1 note) must be amended when S4 lands.
- **Foliage:** palette and scope, later.
- **Ratification:** awaiting the lead, who should also confirm the 2026-10-13 change above, because it stops shipping Cryptomatte (ADR 60). Everything in Decision 6 is built and verified as of 2026-10-13 (outline,
  Matte View, render: `tagColour`, `theatre/tags`, `render.usda`, preflight V15).

## References
- ADR 59 (output paths), ADR 60 (Cryptomatte ID naming), doc 63 (S4 deferred).
- `Content/Resources/ColourTagPalette.json` (palette, `schemaVersion` 1).
- Mock-ups: `matte_picker_characters.png`, `matte_picker_props.png`, `matte_palette.png` (this folder).
