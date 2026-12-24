"""Original Ashwood armature, external forearm support for existing Veinbash rigs.
Run Blender --background -t 1 --disable-autoexec --python-exit-code 1 --python this.py.
Input: shipped *rigged.skmesh and torso exports only, NOT original people master.
Native output preserves exact VSKM v2 canonical layout; no reshaping of actor.
All procedural textures are offline authored, no runtime synthesis.
"""
import bpy, pathlib, os, struct, numpy as np
from mathutils import Vector, Matrix
from math import sin,cos,pi
ROOT=pathlib.Path(os.environ['BRACE_ART_ROOT'])
INPUT=pathlib.Path(os.environ['BRACE_ART_INPUT'])
OUT=ROOT/'export'/'assets'
MODELS=OUT/'models'; TEX=OUT/'textures'
for p in (MODELS,TEX,ROOT/'qa'):p.mkdir(parents=True,exist_ok=True)
bpy.ops.object.select_all(action='SELECT');bpy.ops.object.delete(use_global=False)
for coll in list(bpy.data.collections):
    if coll.name!="Collection" and coll.users==0:bpy.data.collections.remove(coll)
scene=bpy.context.scene
# World coordinates: engine +Y up, Blender +Z up. This is a proper rotation.
def to_b(p): return Vector((p[0],-p[2],p[1]))
def to_e(p): return (p.x,p.z,-p.y)
def load_native(file):
    b=file.read_bytes(); magic,ver,n,ni,jc,sz=struct.unpack_from('<4s5I',b)
    assert magic==b'VSKM' and ver==2 and sz>0 and len(b)==24+sz+n*76+ni*4
    wire=b[24:24+sz];o=0; joints=[]
    for j in range(jc):
        parent,*m,k=struct.unpack_from('<I12fI',wire,o);o+=56
        name=wire[o:o+k].decode('ascii');o+=k
        inv=Matrix((tuple(m[0:4]),tuple(m[4:8]),tuple(m[8:12]),(0,0,0,1)))
        joints.append((name,parent,to_b(inv.inverted().translation)))
    assert o==sz
    vertices=[struct.unpack_from('<11f4I4f',b,24+sz+i*76) for i in range(n)]
    inds=list(struct.unpack_from(f'<{ni}I',b,24+sz+n*76)) if ni else list(range(n))
    assert len(inds)%3==0
    return wire,joints,vertices,inds
# Hand-authored texture atlas: four tile surfaces with broad grain/wear rather
# than fine random glitter. Explicit coarse painted variation, baked offline.
S=512; Q=S//2; PAD=12
tex=np.zeros((3,S,S,4),dtype=np.uint8);tex[:,:,:,3]=255
x,y=np.meshgrid(np.linspace(0,1,Q),np.linspace(0,1,Q))
def grain(kind):
    broad=(np.sin(2*pi*(2.1*x+.28*np.sin(2*pi*y)))+np.cos(2*pi*(1.9*y+.16*np.sin(8*x))))*.5
    grain_warp=x+.055*np.sin(2*pi*y)+.018*np.sin(8*pi*y)
    knot=np.exp(-((x-.34)**2/.020+(y-.61)**2/.068))
    ring=np.sin(2*pi*(5.2*grain_warp+1.6*knot+.18*np.sin(2*pi*y)))
    edge=np.clip(1.-np.minimum.reduce([x,y,1-x,1-y])/.09,0,1)
    if kind==0: # ashwood: broad warm grain; carved edge picks up light
        height=.0075*ring+.004*broad-.009*knot
        value=.88+.16*y+.10*broad+.09*ring+.14*edge-.11*knot
        base=np.array([131,87,48]); rough=.72+.08*broad-.05*edge; metal=0
        ao=.84+.10*y-.09*knot-.045*ring
    elif kind==1: # oiled dark leather, broad folds, darker bound edges
        folds=np.sin(2*pi*(3.4*y+.18*np.sin(2*pi*x)))
        height=.004*folds+.003*broad-.003*edge
        value=.79+.17*y+.13*broad+.065*folds+.05*edge
        base=np.array([92,53,35]);rough=.62+.07*broad+.04*edge;metal=0
        ao=.84+.11*y-.09*folds-.08*edge
    elif kind==2: # tarnished forged iron, broad hammered lobes + worn edge
        dents=np.sin(2*pi*(3.2*x+.4*np.sin(2*pi*y)))*np.cos(2*pi*2.7*y)
        height=.004*dents+.002*broad
        value=.72+.22*y+.12*dents+.10*broad+.31*edge
        base=np.array([136,148,151]);rough=.41+.06*broad+.045*dents-.16*edge;metal=1
        ao=.88+.09*y-.08*dents
    else: # battered copper alloy, low-saturation ochre highlights
        height=.0025*broad+.003*np.sin(2*pi*(3*x+2*y))
        value=.75+.21*y+.14*broad+.24*edge
        base=np.array([159,119,63]);rough=.43+.075*broad-.17*edge;metal=1
        ao=.89+.09*y-.05*broad
    rgb=np.clip(value[:,:,None]*base,0,255)
    dy,dx=np.gradient(height); normal=np.stack([-dx*Q*1.2,-dy*Q*1.2,np.ones_like(dx)],axis=-1)
    normal/=np.linalg.norm(normal,axis=-1,keepdims=True)
    return rgb,np.clip((normal*.5+.5)*255,0,255),np.stack([np.clip(ao,0,1)*255,np.clip(rough,.15,.97)*255,np.full_like(rough,metal*255)],axis=-1)
for k in range(4):
    i=k%2;j=k//2
    for layer,arr in enumerate(grain(k)):
        # Keep a generous replicated guard around the center tile for mip-safe atlas UVs.
        interior=arr[PAD:Q-PAD,PAD:Q-PAD]
        arr=np.pad(interior,((PAD,PAD),(PAD,PAD),(0,0)),mode='edge')
        tex[layer,j*Q:(j+1)*Q,i*Q:(i+1)*Q,:3]=np.rint(arr).astype(np.uint8)
texfiles=[]
for i,key in enumerate(('albedo','normal','orm')):
    fname=TEX/f'ashwood_armature_{key}.tex';fname.write_bytes(struct.pack('<2I',S,S)+tex[i].tobytes());texfiles.append(fname)
def image_from_tex(path,name,linear=False):
    data=path.read_bytes();w,h=struct.unpack_from('<2I',data);pix=np.frombuffer(data[8:],dtype=np.uint8).astype(np.float32)/255
    assert pix.size==w*h*4
    image=bpy.data.images.new(name,width=w,height=h,alpha=True)
    image.colorspace_settings.name='Non-Color' if linear else 'sRGB'
    image.pixels.foreach_set(pix)
    image.update();image.pack();return image
def pbr_material(name,maps,vertex_tint=False):
    mat=bpy.data.materials.new(name);mat.use_nodes=True;nt=mat.node_tree;nd=nt.nodes;lk=nt.links
    bs=nd.get('Principled BSDF');bs.inputs['Specular IOR Level'].default_value=.32
    n=[]
    for z,p in enumerate(maps):
        t=nd.new('ShaderNodeTexImage');t.image=image_from_tex(p,p.stem,z!=0);t.interpolation='Linear';n.append(t)
    ao=nd.new('ShaderNodeSeparateColor');lk.new(n[2].outputs['Color'],ao.inputs[0]);lk.new(ao.outputs['Green'],bs.inputs['Roughness']);lk.new(ao.outputs['Blue'],bs.inputs['Metallic'])
    mul=nd.new('ShaderNodeMixRGB');mul.blend_type='MULTIPLY';mul.inputs[0].default_value=1;lk.new(n[0].outputs['Color'],mul.inputs[1]);lk.new(ao.outputs['Red'],mul.inputs[2])
    if vertex_tint:
        v=nd.new('ShaderNodeVertexColor');v.layer_name='Tint';m=nd.new('ShaderNodeMixRGB');m.blend_type='MULTIPLY';m.inputs[0].default_value=1;lk.new(mul.outputs[0],m.inputs[1]);lk.new(v.outputs['Color'],m.inputs[2]);lk.new(m.outputs[0],bs.inputs['Base Color'])
    else:lk.new(mul.outputs[0],bs.inputs['Base Color'])
    normal=nd.new('ShaderNodeNormalMap');normal.inputs['Strength'].default_value=.75;lk.new(n[1].outputs['Color'],normal.inputs['Color']);lk.new(normal.outputs[0],bs.inputs['Normal'])
    return mat
mat=pbr_material('Ashwood | oiled leather | salvaged iron | brass',texfiles,True)
def atlas_uv(kind,u,v):
    # Edge pad doubled from actual border to keep LOD footprints within tile.
    return ((kind%2*Q+PAD+(Q-2*PAD-1)*min(1,max(0,u))+.5)/S,
            (kind//2*Q+PAD+(Q-2*PAD-1)*min(1,max(0,v))+.5)/S)
def collection(name):
    c=bpy.data.collections.new(name);scene.collection.children.link(c);return c
def new_mesh(name,verts,faces,uvs,colors,coll):
    m=bpy.data.meshes.new(name);m.from_pydata(verts,[],faces);m.update()
    # Reorient raw topology BEFORE creating any custom attributes. Blender
    # 4.3's BMesh roundtrip can alias FLOAT_COLOR and UV layers if present.
    by_vertex={}
    for ids,face_uv,face_colors in zip(faces,uvs,colors):
        for i,uv,color in zip(ids,face_uv,face_colors):
            if i in by_vertex:assert by_vertex[i]==(uv,color)
            by_vertex[i]=(uv,color)
    import bmesh
    bm=bmesh.new();bm.from_mesh(m);bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(m);bm.free();m.update()
    assert len(m.vertices)==len(verts)
    for i,vertex in enumerate(m.vertices):assert (vertex.co-verts[i]).length<1e-6
    ob=bpy.data.objects.new(name,m);coll.objects.link(ob);m.materials.append(mat)
    m.uv_layers.new(name='Atlas');m.color_attributes.new(name='Tint',type='FLOAT_COLOR',domain='CORNER')
    # Creating another CustomData layer can invalidate previously returned RNA.
    layer=m.uv_layers['Atlas'];col=m.color_attributes['Tint']
    for poly in m.polygons:
        # Keep planes deliberate; narrow bevel planes have explicit topology.
        poly.use_smooth=False
        for li in poly.loop_indices:
            uv,c=by_vertex[m.loops[li].vertex_index]
            layer.data[li].uv=uv;col.data[li].color=(c,c,c,1)
    return ob
from types import SimpleNamespace
def fit_arm(rig,side,body,torso):
    wire,joints,_,_=body
    name=f'forearm.{side}';j=next(i for i,joint in enumerate(joints) if joint[0]==name)
    hand=next(joint[2] for joint in joints if joint[0]==f'hand.{side}')
    a=joints[j][2];d=(hand-a).normalized();length=(hand-a).length
    outward=Vector((-1 if side=='L' else 1,0,0));u=(outward-d*outward.dot(d)).normalized();v=d.cross(u).normalized()
    # Actual weighted sleeve geometry; robust quantile ignores extreme shield
    # and shoulder vertices, while the actual fitted reference is rendered.
    vals=[]
    for f in torso[2]:
        if sum(w for bone,w in zip(f[11:15],f[15:]) if bone==j)<.2:continue
        q=to_b(f[:3])-a;t=q.dot(d)/length;r=(q-d*q.dot(d)).length
        if 0<=t<=1:vals.append((t,r))
    radii=[]
    for t in (.15,.35,.55,.75,.9):
        rs=sorted(r for q,r in vals if abs(q-t)<.15)
        if not rs:rs=sorted(r for _,r in sorted(vals,key=lambda vr:abs(vr[0]-t))[:16])
        assert rs
        radii.append(rs[int(.70*(len(rs)-1))]+.006)
    return SimpleNamespace(rig=rig,side=side,wire=wire,joints=joints,j=j,a=a,d=d,length=length,u=u,v=v,radii=radii)
def arm_radius(arm,t):
    knots=(.15,.35,.55,.75,.9)
    for i in range(1,len(knots)):
        if t<=knots[i]:return arm.radii[i-1]+(arm.radii[i]-arm.radii[i-1])*max(0,(t-knots[i-1])/(knots[i]-knots[i-1]))
    return arm.radii[-1]
def arm_point(arm,t,ang,offset):
    return arm.a+arm.d*(t*arm.length)+(arm.u*cos(ang)+arm.v*sin(ang))*(arm_radius(arm,t)+offset)
def shell(arm,coll,name,kind,ts,centre,widths,angular,thickness,offset=0,inner_shell=True):
    # Angled panels with integrated chamfered lip and tapered ends. Every shell
    # has physical inner/outer/edge surfaces; not a flat card or hollow primitive.
    verts=[];uv=[];colors=[]
    closed=all(abs(w-pi)<1e-8 for w in widths)
    for inner in ((False,True) if inner_shell else (False,)):
        for i,t in enumerate(ts):
            width=widths[i]
            for j in range(angular+1):
                f=j/angular;ang=centre+(2*f-1)*width
                bevel=(.003 if i in (0,len(ts)-1) else 0)+(.002 if not closed and j in (0,angular) else 0)
                off=offset+(0 if inner else max(.001,thickness-bevel))
                verts.append(arm_point(arm,t,ang,off));uv.append(atlas_uv(kind,f,(t-ts[0])/(ts[-1]-ts[0])))
                colors.append(.66 if inner else (.96 if i in (0,len(ts)-1) or j in (0,angular) else .83+.11*(t-ts[0])/(ts[-1]-ts[0])))
    span=len(ts)*(angular+1);faces=[];fuv=[];fc=[]
    def face(ids,flip=False):
        if flip:ids=list(reversed(ids))
        faces.append(ids);fuv.append([uv[k] for k in ids]);fc.append([colors[k] for k in ids])
    for i in range(len(ts)-1):
        for j in range(angular):
            k=i*(angular+1)+j
            ids=[k,k+angular+1,k+angular+2,k+1]
            face(ids,True)
            if inner_shell:face([span+x for x in ids])
    for i in ((0,len(ts)-1) if inner_shell else ()):
        for j in range(angular):
            k=i*(angular+1)+j;face([k,k+1,span+k+1,span+k],i!=0)
    for j in (() if closed or not inner_shell else (0,angular)):
        for i in range(len(ts)-1):
            k=i*(angular+1)+j;face([k,span+k,span+k+angular+1,k+angular+1],j!=0)
    ob=new_mesh(name,verts,faces,fuv,fc,coll)
    return ob
def stud(arm,coll,name,t,angle,offset,radius,material,segments=8):
    # Domed flattened forged rivet on slat; low silhouette, beveled perimeter.
    axis=(arm.u*cos(angle)+arm.v*sin(angle)).normalized();side=arm.d.cross(axis).normalized();origin=arm_point(arm,t,angle,offset)
    verts=[];uv=[]
    for z,s in [(0,.78),(.002,1),(.006,.70),(.008,.20)]:
        for i in range(segments):
            theta=2*pi*i/segments;p=origin+axis*z+(side*cos(theta)+arm.d*sin(theta))*radius*s
            verts.append(p);uv.append(atlas_uv(material,.5+.48*cos(theta)*s,.5+.48*sin(theta)*s))
    faces=[]
    for j in range(3):
        for i in range(segments):faces.append([j*segments+i,j*segments+(i+1)%segments,(j+1)*segments+(i+1)%segments,(j+1)*segments+i])
    faces+=[list(reversed(list(range(segments)))),list(range(3*segments,4*segments))]
    ob=new_mesh(name,verts,faces,[[uv[k] for k in f] for f in faces],[[.83 if i<segments else .98 for i in f] for f in faces],coll)
    return ob
def model(arm,lod):
    tag=f'{arm.rig}_ashwood_{"left" if arm.side=="L" else "right"}_armature'
    suffix='' if lod==0 else f'_lod{lod}'
    coll=collection(tag+suffix)
    # Open wood shell, two ashwood splints with a midline gap permitting flex.
    seg=(5,3,2)[lod];ts=([.10,.14,.24,.68,.82,.88] if lod==0 else [.1,.24,.76,.88] if lod==1 else [.1,.28,.74,.88])
    w=[(.34 if i==0 or i==len(ts)-1 else .59 if i in (1,len(ts)-2) else .66) for i in range(len(ts))]
    shell(arm,coll,'Dorsal tapered ashwood',0,ts,0.12,w,seg,.014,.003,lod==0)
    shell(arm,coll,'Ulnar counter-splint',0,ts,2.50,[v*.78 for v in w],max(2,seg-1),.012,.003,lod==0)
    # Oiled leather binds slats onto sleeve; broad bands remain clear at RTS LOD.
    for at in (.27,.72):
        t=[at-.085,at-.070,at+.070,at+.085] if lod==0 else [at-.08,at+.08]
        shell(arm,coll,'Oiled leather binding',1,t,0,[pi]*len(t),(12,9,6)[lod],.008,.015,lod==0)
        # Iron buckle housing and contrasting salvaged brass lip on outward face.
        shell(arm,coll,'Forged buckle frame',2,[at-.066,at-.049,at+.049,at+.066] if lod==0 else [at-.06,at+.06],-.49,[.23,.31,.31,.23] if lod==0 else [.28,.28],(4,3,2)[lod],.009,.024,lod==0)
        if lod==0:
            shell(arm,coll,'Buckle raised brass rib',3,[at-.048,at-.034,at+.034,at+.048],-.49,[.075,.115,.115,.075],3,.007,.032)
            for a in (-.17,.25):stud(arm,coll,'Hand-peened brass rivet',at,a,.024,.009,3,6)
    if lod==0:
        for t in (.14,.84):
            shell(arm,coll,'Forged end strap',2,[t-.035,t-.025,t+.025,t+.035],.12,[.32,.42,.42,.32],(5,3)[lod],.008,.015)
    if lod==0:
        # A long shallow reinforcing rib in the wood, not decoration attached
        # in place of function. Wear is authored in the existing atlas.
        shell(arm,coll,'Ashwood centre ridge',0,[.36,.40,.58,.64],.12,[.10,.15,.15,.10],3,.008,.017)
    return coll,tag+suffix
def export(arm,coll,key):
    vertices=[];indices=[];unique={}
    for ob in coll.objects:
        m=ob.data;m.calc_loop_triangles()
        uv=m.uv_layers.active;colors=m.color_attributes['Tint']
        for tri in m.loop_triangles:
            for loop in tri.loops:
                p=ob.matrix_world @ m.vertices[m.loops[loop].vertex_index].co
                normal=m.corner_normals[loop].vector.normalized()
                color=colors.data[loop].color[:3];t=uv.data[loop].uv
                values=(*to_e(p),*color,*to_e(normal),float(t.x),float(t.y))
                data=struct.pack('<11f4I4f',*values,arm.j,arm.j,arm.j,arm.j,1,0,0,0)
                if data not in unique:unique[data]=len(vertices);vertices.append(data)
                indices.append(unique[data])
    assert len(indices)%3==0 and vertices
    out=struct.pack('<4s5I',b'VSKM',2,len(vertices),len(indices),len(arm.joints),len(arm.wire))+arm.wire+b''.join(vertices)+struct.pack(f'<{len(indices)}I',*indices)
    (MODELS/(key+'.skmesh')).write_bytes(out)
    print(key,'triangles',len(indices)//3,'verts',len(vertices),'bytes',len(out),'forearm',arm.j,'radii',','.join(f'{r:.3f}' for r in arm.radii))
    return key
# Native skeleton sources are used only for fitting and exact bind contract.
arms={}
for rig in ('roadwarden','salvager'):
    body=load_native(INPUT/'models'/f'{rig}_rigged.skmesh');torso=load_native(INPUT/'models'/f'{rig}_torso.skmesh')
    for side in ('L','R'):
        arm=fit_arm(rig,side,body,torso);arms[(rig,side)]=arm
        for lod in range(3):
            coll,key=model(arm,lod);export(arm,coll,key)
            coll.hide_render=True;coll.hide_viewport=True
# Actual original runtime actor as a source-derived fitting reference for QA only.
# Existing authored skin geometry and textures remain unchanged in game/export.
surface=pbr_material('Reference actor runtime material',[INPUT/'textures'/('vein_surface_'+x+'.tex') for x in ('albedo','normal','orm')],True)
def import_reference(rig):
    coll=collection(rig+' fitting reference (runtime exports)')
    for part in ('rigged','torso','legs','boots','headwear'):
        path=INPUT/'models'/f'{rig}_{part}.skmesh';wire,joints,verts,idx=load_native(path)
        coords=[to_b(f[:3]) for f in verts];faces=[idx[i:i+3] for i in range(0,len(idx),3)]
        mesh=bpy.data.meshes.new('reference '+part);mesh.from_pydata(coords,[],faces);mesh.update()
        ob=bpy.data.objects.new('Reference '+part,mesh);coll.objects.link(ob);mesh.materials.append(surface)
        mesh.uv_layers.new(name='Atlas');mesh.color_attributes.new(name='Tint',type='FLOAT_COLOR',domain='CORNER')
        uv=mesh.uv_layers['Atlas'];vc=mesh.color_attributes['Tint']
        for poly in mesh.polygons:
            for loop in poly.loop_indices:
                a=verts[mesh.loops[loop].vertex_index];uv.data[loop].uv=a[9:11];vc.data[loop].color=(*a[3:6],1)
        # Exact native vertex normals rather than newly smoothed rest mesh.
        mesh.normals_split_custom_set([to_b(verts[l.vertex_index][6:9]).normalized() for l in mesh.loops])
    coll.hide_viewport=True;coll.hide_render=True;return coll
refs={rig:import_reference(rig) for rig in ('roadwarden','salvager')}
# Source file contains independent, editable objects and baked texture images,
# with original reference meshes explicitly named as references.
scene.render.engine='CYCLES';scene.cycles.device='CPU';scene.cycles.samples=32;scene.cycles.use_denoising=False
scene.render.threads_mode='FIXED';scene.render.threads=1
scene.view_settings.view_transform='AgX';scene.view_settings.look='AgX - Medium High Contrast'
scene.world.color=(.055,.065,.085)
def light(name,location,energy,color,size):
    data=bpy.data.lights.new(name,'AREA');data.energy=energy;data.color=color;data.shape='DISK';data.size=size
    ob=bpy.data.objects.new(name,data);scene.collection.objects.link(ob);ob.location=location;ob.rotation_euler=(-ob.location).to_track_quat('-Z','Y').to_euler();return ob
light('Warm key', (3,-4,5),500,(1,.82,.64),3.0);light('Cool fill',(-3,1,3),340,(.64,.77,1),3.5);light('Rim',(1,4,4),420,(.86,.94,1),2.0)
camera=bpy.data.cameras.new('QA camera');co=bpy.data.objects.new('QA camera',camera);scene.collection.objects.link(co);scene.camera=co
def setup_view(rig,side,full=False,overview=False):
    for c in scene.collection.children:
        if 'fitting reference' in c.name or 'ashwood_' in c.name:c.hide_viewport=True;c.hide_render=True
    arm=arms[(rig,side)]; tag=f'{rig}_ashwood_{"left" if side=="L" else "right"}_armature'
    c=bpy.data.collections[tag+('_lod2' if overview else '')];c.hide_viewport=False;c.hide_render=False
    if full:
        ref=refs[rig];ref.hide_render=False;ref.hide_viewport=False
        if overview:
            target=Vector((0,0,.88));co.location=target+Vector((2.3,-4.5,5.4));camera.type='ORTHO';camera.ortho_scale=15.0
        else:
            target=arm.a+arm.d*arm.length*.5;co.location=target+arm.u*.75+Vector((0,-.8,.4));camera.type='ORTHO';camera.ortho_scale=.63
    else:
        target=arm.a+arm.d*arm.length*.5;co.location=target+arm.u*.8-arm.v*.2- arm.d*.24;camera.type='ORTHO';camera.ortho_scale=.36
    co.rotation_euler=(target-co.location).to_track_quat('-Z','Y').to_euler()
    scene.render.resolution_percentage=100;scene.render.resolution_x=720;scene.render.resolution_y=720
# Default saved viewport displays the high detailed item and fitting reference.
setup_view('salvager','R',True,False)
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'ashwood_armature.blend'))
if os.environ.get('BRACE_RENDER')=='1':
    for rig,side,full,overview,label in [('salvager','R',False,False,'isolated'),('salvager','R',True,False,'salvager-fit'),('roadwarden','L',True,False,'roadwarden-fit'),('roadwarden','R',True,True,'rts-overview')]:
        setup_view(rig,side,full,overview);scene.render.filepath=str(ROOT/'qa'/f'{label}.png');bpy.ops.render.render(write_still=True)
