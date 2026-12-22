# Step 1 of 6 - stage the Lyra source clips so the editor can load them (doc 108 stream A).
#   UE console:  py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_01_stage_lyra_source.py"
#
# Lyra's clips reference Lyra's own skeleton by package path (/Game/Characters/Heroes/Mannequin/Meshes/SK_Mannequin), so the files
# only load when they sit at that SAME path inside a project's Content. This copies the 88 needed .uasset files from
# C:/Unreal Projects/LyraStarterGame/Content to <this project>/Content/Characters/Heroes/Mannequin/... (same relative paths;
# nothing renamed, nothing edited, Lyra itself untouched), then rescans the asset registry. Nothing under TheatreLocomotion is
# written. lyra_06_cleanup_stage.py deletes the staged copy at the end.
#
# What is copied: 37 clips (32 + the 5 _Additive twins), 3 aim offsets + their 45 pose sequences, SK_Mannequin (the skeleton),
# SKM_Manny (the retarget source mesh), PA_Mannequin (its physics asset). NO Lyra ABPs, BPs, montages, materials, textures.
# Idempotent: identical files are skipped; a DIFFERENT file already at a destination path stops the script before anything is copied.
import hashlib
import os
import re
import shutil
import sys

sys.path.insert(0, "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra")
import importlib  # noqa: E402

import lyra_lib as L  # noqa: E402

importlib.reload(L)
import unreal  # noqa: E402

SIBLINGS = (".uexp", ".ubulk", ".uptnl", ".umap")  # Lyra's uassets are self-contained today (checked); copy siblings if that ever changes
# A dependency of a staged file that we deliberately do NOT stage (loads with a warning, or is stripped by step 3).
EXPECTED_UNSTAGED = (
    "/Game/Characters/Heroes/Mannequin/Animations/AnimModifiers/FootFXAnimModifier",  # BP anim modifier on 5 idles, stripped in step 3
)


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main(run):
    content = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()).replace("\\", "/").rstrip("/")
    run.log("project Content = " + content)
    if os.path.normcase(os.path.abspath(content)) == os.path.normcase(os.path.abspath(L.LYRA_CONTENT)):
        run.fail("the editor is running the Lyra project itself - nothing to stage")
        return
    if not os.path.isdir(content):
        run.fail("project Content dir does not exist: %s. Run this in an editor started WITH a project (-Project=...)" % content)
        return

    files = L.stage_files()
    missing = [src for _rel, src in files if not os.path.exists(src)]
    if missing:
        run.fail("%d Lyra source file(s) missing, first: %s" % (len(missing), missing[0]))
        return

    # pass 1: look for conflicts BEFORE copying anything (a half-staged tree is worse than none)
    todo, same = [], 0
    for rel, src in files:
        dst = content + "/" + rel
        if os.path.exists(dst):
            if os.path.getsize(dst) == os.path.getsize(src) and md5(dst) == md5(src):
                same += 1
            else:
                run.fail("a DIFFERENT file is already at %s - not Lyra's copy; refusing to overwrite (move it away, or run step 6)" % dst)
        else:
            todo.append((rel, src, dst))
    if run.fails:
        return
    run.log("%d file(s) already staged identically, %d to copy" % (same, len(todo)))

    # pass 2: copy (+ any siblings)
    copied = 0
    for rel, src, dst in todo:
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)
        copied += 1
        stem_src, stem_dst = os.path.splitext(src)[0], os.path.splitext(dst)[0]
        for ext in SIBLINGS:
            if os.path.exists(stem_src + ext):
                shutil.copy2(stem_src + ext, stem_dst + ext)
                run.log("copied sibling " + os.path.basename(stem_src + ext))
    run.log("copied %d file(s)" % copied)

    # completeness: every /Game package a staged file names must be staged too (or be on the expected-unstaged list)
    staged_pkgs = {"/Game/" + rel[: -len(".uasset")] for rel, _src in files}
    unstaged = {}
    for rel, _src in files:
        with open(content + "/" + rel, "rb") as fh:
            blob = fh.read()
        for m in re.finditer(rb"/Game/[A-Za-z0-9_/\-]+", blob):
            pkg = m.group(0).decode()
            if pkg not in staged_pkgs and not pkg.startswith(L.DRIFT_SCRATCH):
                unstaged.setdefault(pkg, rel)
    unexpected = {p: r for p, r in unstaged.items() if p not in EXPECTED_UNSTAGED and not _is_object_path_of_staged(p, staged_pkgs)}
    for p, r in sorted(unexpected.items()):
        msg = "staged file %s names %s, which is NOT staged (the load will log a missing-import warning)" % (r, p)
        if "/Animations/" in r:
            run.warn(msg)  # a clip / aim offset needing something we did not stage = a hole in the file list
        else:
            run.log("info: " + msg)  # mesh / skeleton -> materials, post-process ABP, LOD settings: expected and harmless here
    for p in EXPECTED_UNSTAGED:
        if p in unstaged:
            run.log("expected unstaged dependency: " + p + " (BP anim modifier; step 3 strips it from the results)")

    # the editor has to see the new files
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    ar.scan_paths_synchronous([L.LYRA_MANNEQUIN], True)
    skel = L.load(L.LYRA_SRC_SKELETON)
    mesh = L.load(L.LYRA_SRC_MESH)
    clip = L.load(L.source_object("MM_Rifle_Fire"))
    ao = L.load(L.source_object("AO_MM_Rifle_Idle_Hipfire"))
    for what, obj in (("SK_Mannequin", skel), ("SKM_Manny", mesh), ("MM_Rifle_Fire", clip), ("AO_MM_Rifle_Idle_Hipfire", ao)):
        if obj is None:
            run.fail("staged %s does not load - see the Output Log for the linker error" % what)
    if run.fails:
        return
    clip_skel = L.skeleton_of(clip)
    if clip_skel is None or clip_skel.get_path_name() != skel.get_path_name():
        run.fail("MM_Rifle_Fire's skeleton is %s, expected the staged %s" % (clip_skel.get_path_name(), skel.get_path_name()))
    mesh_skel = L.skeleton_of(mesh)
    if mesh_skel is None or mesh_skel.get_path_name() != skel.get_path_name():
        run.fail("staged SKM_Manny uses skeleton %s, not the staged SK_Mannequin" % (mesh_skel.get_path_name() if mesh_skel else None))
    run.log("loaded: skeleton, mesh, MM_Rifle_Fire (additive type %s), aim offset OK" % clip.get_editor_property("additive_anim_type"))
    n_assets = len(ar.get_assets_by_path(L.LYRA_MANNEQUIN, recursive=True))
    run.log("asset registry sees %d assets under %s (expect 88)" % (n_assets, L.LYRA_MANNEQUIN))
    if n_assets < len(files):
        run.fail("asset registry sees only %d of %d staged assets - rescan / restart the editor and re-run (it skips what is copied)" % (n_assets, len(files)))


def _is_object_path_of_staged(pkg, staged):
    """'/Game/x/Y.Y' style names appear in the name table as well as the bare package name."""
    return pkg.split(".")[0] in staged


L.guarded("lyra_01_stage_lyra_source", main)
