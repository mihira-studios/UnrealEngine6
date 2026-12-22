"""ONE-OFF (lead 2026-12-14): re-point a sequence's converted DCC characters at a schema-4 re-export.

Schema-3 B5 characters were written with an identity root bind, so UE's reference pose lies on its back and the Route
bake cannot retarget onto them. The exporter is fixed (pack schema 4: bind + geomBindTransform carry the kit Manny's
rotateX -90; points, rest, joints and animation unchanged, so playback is identical). B4 re-import never overwrites a
changed rig, so this swaps them by hand, once:

  1. reads the new pack, keeps its "character" assets that master already places from publish/characters/dcc/<name>/;
  2. checks each new crate has EXACTLY the joints of the one it replaces (master's skel binding and every take stay valid);
  3. backs master up to {seq}/.theatre_backup/<UTC>/master/;
  4. publishes the new characters content-named (assetlib.publish_previz_slot_assets: never overwrites);
  5. replaces only the payload asset path on each slot, in the LIVE master layer, and saves master.
Nothing else is touched: takes, lay / edits layers, the scene manifest, other assets.

Run INSIDE the editor with the sequence open (show sync: this session must hold it writable):
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/b5_swap_character_payloads.py" pack=<pack dir> seq=<seq dir>
        dry run: prints what it would do, writes nothing
    ... apply      does it
Also runs outside the editor (plain Python with pxr + theatre_py on the path) when the sequence is not open anywhere.

REVERT (2026-12-15): schema 4 was WRONG - UE poses a character with no joint take at its bind pose, so the rotated root
bind laid every un-animated converted character on its back. The bake now takes its root from rest instead. Put each
converted character back on its schema-3 folder (a sibling content folder with an identity root bind, same joints):
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/b5_swap_character_payloads.py" revert seq=<seq dir>
        dry run; add 'apply' to do it (backs master up first, changes only those payload paths, saves master)
"""
from __future__ import annotations

import datetime as _dt
import os
import re
import shutil
import sys

TAG = "[b5swap]"
PAYLOAD_RE = re.compile(r"(?P<root>.*/publish)/characters/dcc/(?P<name>[^/]+)/(?P<hash>[0-9a-f]{16})/(?P=name)\.usda$")


def say(msg):
    print(f"{TAG} {msg}")


def _theatre_py():
    api = os.environ.get("THEATRE_PY_API", "C:/dev/python")
    if api not in sys.path:
        sys.path.append(api)


def _joints(crate_or_interface):
    from pxr import Usd, UsdSkel

    st = Usd.Stage.Open(str(crate_or_interface))
    skels = [UsdSkel.Skeleton(p) for p in st.Traverse() if p.IsA(UsdSkel.Skeleton)]
    if len(skels) != 1:
        raise RuntimeError(f"{crate_or_interface}: expected one Skeleton, found {len(skels)}")
    return list(skels[0].GetJointsAttr().Get())


def _root_bind_is_kit_basis(crate):
    import numpy as np
    from pxr import Usd, UsdSkel

    st = Usd.Stage.Open(str(crate))
    sk = next(UsdSkel.Skeleton(p) for p in st.Traverse() if p.IsA(UsdSkel.Skeleton))
    r = np.array(sk.GetBindTransformsAttr().Get()[0]).T[:3, :3]
    return np.allclose(r, [[1, 0, 0], [0, 0, 1], [0, -1, 0]], atol=1e-6)


def _root_bind_is_identity(crate):
    import numpy as np
    from pxr import Usd, UsdSkel

    st = Usd.Stage.Open(str(crate))
    sk = next(UsdSkel.Skeleton(p) for p in st.Traverse() if p.IsA(UsdSkel.Skeleton))
    return np.allclose(np.array(sk.GetBindTransformsAttr().Get()[0])[:3, :3], np.eye(3), atol=1e-6)


def revert(argv):
    args = dict(a.split("=", 1) for a in argv if "=" in a)
    apply = "apply" in argv
    if "seq" not in args:
        raise SystemExit(f"{TAG} usage: revert seq=<sequence dir> [apply]")
    _theatre_py()
    from pxr import Sdf

    seq = os.path.abspath(args["seq"]).replace("\\", "/")
    name = os.path.basename(seq)
    master_path = f"{seq}/master/{name}_master.usda"
    layer = Sdf.Layer.FindOrOpen(master_path)
    if layer is None:
        raise SystemExit(f"{TAG} cannot open {master_path}")
    if layer.dirty:
        say("WARNING master has unsaved edits in this session; saving master at the end saves them too")
    plan = []
    for spec in _all_specs(layer.pseudoRoot):
        for i, pl in enumerate(list(spec.payloadList.prependedItems)):
            m = PAYLOAD_RE.match(pl.assetPath.replace("\\", "/"))
            if not m or not _root_bind_is_kit_basis(pl.assetPath):
                continue
            char_dir = os.path.dirname(os.path.dirname(pl.assetPath))
            joints = _joints(pl.assetPath)
            back = [f"{char_dir}/{h}/{m['name']}.usda".replace("\\", "/") for h in sorted(os.listdir(char_dir))
                    if h != m["hash"] and os.path.isfile(f"{char_dir}/{h}/{m['name']}.usda")]
            back = [c for c in back if _root_bind_is_identity(c) and _joints(c) == joints]
            if len(back) != 1:
                raise SystemExit(f"{TAG} {m['name']}: {len(back)} schema-3 folders with the same joints beside {m['hash']}; "
                                 f"expected exactly one. Nothing written.")
            plan.append((spec.path, i, pl, back[0]))
            say(f"{spec.path}: {pl.assetPath}  ->  {back[0]}")
    if not plan:
        say("nothing to revert: no slot places a schema-4 (rotated root bind) character")
        return
    if not apply:
        say("dry run: nothing written. Add 'apply' to do it.")
        return
    stamp = _dt.datetime.now(_dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    backup = f"{seq}/.theatre_backup/{stamp}/master"
    os.makedirs(backup, exist_ok=False)
    shutil.copy2(master_path, backup)
    say(f"backup {backup}/{os.path.basename(master_path)}")
    for path, i, pl, new in plan:
        spec = layer.GetPrimAtPath(path)
        items = list(spec.payloadList.prependedItems)
        items[i] = Sdf.Payload(new, pl.primPath, pl.layerOffset)
        spec.payloadList.prependedItems = items
    if not layer.Save():
        raise SystemExit(f"{TAG} saving {master_path} failed; restore from {backup}")
    say(f"saved {master_path}: {len(plan)} character(s) back on schema 3. Reload the stage (or reopen the sequence) to see it.")


def main(argv):
    if "revert" in argv:
        return revert(argv)
    args = dict(a.split("=", 1) for a in argv if "=" in a)
    apply = "apply" in argv
    if "pack" not in args or "seq" not in args:
        raise SystemExit(f"{TAG} usage: pack=<pack dir> seq=<sequence dir> [apply]")
    _theatre_py()
    from pxr import Sdf

    from theatre_py.python.assetlib.publish_previz_pack import publish_previz_slot_assets
    from theatre_py.python.utils.previz_pack import read_pack

    seq = os.path.abspath(args["seq"]).replace("\\", "/")
    name = os.path.basename(seq)
    master_path = f"{seq}/master/{name}_master.usda"
    pack = read_pack(args["pack"])
    ver = pack.manifest.get("schema_version") if hasattr(pack, "manifest") else None
    chars = {a["asset_name"]: a for a in pack.manifest["assets"] if a.get("kind") == "character"} \
        if hasattr(pack, "manifest") else {}
    if not chars:
        raise SystemExit(f"{TAG} {args['pack']}: no character assets in the pack")
    if ver is not None and ver < 4:
        raise SystemExit(f"{TAG} {args['pack']} is schema {ver}: re-export with theatre_previz 0.3.0 (schema 4) first")

    layer = Sdf.Layer.FindOrOpen(master_path)
    if layer is None:
        raise SystemExit(f"{TAG} cannot open {master_path}")
    if layer.dirty:
        say(f"WARNING master has unsaved edits in this session; saving master at the end saves them too")

    plan = []   # (prim spec path, old asset path, prim path in payload, asset name, project root)
    for spec in _all_specs(layer.pseudoRoot):
        items = list(spec.payloadList.prependedItems)
        for i, pl in enumerate(items):
            m = PAYLOAD_RE.match(pl.assetPath.replace("\\", "/"))
            if m and m["name"] in chars:
                plan.append((spec.path, i, pl, m["name"], m["root"].rsplit("/", 2)[0]))
    if not plan:
        raise SystemExit(f"{TAG} master places none of the pack's characters {sorted(chars)} from publish/characters/dcc")
    for path, _, pl, cname, _ in plan:
        new_crate = pack.file(chars[cname]["file"])
        old_j, new_j = _joints(pl.assetPath), _joints(new_crate)
        if old_j != new_j:
            raise SystemExit(f"{TAG} {cname}: the new crate's joints differ from the placed one "
                             f"({len(new_j)} vs {len(old_j)}); this swap only replaces the bind basis. Nothing written.")
        if not _root_bind_is_kit_basis(new_crate):
            raise SystemExit(f"{TAG} {cname}: the new crate's root bind is not the kit basis: not a schema-4 export")
        say(f"{path}: {pl.assetPath}  ->  (publish {cname} from {new_crate.name})")
    if not apply:
        say("dry run: nothing written. Add 'apply' to do it.")
        return

    stamp = _dt.datetime.now(_dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    backup = f"{seq}/.theatre_backup/{stamp}/master"
    os.makedirs(backup, exist_ok=False)
    shutil.copy2(master_path, backup)
    say(f"backup {backup}/{os.path.basename(master_path)}")

    proj_root = plan[0][4]
    published = {r["asset_name"]: r for r in publish_previz_slot_assets(pack, proj_root, sorted({p[3] for p in plan}))}
    for path, i, pl, cname, _ in plan:
        spec = layer.GetPrimAtPath(path)
        items = list(spec.payloadList.prependedItems)
        new = published[cname]["path"]
        items[i] = Sdf.Payload(new, pl.primPath, pl.layerOffset)
        spec.payloadList.prependedItems = items
        say(f"{path}: payload -> {new}" + ("  (folder already published)" if published[cname]["reused"] else ""))
    if not layer.Save():
        raise SystemExit(f"{TAG} saving {master_path} failed; restore from {backup}")
    say(f"saved {master_path}. Show sync's deps.json is rewritten by the editor on its next save-all / close.")


def _all_specs(spec):
    for child in spec.nameChildren:
        yield child
        yield from _all_specs(child)


if __name__ == "__main__":
    main(sys.argv[1:])
