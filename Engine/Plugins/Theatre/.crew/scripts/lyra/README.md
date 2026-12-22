# Lyra rifle content -> SK_UEFN_Mannequin (doc 108, stream A)

Written 2026-11-06 with no editor available: every `unreal.*` call was checked against engine source (IKRig, IKRigEditor,
AnimationBlueprintLibrary), none was executed. Treat the first run as the test; each script ends with `=== <name>: PASS|FAIL`.

## How the Lyra assets get in (decision)

Lyra's clips are bound to Lyra's skeleton by package path `/Game/Characters/Heroes/Mannequin/Meshes/SK_Mannequin`. Findings:

- Lyra's skeleton and ours (`/TheatreLocomotion/Characters/UE5_Mannequins/Meshes/SK_Mannequin`) are the same rig by name: all 161
  bones of Lyra's are present in ours (name-table check; hierarchy cannot be proven offline - the retargeter's own check in step 3
  and the drift numbers in step 4 do). They are still two different assets, and a clip cannot be re-pointed at another skeleton
  asset, so "retarget from OUR copy" is not possible without a transient copy of Lyra's.
- Chosen: **step 1 copies 88 `.uasset` files to `<project>/Content/Characters/Heroes/Mannequin/...` at the identical relative path**
  (so every reference resolves untouched), retargets from there, and **step 6 deletes the copy**. Only the results live in the plugin.
  Nothing is renamed, nothing is edited, Lyra is untouched. Staged: 37 clips (32 + the 5 _Additive twins), 3 aim offsets + their 45 pose sequences, SK_Mannequin,
  SKM_Manny (retarget source mesh), PA_Mannequin. No ABPs, BPs, montages, GAS, materials or textures.
- Rejected: editor Migrate from the Lyra project (needs Lyra open in this custom engine: C++ game module + 8,667 assets; and Migrate
  into a plugin keeps `/Game` paths, which do not exist there). Raw byte-patching package paths in the uassets (name-table length
  changes shift every offset; corrupts packages). Copying into TheatreLocomotion directly (same broken `/Game` references).
- No `Lyra/Source/` folder in the plugin: nothing UE5-original is kept; the originals stay in the Lyra project.
- Requirement: run the scripts in an editor **started with a project** (`/Game` mounted); step 1 refuses the bb3 / sq01 project and
  the Lyra project, and says so if the editor has no project Content folder.

## Lead's run order (each one line in the editor console; options go after the path)

1. `py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_01_stage_lyra_source.py"`
   success: `=== lyra_01_stage_lyra_source: PASS`, "copied 88 file(s)", "asset registry sees 88 assets". Skips what is already staged.
2. `py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_02_make_retargeter.py"`
   success: PASS, op list, a target-chain -> source-chain table, "copied pose ... UE5 / UEFN". Creates `RTG_UE5_to_UEFN_Mannequin` in
   `UE5_Mannequins/Rigs/`. Look at the table: expected WARN = `Head` (and maybe toes) unmapped. Rebuild: add `force`.
3. `py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_03_batch_retarget.py"`
   success: PASS, a source table marking which clips are ADDITIVE, "results checked: skeleton mismatches 0, length mismatches 0",
   each `AO_...: 15 samples, 15 pointing into .../Animations/Lyra`, "no result depends on /Game". Shows a progress dialog. 35 clips/AOs + 45
   pose sequences = 80 assets in `.../UEFN_Mannequin/Animations/Lyra/` (flat, names unchanged). Re-run on a complete set only verifies;
   a partial set needs `force`. `twins` adds the 5 `_Additive` twins.
4. `py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_04_drift_check.py"`
   success: PASS, one line per clip (`MM_Rifle_Fire`, `MM_Rifle_Idle_Hipfire`): hand_l / hand_r / hand-gap max+mean in cm, all < 1.0.
   `all` checks every clip; a clip name checks that one. Writes `lyra_drift_result.json`.
5. `py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_05_verify_proposal.py"`
   success: PASS, a per-clip table (additive? root travel cm, length) and `beat_clips_proposal.verified.json`.
6. `py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/lyra/lyra_06_cleanup_stage.py"`
   success: PASS, "staged Lyra copy and drift scratch removed; results ... stand alone". Refuses if a result still depends on `/Game`.
   Run only after 3-5 are accepted (it removes their inputs; re-staging is step 1 again).

All scripts are idempotent. A FAIL prints the reasons; nothing is half-done silently (step 3 and 6 refuse rather than guess).

## Beat clip proposal (not applied)

`beat_clips_proposal.json` (static, from the Lyra files' own flags) and, after step 5, `beat_clips_proposal.verified.json` (measured).
Sections: `beats.perform` (`clips` = fidget, scan, 13 hit reacts; `additiveClips`; `laterRootMotion` = 6 deaths) and `upper`
(`fire reload dryFire equip toss melee`, plus `_extra_stance_poses` / `_extra_aim_offsets` for the ABP step). `Content/Direction/beat_clips.json`
is untouched; merge by hand.

## Findings that change the plan

- **Hit reacts, `MM_Rifle_Fire` and all `_Additive` twins are ADDITIVE in Lyra** (local / mesh-space delta on a base pose; the 45 aim-offset
  poses too, as an aim offset must be). Doc 108 section 3.1 calls hit reacts "full body, in place". They are only that if the bake plays
  an additive clip additively on the slot's input pose. Streams C/D must confirm that path or drop them from `perform` and `fire`.
  Retarget keeps the additive flag and retargets the base pose too (Epic's `bRetainAdditiveFlags`), so the delta survives.
- **Why no `_Additive` twins by default**: the non-additive Reload / DryFire / Equip / Toss / Melee already cover the layered-blend-by-bone
  plan (doc 108 section 2 replaces the arms above `spine_01`); twins only matter for reload-while-walking keeping the walk's torso
  motion, and each adds a clip pair to the double-retarget drift. `twins` flag if wanted.
- **Lyra notifies (risk 4) is mostly moot**: the 32 clips carry no Blueprint / Lyra-class notifies (offline name-table check). The only
  non-native reference is the `FootFXAnimModifier` Blueprint animation modifier on 5 idle clips. It is deliberately NOT staged: the
  modifier data prunes itself when its class is missing, so the duplicates never carry it. Steps 3 and 6 prove it by dependency query.
- Deaths end on the ground and travel: not `perform` clips (doc 108 F2). Idle breaks / hit reacts are verified in place by step 5.

## Open risks (unverifiable without the editor)

1. Python names are from source, never executed: `IKRetargetBatchOperationInputs` field names, `AnimPoseExtensions.get_anim_pose_at_frame`
   (out-param), `AssetRegistryDependencyOptions` kwargs, reading private `FIKRetargetPose` members. Each has a try/fallback that WARNs; an
   `AttributeError` traceback in the log means the name needs adjusting, not the design.
2. Retarget quality: step 2 reuses the live retargeter's retarget poses swapped; the Run-IK op is OFF (Epic's auto-retarget default),
   so no hand IK in the offline trip. If step 4 reports > 1 cm, first open the retargeter and check the pose/chains, then lean on the
   foregrip goal (doc 108 section 2). Note the UE5 rig has no `Head` chain: if it is not covered by `Neck`, scan / fidget head turns
   will not carry (step 4 prints a head-angle warning).
3. Retargeting reads Lyra's SKM_Manny proportions; ours (UE5 Manny) may differ slightly, which the drift check does not see (it compares
   original vs round trip on Lyra's mesh).
4. The additive-playback question above, and the rifle prop requirement for fidget / scan / stance poses (arms mime a rifle).
5. Loading staged Lyra assets logs missing-import warnings for materials / post-process ABP / LOD settings on SKM_Manny (harmless, not staged).
6. If the editor has no `/Game` project mounted (a bare Theatre.exe shell), step 1 fails by design; run in a project editor.
