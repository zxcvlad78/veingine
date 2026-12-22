"""Original conifers for Veinbash. Editable Blender geometry, cutout needle sprays.
Run Blender --background --threads 2 --python-exit-code 1 --python forest_author.py.
VEIN_FOREST_PREVIEW points to the optional visual QA PNG. Forest texture maps
come from separately authored GIMP masters; no external model or image assets.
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
ATLAS = ROOT.parent / "textures"
SIZE, STRIDE, BORDER, TILE = 1024, 512, 8, 496
REGION = {"bark": (0,0), "branch": (1,0), "needle": (0,1), "grass": (1,1)}


def uv(region, u, v):
    x,z=REGION[region]
    return ((x*STRIDE+BORDER+.5+min(1,max(0,u))*(TILE-1))/SIZE,
            (z*STRIDE+BORDER+.5+min(1,max(0,v))*(TILE-1))/SIZE)


def load_map(name, directory):
    raw=(ATLAS/f"vein_forest_{name}.tex").read_bytes()
    w,h=struct.unpack_from("<2I",raw)
    if (w,h)!=(SIZE,SIZE) or len(raw)!=8+w*h*4:
        raise RuntimeError(f"Unexpected atlas format: {name}")
    # Native first row is v=0 whereas PNG first row appears at image top.
    rows=b"".join(b"\0"+raw[8+y*w*4:8+(y+1)*w*4] for y in range(h-1,-1,-1))
    def chunk(tag, payload):
        return struct.pack(">I",len(payload))+tag+payload+struct.pack(">I",zlib.crc32(tag+payload))
    png=b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">2I5B",w,h,8,6,0,0,0))+chunk(b"IDAT",zlib.compress(rows,5))+chunk(b"IEND",b"")
    path=Path(directory)/f"{name}.png";path.write_bytes(png)
    image=bpy.data.images.load(str(path));image.name=f"Veinbash forest {name}"
    image.colorspace_settings.name="sRGB" if name=="albedo" else "Non-Color"
    image.pack()
    return image


def material():
    m=bpy.data.materials.new("Veinbash | forest cutout surface")
    m.use_nodes=True;m.surface_render_method="DITHERED"
    nodes,links=m.node_tree.nodes,m.node_tree.links
    nodes.clear()
    out=nodes.new("ShaderNodeOutputMaterial");out.location=(500,0)
    bsdf=nodes.new("ShaderNodeBsdfPrincipled");bsdf.location=(230,0)
    links.new(bsdf.outputs["BSDF"],out.inputs["Surface"])
    with tempfile.TemporaryDirectory(prefix="vein-forest-atlas-") as directory:
        maps={}
        for name,y in (("albedo",300),("orm",-50),("normal",-400)):
            node=nodes.new("ShaderNodeTexImage");node.label=name;node.location=(-700,y)
            node.image=load_map(name,directory);node.extension="EXTEND"
            maps[name]=node
    color=nodes.new("ShaderNodeVertexColor");color.layer_name="Tint";color.location=(-700,540)
    tint=nodes.new("ShaderNodeMixRGB");tint.blend_type="MULTIPLY";tint.inputs[0].default_value=1;tint.location=(-300,300)
    links.new(color.outputs["Color"],tint.inputs[1]);links.new(maps["albedo"].outputs["Color"],tint.inputs[2])
    links.new(tint.outputs[0],bsdf.inputs["Base Color"])
    cut=nodes.new("ShaderNodeMath");cut.operation="GREATER_THAN";cut.inputs[1].default_value=.5;cut.location=(-70,100)
    links.new(maps["albedo"].outputs["Alpha"],cut.inputs[0]);links.new(cut.outputs[0],bsdf.inputs["Alpha"])
    split=nodes.new("ShaderNodeSeparateColor");split.location=(-340,-50)
    links.new(maps["orm"].outputs["Color"],split.inputs["Color"])
    links.new(split.outputs["Green"],bsdf.inputs["Roughness"]);links.new(split.outputs["Blue"],bsdf.inputs["Metallic"])
    normal=nodes.new("ShaderNodeNormalMap");normal.location=(-250,-400);normal.inputs["Strength"].default_value=.65
    links.new(maps["normal"].outputs["Color"],normal.inputs["Color"]);links.new(normal.outputs["Normal"],bsdf.inputs["Normal"])
    return m


bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene
scene.name="Forest | original editable conifers"
scene.unit_settings.system="METRIC"
surface=material()


def collection(name):
    col=bpy.data.collections.new(name);scene.collection.children.link(col)
    return col


def mesh(col,name,verts,faces,tex,tint,smooth,closed):
    m=bpy.data.meshes.new(name);m.from_pydata(verts,[],faces);m.update()
    obj=bpy.data.objects.new(name,m);col.objects.link(obj)
    m.materials.append(surface);m.uv_layers.new(name="Authored atlas UV")
    m.color_attributes.new(name="Tint",type="FLOAT_COLOR",domain="CORNER")
    u=m.uv_layers["Authored atlas UV"];c=m.color_attributes["Tint"]
    m.uv_layers.active=u
    for polygon in m.polygons:
        i=polygon.index;polygon.use_smooth=smooth[i]
        for j,k in enumerate(polygon.loop_indices):
            u.data[k].uv=tex[i][j];c.data[k].color=(*tint[i],1)
    if closed:
        bm=bmesh.new();bm.from_mesh(m);bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
        bm.to_mesh(m);bm.free();m.update()
    return obj


def tube(col,name,path,radii,sides,region,seed,root_flare=False):
    """Continuous irregular trunk/branch wood with root flare and bark folds."""
    rng=random.Random(seed)
    v=[];f=[];tex=[];tint=[];smooth=[]
    lobes=[1+rng.uniform(-.13,.14)+.13*math.cos(j*math.tau*3/sides) for j in range(sides)]
    for k,p in enumerate(path):
        tangent=(path[min(k+1,len(path)-1)]-path[max(k-1,0)]).normalized()
        basis=tangent.cross(Vector((0,1,0)))
        if basis.length<.05: basis=tangent.cross(Vector((1,0,0)))
        basis.normalize();other=tangent.cross(basis).normalized()
        for j in range(sides):
            theta=j*math.tau/sides
            radius=radii[k]*lobes[j]*(1+rng.uniform(-.045,.045))
            if root_flare and k==0:radius*=1+.20*max(0,math.cos(theta*4))
            v.append(tuple(p+radius*(basis*math.cos(theta)+other*math.sin(theta))))
    def add(face,coords,color,soft=True):
        f.append(face);tex.append(coords);tint.append(color);smooth.append(soft)
    for k in range(len(path)-1):
        for j in range(sides):
            q=(j+1)%sides
            a,b,d,e=k*sides+j,k*sides+q,(k+1)*sides+j,(k+1)*sides+q
            shade=.78+.20*(1+math.cos(j*math.tau/sides))/2
            # Map full circumference; each ring segment uses a bark strip so
            # vertical grooves remain longitudinal rather than stretching.
            add((a,b,e,d),[uv(region,j/sides,0),uv(region,(j+1)/sides,0),
                            uv(region,(j+1)/sides,1),uv(region,j/sides,1)],
                (shade,shade*.95,shade*.89))
    for k in (0,len(path)-1):
        ring=[k*sides+j for j in range(sides)]
        center=len(v);v.append(tuple(path[k]))
        for j in range(sides):
            q=(j+1)%sides
            add((center,ring[j],ring[q]),[uv(region,.5,.5),
                  uv(region,.5+.18*math.cos(j*math.tau/sides),.5+.18*math.sin(j*math.tau/sides)),
                  uv(region,.5+.18*math.cos(q*math.tau/sides),.5+.18*math.sin(q*math.tau/sides))],(.71,.63,.49),False)
    return mesh(col,name,v,f,tex,tint,smooth,True)


def cards(col,name,shoots,region="needle"):
    """Merged editable curved spray sheets, not a cone or camera-facing billboard."""
    v=[];f=[];tex=[];tint=[];smooth=[]
    sections=(0,.30,.62,.86,1)
    for origin,target,width,tilt,shade,curvature in shoots:
        axis=(target-origin).normalized()
        side=Vector((-axis.y,axis.x,0))
        if side.length<.01:side=Vector((1,0,0))
        side.normalize();face=axis.cross(side).normalized()
        side=side*math.cos(tilt)+face*math.sin(tilt)
        start=len(v)
        for t in sections:
            p=origin+(target-origin)*t+Vector((0,0,curvature*math.sin(math.pi*t)))
            half=width*.5*(.84+.16*math.sin(math.pi*t))
            v.extend((tuple(p-side*half),tuple(p+side*half)))
        for k in range(len(sections)-1):
            t0,t1=sections[k:k+2]
            f.append((start+2*k,start+2*k+1,start+2*k+3,start+2*k+2))
            tex.append([uv(region,0,t0),uv(region,1,t0),uv(region,1,t1),uv(region,0,t1)])
            tint.append(tuple(min(1,c*(.85+.15*t1)) for c in shade))
            smooth.append(True)
    return mesh(col,name,v,f,tex,tint,smooth,False)


def tree(name,height,trunk_radius,root_radius,whorls,wide,seed,old=False):
    rng=random.Random(seed);col=collection(name)
    bend=Vector((rng.uniform(-.14,.14),rng.uniform(-.14,.14),0))
    def center(z):
        return Vector((0,0,z))+bend*(z/height)**1.4
    rings=[0,.18,.45,height*.17,height*.33,height*.50,height*.67,height*.83,height*.95,height]
    radii=[root_radius,trunk_radius*1.14,trunk_radius,*[trunk_radius*(1-z/height)**.79 for z in rings[3:-1]],.008]
    tube(col,"Bark trunk | weathered grooves and flared foot",[center(z) for z in rings],radii,13,"bark",seed,True)
    for j in range(5):
        angle=j*math.tau/5+rng.uniform(-.2,.2)
        d=Vector((math.cos(angle),math.sin(angle),0))
        points=[center(.38),d*(root_radius*.52)+Vector((0,0,.14)),d*root_radius+Vector((0,0,.045))]
        tube(col,f"Exposed tapered root {j+1}",points,[trunk_radius*.30,trunk_radius*.20,.012],6,"bark",seed+j+1)
    sprays=[]
    for level,(fraction,extent,count) in enumerate(whorls):
        z=height*fraction
        phase=level*2.39+rng.uniform(-.3,.3)
        for j in range(count):
            angle=phase+j*math.tau/count+rng.uniform(-.21,.21)
            d=Vector((math.cos(angle),math.sin(angle),0))
            cross=Vector((-d.y,d.x,0))
            length=extent*wide*rng.uniform(.82,1.10)
            start=center(z+rng.uniform(-.10,.10))
            droop=length*rng.uniform(.18,.34)
            # Structural branch follows tapered bent wood; needle sprays ride
            # the branch in overlapping drooping fans and crossed lateral layers.
            p1=start+d*(length*.32)+Vector((0,0,.07*length))
            p2=start+d*(length*.70)-Vector((0,0,.36*droop))
            tip=start+d*length-Vector((0,0,droop))
            if length>.6:
                radius=length*(.018 if old else .020)
                tube(col,f"Whorl {level+1} branch {j+1}",[start,p1,p2,tip],[radius,radius*.68,radius*.35,.006],5,"branch",seed+level*37+j)
            shade=(rng.uniform(.53,.73),rng.uniform(.65,.87),rng.uniform(.45,.65))
            # The main spray has dense horizontal foliage and a crossing
            # vertical/raked sheet for side-profile visibility.
            a=start+d*(length*.13)
            b=tip+d*(length*.10)-Vector((0,0,length*.09))
            sprays.append((a,b,length*.48,rng.uniform(-.35,.35),shade,length*.095))
            sprays.append((a,b,length*.33,rng.uniform(.85,1.24),shade,length*.045))
            for t,sign in ((.17,-1),(.29,1),(.40,-1),(.52,1),(.63,-1),(.74,1),(.81,-1)):
                origin=start+d*(length*t)-Vector((0,0,droop*t*.55))
                side_tip=origin+d*(length*(.57-.37*t))+cross*(sign*length*(.45-.24*t))-Vector((0,0,length*.15))
                sprays.append((origin,side_tip,length*(.31-.10*t),sign*rng.uniform(.12,.48),shade,length*.045))
    # Narrow leader, several tapered shoots forming an irregular top, not a cone.
    for j in range(7):
        angle=j*math.tau/7+rng.uniform(-.3,.3)
        d=Vector((math.cos(angle),math.sin(angle),0))
        start=center(height*(.87+.02*(j%3)))
        tip=center(height*(.98-.01*(j%3)))+d*(.14+.025*(j%2))
        sprays.append((start,tip,wide*.14,j*.50,(.69,.85,.58),.015))
    for j in range(3):
        angle=j*math.tau/3
        d=Vector((math.cos(angle),math.sin(angle),0))
        sprays.append((center(height*.91),center(height*1.004)+d*.032,wide*.075,j*1.1,(.78,.91,.65),.008))
    cards(col,"Layered drooping needles | editable spray sheets",sprays)
    return col


spruce=tree("forest_spruce",6.8,.26,.40,
            ((.19,.87,8),(.29,1,9),(.40,.91,9),(.51,.81,8),(.62,.67,7),(.73,.49,6),(.82,.33,5),(.90,.20,4)),
            1.58,31)
pine=tree("forest_pine",8.0,.31,.47,
          ((.27,.64,6),(.39,1,7),(.50,.94,8),(.61,.77,7),(.71,.58,6),(.81,.37,5),(.90,.19,4)),
          1.72,89,True)


grass=collection("forest_grass")
shoots=[]
rng=random.Random(197)
for j in range(7):
    phase=j*math.tau/7+rng.uniform(-.15,.15)
    d=Vector((math.cos(phase),math.sin(phase),0))
    origin=d*rng.uniform(.015,.065)
    target=origin+d*rng.uniform(.08,.15)+Vector((0,0,rng.uniform(.32,.43)))
    shoots.append((origin,target,rng.uniform(.26,.39),rng.uniform(-.12,.12),
                   (.82,.91,.74),.03))
cards(grass,"Grass cutout spray sheets",shoots,"grass")


def engine(v):return (v.x,v.z,-v.y)


def export(col):
    data=array.array("f");lo=[math.inf]*3;hi=[-math.inf]*3;tris=0;foot_radius=0
    for obj in col.objects:
        m=obj.data;m.calc_loop_triangles()
        tex=m.uv_layers["Authored atlas UV"];tint=m.color_attributes["Tint"]
        matrix=obj.matrix_world.to_3x3().inverted().transposed()
        foliage="needle" in obj.name.lower()
        grass_sheet=col.name=="forest_grass"
        for tri in m.loop_triangles:
            tris+=1
            if tri.area<=0:raise RuntimeError(f"{obj.name}: degenerate triangle")
            for k in tri.loops:
                p=engine(obj.matrix_world@m.vertices[m.loops[k].vertex_index].co)
                n=engine((matrix@m.corner_normals[k].vector).normalized())
                t=tuple(tex.data[k].uv);c=tuple(tint.data[k].color[:3])
                row=(*p,*c,*n,*t)
                region=int(t[0]*2)+int(t[1]*2)*2
                if not all(math.isfinite(x) for x in row) or any(x<0 or x>1 for x in t) or (region not in ({3} if grass_sheet else {2} if foliage else {0,1})):
                    raise RuntimeError(f"{obj.name}: invalid UV/vertex {row}")
                if abs(math.hypot(*n)-1)>.001:raise RuntimeError("invalid normal")
                for i in range(3):lo[i]=min(lo[i],p[i]);hi[i]=max(hi[i],p[i])
                if not foliage and not grass_sheet and p[1]<=.45: footprint=math.hypot(p[0],p[2]);foot_radius=max(foot_radius,footprint)
                data.extend(row)
    if sys.byteorder!="little":data.byteswap()
    (ROOT/f"{col.name}.mesh").write_bytes(struct.pack("<4I",len(data)//11,1,0,1)+data.tobytes())
    print(col.name,tris,"triangles","bounds",lo,hi,"ground wood radius",foot_radius,flush=True)


export(spruce);export(pine);export(grass)

preview=bpy.data.scenes.new("QA | forest full silhouettes")
bpy.context.window.scene=preview
preview.unit_settings.system="METRIC"
for col,x in ((spruce,-2.4),(pine,2.4)):
    obj=bpy.data.objects.new(col.name+" review",None);obj.instance_type="COLLECTION";obj.instance_collection=col
    obj.location=(x,0,0);preview.collection.objects.link(obj)
for a in range(7):
    obj=bpy.data.objects.new(f"Grass review {a}",None);obj.instance_type="COLLECTION";obj.instance_collection=grass
    obj.location=(-3+a,-2-.45*(a%2),0);obj.rotation_euler.z=.72*a;preview.collection.objects.link(obj)
plane=bpy.data.meshes.new("QA earthen ground")
plane.from_pydata([(-25,-25,-.06),(25,-25,-.06),(25,25,-.06),(-25,25,-.06)],[],[(0,1,2,3)])
obj=bpy.data.objects.new("QA earthen ground",plane);preview.collection.objects.link(obj)
mat=bpy.data.materials.new("QA dark moss");mat.diffuse_color=(.075,.087,.048,1);obj.data.materials.append(mat)
def light(name,loc,energy,size,color):
    data=bpy.data.lights.new(name,"AREA");data.energy=energy;data.shape="DISK";data.size=size;data.color=color
    obj=bpy.data.objects.new(name,data);preview.collection.objects.link(obj)
    obj.location=loc;obj.rotation_euler=(Vector((0,0,3.8))-obj.location).to_track_quat("-Z","Y").to_euler()
light("Cool diffuse skylight",(-5,-6,12),3100,6,(.78,.87,1))
light("Warm broken sunlight",(6,2,11),2700,5,(1,.86,.65))
preview.world=bpy.data.worlds.new("QA foggy overcast")
preview.world.use_nodes=True
preview.world.node_tree.nodes["Background"].inputs[0].default_value=(.24,.25,.27,1)
preview.world.node_tree.nodes["Background"].inputs[1].default_value=.6
camera=bpy.data.cameras.new("Orthographic forest material review");camera.type="ORTHO";camera.ortho_scale=11.4
obj=bpy.data.objects.new("Orthographic forest material review",camera);preview.collection.objects.link(obj)
obj.location=(1.3,-13.5,13.8)
obj.rotation_euler=(Vector((0,0,3.8))-obj.location).to_track_quat("-Z","Y").to_euler()
preview.camera=obj
preview.render.engine="CYCLES";preview.cycles.samples=12;preview.cycles.use_denoising=True
preview.render.resolution_x=960;preview.render.resolution_y=720;preview.render.resolution_percentage=100
preview.render.threads_mode="FIXED";preview.render.threads=2
preview.view_settings.view_transform="AgX"
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/"forest.blend"))
if os.environ.get("VEIN_FOREST_PREVIEW"):
    preview.render.filepath=os.environ["VEIN_FOREST_PREVIEW"];bpy.ops.render.render(write_still=True)
