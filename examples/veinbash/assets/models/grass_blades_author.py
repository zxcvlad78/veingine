"""Original Veinbash harvestable meadow grass: upright narrow folded blades.

Blender --background --threads 2 --python-exit-code 1 --python grass_blades_author.py
Preserves the original seven root groups and world footprint, existing forest
PBR atlas and texture binding. Uses actual curved tapered geometry rather
than mapping the entire broad alpha-cutout tuft onto broad crossed cards.
Outputs high/mid/far native indexed meshes plus editable Blender source.
Original landscape_detail.blend and authoring script remain unchanged.
"""
from pathlib import Path
import math
import random
import struct
import bpy
from mathutils import Vector

ROOT=Path(__file__).resolve().parent
UV='Authored atlas UV';TINT='Tint';ROW=struct.Struct('<11f')
ATLAS_SIZE=1024;GRASS_ORIGIN=520;GRASS_TILE=496
# Verified existing atlas grass base interior: a 64x64 opaque leaf patch.
# Individual actual ribbon geometry defines each blade silhouette; using an
# interior botanical colour/roughness/normal patch avoids repeating 82 printed
# blades on every broad quad. It remains within authored tile 3.
PATCH=(195,51,258,114)
CENTERS=((0,.01),(-.28,-.05),(.25,-.12),(.02,.31),(-.25,.25),(.26,.26),(.02,-.30))
RADIUS_MAX=.617
rng=random.Random(28649)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene;scene.unit_settings.system='METRIC';scene.name='Veinbash | editable curved harvest grass'
with bpy.data.libraries.load(str(ROOT/'forest.blend'),link=False) as (src,dst):
    dst.materials=['Veinbash | forest cutout surface']
material=dst.materials[0]
if not material:raise RuntimeError('missing shared painted forest atlas')
# Include the original broad-card mesh only in an explicit comparison view.
with bpy.data.libraries.load(str(ROOT/'landscape_detail.blend'),link=False) as (src,dst):
    dst.collections=['forest_grass_dense']
old=dst.collections[0]
if old is None:raise RuntimeError('missing original grass reference collection')
old.name='Reference | previous crossed broad cards'


def verify_patch():
    d=(ROOT.parent/'textures/vein_forest_albedo.tex').read_bytes()
    w,h=struct.unpack_from('<2I',d)
    if (w,h)!=(ATLAS_SIZE,ATLAS_SIZE) or len(d)!=8+w*h*4:raise RuntimeError('unexpected forest atlas format')
    x0,y0,x1,y1=PATCH
    alpha=min(d[8+((GRASS_ORIGIN+y)*w+GRASS_ORIGIN+x)*4+3] for y in range(y0,y1+1) for x in range(x0,x1+1))
    if alpha<230:raise RuntimeError('authored opaque leaf sample changed; reselect actual botanical patch')
    print('Verified existing opaque grass tile patch',PATCH,'min alpha',alpha,flush=True)
verify_patch()


def vec(p):return Vector(p)


def uv(patch,u,v):
    x0,y0,x1,y1=patch
    return ((GRASS_ORIGIN+x0+.5+u*(x1-x0))/ATLAS_SIZE,
            (GRASS_ORIGIN+y0+.5+v*(y1-y0))/ATLAS_SIZE)


def blades():
    """One shared source for all geometric LODs, retaining spatial clump
    locations and selecting well-distributed tall silhouettes in reductions."""
    result=[]
    for i,(x,y) in enumerate(CENTERS):
        phase=rng.uniform(0,math.tau)
        group=[]
        for j in range(13):
            theta=phase+j*math.tau/13+rng.uniform(-.16,.16)
            forward=vec((math.cos(theta),math.sin(theta),0));side=vec((-forward.y,forward.x,0))
            origin=vec((x,y,-.018))+forward*rng.uniform(.012,.053)+side*rng.uniform(-.023,.023)
            # Irregular sparse tall stalks and dense shorter young blades.
            tall=.5+.5*math.sin(j*2.399+i*.6)
            height=.16+.149*tall+rng.uniform(-.025,.008);height=max(.145,min(.309,height))
            lean=rng.uniform(.050,.19)*(1.08-.24*tall)
            width=rng.uniform(.021,.040)
            bend=rng.uniform(-.018,.018);fold=rng.uniform(.09,.18)
            # Use small varied crops wholly inside opaque natural leaf patch.
            x0=rng.randint(204,230);y0=rng.randint(58,74)
            patch=(x0,y0,x0+rng.randint(15,27),y0+rng.randint(28,38))
            if patch[2]>PATCH[2] or patch[3]>PATCH[3]:raise RuntimeError('UV outside sampled leaf')
            shade=rng.uniform(.86,1.)
            group.append((origin,forward,side,height,lean,width,bend,fold,patch,shade))
        result.append(group)
    return result


def blade_point(b,t):
    o,d,s,h,lean,w,bend,fold,patch,shade=b
    return o+d*(lean*t**1.72)+s*(bend*math.sin(math.pi*t))+vec((0,0,(h-o.z)*(t+.10*math.sin(math.pi*t))))


def section(b,t,width_scale,folded):
    o,d,s,h,lean,w,bend,fold,patch,shade=b;p=blade_point(b,t)
    # Taper sharply above the midsection, broadest just beyond soil roots.
    spread=(.52+.48*math.sin(math.pi*min(1.,t/.85))) if t<.69 else max(.08,.70*(1.-t)/.31)
    half=w*.5*width_scale*spread
    axis=(blade_point(b,min(1,t+.012))-blade_point(b,max(0,t-.012))).normalized()
    side=s.normalized() if t==0. else (s-axis*s.dot(axis)).normalized();normal=axis.cross(side).normalized()
    # A shallow V fold, plus true curved centerline, gives actual leaf volume
    # and changing tangent orientation while keeping a narrow silhouette.
    return ([p-side*half,p+normal*w*fold*math.sin(math.pi*t),p+side*half]
            if folded else [p-side*half,p+side*half])


def add_blade(b,level,verts,faces,tex,tints):
    patch=b[8];shade=b[9]
    def add_vertex(p,u,t):
        idx=len(verts);verts.append(tuple(p));tex.append(uv(patch,u,t))
        # Dark rooted juvenile blades and muted olive tips. Geometry casts its
        # own shadows; no directional lighting is painted into the surface.
        tints.append((shade*(.66+.23*t),shade*(.50+.28*t),shade*(.60+.21*t)))
        return idx
    if level==2:
        # A bent triangular blade silhouette with two triangles, modest width
        # bias to maintain a leaf at small projection. No broad cutout card.
        a,b0=section(b,0,1.43,False);mid=section(b,.56,1.43,False)[1]
        i0=add_vertex(a,0,0);i1=add_vertex(b0,1,0);i2=add_vertex(mid,1,.56);i3=add_vertex(blade_point(b,1),.5,1)
        faces.extend(((i0,i1,i2),(i0,i2,i3)))
        return
    folded=level==0;ts=(0,.28,.66) if folded else (0,.54)
    width_scale=1. if folded else 1.18;n=3 if folded else 2;rings=[]
    for t in ts:
        points=section(b,t,width_scale,folded)
        rings.append([add_vertex(p,k/(n-1),t) for k,p in enumerate(points)])
    for a,c in zip(rings,rings[1:]):
        for j in range(n-1):faces.append((a[j],a[j+1],c[j+1],c[j]))
    tip=add_vertex(blade_point(b,1),.5,1)
    for j in range(n-1):faces.append((rings[-1][j],rings[-1][j+1],tip))


def make(level,source):
    name='forest_grass_dense'+('' if level==0 else f'_lod{level}')
    col=bpy.data.collections.new(name);scene.collection.children.link(col)
    vs=[];fs=[];uvs=[];tint=[]
    # All LODs retain each of seven actual roots. Alternating angular choices
    # keep comparable tuft headings in the medium and distant shape.
    pick=range(13) if level==0 else (0,2,4,6,8,10,12) if level==1 else (1,4,7,10)
    for group in source:
        for i in pick:add_blade(group[i],level,vs,fs,uvs,tint)
    d=bpy.data.meshes.new(name+' | each blade individually editable');d.from_pydata(vs,[],fs);d.update()
    ob=bpy.data.objects.new(name,d);col.objects.link(ob);d.materials.append(material)
    d.uv_layers.new(name=UV);d.color_attributes.new(name=TINT,domain='CORNER',type='FLOAT_COLOR')
    for p in d.polygons:
        p.use_smooth=level!=2
        for k in p.loop_indices:
            index=d.loops[k].vertex_index
            d.uv_layers[UV].data[k].uv=uvs[index];d.color_attributes[TINT].data[k].color=(*tint[index],1.)
    return col


def engine(v):return (v.x,v.z,-v.y)


def export(col):
    unique=bytearray();lookup={};indices=[];raw=[];lo=[math.inf]*3;hi=[-math.inf]*3;radius=0.;area=math.inf
    for ob in col.objects:
        d=ob.data;d.calc_loop_triangles()
        for tri in d.loop_triangles:
            if tri.area<1e-10:raise RuntimeError('degenerate blade '+col.name)
            area=min(area,tri.area)
            for k in tri.loops:
                p=engine(d.vertices[d.loops[k].vertex_index].co);n=engine(d.corner_normals[k].vector.normalized())
                t=tuple(d.uv_layers[UV].data[k].uv);c=tuple(d.color_attributes[TINT].data[k].color[:3]);row=(*p,*c,*n,*t)
                if not all(math.isfinite(x) for x in row) or any(not 0<=x<=1 for x in (*c,*t)) or abs(math.hypot(*n)-1)>.001:raise RuntimeError('invalid native craft blade')
                if int(t[0]*2)+int(t[1]*2)*2!=3:raise RuntimeError('invalid forest grass region')
                lo=[min(lo[i],p[i]) for i in range(3)];hi=[max(hi[i],p[i]) for i in range(3)];radius=max(radius,math.hypot(p[0],p[2]))
                rec=ROW.pack(*row);raw.append(rec);index=lookup.get(rec)
                if index is None:index=len(unique)//ROW.size;lookup[rec]=index;unique.extend(rec)
                indices.append(index)
    if b''.join(unique[i*ROW.size:(i+1)*ROW.size] for i in indices)!=b''.join(raw):raise RuntimeError('indexing changed blade')
    if radius>RADIUS_MAX or hi[1]>.311 or lo[1]<-.019:raise RuntimeError(f'grass footprint changed {radius}, {lo}, {hi}')
    payload=struct.pack('<4I',len(lookup),1,len(indices),1)+unique+struct.pack(f'<{len(indices)}I',*indices)
    print(col.name,len(indices)//3,'triangles',len(lookup),'vertices',len(payload),'bytes','bounds',lo,hi,'radius',radius,'min area',area,flush=True)
    return ROOT/(col.name+'.mesh'),payload,len(indices)//3


source=blades();pending=[];cols=[]
for level in range(3):
    col=make(level,source);cols.append(col);pending.append(export(col))
if not pending[0][2]>pending[1][2]>pending[2][2] or pending[2][2]>56:raise RuntimeError('unacceptable far geometry cost')
for path,data,_ in pending:path.write_bytes(data)
# Editable comparison scene with identical camera, old broad patches and new
# true blades. Optional small CPU-only Cycles preview, never rendered on import.
preview=bpy.data.scenes.new('QA | previous grass and true blade LODs');bpy.context.window.scene=preview
for col,x in zip((old,*cols),(-1.85,-.61,.62,1.85)):
    ob=bpy.data.objects.new(col.name+' review',None);ob.instance_type='COLLECTION';ob.instance_collection=col;ob.location=(x,0,0);preview.collection.objects.link(ob)
d=bpy.data.meshes.new('Neutral comparison ground');d.from_pydata([(-6,-4,-.014),(6,-4,-.014),(6,4,-.014),(-6,4,-.014)],[],[(0,1,2,3)])
g=bpy.data.objects.new('Neutral earth',d);preview.collection.objects.link(g);mat=bpy.data.materials.new('Earth',);mat.diffuse_color=(.17,.145,.09,1);d.materials.append(mat)
def light(name,position,energy,size,color):
    ld=bpy.data.lights.new(name,'AREA');ld.energy=energy;ld.shape='DISK';ld.size=size;ld.color=color;o=bpy.data.objects.new(name,ld);preview.collection.objects.link(o);o.location=position;o.rotation_euler=(vec((0,0,.1))-o.location).to_track_quat('-Z','Y').to_euler()
light('Warm broken sun',(-3,-4,5),550,3,(1,.88,.69));light('Cool fill',(3,3,5),360,4,(.72,.87,1))
preview.world=bpy.data.worlds.new('Soft daylight');preview.world.use_nodes=True;preview.world.node_tree.nodes['Background'].inputs[0].default_value=(.24,.28,.30,1);preview.world.node_tree.nodes['Background'].inputs[1].default_value=.5
cam=bpy.data.cameras.new('Near gameplay-like meadow review');cam.type='ORTHO';cam.ortho_scale=5.28;ob=bpy.data.objects.new('Near gameplay-like meadow review',cam);preview.collection.objects.link(ob);ob.location=(0,-6,4.6);ob.rotation_euler=(vec((0,0,.1))-ob.location).to_track_quat('-Z','Y').to_euler();preview.camera=ob
preview.render.engine='CYCLES';preview.cycles.device='CPU';preview.cycles.samples=10;preview.cycles.use_denoising=True;preview.render.threads_mode='FIXED';preview.render.threads=2;preview.render.resolution_x=960;preview.render.resolution_y=480;preview.render.resolution_percentage=100;preview.view_settings.view_transform='AgX'
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'grass_blades.blend'))
