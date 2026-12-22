"""GIMP 3 batch material editor/export for the four Veinbash terrain layers.

VEIN_TERRAIN_MODE=build imports the authored source paint PNGs, applies
material-specific final GIMP colour grading and saves editable layered XCF.
VEIN_TERRAIN_MODE=export (default) opens the edited XCF masters and packs
the runtime .texarray files without repainting/overwriting the source.
"""
from pathlib import Path
import os
import struct
from gi.repository import Gimp, Gio, Gegl

SIZE=512
ORDER=("ash","soil","moss","stone") # Array layer indices, in authored order.
MAPS=("albedo","orm","normal")
LAYERS=MAPS+("height_source","broad_source","motif_source")
LABELS={
    "albedo":"Base colour • sRGB • final paint",
    "orm":"ORM+height • R occlusion / G roughness / B metal / A relief",
    "normal":"Normal • tangent RGB",
    "height_source":"Relief source • 0–10 cm (reference)",
    "broad_source":"Broad palette field • editable reference",
    "motif_source":"Surface motif mask • editable reference",
}
GRADING={
    "ash":(.006,.010),
    "soil":(.008,-.012),
    "moss":(.005,.017),
    "stone":(-.005,.014),
}
ASSETS=Path(os.environ["VEIN_ART_ASSETS"])
WORK=ASSETS/"texture_sources"
NATIVE=ASSETS/"textures"
MODE=os.environ.get("VEIN_TERRAIN_MODE","export")
REBUILD_LAYER=os.environ.get("VEIN_TERRAIN_REBUILD_LAYER")
if REBUILD_LAYER is not None and (MODE!="build" or REBUILD_LAYER not in ORDER):
    raise RuntimeError("VEIN_TERRAIN_REBUILD_LAYER requires build mode and a valid layer key")
if MODE not in ("build","export"):
    raise RuntimeError("VEIN_TERRAIN_MODE must be build or export")
WORK.mkdir(exist_ok=True)
NATIVE.mkdir(exist_ok=True)

def build(name):
    source=Path(os.environ["VEIN_TERRAIN_INPUT"])
    image=Gimp.Image.new(SIZE,SIZE,Gimp.ImageBaseType.RGB)
    layers={}
    for channel in reversed(LAYERS):
        file=Gio.File.new_for_path(str(source/f"vein_terrain_{name}_{channel}.png"))
        layer=Gimp.file_load_layer(Gimp.RunMode.NONINTERACTIVE,image,file)
        if layer is None:
            raise RuntimeError("Cannot load "+file.get_path())
        image.insert_layer(layer,None,0)
        layer.set_name(LABELS[channel])
        layer.set_visible(channel=="albedo")
        layers[channel]=layer
    # Actual editor adjustment, non-directional and applied only to sRGB colour.
    # Per-material grade is deliberately subtle, preserving palette relationships.
    brightness,contrast=GRADING[name]
    if not layers["albedo"].brightness_contrast(brightness,contrast):
        raise RuntimeError("GIMP grading failed")
    image.set_selected_layers([layers["albedo"]])
    for i in range(1,4):
        image.add_vguide(i*128);image.add_hguide(i*128)
    path=Gio.File.new_for_path(str(WORK/f"vein_terrain_{name}.xcf"))
    if not Gimp.file_save(Gimp.RunMode.NONINTERACTIVE,image,path):
        raise RuntimeError("XCF save failed")
    return image

def read(name):
    path=Gio.File.new_for_path(str(WORK/f"vein_terrain_{name}.xcf"))
    image=Gimp.file_load(Gimp.RunMode.NONINTERACTIVE,path)
    if image is None:
        raise RuntimeError("XCF open failed")
    return image

def seam_exact(data):
    stride=SIZE*4
    if data[:stride]!=data[-stride:]:
        return False
    return all(data[y*stride:y*stride+4]==data[(y+1)*stride-4:(y+1)*stride]
               for y in range(SIZE))

def channel_bytes(image, name, channel):
    layers={layer.get_name():layer for layer in image.get_layers()}
    layer=layers[LABELS[channel]]
    if layer.get_width()!=SIZE or layer.get_height()!=SIZE:
        raise RuntimeError(f"{name}/{channel}: wrong map dimensions")
    rect=Gegl.Rectangle.new(0,0,SIZE,SIZE)
    # GIMP PNG layer input / export both use perceptual byte format; the
    # packed linear maps are treated as byte data, never colour-graded.
    data=bytes(layer.get_buffer().get(rect,1.0,"R'G'B'A u8",Gegl.AbyssPolicy.NONE))
    if len(data)!=SIZE*SIZE*4 or not seam_exact(data):
        raise RuntimeError(f"{name}/{channel}: incorrect bytes or non-seamless edges")
    if channel=="orm":
        alpha=data[3::4]
        rough=data[1::4]
        if min(alpha)==max(alpha) or min(rough)==max(rough):
            raise RuntimeError(f"{name}: relief/roughness channel unexpectedly constant")
    return data

packed={channel:bytearray(struct.pack("<3I",SIZE,SIZE,len(ORDER))) for channel in MAPS}
for name in ORDER:
    image=build(name) if MODE=="build" and (REBUILD_LAYER is None or name==REBUILD_LAYER) else read(name)
    for channel in MAPS:
        packed[channel].extend(channel_bytes(image,name,channel))
    image.delete()
# Do not leave partially exported arrays if a source layer fails validation.
for channel,data in packed.items():
    path=NATIVE/f"vein_terrain_{channel}.texarray"
    temp=path.with_suffix(".texarray.tmp")
    temp.write_bytes(data)
    temp.replace(path)
    print(path.name,len(data),"bytes",flush=True)
