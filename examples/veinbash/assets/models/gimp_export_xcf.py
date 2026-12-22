"""Export edited GIMP 3 .xcf material masters; no procedural repaint."""
from pathlib import Path
import struct
import os
from gi.repository import Gimp, Gio, Gegl

ASSETS = Path(os.environ["VEIN_ART_ASSETS"])
labels = {
    "albedo": "Base colour • sRGB • final paint",
    "orm": "ORM • R occlusion / G roughness / B metal",
    "normal": "Normal • tangent RGB",
    "team": "Team • alpha mask",
}
for stem,size,names in (
    ("vein_surface",512,("albedo","orm","normal","team")),
    ("vein_ground",256,("albedo","orm","normal")),
):
    source=ASSETS/"texture_sources"/(stem+".xcf")
    image=Gimp.file_load(Gimp.RunMode.NONINTERACTIVE,Gio.File.new_for_path(str(source)))
    if image is None:
        raise RuntimeError("Cannot load XCF "+str(source))
    layers={layer.get_name():layer for layer in image.get_layers()}
    rect=Gegl.Rectangle.new(0,0,size,size)
    for name in names:
        layer=layers[labels[name]]
        if layer.get_width()!=size or layer.get_height()!=size:
            raise RuntimeError("Wrong material map dimensions: "+name)
        data=bytes(layer.get_buffer().get(rect,1.0,"R'G'B'A u8",Gegl.AbyssPolicy.NONE))
        if len(data)!=size*size*4:
            raise RuntimeError("Wrong RGBA byte count")
        (ASSETS/"textures"/(stem+"_"+name+".tex")).write_bytes(struct.pack("<2I",size,size)+data)
    image.delete()
print("Exported editable Veinbash GIMP material maps",flush=True)
