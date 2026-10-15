# 77a — BP_TheatreCharacter P1 rewire: pin-by-pin (LEAD content edit)

Status: for the lead, 2026-10-09 (unreal-engineer). Slice P1 of doc 77. C++ seam: `ATheatreCharacterProxy`
(`Source/Theatre/Public/Actors/TheatreCharacterProxy.h`, block "P1 PAWN STATE SEAM"). Asset:
`/TheatreLocomotion/Blueprints/BP_TheatreCharacter` (`Plugins/TheatreLocomotion/Content/Blueprints/BP_TheatreCharacter.uasset`).

Sources: the name tables of `BP_TheatreCharacter`, `BPI_SandboxCharacter_Pawn`, `E_MovementMode`,
`SandboxCharacter_Mover` (GASP's reference pawn) and `SandboxCharacter_Mover_ABP`, plus the S1-V-mode run log
(`TheatreEditor-backup-2026.10.09-16.01.28.log`). A name table holds names, not wires, so anything about which node
feeds which pin is marked **UNVERIFIED** unless a runtime log or an earlier lead-verified record shows it.

## 0. Before you open it

- **No cast is needed.** `BP_TheatreCharacter`'s parent class IS `/Script/Theatre.TheatreCharacterProxy` (name
  table: `ParentClass`, `NativeParentClass`). Inside `Get_PropertiesForAnimation` the new getters show up under
  **Theatre | Animation** with Target = self. A "Cast To TheatreCharacterProxy" node would only add a node.
- **The new getters are NOT Thread Safe on purpose** (the header explains why). `Get_PropertiesForAnimation` is a BPI
  implementation and is not marked Thread Safe today: there is no `BlueprintThreadSafe` string in either the BP or the
  BPI name table. **Do not tick "Thread Safe"** on it. If the compiler says "Non-thread safe function ... called from
  thread-safe graph", stop and tell me rather than working around it.
- `E_MovementMode` values, from the S1-V-mode log: `NewEnumerator4=OnGround(0)`, `NewEnumerator5=InAir(1)`,
  `NewEnumerator6=Sliding(2)`, `NewEnumerator7=Traversing(3)`, `NewEnumerator9=Ragdoll(4)`, `NewEnumerator10=Flying(5)`.
  You pick them by display name in the editor, so the numbers matter only for reading logs.

## 1. Function `Get_PropertiesForAnimation` (graph of the same name; BPI `BPI_SandboxCharacter_Pawn`)

Today: `FunctionEntry -> Make S_CharacterPropertiesForAnimation (K2Node_MakeStruct) -> FunctionResult (Return Value)`.
The struct has 19 fields. In pin order: InputState, MovementMode, Stance, RotationMode, Gait, MovementDirection,
ActorTransform, Velocity, InputAcceleration, CurrentMaxAcceleration, CurrentMaxDeceleration, OrientationIntent,
AimingRotation, JustLanded, LandVelocity, SteeringTime, GroundNormal, GroundLocation, BasedMovementDelta.

Exactly **three pins** change. Leave every other pin as it is.

| Pin on Make S_CharacterPropertiesForAnimation | Today | New |
|---|---|---|
| **Movement Mode** (`MovementMode_2_5EAAF2DE...`) | LITERAL `NewEnumerator4` = **OnGround**. Verified: the pin default in the name table is `NewEnumerator4`, and the S1-V-mode log shows the fetch delivering `OnGround(NewEnumerator4=0)` 95 of 95 times. | `Is Traversing` (self) -> **Select** -> pin |
| **Velocity** (`Velocity_19_E4BA1C9D...`) | `Nav Driver` -> `Get Planar Velocity` -> pin. Lead-verified in CHECKPOINT-2026-09-22 ("NavDriver getters: Velocity, ..."); `CallFunc_GetPlanarVelocity_ReturnValue` is in the table. | `Get Anim Velocity` (self) -> pin |
| **Ground Location** (`GroundLocation_62_08A0EA40...`) | `Nav Driver` -> `Get Ground Location` -> pin. Same sources; `CallFunc_GetGroundLocation_ReturnValue`. | `Get Anim Ground Location` (self) -> pin |

**UNVERIFIED:** whether `Nav Driver` comes from the inherited component variable (`K2Node_VariableGet`, display "Nav
Driver") or the `GetNavDriver` call. Both node types are in the table. It doesn't matter for this edit: you only
re-source the two output wires.

### Exact node chains

**A. Movement Mode (2 nodes)**
1. Right-click in the graph and add **Is Traversing** (Theatre | Animation). Target = self. Output: bool.
2. Add a **Select** node. Drag its **Return Value** onto the Make struct's **Movement Mode** pin first. That types the
   options as E_MovementMode and replaces the `OnGround` literal.
3. Wire **Is Traversing -> Return Value** into the Select's **Index**. The options become **False** / **True**.
4. Set **False = OnGround** and **True = Traversing**.

Why a bool and a Select, and not a byte plus Byte-to-Enum: the byte would hard-code Traversing = 3 in C++, and a
reordered GASP enum would then map wrongly with no error. Here you pick the entries by name.

**B. Velocity (1 node)**
1. Break the wire `Get Planar Velocity -> Velocity`.
2. Add **Get Anim Velocity** (Theatre | Animation), Target = self, and wire **Return Value -> Velocity**.
3. Delete `Get Planar Velocity` only if nothing else is wired to it. **UNVERIFIED:** the table shows a single
   `CallFunc_GetPlanarVelocity_ReturnValue`, which means one node, but not how many pins it feeds.

**C. Ground Location (1 node)**
1. Break the wire `Get Ground Location -> Ground Location`.
2. Add **Get Anim Ground Location**, Target = self, and wire **Return Value -> Ground Location**.
3. Same deletion rule as B. **Ground Normal stays on `Get Ground Normal`** (not in P1's scope).

Compile and save. With the override unset, the three getters return exactly what these pins received before the edit:
- `IsTraversing` false -> Select -> OnGround, the old literal;
- `GetAnimVelocity` = `NavDriver->GetPlanarVelocity()`;
- `GetAnimGroundLocation` = `NavDriver->GetGroundLocation()`.

So a bake that never sets the override (every GenAnim bake) is unchanged. Verify run 4 proves it.

## 2. `IsPlayingRootMotion`: no pin, and why

- It is **not a field** of `S_CharacterPropertiesForAnimation` (19 fields above, none named that).
- It is the parameter of the BPI function **`Set_IsPlayingRootMotion(IsPlayingRootMotion)`**: a SETTER **into** the
  pawn, in the BPI's "Setters" category with `Set_CharacterInputState` and `Set_PhysicsProfile`.
- **Where it is implemented in BP_TheatreCharacter:** as an interface **event** in the **EventGraph**
  (`K2Node_Event_IsPlayingRootMotion` is its output-pin property in the ubergraph). There is no `IsPlayingRootMotion`
  variable in the BP, so the event stores nothing. **UNVERIFIED:** whether anything is wired after it. Nothing can
  be stored without a variable, so at most it drives a call.
- **GASP:** `SandboxCharacter_Mover` implements the same event and **does** keep a member variable
  `IsPlayingRootMotion`.
- **Who calls `Set_IsPlayingRootMotion`:** a byte search of `TheatreLocomotion/Content/Blueprints/**` finds the name
  only in the BPI and the three implementers (BP_TheatreCharacter, SandboxCharacter_Mover, SandboxCharacter_CMC).
  **The locomotion ABP neither calls it nor reads the pawn's flag.** The caller is **UNVERIFIED**: it is outside
  `Blueprints/`, or there is none.
- **Consequence:** wiring `GetIsPlayingRootMotion` anywhere in BP_TheatreCharacter changes nothing the ABP sees.
  **No BP change for it in P1.** The C++ getter exists for C++/BP consumers. Doc 77 §P1's "IsPlayingRootMotion from the
  new getters" assumed a struct pin that does not exist.

## 3. Also reads the pawn (expect a behaviour change, not a bug)

`BP_NotifyState_MontageBlendOut` calls `Get_PropertiesForAnimation` (byte search). After the rewire it sees
**Traversing** during the vault, where today it sees OnGround. Its "Force Blend Out" stop at pos 1.3141 / 1.3194 may move.
That is P4's territory (the vault's airborne hand-off). Note the `VAULT RECLAIM ... pos` in verify run 1 against 1.3194.

## 4. How you know it worked (the spike says so; it is not silent)

With `pawnstate=seam` (the default), every montage run logs:
- `PAWN-STATE [A] SET at the first MONTAGE step ...` (what the seam reports, and what the driver would have reported);
- `PAWN-STATE [A] ABP READ-BACK step ...`: the ABP's own `CharacterProperties` MovementMode / Velocity /
  GroundLocation against what the seam wrote the step before. It ends `-> BP_TheatreCharacter reads the seam.`, or
  it names the MISMATCH pin. A pin left on its old source shows up here;
- `PAWN-STATE [A] CLEARED at RECLAIM ...` with mismatch counts over every montage step, which must be 0 / 0 / 0.

Plus the existing gates: `POSE-VS-CLIP ABP-GATES` should read WorldZDamper / SlopeWarping / FootPinning **false**
during the montage and true after RECLAIM, as in the S1-V-mode run, but now WITHOUT `abpforce`.
