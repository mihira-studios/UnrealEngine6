# S4 spike: Nuke Cryptomatte selects a matte by its typed prim path (2026-10-13)

Settles doc 63's unknowns 6 and 7 as far as possible without a real render.

## Run
```
python -m pip install OpenEXR mmh3 numpy        # any venv
python make_exr.py <outdir>                     # checks the hash, writes crypto_manifest.exr + crypto_nomanifest.exr
"C:\Program Files\Nuke17.1v2\Nuke17.1.exe" -t nuke_test.py <outdir>
```

## What the test file is
It has the layout a Theatre shot render will have after `RewriteExrToTheatreConvention`, with Unreal's Object ID pass added:
- part `beauty`, HALF `beauty.R/G/B/A`;
- part `depth`, FLOAT `depth.Z`;
- parts `beauty_ObjectId00..02`, FLOAT R/G/B/A, each holding (id, coverage, id, coverage);
- the Cryptomatte metadata (`name`, `hash`, `conversion`, `manifest`) in every part header. MRQ's
  `FEXRImageWriteTask::GenerateHeader` calls `AddFileMetadata` per part.

The matte names are the slot prim paths. IDs are hashed with a line-by-line Python port of Unreal's
`MoviePipeline::HashNameToId` (`MoviePipelineHashUtils.h`). An 8-pixel anti-aliased edge is shared by two
mattes.

## Results (Nuke 17.1v2, native Cryptomatte node)
- **Hash.** The Unreal port equals the reference MurmurHash3_32, seed 0, with the spec's exponent fix. This held for
  10 names, covering every tail length and including prim paths.
- **Typed name, file with a manifest.** Typing `/world/sq01/chr/baahu1` gives alpha 1.0 inside the object, 0.0
  elsewhere, and exact coverage on the edge (0.667 / 0.556 / 0.333).
- **Typed name, file with NO manifest.** Same result. So Nuke hashes the typed name itself with the same seed
  (unknown 6: **yes**).
- **Other cases.** Two names joined by a comma gives their union. A quoted name works. An unknown name gives 0.
  The `/` in a path needs no escaping.
- **Multi-part layout.** Nuke finds the Cryptomatte parts next to a half-float beauty part and a single-channel depth
  part. The metadata appears as `exr/cryptomatte/<7hex>/...`. Unknown 7 is **yes for the file layout**; it is still to
  be confirmed on a real render, see doc 63.
