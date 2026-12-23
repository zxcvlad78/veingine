"""Original modular roadwarden/salvager characters, authored in Blender.
Actual articulated mesh parts, parent-first skeleton and editable walk actions.
Native skinned body, separate equipment and rig palette exports. Run Blender --background --threads 2 --python-exit-code 1
--python people_author.py. VEIN_PEOPLE_PREVIEW optionally writes QA image.
"""
from pathlib import Path
import math
import os
import struct

import bpy
import bmesh
from mathutils import Matrix, Quaternion, Vector

ROOT=Path(__file__).resolve().parent
REGIONS=("masonry","basalt","limestone","timber","steel","brass","team_cloth","leather",
         "black_iron","slate","skin","banner","copper","rag","door","ash_stone")
STRIDE,BORDER,TILE,SIZE=128,4,120,512


def uv(region,u,v):
    i=REGIONS.index(region)
    return ((i%4*STRIDE+BORDER+.5+min(1,max(0,u))*(TILE-1))/SIZE,
            (i//4*STRIDE+BORDER+.5+min(1,max(0,v))*(TILE-1))/SIZE)


bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene
scene.name="People | original articulated models"
scene.unit_settings.system="METRIC"
with bpy.data.libraries.load(str(ROOT/"sources"/"veinbash.blend"),link=False) as (source,dest):
    dest.materials=["Veinbash | painted surface atlas"]
surface=dest.materials[0]
if not surface:raise RuntimeError("Shared painted PBR material unavailable")
# Preserve shared ORM/normal/team nodes; apply authored per-loop tint after the
# team modulation so the Blender preview uses the same visible palette.
nodes,links=surface.node_tree.nodes,surface.node_tree.links
bsdf=next(n for n in nodes if n.type=="BSDF_PRINCIPLED")
base_input=bsdf.inputs["Base Color"]
old=base_input.links[0].from_socket
links.remove(base_input.links[0])
tint=nodes.new("ShaderNodeVertexColor");tint.layer_name="Tint";tint.location=(-120,535)
mul=nodes.new("ShaderNodeMixRGB");mul.blend_type="MULTIPLY";mul.inputs[0].default_value=1;mul.location=(85,290)
links.new(old,mul.inputs[1]);links.new(tint.outputs["Color"],mul.inputs[2]);links.new(mul.outputs[0],base_input)


def collection(name):
    col=bpy.data.collections.new(name);scene.collection.children.link(col)
    return col


def mesh(col,rig,name,verts,faces,coords,colors,bone,smooth=True):
    data=bpy.data.meshes.new(name);data.from_pydata(verts,[],faces);data.update()
    obj=bpy.data.objects.new(name,data);col.objects.link(obj)
    data.materials.append(surface);data.uv_layers.new(name="Authored atlas UV")
    data.color_attributes.new(name="Tint",type="FLOAT_COLOR",domain="CORNER")
    tex=data.uv_layers["Authored atlas UV"];tint=data.color_attributes["Tint"]
    data.uv_layers.active=tex
    for polygon in data.polygons:
        p=polygon.index;polygon.use_smooth=smooth if isinstance(smooth,bool) else smooth[p]
        for j,k in enumerate(polygon.loop_indices):
            tex.data[k].uv=coords[p][j];tint.data[k].color=(*colors[p],1)
    bm=bmesh.new();bm.from_mesh(data);bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(data);bm.free()
    data.update()
    if isinstance(bone,str):
        group=obj.vertex_groups.new(name=bone);group.add(list(range(len(data.vertices))),1,"REPLACE")
    else:
        groups={}
        for i,v in enumerate(data.vertices):
            for key,weight in bone(v.co):
                if weight<=0:continue
                if key not in groups:groups[key]=obj.vertex_groups.new(name=key)
                groups[key].add([i],weight,"REPLACE")
    mod=obj.modifiers.new("Anatomical armature skin","ARMATURE");mod.object=rig;mod.use_deform_preserve_volume=False
    return obj


def loft(col,rig,name,rings,region,bone,color,sides=14,soft=True,fold=0):
    """Sculpted section profiles (z,cx,cy,rx,ry), real taper and curved silhouettes."""
    v=[];f=[];tex=[];colors=[]
    for k,(z,cx,cy,rx,ry) in enumerate(rings):
        for j in range(sides):
            a=math.tau*j/sides
            perturb=1+fold*math.sin(3*a+k*1.7)
            v.append((cx+rx*math.cos(a)*perturb,cy+ry*math.sin(a)*perturb,z))
    for k in range(len(rings)-1):
        for j in range(sides):
            q=(j+1)%sides
            a,b,d,e=k*sides+j,k*sides+q,(k+1)*sides+j,(k+1)*sides+q
            f.append((a,b,e,d))
            u0,u1=j/sides,(j+1)/sides;t0,t1=k/(len(rings)-1),(k+1)/(len(rings)-1)
            tex.append([uv(region,u0,t0),uv(region,u1,t0),uv(region,u1,t1),uv(region,u0,t1)])
            shade=.96+.04*math.sin(j*.8+k*.7)
            colors.append(tuple(x*shade for x in color))
    for k in (0,len(rings)-1):
        ring=tuple(k*sides+j for j in range(sides));f.append(ring)
        tex.append([uv(region,.5+.28*math.cos(j*math.tau/sides),.5+.28*math.sin(j*math.tau/sides)) for j in range(sides)])
        colors.append(color)
    return mesh(col,rig,name,v,f,tex,colors,bone,soft)


def segment(col,rig,name,path,radii,region,bone,color,sides=12,fold=.025,soft=True):
    """Tapered curved limb/handle profiles aligned to actual joint path."""
    v=[];f=[];tex=[];colors=[]
    path=[Vector(p) for p in path]
    for k,p in enumerate(path):
        axis=(path[min(k+1,len(path)-1)]-path[max(k-1,0)]).normalized()
        a=axis.cross(Vector((0,1,0)))
        if a.length<.05:a=axis.cross(Vector((1,0,0)))
        a.normalize();b=axis.cross(a).normalized()
        rx,ry=radii[k]
        for j in range(sides):
            angle=math.tau*j/sides
            q=1+fold*math.sin(3*angle+k*1.2)
            v.append(tuple(p+q*(a*rx*math.cos(angle)+b*ry*math.sin(angle))))
    for k in range(len(path)-1):
        for j in range(sides):
            q=(j+1)%sides
            f.append((k*sides+j,k*sides+q,(k+1)*sides+q,(k+1)*sides+j))
            t0,t1=k/(len(path)-1),(k+1)/(len(path)-1)
            tex.append([uv(region,j/sides,t0),uv(region,(j+1)/sides,t0),uv(region,(j+1)/sides,t1),uv(region,j/sides,t1)])
            colors.append(color)
    for k in (0,len(path)-1):
        f.append(tuple(k*sides+j for j in range(sides)))
        tex.append([uv(region,.5+.30*math.cos(j*math.tau/sides),.5+.30*math.sin(j*math.tau/sides)) for j in range(sides)])
        colors.append(color)
    return mesh(col,rig,name,v,f,tex,colors,bone,soft)


def poly_shell(col,rig,name,profiles,region,bone,color,angles,thickness=.012):
    """Curved closed armor/hood panel cut from asymmetric ring profiles.
    Actual thickness, bevelled shoulder/edge profiles, no flat block body."""
    n=len(angles);rows=len(profiles)
    v=[];f=[];tex=[];colors=[]
    for inner in (0,1):
        for z,cx,cy,rx,ry in profiles:
            for a in angles:
                v.append((cx+(rx-inner*thickness)*math.cos(a),cy+(ry-inner*thickness)*math.sin(a),z))
    stride=n*rows
    def add(face,color):
        f.append(face);coords=[]
        for i in face:
            q=i%stride;k,j=divmod(q,n)
            coords.append(uv(region,j/(n-1),k/(rows-1)))
        tex.append(coords);colors.append(color)
    for offset in (0,stride):
        for k in range(rows-1):
            for j in range(n-1):
                a=offset+k*n+j
                add((a,a+1,a+n+1,a+n),color if not offset else tuple(x*.72 for x in color))
    for k in (0,rows-1):
        for j in range(n-1):
            a=k*n+j;add((a,a+1,a+1+stride,a+stride),color)
    for j in (0,n-1):
        for k in range(rows-1):
            a=k*n+j;add((a,a+n,a+n+stride,a+stride),color)
    return mesh(col,rig,name,v,f,tex,colors,bone,True)


def plate(col,rig,name,outline,depth,region,bone,color,axis=1,bevel=.13):
    """Closed bevelled irregular planar panel with inset front and back faces."""
    n=len(outline)
    center=Vector(tuple(sum(p[i] for p in outline)/n for i in range(3)))
    v=[];f=[];tex=[];colors=[]
    for offset,scale in ((-depth*.5,1-bevel),(-depth*.36,1),(depth*.36,1),(depth*.5,1-bevel)):
        for p in outline:
            q=center+(Vector(p)-center)*scale;q[axis]+=offset;v.append(tuple(q))
    axes=[i for i in range(3) if i!=axis]
    lo=[min(p[i] for p in outline) for i in axes];hi=[max(p[i] for p in outline) for i in axes]
    def add(face,shade):
        f.append(face);tex.append([uv(region,.08+.84*(v[j][axes[0]]-lo[0])/max(.001,hi[0]-lo[0]),
                          .08+.84*(v[j][axes[1]]-lo[1])/max(.001,hi[1]-lo[1])) for j in face])
        colors.append(tuple(c*shade for c in color))
    for k in range(3):
        for j in range(n):
            q=(j+1)%n;add((k*n+j,k*n+q,(k+1)*n+q,(k+1)*n+j),.80 if k==1 else 1)
    add(tuple(range(n)),1);add(tuple(3*n+j for j in range(n)),.83)
    return mesh(col,rig,name,v,f,tex,colors,bone,False)


def make_rig(col,scale,bulk):
    d=bpy.data.armatures.new(col.name+" | anatomy")
    rig=bpy.data.objects.new(col.name+" | skeleton",d);col.objects.link(rig)
    rig.show_in_front=True;d.display_type="STICK"
    bpy.context.view_layer.objects.active=rig;rig.select_set(True);bpy.ops.object.mode_set(mode="EDIT")
    def bone(name,head,tail,parent=None):
        b=d.edit_bones.new(name);b.head=Vector(head)*scale;b.tail=Vector(tail)*scale
        if parent:b.parent=d.edit_bones[parent]
    bone("root",(0,0,0),(0,0,.24))
    bone("pelvis",(0,0,.92),(0,0,1.08),"root")
    bone("spine",(0,0,1.08),(0,0,1.32),"pelvis")
    bone("chest",(0,0,1.32),(0,0,1.50),"spine")
    bone("neck",(0,0,1.50),(0,0,1.61),"chest")
    bone("head",(0,0,1.61),(0,0,1.82),"neck")
    coords={}
    for side,sign in (("L",-1),("R",1)):
        sx=sign*(.258 if bulk else .225)
        elbow=(sign*(.355 if bulk else .31),-.025 if sign>0 else .018,1.235)
        wrist=(sign*(.386 if bulk else .34),-.105 if sign>0 else -.035,1.03)
        shoulder=(sx,0,1.47)
        hip=(sign*.118,0,.955);knee=(sign*.135,-.038,.515);ankle=(sign*.142,.012,.145)
        bone("clavicle."+side,(0,0,1.44),shoulder,"chest")
        bone("upper_arm."+side,shoulder,elbow,"clavicle."+side)
        bone("forearm."+side,elbow,wrist,"upper_arm."+side)
        bone("hand."+side,wrist,(wrist[0],wrist[1]-.02,wrist[2]-.115),"forearm."+side)
        bone("thigh."+side,hip,knee,"pelvis");bone("shin."+side,knee,ankle,"thigh."+side)
        bone("foot."+side,ankle,(ankle[0],-.15,.065),"shin."+side)
        coords[side]=(shoulder,elbow,wrist,hip,knee,ankle)
    bpy.ops.object.mode_set(mode="OBJECT");rig.select_set(False)
    return rig,coords


def blend_torso(z):
    w=min(1,max(0,(z-1.10)/.22))
    if z<1.10:return (("pelvis",1.),)
    return (("spine",1-w),("chest",w))


def person(name,scale,armored):
    col=collection(name);rig,coords=make_rig(col,1,armored)
    # Centered anatomical torso with real waist/small shoulders and gradual
    # volume transitions. Clothing is an independent skinned layer.
    cloth="team_cloth" if armored else "rag";cloth_tint=(.74,.81,.86) if armored else (.80,.74,.61)
    # Unequipped body uses its own closed contours and differs from clothing.
    # Layer ownership is explicit in the editable Blender object metadata.
    anatomy=set()
    def intrinsic(obj):
        obj["wear_slot"]="body";anatomy.add(obj.name);return obj

    skin=(.78,.65,.53) if not armored else (.71,.57,.45)
    intrinsic(loft(col,rig,"Anatomical torso",[
        (.84,0,.012,.114,.091),(.91,0,.019,.157,.102),(.99,0,.016,.166,.117),
        (1.095,0,.012,.144,.101),(1.20,0,.009,.155,.106),
        (1.32,0,-.004,.182 if armored else .166,.120),
        (1.430,0,.004,.191 if armored else .174,.092),(1.50,0,0,.109,.071),
        (1.535,0,0,.061,.065)],"skin",lambda v:blend_torso(v.z),skin,20,True,.022))

    def art_layer(slot, before):
        for obj in col.objects:
            if obj.type=="MESH" and obj.name not in before and obj.name not in anatomy:
                obj["wear_slot"]=slot

    original=set(col.objects.keys())
    body=[(.89,0,.012,.165,.118),(.99,0,.012,.188,.132),(1.095,0,0,.165,.123),
          (1.23,0,0,.185,.126),(1.36,0,-.008,.225 if armored else .194,.147),
          (1.455,0,0,.247 if armored else .214,.133),(1.50,0,.004,.187,.109),(1.535,0,0,.085,.081)]
    loft(col,rig,"Tailored padded coat | anatomical torso",body,cloth,lambda p:blend_torso(p.z),cloth_tint,18,True,.045)
    loft(col,rig,"Leather broad waist belt",[(1.038,0,0,.175,.132),(1.048,0,0,.183,.141),(1.112,0,0,.183,.141),(1.122,0,0,.174,.132)],"leather","pelvis",(.72,.61,.46),18)
    plate(col,rig,"Forged belt clasp",[(-.042,-.148,1.055),(.045,-.148,1.055),(.045,-.148,1.109),(-.042,-.148,1.109)],.021,"brass","pelvis",(.88,.81,.65))
    art_layer("torso",original)
    for s,sign in (("L",-1),("R",1)):
        shoulder,elbow,wrist,hip,knee,ankle=coords[s]
        original=set(col.objects.keys())
        # Gently bent layered limbs; actual shaped sections follow each bone.
        a,b,c=map(Vector,(shoulder,elbow,wrist))
        def elbow_weight(v):
            wa=(b-a).normalized();wb=(c-b).normalized()
            t=min(1.,max(0.,.5+(v-b).dot((wa+wb).normalized())/.145))
            w=t*t*(3-2*t)
            return (("upper_arm."+s,1-w),("forearm."+s,w))
        # One shoulder-to-wrist cloth seam with skinning across the elbow, not
        # two rigid cylinder ends exposing the arm at an articulation.
        segment(col,rig,"Folded fitted sleeve across elbow "+s,
                [a,a.lerp(b,.24),a.lerp(b,.63),b,b.lerp(c,.24),b.lerp(c,.69),c],
                [(.100,.101),(.109,.108),(.084,.082),(.076,.073),
                 (.077,.073),(.065,.061),(.050,.052)],cloth,elbow_weight,cloth_tint,16,.077)
        segment(col,rig,"Laced forearm wrap "+s,[b.lerp(c,.23),b.lerp(c,.47),b.lerp(c,.74),c],
                [(.078,.074),(.073,.072),(.064,.061),(.052,.053)],"leather","forearm."+s,(.71,.60,.44),12,.05)
        # Base arms and hands remain after sleeves, wraps or boots are removed.
        # Inner anatomy uses a scaled contour, never the outer garment itself.
        intrinsic(segment(col,rig,"Anatomical upper arm "+s,[a,a.lerp(b,.30),a.lerp(b,.65),b],
                  [(.071,.064),(.076,.070),(.059,.057),(.051,.055)],"skin","upper_arm."+s,skin,14,.025))
        intrinsic(segment(col,rig,"Anatomical forearm "+s,[b,b.lerp(c,.25),b.lerp(c,.64),c],
                  [(.049,.053),(.059,.057),(.045,.044),(.034,.036)],"skin","forearm."+s,skin,14,.025))
        art_layer("torso",original)
        original=set(col.objects.keys())
        # Hands are contoured palms with curled distinct fingers and thumb.
        x,y,z=wrist
        hand="skin"
        skin=(.78,.67,.51) if not armored else (.71,.61,.48)
        loft(col,rig,"Hand palm "+s,[(z-.105,x,y-.007,.049,.036),(z-.072,x,y-.01,.052,.040),(z-.023,x,y,.048,.041),(z,x,y,.035,.034)],hand,"hand."+s,skin,12)
        for j in range(4):
            fx=x+(j-1.5)*.021
            segment(col,rig,f"Curled finger {j+1} {s}",[(fx,y-.015,z-.074),(fx,y-.034,z-.111),(fx,y-.052,z-.102)],
                    [(.013,.012),(.011,.011),(.009,.009)],hand,"hand."+s,skin,7)
        segment(col,rig,"Thumb "+s,[(x-sign*.046,y-.002,z-.04),(x-sign*.056,y-.035,z-.063),(x-sign*.033,y-.047,z-.077)],
                [(.019,.016),(.016,.014),(.011,.011)],hand,"hand."+s,skin,8)
        for obj in col.objects:
            if obj.type=="MESH" and obj.name not in original:
                intrinsic(obj)
        h,k,l=map(Vector,(hip,knee,ankle))
        intrinsic(segment(col,rig,"Anatomical thigh "+s,[h,h.lerp(k,.23),h.lerp(k,.58),k],
                          [(.090,.088),(.094,.087),(.073,.070),(.056,.057)],
                          "skin","thigh."+s,skin,14,.025))
        intrinsic(segment(col,rig,"Anatomical calf "+s,[k,k.lerp(l,.28),k.lerp(l,.64),l],
                          [(.053,.054),(.068,.063),(.047,.046),(.032,.036)],
                          "skin","shin."+s,skin,14,.020))
        x=ankle[0]
        intrinsic(loft(col,rig,"Anatomical unshod foot "+s,[(.023,x,-.060,.047,.112),
             (.046,x,-.063,.059,.119),(.079,x,-.059,.052,.109),
             (.108,x,-.019,.044,.074),(.146,x,.003,.035,.041)],
             "skin","foot."+s,skin,16,True,.014))
        original=set(col.objects.keys())
        trousers="rag" if not armored else "black_iron"
        def knee_weight(v):
            axis=((k-h).normalized()+(l-k).normalized()).normalized()
            t=min(1.,max(0.,.5+(v-k).dot(axis)/.156))
            w=t*t*(3-2*t)
            return (("thigh."+s,1-w),("shin."+s,w))
        segment(col,rig,"Weathered stitched trousers "+s,
                [h+Vector((0,0,.065)),h,h.lerp(k,.25),h.lerp(k,.62),k,k.lerp(l,.27),k.lerp(l,.68),l],
                [(.113,.110),(.115,.111),(.118,.110),(.088,.087),(.075,.073),(.087,.081),
                 (.062,.060),(.048,.053)],trousers,knee_weight,(.69,.67,.59),16,.065)
        art_layer("legs",original)
        original=set(col.objects.keys())
        x=ankle[0]
        loft(col,rig,"Laced leather boot "+s,[(.016,x,-.053,.066,.132),(.037,x,-.056,.079,.139),
                (.085,x,-.051,.077,.132),(.128,x,-.029,.068,.096),(.21,x,.005,.060,.070),(.27,x,.005,.074,.072)],
                "leather","foot."+s,(.65,.55,.44),16,True)
        loft(col,rig,"Layered sole "+s,[(.008,x,-.054,.069,.134),(.025,x,-.057,.079,.141),(.04,x,-.057,.080,.139)],
                "black_iron","foot."+s,(.46,.43,.40),16,False)
        # Toe seam and ankle gaiter break up what was an uninterrupted tube.
        for z,y,width in ((.108,-.127,.067),(.135,-.103,.064),(.158,-.077,.059)):
            segment(col,rig,"Boot saddle stitch "+s,[ (x-width,y+.016,z), (x,y-.008,z+.007), (x+width,y+.016,z)],
                [(.004,.004),(.005,.005),(.004,.004)],"rag","foot."+s,(.53,.39,.27),6,.01)
        art_layer("boots",original)
        original=set(col.objects.keys())
        # Distinct shoulder/leg/forearm armor panels vs cloth and straps.
        if armored:
            # Nested anatomical pauldron shell, thick bevelled edges.
            sx=shoulder[0]
            profiles=[(1.38,sx,0,.112,.127),(1.445,sx,0,.150,.145),(1.51,sx,0,.145,.136),(1.555,sx,0,.087,.09)]
            angles=[-math.pi*.92+j*math.pi*1.84/14 for j in range(15)]
            poly_shell(col,rig,"Layered shoulder pauldron "+s,profiles,"steel","upper_arm."+s,(.80,.85,.86),angles,.021)
            loft(col,rig,"Hammered ridged pauldron crown "+s,[(1.509,sx,.012,.123,.115),
                 (1.542,sx,.012,.112,.103),(1.575,sx*1.03,.024,.067,.067),
                 (1.605,sx*1.10,.030,.023,.039),(1.613,sx*1.13,.027,.009,.014)],
                 "black_iron","upper_arm."+s,(.74,.82,.86),12,False)
            # Raised asymmetric side-breaks keep the shoulder recognisable
            # from RTS elevation. Steel bevel and painted brass are separate.
            face=[(sx-sign*.095,-.119,1.465),(sx+sign*.068,-.141,1.477),
                (sx+sign*.165,-.095,1.540),(sx+sign*.085,-.110,1.553),
                (sx-sign*.046,-.131,1.518)]
            plate(col,rig,"Bevelled hammer shoulder outer break "+s,face,.026,"steel",
                  "upper_arm."+s,(.86,.89,.92),1,.13)
            segment(col,rig,"Honed iron shoulder edge "+s,
                 [face[0],face[1],face[2]],[(.013,.009),(.014,.010),(.009,.007)],
                 "steel","upper_arm."+s,(.91,.94,.96),7,.025)
            for i,t in enumerate((.20,.46,.72)):
                sx2=sx+sign*(-.047+.123*t)
                z=1.453+.054*t
                segment(col,rig,"Peened brass shoulder rivet "+s+str(i),
                    [(sx2,-.132,z),(sx2,-.145,z+.001)],
                    [(.015,.014),(.010,.010)],"brass","upper_arm."+s,(.83,.69,.47),8,.02)
            profiles=[(1.315,sx*1.12,-.005,.098,.110),(1.36,sx*1.10,-.005,.132,.132),(1.405,sx*1.06,0,.133,.132)]
            poly_shell(col,rig,"Overlapping shoulder lames "+s,profiles,"black_iron","upper_arm."+s,(.70,.78,.80),angles,.013)
            # High upward-facing faction textile and hammered brass bind an
            # otherwise neutral shoulder mass, as in the actual 084240 frame.
            poly_shell(col,rig,"Pauldron leather-backed faction edge "+s,
                [(1.394,sx,0,.143,.14),(1.412,sx,0,.153,.149),(1.422,sx,0,.151,.146)],
                "team_cloth","upper_arm."+s,(.82,.88,.95),angles,.012)
            poly_shell(col,rig,"Pauldron brass lip "+s,
                [(1.445,sx,0,.153,.148),(1.454,sx,0,.155,.150),(1.465,sx,0,.150,.146)],
                "brass","upper_arm."+s,(.91,.73,.47),angles,.008)
            # Forearm and knee plate follow the narrowed limbs, not boxes.
            gx=(elbow[0]+wrist[0])*.5
            plate(col,rig,"Forearm vambrace "+s,[(gx-.047,-.095,1.20),(gx+.049,-.095,1.20),
                  (wrist[0]+.049,-.16,1.055),(wrist[0]-.043,-.16,1.055)],.027,"steel","forearm."+s,(.76,.81,.83),1,.10)
            art_layer("torso",original)
            original=set(col.objects.keys())
            kx=knee[0]
            plate(col,rig,"Rounded knee cop "+s,[(kx,-.121,.605),(kx+.075,-.104,.55),(kx+.067,-.126,.493),
                  (kx,-.147,.447),(kx-.067,-.126,.493),(kx-.075,-.104,.55)],.036,"steel","shin."+s,(.79,.83,.85))
            plate(col,rig,"Tapered shin defence "+s,[(kx-.046,-.105,.46),(kx+.046,-.105,.46),(x+.043,-.073,.245),(x-.043,-.073,.245)],
                  .026,"black_iron","shin."+s,(.73,.79,.80))
        else:
            # Cloth calf ties, strap band and knee cloth patch.
            for z in (.29,.37):
                x2=x+(knee[0]-x)*(z-.145)/(.515-.145)
                loft(col,rig,"Weathered gaiter tie "+s+str(z),[(z-.016,x2,0,.067,.067),(z+.016,x2,0,.069,.069)],
                     "rag","shin."+s,(.89,.81,.62),12)
            plate(col,rig,"Stitched knee patch "+s,[(knee[0]-.056,-.103,.56),(knee[0]+.052,-.103,.55),
                (knee[0]+.050,-.12,.47),(knee[0]-.043,-.12,.47)],.012,"leather","shin."+s,(.79,.64,.48))
        art_layer("legs",original)
        original=set(col.objects.keys())
        # Pouch attached to belt, visibly curved, separate flap.
        px=sign*.174
        loft(col,rig,"Hip satchel "+s,[(.94,px,.05,.058,.053),(.965,px,.05,.072,.062),(1.085,px,.05,.070,.062),(1.125,px,.043,.058,.050)],
             "leather","pelvis",(.82,.67,.49),12,True,.05)
        plate(col,rig,"Pouch folded flap "+s,[(px-.065,-.015,1.106),(px+.063,-.015,1.106),(px+.054,-.032,1.051),
              (px,-.048,1.027),(px-.054,-.032,1.051)],.016,"leather","pelvis",(.82,.70,.54))
        art_layer("torso",original)
    original=set(col.objects.keys())
    # Front/back body layers.
    if armored:
        profiles=[(1.12,0,-.012,.179,.149),(1.25,0,-.009,.210,.155),(1.38,0,-.011,.252,.183),
                  (1.47,0,0,.237,.148),(1.50,0,0,.183,.111)]
        front=[-math.pi+.10+j*(math.pi-.20)/16 for j in range(17)]
        back=[.10+j*(math.pi-.20)/16 for j in range(17)]
        poly_shell(col,rig,"Rounded fitted breastplate",profiles,"steel","chest",(.79,.83,.87),front,.023)
        poly_shell(col,rig,"Fitted backplate",profiles,"black_iron","chest",(.75,.79,.83),back,.021)
        for z,r in ((1.15,.185),(1.22,.195)):
            poly_shell(col,rig,"Articulated abdominal lame "+str(z),[(z-.055,0,-.014,r,.15),(z,0,-.013,r+.012,.154)],
                       "black_iron","spine",(.71,.78,.82),front,.017)
        # Geometric pale contrast border, small iron crest rather than noisy decoration.
        plate(col,rig,"Forged breastplate center ridge",[(0,-.201,1.45),(.034,-.198,1.37),(0,-.202,1.20),(-.034,-.198,1.37)],
              .025,"steel","chest",(.87,.90,.92))
        for sign in (-1,1):
            segment(col,rig,"Shoulder chest edge",[(-.02*sign,-.127,1.50),(.101*sign,-.158,1.493),(.20*sign,-.133,1.44)],
                    [(.014,.014),(.014,.014),(.012,.012)],"brass","chest",(.79,.73,.60),7)
        # Dark blue tabard carries actual faction mask; hangs over hips.
        plate(col,rig,"Split front tabard",[(-.115,-.154,1.08),(.114,-.154,1.08),(.105,-.145,.84),
             (.015,-.15,.81),(0,-.16,.90),(-.014,-.15,.81),(-.106,-.145,.84)],.028,"team_cloth","pelvis",(.74,.82,.88),1,.035)
    else:
        front=[-math.pi+.08+j*(math.pi-.16)/14 for j in range(15)]
        poly_shell(col,rig,"Weathered sleeveless leather jerkin",[(1.08,0,-.008,.178,.140),(1.26,0,-.012,.189,.149),
            (1.40,0,-.013,.210,.150),(1.47,0,0,.203,.127)],"leather","chest",(.83,.71,.55),front,.016)
        # Coarse cloth wraps around throat and hips, crossing worn belt harness.
        segment(col,rig,"Coarse mantle chest wrap",[(-.18,-.045,1.42),(-.10,-.145,1.39),(.08,-.153,1.37),(.19,-.035,1.45)],
            [(.044,.045),(.049,.044),(.045,.044),(.038,.037)],"rag","chest",(.80,.75,.62),12)
        for sign in (-1,1):
            points=[(sign*.175,-.082,1.47),(sign*.085,-.157,1.31),(-sign*.01,-.157,1.18),(-sign*.13,-.127,1.10)]
            segment(col,rig,"Diagonal stitched harness "+str(sign),points,[(.026,.018)]*4,"leather","chest",(.62,.49,.35),8,.02)
        plate(col,rig,"Ragged asymmetrical overskirt",[(-.16,-.138,1.07),(.16,-.138,1.07),(.15,-.13,.91),
              (.07,-.147,.77),(0,-.15,.86),(-.09,-.145,.79),(-.155,-.12,.91)],.023,"rag","pelvis",(.73,.65,.51),1,.035)
        plate(col,rig,"Small blue faction shoulder cloth",[(-.205,-.05,1.47),(-.10,-.12,1.45),(-.105,-.133,1.35),(-.195,-.11,1.39)],
              .019,"team_cloth","chest",(.70,.77,.79))
    if armored:
        # Broad bifurcated cloth, readable from the high trailing RTS view.
        poly_shell(col,rig,"Roadwarden coarse split surcoat",
            [(1.11,0,.012,.156,.143),(1.29,0,.006,.178,.157),(1.44,0,.008,.219,.160)],
            "team_cloth","chest",(.72,.80,.91),
            [.15+i*(math.pi-.30)/12 for i in range(13)],.012)
        for side in (-1,1):
            segment(col,rig,"Surcoat split brass stitching",
                [(side*.155,.104,1.43),(side*.119,.147,1.33),(side*.103,.146,1.19)],
                [(.007,.009),(.007,.009),(.005,.007)],"brass","chest",(.79,.66,.42),7,.03)
    else:
        # Material contrast and unequal tabs instead of mirrored noisy trim.
        poly_shell(col,rig,"Faded blue salvage mantle",
            [(1.366,0,.011,.217,.138),(1.405,0,.020,.239,.151),(1.48,0,.014,.177,.125)],
            "team_cloth","chest",(.82,.83,.76),
            [-.03+i*(math.pi+.12)/16 for i in range(17)],.014)
        plate(col,rig,"Salvager skewed trailing cloth",[(-.17,.142,1.39),(.15,.128,1.40),
              (.123,.175,1.16),(.049,.189,1.135),(.011,.183,1.207),(-.145,.147,1.16)],.016,
              "rag","chest",(.71,.61,.43),1,.07)
    art_layer("torso",original)
    original=set(col.objects.keys())
    # Head: neck + human cheek/jaw volume, subtle nose ridge and coherent
    # face features (not oversized eyeballs). Scalp/hood/helmet are distinct.
    loft(col,rig,"Neck collar anatomy",[(1.475,0,0,.069,.071),(1.53,0,-.004,.065,.067),(1.61,0,-.008,.070,.076)],
         "skin","neck",(.80,.71,.60),16)
    head=[(1.572,0,-.021,.053,.064),(1.599,0,-.024,.076,.081),
          (1.631,0,-.021,.091,.087),(1.666,0,-.016,.103,.096),
          (1.696,0,-.011,.101,.096),(1.728,0,.002,.107,.099),
          (1.757,0,.010,.105,.102),(1.787,0,.017,.099,.098),
          (1.818,0,.015,.082,.080),(1.843,0,.013,.043,.046),(1.851,0,.010,.014,.015)]
    loft(col,rig,"Sculpted neck jaw cheek skull",head,"skin","head",(.88,.80,.69),22,True,.018)
    # Actual modeled nose facets merge into the face volume.
    plate(col,rig,"Anatomical nose",[(-.019,-.108,1.71),(.020,-.108,1.71),(.023,-.134,1.665),
          (0,-.143,1.650),(-.025,-.134,1.665)],.026,"skin","head",(.90,.77,.65),1,.10)
    for sign in (-1,1):
        sx=sign*.043
        ear=[(sign*.096,.003,1.711),(sign*.112,.019,1.709),(sign*.124,.016,1.684),
             (sign*.123,.014,1.659),(sign*.105,.005,1.642),(sign*.098,-.006,1.664)]
        plate(col,rig,"Folded anatomical ear "+str(sign),ear,.016,"skin","head",(.74,.59,.48),1,.16)
        # Narrow recessed surroundings, brow and eyes; no white spherical eyes.
        plate(col,rig,"Narrow eye shadow "+str(sign),[(sx-.021,-.109,1.712),(sx+.021,-.109,1.715),
            (sx+.018,-.111,1.699),(sx-.018,-.111,1.699)],.008,"rag","head",(.32,.29,.26),1,.10)
        plate(col,rig,"Warm iris glint "+str(sign),
            [(sx-.005,-.117,1.712),(sx+.005,-.118,1.713),(sx+.006,-.119,1.703),(sx-.004,-.117,1.702)],
            .006,"leather","head",(.75,.68,.51),1,.13)
        plate(col,rig,"Skin brow "+str(sign),[(sx-.028,-.105,1.731),(sx+.025,-.105,1.732),
            (sx+.022,-.110,1.717),(sx-.022,-.110,1.717)],.009,"skin","head",(.67,.53,.42))
    plate(col,rig,"Closed mouth seam",[(-.027,-.116,1.627),(.027,-.116,1.627),(.021,-.118,1.618),(-.021,-.118,1.618)],
          .006,"skin","head",(.42,.27,.25))
    for obj in col.objects:
        if obj.type=="MESH" and obj.name not in original:
            intrinsic(obj)
    original=set(col.objects.keys())
    if armored:
        # Rounded helmet bowl, open face with nose guard and cheek guards.
        loft(col,rig,"Riveted forged helmet crown",[(1.721,0,.014,.127,.123),(1.748,0,.015,.137,.134),
             (1.798,0,.018,.137,.134),(1.850,0,.018,.114,.117),(1.895,0,.018,.072,.075),(1.924,0,.015,.022,.028)],
             "steel","head",(.80,.84,.88),20,True)
        rear=[-.07+j*(math.pi+.14)/16 for j in range(17)]
        poly_shell(col,rig,"Helmet rear and side skirt",[(1.59,0,.012,.120,.119),(1.65,0,.015,.133,.128),
             (1.744,0,.013,.137,.134)],"black_iron","head",(.70,.77,.80),rear,.018)
        for sign in (-1,1):
            plate(col,rig,"Curved helmet cheek guard "+str(sign),[(sign*.112,-.067,1.75),(sign*.069,-.101,1.746),
                (sign*.064,-.127,1.611),(sign*.119,-.078,1.597),(sign*.138,-.036,1.67)],
                  .021,"steel","head",(.77,.82,.85))
        plate(col,rig,"Forged helmet nose guard",[(-.022,-.122,1.79),(.021,-.122,1.79),(.018,-.149,1.660),
              (0,-.156,1.643),(-.019,-.149,1.660)],.023,"black_iron","head",(.85,.89,.92))
        plate(col,rig,"Brow iron rim",[(-.115,-.101,1.755),(-.045,-.129,1.756),(.045,-.129,1.756),(.115,-.101,1.755),
              (.107,-.11,1.735),(.037,-.141,1.735),(-.037,-.141,1.735),(-.107,-.11,1.735)],.014,"steel","head",(.83,.88,.90))
    else:
        # Draped hood leaves only face exposed, with real asymmetric rim.
        rear=[-.23+j*(math.pi+.46)/20 for j in range(21)]
        poly_shell(col,rig,"Deep rag hood drape",[(1.49,0,.020,.15,.13),(1.59,0,.017,.137,.122),
             (1.70,0,.011,.122,.115),(1.79,0,.017,.120,.111),(1.86,0,.035,.075,.080),(1.875,0,.045,.022,.036)],
             "rag","head",(.70,.65,.52),rear,.014)
        loft(col,rig,"Hood crown and tailored peak",[(1.765,0,.014,.113,.113),(1.801,0,.024,.126,.116),
             (1.855,0,.036,.087,.087),(1.895,0,.047,.025,.038),(1.903,0,.047,.01,.015)],"rag","head",(.77,.71,.58),18,True,.07)
        for sign in (-1,1):
            segment(col,rig,"Hood folded edge "+str(sign),[(sign*.119,-.018,1.55),(sign*.117,-.061,1.65),
                (sign*.087,-.092,1.766),(sign*.038,-.100,1.81)],[(.021,.016),(.020,.016),(.018,.014),(.015,.012)],
                "rag","head",(.82,.76,.63),9,.06)
        # Scarf below chin for a practical dusty labourer.
        segment(col,rig,"Dust scarf fold",[(-.10,-.04,1.58),(-.045,-.105,1.57),(.045,-.11,1.565),(.10,-.04,1.58)],
                [(.035,.035),(.034,.026),(.034,.026),(.035,.035)],"rag","neck",(.76,.67,.52),12)
    art_layer("headwear",original)
    # Large directional wear brushwork is per-loop Tint in the original shared
    # hand-painted, mip-safe atlas; roughness/normal/masks remain true to material.
    for obj in col.objects:
        if obj.type!="MESH" or obj.get("wear_slot")=="body":continue
        height=[v.co.z for v in obj.data.vertices];low=min(height);span=max(height)-low
        layer=obj.data.color_attributes["Tint"]
        for loop in obj.data.loops:
            vertex=obj.data.vertices[loop.vertex_index].co
            u=max(0.,min(1.,(vertex.z-low)/max(.001,span)))
            broad=.78+.22*u
            # Soft broad wear across folds; not screen-space or baked sun.
            broad*=.96+.04*math.sin(11*vertex.x+4*vertex.z)
            rgba=layer.data[loop.index].color;rgba[:3]=[v*broad for v in rgba[:3]]
            layer.data[loop.index].color=rgba
    # Existing gameplay inventory: only a pickaxe or wood axe. Both attached
    # to the right hand bone, no fake weapon/shield affordance.
    before_tools={obj.name for obj in col.objects}
    wrist=coords["R"][2];x,y,z=wrist
    grip=Vector((x,y-.025,z-.065))
    low=grip+Vector((.030,.028,-.66 if armored else -.48))
    top=grip+Vector((.017,-.08,.58 if armored else .43))
    segment(col,rig,"Carried seasoned tool handle",[low,low.lerp(top,.22),grip,low.lerp(top,.82),top],
            [(.024,.022),(.028,.026),(.029,.026),(.025,.022),(.023,.021)],"timber","hand.R",(.91,.83,.68),12,.03)
    tx,ty,tz=top
    if armored:
        # Curved pick head with pointed ends, forged thick central eye.
        outline=[(tx-.34,ty,tz-.055),(tx-.205,ty,tz+.105),(tx-.08,ty,tz+.125),
                 (tx+.10,ty,tz+.105),(tx+.29,ty,tz+.035),(tx+.35,ty,tz-.055),
                 (tx+.16,ty,tz+.035),(tx+.04,ty,tz+.045),(tx-.075,ty,tz+.055),(tx-.21,ty,tz+.015)]
        plate(col,rig,"Forged pickaxe head",outline,.052,"steel","hand.R",(.83,.87,.90),1,.035)
    else:
        outline=[(tx-.085,ty,tz+.065),(tx+.060,ty,tz+.075),(tx+.205,ty,tz+.105),
                 (tx+.237,ty,tz+.018),(tx+.198,ty,tz-.146),(tx+.10,ty,tz-.085),(tx-.085,ty,tz-.038)]
        plate(col,rig,"Forged wood axe broad blade",outline,.052,"steel","hand.R",(.83,.87,.90),1,.035)
        plate(col,rig,"Honed axe cutting edge",[(tx+.203,ty-.030,tz+.096),(tx+.237,ty-.030,tz+.018),
             (tx+.198,ty-.030,tz-.145),(tx+.176,ty-.030,tz-.132),(tx+.208,ty-.030,tz+.012)],
             .012,"steel","hand.R",(.96,.97,.99),1,.025)
    loft(col,rig,"Tool eye socket",[(tz-.055,tx,ty,.041,.039),(tz+.065,tx,ty,.044,.040)],
         "black_iron","hand.R",(.71,.76,.78),12)
    for obj in col.objects:
        if obj.name not in before_tools:obj["equipped_tool"]="pickaxe" if armored else "axe"
    # Scale the complete original geometry and skeleton consistently. Local
    # vertices and bone rest lengths remain in metres; object transform is identity.
    if scale != 1:
        for obj in col.objects:
            if obj.type=="MESH":
                for v in obj.data.vertices:v.co*=scale
                obj.data.update()
        bpy.context.view_layer.objects.active=rig;rig.select_set(True);bpy.ops.object.mode_set(mode="EDIT")
        for b in rig.data.edit_bones:b.head*=scale;b.tail*=scale
        bpy.ops.object.mode_set(mode="OBJECT");rig.select_set(False)
    return col,rig


road,road_rig=person("roadwarden_rigged",1.045,True)
worker,worker_rig=person("salvager_rigged",.975,False)


def walk_action(rig,armored):
    """Author a complete cyclic IK walk in place, with actual stance contact.
    Forward is Blender -Y (engine +Z), no root translation. Foot target speed
    during stance gives nominal clip speed; runtime scales playback separately.
    """
    rig.animation_data_create()
    action=bpy.data.actions.new(rig.name+" | stance-contact walk")
    action.use_fake_user=True
    rig.animation_data.action=action
    bones=rig.data.bones;pose=rig.pose.bones
    scale=bones["thigh.L"].length/math.sqrt(.017**2+.038**2+.44**2)
    stance=.60;half_stride=.34*scale
    scene.render.fps=32
    rest_sole_z=.008*scale
    heel_y=.064*scale
    toe_y=-.191*scale
    heel=Vector((0,heel_y,rest_sole_z))
    toe=Vector((0,toe_y,rest_sole_z))

    def orient(name,head,tail):
        b=pose[name]
        old=b.matrix.copy()
        q=(b.tail-b.head).normalized().rotation_difference((tail-head).normalized())
        m=q.to_matrix().to_4x4()@old;m.translation=head
        b.matrix=m
        bpy.context.view_layer.update()

    def smooth(x):return x*x*(3-2*x)

    def stride_target(t,rest):
        if t<=stance:
            travel=(-1+2*t/stance)*half_stride
            if t<.138:
                angle=-.23*(1-smooth(t/.138));pivot=heel
            elif t>.448:
                angle=.31*smooth((t-.448)/(stance-.448));pivot=toe
            else:
                angle=0.;pivot=heel
            lift=0.
        else:
            x=(t-stance)/(1-stance)
            # Poses remain velocity-continuous at contact. Cubic Hermite
            # preserves the stance y tangent at release and touchdown.
            v=2*half_stride*(1-stance)/stance
            travel=half_stride*(1-2*smooth(x))+v*(2*x**3-3*x*x+x)
            angle=.31-.54*smooth(x)
            pivot=toe if angle>=0. else heel
            lift=.105*scale*(math.sin(math.pi*x)**1.15)
        q=Quaternion((1,0,0),angle)
        # Work in model space; rotating about a heel/toe point must not
        # introduce compensating skating at that planted contact point.
        contact=Vector((rest.x,pivot.y,pivot.z))
        translation=contact-q@(contact-rest)+Vector((0,travel,lift))
        return translation,q,contact,travel,lift

    min_clearance=math.inf
    stance_drift=0.
    foot_pitch=[]
    body_lateral=[]
    nominal=2*half_stride/stance
    for frame in range(1,34):
        phase=(frame-1)/32
        scene.frame_set(frame)
        for b in pose:
            b.rotation_mode="QUATERNION";b.matrix_basis=Matrix.Identity(4)
        bpy.context.view_layer.update()
        targets={}
        dz=-.040*scale
        side_shift=-.020*scale*math.sin(math.tau*phase)
        pelvis_yaw=.055*math.cos(math.tau*phase)
        pelvis=pose["pelvis"]
        spin=Quaternion((0,0,1),pelvis_yaw) @ Quaternion((0,1,0),-.023*math.sin(math.tau*phase))
        m=spin.to_matrix().to_4x4() @ pelvis.matrix
        m.translation=pelvis.head+Vector((side_shift,0,0))
        pelvis.matrix=m
        bpy.context.view_layer.update()
        for side,offset in (("L",0),("R",.5)):
            t=(phase+offset)%1
            rest=bones["foot."+side].head_local.copy()
            targets[side]=stride_target(t,rest)
            ankle=targets[side][0]
            hip=pose["thigh."+side].head.copy()
            length=bones["thigh."+side].length+bones["shin."+side].length-.010*scale
            horizontal=math.hypot(ankle.x-hip.x,ankle.y-hip.y)
            max_height=ankle.z+math.sqrt(max(0,length*length-horizontal*horizontal))
            dz=min(dz,max_height-hip.z)
        dz-=.007*scale*(1-math.cos(4*math.pi*phase))
        m=pelvis.matrix.copy();m.translation.z+=dz;pelvis.matrix=m
        bpy.context.view_layer.update()
        body_lateral.append(pelvis.head.x)
        for side,offset in (("L",0),("R",.5)):
            hip=pose["thigh."+side].head.copy();ankle,q,pivot,travel,lift=targets[side]
            delta=ankle-hip;distance=delta.length;axis=delta.normalized()
            l1=bones["thigh."+side].length;l2=bones["shin."+side].length
            a=(l1*l1-l2*l2+distance*distance)/(2*distance)
            bend=Vector((0,-1,0));bend=(bend-axis*bend.dot(axis)).normalized()
            knee=hip+axis*a+bend*math.sqrt(max(0,l1*l1-a*a))
            orient("thigh."+side,hip,knee)
            orient("shin."+side,pose["shin."+side].head.copy(),ankle)
            foot=pose["foot."+side]
            m=q.to_matrix().to_4x4()@bones["foot."+side].matrix_local;m.translation=ankle
            foot.matrix=m
            bpy.context.view_layer.update()
            t=(phase+offset)%1
            foot_pitch.append(q.to_euler().x)
            pivot_local=bones["foot."+side].matrix_local.inverted()@pivot
            measured=foot.matrix@pivot_local
            expected=pivot+Vector((0,travel,lift))
            err=(measured-expected).length
            if (foot.head-ankle).length>2e-5 or err>2e-5:
                raise RuntimeError("IK foot contact mismatch")
            if t<=stance:
                stance_drift=max(stance_drift,err)
                min_clearance=min(min_clearance,measured.z)
            # Contralateral follow-through: most arm travel comes from the
            # shoulder, the elbow leads slightly late, and the loaded hand is
            # not a copy of the free hand.
            counter=math.cos(math.tau*(t-.055))
            effort=(.135 if armored else .18) if side=="R" else .28
            for name,val in (("upper_arm",effort*counter),
                             ("forearm",.10+.10*math.cos(math.tau*(t-.16)))):
                bone=pose[name+"."+side]
                bone.rotation_quaternion=Quaternion((1,0,0),val)
        # Shoulder girdle rotates against the pelvis; the neck recovers more
        # gently, so the head does not follow a rigid metronomic swing.
        chest=pose["chest"]
        local_vertical=bones["chest"].matrix_local.to_3x3().inverted()@Vector((0,0,1))
        chest.rotation_quaternion=Quaternion(local_vertical,-.12*math.cos(math.tau*(phase-.035)))
        pose["neck"].rotation_quaternion=Quaternion((0,1,0),.043*math.cos(math.tau*(phase-.070)))
        for b in pose:
            b.keyframe_insert("location",frame=frame);b.keyframe_insert("rotation_quaternion",frame=frame)
    rig.animation_data.action=None
    for b in pose:b.matrix_basis=Matrix.Identity(4)
    scene.frame_set(1);bpy.context.view_layer.update()
    print(rig.name,"stance_max_error_m",stance_drift,"stance_min_pivot_z_m",min_clearance,
          "nominal_m_s",nominal,"pitch_deg",[round(math.degrees(x),2) for x in (min(foot_pitch),max(foot_pitch))],
          "pelvis_sway_mm",round((max(body_lateral)-min(body_lateral))*1000,1),flush=True)
    return action

road_walk=walk_action(road_rig,True);worker_walk=walk_action(worker_rig,False)


def engine(v):return (v.x,v.z,-v.y)


def export(col,rig,walk):
    layers={slot:bytearray() for slot in ("body","torso","legs","boots","headwear","tool")}
    lo=[math.inf]*3;hi=[-math.inf]*3;tris=0
    bones=rig.data.bones
    ordered=list(bones)
    ids={b.name:i for i,b in enumerate(ordered)}
    for i,b in enumerate(ordered):
        if b.parent and ids[b.parent.name]>=i:raise RuntimeError("non-parent-first skeleton")
    for obj in col.objects:
        if obj.type!="MESH":continue
        m=obj.data;m.calc_loop_triangles()
        slot="tool" if obj.get("equipped_tool") else obj.get("wear_slot")
        if slot not in layers:raise RuntimeError(f"{obj.name}: no authored actor layer")
        skin=layers[slot]
        tex=m.uv_layers["Authored atlas UV"];tint=m.color_attributes["Tint"]
        matrix=obj.matrix_world.to_3x3().inverted().transposed()
        for v in m.vertices:
            weights=[g.weight for g in v.groups if obj.vertex_groups[g.group].name in bones]
            if not weights or len(weights)>4 or abs(sum(weights)-1)>.0001:
                raise RuntimeError(f"{obj.name}: invalid skin influences")
        for tri in m.loop_triangles:
            tris+=1
            if tri.area<=1e-12:raise RuntimeError(f"{obj.name}: degenerate triangle {tri.area}")
            for k in tri.loops:
                p=engine(obj.matrix_world@m.vertices[m.loops[k].vertex_index].co)
                n=engine((matrix@m.corner_normals[k].vector).normalized())
                rgb=tuple(tint.data[k].color[:3]);t=tuple(tex.data[k].uv)
                row=(*p,*rgb,*n,*t)
                if not all(math.isfinite(x) for x in row) or any(x<0 or x>1 for x in t+rgb) or abs(math.hypot(*n)-1)>.001:
                    raise RuntimeError(f"{obj.name}: invalid native vertex")
                for i in range(3):lo[i]=min(lo[i],p[i]);hi[i]=max(hi[i],p[i])
                vertex=m.vertices[m.loops[k].vertex_index]
                influences=sorted(((ids[obj.vertex_groups[g.group].name],g.weight) for g in vertex.groups),
                                  key=lambda item:item[0])
                total=sum(weight for _,weight in influences)
                joints=[i for i,_ in influences];weights=[w/total for _,w in influences]
                joints += [0]*(4-len(joints));weights += [0.]*(4-len(weights))
                skin.extend(struct.pack("<11f4I4f",*row,*joints,*weights))
    # Body and equipped item have the same skeleton, in model coordinates.
    # Presentation can show/hide the separate ECS renderable based on real
    # inventory. No duplicate static runtime mesh is exported.
    tool_name="roadwarden_pickaxe" if col.name=="roadwarden_rigged" else "salvager_axe"
    role=col.name.removesuffix("_rigged")
    names={"body":col.name,"tool":tool_name,**{slot:f"{role}_{slot}" for slot in ("torso","legs","boots","headwear")}}
    for slot,payload in layers.items():
        filename=names[slot]
        if not payload or len(payload)%76:raise RuntimeError("invalid skinned mesh vertex count")
        (ROOT/f"{filename}.skmesh").write_bytes(struct.pack("<4sIIII",b"VSKM",1,len(payload)//76,0,len(bones))+payload)
        print(filename,"skinned triangles",len(payload)//(76*3),flush=True)
    # Convert Blender mesh-local joint matrices to engine coordinates. Both
    # bind and animated global matrices are conjugated by the same orthonormal
    # basis transform; palette = animated global * inverse bind.
    basis=Matrix(((1,0,0,0),(0,0,1,0),(0,-1,0,0),(0,0,0,1)))
    inv_basis=basis.inverted()
    bind=[b.matrix_local.inverted() for b in ordered]
    def mat_bytes(m):
        values=[float(m[r][c]) for r in range(3) for c in range(4)]
        if not all(math.isfinite(x) for x in values):raise RuntimeError("non-finite rig matrix")
        return struct.pack("<12f",*values)
    rig_data=bytearray(struct.pack("<2I",len(bones),2))
    for i,b in enumerate(ordered):
        parent=ids[b.parent.name] if b.parent else 0xffffffff
        rig_data.extend(struct.pack("<I",parent))
        rig_data.extend(mat_bytes(basis@bind[i]@inv_basis))
    # Clip 0 stationary bind pose; clip 1 authored cyclic walk at 32 Hz
    # (frame 33 repeats frame 1, so only 32 samples are serialized).
    rig_data.extend(struct.pack("<If",1,32.))
    for b in ordered:rig_data.extend(mat_bytes(Matrix.Identity(4)))
    # Measure actual skinned vertices over every sampled palette. Linear
    # palette interpolation cannot exceed per-vertex endpoint extrema.
    vertices=[]
    for obj in col.objects:
        if obj.type!="MESH":continue
        tool=bool(obj.get("equipped_tool"))
        for v in obj.data.vertices:
            influences=[(ids[obj.vertex_groups[g.group].name],g.weight) for g in v.groups]
            vertices.append((Vector(engine(v.co)),influences,int(tool)))
    bounds=[[[math.inf]*3,[-math.inf]*3] for _ in range(2)]
    def bound(palette):
        for v,weights,tool in vertices:
            p=Vector((0,0,0))
            for joint,w in weights:p+=(palette[joint]@v)*w
            lo,hi=bounds[tool]
            for i in range(3):lo[i]=min(lo[i],p[i]);hi[i]=max(hi[i],p[i])
    bound([Matrix.Identity(4) for _ in ordered])
    rig.animation_data.action=walk
    rig_data.extend(struct.pack("<If",32,32.))
    for frame in range(1,33):
        scene.frame_set(frame)
        bpy.context.view_layer.update()
        palette=[]
        for i,b in enumerate(ordered):
            matrix=basis@rig.pose.bones[b.name].matrix@bind[i]@inv_basis
            palette.append(matrix);rig_data.extend(mat_bytes(matrix))
        bound(palette)
    print(col.name,"animated body bounds",bounds[0],"animated tool bounds",bounds[1],flush=True)
    rig.animation_data.action=None
    for b in rig.pose.bones:
        b.matrix_basis=Matrix.Identity(4)
    scene.frame_set(1);bpy.context.view_layer.update()
    (ROOT/f"{col.name}.rig").write_bytes(rig_data)
    print(col.name,tris,"triangles","bounds",lo,hi,"bones",len(bones),"rig bytes",len(rig_data),flush=True)


export(road,road_rig,road_walk);export(worker,worker_rig,worker_walk)
preview=bpy.data.scenes.new("QA | articulated people")
bpy.context.window.scene=preview
preview.unit_settings.system="METRIC"
for col,x in ((road,-.83),(worker,.83)):
    obj=bpy.data.objects.new(col.name+" review",None);obj.instance_type="COLLECTION";obj.instance_collection=col
    obj.location=(x,0,0);preview.collection.objects.link(obj)
plane=bpy.data.meshes.new("QA ground")
plane.from_pydata([(-15,-15,-.014),(15,-15,-.014),(15,15,-.014),(-15,15,-.014)],[],[(0,1,2,3)])
obj=bpy.data.objects.new("QA ground",plane);preview.collection.objects.link(obj)
mat=bpy.data.materials.new("QA earth floor");mat.diffuse_color=(.105,.092,.073,1);obj.data.materials.append(mat)
def light(name,loc,energy,size,color):
    data=bpy.data.lights.new(name,"AREA");data.energy=energy;data.shape="DISK";data.size=size;data.color=color
    obj=bpy.data.objects.new(name,data);preview.collection.objects.link(obj)
    obj.location=loc;obj.rotation_euler=(Vector((0,0,1))-obj.location).to_track_quat("-Z","Y").to_euler()
light("Cool diffuse skylight",(-2,-4,5),440,3,(.76,.88,1))
light("Warm broken sunlight",(4,1,5),400,3,(1,.85,.67))
preview.world=bpy.data.worlds.new("QA bright overcast");preview.world.use_nodes=True
preview.world.node_tree.nodes["Background"].inputs[0].default_value=(.24,.25,.27,1)
preview.world.node_tree.nodes["Background"].inputs[1].default_value=.55
camera=bpy.data.cameras.new("Orthographic close review");camera.type="ORTHO";camera.ortho_scale=3.45
obj=bpy.data.objects.new("Orthographic close review",camera);preview.collection.objects.link(obj)
obj.location=(.55,-6,3.55)
obj.rotation_euler=(Vector((0,0,1.03))-obj.location).to_track_quat("-Z","Y").to_euler()
preview.camera=obj
preview.render.engine="CYCLES";preview.cycles.samples=12;preview.cycles.use_denoising=True
preview.render.resolution_x=960;preview.render.resolution_y=720;preview.render.resolution_percentage=100
preview.render.threads_mode="FIXED";preview.render.threads=2;preview.view_settings.view_transform="AgX"
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/"people.blend"))
if os.environ.get("VEIN_PEOPLE_PREVIEW"):
    preview.render.filepath=os.environ["VEIN_PEOPLE_PREVIEW"];bpy.ops.render.render(write_still=True)
    road_rig.animation_data.action=road_walk;worker_rig.animation_data.action=worker_walk
    preview.frame_set(9);bpy.context.view_layer.update()
    preview.render.filepath=str(Path(os.environ["VEIN_PEOPLE_PREVIEW"]).with_stem("vein-people-walk"))
    bpy.ops.render.render(write_still=True)
    preview.frame_set(17);bpy.context.view_layer.update()
    preview.render.filepath=str(Path(os.environ["VEIN_PEOPLE_PREVIEW"]).with_stem("vein-people-walk2"))
    bpy.ops.render.render(write_still=True)
