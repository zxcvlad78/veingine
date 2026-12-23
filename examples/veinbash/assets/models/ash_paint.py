"""Original 4x4 coarse stroke atlas. PNGs are editable Blender pack sources."""
import math, struct
from pathlib import Path
import numpy as np
from PIL import Image,ImageDraw,ImageFilter
ROOT=Path(__file__).resolve().parent
T=128
maps={k:Image.new("RGBA",(T*4,T*4)) for k in ("albedo","orm","normal")}
# charcoal mantle, coarse silver flanks, throat, warm ash leg, nose, inner ear,
# golden-brown iris, bone teeth, gums, deep fur, pads, whisker roots.
palette=[((70,65,58),(112,104,89),(46,42,38),234),
 ((122,113,96),(164,152,127),(78,69,57),236),
 ((156,141,112),(185,168,132),(101,84,66),237),
 ((90,77,64),(127,110,86),(55,48,41),233),
 ((41,35,32),(60,50,45),(26,24,24),158),
 ((100,70,61),(126,87,74),(49,39,39),226),
 ((173,113,35),(223,166,63),(79,49,19),143),
 ((174,153,119),(212,195,154),(104,82,60),185),
 ((74,43,38),(121,67,55),(45,27,25),172),
 ((57,51,48),(94,83,74),(36,33,32),237),
 ((52,43,39),(72,61,51),(33,29,28),222),
 ((126,107,82),(158,138,108),(75,64,52),231)]
strokes=[(11,10,6,40),(29,3,17,49),(39,7,30,66),(54,1,39,49),(65,9,47,83),
         (83,18,61,96),(103,7,80,74),(121,6,98,63),(127,24,106,82),
         (13,55,2,107),(35,46,16,104),(55,62,38,124),(79,75,64,123),
         (100,70,90,120),(123,81,109,125)]
for i in range(16):
    base,high,deep,rough=palette[i%len(palette)]
    tile=Image.new("RGB",(T,T),base); height=Image.new("L",(T,T),126)
    draw=ImageDraw.Draw(tile); relief=ImageDraw.Draw(height)
    if i in (0,1,2,3,9,11):
        for j,(x0,y0,x1,y1) in enumerate(strokes):
            dx=((i*13+j*3)%11)-5
            width=2+(j%4); delta=(j%3)*.10+.28
            pigment=high if j%3!=1 else deep
            c=tuple(round(b+(p-b)*delta) for b,p in zip(base,pigment))
            q=((x0+dx,y0),(round(.65*x0+.35*x1)+dx,round(.53*y0+.47*y1)),(x1+dx,y1))
            draw.line(q,fill=c,width=width)
            relief.line(q,fill=142 if j%3!=1 else 112,width=width)
        tile=tile.filter(ImageFilter.GaussianBlur(1.1))
        height=height.filter(ImageFilter.GaussianBlur(1.65))
    else:
        draw.ellipse((9,18,116,111),fill=tuple(round((3*b+h)/4) for b,h in zip(base,high)))
        tile=tile.filter(ImageFilter.GaussianBlur(10))
    dx,dy=np.gradient(np.asarray(height,dtype=np.float32)/255.)
    vec=np.stack((-dy*.9,dx*.9,np.ones_like(dy)),axis=2)
    vec/=np.linalg.norm(vec,axis=2,keepdims=True)
    normal=Image.fromarray(np.uint8(np.clip((vec*.5+.5)*255,0,255)),"RGB")
    at=((i%4)*T,(3-i//4)*T)
    # Texture image starts at its upper-left; UV and native pixels encode lower-left consistently.
    for k,data in (("albedo",tile),("orm",Image.new("RGB",(T,T),(245,rough,0))),("normal",normal)):
        maps[k].paste(data.convert("RGBA"),at)
for k,im in maps.items():
    p=ROOT/f"ash_wolf_{k}"
    im.save(p.with_suffix(".png"))
    p.with_suffix(".tex").write_bytes(struct.pack("<2I",*im.size)+im.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes())
