"""Original Cinder Hearth architectural modelling in Blender 4.5.
Builds editable architecture, actual bevel modifiers, custom arch/roof/banner
mesh topology and UV material mapping. Also migrates the original three
existing prop/unit meshes to Blender UV material data without claiming new
character modelling. Native export is a separate Blender script.
"""
from pathlib import Path
import math
import os
import struct
import bpy
import bmesh
from mathutils import Vector

ASSETS = Path(os.environ["VEIN_ART_ASSETS"])
PNG = Path(os.environ["VEIN_ART_BLENDER_IMAGES"])
LEGACY = Path(os.environ["VEIN_ART_LEGACY"])
SOURCE = ASSETS / "models" / "sources" / "veinbash.blend"
MAT_NAMES = ("masonry","basalt","limestone","timber","steel","brass","team_cloth","leather",
             "black_iron","slate","skin","banner","copper","rag","door","ash_stone")
STRIDE, BORDER, TILE, SIZE = 128, 4, 120, 512
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = "METRIC"
scene.unit_settings.scale_length = 1.0

# True PBR material in the Blender source, with the authored native atlas maps.
material = bpy.data.materials.new("Veinbash | painted surface atlas")
material.use_nodes = True
nodes, links = material.node_tree.nodes, material.node_tree.links
nodes.clear()
out = nodes.new("ShaderNodeOutputMaterial")
bsdf = nodes.new("ShaderNodeBsdfPrincipled")
out.location=(500,0);bsdf.location=(180,0)
links.new(bsdf.outputs["BSDF"],out.inputs["Surface"])
def tex(name, noncolor, y):
    node=nodes.new("ShaderNodeTexImage")
    node.label=name
    node.location=(-660,y)
    im=bpy.data.images.load(str(PNG/f"vein_surface_{name}.png"))
    im.name="Veinbash "+name
    im.colorspace_settings.name="Non-Color" if noncolor else "sRGB"
    im.pack()
    node.image=im
    node.extension="EXTEND"
    return node
base=tex("albedo",False,250)
orm=tex("orm",True,-30)
normal=tex("normal",True,-340)
team=tex("team",True,-640)
split=nodes.new("ShaderNodeSeparateColor");split.location=(-350,-30)
links.new(orm.outputs["Color"],split.inputs["Color"])
links.new(split.outputs["Green"],bsdf.inputs["Roughness"])
links.new(split.outputs["Blue"],bsdf.inputs["Metallic"])
norm=nodes.new("ShaderNodeNormalMap");norm.location=(-100,-340);norm.inputs["Strength"].default_value=.75
links.new(normal.outputs["Color"],norm.inputs["Color"]);links.new(norm.outputs["Normal"],bsdf.inputs["Normal"])
# Preview one affiliation in Blender; runtime assigns team colour independently.
mix=nodes.new("ShaderNodeMixRGB");mix.blend_type="MIX";mix.location=(-340,250)
mix.inputs[1].default_value=(1,1,1,1);mix.inputs[2].default_value=(.24,.53,.80,1)
links.new(team.outputs["Alpha"],mix.inputs[0])
multiply=nodes.new("ShaderNodeMixRGB");multiply.blend_type="MULTIPLY";multiply.location=(-85,250)
multiply.inputs[0].default_value=.85
links.new(base.outputs["Color"],multiply.inputs[1]);links.new(mix.outputs[0],multiply.inputs[2])
links.new(multiply.outputs[0],bsdf.inputs["Base Color"])

def collection(name):
    col=bpy.data.collections.new(name)
    scene.collection.children.link(col)
    return col

def atlas_uv(region,u,v):
    i=MAT_NAMES.index(region)
    # Half-pixel safe inset in the padded region, matching native GL row order.
    return ((i%4*STRIDE+BORDER+.5+max(0,min(1,u))*(TILE-1))/SIZE,
            (i//4*STRIDE+BORDER+.5+max(0,min(1,v))*(TILE-1))/SIZE)

def assign_uv(obj,region):
    mesh=obj.data
    uv=mesh.uv_layers.new(name="Veinbash atlas")
    xyz=[tuple(v.co) for v in mesh.vertices]
    lo=[min(p[i] for p in xyz) for i in range(3)]
    hi=[max(p[i] for p in xyz) for i in range(3)]
    for p in mesh.polygons:
        # Project onto the most perpendicular plane; tiny bevel strips keep
        # their actual proportion instead of mapping a whole material patch.
        axis=max(range(3),key=lambda i:abs(p.normal[i]))
        a,b=((1,2),(0,2),(0,1))[axis]
        da=max(hi[a]-lo[a],1e-8);db=max(hi[b]-lo[b],1e-8)
        for k in p.loop_indices:
            v=mesh.vertices[mesh.loops[k].vertex_index].co
            u=(v[a]-lo[a])/da; w=1-(v[b]-lo[b])/db
            uv.data[k].uv=atlas_uv(region,u,w)

def recalc(mesh):
    bm=bmesh.new();bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces))
    bm.to_mesh(mesh);bm.free();mesh.update()

def mesh_object(col,name,verts,faces,region,bevel=0,segments=2,uv=True):
    mesh=bpy.data.meshes.new(name)
    mesh.from_pydata(verts,[],faces);mesh.update();recalc(mesh)
    obj=bpy.data.objects.new(name,mesh);col.objects.link(obj)
    obj.data.materials.append(material);obj["surface_region"]=region
    if bevel>0:
        bpy.context.view_layer.objects.active=obj
        mod=obj.modifiers.new("Hand-worn edge bevel","BEVEL")
        mod.width=bevel;mod.segments=segments;mod.limit_method="ANGLE";mod.angle_limit=.22
        bpy.ops.object.modifier_apply(modifier=mod.name)
    if uv:assign_uv(obj,region)
    return obj

def block(col,name,center,dimensions,region,bevel=.035):
    x,y,z=center;w,d,h=dimensions
    vertices=[(x+sx*w/2,y+sy*d/2,z+sz*h/2) for sx,sy,sz in
              [(-1,-1,-1),(1,-1,-1),(1,1,-1),(-1,1,-1),
               (-1,-1,1),(1,-1,1),(1,1,1),(-1,1,1)]]
    return mesh_object(col,name,vertices,[(0,3,2,1),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)],region,bevel)

def extrude_xz(col,name,coords,y0,y1,region,bevel=.015):
    n=len(coords)
    verts=[(x,y,z) for y in (y0,y1) for x,z in coords]
    faces=[tuple(range(n-1,-1,-1)),tuple(range(n,n*2))]
    faces += [(i,(i+1)%n,(i+1)%n+n,i+n) for i in range(n)]
    return mesh_object(col,name,verts,faces,region,bevel)

def cylinder(col,name,center,r0,r1,h,region,n=12,bevel=.025,axis=(0,0,1)):
    axis=Vector(axis).normalized();u=axis.cross(Vector((0,1,0)))
    if u.length<1e-6:u=axis.cross(Vector((1,0,0)))
    u.normalize();v=axis.cross(u).normalized()
    c=Vector(center)
    verts=[]
    for offset,r in ((-h/2,r0),(h/2,r1)):
        for i in range(n):
            angle=2*math.pi*i/n
            verts.append(tuple(c+axis*offset+r*(math.cos(angle)*u+math.sin(angle)*v)))
    faces=[tuple(range(n-1,-1,-1)),tuple(range(n,2*n))]
    faces += [(i,(i+1)%n,(i+1)%n+n,i+n) for i in range(n)]
    return mesh_object(col,name,verts,faces,region,bevel)

def beam(col,name,a,b,width,depth,region,bevel=.015):
    a,b=Vector(a),Vector(b)
    axis=(b-a).normalized()
    u=axis.cross(Vector((0,1,0)))
    if u.length<1e-6:u=axis.cross(Vector((1,0,0)))
    u.normalize();v=axis.cross(u).normalized()
    verts=[tuple(p+u*s*width/2+v*t*depth/2) for p in (a,b) for s,t in ((-1,-1),(1,-1),(1,1),(-1,1))]
    return mesh_object(col,name,verts,[(0,3,2,1),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)],region,bevel)

def arch_frame(col,name,x,y,spring,lo,hi,depth,segments=9):
    # Individually beveled voussoirs follow a true semicircle. Negative y is front.
    for i in range(segments):
        a=math.pi*i/segments+.016;b=math.pi*(i+1)/segments-.016
        poly=[]
        for r,t in ((lo,a),(hi,a),(hi,b),(lo,b)):
            poly.append((x+r*math.cos(t),spring+r*math.sin(t)))
        extrude_xz(col,f"{name} voussoir {i+1:02d}",poly,y-depth/2,y+depth/2,"limestone",.018)

def arch_panel(col,name,x,y,spring,r,base,region):
    coords=[(x-r,base),(x+r,base),(x+r,spring)]
    coords += [(x+r*math.cos(math.pi*i/12),spring+r*math.sin(math.pi*i/12)) for i in range(1,13)]
    return extrude_xz(col,name,coords,y-.035,y+.035,region,.012)

def banner(col,name,x,y,z,width,height):
    verts=[];faces=[]
    cols,rows=7,10
    for j in range(rows):
        v=j/(rows-1)
        for i in range(cols):
            u=i/(cols-1)
            px=x+(u-.5)*width
            py=y-.065*math.sin(u*math.pi*3)*math.sin(v*math.pi*.82)
            pz=z+v*height+.045*math.cos(u*math.pi*2)*(1-v)
            verts.append((px,py,pz))
    for j in range(rows-1):
        for i in range(cols-1):
            a=j*cols+i
            faces.append((a,a+1,a+1+cols,a+cols))
    obj=mesh_object(col,name,verts,faces,"banner",uv=False)
    uv=obj.data.uv_layers.new(name="Painted ember banner atlas")
    for p in obj.data.polygons:
        for loop_index in p.loop_indices:
            i=obj.data.loops[loop_index].vertex_index
            uv.data[loop_index].uv=atlas_uv("banner",(i%cols)/(cols-1),1-(i//cols)/(rows-1))
    # Material is two-sided in the source; add 8mm cloth thickness so either
    # side survives actual backface culling in the native renderer.
    bpy.context.view_layer.objects.active=obj
    mod=obj.modifiers.new("Cloth thickness","SOLIDIFY");mod.thickness=.008
    bpy.ops.object.modifier_apply(modifier=mod.name)
    return obj

hearth=collection("hearth")
# 6m square footprint, original Cinder Hearth silhouette retained, richer
# modular architecture and real openings/stone detailing.
block(hearth,"Lower basalt foundation",(0,0,.12),(5.9,5.9,.24),"basalt",.07)
block(hearth,"Dressed stone plinth",(0,0,.365),(5.42,5.32,.25),"limestone",.045)
block(hearth,"Threshold stair",(0,-2.61,.12),(1.54,.53,.24),"ash_stone",.04)
block(hearth,"Entry step",(0,-2.42,.34),(1.39,.42,.18),"limestone",.03)
base=.49;top=3.44
# Back wall and side walls; front aperture rather than painted-on wall.
block(hearth,"Rear masonry wall",(0,2.18,(base+top)/2),(4.9,.34,top-base),"masonry",.035)
for side in (-1,1):
    block(hearth,f"Side wall {side}",(side*2.28,0,(base+top)/2),(.34,4.36,top-base),"masonry",.035)
    block(hearth,f"Front flank {side}",(side*1.56,-2.18,(base+top)/2),(1.78,.34,top-base),"masonry",.035)
block(hearth,"Front lintel wall",(0,-2.18,3.05),(1.36,.34,.78),"masonry",.035)
arch_panel(hearth,"Recessed timber gate",0,-2.12,2.03,.60,.49,"door")
arch_frame(hearth,"Gate arch",0,-2.43,2.03,.59,.79,.18,11)
for side in (-1,1):
    block(hearth,f"Gate jamb {side}",(side*.70,-2.43,1.26),(.21,.23,1.54),"limestone",.025)
    block(hearth,f"Gate spring cap {side}",(side*.70,-2.45,2.02),(.31,.28,.16),"basalt",.025)
for z in (.90,1.75):
    block(hearth,"Forged door strap",(0,-2.174,z),(1.08,.055,.085),"black_iron",.012)
for x in (-.43,.43):
    cylinder(hearth,"Gate strap rivet",(x,-2.215,1.75),.035,.035,.035,"brass",8,.008,axis=(0,1,0))
for i in range(10):
    t0=i*math.tau/10;t1=(i+1)*math.tau/10
    beam(hearth,"Brass door pull",(.10+.11*math.cos(t0),-2.23,1.36+.11*math.sin(t0)),
         (.10+.11*math.cos(t1),-2.23,1.36+.11*math.sin(t1)),.025,.025,"brass",.006)
# Corner buttresses with layered caps and individual stones.
for sx in (-1,1):
    for sy in (-1,1):
        x,y=sx*2.23,sy*2.22
        block(hearth,"Buttress lower block",(x,y,1.16),(.47,.52,1.34),"basalt",.045)
        block(hearth,"Buttress recessed upper",(x,y,2.45),(.35,.38,1.26),"ash_stone",.035)
        block(hearth,"Buttress cap",(x,y,3.18),(.58,.58,.20),"limestone",.025)
        block(hearth,"Buttress collar",(x,y,1.83),(.53,.53,.13),"limestone",.02)
# Pointed lancet-like windows, actual iron grille and stone arches.
for x in (-1.33,1.33):
    for y,sgn in ((-2.365,-1),(2.365,1)):
        arch_panel(hearth,"Recessed window",x,y,2.46,.27,1.82,"black_iron")
        arch_frame(hearth,"Window arch",x,y+sgn*.055,2.46,.27,.39,.11,7)
        for side in (-1,1):
            block(hearth,"Window upright",(x+side*.33,y+sgn*.055,2.14),(.13,.13,.64),"limestone",.015)
        block(hearth,"Window sill",(x,y+sgn*.07,1.79),(.79,.19,.12),"limestone",.02)
        block(hearth,"Iron mullion",(x,y+sgn*.06,2.13),(.035,.035,.67),"steel",.006)
# Structural belt and gable ends.
block(hearth,"Upper cornice",(0,0,3.38),(5.16,4.99,.18),"limestone",.035)
for y in (-2.32,2.32):
    extrude_xz(hearth,"Stone gable",[(-2.39,3.46),(2.39,3.46),(0,5.41)],y-.11,y+.11,"masonry",.025)
    yface=y+math.copysign(.13,y)
    beam(hearth,"Timber gable brace",(-2.24,yface,3.52),(0,yface,5.31),.13,.14,"timber")
    beam(hearth,"Timber gable brace",(2.24,yface,3.52),(0,yface,5.31),.13,.14,"timber")
    beam(hearth,"Gable tie",(-2.24,yface,3.53),(2.24,yface,3.53),.14,.11,"timber")
    beam(hearth,"Gable king post",(0,yface,3.53),(0,yface,5.25),.15,.12,"timber")
# Thick roof planes with deliberate broad slate shingle textures and real eaves.
for side in (-1,1):
    x=side*2.67
    coords=[(0,5.56),(x,3.45),(x,3.31),(0,5.40)]
    extrude_xz(hearth,"Slate pitched roof",coords,-2.58,2.58,"slate",.035)
    beam(hearth,"Eave gutter",(x,-2.58,3.43),(x,2.58,3.43),.16,.19,"copper",.02)
    for y in (-2.58,2.58):
        beam(hearth,"Roof verge trim",(0,y,5.55),(x,y,3.44),.13,.15,"copper",.018)
cylinder(hearth,"Ridge seam",(0,0,5.54),.105,.105,5.17,"copper",12,.015,axis=(0,1,0))
# Octagonal lantern tower, offset rear, distinct silhouette.
tower_y=.88
cylinder(hearth,"Lantern shaft",(0,tower_y,5.25),.76,.70,1.35,"basalt",8,.035)
cylinder(hearth,"Lantern stone collar",(0,tower_y,5.98),.86,.86,.20,"limestone",8,.025)
cylinder(hearth,"Lantern floor",(0,tower_y,6.12),.66,.66,.12,"copper",8,.015)
for j in range(4):
    a=j*math.tau/4+math.pi/4
    x=.50*math.cos(a);y=tower_y+.50*math.sin(a)
    block(hearth,"Lantern carved column",(x,y,6.49),(.20,.20,.63),"limestone",.035)
    block(hearth,"Lantern column cap",(x,y,6.78),(.27,.27,.13),"brass",.02)
cylinder(hearth,"Lantern inner reliquary",(0,tower_y,6.44),.27,.20,.48,"brass",8,.02)
cylinder(hearth,"Lantern crown rim",(0,tower_y,6.84),.75,.75,.14,"copper",8,.02)
cylinder(hearth,"Lantern crown lower",(0,tower_y,7.07),.74,.44,.43,"slate",8,.03)
cylinder(hearth,"Lantern crown spire",(0,tower_y,7.49),.44,.09,.43,"copper",8,.02)
cylinder(hearth,"Finial",(0,tower_y,7.85),.10,.015,.31,"brass",8,.012)
# Original heraldic ember design on curved fabric; metal brackets remain neutral.
for x in (-1.92,1.92):
    beam(hearth,"Banner bracket",(x-.39,-2.41,2.91),(x+.39,-2.41,2.91),.075,.075,"black_iron")
    banner(hearth,"Affiliation ember banner",x,-2.56,1.03,.60,1.76)
    cylinder(hearth,"Banner pole tip",(x-.43,-2.42,2.91),.055,.015,.12,"brass",8,.01,axis=(-1,0,0))
    cylinder(hearth,"Banner pole tip",(x+.43,-2.42,2.91),.055,.015,.12,"brass",8,.01,axis=(1,0,0))

# Existing unit/ruin geometry is preserved and imported into Blender, then
# UV-mapped with original material assignments. This is a material migration
# rather than a replacement anatomy/animation asset.
PALETTE=[
    ((.25,.285,.28),"masonry"),((.145,.17,.18),"basalt"),((.39,.40,.37),"limestone"),
    ((.24,.19,.13),"timber"),((.38,.42,.43),"steel"),((.68,.48,.20),"brass"),
    ((.17,.235,.22),"team_cloth"),((.15,.29,.34),"team_cloth"),((.07,.085,.09),"black_iron"),
    ((.28,.19,.11),"leather"),((.55,.37,.25),"skin"),((.48,.35,.24),"skin"),
    ((.52,.36,.25),"skin")]
def nearest(colour,palette):
    return min(palette,key=lambda p:sum((a-b)**2 for a,b in zip(colour,p[0])))[1]
def native_to_blender(p):
    return (p[0],-p[2],p[1])
def import_legacy(name):
    b=(LEGACY/(name+".mesh")).read_bytes()
    count,frames,indices,layout=struct.unpack_from("<4I",b)
    if frames!=1 or indices or layout or count%3 or len(b)!=16+count*36:
        raise RuntimeError("expected legacy untextured triangles")
    old=list(struct.iter_unpack("<9f",b[16:]))
    verts=[native_to_blender(r[:3]) for r in old]
    faces=[(i,i+1,i+2) for i in range(0,count,3)]
    col=collection(name)
    mesh=bpy.data.meshes.new(name+" existing geometry")
    mesh.from_pydata(verts,[],faces);mesh.update()
    obj=bpy.data.objects.new(name+" • UV material migration",mesh);col.objects.link(obj)
    mesh.materials.append(material)
    palette=PALETTE[:3] if name=="ruin" else PALETTE
    uv=mesh.uv_layers.new(name="Authored atlas regions")
    i=0
    while i<len(faces):
        start=i*3
        region=nearest(old[start][3:6],palette)
        # Exact adjacent triangle pairs produced by the original quad exporter.
        pair=(i+1<len(faces) and old[start][:3]==old[start+3][:3] and
              old[start+2][:3]==old[start+4][:3] and old[start][3:6]==old[start+3][3:6] and
              old[start][6:9]==old[start+3][6:9])
        corners=((0,1),(1,1),(1,0)) if pair else ((0,1),(1,1),(.5,0))
        for loop,coord in zip(mesh.polygons[i].loop_indices,corners):
            uv.data[loop].uv=atlas_uv(region,*coord)
        if pair:
            for loop,coord in zip(mesh.polygons[i+1].loop_indices,((0,1),(1,0),(0,0))):
                uv.data[loop].uv=atlas_uv(region,*coord)
        i+=2 if pair else 1
    obj["source_status"]="Existing geometry; Blender material/UV migration only"
for name in ("roadwarden","salvager","ruin"):
    import_legacy(name)

# Make the authored hall easy to inspect in the editable source. Other models
# are separate collections at local origin, hidden from the initial viewport.
for col in scene.collection.children:
    col.hide_viewport = col.name!="hearth"
    col.hide_render = col.name!="hearth"
for obj in bpy.context.selected_objects:
    obj.select_set(False)
for obj in hearth.objects:
    obj.select_set(True)
bpy.context.view_layer.objects.active=next(iter(hearth.objects))
SOURCE.parent.mkdir(exist_ok=True)
bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE),compress=True)
print("Saved Blender authored source",SOURCE)
