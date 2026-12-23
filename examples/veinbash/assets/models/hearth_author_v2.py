"""Original Veinbash Cinder Hearth: fortified ember hall, authored in Blender.

Blender --background --threads 2 --python-exit-code 1 --python hearth_author_v2.py
Reuses the original packed painted surface atlas (PBR + team mask), retains
all original sources and exports only hearth.mesh plus editable hearth_v2.blend.
Metre geometry sits inside the authored simulation 6x6m footprint, no runtime
specific geometry dispatch. All original art: hipped tiled roof, lantern/hearth
spire, chimney, watch buttress, genuine dyed fabric standards and awning.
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
REGIONS=('masonry','basalt','limestone','timber','steel','brass','team_cloth','leather',
         'black_iron','slate','skin','banner','copper','rag','door','ash_stone')
STRIDE,BORDER,TILE,SIZE=128,4,120,512
rng=random.Random(243917)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene;scene.name='Cinder Hearth | fortified ember hall';scene.unit_settings.system='METRIC'
with bpy.data.libraries.load(str(ROOT/'sources/veinbash.blend'),link=False) as (src,dst):
    dst.materials=['Veinbash | painted surface atlas']
material=dst.materials[0]
if not material:raise RuntimeError('missing original PBR surface atlas')
# Actual editable material preview retains four packed original channels and
# team-mask tint. Runtime uses the same per-vertex modulation and atlas data.
nodes,links=material.node_tree.nodes,material.node_tree.links
bsdf=next(n for n in nodes if n.type=='BSDF_PRINCIPLED')
base=bsdf.inputs['Base Color'];old=base.links[0].from_socket;links.remove(base.links[0])
vc=nodes.new('ShaderNodeVertexColor');vc.layer_name=TINT
mul=nodes.new('ShaderNodeMixRGB');mul.blend_type='MULTIPLY';mul.inputs[0].default_value=1
links.new(old,mul.inputs[1]);links.new(vc.outputs['Color'],mul.inputs[2]);links.new(mul.outputs[0],base)


def atlas(region,u,v):
    i=REGIONS.index(region)
    return ((i%4*STRIDE+BORDER+.5+min(1,max(0,u))*(TILE-1))/SIZE,
            (i//4*STRIDE+BORDER+.5+min(1,max(0,v))*(TILE-1))/SIZE)


def vec(p):return Vector(p)


def tint_for(region):
    q=rng.uniform(.90,.99)
    if region=='basalt':return (q*.90,q*.93,q*.92)
    if region=='limestone':return (q,q*.97,q*.88)
    if region in ('timber','door'):return (q,q*.94,q*.84)
    if region in ('brass','copper'):return (q,q*.97,q*.89)
    return (q,q,q)


def material_patch(region,part=False):
    # Full maps on wall/roof cores; each modeled stone, board or slate uses
    # an interior patch of the relevant painted texture instead of sampling
    # several fake masonry courses across one physical block.
    if part and region in ('masonry','basalt','limestone','ash_stone'):
        x0,x1=rng.choice(((8,40),(54,93))) if region in ('masonry','ash_stone') else rng.choice(((8,45),(72,108)))
        y0,y1=(57,75) if region in ('masonry','ash_stone') else (77,100)
        return x0/TILE,x1/TILE,1-y1/TILE,1-y0/TILE
    if part and region=='slate':
        x0,x1=rng.choice(((5,27),(39,61),(73,95)))
        y0,y1=rng.choice(((19,34),(43,58),(67,82),(91,106)))
        return x0/TILE,x1/TILE,1-y1/TILE,1-y0/TILE
    if part and region in ('timber','door'):
        band=rng.randrange(4);return (band*30+4)/TILE,(band*30+26)/TILE,.025,.975
    return .025,.975,.025,.975


hearth=bpy.data.collections.new('hearth');scene.collection.children.link(hearth)


def mesh(name,verts,faces,region,tint=None,part=False,grain=None,coords=None,smooth=False):
    d=bpy.data.meshes.new(name);d.from_pydata([tuple(v) for v in verts],[],faces);d.update()
    ob=bpy.data.objects.new(name,d);hearth.objects.link(ob);d.materials.append(material)
    d.uv_layers.new(name=UV);d.color_attributes.new(name=TINT,domain='CORNER',type='FLOAT_COLOR')
    rect=material_patch(region,part);tint=tint or tint_for(region)
    grain=vec(grain).normalized() if grain is not None else None
    pts=[v.co.copy() for v in d.vertices]
    axis=(vec((1,0,0)),vec((0,1,0)),vec((0,0,1)))
    for p in d.polygons:
        p.use_smooth=smooth
        if coords is None:
            if grain is not None and abs(p.normal.dot(grain))<.87:
                b=grain;a=p.normal.cross(b).normalized()
            else:
                i=max(range(3),key=lambda j:abs(p.normal[j]));a,b=(axis[j] for j in ((1,2),(0,2),(0,1))[i])
            lo_a=min(a.dot(v) for v in pts);hi_a=max(a.dot(v) for v in pts)
            lo_b=min(b.dot(v) for v in pts);hi_b=max(b.dot(v) for v in pts)
        for j,k in enumerate(p.loop_indices):
            v=d.vertices[d.loops[k].vertex_index].co
            if coords is None:
                u=(a.dot(v)-lo_a)/max(1e-8,hi_a-lo_a);t=(b.dot(v)-lo_b)/max(1e-8,hi_b-lo_b)
                uv=atlas(region,rect[0]+u*(rect[1]-rect[0]),rect[2]+t*(rect[3]-rect[2]))
            else:uv=atlas(region,*coords[p.index][j])
            # Non-directional lower-to-upper tone modelling. The actual engine
            # lighting remains responsible for cast/contact shadows.
            shade=.86+.14*min(1.,max(0.,v.z/5.5))
            d.uv_layers[UV].data[k].uv=uv;d.color_attributes[TINT].data[k].color=(*[min(1.,c*shade) for c in tint],1.)
    bm=bmesh.new();bm.from_mesh(d)
    if any(not e.is_manifold for e in bm.edges):raise RuntimeError('nonmanifold authored part '+name)
    bmesh.ops.recalc_face_normals(bm,faces=list(bm.faces));bm.to_mesh(d);bm.free();d.update()
    ob['surface_region']=region
    return ob


def octagon(w,d,c):
    return [(-w+c,-d),(w-c,-d),(w,-d+c),(w,d-c),(w-c,d),(-w+c,d),(-w,d-c),(-w,-d+c)]


def loft(name,rings,region,tint=None,part=False,grain=None,smooth=False):
    n=len(rings[0]);v=[p for ring in rings for p in ring]
    if n<3 or any(len(ring)!=n for ring in rings):raise RuntimeError('bad profile '+name)
    f=[tuple(reversed(range(n)))]
    for k in range(len(rings)-1):
        for j in range(n):f.append((k*n+j,k*n+(j+1)%n,(k+1)*n+(j+1)%n,(k+1)*n+j))
    f.append(tuple((len(rings)-1)*n+j for j in range(n)))
    return mesh(name,v,f,region,tint,part,grain,smooth=smooth)


def oct_profile(center,z,w,d,c):
    x,y=center;return [vec((x+a,y+b,z)) for a,b in octagon(w,d,c)]


def box(name,x0,x1,y0,y1,z0,z1,region,bevel=.04,tint=None,part=True):
    cx=(x0+x1)/2;cy=(y0+y1)/2;w=(x1-x0)/2;d=(y1-y0)/2
    e=min(bevel,w*.25,d*.25,(z1-z0)*.25)
    # Tiny trim/rivets keep bevelled octagonal cross-sections but do not
    # pay four longitudinal rings for subpixel end chamfers.
    profile=((z0,e*.30),(z1,0)) if min(x1-x0,y1-y0,z1-z0)<.24 else ((z0,e*.60),(z0+e*.72,0),(z1-e*.72,0),(z1,e*.60))
    return loft(name,[oct_profile((cx,cy),z,w-inset,d-inset,max(e*.45,e-inset*.35))
        for z,inset in profile],region,tint,part)


def beam(name,a,b,width,depth,region,bevel=.025,tint=None):
    a,b=vec(a),vec(b);length=(b-a).length;side=(b-a).normalized()
    x=side.cross(vec((0,0,1)))
    if x.length<.05:x=side.cross(vec((0,1,0)))
    x.normalize();y=side.cross(x).normalized()
    e=min(bevel,width*.17,depth*.17,length*.15);rings=[]
    profile=((0,e*.25),(length,0)) if min(width,depth)<.18 else ((0,e*.60),(e,0),(length-e,0),(length,e*.60))
    for t,inset in profile:
        p=a+side*t;rings.append([p+x*u+y*v for u,v in octagon(width/2-inset,depth/2-inset,max(e*.45,e-inset*.35))])
    return loft(name,rings,region,tint,True,tuple(side) if region in ('timber','door') else None)


def round_profile(center,z,r,n=8,phase=math.pi/8):
    return [vec((center[0]+r*math.cos(j*math.tau/n+phase),center[1]+r*math.sin(j*math.tau/n+phase),z)) for j in range(n)]


def radial(name,center,profiles,region,n=8,tint=None):
    return loft(name,[round_profile(center,z,r,n) for z,r in profiles],region,tint,True)


def ring_shell(name,center,z0,z1,outer,inner,region,n=8,tint=None):
    # Actual hollow ring/housing, with four connected surfaces and opening.
    a=round_profile(center,z0,outer,n);b=round_profile(center,z1,outer,n)
    c=round_profile(center,z0,inner,n);d=round_profile(center,z1,inner,n)
    v=a+b+c+d;f=[]
    for i in range(n):
        j=(i+1)%n;f.extend(((i,j,j+n,i+n),(i+2*n,i+3*n,j+3*n,j+2*n),(i,j,i+2*n,j+2*n),(i+n,j+n,j+3*n,i+3*n)))
        # Fix lower annular face order to avoid a crossed quadrilateral.
        f[-2]=(i,i+2*n,j+2*n,j)
    return mesh(name,v,f,region,tint,True)


def prism(name,poly,y0,y1,region,tint=None,bevel=.026,part=True):
    center=vec((sum(p[0] for p in poly)/len(poly),0,sum(p[1] for p in poly)/len(poly)))
    # Constrained beveled edge profile, cap ring slightly inset on both sides.
    max_r=max(math.hypot(p[0]-center.x,p[1]-center.z) for p in poly)
    e=min(bevel,(y1-y0)*.22,max_r*.10);rings=[]
    for y,scale in ((y0,1-e/max_r),(y0+e,1),(y1-e,1),(y1,1-e/max_r)):
        rings.append([vec((center.x+(p[0]-center.x)*scale,y,center.z+(p[1]-center.z)*scale)) for p in poly])
    return loft(name,rings,region,tint,part)


def roof_panel(name,a,b,c,d,region='slate'):
    # Trapezoidal slate tile with clipped chipped lower corners and thickness.
    a,b,c,d=map(vec,(a,b,c,d));normal=(b-a).cross(d-a).normalized()
    if normal.z<0:normal=-normal
    # Seven-corner shingle outline, all around the actual sloping roof face.
    def p(u,v):return a.lerp(b,u).lerp(d.lerp(c,u),v)
    outline=[p(.04,.08),p(.15,0),p(.68,rng.uniform(0,.035)),p(.94,.05),p(1,.17),p(.96,.97),p(.04,1)]
    center=sum(outline,vec((0,0,0)))/len(outline)
    rings=[[center+(q-center)*scale+normal*h for q in outline] for h,scale in ((.010,.91),(.083,.97))]
    return loft(name,rings,region,(rng.uniform(.86,1),rng.uniform(.89,.99),rng.uniform(.91,1)),True)


def cloth(name,surf,region='banner',rows=7,cols=6,thickness=.016):
    # Closed, individually editable fabric with restrained sag and folds.
    top=[vec(surf(i/(cols-1),j/(rows-1))) for j in range(rows) for i in range(cols)]
    n=len(top);normal=(top[cols-1]-top[0]).cross(top[(rows-1)*cols]-top[0]).normalized()
    v=top+[p-normal*thickness for p in top];f=[];tex=[]
    def add(face,uv):f.append(tuple(face));tex.append(uv)
    def coord(i):return (i%cols/(cols-1),1-(i//cols)/(rows-1))
    for j in range(rows-1):
        for i in range(cols-1):
            a=j*cols+i;face=(a,a+1,a+1+cols,a+cols)
            add(face,[coord(k) for k in face]);back=tuple(reversed(face));add([k+n for k in back],[coord(k) for k in back])
    rim=list(range(cols))+[j*cols+cols-1 for j in range(1,rows)]+list(range(n-2,(rows-1)*cols-1,-1))+[j*cols for j in range(rows-2,0,-1)]
    for i,a in enumerate(rim):
        b=rim[(i+1)%len(rim)];add((a,a+n,b+n,b),[coord(a),coord(a),coord(b),coord(b)])
    return mesh(name,v,f,region,(.97,.95,.89),False,coords=tex,smooth=True)


# Exactly six metres reserved by gameplay, no visual geometry outside its square.
loft('Six metre basal plinth',[oct_profile((0,0),z,w,d,.38) for z,w,d in ((0,2.96,2.96),(.07,3.,3.),(.22,3.,3.),(.29,2.91,2.91))],'basalt',(.85,.89,.86))
loft('Bevelled limestone upper plinth',[oct_profile((0,0),z,w,d,.33) for z,w,d in ((.27,2.79,2.79),(.34,2.88,2.88),(.53,2.83,2.83),(.58,2.73,2.73))],'limestone')
# Geometric masonry course at base: separate large ash/basalt facing stones.
for side in (-1,1):
    for i in range(6):
        t=-2.44+i*.82
        box('Foundation face dressed block',t+.03,t+.76,side*2.83-.067,side*2.83+.067,.29,.51,'limestone' if i%3==0 else 'ash_stone',.038)
        box('Foundation side dressed block',side*2.83-.067,side*2.83+.067,t+.03,t+.76,.29,.51,'limestone' if i%3==1 else 'ash_stone',.038)
# Real corner-facing stone platform steps remain within collision reservation.
for i in range(3):
    y=-2.94+i*.185;box('Broad weathered gate step',-1.11+i*.09,1.11-i*.09,y,y+.24,.08,.23+i*.15,'limestone',.04)
# Thick compact hall wall: actual front doorway recess and stone lintel.
base=.56;top=3.12
box('Rear wall',-2.27,2.27,1.95,2.30,base,top,'masonry',.055,part=False)
for side in (-1,1):
    box('Hall side wall',side*2.08-.18,side*2.08+.18,-2.16,2.16,base,top,'masonry',.05,part=False)
    x0,x1=(.81,2.27) if side>0 else (-2.27,-.81)
    box('Gate side wall',x0,x1,-2.31,-1.96,base,top,'masonry',.048,part=False)
box('Stone gate upper lintel',-.82,.82,-2.30,-1.96,2.45,3.12,'masonry',.045,part=False)
# Dark actual recessed door (upper arch and split timber leaves).
spring=1.77;rad=.76
arch=[(-rad,base),(rad,base),(rad,spring)]+[(rad*math.cos(i*math.pi/12),spring+rad*math.sin(i*math.pi/12)) for i in range(1,13)]
prism('Recessed timber double gate',arch,-2.105,-2.01,'door',(.88,.79,.64),.018,False)
for j in range(11):
    a=j*math.pi/11+.012;b=(j+1)*math.pi/11-.012
    poly=[(r*math.cos(t),spring+r*math.sin(t)) for r,t in ((.745,a),(1.02,a),(1.02,b),(.745,b))]
    prism('Great arch separate voussoir',poly,-2.51,-2.26,'limestone',None,.024)
for side in (-1,1):
    x=side*.885
    box('Gate stone jamb',x-.15,x+.15,-2.50,-2.23,.57,1.78,'limestone',.028)
    box('Gate impost stone',x-.20,x+.20,-2.54,-2.22,1.69,1.85,'ash_stone',.035)
    box('Gate jamb base',x-.20,x+.20,-2.54,-2.23,.58,.77,'basalt',.03)
    for z in (.97,1.55):
        beam('Heavy forged hinge strap',(side*.12,-2.15,z),(side*.63,-2.15,z),.085,.06,'black_iron',.016)
        box('Hinge rivet',side*.49-.040,side*.49+.040,-2.20,-2.13,z-.042,z+.042,'brass',.012)
beam('Gate leaf division',(0,-2.15,.62),(0,-2.15,2.37),.055,.046,'black_iron',.012)
for side in (-1,1):
    # Original ember glyph stamped into a deliberately large heraldic diamond.
    diamond=[(side*.27,.97),(side*.40,1.25),(side*.27,1.53),(side*.14,1.25)]
    prism('Forged ember escutcheon',diamond,-2.20,-2.11,'brass',(.94,.90,.76),.018)
# Main architectural visual beat: corner piers, battered tapered stone, layered caps.
for sx in (-1,1):
    for sy in (-1,1):
        x=sx*2.11;y=sy*2.11
        loft('Battered stone corner buttress',[oct_profile((x,y),z,w,d,.085) for z,w,d in ((.56,.60,.59),(.68,.65,.63),(1.12,.56,.54),(2.18,.38,.38),(2.96,.28,.31),(3.10,.33,.32))],'basalt',(.79,.84,.83),True)
        box('Buttress high carved collar',x-.44,x+.44,y-.43,y+.43,2.51,2.72,'limestone',.038)
        box('Buttress middle band',x-.57,x+.57,y-.56,y+.56,1.16,1.36,'ash_stone',.04)
        box('Buttress lower foot',x-.66,x+.66,y-.66,y+.66,.59,.78,'limestone',.05)
# Warm timber strap structure and actual medium stone courses on exposed walls.
for sign in (-1,1):
    for z in (.82,1.11,1.40):
        x=sign*2.27
        for i in range(5):
            y=-1.60+i*.64+(z>1.0)*.09
            box('Lower wall separate stone',x-.065,x+.065,y-.27,y+.28,z,z+.23,'ash_stone' if i%3 else 'limestone',.035)
    # Stylized half-timber side hall panels and large dark iron grilles.
    for y in (-1.20,.85):
        x=sign*2.30
        box('Deep window recess',x-.065,x+.065,y-.32,y+.32,1.77,2.58,'black_iron',.035)
        for yy in (y-.37,y+.37):
            box('Window dressed upright',x-.10,x+.10,yy-.075,yy+.075,1.73,2.65,'limestone',.022)
        for z in (1.73,2.64):box('Window stone crown sill',x-.13,x+.13,y-.49,y+.49,z-.065,z+.065,'limestone',.025)
        for yy in (y-.16,y,y+.16):box('Forged tall window bars',x-.105,x+.105,yy-.022,yy+.022,1.82,2.54,'steel',.008)
        for z in (2.12,2.40):box('Window bar tie',x-.12,x+.12,y-.30,y+.30,z-.025,z+.025,'black_iron',.01)
    x=sign*2.31
    for y in (-1.78,0,1.78):beam('Timber side stud',(x,y,1.57),(x,y,3.02),.135,.19,'timber')
    for a,b in ((-1.72,-.05),(.05,1.72)):
        beam('Upper timber side brace',(x,a,2.77),(x,b,2.96),.105,.12,'timber')
for z in (1.58,2.91):
    for sign in (-1,1):
        beam('Continuous side timber belt',(sign*2.33,-2.20,z),(sign*2.33,2.20,z),.16,.135,'timber')
        # Front lintel accent excludes the door opening.
        beam('Entrance side lintel timber',(sign*1.04,-2.36,z),(sign*2.08,-2.36,z),.14,.135,'timber')
# Thick structural eave cornice, broad layered weathered stone lip.
loft('Hearth cornice lower band',[oct_profile((0,0),z,w,d,.35) for z,w,d in ((2.99,2.36,2.34),(3.06,2.49,2.47),(3.18,2.50,2.48),(3.23,2.45,2.43))],'ash_stone',(.90,.89,.83))
loft('Upper pale eave cornice',[oct_profile((0,0),z,w,d,.39) for z,w,d in ((3.18,2.48,2.46),(3.25,2.57,2.54),(3.37,2.57,2.54),(3.42,2.47,2.44))],'limestone',(.96,.94,.87))
# Hipped, flared roof has actual separate overlapping shingles, eight planes,
# broad course/ridge geometry and copper ribs readable from the RTS camera.
profiles=((3.38,2.78,2.74,.44),(3.68,2.50,2.48,.42),(4.03,2.16,2.13,.37),
          (4.38,1.82,1.79,.32),(4.73,1.44,1.42,.25),(5.02,1.04,1.02,.18))
roof_rings=[oct_profile((0,0),z,w,d,c) for z,w,d,c in profiles]
loft('Heavy hipped slate core',roof_rings,'slate',(.84,.90,.93))
# Copper/Cinder Hearth raised eave rim, dark protective underside.
loft('Copper flared eave frame',[oct_profile((0,0),z,w,d,.44) for z,w,d in ((3.28,2.78,2.74),(3.34,2.84,2.80),(3.44,2.82,2.78),(3.49,2.71,2.67))],'copper',(.84,.83,.76))
for k in range(len(roof_rings)-1):
    lower,upper=roof_rings[k:k+2]
    for j in range(8):
        a,b,d,c=lower[j],lower[(j+1)%8],upper[j],upper[(j+1)%8]
        width=(b-a).length;count=max(1,round(width/.73))
        for i in range(count):
            u0=i/count;u1=(i+1)/count
            shift=(.012 if (i+k)%2 else -.008)/count
            l=max(0.,u0+.021/count+shift);r=min(1.,u1-.021/count+shift)
            # Lower overlap crosses the previous course by only 4% so slate
            # steps cast real contact shadows without hiding the silhouette.
            roof_panel('Overlapping chipped slate shingle',a.lerp(b,l).lerp(d.lerp(c,l),-.055),a.lerp(b,r).lerp(d.lerp(c,r),-.055),d.lerp(c,r),d.lerp(c,l))
    for j in range(8):
        beam('Raised patinated copper hip rib',lower[j]+vec((0,0,.07)),upper[j]+vec((0,0,.07)),.085,.075,'copper',.012)
# Broad genuine faction-dyed roof standards attached on the central front/back
# faces. Visible from above, honest dyed cloth material with original ember sigil.
for sign in (-1,1):
    def drape(u,v,sign=sign):
        # v=0 at top (ridge), v=1 down the roof. Interpolate the actual hipped
        # centerline profile piecewise, follow above shingles with slight folds.
        f=1-v*.86;scaled=f*(len(profiles)-1);k=min(len(profiles)-2,int(scaled));q=scaled-k
        z=profiles[k][0]*(1-q)+profiles[k+1][0]*q
        y=profiles[k][2]*(1-q)+profiles[k+1][2]*q
        width=1.28*(.83+.17*math.sin(math.pi*v))
        return ((u-.5)*width,sign*(y+.075),z+.12+.027*math.sin(u*math.pi*4)*math.sin(v*math.pi))
    cloth('Roof-hung ember faction standard',drape,'banner')
    for v in (.04,.92):
        a=vec(drape(0,v));b=vec(drape(1,v));ext=(b-a).normalized()*.085
        beam('Roof standard bronze securing rod',a-ext,b+ext,.065,.060,'brass',.014)
# Entry actual inclined canvas awning, supported by timber and tied with bronze.
def canopy(u,v):
    return ((u-.5)*1.91,-2.32-v*.57,2.62-.29*v-.034*math.sin(u*math.pi*4)*math.sin(v*math.pi))
cloth('Dyed entrance canopy',canopy,'team_cloth',5,9)
for sign in (-1,1):
    x=sign*.98
    beam('Canopy structural post',(x,-2.87,.56),(x,-2.87,2.39),.145,.145,'timber',.035)
    beam('Canopy diagonal brace',(x,-2.87,2.04),(x,-2.53,2.49),.105,.095,'timber',.02)
beam('Canopy bronze ridge tie',(-1.06,-2.32,2.65),(1.06,-2.32,2.65),.075,.07,'brass',.02)
beam('Canopy eave tie',(-1.02,-2.89,2.34),(1.02,-2.89,2.34),.085,.07,'timber',.02)
# Offset functional chimney: stone fire flue, iron rim and real open mouth.
chim=(-1.63,.88)
box('Hearth flue lower masonry',chim[0]-.36,chim[0]+.36,chim[1]-.35,chim[1]+.35,3.78,5.08,'basalt',.07,part=False)
for z in (4.26,4.79):box('Flue stone collar',chim[0]-.42,chim[0]+.42,chim[1]-.40,chim[1]+.40,z,z+.14,'limestone',.035)
radial('Flue beveled octagonal neck',chim,((5.06,.40),(5.12,.43),(5.55,.40),(5.59,.38)),'ash_stone')
ring_shell('Open black iron chimney throat',chim,5.56,5.80,.43,.27,'black_iron',8)
radial('Dark inner flue floor',chim,((5.54,.268),(5.55,.268)),'black_iron')
ring_shell('Chimney copper rim',chim,5.76,5.84,.47,.29,'copper',8)
# Opposite smaller look-out buttress breaks symmetry and provides a useful silhouette.
watch=(1.61,.80)
radial('Lookout tower battered foot',watch,((3.75,.65),(3.87,.69),(4.32,.56),(4.54,.52),(4.60,.64)),'basalt')
radial('Lookout cornice',watch,((4.55,.62),(4.62,.68),(4.76,.68),(4.81,.61)),'limestone')
for i in range(6):
    t=i*math.tau/6;q=(watch[0]+.45*math.cos(t),watch[1]+.45*math.sin(t))
    beam('Lookout timber post',(q[0],q[1],4.80),(q[0],q[1],5.17),.125,.125,'timber',.018)
radial('Lookout dark core',watch,((4.77,.25),(5.14,.25)),'black_iron')
radial('Lookout flared slate cap',watch,((5.12,.66),(5.20,.69),(5.32,.56),(5.81,.15),(5.88,.085)),'slate')
radial('Lookout copper finial',watch,((5.84,.10),(6.02,.055),(6.11,.018)),'copper')
# Central Cinder lantern: large octagonal drums, carved columns, real openings,
# bronze reliquary visible within the structure. Heroic layered elongated crown.
c=(0,.06)
radial('Lantern broad stone drum foot',c,((4.76,.93),(4.84,1.07),(5.02,1.07),(5.16,.93),(5.47,.85)),'basalt')
radial('Lantern pale middle collar',c,((5.42,.86),(5.49,1.03),(5.64,1.03),(5.70,.96)),'limestone')
radial('Lantern copper gallery floor',c,((5.67,.88),(5.73,.90),(5.83,.87),(5.88,.78)),'copper')
for i in range(8):
    t=i*math.tau/8+math.pi/8;x=.66*math.cos(t);y=.06+.66*math.sin(t)
    loft('Lantern octagonal carved post',[oct_profile((x,y),z,w,d,.04) for z,w,d in ((5.83,.14,.13),(5.92,.17,.16),(6.45,.115,.115),(6.60,.15,.15))],'limestone')
    box('Lantern post brass jacket',x-.15,x+.15,y-.15,y+.15,5.93,6.03,'brass',.02)
radial('Inner cast hearth reliquary',c,((5.86,.31),(5.99,.40),(6.20,.37),(6.42,.25),(6.53,.20)),'copper',8,(.92,.87,.74))
radial('Reliquary forged crown ring',c,((6.41,.30),(6.52,.32),(6.58,.26)),'brass')
radial('Lantern upper heavy cornice',c,((6.51,.80),(6.59,.99),(6.75,.99),(6.82,.93)),'limestone')
radial('Lantern copper roof eave',c,((6.77,1.05),(6.85,1.10),(6.96,1.03),(7.02,.92)),'copper')
spire=((6.91,1.04),(7.15,.85),(7.43,.57),(7.78,.26),(7.91,.115))
spire_rings=[round_profile(c,z,r) for z,r in spire]
loft('Lantern great layered slate spire',spire_rings,'slate',(.92,.93,.97))
for k in range(len(spire_rings)-1):
    low,high=spire_rings[k:k+2]
    for i in range(8):
        beam('Spire bronze vertical rib',low[i]+vec((0,0,.03)),high[i]+vec((0,0,.03)),.067,.06,'brass',.014)
        roof_panel('Crown wedge slate panel',low[i],low[(i+1)%8],high[(i+1)%8],high[i],'slate')
radial('Crown gilt pointed finial',c,((7.86,.17),(7.96,.16),(8.05,.08),(8.19,.022)),'brass')


def engine(v):return (v.x,v.z,-v.y)


def export():
    unique=bytearray();indices=[];lut={};raw=[];lo=[math.inf]*3;hi=[-math.inf]*3;material_tri={};min_area=math.inf
    for ob in hearth.objects:
        d=ob.data;d.calc_loop_triangles();region=REGIONS.index(ob['surface_region'])
        for t in d.loop_triangles:
            if t.area<1e-10:raise RuntimeError('degenerate original triangle '+ob.name)
            min_area=min(min_area,t.area);material_tri[region]=material_tri.get(region,0)+1
            for k in t.loops:
                p=engine(d.vertices[d.loops[k].vertex_index].co);n=engine(d.corner_normals[k].vector.normalized())
                uv=tuple(d.uv_layers[UV].data[k].uv);rgb=tuple(d.color_attributes[TINT].data[k].color[:3]);row=(*p,*rgb,*n,*uv)
                if not all(math.isfinite(x) for x in row) or any(not 0<=x<=1 for x in (*rgb,*uv)) or abs(math.hypot(*n)-1)>.001:raise RuntimeError('invalid native vertex '+ob.name)
                if int(uv[0]*4)+int(uv[1]*4)*4!=region:raise RuntimeError('atlas region mismatch '+ob.name)
                lo=[min(lo[i],p[i]) for i in range(3)];hi=[max(hi[i],p[i]) for i in range(3)]
                rec=ROW.pack(*row);raw.append(rec);index=lut.get(rec)
                if index is None:index=len(unique)//ROW.size;lut[rec]=index;unique.extend(rec)
                indices.append(index)
    if b''.join(unique[i*ROW.size:(i+1)*ROW.size] for i in indices)!=b''.join(raw):raise RuntimeError('indexed vertex change')
    if min(lo[0],lo[2])<-3.00001 or max(hi[0],hi[2])>3.00001 or abs(lo[1])>1e-6 or hi[1]<7.5:raise RuntimeError(f'footprint/height mismatch {lo} {hi}')
    if abs(lo[0]+3)>1e-5 or abs(lo[2]+3)>1e-5 or abs(hi[0]-3)>1e-5 or abs(hi[2]-3)>1e-5:raise RuntimeError('not exactly 6m squared')
    file=ROOT/'hearth.mesh';before=file.read_bytes();old_n,_,old_indices,_=struct.unpack_from('<4I',before)
    payload=struct.pack('<4I',len(lut),1,len(indices),1)+unique+struct.pack(f'<{len(indices)}I',*indices)
    print('Hearth original source parts',len(hearth.objects),'triangles',len(indices)//3,'verts',len(lut),'bytes',len(payload),'bounds',lo,hi,'min source area',min_area,flush=True)
    print('Previous mesh',((old_indices or old_n)//3),'triangles',len(before),'bytes; material triangles', {REGIONS[i]:n for i,n in material_tri.items()},flush=True)
    file.write_bytes(payload)


export()
# Keep a review scene with an orthographic gameplay-like view (optional render
# separately, no automatic GPU/CPU rendering during source export).
preview=bpy.data.scenes.new('QA | fortified Cinder Hearth');bpy.context.window.scene=preview
instance=bpy.data.objects.new('Cinder Hearth review',None);instance.instance_type='COLLECTION';instance.instance_collection=hearth;preview.collection.objects.link(instance)
plane=bpy.data.meshes.new('Neutral review ground');plane.from_pydata([(-12,-12,-.015),(12,-12,-.015),(12,12,-.015),(-12,12,-.015)],[],[(0,1,2,3)])
ground=bpy.data.objects.new('Neutral review ground',plane);preview.collection.objects.link(ground);mat=bpy.data.materials.new('Neutral earth');mat.diffuse_color=(.17,.14,.09,1);ground.data.materials.append(mat)
def light(name,loc,energy,size,color):
    d=bpy.data.lights.new(name,'AREA');d.energy=energy;d.shape='DISK';d.size=size;d.color=color;o=bpy.data.objects.new(name,d);preview.collection.objects.link(o)
    o.location=loc;o.rotation_euler=(vec((0,0,3.0))-o.location).to_track_quat('-Z','Y').to_euler()
light('Warm key',(-7,-8,12),1800,6,(1,.86,.68));light('Cool fill',(5,2,10),1100,8,(.66,.82,1))
preview.world=bpy.data.worlds.new('Soft overcast');preview.world.use_nodes=True;preview.world.node_tree.nodes['Background'].inputs[0].default_value=(.24,.28,.31,1);preview.world.node_tree.nodes['Background'].inputs[1].default_value=.5
cam=bpy.data.cameras.new('45 degree architectural RTS review');cam.type='ORTHO';cam.ortho_scale=11.4;co=bpy.data.objects.new('45 degree architectural RTS review',cam);preview.collection.objects.link(co);co.location=(10,-16,16);co.rotation_euler=(vec((0,0,3.4))-co.location).to_track_quat('-Z','Y').to_euler();preview.camera=co
preview.render.engine='CYCLES';preview.cycles.device='CPU';preview.cycles.samples=10;preview.cycles.use_denoising=True;preview.render.threads_mode='FIXED';preview.render.threads=2;preview.render.resolution_x=720;preview.render.resolution_y=720;preview.render.resolution_percentage=100;preview.view_settings.view_transform='AgX'
bpy.context.preferences.filepaths.save_version=0
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'hearth_v2.blend'))
