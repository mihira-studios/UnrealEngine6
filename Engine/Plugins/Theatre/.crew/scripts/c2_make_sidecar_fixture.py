"""Slice C2 read-path test fixture: write a scene-data sidecar ({seq}/{seq}_theatre.usda) into a SCRATCH copy of a
sequence that is already stamped scene format 3 (RUNSHEET-2026-11-12-show-sync-phaseA.md block 8a makes the copy).

Run OUTSIDE the editor:
    C:/Python/Python313/python.exe <this file> C:/scratch/c2/sc_02

What it writes, per shot, from what is on disk:
  * every take file sublayered in lay (except anim-typed ones) is REGISTERED, named "usd <version>" so the editor's
    comparison with this machine's uassets has a name difference to report;
  * the first sublayered camera becomes the shot's active camera;
  * ShotPrims = the prims of those takes;
  * take files on disk that are not sublayered stay unregistered, so the editor lists them as "Found on disk".

The sequence is never written below format 3 and never a real one: the script refuses a directory whose master is not
stamped 3, and any path under C:/projects. It raises this process's theatre_py SCENE_FORMAT_VERSION to 3 in memory only
(the way tests/test_scene_data.py does); nothing in theatre_py changes on disk.
"""
from __future__ import annotations

import os
import sys
import uuid
from pathlib import Path

NAMESPACE = uuid.UUID("6f1c2d0e-5c2a-4a8e-9a63-0c2b1f7d9e11")   # fixture-only namespace; not the upgrader's recipe


def main(argv: list[str]) -> int:
    if len(argv) != 1:
        print(__doc__)
        return 2
    seq_dir = Path(argv[0]).resolve()
    if "projects" in {p.lower() for p in seq_dir.parts}:
        print(f"REFUSED: {seq_dir} looks like a real project sequence; use a scratch copy")
        return 2

    sys.path.insert(0, os.environ.get("THEATRE_PY_API", r"C:\dev\python"))
    from pxr import Sdf

    from theatre_py.python.utils import scene_data, scene_format

    master = seq_dir / "master" / f"{seq_dir.name}_master.usda"
    found = scene_format.read_scene_format(Sdf.Layer.FindOrOpen(str(master)))
    if found != scene_data.SCENE_DATA_FORMAT:
        print(f"REFUSED: {master} is scene format {found}; stamp the scratch copy 3 first (block 8a)")
        return 2
    scene_format.SCENE_FORMAT_VERSION = scene_data.SCENE_DATA_FORMAT     # this process only

    data = scene_data.scene_data(str(seq_dir))
    written = 0
    for shot in data["shots"]:
        start, end = shot["shot_start_frame"], shot["shot_end_frame"]
        takes, prims, camera = [], [], None
        for entry in shot["unregistered_active"]:
            if entry["type"] == "anim" or not entry["prim"]:
                continue
            key = f"{shot['name']}|{entry['file']}"
            take = {"id": str(uuid.uuid5(NAMESPACE, key)), "type": entry["type"], "name": f"usd {entry['version']}",
                    "prim": entry["prim"], "file": entry["file"], "sections": []}
            if start is not None and end is not None:
                take["sections"].append({"id": str(uuid.uuid5(NAMESPACE, key + "|section")), "name": entry["prefix"],
                                         "start_frame": start, "end_frame": end})
            takes.append(take)
            if entry["prim"] not in prims:
                prims.append(entry["prim"])
            if camera is None and entry["type"] in ("camera", "vcam"):
                camera = entry["prim"]
        record = {"name": shot["name"], "shot_prims": prims, "active_camera": camera, "dismissed_take_files": [],
                  "takes": takes}
        result = scene_data.write_shot_record(seq_dir, shot["name"], record)
        written += 1
        print(f"{shot['name']} (id {result['id']}): {len(takes)} take(s) registered, active camera {camera}, "
              f"{len(shot['found_on_disk'])} found on disk, {len(shot.get('dcc_anim_takes', []))} DCC anim take(s) on disk "
              f"-> {result['sidecar']} revision {result['revision']}")
    print(f"done: {written} shot(s) in {scene_data.sidecar_path(seq_dir)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
