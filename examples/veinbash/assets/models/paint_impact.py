#!/usr/bin/env python3
"""Original painterly dust, mineral, bark, and leaf impact sprite studies.
No sampled photographs, baked lighting, or external images. A padded atlas is
exported from the editable GIMP master. Coordinates match native GL UV rows.
"""
from pathlib import Path
import math
import sys
import numpy as np
from PIL import Image, ImageDraw

TILE=128;W=512;H=256
Y,X=np.mgrid[0:TILE,0:TILE].astype(np.float32)
rng=np.random.default_rng(763907)

def field(n):
    v=np.rint(rng.random((n,n))*255).astype(np.uint8)
    return np.asarray(Image.fromarray(v).resize((TILE,TILE),Image.Resampling.BICUBIC),dtype=np.float32)/255

def dust(variant):
    density=np.zeros((TILE,TILE),dtype=np.float32)
    # Overlapping soft, irregular billows with warmer mineral pigment in the
    # compact parts. Density tapers without a visible rectangular edge.
    for i in range(10):
        theta=2*math.pi*i/10+rng.uniform(-.25,.25)
        radius=rng.uniform(8,27)
        cx=63+math.cos(theta)*radius;cy=63+math.sin(theta)*radius
        rx=rng.uniform(12,21);ry=rng.uniform(10,22)
        p=np.exp(-.5*((X-cx)/rx)**2-.5*((Y-cy)/ry)**2)*rng.uniform(.24,.56)
        density=1-(1-density)*(1-p)
    fine=.55*field(9)+.45*field(19)
    opacity=np.clip((density-.25)*1.5,0,1)*(.48+.52*fine)
    # Fully transparent at all tile margins; no neighbouring tile leakage at
    # normal mip levels, and no dark RGB fringe in the painted silhouette.
    d=np.minimum.reduce((X,Y,127-X,127-Y))
    fade=np.clip((d-8)/11,0,1);fade=fade*fade*(3-2*fade)
    opacity*=fade
    base=(173+34*field(5)+17*fine)
    rgb=np.stack((base,base*(.94+.015*variant),base*(.86+.03*variant)),axis=-1)
    return np.dstack((np.clip(rgb,0,255),opacity*220)).astype(np.uint8)

def chip(points,base,accent,detail):
    mask=Image.new('L',(TILE*4,TILE*4))
    ImageDraw.Draw(mask).polygon([(round(x*4),round(y*4)) for x,y in points],fill=255)
    a=np.asarray(mask.resize((TILE,TILE),Image.Resampling.LANCZOS),dtype=np.float32)
    n=.60*field(7)+.40*field(17)
    tone=.86+.25*n
    color=np.asarray(base,dtype=np.float32)[None,None,:]*tone[...,None]
    # Pigment veins follow material grain; purely colour, not painted sun.
    if detail=="wood":
        grain=(np.sin(X*.13+Y*.06+field(7)*6)*.5+.5)**4
    elif detail=="leaf":
        grain=np.exp(-((X-64+(Y-64)*.21)/2.8)**2)
    else:
        grain=field(8)**5
    color=color*(1-grain[...,None]*.3)+np.asarray(accent)*grain[...,None]*.3
    return np.dstack((np.clip(color,0,255),a)).astype(np.uint8)

tiles=[
 dust(0),dust(1),
 chip([(27,48),(42,23),(79,17),(106,41),(94,83),(72,109),(30,99)],(113,108,94),(179,164,132),"stone"),
 chip([(23,77),(39,30),(72,15),(111,52),(91,108),(51,101)],(133,118,92),(185,153,106),"stone"),
 chip([(20,92),(47,38),(91,14),(109,36),(74,104)],(123,86,45),(185,145,85),"wood"),
 chip([(25,89),(38,55),(69,29),(106,21),(93,74),(57,104)],(113,81,44),(178,132,73),"wood"),
 chip([(22,84),(30,57),(51,38),(105,18),(93,58),(70,92),(43,109)],(93,117,43),(151,154,81),"leaf"),
 chip([(25,96),(35,50),(77,20),(108,26),(85,75),(54,109)],(103,125,49),(160,162,85),"leaf"),
]
names=("dust-a","dust-b","stone-a","stone-b","wood-a","wood-b","leaf-a","leaf-b")

out=Path(sys.argv[1]);out.mkdir(parents=True,exist_ok=True)
atlas=np.zeros((H,W,4),dtype=np.uint8)
for i,(tile,name) in enumerate(zip(tiles,names)):
    row,col=divmod(i,4); y,x=row*TILE,col*TILE
    atlas[y:y+TILE,x:x+TILE]=tile
    layer=np.zeros_like(atlas);layer[y:y+TILE,x:x+TILE]=tile
    Image.fromarray(layer).save(out/(name+".png"))
Image.fromarray(atlas).save(out/"impact-atlas.png")
