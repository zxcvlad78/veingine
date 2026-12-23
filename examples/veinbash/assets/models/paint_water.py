#!/usr/bin/env python3
"""Original green-blue river pigments and relief masks for editable GIMP XCF.

World-normalized UVs over the authored 144x112m basin. Flow is chiefly along
V, with gently bent, interrupted anisotropic crests rather than periodic
painted stripes. Roughness, normal relief and subtle pigment cues derive from
related fields. No external reference pixels or baked directional light.
"""
from pathlib import Path
import sys
import numpy as np
from PIL import Image

SIZE=512
N=SIZE-1
WORLD_METRES=(144.0,112.0) # authored basin size for pigment/roughness UVs
# The animated tangent-normal image is tiled 14 and 23 times at runtime.
# Use a representative 18 repeats (near their geometric mean), so the
# source derivative corresponds to an 8 x 6.22 metre patch, not the entire
# basin. Heights describe centimetre-scale surface wavelets; the wider
# base-colour/ORM UVs remain unchanged.
NORMAL_REFERENCE_REPEATS=18.0
NORMAL_TILE_METRES=tuple(m/NORMAL_REFERENCE_REPEATS for m in WORLD_METRES)
HEIGHT_MAX_M=.065
y,x=np.mgrid[0:N,0:N].astype(np.float32)/N
rng=np.random.default_rng(37491)


def smooth(a,lo,hi):
    t=np.clip((a-lo)/(hi-lo),0.,1.);return t*t*(3.-2.*t)


def noise(nx,ny,u=x,v=y):
    """Independent periodic lattices, with optional toroidal warp."""
    grid=rng.random((ny,nx),dtype=np.float32)
    xx=(u%1.)*nx;yy=(v%1.)*ny
    i=np.floor(xx).astype(np.int32)%nx;j=np.floor(yy).astype(np.int32)%ny
    a=xx%1.;b=yy%1.;a=a*a*(3.-2.*a);b=b*b*(3.-2.*b)
    lo=grid[j,i]*(1.-a)+grid[j,(i+1)%nx]*a
    hi=grid[(j+1)%ny,i]*(1.-a)+grid[(j+1)%ny,(i+1)%nx]*a
    return lo*(1.-b)+hi*b


# Longitudinal flow creates softly irregular stretches several metres long;
# broad masked wavelets resolve across a clearing without turning into bands.
broad=.62*noise(13,9)+.38*noise(26,13)
bend=(noise(12,9)-.5)*.010+(noise(29,14)-.5)*.004
u=(x+bend)%1.
flow=.61*noise(55,12,u,y)+.39*noise(92,23,u,y)
wave=.58*noise(108,43,u,y)+.42*noise(154,69,u,y)
capillary=noise(184,115,u,y)
# A thin curved crest is visible only in isolated turbulent pockets, fading
# smoothly at each end. It is not a pattern of uniform sine wave stripes.
field=noise(83,24,u,y)
pockets=smooth(noise(48,31,u,y),.35,.76)
crest=(1.-smooth(abs(field-.54),.028,.24))*pockets

# Slight silt/plant tint in shallow water; separate authored depth multiplier
# belongs to scenario data. No multiplied lighting or opaque highlights.
tone=np.clip(.46+.42*(broad-.5)+.19*(flow-.5)+.075*(wave-.5)+.13*crest,0.,1.)
shade=np.array([28.,51.,47.],dtype=np.float32)
light=np.array([81.,116.,106.],dtype=np.float32)
pigment=shade+(light-shade)*tone[...,None]
pigment+=crest[...,None]*np.array([8.,11.,10.],dtype=np.float32)
# Open flowing freshwater is dielectric, moderate varying roughness, AO=1
# because the texture contains no baked occluding geometry.
rough=255*np.clip(.205+.135*(flow-.5)+.064*(wave-.5)+.025*(capillary-.5)-.048*crest,.10,.34)
ao=np.full_like(rough,255.)
# Actual centimetre-scale reference wave relief with two spatial scales and
# intermittent crests. Use the representative *tiled* metre spacing for
# central differences. Slightly smaller amplitude avoids an unrealistically
# steep surface at the finest ripples; no arbitrary normal-channel boost.
height=.030+.024*(wave-.5)+.013*(flow-.5)+.0085*(capillary-.5)+.013*crest
height=np.clip(height,0.,HEIGHT_MAX_M)
dx=(np.roll(height,-1,axis=1)-np.roll(height,1,axis=1))/(2.*NORMAL_TILE_METRES[0]/N)
dy=(np.roll(height,-1,axis=0)-np.roll(height,1,axis=0))/(2.*NORMAL_TILE_METRES[1]/N)
normal=np.dstack((-dx,-dy,np.ones_like(dx)))
normal/=np.linalg.norm(normal,axis=2,keepdims=True)


def rgba(rgb):
    if rgb.ndim==2:rgb=np.repeat(rgb[...,None],3,axis=-1)
    core=np.dstack((np.clip(np.rint(rgb),0,255).astype(np.uint8),np.full((N,N),255,dtype=np.uint8)))
    # Inclusive opposing-edge duplicate for strict identical wrap edges in
    # the exported 512-square runtime textures, including normal and ORM.
    return np.pad(core,((0,1),(0,1),(0,0)),mode='wrap')


if __name__=='__main__':
    if len(sys.argv)!=2:raise SystemExit('usage: paint_water.py OUTPUT_DIRECTORY')
    out=Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
    maps={'albedo':pigment,'orm':np.dstack((ao,rough,np.zeros_like(ao))),
          'normal':(normal*.5+.5)*255,'height_source':height/HEIGHT_MAX_M*255,
          'flow_source':crest*255}
    for name,data in maps.items():Image.fromarray(rgba(data),'RGBA').save(out/f'vein_water_{name}.png')
