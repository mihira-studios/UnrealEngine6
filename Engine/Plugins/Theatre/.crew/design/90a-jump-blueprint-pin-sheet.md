# 90a — BP_TheatreCharacter jump edit: pin-by-pin (LEAD content edit)

Status: for the lead, 2026-10-13 (unreal-engineer). Doc 90 §2.2 item 3; doc 89 ruling 2026-10-13 (late): "the lead will make the
Blueprint in-air edit". C++ seam: `ATheatreCharacterProxy` (`Source/Theatre/Public/Actors/TheatreCharacterProxy.h`, block
"JUMP SEAM"). Asset: `/TheatreLocomotion/Blueprints/BP_TheatreCharacter`
(`Plugins/TheatreLocomotion/Content/Blueprints/BP_TheatreCharacter.uasset`). Same style as doc 77a.

Sources: the name table of `BP_TheatreCharacter.uasset` (dated 2026-10-11, read 2026-10-13) and doc 77a / doc 78 §4.1. A name table
holds names, not wires: anything about which node feeds which pin is **UNVERIFIED** unless it says where it comes from.

## 0. Before you open it

- **Needs the new C++ first.** The three getters below exist only in a build with this round's C++. Open the Blueprint after that
  build, or the nodes will not be in the menu.
- **No cast is needed** (doc 77a §0): the parent class IS `TheatreCharacterProxy`. The getters are under **Theatre | Animation**,
  Target = self.
- **The getters are NOT Thread Safe on purpose** (same reason as IsTraversing / IsRagdoll - doc 77a §0). Do not tick "Thread Safe" on
  `Get_PropertiesForAnimation`. If the compiler says "Non-thread safe function ... called from thread-safe graph", stop and tell me.
- `E_MovementMode` entries by display name: OnGround, **InAir**, Sliding, Traversing, Ragdoll, Flying. You pick them by name; the
  numbers never matter.

## 1. Function `Get_PropertiesForAnimation` (graph of the same name; BPI `BPI_SandboxCharacter_Pawn`)

What the name table shows today (2026-10-11 asset): the graph calls `IsTraversing` and `IsRagdoll` (both `CallFunc_..._ReturnValue`
entries present) and has `K2Node_Select` nodes - i.e. the doc 77a and doc 78 §4.1 edits are in. The struct pins **Just Landed**
(`JustLanded_35_E546D46D...`) and **Land Velocity** (`LandVelocity_40_AD6ED73D...`) exist on the Make node with **no** getter wired
(there is no `CallFunc_*Land*` entry). How many Select nodes and their exact nesting: **UNVERIFIED** (one name entry covers every
instance); doc 78 §4.1 specified "a second Select over the IsTraversing one: Is Ragdoll true -> Ragdoll, else the old value".

Exactly **three pins** change on `Make S_CharacterPropertiesForAnimation`. Leave every other pin as it is.

| Pin | Today | New |
|---|---|---|
| **Movement Mode** | Select(Is Ragdoll) -> [True: Ragdoll, False: Select(Is Traversing) -> OnGround / Traversing] (doc 78 §4.1) | the same chain with **one more Select for Is In Air** between the Ragdoll Select and the Traversing Select (A) |
| **Just Landed** | unwired (Make-struct default) | `Get Anim Just Landed` (self) -> pin (B) |
| **Land Velocity** | unwired (Make-struct default) | `Get Anim Land Velocity` (self) -> pin (C) |

## 2. Exact node chains

**A. Movement Mode (2 nodes)**
1. Find the Select whose **Index** is fed by **Is Ragdoll**. Its **False** option is fed by the Select whose Index is **Is Traversing**.
2. Add **Is In Air** (Theatre | Animation), Target = self. Output: bool.
3. Add a **Select** node. Drag its **Return Value** onto the Ragdoll Select's **False** option first (this types its options as
   E_MovementMode and breaks the old wire into that False option).
4. Wire **Is In Air -> Return Value** into the new Select's **Index**. Its options become **False** / **True**.
5. Set **True = InAir** (pick by name).
6. Wire the **Traversing Select's Return Value** (the wire you just displaced) into the new Select's **False** option.

Result: Ragdoll over InAir over Traversing over OnGround. Why that order: Ragdoll is keyed on the physics (IsRagdoll), the other two on
the one seam Mode value, so InAir and Traversing are never true together; Ragdoll stays outermost as doc 78 placed it.
**If the chain in the asset is ordered differently** (e.g. Traversing outermost), put the InAir Select anywhere in it: the rule is
"each Select's False passes the next one's value; the innermost default is OnGround", and C++ never sets InAir together with
Traversing. Only Ragdoll must stay outermost.

Why a bool and a Select, not a byte (doc 77a §A): a byte would hard-code `InAir = 1` in C++; you pick the entry by name here.

**B. Just Landed (1 node)**
1. Add **Get Anim Just Landed** (Theatre | Animation), Target = self.
2. Wire **Return Value -> Just Landed**.

**C. Land Velocity (1 node)**
1. Add **Get Anim Land Velocity** (Theatre | Animation), Target = self.
2. Wire **Return Value -> Land Velocity**.

Compile and save.

## 3. Why every existing bake is unchanged

With no jump active the three getters return exactly what the pins received before the edit:
- `IsInAir` false -> the new Select passes the old value through;
- `GetAnimJustLanded` false and `GetAnimLandVelocity` zero = the defaults of an unwired bool / vector pin.

**UNVERIFIED and worth a glance while the Make node is open:** that the Just Landed / Land Velocity pins carry their plain defaults
(false / 0,0,0) today. If either shows a typed-in value, tell me before compiling - replacing it would change every bake.

Nothing else reads the new values: GASP's ABP (`SandboxCharacter_Mover_ABP`) already reads `CharacterProperties.JustLanded` /
`LandVelocity` (doc 90 §1.2) - **no edit to the ABP**. `BP_NotifyState_MontageBlendOut` also calls `Get_PropertiesForAnimation`
(doc 77a §3): during a jump it would see InAir, but no montage plays during an ABP-path jump.

## 4. The C++ names (for searching the node menu)

| Node | C++ | Returns |
|---|---|---|
| Is In Air | `ATheatreCharacterProxy::IsInAir()` | true while a ballistic jump owns the root (seam Mode InAir) |
| Get Anim Just Landed | `ATheatreCharacterProxy::GetAnimJustLanded()` | true for the landing pulse after touchdown (`landpulse=` fetches in the spike) |
| Get Anim Land Velocity | `ATheatreCharacterProxy::GetAnimLandVelocity()` | world cm/s over the last airborne step (Z negative on a landing); latched until the next landing |

The C++ enum value `ETheatrePawnModeOverride::InAir` is NOT read by the Blueprint (same rule as Traversing / Ragdoll).

## 5. How you know it worked (the spike says so; it is not silent)

Run the jump spike (test list step 2). At the end of each run:
- `J-P1 [A] seam read-back: ... airborne fetches N (expected InAir; read back on N) | landing-pulse fetches 1 (JustLanded + LandVelocity.Z
  read back on 1) | mismatches: MovementMode 0, JustLanded 0, LandVelocity.Z 0 ... -> PASS` = the edit is live.
- Without the edit (or with a pin left out) the run still completes, and you get an ERROR line naming the pin:
  `J-P1 [A] FAIL: the ABP read MovementMode 'On Ground' while the seam said InAir -> ... MAKE THE BLUEPRINT EDIT FIRST
  (.crew/design/90a-jump-blueprint-pin-sheet.md, section 2 A)`, and the same for **Just Landed** (section 2 B) and **Land Velocity**
  (section 2 C). J-P2 then reads "NOT JUDGED".
- `chain=montage` does not depend on this edit (it reports Traversing through the doc 77a wiring).
