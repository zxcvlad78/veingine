"""Original Veinbash back-carried resource bundles, editable Blender source.

Run Blender --background --threads 2 --python-exit-code 1 --python cargo_author.py.
No rendered output, no GPU use, no modification to existing people/rig/material
assets. Exports distinct bind-space geometry for each authored human rig. Coordinate space: metres, Blender +Y
back, +Z up; engine -Z back, +Y up. A load represents the cargo resource type,
not its exact count; inventory remains authoritative.
"""
from pathlib import Path
import math
import struct
import sys
import bpy
import bmesh
from mathutils import Matrix, Vector

ROOT=Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT))
from skeleton_v2 import layout_from_armature, rig_read, skin_header
REGIONS=("masonry","basalt","limestone","timber","steel","brass","team_cloth","leather",
         "black_iron","slate","skin","banner","copper","rag","door","ash_stone")
STRIDE,BORDER,TILE,SIZE=128,4,120,512
ROW=struct.Struct('<11f4I4f')
UV='Authored atlas UV';TINT='Tint'


def atlas(region,u,v):
    i=REGIONS.index(region)
    return ((i%4*STRIDE+BORDER+.5+min(1,max(0,u))*(TILE-1))/SIZE,
            (i//4*STRIDE+BORDER+.5+min(1,max(0,v))*(TILE-1))/SIZE)


bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene
scene.name='Veinbash | resource cargo'
scene.unit_settings.system='METRIC'
with bpy.data.libraries.load(str(ROOT/'sources/veinbash.blend'),link=False) as (src,dst):
    dst.materials=['Veinbash | painted surface atlas']
surface=dst.materials[0]
if not surface:raise RuntimeError('missing painted PBR atlas')
profiles=("roadwarden","salvager")
with bpy.data.libraries.load(str(ROOT/'people.blend'),link=False) as (src,dst):
    dst.collections=[name+"_rigged" for name in profiles]
rigs={profile:next(obj.data for obj in col.objects if obj.type=="ARMATURE")
      for profile,col in zip(profiles,dst.collections)}
layouts={profile:layout_from_armature(armature) for profile,armature in rigs.items()}
for profile,layout in layouts.items():
    if rig_read((ROOT/(profile+"_rigged.rig")).read_bytes())[0]!=layout:
        raise RuntimeError("cargo authoring bind layout differs: "+profile)
source=rigs["roadwarden"]
if not all("chest" in a.bones for a in rigs.values()):
    raise RuntimeError("authored cargo socket absent")
rig=bpy.data.objects.new('Bind rig reference',source);scene.collection.objects.link(rig)
rig.hide_render=True;rig.hide_set(True)
# Vertex-colour multiplier in editable preview, identical to runtime Tint.
nodes,links=surface.node_tree.nodes,surface.node_tree.links
bsdf=next(n for n in nodes if n.type=='BSDF_PRINCIPLED')
base=bsdf.inputs['Base Color'];old=base.links[0].from_socket
links.remove(base.links[0]);tint=nodes.new('ShaderNodeVertexColor');tint.layer_name=TINT
mul=nodes.new('ShaderNodeMixRGB');mul.blend_type='MULTIPLY';mul.inputs[0].default_value=1
links.new(old,mul.inputs[1]);links.new(tint.outputs['Color'],mul.inputs[2]);links.new(mul.outputs[0],base)


def collection(name):
    c=bpy.data.collections.new(name);scene.collection.children.link(c);return c


def loft(col,name,rings,region,tint,smooth=False,grain_axis=False):
    """Closed tapered rings, continuous side UVs and radial cap UVs."""
    n=len(rings[0]);rows=len(rings)
    if n<3 or rows<2 or any(len(r)!=n for r in rings):raise RuntimeError('bad cargo profile')
    verts=[tuple(p) for ring in rings for p in ring];faces=[];tex=[];colors=[];soft=[]
    for k in range(rows-1):
        for j in range(n):
            q=(j+1)%n;faces.append((k*n+j,k*n+q,(k+1)*n+q,(k+1)*n+j))
            # Grain runs along longitudinal axes; large strips avoid noise at RTS scale.
            u0,u1=j/n,(j+1)/n;v0,v1=k/(rows-1),(k+1)/(rows-1)
            if grain_axis:u0=.045+.21*u0;u1=.045+.21*u1
            tex.append([atlas(region,u0,v0),atlas(region,u1,v0),atlas(region,u1,v1),atlas(region,u0,v1)])
            shade=.96+.04*math.sin(1.7*j+.8*k)
            colors.append(tuple(c*shade for c in tint));soft.append(smooth)
    for k in (0,rows-1):
        ids=list(range(n));ids.reverse() if k==0 else None
        faces.append(tuple(k*n+j for j in ids));tex.append([atlas(region,.5+.28*math.cos(j*math.tau/n),.5+.28*math.sin(j*math.tau/n)) for j in ids])
        colors.append(tuple(c*.89 for c in tint));soft.append(False)
    data=bpy.data.meshes.new(name);data.from_pydata(verts,[],faces);data.update()
    ob=bpy.data.objects.new(name,data);col.objects.link(ob);data.materials.append(surface)
    data.uv_layers.new(name=UV);data.color_attributes.new(name=TINT,domain='CORNER',type='FLOAT_COLOR')
    for p in data.polygons:
        p.use_smooth=soft[p.index]
        for j,k in enumerate(p.loop_indices):
            data.uv_layers[UV].data[k].uv=tex[p.index][j]
            data.color_attributes[TINT].data[k].color=(*colors[p.index],1.)
    bm=bmesh.new();bm.from_mesh(data)
    if any(not e.is_manifold for e in bm.edges):raise RuntimeError('cargo solid is not manifold '+name)
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(data);bm.free();data.update()
    group=ob.vertex_groups.new(name='chest');group.add(list(range(len(data.vertices))),1.,'REPLACE')
    mod=ob.modifiers.new('Rigid chest harness influence','ARMATURE');mod.object=rig
    ob['material_region']=region
    return ob


def axial(col,name,a,b,profiles,region,tint,sides=8,fold=0.,rectangular=False):
    a,b=Vector(a),Vector(b);axis=(b-a).normalized()
    u=axis.cross(Vector((0,1,0)))
    if u.length<.05:u=axis.cross(Vector((1,0,0)))
    u.normalize();v=axis.cross(u).normalized()
    rings=[]
    for k,(t,rx,ry) in enumerate(profiles):
        center=a.lerp(b,t)
        if rectangular:
            # Bevelled rectangle rather than a hard primitive box.
            outline=[(-rx*.72,-ry),(rx*.72,-ry),(rx,-ry*.72),(rx,ry*.72),
                     (rx*.72,ry),(-rx*.72,ry),(-rx,ry*.72),(-rx,-ry*.72)]
        else:
            outline=[(rx*math.cos(j*math.tau/sides)*(1+fold*math.sin(j*2.7+k*1.1)),
                      ry*math.sin(j*math.tau/sides)*(1+fold*math.sin(j*2.7+k*1.1))) for j in range(sides)]
        rings.append([center+u*x+v*y for x,y in outline])
    return loft(col,name,rings,region,tint,not rectangular,region in ('timber','door'))


def boxbar(col,name,a,b,w,d,region,color):
    return axial(col,name,a,b,[(0,w*.42,d*.42),(.05,w*.5,d*.5),(.96,w*.5,d*.5),(1,w*.42,d*.42)],region,color,rectangular=True)


def log(col,name,a,b,w,d,tint):
    # Irregular taper and chamfered sawn end; enough fine facets to retain bark outline.
    return axial(col,name,a,b,[(0,w*.88,d*.88),(.055,w,d),(.48,w*.96,d*.99),(.95,w*.89,d*.92),(1,w*.78,d*.81)],'timber',tint,8,.055)


def wrap_ring(col,name,center,axis,rx,ry,width,region='leather',color=(.54,.46,.34)):
    # Physical strap loop around a cargo bundle; flattened faceted band, no coplanar faces.
    c=Vector(center);axis=Vector(axis).normalized();u=axis.cross(Vector((0,1,0)))
    if u.length<.05:u=axis.cross(Vector((1,0,0)))
    u.normalize();v=axis.cross(u).normalized();n=10
    # A true closed annular solid, made of a thin series of connected strap segments.
    path=[c+u*rx*math.cos(j*math.tau/n)+v*ry*math.sin(j*math.tau/n) for j in range(n)]
    rings=[]
    for j,p in enumerate(path):
        radial=(u*math.cos(j*math.tau/n)+v*math.sin(j*math.tau/n)).normalized()
        rings.append([p+axis*width*a+radial*.009*b for a,b in ((-.5,-.5),(.5,-.5),(.5,.5),(-.5,.5))])
    # Construct contiguous loop with cyclic closure, distinct UV seam; use small
    # overlap at strap buckle rather than intersecting coincident end caps.
    verts=[tuple(p) for ring in rings for p in ring];faces=[]
    for i in range(n):
        for j in range(4):faces.append((i*4+j,i*4+(j+1)%4,((i+1)%n)*4+(j+1)%4,((i+1)%n)*4+j))
    data=bpy.data.meshes.new(name);data.from_pydata(verts,[],faces);data.update()
    ob=bpy.data.objects.new(name,data);col.objects.link(ob);data.materials.append(surface)
    data.uv_layers.new(name=UV);data.color_attributes.new(name=TINT,domain='CORNER',type='FLOAT_COLOR')
    for p in data.polygons:
        for k,li in enumerate(p.loop_indices):
            u0=(p.index//4)/n;u1=(p.index//4+1)/n
            data.uv_layers[UV].data[li].uv=atlas(region,(u0,u0,u1,u1)[k],(0,1,1,0)[k]);data.color_attributes[TINT].data[li].color=(*color,1)
    bm=bmesh.new();bm.from_mesh(data)
    if any(not e.is_manifold for e in bm.edges):raise RuntimeError('bad closed tie')
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(data);bm.free();data.update()
    g=ob.vertex_groups.new(name='chest');g.add(list(range(len(data.vertices))),1.,'REPLACE')
    mod=ob.modifiers.new('Bind to chest','ARMATURE');mod.object=rig;ob['material_region']=region
    return ob


def sack(col,name,x,y,z,rx,ry,h,cloth):
    # Bulging coarse canvas with wrinkled shoulders tapering into an upturned opening.
    rings=[];n=12
    for k,(t,scale) in enumerate(((0,.53),(.08,.84),(.28,1.),(.64,.94),(.85,.70),(.95,.50),(1,.57))):
        ring=[]
        for j in range(n):
            angle=j*math.tau/n;fold=1+.075*math.sin(3*angle+k*.8)+.035*math.cos(5*angle-k)
            ring.append((x+rx*scale*math.cos(angle)*fold,y+ry*scale*math.sin(angle)*fold,z+h*t))
        rings.append(ring)
    loft(col,name,rings,'rag',cloth,True)
    wrap_ring(col,name+' gathered tie',(x,y,z+h*.90),(0,0,1),rx*.62,ry*.63,.037,'leather',(.66,.53,.35))


def rock(col,name,x,y,z,rx,ry,h,region,color):
    rings=[];n=6
    for k,(level,s) in enumerate(((0,.57),(.14,.92),(.72,1.),(1,.51))):
        rings.append([(x+rx*s*math.cos(j*math.tau/n+.1*k)*(1+.12*math.sin(j*2.4+k)),
                       y+ry*s*math.sin(j*math.tau/n+.1*k)*(1+.11*math.cos(j*1.1+k)),z+h*level) for j in range(n)])
    return loft(col,name,rings,region,color)


def harness(col):
    # Small worn frame against the upper back, with rounded ends. A load stays
    # attached to the chest throughout the walk, and the hands keep their tool.
    for x in (-.122,.122):
        boxbar(col,'Ash frame rail',(x,.200,1.04),(x,.217,1.52),.052,.065,'timber',(.57,.48,.35))
    for z in (1.105,1.46):
        boxbar(col,'Back frame crossbar',(-.18,.215,z),(.18,.215,z),.052,.037,'timber',(.64,.53,.40))
    # Chest-straps follow the back then over upper chest. Leather frame ends
    # enter the existing torso silhouette deliberately instead of floating.
    for sign in (-1,1):
        x=sign*.142
        path=[(x,.215,1.12),(x,.221,1.43),(x,.142,1.515),(x,-.018,1.535),(x,-.168,1.47),(sign*.102,-.186,1.22),(sign*.105,-.145,1.10)]
        # Cross-section calculation, no planted collision or gameplay effect.
        rings=[]
        for i,p in enumerate(map(Vector,path)):
            prev=Vector(path[max(0,i-1)]);nxt=Vector(path[min(len(path)-1,i+1)])
            a=(nxt-prev).normalized();u=Vector((1,0,0));v=a.cross(u).normalized()
            rings.append([p+u*s*.023+v*t*.014 for s,t in ((-1,-1),(1,-1),(1,1),(-1,1))])
        loft(col,'Shoulder strap '+str(sign),rings,'leather',(.54,.44,.32))


def make_timber():
    c=collection('cargo_timber');harness(c)
    a=Vector((-.38,.300,1.16));b=Vector((.37,.300,1.52));axis=(b-a).normalized()
    perp=axis.cross(Vector((0,1,0))).normalized()
    for i,(offset,depth,r,tint) in enumerate(((-.076,0,.068,(.72,.60,.44)),(.070,0,.069,(.87,.74,.56)),(0,.110,.065,(.63,.53,.42)))):
        d=perp*offset+Vector((0,depth,0));log(c,'Sawn log '+str(i),a+d,b+d,r,r*.9,tint)
    for t in (.26,.73):wrap_ring(c,'Hide lashing',a.lerp(b,t)+Vector((0,.046,0)),axis,.170,.128,.045)
    return c


def make_plank():
    c=collection('cargo_plank');harness(c)
    a=Vector((-.35,.277,1.14));b=Vector((.32,.277,1.53));axis=(b-a).normalized();perp=axis.cross(Vector((0,1,0))).normalized()
    for i,(off,depth) in enumerate(((-.067,0),(.067,0),(-.067,.075),(.067,.075))):
        sh=perp*off+Vector((0,depth,0));boxbar(c,'Bevelled sawn board '+str(i),a+sh,b+sh,.142,.062,'timber',(.97-.055*i,.82-.04*i,.60-.03*i))
    for t in (.25,.74):wrap_ring(c,'Plank binding',a.lerp(b,t)+Vector((0,.038,0)),axis,.155,.087,.043)
    return c


def make_iron():
    c=collection('cargo_iron');harness(c)
    sack(c,'Rust-stained ore sack',0,.320,1.04,.202,.120,.425,(.70,.57,.45))
    for i,(x,y,z,h) in enumerate(((-.066,.329,1.445,.090),(.055,.327,1.44,.119),(.006,.383,1.44,.066))):
        rock(c,'Iron-oxide nodule '+str(i),x,y,z,.060,.047,h,'basalt',(.86,.43,.27))
    return c


def make_stone():
    c=collection('cargo_stone');harness(c)
    for sign in (-1,1):
        x=sign*.095;z=1.095 if sign>0 else 1.047
        sack(c,'Small mason sack '+str(sign),x,.310,z,.119,.118,.328,(.82,.78,.64))
        rock(c,'Pale cut stone '+str(sign),x,.319,z+.306,.073,.065,.132 if sign>0 else .109,'limestone',(.89,.86,.75))
    return c


def make_ingot():
    c=collection('cargo_iron_ingot');harness(c)
    # A short stack on a strapped wooden cradle; heavy forged bars have wider
    # base and bevelled top. Cool edge tint, visible metal tile & roughness.
    boxbar(c,'Cradle shelf',(-.22,.313,1.05),(.22,.313,1.05),.23,.050,'timber',(.63,.53,.42))
    for i,z in enumerate((1.11,1.225,1.34)):
        lo=-.195+(i%2)*.018;hi=.195+(i%2)*.018
        boxbar(c,'Cast metal ingot '+str(i),(lo,.325,z),(hi,.325,z),.105,.145,'steel',(.82-.03*i,.87-.025*i,.92-.02*i))
        # Distinct darker casting ridge, readable from distance.
        boxbar(c,'Iron casting seam '+str(i),(lo+.037,.402,z),(hi-.037,.402,z),.034,.021,'black_iron',(.69,.73,.77))
    for x in (-.122,.122):wrap_ring(c,'Ingot stack restraint',(x,.322,1.23),(1,0,0),.224,.100,.039)
    return c


def engine(v):return (v.x,v.z,-v.y)


def export(c,profile):
    target=rigs[profile]
    chest=list(target.bones).index(target.bones["chest"])
    place=(Matrix.Identity(4) if target==source else
           target.bones["chest"].matrix_local @ source.bones["chest"].matrix_local.inverted())
    normal=place.to_3x3().inverted().transposed()
    unique=bytearray();indices=[];lookup={};raw=[]
    for obj in c.objects:
        m=obj.data;m.calc_loop_triangles();region=REGIONS.index(obj['material_region'])
        for tri in m.loop_triangles:
            if tri.area<=1e-10:raise RuntimeError('degenerate cargo source '+obj.name)
            for k in tri.loops:
                vertex=m.vertices[m.loops[k].vertex_index];p=engine(place@vertex.co)
                n=engine((normal@m.corner_normals[k].vector).normalized());rgb=tuple(m.color_attributes[TINT].data[k].color[:3]);uv=tuple(m.uv_layers[UV].data[k].uv)
                vals=(*p,*rgb,*n,*uv)
                if not all(math.isfinite(x) for x in vals) or abs(math.hypot(*n)-1)>.001:raise RuntimeError('invalid native cargo vertex')
                if any(not 0<=x<=1 for x in (*rgb,*uv)) or int(uv[0]*4)+int(uv[1]*4)*4!=region:raise RuntimeError('wrong cargo material tile')
                record=ROW.pack(*vals,chest,0,0,0,1.,0.,0.,0.);raw.append(record)
                index=lookup.get(record)
                if index is None:index=len(unique)//ROW.size;lookup[record]=index;unique.extend(record)
                indices.append(index)
    if b''.join(unique[i*ROW.size:(i+1)*ROW.size] for i in indices)!=b''.join(raw):raise RuntimeError('indexing changed attributes')
    name=f"{profile}_{c.name}.skmesh"
    (ROOT/name).write_bytes(skin_header(layouts[profile],len(unique)//ROW.size,len(indices))+unique+
                            struct.pack(f"<{len(indices)}I",*indices))
    print(c.name, len(indices)//3,'triangles',len(unique)//ROW.size,'vertices',len(unique)+len(indices)*4,'bytes',flush=True)


for collection in (make_timber(),make_iron(),make_stone(),make_plank(),make_ingot()):
    for profile in profiles:export(collection,profile)
# Stage the authored alternatives separately for convenient Blender review.
# Native exports transform the source design into the actual target bind space.
preview=bpy.data.scenes.new('QA | cargo alternatives')
bpy.context.window.scene=preview
for i,name in enumerate(('cargo_timber','cargo_iron','cargo_stone','cargo_plank','cargo_iron_ingot')):
    ob=bpy.data.objects.new(name+' review',None);ob.instance_type='COLLECTION';ob.instance_collection=bpy.data.collections[name]
    ob.location=(1.34*(i-2),0,0);preview.collection.objects.link(ob)
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'cargo.blend'))
