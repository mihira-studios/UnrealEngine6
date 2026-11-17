# maya_previz_export  (PROVISIONAL STAGING)

**This directory is provisional staging.** Where this code finally lives is an open
decision for the lead (doc 120, code-home decision). Nothing here is wired into the
Theatre plugin or `theatre_py`.

The package is relocatable with zero edits: relative imports only inside the package,
no `theatre_py` import, no absolute paths. Keep the package directory name
`maya_previz_export` (the tests import it by that name).

## Layout

- `core/` - pure Python (3.11+), no `maya`, no `pxr`.
  - `structure.py` fixed Maya scene structure (`|world|<scope>|{chr,prp,fol,env,cameras}`)
  - `scene_model.py` frozen `SceneNode` / `SceneSnapshot` + `SnapshotBuilder` (test fixtures)
  - `findings.py` `Finding`, `Severity`, `CheckReport`
  - `checker.py` rule engine + `PROPOSED_RULESET_V0`
  - `units.py` unit factors, Z-up -> Y-up, matrix decompose/compose, lens helpers
  - `context.py` project/scope/container/target resolver + `WarehouseClient` (stdlib urllib)
- `maya_adapter/` - thin `maya.cmds` layer (snapshot, selection, role groups, context node, UI).
- `tests/core/` pytest, no Maya. `tests/maya/` unittest under `mayapy`.

## Status of proposals

Every checker rule's existence, severity and wording is a PROPOSAL pending the lead's
ratification (doc 120, decision c). Export is not implemented: the package format is awaiting
lead ratification (doc 120). The tool never moves, renames, regroups or deletes artist nodes.

## Running tests

Core (Python 3.13, pytest; `tests/conftest.py` puts the package's parent dir on `sys.path`):

    C:\Python\Python313\python -m pytest -q -p no:cacheprovider <this dir>\tests\core

Maya adapter (unittest under mayapy):

    "C:\Program Files\Autodesk\Maya2026\bin\mayapy.exe" <this dir>\tests\maya\run_maya_tests.py
