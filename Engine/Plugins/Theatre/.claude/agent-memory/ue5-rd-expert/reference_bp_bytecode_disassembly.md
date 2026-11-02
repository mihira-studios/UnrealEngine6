---
name: bp-bytecode-disassembly
description: Uncooked BP uassets carry COMPILED Kismet bytecode per UFunction export - disassemble it to read exact BP logic + literals (beats name-table greps)
metadata:
  type: reference
---

Uncooked Blueprint `.uasset`s (e.g. GASP content under `Engine/Plugins/TheatreLocomotion/Content`) serialize the generated class's
UFunction exports WITH their Kismet script. That gives the exact graph logic, call order, branch structure and numeric literals
(EX_DoubleConst 0x37, EX_FloatConst 0x1E, EX_NameConst ...) - far more than name-table greps ("wires are not readable" is wrong).

How (2026-10-12, used to resolve doc 78 Q1-Q4):
- Parse the package summary/name/import/export tables (an old `pkg.py` helper did it; 5.8 export entry stride 112 bytes).
- For a `Function` export: script = the bytes ending 12 bytes before the export end (FunctionFlags + EventGraphFunction +
  CallOffset follow it); the two int32s before it are (in-memory size, on-disk size); last script byte is EX_EndOfScript 0x53.
- On disk: FField refs = FFieldPath (int32 n, n x FName(8), int32 owner); UObject refs = FPackageIndex int32; FName = 8 bytes.
  In memory: field/object ptr 8, FScriptName 12 - track that delta to map JUMP / PUSHFLOW / LatentActionInfo linkage targets
  (they are IN-MEMORY offsets). Validation: END's memory offset == memsize - 1.
- Event stubs (e.g. `NPC_GetupCheck`) just call ExecuteUbergraph(N): N is the memory offset of the event's code in the ubergraph.
- AnimStateTransitionNode CrossfadeDuration etc. are tagged props: tag = Name(8) Type(8) innerCount(4) Size(4) Flags(1) value.

Related: [[gasp-ragdoll-rules-from-bytecode]].
