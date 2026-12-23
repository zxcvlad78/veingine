"""Grade the newly rendered original scene into a legible native menu texture.
Run python3 grade_menu_backdrop.py OUTPUT_DIR (Pillow + NumPy).
Native RGBA8 rows top-to-bottom, matching existing authored UI atlas.
"""
from pathlib import Path
from PIL import Image
import numpy as np
import struct,sys
out=Path(sys.argv[1])
im=Image.open(out/"menu_backdrop_raw.png").convert("RGBA")
w,h=im.size
assert (w,h)==(1536,1024)
pixels=np.asarray(im).copy()
u,v=np.meshgrid((np.arange(w,dtype=np.float32)+.5)/w,(np.arange(h,dtype=np.float32)+.5)/h)
# Central open visual field receives a softly tapered shade; no text/buttons
# are baked; actual labels remain responsive, localized ECS UI.
center=np.exp(-((u-.5)/.22)**4-((v-.52)/.36)**4)
edges=np.clip(((u-.5)/.73)**2+((v-.5)/.75)**2,0,1)
gain=(1-.32*center)*(1-.19*edges)
rgb=pixels[:,:,:3].astype(np.float32)/255
# Operate in linear light and encode to display sRGB afterwards.
rgb=np.where(rgb<=.04045,rgb/12.92,((rgb+.055)/1.055)**2.4)
rgb*=gain[:,:,None]
rgb=np.where(rgb<=.0031308,12.92*rgb,1.055*np.maximum(rgb,0)**(1/2.4)-.055)
pixels[:,:,:3]=np.clip(np.rint(rgb*255),0,255).astype(np.uint8)
pixels[:,:,3]=255
final=Image.fromarray(pixels,"RGBA")
final.save(out/"menu_backdrop.png")
(out/"menu_backdrop.tex").write_bytes(struct.pack("<II",w,h)+final.tobytes())
print("native RGBA8",w,h,(out/"menu_backdrop.tex").stat().st_size)
