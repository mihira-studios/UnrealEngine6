"""Rename the take files that lost their shot token, and every reference to them. cor ONLY.

THE BUG THIS REPAIRS (fixed 2026-10-13 in theatre_py utils/shot_layout_shape.py, animlib/save_animation.py,
animlib/import_camera_animation.py): the take filename was built from the first two '_'-fields of the lay
layer's name, so for a sequence with an underscore (sc_01) it came out
    takes/cam_01_establish/controller/controller_v001/sc_01_cam_01_establish_controller_v001.usda
instead of
    takes/cam_01_establish/controller/controller_v001/sc_01_sh001_cam_01_establish_controller_v001.usda
The {prefix}_vNNN folder is unaffected and stays; only the file is renamed.

RUN IT INSIDE THE EDITOR (UE console):
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/rename_misnamed_takes.py"                 <- dry run
    py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/rename_misnamed_takes.py" apply           <- does it
Optional words, any order:
    sc_01/sh001          limit to one shot (repeatable)
    noreflatten          do not re-flatten the shot clips (the clips do not name take files; see below)
    allow_stale_trail    also rename waypoint takes whose shot package keeps the old path in
                         UTheatreWaypointTake::AuthoredTakePaths (private, not reachable from Python - see below)
The default is ALWAYS a dry run that changes nothing.

WHAT IT TOUCHES PER FILE (apply):
  * the take file on disk (os.rename inside its own version folder; bytes unchanged, md5 checked)
  * every subLayerPaths entry, in any layer of the sequence, that resolves to the old file - rewritten in its
    own form (relative stays relative, absolute stays absolute), at the same index, with its layer offset kept
    (Sdf resets an entry's offset when the path is replaced - the offset is restored explicitly), then saved
  * the take object(s) in the shot package /Game/sequences/{seq}/{seq}_{shot}: through the C++ retarget (see
    below) when the build has it, else TakeFilePath via set_editor_property (EditAnywhere, not EditConst) - package saved
  * layer_registry: the lay layer is reload_pinned before the edit and after the save; the old take path is unpinned
  * the shot clip is re-flattened with stagelib.flatten_stage_for_clip (the same call save_animation makes)

WHAT IT REFUSES (per file - that file is left exactly as it is, the others proceed):
  * a reference it does not know how to rewrite (a reference/payload arc, an asset attribute, a .usdc hit,
    or more text mentions than sublayer entries)
  * the corrected name already exists next to the old one (conflict)
  * (older build only, no retarget_take_file) a waypoint take whose package still lists the old path in
    AuthoredTakePaths, unless allow_stale_trail
  * a layer it would edit that has unsaved in-memory edits
And globally: a path outside C:/projects/cor, any 'bb3' path, a project other than cor, a running theatre_py
that still has the PRE-FIX parser loaded (restart the editor), or an affected shot currently entered.
(The shot packages live in the cor UE project's Content, outside C:/projects/cor; they are written only through
the editor's asset API, and only when the editor's project is cor.)

C++ (UTheatreCameraTakeLibrary::RetargetTakeFile, bound as unreal.TheatreCameraTakeLibrary.retarget_take_file):
    for every package reference it rewrites TakeFilePath, UTheatreWaypointTake::AuthoredTakePaths and
    UTheatreAnimTake::LastImportedTakeFilePath, then saves the shot package; it refuses (nothing changed) on an
    entered shot or a recording in progress. When the function exists this script calls it INSTEAD of setting
    TakeFilePath from Python, and the waypoint takes are no longer blocked. On an older build (function absent)
    the previous behaviour stays: TakeFilePath is set from Python and a waypoint take whose package keeps the old
    path in AuthoredTakePaths is BLOCKED (or proceeds stale with allow_stale_trail).
    Order on apply: package retarget first, USD side second; if the USD side fails the retarget is undone
    (the same call with the paths swapped).
"""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Dict, Iterable, List, Optional, Sequence, Tuple

COR_ROOT = "C:/projects/cor"
SEQUENCES_ROOT = COR_ROOT + "/publish/sequences"
BACKUP_ROOT = COR_ROOT + "/_backup_rename_misnamed_takes"
COR_PROJECT_MARKER = "/theatreprojects/cor/"   # the editor's project dir must contain this (lowercased, '/')
SCAN_EXTS = (".usd", ".usda", ".usdc")
_VERSION_DIR = re.compile(r"^(?P<prefix>.+)_v(?P<num>\d+)$")

ParseLayout = Callable[[str], Tuple[Path, str, str]]


# ----------------------------------------------------------------------------------------------------------------
# path guards
# ----------------------------------------------------------------------------------------------------------------

def norm(path) -> str:
    """Comparison key for a filesystem path: case-folded, separator-normalised (Windows semantics)."""
    return os.path.normcase(os.path.normpath(str(path)))


def assert_under(path, root: str = COR_ROOT) -> str:
    """Refuse any path outside `root` and any path mentioning bb3. Returns the path unchanged."""
    p, r = norm(path), norm(root)
    if "bb3" in p.lower():
        raise RuntimeError(f"rename_misnamed_takes: refusing a bb3 path: {path}")
    if not (p == r or p.startswith(r.rstrip("\\/") + os.sep)):
        raise RuntimeError(f"rename_misnamed_takes: refusing {path} - it is outside {root}")
    return str(path)


# ----------------------------------------------------------------------------------------------------------------
# names (pure)
# ----------------------------------------------------------------------------------------------------------------

def expected_take_basename(seq: str, shot: str, prim: str, take_name: str) -> str:
    """The name save_animation / import_camera_animation now write: {seq}_{shot}_{prim}_{take}.usda."""
    return f"{seq}_{shot}_{prim}_{take_name}.usda"


def legacy_take_basename(lay_basename: str, prim: str, take_name: str) -> str:
    """The name the PRE-FIX writer produced: the lay filename's first two '_'-fields stood in for seq and shot.

    For sc_01_sh001_lay_v001.usda that is 'sc_01' (the shot token is lost); for sc01_sh001_lay_v001.usda it is
    'sc01_sh001' - identical to the expected name, which is why underscore-free sequences were never affected.
    """
    parts = lay_basename.split("_")
    return f"{parts[0]}_{parts[1]}_{prim}_{take_name}.usda"


def lay_layers(shot_dir: Path) -> List[Path]:
    """The shot's lay layers ({base}_lay_{ver}.usda, not _edits), oldest version first."""
    base = shot_dir / "lay" / "layout"
    if not base.is_dir():
        return []
    out = []
    for ver in sorted(p for p in base.iterdir() if p.is_dir()):
        out.extend(sorted(f for f in ver.glob("*_lay_*.usda") if not f.name.endswith("_edits.usda")))
    return out


# ----------------------------------------------------------------------------------------------------------------
# plan model
# ----------------------------------------------------------------------------------------------------------------

@dataclass
class SublayerRef:
    layer_path: str
    index: int
    old_entry: str
    new_entry: str


@dataclass
class PackageTakeRef:
    """A take object in the shot package whose TakeFilePath is the old file (filled in only inside the editor)."""
    array: str            # "camera_takes" | "actor_takes"
    index: int
    take_name: str
    prim_path: str
    is_active: bool
    take_class: str


@dataclass
class TakeRename:
    seq: str
    shot: str
    shot_dir: str
    lay_path: str
    prim: str
    take_name: str
    old_path: str
    new_path: str
    on_disk: str = "rename"                    # "rename" | "refs-only" (file already renamed, references left)
    sublayer_refs: List[SublayerRef] = field(default_factory=list)
    clip_hits: List[str] = field(default_factory=list)
    package_takes: List[PackageTakeRef] = field(default_factory=list)
    package_old_path_count: int = 0           # occurrences of the old absolute path in the .uasset bytes
    retarget_in_package: bool = False         # call the C++ retarget (the package names the old path anywhere)
    problems: List[str] = field(default_factory=list)   # any entry here = STOP for this file
    warnings: List[str] = field(default_factory=list)

    @property
    def key(self) -> str:
        return f"{self.seq}/{self.shot}"

    @property
    def blocked(self) -> bool:
        return bool(self.problems)


# ----------------------------------------------------------------------------------------------------------------
# discovery (pure: filesystem + pxr only)
# ----------------------------------------------------------------------------------------------------------------

def find_candidates(sequences_root: str, parse_layout: ParseLayout,
                    shot_filter: Optional[Iterable[str]] = None) -> Tuple[List[TakeRename], List[str]]:
    """Every take file whose name is the legacy (shot-token-less) form, plus every correctly-named take whose
    legacy name might still be referenced (a half-finished earlier run). Returns (candidates, notes).

    Only files inside takes/{prim}/{prefix}/{prefix}_vNNN/ are considered, and only .usda; a file there that is
    neither the expected nor the legacy name is reported in `notes` and left alone.
    """
    root = Path(sequences_root)
    wanted = {s.strip("/").replace("\\", "/") for s in shot_filter} if shot_filter else None
    out: List[TakeRename] = []
    notes: List[str] = []
    for seq_dir in sorted(p for p in root.iterdir() if p.is_dir()):
        for shot_dir in sorted(p for p in seq_dir.iterdir() if p.is_dir()):
            if wanted is not None and f"{seq_dir.name}/{shot_dir.name}" not in wanted:
                continue
            takes = shot_dir / "takes"
            lays = lay_layers(shot_dir)
            if not takes.is_dir():
                continue
            if not lays:
                notes.append(f"{seq_dir.name}/{shot_dir.name}: has takes/ but no lay layer - skipped")
                continue
            lay = lays[-1]
            shot_root, seq, shot = parse_layout(str(lay))
            if norm(shot_root) != norm(shot_dir):
                raise RuntimeError(f"parser disagrees with the directory tree for {lay}: shot root {shot_root}")
            for prim_dir in sorted(p for p in takes.iterdir() if p.is_dir()):
                for prefix_dir in sorted(p for p in prim_dir.iterdir() if p.is_dir()):
                    for ver_dir in sorted(p for p in prefix_dir.iterdir() if p.is_dir()):
                        m = _VERSION_DIR.match(ver_dir.name)
                        if not m or m.group("prefix") != prefix_dir.name:
                            continue
                        take_name = ver_dir.name
                        expected = expected_take_basename(seq, shot, prim_dir.name, take_name)
                        legacy = legacy_take_basename(lay.name, prim_dir.name, take_name)
                        if legacy == expected:
                            continue      # underscore-free sequence: never misnamed
                        old_p, new_p = ver_dir / legacy, ver_dir / expected
                        if old_p.exists():
                            item = TakeRename(seq, shot, str(shot_dir), str(lay), prim_dir.name, take_name,
                                              old_p.as_posix(), new_p.as_posix(), on_disk="rename")
                            if new_p.exists():
                                item.problems.append(f"CONFLICT: both {legacy} and {expected} exist")
                            out.append(item)
                        elif new_p.exists():
                            out.append(TakeRename(seq, shot, str(shot_dir), str(lay), prim_dir.name, take_name,
                                                  old_p.as_posix(), new_p.as_posix(), on_disk="refs-only"))
                        for f in ver_dir.glob("*.usda"):
                            if f.name not in (legacy, expected):
                                notes.append(f"unrecognised take file left alone: {f.as_posix()}")
    return out, notes


def scan_text_hits(files: Iterable[Path], needles: Sequence[str]) -> Dict[str, Dict[str, int]]:
    """{file: {needle: occurrence count}} for every file whose raw bytes contain a needle (UTF-8 or UTF-16LE)."""
    enc = {n: (n.encode("utf-8"), n.encode("utf-16-le")) for n in needles}
    hits: Dict[str, Dict[str, int]] = {}
    for f in files:
        try:
            data = Path(f).read_bytes()
        except OSError as exc:
            raise RuntimeError(f"cannot read {f}: {exc}") from exc
        for n, (b8, b16) in enc.items():
            c = data.count(b8) + data.count(b16)
            if c:
                hits.setdefault(Path(f).as_posix(), {})[n] = c
    return hits


def usd_files(seq_dir: Path) -> List[Path]:
    return sorted(p for p in seq_dir.rglob("*") if p.is_file() and p.suffix.lower() in SCAN_EXTS)


def swap_basename(entry: str, new_basename: str) -> str:
    """Replace the last path component of `entry`, keeping its directory part and separator style verbatim."""
    cut = max(entry.rfind("/"), entry.rfind("\\"))
    return entry[:cut + 1] + new_basename


def find_sublayer_refs(layer, old_abs: str, new_basename: str) -> List[SublayerRef]:
    """subLayerPaths entries of `layer` (an Sdf.Layer) that resolve to `old_abs`, in any spelling."""
    refs = []
    for i, entry in enumerate(list(layer.subLayerPaths)):
        if norm(layer.ComputeAbsolutePath(entry)) == norm(old_abs):
            refs.append(SublayerRef(layer.realPath or layer.identifier, i, entry, swap_basename(entry, new_basename)))
    return refs


def non_sublayer_dependency(layer, old_abs: str) -> bool:
    """True if `layer` depends on `old_abs` through anything other than a sublayer (reference/payload)."""
    subs = {norm(layer.ComputeAbsolutePath(e)) for e in layer.subLayerPaths}
    for dep in layer.GetCompositionAssetDependencies():
        a = norm(layer.ComputeAbsolutePath(dep))
        if a == norm(old_abs) and a not in subs:
            return True
    return False


def is_clip_layer(path: str, item: TakeRename) -> bool:
    return norm(Path(path).parent) == norm(Path(item.shot_dir) / "clip")


def resolve_references(items: List[TakeRename], sequences_root: str, open_layer: Callable[[str], object],
                       reflatten: bool) -> None:
    """Fill sublayer_refs / clip_hits / problems on every item by scanning every USD file of its sequence.

    A text hit is accepted only when it is fully explained: in a .usda layer, by subLayerPaths entries resolving
    to an old file of that name (as many entries as text occurrences); in a candidate's own clip, by the re-flatten.
    Anything else - a .usdc hit, a reference/payload arc, an asset attribute, an extra mention - is a problem: STOP
    every candidate with that name.

    The match is per BASENAME across all candidates of the sequence, not per candidate: the bug itself makes the
    same legacy name occur in several shots (sc_01_car_sedan_2_waypoint_v001.usda in sh001 AND sh002), and each
    shot's lay mentions only its own - which must count as explained, not as a stray mention of the other's.
    """
    by_seq: Dict[str, List[TakeRename]] = {}
    for it in items:
        by_seq.setdefault(it.seq, []).append(it)
    for seq, its in by_seq.items():
        by_name: Dict[str, List[TakeRename]] = {}
        for it in its:
            by_name.setdefault(Path(it.old_path).name, []).append(it)
        hits = scan_text_hits(usd_files(Path(sequences_root) / seq), sorted(by_name))
        for f, counts in sorted(hits.items()):
            for name, c in counts.items():
                group = by_name[name]
                if any(norm(f) == norm(it.old_path) for it in group):
                    continue
                clip_owners = [it for it in group if is_clip_layer(f, it)]
                if clip_owners:
                    for it in clip_owners:
                        it.clip_hits.append(f)
                        if not reflatten:
                            it.problems.append(f"clip {f} names the old file and noreflatten was given")
                    continue
                if not f.lower().endswith(".usda"):
                    for it in group:
                        it.problems.append(f"binary layer {f} mentions the old name {c}x - not rewritable here")
                    continue
                layer = open_layer(f)
                if layer is None:
                    for it in group:
                        it.problems.append(f"cannot open {f}")
                    continue
                explained = 0
                for it in group:
                    refs = find_sublayer_refs(layer, it.old_path, Path(it.new_path).name)
                    it.sublayer_refs.extend(refs)
                    explained += len(refs)
                    if non_sublayer_dependency(layer, it.old_path):
                        it.problems.append(f"{f} references the old file by a reference/payload arc - not handled")
                if c > explained:
                    for it in group:
                        it.problems.append(f"{f} mentions {name} {c}x but only {explained} sublayer entr"
                                           f"{'y resolves' if explained == 1 else 'ies resolve'} to a candidate "
                                           f"of that name - unexplained")


# ----------------------------------------------------------------------------------------------------------------
# USD-side apply (pure: filesystem + pxr only - unit tested)
# ----------------------------------------------------------------------------------------------------------------

def rewrite_sublayer_refs(layer, refs: Sequence[SublayerRef]) -> None:
    """Rewrite each entry in place. Sdf resets an entry's offset when its path is replaced, so it is restored."""
    for r in refs:
        current = list(layer.subLayerPaths)
        if r.index >= len(current) or current[r.index] != r.old_entry:
            raise RuntimeError(f"{layer.identifier}: entry {r.index} is {current[r.index:r.index + 1]}, "
                               f"expected {r.old_entry!r} - the layer changed since the plan")
        offset = layer.subLayerOffsets[r.index]
        layer.subLayerPaths[r.index] = r.new_entry
        layer.subLayerOffsets[r.index] = offset


def md5(path) -> str:
    h = hashlib.md5()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def apply_usd_side(items: Sequence[TakeRename], open_layer: Callable[[str], object],
                   root: str = COR_ROOT) -> Dict[str, str]:
    """Rename the files and rewrite+save every referencing layer, for items of ONE shot. All or nothing: on any
    failure the entries are rewritten back (and re-saved where a save already happened) and the renames undone.
    Returns {new_path: md5}. Items must not be blocked."""
    renamed: List[Tuple[str, str]] = []
    applied: List[Tuple[object, SublayerRef]] = []
    touched: Dict[str, object] = {}
    saved: List[object] = []
    digests = {}
    try:
        for it in items:
            if it.blocked:
                raise RuntimeError(f"refusing a blocked item: {it.problems}")
            if it.on_disk == "rename":
                assert_under(it.old_path, root)
                assert_under(it.new_path, root)
                before = md5(it.old_path)
                if os.path.exists(it.new_path):
                    raise RuntimeError(f"target already exists: {it.new_path}")
                os.rename(it.old_path, it.new_path)
                renamed.append((it.old_path, it.new_path))
                if md5(it.new_path) != before:
                    raise RuntimeError(f"md5 changed across the rename of {it.old_path}")
            digests[it.new_path] = md5(it.new_path)
            for r in it.sublayer_refs:
                assert_under(r.layer_path, root)
                layer = touched.get(norm(r.layer_path)) or open_layer(r.layer_path)
                touched[norm(r.layer_path)] = layer
                rewrite_sublayer_refs(layer, [r])
                applied.append((layer, r))
        for layer in touched.values():
            if not layer.Save():
                raise RuntimeError(f"Save() failed for {layer.identifier}")
            saved.append(layer)
    except Exception:
        for layer, r in reversed(applied):
            rewrite_sublayer_refs(layer, [SublayerRef(r.layer_path, r.index, r.new_entry, r.old_entry)])
        for layer in saved:
            layer.Save()
        for old, new in reversed(renamed):
            if os.path.exists(new) and not os.path.exists(old):
                os.rename(new, old)
        raise
    return digests


def verify_usd_side(it: TakeRename, open_layer: Callable[[str], object],
                    leftover: Optional[Dict[str, Dict[str, int]]] = None) -> List[str]:
    """Post-conditions for one item. Returns failures (empty = verified). `leftover` is a precomputed
    scan_text_hits over the sequence for the old names (one pass for a whole shot); None = scan here."""
    from pxr import Usd
    bad = []
    if os.path.exists(it.old_path):
        bad.append(f"old file still exists: {it.old_path}")
    if not os.path.exists(it.new_path):
        bad.append(f"new file missing: {it.new_path}")
    elif open_layer(it.new_path) is None:
        bad.append(f"new file does not open: {it.new_path}")
    for r in it.sublayer_refs:
        layer = open_layer(r.layer_path)
        entries = list(layer.subLayerPaths)
        if r.index >= len(entries) or entries[r.index] != r.new_entry:
            bad.append(f"{r.layer_path}[{r.index}] is not {r.new_entry!r}")
        if any(norm(layer.ComputeAbsolutePath(e)) == norm(it.old_path) for e in entries):
            bad.append(f"{r.layer_path} still sublayers the old file")
        stage = Usd.Stage.Open(r.layer_path, Usd.Stage.LoadNone)
        ids = {norm(lyr.realPath) for lyr in stage.GetLayerStack(False) if lyr.realPath}
        if norm(it.new_path) not in ids:
            bad.append(f"{r.layer_path}: composed layer stack does not contain the new file")
    name = Path(it.old_path).name
    if leftover is None:
        leftover = scan_text_hits(usd_files(Path(it.shot_dir).parent), [name])
    shot_key = norm(it.shot_dir) + os.sep
    for f, counts in leftover.items():
        if not counts.get(name):
            continue
        # Another shot's lay naming ITS OWN file of the same legacy name is not a leftover of this one.
        if norm(f).startswith(shot_key) or not f.lower().endswith(".usda"):
            bad.append(f"old name still mentioned in {f}")
            continue
        layer = open_layer(f)
        if layer is None or any(norm(layer.ComputeAbsolutePath(d)) == norm(it.old_path)
                                for d in layer.GetCompositionAssetDependencies()):
            bad.append(f"{f} still resolves to the old file")
    return bad


# ----------------------------------------------------------------------------------------------------------------
# report
# ----------------------------------------------------------------------------------------------------------------

def format_plan(items: Sequence[TakeRename], notes: Sequence[str]) -> str:
    lines = []
    for it in items:
        state = "BLOCKED" if it.blocked else ("READY" if it.on_disk == "rename" else "READY (refs only)")
        lines.append(f"[{state}] {it.key}  {it.prim}/{it.take_name}")
        lines.append(f"    file : {Path(it.old_path).name}  ->  {Path(it.new_path).name}"
                     + ("" if it.on_disk == "rename" else "   (already renamed on disk)"))
        for r in it.sublayer_refs:
            lines.append(f"    layer: {Path(r.layer_path).name} subLayerPaths[{r.index}]  {r.old_entry}  ->  {r.new_entry}")
        for c in it.clip_hits:
            lines.append(f"    clip : {Path(c).name} names it -> fixed by the re-flatten")
        for p in it.package_takes:
            lines.append(f"    pkg  : {p.array}[{p.index}] {p.take_class} '{p.take_name}' {p.prim_path} "
                         f"active={p.is_active}  TakeFilePath -> new path")
        if it.package_old_path_count:
            lines.append(f"    pkg  : old absolute path occurs {it.package_old_path_count}x in the .uasset bytes"
                         + ("  -> TheatreCameraTakeLibrary.retarget_take_file" if it.retarget_in_package else ""))
        if not (it.sublayer_refs or it.clip_hits or it.package_takes):
            lines.append("    refs : none (unreferenced file - disk rename only)")
        for w in it.warnings:
            lines.append(f"    NOTE : {w}")
        for p in it.problems:
            lines.append(f"    STOP : {p}")
    for n in notes:
        lines.append(f"[note] {n}")
    return "\n".join(lines)


# ----------------------------------------------------------------------------------------------------------------
# editor side
# ----------------------------------------------------------------------------------------------------------------

def _theatre_py():
    """The SAME module objects the dispatcher uses (layer_registry's pins are module-global)."""
    api = os.environ.get("THEATRE_PY_API")
    if not api:
        raise RuntimeError("THEATRE_PY_API is not set - launch the editor the normal way")
    if api not in sys.path:
        sys.path.append(api)
    from theatre_py.python.utils import shot_layout_shape, layer_registry
    from theatre_py.python.stagelib.flatten_stage_for_clip import flatten_stage_for_clip
    return shot_layout_shape, layer_registry, flatten_stage_for_clip


_PROBE = "C:/probe/sequences/sc_02/sh001/lay/layout/v001/sc_02_sh001_lay_v001.usda"


def _require_fixed_parser(shot_layout_shape) -> None:
    """A long-running editor may still hold the pre-fix modules; then this script AND every new take would use the
    old parse. Probe every loaded copy of _layout_path_parts."""
    mods = [shot_layout_shape] + [sys.modules[m] for m in (
        "theatre_py.python.animlib.save_animation",
        "theatre_py.python.animlib.import_camera_animation",
        "theatre_py.python.animlib._validate_camera_anim_source",
        "theatre_py.python.animlib.create_camera_anim_take") if m in sys.modules]
    for mod in mods:
        fn = getattr(mod, "_layout_path_parts", None)
        if fn is None:
            continue
        _, seq, shot = fn(_PROBE)
        if (seq, shot) != ("sc_02", "sh001"):
            raise RuntimeError(f"{mod.__name__} still has the PRE-FIX parser loaded (got {seq!r}, {shot!r}). "
                               f"Restart the editor, then run this again. Nothing was done.")


_COR_CONTENT_DIR = "C:/deployments/packages/TheatreProjects/cor/Content"


def _require_cor_project(unreal) -> str:
    # 2026-10-14: Theatre.exe's project dir is the PROGRAM (Engine/Source/Programs/TheatreEditor/), not the cor project - the
    # cor shot packages are mounted at /Game from C:/deployments/packages/TheatreProjects/cor/Content (the log's SAVEPACKAGE
    # lines). So check that mount instead: the cor shot packages must exist under /Game and on disk under that folder.
    probe = "/Game/sequences/sc_02/sc_02_sh001"
    disk = os.path.join(_COR_CONTENT_DIR, "sequences", "sc_02", "sc_02_sh001.uasset")
    if not os.path.isfile(disk):
        raise RuntimeError(f"cor shot packages not found at {_COR_CONTENT_DIR}. Nothing was done.")
    if not unreal.EditorAssetLibrary.does_asset_exist(probe):
        raise RuntimeError(f"the editor has not mounted the cor project at /Game ({probe} missing) - open cor first. "
                           f"Nothing was done.")
    if "bb3" in _COR_CONTENT_DIR.lower():
        raise RuntimeError("refusing: bb3 is off-limits. Nothing was done.")
    return _COR_CONTENT_DIR + "/"   # callers append "sequences/..." directly


def _require_shots_not_entered(items: Sequence[TakeRename]) -> None:
    from theatre_py.python.utils import ue_bridge
    affected = {norm(it.shot_dir) for it in items}
    live = []
    try:
        live.append(ue_bridge.get_current_shot_context()["layout_layer_path"])
    except RuntimeError:
        pass   # no shot entered
    try:
        actor = ue_bridge.find_stage_actor()
        if actor:
            live.append(ue_bridge.get_stage_actor_root_layer_real_path(actor))
    except Exception as exc:  # noqa: BLE001 - only an extra guard; the entered-shot check above is the main one
        print(f"[rename_misnamed_takes] note: could not read the stage actor root ({exc})")
    for p in live:
        if p and any(norm(p).startswith(a + os.sep) for a in affected):
            raise RuntimeError(f"an affected shot is live in the editor ({p}). Leave the shot (go to the scene view "
                               f"of another sequence) and run this again. Nothing was done.")


def _can_retarget(unreal) -> bool:
    """True on a build that has UTheatreCameraTakeLibrary::RetargetTakeFile."""
    lib = getattr(unreal, "TheatreCameraTakeLibrary", None)
    return lib is not None and hasattr(lib, "retarget_take_file")


def retarget_take_file(unreal, package: str, old_path: str, new_path: str) -> Tuple[bool, str]:
    """Call the C++ retarget. Returns (changed, message). FString return + bool out-param reaches Python as
    (message, changed); a bare string (binding difference) is judged by its prefix."""
    ret = unreal.TheatreCameraTakeLibrary.retarget_take_file(package, old_path, new_path)
    if isinstance(ret, tuple) and len(ret) == 2:
        return bool(ret[1]), str(ret[0] or "")
    if isinstance(ret, str):
        return not ret.startswith(("refused: ", "error: ", "no take in")), ret
    raise RuntimeError(f"retarget_take_file: unexpected UE return shape {ret!r}")


def _shot_asset(unreal, seq: str, shot: str):
    pkg = f"/Game/sequences/{seq}/{seq}_{shot}"
    if not unreal.EditorAssetLibrary.does_asset_exist(pkg):
        return pkg, None
    return pkg, unreal.EditorAssetLibrary.load_asset(pkg)


def _attach_package_refs(unreal, items: List[TakeRename], content_dir: str, allow_stale_trail: bool) -> None:
    can_retarget = _can_retarget(unreal)
    for it in items:
        pkg, shot = _shot_asset(unreal, it.seq, it.shot)
        uasset = f"{content_dir}sequences/{it.seq}/{it.seq}_{it.shot}.uasset"
        if os.path.exists(uasset):
            it.package_old_path_count = sum(scan_text_hits([Path(uasset)], [it.old_path]).get(
                Path(uasset).as_posix(), {}).values())
        if shot is None:
            if it.package_old_path_count:
                it.problems.append(f"{pkg} names the file but could not be loaded")
            continue
        for array in ("camera_takes", "actor_takes"):
            for i, take in enumerate(shot.get_editor_property(array) or []):
                if take is None:
                    continue
                path = str(take.get_editor_property("take_file_path") or "")
                if path and norm(path) == norm(it.old_path):
                    it.package_takes.append(PackageTakeRef(
                        array, i, str(take.get_editor_property("name")),
                        str(take.get_editor_property("parent_prim_path")),
                        bool(take.get_editor_property("is_take_active")), take.get_class().get_name()))
        it.retarget_in_package = can_retarget and bool(it.package_takes or it.package_old_path_count)
        if it.sublayer_refs and not it.package_takes:
            it.warnings.append(f"sublayered in the lay layer but NO take object in {pkg} names it - it plays but is "
                               f"invisible in the timeline (pre-existing; this script does not change that)")
        extra = it.package_old_path_count - len(it.package_takes)
        if extra > 0 and it.retarget_in_package:
            it.warnings.append(f"the .uasset keeps the old path {extra}x beyond TakeFilePath (waypoint "
                               f"AuthoredTakePaths / anim LastImportedTakeFilePath) - cleared by the C++ retarget")
        elif extra > 0:
            is_waypoint = any(p.take_class == "TheatreWaypointTake" for p in it.package_takes)
            msg = (f"the .uasset keeps the old path {extra}x beyond TakeFilePath - for a waypoint take that is "
                   f"UTheatreWaypointTake::AuthoredTakePaths (UPROPERTY(), private: Python can neither read nor "
                   f"write it). Left stale it is harmless - its next eviction asks remove_camera_take_sublayer "
                   f"for a path no layer lists, which returns False - but the old path stays in the package")
            if is_waypoint and allow_stale_trail:
                it.warnings.append(msg + " (allow_stale_trail given: proceeding)")
            else:
                it.problems.append(msg + ". This build has no TheatreCameraTakeLibrary.retarget_take_file "
                                   "(rebuild Theatre) - or give the allow_stale_trail word")


def _open_layer(path: str):
    from pxr import Sdf
    return Sdf.Layer.FindOrOpen(path)


def _require_clean(items: Sequence[TakeRename]) -> None:
    """Per-file: a layer this file's apply would write, or the re-flatten would read, must not hold unsaved
    in-memory edits (the flatten composes in-memory layers, so unsaved edits would be baked into the clip)."""
    from pxr import Sdf
    for it in items:
        lay = Path(it.lay_path)
        edits = lay.with_name(lay.stem + "_edits.usda")
        for p in {r.layer_path for r in it.sublayer_refs} | {it.old_path, it.lay_path, str(edits)}:
            live = Sdf.Layer.Find(p)
            if live is not None and live.dirty:
                it.problems.append(f"{Path(p).name} has UNSAVED edits in this editor session - save or discard "
                                   f"them first")


def _backup(paths: Iterable[str], stamp: str) -> str:
    dest_root = Path(BACKUP_ROOT) / stamp
    for p in paths:
        if not p or not os.path.exists(p):
            continue
        src = Path(p)
        rel = src.as_posix().replace(":", "")
        dest = dest_root / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dest)
    return dest_root.as_posix()


def _apply_shot(unreal, mods, shot_items: List[TakeRename], content_dir: str, reflatten: bool, stamp: str) -> bool:
    shot_layout_shape, layer_registry, flatten_stage_for_clip = mods
    it0 = shot_items[0]
    lay = it0.lay_path
    clip = (Path(it0.shot_dir) / "clip" / f"{it0.seq}_{it0.shot}_clip.usda").as_posix()
    uasset = f"{content_dir}sequences/{it0.seq}/{it0.seq}_{it0.shot}.uasset"
    layer_paths = sorted({r.layer_path for it in shot_items for r in it.sublayer_refs})
    print(f"\n=== APPLY {it0.key}: {len(shot_items)} file(s)")
    print(f"    backup -> {_backup(layer_paths + [clip, uasset], stamp)}")
    before = {p: md5(p) for p in layer_paths + [clip, uasset] if os.path.exists(p)}

    for p in layer_paths:
        if layer_registry.is_pinned(p):
            layer_registry.reload_pinned(p)   # clean (checked) -> only makes memory == disk before the edit

    # Package edits first, so a USD failure can put them back before any layer is saved.
    pkg, shot = _shot_asset(unreal, it0.seq, it0.shot)
    retargeted: List[TakeRename] = []     # C++ path: already retargeted AND saved by the call
    reverted = []                         # legacy path: (take, old_path), in memory only
    cpp_items = [it for it in shot_items if it.retarget_in_package]
    legacy_items = [it for it in shot_items if not it.retarget_in_package and it.package_takes]
    try:
        for it in cpp_items:
            changed, message = retarget_take_file(unreal, pkg, it.old_path, it.new_path)
            print(f"    pkg  : {message}")
            if not changed:
                raise RuntimeError(f"retarget_take_file did not retarget {Path(it.old_path).name}: {message}")
            retargeted.append(it)
        if legacy_items:
            shot.modify()
            for it in legacy_items:
                for ref in it.package_takes:
                    take = shot.get_editor_property(ref.array)[ref.index]
                    take.modify()
                    reverted.append((take, it.old_path))
                    take.set_editor_property("take_file_path", it.new_path)
        digests = apply_usd_side(shot_items, _open_layer, COR_ROOT)
    except Exception:
        for take, old in reverted:
            take.set_editor_property("take_file_path", old)
        for it in reversed(retargeted):
            undone, message = retarget_take_file(unreal, pkg, it.new_path, it.old_path)
            print(f"    pkg  : UNDO {'ok' if undone else 'FAILED'}: {message}")
        raise
    if reverted:
        if not unreal.EditorAssetLibrary.save_loaded_asset(shot, False):
            raise RuntimeError(f"USD side DONE but saving {pkg} FAILED - the takes in memory hold the new path; "
                               f"save the package by hand (File > Save All) before doing anything else")

    for it in shot_items:
        layer_registry.unpin(it.old_path)
    for p in layer_paths:
        if layer_registry.is_pinned(p):
            layer_registry.reload_pinned(p)

    if reflatten:
        flatten_stage_for_clip(lay)

    ok = True
    leftover = scan_text_hits(usd_files(Path(it0.shot_dir).parent), [Path(it.old_path).name for it in shot_items])
    for it in shot_items:
        bad = verify_usd_side(it, _open_layer, leftover)
        if shot is not None:
            for ref in it.package_takes:
                take = shot.get_editor_property(ref.array)[ref.index]
                if norm(take.get_editor_property("take_file_path")) != norm(it.new_path):
                    bad.append(f"{pkg} {ref.array}[{ref.index}] TakeFilePath is not the new path")
                if bool(take.get_editor_property("is_take_active")) != ref.is_active:
                    bad.append(f"{pkg} {ref.array}[{ref.index}] active state changed")
                if str(take.get_editor_property("name")) != ref.take_name:
                    bad.append(f"{pkg} {ref.array}[{ref.index}] is no longer take '{ref.take_name}'")
        if os.path.exists(uasset):
            left = sum(scan_text_hits([Path(uasset)], [it.old_path]).get(Path(uasset).as_posix(), {}).values())
            allowed = 0 if it.retarget_in_package else it.package_old_path_count - len(it.package_takes)
            if left > allowed:
                bad.append(f"{Path(uasset).name} still holds the old path {left}x (expected {allowed})")
            elif left:
                print(f"    residual (known, allow_stale_trail): old path {left}x in {Path(uasset).name}")
        print(f"    {'VERIFIED' if not bad else 'FAILED  '} {Path(it.new_path).name}  md5 {digests[it.new_path]}")
        for b in bad:
            print(f"        x {b}")
        ok = ok and not bad
    for p, h in before.items():
        print(f"    md5 {Path(p).name}: {h} -> {md5(p) if os.path.exists(p) else 'MISSING'}")
    return ok


def main(argv: Sequence[str]) -> None:
    words = [a for a in argv[1:]]
    do_apply = "apply" in words
    reflatten = "noreflatten" not in words
    allow_stale_trail = "allow_stale_trail" in words
    shot_filter = [w for w in words if "/" in w] or None
    unknown = [w for w in words if w not in ("apply", "noreflatten", "allow_stale_trail") and "/" not in w]
    if unknown:
        raise RuntimeError(f"unknown word(s) {unknown}. Nothing was done.")

    import unreal
    assert_under(SEQUENCES_ROOT)
    content_dir = _require_cor_project(unreal)
    mods = _theatre_py()
    _require_fixed_parser(mods[0])

    # Resolve over EVERY shot, filter afterwards: the same legacy name exists in several shots, and a mention by a
    # shot outside the filter is explained only if that shot's candidate is part of the resolution.
    items, notes = find_candidates(SEQUENCES_ROOT, mods[0]._layout_path_parts)
    for it in items:
        for p in (it.old_path, it.new_path, it.lay_path, it.shot_dir):
            assert_under(p)
    resolve_references(items, SEQUENCES_ROOT, _open_layer, reflatten)
    if shot_filter:
        wanted = {s.strip("/").replace("\\", "/") for s in shot_filter}
        items = [it for it in items if it.key in wanted]
    _attach_package_refs(unreal, items, content_dir, allow_stale_trail)
    _require_clean(items)
    # A file that is already renamed and has no reference left is done; listing it would make re-runs noisy.
    items = [it for it in items if it.on_disk == "rename" or it.sublayer_refs or it.clip_hits or it.package_takes
             or it.problems]

    mode = "APPLY" if do_apply else "DRY RUN (nothing will be changed)"
    print(f"\n[rename_misnamed_takes] {mode} - {len(items)} file(s), "
          f"{sum(not it.blocked for it in items)} ready, {sum(it.blocked for it in items)} blocked; "
          f"reflatten={'yes' if reflatten else 'no'}")
    print(format_plan(items, notes))
    if not items:
        print("[rename_misnamed_takes] nothing to do.")
        return
    if not do_apply:
        print("\n[rename_misnamed_takes] dry run only. Add the word 'apply' to do it.")
        return

    ready = [it for it in items if not it.blocked]
    _require_shots_not_entered(ready)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    by_shot: Dict[str, List[TakeRename]] = {}
    for it in ready:
        by_shot.setdefault(it.key, []).append(it)
    results = {}
    for key, shot_items in sorted(by_shot.items()):
        try:
            results[key] = _apply_shot(unreal, mods, shot_items, content_dir, reflatten, stamp)
        except Exception as exc:  # noqa: BLE001 - report per shot and keep going with the next one
            print(f"    !!! {key} FAILED and was rolled back where possible: {exc}")
            results[key] = False
    print("\n[rename_misnamed_takes] summary: " + ", ".join(f"{k}={'ok' if v else 'FAILED'}" for k, v in results.items()))
    blocked = [it for it in items if it.blocked]
    if blocked:
        print(f"[rename_misnamed_takes] {len(blocked)} file(s) left untouched (BLOCKED above).")


if __name__ == "__main__":
    main(sys.argv)
