"""Original Veinbash dusk menu painting from editable authored game collections.
Run Blender 5.3.1 --background --threads 2 --python-exit-code 1 --python this.py -- MODELS_DIR OUTPUT_DIR
Offline only; never invoked by game. Only writes supplied output directory.
"""
from pathlib import Path
import math,random,struct,sys
import bpy
import numpy as np
from mathutils import Vector

if "--" not in sys.argv or len(sys.argv[sys.argv.index("--")+1:]) not in (2,3):
    raise RuntimeError("Supply original models directory and separate output directory")
models,out=map(lambda p:Path(p).resolve(),sys.argv[sys.argv.index("--")+1:sys.argv.index("--")+3])
if out==models or models in out.parents or out in models.parents:
    raise RuntimeError("Output must be isolated from original game model sources")
out.mkdir(parents=True,exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
sc=bpy.context.scene
sc.name="Veinbash | Cinder Hearth at the edge of the Ashwood"
sc.unit_settings.system='METRIC'
def append(path,names):
    with bpy.data.libraries.load(str(models/path),link=False) as (src,dst):
        if any(n not in src.collections for n in names):
            raise RuntimeError(f"Original authored collections missing in {path}: {src.collections}")
        dst.collections=list(names)
    return dict(zip(names,dst.collections))
cols={}
cols.update(append("hearth_v2.blend",["hearth"]))
cols.update(append("forest.blend",["forest_pine","forest_spruce"]))
cols.update(append("landscape_detail.blend",["rock_ridge"]))
cols.update(append("landscape_props.blend",["broken_timber","dry_tuft"]))
def place(name,location,scale=1,yaw=0):
    ob=bpy.data.objects.new(name,None)
    ob.instance_type="COLLECTION";ob.instance_collection=cols[name]
    sc.collection.objects.link(ob)
    ob.location=location;ob.scale=(scale,)*3;ob.rotation_euler.z=yaw
    return ob

# Original architectural silhouette left; open, darker trail behind central
# menu panel. Pines flank on the right and a distant irregular forest skyline.
place("hearth",(-7.3,1.3,0),1.25,math.radians(-18))
rng=random.Random(243917)
for x,y,s in [(-14,7,1.5),(-10,9,1.08),(-4.6,11,.95),(6.1,8,1.15),(9.8,5.2,1.4),(13.7,1.9,1.55),(12.4,-5,1.25),(8.2,1.5,.75)]:
    place(rng.choice(["forest_pine","forest_spruce"]),(x,y,0),s,rng.random()*math.tau)
for i in range(13):
    place(rng.choice(["forest_pine","forest_spruce"]),(-20+i*3.2+rng.random(),18+rng.random()*5,-.05),.75+rng.random()*.38,rng.random()*math.tau)
for x,y,s in [(-12,-7,1.2),(-10.8,-4,.75),(9.8,-5,1.05),(13,-7,.9),(-14,0,1.4)]:
    place("rock_ridge",(x,y,0),s,rng.random()*math.tau)
for i in range(84):
    x=rng.choice((-1,1))*(4.4+rng.random()*9)
    y=-12+rng.random()*22
    place(rng.choice(["broken_timber","dry_tuft","dry_tuft","dry_tuft"]),(x,y,.04),.6+rng.random()*.9,rng.random()*math.tau)

# Cluster existing dry grass at the edge of the forest and rough path. Exact
# height agrees with the authored terrain surface, avoiding floating props.
for cx,cy,r,n in [(-11,-9,4,36),(10,-8,4,36),(-5,5,3,44),(6,3,3,44),(-12,6,3,38),(12,6,3,38),(-8,-16,3,35),(8,-16,3,35)]:
    for _ in range(n):
        a=rng.random()*math.tau; d=r*math.sqrt(rng.random());X=cx+math.cos(a)*d;Y=cy+math.sin(a)*d
        if abs(X)<3.8:continue
        z=-.08+.10*math.sin(X*.29)*math.cos(Y*.21)+.045*math.sin(X*.81+Y*.64)
        place("dry_tuft",(X,Y,z-.025),rng.uniform(1.05,2),rng.random()*math.tau)

# Additional dark foliage layers break up the skyline.
for row in range(2):
    for i in range(16):
        x=-25+i*3.35+rng.uniform(-.7,.7); y=24+row*6+rng.uniform(-1.3,1.3)
        z=max(0,min(1,(y-23)/15)**2*(5+3*math.sin(x*.057+y*.025)+1.4*math.cos(x*.15-y*.12)))
        place(rng.choice(["forest_pine","forest_spruce"]),(x,y,z),rng.uniform(.72,1.15),rng.random()*math.tau)

# The landscape is an original modest irregular height field, not a texture
# over a flat background rectangle. Coarse metre relief and ash/soil shading.
size=129
verts=[];faces=[]
for y in range(size):
    for x in range(size):
        X=x-64;Y=y-48
        z=-.08+.10*math.sin(X*.29)*math.cos(Y*.21)+.045*math.sin(X*.81+Y*.64)
        # Rising rocky hills close the distant horizon without a flat sky seam.
        if Y>23:z+=min(1,(Y-23)/15)**2*(5+3*math.sin(X*.057+Y*.025)+1.4*math.cos(X*.15-Y*.12))
        verts.append((X,Y,z))
for y in range(size-1):
    for x in range(size-1):
        a=y*size+x;faces.append((a,a+1,a+1+size,a+size))
mesh=bpy.data.meshes.new("Ashwood ground surface")
mesh.from_pydata(verts,[],faces);mesh.update()
ob=bpy.data.objects.new(mesh.name,mesh);sc.collection.objects.link(ob)
for p in mesh.polygons:p.use_smooth=True
m=bpy.data.materials.new("Ash and old soil | coarse painted earth");m.use_nodes=True
n=m.node_tree.nodes;links=m.node_tree.links;bs=n.get("Principled BSDF")
tex=n.new("ShaderNodeTexNoise");tex.inputs["Scale"].default_value=1.7;tex.inputs["Detail"].default_value=4
coords=n.new("ShaderNodeTexCoord");links.new(coords.outputs["Object"],tex.inputs["Vector"])
ramp=n.new("ShaderNodeValToRGB")
ramp.color_ramp.elements[0].position=.23;ramp.color_ramp.elements[0].color=(.022,.025,.014,1)
ramp.color_ramp.elements[1].position=.78;ramp.color_ramp.elements[1].color=(.15,.12,.064,1)
ramp.color_ramp.elements.new(.42).color=(.033,.063,.023,1)
ramp.color_ramp.elements.new(.61).color=(.12,.084,.041,1)
broad=n.new("ShaderNodeTexNoise");broad.inputs["Scale"].default_value=.31;broad.inputs["Detail"].default_value=2;links.new(coords.outputs["Object"],broad.inputs["Vector"])
blend=n.new("ShaderNodeMixRGB");blend.blend_type="MIX";blend.inputs[0].default_value=.63;links.new(tex.outputs["Fac"],blend.inputs[1]);links.new(broad.outputs["Fac"],blend.inputs[2]);links.new(blend.outputs[0],ramp.inputs["Fac"]);links.new(ramp.outputs["Color"],bs.inputs["Base Color"])
rough=n.new("ShaderNodeMapRange");rough.inputs["To Min"].default_value=.68;rough.inputs["To Max"].default_value=.96;links.new(tex.outputs["Fac"],rough.inputs["Value"]);links.new(rough.outputs[0],bs.inputs["Roughness"])
bump=n.new("ShaderNodeBump");bump.inputs["Strength"].default_value=.36;bump.inputs["Distance"].default_value=.14
fine=n.new("ShaderNodeTexNoise");fine.inputs["Scale"].default_value=9;fine.inputs["Detail"].default_value=2;links.new(coords.outputs["Object"],fine.inputs["Vector"]);links.new(fine.outputs["Fac"],bump.inputs["Height"]);links.new(bump.outputs["Normal"],bs.inputs["Normal"])
mesh.materials.append(m)

# Retain the original packed painted albedo, normal and roughness atlas.
# Layer coarse weathering and a denser micro-relief in object coordinates.
for mat in bpy.data.materials:
    if mat==m or not mat.use_nodes or mat.name.startswith("Veinbash | forest"):continue
    nodes=mat.node_tree.nodes; lk=mat.node_tree.links; pbs=next((x for x in nodes if x.type=="BSDF_PRINCIPLED"),None)
    if not pbs:continue
    tc=nodes.new("ShaderNodeTexCoord"); coarse=nodes.new("ShaderNodeTexNoise"); coarse.inputs["Scale"].default_value=3.0; coarse.inputs["Detail"].default_value=3.0
    lk.new(tc.outputs["Object"],coarse.inputs["Vector"])
    wear=nodes.new("ShaderNodeValToRGB");wear.color_ramp.elements[0].position=.18;wear.color_ramp.elements[0].color=(.48,.45,.37,1);wear.color_ramp.elements[1].position=.84;wear.color_ramp.elements[1].color=(1.15,1.08,.95,1);lk.new(coarse.outputs["Fac"],wear.inputs["Fac"])
    ci=pbs.inputs["Base Color"]; original=ci.links[0].from_socket if ci.is_linked else None
    mix=nodes.new("ShaderNodeMixRGB");mix.blend_type="MULTIPLY";mix.inputs[0].default_value=.62
    if original:lk.new(original,mix.inputs[1])
    else:mix.inputs[1].default_value=ci.default_value
    lk.new(wear.outputs["Color"],mix.inputs[2]);lk.new(mix.outputs[0],ci)
    micro=nodes.new("ShaderNodeTexNoise");micro.inputs["Scale"].default_value=16;micro.inputs["Detail"].default_value=2;lk.new(tc.outputs["Object"],micro.inputs["Vector"])
    b=nodes.new("ShaderNodeBump");b.inputs["Strength"].default_value=.28;b.inputs["Distance"].default_value=.045;lk.new(micro.outputs["Fac"],b.inputs["Height"])
    ni=pbs.inputs["Normal"]; original=ni.links[0].from_socket if ni.is_linked else None
    if original:lk.new(original,b.inputs["Normal"])
    lk.new(b.outputs["Normal"],ni)
# Only the backdrop copies of authored rock meshes get rounded chips, not gameplay assets.
for rock in cols["rock_ridge"].all_objects:
    if rock.type!="MESH":continue
    mod=rock.modifiers.new("Weathered fractured edges", "BEVEL");mod.width=.045;mod.segments=3;mod.limit_method="ANGLE";mod.angle_limit=.4
    for face in rock.data.polygons:face.use_smooth=True
    wn=rock.modifiers.new("Weighted rock surface normals", "WEIGHTED_NORMAL");wn.keep_sharp=True

world=bpy.data.worlds.new("Cold ashwood overcast");world.use_nodes=True
bg=world.node_tree.nodes.get("Background");bg.inputs[0].default_value=(.15,.20,.32,1);bg.inputs[1].default_value=.62
sc.world=world
def area(name,pos,target,energy,color,size):
    data=bpy.data.lights.new(name,"AREA");data.energy=energy;data.color=color;data.shape="DISK";data.size=size
    obj=bpy.data.objects.new(name,data);sc.collection.objects.link(obj)
    obj.location=pos;obj.rotation_euler=(Vector(target)-obj.location).to_track_quat("-Z","Y").to_euler()
area("Copper dusk through ash haze",(-12,-7,13),(-6,1,2),1800,(1,.57,.30),9)
area("Cool treeline separation",(10,9,13),(10,2,4),3200,(.43,.57,1),12)
area("Distant violet ridge fill",(1,33,19),(0,17,5),7200,(.48,.57,.99),26)
area("Soft blue foreground rim",(4,-11,11),(0,1,1),750,(.48,.68,1),14)
area("Warm hearth approach",(-8,-3,3),(-7,1,2),180,(1,.38,.12),2)
cam=bpy.data.cameras.new("Menu framing")
obj=bpy.data.objects.new(cam.name,cam);sc.collection.objects.link(obj)
obj.location=(0,-31,10);obj.rotation_euler=(Vector((0,6,3.8))-obj.location).to_track_quat("-Z","Y").to_euler()
cam.type="ORTHO";cam.ortho_scale=29;sc.camera=obj
# Distance fog remains separate from the authored world and from HUD.
sc.view_layers[0].use_pass_mist=True
world.mist_settings.start=17;world.mist_settings.depth=45;world.mist_settings.falloff="QUADRATIC"
sc.use_nodes=True;nt=sc.node_tree;nt.nodes.clear();rn=nt.nodes.new("CompositorNodeRLayers");scale=nt.nodes.new("CompositorNodeMath");scale.operation="MULTIPLY";scale.inputs[1].default_value=.57;nt.links.new(rn.outputs["Mist"],scale.inputs[0]);mix=nt.nodes.new("CompositorNodeMixRGB");mix.blend_type="MIX";mix.inputs[2].default_value=(.045,.055,.095,1);nt.links.new(scale.outputs[0],mix.inputs[0]);nt.links.new(rn.outputs["Image"],mix.inputs[1]);comp=nt.nodes.new("CompositorNodeComposite");nt.links.new(mix.outputs[0],comp.inputs["Image"])

sc.render.engine="CYCLES";sc.cycles.device="CPU";sc.cycles.samples=16 if "--preview" in sys.argv else 64
sc.cycles.adaptive_threshold=.015
sc.cycles.use_denoising=False;sc.cycles.seed=243917
sc.render.threads_mode="FIXED";sc.render.threads=2
sc.render.resolution_x=1536;sc.render.resolution_y=1024;sc.render.resolution_percentage=50 if "--preview" in sys.argv else 100
sc.view_settings.view_transform="AgX"
sc.render.image_settings.file_format="PNG";sc.render.image_settings.color_mode="RGBA"
sc.render.film_transparent=False;sc.render.filepath=str(out/"menu_backdrop_raw.png")
# All linked sources are actual original packed authored materials.
# Reject missing external paths, rather than silently rendering pink material.
for im in bpy.data.images:
    if im.source=="FILE" and not im.packed_file:
        raise RuntimeError(f"Unpacked image in source collection: {im.name}")
bpy.ops.wm.save_as_mainfile(filepath=str(out/"menu_backdrop.blend"))
bpy.ops.render.render(write_still=True)
print("RAW",sc.render.filepath,flush=True)
