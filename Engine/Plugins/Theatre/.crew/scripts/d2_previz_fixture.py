"""Build a throwaway previz test sequence for slices D2 / D3 (run sheet RUNSHEET-2026-11-20-previz.md).

Run OUTSIDE the editor with Python 3.13 (it has pxr), editor open or closed:
    C:\\Python\\Python313\\python C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/d2_previz_fixture.py [root] [--fresh]
    ... d2_previz_fixture.py [root] --check      print what the editor's check will say (querylib.check_previz_pins)

Default root C:/scratch/d2_previz. Writes ONLY under that root (refuses a root under C:/projects or on T:). Layout:
    {root}/cor/publish/sequences/pv_01/pv_01_scene.usda -> master/pv_01_master.usda   (scene format 2, unstamped previz)
    {root}/cor/publish/props/previz/brownstone/v001 (1 m), v002 (2 m)   bldg_1, bldg_2 pin v001       -> OFFER v002
    {root}/cor/publish/props/previz/kiosk/v001 deleted after placing   kiosk_1 pins v001             -> MISSING alarm
    {root}/cor/publish/props/previz/shed/ (legacy flat v000)           shed_1 pins v000              -> LEGACY (adopt)
    {root}/cor/publish/props/dprims/cube/cube.usda (legacy flat)       pillar_1                      -> LEGACY (re-home)
The versioned previz layout is switched on IN THIS PROCESS only (the live theatre_py keeps it off).
"""
from __future__ import annotations

import json
import os
import shutil
import sys

ROOT_DEFAULT = "C:/scratch/d2_previz"
PROJ, SEQ = "cor", "pv_01"
KIT = "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/Content/BlockoutKit"
sys.path.insert(0, "C:/dev/python")


def _env():
    os.environ.update({"PROJECTS_ROOT_DIR": "T:/never-read-by-this-fixture", "MVL_PROJECT": PROJ, "MVL_TYPE": "shot",
                       "MVL_SCOPE": SEQ, "MVL_CONTAINER": "sh010", "MVL_task": "layout", "MVL_STEP": "lay"})
    from theatre_py.python.assetlib import ensure_dprim

    ensure_dprim._PUBLISHED_BASE_ROOT = "T:/__no_such_publish_store__"


def _switch(on: bool):
    from theatre_py.python.stagelib import _wrapper_layers as wl
    from theatre_py.python.utils import scene_format

    wl.PREVIZ_VERSIONED_LAYOUT_ON = on
    scene_format.SCENE_FORMAT_VERSION = 3 if on else 2


def _crate(path, name, size):
    from pxr import Gf, Sdf, Vt

    layer = Sdf.Layer.CreateNew(path)
    root = Sdf.PrimSpec(layer, name, Sdf.SpecifierDef, "Xform")
    geo = Sdf.PrimSpec(root, "geo", Sdf.SpecifierDef, "Cube")
    Sdf.AttributeSpec(geo, "size", Sdf.ValueTypeNames.Double).default = float(size)
    h = size / 2.0
    Sdf.AttributeSpec(geo, "extent", Sdf.ValueTypeNames.Float3Array).default = Vt.Vec3fArray(
        [Gf.Vec3f(-h, -h, -h), Gf.Vec3f(h, h, h)])
    layer.defaultPrim = name
    layer.Save()
    return path


def build(root: str) -> str:
    from pxr import Sdf, Usd, UsdGeom, UsdUtils

    from theatre_py.python.assetlib.publish_assembly import publish_assembly
    from theatre_py.python.primlib.add_asset import add_asset
    from theatre_py.python.primlib.define_prim import define_prim

    seq_dir = os.path.join(root, PROJ, "publish", "sequences", SEQ)
    os.makedirs(os.path.join(seq_dir, "master"))
    master_path = os.path.join(seq_dir, "master", f"{SEQ}_master.usda")
    master = Sdf.Layer.CreateNew(master_path)
    define_prim(master_path, "/world", "Scope")
    define_prim(master_path, f"/world/{SEQ}", "Scope")
    for child in ("chr", "prp", "fol", "env", "cameras", "lightrig"):
        define_prim(master_path, f"/world/{SEQ}/{child}", "Scope")
    master.customLayerData = {"theatre:sceneFormat": 2}
    master.Save()
    scene_path = os.path.join(seq_dir, f"{SEQ}_scene.usda")
    scene = Sdf.Layer.CreateNew(scene_path)
    scene.subLayerPaths = [f"master/{SEQ}_master.usda"]
    scene.defaultPrim = "world"
    scene.Save()
    stage = Usd.Stage.Open(scene)
    UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.y)
    UsdGeom.SetStageMetersPerUnit(stage, 1.0)
    scene.Save()
    stage.SetEditTarget(Usd.EditTarget(master))
    UsdUtils.StageCache.Get().Insert(stage)
    tmp = os.path.join(root, "_crates")
    os.makedirs(tmp)

    def publish(name, size, tag):
        return publish_assembly(root, PROJ, "props", name, _crate(os.path.join(tmp, f"{name}_{tag}.usd"), name, size),
                                recipe={"kit_version": "fixture"})

    def place(name, tag, **kw):
        add_asset(scene_path, "props", "previz", name, [0, 0, 0], blockout_tag=tag, proj_root=root, **kw)

    _switch(False)
    publish("shed", 3.0, "legacy")                                  # legacy flat v000
    place("shed", "shed")
    add_asset(scene_path, "props", "dprims", "cube", [400, 0, 0], name_base="pillar_", blockout_tag="pillar",
              kit_source_dir=os.path.join(KIT, "props", "cube"), proj_root=root)
    _switch(True)
    publish("brownstone", 1.0, "a")
    place("brownstone", "bldg", previz_version=1)
    place("brownstone", "bldg", previz_version=1)
    publish("brownstone", 2.0, "b")
    publish("kiosk", 1.5, "a")
    place("kiosk", "kiosk")
    master.Save()
    shutil.rmtree(os.path.join(root, PROJ, "publish", "props", "previz", "kiosk", "v001"))
    UsdUtils.StageCache.Get().Erase(stage)
    return scene_path


def check(root: str) -> None:
    from theatre_py.python.querylib.check_previz_pins import check_previz_pins

    _switch(True)
    scene = os.path.join(root, PROJ, "publish", "sequences", SEQ, f"{SEQ}_scene.usda")
    print(json.dumps(check_previz_pins(scene), indent=2, default=str))


def main(argv) -> int:
    args = [a for a in argv[1:] if not a.startswith("--")]
    root = os.path.abspath(args[0] if args else ROOT_DEFAULT).replace("\\", "/")
    low = root.lower()
    if low.startswith("c:/projects") or low.startswith("t:"):
        print(f"refusing {root}: fixtures never go under C:/projects or T:")
        return 2
    _env()
    if "--check" in argv:
        check(root)
        return 0
    if os.path.exists(root):
        if "--fresh" not in argv:
            print(f"{root} exists; pass --fresh to replace it")
            return 2
        shutil.rmtree(root)
    scene = build(root)
    print(f"fixture ready: {scene}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
