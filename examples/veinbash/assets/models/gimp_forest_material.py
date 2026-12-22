"""GIMP 3.2 editable source and native Vein Forest export.

VEIN_FOREST_MODE=build uses generated original painting layers and GIMP
non-directional colour grading. Default export uses edited XCF unchanged.
"""
from pathlib import Path
import os, struct
from gi.repository import Gimp, Gio, Gegl

SIZE=1024
MAPS=("albedo","orm","normal")
LABELS={"albedo":"Base colour • sRGB • cutout alpha","orm":"ORM • linear byte data","normal":"Normal • tangent RGB"}
assets=Path(os.environ["VEIN_ART_ASSETS"])
source=assets/"texture_sources/vein_forest.xcf"
mode=os.environ.get("VEIN_FOREST_MODE","export")
if mode=="build":
    image=Gimp.Image.new(SIZE,SIZE,Gimp.ImageBaseType.RGB)
    for channel in reversed(MAPS):
        png=Path(os.environ["VEIN_FOREST_INPUT"])/f"vein_forest_{channel}.png"
        layer=Gimp.file_load_layer(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(str(png)))
        if layer is None: raise RuntimeError(f"Cannot import {png}")
        image.insert_layer(layer,None,0)
        layer.set_name(LABELS[channel]);layer.set_visible(channel=="albedo")
        if channel=="albedo":
            # Actual GIMP editor color grade, no alteration of physically packed data.
            if not layer.brightness_contrast(.008,.015): raise RuntimeError("Color grade failed")
            image.set_selected_layers([layer])
    image.add_vguide(SIZE//2);image.add_hguide(SIZE//2)
    if not Gimp.file_save(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(str(source))):
        raise RuntimeError("XCF save failed")
elif mode=="export":
    image=Gimp.file_load(Gimp.RunMode.NONINTERACTIVE,Gio.File.new_for_path(str(source)))
else: raise RuntimeError("Invalid VEIN_FOREST_MODE")
if image is None: raise RuntimeError("XCF source unavailable")
layers={l.get_name():l for l in image.get_layers()}
packed={}
for channel in MAPS:
    layer=layers[LABELS[channel]]
    if layer.get_width()!=SIZE or layer.get_height()!=SIZE: raise RuntimeError("Invalid map size")
    rect=Gegl.Rectangle.new(0,0,SIZE,SIZE)
    data=bytes(layer.get_buffer().get(rect,1.0,"R'G'B'A u8",Gegl.AbyssPolicy.NONE))
    if len(data)!=SIZE*SIZE*4: raise RuntimeError("Invalid byte length")
    if channel=="albedo":
        a=data[3::4]
        if min(a[:SIZE*SIZE//2])!=255 or min(a[SIZE*SIZE//2:])!=0: raise RuntimeError("Invalid cutout")
        for col in range(2):
            rows=[a[y*SIZE+col*SIZE//2:y*SIZE+(col+1)*SIZE//2] for y in range(SIZE//2,SIZE)]
            coverage=sum(sum(v>=128 for v in row) for row in rows)/(SIZE//2)**2
            if not .13<coverage<.85: raise RuntimeError(f"Invalid foliage coverage {coverage}")
            print("Foliage alpha coverage",col,coverage,flush=True)
    elif min(data[3::4])!=255: raise RuntimeError("Unexpected packed map alpha")
    packed[channel]=struct.pack("<2I",SIZE,SIZE)+data
for channel,data in packed.items():
    path=assets/"textures"/f"vein_forest_{channel}.tex"
    tmp=path.with_suffix(".tex.tmp")
    tmp.write_bytes(data);tmp.replace(path)
    print(path.name,len(data),"bytes",flush=True)
image.delete()
