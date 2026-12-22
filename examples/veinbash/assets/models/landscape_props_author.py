"""Original editable Blender landscape props, native textured mesh export.
Run blender --background --threads 2 --python-exit-code 1 --python this_file.
The packed GIMP surface material is appended from resource_sites.blend.
VEIN_LANDSCAPE_PREVIEW optionally writes a detached QA render.
"""
from pathlib import Path
import array
import math
import os
import random
import struct
import sys

import bpy
import bmesh
from mathutils import Vector

ROOT = Path(__file__).resolve().parent
SURFACE = "Veinbash | resource surface PBR"
REGIONS = {"basalt": 1, "limestone": 2, "timber": 3, "slate": 9, "rag": 13, "ash": 15}
TILE_STRIDE, BORDER, TILE_WIDTH, ATLAS_SIZE = 128, 4, 120, 512


def uv(region, u, v):
    i = REGIONS[region]
    return ((i % 4 * TILE_STRIDE + BORDER + .5 + min(1, max(0, u)) * (TILE_WIDTH - 1)) / ATLAS_SIZE,
            (i // 4 * TILE_STRIDE + BORDER + .5 + min(1, max(0, v)) * (TILE_WIDTH - 1)) / ATLAS_SIZE)


bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = "Landscape props | editable metre-scale originals"
scene.unit_settings.system = "METRIC"
with bpy.data.libraries.load(str(ROOT / "resource_sites.blend"), link=False) as (source, dest):
    if SURFACE not in source.materials:
        raise RuntimeError("Shared packed surface material is missing")
    dest.materials = [SURFACE]
surface = dest.materials[0]


def collection(name):
    col = bpy.data.collections.new(name)
    scene.collection.children.link(col)
    return col


def editable_mesh(col, name, verts, faces, coords, colors, smooth=None):
    data = bpy.data.meshes.new(name)
    data.from_pydata(verts, [], faces)
    data.update()
    obj = bpy.data.objects.new(name, data)
    col.objects.link(obj)
    data.materials.append(surface)
    data.uv_layers.new(name="Authored atlas UV")
    data.color_attributes.new(name="Tint", type="FLOAT_COLOR", domain="CORNER")
    # Adding custom-data layers can invalidate references in Blender.
    tex = data.uv_layers["Authored atlas UV"]
    tint = data.color_attributes["Tint"]
    data.uv_layers.active = tex
    for polygon in data.polygons:
        p = polygon.index
        polygon.use_smooth = smooth is not None and smooth[p]
        for j, k in enumerate(polygon.loop_indices):
            tex.data[k].uv = coords[p][j]
            tint.data[k].color = (*colors[p], 1)
    bm = bmesh.new()
    bm.from_mesh(data)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    bm.to_mesh(data)
    bm.free()
    data.update()
    return obj


def stone(col, name, center, size, angle, seed):
    """Fractured asymmetric stones; authored shoulder facets and chipped peaks."""
    rng = random.Random(seed)
    n = 7
    cx, cy = center
    rx, ry, h = size
    phases = [angle + math.tau*j/n + rng.uniform(-.13,.13) for j in range(n)]
    radii = [rng.uniform(.82,1.10) for _ in range(n)]
    v, f, u, c = [], [], [], []
    for layer, (scale, height) in enumerate(((.70,.006), (1,.30*h), (.63,.78*h))):
        for j, phase in enumerate(phases):
            shift = (layer - 1)*.08
            v.append((cx + rx*(scale*radii[j]*math.cos(phase)+shift),
                      cy + ry*(scale*radii[j]*math.sin(phase)-shift*.5),
                      height * (1 if layer==0 else rng.uniform(.72,1.15))))
    top=len(v)
    v.append((cx+rx*.21,cy-ry*.18,h))
    def add(face, region, tint):
        f.append(face);c.append(tint)
        p0,p1,p2=(Vector(v[i]) for i in face[:3])
        normal=(p1-p0).cross(p2-p0).normalized()
        axis=max(range(3),key=lambda j:abs(normal[j]))
        p,q=((1,2),(0,2),(0,1))[axis]
        scale=max(rx,ry,h)
        origin=(cx,cy,0)
        u.append([uv(region,.43+.25*(v[i][p]-origin[p])/scale,
                              .46+.25*(v[i][q]-origin[q])/scale) for i in face])
    add(tuple(reversed(range(n))),"basalt",(.55,.55,.53))
    for k in range(2):
        for j in range(n):
            a=k*n+j;b=k*n+(j+1)%n;d=(k+1)*n+j;e=(k+1)*n+(j+1)%n
            shade=rng.uniform(.65,.91)
            add((a,b,e),"basalt" if k==0 else "ash",(shade,shade*.97,shade*.88))
            add((a,e,d),"ash" if j%3==0 else "slate",(shade*.85,shade*.87,shade*.83))
    for j in range(n):
        region="limestone" if j in (1,5) else "ash"
        add((2*n+j,2*n+(j+1)%n,top),region,(.77,.75,.66))
    editable_mesh(col,name,v,f,u,c)


def timber(col, name, center, length, width, height, angle, seed):
    """A broken hewn branch/plank with skewed splits and bevelled shoulders."""
    rng=random.Random(seed)
    ox,oy=center
    cs,sn=math.cos(angle),math.sin(angle)
    # Irregular longitudinal cross-sections, chamfered six-sided profile.
    profile=((-1,.20),(-.74,0),(.66,0),(1,.26),(.66,.93),(-.61,1))
    v=[];f=[];u=[];c=[]
    sections=(-.5,-.35,.04,.32,.5)
    for k,t in enumerate(sections):
        for j,(across,up) in enumerate(profile):
            spur = rng.uniform(-.12,.12)*length if k in (0,len(sections)-1) else rng.uniform(-.015,.015)*length
            a=t*length+spur
            b=across*width*.5*(1 + .15*math.sin(1.7*k+j*.3))+.05*width*math.sin(k)
            v.append((ox+a*cs-b*sn,oy+a*sn+b*cs,.006+up*height*(1+rng.uniform(-.10,.11))))
    n=len(profile)
    def add(face,tex,tint):
        f.append(face);u.append(tex);c.append(tint)
    for k in range(len(sections)-1):
        for j in range(n):
            a,b,d,e=k*n+j,k*n+(j+1)%n,(k+1)*n+j,(k+1)*n+(j+1)%n
            shade=(.73,.65,.49) if j>=3 else (.45,.40,.34)
            tex=[uv("timber",.12+.56*j/n,sections[k]+.5),
                 uv("timber",.12+.56*(j+1)/n,sections[k]+.5),
                 uv("timber",.12+.56*(j+1)/n,sections[k+1]+.5),
                 uv("timber",.12+.56*j/n,sections[k+1]+.5)]
            add((a,b,e,d),tex,shade)
    for k in (0,len(sections)-1):
        ring=[k*n+j for j in range(n)]
        center=tuple(sum(v[i][axis] for i in ring)/n for axis in range(3))
        # Recessed irregular split cap, actual triangulated chipped wood grain.
        inner=len(v);v.append((center[0]+cs*(-.035 if k else .035),center[1]+sn*(-.035 if k else .035),center[2]))
        for j in range(n):
            q=(j+1)%n
            a,b=ring[j],ring[q]
            tex=[uv("timber",.17+.11*profile[j][0],.30+.24*profile[j][1]),
                 uv("timber",.17+.11*profile[q][0],.30+.24*profile[q][1]),uv("timber",.17,.42)]
            add((a,b,inner),tex,(.78,.65,.44) if j not in (2,3) else (.37,.28,.18))
    editable_mesh(col,name,v,f,u,c)


def tuft(col, name, seed):
    """Thin curved reed blades with solid taper, no billboard/alpha dependency."""
    rng=random.Random(seed)
    verts=[];faces=[];coords=[];colors=[]
    for j in range(17):
        angle=math.tau*j/17 + rng.uniform(-.14,.14)
        radial=Vector((math.cos(angle),math.sin(angle),0))
        side=Vector((-radial.y,radial.x,0))
        root=radial*rng.uniform(.025,.10)
        h=rng.uniform(.12,.27)
        lean=rng.uniform(.07,.22)
        w=rng.uniform(.014,.028)
        region="rag" if j%3 else "timber"
        rings=[]
        # Triangular blade section makes both sides visible under backface culling.
        for t in (0,.28,.60,.83):
            p=root+radial*(lean*t*t)+Vector((0,0,.005+h*t))
            width=w*(1-.82*t)
            rings.append(len(verts))
            verts += [tuple(p+side*width*.5),tuple(p-side*width*.5),tuple(p+radial*width*.13)]
        tip=len(verts)
        p=root+radial*lean+Vector((0,0,h*.93))
        verts.append(tuple(p))
        base_tint=(.89,.77,.39) if region=="rag" else (.79,.72,.56)
        def add(f,u,t):
            faces.append(f);coords.append(u)
            value=.62+.38*t
            colors.append(tuple(x*value for x in base_tint))
        times=(0,.28,.60,.83)
        for k in range(len(rings)-1):
            for q in range(3):
                r=(q+1)%3
                add((rings[k]+q,rings[k]+r,rings[k+1]+r,rings[k+1]+q),
                    [uv(region,.24+.08*q,times[k]),uv(region,.24+.08*(q+1),times[k]),
                     uv(region,.24+.08*(q+1),times[k+1]),uv(region,.24+.08*q,times[k+1])],times[k+1])
        for q in range(3):
            add((rings[-1]+q,rings[-1]+(q+1)%3,tip),
                [uv(region,.24+.08*q,times[-1]),uv(region,.24+.08*(q+1),times[-1]),uv(region,.30,.99)],1)
        add((rings[0]+2,rings[0]+1,rings[0]),[uv(region,.24,.0),uv(region,.30,.0),uv(region,.36,.0)],0)
    editable_mesh(col,name,verts,faces,coords,colors)


stone_cluster=collection("stone_cluster")
stone(stone_cluster,"Split shale shoulder",(-.10,.035),(.24,.18,.17),.3,17)
stone(stone_cluster,"Pale chipped slab",(.18,-.045),(.17,.13,.115),-.35,31)
stone(stone_cluster,"Weathered detachment",(-.20,-.17),(.11,.085,.075),.8,53)
stone(stone_cluster,"Loose corner shard",(.14,.155),(.09,.08,.063),.4,61)
broken_timber=collection("broken_timber")
timber(broken_timber,"Splintered hewn timber",(-.02,-.07),.74,.19,.085,.19,27)
timber(broken_timber,"Detached split wedge",(.10,.115),.40,.11,.065,-.44,47)
timber(broken_timber,"Jagged sliver",(-.23,.09),.24,.07,.040,.53,67)
dry_tuft=collection("dry_tuft")
tuft(dry_tuft,"Bent dry grass stalks",73)


def engine(v):
    return (v.x,v.z,-v.y)


def export(col, allowed_regions, max_width, max_height):
    data=array.array("f")
    positions=[]
    lo=[math.inf]*3
    hi=[-math.inf]*3
    tris=0
    allowed={REGIONS[r] for r in allowed_regions}
    for obj in col.objects:
        mesh=obj.data
        mesh.calc_loop_triangles()
        tex=mesh.uv_layers["Authored atlas UV"]
        tint=mesh.color_attributes["Tint"]
        normal_matrix=obj.matrix_world.to_3x3().inverted().transposed()
        positions.extend(engine(obj.matrix_world @ v.co) for v in mesh.vertices)
        for tri in mesh.loop_triangles:
            tris+=1
            if tri.area <= 0:
                raise RuntimeError(f"{obj.name}: zero-area triangle")
            for k in tri.loops:
                p=engine(obj.matrix_world @ mesh.vertices[mesh.loops[k].vertex_index].co)
                n=engine((normal_matrix @ mesh.corner_normals[k].vector).normalized())
                t=tuple(tex.data[k].uv); rgb=tuple(tint.data[k].color[:3])
                row=(*p,*rgb,*n,*t)
                region=int(t[0]*4)+int(t[1]*4)*4
                if not all(math.isfinite(x) for x in row) or any(x<0 or x>1 for x in t) or region not in allowed:
                    raise RuntimeError(f"{obj.name}: invalid UV/vertex {row}")
                if abs(math.hypot(*n)-1)>.001 or not all(.08<=x<=1 for x in rgb):
                    raise RuntimeError(f"{obj.name}: invalid normal/tint {row}")
                for a in range(3):
                    lo[a]=min(lo[a],p[a]);hi[a]=max(hi[a],p[a])
                data.extend(row)
    width=max(math.hypot(a[0]-b[0],a[2]-b[2]) for a in positions for b in positions)
    if width>max_width or hi[1]>max_height or lo[1]<0:
        raise RuntimeError(f"{col.name}: bounds outside low prop target: {lo}, {hi}, d={width}")
    if sys.byteorder!="little": data.byteswap()
    (ROOT/f"{col.name}.mesh").write_bytes(struct.pack("<4I",len(data)//11,1,0,1)+data.tobytes())
    print(col.name,tris,"triangles","bounds",lo,hi,"diameter",width,flush=True)


export(stone_cluster,{"basalt","ash","limestone","slate"},.9,.2)
export(broken_timber,{"timber"},.95,.13)
export(dry_tuft,{"rag","timber"},.7,.3)

preview=bpy.data.scenes.new("QA | landscape prop silhouettes")
bpy.context.window.scene=preview
preview.unit_settings.system="METRIC"
for col,x in ((stone_cluster,-1.05),(broken_timber,0),(dry_tuft,1.05)):
    instance=bpy.data.objects.new(col.name+" review",None)
    instance.instance_type="COLLECTION";instance.instance_collection=col;instance.location=(x,0,0)
    preview.collection.objects.link(instance)
plane=bpy.data.meshes.new("QA neutral ground")
plane.from_pydata([(-8,-8,-.012),(8,-8,-.012),(8,8,-.012),(-8,8,-.012)],[],[(0,1,2,3)])
obj=bpy.data.objects.new("QA neutral ground",plane);preview.collection.objects.link(obj)
mat=bpy.data.materials.new("QA earth-grey")
mat.diffuse_color=(.10,.085,.063,1)
obj.data.materials.append(mat)
def light(name,location,energy,size,color):
    data=bpy.data.lights.new(name,"AREA");data.energy=energy;data.shape="DISK";data.size=size;data.color=color
    obj=bpy.data.objects.new(name,data);preview.collection.objects.link(obj)
    obj.location=location;obj.rotation_euler=(-obj.location).to_track_quat("-Z","Y").to_euler()
light("Cool diffuse skylight",(-2,-3,5),430,3,(.77,.82,1))
light("Warm broken sunlight",(3,1,4),330,3,(1,.83,.62))
preview.world=bpy.data.worlds.new("QA overcast")
preview.world.use_nodes=True
preview.world.node_tree.nodes["Background"].inputs[0].default_value=(.24,.25,.27,1)
preview.world.node_tree.nodes["Background"].inputs[1].default_value=.5
camera=bpy.data.cameras.new("Orthographic material review")
camera.type="ORTHO";camera.ortho_scale=3.3
obj=bpy.data.objects.new("Orthographic material review",camera)
preview.collection.objects.link(obj)
obj.location=(.25,-3.9,5.2)
obj.rotation_euler=(Vector((0,0,.08))-obj.location).to_track_quat("-Z","Y").to_euler()
preview.camera=obj
preview.render.engine="CYCLES";preview.cycles.samples=16;preview.cycles.use_denoising=True
preview.render.resolution_x=960;preview.render.resolution_y=480;preview.render.resolution_percentage=100
preview.render.threads_mode="FIXED";preview.render.threads=2
preview.view_settings.view_transform="AgX"
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/"landscape_props.blend"))
if os.environ.get("VEIN_LANDSCAPE_PREVIEW"):
    preview.render.filepath=os.environ["VEIN_LANDSCAPE_PREVIEW"]
    bpy.ops.render.render(write_still=True)
