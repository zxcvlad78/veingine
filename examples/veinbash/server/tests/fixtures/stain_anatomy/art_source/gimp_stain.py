# GIMP 3 batch: editable named material maps, all source pixels original.
import gi, os
from gi.repository import Gimp, Gio
root=os.environ['STAIN_ART_ROOT']
image=Gimp.Image.new(128,128,Gimp.ImageBaseType.RGB)
for name in ['normal','orm','albedo']:
    layer=Gimp.file_load_layer(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(root+'/stain_'+name+'.png'))
    layer.set_name({'albedo':'Pigment and coverage','normal':'Tangent microrelief','orm':'AO roughness metallic'}[name])
    image.insert_layer(layer,None,0)
    layer.set_visible(name=='albedo')
if not Gimp.file_save(Gimp.RunMode.NONINTERACTIVE,image,Gio.File.new_for_path(root+'/surface_stain.xcf')):
    raise RuntimeError('GIMP XCF save failed')
