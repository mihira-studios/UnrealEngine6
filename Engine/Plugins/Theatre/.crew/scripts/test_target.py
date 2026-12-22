# The shot the live test scripts run on (lead, 2026-10-13: "start on a fresh shot in sc_02 ... target that for further
# testing from here on"). sc_02 sh002 had no takes or animation when chosen. Change it HERE, not in each script.
#
# NOT used by the GenAnim gate (take /world/sc_02/takes/scaler_1/genAnim_9d16accf, md5 5bc2920f): that take lived in the OLD
# sc_02 and is archived (path below); it is not in the rebuilt sc_02. Older one-off scripts (ba3b_*, re*_*, b3_*, x5_*) name
# shots / characters of the old sc_02 and will not find them.
STAGE = "C:/projects/cor/publish/sequences/sc_02/sc_02_scene.usda"
SHOT = "sh001"  # 2026-11-23: lead cleared sc_02 and rebuilds it with ONE shot ("gear all tests for sc_02 to sh001"). The old sc_02 (incl. the GenAnim gate take) is archived at C:/projects/_archive/cor_sc_02_genanim_gate_2026-11-23/
