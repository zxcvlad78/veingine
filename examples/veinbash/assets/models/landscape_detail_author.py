"""Original Veinbash dense meadow and fractured rock formations.
Run Blender --background --threads 2 --python-exit-code 1 --python landscape_detail_author.py.
Uses existing authored PBR atlases; only new assets, no existing world/model edits.
Blender metre-space +Z up; engine +Y up, -Z forward. No render or GPU work.
"""
from pathlib import Path
import math
import random
import struct
import bpy
import bmesh
from mathutils import Vector

ROOT=Path(__file__).resolve().parent
UV='Authored atlas UV';TINT='Tint';ROW=struct.Struct('<11f')
REGIONS={'basalt':1,'limestone':2,'black_iron':8,'slate':9,'copper':12,'ash_stone':15}
bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene;scene.unit_settings.system='METRIC';scene.name='Veinbash | dense meadow and natural rock'
with bpy.data.libraries.load(str(ROOT/'resource_sites.blend'),link=False) as (src,dst):
    dst.materials=['Veinbash | resource surface PBR']
stone_material=dst.materials[0]
with bpy.data.libraries.load(str(ROOT/'forest.blend'),link=False) as (src,dst):
    dst.materials=['Veinbash | forest cutout surface']
grass_material=dst.materials[0]
if not stone_material or not grass_material:raise RuntimeError('Missing authored PBR material')


def atlas(region,u,v,grass=False):
    if grass:dim=2;tile=496;border=8;stride=512;size=1024;i=3
    else:dim=4;tile=120;border=4;stride=128;size=512;i=REGIONS[region]
    return ((i%dim*stride+border+.5+min(1,max(0,u))*(tile-1))/size,
            (i//dim*stride+border+.5+min(1,max(0,v))*(tile-1))/size)


def collection(name):
    c=bpy.data.collections.new(name);scene.collection.children.link(c);return c


def mesh(col,name,v,f,tex,tint,material,closed=True,soft=False):
    d=bpy.data.meshes.new(name);d.from_pydata(v,[],f);d.update()
    ob=bpy.data.objects.new(name,d);col.objects.link(ob);d.materials.append(material)
    d.uv_layers.new(name=UV);d.color_attributes.new(name=TINT,domain='CORNER',type='FLOAT_COLOR')
    for p in d.polygons:
        p.use_smooth=soft
        for i,k in enumerate(p.loop_indices):
            d.uv_layers[UV].data[k].uv=tex[p.index][i]
            d.color_attributes[TINT].data[k].color=(*tint[p.index],1.)
    if closed:
        bm=bmesh.new();bm.from_mesh(d)
        if any(not e.is_manifold for e in bm.edges):raise RuntimeError('nonmanifold rock '+name)
        bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(d);bm.free();d.update()
    return ob


def dense_grass():
    c=collection('forest_grass_dense');rng=random.Random(28649)
    v=[];f=[];tex=[];tint=[]
    # Seven unequal clustered roots scattered in a broad, irregular patch.
    # Fourteen bent crossed botanical cards, 2 quads each = 56 triangles,
    # same geometry budget as the previous small tuft. Larger ground cover
    # and crossed fanning give dense roots and tips from a high RTS camera.
    centers=[(0,.01),(-.28,-.05),(.25,-.12),(.02,.31),(-.25,.25),(.26,.26),(.02,-.30)]
    for j,(x,y) in enumerate(centers):
        heading=rng.uniform(0,math.tau)
        for k in range(2):
            a=heading+k*math.pi*.54;axis=Vector((math.cos(a),math.sin(a),0));side=Vector((-axis.y,axis.x,0))
            origin=Vector((x+rng.uniform(-.028,.028),y+rng.uniform(-.028,.028),-.018))
            height=rng.uniform(.22,.37);width=rng.uniform(.36,.49)
            lean=rng.uniform(.09,.18)
            start=len(v)
            for t,spread in ((0,.84),(.5,1.),(1,.88)):
                p=origin+axis*(lean*t**1.5)+Vector((0,0,height*t-.035*t*t))
                v.extend((p-side*width*spread*.5,p+side*width*spread*.5))
            shade=rng.uniform(.88,1.)
            for i,(lo,hi) in enumerate(((0,.5),(.5,1))):
                f.append((start+2*i,start+2*i+1,start+2*i+3,start+2*i+2))
                tex.append([atlas('',0,lo,True),atlas('',1,lo,True),atlas('',1,hi,True),atlas('',0,hi,True)])
                # Green with readable brighter tips, no baked directional light.
                q=shade*(.91+.09*i)
                tint.append((q*.89,q,q*.85))
    mesh(c,'Clustered crossed meadow blades',v,f,tex,tint,grass_material,False,True)
    return c


def rock(col,name,center,extent,angle,seed,kind='ash',ore=False):
    """Author asymmetric tilted rock strata: broad broken planes, split cap,
    bevel/chipped transition rings, lower dark base. Actual convex closed rock
    solids, clusters composed from individually editable weathered slabs."""
    rng=random.Random(seed);cx,cy,cz=center;rx,ry,h=extent;n=8
    theta=[angle+math.tau*j/n+rng.uniform(-.11,.11) for j in range(n)]
    outline=[rng.uniform(.83,1.08) for j in range(n)]
    slope_x=rng.uniform(-.18,.24);slope_y=rng.uniform(-.15,.22)
    # Five levels with short edge bevel bands framing broad readable weathered faces.
    rings=((.80,0),(.98,.11),(1.,.53),(.81,.82),(.61,.97))
    v=[];f=[];tex=[];tint=[]
    for k,(scale,z) in enumerate(rings):
        for j,t in enumerate(theta):
            x=rx*scale*math.cos(t)*outline[j]+rx*slope_x*z
            y=ry*scale*math.sin(t)*outline[j]+ry*slope_y*z
            lift=h*z*(1+rng.uniform(-.09,.09)) if k else 0
            # Broad strata share their side plan; small irregular chipped corners.
            v.append(Vector((cx+x,cy+y,cz+lift)))
    top=len(v);v.append(Vector((cx+rx*(slope_x-.11),cy+ry*(slope_y+.09),cz+h)))
    mineral_faces=[]
    def add(face,region,color):
        f.append(face);tint.append(color)
        a,b,d=[v[i] for i in face[:3]];normal=(b-a).cross(d-a).normalized()
        axis=max(range(3),key=lambda j:abs(normal[j]));p,q=((1,2),(0,2),(0,1))[axis]
        # Broad texture projection across each slab, not repeating a full tile
        # over every tiny triangle. Material tile margins always protected.
        scales=(rx,ry,h*.64);base=(cx,cy,cz+h*.5)
        tex.append([atlas(region,.5+.36*(v[i][p]-base[p])/scales[p],.5+.36*(v[i][q]-base[q])/scales[q]) for i in face])
    region='limestone' if kind=='pale' else 'basalt' if kind=='ore' else 'ash_stone'
    top_region='limestone' if kind=='pale' else 'slate' if kind=='ore' else 'ash_stone'
    add(tuple(reversed(range(n))),'basalt',(.53,.51,.47))
    for k in range(len(rings)-1):
        for j in range(n):
            a=k*n+j;b=k*n+(j+1)%n;d=(k+1)*n+j;e=(k+1)*n+(j+1)%n
            # Broad strata/edge-band distinction; no checkerboard facet palette.
            bright=(.69,.84,.91,.98)[k]*rng.uniform(.91,1.)
            colr=(bright,bright*.97,bright*.88 if kind!='ore' else bright*.96)
            tile='basalt' if k==0 else top_region if k==3 else region
            add((a,b,e),tile,colr);add((a,e,d),tile,tuple(x*.975 for x in colr))
            if ore and k in (1,2) and j in (0,2,5):mineral_faces.append((a,b,e))
    for j in range(n):
        face=(4*n+j,4*n+(j+1)%n,top);add(face,top_region,(.98,.96,.90))
        if ore and j in (1,4,6):mineral_faces.append(face)
    mesh(col,name,v,f,tex,tint,stone_material)
    # Broken rusty mineral veins sit on actual host surfaces, not floating gems.
    if mineral_faces:
        vp=[];fp=[];uvp=[];tp=[]
        for i,face in enumerate(mineral_faces):
            a,b,d=[v[j] for j in face];normal=(b-a).cross(d-a).normalized()
            center=(a+b+d)/3
            # Two opposing side normals could be inverted before bmesh recalcs;
            # orient toward exterior from slab centre to ensure visible patch.
            if normal.dot(center-Vector((cx,cy,cz+h*.45)))<0:normal=-normal
            # Mineral patch follows the inclined host plane, with jagged offset.
            pts=[a.lerp(b,.25).lerp(d,.12),a.lerp(b,.65).lerp(d,.09),b.lerp(d,.42).lerp(a,.16),
                 d.lerp(b,.17).lerp(a,.15),a.lerp(d,.53).lerp(b,.10)]
            start=len(vp);vp.extend(p+normal*(.006 if k<4 else .005) for p in pts);fp.append(tuple(range(start,start+len(pts))))
            uvp.append([atlas('copper',.30+.24*math.cos(j*math.tau/len(pts)),.55+.24*math.sin(j*math.tau/len(pts))) for j in range(len(pts))]);tp.append((.70,.47,.29))
        mesh(col,name+' | embedded oxidized veins',vp,fp,uvp,tp,stone_material,False)


def deposits():
    ore=collection('deposit_ore_outcrop')
    # Asymmetric tall central seam, lower neighboring exposed vein and rubble.
    rock(ore,'Layered central iron vein',(-.10,.02,-.075),(.48,.43,.98),.22,301,'ore',True)
    rock(ore,'Broken ore shoulder',(.24,.17,-.045),(.32,.33,.62),.55,311,'ore',True)
    rock(ore,'Host slab',(-.27,-.23,-.025),(.30,.26,.38),-.61,321,'ash')
    rock(ore,'Spalled rusty chip',(.41,-.26,-.01),(.17,.13,.20),.31,331,'ore',True)
    stone=collection('deposit_stone_outcrop')
    rock(stone,'Pale fractured stone mass',(-.14,.02,-.08),(.44,.45,.86),.18,401,'pale')
    rock(stone,'Split broad stone shoulder',(.24,.10,-.04),(.37,.33,.58),.56,411,'pale')
    rock(stone,'Weathered cleavage fragment',(-.24,-.26,-.025),(.24,.26,.30),-.65,421,'ash')
    rock(stone,'Chipped quarried fragment',(.41,-.18,-.01),(.17,.16,.18),.33,431,'pale')
    return ore,stone


def ridge():
    c=collection('rock_ridge')
    # Large lateral natural rock formation with tall dominant irregular buttress,
    # broad inclined planar surfaces and an eroded foot. Lower substrate is
    # buried 0.25m so moderate ground slopes do not expose a flat base.
    rock(c,'Main fractured buttress',(-.36,.10,-.25),(1.40,1.30,3.04),.26,511,'ash')
    rock(c,'Companion split rock shoulder',(.79,.24,-.22),(1.06,1.12,2.14),.62,521,'pale')
    rock(c,'Dark lateral slab',(-.90,-.55,-.18),(1.01,.81,1.45),-.32,531,'ash')
    rock(c,'Eroded foot slab',(.41,-.72,-.20),(1.05,.72,.96),.54,541,'pale')
    rock(c,'Fractured scree toe',(-1.11,.74,-.08),(.53,.54,.48),.17,551,'pale')
    rock(c,'Rubble toe',(.98,-.79,-.08),(.55,.41,.38),-.41,561,'ash')
    return c


def engine(v):return (v.x,v.z,-v.y)


def export(c):
    unique=bytearray();indices=[];lookup={};raw=[];lo=[math.inf]*3;hi=[-math.inf]*3;radius=0.
    grass=c.name.startswith('forest_grass')
    for o in c.objects:
        data=o.data;data.calc_loop_triangles()
        for t in data.loop_triangles:
            if t.area<1e-10:raise RuntimeError('degenerate landscape source '+o.name)
            for k in t.loops:
                p=engine(data.vertices[data.loops[k].vertex_index].co);n=engine(data.corner_normals[k].vector.normalized())
                rgb=tuple(data.color_attributes[TINT].data[k].color[:3]);uv=tuple(data.uv_layers[UV].data[k].uv)
                row=(*p,*rgb,*n,*uv)
                if not all(math.isfinite(x) for x in row) or any(not 0<=x<=1 for x in (*rgb,*uv)) or abs(math.hypot(*n)-1)>.001:raise RuntimeError('invalid native vertex '+o.name)
                dim=2 if grass else 4;tile=int(uv[0]*dim)+int(uv[1]*dim)*dim
                if tile not in ({3} if grass else set(REGIONS.values())):raise RuntimeError('bad UV region')
                lo=[min(lo[i],p[i]) for i in range(3)];hi=[max(hi[i],p[i]) for i in range(3)];radius=max(radius,math.hypot(p[0],p[2]))
                record=ROW.pack(*row);raw.append(record);index=lookup.get(record)
                if index is None:index=len(unique)//ROW.size;lookup[record]=index;unique.extend(record)
                indices.append(index)
    if b''.join(unique[i*ROW.size:(i+1)*ROW.size] for i in indices)!=b''.join(raw):raise RuntimeError('indexed source mismatch')
    (ROOT/(c.name+'.mesh')).write_bytes(struct.pack('<4I',len(lookup),1,len(indices),1)+unique+struct.pack(f'<{len(indices)}I',*indices))
    print(c.name,len(indices)//3,'triangles',len(lookup),'vertices','bounds',lo,hi,'radius',radius,flush=True)


g=dense_grass();o,s=deposits();r=ridge()
for col in (g,o,s,r):export(col)
preview=bpy.data.scenes.new('QA | landscape examples');bpy.context.window.scene=preview
for col,x in ((g,-3.3),(o,-1.7),(s,0),(r,3.5)):
    ob=bpy.data.objects.new(col.name+' review',None);ob.instance_type='COLLECTION';ob.instance_collection=col
    ob.location=(x,0,0);preview.collection.objects.link(ob)
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'landscape_detail.blend'))
