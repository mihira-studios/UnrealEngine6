"""OBSOLETE (2026-12-09, content-named prop folders): do not run - writes the old flat layout.

One-off repair (2026-12-09): replace ONE previz-imported prop with the version in a newer pack, without redoing
the whole import (re-import is slice B6, not built).

Why: gen63 sc04's first import published `Beam_block` with two meshes the artist had HIDDEN in Blender (cm-scale
originals, 85-140 m). The exporter now leaves hidden meshes out; this swaps the published asset and moves its
slot(s) in master to the new pivot. Nothing else is touched: every other asset, the environment, shots and takes stay.

Run with Theatre CLOSED (it edits master on disk), under the editor's USD (Python 3.13 + USD 0.26):

    py -3.13 C:\\dev\\UnrealEngine6\\UnrealEngine6\\Engine\\Plugins\\Theatre\\.crew\\scripts\\previz_replace_asset.py <new pack folder> Beam_block           # dry run
    py -3.13 C:\\dev\\UnrealEngine6\\UnrealEngine6\\Engine\\Plugins\\Theatre\\.crew\\scripts\\previz_replace_asset.py <new pack folder> Beam_block --apply   # do it

--apply: the old published folder is MOVED (not deleted) to {root}/{proj}/interim_packs/_replaced/<asset>_<UTC>/, the
new one is published with theatre_py's own writer (assetlib.publish_previz_pack: everything else in the pack is
reused by content hash, so only this asset is written), and master's slot transforms are rewritten and saved.
"""
from __future__ import annotations

import json
import os
import shutil
import sys
import time
from pathlib import Path

sys.path.insert(0, "C:/dev/python")


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(__doc__)
        return 2
    pack_dir, asset = Path(argv[0]), argv[1]
    apply = "--apply" in argv
    root = Path(os.environ.get("MVL_PROJ_ROOT", "C:/projects"))
    man = json.loads((pack_dir / "manifest.json").read_text())
    proj, scope, env = man["context"]["project"], man["context"]["scope"], man["environment"]["name"]
    a = next((x for x in man["assets"] if x["asset_name"] == asset), None)
    if a is None:
        print(f"{asset!r} is not an asset in {pack_dir}")
        return 1
    slots = [s for s in man["slots"] if s["asset_name"] == asset]
    dest = root / proj / "publish" / a["asset_type"] / env / asset
    master = root / proj / "publish" / "sequences" / scope / "master" / f"{scope}_master.usda"
    for k, v in (("MVL_PROJECT", proj), ("MVL_TYPE", "sequences"), ("MVL_SCOPE", scope), ("MVL_CONTAINER", scope),
                 ("MVL_task", "layout"), ("MVL_STEP", "lay")):
        os.environ.setdefault(k, v)

    from pxr import Gf, Sdf

    from theatre_py.python.assetlib.publish_previz_pack import STAMP_HASH, _stamp_of, publish_previz_pack

    old = _stamp_of(dest / f"{asset}.usda").get(STAMP_HASH) if dest.exists() else None
    print(f"pack     {pack_dir.name}\nasset    {asset}  ({a['points']} points, hash {a['content_hash'][:19]})")
    print(f"published {dest}  (hash {str(old)[:19]})")
    if old == a["content_hash"]:
        print("already the same content: nothing to do")
        return 0
    lay = Sdf.Layer.FindOrOpen(str(master))
    for s in slots:
        p = lay.GetPrimAtPath(f"/world/{scope}/prp/{s['slot']}")
        cur = p.GetAttributeAtPath(p.path.AppendProperty("xformOp:translate")).default if p else None
        print(f"slot     /world/{scope}/prp/{s['slot']}: translate {cur} -> {s['translate']}")
        if p is None:
            print("  (not in master: run Theatre.Previz.Import first)")
            return 1
    if not apply:
        print("dry run: add --apply to do it (with Theatre closed)")
        return 0

    backup = root / proj / "interim_packs" / "_replaced" / f"{asset}_{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}"
    backup.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        shutil.move(str(dest), str(backup))
        print(f"moved old asset to {backup}")
    try:
        out = json.loads(publish_previz_pack(str(pack_dir), str(root)))
    except Exception:
        if backup.exists() and not dest.exists():
            shutil.move(str(backup), str(dest))
            print("publish failed: old asset put back")
        raise
    written = [p["asset_name"] for p in out["props"] if not p["reused"]]
    print(f"published: {written or 'nothing new'}; environment reused: {out['environment']['reused']}")
    for s in slots:
        p = lay.GetPrimAtPath(f"/world/{scope}/prp/{s['slot']}")
        w, x, y, z = s["orient"]
        for name, typ, val in (("xformOp:translate", Sdf.ValueTypeNames.Double3, Gf.Vec3d(*s["translate"])),
                               ("xformOp:orient", Sdf.ValueTypeNames.Quatf, Gf.Quatf(w, x, y, z)),
                               ("xformOp:scale", Sdf.ValueTypeNames.Float3, Gf.Vec3f(*s["scale"]))):
            attr = p.GetAttributeAtPath(p.path.AppendProperty(name)) or Sdf.AttributeSpec(p, name, typ)
            attr.default = val
    lay.Save()
    print(f"master saved: {len(slots)} slot(s) moved. Open sc04 in Theatre and check {asset}.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
