"""Original harvestable woodland shrub, editable Blender branch and leaf geometry.

blender --background --threads 2 --python-exit-code 1 --python shrub_author.py
Optional VEIN_SHRUB_PREVIEW outputs a small CPU render of the three LODs.
Shared authored GIMP forest atlas. No sampled external artwork or blob cards.
"""
from pathlib import Path
import math
import os
import random
import struct
import bpy
from mathutils import Vector

ROOT=Path(__file__).resolve().parent
ATLAS=1024
UV='Authored atlas UV'
TINT='Tint'
ROW=struct.Struct('<11f')
LEAF_PATCH=(195,51,258,114)  # interior of the existing opaque green grass material
SEED=406151
rng=random.Random(SEED)

bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene
scene.name='Veinbash | editable common woodland shrub'
scene.unit_settings.system='METRIC'
with bpy.data.libraries.load(str(ROOT/'forest.blend'),link=False) as (source,dest):
    dest.materials=['Veinbash | forest cutout surface']
material=dest.materials[0]
if material is None:
    raise RuntimeError('Missing authored forest material')

def verify_leaf_patch():
    raw=(ROOT.parent/'textures/vein_forest_albedo.tex').read_bytes()
    if struct.unpack_from('<2I',raw)!=(ATLAS,ATLAS) or len(raw)!=8+ATLAS*ATLAS*4:
        raise RuntimeError('Unexpected forest atlas format')
    x0,y0,x1,y1=LEAF_PATCH
    if min(raw[8+((520+y)*ATLAS+520+x)*4+3]
           for y in range(y0,y1+1) for x in range(x0,x1+1))<230:
        raise RuntimeError('Opaque botanical material patch changed')
verify_leaf_patch()

def leaf_uv(u,v):
    x0,y0,x1,y1=LEAF_PATCH
    return ((520+x0+.5+u*(x1-x0))/ATLAS,(520+y0+.5+v*(y1-y0))/ATLAS)

def bark_uv(u,v):
    return ((8.5+u*495)/ATLAS,(8.5+v*495)/ATLAS)

def vector(p):
    return Vector(p)

def radial(theta):
    return vector((math.cos(theta),math.sin(theta),0))

def horizontal_axis(d):
    t=vector((-d.y,d.x,0))
    return t.normalized() if t.length>.001 else vector((1,0,0))

def build_source():
    origins=[];branches=[];leaves=[]
    # Uneven radial branches root into the same actual earth footprint.
    for i in range(7):
        a=i*math.tau/7+rng.uniform(-.22,.22)
        direction=radial(a)
        lateral=horizontal_axis(direction)
        origin=direction*rng.uniform(.025,.105)+vector((0,0,-.045))
        reach=rng.uniform(.32,.54)
        height=rng.uniform(.57,.84)
        p0=origin
        p1=origin+direction*(reach*.38)+lateral*rng.uniform(-.05,.05)+vector((0,0,height*.40))
        p2=origin+direction*(reach*.87)+lateral*rng.uniform(-.05,.05)+vector((0,0,height*.83))
        p3=origin+direction*reach+lateral*rng.uniform(-.07,.07)+vector((0,0,height))
        origins.append((p0,p1,p2,p3))
        branches.append((i,-1,(p0,p1,p2,p3),(.025,.018,.011,.0035)))
        for j,t in enumerate((.20,.50,.78)):
            joint=p1.lerp(p2,t)
            az=a+((-1)**j)*rng.uniform(.52,1.1)
            heading=radial(az)
            fork=joint+heading*rng.uniform(.15,.23)+vector((0,0,rng.uniform(.09,.18)))
            branches.append((i,j,(joint,joint.lerp(fork,.48)+vector((0,0,.026)),fork),
                             (.011,.007,.0025)))
            for k,share in enumerate((.40,.75,1.0)):
                root=joint.lerp(fork,share)
                leaf_angle=az+(k-1)*rng.uniform(.52,1.19)+rng.uniform(-.23,.23)
                tilt=rng.uniform(-.12,.42)
                axis=(radial(leaf_angle)+vector((0,0,tilt))).normalized()
                leaves.append((i,j,k,root,axis,rng.uniform(.16,.27),rng.uniform(.075,.135),
                               rng.uniform(.72,1.0),rng.uniform(-.36,.36)))
        # Tall terminal cluster forms an uneven lobed canopy, not a sphere.
        for k in range(4):
            leaf_angle=a+(k-1.5)*.81+rng.uniform(-.23,.23)
            root=p2.lerp(p3,.38+.18*k)
            axis=(radial(leaf_angle)+vector((0,0,rng.uniform(-.13,.53)))).normalized()
            leaves.append((i,3,k,root,axis,rng.uniform(.17,.28),rng.uniform(.09,.145),
                           rng.uniform(.78,1.0),rng.uniform(-.40,.40)))
        # Inward growing young leaves close holes between the mature outer
        # clusters. Their petioles grow directly from the parent stem.
        for k in range(2):
            root=p1.lerp(p2,.24+.35*k)
            axis=(radial(a+math.pi+(-1)**k*.37)+vector((0,0,rng.uniform(.28,.62)))).normalized()
            leaves.append((i,4,k,root,axis,rng.uniform(.19,.25),rng.uniform(.10,.15),
                           rng.uniform(.72,.93),rng.uniform(-.35,.35)))
    return branches,leaves

def mesh(col,name,verts,faces,tex,tints,soft=False):
    data=bpy.data.meshes.new(name)
    data.from_pydata(verts,[],faces);data.update()
    obj=bpy.data.objects.new(name,data);col.objects.link(obj)
    data.materials.append(material)
    data.uv_layers.new(name=UV)
    data.color_attributes.new(name=TINT,domain='CORNER',type='FLOAT_COLOR')
    for poly in data.polygons:
        poly.use_smooth=soft
        for corner in poly.loop_indices:
            i=data.loops[corner].vertex_index
            data.uv_layers[UV].data[corner].uv=tex[i]
            data.color_attributes[TINT].data[corner].color=(*tints[i],1.)
    return obj

def wood(col,level,source):
    verts=[];faces=[];tex=[];tints=[]
    sides=(5,4,3)[level]
    for i,j,points,radii in source:
        # Far LOD drops whole branch/foliage groups, not individual woody
        # supports underneath retained leaves. Keep their true curved paths.
        if level==2 and (i not in (0,1,3,4,6) or j==1):continue
        if level==2 and j!=-1:points=(points[0],points[-1]);radii=(radii[0],radii[-1])
        rings=[]
        for k,(p,r) in enumerate(zip(points,radii)):
            axis=(points[min(k+1,len(points)-1)]-points[max(0,k-1)]).normalized()
            side=horizontal_axis(axis);other=axis.cross(side).normalized()
            ring=[]
            # Duplicate UV seam endpoint but preserve continuous physical ring.
            for l in range(sides+1):
                theta=(l%sides)*math.tau/sides
                q=p+(side*math.cos(theta)+other*math.sin(theta))*r
                ring.append(len(verts));verts.append(tuple(q));tex.append(bark_uv(l/sides,k/(len(points)-1)))
                tints.append((.70,.57,.45))
            rings.append(ring)
        for a,b in zip(rings,rings[1:]):
            for l in range(sides):
                faces.append((a[l],a[l+1],b[l+1],b[l]))
        # Tiny fork caps are subpixel in the distant LOD; their terminal
        # leaves originate at the fork tip, preserving visual attachment.
        if level==2 and j!=-1:continue
        # Small cross sections cap each organic solid branch.
        for ring,p,reverse in ((rings[0],points[0],True),(rings[-1],points[-1],False)):
            c=len(verts);verts.append(tuple(p));tex.append(bark_uv(.5,.8));tints.append((.73,.63,.48))
            for l in range(sides):
                face=(c,ring[l],ring[l+1]);faces.append(face[::-1] if reverse else face)
    return mesh(col,'Forked woody stems',verts,faces,tex,tints,True)

def leaf_mesh(col,level,source):
    verts=[];faces=[];tex=[];tints=[]
    for i,j,k,root,axis,length,width,shade,roll in source:
        if level==1 and j<3 and k==1:continue
        if level==2 and (i not in (0,1,3,4,6) or j==1 or
                         (j<3 and k!=2) or (j==3 and k%2) or (j==4 and k!=0)):continue
        width*=1.17
        side=horizontal_axis(axis)
        up=axis.cross(side).normalized()
        side=(side*math.cos(roll)+up*math.sin(roll)).normalized()
        up=axis.cross(side).normalized()
        def add(t,s,bend):
            q=root+axis*(length*t)+side*(width*s)+up*(length*bend)
            idx=len(verts);verts.append(tuple(q));tex.append(leaf_uv(s+.5,t))
            # Root-to-tip pigment shift, not a directional light baked into texture.
            tint=shade*(.83+.17*t)
            tints.append((tint*.76,tint*.94,tint*.72))
            return idx
        a=add(0,0,0)
        if level==2:
            b=add(.48,-.5,.015);c=add(.48,.5,.015);d=add(1,0,.045)
            faces.extend(((a,b,c),(b,d,c)))
            continue
        b=add(.31,-.42,.012);c=add(.31,0,.047);d=add(.31,.44,.012)
        e=add(.64,-.33,.047);f=add(.64,0,.075);g=add(.64,.36,.047)
        h=add(1,0,.069)
        if level==1:
            faces.extend(((a,b,d),(b,e,g,d),(e,h,g)))
        else:
            faces.extend(((a,b,c),(a,c,d),(b,e,f,c),(c,f,g,d),(e,h,f),(f,h,g)))
    return mesh(col,'Folded lanceolate individual leaves',verts,faces,tex,tints,False)

def engine(p):
    return (p.x,p.z,-p.y)

def export(col):
    unique=bytearray();lookup={};indices=[];lo=[math.inf]*3;hi=[-math.inf]*3
    minimum_area=math.inf;radius=0
    for ob in col.objects:
        data=ob.data;data.calc_loop_triangles()
        for tri in data.loop_triangles:
            if tri.area<1e-10:raise RuntimeError('Degenerate shrub '+ob.name)
            minimum_area=min(minimum_area,tri.area)
            for loop in tri.loops:
                p=engine(data.vertices[data.loops[loop].vertex_index].co)
                n=engine(data.corner_normals[loop].vector.normalized())
                uv=tuple(data.uv_layers[UV].data[loop].uv)
                c=tuple(data.color_attributes[TINT].data[loop].color[:3])
                row=(*p,*c,*n,*uv)
                if not all(math.isfinite(x) for x in row) or any(not 0<=x<=1 for x in (*c,*uv)) or abs(math.hypot(*n)-1)>.001:
                    raise RuntimeError('Invalid native shrub vertex')
                if int(uv[0]*2)+int(uv[1]*2)*2 not in (0,3):raise RuntimeError('Atlas region changed')
                lo=[min(lo[i],p[i]) for i in range(3)];hi=[max(hi[i],p[i]) for i in range(3)]
                radius=max(radius,math.hypot(p[0],p[2]))
                packed=ROW.pack(*row)
                idx=lookup.get(packed)
                if idx is None:idx=len(lookup);lookup[packed]=idx;unique.extend(packed)
                indices.append(idx)
    if lo[1]>=0 or hi[1]>.99 or radius>.99:raise RuntimeError(f'Shrub envelope exceeded {lo} {hi} {radius}')
    payload=struct.pack('<4I',len(lookup),1,len(indices),1)+unique+struct.pack(f'<{len(indices)}I',*indices)
    print(col.name,len(indices)//3,'triangles',len(lookup),'vertices',len(payload),'bytes; bounds',lo,hi,'radius',radius,'minimum area',minimum_area,flush=True)
    return ROOT/(col.name+'.mesh'),payload,len(indices)//3

branches,leaves=build_source()
collections=[];pending=[]
for i in range(3):
    name='forest_shrub'+('' if i==0 else f'_lod{i}')
    col=bpy.data.collections.new(name);scene.collection.children.link(col)
    wood(col,i,branches);leaf_mesh(col,i,leaves)
    collections.append(col);pending.append(export(col))
if not pending[0][2]>pending[1][2]>pending[2][2] or pending[2][2]>260:
    raise RuntimeError('Invalid shrub LOD budgets')
for path,payload,_ in pending:path.write_bytes(payload)

# One editable scene with three mesh variants, physically lit for reference.
preview=bpy.data.scenes.new('QA | woodland shrub LODs');bpy.context.window.scene=preview
for col,x in zip(collections,(-1.9,0,1.9)):
    ob=bpy.data.objects.new(col.name+' review',None);ob.instance_type='COLLECTION';ob.instance_collection=col
    ob.location=(x,0,0);preview.collection.objects.link(ob)
data=bpy.data.meshes.new('Neutral comparison ground')
data.from_pydata([(-6,-4,-.014),(6,-4,-.014),(6,4,-.014),(-6,4,-.014)],[],[(0,1,2,3)])
obj=bpy.data.objects.new('Dark loam',data);preview.collection.objects.link(obj)
soil=bpy.data.materials.new('Review ground');soil.diffuse_color=(.10,.087,.055,1);data.materials.append(soil)
def light(name,position,energy,size,color):
    data=bpy.data.lights.new(name,'AREA');data.energy=energy;data.shape='DISK';data.size=size;data.color=color
    obj=bpy.data.objects.new(name,data);preview.collection.objects.link(obj);obj.location=position
    obj.rotation_euler=(vector((0,0,.4))-obj.location).to_track_quat('-Z','Y').to_euler()
light('Broken warm daylight',(-3,-4,5),550,3,(1,.88,.69))
light('Cool forest bounce',(3,3,5),360,4,(.72,.87,1))
preview.world=bpy.data.worlds.new('Forest daylight');preview.world.use_nodes=True
preview.world.node_tree.nodes['Background'].inputs[0].default_value=(.24,.28,.30,1)
preview.world.node_tree.nodes['Background'].inputs[1].default_value=.5
camera=bpy.data.cameras.new('Tactical shrub material review');camera.type='ORTHO';camera.ortho_scale=6
obj=bpy.data.objects.new('Tactical shrub material review',camera);preview.collection.objects.link(obj)
obj.location=(0,-6,5);obj.rotation_euler=(vector((0,0,.4))-obj.location).to_track_quat('-Z','Y').to_euler()
preview.camera=obj
preview.render.engine='CYCLES';preview.cycles.device='CPU';preview.cycles.samples=6;preview.cycles.use_denoising=True
preview.render.threads_mode='FIXED';preview.render.threads=2
preview.render.resolution_x=720;preview.render.resolution_y=360;preview.render.resolution_percentage=100
preview.view_settings.view_transform='AgX'
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'woodland_shrub.blend'))
if os.environ.get('VEIN_SHRUB_PREVIEW'):
    preview.render.filepath=os.environ['VEIN_SHRUB_PREVIEW'];bpy.ops.render.render(write_still=True)
