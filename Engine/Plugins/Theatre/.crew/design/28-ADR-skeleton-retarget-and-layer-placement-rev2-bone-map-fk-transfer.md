# ADR 28 — Bone-Map FK Transfer & End-Effector Correction (Rev 2 of Skeleton Retarget Mechanism)

**Status:** Proposed — awaiting lead ratification. **Supersedes** `25-ADR-skeleton-retarget-and-layer-placement.md`
in full — the retarget *mechanism* (D1, D3 execution details) changes; the layer-placement decision
(ADR 25 D2 — where retargeted output lands in master/lay/clip) is INHERITED, not reopened (see "What
ADR 25 still governs," below).

**Forcing ruling (project lead, 2026-08-17):** IK Retargeter requires persistent `.uasset` files
(a UIKRigDefinition per skeleton, a UIKRetargeter asset) to author/save against. Theatre characters
have no such stable attachment point — verified this session (see "Verification" section) — so IK
Retargeter is rejected outright as the mechanism. Replacement: a hand-authored JSON bone-name map per
production character, applied as a direct per-frame rotation-copy FK transfer at bake time, pure
Python/USD, no UE retarget asset, no anim-graph node. This decision is closed, not reopened here.

**Companion doc:** `.crew/design/22-architecture-agent-driven-procedural-animation.md` §5 (also stands
as-is; this ADR's D2/D3 below are the up-to-date replacement for what §5.1/§5.2 there describe as
"IK Retargeter" — a future reader should treat this ADR, not ADR 22 §5.1, as authoritative on
mechanism, while ADR 22's layer-placement description in §5.2 remains correct verbatim).

**Context version:** UE 5.8.0, this checkout. Verification below performed 2026-08-17 by a repo-search
agent against `C:\dev\UnrealEngine\Engine\Plugins\Theatre\Source` and `C:\dev\python\theatre_py\python`.

---

## Verification

The lead's stated reason for rejecting IK Retargeter was verified, not re-litigated. Evidence gathered
this session:

1. **No skeletal-asset persistence anywhere in Theatre C++.** Only two files in `Source/Theatre` call
   `SavePackage`/`CreatePackage`/`FAssetRegistryModule`: `TheatreShots.cpp` and
   `Systems/TheatreTimeline.cpp` — both save `UTheatreShots`/timeline UObject data, never
   `USkeletalMesh`/`USkeleton`/`UAnimSequence`. Zero hits for `IKRig`, `IKRetargeter`, or
   `UIKRigDefinition` anywhere in `Source/` — nothing currently attaches to these types.
2. **Explicit self-documenting design intent**, `Source/Theatre/Private/Systems/TheatreTimeline.cpp:1056-1058`:
   a comment reading "`GetGeneratedComponent, NOT GetGeneratedAssets -- the latter is for shared content
   assets (UStaticMesh, USkeletalMesh, ...), not per-instance spawned scene actors.`" Theatre deliberately
   never calls `AUsdStageActor::GetGeneratedAssets()` (confirmed present and would return the underlying
   `USkeletalMesh`/`USkeleton` at
   `Engine/Plugins/Importers/USDImporter/Source/USDStage/Public/USDStageActor.h:304` — the engine *has*
   the capability, Theatre's own code path simply never invokes it), only ever
   `GetGeneratedComponent(PrimPath)`.
3. **The mesh-acquisition path proves the mesh is transient**, `TheatreWaypointTake.cpp:160-165`:
   `USceneComponent* SceneComp = UsdStageActor.GetGeneratedComponent(...)`, then
   `SkelComp->GetSkeletalMeshAsset()` pulled live off that generated component. The `USkeletalMesh*`
   handed to `ATheatreActor::MakeCharacter()` (`TheatreActor.cpp:165-177`) is whatever transient asset the
   stage actor's current composition produced — not a stable content-browser reference that survives
   recomposition.
4. **Python-side authoring is pure USD, no UAsset creation ever.** `bind_skel_topology_to_master.py` and
   `load_skel_anim_to_layer.py` only touch `Sdf.AttributeSpec`/`RelationshipSpec`/payload arcs; neither
   imports `unreal`. `primlib/add_asset.py` adds characters purely as USD payload arcs.

**Verdict:** Confirmed. There is no code path today that produces a saved `.uasset` package for a
character's `USkeleton`/`USkeletalMesh`; any `UIKRigDefinition`/`UIKRetargeter` attached today would
target an ephemeral, session-scoped UObject reallocated on every stage recomposition. The lead's
reasoning holds. This closes ADR 25's two previously-open items (IKRig plugin allowlist membership,
`FIKRetargetProcessor` execution-path reachability outside the anim-graph node) as **moot** — IK
Retargeter is dropped entirely, so neither question needs answering.

---

## What ADR 25 still governs (inherited, not reopened)

- **D2's layer-placement decision is UNCHANGED and is restated here as inherited fact, cited not
  re-derived.** The scratch, proxy-space (Manny) pose track is never sublayered into
  master/lay/scene_clips — it lives only as an in-session/scratch cache until the transfer step (formerly
  "retarget") produces production-skeleton data. After transfer, output is authored as an ordinary
  animation take through the **existing, unmodified** pipeline: `animlib.create_anim_take` →
  `animlib.load_skel_anim_to_layer` (payload-only, no `rel`/`def`) → `animlib.activate_take`. Master is
  untouched — the production character's static binding (`rel skel:animationSource` +
  `def SkelAnimation "Animation"` with `joints`/`scales`) already exists from
  `stagelib.bind_skel_topology_to_master`, authored when the character was added via `primlib.add_asset`.
  `scene_clips` stays untouched, as always. None of this changes with the new mechanism.
- **D3's joint-order correctness requirement is UNCHANGED in spirit; its execution moves.** ADR 25 D3
  required a C++ `WriteSkelAnimCache` helper to read back master's authored `joints` token array and emit
  translations/rotations/scales in that exact order, because a silent joint-order mismatch is exactly the
  plausible-looking-but-wrong failure the over-engineering guard exists to catch. **That correctness
  requirement is preserved exactly**, but per the lead's "pure Python/USD" instruction, the *final
  SkelAnimation authoring* now happens in Python (Sdf-level authoring, same style as
  `bind_skel_topology_to_master.py`'s `Sdf.ChangeBlock` pattern — read master's `joints` array, iterate it
  in order, emit one entry per joint, never skip an index), not in a C++ `WriteSkelAnimCache` call.
  **`WriteSkelAnimCache`'s C++ role is narrowed, not deleted**: it still exists to capture Manny's raw
  per-frame *scratch* data live off the ticking `USkeletalMeshComponent` during rehearsal (reading live UE
  bone transforms is unavoidably C++, same as `FWaypointCaptureWorker` already does for waypoint takes) —
  it just no longer does anything retarget-related; it writes proxy-space scratch data only (plus new
  contact-joint fields, see D3). This is a concrete change to that function's contract from ADR 22
  §3.2/§7 item 2's original sketch, stated explicitly so nobody reads the old contract as still current.

---

## Decision

### D1. Reject IK Retargeter; adopt a hand-authored per-character JSON bone-name map + direct per-frame FK rotation-copy transfer

Already justified by Verification above — this is the closed decision. JSON schema (per production
character, hand-authored by a rigger/TD once per character, analogous in spirit to how
`theatre:skelRootSuffix` is a per-character cached fact — but this is hand-authored config, not
auto-detected):

```json
{
  "schema_version": 1,
  "character": "baahu",
  "proxy_rig": "manny",
  "root_joint": {"proxy": "pelvis", "char": "Hips"},
  "scale_reference": {
    "proxy_chain": ["pelvis", "thigh_l", "calf_l", "foot_l"],
    "char_chain":  ["Hips", "upper_leg_L", "lower_leg_L", "foot_L"]
  },
  "bone_map": { "spine_01": "spine", "thigh_l": "upper_leg_L", "...": "..." },
  "contacts": {
    "foot_l": {"proxy_joint": "foot_l", "char_joint": "foot_L", "char_parent_joint": "lower_leg_L"},
    "foot_r": {"proxy_joint": "foot_r", "char_joint": "foot_R", "char_parent_joint": "lower_leg_R"},
    "hand_l": {"proxy_joint": "hand_l", "char_joint": "hand_L", "char_parent_joint": "lowerarm_L"},
    "hand_r": {"proxy_joint": "hand_r", "char_joint": "hand_R", "char_parent_joint": "lowerarm_R"}
  }
}
```

`schema_version` is a new field, not in the lead's original sketch — added here as a direct mitigation
for the door-classification pressure-test below. It costs nothing today (one integer, one `if` at load
time) and buys a mechanical migration hook the day the schema needs to change underneath already-authored
character files. Loading code must reject an unrecognized `schema_version` loudly rather than
guessing forward compatibility.

**Correctness requirements on the transfer step (hard, checked requirements):**

- Output must be written by iterating **master's authored `joints` token array in order** (the same
  read-back-and-match discipline as ADR 25 D3) — one entry per joint index, every frame, no gaps.
- **Unmapped joints (in the production character's topology but with no `bone_map` entry — e.g. fingers,
  a tail, extra spine joints Manny doesn't have) must hold their REST/BIND local transform for every frame
  of the take, not a zero/identity/garbage value.** This is a concrete, checked requirement, not a
  convention: `UsdSkelAnimation`'s `translations`/`rotations`/`scales` are parallel arrays indexed by the
  `joints` array — every joint needs *some* authored value at every time sample, and silently writing
  zero/identity for an unmapped joint is exactly the kind of plausible-looking-but-wrong bug this design
  must not ship. Read the rest pose from the composed `UsdSkelSkeleton`'s
  `restTransforms`/`bindTransforms` (already on-stage via the character's payload arc, not something new
  to author).
- **Fail loudly, not silently, on an incomplete or invalid map:** at transfer time, validate that every
  joint referenced in `bone_map`, `root_joint`, and `contacts` actually exists in both the proxy (Manny)
  and production skeletons' joint orders; raise a clear error naming the offending entry rather than
  silently skipping it or producing a partial map. (Mirrors `bind_skel_topology_to_master.py`'s own
  existing pattern of raising with a clear message when required data is missing, rather than authoring
  an empty/partial binding.)

**Why one-way(-ish) — pressure-tested, not assumed.** The obvious framing (mirroring ADR 27 D1) is "a
schema riggers author against becomes costly to change once multiple characters exist, therefore
one-way." That framing is too blunt for this case and I want to say so rather than default to it. This
JSON is a small, structured, machine-readable file checked into `theatre_py` — unlike a live multi-writer
database schema or a public API contract, a mechanical migration script can rewrite every existing
character's file in one pass, because the "readers" of the schema are all internal Python and the full
corpus is enumerable on disk. That makes it **structurally two-way**: additive fields (a new optional key)
are cheap and require no coordination at all.

Where it *is* one-way-ish, and the reason `schema_version` above earns its place rather than being
gold-plating: the cost that doesn't reduce to a mechanical rewrite is the **human authoring investment**
and the **risk of silent semantic drift**. If a future change alters what an existing key *means*
(example: redefining `char_parent_joint` from "the joint whose local translation absorbs the correction"
to "the joint whose local rotation absorbs the correction") without bumping a version and gating old
files behind the old semantics, every already-authored character file silently means something different
than the rigger who wrote it intended — and that is exactly the silently-wrong-output failure mode this
whole design is trying to avoid, just relocated into config instead of code. So: classify this as
**two-way for additive/structural changes, one-way-ish for semantic changes to existing keys** — the
mitigation is `schema_version` plus a load-time hard-reject of unrecognized versions, not a freeze on the
schema. Renaming or repurposing a key is still a one-way-feeling event in practice (it needs a version
bump, a migration script, and a re-validation pass per character) but it is not irreversible the way a
lossy data migration or a public contract break is — call it costly-but-mechanical, not a true one-way
door.

### D2. Rest-pose proportional scaling of root motion (Stage 1 of the correction — always applied)

Computed once per character pair (cached alongside the JSON map, not recomputed per frame): measure the
rest-pose chain length declared in `scale_reference` for both skeletons (sum of bone lengths along the
declared joint chain, from each skeleton's static `restTransforms` — a one-time, non-time-sampled read,
using the same `UsdSkel.Cache`/`XformCache` machinery already proven in
`theatre_py/python/utils/skel_bounds.py`'s `compute_skel_anchor_transform`, generalized to walk a named
chain instead of just the anchor joint). `proportion_ratio = char_chain_length / proxy_chain_length`.

Apply this ratio to the **root/pelvis joint's per-frame world-space translation delta** (frame-to-frame
displacement, not the raw copied local translation) before it's written — this rescales the magnitude of
root motion (stride length, reach distance) to match the production character's actual proportions while
preserving the *shape*/timing of Manny's path, which is exactly the mechanism that makes a naive
rotation-copy's "different limb lengths reach a different real distance" problem tractable at the
root/gross-motion level.

**Required accumulation convention (stated explicitly to close an ambiguity that would otherwise be
silently guessable the wrong way):** scaled per-frame deltas are accumulated into an absolute root
position track starting from the **production character's own rest-pose/scene-placed root position at
frame 0 of the take**, never from Manny's world position. Manny's stage placement and the production
character's placement are independent and not guaranteed to coincide; accumulating from the wrong origin
would produce a plausible-looking but spatially wrong root path (character walks correctly-shaped, wrong
place) with no error to catch it. This is exactly an over-engineering-guard-class ambiguity (an unstated
transform/origin choice with a silently-wrong wrong branch), so it is pinned here rather than left to
implementer judgment.

**Name the limit honestly:** root scaling alone fixes gross path/stride magnitude, but does **not** fix
per-joint drift introduced by rotation-copying through differently-proportioned limb segments (a longer or
shorter thigh/calf swung through the *same* joint angles as Manny still lands the foot in a different
place relative to the now-scaled root) — that residual is what D3 exists to correct. D2 alone is
necessary but not sufficient; it is not presented as a complete fix.

### D3. Per-frame end-effector (contact-joint) corrective re-snap at plant/mark-arrival frames only (Stage 2)

This is the concrete resolution to the open gap — the answer, not a deferred "known limitation."

**Mechanism:**

1. **Capture (C++, during rehearsal, extends the existing per-frame bone-capture loop — no new capture
   infrastructure class, just more fields per frame):** for each joint named in the JSON's `contacts` map,
   record its **world-space location** directly off the live Manny `USkeletalMeshComponent` (e.g.
   `GetBoneLocation(BoneName, EWorldSpace)`) at every captured frame, alongside the existing per-frame
   local joint transforms `FWaypointCaptureWorker` already records. Also record a simple **plant flag**
   per contact joint per frame: planted when that joint's frame-to-frame world displacement is below a
   small velocity threshold (a two-way-door tunable, not escalated — same posture as ADR 26's 500cm
   search-radius constant).

2. **Correction-frame selection — mark-arrival frames are mandatory, but snapped to the nearest real
   plant.** In addition to velocity-based plant detection, every mark's declared arrival frame
   (`FTheatreMarkSection`'s resolved arrival, already carried as structured data in the mark/take model
   per ADR 22 §3.1) is treated as a mandatory correction frame for the relevant contact joint(s) for that
   action type (locomotion actions → both feet; a reach-type action with a `TargetPrimPath` → the reaching
   hand, resolved from the action's own declared type, not guessed).

   **Refinement found under pressure-testing, folded in rather than left as a caveat:** the mark's
   declared frame is authoritative on *intent* (ADR 26 exists precisely because timing can drift from
   frame-exact), but it is not guaranteed that Manny's own rehearsal actually has the contact joint
   planted on that exact captured frame — human rehearsal timing is imprecise by a frame or two even when
   the mark itself is correct. Correcting toward Manny's captured world position at a frame where Manny's
   foot is still mid-swing would nudge the production character toward a non-contact pose, which is worse
   than not correcting at all. The fix: at each mandatory mark-arrival frame, search a small window
   (±3 frames, a two-way tunable, matching the existing velocity-threshold's status) of plant-flagged
   frames captured in step 1; use the nearest plant-flagged frame's captured world position as
   `target_world_position` instead of the literal mark frame's raw captured position. If no plant-flagged
   frame exists inside the window, fall back to the literal mark frame's position **and log a warning** —
   a rehearsal that never actually plants near its own mark is a real data-quality signal worth surfacing,
   not something to silently paper over.

3. **Compute the correction (Python/USD, after D1+D2 have produced the transferred+scaled pose):** write
   the D1+D2 output to a temp/scratch stage bound to the production skeleton; use
   `UsdSkel.SkelQuery.ComputeJointWorldTransforms` (the exact pattern already proven in
   `utils/skel_bounds.py`'s `compute_skel_anchor_transform`, generalized from "the anchor/pelvis joint" to
   an arbitrary named joint — a small, justified extension of existing code, not new machinery) to read
   the contact joint's *actual* resulting world position at each correction frame. Compute
   `delta = target_world_position - actual_world_position`, where `target_world_position` is Manny's
   captured world position for that joint (per step 2, plant-snapped), re-expressed relative to the
   D2-corrected root position for that frame (so the target itself already accounts for D2's root
   rescaling, not raw uncorrected Manny world space).

4. **Apply the correction as a translation-only nudge on the contact joint's declared `char_parent_joint`**
   (e.g. nudge `lower_leg_L`'s local translation, not `foot_L`'s), so the foot/hand's own local orientation
   — already FK-copied from Manny and thus visually consistent with ground/surface contact normal — is
   left untouched. This is a deliberately simple single-joint translate correction, not a full two-bone
   analytic IK solve, justified because D2 already removed the bulk of the magnitude error and this pass
   only mops up small residual drift.

   **Named cost, not swept under the rug:** translating `char_parent_joint`'s local translation is a rigid
   shift of everything below it (the corrected child and its own children move by the same delta with no
   reorientation), which is exactly what keeps the foot's orientation stable — but it is **not** a rigid
   transform of the *parent chain*: it changes the effective length of the segment between
   `char_parent_joint`'s own parent and `char_parent_joint` itself (e.g. the thigh-to-calf segment
   stretches or compresses by `|delta|`). This is a real, visible-in-principle artifact (limb stretch), a
   different failure mode from the foot-orientation "popping" the design already names. It is bounded by
   construction — D2 has already removed the bulk of the magnitude error, so `delta` here is small residual
   drift, and step 5's blending further limits how long the stretched state is visible — but it is not
   zero, and it is a second, independent trigger for the same upgrade path: **if QA finds visible limb
   stretch (not just foot popping), that is grounds to move to a real two-bone analytic IK solve on the
   thigh+calf or upperarm+forearm chain, exactly as already named below.** Two-way door — ship the simple
   default now, do not gold-plate against an artifact that may prove invisible at typical delta magnitudes.

5. **Blend, don't pop:** between correction frames, ease the parent-joint translation nudge in/out over a
   short window (a handful of frames around each correction point, linearly or ease-in/out interpolated)
   so there is no visible positional snap. Outside any blend window, the pose is pure D1+D2 output
   (rotation-copy + scaled root), matching Manny's captured swing-phase shape exactly, which is correct —
   swing frames were never part of the mark-hitting guarantee.

### D4. v1 scope boundary

This mechanism assumes: (a) a biped, human-comparable kinematic topology (clear hip→knee→ankle /
shoulder→elbow→wrist chains) for both Manny and the production character; (b) exactly one designated
contact joint per limb declared in the JSON. Non-biped or radically different-topology production
characters (creature rigs, extra limbs, no clear single "foot") are **explicitly out of v1 scope** — the
JSON schema and single-joint-parent correction do not generalize to them without new work. This is a real,
named boundary, not a "known limitation" footnote — if/when a non-biped character is needed, this ADR's
mechanism needs a follow-up design, not a silent stretch.

---

## Module & service boundaries

- `theatre_py/python/blocklib/apply_bone_map_retarget.py` (new) — D1+D2: loads the per-character JSON,
  validates `schema_version`, does the bone-name FK transfer with rest-pose fallback for unmapped joints,
  applies D2's root-scaling. Pure `pxr`/USD, no `unreal` import (consistent with
  `bind_skel_topology_to_master.py`'s existing pattern).
- `theatre_py/python/blocklib/correct_end_effector_contacts.py` (new) — D3. Consumes D1+D2's output plus
  the captured contact-joint world positions/plant-flags/mark-arrival-frames; performs the corrective
  pass, including the plant-snap window search from D3 step 2.
- `theatre_py/python/blocklib/write_production_skel_anim.py` (new) — final Sdf-level authoring of the
  temp `.usda` SkelAnimation (joint-order-matched to master), replacing the "write the final cache"
  portion of what ADR 22/25 had assigned to C++ `WriteSkelAnimCache`. Feeds the existing, unmodified
  `animlib.create_anim_take` → `load_skel_anim_to_layer` → `activate_take` pipeline exactly as ADR 22
  §4/§5.2 already describes.
- `theatre_py/python/blocklib/bone_maps/<character_code>.json` (new, per-character, hand-authored) — the
  schema above, including `schema_version`.
- `theatre_py/python/utils/skel_rest_pose.py` (new, alongside the existing `utils/skel_bounds.py`) —
  rest-pose chain-length measurement for D2's ratio, and the generalized "world transform of an arbitrary
  named joint" helper D3 needs (generalizing `skel_bounds.py`'s existing `compute_skel_anchor_transform`,
  today hardcoded to the pelvis/hips anchor joint).
- `Source/Theatre` C++: **`WriteSkelAnimCache`'s contract changes** per "What ADR 25 still governs" above
  — it now writes Manny's proxy-space scratch cache only (plus the new contact-joint world-location +
  plant-flag fields), never production-skeleton data. No new C++ module; extends the existing per-frame
  capture pattern `FWaypointCaptureWorker`/`TheatreWaypointTake.cpp` already ships.
- **Build-plan note:** this drops ADR 22 §7 build-plan item 4, "Retarget spike (unreal-engineer): resolve
  AnimNode_RetargetPoseFromMesh vs direct FIKRetargetProcessor call" — that spike is now moot. Replace it
  with: "bone-map JSON schema authored + validated per character before first bake" as the new
  pre-implementation prerequisite.

---

## Rejected alternatives

**(a) Full per-frame two-bone analytic IK on every joint every frame, instead of plant/mark-frame-only
correction.** Rejected as over-engineering for v1: it solves a problem (mid-swing pose drift) that was
never part of the mark-hitting guarantee — marks only assert something about contact frames, and swing
frames are supposed to look like Manny's captured performance, not a re-solved pose. Running IK on every
frame also has no validation target (what would "correct" mean for a frame nothing asserts a constraint
about?) and multiplies the per-frame USD read/write cost across the whole take for no measurable benefit.
Scoping correction to exactly the frames the mark model already knows about is the smaller, justified
mechanism per the over-engineering guard's own logic.

**(b) D2 root-scaling alone, no D3 corrective pass.** Insufficient, not merely "less good." Root scaling
corrects the *magnitude* of gross displacement (stride length, reach distance) by rescaling the pelvis's
translation delta, but it does nothing about the geometry of the limb chains hanging off that root. A
production character with a longer thigh+calf than Manny, driven by the *same joint angles* Manny used,
sweeps through a larger arc and its foot lands at a different point in space relative to the (now
correctly-scaled) root — the joint-angle-preserving rotation copy is exactly what breaks reach distance
per-limb, independent of root scale. Root scaling and per-limb reach are different quantities; fixing one
does not fix the other. This is precisely why D3 exists as a second, independent stage rather than a
tunable added to D2.

**(c) Shipping the naive rotation-copy with no correction at all.** Rejected per the task's own explicit
requirement for a designed mitigation, not a noted limitation. A pure bone-name rotation copy with no
scaling and no end-effector correction is the cheapest possible mechanism and would "work" in the sense of
producing a plausible-looking animation — which is exactly the failure mode this whole ADR exists to
prevent: marks that are supposed to guarantee a foot lands on an X or a hand reaches a prop would silently
miss by however much the two skeletons' proportions differ, with no error, no crash, nothing to catch it
short of a human noticing the foot floating or clipping through the mark. Given the task explicitly framed
this as a gap requiring a designed mitigation, shipping nothing here was never a live option.

---

## Consequences

**Positive**

- No dependency on `.uasset` persistence Theatre doesn't have; the mechanism lives entirely in the
  Python/USD layer this plugin already owns end-to-end, consistent with the "pure Python/USD" instruction
  and with the existing `bind_skel_topology_to_master.py`/`load_skel_anim_to_layer.py` authoring style.
  No new UE anim-graph nodes, no `IKRig`/`IKRetargeter` plugin dependency to allowlist.
  Author bio-mechanically motivated (2-stage: gross scale, then local snap) rather than a single opaque
  retarget call — each stage is independently testable and debuggable against a temp stage.
- Correction is scoped exactly to where the mark-hitting guarantee actually lives (plant + mark-arrival
  frames), keeping the mechanism small and the per-take cost bounded, per the over-engineering guard.
- `schema_version` gives the JSON format a mechanical upgrade path without freezing the schema.

**Negative**

- Hand-authored bone maps are a per-character content cost (rigger/TD time), not free like an
  auto-detected fact (contrast `theatre:skelRootSuffix`). This is inherent to the "no IK Retargeter"
  decision, not a defect of this ADR's design.
- D3's parent-joint-translate correction introduces a small, deliberate bone-length violation (limb
  segment stretch/compress) on corrected frames — bounded by D2 already handling the bulk of the
  magnitude error, but not zero. Named explicitly above as a second trigger (alongside foot-orientation
  popping) for the two-bone-IK upgrade path.
- v1 is biped-only (D4); a non-biped character is a follow-up design, not a drop-in extension.

**Deferred**

- Two-bone analytic IK upgrade path (D3.4) — not built now; triggered only if QA observes visible foot/hand
  popping or visible limb stretch on a shipped character.
- Non-biped topology support (D4) — explicitly out of scope, no timeline attached.
- Exact numeric values for the velocity-plant threshold and the ±3-frame mark-snap window are two-way-door
  tunables to be set during first-character implementation against real capture data, not pinned by this
  ADR.

---

## Ratification checklist (lead)

1. [ ] Confirms IK Retargeter rejection stands on the Verification evidence above (no re-litigation
       needed — this was a forcing ruling, verification only).
2. [ ] Confirms ADR 25 D2 layer-placement inheritance is correctly restated and no change is intended
       there.
3. [ ] Approves the JSON bone-map schema, including the added `schema_version` field and its
       one-way(-ish)/two-way classification above.
4. [ ] Approves D2's root-scaling mechanism and the explicit accumulation-origin convention (production
       character's own rest pose at frame 0, not Manny's).
5. [ ] Approves D3's end-effector correction mechanism as the designed answer to the mark-hitting gap,
       including the mark-frame → nearest-plant-frame snap refinement and the named bone-stretch cost of
       the parent-joint-translate approach.
6. [ ] Approves D4's biped-only v1 scope boundary as an explicit, named limitation.
7. [ ] Acknowledges `WriteSkelAnimCache`'s narrowed C++ contract (proxy-space scratch + contact-joint
       capture only, no production-skeleton output) as a breaking change from ADR 22 §3.2/§7 item 2's
       original sketch.

**Pending record:** awaiting lead sign-off on items 1-7 above; no items currently in dispute.

---

## Amendment (ADR 32, 2026-08-24) — ✅ **RATIFIED 2026-09-02 by ADR 32 Amendment A1.3**

> **STATUS CHANGE, 2026-09-02.** This section was written as a proposal. **The lead has now ratified
> it**, together with all four sub-answers its D9 required. The ratifying text — including the pinned
> multiplication convention, the `RTS_ParentBoneSpace` capture ruling, the `rest_pose` schema
> addition, and the Maya constraint discipline (orient-constrain down the chain, parent-constrain at
> the root only) — is **`32-ADR-...-driving-mechanism.md` § Amendment A1.3**. Read A1.3 alongside this
> section; where they differ, **A1.3 wins.**
>
> Two changes A1.3 makes to what is written below:
> 1. **D1 IS now amended.** The bare local-rotation copy is replaced by delta-from-rest. The
>    "body unchanged pending sign-off" caveat below no longer applies to D1.
> 2. **The "incidental simplification" offered to D3 step 1 is WITHDRAWN.** It rested on the shipped
>    capture being world-space; A1.3 (c) moves capture to `RTS_ParentBoneSpace`, so D3 step 1 must
>    record contact-joint world locations explicitly or derive them from the component transform.
>
> Everything else in this section stands as ratified text. **Nothing here has been compiled or run.**

**Original proposal preamble, retained for the record:** *This entire section is a proposal, not a
decision. Nothing below is settled and no implementation should proceed against it. The body of this
ADR above is unchanged pending sign-off — D1, D2 and D3 are not edited here; this section only records
what ADR 32 D9 proposes to change and why. This ADR is itself still `Proposed`, so a proposal against
a proposal: both need the same signature.*

Source: `32-ADR-proxy-skeleton-gas-scope-and-driving-mechanism.md`, D1 and D9.

### (a) `proxy_rig` is formally `uefn_mannequin`

Per ADR 32 D1 the proxy is `SK_UEFN_Mannequin` / `SKM_UEFN_Mannequin` from the Game Animation Sample.
The bone-map schema's `proxy_rig` field takes the required value **`uefn_mannequin`**, replacing this
ADR's example value `"manny"`. Combined with `schema_version` and the existing load-time hard-reject,
a future proxy change becomes a detected, version-gated migration rather than a silent
reinterpretation of joint names that happen to collide.

The consequential fact, which D1 did not have available when D1 was written: **the proxy is an
externally authored Epic skeleton whose rig convention Theatre does not control and cannot change.**
Its Motion Matching data (~150 `PSD_*` databases over a ~2.73 GB animation library) is bound to it.
Theatre's own convention is the Maya rig — forward +Y, right −X, up +Z, hard-coded at
`theatre_py/python/querylib/get_prim_basis_vectors.py:76-79` — and the ratifying note for that
convention says a +X-forward UE game rig must be fixed **in the asset**, which is exactly what is
impossible here.

### (b) PROPOSED amendment to D1 — delta-from-rest transfer

**The problem.** D1 specifies a bare per-frame local-rotation copy with **no rest-basis alignment
term**. That is correct only if proxy and production joint local frames agree. D1 could reasonably
assume that while "Manny" was an unnamed, notionally in-house rig; it cannot assume it against an
external skeleton Theatre does not own.

**D2 and D3 do not mitigate this, and the reason matters.** D2 rescales the root/pelvis joint's
per-frame world-space translation *delta* only. D3 applies a *translation-only* nudge to the contact
joint's declared `char_parent_joint` and explicitly leaves the contact joint's own local orientation
untouched. **Neither stage touches joint orientation anywhere.** A local-frame basis mismatch is a
constant rotational offset on every joint on every frame, so it passes through D2 and D3 entirely
uncorrected. D1's missing term is not partially covered downstream — it is wholly uncovered. ADR 29
D3 step 4 already half-concedes the issue ("joint local rotation axis convention … differs by
rig/DCC export") while D1 has no matching term.

**Proposed fix:**

```
local_char[j][t] = rest_char[j] * (rest_proxy[j]^-1 * local_proxy[j][t])
```

Transfer the proxy joint's *deviation from its own rest pose* into the production joint's rest frame,
rather than copying an absolute local rotation across two unrelated bases. No new data source is
needed: D1 already requires reading the production skeleton's `restTransforms`/`bindTransforms` for
its unmapped-joint rule.

**The multiplication convention must be pinned in the ratified text, not left to the implementer.**
As written the formula is convention-ambiguous: USD's `Gf` types are row-vector / pre-multiplying, so
in USD order the deviation term reads `local_proxy * rest_proxy^-1` and the composition reads
`(…) * rest_char`, while UE's `FQuat`/`FTransform` composition reads the other way round. **Both
readings compile, both produce plausible-looking animation, and only one is right.** This is the
silently-wrong-output shape; the ratifying decision states the convention and the order explicitly.

**Honest limitation, stated unprompted.** This is exact only when both rest poses represent the same
*semantic* pose. An A-pose proxy against a T-pose production character has that difference absorbed
as deviation-from-own-rest, which is usually but not always the intent. It is a large improvement
over an unaligned copy; it is **not** a general retarget solution and does not recover what an IK
retargeter would have given.

**Recommendation:** the bone-map JSON records each skeleton's rest-pose type (e.g.
`rest_pose: "a_pose" | "t_pose"` on both `proxy_rig` and the character) so a mismatch is at least
*detectable* and a future version-gated correction becomes possible. Additive to the schema.

**Mitigating fact, stated fairly:** the proxy never becomes a USD prim, so `get_prim_basis_vectors`
is never called on it. The conflict is confined to the UE-side proxy → production rotation transfer;
it does not reach the USD basis tool or Theatre's Maya-convention ruling for USD prims.

### (c) SEPARATE gap — local-versus-world capture contradiction

**This is not the same bug as (b) and must not be folded into it.** D1 specifies copying **local**
joint rotations and narrows `WriteSkelAnimCache` to capture proxy-space per-frame **local** joint
transforms. Shipped code captures **world** transforms: `TheatreWaypointTake.cpp:257` calls
`GetBoneTransform(BoneName)`, and `SkinnedMeshComponent.h:1516` defaults that overload to
`RTS_World`. Nobody has reconciled the two.

Writing a world-space rotation into a `UsdSkelAnimation`'s `rotations` array — which is
parallel-indexed **local** joint data — stores a fully-composed pose as if it were local. The result
is plausible-looking, grossly wrong animation with **no error raised anywhere in the chain.**

Fix: capture with `RTS_ParentBoneSpace` (`SceneComponent.h:51`) for the transfer input, **or** convert
explicitly at the boundary. **Pick one and pin it in the ratified text** — both readings compile and
only one is right, so this cannot be left to the implementer.

### (d) Incidental simplification to D3

Because the shipped capture is already world-space (`TheatreWaypointTake.cpp:257`,
`SkinnedMeshComponent.h:1516`), **D3 step 1's "record contact-joint world locations" needs no new
position field** — only the per-frame plant flag. D3 gets slightly cheaper. This holds regardless of
how (c) is decided for the *transfer* input, provided the contact capture and the transfer capture
are allowed to use different spaces; if the ratified answer to (c) is a single global capture space,
this simplification is withdrawn and D3 needs the world position recorded explicitly.

### Ratification checklist for this amendment only

1. [ ] **(a)** `proxy_rig` becomes a required `uefn_mannequin`, replacing the example `"manny"`;
       the proxy is accepted as an externally authored skeleton Theatre cannot modify.
2. [ ] **(b)** Adopt delta-from-rest transfer as an amendment to D1 — yes or no.
3. [ ] **(b′)** If yes: **which multiplication convention and order** the ratified text pins
       (USD row-vector `local_proxy * rest_proxy^-1 * rest_char`, or the UE-order equivalent).
       Silently-wrong-output fork; must be answered explicitly, not inherited from the formula's
       written order.
4. [ ] **(b″)** Whether `rest_pose` (`a_pose`/`t_pose`) is added to the bone-map schema, and
       acknowledgement that the A-pose-versus-T-pose limitation is **unmeasured** for
       `UEFN_Mannequin` and for every production character (ADR 32 open item 4).
5. [ ] **(c)** Which fix for the local-versus-world capture contradiction: `RTS_ParentBoneSpace` at
       capture, or an explicit boundary conversion. Also a silently-wrong-output fork.
6. [ ] **(d)** Whether D3 step 1 drops the world-position field, contingent on the answer to (c).
7. [ ] Acknowledges that **the body of this ADR is unamended pending the above**, and that ADR 32's
       D9 makes no claim of compile or runtime verification — the user owns builds.

> **Ratification record:** _pending._
