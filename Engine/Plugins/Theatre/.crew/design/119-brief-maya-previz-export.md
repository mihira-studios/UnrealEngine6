# Brief: Maya → Theatre previz export (analyse, instruct, re-check, export)

Status: BRIEF (ideation converged 2026-11-13; revised 2026-11-17: one Maya scene = whole sequence, Theatre owns the cut). Replaces doc 116, which assumed artists keep a pipeline-clean scene.
Not handed to the orchestrator yet.

## Lead rulings 2026-11-30: Blender is the first DCC
The gen63 previz is in Blender 5.2 (`C:\dev\gen63\*.blend`; census in memory `project_gen63_blender_previz`). Lead:
"we need to get this running asap for blender".
- **One core, per-app adapters** (lead: "agreed, keep the core same with per app adapters"). The checker rules, the
  package and Theatre's import are shared; Maya and Blender adapters only snapshot, select and bake. Blender first.
  The core lives in its own repo, `C:/dev/python/theatre_dcc` (package `previz_export`; moved from the plugin's staging folder 2026-11-30).
- **Blender structure = collections** mirroring `world/<scope>/{chr,prp,fol,env,cameras}`; one child collection (or
  object) per asset; anything outside `world` is ignored and listed. Shots = timeline markers bound to cameras, plus an
  `END` marker. Coverage overlap is not expressible with markers (lead: "fair, ceded"; VSE scene strips only if asked).
- **Crowds: option 1** - every instance of a rigged character is its own castable `chr` character. The girl (a 2-joint
  armature) may become a static mesh (lead to look).
- **Vehicles:** exported as skeletal assets with every rigid part 100% weighted to its bone, so part motion (wheels,
  rotors, doors) rides the character animation path.
- **Build order:** checker with camera + shot rules first, then cameras and shots, then props and environment, then
  characters.
- **Joints choreoGRAPH does not drive (face):** kept on the character with correct rest transforms so they hold in
  place; an imported animated clip that carries them animates them (lead, 2026-11-30). Verified in code: the
  choreoGRAPH recorder writes every character joint the proxy lacks with its USD rest local each frame
  (`TheatreGenAnimCacheWriter.cpp`, unmapped branch) and leaves them out of the 95% rest check. Requirements: valid,
  unique joint names (Rigify `DEF-brow.B.L.001` must be renamed), and the clip import fills any joint a clip lacks
  with rest, because UsdSkel animation arrays must cover the skeleton's whole joint list.
- **Characters go onto Manny's skeleton** (lead 2026-11-30: "yes to all of 'em"; doc 120 section 7). This replaces
  decision 3's 1:1 rebuild: each character is converted once (Manny joint names and rest rotations, chains keep
  Manny's direction, branch joints on the anatomy, weights remapped, extra joints kept), and DCC animation is baked
  onto the converted skeleton per shot. **The Blender Rigify Rudra is canonical** (lead: "let's treat blender rudra as
  canonical").
- The rest of this brief (written for Maya) still applies except where it conflicts with the above.

## Problem
Previz artists work outside the pipeline and build Maya scenes however they need to. Theatre gives a far better
view for cameras, lenses and direction, but nothing moves a Maya previz scene into Theatre, and an exporter cannot
reliably read an arbitrary scene. Exporters need a fixed, predictable structure.

## Premise
Artists do whatever they want while working. At export time the tool:
1. **Analyses** the scene against one fixed structure.
2. **Instructs**: tells the artist exactly what to change, pointing at real nodes. It never restructures the
   scene itself.
3. **Re-checks**, and **exports** only when the scene passes.

Cleaning the scene is the artist's responsibility. The tool diagnoses and the artist acts.

## Goals
- A Check button (analyse and instruct) and an Export button (re-check, then write), with the same checker behind both.
- Every finding selects the offending nodes and names the broken rule ("these 40 meshes are not under a role group").
- One fixed structure for every project, mirroring Theatre's own hierarchy. There is no per-project config.
- Re-export replaces what Maya brought in and keeps what Theatre added (see the re-import rules).
- Character animation arrives on the character's own clean skeleton as a take, baked 1:1 from the studio rig.

## Non-goals (v1)
- The tool never moves, renames or regroups the artist's nodes. Its one convenience is a button that creates
  **empty** role groups.
- No per-project naming or YAML config.
- No inference-driven export. The analyser may guess in order to give advice; the exporter reads only the structure.
- Lights (`lightrig`) are out of v1.
- No three-way merge and no UUID placement IDs (doc 116's design is dropped).
- No retargeting on the Maya path (1:1 bake). Non-humanoid characters and non-studio rigs are out of v1.
- Maya never writes into Theatre's `sequences/` tree.
- No warehouse writes.

## The fixed structure
```
|world
  |<scope>        scene name (Theatre sequence)
    |chr          characters: Manny-skeleton animation, baked
    |prp          props: one child group per asset
    |fol          foliage: one child group per asset
    |env          environment: one child group per asset
    |cameras      cameras, static or animated
```
- Every asset sits exactly one level under its role group. Names are unique within a group and USD-safe.
- **The path is the identity.** `|world|sc_01|prp|chair_01` is the same prim in every shot and on every re-export,
  which matches how Theatre's master and shot layers share prim paths.

## Key decisions & rationale
1. **Artist cleans, tool instructs.** (Lead.) A wrong guess by the analyser is only advice that the artist ignores. A
   wrong guess fed to the exporter would be corrupt data. The exporter therefore never depends on inference.
2. **One fixed structure, Theatre's hierarchy, all projects.** (Lead, one-way door.) This is predictable and teachable,
   needs no translation, and leaves nothing to drift between projects.
3. **Characters: rebuilt studio rigs, animation baked 1:1.** (Lead, 2026-11-17: option B; "the whole point of this
   exercise is to enable these dumb characters to get driven via choreograph".) Replaces "artist retargets to Manny in
   HumanIK". That path would land Maya animation on Manny, which a Mihira character cannot play without a second
   retarget.
   - **Rig rebuild, once per character** (`.crew/staging/rig_rebuild/rebuild_rig.py`, mayapy). It localises references,
     rebuilds the deform skeleton from world matrices (scale 1, one `root`), fits up to 8 linear weights per vertex against
     the rig's skin + deltaMush, strips all rig machinery and exports UsdSkel shaped like the kit Manny. Lead: face joints
     kept as plain joints; A-pose kept as bind pose; bare Advanced Skeleton joint names. Validated on rudra, maleC and
     femaleC: bind 0 cm; worst 2.7–3.5 cm at deep hip and knee bends; mean ~0.02 cm.
   - **The clean character is the one skeleton both paths feed.** choreoGRAPH solves on proxy Manny and UE retargets onto
     it. Maya animation is baked onto it 1:1 by constraining each studio-rig joint to the same-named clean joint, no
     offset, then baking. Both arrive as Animation takes on the same character.
   - **The checker** refuses a `chr` child that is not a recognised studio rig (its rig family must be known to the
     rebuild).
   - **Fallback for one-off rigs:** HumanIK onto that character's clean skeleton. Not v1.
   - Accepted: deltaMush is approximated by linear skinning (the error above). Face animation keyed in Maya survives the
     1:1 bake. In choreoGRAPH takes, face joints stay at rest.
4. **Export package boundary.** (One-way door.) Maya writes a self-contained package: USD plus a manifest of items,
   roles, context, units, the character rig versions and the exporter version. Theatre's **Import Maya previz** builds
   the scene through its existing writers (`add_asset`, the take writers). Reason: doc 105. Theatre stays the only
   writer of its scene format, so a format bump never requires a matching Maya release.
5. **One Maya scene = the whole sequence; cameras define shots.** (Lead, 2026-11-17: "the boys are doing all shots in
   one maya scene approach, where cameras define what the shot is". Replaces "one Maya scene = one shot".)
   - **Shots are Maya Camera Sequencer `shot` nodes** (camera, start/end, name). This is Maya's own data, not an invented
     format. Theatre's shot UI (a shot list with camera, range, thumbnail and check status, plus a strip showing the
     cut) is a front end that edits those nodes. Artists may use Maya's sequencer instead; the data is the same.
   - Ranges may overlap (coverage: two cameras over the same action). A camera may serve several shots.
   - **Per-shot sampling decides layout vs animation.** For every shot, the exporter samples each prim over that shot's
     range:
     - constant in every shot, at the same value → **master** (shared layout);
     - constant within a shot but different between shots (a cheat) → a **per-shot placement**, as a single time sample
       (a static default does not survive the scene view's value clips);
     - moving within a shot → an **animation take for that shot** (props, characters and cameras alike);
     - hidden over a shot's whole range → hidden in that shot.
   - Every take is re-timed so the shot's first frame lands on 1001.
6. **Theatre owns the cut once the import is done.** (Lead, 2026-11-17.)
   - **First import** creates the sequence and its shots in Maya's order and lengths.
   - **Each Theatre shot records its source:** the Maya shot name, and the Maya frame its own first frame maps to.
     Theatre's timeline edits keep the record current:
     - split: both halves keep the source shot, and the second half's offset moves on by the split point;
     - trim head: the offset moves by the trim;
     - rename: the source is unchanged;
     - duplicate: the copy keeps the source, so both copies are updated.
   - **Re-import fills each Theatre shot from its source and offset, over Theatre's own length.** Running past the end of
     Maya's range holds the last frame, with a warning. New Maya shots are added at the end. Maya shots that no longer
     exist are flagged, never deleted. Theatre's order, lengths and names are never changed by a re-import.
   - Content rules on re-import:
     - same prim path: placements and animation are replaced with Maya's, per shot. A Theatre nudge on that prim is
       dropped and listed in the warning;
     - changed asset **content** publishes a new previz version (doc 113). Moving the pin is a master write, so it
       changes **every shot**. It is offered in the warning ("chair_01 v3 → v4"), never applied silently. Doc 113
       rejects per-shot versions;
     - new prim path: a slot in master, then the sampling rule decides where it is visible;
     - prim path gone from Maya: hidden in every shot that came from Maya, never deleted from master. It is flagged if
       it had Theatre edits;
     - character, prop and camera animation: a new take version per shot, made active. Older versions remain, so a
       revert is one click;
     - layout changes make recorded choreoGRAPH Route takes read out of date (lead, 2026-11-13; not re-verified in
       source). The warning says which shots;
     - anything Theatre created (cameras, takes, props, shots, choreoGRAPH work) is never touched;
     - a warning listing every drop, hide and flag is shown before anything is applied.
7. **Context.** (Lead: "hope for rez, plan for artist being the provider of context"; 2026-11-17: relax the gating,
   because previz is where scenes and shots get planned.)
   - **Scope = scene name**, from the `|world|<scope>` group. Shot names come from the shot nodes. No container is read
     from rez or the artist.
   - Scene and shot names are **free text** that must pass the naming rule. The guard against typos sits in Theatre's
     import, which states "**creates** new scene sc_03 with 4 new shots" or "updates existing sc_02" before applying.
   - **Project:** rez when present, else picked from the warehouse list. A project missing from the warehouse, or a
     warehouse that cannot be reached, causes a refusal (projects exist before previz starts). The check runs in Maya and
     again in Theatre's import.
   - A rez scope that disagrees with the scene group name causes a refusal showing both. The chosen context is stored on
     a scene node.
8. **Assets are previz assets, versioned and pinned per doc 113** (lead, 2026-11-13: "go with the doc"; doc 113 itself
   is still marked PROPOSED). `prp` and `fol` go to `publish/{props,foliage}/previz/<name>/`. **`env` needs a new
   previz type** (`environments`), because previz accepts only props and foliage today. This is a small change on the
   Theatre side.
9. **Character animation enters through doc 118's import** (`animlib.import_anim_take`, slice R1). It copies the file
   into `takes/<prim>/anim/vNNN/{seq}_{shot}_{prim}_anim_vNNN.<ext>`, versions it, and activates it. Doc 118 already
   names this bridge as a caller. The mocap writer (`write_mocap_take`) is **not** reusable. It is a shot-level folder
   built around a solver package and a source video, and only its Apply step (`load_skel_anim_to_layer` plus C++
   `AddTakeForPrim`) is shared ground.
10. **Units and up axis are converted and stamped explicitly.** Scenes in unexpected units are refused.
11. **Materials are `UsdPreviewSurface`** from the main textures. An untranslatable material becomes a magenta
    placeholder plus a warning, never black. (Carried from doc 116.)

## Risks & open questions
- **Twist is lost on the choreoGRAPH path (blocks choreoGRAPH quality on Mihira characters).** The Advanced Skeleton
  Part joints (upper arm, forearm, thigh, calf, spine, neck) sit inline in the chains, and their rig drivers cannot go to
  USD. Maya 1:1 bakes are unaffected. Retargets from Manny candy-wrap at the wrist. A UE step after the retarget (Control
  Rig or a post-process AnimBP in the choreoGRAPH proxy pipeline) must spread the twist onto the Part joints, and it gets
  recorded into the take. New Theatre work.
- **Rig families (census of all nine, 2026-11-17, `.crew/staging/rig_rebuild/families.md`).** All nine rebuild cleanly
  (worst error 2.4–4.9 cm, on garments; mean about 0.01 cm).
  - **S (standard), 95 joints:** maleA, maleC, maleD, femaleB, femaleC, femaleD. Identical joint paths; Eye/Jaw face;
    `Cup` palm joint; no metacarpals.
  - **R, 341 joints:** rudra only. Full ribbon face and finger metacarpals. It is the outlier, even though it is the one
    in `mihira_std_rig.ma`.
  - **Lead ruling 2026-11-17: S is the standard.** Its retarget setup is built first. Rudra (R) shares S's body and
    Part chains joint for joint (same names), so R is a second, small retarget setup: Manny drives each family directly
    (hub and spoke), never S then R in a chain. What does not carry onto Rudra: face beyond eyes and jaw (R's ribbon
    face stays at rest unless animated separately), and the finger metacarpals (held at rest, or the Cup motion mapped
    across). A recorded choreoGRAPH take is per skeleton (the cache writer needs matching joint paths), so an S
    character's take does not play on Rudra: Rudra is cast and recorded like any other character.
  - **maleB and femaleA are dropped (lead 2026-11-17: "forget about the two").** Not supported in v1; the checker
    refuses them like any unknown rig. They rebuilt cleanly, so they come back if their source rigs are fixed to S.
- **The publish wrapper is not built.** The rebuild writes only the core UsdSkel file; Theatre's asset publish layers
  (interface → luk → rig + mat) are still needed before `add_asset` can place a character.
- **Doc 113 is unbuilt and depends on doc 111** (the show-sync store). The asset path waits on it, or builds against
  today's unversioned `v000` previz and migrates later (which costs a format bump plus an upgrader per doc 105).
- **Doc 118 R1 is unbuilt.** The character import waits on it.
- **Take registration:** Animation takes are UObjects in the shot package (`AddTakeForPrim`, as Review in Mocap does).
  A Python-only write plays but is invisible on the timeline (the camera-take lesson). Theatre's import must create
  takes through R1's C++ path, not just `animlib.import_anim_take`. Check that R1 covers a scripted caller, not only
  its button.
- **Cast tabs:** doc 118 asks whether imported-animation characters get a choreoGRAPH tab. They are on Manny, so
  castable in principle. The tray shows them as "plays as is". Confirm with doc 118.
- **Shot source records need Theatre work:** split / trim / rename / duplicate on the scene timeline must carry each
  shot's Maya source and offset. Re-import depends on it; the first import does not.
- **Animated props and cameras share the take-registration dependency** with characters.
- **Master-wide side effects are by design:** a new prim or a pin update reaches every shot and marks those shots'
  Route takes out of date. The warning must make the reach visible.
- **Unknown: do the artists use Maya's Camera Sequencer today?** If not, the shot UI is their first contact with it.
- **Sampling judgement:** a prop nudged by a tiny amount between shots becomes a per-shot placement. A tolerance is
  needed (proposal: 0.01 cm / 0.01 degrees).
- **Advice quality decides adoption.** Generic messages turn the tool into a linter artists ignore. Every finding must
  name nodes and select them.
- **Renames lose Theatre nudges** (a consequence of path identity). This is accepted; the warning lists them.

## Acceptance criteria
- Check flags every rule violation by selecting the nodes and naming the rule. Export is refused on any error, context
  mismatch, warehouse refusal or skeleton mismatch.
- The empty-groups button creates the exact structure and touches nothing else.
- A clean scene exports. Once imported, placements match Maya within 0.1 cm and scale is correct.
- First import creates one Theatre shot per Maya shot node, in Maya order and length; each shot's camera, layout and
  takes match Maya over that range, with the shot's first frame on 1001.
- A cheat (a prop keyed to a different static value in one shot) lands as that shot's placement; master is unchanged.
- Characters, animated props and animated cameras play as active takes in each shot that moves them.
- Re-export with no Theatre edits produces no warnings and an identical result.
- Re-export after a Theatre nudge of a Maya prim lists exactly that prim, then replaces it.
- A prim deleted in Maya is hidden in every Maya-sourced shot, never deleted from master.
- After a Theatre split, trim, rename or duplicate, a re-import updates each resulting shot from the right Maya frames,
  and never changes Theatre's order, lengths or names. A new Maya shot is appended; a removed one is flagged.
- Theatre-created cameras, takes, props and shots survive every re-import untouched.
- The import states "creates new" or "updates existing" for the scene and every shot before applying.
- Every package records its manifest, context, exporter version and character rig versions.

## Suggested next step
1. Dependencies: doc 113 (previz pinning, which depends on doc 111) for the asset path; doc 118 R1 for characters.
   The checker, the structure and the package need neither and can start now.
2. Orchestrator → architect. Disciplines:
   - Python (Maya checker, shot UI over Camera Sequencer nodes, instruction UI, packager)
   - Python/USD (package schema, Theatre import, the `environments` previz type)
   - Unreal (Import Maya previz action, re-import warning UI, shot source records through timeline edits)
   - Maya rigging (rig rebuild per character family; productionise `rebuild_rig.py`)
   - Unreal (twist distribution after the Manny → Mihira retarget; one IK Rig / retargeter per rig family)
   - QA (fixtures: messy scene to clean scene, the re-import matrix incl. split / trim / rename in Theatre)

   Build order: checker and structure first; then props, foliage and environments; then cameras; then characters.
