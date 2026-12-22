"""Original Iron Crown production architecture. Offline Blender geometry only.
Run Blender --background --threads 2 --python-exit-code 1 --python production_author.py.
Uses the original packed Veinbash surface atlas, metre geometry, indexed native
meshes; no rendering, external internet assets or runtime generation.
"""
from pathlib import Path
import math
import random
import struct
import bpy
import bmesh
from mathutils import Vector

ROOT = Path(__file__).resolve().parent
REGIONS = ("masonry","basalt","limestone","timber","steel","brass","team_cloth","leather",
           "black_iron","slate","skin","banner","copper","rag","door","ash_stone")
STRIDE, BORDER, TILE, SIZE = 128, 4, 120, 512
UV, TINT = "Authored atlas UV", "Tint"
rng = random.Random(2081)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.name = "Iron Crown | editable production architecture"
scene.unit_settings.system = "METRIC"
scene.unit_settings.scale_length = 1.
with bpy.data.libraries.load(str(ROOT / "sources" / "veinbash.blend"), link=False) as (source, dest):
    dest.materials = ["Veinbash | painted surface atlas"]
surface = dest.materials[0]
if not surface:
    raise RuntimeError("Shared painted PBR material unavailable")
nodes, links = surface.node_tree.nodes, surface.node_tree.links
bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
base = bsdf.inputs["Base Color"]
old = base.links[0].from_socket
links.remove(base.links[0])
tint = nodes.new("ShaderNodeVertexColor")
tint.layer_name = TINT
tint.location = (-120, 535)
mul = nodes.new("ShaderNodeMixRGB")
mul.blend_type = "MULTIPLY"
mul.inputs[0].default_value = 1
mul.location = (85, 290)
links.new(old, mul.inputs[1]); links.new(tint.outputs["Color"], mul.inputs[2])
links.new(mul.outputs[0], base)


def collection(name):
    col = bpy.data.collections.new(name)
    scene.collection.children.link(col)
    return col


def atlas_uv(region, u, v):
    i = REGIONS.index(region)
    return ((i % 4 * STRIDE + BORDER + .5 + min(1., max(0., u)) * (TILE - 1)) / SIZE,
            (i // 4 * STRIDE + BORDER + .5 + min(1., max(0., v)) * (TILE - 1)) / SIZE)


def tile_rect(region, grain):
    if grain is not None and region in ("timber","door"):
        band = rng.randrange(4)
        return (band * 30 + 4) / TILE, (band * 30 + 26) / TILE, .025, .975
    if region in ("masonry", "ash_stone", "basalt", "limestone"):
        if region in ("masonry", "ash_stone"):
            x0,x1 = rng.choice(((6,40),(54,94))); y0,y1 = 57,76
        else:
            x0,x1 = rng.choice(((6,55),(69,111))); y0,y1 = 76,101
        return x0/TILE,x1/TILE,1-y1/TILE,1-y0/TILE
    return .025,.975,.025,.975


def mesh(col, name, verts, faces, region, color, grain=None, smooth=False):
    data = bpy.data.meshes.new(name)
    data.from_pydata(verts, [], faces)
    data.update()
    bm = bmesh.new()
    bm.from_mesh(data)
    if any(not e.is_manifold for e in bm.edges):
        raise RuntimeError(f"{name}: not a closed production solid")
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    bm.to_mesh(data); bm.free(); data.update()
    obj = bpy.data.objects.new(name, data)
    col.objects.link(obj)
    data.materials.append(surface)
    data.uv_layers.new(name=UV)
    data.color_attributes.new(name=TINT, type="FLOAT_COLOR", domain="CORNER")
    tex, tint = data.uv_layers[UV], data.color_attributes[TINT]
    rect = tile_rect(region, grain)
    points = [v.co.copy() for v in data.vertices]
    grain_vec = Vector(grain).normalized() if grain is not None else None
    axes = tuple(Vector(i) for i in ((1,0,0),(0,1,0),(0,0,1)))
    for polygon in data.polygons:
        polygon.use_smooth = smooth and polygon.loop_total == 4
        normal = polygon.normal
        if grain_vec is not None and abs(grain_vec.dot(normal)) < .88:
            q = grain_vec
            p = normal.cross(q).normalized()
        else:
            axis = max(range(3), key=lambda i: abs(normal[i]))
            a,b = ((1,2),(0,2),(0,1))[axis]
            p,q = axes[a],axes[b]
        u0,u1 = min(p.dot(v) for v in points),max(p.dot(v) for v in points)
        w0,w1 = min(q.dot(v) for v in points),max(q.dot(v) for v in points)
        # A part can use a narrow face projection but never sample beyond its
        # padded atlas tile. Use one fixed projection per physical face.
        for k in polygon.loop_indices:
            v = data.vertices[data.loops[k].vertex_index].co
            u = (p.dot(v)-u0)/max(u1-u0,1e-8)
            w = (q.dot(v)-w0)/max(w1-w0,1e-8)
            tex.data[k].uv = atlas_uv(region,rect[0]+(rect[1]-rect[0])*u,rect[2]+(rect[3]-rect[2])*w)
            tint.data[k].color = (*color,1.)
    obj["authored_surface"] = region
    return obj


def loft(col,name,rings,region,color,grain=None,smooth=False):
    n=len(rings[0]); verts=[tuple(p) for ring in rings for p in ring]
    if n<3 or any(len(ring)!=n for ring in rings):
        raise RuntimeError("inconsistent profile")
    faces=[tuple(reversed(range(n)))]
    for k in range(len(rings)-1):
        for j in range(n):
            a=k*n+j;b=k*n+(j+1)%n;faces.append((a,b,b+n,a+n))
    faces.append(tuple((len(rings)-1)*n+j for j in range(n)))
    return mesh(col,name,verts,faces,region,color,grain,smooth)


def octagon(w,d,b):
    return [(-w+b,-d),(w-b,-d),(w,-d+b),(w,d-b),(w-b,d),(-w+b,d),(-w,d-b),(-w,-d+b)]


def beam(col,name,a,b,width,depth,region="timber",color=None,bevel=.035):
    a,b=Vector(a),Vector(b)
    length=(b-a).length
    axis=(b-a).normalized()
    u=axis.cross(Vector((0,0,1)))
    if u.length<.05:u=axis.cross(Vector((0,1,0)))
    u.normalize(); v=axis.cross(u).normalized()
    edge=min(bevel,length*.17,width*.16,depth*.16)
    rings=[]
    for t,inset in ((0,edge*.65),(edge,0),(length-edge,0),(length,edge*.65)):
        center=a+axis*t
        rings.append([center+u*x+v*y for x,y in octagon(width/2-inset,depth/2-inset,edge)])
    if color is None:
        c=rng.uniform(.77,.98);color=(c,c*.94,c*.86)
    return loft(col,name,rings,region,color,tuple(axis) if region in ("timber","door") else None)


def box(col,name,x0,x1,y0,y1,z0,z1,region,color=None,bevel=.04,grain=None):
    edge=min(bevel,(x1-x0)*.16,(y1-y0)*.16,(z1-z0)*.17)
    cx,cy=(x0+x1)/2,(y0+y1)/2
    rings=[]
    for z,inset in ((z0,edge*.65),(z0+edge,0),(z1-edge,0),(z1,edge*.65)):
        rings.append([(cx+x,cy+y,z) for x,y in octagon((x1-x0)/2-inset,(y1-y0)/2-inset,edge)])
    if color is None:
        c=rng.uniform(.79,.98);color=(c,c*.96,c*.91)
    return loft(col,name,rings,region,color,grain)


def tube(col,name,path,radii,region,color,sides=12,grain=None,smooth=True,irregular=0):
    path=[Vector(p) for p in path]
    radial=[1+irregular*rng.uniform(-1,1) for _ in range(sides)]
    rings=[]
    for k,p in enumerate(path):
        axis=(path[min(k+1,len(path)-1)]-path[max(k-1,0)]).normalized()
        u=axis.cross(Vector((0,0,1)))
        if u.length<.05:u=axis.cross(Vector((0,1,0)))
        u.normalize(); v=axis.cross(u).normalized()
        rings.append([p+radii[k]*radial[j]*(u*math.cos(j*math.tau/sides)+v*math.sin(j*math.tau/sides))
                      for j in range(sides)])
    return loft(col,name,rings,region,color,grain,smooth)


def disk(col,name,center,axis,radius,thickness,region,color,teeth=0):
    center,axis=Vector(center),Vector(axis).normalized()
    u=axis.cross(Vector((0,0,1)))
    if u.length<.05:u=axis.cross(Vector((0,1,0)))
    u.normalize();v=axis.cross(u).normalized()
    # Broad saw teeth are actual profile geometry, not painted triangles.
    n=teeth*3 if teeth else 12
    rings=[]
    for depth,scale in ((-.5*thickness,.95),(-.32*thickness,1.),(.32*thickness,1.),(.5*thickness,.95)):
        cross=[]
        for j in range(n):
            t=j*math.tau/n
            r=radius*scale*(.84 if teeth and j%3==0 else .99 if teeth and j%3==1 else 1.)
            cross.append(center+axis*depth+r*(u*math.cos(t)+v*math.sin(t)))
        rings.append(cross)
    return loft(col,name,rings,region,color)


def rock(col,name,cx,cy,z0,rx,ry,h,region,color):
    n=7
    radii=[rng.uniform(.83,1.08) for _ in range(n)]
    rings=[]
    for z,scale,xoff in ((z0,.78,0),(z0+h*.25,1,.03),(z0+h*.81,.70,-.06),(z0+h,.30,.03)):
        rings.append([(cx+xoff*rx+rx*scale*radii[j]*math.cos(j*math.tau/n),
                       cy+ry*scale*radii[j]*math.sin(j*math.tau/n),z) for j in range(n)])
    return loft(col,name,rings,region,color)


def stone_floor(col,half_x,half_y,columns,rows,height):
    # Load-bearing actual stone tiles, all ground-facing lower faces z=0.
    for i in range(columns):
        for j in range(rows):
            x0=-half_x+2*half_x*i/columns; x1=-half_x+2*half_x*(i+1)/columns
            y0=-half_y+2*half_y*j/rows; y1=-half_y+2*half_y*(j+1)/rows
            box(col,f"Foundation ashlar {i+1}-{j+1}",x0,x1,y0,y1,0,height,
                "masonry" if (i+j)%3 else "basalt",(.86,.87,.82),.035)


def logs(col,positions,length):
    for i,(x,y,z,r) in enumerate(positions):
        a,b=y-length*.5,y+length*.5
        tube(col,f"Rough uncut log {i+1}",[(x,a,z),(x,a+.09,z),(x+.025,y,z+.035),(x,b-.09,z),(x,b,z)],
             [r*.86,r,r*.98,r*.93,r*.83],"timber",(.67,.58,.45),10,grain=(0,1,0),irregular=.085)
        # Recessed cross-cut heartwood and bark rim remain visible at distance.
        disk(col,f"Fresh log end {i+1}",(x,a-.007,z),(0,1,0),r*.76,.025,
             "timber",(.97,.87,.67))
        disk(col,f"End grain inner heart {i+1}",(x,a-.023,z),(0,1,0),r*.39,.013,
             "timber",(.85,.66,.42))


# ---------------------------- Sawmill -------------------------------------
saw=collection("sawmill")
stone_floor(saw,3.,2.,4,3,.14)
# Rear roofed saw-house: open front exposes machinery and logs to RTS camera.
for side,x in enumerate((-2.66,2.66)):
    for j,(y,z) in enumerate(((-.02,2.96),(1.72,2.45))):
        beam(saw,f"Massive timber shed post {side}-{j}",(x,y,.14),(x,y,z),.25,.25,bevel=.035)
        box(saw,f"Dressed sill under post {side}-{j}",x-.21,x+.21,y-.21,y+.21,.13,.37,
            "basalt",(.84,.86,.84),.045)
    beam(saw,f"Raked roof side beam {side}",(x,-.18,3.00),(x,1.83,2.42),.27,.23)
    beam(saw,f"Diagonal shed brace {side}",(x,1.67,.68),(x,.0,2.69),.14,.16)
for j,(y,z) in enumerate(((-.08,2.86),(1.72,2.37))):
    beam(saw,f"Long shed tie {j}",(-2.70,y,z),(2.70,y,z),.24,.24)
# Broad layered roof courses of painted weathered slate, open over the front
# workbench. Actual bevels on course edges, timber rafters under overhang.
for i,x in enumerate((-2.64,-1.34,0.,1.34,2.64)):
    beam(saw,f"Roof load-bearing rafter {i}",(x,-.19,3.01),(x,1.84,2.43),.16,.19)
for k in range(7):
    y0=-.22+k*.286; y1=y0+.36
    z0=3.10-(y0+.22)*.285; z1=3.10-(y1+.22)*.285
    # Three broad stone-like slate tile strips per course have staggered seams
    # and keep the silhouette low rather than modelling every tiny shingle.
    edges=(-2.91,-.97,.97,2.91) if k%2==0 else (-2.91,-1.48,.46,2.91)
    for j in range(3):
        left,right=edges[j:j+2]
        beam(saw,f"Slate roof course {k+1} {j+1}",((left+right)*.5,y0,z0),((left+right)*.5,y1,z1),
             right-left-.016,.084,"slate",(.85,.88,.93),.018)
# Sawn lumber rack and visible saw-table. Structures connect to the foundation.
for i,x in enumerate((-1.87,.99)):
    for j,y in enumerate((-1.45,-.58)):
        beam(saw,f"Saw bench leg {i}-{j}",(x,y,.14),(x,y,.92),.20,.20)
    beam(saw,f"Bench cross support {i}",(x,-1.55,.72),(x,-.46,.72),.21,.19)
for i,y in enumerate((-1.49,-1.11,-.73)):
    box(saw,f"Stout bench plank {i+1}",-2.06,1.16,y-.165,y+.165,.86,1.03,
        "timber",(.86,.80,.69),.025,grain=(1,0,0))
for i,y in enumerate((-1.43,-.66)):
    box(saw,f"Forged saw guide rail {i+1}",-2.03,1.13,y-.045,y+.045,1.01,1.095,
        "black_iron",(.85,.89,.92),.012)
# The prominent serrated edge is slightly exaggerated for top-down legibility.
disk(saw,"Exposed circular steel saw blade",(-.38,-1.13,1.15),(0,1,0),.66,.08,"steel",(.97,.98,.99),24)
disk(saw,"Dark forged saw hub",(-.38,-1.20,1.15),(0,1,0),.19,.12,"black_iron",(.80,.84,.88))
disk(saw,"Brass hub fastener",(-.38,-1.285,1.15),(0,1,0),.10,.10,"brass",(.88,.81,.65))
tube(saw,"Saw axle between bench bearings",[(-.38,-1.38,1.15),(-.38,-1.16,1.15),(-.38,-.48,1.15)],
     [.093,.094,.093],"black_iron",(.80,.83,.86),10)
# Large visible drive wheel behind table, actual spokes within a rim.
disk(saw,"Drive wheel steel plate",(-.38,-.48,.77),(0,1,0),.47,.12,"black_iron",(.77,.82,.86))
disk(saw,"Drive wheel bronze boss",(-.38,-.56,.77),(0,1,0),.15,.07,"brass",(.92,.85,.67))
for j in range(4):
    a=j*math.pi/2
    beam(saw,f"Wheel raised radial rib {j+1}",(-.38+.10*math.cos(a),-.56,.77+.10*math.sin(a)),
         (-.38+.40*math.cos(a),-.56,.77+.40*math.sin(a)),.105,.075,"steel",(.84,.88,.91),.018)
logs(saw,[(1.75,.50,.40,.25),(2.24,.48,.42,.27),(2.68,.48,.37,.22),
          (2.00,.48,.83,.22),(2.45,.48,.82,.22)],2.55)
for k in range(3):
    for j in range(3):
        box(saw,f"Sawn boards stack {k}-{j}",-2.28+j*.37,-1.94+j*.37,.39,1.61,.14+k*.15,.28+k*.15,
            "timber",(.89,.82,.65),.018,grain=(0,1,0))
# The 6x4 sheltered work area sits within a shared 6x6 construction
# footprint. Unroofed receiving/dispatch aprons are shallow stone at grade,
# with a small ground-level rear staging rack, not oversized building walls.
for i,(x0,x1) in enumerate(((-1.68,-.56),(-.56,.56),(.56,1.68))):
    box(saw,f"Front receiving apron slab {i+1}",x0,x1,-3.,-2.,0,.10,
        "masonry",(.89,.87,.79),.035)
for i,(x0,x1) in enumerate(((-2.78,-1.60),(-1.60,-.42))):
    box(saw,f"Rear dispatch apron slab {i+1}",x0,x1,2.,3.,0,.10,
        "basalt",(.82,.83,.80),.035)
for i,y in enumerate((2.26,2.52,2.77)):
    box(saw,f"Ground-level cut timber dispatch {i+1}",-2.70,-.58,y-.095,y+.095,.10,.27,
        "timber",(.91,.83,.67),.022,grain=(1,0,0))
# Iron Crown insignia area uses shared faction cloth mask, not a hardcoded
# global team colour. No game code depends on this object.
loft(saw,"Hanging workshop pennant",[
     [(-2.52,-.30,2.63),(-1.95,-.30,2.63),(-1.95,-.30,2.12),(-2.23,-.30,1.96),(-2.52,-.30,2.12)],
     [(-2.52,-.26,2.63),(-1.95,-.26,2.63),(-1.95,-.26,2.12),(-2.23,-.26,1.96),(-2.52,-.26,2.12)]],
     "team_cloth",(.94,.94,.92))


# ---------------------------- Smelter -------------------------------------
smelt=collection("smelter")
stone_floor(smelt,3.,3.,4,4,.16)
FX,FY=-.62,.28


def furnace_sector(name,z0,z1,outer,inner,a,b,region,color,bevel=.033):
    rings=[]
    for z,inset in ((z0,bevel*.6),(z0+bevel,0),(z1-bevel,0),(z1,bevel*.6)):
        aa,bb=a+inset/outer,b-inset/outer
        angles=[aa,(aa+bb)*.5,bb]
        rings.append([(FX+(outer-inset)*math.cos(t),FY+(outer-inset)*math.sin(t),z) for t in angles]+
                     [(FX+(inner+inset)*math.cos(t),FY+(inner+inset)*math.sin(t),z) for t in reversed(angles)])
    return loft(smelt,name,rings,region,color)


# Open radial stone shell. Omit the two sectors facing the camera, so the mouth
# is a genuine recessed opening rather than an orange texture on a solid wall.
courses=((.16,.49,1.48,.82,"basalt",False),(.49,.89,1.46,.80,"masonry",True),
         (.89,1.30,1.40,.77,"masonry",True),(1.30,1.73,1.35,.76,"masonry",True),
         (1.73,2.12,1.26,.70,"masonry",False),(2.12,2.51,1.10,.61,"masonry",False),
         (2.51,2.85,.85,.48,"basalt",False))
for k,(z0,z1,r,r0,region,opening) in enumerate(courses):
    for j in range(12):
        # j=0,1 define the front facing 60° opening centred on -Y.
        a=-2*math.pi/3+j*math.tau/12
        if opening and j in (0,1):
            continue
        shade=rng.uniform(.82,.99)
        furnace_sector(f"Furnace masonry course {k+1} sector {j+1}",z0,z1,r,r0,a,a+math.tau/12,
                       region,(shade,shade*.96,shade*.89))
# Real voussoir arch and upright jamb stones in front of the radial opening.
for sign in (-1,1):
    for k in range(2):
        x0=FX+sign*.64-.135;x1=x0+.27
        box(smelt,f"Arched mouth upright {sign}-{k}",x0,x1,-1.42,-.97,.45+k*.33,.78+k*.33,
            "limestone",(.83,.82,.74),.052)
for j in range(7):
    a,b=j*math.pi/7,(j+1)*math.pi/7
    # ring profile in the XZ plane, bevel the outer faces in depth
    rings=[]
    for y,inset in ((-1.42,.022),(-1.39,0),(-1.00,0),(-.97,.022)):
        points=[(FX+(r-inset if r>.7 else r+inset)*math.cos(t),y,
                 1.10+(r-inset if r>.7 else r+inset)*math.sin(t))
                for r,t in ((.84,a),(.84,b),(.55,b),(.55,a))]
        rings.append(points)
    loft(smelt,f"Arch mouth dressed voussoir {j+1}",rings,"limestone",(.86,.85,.76))
# Recessed crucible and a warm, textured bed of refractory slag; no fake
# emissive lighting or active flame is claimed. Active effects belong to a
# simulation-driven ECS material/light system, not a permanently lit prop.
box(smelt,"Refractory mouth hearth slab",FX-.52,FX+.52,-1.46,FY+.18,.37,.49,"basalt",
    (.76,.75,.70),.035)
for j,(x,y,r) in enumerate(((-.29,-.73,.19),(.03,-.74,.22),(.29,-.52,.17),(-.22,-.35,.18),(0,-.25,.24))):
    rock(smelt,f"Furnace refractory iron slag {j+1}",FX+x,y,.48,r,r*.85,.15,
         "copper" if j in (1,4) else "black_iron",(.99,.78,.49) if j in (1,4) else (.61,.56,.51))
# Chimney tapered octagonal courses and an open flue rim, giving a visibly
# distinct industrial stack, not a solid cylinder pasted onto the furnace.
for k,(z0,z1,r,ri) in enumerate(((2.85,3.05,.72,.44),(3.05,3.65,.53,.30),(3.65,4.14,.47,.29),(4.14,4.37,.64,.31))):
    for j in range(8):
        a=j*math.tau/8
        furnace_sector(f"Chimney flue course {k+1} sector {j+1}",z0,z1,r,ri,a,a+math.tau/8,
                       "limestone" if k==3 else "basalt",(.85,.85,.79),.027)
for k,(z0,z1,r) in enumerate(((2.92,3.09,.75),(3.61,3.72,.56))):
    for j in range(8):
        a=j*math.tau/8
        furnace_sector(f"Forged chimney ring {k+1} sector {j+1}",z0,z1,r,r-.07,a,a+math.tau/8,
                       "black_iron",(.83,.86,.89),.01)
# Thick copper tuyere/air supply pipeline bends into the stone shell.
tube(smelt,"Copper bellows duct",[(FX+1.15,FY+.29,1.42),(FX+1.30,FY+.29,1.42),
     (FX+1.59,FY+.31,1.53),(FX+1.84,FY+.36,1.77),(1.50,.68,1.84),(1.78,.68,1.84),
     (2.03,.68,1.65),(2.03,.68,1.41)],[.16]*8,"copper",(.90,.84,.69),10)
for j,(x,y,z,axis) in enumerate(((FX+1.30,FY+.29,1.42,(1,0,0)),(1.63,.68,1.84,(1,0,0)),(2.03,.68,1.49,(0,0,1)))):
    disk(smelt,f"Brass duct collar {j+1}",(x,y,z),axis,.205,.115,"brass",(.91,.85,.71))
# Bellows/work platform is physically attached beside the furnace and leaves
# its arched front visible. Folds are modelled by a ribboned leather loft.
box(smelt,"Bellows support stone footing",1.14,2.79,.02,1.63,.16,.39,"basalt",(.85,.86,.81),.07)
for j,(x,y) in enumerate(((1.32,.19),(2.60,.19),(1.32,1.39),(2.60,1.39))):
    beam(smelt,f"Bellows timber support {j+1}",(x,y,.38),(x,y,1.06),.20,.20)
box(smelt,"Bellows fixed lower plate",1.19,2.74,.10,1.50,.94,1.13,"timber",
    (.85,.77,.62),.04,grain=(1,0,0))
rings=[]
for i,(z,w,d) in enumerate(((1.11,.61,.56),(1.20,.68,.58),(1.29,.53,.45),(1.39,.65,.56),(1.48,.49,.42),(1.58,.60,.53),(1.66,.47,.42))):
    rings.append([(1.96+x,.80+y,z) for x,y in octagon(w,d,.10)])
loft(smelt,"Leather folded bellows chamber",rings,"leather",(.72,.60,.45))
box(smelt,"Bellows upper timber lever plate",1.36,2.56,.23,1.37,1.64,1.79,"timber",
    (.88,.79,.64),.036,grain=(1,0,0))
beam(smelt,"Long hand lever on bellows",(1.86,.80,1.78),(2.77,.80,2.15),.14,.14,"black_iron",(.83,.86,.90),.021)
# Casting channel, cooled iron bars and a few ore stones in a work bin.
box(smelt,"Stone casting bed",.63,2.67,-2.62,-1.18,.16,.43,"masonry",(.90,.87,.79),.06)
for i,x in enumerate((1.05,1.55,2.05)):
    box(smelt,f"Forged casting mould channel {i+1}",x-.15,x+.15,-2.47,-1.39,.40,.54,"black_iron",
        (.81,.84,.85),.028)
    box(smelt,f"Cast iron blank {i+1}",x-.09,x+.09,-2.35,-1.53,.50,.61,"steel",(.85,.88,.89),.019)
for i,(x,y,z,rx,ry,h) in enumerate(((-2.41,1.67,.16,.43,.42,.46),(-1.83,1.90,.16,.37,.40,.38),
                                 (-2.43,2.43,.16,.40,.37,.39),(-1.92,2.49,.16,.38,.35,.37))):
    rock(smelt,f"Rough iron ore in fixed charge tray {i+1}",x,y,z,rx,ry,h,"basalt",(.83,.76,.66))


# ------------------------ Construction site ------------------------------
site=collection("construction_site")
# Incomplete staggered foundation on the exterior only. The inner site remains
# bare (terrain is not duplicated as a decorative slab).
for i in range(5):
    x0=-3+i*1.2;x1=x0+1.2
    box(site,f"Back foundation course {i+1}",x0,x1,2.44,3.,0,.35,"masonry",(.89,.87,.80),.058)
    if i in (0,1,4):
        box(site,f"Front partial foundation {i+1}",x0,x1,-3.,-2.44,0,.29,"masonry",(.85,.83,.77),.048)
for side,sign in enumerate((-1,1)):
    x0,x1=(-3.,-2.48) if sign<0 else (2.48,3.)
    for j in range(4):
        y0=-2.42+j*1.22;y1=y0+1.22
        if (side==0 and j!=1) or (side==1 and j>1):
            box(site,f"Side partial foundation {side}-{j}",x0,x1,y0,y1,0,.30,
                "basalt" if j==0 else "masonry",(.86,.85,.79),.05)
# Rear asymmetrical scaffold, posts are anchored in the foundation and boards
# rest on load-bearing crossheads. Both diagonals make the form recognisable.
for j,(x,y,z0,z1) in enumerate(((-2.55,2.60,.30,2.66),(.03,2.60,.32,2.66),
                               (2.59,2.60,.30,2.66),(-2.55,1.55,0,2.43),
                               (.03,1.55,0,2.43),(2.59,1.55,0,2.43))):
    beam(site,f"Scaffold upright {j+1}",(x,y,z0),(x,y,z1),.18,.18)
for j,x in enumerate((-2.55,.03,2.59)):
    beam(site,f"Scaffold crosshead {j+1}",(x,1.40,2.12),(x,2.74,2.12),.20,.19)
for j,y in enumerate((1.64,1.99,2.34,2.60)):
    box(site,f"Temporary scaffold walkway plank {j+1}",-2.70,2.78,y-.14,y+.14,2.18,2.30,
        "timber",(.86,.79,.65),.017,grain=(1,0,0))
for j,(a,b) in enumerate(((-2.55,.03),(.03,2.59))):
    beam(site,f"Rear scaffold diagonal {j+1}",(a,2.64,.52),(b,2.64,2.23),.13,.14)
beam(site,"Left scaffold longitudinal brace",(-2.60,1.56,2.06),(2.63,1.56,2.06),.15,.17)
beam(site,"Right scaffold plank brace",(-2.55,2.67,1.19),(2.59,2.67,1.19),.14,.14)
# Angled ladder leaning from the interior to the actual scaffold platform.
for sign in (-1,1):
    x=-1.76+sign*.25
    beam(site,f"Access ladder stile {sign}",(x,.35,.08),(x,1.59,2.31),.10,.11)
for j in range(6):
    t=(j+.75)/7;y=.35+(1.59-.35)*t;z=.08+(2.31-.08)*t
    beam(site,f"Access ladder rung {j+1}",(-2.01,y,z),(-1.51,y,z),.075,.095)
# Remaining timber, dressed construction stones, and exposed corner stakes
# communicate the unfinished state, not a completed production building.
for k in range(2):
    for j in range(3):
        box(site,f"Stacked structural timber {k}-{j}",.75,2.60,-1.80+j*.29,-1.58+j*.29,
            k*.18,.18+k*.18,"timber",(.89,.82,.66),.024,grain=(1,0,0))
for j in range(3):
    box(site,f"Unlaid ashlar {j+1}",-2.35+j*.59,-1.83+j*.59,-1.98,-1.47,0,.34,"masonry",(.84,.83,.77),.052)
for x,y in ((-2.75,-2.65),(2.75,-2.65),(2.75,.6)):
    beam(site,"Unconnected setting-out stake",(x,y,0),(x,y,1.19),.12,.12,bevel=.017)


def export(col,expected_x,expected_y):
    row=struct.Struct("<11f")
    unique,indices,lookup=bytearray(),[],{}
    bounds=[[math.inf]*3,[-math.inf]*3]
    for obj in col.objects:
        data=obj.data;data.calc_loop_triangles()
        tex,tint=data.uv_layers[UV],data.color_attributes[TINT]
        expected=REGIONS.index(obj["authored_surface"])
        for tri in data.loop_triangles:
            if tri.area<=1e-11:
                raise RuntimeError(f"{obj.name}: degenerate triangle {tri.area}")
            for k in tri.loops:
                v=data.vertices[data.loops[k].vertex_index].co
                normal=data.corner_normals[k].vector
                p=(v.x,v.z,-v.y);n=(normal.x,normal.z,-normal.y)
                rgb=tuple(tint.data[k].color[:3]);uv=tuple(tex.data[k].uv)
                values=(*p,*rgb,*n,*uv)
                if (not all(math.isfinite(x) for x in values) or abs(math.hypot(*n)-1)>.001 or
                    any(c<0 or c>1 for c in uv+rgb) or int(uv[0]*4)+4*int(uv[1]*4)!=expected):
                    raise RuntimeError(f"{obj.name}: invalid atlas vertex")
                for i in range(3):
                    bounds[0][i]=min(bounds[0][i],p[i]);bounds[1][i]=max(bounds[1][i],p[i])
                record=row.pack(*values);index=lookup.get(record)
                if index is None:
                    index=len(unique)//row.size;lookup[record]=index;unique.extend(record)
                indices.append(index)
    expected_lo=(-expected_x/2,0.,-expected_y/2)
    if (any(abs(bounds[0][i]-expected_lo[i])>1e-5 for i in range(3)) or
        abs(bounds[1][0]-expected_x/2)>1e-5 or abs(bounds[1][2]-expected_y/2)>1e-5):
        raise RuntimeError(f"{col.name}: footprint/ground mismatch: {bounds}")
    count=len(unique)//row.size
    if len(indices)%3 or max(indices)>=count:
        raise RuntimeError("Invalid native indices")
    (ROOT/f"{col.name}.mesh").write_bytes(struct.pack("<4I",count,1,len(indices),1)+unique+
                                          struct.pack(f"<{len(indices)}I",*indices))
    print(col.name,len(indices)//3,"triangles",count,"unique vertices",len(col.objects),"editable parts",
          "bounds",bounds,"GPU bytes",len(unique)+len(indices)*4,flush=True)
    col["authored_footprint_x_m"]=expected_x
    col["authored_footprint_z_m"]=expected_y


export(saw,6.,6.);export(smelt,6.,6.);export(site,6.,6.)
# Keep original model collections separate; opening the source shows only
# sawmill initially, without changing mesh-local origins or native exports.
smelt.hide_viewport=True;site.hide_viewport=True
scene["art_reference"]="Iron Crown Warcraft III/Kenshi: distinct timber/stone/iron silhouettes, original geometry"
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/"production.blend"))
