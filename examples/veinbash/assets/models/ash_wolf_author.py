"""Original Ash Wolf artwork, Blender source and native VSKM/rig export."""
from pathlib import Path
import math, os, struct, sys
import bpy, bmesh
import numpy as np
from mathutils import Matrix, Vector, Quaternion
P=Path(__file__).resolve().parent
sys.path.insert(0,str(P))
import lod_author as export
export.bpy=bpy

bpy.ops.wm.read_factory_settings(use_empty=True)
sc=bpy.context.scene
sc.name="Ash wolf | editable anatomy"
sc.unit_settings.system="METRIC"
sc.render.fps=32
col=bpy.data.collections.new("Ash wolf anatomy")
sc.collection.children.link(col)
a=bpy.data.armatures.new("Digitigrade quadruped | species bones")
rig=bpy.data.objects.new("Ash wolf skeleton",a);col.objects.link(rig)
bpy.context.view_layer.objects.active=rig; rig.select_set(True);rig.show_in_front=True
bpy.ops.object.mode_set(mode="EDIT")
def add(n,h,t,p=None):
    b=a.edit_bones.new(n);b.head=h;b.tail=t
    if p:b.parent=a.edit_bones[p]
add("ground_root",(0,0,0),(0,0,.19))
add("croup",(0,.38,.656),(0,.155,.710),"ground_root")
add("loin",(0,.155,.710),(0,-.09,.748),"croup")
add("rib_cage",(0,-.09,.748),(0,-.35,.776),"loin")
add("withers",(0,-.35,.776),(0,-.48,.810),"rib_cage")
add("ruff",(0,-.48,.810),(0,-.637,.852),"withers")
add("poll",(0,-.637,.852),(0,-.835,.804),"ruff")
add("mandible",(0,-.714,.778),(0,-.928,.717),"poll")
tail=[(0,.565,.699),(0,.784,.496),(.015,.889,.309),(.026,.951,.235)]
for i in range(3):add(f"tail_{i}",tail[i],tail[i+1],"croup" if i==0 else f"tail_{i-1}")
legs={}
for side,s in (("l",-1),("r",1)):
    add("ear."+side,(s*.075,-.683,.945),(s*.108,-.653,1.091),"poll")
    for row,spec,parent in (
      ("fore",[(s*.125,-.303,.760),(s*.132,-.228,.386),(s*.132,-.403,.101),(s*.132,-.455,.029)],"withers"),
      ("hind",[(s*.111,.398,.659),(s*.126,.240,.416),(s*.130,.533,.230),(s*.130,.397,.073),(s*.130,.345,.028)],"croup")):
        labels=["upper","lower","cannon","digits"] if row=="hind" else ["upper","lower","digits"]
        names=[]
        for i,k in enumerate(labels):
            n=f"{row}_{k}.{side}"; add(n,spec[i],spec[i+1],parent); names.append(n); parent=n
        legs[row,side]=names,list(map(Vector,spec))
bpy.ops.object.mode_set(mode="OBJECT")

mat=bpy.data.materials.new("Ash wolf | original stroke atlas");mat.use_nodes=True
ns=mat.node_tree.nodes; links=mat.node_tree.links
bs=next(n for n in ns if n.type=="BSDF_PRINCIPLED")
def im(k,c):
    data=bpy.data.images.load(str(P/f"ash_wolf_{k}.png"));data.pack();data.colorspace_settings.name=c
    n=ns.new("ShaderNodeTexImage");n.image=data;n.label=k
    return n.outputs["Color"]
al=im("albedo","sRGB");orm=im("orm","Non-Color");norm=im("normal","Non-Color")
vertex=ns.new("ShaderNodeVertexColor");vertex.layer_name="Tint"
mix=ns.new("ShaderNodeMixRGB");mix.blend_type="MULTIPLY";mix.inputs[0].default_value=1
links.new(al,mix.inputs[1]);links.new(vertex.outputs["Color"],mix.inputs[2]);links.new(mix.outputs[0],bs.inputs["Base Color"])
rgb=ns.new("ShaderNodeSeparateColor");links.new(orm,rgb.inputs[0])
links.new(rgb.outputs["Green"],bs.inputs["Roughness"]);links.new(rgb.outputs["Blue"],bs.inputs["Metallic"])
n=ns.new("ShaderNodeNormalMap");n.inputs["Strength"].default_value=.75;links.new(norm,n.inputs["Color"]);links.new(n.outputs[0],bs.inputs["Normal"])
def uv(region,u,v):
    return ((region%4+(8+112*u)/128)/4,(region//4+(8+112*v)/128)/4)

def scalar(u):return min(1.,max(0.,u))
def smooth(u):
    v=scalar(u);return v*v*(3-2*v)

def mesh(name,verts,faces,paint,skin,curved=True):
    m=bpy.data.meshes.new(name);m.from_pydata(verts,[],faces);m.update()
    o=bpy.data.objects.new(name,m);col.objects.link(o);m.materials.append(mat)
    layer=m.uv_layers.new(name=export.UV)
    tint=m.color_attributes.new(name=export.TINT,type="FLOAT_COLOR",domain="CORNER")
    for f in m.polygons:
        f.use_smooth=curved
        region,coords,shade=paint[f.index]
        for j,k in enumerate(f.loop_indices):
            layer.data[k].uv=uv(region,*coords[j])
            tint.data[k].color=(*shade,1)
    bm=bmesh.new();bm.from_mesh(m);bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(m);bm.free();m.update()
    groups={}
    for v in m.vertices:
        values=[(skin,1.)] if isinstance(skin,str) else skin(v.co)
        for k,w in values:
            if w<=0.00005:continue
            if k not in groups:groups[k]=o.vertex_groups.new(name=k)
            groups[k].add([v.index],w,"REPLACE")
    mod=o.modifiers.new("Anatomical deformation","ARMATURE");mod.object=rig
    o["valid_atlas_regions"]=export.source_regions(o,4)
    return o

def tube(name,points,radii,skin,paint,sides=18,ref=(0,0,1),flutes=.05):
    pts=list(map(Vector,points));v=[];f=[];data=[]
    for i,pt in enumerate(pts):
        tangent=(pts[min(i+1,len(pts)-1)]-pts[max(i-1,0)]).normalized()
        first=tangent.cross(Vector(ref)).normalized()
        second=first.cross(tangent).normalized()
        for j in range(sides):
            ap=j*math.tau/sides
            varied=1+flutes*(.61*math.cos(3*ap+i*.42)+.39*math.sin(5*ap+i*.64))
            u,w=radii[i]
            v.append(tuple(pt+(first*(u*math.cos(ap))+second*(w*math.sin(ap)))*varied))
    for k in range(len(pts)-1):
        for j in range(sides):
            p=(j+1)%sides
            f.append((k*sides+j,k*sides+p,(k+1)*sides+p,(k+1)*sides+j))
            t0=k/(len(pts)-1);t1=(k+1)/(len(pts)-1)
            u0=j/sides;u1=(j+1)/sides
            region,shade=paint(k,(j+.5)/sides,math.sin((j+.5)*math.tau/sides))
            data.append((region,[(u0,t0),(u1,t0),(u1,t1),(u0,t1)],shade))
    for k in (0,len(pts)-1):
        f.append(tuple(k*sides+j for j in range(sides)))
        reg,shade=paint(k,0,0)
        data.append((reg,[(.5+.32*math.cos(j*math.tau/sides),.5+.32*math.sin(j*math.tau/sides)) for j in range(sides)],shade))
    return mesh(name,v,f,data,skin)

def swatch(id,shade=(.9,.9,.9)): return lambda *_:(id,shade)
def coat(k,u,vertical):
    # Same local swatch across mane, shoulders and limbs. Large dorsal
    # charcoal and flank silver areas are painted independently per vertex
    # below; low frequency avoids hard tile borders on a round coat.
    return 1,(.95,.94,.92)
def blend(b1,b2,w):
    return [(b1,1-w),(b2,w)]
def torso_w(v):
    if v.y>.155:return blend("loin","croup",smooth((v.y-.155)/.30))
    if v.y>-.11:return blend("rib_cage","loin",smooth((v.y+.11)/.265))
    return blend("withers","rib_cage",smooth((v.y+.36)/.25))

tube("Continuous ribcage-to-neck winter silhouette",
 ((0,.607,.661),(0,.514,.666),(0,.385,.672),(0,.222,.679),(0,.052,.676),(0,-.120,.673),
  (0,-.268,.686),(0,-.388,.734),(0,-.460,.775),(0,-.548,.813),(0,-.637,.843),(0,-.699,.846)),
 ((.058,.096),(.124,.146),(.151,.169),(.143,.148),(.146,.159),(.170,.187),
  (.190,.197),(.173,.186),(.159,.162),(.135,.145),(.115,.118),(.083,.098)),
 lambda v:torso_w(v) if v.y>-.36 else blend("withers","ruff",smooth((-v.y-.36)/.235)),coat,30,flutes=.065)
tube("Wedge skull with zygomatic cheek and long muzzle",
 ((0,-.588,.852),(0,-.655,.864),(0,-.724,.856),(0,-.779,.825),(0,-.857,.785),(0,-.940,.757),(0,-.970,.755)),
 ((.083,.095),(.116,.110),(.121,.101),(.087,.078),(.071,.058),(.051,.035),(.037,.026)),
 "poll",coat,28)
tube("Dark planum and nostril silhouette",
 ((0,-.928,.760),(0,-.958,.758),(0,-.982,.752),(0,-.988,.752)),
 ((.052,.033),(.049,.030),(.045,.026),(.034,.018)),"poll",swatch(4),16)
tube("Separate articulated lower jaw",
 ((0,-.672,.780),(0,-.730,.762),(0,-.810,.722),(0,-.907,.712),(0,-.969,.729)),
 ((.073,.058),(.079,.029),(.064,.021),(.051,.021),(.040,.012)),
 "mandible",lambda k,u,z:(8 if z>.44 else 2,(.79,.79,.79)),18)
for side,s in (("l",-1),("r",1)):
    ear=((s*.037,-.681,.915),(s*.104,-.735,.924),(s*.132,-.697,.986),
         (s*.109,-.673,1.085),(s*.080,-.656,1.099),(s*.049,-.659,1.002),
         (s*.073,-.706,.978),(s*.098,-.699,1.040),(s*.108,-.663,.956),(s*.063,-.630,.934))
    ef=[(0,1,6),(1,2,6),(2,3,7,6),(3,4,7),(4,5,7),(5,0,6,7),(1,8,2),(2,8,3),(3,8,4),(4,8,9,5),(5,9,0),(0,9,8,1)]
    ed=[(5 if i<6 else 9,
         [(.15+.7*((j%3)/2),.12+.76*((j%4)/3)) for j in f],(.89,.88,.86)) for i,f in enumerate(ef)]
    mesh("Tapered cupped ear."+side,ear,ef,ed,"ear."+side)
    tube("Almond dark eye socket."+side,[(s*.102,-.746,.86),(s*.106,-.775,.853),(s*.082,-.804,.839)],
                  [(.011,.013),(.027,.018),(.010,.009)],"poll",swatch(9),12,(1,0,0))
    tube("Ochre iris."+side,[(s*.111,-.758,.864),(s*.115,-.774,.859),(s*.107,-.790,.850)],
                  [(.006,.007),(.013,.010),(.006,.006)],"poll",swatch(6,(.78,.76,.71)),12,(1,0,0))
    for i,(y,z) in enumerate(((-.833,.742),(-.886,.743),(-.921,.747))):
        x=s*(.050 if i==0 else .043)
        tube("Jaw tooth "+side+str(i),[(x,y,z),(x*.99,y-.006,z+.016-i*.003)],
              [(.008,.009),(.002,.003)],"mandible",swatch(7),6,(0,1,0))
    for row in ("fore","hind"):
        names,points=legs[row,side]
        sections=list(points[:-1])
        hip,knee=sections[:2]
        seq=[hip,hip.lerp(knee,.31),hip.lerp(knee,.68),knee]
        for j in range(1,len(sections)-1):seq.extend([sections[j].lerp(sections[j+1],.54),sections[j+1]])
        seq.append(sections[-1].lerp(points[-1],.39))
        sizes=(((.104,.134),(.095,.111),(.062,.076),(.046,.036),(.040,.032),(.032,.024),(.036,.024))
               if row=="fore" else ((.120,.146),(.108,.123),(.069,.084),(.049,.044),(.045,.036),(.035,.035),(.029,.032),(.028,.026),(.031,.024)))
        def layer(v,names=names,sec=sections):
            for i in range(len(sec)-1):
                center=sec[i+1].z;span=.12 if i==0 else .085
                if v.z>=center-span*.5:
                    return blend(names[i+1],names[i],smooth((v.z-center+span*.5)/span))
            return [(names[-1],1.)]
        tube("Broad-root tapered "+row+" limb."+side,seq,sizes,layer,
           coat,22,(0,1,0),.038)
        toe=points[-1]
        paw=[toe+Vector((0,.091,.022)),toe+Vector((0,.059,.009)),toe+Vector((0,.026,.004)),toe+Vector((0,-.013,.003))]
        tube("Broad load-bearing toes "+row+"."+side,paw,
             [(.028,.024),(.045,.031),(.047,.031),(.036,.022)],names[-1],
             lambda k,u,z:(3 if z>-.52 else 10,(.86,.84,.82)),16,(0,0,1),.072)
        for j in (-1,0,1):
            t=toe+Vector((.021*j,-.015,.009))
            tube("Worn claw "+row+side+str(j),[t,t+Vector((0,-.024,-.007))],
             ((.005,.007),(.002,.002)),names[-1],swatch(7,(.68,.64,.55)),6,(0,0,1))
tube("Low-carried, layered taper brush tail",
 ((0,.526,.700),tuple(Vector(tail[0]).lerp(Vector(tail[1]),.5)),tail[1],
   tuple(Vector(tail[1]).lerp(Vector(tail[2]),.48)),tail[2],tail[3]),
 ((.058,.073),(.093,.090),(.098,.091),(.079,.077),(.047,.055),(.009,.014)),
 lambda v:blend("tail_0","tail_1",smooth((v.y-.70)/.180)) if v.y<.85 else blend("tail_1","tail_2",smooth((v.y-.83)/.10)),
 lambda k,u,z:(9 if k>2 else 1,(.82,.81,.76)),20,(0,0,1),.10)
# Coarse jagged sculpted neck breaks, not alpha planes or raster noise.
for side,s in (("l",-1),("r",1)):
    for i,(y,z,w) in enumerate(((-.46,.870,.16),(-.522,.820,.17),(-.574,.761,.151))):
        p0=(s*w,y-.044,z+.031);p1=(s*(w+.021),y+.071,z-.025)
        tube("Swept guard-hair volume "+side+str(i),[p0,(s*(w+.016),y+.008,z+.005),p1],
          [(.018,.032),(.019,.028),(.004,.006)],"ruff",coat,12,(0,1,0),.065)
# Broad hand-painted coat guide in model metres, deliberately independent
# of a light direction. There is no abrupt material change where the neck
# meets the chest or where each limb emerges.
for ob in col.objects:
    if ob.type!="MESH" or ob.get("valid_atlas_regions")!=[1]:continue
    for loop in ob.data.loops:
        p=ob.data.vertices[loop.vertex_index].co
        dorsal=smooth((p.z-(.720+.045*smooth((-p.y-.23)/.33)))/.162)
        muzzle=.40*smooth((-p.y-.76)/.19)*smooth((p.z-.745)/.07)
        sock=.24*(1-smooth((p.z-.048)/.43))
        tail_tip=.35*smooth((p.y-.70)/.25)
        jacquard=.08*math.cos(10*p.y+5*p.z)+.037*math.cos(20*p.y-6*p.z)
        darkness=min(.66,.44*dorsal+muzzle+sock+tail_tip)
        colr=.97-darkness+jacquard
        ob.data.color_attributes[export.TINT].data[loop.index].color=(
            scalar(colr),scalar(colr*.971),scalar(colr*.942),1.)
rest=a.bones;pose=rig.pose.bones
ids={b.name:i for i,b in enumerate(rest)}
arch={"rate":32.,"stance":.66,"half_stride_m":.220}
basis=Matrix(((1,0,0,0),(0,0,1,0),(0,-1,0,0),(0,0,0,1)))
ibasis=basis.inverted()
stats={"stance_err_max_m":0.0,"ik_clamp_max_m":0.0}
def add_rot(n,axis,angle):
    b=pose[n];m=Quaternion(axis,angle).to_matrix().to_4x4()@b.matrix
    m.translation=b.head;b.matrix=m
    bpy.context.view_layer.update()
def move(n,coord):
    b=pose[n];m=b.matrix.copy();m.translation+=Vector(coord);b.matrix=m
    bpy.context.view_layer.update()
def direct(n,h,t):
    b=pose[n]
    m=(b.tail-b.head).rotation_difference(t-h).to_matrix().to_4x4()@b.matrix
    m.translation=h;b.matrix=m
    bpy.context.view_layer.update()
def solve(n1,n2,target,bend):
    h=pose[n1].head.copy();delta=target-h
    reach=delta.length;lengths=(rest[n1].length,rest[n2].length)
    hi=sum(lengths)-.0001;lo=abs(lengths[0]-lengths[1])+.0001
    d=max(lo,min(hi,reach))
    stats["ik_clamp_max_m"]=max(stats["ik_clamp_max_m"],abs(d-reach))
    axis=delta.normalized()
    pole=(Vector(bend)-axis*axis.dot(Vector(bend))).normalized()
    x=(lengths[0]**2+d*d-lengths[1]**2)/(2*d)
    mid=h+x*axis+math.sqrt(max(0,lengths[0]**2-x*x))*pole
    direct(n1,h,mid); direct(n2,pose[n2].head.copy(),h+d*axis)
    return h+d*axis
def set_foot(n,target,angle):
    m=Quaternion((1,0,0),angle).to_matrix().to_4x4()@rest[n].matrix_local
    m.translation=target;pose[n].matrix=m
    bpy.context.view_layer.update()

def footpath(t):
    planted=arch["stance"];half=arch["half_stride_m"]
    if t<planted:return (-half+2*half*t/planted,0.,0.)
    u=(t-planted)/(1-planted)
    v=2*half*(1-planted)/planted
    return (half*(1-2*smooth(u))+v*(2*u**3-3*u*u+u), .071*(math.sin(math.pi*u)**1.37),.19*math.sin(2*math.pi*u))

def pulse(p,start,peak,finish):
    if p<peak:return smooth((p-start)/(peak-start))
    return 1-smooth((p-peak)/(finish-peak))

def positions(goal,phase):
    stats["clip"]=goal
    for b in pose:
        b.rotation_mode="QUATERNION";b.matrix_basis=Matrix.Identity(4)
    bpy.context.view_layer.update()
    beat=phase*math.tau
    contraction=0.
    if goal=="Grounded lateral-sequence walk":
        move("croup",(.017*math.sin(beat),0.,-.025-.008*math.cos(beat*2)))
        add_rot("croup",(0,0,1),.027*math.cos(beat))
        add_rot("loin",(0,0,1),-.045*math.cos(beat+.35))
        add_rot("rib_cage",(0,1,0),.032*math.sin(beat+.15))
        add_rot("ruff",(1,0,0),.048*math.cos(beat*2+.50))
        add_rot("poll",(1,0,0),-.039*math.cos(beat*2+.77))
    elif goal=="Planted defensive snap":
        contraction=pulse(phase,.12,.43,.83)
        attack=pulse(phase,.34,.56,.77)
        move("croup",(0,.020*contraction-.040*attack,-.022*contraction-.030*attack))
        add_rot("rib_cage",(1,0,0),-.10*attack)
        add_rot("ruff",(1,0,0),.26*contraction-.39*attack)
        add_rot("poll",(1,0,0),.17*contraction-.24*attack)
        add_rot("mandible",(1,0,0),.57*pulse(phase,.36,.48,.60))
    else:
        move("croup",(0,0,-.007-.005*math.sin(beat)))
        add_rot("ruff",(1,0,0),.055*math.sin(beat+.45))
        add_rot("poll",(0,0,1),.080*math.sin(beat-.4))
        add_rot("ear.l",(0,0,1),.080*math.sin(beat+.51))
        add_rot("ear.r",(0,0,1),-.043*math.sin(beat+.29))
    for k in range(3):add_rot(f"tail_{k}",(0,0,1),(.046+.032*k)*math.sin(beat-.65*k))

    offsets={("fore","l"):0.,("hind","r"):.75,("fore","r"):.50,("hind","l"):.25}
    for key,(names,points) in legs.items():
        t=(phase+offsets[key])%1.
        y,z,angle=footpath(t) if goal=="Grounded lateral-sequence walk" else (0.,0.,0.)
        extra=Vector((0,y,z))
        if key[0]=="fore":
            desired=points[2]+extra
            actual=solve(names[0],names[1],desired,(0,1,0))
            set_foot(names[2],actual,angle)
        else:
            ankle=points[3]+extra
            want_hock=points[2]+extra+Vector((0,.027*math.sin(math.pi*scalar((t-arch["stance"])/(1-arch["stance"]))) if z>0 else 0.,.21*z))
            cannon_len=rest[names[2]].length
            hock=ankle+(want_hock-ankle).normalized()*cannon_len
            solved=solve(names[0],names[1],hock,(0,-1,0))
            direct(names[2],pose[names[2]].head.copy(),ankle)
            actual=pose[names[2]].tail.copy()
            desired=ankle
            set_foot(names[3],actual,angle)
        if z==0.:
            stats["stance_err_max_m"]=max(stats["stance_err_max_m"],(actual-desired).length)

def palette():
    return np.array([[[float(x[r][c]) for c in range(4)] for r in range(3)]
      for b in rest for x in [basis@pose[b.name].matrix@b.matrix_local.inverted()@ibasis]],dtype="<f4")
rig.animation_data_create()
clips=[]
for name,n in (("Alert breathing and listening",64),("Grounded lateral-sequence walk",32),("Planted defensive snap",32)):
    action=bpy.data.actions.new(name);action.use_fake_user=True
    rig.animation_data.action=action
    rows=[]
    for i in range(n+1):
        sc.frame_set(i+1);positions(name,i/n)
        rows.append(palette())
        for b in pose:
            b.keyframe_insert(data_path="location",frame=i+1,group=b.name)
            b.keyframe_insert(data_path="rotation_quaternion",frame=i+1,group=b.name)
    if not np.allclose(rows[0],rows[-1],atol=2e-6):raise RuntimeError("clip endpoint mismatch: "+name)
    clips.append(np.stack(rows[:-1]))
    rig.animation_data.action=None
for b in pose:b.matrix_basis=Matrix.Identity(4)
bpy.context.view_layer.update()
if stats["stance_err_max_m"]>.006 or stats["ik_clamp_max_m"]>.008:raise RuntimeError(stats)
print("CHECK",len(rest),"bones; stance_err/clamp",stats,"nominal m/s",2*arch["half_stride_m"]/arch["stance"],flush=True)

native=bytearray(struct.pack("<2I",len(rest),len(clips)))
for b in rest:
    parent=ids[b.parent.name] if b.parent else 0xffffffff
    if b.parent and parent>=ids[b.name]:raise RuntimeError("nonparent-first skeleton")
    inv=basis@b.matrix_local.inverted()@ibasis
    native.extend(struct.pack("<I12f",parent,*[inv[r][c] for r in range(3) for c in range(4)]))
for frames in clips:
    if not np.isfinite(frames).all():raise RuntimeError("nonfinite clip")
    native.extend(struct.pack("<If",len(frames),arch["rate"]))
    native.extend(frames.astype("<f4").tobytes())
(P/"ash_wolf.rig").write_bytes(native)
objects=[o for o in col.objects if o.type=="MESH"]
dst=bpy.data.collections.new("Temporary wolf silhouette LOD");sc.collection.children.link(dst)
all_pts=np.concatenate(clips,axis=0)
min_p=np.full(3,np.inf);max_p=np.full(3,-np.inf)
dtype=np.dtype([("pos","<f4",(3,)),("attrs","<f4",(8,)),("joints","<u4",(4,)),("weights","<f4",(4,))])
for i,ratio in enumerate((1,.47,.23)):
    drawn=[]
    for o in objects:
        if i==2 and o.name.startswith(("Worn claw","Jaw tooth","Ochre iris")):continue
        model=export.copy_reduced(o,dst,ratio) if i else o
        model["valid_atlas_regions"]=export.source_regions(o,4)
        drawn.append(model)
    data=export.payload(drawn,ids)
    name="ash_wolf"+(f"_lod{i}" if i else "")+".skmesh"
    export.write_indexed(P/name,data,len(rest))
    v=np.frombuffer(data,dtype=dtype)
    xyz=np.hstack((v["pos"],np.ones((len(v),1),np.float32)))
    for pal in all_pts:
        q=np.einsum("nvij,nj,nv->ni",pal[v["joints"]],xyz,v["weights"],optimize=True)
        min_p=np.minimum(min_p,q.min(axis=0));max_p=np.maximum(max_p,q.max(axis=0))
    if i:
        for o in drawn:bpy.data.objects.remove(o,do_unlink=True)
bpy.data.collections.remove(dst)
print("BODY_WIDE_PADDED_MIN_MAX",list(min_p-.008),list(max_p+.008),"sample_count",len(all_pts),flush=True)

world=bpy.data.worlds.new("Ash wolf | overcast");world.use_nodes=True
world.node_tree.nodes["Background"].inputs[0].default_value=(.24,.26,.30,1)
world.node_tree.nodes["Background"].inputs[1].default_value=.55;sc.world=world
def aim(o,p):o.rotation_euler=(Vector(p)-o.location).to_track_quat("-Z","Y").to_euler()
for name,co,color,strength,w in (
    ("Cool overcast",(1.0,-2.8,4.2),(.84,.9,1),385,3.8),
    ("Warm broad rim",(-2.2,1.3,2.1),(1,.81,.62),265,2.5)):
    d=bpy.data.lights.new(name,"AREA");d.energy=strength;d.color=color;d.shape="DISK";d.size=w
    o=bpy.data.objects.new(name,d);sc.collection.objects.link(o);o.location=co;aim(o,(0,0,.5))
camera=bpy.data.cameras.new("Asset profile | shoulders, hocks, tail");camera.type="ORTHO";camera.ortho_scale=2.65
o=bpy.data.objects.new(camera.name,camera);sc.collection.objects.link(o);o.location=(3.8,-3.0,1.73);aim(o,(0,-.03,.54));sc.camera=o
g=bpy.data.meshes.new("QA ground");g.from_pydata([(-5,-5,-.009),(5,-5,-.009),(5,5,-.009),(-5,5,-.009)],[],[(0,1,2,3)])
o=bpy.data.objects.new("QA ground, not exported",g);sc.collection.objects.link(o)
m=bpy.data.materials.new("slate earth");m.diffuse_color=(.17,.145,.116,1);g.materials.append(m)
sc.render.engine="CYCLES";sc.cycles.device="CPU";sc.cycles.samples=10;sc.cycles.use_denoising=True
sc.render.resolution_x=720;sc.render.resolution_y=502;sc.render.threads_mode="FIXED";sc.render.threads=2
rig.animation_data.action=bpy.data.actions["Grounded lateral-sequence walk"]
sc.frame_set(9)
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(P/"ash_wolf.blend"))
if os.getenv("VEIN_WOLF_PREVIEW"):
    sc.render.filepath=str(P/"ash_wolf_walk_cpu.png");bpy.ops.render.render(write_still=True)
    rig.animation_data.action=bpy.data.actions["Planted defensive snap"];sc.frame_set(16)
    sc.render.filepath=str(P/"ash_wolf_snap_cpu.png");bpy.ops.render.render(write_still=True)
