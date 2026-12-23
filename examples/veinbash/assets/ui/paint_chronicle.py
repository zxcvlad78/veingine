#!/usr/bin/env python3
"""Original Veinbash Chronicle interface art.
Hand-authored masks and illustrative contours; deterministic layered painting.
Run with system Python, Pillow and numpy. RGBA8, top-down row order; no external
imagery, fonts, or texture downloads. Editable source is this file, plus CPU-rendered original character portraits.
"""
from pathlib import Path
import math, random, struct
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

SIZE = 128
S = 2
N = SIZE*S
ROOT = Path(__file__).resolve().parent
R = random.Random(971215)
Y, X = np.mgrid[0:N, 0:N].astype(np.float32)
X /= N
Y /= N

def noise(seed, cells, amplitude):
    rng = random.Random(seed)
    v = np.array([rng.randrange(256) for _ in range(cells*cells)], dtype=np.uint8).reshape((cells,cells))
    v = Image.fromarray(v).resize((N,N), Image.Resampling.BICUBIC)
    return (np.asarray(v,dtype=np.float32)/255-.5)*amplitude

def texture(base, seed, amount=9, rim=0, light=0):
    dist = np.minimum.reduce([X,Y,1-X,1-Y])
    n=noise(seed,5,amount)+noise(seed+1,19,amount*.35)+noise(seed+2,57,amount*.12)
    mod = n + light*(.5-Y) + rim*(1-dist*2)
    a=np.clip(np.array(base,dtype=np.float32)[None,None,:]+mod[:,:,None],0,255).astype(np.uint8)
    return Image.fromarray(a,'RGB').convert('RGBA')

def xy(p):return tuple(round(v*S) for v in p)
def points(p):return [xy(v) for v in p]
def line(im,p,c,w=1):
    ImageDraw.Draw(im).line(points(p),fill=c,width=max(1,round(w*S)),joint="curve")
def box(im,b,c,edge=None,w=1):
    ImageDraw.Draw(im).rectangle(xy(b),fill=c,outline=edge,width=max(1,round(w*S)))
def ell(im,b,c,edge=None,w=1):
    ImageDraw.Draw(im).ellipse(xy(b),fill=c,outline=edge,width=max(1,round(w*S)))
def poly(im,p,c,edge=None,w=1):
    ImageDraw.Draw(im).polygon(points(p),fill=c)
    if edge:line(im,p+[p[0]],edge,w)

def shape(im, p, color, edge=(20,15,12,255), glint=None, seed=3):
    """Paint coarse form gradients and subtle surface variation into a silhouette."""
    mask=Image.new("L",(N,N));ImageDraw.Draw(mask).polygon(points(p),fill=255)
    shadow=Image.new("L",(N,N));ImageDraw.Draw(shadow).polygon(points([(x+3,y+4) for x,y in p]),fill=185)
    blur=shadow.filter(ImageFilter.GaussianBlur(2*S))
    black=Image.new("RGBA",(N,N),(6,7,9,255));im.paste(black,(0,0),blur)
    rgb=texture(color,seed,28,2,70)
    im.paste(rgb,(0,0),mask)
    line(im,p+[p[0]],edge,2)
    if glint:
        line(im,p[:min(4,len(p))],glint,1.3)

def brass(im, p, seed=11):
    relief(im,p,(191,142,58),seed,cut=3,strength=9,metallic=True)

def steel(im,p,seed=12):
    relief(im,p,(148,164,168),seed,cut=3,strength=9,metallic=True)

def wood(im,p,seed=13):
    relief(im,p,(155,98,50),seed,cut=2,strength=7)
    # Grain flecks following the long axis of each wooden silhouette; clipped.
    mask=Image.new('L',(N,N));ImageDraw.Draw(mask).polygon(points(p),fill=255)
    a=np.asarray(im).copy();grain=noise(seed+10,9,13)+noise(seed+11,31,9)
    rgb=a[:,:,:3].astype(np.float32)+grain[:,:,None]*np.asarray(mask,dtype=np.float32)[:,:,None]/255
    a[:,:,:3]=np.clip(rgb,0,255).astype(np.uint8)
    im.paste(Image.fromarray(a,'RGBA'))

def gem(im,p,color,light,seed=30):
    relief(im,p,color,seed,cut=3,strength=8,metallic=True)
    line(im,p[:min(3,len(p))],light,1.3)

def rivet(im,x,y,r=3):
    ell(im,(x-r-1,y-r-1,x+r+1,y+r+1),(31,26,19))
    ell(im,(x-r,y-r,x+r,y+r),(125,95,48))
    ell(im,(x-r+1,y-r+.4,x+r-.8,y+1),(195,157,83))
    line(im,[(x-r+.8,y+r-.4),(x+r-.6,y+r-.4)],(77,52,25),1)

def stone(im, seed, horizontal=True):
    rng=random.Random(seed)
    for k in range(12):
        if horizontal:
            x=rng.randint(0,128);y=rng.choice([rng.randint(2,20),rng.randint(104,126)])
        else:
            x=rng.choice([rng.randint(2,20),rng.randint(104,126)]);y=rng.randint(0,128)
        p=[(x,y)]
        for _ in range(rng.randint(2,4)):
            x+=rng.randrange(-7,8);y+=rng.randrange(-5,7);p.append((x,y))
        line(im,[(a,b+1) for a,b in p],(105,107,99),.65)
        line(im,p,(35,38,39),.9)

def panel(seed=1):
    im=texture((12,15,16),seed,10,0,4)
    # broad, worn slate inset, not a featureless fill
    for i in range(8):
        r=random.Random(seed+i*11)
        x,y=r.randint(0,127),r.randint(0,127)
        line(im,[(x,y),(x+r.randint(-9,9),y+r.randint(0,8))],(22,25,24),.65)
    return im

def relief(im, outline, base, seed, cut=7, strength=12, metallic=False):
    """Sculpt a bevel on a hand-authored polygon mask, light its height field.

    This is offline painting, not a runtime shader. Broad uneven stone planes,
    directional shadows and physically shaped edges read even in tiny HUD rails.
    """
    mask=Image.new('L',(N,N));ImageDraw.Draw(mask).polygon(points(outline),fill=255)
    m=np.asarray(mask,dtype=np.float32)/255
    bevel=np.asarray(mask.filter(ImageFilter.GaussianBlur(cut*S)),dtype=np.float32)/255
    fine=noise(seed,14,1.8)+noise(seed+1,36,.55)
    broad=noise(seed+2,5,1.2)
    h=bevel*strength+fine+broad
    gy,gx=np.gradient(h)
    nx,ny,nz=-gx,-gy,np.ones_like(h)
    norm=np.sqrt(nx*nx+ny*ny+nz*nz)
    lambert=np.maximum(0,(nx*(-.59)+ny*(-.70)+nz*.40)/norm)
    spec=np.maximum(0,(nx*(-.34)+ny*(-.44)+nz*.83)/norm)**(18 if metallic else 4)
    n=noise(seed+3,7,30)+noise(seed+4,20,12)+noise(seed+5,45,6)
    light=.42+lambert*1.14
    rgb=np.array(base,dtype=np.float32)[None,None,:]*light[:,:,None]+n[:,:,None]
    rgb+=spec[:,:,None]*(80 if metallic else 24)
    # subtle oxidized mineral staining, concentrated in broad blotches
    oxid=np.maximum(0,noise(seed+7,5,1)-.10)
    rgb+=oxid[:,:,None]*np.array([22,10,-16],dtype=np.float32)
    rgb=np.clip(rgb,0,255).astype(np.uint8)
    shadow=Image.new('L',(N,N));ImageDraw.Draw(shadow).polygon(points([(x+2,y+5) for x,y in outline]),fill=240)
    im.paste(Image.new('RGBA',(N,N),(10,12,12,255)),(0,0),shadow.filter(ImageFilter.GaussianBlur(2*S)))
    im.paste(Image.fromarray(rgb,'RGB').convert('RGBA'),(0,0),mask)
    # Old chipped material: the sharpest dark seam and a thin opposite bounce.
    line(im,outline+[outline[0]],(31,32,31) if not metallic else (23,25,26),.8)


def ancient_stone(im, outline, color, seed, facets):
    """Chiseled stone with coarse planes, chipped bright rims and pores.
    Only frames use this more rugged sculpt; icon materials stay independent.
    """
    relief(im,outline,color,seed,cut=6,strength=22)
    # Overall planes are authored contours that deform with the irregular
    # outer shape, not the repetitively striped appearance of generic bricks.
    for k,(face,col) in enumerate(facets):
        mask=Image.new('L',(N,N));ImageDraw.Draw(mask).polygon(points(face),fill=255)
        mask=mask.filter(ImageFilter.GaussianBlur(1.05*S))
        a=np.asarray(texture(col,seed+20+k,36,0,24)).copy()
        im.paste(Image.fromarray(a,'RGBA'),(0,0),mask)
    # Fine stone reticulation and coarse mottled mineral veins are restricted
    # to the block boundary. This keeps the lower seam nearly black.
    mask=Image.new('L',(N,N));ImageDraw.Draw(mask).polygon(points(outline),fill=255)
    m=np.asarray(mask,dtype=np.float32)/255
    a=np.asarray(im).copy()
    p=noise(seed+100,13,35)+noise(seed+101,36,24)+noise(seed+102,60,8)
    v=np.maximum(0,noise(seed+103,8,2)-.35)*30
    a[:,:,:3]=np.clip(a[:,:,:3].astype(np.float32)+(p-v)[:,:,None]*m[:,:,None],0,255).astype(np.uint8)
    im.paste(Image.fromarray(a,'RGBA'))
    # Hand-picked bevel landmarks: light front side, chipped weathered edges.
    for a,b in zip(outline,outline[1:]+outline[:1]):
        if b[0]-a[0]>8 or b[1]-a[1]<-8:
            line(im,[a,b],(152,158,150),1.0)


def rail(horizontal=True):
    im=texture((18,20,20),49,16,5,0)
    # Outer crenellated parapet has large asymmetric blocks, deliberately offset
    # smaller foundation stones and an inset wrought iron inner ridge.
    ancient_stone(im,[(-4,23),(3,15),(12,17),(17,7),(39,7),(45,14),(46,23),(42,58),(33,68),(12,67),(-4,58)],(112,114,108),211,
                  [([(3,20),(17,10),(38,10),(42,19),(31,26),(8,31)],(142,145,137)), ([(8,31),(31,26),(41,20),(38,53),(31,63),(10,59)],(79,86,84))])
    ancient_stone(im,[(47,27),(57,18),(73,22),(77,34),(72,50),(66,65),(44,66),(42,55)],(86,93,92),212,
                  [([(47,27),(57,20),(72,24),(75,33),(61,38)],(125,132,126)), ([(47,42),(61,38),(72,34),(68,57),(62,62),(46,60)],(65,71,70))])
    ancient_stone(im,[(79,18),(86,8),(110,9),(118,5),(132,15),(134,58),(128,67),(88,68),(77,55)],(123,125,118),213,
                  [([(81,19),(87,11),(110,13),(118,8),(130,17),(119,26),(91,29)],(156,159,153)), ([(91,31),(119,26),(130,18),(131,57),(119,63),(88,61)],(82,89,85))])
    # Mortar bonds below the top battlements: offset irregular widths.
    ancient_stone(im,[(-4,65),(9,63),(30,70),(33,82),(25,99),(-4,96)],(83,88,84),221,
                  [([(-4,68),(9,66),(29,73),(29,81),(11,84),(-4,80)],(116,121,113))])
    ancient_stone(im,[(34,71),(49,66),(68,71),(92,65),(101,76),(97,91),(87,99),(37,96),(30,85)],(95,99,94),222,
                  [([(35,75),(49,70),(70,74),(91,69),(98,78),(81,84),(40,85)],(126,130,123)), ([(40,87),(80,86),(96,80),(92,93),(45,94)],(68,73,71))])
    ancient_stone(im,[(103,73),(119,65),(132,69),(132,96),(107,99),(98,88)],(81,86,82),223,
                  [([(103,75),(118,69),(132,73),(132,82),(108,87)],(119,123,115))])
    # Asymmetric fracture lines, chips with an illuminated lower lip.
    for p in [[(15,9),(20,21),(15,29),(24,38)],[(87,10),(96,20),(93,32),(103,37)],[(118,8),(116,17),(123,20)],[(67,72),(59,82),(63,94)],[(7,68),(15,78),(10,90)]]:
        line(im,[(x,y+1.6) for x,y in p],(158,161,148),1.2)
        line(im,p,(37,39,35),2.1)
    # Long heavy iron channel, carved inner edge, old bronze lip. Stays distinct
    # at a 10 px rail thickness rather than dissolving into thin parallel lines.
    relief(im,[(-4,97),(20,95),(53,99),(94,95),(132,96),(132,127),(-4,127)],(67,75,77),232,cut=3,strength=13,metallic=True)
    relief(im,[(-4,102),(40,101),(72,104),(113,100),(132,102),(132,111),(-4,111)],(134,93,42),233,cut=2,strength=6,metallic=True)
    line(im,[(0,99),(20,97),(53,101),(94,97),(127,99)],(177,181,173),1.4)
    for x in [17,67,113]:
        relief(im,[(x-7,105),(x+8,104),(x+8,117),(x+3,122),(x-5,120),(x-8,114)],(91,98,97),248+x,cut=3,strength=10,metallic=True)
        rivet(im,x,112,3.8)
    line(im,[(0,126),(127,126)],(8,10,10),2.4)
    return im if horizontal else im.transpose(Image.Transpose.ROTATE_90)


def corner():
    # Capital stone with a dark iron ornamental thorn-crown relief. Carved
    # asymmetric chips are larger than the ornaments, so the frame reads first
    # as a structure, second as period hardware.
    im=panel(27)
    ancient_stone(im,[(1,12),(12,2),(39,4),(43,1),(82,5),(108,2),(124,11),(126,35),(118,49),(67,52),(52,68),(49,110),(43,124),(13,126),(3,115)],(118,121,115),91,
                  [([(4,14),(12,5),(39,7),(43,4),(82,8),(108,5),(120,13),(114,25),(28,29),(18,45),(8,108)],(149,154,144)), ([(15,48),(28,31),(114,27),(123,36),(116,46),(62,48),(48,62),(46,108),(39,119),(12,121),(9,112)],(83,89,85))])
    # Deep chamfered iron bracket and broad copper/bronze ornamental spine.
    relief(im,[(7,20),(19,8),(115,13),(121,21),(118,40),(54,42),(41,55),(40,116),(16,119),(10,109)],(69,78,82),116,cut=5,strength=18,metallic=True)
    relief(im,[(14,25),(26,16),(115,18),(114,30),(45,32),(31,47),(30,112),(18,115)],(143,102,46),117,cut=3,strength=9,metallic=True)
    # Original Iron Crown sigil: stout shield with raised forked horns, one
    # bright garnet set in a dark socket. This replaces the tiny square jewel.
    relief(im,[(7,10),(23,19),(29,10),(40,17),(53,10),(65,25),(72,41),(62,54),(53,62),(38,71),(22,60),(11,51),(2,35)],(52,58,64),123,cut=6,strength=20,metallic=True)
    relief(im,[(7,9),(19,16),(27,29),(23,43),(19,52),(9,39),(3,26)],(174,157,110),124,cut=3,strength=11,metallic=True)
    relief(im,[(53,10),(63,16),(70,33),(64,45),(57,53),(50,40),(49,30)],(148,130,84),125,cut=3,strength=11,metallic=True)
    relief(im,[(19,31),(35,22),(53,31),(56,48),(47,59),(37,65),(25,58),(17,46)],(99,113,119),126,cut=4,strength=16,metallic=True)
    relief(im,[(23,34),(36,29),(50,34),(45,44),(40,46),(37,56),(31,46),(27,44)],(156,116,48),127,cut=3,strength=9,metallic=True)
    gem(im,[(29,37),(37,31),(45,37),(37,48)],(117,40,30),(234,119,68),128)
    line(im,[(24,47),(31,53),(37,59),(44,53),(50,46)],(181,189,180),1.6)
    # Plate rivets and chipped stone around the ornamental armor.
    for x,y in [(20,82),(20,105),(82,20),(105,20)]:
        relief(im,[(x-7,y-7),(x+7,y-7),(x+9,y),(x+7,y+7),(x-7,y+7),(x-9,y)],(79,83,82),144+x+y,cut=3,strength=10,metallic=True)
        rivet(im,x,y,4.0)
    for p in [[(72,7),(81,14),(91,9)],[(4,76),(13,86),(7,99)],[(49,94),(40,100),(44,111)]]:
        line(im,[(x,y+1.7) for x,y in p],(160,166,153),1.1);line(im,p,(40,44,41),1.9)
    return im

def slot(color=(26,36,39), seed=8):
    im=texture((33,37,38),seed,15,0,9)
    relief(im,[(4,9),(10,4),(118,4),(124,10),(124,118),(118,124),(10,124),(4,118)],(108,105,95),seed+11,cut=4,strength=9,metallic=True)
    relief(im,[(8,12),(12,8),(116,8),(120,12),(120,116),(116,120),(12,120),(8,116)],(133,95,46),seed+12,cut=3,strength=7,metallic=True)
    m=Image.new("L",(N,N));ImageDraw.Draw(m).rectangle(xy((12,12,115,115)),fill=255)
    pic=texture(color,seed+20,30,0,27)
    # Strong center-to-edge contrast reads like painted spell portraits, with
    # brighter central ancient enamel rather than uniformly dim gray buttons.
    v=np.sqrt((X-.46)**2+(Y-.42)**2)
    a=np.asarray(pic).copy()
    glow=np.maximum(0,1-v*2.7)
    a[:,:,:3]=np.clip(a[:,:,:3]*(1-np.clip(v-.15,0,.7)[:,:,None]*1.18)+glow[:,:,None]*34,0,255).astype(np.uint8)
    im.paste(Image.fromarray(a),(0,0),m)
    line(im,[(12,116),(116,116),(116,12)],(151,115,59),1.6)
    line(im,[(12,116),(12,12),(116,12)],(8,12,14),2.2)
    for x,y in [(8,8),(119,8),(8,119),(119,119)]:rivet(im,x,y,2.1)
    return im

def scene_light(im, accent, seed, center=(.53,.43), rays=True):
    """Paint a miniature scene beneath the object, rather than a flat button.
    Large atmospheric light and streaks carry the subject's material/color.
    Keep the gold/iron socket outside the painting untouched.
    """
    dx,dy=X-center[0],Y-center[1]
    r=np.sqrt(dx*dx+dy*dy)
    spot=np.exp(-r*r*14)*(1+noise(seed,8,.35))
    # Broad atmosphere has two competing hues (warm rim / cold shadow).
    theta=np.arctan2(dy,dx)
    streak=np.maximum(0,np.cos(theta*7+noise(seed+4,5,3)))**6
    beam=np.exp(-r*r*8)*streak if rays else spot*0
    smoke=np.maximum(0,noise(seed+1,5,1.3)+noise(seed+2,15,.3))
    a=np.asarray(im).copy()
    field=np.array(accent,dtype=np.float32)[None,None,:]*(spot[:,:,None]*.61+beam[:,:,None]*.17+smoke[:,:,None]*.16)
    base=a[:,:,:3].astype(np.float32)*.46
    field+=base+np.array((4,7,10),dtype=np.float32)
    # Dark edge and floor shadows; vignette remains broad enough for 30 px.
    edge=np.clip(1-np.maximum(np.abs(X-.5),np.abs(Y-.5))*1.75,0,1)
    field=field*(.5+.6*edge[:,:,None])
    rgb=np.clip(field,0,255).astype(np.uint8)
    m=Image.new('L',(N,N));ImageDraw.Draw(m).rectangle(xy((12,12,115,115)),fill=255)
    im.paste(Image.fromarray(rgb,'RGB').convert('RGBA'),(0,0),m)


def painted_finish(im, prior, seed):
    """Add hand-painted material variation inside subject silhouettes only.
    Soft directional fill, dark contour and sparse dragged brush grain model
    broad surfaces without the flat, low-poly uniform triangles.
    """
    a=np.asarray(im).copy();b=np.asarray(prior)
    delta=np.max(np.abs(a[:,:,:3].astype(np.int16)-b[:,:,:3].astype(np.int16)),axis=-1)
    mask=Image.fromarray(np.clip(delta*7,0,255).astype(np.uint8),'L')
    # Stay inside the subject, not on the frame or painted background.
    m=np.asarray(mask.filter(ImageFilter.MinFilter(3)).filter(ImageFilter.GaussianBlur(.65*S)),dtype=np.float32)/255
    broad=noise(seed,6,38)+noise(seed+1,18,18)+noise(seed+2,38,7)
    key=1.02+.30*(.5-Y)+.15*(.5-X)
    c=a[:,:,:3].astype(np.float32)
    lit=c*key[:,:,None]+broad[:,:,None]
    # Preserve the visible saturated accents and brighten selectively like a
    # variegated hand-painted glaze; avoid global clipping/oversaturation.
    v=np.mean(lit,axis=-1)
    lit=lit+(lit-v[:,:,None])*.16
    lit+=np.maximum(0,v-150)[:,:,None]*.07
    a[:,:,:3]=np.clip(c+(lit-c)*m[:,:,None],0,255).astype(np.uint8)
    return Image.fromarray(a,'RGBA')


def sword(im, mirror=False, seed=40):
    """Hand-built fullered sword: steel edge, forged guard and leather wraps."""
    def p(path):return [(128-x,y) for x,y in path] if mirror else path
    # Tang/grip runs diagonally toward the bright point of the blade.
    relief(im,p([(17,101),(35,77),(47,86),(28,111),(21,111)]),(97,57,38),seed,cut=2,strength=9)
    for j in range(5):
        x,y=22+j*4,103-j*5
        line(im,p([(x-2,y-2),(x+6,y+5)]),(190,133,77),1.6)
        line(im,p([(x-2,y-1),(x+5,y+6)]),(48,31,27),.8)
    brass(im,p([(12,104),(22,100),(30,108),(26,116),(16,116)]),seed+1)
    # Slightly asymmetric blade taper, three distinct forged surface planes.
    outline=p([(40,76),(79,28),(104,14),(101,38),(58,88)])
    steel(im,outline,seed+2)
    relief(im,p([(40,76),(79,28),(104,14),(89,39),(48,82)]),(206,214,204),seed+3,cut=2,strength=8,metallic=True)
    relief(im,p([(48,82),(89,39),(104,14),(101,38),(58,88)]),(68,86,101),seed+4,cut=2,strength=8,metallic=True)
    line(im,p([(48,82),(89,39),(104,14)]),(254,250,221),2.1)
    line(im,p([(56,80),(96,35),(101,22)]),(140,168,177),1.2)
    # Metal edge chips and forging striations.
    for q in [[(77,33),(82,36),(79,42)],[(65,49),(69,52)],[(93,24),(96,28)]]:
        line(im,p(q),(56,72,78),1.05)
    brass(im,p([(28,71),(35,68),(49,75),(64,83),(66,91),(57,96),(44,84),(28,79)]),seed+5)
    gem(im,p([(39,76),(46,73),(54,80),(49,87)]),(44,100,106),(188,226,217),seed+6)


def attack(im):
    sword(im,True,90);sword(im,False,110)
    # Hot sparks at crossing and a short glint for the physical attack cue.
    for x,y,dx,dy in [(63,58,8,2),(56,51,-7,-4),(70,51,5,-10),(58,65,-5,9),(72,65,10,5)]:
        line(im,[(x,y),(x+dx,y+dy)],(250,172,78),1.6)
    line(im,[(59,58),(72,58)],(255,244,189),2)
    line(im,[(65,52),(65,65)],(255,244,189),2)


def slash_arrow(im, x,y,direction='right', color=(205,147,50)):
    p=[(22,52),(65,52),(65,31),(107,64),(65,98),(65,77),(22,77)]
    if direction=='left':p=[(128-a,b) for a,b in p]
    shape(im,p,color,glint=(240,212,137),seed=20)
    poly(im,[(23,52),(65,52),(65,31),(83,48),(65,61),(23,63)],(214,176,91))
    line(im,[(23,76),(65,76),(65,96),(106,64)],(93,56,28),2)

def hammer(im, x=64,y=58, scale=1):
    def tr(p):return [(x+(a-64)*scale,y+(b-58)*scale) for a,b in p]
    wood(im,tr([(42,103),(34,95),(68,47),(79,55)]),17)
    steel(im,tr([(42,31),(75,15),(105,35),(91,58),(77,63),(48,49)]),81)
    poly(im,tr([(42,31),(75,15),(105,35),(75,37)]),(166,177,175))
    poly(im,tr([(75,37),(105,35),(91,58),(77,63)]),(71,84,86))
    line(im,tr([(43,33),(74,18),(101,34)]),(225,232,218),2)
    brass(im,tr([(64,53),(76,60),(70,67),(58,60)]),63)

def axe(im,pick=False):
    wood(im,[(30,105),(22,99),(68,26),(76,31)],74)
    brass(im,[(28,98),(24,96),(31,85),(37,89)],17)
    if pick:
        steel(im,[(32,40),(50,20),(77,17),(95,25),(107,44),(89,32),(74,29),(61,28),(47,34)],77)
        poly(im,[(32,40),(50,20),(77,17),(95,25),(72,22),(52,26)],(174,184,179))
        brass(im,[(60,26),(70,20),(81,26),(76,39),(65,40),(59,34)])
    else:
        steel(im,[(48,30),(64,19),(91,28),(106,43),(95,63),(76,67),(66,47),(54,45)],71)
        poly(im,[(67,23),(91,28),(106,43),(102,49),(84,37)],(181,193,186))
        line(im,[(106,43),(95,63),(76,67)],(211,223,214),2)
        brass(im,[(54,29),(64,21),(77,29),(70,44),(60,44)],56)
    for j in range(3): line(im,[(26+j*3,98-j*5),(31+j*3,101-j*5)],(55,40,26),1)

def shield(im):
    steel(im,[(28,27),(64,18),(100,27),(96,66),(85,89),(64,109),(43,89),(31,65)],31)
    brass(im,[(35,31),(64,23),(93,31),(89,65),(80,83),(64,101),(48,83),(39,65)],32)
    gem(im,[(41,35),(64,29),(87,35),(83,61),(75,80),(64,92),(53,80),(45,61)],(50,91,92),(137,187,172))
    brass(im,[(55,48),(64,40),(73,48),(71,68),(64,78),(57,68)],34)
    for x,y in [(39,34),(89,34),(64,97)]:rivet(im,x,y,2.6)

def book(im):
    brass(im,[(18,34),(59,42),(64,48),(69,42),(110,34),(107,91),(66,99),(63,103),(59,99),(21,91)],45)
    shape(im,[(21,27),(49,29),(63,39),(63,95),(46,87),(20,85)],(196,172,115),glint=(237,223,168),seed=42)
    shape(im,[(65,39),(81,29),(107,27),(108,85),(82,88),(65,95)],(172,150,99),glint=(232,214,155),seed=43)
    for y in [43,53,64,74]:
        line(im,[(27,y),(44,y+2),(55,y+6)],(112,91,55),1.5)
        line(im,[(74,y+7),(85,y+3),(100,y)],(101,83,47),1.5)
    line(im,[(64,40),(64,95)],(67,51,29),2)
    gem(im,[(78,46),(88,40),(97,46),(88,58)],(90,117,95),(181,194,139),68)

def person(im, helmet=True, portrait=False):
    # Original head-and-shoulders silhouettes; no traced fantasy-game portraits.
    shape(im,[(17,111),(23,83),(44,70),(84,70),(105,83),(111,111)],(58,74,78),glint=(133,147,142),seed=11)
    if helmet:
        steel(im,[(32,79),(32,34),(43,21),(60,15),(80,20),(96,34),(96,80),(86,90),(78,72),(50,72),(42,90)],42)
        poly(im,[(43,21),(60,15),(80,20),(96,34),(79,28),(61,23)],(157,170,162))
        brass(im,[(32,44),(61,35),(96,44),(95,52),(61,44),(32,52)],95)
    else:
        shape(im,[(28,87),(28,42),(35,25),(54,15),(76,16),(94,33),(99,89),(86,98),(72,85),(52,85),(39,98)],(90,83,50),glint=(176,158,88),seed=15)
        poly(im,[(34,31),(54,15),(76,16),(94,33),(78,25),(53,24)],(140,126,68))
        line(im,[(30,84),(34,42),(54,22),(77,24),(93,43),(96,84)],(46,45,34),3)
    shape(im,[(44,47),(54,39),(74,40),(84,48),(82,73),(75,83),(64,91),(52,81),(45,72)],(183,139,92),edge=(58,43,29),glint=(224,182,126),seed=89)
    poly(im,[(45,49),(55,43),(64,42),(60,64),(53,72),(45,63)],(197,154,109))
    line(im,[(49,59),(58,57),(60,59)],(54,41,31),2.4)
    line(im,[(69,59),(76,57),(81,60)],(54,41,31),2.4)
    line(im,[(64,58),(61,70),(68,70)],(127,87,56),1.7)
    poly(im,[(50,76),(57,74),(64,77),(72,74),(80,76),(74,87),(64,92),(55,86)],(85,59,39))
    line(im,[(59,77),(69,77)],(208,151,102),1)
    if helmet:
        for x,y in [(35,79),(92,79),(47,27),(83,28)]:rivet(im,x,y,2.4)
        brass(im,[(18,111),(23,83),(43,74),(50,84),(43,99),(38,111)],79)
        brass(im,[(110,111),(104,83),(85,74),(78,84),(85,99),(90,111)],79)
    else:
        line(im,[(25,102),(46,88),(64,100),(84,88),(106,103)],(149,122,70),3)

def house(im,hq=False):
    wood(im,[(23,59),(65,36),(105,57),(105,99),(65,112),(23,97)],53)
    shape(im,[(23,57),(62,81),(62,110),(23,97)],(99,95,71),glint=(158,146,107),seed=61)
    shape(im,[(62,81),(105,57),(105,97),(62,110)],(75,73,53),glint=(137,121,82),seed=62)
    shape(im,[(16,61),(46,23),(82,23),(112,58),(64,79)],(76,88,87),glint=(166,180,167),seed=63)
    poly(im,[(16,61),(46,23),(62,41),(64,79)],(107,117,108))
    poly(im,[(62,41),(82,23),(112,58),(64,79)],(66,81,78))
    for k in range(3):line(im,[(23+k*8,59-k*10),(65+k*12,74-k*6)],(37,52,51),1.7)
    wood(im,[(71,84),(82,80),(82,101),(71,104)],81)
    for p in [[(23,61),(24,96)],[(63,82),(63,110)],[(103,58),(103,96)]]:line(im,p,(164,131,75),2.1)
    if hq:
        brass(im,[(83,60),(86,21),(90,21),(90,59)],23)
        gem(im,[(90,25),(110,30),(110,44),(90,39)],(93,116,76),(171,192,113))
        brass(im,[(89,30),(100,31),(106,37),(98,39)],37)

def resource(im, kind):
    if kind=='timber':
        for x,y in [(45,24),(65,44),(28,46)]:
            wood(im,[(x,y),(x+43,y+30),(x+34,y+57),(x-9,y+27)],40+x)
            ell(im,(x-10,y-2,x+13,y+29),(196,139,74),(39,23,13),2)
            ell(im,(x-6,y+3,x+9,y+23),(149,99,49),(99,64,32),1)
            ell(im,(x-2,y+7,x+5,y+18),(216,158,87),(116,72,31),1)
            line(im,[(x+7,y+24),(x+31,y+43)],(81,48,24),2)
    elif kind=='stone' or kind=='ore':
        for j,(x,y) in enumerate([(18,65),(43,37),(69,63),(42,77)]):
            p=[(x,y+13),(x+10,y-6),(x+29,y-9),(x+44,y+7),(x+40,y+30),(x+13,y+34)]
            shape(im,p,(109,116,111) if kind=='stone' else (116,83,62),glint=(179,181,160) if kind=='stone' else (195,141,95),seed=70+j)
            poly(im,[(x+10,y-6),(x+29,y-9),(x+34,y+4),(x+16,y+11)],(160,162,150) if kind=='stone' else (181,121,75))
            line(im,[(x+16,y+11),(x+13,y+34)],(49,56,54),1.5)
            if kind=='ore':gem(im,[(x+18,y+11),(x+29,y+7),(x+34,y+15),(x+25,y+24)],(164,93,62),(224,159,110),90+j)
    elif kind=='plank':
        for j in range(3):
            y=77-j*15
            wood(im,[(18,y),(83,y-23),(108,y-12),(107,y+1),(42,y+24),(18,y+13)],41+j)
            poly(im,[(18,y),(83,y-23),(108,y-12),(42,y+10)],(180,126,62))
            line(im,[(29,y+1),(81,y-16),(97,y-11)],(104,67,30),1.4)
        line(im,[(42,87),(42,102)],(63,35,16),1.8)
    elif kind=='ingot':
        for j,(x,y) in enumerate([(20,65),(50,77),(42,44)]):
            steel(im,[(x,y),(x+35,y-12),(x+60,y),(x+54,y+18),(x+18,y+29),(x-5,y+15)],41+j)
            poly(im,[(x,y),(x+35,y-12),(x+60,y),(x+17,y+14)],(178,195,193))
            poly(im,[(x+17,y+14),(x+60,y),(x+54,y+18),(x+18,y+29)],(76,91,101))
            line(im,[(x+2,y),(x+35,y-10),(x+57,y)],(227,230,212),1.3)

def icon(i):
    themes=[(29,53,45),(56,31,28),(53,47,29),(36,41,48),(30,58,43),(50,48,31),(58,33,30),(38,49,48),
            (31,49,52),(54,42,30),(31,56,51),(46,52,28),(47,37,22),(41,47,48),(51,42,37),(54,45,27),
            (39,47,51),(42,45,29),(38,51,52),(38,51,52),(46,48,29),(37,48,53),(38,49,44),(39,48,46)]
    im=slot(themes[i-8],100+i)
    accents=[(50,148,92),(172,45,21),(198,100,29),(119,106,65),(69,189,92),(95,132,174),
             (188,53,24),(69,126,150),(86,142,180),(153,94,34),(68,153,132),(113,140,64),
             (123,86,37),(77,109,141),(156,76,45),(151,96,39),(92,145,178),(124,113,74),
             (78,146,131),(95,134,173),(135,114,50),(88,113,166),(120,136,88),(80,121,161)]
    scene_light(im,accents[i-8],901+i,rays=i in (8,9,10,12,14,16,18))
    prior=im.copy()
    if i==8:
        # An embossed sweeping directional command arrow, tilted up the field.
        relief(im,[(19,81),(63,41),(46,33),(106,24),(105,84),(87,68),(43,105)],(182,51,28),53,cut=5,strength=15,metallic=True)
        relief(im,[(22,81),(66,41),(49,34),(103,28),(100,38),(77,51),(34,93)],(232,108,50),54,cut=3,strength=7,metallic=True)
        line(im,[(24,80),(63,41),(49,34),(103,28)],(255,204,107),2.0)
    elif i==9:
        brass(im,[(46,23),(82,23),(105,46),(105,82),(82,105),(46,105),(23,82),(23,46)])
        shape(im,[(48,31),(80,31),(97,48),(97,80),(80,97),(48,97),(31,80),(31,48)],(179,55,32),glint=(255,174,108),seed=60)
        box(im,(46,46,82,82),(207,181,127),(63,38,23),2)
    elif i==10:hammer(im)
    elif i==11:book(im)
    elif i==12:
        gem(im,[(35,25),(102,64),(35,103)],(101,173,61),(224,255,162))
        poly(im,[(42,36),(90,64),(42,65)],(167,200,112))
        line(im,[(42,66),(42,92),(89,64)],(55,86,40),2)
    elif i==13:
        im.alpha_composite(Image.open(ROOT/'roadwarden_rigged_portrait.png').convert('RGBA').resize((104*S,104*S),Image.Resampling.LANCZOS),(12*S,12*S))
        relief(im,[(88,17),(98,17),(98,28),(111,28),(111,38),(98,38),(98,51),(88,51),(88,38),(76,38),(76,28),(88,28)],(190,138,41),68,cut=3,strength=10,metallic=True)
    elif i==14:
        brass(im,[(31,21),(64,54),(97,21),(108,32),(75,65),(108,98),(97,109),(64,76),(31,109),(20,98),(53,65),(20,32)],65)
        poly(im,[(31,29),(59,57),(65,58),(94,29),(99,34),(69,65),(99,96),(94,101),(64,71),(34,101),(29,96),(59,65),(29,34)],(207,83,45))
    elif i==15:axe(im,False)
    elif i==16:shield(im)
    elif i==17:
        wood(im,[(19,48),(64,30),(109,48),(109,92),(64,109),(19,92)],52)
        poly(im,[(19,48),(64,30),(109,48),(64,67)],(167,117,62))
        poly(im,[(64,67),(109,48),(109,92),(64,109)],(91,58,31))
        for p in [[(33,44),(80,62),(80,102)],[(47,37),(92,56),(92,98)]]:line(im,p,(212,163,85),3)
        brass(im,[(24,66),(55,66),(55,56),(75,73),(55,92),(55,82),(24,82)])
    elif i==18:
        p=[(96,40),(79,24),(54,20),(34,31),(22,49),(23,79),(44,99),(68,105),(88,96),(102,82),(88,70),(79,85),(61,90),(43,83),(34,69),(36,50),(48,37),(64,34),(81,43),(66,46),(104,65),(104,25)]
        brass(im,p,60)
        line(im,p[:8],(231,195,111),2)
    elif i==19:house(im,True)
    elif i in [20,21,22,23,24]:resource(im,{20:'timber',21:'stone',22:'ore',23:'plank',24:'ingot'}[i])
    elif i==25:
        im.alpha_composite(Image.open(ROOT/'salvager_rigged_portrait.png').convert('RGBA').resize((104*S,104*S),Image.Resampling.LANCZOS),(12*S,12*S))
    elif i==26:axe(im,False)
    elif i==27:axe(im,True)
    elif i==28:house(im,True)
    elif i==29:person(im,True,True)
    elif i==30:person(im,False,True)
    elif i==31:shield(im)
    return painted_finish(im,prior,1000+i)

def workshop(im):
    # Sloped slate roof on a timber frame, open sawbench and cut boards.
    # Silhouette follows the authored production building, not a copied icon.
    shape(im,[(16,99),(71,80),(113,96),(61,115)],(81,77,64),glint=(155,145,116),seed=44)
    for x,y in [(25,55),(61,75),(106,56)]:
        wood(im,[(x,y),(x+8,y-3),(x+8,y+42),(x,y+45)],32+x)
        line(im,[(x+2,y+2),(x+2,y+42)],(181,128,64),1)
    wood(im,[(21,71),(65,75),(65,81),(21,77)],77)
    wood(im,[(61,80),(109,64),(109,70),(61,86)],78)
    shape(im,[(17,57),(43,23),(82,24),(114,52),(63,78)],(75,93,91),glint=(165,184,169),seed=45)
    poly(im,[(17,57),(43,23),(62,40),(63,78)],(113,131,119))
    poly(im,[(62,40),(82,24),(114,52),(63,78)],(80,100,98))
    for j in range(3):line(im,[(24+6*j,57-9*j),(64+14*j,74-6*j)],(39,53,52),1.5)
    wood(im,[(34,88),(74,75),(95,85),(52,99)],43)
    steel(im,[(54,88),(54,75),(59,68),(64,74),(69,68),(73,78),(73,86)],66)
    line(im,[(55,75),(59,68),(64,74),(69,68),(73,78)],(222,229,210),1.5)
    for j in range(2):wood(im,[(65,99+j*5),(98,89+j*5),(105,93+j*5),(73,104+j*5)],52+j)

def smelter(im):
    # Belted masonry stacks, cast metal crown, arch with local molten glow.
    shape(im,[(20,97),(74,87),(111,96),(62,115)],(76,75,60),glint=(141,136,104),seed=45)
    shape(im,[(29,52),(72,38),(101,51),(103,96),(63,110),(26,96)],(102,106,99),glint=(164,172,151),seed=72)
    poly(im,[(29,52),(72,38),(101,51),(61,66)],(145,152,138))
    poly(im,[(61,66),(101,51),(103,96),(63,110)],(75,83,81))
    steel(im,[(40,48),(42,21),(49,14),(70,14),(77,21),(77,49),(63,56)],48)
    poly(im,[(40,48),(42,21),(49,14),(55,23),(55,49)],(135,148,140))
    steel(im,[(41,18),(49,12),(69,12),(79,19),(74,25),(47,25)],49)
    poly(im,[(49,17),(68,17),(72,20),(50,20)],(28,38,39))
    for y in [33,43]:line(im,[(43,y),(75,y)],(35,47,45),2)
    for j,y in enumerate([70,82,94]):line(im,[(29,y),(43,y+4),(62,y+10),(101,y-3)],(49,56,52),1.5)
    brass(im,[(35,98),(35,78),(39,68),(47,63),(56,65),(64,74),(64,103),(55,106),(55,81),(51,74),(46,73),(43,80),(43,101)],71)
    shape(im,[(42,98),(42,81),(47,72),(53,74),(56,82),(56,104)],(174,77,28),glint=(245,173,68),seed=78)
    poly(im,[(43,99),(46,85),(49,92),(51,78),(55,101)],(255,182,52))
    line(im,[(43,99),(55,103)],(248,226,137),2.5)
    poly(im,[(78,87),(99,82),(101,96),(78,103)],(48,56,54),(27,35,34),1)
    line(im,[(82,90),(95,87),(96,94),(82,98)],(184,124,56),1.5)

def fiber_bundle(im):
    """Harvested bast/reed fibers: recognizable golden tuft, not a wood log."""
    # Broad twine bundle with split and torn tips. Each coarse stalk is an
    # individually lit faceted strip; the narrow cord creates a clear waist.
    strands=[([(22,22),(35,38),(46,70),(48,101),(39,111),(32,76)],(157,111,52)),
             ([(35,19),(45,33),(54,65),(55,105),(48,111),(42,71)],(188,141,63)),
             ([(52,15),(60,35),(65,66),(62,104),(55,113),(55,69)],(201,157,76)),
             ([(67,16),(75,34),(75,68),(70,107),(63,112),(63,63)],(167,125,56)),
             ([(90,19),(90,42),(86,72),(78,108),(70,112),(76,67)],(193,149,67)),
             ([(109,26),(101,51),(92,77),(84,107),(76,110),(84,70)],(163,118,55))]
    for i,(p,c) in enumerate(strands):
        relief(im,p,c,222+i,cut=2,strength=5)
        line(im,[p[0],p[1],p[2]],(239,204,117),1.1)
    # Smaller soft torn bast ends, no photo-level high-frequency detail.
    for p in [[(24,28),(39,66),(49,94)],[(46,24),(54,60),(56,109)],[(72,24),(69,61),(66,105)],[(99,34),(87,68),(81,105)]]:
        line(im,p,(242,212,131),1.4)
    relief(im,[(35,59),(88,60),(91,69),(83,80),(42,77),(35,69)],(94,57,29),250,cut=3,strength=7)
    for p in [[(37,63),(86,64)],[(38,68),(86,69)],[(41,73),(84,75)]]:line(im,p,(212,160,79),2.0)
    relief(im,[(62,61),(75,63),(77,73),(68,78),(57,74),(57,66)],(167,109,48),251,cut=2,strength=5)
    line(im,[(64,77),(58,89),(46,91)],(127,76,37),3)
    line(im,[(72,77),(79,87),(92,88)],(153,101,47),3)


def center_site(im):
    # Original compass sight; geometric, readable at 32 pixels.
    ell(im,(27,27,101,101),(17,31,29),(47,46,26),2)
    ell(im,(34,34,94,94),None,(171,133,61),3)
    ell(im,(42,42,86,86),None,(82,119,90),1)
    for x,y,dx,dy in [(64,20,0,20),(108,64,-20,0),(64,108,0,-20),(20,64,20,0)]:
        brass(im,[(x-dy*.15,y+dx*.15),(x+dx,y+dy),(x+dy*.15,y-dx*.15)],20)
    gem(im,[(64,47),(81,64),(64,81),(47,64)],(97,143,93),(200,222,135),31)
    ell(im,(60,60,68,68),(232,209,127),(54,59,31),1)

def character_portrait(name, seed, color):
    im=slot(color,seed)
    art=Image.open(ROOT/(name+'_portrait.png')).convert('RGBA')
    # Retain frame bevel and crop to the inset while providing a sculptural
    # model-based head/shoulders view rather than a symbolic command glyph.
    art=art.resize((104*S,104*S),Image.Resampling.LANCZOS)
    im.alpha_composite(art,(12*S,12*S))
    return im


def main():
    c=corner()
    tiles=[panel(),rail(),rail(False),c,c.transpose(Image.Transpose.FLIP_LEFT_RIGHT),
           c.transpose(Image.Transpose.FLIP_TOP_BOTTOM),c.transpose(Image.Transpose.ROTATE_180),slot()]
    tiles.extend(icon(i) for i in range(8,32))
    tiles[29]=character_portrait('roadwarden_rigged',189,(44,56,62))
    tiles[30]=character_portrait('salvager_rigged',190,(55,47,37))
    extras=[((43,46,32),(113,128,72),workshop),((47,42,36),(216,101,28),smelter),
            ((35,53,42),(79,171,105),center_site),((45,54,30),(164,136,63),fiber_bundle),
            ((54,27,24),(201,63,22),attack)]
    for i,(base,accent,paint) in enumerate(extras,32):
        w=slot(base,100+i);scene_light(w,accent,800+i,rays=i in (34,36));prior=w.copy();paint(w)
        tiles.append(painted_finish(w,prior,1300+i))
    atlas=Image.new('RGBA',(1024,1024),(14,18,19,255))
    for i,tile in enumerate(tiles):
        art=tile.resize((128,128),Image.Resampling.LANCZOS)
        atlas.paste(art,((i%8)*128,(i//8)*128))
    # Editable preview is separate from native RGBA8.
    atlas.save(ROOT/'chronicle.png',optimize=False)
    (ROOT/'chronicle.tex').write_bytes(struct.pack('<II',atlas.width,atlas.height)+atlas.tobytes())
    assert len((ROOT/'chronicle.tex').read_bytes())==8+1024*1024*4

if __name__=='__main__':main()
