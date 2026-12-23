"""CPU-only portrait renders from the original rigged Veinbash characters.
Run from any directory: blender -b ../models/people.blend -t 2 -P render_portraits.py
"""
from pathlib import Path
import bpy
from mathutils import Vector

OUT = Path(__file__).resolve().parent
SCENES = ('roadwarden_rigged', 'salvager_rigged')
for model in SCENES:
    scene=bpy.data.scenes.new('Portrait | '+model)
    bpy.context.window.scene=scene
    authored=bpy.data.collections[model]
    instance=bpy.data.objects.new('Original character',None)
    instance.instance_type='COLLECTION';instance.instance_collection=authored
    scene.collection.objects.link(instance)
    rig=next(o for o in authored.objects if o.type=='ARMATURE')
    rig.animation_data_clear()
    for bone in rig.pose.bones: bone.matrix_basis.identity()
    center=Vector((0,-.015,1.66 if model==SCENES[0] else 1.55))
    scale=.81 if model==SCENES[0] else .72
    def aim(obj, point):obj.rotation_euler=(point-obj.location).to_track_quat('-Z','Y').to_euler()
    def light(name,offset,power,size,color):
        data=bpy.data.lights.new(name,'AREA');data.energy=power;data.shape='DISK';data.size=size;data.color=color
        obj=bpy.data.objects.new(name,data);scene.collection.objects.link(obj)
        obj.location=center+Vector(offset);aim(obj,center)
    light('Warm carved highlights',(-1.6,-2.1,1.7),150,1.4,(1,.79,.55))
    light('Diffuse cold fill',(1.5,-1.7,.7),95,2.1,(.60,.78,1))
    light('Blue silver edge',(1.3,1.1,1.1),195,1.1,(.65,.83,1))
    scene.world=bpy.data.worlds.new('Dull ambient');scene.world.use_nodes=True
    bg=scene.world.node_tree.nodes['Background'];bg.inputs[0].default_value=(.24,.24,.24,1);bg.inputs[1].default_value=.22
    lens=bpy.data.cameras.new('Portrait camera');lens.type='ORTHO';lens.ortho_scale=scale
    cam=bpy.data.objects.new('Portrait camera',lens);scene.collection.objects.link(cam)
    cam.location=center+Vector((.45,-2.6,.12));aim(cam,center);scene.camera=cam
    scene.render.engine='CYCLES';scene.cycles.device='CPU';scene.cycles.samples=16;scene.cycles.use_denoising=True
    scene.cycles.max_bounces=4;scene.cycles.diffuse_bounces=2;scene.cycles.glossy_bounces=2
    scene.render.threads_mode='FIXED';scene.render.threads=2
    scene.render.resolution_x=256;scene.render.resolution_y=256;scene.render.resolution_percentage=100
    scene.render.image_settings.file_format='PNG';scene.render.image_settings.color_mode='RGBA';scene.render.film_transparent=True
    scene.view_settings.view_transform='AgX';scene.view_settings.look='AgX - Medium High Contrast'
    scene.render.filepath=str(OUT/(model+'_portrait.png'))
    bpy.ops.render.render(write_still=True)
