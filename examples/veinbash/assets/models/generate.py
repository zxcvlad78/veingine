#!/usr/bin/env python3
"""Historical untextured Veinbash geometry fixture.

For migration reproducibility only. The live art source is the editable
Blender .blend; use blender_export.py for native game meshes. This script
requires an explicit separate output directory and cannot replace live assets.
"""
from pathlib import Path
import math, struct, random, sys
if len(sys.argv) != 2:
    raise SystemExit("usage: generate.py /tmp/vein-art-legacy (historical fixture only)")
ROOT=Path(sys.argv[1]).resolve()
if ROOT == Path(__file__).parent.resolve():
    raise SystemExit("refusing to overwrite live Blender-exported models")
ROOT.mkdir(parents=True,exist_ok=True)
def sub(a,b):return tuple(x-y for x,y in zip(a,b))
def cross(a,b):return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])
def tri(data,a,b,c,k):
 norm=cross(sub(b,a),sub(c,a));length=math.hypot(*norm)
 if length<1e-10:return
 norm=tuple(x/length for x in norm)
 data.extend((*a,*k,*norm,*b,*k,*norm,*c,*k,*norm))
def quad(data,a,b,c,d,k):tri(data,a,b,c,k);tri(data,a,c,d,k)
def box(data,x,y,z,w,h,d,k):
 p=[(x+sx*w/2,y+sy*h,z+sz*d/2) for sx,sy,sz in [(-1,0,-1),(1,0,-1),(1,1,-1),(-1,1,-1),(-1,0,1),(1,0,1),(1,1,1),(-1,1,1)]]
 for face in [(0,3,2,1),(4,5,6,7),(0,4,7,3),(1,2,6,5),(3,7,6,2),(0,1,5,4)]:quad(data,*(p[i] for i in face),k)
def taper(data,x,y,z,rx,rz,topx,topz,h,k,n=10,rot=0):
 a=[];b=[]
 for i in range(n):
  t=2*math.pi*i/n+rot;c,s=math.cos(t),math.sin(t)
  a.append((x+rx*c,y,z+rz*s));b.append((x+topx*c,y+h,z+topz*s))
 for i in range(n):
  j=(i+1)%n;quad(data,a[i],b[i],b[j],a[j],k);tri(data,(x,y,z),a[i],a[j],k);tri(data,(x,y+h,z),b[j],b[i],k)
def beam(data,a,b,radius,k,n=6):
 delta=sub(b,a);length=math.hypot(*delta)
 if length<1e-8:return
 axis=tuple(x/length for x in delta);ref=(0,0,1) if abs(axis[2])<.8 else (0,1,0)
 u=cross(axis,ref);ul=math.hypot(*u);u=tuple(x/ul for x in u);v=cross(axis,u)
 rings=[[tuple(p[j]+radius*(math.cos(t)*u[j]+math.sin(t)*v[j]) for j in range(3)) for t in (2*math.pi*i/n for i in range(n))] for p in (a,b)]
 lo,hi=rings
 for i in range(n):
  j=(i+1)%n;quad(data,lo[i],lo[j],hi[j],hi[i],k);tri(data,a,lo[j],lo[i],k);tri(data,b,hi[i],hi[j],k)
def gable(data,x,y,z,w,d,h,k):
 a=(x-w/2,y,z-d/2);b=(x+w/2,y,z-d/2);c=(x+w/2,y,z+d/2);e=(x-w/2,y,z+d/2);r=(x,y+h,z-d/2);s=(x,y+h,z+d/2)
 tri(data,a,r,b,k);tri(data,e,c,s,k);quad(data,a,e,s,r,k);quad(data,b,r,s,c,k)
def save(data,name):
 (ROOT/(name+".mesh")).write_bytes(struct.pack("<4I",len(data)//9,1,0,0)+struct.pack("<%sf"%len(data),*data))
stone=(.25,.285,.28);stone_dark=(.145,.17,.18);edge=(.39,.40,.37);wood=(.24,.19,.13);metal=(.38,.42,.43);brass=(.68,.48,.20);cloth=(.17,.235,.22);blue=(.15,.29,.34);black=(.07,.085,.09)
# Ancient arched hall, slate gables, stepped masonry and copper reliquary.
m=[]
for w,d,y,h,k in [(5.9,5.9,0,.24,stone_dark),(5.4,5.3,.24,.25,edge),(4.9,4.7,.49,2.95,stone)]:
 box(m,0,y,0,w,h,d,k)
for z in [-2.4,2.4]:
 for x in [-2.2,-1.25,1.25,2.2]:
  box(m,x,.45,z,.34,3.2,.36,stone_dark);box(m,x,3.25,z,.53,.2,.55,edge)
 for x in [-1.22,1.22]:
  box(m,x,1.85,z+.03,.45,1.0,.10,black);taper(m,x,2.8,z,.25,.095,0,0,.42,black,4,math.pi/4)
box(m,0,.5,2.385,.95,1.85,.13,black)
taper(m,0,2.33,2.42,.50,.1,0,0,.6,black,4,math.pi/4)
gable(m,0,3.44,0,5.25,5.1,2.1,(.13,.19,.22))
# roof seams and a slender, articulated lantern tower
for z in [-2.35,-1.4,-.45,.5,1.45,2.35]:
 beam(m,(-2.64,3.45,z),(0,5.56,z),.045,metal);beam(m,(0,5.56,z),(2.64,3.45,z),.045,metal)
taper(m,0,4.62,-.9,.8,.8,.8,.8,1.1,stone_dark,8);taper(m,0,5.72,-.9,.94,.94,.63,.63,.32,edge,8)
for i in range(4):
 t=i*math.pi/2;box(m,.48*math.cos(t),6.04,-.9+.48*math.sin(t),.25,.65,.25,stone)
taper(m,0,6.69,-.9,.75,.75,.1,.1,.9,(.14,.20,.21),8);taper(m,0,7.59,-.9,.12,.12,0,0,.5,brass,6)
for x in [-1.85,1.85]:
 box(m,x,1.0,2.60,.55,1.65,.035,blue);box(m,x,1.62,2.64,.10,.55,.025,brass)
save(m,"hearth")
# Ruins with chipped masonry and tilted broken lintel. Unit footprint 1m on file.
m=[];rng=random.Random(813)
box(m,0,0,0,.92,.16,.90,stone_dark)
for row in range(4):
 for j in range(3):
  if row>=2 and j==2:continue
  x=(j-1)*.27+(row%2)*.04
  shade=rng.uniform(-.035,.035);k=tuple(v+shade for v in stone)
  box(m,x,.16+row*.23,0,.25,.215,.44,k)
beam(m,(-.40,1.12,-.12),(.42,.88,.13),.115,edge,5)
taper(m,.25,.13,.31,.16,.13,.06,.05,.22,stone_dark,5);save(m,"ruin")
# Humanoids with distinct boots, elbows, shoulder layering, helmet and equipment.
def person(name, guard):
 m=[];coat=blue if guard else cloth;leather=(.28,.19,.11)
 for sign in (-1,1):
  x=sign*.125
  box(m,x,0,.03,.20,.21,.33,black);beam(m,(x,.2,0),(x,.64,.0),.095,leather if not guard else metal)
  beam(m,(x,.62,0),(x,.99,0),.115,coat)
 taper(m,0,.75,0,.29,.20,.21,.145,.32,coat,8)
 taper(m,0,1.04,0,.22,.15,.28,.19,.39,metal if guard else coat,8)
 taper(m,0,1.43,0,.15,.14,.15,.14,.15,leather,8)
 taper(m,0,1.56,0,.16,.15,.15,.14,.21,(.55,.37,.25),8)
 if guard:
  taper(m,0,1.62,0,.18,.18,.17,.17,.18,metal,8);taper(m,0,1.79,0,.17,.17,.04,.05,.16,metal,8)
  box(m,0,1.68,.172,.23,.05,.025,black)
  box(m,0,1.73,.17,.045,.15,.06,brass)
 else:
  taper(m,0,1.67,0,.19,.18,.12,.11,.21,leather,8)
  box(m,0,1.59,.145,.20,.075,.025,(.48,.35,.24))
 for sign in (-1,1):
  shoulder=(sign*.29,1.36,0);elbow=(sign*.34,1.07,.04);hand=(sign*.36,.91,.16)
  beam(m,shoulder,elbow,.085,coat);beam(m,elbow,hand,.075,metal if guard else leather)
  taper(m,sign*.28,1.30,0,.14,.14,.07,.07,.18,metal if guard else coat,6)
  taper(m,sign*.36,.86,.16,.06,.07,.07,.07,.10,(.52,.36,.25),6)
 box(m,0,.99,.02,.46,.085,.33,leather);box(m,0,.99,.20,.10,.09,.04,brass)
 if guard:
  beam(m,(.37,.82,.16),(.38,1.9,.19),.035,metal,4);beam(m,(.25,1.05,.17),(.49,1.05,.17),.025,brass)
  box(m,-.38,.71,.22,.29,.52,.085,metal)
  taper(m,-.38,.93,.28,.065,.045,0,0,.10,brass,6)
 else:
  beam(m,(.38,.55,.16),(.37,1.65,.21),.035,wood)
  beam(m,(.21,1.61,.21),(.52,1.61,.21),.055,metal,5)
  box(m,0,1.04,-.24,.32,.5,.18,leather)
 save(m,name)
person("roadwarden",True);person("salvager",False)
