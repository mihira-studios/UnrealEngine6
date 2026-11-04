"""Build test EXRs laid out like a Theatre shot render with Unreal's Object ID pass, matte names = slot prim paths.

Layout mirrors MRQ multi-part output after Theatre's convention rewrite:
  part beauty (HALF R,G,B,A), part depth (FLOAT depth.Z),
  parts <Layer>00..02 (FLOAT R,G,B,A = id,cov,id,cov), Cryptomatte metadata in EVERY part header
  (FEXRImageWriteTask::GenerateHeader -> AddFileMetadata on each part).
"""
import json, struct, sys
import numpy as np
import OpenEXR, mmh3

MASK = 0xFFFFFFFF

def _rotl_mix(k):
    k = (k * 0xcc9e2d51) & MASK
    k = ((k << 15) | (k >> 17)) & MASK
    return (k * 0x1b873593) & MASK

def _fmix(h):  # MurmurFinalize32 (Containers/HashTable.h)
    h ^= h >> 16; h = (h * 0x85ebca6b) & MASK
    h ^= h >> 13; h = (h * 0xc2b2ae35) & MASK
    h ^= h >> 16
    return h

def ue_hash_name_to_id(name):
    """Line-by-line port of MoviePipeline::HashNameToId (MoviePipelineHashUtils.h)."""
    data = name.encode("utf-8")
    h = 0
    n4 = len(data) >> 2
    for i in range(n4):
        elem = struct.unpack_from("<I", data, i * 4)[0]
        h ^= _rotl_mix(elem)
        h = ((h << 13) | (h >> 19)) & MASK
        h = (h * 5 + 0xe6546b64) & MASK
    rem_count = len(data) & 3
    rem = 0
    for i in range(rem_count):
        rem = ((rem << 8) | data[n4 * 4 + (rem_count - 1) - i]) & MASK
    h ^= _rotl_mix(rem)
    h ^= len(data)
    h = _fmix(h)
    exp = (h >> 23) & 0xFF
    if exp == 0 or exp == 0xFF:
        h ^= 1 << 23
    return h

def spec_hash(name):
    """Cryptomatte spec reference: mmh3 seed 0, then flip bit 23 if the float would be denormal/inf/nan."""
    h = mmh3.hash(name, 0, signed=False)
    exp = (h >> 23) & 0xFF
    if exp == 0 or exp == 0xFF:
        h ^= 1 << 23
    return h

def as_float(h):
    return struct.unpack("<f", struct.pack("<I", h))[0]

NAMES = ["/world/sq01/chr/baahu1", "/world/sq01/prp/grocka1", "/world/sq01/env/set1", "default"]

def check_hashes():
    # A few extra lengths to exercise every tail-remainder branch.
    extra = ["a", "ab", "abc", "abcd", "/world/sq01/prp/medrka1", "/world/sc_01/chr/kattap1"]
    for n in NAMES + extra:
        u, s = ue_hash_name_to_id(n), spec_hash(n)
        print(f"{n:32s} ue={u:08x} spec={s:08x} {'OK' if u == s else 'MISMATCH'}")
        assert u == s, n

W, H = 64, 32
LAYER = "beauty_ObjectId"   # MRQ: "{LayerName}_{RendererName}"; the exact string doesn't matter to the spec

def build(path, with_manifest):
    a, b = NAMES[0], NAMES[1]
    ia, ib = as_float(ue_hash_name_to_id(a)), as_float(ue_hash_name_to_id(b))
    id0 = np.zeros((H, W), np.float32); cov0 = np.zeros((H, W), np.float32)
    id1 = np.zeros((H, W), np.float32); cov1 = np.zeros((H, W), np.float32)
    for x in range(W):
        if x < 28:
            id0[:, x], cov0[:, x] = ia, 1.0
        elif x < 36:      # anti-aliased edge: both objects share the pixel
            t = (x - 27) / 9.0
            ca, cb = 1.0 - t, t
            (fa, fca), (fb, fcb) = sorted([(ia, ca), (ib, cb)], key=lambda p: -p[1])
            id0[:, x], cov0[:, x], id1[:, x], cov1[:, x] = fa, fca, fb, fcb
        else:
            id0[:, x], cov0[:, x] = ib, 1.0
    zero = np.zeros((H, W), np.float32)

    tname = mmh3.hash(LAYER, 0, signed=False)
    key = f"cryptomatte/{tname:08x}"[:len('cryptomatte/') + 7]
    meta = {f"{key}/name": LAYER, f"{key}/hash": "MurmurHash3_32", f"{key}/conversion": "uint32_to_float32"}
    if with_manifest:
        meta[f"{key}/manifest"] = json.dumps({n: f"{ue_hash_name_to_id(n):08x}" for n in NAMES})

    def hdr(extra=None):
        h = {"compression": OpenEXR.ZIP_COMPRESSION, "type": OpenEXR.scanlineimage}
        h.update(meta)
        return h

    beauty = np.zeros((H, W, 4), np.float16); beauty[..., 0] = 0.5; beauty[..., 3] = 1
    parts = [
        OpenEXR.Part(hdr(), {"beauty.R": beauty[..., 0].copy(), "beauty.G": beauty[..., 1].copy(),
                             "beauty.B": beauty[..., 2].copy(), "beauty.A": beauty[..., 3].copy()}, name="beauty"),
        OpenEXR.Part(hdr(), {"depth.Z": np.full((H, W), 100.0, np.float32)}, name="depth"),
    ]
    planes = [(id0, cov0, id1, cov1), (zero, zero, zero, zero), (zero, zero, zero, zero)]
    for i, (r, g, bb, aa) in enumerate(planes):
        ln = f"{LAYER}{i:02d}"
        parts.append(OpenEXR.Part(hdr(), {f"{ln}.R": r.copy(), f"{ln}.G": g.copy(), f"{ln}.B": bb.copy(), f"{ln}.A": aa.copy()}, name=ln))
    OpenEXR.File(parts).write(path)
    print("wrote", path, "manifest" if with_manifest else "NO manifest")

if __name__ == "__main__":
    check_hashes()
    out = sys.argv[1]
    build(out + "/crypto_manifest.exr", True)
    build(out + "/crypto_nomanifest.exr", False)
