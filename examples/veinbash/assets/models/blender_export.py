"""Native mesh export from editable Blender source, no game-specific renderer."""
from pathlib import Path
import array
import math
import os
import struct
import sys
import bpy

ASSETS=Path(os.environ["VEIN_ART_ASSETS"])
ROOT=ASSETS/"models"
SOURCE=ROOT/"sources"/"veinbash.blend"
bpy.ops.wm.open_mainfile(filepath=str(SOURCE))
def engine(v):
    return (v.x,v.z,-v.y)
for name in ("hearth","roadwarden","salvager","ruin"):
    col=bpy.data.collections[name]
    col.hide_viewport=False
    data=array.array("f")
    bounds_min=[math.inf]*3
    bounds_max=[-math.inf]*3
    triangles=0
    for obj in col.objects:
        if obj.type!="MESH":
            continue
        mesh=obj.data
        mesh.calc_loop_triangles()
        uv=mesh.uv_layers.active
        if uv is None:
            raise RuntimeError(f"{obj.name}: missing UV")
        normal_matrix=obj.matrix_world.to_3x3().inverted().transposed()
        for tri in mesh.loop_triangles:
            triangles+=1
            for loop_index in tri.loops:
                vertex=mesh.vertices[mesh.loops[loop_index].vertex_index]
                p=engine(obj.matrix_world @ vertex.co)
                n=engine((normal_matrix @ mesh.corner_normals[loop_index].vector).normalized())
                t=tuple(uv.data[loop_index].uv)
                row=(*p,1.0,1.0,1.0,*n,*t)
                if not all(math.isfinite(x) for x in row) or any(x<0 or x>1 for x in t):
                    raise RuntimeError("invalid native vertex")
                if math.hypot(*n)<.99:
                    raise RuntimeError("degenerate normal")
                for i in range(3):
                    bounds_min[i]=min(bounds_min[i],p[i])
                    bounds_max[i]=max(bounds_max[i],p[i])
                data.extend(row)
    if sys.byteorder!="little":
        data.byteswap()
    (ROOT/(name+".mesh")).write_bytes(struct.pack("<4I",len(data)//11,1,0,1)+data.tobytes())
    print(name, triangles,"triangles","bounds",bounds_min,bounds_max,flush=True)
