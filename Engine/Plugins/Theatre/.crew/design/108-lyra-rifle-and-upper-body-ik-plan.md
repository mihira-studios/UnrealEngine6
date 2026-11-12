# 108 - Lyra rifle content + upper-body IK posing (PLAN, not built)

Status: PLAN, 2026-11-05 night. Nothing built, nothing started (lead: "don't start anything though"). Main agent.
Ship: **Friday 2026-11-13** (lead: "this will have to go out next friday, along with runtime/realtime IK posing of arms/upper
body"). Extends doc 107 (P0 clip pipeline, P1 perform beat, P2 upper-body layer, P7 procedural gestures) and doc 99 (props in
hand). Doc 107 phase A (look beat, shove/fall, bench, slow walk) follows AFTER this.

## 0. Lead rulings (2026-11-05, verbatim)
- Scope / date: "purely for next week" ... "this will have to go out next friday, along with runtime/realtime IK posing of
  arms/upper body as we had outlined. so think on those terms and plan a 24x7 workload if needed".
- Anim Blueprint graph edits: "i'll do blueprint edits by hand; tell me what to do." -> section 5 is the recipe.
- IK: "go with the IK rig" (Epic's IK Rig asset + FBIK solver, not a hand-rolled C++ IK node).

## 1. What is on disk
- **Lyra content**: `C:\Unreal Projects\LyraStarterGame` (8,667 uassets, EngineAssociation 5.8 = ours, 5.8.2). The git copy at
  `Engine/../Samples/Games/Lyra` is source only (0 uassets) - ignore it.
- **Useful clips** (`Content/Characters/Heroes/Mannequin/Animations/`, UE5 Manny skeleton):
  - `Actions/`: `MM_Rifle_Fire`, `_Reload`, `_DryFire`, `_Equip`, `_GrenadeToss`, `_Melee` (each with an `_Additive` twin),
    13 `MM_HitReact_*` (front/back/left/right, light/med/heavy), 6 `MM_Death_*`, `MM_Dash_*`, `MF_Emote_FingerGuns`.
  - `Locomotion/Rifle/`: `MM_Rifle_Idle_Hipfire`, `_Idle_ADS`, `_IdleBreak_Fidget/_Scan`, `_Hipfire_OverridePose`,
    `_Crouch_Idle`, `_Crouch_OverridePose`, crouch entry/exit, full walk/jog/crouch-walk sets (fwd/bwd/left/right +
    start/stop/pivot), turns 90/180.
  - `AimOffsets/`: `AO_MM_Rifle_Idle_Hipfire`, `AO_MM_Rifle_Idle_ADS`, `AO_MM_Rifle_Crouch_Idle` (+ their 9-pose sets).
- **Not in Lyra**: prone, sit on the ground, binoculars, kicks, punches, hand gestures.
- **Our character**: simulated on `SK_UEFN_Mannequin` (GASP motion matching, `SandboxCharacter_Mover_ABP` via
  `BP_TheatreCharacter`), shown on Manny through `ABP_GenericRetarget` (live UEFN -> UE5 retarget). Every clip the bake plays
  must be on `SK_UEFN_Mannequin` (`beat_clips.json` notes). TheatreLocomotion has `IK_UE5_Mannequin_Retarget`,
  `IK_UEFN_Mannequin` and only `RTG_UEFN_to_UE5_Mannequin` (the wrong direction for Lyra).
- **ABP today** (name table of `SandboxCharacter_Mover_ABP.uasset`): one Slot node, `DefaultSlot` (full body; traversal
  montages play there), an "Aim Offset Layer", "Additive Lean Layer", "Pre/Post Layering Procedural Layers", a linked anim
  layer. **No upper-body slot, no layered blend per bone.**
- **IK Rig** (verified in engine source): `FAnimNode_IKRig` collects goals from any actor component implementing
  `IIKGoalCreatorInterface::AddIKGoals(TMap<FName, FIKRigGoal>&)` (`AnimNode_IKRig.h:108`, `IKRigInterface.h:16`) - no ABP
  wiring needed. `UIKRigController` is scriptable (52 BlueprintCallable functions) - an IK Rig can be built from Python.

## 2. Architecture
**SUPERSEDED IN PART 2026-11-06 - lead: "go with control rig".** The IK Rig node + C++ `FAnimNode_TheatreFingerCurl` are
replaced by ONE Control Rig, `CR_Theatre_UpperBody` (on `SK_UEFN_Mannequin`, built by a Python script via the RigVM controller API,
hand-editable after), placed LAST in the AnimGraph (after foot placement, before Output Pose - section 5 (a)-(d)). Inside: hand
goals -> PBIK (Full Body IK unit, root `spine_01`, legs/pelvis untouched; same solver the IK Rig FBIK used), finger curls as FK
(set rotation per phalanx, curl x max angle), all scaled by per-hand alpha (alpha 0 = input pose byte-for-byte).
`CR_UEFN_Mannequin_FullBodyIK` (already referenced by the ABP) is the reference for PBIK settings on this skeleton.
**Input contract (driver -> rig node pins, bound by the lead via Property Access to `TheatreUpperBodyDriver` thread-safe getters):**
frozen by stream B's script and written back into this section before stream C starts. **FROZEN 2026-11-06 (stream B, `.crew/scripts/upperbody/`), pins in this order, all public writable rig variables:**
1. `HandGoalL` - Transform, component space (= the SkeletalMeshComponent's space = Control Rig global space, NOT actor space), cm;
   the target for the `hand_l` BONE's own transform (bone axes, not a palm frame); default identity.
2. `HandGoalR` - same for `hand_r`.
3. `HandAlphaL` - float 0..1 (the driver clamps; the rig does not), default 0; scales goal position, rotation AND pull strength.
4. `HandAlphaR` - same for the right hand.
5. `FingerCurls` - array of float (`TArray<float>`, not double), EXACTLY 10, 0 = input pose .. 1 = max curl, default 10 zeros;
   order `[L thumb, L index, L middle, L ring, L pinky, R thumb, R index, R middle, R ring, R pinky]`.
Both alphas 0 and all curls 0 = the rig writes nothing (output = input bit for bit; PBIK is behind a Branch). A future head goal
is appended after pin 5, never inserted. Array pin support verified in engine source, not yet in the editor. The driver does NOT implement `IIKGoalCreatorInterface`.
The reach clamp stays in the driver (it reports `UPPER_CLAMPED`). Rifle AO: replaces the ABP's own aim offset
(`BS_Neutral_AO_Stand_NoSmoothing`) while a stance is on, never stacks.
One upper-body section in the ABP serves BOTH features (rifle and IK posing):

```
motion matching -> DefaultSlot (traversals, full-body perform beats)
   -> Layered blend per bone (spine_01, mesh-space rotation)  <- Slot "UpperBody" (fire / reload / toss / stance poses)
   -> Aim Offset (rifle; yaw / pitch / alpha from the driver)
   -> IK Rig node "IK_Theatre_UpperBody" (FBIK; goals hand_l / hand_r from the driver)
   -> Theatre Finger Curl node (FK curls from the driver)
   -> existing Post Layering Procedural Layers (foot IK etc.) -> output
```

- **`UTheatreUpperBodyDriver`** (new actor component, Theatre module, added to the sim proxy at spawn): the ONE place that turns
  a take's upper-body track (section 3) into a pose for a given sim time. Pure function of (take data, sim seconds, the
  character's root + the held prop's grip): no state carried between steps except what is a function of time, so the bake is
  repeatable and preview == bake.
  - implements `IIKGoalCreatorInterface` -> hand goals (position + rotation, alpha per goal) into the IK Rig node;
  - BlueprintThreadSafe getters `GetRifleAimYaw / Pitch / Alpha` -> the Aim Offset pins (property access);
  - `GetFingerCurls()` (10 values, 0 open .. 1 closed) -> the finger node;
  - plays / stops montages on slot `UpperBody` the way the baker plays beat clips on `DefaultSlot` today
    (`TheatreBeatClips::SlotName()` becomes a parameter; one resolver, dynamic montages from sequences).
- **IK Rig asset `IK_Theatre_UpperBody`** on `SK_UEFN_Mannequin` (built by a Python script the lead runs; editable by hand after):
  FBIK solver rooted at `spine_01` (pelvis and legs untouched), goals `hand_l` / `hand_r`, spine stiffness so a reach bends the
  chest ~20-30 % not the hips, clavicles free, elbow preferred angles so elbows bend down/out. Head goal reserved for doc 107 P3.
- **`FAnimNode_TheatreFingerCurl`** (runtime struct in Theatre, graph node class in TheatreEditor): rotates the three phalanges
  of each finger about their curl axis by curl x max angle per joint. Small, FK, no IK.
- **Reach envelope**: hand targets are clamped by the DRIVER (not the rig) to a capsule around the torso + max arm reach, so a
  hand never goes into the chest / face; clamping is reported as a take warning with the distance.
- **Rifle left hand**: while a rifle stance is active and the character holds a rifle prop (doc 99), the `hand_l` goal is the
  prop's foregrip point (a `theatre:hold:foregrip` offset on the prop, default from the Lyra rifle socket), alpha 1. This also
  absorbs the UE5 -> UEFN -> UE5 double-retarget drift.
- **Traversal rule (main agent's default, lead to confirm)**: during a traversal clip (vault / hurdle / mantle / climb / jump)
  the whole upper-body section blends to 0 over 0.15 s and back after the hand-back.

## 3. Data (Route take) - additive, backward compatible
Two additions: a `perform` BEAT kind (full body, at a mark) and an **upper-body track** (time spans that also run while walking).

### 3.1 `perform` beat (full body, in place, at a mark)
- Kind `perform` in `direction_kinds.json` beats and `beat_clips.json` `beats.perform` (clip list; first = default). Uses the
  existing `theatre:route:beat:variant` (clip) and `durationSeconds`; new `theatre:route:beat:loop` (bool; loop the clip to fill
  the duration, else the duration is the clip length).
- In place exactly like `lookAround` (one resolver, root > 2 cm refused) in v1. Deaths / travelling hit reacts (root motion
  honoured, ends down) are slice F2 (section 6).

### 3.2 Upper-body track
Child specs under the take's route prim: `UpperBody/u001, u002, ...` (spec names are handles, never read for order).

| Attr `theatre:route:upper:*` | Type | Meaning |
|---|---|---|
| `kind` | token | `stance` (weapon carry / hip / ads span) / `action` (one upper-body clip: fire, reload, dryFire, equip, toss, melee - per weapon) / `gesture` (IK + fingers) |
| `anchorMark` | string | mark spec name the item is timed from; empty = shot start |
| `anchor` | token | `arrive` / `depart` (of `anchorMark`) |
| `offsetSeconds` | double | from the anchor (+ later) |
| `durationSeconds` | double | 0 on a `stance` = until the next stance item or take end |
| `stance` | token | `carry` / `hip` / `ads` (kind `stance`) |
| `aimTarget` | string | prim path (character / prop / camera) or `point:x,y,z` (UE cm) or empty = straight ahead (stance, action) |
| `clip` | string | object path or action name (`beat_clips.json` `upper.<weapon>.<action>`, the HELD weapon's) (kind `action`) |
| `loop` | bool | loop the action clip over its duration (sustained fire) |
| `gesture` | token | `fist`, `raise`, `point`, `wave`, `palm`, `pose` (kind `gesture`) |
| `hand` | token | `left` / `right` / `both` |
| `target` | string | gesture target: `self:x,y,z` (character frame, UE cm) or a prim path (point at) |
| `fingers` | double[10] | optional override curls (`pose` gesture) |
| `blendInSeconds` / `blendOutSeconds` | double | default 0.25 / 0.25 |

- Anchored timing (not raw seconds) so a re-timed route keeps fire bursts / gestures on their marks.
- Channels: `stance` (one at a time), `action` (one at a time, needs a stance), `gesture` per hand. Validity (take INVALID or
  amber, never an edit block - house rule): `UPPER_OVERLAP` (same channel), `UPPER_NO_WEAPON` (stance / action with no weapon
  held - doc 99 hold on a prop whose `theatre:hold:weapon` is rifle / pistol / shotgun; renamed from UPPER_NO_RIFLE 2026-11-06),
  `UPPER_ACTION_NOT_FOR_WEAPON` (the held weapon's catalogue has no such action, e.g. shotgun equip), `UPPER_HAND_BUSY` (gesture on
  a hand the weapon holds, or during a stance), `UPPER_ACTION_NO_STANCE`, `UPPER_ANCHOR_MISSING`, `UPPER_TARGET_MISSING`, amber
  `UPPER_CLAMPED` (reach envelope), amber `UPPER_IN_TRAVERSAL` (suppressed during a traversal).
- **Weapons (lead 2026-11-06, "build for all three weapon types")**: rifle, pistol, shotgun. The type comes from the HELD PROP
  (`theatre:hold:weapon`), never the item; stance tokens stay carry / hip / ads; `theatre:hold:foregrip` (prop-local point) is the
  support hand's target for every weapon. Catalogue: `upper.<weapon>.<action>` + `upper.<weapon>.stance.<hip|ads|crouch>`. Aim
  offsets: rifle hip / ADS / crouch, pistol ADS (shotgun uses the rifle's, pistol hip uses pistol ADS) - the driver's
  `GetAimOffsetIndex` (0 none, 1 rifle hip, 2 rifle ADS, 3 rifle crouch, 4 pistol ADS) drives a Blend Poses by Int. As built: doc 108b.
- **Format**: new attrs and child specs only. Stream D first checks whether the route reader (exact schemaVersion match) and the
  input hash accept an unknown child scope; if not, route schema -> 2 with a reader for 1 and a format-1 golden (doc 105 rule,
  same change). A take with no upper items and no perform beat stays byte-identical.
- **Fingerprint**: `;upper=route-upper/1 <date>` + `upperclips=<md5 of the resolved clip list>` ONLY on takes that have upper
  items or perform beats (CODE key `upper`, added to `CodeKeys` and the automation test's `FeatureKeys`). Others never flip.
- **Solve preview**: upper items never change timing; perform beats time with the clip length (same resolver as lookAround).
  The preview returns each item's resolved start / end seconds for the tray.

## 4. Agent + tray
- Handlers (theatre_py `animlib`): `add_route_upper_item`, `set_route_upper_item`, `remove_route_upper_item` (`write-stage`, in
  `_MANUAL_CMDS`) + proposal mirrors `propose_*` (in `bp.WHITELIST`); `perform` goes through the existing beat tools. Skill:
  `skills/choreograph-performance/SKILL.md` (rifle stance + fire, gestures, perform). `theatre_tools.json` regenerated.
- Tray (character tab): an **Upper body** lane under the mark cards - one chip per item, drawn at its anchor; click = edit card
  (kind, stance, clip, loop, gesture preset, hand, target picker reused from the camera look-at picker, blend). The perform beat
  is a normal `+ Beat` kind with a clip drop-down.
- **Live posing** ("realtime"): a **Pose** toggle on a gesture chip. The character's proxy is put on its spot at the scrub time
  (recording if fresh, else plan), its ABP ticks live in the editor world (driver in live mode), and a viewport gizmo on the
  hand goal drags it; release = `set_route_upper_item(target=...)` (one Ctrl+Z). Finger presets switch live. Risk: editor-world
  tick gating (memory: ShouldTickIfViewportsOnly covers components) and spawn cost per toggle - spiked first in stream F.

## 5. Lead's ABP edit (by hand, ~45 min, after build 1)
**Revised 2026-11-06 from the ABP's name table (steps below are superseded where they conflict):** the ABP is confirmed
(`BP_TheatreCharacter` -> `SandboxCharacter_Mover_ABP`). Four facts change the recipe:
(a) it ALREADY has an aim offset (`BS_Neutral_AO_Stand_NoSmoothing`, driven by `AimingRotation` / `AimTarget`, gated by
`AO_Blend_Curve`) - the rifle AO must REPLACE it while a stance is on (blend by the driver's alpha), never stack on it (double
spine twist); (b) it has a `PoseSearchHistoryCollector` - our section must sit AFTER it, or arm poses enter motion matching's
history and a stance could change which clips play (= route timing changes, breaking "upper items never change timing");
(c) the IK Rig node's goal pins default to alpha 1 at the component origin - it goes in only once the driver exists (build 1), or
with node Alpha 0; (d) foot placement (`CR_Biped_FootPlacement` Control Rig + `LegIK`) moves the pelvis - the IK Rig + finger
nodes go LAST, after foot placement, just before Output Pose; slot + layered blend stay right after `DefaultSlot`.
Exact wiring is written from the lead's AnimGraph screenshots (2026-11-06), not blind.
(e) Stream A found the 13 hit reacts, `MM_Rifle_Fire` and the `_Additive` twins are ADDITIVE in Lyra: they cannot play on a
plain slot. The ABP needs an additive path too: `Apply Additive` with a slot `UpperBodyAdditive` on an identity source, after
the `UpperBody` layered blend (stance pose = override pose on `UpperBody`, fire / hit react additive on top). `perform` with a hit
react is therefore an additive overlay, not a full-body beat - doc 3.1 to be revised with stream C.
**Stream C corrections (2026-11-06, doc 108b section 3):** (f) step 1 is WRONG as written - `UpperBody` must be in its OWN slot
group (Montage_Play stops the whole group of the montage it starts; every look-around / perform / traversal plays in DefaultSlot), and
the bake refuses a shared group; (g) (e)'s Apply Additive + `UpperBodyAdditive` path is NOT needed - a slot node plays an additive
montage additively by itself (engine `SlotEvaluatePose`), so fire plays additively in `UpperBody` and a hit-react perform in
`DefaultSlot`; (h) step 4 becomes a Blend Poses by Int on `GetAimOffsetIndex` over the four aim offsets, and the ABP's own aim offset
alpha is multiplied by `GetGaspAimOffsetScale`; the layered blend's weight = `GetUpperBodyLayerWeight`; the driver is found lazily
(Event Blueprint Update Animation -> Get Component by Class) because the bake adds it after the anim instance initialised.
Asset: confirm first which ABP `BP_TheatreCharacter`'s mesh uses (expected `SandboxCharacter_Mover_ABP`). Exact node / getter
names are re-checked against build 1 and sent with it.
1. **Anim Slot Manager**: add slot `UpperBody` to `DefaultGroup`.
2. **Slot** node `UpperBody`; source = the `DefaultSlot` node's output.
3. **Layered blend per bone**: Base Pose = `DefaultSlot` output; Blend Pose 0 = `UpperBody` slot output; Layer Setup branch
   filter `spine_01`, Blend Depth 0; Mesh Space Rotation Blend ON; weight 1.
4. **Aim Offset Player** `AO_MM_Rifle_Idle_Hipfire` (the retargeted copy under `.../Animations/Lyra/`); input = the layered
   blend; X / Y / Alpha pins bound by Property Access to the mesh owner's `TheatreUpperBodyDriver` `GetRifleAimYaw` /
   `GetRifleAimPitch` / `GetRifleAimAlpha`.
5. **IK Rig** node: Rig Definition Asset `IK_Theatre_UpperBody`; input = the aim offset. Nothing to wire (goals come from the
   driver through the goal-creator interface).
6. **Theatre Finger Curl** node; input = the IK Rig node. Nothing to wire.
7. Its output feeds whatever the `DefaultSlot` output fed before (expected: the Additive Lean / Aim Offset Layer / Post Layering
   Procedural chain). If the graph's order differs from this, stop and send a screenshot - foot IK must stay AFTER our section.
8. Compile, save. Check: with no take playing, the character looks exactly as before (all weights 0).

### Main agent rulings on stream D's report (2026-11-06) - binding on stream C
- **No route schema bump.** Doc 105 requires reading old formats, not old builds reading new data. The gap stream D raised
  (an older C++ bake silently ignoring upper items) is closed in C++ instead: a take that HAS upper items / perform beats and
  whose recorded fingerprint LACKS the `upper` code key reads BAKE CODE CHANGED. `UPPER_NOT_BAKED_YET` stays until stream C's
  bake lands, and is removed in the same change.
- **Clip-list parser** (C++) must accept the new `upper` section and `beats.perform` BEFORE stream A's proposal is merged into
  `beat_clips.json` - otherwise the whole list becomes unreadable. Merge order: C++ parser first, data second.
- **`beat_clips.json=` md5** excludes `beats.perform` and `upper` (they are covered by `upperclips=` on the takes that use
  them), so adding them flips no existing lookAround take. This is the doc's original intent ("others never flip").

## 6. Streams (start only on the lead's go, after the running compile finishes - never write source mid-compile)
| Stream | Scope | Output |
|---|---|---|
| A. Content | Migrate list (Lyra editor -> TheatreLocomotion `Lyra/Source/`, clips + AOs + skeleton only, NO Lyra ABPs / BPs / montages); `IK_Lyra_Mannequin` (UE5 rig on Lyra's skeleton), `RTG_UE5_to_UEFN_Mannequin`; Python batch retarget into `UEFN_Mannequin/Animations/Lyra/`; drift check (hand_l-hand_r distance on `MM_Rifle_Fire`, source vs after UE5->UEFN->UE5, accept < 1 cm); `beat_clips.json` `perform` + `upper` lists | scripts the lead runs (one `py "..."` line each) |
| B. IK + fingers | `IK_Theatre_UpperBody` build script; `FAnimNode_TheatreFingerCurl` + graph node; automation tests: reach, envelope clamp, finger angles, **repeatability** (same take baked twice -> identical bones; if FBIK is not repeatable: arms on the IK Rig limb solver) | C++ + script |
| C. Driver + bake | `UTheatreUpperBodyDriver` (goal creator, getters, montages on `UpperBody`), evaluation per bake step, traversal suppression, rifle foregrip goal, fingerprint `upper`, solve-preview item times, C++ validity mirror | C++ |
| D. Schema + agent | route attrs / child scope, format check (+ bump and golden if needed), `_route_upper.py` validity, handlers + proposal mirrors, `perform` kind + bakeable table, skill, tools.json | theatre_py + tests |
| E. Tray | Upper body lane, chips, edit card, perform clip drop-down, target picker | Slate |
| F. Live posing | spike: proxy live in the editor world at scrub time; then Pose toggle + hand gizmo | C++ (starts once B + C exist) |
| F2. Deaths / travelling hit reacts | perform with root motion, ends down (like a stays-down takedown) | C++ + data (Thu) |

Order of dependencies: D's attr names (section 3) are the contract for C and E - frozen by this doc. B and C share only the
driver -> IK Rig goal names (`hand_l`, `hand_r`) and the finger array order (thumb..pinky, left then right).

## 7. Schedule (7 days, agents round the clock; the lead's builds and looks are the real limit)
| When | Agents | Lead |
|---|---|---|
| Fri 11-06 - Sun 11-08 | A scripts; B, C, D, E written + unit / automation tests; F spike written | (ships gen63 Fri) |
| **Mon 11-09 build 1** | fixes from build 1 | run A's migrate + retarget; ABP edit (section 5); look: standing hip-fire + looped fire, fist / point / raise |
| Tue 11-10 | rifle while walking, aim up a slope, gestures while walking; F live posing | spot checks |
| **Wed 11-11 build 2** | fixes | full feature look incl. live posing; GenAnim gate 5bc2920f must hold |
| Thu 11-12 build 3 (RC) | F2 deaths / hit reacts; docs, CLAUDE.md, skill | RC run |
| Fri 11-13 | - | ship |

Gate every build: automation (Theatre.Route + GenAnim + ShotSim + Fight + Blocking + SceneFormat + the new Theatre.UpperBody),
GenAnim gate md5 `5bc2920f` unchanged, full theatre_py suite.

## 8. Risks (the ones that would sink the date)
1. **Double retarget** (UE5 -> UEFN offline, UEFN -> UE5 live) moves the hands: measured on day 1 (stream A); the foregrip goal
   corrects the left hand; the right hand carries the prop so the prop follows it.
2. **ABP order**: our section must sit after `DefaultSlot` and before foot IK; the recipe is written blind (BP graphs are not
   readable from files) - lead screenshots step 7.
3. **FBIK repeatability**: tested in B; fallback = limb solver (one-pass).
4. **Lyra clip notifies** reference Lyra C++ / BP classes: load warnings, no playback effect; the bake counts notify events
   (`PR.NotifyEvents`) but acts only on its own (ragdoll trigger). Checked in A's load log.
5. **Live posing in the editor world**: highest unknown; it ships last and can slip to "posing on Play" (scrub-time preview of
   the take, not drag-live) without blocking the rest.
6. **Lead verification bandwidth**: three builds. Overnight unattended build + run by agents (as 2026-10-25) would double the
   checks per day - lead's call (section 9).

## 9. Open for the lead
1. Overnight unattended build + editor runs by agents next week (yes / no).
2. Traversal rule: upper body (rifle + gestures) switches off during traversal clips (section 2 default).
3. Rifle stance ADS vs hip-fire as the DEFAULT stance when a rifle is held with no stance item: none (arms as motion matching
   plays them) is the main agent's default.
