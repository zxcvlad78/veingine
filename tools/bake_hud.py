#!/usr/bin/env python3
"""Pack unmodified Lorc icon silhouettes and DejaVu glyph masks into one R8 atlas."""
from pathlib import Path
import struct
import subprocess
import io
from PIL import Image, ImageFont, ImageDraw

root=Path(__file__).resolve().parents[1]/"assets/ui"
size=1024
font_size=32
font=ImageFont.truetype(str(root/"source/DejaVuSans.ttf"),font_size)
atlas=Image.new("L",(size,size),0)
atlas.putpixel((0,0),255)
draw=ImageDraw.Draw(atlas)
x,y,row=2,2,0
entries=[]
def allocate(w,h):
    global x,y,row
    if x+w+2>=size:x=2;y+=row+2;row=0
    if y+h+2>=size:raise ValueError("atlas full")
    pos=(x,y);x+=w+2;row=max(row,h);return pos
for code in list(range(32,127))+list(range(0x400,0x500)):
    char=chr(code); left,top,right,bottom=font.getbbox(char,anchor="ls")
    w,h=max(1,right-left),max(1,bottom-top);gx,gy=allocate(w,h)
    draw.text((gx-left,gy-top),char,font=font,fill=255,anchor="ls")
    entries.append(f"glyph {code} {gx} {gy} {w} {h} {left} {top} {font.getlength(char):.4f}")
for p in sorted((root/"source/icons").glob("*.svg")):
    png=subprocess.check_output(["rsvg-convert","-w","64","-h","64",str(p)])
    icon=Image.open(io.BytesIO(png)).convert("L");ix,iy=allocate(64,64);atlas.paste(icon,(ix,iy))
    entries.append(f"icon {p.stem} {ix} {iy} 64 64")
(root/"hud.rta").write_bytes(struct.pack("<4sII",b"RTA1",size,size)+atlas.tobytes())
(root/"hud.meta").write_text(f"{font_size} {font.getmetrics()[0]}\n"+"\n".join(entries)+"\n")
print(len(entries),"glyphs/icons",size,"square atlas")
