"""Fit original Veinbash axe and pickaxe to both existing hand rigs.

Blender --background --threads 2 --python-exit-code 1 --python tool_fit_author.py
Outputs only alternate equipment and editable fitted_tools.blend; originals
remain untouched. Hand-space mapping preserves the original grip, shape and
relative scale according to destination/source bone length (metres).
"""
from pathlib import Path
import sys
import math
import bpy
from mathutils import Matrix

ROOT=Path(__file__).resolve().parent
sys.path.insert(0,str(ROOT))
from lod_author import payload, source_regions, write_indexed
from skeleton_v2 import layout_from_armature

bpy.ops.wm.read_factory_settings(use_empty=True)
scene=bpy.context.scene
scene.name='Veinbash | alternate fitted tools';scene.unit_settings.system='METRIC'
with bpy.data.libraries.load(str(ROOT/'people.blend'),link=False) as (src,dst):
    dst.collections=['roadwarden_rigged','salvager_rigged']
road,worker=dst.collections
if not all((road,worker)):raise RuntimeError('missing original rig collection')
rigs={c.name:next(o for o in c.objects if o.type=='ARMATURE') for c in (road,worker)}


def fit(donor,destination,resource,path):
    src=rigs[donor.name];target=rigs[destination.name]
    src_hand=src.data.bones['hand.R'];dst_hand=target.data.bones['hand.R']
    scale=dst_hand.length/src_hand.length
    transfer=dst_hand.matrix_local @ Matrix.Scale(scale,4) @ src_hand.matrix_local.inverted()
    ids={b.name:i for i,b in enumerate(target.data.bones)}
    if ids!={b.name:i for i,b in enumerate(src.data.bones)}:raise RuntimeError('rig layout mismatch')
    out=bpy.data.collections.new(path);scene.collection.children.link(out)
    bind_ref=target.copy();bind_ref.data=target.data.copy();bind_ref.name=path+' | bind rig';bind_ref.animation_data_clear()
    out.objects.link(bind_ref);bind_ref.hide_set(True);bind_ref.hide_render=True
    objects=[];maximum=0.
    for original in donor.objects:
        if original.type!='MESH' or original.get('equipped_tool')!=resource:continue
        copy=original.copy();copy.data=original.data.copy();copy.name=resource+' | '+original.name;out.objects.link(copy)
        copy.data.transform(transfer);copy.data.update()
        for vertex,old in zip(copy.data.vertices,original.data.vertices):
            expected=src_hand.matrix_local.inverted() @ old.co
            actual=dst_hand.matrix_local.inverted() @ vertex.co
            maximum=max(maximum,(actual-expected*scale).length)
        for m in copy.modifiers:
            if m.type=='ARMATURE':m.object=bind_ref
        copy['valid_atlas_regions']=source_regions(copy,4)
        objects.append(copy)
    if len(objects)<2 or maximum>2e-6 or not math.isfinite(maximum):raise RuntimeError('bad fitted hand-space transfer')
    write_indexed(ROOT/(path+'.skmesh'),payload(objects,ids),layout_from_armature(bind_ref.data))
    print(path,'grip-space scale',scale,'max fit error m',maximum,'objects',len(objects),flush=True)


fit(worker,road,'axe','roadwarden_axe')
fit(road,worker,'pickaxe','salvager_pickaxe')
# Only fitted source collections remain in the editable file; no duplicate
# actor geometry or walking data. The copied bind references are retained.
for c in (road,worker):
    for obj in list(c.objects):bpy.data.objects.remove(obj,do_unlink=True)
    bpy.data.collections.remove(c)
bpy.data.orphans_purge(do_local_ids=True,do_linked_ids=True,do_recursive=True)
bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/'fitted_tools.blend'))
