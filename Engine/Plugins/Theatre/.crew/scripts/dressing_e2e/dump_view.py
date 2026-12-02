"""Print the open dressing proposal's script-prop fields and the seed warnings (doc 140 visual run, hem sc14)."""
import json

from theatre_py.python.assetlib import _dressing_lookup as lookup
from theatre_py.python.stagelib import _dressing_proposal as dp

STAGE = r"C:\projects\hem\publish\sequences\sc14\sc14_scene.usda"

view = dp.get_view(STAGE)
rows = [{k: e.get(k) for k in ("code", "in_script", "registry_asset_id", "catalog_category", "published")}
        for e in view.get("entries", [])]
print("DRESSING_VIEW_DUMP " + json.dumps({"warnings": view.get("warnings"), "rows": rows}, indent=1))

# What the registry actually calls the props (same read seed uses), Leon ones only.
try:
    known = dp._warehouse_lookup()
except Exception as exc:  # noqa: BLE001
    known = f"lookup failed: {type(exc).__name__}: {exc}"
if isinstance(known, dict):
    ids = sorted(a for a in (known.get("registry_asset_ids") or []) if "leon" in a)
    print("DRESSING_REGISTRY_LEON " + json.dumps({"configured": known.get("configured"), "room": known.get("room"),
                                                    "leon_ids": ids, "warnings": known.get("warnings")}, indent=1))
else:
    print(f"DRESSING_REGISTRY_LEON {known!r}  (module attrs: {[n for n in dir(lookup) if not n.startswith('__')]})")
