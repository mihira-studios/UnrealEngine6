# Lists every USD layer with unsaved changes in the running editor. Run once, press Play (let it freeze / finish), run again:
# a layer that turns dirty from playback alone means something authored into USD during Play.
#   py "C:/dev/UnrealEngine6/UnrealEngine6/Engine/Plugins/Theatre/.crew/scripts/unattended/e2e/probe_dirty_layers.py"
import unreal
from pxr import Sdf

dirty = sorted(l.identifier for l in Sdf.Layer.GetLoadedLayers() if l.dirty and not l.anonymous)
unreal.log("[dirty-probe] %d dirty layer(s)" % len(dirty))
for ident in dirty:
    layer = Sdf.Layer.Find(ident)
    n = 0
    if layer is not None:
        specs = []
        layer.Traverse(Sdf.Path.absoluteRootPath, lambda p: specs.append(p) if p.IsPropertyPath() and "xformOp" in p.name else None)
        n = len(specs)
    unreal.log("[dirty-probe]   %s  (%d xformOp spec(s))" % (ident, n))
