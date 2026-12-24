"""Original Ashwood left replacement and fitted left/right lower-leg protective caps.
Author against exact native shipped body/torso/rig exports. The authored distal loss
partitions are separately produced by partition_anatomy.py; no intact limb
overlay. Reuses the existing authored Ashwood PBR atlas (no duplicate maps).
Blender CPU offline, native runtime VSKM2 with exact canonical bind wire.
"""
import bpy,pathlib,os,struct,numpy as np
from mathutils import Vector,Matrix
from math import sin,cos,pi
from types import SimpleNamespace
ROOT=pathlib.Path(os.environ['ANATOMY_ART_ROOT'])
INPUT=pathlib.Path(os.environ['ANATOMY_ART_INPUT'])
ASHWOOD=pathlib.Path(os.environ['ANATOMY_ASHWOOD_INPUT'])
PRIOR=pathlib.Path(os.environ['ANATOMY_PRIOR_MODELS'])
MODELS=ROOT/'export/assets/models';MODELS.mkdir(parents=True,exist_ok=True)
bpy.ops.object.select_all(action='SELECT');bpy.ops.object.delete(use_global=False)
scene=bpy.context.scene
def to_b(p):return Vector((p[0],-p[2],p[1]))
def to_e(p):return (p.x,p.z,-p.y)
def load(path):
    b=path.read_bytes();magic,version,n,ind,jc,sz=struct.unpack_from('<4s5I',b)
    assert magic==b'VSKM' and version==2 and len(b)==24+sz+n*76+ind*4
    wire=b[24:24+sz];offset=0;joints=[]
    for j in range(jc):
        parent,*m,k=struct.unpack_from('<I12fI',wire,offset);offset+=56
        name=wire[offset:offset+k].decode('ascii');offset+=k
        inv=Matrix((tuple(m[0:4]),tuple(m[4:8]),tuple(m[8:12]),(0,0,0,1)))
        joints.append((name,parent,to_b(inv.inverted().translation)))
    assert offset==sz
    vertices=[struct.unpack_from('<11f4I4f',b,24+sz+i*76) for i in range(n)]
    ids=list(struct.unpack_from(f'<{ind}I',b,24+sz+n*76)) if ind else list(range(n))
    return SimpleNamespace(wire=wire,joints=joints,vertices=vertices,indices=ids)
def image_from_tex(path,linear=False):
    data=path.read_bytes();w,h=struct.unpack_from('<2I',data);pix=np.frombuffer(data[8:],dtype=np.uint8).astype(np.float32)/255
    assert pix.size==w*h*4
    image=bpy.data.images.new(path.stem,width=w,height=h,alpha=True)
    image.colorspace_settings.name='Non-Color' if linear else 'sRGB'
    image.pixels.foreach_set(pix);image.update();image.pack();return image
def material(name,folder,prefix):
    mat=bpy.data.materials.new(name);mat.use_nodes=True;nt=mat.node_tree;nd=nt.nodes;lk=nt.links
    bs=nd.get('Principled BSDF');bs.inputs['Specular IOR Level'].default_value=.32
    n=[]
    for z,kind in enumerate(('albedo','normal','orm')):
        t=nd.new('ShaderNodeTexImage');t.image=image_from_tex(folder/f'{prefix}_{kind}.tex',z!=0);t.interpolation='Linear';n.append(t)
    ao=nd.new('ShaderNodeSeparateColor');lk.new(n[2].outputs['Color'],ao.inputs[0]);lk.new(ao.outputs['Green'],bs.inputs['Roughness']);lk.new(ao.outputs['Blue'],bs.inputs['Metallic'])
    mul=nd.new('ShaderNodeMixRGB');mul.blend_type='MULTIPLY';mul.inputs[0].default_value=1;lk.new(n[0].outputs['Color'],mul.inputs[1]);lk.new(ao.outputs['Red'],mul.inputs[2])
    tint=nd.new('ShaderNodeVertexColor');tint.layer_name='Tint';m=nd.new('ShaderNodeMixRGB');m.blend_type='MULTIPLY';m.inputs[0].default_value=1;lk.new(mul.outputs[0],m.inputs[1]);lk.new(tint.outputs['Color'],m.inputs[2]);lk.new(m.outputs[0],bs.inputs['Base Color'])
    normal=nd.new('ShaderNodeNormalMap');normal.inputs['Strength'].default_value=.75;lk.new(n[1].outputs['Color'],normal.inputs['Color']);lk.new(normal.outputs[0],bs.inputs['Normal'])
    return mat
ash=material('Ashwood shared original atlas (not duplicated runtime)',ASHWOOD,'ashwood_armature')
surface=material('Reference original native actor material',INPUT/'textures','vein_surface')
def atlas(tile,u,v):
    # Existing shared atlas: 2x2 256px regions with 12px replicated guards.
    return ((tile%2*256+12+231*max(0,min(1,u))+.5)/512,(tile//2*256+12+231*max(0,min(1,v))+.5)/512)
def collection(name):
    c=bpy.data.collections.new(name);scene.collection.children.link(c);return c
def frame(axis,outward=Vector((1,0,0))):
    d=axis.normalized();u=outward-d*outward.dot(d)
    if u.length<1e-5:u=Vector((0,1,0))-d*d.y
    u.normalize();v=d.cross(u).normalized()
    return d,u,v
def fit_arm(rig,side):
    body=load(INPUT/'models'/f'{rig}_rigged.skmesh');torso=load(INPUT/'models'/f'{rig}_torso.skmesh')
    names=[j[0] for j in body.joints]
    upper=names.index('upper_arm.'+side);fore=names.index('forearm.'+side);hand=names.index('hand.'+side)
    shoulder=body.joints[upper][2];elbow=body.joints[fore][2];wrist=body.joints[hand][2]
    outward=Vector((-1 if side=="L" else 1,0,0));ua,uu,uv=frame(elbow-shoulder,outward);fd,fu,fv=frame(wrist-elbow,outward)
    # Derive retained body radius and real high-LOD sleeve cut seam.
    pos=np.array([v[:3] for v in torso.vertices]);keys=np.rint(pos*1e5).astype(np.int32)
    cut=[sum(w for j,w in zip(v[11:15],v[15:]) if j in (fore,hand))>0 for v in torso.vertices]
    edges={}
    for i in range(0,len(torso.indices),3):
        tri=torso.indices[i:i+3];side=any(cut[k] for k in tri)
        for j in range(3):
            p,q=tuple(keys[tri[j]]),tuple(keys[tri[(j+1)%3]])
            key=tuple(sorted((p,q)));edges.setdefault(key,set()).add(side)
    seam=[to_b(np.array(p)/1e5)-elbow for key,owners in edges.items() if len(owners)==2 for p in key]
    assert len(seam)==32 # actual 16 welded sleeve ring edges, no geometry made up
    seam_t=float(np.median([p.dot(ua) for p in seam]));seam_r=max((p-ua*p.dot(ua)).length for p in seam)
    distal=[]
    hand_pos=[]
    for v in body.vertices:
        weight=sum(w for j,w in zip(v[11:15],v[15:]) if j==upper)
        p=to_b(v[:3]);q=p-elbow;t=q.dot(ua)
        if weight>.5 and t>-.10:distal.append((q-ua*t).length)
        if sum(w for j,w in zip(v[11:15],v[15:]) if j==hand)>.5:hand_pos.append(p-wrist)
    assert distal and hand_pos and seam_t<0
    body_r=max(distal)
    hd=Vector(tuple(float(x) for x in np.median(np.array([tuple(p) for p in hand_pos]),axis=0))).normalized()
    ha,hu,hv=frame(hd,outward)
    hand_len=max(p.dot(ha) for p in hand_pos)
    return SimpleNamespace(rig=rig,side=side,body=body,torso=torso,upper=upper,fore=fore,hand=hand,elbow=elbow,wrist=wrist,
        ua=ua,uu=uu,uv=uv,fd=fd,fu=fu,fv=fv,ha=ha,hu=hu,hv=hv,
        seam_t=seam_t,seam_r=seam_r,body_r=body_r,length=(wrist-elbow).length,hand_len=hand_len)
def fit_leg(rig,side):
    body=load(INPUT/'models'/f'{rig}_rigged.skmesh');trousers=load(INPUT/'models'/f'{rig}_legs.skmesh')
    names=[j[0] for j in body.joints];upper=names.index('thigh.'+side)
    shin=names.index('shin.'+side);foot=names.index('foot.'+side)
    hip=body.joints[upper][2];knee=body.joints[shin][2]
    outward=Vector((-1 if side=='L' else 1,0,0));d,u,v=frame(knee-hip,outward)
    keys=np.rint(np.array([p[:3] for p in trousers.vertices])*1e5).astype(np.int32)
    cut=[sum(w for j,w in zip(p[11:15],p[15:]) if j in (shin,foot))>0 for p in trousers.vertices]
    edges={}
    for i in range(0,len(trousers.indices),3):
        tri=trousers.indices[i:i+3];distal=any(cut[k] for k in tri)
        for j in range(3):
            p,q=tuple(keys[tri[j]]),tuple(keys[tri[(j+1)%3]])
            key=tuple(sorted((p,q)));edges.setdefault(key,set()).add(distal)
    seam=[to_b(np.array(p)/1e5)-knee for key,owners in edges.items() if len(owners)==2 for p in key]
    assert len(seam)==32 # actual 16 welded proximal trousers ring edges
    seam_t=float(np.median([p.dot(d) for p in seam]));seam_r=max((p-d*p.dot(d)).length for p in seam)
    samples=[]
    for p in body.vertices:
        if sum(w for j,w in zip(p[11:15],p[15:]) if j==upper)<.5:continue
        point=to_b(p[:3])-knee;t=point.dot(d);samples.append((t,(point-d*t).length))
    assert samples and seam_t<0
    def radius(t):
        # Actual radius from the two neighboring original skin cross sections.
        rs=sorted(samples,key=lambda vr:abs(vr[0]-t))[:32]
        return max(r for _,r in rs)
    return SimpleNamespace(rig=rig,side=side,body=body,upper=upper,elbow=knee,ua=d,uu=u,uv=v,
        seam_t=seam_t,seam_r=seam_r,body_r=radius(0),mid_r=radius(seam_t*.77))
def mesh(name,verts,faces,uvs,tints,joint,coll):
    m=bpy.data.meshes.new(name);m.from_pydata(verts,[],faces);m.update()
    # Reorient RAW topology first; never alias attribute references. Exact
    # regression from brace QA caught prior Blender 4.3 RNA invalidation.
    import bmesh
    bm=bmesh.new();bm.from_mesh(m);bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(m);bm.free();m.update()
    assert len(m.vertices)==len(verts)
    for i,v in enumerate(m.vertices):assert (v.co-verts[i]).length<1e-6
    m.uv_layers.new(name='Atlas');m.color_attributes.new(name='Tint',type='FLOAT_COLOR',domain='CORNER')
    layer=m.uv_layers['Atlas'];color=m.color_attributes['Tint']
    for poly in m.polygons:
        poly.use_smooth=False
        for li in poly.loop_indices:
            j=m.loops[li].vertex_index;c=tints[j];layer.data[li].uv=uvs[j];color.data[li].color=(c,c,c,1)
    ob=bpy.data.objects.new(name,m);ob['skin_joint']=joint;coll.objects.link(ob);m.materials.append(ash);return ob
def lathe(coll,name,joint,origin,axis,u,profile,tile,segments=12,caps=(True,True),irregular=.0,tint=.9):
    # profile entries (axial metres, radius U,V). Recessed/raised rings create
    # deliberate chamfer edges instead of bare cylinders. Actual caps use
    # separate planar UV fans, no zero-area apex triangles.
    d,u,v=frame(axis,u);verts=[];uvs=[];tints=[];faces=[]
    span=profile[-1][0]-profile[0][0];assert span>0
    ring_stride=segments+1
    for ring,(t,ru,rv) in enumerate(profile):
        for j in range(ring_stride):
            z=2*pi*j/segments
            vary=1+irregular*(.6*cos(3*z)+.4*sin(5*z+ring*.3))
            verts.append(origin+d*t+(u*cos(z)*ru+v*sin(z)*rv)*vary)
            uvs.append(atlas(tile,j/segments,(t-profile[0][0])/span))
            tints.append(min(1,tint+(.07 if ring in (0,len(profile)-1) else 0)))
    # Duplicate seam positions for the deliberate atlas UV discontinuity.
    for i in range(len(profile)-1):
        for j in range(segments):
            k=i*ring_stride+j;n=k+1
            faces.append([k,n,n+ring_stride,k+ring_stride])
    for end,cap in enumerate(caps):
        if not cap:continue
        row=0 if end==0 else len(profile)-1;t,ru,rv=profile[row]
        base=len(verts)
        for j in range(segments):
            z=2*pi*j/segments;verts.append(verts[row*ring_stride+j].copy())
            uvs.append(atlas(tile,.5+.46*cos(z),.5+.46*sin(z)));tints.append(tint)
        center=len(verts);verts.append(origin+d*t);uvs.append(atlas(tile,.5,.5));tints.append(tint*.94)
        for j in range(segments):
            ids=[center,base+j,base+(j+1)%segments];faces.append(ids if end else list(reversed(ids)))
    return mesh(name,verts,faces,uvs,tints,joint,coll)
def band(coll,name,joint,origin,axis,u,t,r,thick,width,tile,segments,simple=False):
    pr=[(t-width*.5,r,r),(t-width*.4,r+thick,r+thick),(t+width*.4,r+thick,r+thick),(t+width*.5,r,r)]
    if simple:pr=[(t-width*.5,r+thick,r+thick),(t+width*.5,r+thick,r+thick)]
    return lathe(coll,name,joint,origin,axis,u,pr,tile,segments,(False,False),.015)
def beam(coll,name,joint,a,b,side,width,depth,tile,segments=8,simple=False):
    d=b-a;length=d.length
    # Small broad forged structural rail, chamfered on both ends.
    profile=[(0,width*.67,depth*.67),(length*.06,width,depth),(length*.94,width,depth),(length,width*.67,depth*.67)]
    if simple:profile=[(0,width,depth),(length,width,depth)]
    return lathe(coll,name,joint,a,d,side,profile,tile,segments,irregular=.025)
def cup(f,coll,lod,replacement):
    # Physical padded upper-arm socket/stump cuff. Proximal lip follows the
    # measured sleeve seam; exposed retained anatomical upper arm stays enclosed.
    s=f.seam_t;r=f.body_r;outer=f.seam_r;seg=(16,10,6)[lod]
    profile=[(s-.008,outer*.94,outer*.94),(s,outer,outer),(s*.77,r+.013,r+.013),
             (s*.22,r+.009,r+.009),(.007,r+.007,r+.007),(.015,r*.80,r*.80)]
    if lod==1:profile=[profile[0],profile[1],profile[3],profile[-1]]
    if lod==2:profile=[profile[0],profile[2],profile[-1]]
    lathe(coll,'Padded closed upper-arm socket' if replacement else 'Padded closed stump cap',f.upper,f.elbow,f.ua,f.uu,profile,1,seg,(False,True),.025,.84)
    if lod<2:band(coll,'Oiled leather proximal binding',f.upper,f.elbow,f.ua,f.uu,s*.68,r+.014,.008,.024,1,seg,lod==1)
    if lod==0:band(coll,'Rolled bound distal edge',f.upper,f.elbow,f.ua,f.uu,-.004,r+.009,.005,.018,1,seg)
    if replacement:
        # Socket cheek plates on the true upper-arm side of virtual elbow.
        for sign in (-1,1):
            y=f.uu*sign
            a=f.elbow+f.ua*(s*.76)+y*(r+.013)
            b=f.elbow+y*(r+.016)
            if lod<2:beam(coll,'Upper socket forged cheek',f.upper,a,b,f.uv,.019,.009,2,6 if lod==0 else 4,lod==1)
            # Round broad hinge faces; no weapon/point.
            center=f.elbow+y*(r+.016)
            hinge=[(-.007,.038,.038),(-.003,.045,.045),(.009,.044,.044),(.014,.034,.034)]
            if lod>0:hinge=[(-.007,.043,.043),(.014,.043,.043)]
            lathe(coll,'Elbow hinge disc',f.upper,center,y,f.ua,hinge,2,(12,8,6)[lod],(lod==0,True),irregular=.025)
            if lod==0:lathe(coll,'Hand-peened axle cap',f.upper,center,y,f.ua,[(.014,.016,.016),(.019,.019,.019),(.023,.011,.011)],3,8)
def leg_cuff(f,coll,lod):
    # Long protective leather wrap between retained trousers ring and original
    # knee cap. No prosthetic lower leg, foot, or equipment capability invented.
    s=f.seam_t;mid=f.mid_r;r=f.body_r;seam=f.seam_r;seg=(16,10,6)[lod]
    pr=[(s-.008,seam*.96,seam*.96),(s,seam,seam),
        (s*.77,mid+.010,mid+.010),(s*.42,(mid+r)*.5+.009,(mid+r)*.5+.009),
        (s*.10,r+.010,r+.010),(.009,r+.008,r+.008),(.017,r*.78,r*.78)]
    if lod==1:pr=[pr[0],pr[1],pr[2],pr[4],pr[-1]]
    if lod==2:pr=[pr[0],pr[2],pr[4],pr[-1]]
    lathe(coll,'Padded protective lower-leg stump wrap',f.upper,f.elbow,f.ua,f.uu,pr,1,seg,(False,True),.025,.84)
    if lod<2:band(coll,'Rolled leather proximal support',f.upper,f.elbow,f.ua,f.uu,s*.74,mid+.011,.008,.036,1,seg,lod==1)
    if lod==0:
        band(coll,'Rounded distal tied binding',f.upper,f.elbow,f.ua,f.uu,s*.17,r+.011,.005,.028,1,seg)
        band(coll,'Ashwood seam fastening strip',f.upper,f.elbow,f.ua,f.uu,s*.45,(mid+r)*.5+.011,.005,.022,0,seg)
def claw_arm(f,coll,lod,sign):
    # Two opposed broad holding pads, rounded and blunt. Their whole assembly
    # uses the actual hand bone; the native rig has no finger articulation.
    d,u,v=f.ha,f.hu,f.hv;W=f.wrist;L=f.hand_len;seg=(8,6,4)[lod]
    centers=[W+d*(L*.25)+u*sign*.022,W+d*(L*.48)+u*sign*.039,W+d*(L*.84)+u*sign*.031,W+d*(L*.96)+u*sign*.018]
    # Piecewise swept body on the hand pivot. Ring normals use path tangent,
    # blunt contact ends capped with a broad face rather than a pointed hook.
    radii=[(.015,.018),(.017,.020),(.018,.021),(.013,.018)]
    if lod==2:centers=[centers[0],centers[1],centers[3]];radii=[radii[0],radii[1],radii[3]]
    last=len(centers)-1;verts=[];uvs=[];tints=[];faces=[]
    for i,center in enumerate(centers):
        tangent=centers[min(i+1,last)]-centers[max(0,i-1)]
        _,U,V=frame(tangent,v)
        for j in range(seg+1):
            theta=2*pi*j/seg;ru,rv=radii[i]
            verts.append(center+U*cos(theta)*ru+V*sin(theta)*rv);uvs.append(atlas(2,j/seg,i/last));tints.append(.94 if i==last else .85)
    for i in range(last):
        for j in range(seg):
            a=i*(seg+1)+j;b=a+1;faces.append([a,b,b+seg+1,a+seg+1])
    for end,center in ((0,centers[0]),(last,centers[last])):
        start=len(verts)
        for j in range(seg):
            theta=2*pi*j/seg;verts.append(verts[end*(seg+1)+j].copy());uvs.append(atlas(2,.5+.46*cos(theta),.5+.46*sin(theta)));tints.append(.94)
        c=len(verts);verts.append(center);uvs.append(atlas(2,.5,.5));tints.append(.90)
        for j in range(seg):faces.append([c,start+j,start+(j+1)%seg])
    mesh('Blunt opposed holding jaw',verts,faces,uvs,tints,f.hand,coll)
def replacement(f,coll,lod):
    cup(f,coll,lod,True)
    A,W,L=f.elbow,f.wrist,f.length;d,u,v=f.fd,f.fu,f.fv;seg=(10,8,6)[lod]
    # Tapered carved ashwood shaft, broad readable heartwood faces,
    # stepped cuff and wrist ferrule. Cross-section ~retained arm radius.
    pr=[(.012,.035,.037),(.027,.047,.049),(.054,.045,.043),(L*.60,.036,.035),(L*.87,.030,.031),(L-.007,.028,.029)]
    if lod==1:pr=[pr[0],pr[1],pr[3],pr[-1]]
    if lod==2:pr=[pr[1],pr[3],pr[-1]]
    lathe(coll,'Carved ashwood forearm shaft',f.fore,A,d,u,pr,0,seg,irregular=.055)
    band(coll,'Proximal hammered iron collar',f.fore,A,d,u,.039,.046,.006,.034,2,seg,lod>0)
    band(coll,'Wrist hammered iron ferrule',f.fore,W,d,u,-.018,.032,.006,.034,2,seg,lod>0)
    if lod<2:
        for sign in (-1,1):
            a=A+d*.048+v*sign*.042;b=W-d*.025+v*sign*.028
            beam(coll,'Forearm iron reinforcing spar',f.fore,a,b,u,.009,.009,2,6 if lod==0 else 4,lod==1)
        if lod==0:band(coll,'Ashwood leather mid binding',f.fore,A,d,u,L*.56,.038,.004,.023,1,seg)
    # True wrist joint connection: hand assembly follows original hand palette,
    # not a second fake arm or static mesh locked to the torso.
    h=f.ha;hu=f.hu;hl=f.hand_len
    if lod<2:lathe(coll,'Wrist pivot neck',f.hand,W,h,hu,[(-.009,.023,.023),(.004,.029,.029),(.018,.025,.025)],2,(10,8)[lod])
    palm=[(.010,.026,.023),(.020,.036,.026),(hl*.32,.037,.026),(hl*.46,.029,.023)]
    if lod==2:palm=[(-.005,.028,.023),(.020,.036,.026),(hl*.46,.029,.023)]
    lathe(coll,'Ashwood palm chassis',f.hand,W,h,hu,palm,0,(8,6,5)[lod],irregular=.035)
    if lod<2:band(coll,'Palm forged jaw collar',f.hand,W,h,hu,hl*.31,.034,.004,.018,2,(10,8)[lod],lod==1)
    for sign in (-1,1):
        claw_arm(f,coll,lod,sign)
        if lod==0:
            outward=hu*sign;center=W+h*(hl*.32)+outward*.034
            lathe(coll,'Brass jaw axle head',f.hand,center,outward,h,[(-.002,.013,.013),(.003,.016,.016),(.008,.010,.010)],3,8)
def native_export(f,coll,key):
    vertices=[];indices=[];unique={}
    for ob in coll.objects:
        joint=int(ob['skin_joint']);allowed=(f.upper,f.fore,f.hand) if hasattr(f,'fore') else (f.upper,)
        assert joint in allowed
        m=ob.data;m.calc_loop_triangles();uv=m.uv_layers['Atlas'];colors=m.color_attributes['Tint']
        for tri in m.loop_triangles:
            for loop in tri.loops:
                p=ob.matrix_world @ m.vertices[m.loops[loop].vertex_index].co
                normal=m.corner_normals[loop].vector.normalized();color=colors.data[loop].color[:3];t=uv.data[loop].uv
                values=(*to_e(p),*color,*to_e(normal),float(t.x),float(t.y))
                data=struct.pack('<11f4I4f',*values,joint,joint,joint,joint,1,0,0,0)
                if data not in unique:unique[data]=len(vertices);vertices.append(data)
                indices.append(unique[data])
    assert len(indices)%3==0 and vertices
    out=struct.pack('<4s5I',b'VSKM',2,len(vertices),len(indices),len(f.body.joints),len(f.body.wire))+f.body.wire+b''.join(vertices)+struct.pack(f'<{len(indices)}I',*indices)
    (MODELS/(key+'.skmesh')).write_bytes(out)
    print(key,'triangles',len(indices)//3,'verts',len(vertices),'bytes',len(out),'seam',f'{f.seam_t:.4f}/{f.seam_r:.4f}','body radius',f'{f.body_r:.4f}')
def reference_mesh(path,coll):
    s=load(path);verts=s.vertices;idx=s.indices
    m=bpy.data.meshes.new(path.stem+' original reference');m.from_pydata([to_b(v[:3]) for v in verts],[],[idx[i:i+3] for i in range(0,len(idx),3)]);m.update()
    ob=bpy.data.objects.new(path.stem+' reference',m);coll.objects.link(ob);m.materials.append(surface);ob['native_source']=str(path)
    m.uv_layers.new(name='Atlas');m.color_attributes.new(name='Tint',type='FLOAT_COLOR',domain='CORNER')
    uv=m.uv_layers['Atlas'];vc=m.color_attributes['Tint']
    for poly in m.polygons:
        for li in poly.loop_indices:
            v=verts[m.loops[li].vertex_index];uv.data[li].uv=v[9:11];vc.data[li].color=(*v[3:6],1.)
    m.normals_split_custom_set([to_b(verts[l.vertex_index][6:9]).normalized() for l in m.loops])
    return ob
fits={}
def region_file(rig,part,region):
    name=f'{rig}_{part}_{region}.skmesh';candidate=MODELS/name
    if not candidate.exists():candidate=PRIOR/name
    return candidate
for rig in ('roadwarden','salvager'):
    f=fit_arm(rig,'L');fits[(rig,'left_arm')]=f
    for lod in range(3):
        suffix='' if lod==0 else f'_lod{lod}'
        for kind in ('left_stump_cuff','ashwood_left_prosthesis'):
            key=f'{rig}_{kind}{suffix}';coll=collection(key)
            if kind=='left_stump_cuff':cup(f,coll,lod,False)
            else:replacement(f,coll,lod)
            native_export(f,coll,key);coll.hide_viewport=True;coll.hide_render=True
    for side,keyside in (('L','left'),('R','right')):
        leg=fit_leg(rig,side);fits[(rig,keyside+'_leg')]=leg
        for lod in range(3):
            suffix='' if lod==0 else f'_lod{lod}'
            key=f'{rig}_{keyside}_leg_stump_cuff{suffix}';coll=collection(key)
            leg_cuff(leg,coll,lod);native_export(leg,coll,key);coll.hide_viewport=True;coll.hide_render=True
    # Exact original reference partitions, NOT another generated body.
    core=collection(f'{rig} reference retained core')
    for part in ('rigged','torso','legs'):reference_mesh(region_file(rig,part,'anatomy_core'),core)
    reference_mesh(INPUT/'models'/f'{rig}_headwear.skmesh',core)
    groups={
        'left_arm':('left_forearm',('rigged','torso')),
        'right_arm':('right_forearm',('rigged','torso')),
        'left_leg':('left_lower_leg',('rigged','legs','boots')),
        'right_leg':('right_lower_leg',('rigged','legs','boots'))
    }
    for key,(region,parts) in groups.items():
        coll=collection(f'{rig} reference intact {key}')
        for part in parts:reference_mesh(region_file(rig,part,region),coll)
        coll.hide_render=True;coll.hide_viewport=True
    core.hide_render=True;core.hide_viewport=True
# Saved source includes exact native reference geometry but no copied runtime
# textures in the export; same existing Ashwood PBR maps packed for Blender.
scene.render.engine='CYCLES';scene.cycles.device='CPU';scene.cycles.samples=32;scene.cycles.use_denoising=False
scene.render.threads_mode='FIXED';scene.render.threads=1
scene.view_settings.view_transform='AgX';scene.view_settings.look='AgX - Medium High Contrast';scene.world.color=(.055,.065,.085)
def light(name,location,energy,color,size):
    data=bpy.data.lights.new(name,'AREA');data.energy=energy;data.color=color;data.shape='DISK';data.size=size
    ob=bpy.data.objects.new(name,data);scene.collection.objects.link(ob);ob.location=location;ob.rotation_euler=(-ob.location).to_track_quat('-Z','Y').to_euler()
light('Warm key',(3,-4,5),500,(1,.82,.64),3.0);light('Cool fill',(-3,1,3),340,(.64,.77,1),3.5);light('Rim',(1,4,4),420,(.86,.94,1),2.0)
camera=bpy.data.cameras.new('QA camera');co=bpy.data.objects.new('QA camera',camera);scene.collection.objects.link(co);scene.camera=co
f=fits[('roadwarden','left_arm')]
for name in ('roadwarden reference retained core','roadwarden reference intact right_arm','roadwarden reference intact left_leg','roadwarden reference intact right_leg','roadwarden_ashwood_left_prosthesis'):
    c=bpy.data.collections[name];c.hide_render=False;c.hide_viewport=False
target=f.elbow+f.fd*f.length*.50;co.location=target+f.fu*.8+Vector((0,-.8,.4));co.rotation_euler=(target-co.location).to_track_quat('-Z','Y').to_euler();camera.type='ORTHO';camera.ortho_scale=.72
scene.render.resolution_x=720;scene.render.resolution_y=720;scene.render.resolution_percentage=100
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'ashwood_extended_anatomy.blend'))
