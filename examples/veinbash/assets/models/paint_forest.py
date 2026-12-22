#!/usr/bin/env python3
"""Original botanical brush construction for GIMP forest material atlas.

Atlas tiles: bark, branch, needle spray, grass tuft. Botanical sheets borrow
the *shape/palette relationships* of the user's references, never their pixels.
Native UV y=0 addresses first image row: sprig roots are at low y.
"""
from pathlib import Path
import math
import sys
import numpy as np
from PIL import Image, ImageDraw

SIZE = 1024
TILE = SIZE // 2
PAD = 8
N = TILE - 2*PAD
MAPS = ("albedo", "orm", "normal")
Y,X = np.mgrid[0:N,0:N].astype(np.float32)/(N-1)
rng = np.random.default_rng(81517)

def field(nx,ny):
    g = rng.random((ny,nx),dtype=np.float32)
    xx,yy = X*nx,Y*ny
    i,j = np.floor(xx).astype(np.int32)%nx,np.floor(yy).astype(np.int32)%ny
    s,t = xx%1,yy%1
    s,t = s*s*(3-2*s),t*t*(3-2*t)
    a = g[j,i]*(1-s)+g[j,(i+1)%nx]*s
    b = g[(j+1)%ny,i]*(1-s)+g[(j+1)%ny,(i+1)%nx]*s
    return (a*(1-t)+b*t).astype(np.float32)

def rgba(c,a=255):
    c=np.clip(c,0,255).astype(np.uint8)
    if np.ndim(a)==0: a=np.full(c.shape[:2],a,dtype=np.uint8)
    return np.dstack((c,a.astype(np.uint8)))

def relief(h, strength):
    dy,dx=np.gradient(h)
    v=np.dstack((-dx*strength,-dy*strength,np.ones_like(h)))
    v/=np.linalg.norm(v,axis=2,keepdims=True)
    return rgba((v*.5+.5)*255)

def bark(branch=False):
    broad=field(8,3)*.65+field(15,6)*.35
    warp=(field(5,7)-.5)*.045
    strips=field(38 if branch else 23,4)
    phase=(X+warp)*(18 if branch else 12)+strips*.45
    furrow=np.maximum(0,np.cos(phase*math.tau))**8
    split=field(18,28)
    surface=np.clip(.55+.35*broad-.23*furrow+(split-.5)*.12,0,1)
    pigment=surface[...,None]
    low=np.array((57,37,23) if branch else (60,37,21))
    high=np.array((143,98,57) if branch else (154,109,66))
    c=low+(high-low)*pigment
    c+=(field(62,23)-.5)[...,None]*12
    rough=205+28*surface-15*furrow
    ao=244-36*furrow
    orm=rgba(np.dstack((ao,rough,np.zeros_like(ao))))
    return rgba(c),orm,relief(surface,18 if branch else 30)

# Work at 2x for anti-aliased needle tips, fine brush silhouettes and grass blades.
S=N*2
def pix(p): return tuple(int(q*S) for q in p)
def line(draw,points,color,width):
    draw.line([pix(p) for p in points],fill=color,width=max(1,int(width*S)),joint="curve")
def polygon(draw,points,color):
    draw.polygon([pix(p) for p in points],fill=color)
def blade(draw,start,end,width,c,bend=.0):
    a=np.array(start);b=np.array(end);v=b-a
    l=np.linalg.norm(v)
    if l<=0: return
    n=np.array([-v[1],v[0]])/l
    m=a+v*.52+n*bend
    polygon(draw,[a-n*width*.3,m-n*width*.62,b,m+n*width*.62,a+n*width*.3],c)
    # central stroke only on thick blades, not high frequency noise
    if width>.009:
        light=tuple(min(255,int(q*1.12+3)) for q in c[:3])+(255,)
        polygon(draw,[a,m+n*width*.12,b,m+n*width*.36],light)

def foliage(grass=False):
    base=(38,88,24,0) if grass else (27,65,33,0)
    image=Image.new("RGBA",(S,S),base)
    d=ImageDraw.Draw(image)
    if grass:
        # Broadly fan-shaped tuft with curved tapered blades. Bases overlap,
        # outer blades arch outward, interior tips are tall and irregular.
        for _ in range(82):
            speed=float(rng.uniform(.25,.91))
            u=float(rng.uniform(.11,.89))
            x=float(rng.uniform(.38,.62))
            y=float(rng.uniform(.075,.145))
            end=(u,y+speed*.91)
            v=float(rng.uniform(.0,1.0))
            c=(int(34+58*v),int(87+84*v),int(16+26*v),255)
            blade(d,(x,y),end,float(rng.uniform(.010,.037)),c,float(rng.uniform(-.10,.10)))
    else:
        # Central twig with tiered feathery branchlets in three depth/value
        # families. End of each frond has overlapping slim pointed needles;
        # individual needle silhouette breaks the gross, readable spray.
        line(d,[(.5,.06),(.485,.3),(.515,.57),(.49,.94)],(101,67,35,255),.014)
        for layer in range(3):
            for k in range(10):
                y=.13+k*.074+float(rng.uniform(-.014,.014))
                center=.5+float(rng.uniform(-.018,.018))
                for side in (-1,1):
                    reach=(.41*(1-y)**.78+.045)*float(rng.uniform(.74,1.07))
                    rise=float(rng.uniform(.085,.18))*(1-y)**.55
                    a=np.array((center,y));b=np.array((np.clip(center+side*reach,.035,.965),min(.96,y+rise)))
                    if layer==0: c0=(24,67,36)
                    elif layer==1: c0=(35,91,36)
                    else: c0=(52,111,39)
                    line(d,[a,a*.48+b*.52,b],tuple(c0)+(255,),.010)
                    for j in range(16):
                        t=(j+.6)/17
                        p=a*(1-t)+b*t
                        # Needles radiate in asymmetric forward-pointing fans.
                        for sign in (-1,1):
                            v=float(rng.uniform(.0,1.0))
                            l=(.080*(1-.55*t))*float(rng.uniform(.68,1.38))
                            q=p+np.array((side*l*.55,sign*l*.85+.030))
                            q=np.clip(q,.024,.973)
                            c=(int(c0[0]+v*35),int(c0[1]+v*53),int(c0[2]+v*15),255)
                            blade(d,p,q,float(rng.uniform(.006,.015)),c,float(rng.uniform(-.006,.006)))
        for k in range(21):
            y=.69+k*.012
            x=.5+float(rng.uniform(-.012,.012))
            side=(-1)**k
            blade(d,(x,y),(x+side*.075*(1-y),min(.974,y+.09)),.011,(55,115,41,255))
    result=np.asarray(image.resize((N,N),Image.Resampling.LANCZOS)).copy()
    a=result[:,:,3]
    # Fill invisible RGB with palette colour (avoid black mip fringe).
    result[a==0,:3]=base[:3]
    if grass:
        ao=232+field(17,11)*16; rough=195+field(15,9)*35
    else:
        ao=219+field(17,11)*27; rough=197+field(15,9)*35
    orm=rgba(np.dstack((ao,rough,np.zeros_like(ao))))
    # Subtle vein relief, not opaque silhouettes in normal or ORM.
    h=field(35,26)*.07
    return result,orm,relief(h,12)

def main(path):
    out=Path(path);out.mkdir(parents=True,exist_ok=True)
    a=[np.empty((SIZE,SIZE,4),dtype=np.uint8) for _ in MAPS]
    for index,maps in enumerate((bark(),bark(True),foliage(),foliage(True))):
        y,x=divmod(index,2)
        for i,m in enumerate(maps):
            a[i][y*TILE:(y+1)*TILE,x*TILE:(x+1)*TILE]=np.pad(m,((PAD,PAD),(PAD,PAD),(0,0)),mode="edge")
    for name,p in zip(MAPS,a):
        Image.fromarray(p).save(out/f"vein_forest_{name}.png")

if __name__=="__main__":
    if len(sys.argv)!=2: raise SystemExit("usage: paint_forest.py <work dir>")
    main(sys.argv[1])
