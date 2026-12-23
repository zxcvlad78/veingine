#!/usr/bin/env python3
"""Original Veinbash iron-gauntlet cursor set; editable procedural painting.
No external images. Pillow only, CPU-only, 4x supersampling. Each bitmap is
48x48 RGBA8 and points at the same precise SDL hotspot (5,4).
"""
from pathlib import Path
from PIL import Image,ImageDraw,ImageFilter
import math, struct

S=4
SIZE=48
N=SIZE*S
ROOT=Path(__file__).resolve().parent/'cursors'

def pt(p):return tuple(round(x*S) for x in p)
def points(p):return [pt(v) for v in p]
def line(im,p,c,w=1):ImageDraw.Draw(im).line(points(p),fill=c,width=max(1,round(w*S)),joint='curve')
def poly(im,p,c,edge=None,w=1):
    ImageDraw.Draw(im).polygon(points(p),fill=c)
    if edge:line(im,p+[p[0]],edge,w)
def oval(im,b,c,edge=None,w=1):ImageDraw.Draw(im).ellipse(pt(b),fill=c,outline=edge,width=max(1,round(w*S)))
def facet(im,p,top,bottom,edge=(15,17,18,255),w=1.1):
    mask=Image.new('L',(N,N));ImageDraw.Draw(mask).polygon(points(p),fill=255)
    x0,y0,x1,y1=mask.getbbox(); col=Image.new('RGBA',(N,N));draw=ImageDraw.Draw(col)
    for y in range(y0,y1):
        t=(y-y0)/max(1,y1-y0-1);t=.5-.5*math.cos(math.pi*t)
        c=tuple(round(a+(b-a)*t) for a,b in zip(top,bottom))
        draw.line([(x0,y),(x1,y)],fill=c,width=1)
    im.paste(col,(0,0),mask);line(im,p+[p[0]],edge,w)

def metal(im,p,kind='steel'):
    colors={'steel':((210,224,220,255),(65,80,89,255)),
            'gold':((250,215,132,255),(122,76,27,255)),
            'red':((255,118,86,255),(125,22,22,255)),
            'green':((219,253,162,255),(49,109,66,255)),
            'blue':((178,245,251,255),(45,99,142,255)),
            'wood':((209,149,79,255),(95,49,22,255)),
            'leather':((184,139,92,255),(76,39,23,255))}
    facet(im,p,*colors[kind]);line(im,p[:min(3,len(p))],colors[kind][0],.65)

def gauntlet(im):
    # Pointer is the extended index tip (5,4). The curled digits, articulated
    # finger plates and wrist brace are separate overlapping silhouettes.
    metal(im,[(5,4),(8,4),(21,17),(25,16),(30,19),(34,21),(37,26),(35,35),(31,39),(23,37),(17,31),(15,24),(7,12)],'steel')
    metal(im,[(5,4),(8,4),(15,11),(13,15),(9,12)],'steel')
    metal(im,[(15,11),(21,17),(20,21),(13,15)],'steel')
    line(im,[(8,6),(15,12),(21,18)],(235,236,215,255),.8)
    metal(im,[(21,17),(24,16),(30,20),(26,24),(21,22)],'steel')
    metal(im,[(26,18),(31,19),(35,23),(31,27),(26,24)],'steel')
    metal(im,[(32,22),(35,22),(38,26),(35,31),(31,27)],'steel')
    metal(im,[(15,24),(19,20),(22,24),(21,28),(25,32),(22,34),(17,30)],'steel')
    metal(im,[(21,27),(25,24),(32,28),(35,32),(31,38),(23,35)],'steel')
    # Embossed broad wrist band and small brass buckle are deliberate fantasy art.
    metal(im,[(23,34),(33,29),(41,35),(41,40),(35,44),(25,40)],'gold')
    metal(im,[(28,36),(35,33),(40,37),(35,41),(30,40)],'steel')
    oval(im,(32,35,35,38),(230,192,105,255),(53,30,18,255),.6)

def arrow(im,invalid=False):
    metal(im,[(5,4),(19,9),(15,14),(20,20),(16,24),(11,18),(8,21)],'red' if invalid else 'green')
    line(im,[(6,6),(15,10),(12,13)],(255,255,214,255),.9)

def badge_frame(im,tone=(32,45,43,245)):
    # Diamond/chamfered tile: full silhouette remains visible on bright terrain.
    p=[(21,17),(40,17),(46,23),(46,41),(40,46),(21,46),(16,40),(16,23)]
    metal(im,p,'gold');poly(im,[(22,20),(39,20),(43,24),(43,40),(39,43),(23,43),(19,39),(19,24)],tone,(27,25,20,255),1.2)

def pick(im,axe=False):
    metal(im,[(25,41),(21,38),(33,23),(36,25)],'wood')
    if axe:
        metal(im,[(28,23),(34,20),(42,23),(44,29),(39,34),(33,31),(31,27)],'steel')
        line(im,[(41,24),(44,29),(39,34)],(238,247,233,255),1)
    else:
        metal(im,[(23,29),(29,21),(36,21),(43,24),(44,31),(39,26),(33,25),(29,25)],'steel')
    metal(im,[(30,24),(33,22),(37,25),(34,29)],'gold')

def hammer(im):
    metal(im,[(25,41),(21,38),(34,24),(38,27)],'wood')
    metal(im,[(25,23),(34,19),(43,25),(39,32),(35,34),(24,28)],'steel')
    poly(im,[(25,23),(34,19),(43,25),(34,26)],(200,218,216,255))
    line(im,[(25,23),(34,19),(43,25)],(240,248,235,255),.9)

def satchel(im):
    metal(im,[(22,26),(39,26),(43,33),(41,42),(22,42),(20,34)],'leather')
    metal(im,[(24,27),(30,21),(35,21),(40,26),(37,34),(26,34)],'wood')
    metal(im,[(27,33),(34,33),(34,38),(27,38)],'gold')
    line(im,[(29,35),(32,35)],(45,28,21,255),1)

def lens(im):
    metal(im,[(29,34),(33,31),(43,41),(39,44)],'gold')
    oval(im,(21,20,37,36),(195,165,102,255),(14,22,23,255),1.2)
    oval(im,(24,23,34,33),(59,128,157,255),(68,53,22,255),1)
    line(im,[(25,29),(26,25),(29,24)],(167,240,240,255),1.15)

def destination(im):
    oval(im,(20,20,42,42),(25,52,43,255),(168,229,122,255),1.8)
    oval(im,(25,25,37,37),None,(92,157,88,255),1.2)
    for p in [[(31,19),(31,26)],[(31,36),(31,43)],[(20,31),(26,31)],[(36,31),(42,31)]]:line(im,p,(222,250,169,255),1.5)
    oval(im,(29,29,33,33),(237,254,175,255))

def attack_badge(im):
    # Two distinct bright fullered steel swords, with brass cross-guards.
    for mirror in (True,False):
        def p(path):return [(62-x,y) for x,y in path] if mirror else path
        metal(im,p([(21,40),(26,35),(30,38),(25,43)]),'wood')
        metal(im,p([(25,34),(36,22),(42,20),(40,27),(30,38)]),'steel')
        line(im,p([(27,35),(38,24),(42,20)]),(248,250,231,255),.8)
        metal(im,p([(23,32),(25,31),(33,38),(31,40)]),'gold')
    line(im,[(29,31),(34,31)],(255,230,151,255),1.0)


def blocked(im):
    oval(im,(20,20,42,42),(44,19,23,255),(255,95,75,255),2.6)
    line(im,[(24,24),(38,38)],(255,111,85,255),3.7)
    line(im,[(24,24),(38,38)],(255,181,137,255),.75)

def render(name):
    im=Image.new('RGBA',(N,N))
    if name=='default':gauntlet(im)
    else:
        arrow(im,name in ('invalid','attack'))
        badge_frame(im,(56,19,21,250) if name in ('invalid','attack') else (23,43,42,250))
        if name=='move':destination(im)
        elif name=='gather_ore':pick(im)
        elif name=='gather':
            # Crossed gathering tools; source-specific cursors use one tool.
            metal(im,[(23,23),(26,21),(40,38),(37,42)],'wood')
            metal(im,[(20,24),(24,20),(31,20),(32,24),(27,27),(22,28)],'steel')
            pick(im)
        elif name=='gather_wood':pick(im,True)
        elif name=='construct':hammer(im)
        elif name=='haul':satchel(im)
        elif name=='inspect':lens(im)
        elif name=='invalid':blocked(im)
        elif name=='attack':attack_badge(im)
    # High-contrast silhouette outside the shapes, retaining transparency and
    # anti-aliased edges. Shadow stays below/right, never at the target tip.
    alpha=im.getchannel('A');shadow=Image.new('RGBA',(N,N));mask=Image.new('L',(N,N));mask.paste(alpha,(S,S))
    mask=mask.filter(ImageFilter.GaussianBlur(.65*S));shadow.paste((0,0,0,210),(0,0,N,N),mask);shadow.alpha_composite(im)
    return shadow.resize((SIZE,SIZE),Image.Resampling.LANCZOS)


def main():
    ROOT.mkdir(parents=True,exist_ok=True)
    names=('default','move','gather','gather_wood','gather_ore','construct','haul','inspect','invalid','attack')
    sheet=Image.new('RGBA',(SIZE*len(names),SIZE),(57,67,61,255))
    for i,name in enumerate(names):
        im=render(name);im.save(ROOT/(name+'.png'))
        encoded=struct.pack('<II',SIZE,SIZE)+im.tobytes();(ROOT/(name+'.tex')).write_bytes(encoded)
        assert len(encoded)==8+SIZE*SIZE*4 and im.getpixel((0,0))[3]==0
        sheet.alpha_composite(im,(i*SIZE,0))
    sheet.save(ROOT/'preview.png')

if __name__=='__main__':main()
