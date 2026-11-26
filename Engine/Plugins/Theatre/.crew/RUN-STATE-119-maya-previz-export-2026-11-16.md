# Run: 119 Maya previz export - ungated slice, 2026-11-16

(Previous run's ledger archived verbatim at RUN-STATE-110-show-sync-design-2026-11-11.md.)

Location (provisional): .crew/staging/maya_previz_export/  - see its README.md
House rules: no git; never build/run Unreal; do not edit theatre_py or plugin Source/; code-reviewer OFF until lead has tested.

## Steps
1. Architect: doc 120 + decision list - DONE (.crew/design/120-architecture-maya-previz-export-checker-and-package.md)
2. Core modules (structure, scene_model, findings, units, checker, context) - DONE
3. Maya adapter (snapshot, selection, groups, context_node, ui) - DONE (ui.py not exercised by tests)
4. Core tests (pytest, Python313) - DONE, 109 passed
5. Maya tests (unittest under mayapy 2026) - DONE, 13 passed
5b. Review-note fixes (matrix unit stamp, world-side Z-up for cameras, resolver env tests) - DONE
   - SceneSnapshot.matrix_linear_unit (adapter stamps "cm": measured getAttr .matrix[12]=200.0 with UI unit m, translateX=2)
   - units.zup_to_yup_world_matrix (cameras) added beside zup_to_yup_matrix (assets; which one = doc 120 decision a)
   - context._s treats whitespace-only env as absent; test that env container can never give sequence_layout
   - core pytest 118 passed, maya unittest 14 passed, ruff E,F,W clean at line-length 140 (pre-existing E501 in checker.py above 120)
6. Lead decisions - PENDING
   a. manifest/package schema
   b. code home
   c. checker rule set (every rule/severity/wording is a PROPOSAL)
   d. scope/shot pick-list source

BLOCKED until step 6 (a)-(d) is decided: package writer, Export button, Theatre import.

## Build state
All files written under staging/maya_previz_export. ruff E,F,W clean; B/UP style nits only (zip strict, quoted annotation, socket.timeout alias).

## Gates
- core pytest: 118 passed
- maya unittest: 14 passed (mayapy standalone started fine)
- code-reviewer: OFF (house rule)
