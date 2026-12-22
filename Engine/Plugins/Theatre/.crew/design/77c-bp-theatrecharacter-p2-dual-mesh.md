# 77c — BP_TheatreCharacter: P2 dual-mesh steps (LEAD)

Asset: `/TheatreLocomotion/Blueprints/BP_TheatreCharacter`. UE 5.8.
Source of every value: the montage spike's `BuildDualRig`, which measured this configuration (`rig=dual`). Paths were
verified on disk; the tag string was verified in `ABP_GenericRetarget`'s name table.

Today's BP (verified from its name table) has one skeletal mesh, `SkelComp` = SKM_Manny + SandboxCharacter_Mover_ABP.

**C++ already does these. Don't add them in the BP:**
- the tick prerequisite (VisibleManny waits on SkelComp);
- Update Animation In Editor;
- the RIG log lines and the step-0 retarget probe.

C++ also re-applies the values marked (C++ enforces) and logs any it had to correct (`RIG [...] wiring applied:`).

## 1. SkelComp (inherited) becomes the hidden SIM mesh

Select `SkelComp` in the Components panel.

| Property | Value |
|---|---|
| Mesh > Skeletal Mesh Asset | `/TheatreLocomotion/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin` |
| Animation > Anim Class | **unchanged**: `SandboxCharacter_Mover_ABP` |
| Rendering > **Visible** | **unchecked** (C++ enforces). NOT "Hidden In Game": Theatre runs in the EDITOR world, where Hidden In Game hides nothing. Unchecking a component's Visible box in the BP does not propagate to its children (GASP calls `SetVisibility(false, bPropagateToChildren=false)`). |
| Optimization > Visibility Based Anim Tick Option | `Always Tick Pose and Refresh Bones` (C++ enforces) |
| LOD > Forced LOD Model | `1` (= LOD 0) (C++ enforces) |
| Transform | leave it as is (C++ owns the -90 yaw and the feet seat) |

## 2. Add the VISIBLE mesh as a child of SkelComp

1. With `SkelComp` selected: **Add > Skeletal Mesh**.
   Confirm the new component is indented UNDER `SkelComp`, not under Collider/DefaultSceneRoot.
2. Rename it to exactly **`VisibleManny`**. The match is case-sensitive and exact. C++ looks it up by name only.
   - A misnamed one logs `RIG [...] no component named 'VisibleManny', but other skeletal mesh component(s) exist [...]`.
   - It is then NOT used.
3. Set:

| Property | Value |
|---|---|
| Transform (relative) | Location 0,0,0 · Rotation 0,0,0 · Scale 1,1,1 (identity; C++ warns otherwise) |
| Mesh > Skeletal Mesh Asset | `/TheatreLocomotion/Characters/UE5_Mannequins/Meshes/SKM_Manny`. **NOT** `SKM_Manny_Simple`: the stage skeleton is the 161-joint SKM_Manny with correctives (RIG STAGE MATCH). |
| Animation > Animation Mode | Use Animation Blueprint |
| Animation > Anim Class | `ABP_GenericRetarget` (`/TheatreLocomotion/Blueprints/RetargetedCharacters/ABP_GenericRetarget`) |
| **Tags > Component Tags** (the component's own Tags, NOT the actor's Tags) | index **0** = `RTG_UEFN_to_UE5_Mannequin`. Nothing before it. The ABP reads the FIRST tag as the retargeter's asset name ("IF THERE IS NO TAG, THE CHARACTER WILL NOT RETARGET"). |
| Rendering > Visible | checked (the default) |
| Optimization > Visibility Based Anim Tick Option | `Always Tick Pose and Refresh Bones` (C++ enforces) |
| Optimization > Enable Update Rate Optimizations | off (C++ enforces) |
| LOD > Forced LOD Model | `1` (C++ enforces) |
| Collision > Collision Presets | `NoCollision`; Generate Overlap Events off; Can Ever Affect Navigation off (C++ enforces) |
| Component Tick > Tick Group | `Post Physics` |

4. **Compile, Save.** `Get_PropertiesForAnimation` is untouched (P1's wiring stays as is).
5. Keep `SimulationSkeletalMesh` commented out in `DefaultTheatre.ini`. If set, it replaces the SIM mesh (C++ warns).

## 3. Check it in the log on the next spawn (bake, spike, or group drive)

- `RIG [<proxy>] dual-mesh proxy: SIM ... mesh .../SKM_UEFN_Mannequin ... visible 0 ... AlwaysTickPoseAndRefreshBones`.
- `RIG [<proxy>] dual-mesh proxy: VISIBLE ... mesh .../SKM_Manny (… 161 bones) anim ABP_GenericRetarget_C ... attach parent SkelComp ... tags [RTG_UEFN_to_UE5_Mannequin] ... prerequisites [ SkelComp ]`.
- `RIG [...] wiring applied: none needed (the Blueprint already matches) | first-found skeletal mesh ... (the sim mesh)`.
- No `RIG [...] dual-mesh proxy MISCONFIGURED` warning.
- Bake / read-back only: `RIG STEP0 [bake run 0 step 0] ... RETARGETING ... = EXPECTED`. A Warning `NOT RETARGETING` means the visible mesh is in its T-pose.

## UNVERIFIED

- **Tick Group = Post Physics** is an INFERENCE. The spike read `TickGroup`/`TG_PostPhysics` from BP_Manny's name table,
  but a name table doesn't say which object owns the value. Ordering is guaranteed by the C++ prerequisite either way.
- **That an SCS component's runtime name equals its BP variable name** (`VisibleManny`). This is standard engine behaviour,
  but untested here. The RIG lines confirm it: no RIG lines plus the "no component named" warning = mismatch.
- **That the async retargeter load lands within the bake's 0.5 s pre-roll without the spike's synchronous preload.**
  `RIG STEP0` reports it. This doesn't matter in P2 (nothing captures the visible mesh yet); P3 must gate on it.
- **Shadow/lighting flags** BP_Manny may set on its mesh: not read; defaults kept. A hidden component casts no shadow
  unless Cast Hidden Shadow is on (default off).
