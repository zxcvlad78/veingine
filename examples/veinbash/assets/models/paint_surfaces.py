#!/usr/bin/env python3
"""Original Veinbash material art, reproducible from authored masks and strokes.

No third-party imagery. Base colour is sRGB; ORM, tangent normal and team mask
are linear RGBA8. Tiles are painterly material studies, not baked lighting.
"""
from pathlib import Path
import math
import random
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = None # Explicit temporary PNG source directory in main.
STRIDE, BORDER, SIDE = 128, 4, 4
TILE = STRIDE - BORDER * 2
MATERIALS = (
    "masonry", "basalt", "limestone", "timber",
    "steel", "brass", "team_cloth", "leather",
    "black_iron", "slate", "skin", "banner",
    "copper", "rag", "door", "ash_stone",
)


def low_noise(size, cells, rng, amplitude):
    """Broad irregular brush mass instead of high-frequency grain."""
    values = np.asarray([rng.randint(0, 255) for _ in range(cells * cells)],
                        dtype=np.uint8).reshape((cells, cells))
    smooth = Image.fromarray(values).resize((size, size), Image.Resampling.BICUBIC)
    return (np.asarray(smooth, dtype=np.float32) / 255.0 - 0.5) * amplitude


def blank(size, colour, rough, metallic, seed):
    rng = random.Random(seed)
    noise = low_noise(size, 5, rng, 30) + low_noise(size, 11, rng, 12)
    colour_map = np.asarray(colour, dtype=np.float32)[None, None, :] + noise[:, :, None]
    col = Image.fromarray(np.clip(colour_map, 0, 255).astype(np.uint8))
    height = Image.fromarray(np.clip(128 + noise * 0.48, 0, 255).astype(np.uint8))
    orm = np.empty((size, size, 4), dtype=np.uint8)
    orm[:, :, 0] = 235
    orm[:, :, 1] = np.clip(rough + noise * 0.4, 0, 255).astype(np.uint8)
    orm[:, :, 2] = metallic
    orm[:, :, 3] = 255
    return rng, col, height, Image.fromarray(orm), Image.new("L", (size, size), 0)


def rounded_block(x, y, w, h, rng):
    cut = rng.randint(2, 5)
    return [(x+cut,y), (x+w-cut,y), (x+w,y+cut), (x+w-rng.randint(0,2),y+h-cut),
            (x+w-cut,y+h), (x+cut,y+h), (x,y+h-cut), (x,y+cut)]


def vary(rgb, n):
    return tuple(max(0, min(255, int(v+n))) for v in rgb)


def masonry(kind, seed):
    colours = {"masonry": ((117, 121, 112), (50, 55, 53)),
               "basalt": ((74, 83, 80), (33, 39, 39)),
               "limestone": ((153, 150, 128), (74, 76, 65)),
               "ash_stone": ((101, 100, 91), (47, 46, 42))}
    stone, mortar = colours[kind]
    rng, col, height, orm, team = blank(TILE, mortar, 233, 0, seed)
    cd, hd, od = ImageDraw.Draw(col), ImageDraw.Draw(height), ImageDraw.Draw(orm)
    hd.rectangle((0,0,TILE,TILE), fill=70)
    od.rectangle((0,0,TILE,TILE), fill=(125,240,0,255))
    row_h = 30 if kind == "masonry" else 39
    brick_w = 55 if kind == "masonry" else 70
    for row, y in enumerate(range(-8, TILE, row_h)):
        for x in range(-brick_w // 2 if row % 2 else -8, TILE, brick_w):
            d = rng.randint(-13, 14)
            poly = rounded_block(x+2, y+2, brick_w-4, row_h-4, rng)
            base = vary(stone, d)
            cd.polygon(poly, fill=base)
            hd.polygon(poly, fill=168+rng.randint(-12,12))
            od.polygon(poly, fill=(228, rng.randint(192,233),0,255))
            # Edge wear and broad stone mineral veins; no directional cast shadow.
            cd.line(poly+[poly[0]], fill=vary(base, -13), width=2)
            cd.line([poly[0],poly[1],poly[2]], fill=vary(base, 12), width=1)
            hd.line(poly+[poly[0]], fill=116, width=2)
            for _ in range(2):
                sx,sy=x+rng.randint(8,brick_w-12), y+rng.randint(7,row_h-9)
                cd.line([(sx,sy),(sx+rng.randint(5,13),sy-2),(sx+rng.randint(14,22),sy+1)],
                        fill=vary(base,rng.choice([-8,9])),width=2)
            if rng.random() < .32:
                sx=x+rng.randint(9,brick_w-14)
                crack=[(sx,y+3),(sx-4,y+row_h//3),(sx+1,y+row_h//2),(sx-4,y+row_h-6)]
                cd.line(crack, fill=vary(base,-28),width=1)
                hd.line(crack,fill=108,width=1)
    # Large muted moss/dust accents, softened brush edges.
    overlay=Image.new("RGBA",(TILE,TILE), (0,0,0,0)); d=ImageDraw.Draw(overlay)
    for _ in range(7):
        x,y=rng.randint(0,TILE),rng.randint(0,TILE)
        r=rng.randint(7,18)
        d.ellipse((x-r,y-r//2,x+r,y+r//2),fill=(83,91,67,rng.randint(15,35)))
    col=Image.alpha_composite(col.convert("RGBA"),overlay.filter(ImageFilter.GaussianBlur(2))).convert("RGB")
    col=add_brush(col, rng, 8)
    return col,height,orm,team


def add_brush(col, rng, amount):
    v=np.asarray(col,dtype=np.float32)
    n=low_noise(col.width,7,rng,amount)+low_noise(col.width,3,rng,amount*1.4)
    return Image.fromarray(np.clip(v+n[:,:,None],0,255).astype(np.uint8))


def slate(seed):
    rng,col,height,orm,team=blank(TILE,(36,45,51),190,0,seed)
    cd,hd,od=ImageDraw.Draw(col),ImageDraw.Draw(height),ImageDraw.Draw(orm)
    for row,y in enumerate(range(-8,TILE,24)):
        for x in range(-17 if row%2 else -3,TILE,34):
            d=rng.randint(-14,14); base=vary((77,94,105),d)
            poly=[(x+2,y+2),(x+31,y+2),(x+32,y+19),(x+28,y+23),
                  (x+5,y+23),(x+1,y+18)]
            cd.polygon(poly,fill=base);hd.polygon(poly,fill=160+rng.randint(-8,8))
            od.polygon(poly,fill=(227,182+rng.randint(-13,23),0,255))
            cd.line([poly[3],poly[4]],fill=vary(base,16),width=2)
            cd.line([poly[2],poly[3],poly[4],poly[5]],fill=vary(base,-10),width=1)
            hd.line([poly[3],poly[4]],fill=120,width=2)
            if rng.random()<.30:
                cd.line([(x+7,y+6),(x+13,y+12),(x+11,y+17)],fill=vary(base,-22),width=1)
    return add_brush(col,rng,11),height,orm,team


def wood(kind, seed):
    base=(105,78,50) if kind=="timber" else (87,63,41)
    rng,col,height,orm,team=blank(TILE,base,221,0,seed)
    cd,hd,od=ImageDraw.Draw(col),ImageDraw.Draw(height),ImageDraw.Draw(orm)
    for x in range(0,TILE,30):
        colour=vary(base,rng.randint(-8,10))
        cd.rectangle((x+1,0,x+28,TILE),fill=colour)
        cd.line((x,0,x,TILE),fill=vary(base,-37),width=2)
        hd.line((x,0,x,TILE),fill=80,width=2)
        od.line((x,0,x,TILE),fill=(140,240,0,255),width=2)
        for j in range(5):
            xx=x+4+j*5+rng.randint(-1,1)
            points=[(xx+int(2*math.sin(y*.055+j)),y) for y in range(0,TILE+1,8)]
            cd.line(points,fill=vary(colour,rng.choice([-9,8])),width=1 if j%2 else 2)
            hd.line(points,fill=117+j*2,width=1)
        if rng.random()<.6:
            y=rng.randint(18,TILE-18)
            for r in (3,6,9):
                cd.ellipse((x+15-r//2,y-r,x+15+r//2,y+r),outline=vary(colour,-12+r),width=1)
            cd.line((x+15,y-4,x+15,y+4),fill=vary(colour,-25),width=2)
    if kind=="door":
        # Shallow weathering stains in the timber, not cast shadows.
        for _ in range(6):
            x,y=rng.randint(0,TILE),rng.randint(0,TILE)
            cd.line((x,y,x+rng.randint(-4,4),y+rng.randint(15,35)),fill=(70,47,29),width=1)
    return add_brush(col,rng,12),height,orm,team


def metal(kind, seed):
    base, rough, metallic = {
        "steel": ((141,151,154),126,222), "black_iron":((61,69,72),165,210),
        "brass":((169,124,62),139,221), "copper":((139,110,66),163,199),
    }[kind]
    rng,col,height,orm,team=blank(TILE,base,rough,metallic,seed)
    cd,hd,od=ImageDraw.Draw(col),ImageDraw.Draw(height),ImageDraw.Draw(orm)
    # Broad hammered lobes / oxidation; restrained marks survive top-down view.
    for _ in range(10):
        x,y=rng.randint(0,TILE),rng.randint(0,TILE);w,h=rng.randint(8,24),rng.randint(5,13)
        cd.ellipse((x-w,y-h,x+w,y+h),fill=vary(base,rng.randint(-12,12)))
    rust=(88,67,41) if kind in ("steel","black_iron") else (71,111,91)
    for _ in range(4):
        x,y=rng.randint(0,TILE),rng.randint(0,TILE)
        poly=[(x,y),(x+12,y-4),(x+20,y+4),(x+12,y+11),(x+2,y+8)]
        cd.polygon(poly,fill=vary(rust,rng.randint(-7,7)));hd.polygon(poly,fill=126)
        od.polygon(poly,fill=(210,204,55,255))
    for _ in range(9):
        x,y=rng.randint(4,TILE-6),rng.randint(4,TILE-6)
        end=(x+rng.randint(6,23),y-rng.randint(2,10))
        cd.line([(x,y),end],fill=vary(base,22),width=1)
        hd.line([(x,y),end],fill=110,width=1)
    return add_brush(col,rng,10),height,orm,team


def fabric(kind, seed):
    base,rough,mask={
        "team_cloth":((179,174,157),231,215), "banner":((202,192,166),218,237),
        "rag":((102,111,95),239,0), "leather":((112,76,45),218,0),
        "skin":((162,109,77),185,0)
    }[kind]
    rng,col,height,orm,team=blank(TILE,base,rough,0,seed)
    cd,hd,td=ImageDraw.Draw(col),ImageDraw.Draw(height),ImageDraw.Draw(team)
    if kind=="skin":
        return add_brush(col,rng,8),height,orm,team
    if mask:
        td.rectangle((0,0,TILE,TILE),fill=mask)
    # Broad sinuous folds, not a directional light baked into colour.
    for x in range(8,TILE+8,23):
        pts=[(x+int(4*math.sin(y*.045+x)),y) for y in range(0,TILE+1,6)]
        cd.line(pts,fill=vary(base,-11),width=4);hd.line(pts,fill=112,width=3)
    if kind in ("team_cloth","banner","leather","rag"):
        trim=vary(base,-29) if kind!="banner" else (129,104,57)
        cd.line((3,4,3,TILE-5),fill=trim,width=4)
        cd.line((TILE-4,4,TILE-4,TILE-5),fill=trim,width=4)
        cd.line((3,TILE-6,TILE-4,TILE-6),fill=trim,width=4)
        if mask:
            td.rectangle((0,0,5,TILE),fill=0);td.rectangle((TILE-6,0,TILE,TILE),fill=0)
            td.rectangle((0,TILE-8,TILE,TILE),fill=0)
        for y in range(10,TILE-9,11):
            cd.line((3,y,6,y+3),fill=vary(base,30),width=1)
            cd.line((TILE-7,y,TILE-4,y+3),fill=vary(base,30),width=1)
    if kind=="banner":
        # Original ember glyph: not a faction logo from another game.
        glyph=[(60,22),(76,51),(64,78),(60,96),(55,78),(44,51)]
        cd.polygon(glyph,fill=(155,121,59));td.polygon(glyph,fill=0)
        cd.polygon([(60,36),(67,52),(60,69),(53,52)], fill=(218,183,102))
    return add_brush(col,rng,10),height,orm,team


def normal(height, strength=.075, tileable=False):
    a=np.asarray(height,dtype=np.float32)
    if tileable:
        dx=(np.roll(a,-1,1)-np.roll(a,1,1))*.5
        dy=(np.roll(a,-1,0)-np.roll(a,1,0))*.5
    else:
        dy,dx=np.gradient(a)
    # First image row is GL v=0, so positive image y = positive texture V.
    v=np.stack((-dx*strength,-dy*strength,np.ones_like(a)),axis=-1)
    v/=np.linalg.norm(v,axis=-1,keepdims=True)
    rgb=np.clip((v*.5+.5)*255,0,255).round().astype(np.uint8)
    return Image.fromarray(rgb).convert("RGBA")


def pad(image):
    a=np.asarray(image)
    widths=((BORDER,BORDER),(BORDER,BORDER))+((0,0),)*(a.ndim-2)
    return Image.fromarray(np.pad(a,widths,mode="edge"))


def encode(image, path):
    image.convert("RGBA").save(path.with_suffix(".png"))


def atlas():
    maps={k:Image.new("RGBA",(STRIDE*SIDE,STRIDE*SIDE)) for k in ("albedo","orm","normal","team")}
    for i,kind in enumerate(MATERIALS):
        if kind in ("masonry","basalt","limestone","ash_stone"):
            col,h,orm,team=masonry(kind,817+i*31)
        elif kind=="slate":
            col,h,orm,team=slate(817+i*31)
        elif kind in ("timber","door"):
            col,h,orm,team=wood(kind,817+i*31)
        elif kind in ("steel","black_iron","brass","copper"):
            col,h,orm,team=metal(kind,817+i*31)
        else:
            col,h,orm,team=fabric(kind,817+i*31)
        mask=Image.merge("RGBA",(team,team,team,team))
        at=((i%SIDE)*STRIDE,(i//SIDE)*STRIDE)
        for name,img in (("albedo",col.convert("RGBA")),("orm",orm),
                         ("normal",normal(h,.045)),("team",mask)):
            maps[name].paste(pad(img),at)
    for name,img in maps.items():
        encode(img,ROOT/f"vein_surface_{name}.tex")
    return maps


def ground():
    """Seamless, low-frequency weathered ash/earth with gravel brush islands."""
    size=256;rng=random.Random(38455)
    col=np.zeros((size,size,3),dtype=np.float32)
    y,x=np.mgrid[0:size,0:size]
    phase=2*math.pi/size
    n=(np.sin(x*phase*2+y*phase*3)*6+np.sin(x*phase*3-y*phase)*9+
       np.sin(x*phase+y*phase)*8+np.cos(x*phase*5-y*phase*4)*3)
    col[:,:,:]=np.asarray((110,100,80))[None,None,:]+n[:,:,None]
    height=128+n*.8
    # A few broken stone and compacted earth islands with periodic boundaries.
    for _ in range(47):
        cx,cy=rng.randrange(size),rng.randrange(size)
        rx,ry=rng.uniform(3,14),rng.uniform(2,9)
        dx=np.minimum(abs(x-cx),size-abs(x-cx))/rx
        dy=np.minimum(abs(y-cy),size-abs(y-cy))/ry
        shape=np.sqrt(dx*dx+dy*dy)
        alpha=np.clip((1-shape)*3,0,1)
        tone=np.asarray(rng.choice([(116,112,91),(138,128,100),(80,76,60),(100,105,86)]))
        col=col*(1-alpha[:,:,None])+tone[None,None,:]*alpha[:,:,None]
        height+=alpha*rng.uniform(5,16)
    orm=np.empty((size,size,4),dtype=np.uint8)
    orm[:,:,0]=np.clip(226+n,0,255);orm[:,:,1]=np.clip(233-n*.4,0,255)
    orm[:,:,2]=0;orm[:,:,3]=255
    albedo=Image.fromarray(np.clip(col,0,255).astype(np.uint8))
    h=Image.fromarray(np.clip(height,0,255).astype(np.uint8))
    for name,img in (("albedo",albedo),("orm",Image.fromarray(orm)),("normal",normal(h,.035,True))):
        encode(img,ROOT/f"vein_ground_{name}.tex")
    return albedo


if __name__=="__main__":
    if len(sys.argv)!=2:
        raise SystemExit("usage: paint_surfaces.py /tmp/vein-material-input")
    ROOT=Path(sys.argv[1]).resolve()
    if ROOT==Path(__file__).parent.parent/"textures":
        raise SystemExit("write source PNGs outside live native texture directory")
    ROOT.mkdir(parents=True,exist_ok=True)
    atlas()
    ground()
