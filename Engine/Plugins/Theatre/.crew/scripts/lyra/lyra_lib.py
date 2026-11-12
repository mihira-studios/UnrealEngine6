# Shared constants + helpers for the Lyra rifle content scripts (lyra_0N_*.py), doc 108 stream A. Not run on its own.
# Written 2026-11-06 WITHOUT an editor to test in: every unreal.* name was checked against the engine source (IKRig, IKRigEditor,
# AnimationBlueprintLibrary) but nothing was executed. Each script prints "=== <name>: PASS|FAIL" as its last line.
import glob
import os
import sys
import traceback

try:
    import unreal
except ImportError:  # lets the pure helpers be imported/linted outside the editor
    unreal = None

# ---------------------------------------------------------------- where things are
LYRA_CONTENT = "C:/Unreal Projects/LyraStarterGame/Content"
# 2026-11-06: the lead Migrates Lyra's mannequin content straight into TheatreLocomotion's Content folder. This engine's (new)
# migration remaps /Game -> /TheatreLocomotion and rewrites references (AssetTools.cpp GetMountPointRootPath /
# PackageMigrationContext GetNewPackageNameForMigration), so the UE5 originals live here; step 1 (staging) is skipped.
LYRA_MANNEQUIN = "/TheatreLocomotion/Characters/Heroes/Mannequin"
LYRA_SRC_MESH = LYRA_MANNEQUIN + "/Meshes/SKM_Manny.SKM_Manny"
LYRA_SRC_SKELETON = LYRA_MANNEQUIN + "/Meshes/SK_Mannequin.SK_Mannequin"

TL = "/TheatreLocomotion/Characters"
UEFN_MESH = TL + "/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin.SKM_UEFN_Mannequin"
UE5_THEATRE_MESH = TL + "/UE5_Mannequins/Meshes/SKM_Manny.SKM_Manny"
IK_UE5 = TL + "/UE5_Mannequins/Rigs/IK_UE5_Mannequin_Retarget.IK_UE5_Mannequin_Retarget"
IK_UEFN = TL + "/UEFN_Mannequin/Rigs/IK_UEFN_Mannequin.IK_UEFN_Mannequin"
RTG_OLD_DIR = TL + "/UE5_Mannequins/Rigs"
RTG_OLD = RTG_OLD_DIR + "/RTG_UEFN_to_UE5_Mannequin.RTG_UEFN_to_UE5_Mannequin"  # UEFN (source) -> UE5 (target): the live direction
RTG_NEW_NAME = "RTG_UE5_to_UEFN_Mannequin"
RTG_NEW = RTG_OLD_DIR + "/" + RTG_NEW_NAME + "." + RTG_NEW_NAME
DEST = TL + "/UEFN_Mannequin/Animations/Lyra"  # flat folder, names unchanged (lead's brief)
DRIFT_SCRATCH = "/TheatreLocomotion/_TheatreLyraDrift"  # round-trip copies; removed by lyra_06 (no project /Game needed)

# ---------------------------------------------------------------- the clip list (doc 108 section 1), names exactly as in Lyra
ACTIONS = [
    "MM_Rifle_Fire", "MM_Rifle_Reload", "MM_Rifle_DryFire", "MM_Rifle_Equip", "MM_Rifle_GrenadeToss", "MM_Rifle_Melee",
]
# The _Additive twins exist for these five only (Fire is itself additive). OFF by default - see README "Why no _Additive twins".
ADDITIVE_TWINS = [n + "_Additive" for n in ACTIONS if n != "MM_Rifle_Fire"]
HITREACTS = [
    "MM_HitReact_Back_Lgt_01", "MM_HitReact_Back_Med_01", "MM_HitReact_Front_Hvy_01", "MM_HitReact_Front_Lgt_01",
    "MM_HitReact_Front_Lgt_02", "MM_HitReact_Front_Lgt_03", "MM_HitReact_Front_Lgt_04", "MM_HitReact_Front_Med_01",
    "MM_HitReact_Front_Med_02", "MM_HitReact_Left_Lgt_01", "MM_HitReact_Left_Med_01", "MM_HitReact_Right_Lgt_01",
    "MM_HitReact_Right_Med_01",
]
DEATHS = ["MM_Death_Back_01", "MM_Death_Front_01", "MM_Death_Front_02", "MM_Death_Front_03", "MM_Death_Left_01", "MM_Death_Right_01"]
RIFLE_LOCO = [
    "MM_Rifle_Idle_Hipfire", "MM_Rifle_Idle_ADS", "MM_Rifle_IdleBreak_Fidget", "MM_Rifle_IdleBreak_Scan",
    "MM_Rifle_Hipfire_OverridePose", "MM_Rifle_Crouch_Idle", "MM_Rifle_Crouch_OverridePose",
]
# 2026-11-06 lead: "build for all three weapon types" - pistol + shotgun added. Shotgun has no aim offset of its own in Lyra
# (its anim layers reuse the rifle's); pistol has only an ADS aim offset.
PISTOL_ACTIONS = ["MM_Pistol_Fire", "MM_Pistol_Reload", "MM_Pistol_DryFire", "MM_Pistol_Equip", "MM_Pistol_Melee"]
SHOTGUN_ACTIONS = ["MM_Shotgun_Fire", "MM_Shotgun_Reload", "MM_Shotgun_Melee"]
PISTOL_LOCO = ["MM_Pistol_Idle_Hipfire", "MM_Pistol_Idle_ADS", "MM_Pistol_IdleBreak_Scan", "MM_Pistol_Crouch_Idle",
               "MM_Pistol_Crouch_OverridePose"]
SHOTGUN_LOCO = ["MM_Shotgun_Idle_Hipfire", "MM_Shotgun_Idle_ADS"]
AIM_OFFSETS = ["AO_MM_Rifle_Idle_Hipfire", "AO_MM_Rifle_Idle_ADS", "AO_MM_Rifle_Crouch_Idle", "AO_MM_Pistol_Idle_ADS"]
# each aim offset's 15 pose sequences are <AO name minus "AO_">_AO_<CC|CD|CU|LBC|LBD|LBU|LC|LD|LU|RBC|RBD|RBU|RC|RD|RU>
AO_POSE_SUFFIXES = ["CC", "CD", "CU", "LBC", "LBD", "LBU", "LC", "LD", "LU", "RBC", "RBD", "RBU", "RC", "RD", "RU"]

DRIFT_CLIPS = ["MM_Rifle_Fire", "MM_Rifle_Idle_Hipfire"]  # doc 108 risk 1; `all` on the command line checks every non-AO clip


def ao_pose_names():
    """The pose sequences each aim offset samples. Read from the (migrated) source aim offsets when they load - the pistol AO's
    sample set is not the rifle's 15 - else the rifle naming rule."""
    out = []
    for ao in AIM_OFFSETS:
        try:
            src = load(source_object(ao))
            got = [smp.get_editor_property("animation").get_name() for smp in src.get_editor_property("sample_data")
                   if smp.get_editor_property("animation")] if src is not None else []
        except Exception:  # noqa: BLE001
            got = []
        if got:
            out.extend(got)
            continue
        base = ao[3:]  # drop "AO_"
        out.extend("%s_AO_%s" % (base, s) for s in AO_POSE_SUFFIXES)
    return sorted(set(out))


def source_folder(name):
    """Sub-folder (inside Lyra's Mannequin/Animations) a Lyra asset lives in."""
    if name.startswith("AO_") or "_AO_" in name:
        return "Animations/AimOffsets"
    if name in RIFLE_LOCO:
        return "Animations/Locomotion/Rifle"
    if name in PISTOL_LOCO:
        return "Animations/Locomotion/Pistol"
    if name in SHOTGUN_LOCO:
        return "Animations/Locomotion/Shotgun"
    return "Animations/Actions"


def source_package(name):
    return "%s/%s/%s" % (LYRA_MANNEQUIN, source_folder(name), name)


def source_object(name):
    return "%s.%s" % (source_package(name), name)


def dest_object(name):
    return "%s/%s.%s" % (DEST, name, name)


def clip_names(include_additive_twins):
    """Top-level clips handed to the batch retarget (AOs and their pose sequences are separate)."""
    names = ACTIONS + PISTOL_ACTIONS + SHOTGUN_ACTIONS + HITREACTS + DEATHS + RIFLE_LOCO + PISTOL_LOCO + SHOTGUN_LOCO
    return names + (ADDITIVE_TWINS if include_additive_twins else [])


def top_level_assets(include_additive_twins):
    return clip_names(include_additive_twins) + AIM_OFFSETS


# ---------------------------------------------------------------- logging / results
class Run:
    """Collects check results; `finish()` prints the PASS/FAIL summary line the lead looks for."""

    def __init__(self, script):
        self.script = script
        self.fails = []
        self.warns = []

    def log(self, msg):
        print("[Lyra] " + msg)
        if unreal:
            unreal.log("[Lyra] " + msg)

    def warn(self, msg):
        self.warns.append(msg)
        print("[Lyra] WARN " + msg)
        if unreal:
            unreal.log_warning("[Lyra] " + msg)

    def fail(self, msg):
        self.fails.append(msg)
        print("[Lyra] FAIL " + msg)
        if unreal:
            unreal.log_error("[Lyra] " + msg)

    def finish(self, detail=""):
        ok = not self.fails
        line = "=== %s: %s%s%s" % (
            self.script,
            "PASS" if ok else "FAIL",
            (" - " + detail) if detail else "",
            (" (%d warning(s))" % len(self.warns)) if self.warns else "",
        )
        if ok:
            self.log(line)
        else:
            self.log("\n  ".join(["FAILED because:"] + self.fails))
            if unreal:
                unreal.log_error(line)
            print(line)
        return ok


def guarded(script, fn):
    """Run fn(run) so an unexpected exception becomes a FAIL line with a traceback instead of a silent half-run."""
    run = Run(script)
    try:
        fn(run)
    except Exception:  # noqa: BLE001 - the lead needs the traceback in the log, whatever it is
        run.fail("unexpected exception:\n" + traceback.format_exc())
    return run.finish()


def flags():
    return {a.lower() for a in sys.argv[1:]}


def load(path):
    return unreal.EditorAssetLibrary.load_asset(path)


def exists(object_path):
    return unreal.EditorAssetLibrary.does_asset_exist(object_path)


def log_lines():
    """The editor log's lines (flushed first), newest *.log of the project's log folder (same trick as ../rb_lib.py)."""
    unreal.SystemLibrary.execute_console_command(None, "FLUSHLOG")
    logs = glob.glob(os.path.join(unreal.Paths.project_log_dir(), "*.log"))
    if not logs:
        return []
    with open(max(logs, key=os.path.getmtime), encoding="utf-8", errors="replace") as fh:
        return fh.read().splitlines()


def skeleton_of(asset):
    """The USkeleton an animation asset / skeletal mesh is bound to (accessor name differs between asset classes)."""
    for getter in ("get_skeleton",):
        if hasattr(asset, getter):
            try:
                return getattr(asset, getter)()
            except Exception:  # noqa: BLE001
                pass
    return asset.get_editor_property("skeleton")


def is_additive(seq):
    """True when an anim sequence is additive. Compares the enum, never its str(): this binding prints
    "<AdditiveAnimationType.AAT_NONE: 0>", so a text test on "NONE" read every clip as additive (2026-11-06)."""
    return seq.get_editor_property("additive_anim_type") != unreal.AdditiveAnimationType.AAT_NONE


def src_or_tgt():
    return unreal.RetargetSourceOrTarget.SOURCE, unreal.RetargetSourceOrTarget.TARGET


def as_dict(m):
    """unreal.Map -> dict, tolerant of the wrapper flavour."""
    try:
        return dict(m)
    except Exception:  # noqa: BLE001
        return {k: m[k] for k in m.keys()}


def stage_files(include_everything=True):
    """(relative path under Content, absolute Lyra path) of every uasset step 1 copies. Pure file names, no unreal needed."""
    rels = []
    for n in top_level_assets(True) + ao_pose_names():
        rels.append("Characters/Heroes/Mannequin/%s/%s.uasset" % (source_folder(n), n))
    rels += [
        "Characters/Heroes/Mannequin/Meshes/SK_Mannequin.uasset",
        "Characters/Heroes/Mannequin/Meshes/SKM_Manny.uasset",
        "Characters/Heroes/Mannequin/Rig/PA_Mannequin.uasset",
    ]
    return [(r, LYRA_CONTENT + "/" + r) for r in rels]
