#!/usr/bin/env python3
"""Original hand-authored asymmetric pigment mask + editable map PNGs.
No external images, sound or texture samples. GIMP source combines maps.
The native texture rows are RGBA8 and follow the project's V=0 row convention.
"""
from pathlib import Path
import struct
import numpy as np
from PIL import Image

root = Path(__file__).resolve().parent
size = 128
y, x = np.mgrid[0:size, 0:size]
x = (x + .5) / size * 2 - 1
y = (y + .5) / size * 2 - 1
xc, yc = x + .08, y - .05
ang = np.arctan2(yc, xc)
r = np.hypot(xc * .91, yc * 1.18)
edge = .53 + .05*np.sin(3*ang+.4) + .09*np.cos(5*ang-.9) + .032*np.sin(9*ang+1.6)
mask = np.clip((edge-r)*44+.5, 0, 1)
# Deliberately asymmetric authored lobes and droplets, not random uniform dots.
for cx, cy, rx, ry, theta in [(.37,-.29,.21,.115,-.6),(-.39,.31,.16,.09,.8),(.55,.35,.095,.048,.4),
                            (-.62,-.22,.056,.031,-.25),(.67,-.11,.042,.026,-.2),(-.21,-.68,.065,.037,.9),
                            (.09,.77,.038,.023,.1),(.48,.62,.045,.022,.7),(-.71,.12,.028,.018,.5)]:
    xx=(x-cx)*np.cos(theta)+(y-cy)*np.sin(theta)
    yy=-(x-cx)*np.sin(theta)+(y-cy)*np.cos(theta)
    dist=np.hypot(xx/rx,yy/ry)
    mask=np.maximum(mask,np.clip((1-dist)*7+.5,0,1))
pigment = .5+.17*np.sin(6*x+2*y)+.12*np.cos(9*y-4*x)+.07*np.sin(18*x+14*y)
edge_dark = (1-mask)*.16
albedo=np.stack([.27+.11*pigment-edge_dark*.3,.036+.027*pigment,.028+.018*pigment,mask],axis=-1)
# Broad drying skin ridges and finer streaks; subtle tangent relief.
height=mask*(.46+.085*np.sin(12*x+3*y)+.04*np.cos(31*x-12*y))
dy,dx=np.gradient(height);normal=np.stack([-dx*1.1,-dy*1.1,np.ones_like(dx)],axis=-1);normal/=np.linalg.norm(normal,axis=-1)[...,None]
normal=np.concatenate([normal*.5+.5,np.ones((*mask.shape,1))],axis=-1)
rough=.68+.19*pigment+.03*np.cos(14*y+8*x)
orm=np.stack([.91+.08*pigment,rough,np.zeros_like(mask),np.ones_like(mask)],axis=-1)
for name, data in [('albedo',albedo),('normal',normal),('orm',orm)]:
    rgba=np.round(np.clip(data,0,1)*255).astype(np.uint8)
    image=Image.fromarray(rgba,'RGBA');image.save(root/f'stain_{name}.png')
    path=root.parent/'assets'/'textures'/f'stain_{name}.tex'
    path.write_bytes(struct.pack('<II',size,size)+rgba.tobytes())
