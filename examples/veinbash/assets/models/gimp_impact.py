"""GIMP editable impact sprites and exact native sRGB RGBA atlas export."""
from pathlib import Path
import os,struct
from gi.repository import Gimp,Gio,Gegl

W,H=512,256
names=("dust-a","dust-b","stone-a","stone-b","wood-a","wood-b","leaf-a","leaf-b")
assets=Path(os.environ["VEIN_ART_ASSETS"])
source=assets/"texture_sources/vein_impact.xcf"
mode=os.environ.get("VEIN_IMPACT_MODE","export")
if mode=="build":
    image=Gimp.Image.new(W,H,Gimp.ImageBaseType.RGB)
    directory=Path(os.environ["VEIN_IMPACT_INPUT"])
    for name in (*names,"impact-atlas"):
        layer=Gimp.file_load_layer(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(str(directory/(name+".png"))))
        if layer is None:raise RuntimeError("Cannot load "+name)
        image.insert_layer(layer,None,0);layer.set_name(name);layer.set_visible(name=="impact-atlas")
        if name=="impact-atlas":
            if not layer.brightness_contrast(.003,.012):raise RuntimeError("GIMP grading failed")
            image.set_selected_layers([layer])
    for i in range(1,4):image.add_vguide(i*128)
    image.add_hguide(128)
    if not Gimp.file_save(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(str(source))):raise RuntimeError("XCF save failed")
elif mode=="export":
    image=Gimp.file_load(Gimp.RunMode.NONINTERACTIVE,Gio.File.new_for_path(str(source)))
else:raise RuntimeError("Invalid impact mode")
if image is None:raise RuntimeError("XCF source unavailable")
layer=next(l for l in image.get_layers() if l.get_name()=="impact-atlas")
if layer.get_width()!=W or layer.get_height()!=H:raise RuntimeError("Invalid atlas dimensions")
raw=bytes(layer.get_buffer().get(Gegl.Rectangle.new(0,0,W,H),1.0,"R'G'B'A u8",Gegl.AbyssPolicy.NONE))
if len(raw)!=W*H*4:raise RuntimeError("Invalid native byte count")
alpha=raw[3::4]
for i in range(8):
    row,col=divmod(i,4);x,y=col*128,row*128
    tile=[alpha[(y+j)*W+x:(y+j)*W+x+128] for j in range(128)]
    if any(tile[0]) or any(tile[-1]) or any(r[0] or r[-1] for r in tile) or max(map(max,tile))<80:
        raise RuntimeError("Bad atlas tile alpha border "+str(i))
    print("Impact tile",i,"coverage",sum(v>32 for r in tile for v in r)/(128*128),"max alpha",max(map(max,tile)),flush=True)
path=assets/"textures/vein_impact.tex";tmp=path.with_suffix(".tex.tmp")
tmp.write_bytes(struct.pack("<2I",W,H)+raw);tmp.replace(path)
print(path.name,len(raw)+8,"bytes",flush=True)
image.delete()
