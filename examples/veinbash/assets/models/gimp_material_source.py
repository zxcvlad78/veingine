"""Run inside GIMP 3 Python batch mode after paint_surfaces.py.

Creates genuine layered XCF sources, applies the authored final albedo
contrast adjustment in GIMP, and exports each visible/hidden map independently
as exact RGBA8 bytes. Guides delimit atlas regions for further manual painting.
"""
from pathlib import Path
import struct
import os
from gi.repository import Gimp, Gio, Gegl

SOURCE = Path(os.environ["VEIN_ART_INPUT"])
ASSETS = Path(os.environ["VEIN_ART_ASSETS"])
NATIVE = ASSETS / "textures"
WORK = ASSETS / "texture_sources"
WORK.mkdir(exist_ok=True)


def build(stem, size, names, guides=False):
    image = Gimp.Image.new(size, size, Gimp.ImageBaseType.RGB)
    layers = {}
    labels = {
        "albedo": "Base colour • sRGB • final paint",
        "orm": "ORM • R occlusion / G roughness / B metal",
        "normal": "Normal • tangent RGB",
        "team": "Team • alpha mask",
    }
    for name in reversed(names):
        layer = Gimp.file_load_layer(Gimp.RunMode.NONINTERACTIVE, image,
                                    Gio.File.new_for_path(str(SOURCE / (stem + "_" + name + ".png"))))
        if layer is None:
            raise RuntimeError("GIMP cannot load " + name)
        image.insert_layer(layer, None, 0)
        layer.set_name(labels[name])
        layer.set_visible(name == "albedo")
        layers[name] = layer
    if guides:
        for i in range(1, 4):
            image.add_vguide(i * 128)
            image.add_hguide(i * 128)
    # Perform the final broad value adjustment in the actual GIMP editor.
    # This leaves the original material forms/strokes intact and avoids
    # applying any colour transforms to linear packed maps.
    if not layers["albedo"].brightness_contrast(0.018, 0.028):
        raise RuntimeError("GIMP albedo grading failed")
    image.set_selected_layers([layers["albedo"]])
    target = WORK / (stem + ".xcf")
    if not Gimp.file_save(Gimp.RunMode.NONINTERACTIVE, image, Gio.File.new_for_path(str(target))):
        raise RuntimeError("GIMP XCF save failed")
    rect = Gegl.Rectangle.new(0, 0, size, size)
    for name, layer in layers.items():
        # The imported PNG layers are kept in perceptual byte space so the
        # packed linear map channels survive GIMP storage/export numerically.
        data = bytes(layer.get_buffer().get(rect, 1.0, "R'G'B'A u8", Gegl.AbyssPolicy.NONE))
        if len(data) != size * size * 4:
            raise RuntimeError("unexpected RGBA layer bytes")
        (NATIVE / (stem + "_" + name + ".tex")).write_bytes(struct.pack("<2I",size,size) + data)
    image.delete()


build("vein_surface", 512, ("albedo","orm","normal","team"), True)
build("vein_ground", 256, ("albedo","orm","normal"))
print("Created editable Veinbash GIMP material sources", flush=True)
