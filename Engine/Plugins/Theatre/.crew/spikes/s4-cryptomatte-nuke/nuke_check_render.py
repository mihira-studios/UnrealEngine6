"""Check a real Theatre shot-render EXR in Nuke: list its Cryptomatte mattes and how much of the frame each one covers.

    "C:\\Program Files\\Nuke17.1v2\\Nuke17.1.exe" -t nuke_check_render.py <frame.exr> [step]

For every matte in the manifest it types the name into a native Cryptomatte node (exactly what a compositor does) and
samples the matte on a grid. Pass = the manifest holds prim-path names, not only "default". A slot off-screen shows 0%; that is reported, not failed.
"""
import json
import sys

import nuke

path = sys.argv[1].replace("\\", "/")
step = int(sys.argv[2]) if len(sys.argv) > 2 else 8

read = nuke.nodes.Read(file=path)
meta = read.metadata()
w, h = read.width(), read.height()
print("FILE", path, "%dx%d" % (w, h))
print("LAYERS", sorted({c.split(".")[0] for c in read.channels()}))

manifests = {k: v for k, v in meta.items() if k.endswith("/manifest") and "cryptomatte" in k}
if not manifests:
    print("FAIL no Cryptomatte manifest in the metadata")
    sys.exit(1)

for key, raw in manifests.items():
    base = key[: -len("/manifest")]
    print("CRYPTO", base, "name=%s" % meta.get(base + "/name"), "hash=%s" % meta.get(base + "/hash"))
    names = sorted(json.loads(raw).keys())
    crypto = nuke.nodes.Cryptomatte(inputs=[read])
    for name in names:
        crypto["matteList"].setValue(name)
        crypto.forceValidate()
        hits = 0
        total = 0
        for y in range(0, h, step):
            for x in range(0, w, step):
                total += 1
                if nuke.sample(crypto, "rgba.alpha", x + 0.5, y + 0.5) > 0.001:
                    hits += 1
        cover = 100.0 * hits / max(total, 1)
        slot = name.startswith("/world/") and name.count("/") == 4
        print("MATTE %-45s %6.2f%% of frame%s" % (name, cover, "  (slot)" if slot else ""))
    only_default = names == ["default"]
    print("RESULT", "FAIL only 'default' (no component resolved to a prim)" if only_default else "PASS %d matte(s)" % len(names))
