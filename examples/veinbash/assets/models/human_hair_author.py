"""Original matte separate scalp meshes on both retained human bind skeletons."""
import math,sys
from pathlib import Path
import bpy,bmesh,numpy as np
from mathutils import Vector
P=Path(__file__).resolve().parent
sys.path.insert(0,str(P))
import lod_author as ex;ex.bpy=bpy
from skeleton_v2 import layout_from_armature, rig_read
bpy.ops.wm.open_mainfile(filepath=str(P/"people.blend"))
scene=bpy.data.scenes["People | original articulated models"]
bpy.context.window.scene=scene
surface=bpy.data.materials["Veinbash | painted surface atlas"]
# Matte rag tile in the packed art atlas: tint and sculpted grouping supply
# the pigment and broad ridges; no metallic response or alpha shimmering.
def uv(u,v):return ((1+(8+112*u)/128)/4,(3+(8+112*v)/128)/4)

def part(col,rig,key,verts,faces,paint,joints):
    mesh=bpy.data.meshes.new(key);mesh.from_pydata(verts,[],faces);mesh.update()
    o=bpy.data.objects.new(key,mesh);col.objects.link(o);mesh.materials.append(surface)
    skin=o.vertex_groups.new(name="head");skin.add(list(range(len(verts))),1.,"REPLACE")
    mod=o.modifiers.new("Scalp on head bind","ARMATURE");mod.object=rig
    u=mesh.uv_layers.new(name=ex.UV)
    tint=mesh.color_attributes.new(name=ex.TINT,type="FLOAT_COLOR",domain="CORNER")
    for f in mesh.polygons:
        c,uvs=paint[f.index]
        f.use_smooth=True
        for j,k in enumerate(f.loop_indices):
            u.data[k].uv=uv(*uvs[j]);tint.data[k].color=(*c,1.)
    bm=bmesh.new();bm.from_mesh(mesh);bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(mesh);bm.free();mesh.update()
    o["valid_atlas_regions"]=ex.source_regions(o,4)
    return o

def scalp(col,rig,key,scale,long,joints):
    n=24
    rings=[(.117,.117,1.744),(.120,.118,1.787),(.102,.102,1.818),(.073,.073,1.849),(.037,.042,1.866),(.008,.010,1.873)]
    vs=[];fs=[];paint=[]
    for i,(rx,ry,z) in enumerate(rings):
        for j in range(n):
            angle=math.tau*j/n
            f=max(0.,-math.sin(angle));b=max(0.,math.sin(angle))
            # Hairline is above eyebrows at the front; nape is deliberately
            # lower, sculpted to the actual base head rather than a ball.
            lip=(.028*f-.046*b)*((1-i/(len(rings)-1))**4)
            fold=1+(.043 if long else .027)*math.sin(5*angle+.3*i)
            vs.append(tuple(x*scale for x in (rx*math.cos(angle)*fold,.008+ry*math.sin(angle)*fold,z+lip)))
    for i in range(len(rings)-1):
        for j in range(n):
            k=(j+1)%n;fs.append((i*n+j,i*n+k,(i+1)*n+k,(i+1)*n+j))
            t=(i+1)/(len(rings)-1)
            light=.81+.18*t + .035*math.cos(j*.81)
            c=(.266,.184,.128) if long else (.182,.150,.122)
            paint.append((tuple(u*light for u in c),[(j/n,i/(len(rings)-1)),((j+1)/n,i/(len(rings)-1)),((j+1)/n,t),(j/n,t)]))
    for i in (0,len(rings)-1):
        fs.append(tuple(i*n+j for j in range(n)))
        paint.append(((.19,.13,.087),[(.5+.32*math.cos(math.tau*j/n),.5+.32*math.sin(math.tau*j/n)) for j in range(n)]))
    return part(col,rig,key,vs,fs,paint,joints)
def tuft(col,rig,key,scale,points,radii,joints,long):
    n=10; vs=[]; fs=[];paint=[];p=list(map(Vector,points))
    for i in range(len(p)):
        direct=(p[min(len(p)-1,i+1)]-p[max(0,i-1)]).normalized()
        u=direct.cross(Vector((0,1,0))).normalized();v=direct.cross(u).normalized()
        rx,ry=radii[i]
        for j in range(n):
            angle=math.tau*j/n
            vs.append(tuple((p[i]+u*(rx*math.cos(angle))+v*(ry*math.sin(angle)))*scale))
    c=(.275,.185,.126) if long else (.198,.160,.128)
    for i in range(len(p)-1):
        for j in range(n):
            k=(j+1)%n
            fs.append((i*n+j,i*n+k,(i+1)*n+k,(i+1)*n+j))
            shade=1.-.21*i/(len(p)-1)+.09*math.cos(math.tau*j/n)
            paint.append((tuple(x*shade for x in c),[(j/n,i/(len(p)-1)),((j+1)/n,i/(len(p)-1)),
                       ((j+1)/n,(i+1)/(len(p)-1)),(j/n,(i+1)/(len(p)-1))]))
    for i in (0,len(p)-1):
        fs.append(tuple(i*n+j for j in range(n)))
        paint.append((tuple(x*.76 for x in c),[(.5+.32*math.cos(math.tau*j/n),.5+.32*math.sin(math.tau*j/n)) for j in range(n)]))
    return part(col,rig,key,vs,fs,paint,joints)

for role in ("roadwarden","salvager"):
    actor=bpy.data.collections[role+"_rigged"]
    rig=next(o for o in actor.objects if o.type=="ARMATURE")
    joints={b.name:i for i,b in enumerate(rig.data.bones)}
    scale=rig.data.bones["pelvis"].length/.16
    for style in ("cropped","long"):
        col=bpy.data.collections.new(f"{role} hair | {style}");scene.collection.children.link(col)
        long=style=="long"
        scalp(col,rig,"Contoured scalp hair",scale,long,joints)
        for side in (-1,1):
            if long:
                for i,(x,y) in enumerate(((.042,.105),(.081,.083),(.108,.053))):
                    pts=[(x*side,y*.70,1.816-.013*i),((x+.014)*side,y+.016,1.747-.01*i),
                         ((x+.009)*side,y+.038,1.665+.013*i),((x-.013)*side,y+.046,1.550+.033*i)]
                    tuft(col,rig,"Swept back lock",scale,pts,[(.033,.026),(.038,.030),(.032,.024),(.005,.007)],joints,long)
            else:
                pts=[(.107*side,-.027,1.779),(.116*side,-.018,1.744),(.105*side,-.006,1.700)]
                tuft(col,rig,"Tailored sideburn",scale,pts,[(.021,.014),(.020,.014),(.004,.006)],joints,long)
        if long:
            tuft(col,rig,"Asymmetrical temple sweep",scale,
                    [(-.053,-.066,1.863),(-.012,-.101,1.837),(.056,-.109,1.792),(.094,-.074,1.755)],
                    [(.024,.022),(.031,.018),(.025,.013),(.006,.006)],joints,long)
        else:
            for i in (-1,0,1):
                tuft(col,rig,"Short angular swept crest",scale,
                 [(.035*i,-.028,1.850),(.025+.039*i,-.014,1.875),(.035+.036*i,.055,1.867)],
                 [(.018,.014),(.024,.015),(.005,.004)],joints,long)
        doc=f"{role}_hair_{style}"
        data=ex.payload(list(col.objects),joints)
        ex.write_indexed(P/(doc+".skmesh"),data,layout_from_armature(rig.data))
        source_root=(P/"live_models") if (P/"live_models").is_dir() else P
        rig_data=(source_root/(role+"_rigged.rig")).read_bytes()
        layout,n,p=rig_read(rig_data);j,_=layout
        rows=[]
        for _ in range(n):
            m,_=__import__("struct").unpack_from("<If",rig_data,p);p+=8
            rows.extend(np.frombuffer(rig_data,"<f4",count=m*j*12,offset=p).reshape(m,j,3,4)[:,joints["head"]])
            p+=m*j*48
        pos=np.frombuffer(data,"<f4").reshape(-1,19)[:,:3]
        pos=np.hstack((pos,np.ones((len(pos),1),np.float32)))
        x=np.einsum("fij,nj->fni",np.array(rows),pos)
        print(doc,"PAD_MIN_MAX",list(x.min(axis=(0,1))-.006),list(x.max(axis=(0,1))+.006),flush=True)
# Save a separate editable source with only the original bind rigs and hair,
# rather than duplicating torso/equipment data.
for role in ("roadwarden","salvager"):
    col=bpy.data.collections[role+"_rigged"]
    for o in list(col.objects):
        if o.type=="MESH":bpy.data.objects.remove(o,do_unlink=True)
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(P/"human_hair.blend"))
