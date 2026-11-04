import nuke
import os, sys
D = os.path.dirname(os.path.abspath(sys.argv[0])) if len(sys.argv) < 2 else sys.argv[1]
def run(fname, matte_list, label):
    r = nuke.nodes.Read(file=D + "/" + fname)
    c = nuke.nodes.Cryptomatte(inputs=[r])
    c["matteList"].setValue(matte_list)
    c.forceValidate()
    layers = c["cryptoLayerChoice"].values()
    ch = c["matteOutput"].value()
    vals = [round(nuke.sample(c, "rgba.alpha", x + 0.5, 16.5), 3) for x in (5, 30, 31, 33, 50)]
    print("RESULT %-34s layers=%s matteOut=%s alpha@x5,30,31,33,50=%s" % (label, layers, ch, vals))
    keys = [k for k in r.metadata().keys() if "cryptomatte" in k]
    print("   meta keys:", sorted(keys)[:6])
    nuke.delete(c); nuke.delete(r)

B = "/world/sq01/chr/baahu1"; G = "/world/sq01/prp/grocka1"
run("crypto_manifest.exr",   B,               "manifest, typed baahu1")
run("crypto_manifest.exr",   G,               "manifest, typed grocka1")
run("crypto_manifest.exr",   B + ", " + G,    "manifest, both")
run("crypto_manifest.exr",   '"' + B + '"',   "manifest, quoted baahu1")
run("crypto_manifest.exr",   "/world/sq01/chr/nobody", "manifest, unknown name")
run("crypto_nomanifest.exr", B,               "NO manifest, typed baahu1")
run("crypto_nomanifest.exr", G,               "NO manifest, typed grocka1")
