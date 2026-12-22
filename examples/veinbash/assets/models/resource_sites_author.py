"""Original editable Blender resource-site artwork and native mesh export.

Run: blender --background --threads 2 --python resource_sites_author.py
Paths derive from this file. Optional VEIN_SITE_PREVIEW names a QA PNG.
The shared atlas is authored separately in paint_surfaces.py/GIMP; native
texture bytes are converted to packed Blender images without external tools.
"""
from pathlib import Path
import array
import math
import os
import random
import struct
import sys
import tempfile
import zlib

import bpy
import bmesh
from mathutils import Vector

ROOT = Path(__file__).resolve().parent
TEXTURES = ROOT.parent / "textures"
SOURCE = ROOT / "resource_sites.blend"
MAT_NAMES = ("masonry", "basalt", "limestone", "timber", "steel", "brass", "team_cloth", "leather",
             "black_iron", "slate", "skin", "banner", "copper", "rag", "door", "ash_stone")
STRIDE, BORDER, TILE, SIZE = 128, 4, 120, 512


def atlas_uv(region, u, v):
    i = MAT_NAMES.index(region)
    return ((i % 4 * STRIDE + BORDER + .5 + min(1, max(0, u)) * (TILE - 1)) / SIZE,
            (i // 4 * STRIDE + BORDER + .5 + min(1, max(0, v)) * (TILE - 1)) / SIZE)


def png_from_native(name, directory):
    data = (TEXTURES / f"vein_surface_{name}.tex").read_bytes()
    w, h = struct.unpack_from("<2I", data)
    if (w, h) != (SIZE, SIZE) or len(data) != 8 + w*h*4:
        raise RuntimeError("unexpected shared atlas layout")
    # Native first row is GL v=0, whereas PNG starts at the top.
    rows = b"".join(b"\0" + data[8+y*w*4:8+(y+1)*w*4] for y in range(h-1, -1, -1))
    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag+payload))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B",w,h,8,6,0,0,0))
           + chunk(b"IDAT", zlib.compress(rows, 5)) + chunk(b"IEND", b""))
    path = Path(directory) / f"{name}.png"
    path.write_bytes(png)
    image = bpy.data.images.load(str(path))
    image.name = f"Veinbash atlas {name}"
    image.colorspace_settings.name = "sRGB" if name == "albedo" else "Non-Color"
    image.pack()
    return image


def material():
    m = bpy.data.materials.new("Veinbash | resource surface PBR")
    m.use_nodes = True
    nodes, links = m.node_tree.nodes, m.node_tree.links
    nodes.clear()
    out = nodes.new("ShaderNodeOutputMaterial")
    bsdf = nodes.new("ShaderNodeBsdfPrincipled")
    out.location = (520, 0)
    bsdf.location = (240, 0)
    links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    with tempfile.TemporaryDirectory(prefix="vein-site-atlas-") as directory:
        maps = {}
        for name, y in (("albedo", 280), ("orm", -80), ("normal", -400)):
            node = nodes.new("ShaderNodeTexImage")
            node.label = name
            node.location = (-700, y)
            node.image = png_from_native(name, directory)
            node.extension = "EXTEND"
            maps[name] = node
    tint = nodes.new("ShaderNodeVertexColor")
    tint.layer_name = "Tint"
    tint.location = (-690, 560)
    mul = nodes.new("ShaderNodeMixRGB")
    mul.blend_type = "MULTIPLY"
    mul.inputs[0].default_value = 1
    mul.location = (-140, 280)
    links.new(maps["albedo"].outputs["Color"], mul.inputs[1])
    links.new(tint.outputs["Color"], mul.inputs[2])
    links.new(mul.outputs[0], bsdf.inputs["Base Color"])
    split = nodes.new("ShaderNodeSeparateColor")
    split.location = (-340, -80)
    links.new(maps["orm"].outputs["Color"], split.inputs["Color"])
    links.new(split.outputs["Green"], bsdf.inputs["Roughness"])
    links.new(split.outputs["Blue"], bsdf.inputs["Metallic"])
    normal = nodes.new("ShaderNodeNormalMap")
    normal.location = (-140, -400)
    normal.inputs["Strength"].default_value = .75
    links.new(maps["normal"].outputs["Color"], normal.inputs["Color"])
    links.new(normal.outputs["Normal"], bsdf.inputs["Normal"])
    return m


bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = "Editable resource-site geometry (metres)"
scene.unit_settings.system = "METRIC"
scene.unit_settings.scale_length = 1.0
surface = material()


def collection(name):
    col = bpy.data.collections.new(name)
    scene.collection.children.link(col)
    return col


def mesh_object(col, name, verts, faces, face_uv, face_color, smooth):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(verts, [], faces)
    mesh.update()
    obj = bpy.data.objects.new(name, mesh)
    col.objects.link(obj)
    mesh.materials.append(surface)
    mesh.uv_layers.new(name="Authored atlas UV")
    mesh.color_attributes.new(name="Tint", type="FLOAT_COLOR", domain="CORNER")
    # Creating another custom-data layer can reallocate Blender's backing
    # storage. Reacquire both handles only after all layers exist.
    uv = mesh.uv_layers["Authored atlas UV"]
    colors = mesh.color_attributes["Tint"]
    mesh.uv_layers.active = uv
    for p in mesh.polygons:
        p.use_smooth = smooth[p.index]
        for j, k in enumerate(p.loop_indices):
            uv.data[k].uv = face_uv[p.index][j]
            colors.data[k].color = (*face_color[p.index], 1)
    # Recalculate actual Blender mesh normals while preserving loop UV/colour
    # records (they follow vertex/loop winding). The source is editable mesh
    # topology, not a drawn sprite or an opaque procedural runtime mesh.
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()
    return obj


def fallen_log(col, name, center, angle, length, radius, seed, taper=.20):
    """Sculpted bark silhouette and broken, concentric end-grain topology."""
    rng = random.Random(seed)
    axis = Vector((math.cos(angle), math.sin(angle), 0))
    u = Vector((0, 0, 1))
    v = axis.cross(u).normalized()
    c = Vector(center)
    segments = 16
    axial = (0, .13, .36, .65, .86, 1)
    radial = [1 + .10*math.sin(5*j*math.tau/segments) + rng.uniform(-.075,.075)
              for j in range(segments)]
    verts, faces, uv, tint, smooth = [], [], [], [], []
    def add(face, tex, color, soft=False):
        faces.append(tuple(face))
        uv.append(tuple(tex))
        tint.append(color)
        smooth.append(soft)
    for k,t in enumerate(axial):
        for j in range(segments):
            theta = math.tau*j/segments
            edge = radius*radial[j]*(1-t*taper)*(1+.045*math.sin(k*1.6+j*.8))
            bend = .035*math.sin(math.pi*t)
            rough_end = rng.uniform(-.023,.024) if k in (0,len(axial)-1) else rng.uniform(-.009,.009)
            point = c+axis*((t-.5)*length+rough_end)+v*bend+u*(edge*math.cos(theta))+v*(edge*math.sin(theta))
            verts.append(tuple(point))
    for k in range(len(axial)-1):
        for j in range(segments):
            jj = (j+1)%segments
            face = (k*segments+j,k*segments+jj,(k+1)*segments+jj,(k+1)*segments+j)
            # Longitudinal grain tracks the trunk axis; seams read as bark
            # fissures. Keep broad variation, not noisy microscopic scratches.
            tex = [atlas_uv("timber",j/segments,axial[k]),atlas_uv("timber",(j+1)/segments,axial[k]),
                   atlas_uv("timber",(j+1)/segments,axial[k+1]),atlas_uv("timber",j/segments,axial[k+1])]
            value = .60 + .22*(1+math.sin(j*math.tau/segments))/2 + rng.uniform(-.045,.045)
            add(face,tex,(value*.91,value*.85,value*.78),True)
    # Actual end-ring topology, varied axial depth and a dark split wedge.
    # Shared atlas has timber grain but no dedicated cross-cut tile: use a
    # small timber region for cap color and explicit irregular ring tinting.
    for side,k in ((-1,0),(1,len(axial)-1)):
        outer = [k*segments+j for j in range(segments)]
        end = c+axis*(side*length*.5)
        rings = [outer]
        scales = (.83,.64,.44,.25,.10)
        for q,scale in enumerate(scales):
            ring=[]
            for j in range(segments):
                theta = math.tau*j/segments
                r=radius*(1-(k/(len(axial)-1))*taper)*radial[j]*scale
                axial_depth = side*(-.009 + .009*math.sin(j*.7+q*.6)+rng.uniform(-.008,.008))
                point=end+axis*axial_depth+u*(r*math.cos(theta))+v*(r*math.sin(theta))
                ring.append(len(verts));verts.append(tuple(point))
            rings.append(ring)
        center_index=len(verts)
        verts.append(tuple(end+axis*side*(-.015)))
        def cap_uv(vertex):
            q=Vector(verts[vertex])-end
            # Inset region of a single timber board avoids plank seams.
            return atlas_uv("timber",.16+.085*q.dot(u)/radius,.48+.17*q.dot(v)/radius)
        for q in range(len(rings)-1):
            for j in range(segments):
                jj=(j+1)%segments
                face=[rings[q][j],rings[q][jj],rings[q+1][jj],rings[q+1][j]]
                if side<0:face.reverse()
                color=(.85,.72,.54) if q%2 else (.68,.52,.33)
                if q==0:color=(.54,.40,.25)
                if j in (3,4) and q<4:color=tuple(x*.49 for x in color)
                add(face,[cap_uv(a) for a in face],color)
        for j in range(segments):
            face=[rings[-1][j],rings[-1][(j+1)%segments],center_index]
            if side<0:face.reverse()
            add(face,[cap_uv(a) for a in face],(.54,.39,.24))
    obj=mesh_object(col,name,verts,faces,uv,tint,smooth)
    obj["authored_surface"]="weathered timber bark / chipped annular ends"
    return obj


def rock(col, name, center, rx, ry, height, angle, seed, mineral=False):
    """Angular, layered weathered outcrop; ore patches sit within facets."""
    rng=random.Random(seed)
    n=8
    phase=[math.tau*j/n+angle+rng.uniform(-.13,.13) for j in range(n)]
    outline=[rng.uniform(.83,1.05) for j in range(n)]
    verts, faces, uv, tint, smooth = [], [], [], [], []
    c=Vector(center)
    for level,(radial,zscale) in enumerate(((.86,0), (1,.32), (.71,.80))):
        for j,theta in enumerate(phase):
            z=height*zscale*(rng.uniform(.85,1.13) if level else 1)
            offset=Vector((.025*level*math.cos(angle+.8),.025*level*math.sin(angle+.8),0))
            verts.append(tuple(c+offset+Vector((rx*radial*outline[j]*math.cos(theta),
                                                ry*radial*outline[j]*math.sin(theta),z))))
    top=len(verts)
    verts.append(tuple(c+Vector((rx*.06,-ry*.13,height))))
    def project(face,region):
        a,b,d=[Vector(verts[i]) for i in face[:3]]
        normal=(b-a).cross(d-a).normalized()
        axis=max(range(3),key=lambda j:abs(normal[j]))
        p,q=((1,2),(0,2),(0,1))[axis]
        # Map into one region of the painted stone, not an entire masonry
        # pattern per facet. Geometry and fractured edges define the rock.
        coords=[]
        for i in face:
            pos=Vector(verts[i])-c
            coords.append(atlas_uv(region,.32+.14*pos[p]/max(rx,ry),.47+.19*pos[q]/max(rx,ry)))
        return coords
    def add(face,region,color):
        faces.append(tuple(face));uv.append(project(face,region));tint.append(color);smooth.append(False)
    add(tuple(reversed(range(n))),"ash_stone",(.65,.61,.58))
    for k in range(2):
        for j in range(n):
            a=k*n+j;b=k*n+(j+1)%n;d=(k+1)*n+j;e=(k+1)*n+(j+1)%n
            colr=(.69,.67,.65) if k==0 else (.86,.82,.78)
            colr=tuple(x*rng.uniform(.91,1) for x in colr)
            # Split sides into alternating irregular stone strata.
            add((a,b,e),"basalt" if k==0 else "ash_stone",colr)
            add((a,e,d),"basalt" if j%3==0 else "ash_stone",tuple(x*.94 for x in colr))
    top_faces=[]
    for j in range(n):
        face=(2*n+j,2*n+(j+1)%n,top)
        top_faces.append(face)
        add(face,"ash_stone" if j%3 else "basalt",(.90,.86,.81))
    if mineral:
        # A few angular oxidized veins embedded over already-visible top
        # facets. Mineral patches follow the host face, not random metallic
        # noise or polished floating crystals. Offset only enough to avoid
        # z-fighting.
        for j,face in enumerate(top_faces):
            if j not in (0,1,3,5,6):
                continue
            a,b,d=[Vector(verts[i]) for i in face]
            normal=(b-a).cross(d-a).normalized()
            if normal.z<0:normal=-normal
            # Barycentric strips of varying thickness within the host facet.
            bary=((.12,.24),(.48,.16),(.38,.47),(.20,.58))
            patch=[]
            for u,v in bary:
                patch.append(len(verts))
                verts.append(tuple(a+(b-a)*u+(d-a)*v+normal*.002))
            color=(.65,.43,.27) if j%2 else (.61,.54,.43)
            add(tuple(patch),"copper" if j%2 else "black_iron",color)
    obj=mesh_object(col,name,verts,faces,uv,tint,smooth)
    obj["authored_surface"]="fractured ash/basalt rock with localized oxidized mineral" if mineral else "fractured rock"
    return obj


deadwood=collection("deadwood")
fallen_log(deadwood,"Deadwood | split primary trunk",(-.04,-.20,.14),.12,1.12,.125,31)
fallen_log(deadwood,"Deadwood | weathered side trunk",(.01,.19,.115),-.15,.96,.105,47)
fallen_log(deadwood,"Deadwood | broken crossing limb",(.03,-.015,.255),.36,.71,.097,67,.29)
fallen_log(deadwood,"Deadwood | snapped branch",(-.37,.04,.055),.68,.37,.051,89,.35)

ore=collection("ore_pile")
rock(ore,"Ore | broad exposed vein",(-.14,.08,.008),.31,.25,.31,.25,17,True)
rock(ore,"Ore | split ridge",(.22,-.13,.005),.24,.19,.245,-.31,29,True)
rock(ore,"Ore | host fragment",(-.26,-.22,.004),.21,.17,.15,.67,51,False)
rock(ore,"Ore | dark shard",(.29,.18,.004),.18,.16,.17,.18,63,True)
rock(ore,"Ore | weathered shoulder",(.02,.31,.005),.16,.13,.115,-.4,79,False)
rock(ore,"Ore | detached rubble",(-.48,.03,.004),.11,.095,.075,.62,97,True)
rock(ore,"Ore | foot rubble",(.43,-.26,.004),.09,.076,.067,-.2,107,False)


def engine(v):
    return (v.x,v.z,-v.y)


def export(col):
    data=array.array("f")
    positions=[]
    bounds_min=[math.inf]*3
    bounds_max=[-math.inf]*3
    triangles=0
    for obj in col.objects:
        if obj.type!="MESH":
            continue
        mesh=obj.data
        mesh.calc_loop_triangles()
        uv=mesh.uv_layers["Authored atlas UV"]
        color=mesh.color_attributes["Tint"]
        normal_matrix=obj.matrix_world.to_3x3().inverted().transposed()
        for vertex in mesh.vertices:
            positions.append(engine(obj.matrix_world @ vertex.co))
        for tri in mesh.loop_triangles:
            triangles+=1
            for loop_index in tri.loops:
                vertex=mesh.vertices[mesh.loops[loop_index].vertex_index]
                p=engine(obj.matrix_world @ vertex.co)
                n=engine((normal_matrix @ mesh.corner_normals[loop_index].vector).normalized())
                t=tuple(uv.data[loop_index].uv)
                rgb=tuple(color.data[loop_index].color[:3])
                row=(*p,*rgb,*n,*t)
                if not all(math.isfinite(x) for x in row) or any(x<0 or x>1 for x in t):
                    raise RuntimeError("invalid native vertex")
                if math.hypot(*n)<.99:
                    raise RuntimeError("degenerate normal")
                i = int(t[0] * 4) + int(t[1] * 4) * 4
                allowed = {3} if col.name == "deadwood" else {1, 8, 12, 15}
                if i not in allowed or not all(0.08 <= x <= 1 for x in rgb):
                    raise RuntimeError(f"atlas/tint data invalidated: {obj.name} uv={t} rgb={rgb}")
                for i in range(3):
                    bounds_min[i]=min(bounds_min[i],p[i])
                    bounds_max[i]=max(bounds_max[i],p[i])
                data.extend(row)
    # Diameter is actual maximum horizontal separation of authored vertices,
    # not just separate x/z AABB axes.
    diameter=max(math.hypot(a[0]-b[0],a[2]-b[2]) for a in positions for b in positions)
    if diameter>1.4 or bounds_max[1]>.42 or bounds_min[1]<-.015:
        raise RuntimeError(f"{col.name}: bounds outside resource-site target: {bounds_min} {bounds_max} d={diameter}")
    if sys.byteorder!="little":
        data.byteswap()
    (ROOT/f"{col.name}.mesh").write_bytes(struct.pack("<4I",len(data)//11,1,0,1)+data.tobytes())
    print(col.name,triangles,"triangles","bounds",bounds_min,bounds_max,"diameter",diameter,flush=True)


export(deadwood)
export(ore)

# Original editable collections stay centered at their own origins. A second
# Blender scene provides clean separated collection-instance QA views.
preview=bpy.data.scenes.new("QA | resource sites")
bpy.context.window.scene=preview
preview.unit_settings.system="METRIC"
for col,x in ((deadwood,-.85),(ore,.85)):
    obj=bpy.data.objects.new(col.name+" | preview",None)
    obj.instance_type="COLLECTION"
    obj.instance_collection=col
    obj.location=(x,0,0)
    preview.collection.objects.link(obj)
ground=bpy.data.meshes.new("QA ground")
ground.from_pydata([(-10,-10,-.018),(10,-10,-.018),(10,10,-.018),(-10,10,-.018)],[],[(0,1,2,3)])
obj=bpy.data.objects.new("QA ground",ground);preview.collection.objects.link(obj)
mat=bpy.data.materials.new("QA matte neutral background")
mat.diffuse_color=(.115,.105,.087,1)
obj.data.materials.append(mat)
def light(name,location,energy,size,color):
    data=bpy.data.lights.new(name,"AREA")
    data.energy=energy;data.shape="DISK";data.size=size;data.color=color
    obj=bpy.data.objects.new(name,data);preview.collection.objects.link(obj)
    obj.location=location;obj.rotation_euler=(-obj.location).to_track_quat("-Z","Y").to_euler()
light("Key warm skylight",(-2,-3,5),430,3,(1,.86,.7))
light("Cool diffuse fill",(3,1,4),300,4,(.62,.76,1))
preview.world=bpy.data.worlds.new("QA overcast")
preview.world.use_nodes=True
preview.world.node_tree.nodes["Background"].inputs[0].default_value=(.24,.25,.27,1)
preview.world.node_tree.nodes["Background"].inputs[1].default_value=.5
camera=bpy.data.cameras.new("Orthographic material review")
camera.type="ORTHO";camera.ortho_scale=3.45
obj=bpy.data.objects.new("Orthographic material review",camera)
preview.collection.objects.link(obj)
obj.location=(.55,-4.8,5.9)
obj.rotation_euler=(Vector((0,0,.12))-obj.location).to_track_quat("-Z","Y").to_euler()
preview.camera=obj
preview.render.engine="CYCLES"
preview.cycles.samples=16
preview.cycles.use_denoising=True
preview.render.resolution_x=960
preview.render.resolution_y=480
preview.render.resolution_percentage=100
preview.render.threads_mode="FIXED"
preview.render.threads=2
preview.view_settings.view_transform="AgX"
bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE))
if os.environ.get("VEIN_SITE_PREVIEW"):
    preview.render.filepath=os.environ["VEIN_SITE_PREVIEW"]
    bpy.ops.render.render(write_still=True)
