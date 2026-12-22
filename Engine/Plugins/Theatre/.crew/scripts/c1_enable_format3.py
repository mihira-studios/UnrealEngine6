"""Turn scene format 3 on in the LIVE theatre_py (slices C1 + C2, doc 115). Run ONLY after the lead has built the Theatre
whose TheatreSceneFormat.h says `CurrentVersion = 3` (the uasset exporter + the scene-data save).

This is THE switch (lead 2026-11-19): the editor asks theatre_py once per session which format it writes
(querylib.get_scene_format_version) and uses the lower of that and its own CurrentVersion, so no rebuild and no console
variable is needed. `Theatre.SceneFormat.Format3 0` in the editor is only a kill switch (forces format 2).

What it changes, in the theatre_py package the editor loads (THEATRE_PY_API, default C:/dev/python):
  theatre_py/python/utils/scene_format.py     SCENE_FORMAT_VERSION = 2  ->  SCENE_FORMAT_VERSION = 3
  theatre_py/python/utils/theatre_compat.py   THEATRE_BUILD_MIN = 1     ->  THEATRE_BUILD_MIN = 2
The second line makes this theatre_py refuse to load under a build-1 Theatre (no exporter, no second confirmation),
which would otherwise run the format-3 upgrade without this machine's timeline data.

Safe to run twice (prints "already" and changes nothing). Each line must be found exactly once in its old or new
form, or nothing is written. Line endings are kept. `--revert` puts both lines back (sequences already upgraded to 3
then read as NEWER and open read-only: roll each back with c1_undo_format3_upgrade.py first).

    C:\\Python\\Python313\\python C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/c1_enable_format3.py
    ... c1_enable_format3.py --revert
    ... c1_enable_format3.py --theatre-py-root D:/copy/of/python      (a copy, for testing this script)
"""
from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path

PLUGIN = Path(__file__).resolve().parents[2]
CPP_HEADER = PLUGIN / "Source" / "Theatre" / "Private" / "Usd" / "TheatreSceneFormat.h"
UPLUGIN = PLUGIN / "Theatre.uplugin"

# (file inside the theatre_py package, line before, line after)
EDITS = (
    ("python/utils/scene_format.py", "SCENE_FORMAT_VERSION = 2", "SCENE_FORMAT_VERSION = 3"),
    ("python/utils/theatre_compat.py", "THEATRE_BUILD_MIN = 1", "THEATRE_BUILD_MIN = 2"),
)


def _count_line(text: str, line: str) -> int:
    return len(re.findall(rf"(?m)^{re.escape(line)}\r?$", text))


def _check_plugin() -> None:
    """The plugin source on disk must be the format-3 build's; refuse otherwise (nothing written)."""
    header = CPP_HEADER.read_text(encoding="utf-8-sig")
    if not re.search(r"constexpr int32 CurrentVersion = 3;", header):
        sys.exit(f"REFUSED: {CPP_HEADER} does not say CurrentVersion = 3. This is not the C1 plugin source. "
                 f"Nothing was changed.")
    if not re.search(r'"Version":\s*2,', UPLUGIN.read_text(encoding="utf-8-sig")):
        sys.exit(f"REFUSED: {UPLUGIN} \"Version\" is not 2 (the C1 build number). Nothing was changed.")


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--theatre-py-root", default=os.environ.get("THEATRE_PY_API") or "C:/dev/python",
                        help="directory CONTAINING the theatre_py package (THEATRE_PY_API); default %(default)s")
    parser.add_argument("--revert", action="store_true", help="put scene format 2 / build min 1 back")
    args = parser.parse_args(argv)

    package = Path(args.theatre_py_root) / "theatre_py"
    if not all((package / rel).is_file() for rel, _, _ in EDITS):
        sys.exit(f"REFUSED: no theatre_py package under {args.theatre_py_root} (expected {package / EDITS[0][0]}). "
                 f"Nothing was changed.")
    if not args.revert:
        _check_plugin()

    plan = []
    for rel, before, after in EDITS:
        old, new = (after, before) if args.revert else (before, after)
        path = package / rel
        data = path.read_bytes()
        text = data.decode("utf-8")
        n_old, n_new = _count_line(text, old), _count_line(text, new)
        if (n_old, n_new) == (0, 1):
            print(f"already: {path}: {new}")
            continue
        if (n_old, n_new) != (1, 0):
            sys.exit(f"REFUSED: {path}: expected exactly one line '{old}' (or '{new}'), found {n_old} / {n_new}. "
                     f"Nothing was changed.")
        plan.append((path, data, old, new))

    for path, data, old, new in plan:      # every check passed before anything is written
        pattern = re.compile(rf"(?m)^{re.escape(old)}(?=\r?$)".encode("utf-8"))
        path.write_bytes(pattern.sub(new.encode("utf-8"), data, count=1))
        print(f"changed: {path}: {old}  ->  {new}")

    if args.revert:
        print("theatre_py writes scene format 2 again. Sequences already upgraded to 3 are now NEWER than it: they "
              "open read-only. Roll each back with c1_undo_format3_upgrade.py <sequence dir> --apply (editor closed).")
    else:
        print("theatre_py now writes scene format 3. Restart the editor (Python modules are loaded once).")
        print("Opening a format-2 scene now offers the upgrade to format 3 (timeline data saved to USD first, then "
              "to the uasset copy). Way back: c1_undo_format3_upgrade.py per upgraded sequence, then --revert.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
