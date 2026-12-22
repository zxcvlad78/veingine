#!/usr/bin/env python3
"""Original Veinbash terrain painting studies for GIMP material masters.

Periodic value fields, palette masks, irregular eroded plates and authored
brush-shaped ground motifs. No downloaded photos, procedural high-frequency
grain, baked sunlight, or game-specific runtime behaviour. Generates editable
source PNG layers only; the native .tex maps are exported from GIMP XCF.
"""
from pathlib import Path
import math
import sys
import numpy as np
from PIL import Image

# Inclusive opposing edges in the exported 512-square tile are obtained
# by appending an exact duplicate edge to a periodic 511-square core.
N = 511
SIZE = N + 1
WORLD_PERIOD_M = 4.0
RELIEF_M = 0.10
Y, X = np.mgrid[0:N, 0:N].astype(np.float32) / N
OUT = None


def smooth(a, lower=0.0, upper=1.0):
    t = np.clip((a - lower) / (upper - lower), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def wrap(a):
    return (a + .5) % 1.0 - .5


def value_field(rng, frequency):
    """Toroidal irregular value field; each lattice value is independently authored by seed."""
    grid = rng.random((frequency, frequency), dtype=np.float32)
    xx, yy = X * frequency, Y * frequency
    ix, iy = xx.astype(np.int32), yy.astype(np.int32)
    fx, fy = xx - ix, yy - iy
    # Quintic interpolation yields smooth boundary derivatives, unlike cell noise.
    fx = fx**3 * (fx * (fx * 6 - 15) + 10)
    fy = fy**3 * (fy * (fy * 6 - 15) + 10)
    a = grid[iy, ix] * (1 - fx) + grid[iy, (ix+1)%frequency] * fx
    b = grid[(iy+1)%frequency, ix] * (1 - fx) + grid[(iy+1)%frequency, (ix+1)%frequency] * fx
    return (a * (1 - fy) + b * fy).astype(np.float32)


def fields(rng):
    # Broad palette mass (terrain overview) plus mid-scale surface brush forms.
    broad = .55*value_field(rng,3) + .30*value_field(rng,5) + .15*value_field(rng,7)
    middle = .52*value_field(rng,10) + .32*value_field(rng,17) + .16*value_field(rng,23)
    return broad, middle


def soft_periodic(a, radius=5):
    """Toroidal soft painterly boundary, useful for mineral/soil pigments."""
    weights=np.exp(-.5*(np.arange(-radius,radius+1)/(radius*.52))**2)
    weights/=weights.sum()
    h=np.zeros_like(a,dtype=np.float32)
    for i,w in enumerate(weights):
        h+=np.roll(a,i-radius,axis=1)*w
    v=np.zeros_like(h)
    for i,w in enumerate(weights):
        v+=np.roll(h,i-radius,axis=0)*w
    return v


def colour(rgb):
    return np.array(rgb,dtype=np.float32)


def mix(a,b,t):
    return a*(1-t[...,None])+b*t[...,None]


def palette(base, shade, broad, mid, light):
    col = mix(colour(base),colour(shade),smooth(broad,.28,.81))
    col += (mid-.5)[...,None]*light
    return col.astype(np.float32)


def periodic_local(cx,cy,radius):
    offsets=np.arange(-radius,radius+1,dtype=np.int32)
    return np.ix_((cy+offsets)%N,(cx+offsets)%N),np.meshgrid(offsets,offsets)


def pebble_pass(rng,col,height,rough,ao,coverage,count,radii,palette_values,
                lift=.011, rough_range=(180,224), metallic=None, angular=False):
    """Paint irregular embedded gravel/shard shapes with varied material relief."""
    for _ in range(count):
        cx,cy=int(rng.integers(N)),int(rng.integers(N))
        if rng.random() > .2 + .75 * coverage[cy,cx]:
            continue
        r=float(rng.uniform(*radii)); aspect=float(rng.uniform(.52,1.0))
        extent=int(math.ceil(r*1.35))+2
        idx,(xx,yy)=periodic_local(cx,cy,extent)
        angle=float(rng.uniform(0,math.tau))
        u=(xx*math.cos(angle)+yy*math.sin(angle))/r
        v=(-xx*math.sin(angle)+yy*math.cos(angle))/(r*aspect)
        polar=np.arctan2(v,u)
        jitter=float(rng.uniform(0,math.tau))
        # Asymmetric angular edges, not repeated identical dots.
        outline=.83+.11*np.cos(polar*3+jitter)+.08*np.cos(polar*5-jitter*.7)
        distance=np.maximum(abs(u+.24*v),abs(v-.19*u)) if angular else np.hypot(u,v)
        edge=outline-distance
        mask=smooth(edge,0,.24).astype(np.float32)
        tone=colour(palette_values[int(rng.integers(len(palette_values)))])
        tone += float(rng.uniform(-7,7))
        col[idx]=mix(col[idx],tone,mask*.83)
        elevation=float(rng.uniform(lift*.55,lift*1.45))
        height[idx]+=mask*elevation
        rough[idx]=rough[idx]*(1-mask*.72)+float(rng.uniform(*rough_range))*mask*.72
        ao[idx]=ao[idx]*(1-mask*.35)+241*mask*.35
        if metallic is not None:
            metallic[idx]=metallic[idx]*(1-mask)


def cellular(rng,sites,warp_strength):
    """Warped toroidal cellular plates; nearest/second-distance gives irregular crevices."""
    sx,sy=rng.random(sites,dtype=np.float32),rng.random(sites,dtype=np.float32)
    wx=wrap(X + (value_field(rng,7)-.5)*warp_strength)
    wy=wrap(Y + (value_field(rng,8)-.5)*warp_strength)
    nearest=np.full((N,N),np.inf,dtype=np.float32)
    second=nearest.copy()
    labels=np.zeros((N,N),dtype=np.int32)
    for i,(cx,cy) in enumerate(zip(sx,sy)):
        dx=wrap(wx-cx);dy=wrap(wy-cy)
        d=dx*dx+dy*dy
        better=d<nearest
        second=np.where(better,nearest,np.minimum(second,d))
        nearest=np.where(better,d,nearest)
        labels=np.where(better,i,labels)
    # Difference approximates distance to the irregular common boundary, in pixels.
    boundary=(np.sqrt(second)-np.sqrt(nearest))*N
    dx=wrap(wx-sx[labels]);dy=wrap(wy-sy[labels])
    return labels,boundary,dx,dy


def ash(seed):
    rng=np.random.default_rng(seed)
    broad,mid=fields(rng)
    dust=smooth(.82*broad+.18*mid,.31,.73)
    col=mix(colour((78,75,68)),colour((121,116,100)),dust)
    col += (mid-.5)[...,None]*20
    # Compact patches of exposed chalky ash with slightly sharper brush edges.
    compact=smooth(.72*mid+.28*broad,.46,.66)
    col=mix(col,colour((125,122,109)),compact*.19)
    erosion=value_field(rng,13)
    # Uneven ash accumulation on compacted darker earth, soft low relief.
    height=.030+.018*dust+.010*(mid-.5)
    rough=220+22*dust-11*mid
    ao=231+13*dust
    stones=smooth(erosion+.35*(1-dust),.36,.98)
    pebble_pass(rng,col,height,rough,ao,stones,112,(5,17),
                [(105,102,92),(128,121,106),(83,83,77),(139,132,117)],
                lift=.012,rough_range=(187,228))
    return col,height,rough,ao,np.zeros_like(broad),broad,dust


def soil(seed):
    rng=np.random.default_rng(seed)
    broad,mid=fields(rng)
    dry=smooth(broad,.28,.82)
    col=mix(colour((99,76,50)),colour((151,116,73)),dry)
    col+=(mid-.5)[...,None]*18
    labels,boundary,dx,dy=cellular(rng,42,.075)
    # Clay mineral pigments diffuse across the surface; the polygons
    # describe physical shrinkage, not sharply painted floor tiles.
    pigment=soft_periodic(rng.uniform(-8,8,42)[labels],9)*dry
    col+=pigment[...,None]
    # Cracks are exposed chiefly in dry patches, with interruptions in packed soil.
    crack=(1-smooth(boundary,1.0,3.8))*smooth(.54*dry+.46*value_field(rng,12),.33,.68)
    col=mix(col,colour((82,61,42)),crack*.76)
    plate=.036+.015*dry+.008*(mid-.5)
    height=plate-.020*crack
    rough=210+20*dry+10*crack
    ao=238-49*crack
    pebble_pass(rng,col,height,rough,ao,1-dry,80,(5,15),
                [(127,99,65),(162,128,81),(105,84,55)],lift=.007,rough_range=(203,239))
    return col,height,rough,ao,np.zeros_like(broad),broad,crack


def moss(seed):
    """Dense small grass blades with gently varying fields of leaf colour.

    Same 4m reference period: individual 3–11px leaves correspond to
    ~2.4–8.6cm projected length. Physical relief follows each blade
    ridge, while the broad colour field differentiates tucked moss mats
    from young light grass without artificial cast lighting.
    """
    rng=np.random.default_rng(seed)
    broad,mid=fields(rng)
    cover=smooth(.74*broad+.26*mid,.17,.58)
    pigment=smooth(.60*broad+.40*mid,.22,.79)
    dirt=palette((83,68,43),(119,102,61),broad,mid,12)
    green=mix(colour((42,83,27)),colour((98,142,52)),pigment)
    green+=(value_field(rng,31)-.5)[...,None]*12
    col=mix(dirt,green,.72+.28*cover)
    height=.036+.013*cover+.007*(mid-.5)
    rough=219-17*cover+9*mid
    ao=221+18*cover
    leaves=np.zeros_like(height)
    # Clump seed centers vary in density and heading. Pack blade-shaped
    # profiles, rather than high-frequency random pixel speckles.
    for _ in range(1650):
        cx,cy=int(rng.integers(N)),int(rng.integers(N))
        if rng.random()>.25+.75*cover[cy,cx]:
            continue
        phase=float(rng.uniform(0,math.tau))
        count=int(rng.integers(4,8))
        for i in range(count):
            angle=phase+(i/(count-1)-.5)*2.65+float(rng.uniform(-.35,.35))
            dx,dy=math.cos(angle),math.sin(angle)
            l=float(rng.uniform(3.2,10.8));w=float(rng.uniform(.64,1.48))
            jx,jy=int(rng.integers(-2,3)),int(rng.integers(-2,3))
            idx,(xx,yy)=periodic_local(cx+jx,cy+jy,int(math.ceil(l+2)))
            u=(xx*dx+yy*dy)/l
            v=-xx*dy+yy*dx+float(rng.uniform(-.8,.8))*u*u
            half=w*np.maximum(.04,1-smooth(u,.15,1))
            shape=smooth(u,-.10,.10)*(1-smooth(u,.89,1.05))
            ridge=(1-smooth(abs(v),half*.18,half+.40))*shape
            core=(1-smooth(abs(v),0,half+.35))*shape
            v0=float(rng.uniform(0,1))
            base=colour((37+42*v0,77+57*v0,22+26*v0))
            tip=colour((83+28*v0,128+36*v0,35+23*v0))
            leaf=mix(base,tip,smooth(u,.1,.97))
            # Blade tip pigment and a central height ridge follow actual leaf geometry.
            col[idx]=mix(col[idx],leaf,ridge*.82)
            height[idx]=np.maximum(height[idx],.039+.012*cover[idx]+.010*core)
            rough[idx]=rough[idx]*(1-ridge*.78)+(183+30*v0)*ridge*.78
            ao[idx]=ao[idx]*(1-ridge*.45)+(226+14*v0)*ridge*.45
            leaves[idx]=np.maximum(leaves[idx],ridge)
    return col,height,rough,ao,np.zeros_like(broad),broad,leaves


def stone(seed):
    rng=np.random.default_rng(seed)
    broad,mid=fields(rng)
    labels,boundary,dx,dy=cellular(rng,33,.041)
    variants=np.asarray([(77,82,80),(89,92,87),(101,102,94),(67,73,72),(83,87,80)],
                        dtype=np.float32)
    slate=variants[rng.integers(len(variants),size=33)[labels]].copy()
    slate+=(broad-.5)[...,None]*17 + (mid-.5)[...,None]*15
    plate=smooth(boundary,1.7,5.5)
    # Mineral contrast at eroded rims, never painted shadows from a fixed direction.
    rim=smooth(boundary,2.0,3.8)*(1-smooth(boundary,5.0,10.0))
    slate=mix(colour((51,56,53)),slate,plate)
    slate+=rim[...,None]*5
    # Broken outcrops are partially buried by dark sediment. Irregular broad
    # exposure makes this look like natural cracked rock, not a paved mosaic.
    exposed=smooth(.64*broad+.36*value_field(rng,8),.37,.68)
    dust=palette((74,72,63),(99,95,80),broad,mid,15)
    col=mix(dust,slate,exposed)
    tilt_x=rng.uniform(-.055,.055,33)[labels]
    tilt_y=rng.uniform(-.055,.055,33)[labels]
    plateau=.061+rng.uniform(-.012,.013,33)[labels] + tilt_x*dx + tilt_y*dy
    rocky_height=.017*(1-plate)+(plateau+.007*(mid-.5))*plate
    soil_height=.032+.009*(mid-.5)
    height=soil_height*(1-exposed)+rocky_height*exposed
    rocky_rough=235*(1-plate)+(177+29*mid)*plate
    rough=228*(1-exposed)+rocky_rough*exposed
    ao=232*(1-exposed)+(153+87*plate)*exposed
    # Angular fragments fill joints and buried patches, interrupting
    # continuous lines without fine-grained speckle.
    pebble_pass(rng,col,height,rough,ao,1-exposed*plate,175,(4,16),
                [(83,87,83),(106,107,102),(58,67,68),(123,121,109)],
                lift=.011,rough_range=(175,215),angular=True)
    return col,height,rough,ao,np.zeros_like(broad),broad,exposed*plate


def rgba_core(rgb,alpha=255):
    rgb=np.clip(np.rint(rgb),0,255).astype(np.uint8)
    a=np.full((N,N),alpha,dtype=np.uint8) if np.isscalar(alpha) else np.clip(np.rint(alpha),0,255).astype(np.uint8)
    return np.dstack((rgb,a))


def periodic_border(a):
    # Strict equality of opposite edge bytes survives clamped per-cell UVs
    # and makes seamless sampling robust in repeat-mode texture arrays.
    return np.pad(a,((0,1),(0,1),(0,0)),mode="wrap")


def export(name, data):
    Image.fromarray(periodic_border(data)).save(OUT/(name+".png"))


def grayscale(a):
    return np.repeat((np.clip(a,0,1)*255)[...,None],3,axis=-1)


def material(name, generator, seed):
    col,h,rough,ao,metal,broad,motif=generator(seed)
    h=np.clip(h,0,RELIEF_M)
    step=WORLD_PERIOD_M/N
    dx=(np.roll(h,-1,axis=1)-np.roll(h,1,axis=1))/(2*step)
    dy=(np.roll(h,-1,axis=0)-np.roll(h,1,axis=0))/(2*step)
    # Image row +Y is texture V+, native renderer tangent basis matches it.
    v=np.stack((-dx,-dy,np.ones_like(h)),axis=-1)
    v/=np.linalg.norm(v,axis=-1,keepdims=True)
    prefix="vein_terrain_"+name
    export(prefix+"_albedo",rgba_core(col))
    export(prefix+"_orm",rgba_core(np.stack((ao,rough,metal),axis=-1),h/RELIEF_M*255))
    export(prefix+"_normal",rgba_core((v*.5+.5)*255))
    export(prefix+"_height_source",rgba_core(grayscale(h/RELIEF_M)))
    export(prefix+"_broad_source",rgba_core(grayscale(broad)))
    export(prefix+"_motif_source",rgba_core(grayscale(motif)))


if __name__=="__main__":
    if len(sys.argv) not in (2,3) or (len(sys.argv)==3 and sys.argv[2] not in ("ash","soil","moss","stone")):
        raise SystemExit("usage: paint_terrain.py /tmp/vein-terrain-material-input [ash|soil|moss|stone]")
    OUT=Path(sys.argv[1]).resolve();OUT.mkdir(parents=True,exist_ok=True)
    for name,generator,seed in (("ash",ash,67102),("soil",soil,37291),
                                ("moss",moss,51827),("stone",stone,93814)):
        if len(sys.argv)==3 and sys.argv[2]!=name:
            continue
        material(name,generator,seed)
        print(name,"generated six editable material-source maps",flush=True)
