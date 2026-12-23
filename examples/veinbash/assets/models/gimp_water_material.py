"""GIMP headless batch: retain an editable original water PBR material.
Set VEIN_WATER_MODE=build and VEIN_WATER_INPUT for initial layers; default
exports the current XCF unchanged so future painting is preserved."""
from pathlib import Path
import os,struct
from gi.repository import Gimp,Gio,Gegl
assets=Path(os.environ["VEIN_ART_ASSETS"])
source=assets/"texture_sources/vein_water.xcf"
maps={"albedo":"Water pigment - sRGB","orm":"Water roughness - linear ORM","normal":"Wave relief - tangent normal"}
reference={"height_source":"Wave height source - 0 to 6.5 cm","flow_source":"Broken flow crest source"}
mode=os.environ.get("VEIN_WATER_MODE","export")
if mode=="build":
    image=Gimp.Image.new(512,512,Gimp.ImageBaseType.RGB)
    for channel,name in reversed(list((maps | reference).items())):
        path=Path(os.environ["VEIN_WATER_INPUT"])/f"vein_water_{channel}.png"
        layer=Gimp.file_load_layer(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(str(path)))
        if layer is None:raise RuntimeError(f"Cannot load {path}")
        image.insert_layer(layer,None,0);layer.set_name(name);layer.set_visible(channel=="albedo")
        if channel=="albedo":
            if not layer.brightness_contrast(.008,.015):raise RuntimeError("Water pigment grading failed")
            image.set_selected_layers([layer])
    if not Gimp.file_save(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(str(source))):raise RuntimeError("Water XCF save failed")
elif mode=="export":
    image=Gimp.file_load(Gimp.RunMode.NONINTERACTIVE,Gio.File.new_for_path(str(source)))
else:raise RuntimeError("Invalid water mode")
if image is None:raise RuntimeError("XCF unavailable")
layers={l.get_name():l for l in image.get_layers()}
for channel,name in maps.items():
    layer=layers[name];w,h=layer.get_width(),layer.get_height()
    if w!=512 or h!=512:raise RuntimeError("Water texture size")
    rect=Gegl.Rectangle.new(0,0,w,h)
    data=bytes(layer.get_buffer().get(rect,1.0,"R'G'B'A u8",Gegl.AbyssPolicy.NONE))
    if len(data)!=w*h*4 or min(data[3::4])!=255:raise RuntimeError("Invalid water image bytes")
    stride=w*4
    if data[:stride]!=data[-stride:] or any(data[y*stride:y*stride+4]!=data[(y+1)*stride-4:(y+1)*stride] for y in range(h)):
        raise RuntimeError(f"Water {channel} has non-seamless edges")
    if channel=="orm" and (min(data[1::4])==max(data[1::4]) or min(data[0::4])!=255 or max(data[2::4])!=0):
        raise RuntimeError("Invalid dielectric water ORM channels")
    path=assets/"textures"/f"vein_water_{channel}.tex"
    tmp=path.with_suffix(".tex.tmp");tmp.write_bytes(struct.pack("<2I",w,h)+data);tmp.replace(path)
    print(path.name,len(data),flush=True)
image.delete()
