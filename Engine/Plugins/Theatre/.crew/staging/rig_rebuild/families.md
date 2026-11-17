# Rig families (9 characters, rebuild_rig.py unchanged, all 9 ran clean)

| Family | Characters | Joints | Face | Fingers | Twist/Part |
|---|---|---|---|---|---|
| R (ribbon face) | rudra | 341 | full ribbon face (FaceJoint_M, Cheek/Nose/Lip/Brow/Lid/Tongue0-3, EyeJoint, JawJoint) | metacarpal Finger0 (Index/Middle/Ring/Pinky), NO Cup | 22 |
| S (standard, Eye+Jaw) | maleA maleC maleD femaleB femaleC femaleD | 95 (identical paths) | Eye_L/R + EyeEnd, Jaw_M + JawEnd | Cup_L/R palm, NO Finger0 | 22 |
| S-maleB | maleB | 93 | one eye only (Eye_R, EyeEnd_R), Jaw_R | Cup | 22 |
| S-femaleA | femaleA | 89 | NO face joints (no Eye/Jaw) | Cup | 22 |

Differences vs family S:
- maleB: centre chain is named with _R suffix (Neck_R, NeckPart1/2_R, Head_R, HeadEnd_R, Jaw_R, JawEnd_R) instead of _M; Eye_L/EyeEnd_L missing. Looks like a source naming error, not a different layout; rename before any shared retarget.
- femaleA: missing Eye_L/R, EyeEnd_L/R, Jaw_M, JawEnd_M (6 joints). Otherwise identical to S.
- rudra vs S: +~250 face joints, +8 Finger0, -Cup_L/R, -Eye_*/Jaw_M/EyeEnd_*; same body/Part chains.

## Per-character
| Char | Joints | Meshes kept | Dropped hidden | Worst vertex err cm | Mean err cm | Worst mesh |
|---|---|---|---|---|---|---|
| rudra | 341 | 17 | 8 | 2.701 | 0.0067 | body_geo |
| maleA | 95 | 19 | 21 | 4.528 | 0.0140 | c_lungi_geo |
| maleB | 93 | 20 | 20 | 3.845 | 0.0155 | c_cloth_geo |
| maleC | 95 | 19 | 19 | 3.498 | 0.0131 | c_pant_geo |
| maleD | 95 | 19 | 20 | 3.406 | 0.0105 | c_pant_geo |
| femaleA | 89 | 22 | 22 | 4.935 | 0.0077 | c_saari_geo |
| femaleB | 95 | 29 | 1 | 2.413 | 0.0086 | c_dupata |
| femaleC | 95 | 18 | 18 | 3.252 | 0.0029 | body_geo |
| femaleD | 95 | 23 | 23 | 3.920 | 0.0107 | saree |

Worst = max of bind/pose max_cm per mesh (cloth, saree, lungi drive it); mean = average of per-mesh pose means. No warnings in any rebuild_log.txt (grep warn/uv/missing: none), no unhandled deformers, no duplicate/bad USD joint names, USD bind-vs-rest 0.0 cm.

## Lead ruling 2026-11-17
- S is the standard; its UE retarget setup is built first. R (rudra) gets its own small setup (same body/Part names).
- maleB and femaleA are dropped from v1 ("forget about the two"). Their outputs stay on disk; they return only if the source rigs are fixed to the S layout.
