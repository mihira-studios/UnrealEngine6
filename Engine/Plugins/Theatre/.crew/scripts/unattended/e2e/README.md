# e2e setup scripts (run in the editor by `../run_plan.ps1` plans)

## The rule: test props and cameras are placed through the production handlers

- **Props**: `primlib.add_asset` (via `theatre_dispatch`, the call `UTheatreStatics::AddAssetToStage` makes on an asset-library drop). It
  defines the prim and its payload in **master** and declares translate / orient / scale there (scene format 2). Never hand-author a
  prop with `Sdf.CreatePrimInLayer` / `PrimSpec`, and never into the shot's `edits` layer: that is what polluted sc_05.
- **Cameras**: `primlib.add_camera` (saves master), or a handler that calls it (`animlib.build_follow_camera`, `build_camera_move`).
- **Boxes** (vehicles, rifles, convoy cars): the blockout kit `cube` (`asset_type="props"`, `asset_category="dprims"`,
  `asset_name="cube"`, a `blockout_tag`), sized by `primlib.set_prim_transform(scale=...)` in the **UE basis**. Use
  `e2e_place.place_box(stage_path, name, (right, forward, up) cm, location)` - it does all of this.
- **+Y forward**: a Theatre prop faces the Maya rig's +Y = USD +Z on the Y-up stage = UE local +Y. A vehicle's LENGTH goes in the
  scale's **y** (forward) slot, width in x (right). A box long along x drives broadside (the old `vehicle_1`). Anything that measures
  a footprint in the component's local frame must use x = width, y = length.
- `add_asset` names a prop `<name_base><N>` from the first free N, so `place_box` takes a name ending in a number and refuses (before
  authoring anything) a name it could not produce. A prop already defined in master is reused; one that exists only in `edits`
  is refused - clean it with `cleanup_sc05.py`.

## Files

- `e2e_place.py` - the one placement helper (`place_box`, `place_box_or_report`). Import-safe without the editor.
- `g5h6_lib`, `h45_lib`, `p3_lib` (also used by `c15_lib`), `p4_lib` place their props with it. `p4_lib` gets its camera from
  `animlib.build_follow_camera` (-> `add_camera`).
- `cleanup_sc05.py`, `retrofit_master_orient.py`, `convert_matrix_to_trs.py`, `fix_vehicle1_forward.py` are one-off repair tools for data
  made the old way; they author directly on purpose and are not placement examples.
