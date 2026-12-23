#!/usr/bin/env python3
"""Original semi-stylized flowing water pigment/relief sheets for GIMP.
World-normalized UVs; broad blue channels, quiet stretched ripples and
small capillary relief. No reference pixels used."""
from pathlib import Path
import math
import sys
import numpy as np
from PIL import Image

SIZE=512
y,x=np.mgrid[0:SIZE,0:SIZE].astype(np.float32)/SIZE
rng=np.random.default_rng(37491)

def noise(nx,ny):
    grid=rng.random((ny,nx),dtype=np.float32)
    xx=x*nx;yy=y*ny
    i=np.floor(xx).astype(np.int32)%nx;j=np.floor(yy).astype(np.int32)%ny
    u=xx%1;v=yy%1;u=u*u*(3-2*u);v=v*v*(3-2*v)
    a=grid[j,i]*(1-u)+grid[j,(i+1)%nx]*u
    b=grid[(j+1)%ny,i]*(1-u)+grid[(j+1)%ny,(i+1)%nx]*u
    return a*(1-v)+b*v

broad=noise(36,18)*.65+noise(72,40)*.35
warp=(noise(31,17)-.5)
ripple=np.sin(math.tau*(x*92+y*29+warp*.9))*.55
ripple+=np.sin(math.tau*(x*57-y*41+warp*.65))*.28
ripple+=np.sin(math.tau*(x*127+y*63))*.17
crest=np.maximum(0,(ripple-.28)/.72)**1.8
tone=np.clip(.34+broad*.57+ripple*.09+crest*.14,0,1)
deep=np.array([19,37,77],dtype=np.float32)
light=np.array([62,108,151],dtype=np.float32)
pigment=deep+(light-deep)*tone[...,None]
rough=255*np.clip(.10+.22*broad+.035*np.abs(ripple)-.03*crest,.08,.36)
ao=np.full_like(rough,255) # open water has no baked occluding geometry
height=ripple*.12+(broad-.5)*.11
dx=(np.roll(height,-1,axis=1)-np.roll(height,1,axis=1))*.5
dy=(np.roll(height,-1,axis=0)-np.roll(height,1,axis=0))*.5
normal=np.dstack((-dx*.65,-dy*.65,np.ones_like(dx)))
normal/=np.linalg.norm(normal,axis=2,keepdims=True)
def rgba(rgb):
    return np.dstack((np.clip(np.rint(rgb),0,255).astype(np.uint8),np.full((SIZE,SIZE),255,dtype=np.uint8)))
out=Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
for name,data in {"albedo":pigment,"orm":np.dstack((ao,rough,np.zeros_like(ao))),"normal":(normal*.5+.5)*255}.items():
    Image.fromarray(rgba(data),"RGBA").save(out/f"vein_water_{name}.png")
